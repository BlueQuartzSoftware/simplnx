#include "ComputeEuclideanDistMap.hpp"

#include "ComputeEuclideanDistMapScanline.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/NeighborUtilities.hpp"
#include "simplnx/Utilities/ParallelTaskAlgorithm.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <nonstd/span.hpp>

#include <algorithm>
#include <array>
#include <functional>
#include <mutex>
#include <optional>
#include <utility>

using namespace nx::core;

namespace
{
constexpr usize k_DistanceMapChunkSize = 65536;

enum class DistanceMapPhase : usize
{
  Seeding,
  Initializing,
  Propagating,
  Updating,
  Converting,
  Publishing
};

// The execution owner serializes this callback and outlives all copied workers.
using DistanceMapProgressType = std::function<void(DistanceMapPhase, usize, usize, usize)>;

/**
 * @brief Tests for non-positive Feature IDs with bounded reads.
 * @param featureIds Supplies cell Feature IDs.
 * @param bufferSize Requests the scan buffer size.
 * @param shouldCancel Signals cancellation between scan blocks.
 * @return Blocked-cell state, cancellation sentinel, or the first bulk-read error.
 *
 * Concrete DataStore input uses a contiguous view. Other stores use bulk reads.
 */
Result<std::optional<bool>> ContainsBlockedCells(const Int32AbstractDataStoreType& featureIds, usize bufferSize, const std::atomic_bool& shouldCancel)
{
  const usize scanBlockSize = std::max<usize>(bufferSize, 1);
  if(const auto* contiguousStorePtr = dynamic_cast<const DataStore<int32>*>(&featureIds); contiguousStorePtr != nullptr)
  {
    const nonstd::span<const int32> featureIdSpan = contiguousStorePtr->createSpan();
    for(usize offset = 0; offset < featureIdSpan.size(); offset += scanBlockSize)
    {
      if(shouldCancel)
      {
        return {std::optional<bool>{}};
      }

      const usize count = std::min(scanBlockSize, featureIdSpan.size() - offset);
      if(std::any_of(featureIdSpan.begin() + static_cast<std::ptrdiff_t>(offset), featureIdSpan.begin() + static_cast<std::ptrdiff_t>(offset) + static_cast<std::ptrdiff_t>(count),
                     [](int32 featureId) { return featureId <= 0; }))
      {
        return {std::optional<bool>{true}};
      }
    }
    return {std::optional<bool>{false}};
  }

  std::vector<int32> buffer(scanBlockSize);
  for(usize offset = 0; offset < featureIds.getSize(); offset += buffer.size())
  {
    if(shouldCancel)
    {
      return {std::optional<bool>{}};
    }

    const usize count = std::min(buffer.size(), featureIds.getSize() - offset);
    Result<> readResult = featureIds.copyIntoBuffer(offset, nonstd::span<int32>(buffer.data(), count));
    if(readResult.invalid())
    {
      return ConvertInvalidResult<std::optional<bool>>(std::move(readResult));
    }
    if(std::any_of(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(count), [](int32 featureId) { return featureId <= 0; }))
    {
      return {std::optional<bool>{true}};
    }
  }
  return {std::optional<bool>{false}};
}

/**
 * @class ComputeDistanceMapImpl
 * @brief Computes one direct distance map from resident buffers.
 * @tparam T Specifies the output distance type.
 * @tparam MapType Selects the seed map category.
 *
 * The worker uses local source and output buffers during propagation. Tasks write distinct map
 * components in nearest-neighbor storage. This specialization does not establish generic DataArray
 * or DataStore thread safety.
 */
template <typename T, ComputeEuclideanDistMap::MapType MapType = ComputeEuclideanDistMap::MapType::FeatureBoundary>
class ComputeDistanceMapImpl
{
  const ComputeEuclideanDistMapInputValues& m_InputValues;
  std::vector<int64>& m_NearestNeighbors;
  const int32* m_FeatureIds = nullptr;
  T* m_DistBuf = nullptr;
  AbstractDataStore<T>* m_OutputStore = nullptr;
  usize m_TotalVoxels = 0;
  SizeVec3Type m_Dims;
  FloatVec3Type m_Spacing;

public:
  /**
   * @brief Initializes a direct distance-map worker.
   * @param inputValues Preserves the direct worker constructor signature.
   * @param nearestNeighbors Stores nearest seeds for all map categories.
   * @param featureIds Supplies resident Feature IDs.
   * @param distBuf Supplies and receives resident output distances.
   * @param outputStore Receives the final bulk distance write.
   * @param totalVoxels Identifies the number of image cells.
   * @param dims Supplies image dimensions.
   * @param spacing Supplies image spacing.
   * @param taskResult Stores the first output-store error.
   * @param shouldCancel Signals cancellation between chunks and slices.
   * @param reportProgress Reports completed work through the execution owner mutex.
   * @pre All pointers reference storage for totalVoxels values.
   * @pre All arguments outlive the worker execution.
   */
  ComputeDistanceMapImpl(const ComputeEuclideanDistMapInputValues& inputValues, std::vector<int64>& nearestNeighbors, const int32* featureIds, T* distBuf, AbstractDataStore<T>* outputStore,
                         usize totalVoxels, SizeVec3Type dims, FloatVec3Type spacing, copy_from_array::ParallelTaskResult& taskResult, const std::atomic_bool& shouldCancel,
                         const DistanceMapProgressType& reportProgress)
  : m_InputValues(inputValues)
  , m_NearestNeighbors(nearestNeighbors)
  , m_FeatureIds(featureIds)
  , m_DistBuf(distBuf)
  , m_OutputStore(outputStore)
  , m_TotalVoxels(totalVoxels)
  , m_Dims(std::move(dims))
  , m_Spacing(std::move(spacing))
  , m_TaskResult(taskResult)
  , m_ShouldCancel(shouldCancel)
  , m_ReportProgress(reportProgress)
  {
  }

  /**
   * @brief Destroys the direct distance-map worker.
   */
  virtual ~ComputeDistanceMapImpl() = default;

  ComputeDistanceMapImpl(const ComputeDistanceMapImpl&) = default;
  ComputeDistanceMapImpl(ComputeDistanceMapImpl&&) noexcept = default;
  ComputeDistanceMapImpl& operator=(const ComputeDistanceMapImpl&) = delete;
  ComputeDistanceMapImpl& operator=(ComputeDistanceMapImpl&&) noexcept = delete;

  /**
   * @brief Propagates one map and writes its final distances.
   *
   * The worker checks cancellation and shared task errors between chunks and slices.
   * It does not publish local results after it observes cancellation or another task error.
   */
  void operator()() const
  {
    if(m_ShouldCancel || m_TaskResult.shouldAbort())
    {
      return;
    }
    auto xpoints = static_cast<int64_t>(m_Dims[0]);
    auto ypoints = static_cast<int64_t>(m_Dims[1]);
    auto zpoints = static_cast<int64_t>(m_Dims[2]);

    float64 distance = 0.0;
    usize count = 1;
    usize changed = 1;
    usize neighpoint = 0;
    int64_t neighbors[6] = {0, 0, 0, 0, 0, 0};

    neighbors[0] = -xpoints * ypoints;
    neighbors[1] = -xpoints;
    neighbors[2] = -1;
    neighbors[3] = 1;
    neighbors[4] = xpoints;
    neighbors[5] = xpoints * ypoints;

    std::vector<int64> voxelNearestNeighbor(m_TotalVoxels, 0);
    std::vector<float64> voxelDistance(m_TotalVoxels, 0.0);

    distance = 0;
    // Initialize each voxel with its nearest seed or blocked state.
    m_ReportProgress(DistanceMapPhase::Initializing, 0, static_cast<usize>(MapType), 0);
    for(usize chunkStart = 0; chunkStart < m_TotalVoxels; chunkStart += k_DistanceMapChunkSize)
    {
      if(m_ShouldCancel || m_TaskResult.shouldAbort())
      {
        return;
      }
      const usize chunkEnd = std::min(chunkStart + k_DistanceMapChunkSize, m_TotalVoxels);
      for(usize voxelTupleIdx = chunkStart; voxelTupleIdx < chunkEnd; ++voxelTupleIdx)
      {
        if(m_NearestNeighbors[voxelTupleIdx * 3 + static_cast<usize>(MapType)] >= 0)
        {
          voxelNearestNeighbor[voxelTupleIdx] = static_cast<int64>(voxelTupleIdx);
        }
        else
        {
          voxelNearestNeighbor[voxelTupleIdx] = -1;
        }
        voxelDistance[voxelTupleIdx] = static_cast<float64>(m_DistBuf[voxelTupleIdx]);
      }
      m_ReportProgress(DistanceMapPhase::Initializing, 1, static_cast<usize>(MapType), 0);
    }

    // Propagate city-block distances until no voxel changes.
    count = 1;
    changed = 1;
    int64_t i = 0;
    int64_t zBlock = xpoints * ypoints;
    int64_t zStride = 0;
    int64_t yStride = 0;
    char mask[6] = {0, 0, 0, 0, 0, 0};
    usize iteration = 0;
    m_ReportProgress(DistanceMapPhase::Propagating, 0, static_cast<usize>(MapType), 0);
    while(count > 0 && changed > 0)
    {
      if(m_ShouldCancel || m_TaskResult.shouldAbort())
      {
        return;
      }
      count = 0;
      changed = 0;
      distance++;
      ++iteration;

      for(int64_t z = 0; z < zpoints; ++z)
      {
        if(m_ShouldCancel || m_TaskResult.shouldAbort())
        {
          return;
        }
        zStride = z * zBlock;
        mask[0] = mask[5] = 1;
        if(z == 0)
        {
          mask[0] = 0;
        }
        if(z == zpoints - 1)
        {
          mask[5] = 0;
        }

        for(int64_t y = 0; y < ypoints; ++y)
        {
          yStride = y * xpoints;
          mask[1] = mask[4] = 1;
          if(y == 0)
          {
            mask[1] = 0;
          }
          if(y == ypoints - 1)
          {
            mask[4] = 0;
          }

          for(int64_t x = 0; x < xpoints; ++x)
          {
            mask[2] = mask[3] = 1;
            if(x == 0)
            {
              mask[2] = 0;
            }
            if(x == xpoints - 1)
            {
              mask[3] = 0;
            }

            i = zStride + yStride + x;
            if(voxelNearestNeighbor[i] == -1 && m_FeatureIds[i] > 0)
            {
              count++;
              for(int32 j = 0; j < 6; j++)
              {
                neighpoint = i + neighbors[j];
                if(mask[j] == 1)
                {
                  if(voxelDistance[neighpoint] != -1.0)
                  {
                    voxelNearestNeighbor[i] = voxelNearestNeighbor[neighpoint];
                  }
                }
              }
            }
          }
        }
        m_ReportProgress(DistanceMapPhase::Propagating, 1, static_cast<usize>(MapType), iteration);
      }

      for(usize chunkStart = 0; chunkStart < m_TotalVoxels; chunkStart += k_DistanceMapChunkSize)
      {
        if(m_ShouldCancel || m_TaskResult.shouldAbort())
        {
          return;
        }
        const usize chunkEnd = std::min(chunkStart + k_DistanceMapChunkSize, m_TotalVoxels);
        for(usize voxelIdx = chunkStart; voxelIdx < chunkEnd; ++voxelIdx)
        {
          if(voxelNearestNeighbor[voxelIdx] != -1 && voxelDistance[voxelIdx] == -1.0 && m_FeatureIds[voxelIdx] > 0)
          {
            changed++;
            voxelDistance[voxelIdx] = distance;
          }
        }
        m_ReportProgress(DistanceMapPhase::Updating, 1, static_cast<usize>(MapType), iteration);
      }
    }

    if(m_ShouldCancel || m_TaskResult.shouldAbort())
    {
      return;
    }
    m_ReportProgress(DistanceMapPhase::Converting, 0, static_cast<usize>(MapType), 0);

    // Float output converts nearest-seed positions to Euclidean distances.
    if constexpr(std::is_same_v<T, float32>)
    {
      float64 x1 = 0.0;
      float64 x2 = 0.0;
      float64 y1 = 0.0;
      float64 y2 = 0.0;
      float64 z1 = 0.0;
      float64 z2 = 0.0;
      float64 dist = 0.0;
      for(int64_t m = 0; m < zpoints; m++)
      {
        if(m_ShouldCancel || m_TaskResult.shouldAbort())
        {
          return;
        }
        zStride = m * zBlock;
        for(int64_t n = 0; n < ypoints; n++)
        {
          yStride = n * xpoints;
          for(int64_t p = 0; p < xpoints; p++)
          {
            x1 = static_cast<float64>(p) * m_Spacing[0];
            y1 = static_cast<float64>(n) * m_Spacing[1];
            z1 = static_cast<float64>(m) * m_Spacing[2];
            if(int64_t nearestNeighbor = voxelNearestNeighbor[zStride + yStride + p]; nearestNeighbor >= 0)
            {
              x2 = m_Spacing[0] * static_cast<float64>(nearestNeighbor % xpoints);
              y2 = m_Spacing[1] * static_cast<float64>((nearestNeighbor / xpoints) % ypoints);
              // Integer division selects the containing slice. Keep it separate from the cast to avoid clang-tidy's bugprone-integer-division warning.
              const int64 seedSlice = nearestNeighbor / zBlock;
              z2 = m_Spacing[2] * static_cast<float64>(seedSlice);
              dist = ((x1 - x2) * (x1 - x2)) + ((y1 - y2) * (y1 - y2)) + ((z1 - z2) * (z1 - z2));
              dist = sqrt(dist);
              voxelDistance[zStride + yStride + p] = dist;
            }
          }
        }
        m_ReportProgress(DistanceMapPhase::Converting, 1, static_cast<usize>(MapType), 0);
      }
    }

    // Publish local results after the worker completes propagation.
    for(usize chunkStart = 0; chunkStart < m_TotalVoxels; chunkStart += k_DistanceMapChunkSize)
    {
      if(m_ShouldCancel || m_TaskResult.shouldAbort())
      {
        return;
      }
      const usize chunkEnd = std::min(chunkStart + k_DistanceMapChunkSize, m_TotalVoxels);
      for(usize a = chunkStart; a < chunkEnd; ++a)
      {
        m_NearestNeighbors[a * 3 + static_cast<usize>(MapType)] = voxelNearestNeighbor[a];
        m_DistBuf[a] = static_cast<T>(voxelDistance[a]);
      }
      m_ReportProgress(DistanceMapPhase::Publishing, 1, static_cast<usize>(MapType), 0);
    }

    if(m_ShouldCancel || m_TaskResult.shouldAbort())
    {
      return;
    }
    Result<> writeResult = m_OutputStore->copyFromBuffer(0, nonstd::span<const T>(m_DistBuf, m_TotalVoxels));
    if(writeResult.invalid())
    {
      m_TaskResult.store(std::move(writeResult));
    }
  }

private:
  copy_from_array::ParallelTaskResult& m_TaskResult;
  const std::atomic_bool& m_ShouldCancel;
  const DistanceMapProgressType& m_ReportProgress;
};
} // namespace

ComputeEuclideanDistMap::ComputeEuclideanDistMap(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                 ComputeEuclideanDistMapInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

namespace
{
/**
 * @brief Computes direct distance maps with full-volume resident buffers.
 * @tparam T Specifies int32 city-block or float32 Euclidean output.
 * @param dataStructure Contains the ImageGeom, Feature IDs, and output maps.
 * @param inputValues Selects map types and identifies required objects.
 * @param shouldCancel Signals cancellation between seed chunks and worker slices.
 * @param messageHandler Receives phase and aggregate progress messages.
 * @return The first source or output bulk-I/O error.
 * @pre Requested output maps have the Feature ID tuple count.
 *
 * The function bulk-copies complete source and output arrays before worker tasks run. Workers then
 * use local buffers and publish each map with one final bulk write. The normal dispatcher reserves
 * this memory-heavy path for its measured resident exception.
 *
 * Cancellation during seed discovery returns without starting worker tasks. Output maps are filled
 * with -1 before seed discovery. Worker tasks publish the first output error through shared state.
 */
template <typename T>
Result<> FindDistanceMap(DataStructure& dataStructure, const ComputeEuclideanDistMapInputValues* inputValues, const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler)
{
  using DataArrayType = DataArray<T>;
  using DataStoreType = AbstractDataStore<T>;

  const auto& featureIdsStoreRef = dataStructure.getDataRefAs<Int32ArrayType>(inputValues->feature_ids_array_path).getDataStoreRef();
  auto totalVoxelsResult = ResolveTupleCount(featureIdsStoreRef.getNumberOfTuples(), "feature IDs");
  if(totalVoxelsResult.invalid())
  {
    return ConvertResult(std::move(totalVoxelsResult));
  }
  const usize totalVoxels = totalVoxelsResult.value();
  messageHandler.sendInfoMessage("Preparing distance-map buffers");
  if(shouldCancel)
  {
    return {};
  }

  // Direct propagation needs contiguous resident Feature IDs.
  std::vector<int32> featureIdsBuf(totalVoxels);
  Result<> ioResult = featureIdsStoreRef.copyIntoBuffer(0, nonstd::span<int32>(featureIdsBuf.data(), totalVoxels));
  if(ioResult.invalid())
  {
    return ioResult;
  }

  DataStoreType* gbManhattanDistancesStorePtr = nullptr;
  if(inputValues->do_boundaries)
  {
    gbManhattanDistancesStorePtr = dataStructure.template getDataAs<DataArrayType>(inputValues->gb_distances_array_path)->getDataStore();
    gbManhattanDistancesStorePtr->fill(static_cast<T>(-1));
  }

  DataStoreType* tjManhattanDistancesStorePtr = nullptr;
  if(inputValues->do_triple_lines)
  {
    tjManhattanDistancesStorePtr = dataStructure.template getDataAs<DataArrayType>(inputValues->tj_distances_array_path)->getDataStore();
    tjManhattanDistancesStorePtr->fill(static_cast<T>(-1));
  }

  DataStoreType* qpManhattanDistancesStorePtr = nullptr;
  if(inputValues->do_quad_points)
  {
    qpManhattanDistancesStorePtr = dataStructure.template getDataAs<DataArrayType>(inputValues->qp_distances_array_path)->getDataStore();
    qpManhattanDistancesStorePtr->fill(static_cast<T>(-1));
  }

  // Each selected map starts at -1 before its local propagation buffer is filled.
  std::vector<T> gbDistBuf;
  if(inputValues->do_boundaries)
  {
    gbDistBuf.resize(totalVoxels);
    ioResult = gbManhattanDistancesStorePtr->copyIntoBuffer(0, nonstd::span<T>(gbDistBuf.data(), totalVoxels));
    if(ioResult.invalid())
    {
      return ioResult;
    }
  }
  std::vector<T> tjDistBuf;
  if(inputValues->do_triple_lines)
  {
    tjDistBuf.resize(totalVoxels);
    ioResult = tjManhattanDistancesStorePtr->copyIntoBuffer(0, nonstd::span<T>(tjDistBuf.data(), totalVoxels));
    if(ioResult.invalid())
    {
      return ioResult;
    }
  }
  std::vector<T> qpDistBuf;
  if(inputValues->do_quad_points)
  {
    qpDistBuf.resize(totalVoxels);
    ioResult = qpManhattanDistancesStorePtr->copyIntoBuffer(0, nonstd::span<T>(qpDistBuf.data(), totalVoxels));
    if(ioResult.invalid())
    {
      return ioResult;
    }
  }

  // Each map category stores one nearest-seed index per voxel.
  std::vector<int64> nearestNeighbors(totalVoxels * 3, -1);

  const auto& selectedImageGeom = dataStructure.getDataRefAs<ImageGeom>(inputValues->input_image_geometry);
  SizeVec3Type udims = selectedImageGeom.getDimensions();
  std::array<int64_t, 3> dims = {
      static_cast<int64_t>(udims[0]),
      static_cast<int64_t>(udims[1]),
      static_cast<int64_t>(udims[2]),
  };

  bool add = true;
  int32 feature = 0;
  std::vector<int32> coordination;

  int64_t neighborPoint = 0;
  constexpr FaceNeighborType k_NumFaceNeighbors = VoxelNeighbors<Image3DType>::k_FaceNeighborCount;
  std::array<int64, k_NumFaceNeighbors> neighborVoxelIndexOffsets = InitializeFaceNeighborOffsets(dims);
  constexpr std::array<FaceNeighborType, k_NumFaceNeighbors> k_FaceNeighborInternalIdx = InitializeFaceNeighborInternalIdx();

  const usize chunkCount = totalVoxels / k_DistanceMapChunkSize + (totalVoxels % k_DistanceMapChunkSize != 0 ? 1 : 0);
  const usize mapCount = static_cast<usize>(inputValues->do_boundaries) + static_cast<usize>(inputValues->do_triple_lines) + static_cast<usize>(inputValues->do_quad_points);
  ThrottledMessageHandler progressThrottle(messageHandler);
  progressThrottle.reset(chunkCount, "Seeding distance-map chunks");
  std::mutex progressMutex;
  std::array<usize, 6> completedUnits = {};
  std::array<bool, 6> announcedPhases = {};
  const DistanceMapProgressType sendThreadSafeProgress = [&](DistanceMapPhase phase, usize delta, usize map, usize iteration) {
    const std::lock_guard<std::mutex> guard(progressMutex);
    const usize phaseIndex = static_cast<usize>(phase);
    completedUnits[phaseIndex] += delta;
    if(!announcedPhases[phaseIndex])
    {
      constexpr std::array<const char*, 6> k_PhaseLabels = {"Seeding distance maps",         "Initializing distance maps", "Propagating distance maps",
                                                            "Updating propagated distances", "Converting distance maps",   "Storing distance maps"};
      messageHandler.sendInfoMessage(k_PhaseLabels[phaseIndex]);
      announcedPhases[phaseIndex] = true;
    }
    if(delta == 0)
    {
      return;
    }
    switch(phase)
    {
    case DistanceMapPhase::Seeding:
      progressThrottle.updateCount(completedUnits[phaseIndex]);
      break;
    case DistanceMapPhase::Initializing:
      progressThrottle.updateCount("Initializing distance-map chunks", completedUnits[phaseIndex], mapCount * chunkCount);
      break;
    case DistanceMapPhase::Propagating:
      progressThrottle.queueMessage("Propagating distance map {}: iteration {}, {} aggregate Z slabs completed", map + 1, iteration, completedUnits[phaseIndex]);
      break;
    case DistanceMapPhase::Updating:
      progressThrottle.queueMessage("Updating distance map {}: iteration {}, {} aggregate chunks completed", map + 1, iteration, completedUnits[phaseIndex]);
      break;
    case DistanceMapPhase::Converting:
      progressThrottle.updateCount("Converting distance-map slices", completedUnits[phaseIndex], mapCount * udims[2]);
      break;
    case DistanceMapPhase::Publishing:
      // This phase counts chunks staged into the resident buffer, not chunks written to the store.
      // The store write happens once, after every chunk is staged, so a full count here must not
      // claim the map has been saved.
      progressThrottle.updateCount("Preparing distance-map chunks", completedUnits[phaseIndex], mapCount * chunkCount);
      break;
    }
  };
  sendThreadSafeProgress(DistanceMapPhase::Seeding, 0, 0, 0);

  // The seed pass records distinct neighboring Feature IDs for each valid voxel.
  for(usize chunkStart = 0; chunkStart < totalVoxels; chunkStart += k_DistanceMapChunkSize)
  {
    if(shouldCancel)
    {
      return {};
    }
    const usize chunkEnd = std::min(chunkStart + k_DistanceMapChunkSize, totalVoxels);
    for(int64 voxelIndex = static_cast<int64>(chunkStart); voxelIndex < static_cast<int64>(chunkEnd); ++voxelIndex)
    {
      feature = featureIdsBuf[voxelIndex];
      if(feature > 0)
      {
        int64 xIdx = voxelIndex % dims[0];
        int64 yIdx = (voxelIndex / dims[0]) % dims[1];
        int64 zIdx = voxelIndex / (dims[0] * dims[1]);

        std::array<bool, k_NumFaceNeighbors> isValidFaceNeighbor = ComputeValidFaceNeighbors(xIdx, yIdx, zIdx, dims);
        for(const auto& faceIndex : k_FaceNeighborInternalIdx)
        {
          if(!isValidFaceNeighbor[faceIndex])
          {
            continue;
          }

          neighborPoint = voxelIndex + neighborVoxelIndexOffsets[faceIndex];

          if(featureIdsBuf[neighborPoint] != feature && featureIdsBuf[neighborPoint] >= 0)
          {
            add = true;
            for(const auto& coordinationValue : coordination)
            {
              if(featureIdsBuf[neighborPoint] == coordinationValue)
              {
                add = false;
                break;
              }
            }
            if(add)
            {
              coordination.push_back(featureIdsBuf[neighborPoint]);
            }
          }
        }

        if(coordination.empty())
        {
          nearestNeighbors[voxelIndex * 3 + 0] = -1;
          nearestNeighbors[voxelIndex * 3 + 1] = -1;
          nearestNeighbors[voxelIndex * 3 + 2] = -1;
        }
        if(!coordination.empty() && inputValues->do_boundaries)
        {
          gbDistBuf[voxelIndex] = 0;
          nearestNeighbors[voxelIndex * 3 + 0] = coordination[0];
          nearestNeighbors[voxelIndex * 3 + 1] = -1;
          nearestNeighbors[voxelIndex * 3 + 2] = -1;
        }

        if(coordination.size() >= 2 && inputValues->do_triple_lines)
        {
          tjDistBuf[voxelIndex] = 0;
          nearestNeighbors[voxelIndex * 3 + 0] = coordination[0];
          nearestNeighbors[voxelIndex * 3 + 1] = coordination[0];
          nearestNeighbors[voxelIndex * 3 + 2] = -1;
        }

        if(coordination.size() > 2 && inputValues->do_quad_points)
        {
          qpDistBuf[voxelIndex] = 0;
          nearestNeighbors[voxelIndex * 3 + 0] = coordination[0];
          nearestNeighbors[voxelIndex * 3 + 1] = coordination[0];
          nearestNeighbors[voxelIndex * 3 + 2] = coordination[0];
        }
        coordination.resize(0);
      }
    }
    sendThreadSafeProgress(DistanceMapPhase::Seeding, 1, 0, 0);
  }

  FloatVec3Type spacing = selectedImageGeom.getSpacing();

  // Each task owns one output buffer and reads the shared Feature ID buffer.
  // Declared before the task runner so the runner's destructor joins every worker while this holder is still alive.
  copy_from_array::ParallelTaskResult taskResult;
  ParallelTaskAlgorithm taskRunner;
  if(inputValues->do_boundaries)
  {
    taskRunner.execute(ComputeDistanceMapImpl<T, ComputeEuclideanDistMap::MapType::FeatureBoundary>(
        *inputValues, nearestNeighbors, featureIdsBuf.data(), gbDistBuf.data(), gbManhattanDistancesStorePtr, totalVoxels, udims, spacing, taskResult, shouldCancel, sendThreadSafeProgress));
  }

  if(inputValues->do_triple_lines)
  {
    taskRunner.execute(ComputeDistanceMapImpl<T, ComputeEuclideanDistMap::MapType::TripleJunction>(*inputValues, nearestNeighbors, featureIdsBuf.data(), tjDistBuf.data(), tjManhattanDistancesStorePtr,
                                                                                                   totalVoxels, udims, spacing, taskResult, shouldCancel, sendThreadSafeProgress));
  }

  if(inputValues->do_quad_points)
  {
    taskRunner.execute(ComputeDistanceMapImpl<T, ComputeEuclideanDistMap::MapType::QuadPoint>(*inputValues, nearestNeighbors, featureIdsBuf.data(), qpDistBuf.data(), qpManhattanDistancesStorePtr,
                                                                                              totalVoxels, udims, spacing, taskResult, shouldCancel, sendThreadSafeProgress));
  }
  taskRunner.wait();
  return taskResult.takeResult();
}
} // namespace

const std::atomic_bool& ComputeEuclideanDistMap::getCancel()
{
  return m_ShouldCancel;
}

Result<> ComputeEuclideanDistMap::operator()()
{
  const auto* featureIdsArrayPtr = m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->feature_ids_array_path);
  const auto* boundaryDistancesPtr = m_InputValues->do_boundaries ? m_DataStructure.getDataAs<IDataArray>(m_InputValues->gb_distances_array_path) : nullptr;
  const auto* tripleJunctionDistancesPtr = m_InputValues->do_triple_lines ? m_DataStructure.getDataAs<IDataArray>(m_InputValues->tj_distances_array_path) : nullptr;
  const auto* quadPointDistancesPtr = m_InputValues->do_quad_points ? m_DataStructure.getDataAs<IDataArray>(m_InputValues->qp_distances_array_path) : nullptr;
  const bool forceDirectAlgorithm = ForceInCoreAlgorithm();
  const bool usesOutOfCoreStore = AnyOutOfCore({featureIdsArrayPtr, boundaryDistancesPtr, tripleJunctionDistancesPtr, quadPointDistancesPtr});
  const auto executeScanline = [this, usesOutOfCoreStore]() {
    RecordAlgorithmPathExecution(AlgorithmPath::OutOfCore, usesOutOfCoreStore);
    return ComputeEuclideanDistMapScanline(m_DataStructure, m_MessageHandler, m_ShouldCancel, m_InputValues)();
  };
  if(!forceDirectAlgorithm && (usesOutOfCoreStore || ForceOocAlgorithm()))
  {
    return executeScanline();
  }

  if(!forceDirectAlgorithm)
  {
    // The measured direct win needs all maps and at least one blocked cell.
    // Other workloads use scanline execution to avoid full-volume temporary buffers.
    const bool calculatesAllMaps = m_InputValues->do_boundaries && m_InputValues->do_triple_lines && m_InputValues->do_quad_points;
    if(!calculatesAllMaps)
    {
      return executeScanline();
    }

    const auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->input_image_geometry);
    const SizeVec3Type dims = imageGeom.getDimensions();
    Result<std::optional<bool>> hasBlockedCellsResult = ContainsBlockedCells(featureIdsArrayPtr->getDataStoreRef(), dims[0] * dims[1], m_ShouldCancel);
    if(hasBlockedCellsResult.invalid())
    {
      return ConvertResult(std::move(hasBlockedCellsResult));
    }
    const std::optional<bool>& hasBlockedCells = hasBlockedCellsResult.value();
    if(!hasBlockedCells.has_value())
    {
      return {};
    }
    if(!hasBlockedCells.value())
    {
      return executeScanline();
    }
  }

  RecordAlgorithmPathExecution(AlgorithmPath::InCore, usesOutOfCoreStore);

  if(m_InputValues->calc_manhattan_dist)
  {
    return FindDistanceMap<int32>(m_DataStructure, m_InputValues, m_ShouldCancel, m_MessageHandler);
  }
  return FindDistanceMap<float32>(m_DataStructure, m_InputValues, m_ShouldCancel, m_MessageHandler);
}
