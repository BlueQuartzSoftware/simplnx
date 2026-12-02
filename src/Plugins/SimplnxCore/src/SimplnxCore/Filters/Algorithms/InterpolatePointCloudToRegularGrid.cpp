#include "InterpolatePointCloudToRegularGrid.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/BoundedRecordPageCache.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/InMemoryTemporaryRecordStore.hpp"
#include "simplnx/Utilities/MaskCompareUtilities.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <type_traits>

using namespace nx::core;

namespace
{
constexpr int32 k_VertexIndexConversion = -86251;

Result<std::optional<usize>> ComputeCheckedVertexIndex(const ImageGeom& image, const FloatVec3Type& coordinates, const InterpolatePointCloudToRegularGridInputValues& input, usize vertex)
{
  const auto dimensions = image.getDimensions();
  const auto origin = image.getOrigin();
  const auto spacing = image.getSpacing();
  // Apply all coordinate bounds before the ordered axis conversions.
  for(usize axis = 0; axis < 3; ++axis)
  {
    if(coordinates[axis] < origin[axis] || coordinates[axis] > (static_cast<float32>(dimensions[axis]) * spacing[axis] + origin[axis]))
    {
      return {std::optional<usize>{}};
    }
  }

  const float64 exclusiveBound = std::ldexp(1.0, std::numeric_limits<usize>::digits);
  std::array<usize, 3> indices = {};
  for(usize axis = 0; axis < indices.size(); ++axis)
  {
    const float32 quotient = std::floor((coordinates[axis] - origin[axis]) / spacing[axis]);
    if(!std::isfinite(quotient) || quotient < 0 || static_cast<float64>(quotient) >= exclusiveBound)
    {
      return MakeErrorResult<std::optional<usize>>(k_VertexIndexConversion, fmt::format("The {} coordinate ({}) of vertex {} in Vertex Geometry to Interpolate '{}' cannot map to a cell in "
                                                                                        "Interpolated Image Geometry '{}'. Check the vertex coordinates and the image origin and spacing.",
                                                                                        "XYZ"[axis], coordinates[axis], vertex, input.vertex_geom_path.toString(), input.image_geom_path.toString()));
    }
    indices[axis] = static_cast<usize>(quotient);
    if(indices[axis] >= dimensions[axis])
    {
      return {std::optional<usize>{}};
    }
  }
  return {std::optional<usize>{dimensions[1] * dimensions[0] * indices[2] + dimensions[0] * indices[1] + indices[0]}};
}

/**
 * @struct VoxelAccumulator
 * @brief Per-output-voxel state for interpolated statistics.
 * Welford fields permit stable variance updates without storing every sample.
 */
struct VoxelAccumulator
{
  float64 weighted_sum = 0.0;
  float64 weight_sum = 0.0;
  uint64 count = 0;
  float64 min = std::numeric_limits<float64>::max();
  float64 max = std::numeric_limits<float64>::lowest();
  float64 welford_mean = 0.0;
  float64 welford_m2 = 0.0;
};
static_assert(std::is_trivially_copyable_v<VoxelAccumulator>);

/**
 * @struct CopyAccumulator
 * @brief Stores weighted values for copy-mode outputs.
 */
struct CopyAccumulator
{
  float64 weighted_sum = 0.0;
  float64 weight_sum = 0.0;
};
static_assert(std::is_trivially_copyable_v<CopyAccumulator>);

/**
 * @class AccumulatorStorage
 * @brief Owns one accumulator vector per source array using either resident
 * vectors or temporary record stores with bounded page caches.
 * @tparam T Specifies the accumulator record type.
 *
 * Genuine OOC output requires an external provider so voxel-scale scratch
 * cannot unexpectedly consume RAM. Forced OOC over resident arrays may use the
 * explicit in-memory provider fallback when no OOC plugin is registered.
 */
template <typename T>
class AccumulatorStorage
{
public:
  /**
   * @brief Allocates and zero-initializes all accumulator vectors.
   * @param arrayCount Specifies the number of source arrays.
   * @param recordCount Specifies output voxels per source array.
   * @param useExternalStorage Selects temporary record stores instead of vectors.
   * @param requireExternalStorage Rejects a missing external provider when true.
   * @return Initialized accumulator storage, or an allocation/provider error.
   */
  static Result<AccumulatorStorage> Create(usize arrayCount, uint64 recordCount, bool useExternalStorage, bool requireExternalStorage)
  {
    AccumulatorStorage storage;
    storage.m_RecordCount = recordCount;
    storage.m_RecordsPerPage = std::max<uint64>(1, (1024 * 1024) / sizeof(T));

    if(!useExternalStorage)
    {
      try
      {
        storage.m_Direct.resize(arrayCount);
        for(auto& records : storage.m_Direct)
        {
          records.resize(static_cast<usize>(recordCount));
        }
      } catch(const std::bad_alloc&)
      {
        return MakeErrorResult<AccumulatorStorage>(-34061, "Unable to allocate interpolation accumulators.");
      }
      return {std::move(storage)};
    }

    storage.m_Stores.reserve(arrayCount);
    storage.m_Caches.reserve(arrayCount);
    for(usize arrayIndex = 0; arrayIndex < arrayCount; ++arrayIndex)
    {
      TemporaryRecordStoreConfig config;
      config.record_size = sizeof(T);
      config.max_records_per_batch = storage.m_RecordsPerPage;
      config.initial_record_count = recordCount;

      Result<std::unique_ptr<ITemporaryRecordStore>> storeResult = data_store_utilities::GetIOCollection().createTemporaryRecordStore(config);
      if(storeResult.invalid() && !requireExternalStorage)
      {
        auto fallbackResult = InMemoryTemporaryRecordStore::Create(config);
        if(fallbackResult.invalid())
        {
          return ConvertInvalidResult<AccumulatorStorage>(std::move(fallbackResult));
        }
        storeResult = {std::unique_ptr<ITemporaryRecordStore>(std::move(fallbackResult.value()))};
      }
      if(storeResult.invalid())
      {
        return ConvertInvalidResult<AccumulatorStorage>(std::move(storeResult));
      }
      std::unique_ptr<ITemporaryRecordStore> store = std::move(storeResult.value());
      if(store == nullptr)
      {
        return MakeErrorResult<AccumulatorStorage>(-34062, "The temporary-record provider returned a null interpolation accumulator store.");
      }

      try
      {
        storage.m_Caches.push_back(std::make_unique<BoundedRecordPageCache<T>>(*store, storage.m_RecordsPerPage, 8));
        storage.m_Stores.push_back(std::move(store));
      } catch(const std::bad_alloc&)
      {
        return MakeErrorResult<AccumulatorStorage>(-34063, "Unable to allocate the bounded interpolation accumulator cache.");
      }
    }
    return {std::move(storage)};
  }

  AccumulatorStorage() = default;
  AccumulatorStorage(AccumulatorStorage&&) noexcept = default;
  AccumulatorStorage& operator=(AccumulatorStorage&&) noexcept = default;
  AccumulatorStorage(const AccumulatorStorage&) = delete;
  AccumulatorStorage& operator=(const AccumulatorStorage&) = delete;

  /**
   * @brief Reads one accumulator record.
   * @param arrayIndex Identifies the source array.
   * @param recordIndex Identifies the output voxel.
   * @param shouldCancel Stops external cache access when true.
   * @return Accumulator record, or a cache error.
   */
  Result<T> read(usize arrayIndex, uint64 recordIndex, const std::atomic_bool& shouldCancel)
  {
    if(!m_Direct.empty())
    {
      return {m_Direct[arrayIndex][static_cast<usize>(recordIndex)]};
    }
    return m_Caches[arrayIndex]->read(recordIndex, shouldCancel);
  }

  /**
   * @brief Replaces one accumulator record.
   * @param arrayIndex Identifies the source array.
   * @param recordIndex Identifies the output voxel.
   * @param value Provides the new accumulator record.
   * @param shouldCancel Stops external cache access when true.
   * @return Error from external cache access, or success.
   */
  Result<> write(usize arrayIndex, uint64 recordIndex, const T& value, const std::atomic_bool& shouldCancel)
  {
    if(!m_Direct.empty())
    {
      m_Direct[arrayIndex][static_cast<usize>(recordIndex)] = value;
      return {};
    }
    return m_Caches[arrayIndex]->write(recordIndex, value, shouldCancel);
  }

  /**
   * @brief Commits dirty external pages before output conversion.
   * @param shouldCancel Stops external cache flushes when true.
   * @return Error from an external cache flush, or success.
   */
  Result<> flush(const std::atomic_bool& shouldCancel)
  {
    for(auto& cache : m_Caches)
    {
      if(Result<> result = cache->flush(shouldCancel); result.invalid())
      {
        return result;
      }
    }
    return {};
  }

  /**
   * @brief Reads a contiguous accumulator page without cache admission.
   * @param arrayIndex Identifies the source array.
   * @param recordOffset Identifies the first output voxel.
   * @param records Receives page records.
   * @param shouldCancel Stops temporary-store access when true.
   * @return Error for an invalid page or short temporary-store read, or success.
   */
  Result<> readPage(usize arrayIndex, uint64 recordOffset, nonstd::span<T> records, const std::atomic_bool& shouldCancel) const
  {
    if(recordOffset + records.size() > m_RecordCount)
    {
      return MakeErrorResult(-34064, "Interpolation accumulator page request exceeds the temporary store.");
    }
    if(!m_Direct.empty())
    {
      std::copy_n(m_Direct[arrayIndex].data() + static_cast<usize>(recordOffset), records.size(), records.data());
      return {};
    }

    auto bytes = nonstd::span<std::byte>(reinterpret_cast<std::byte*>(records.data()), records.size() * sizeof(T));
    Result<uint64> result = m_Stores[arrayIndex]->read(recordOffset, records.size(), bytes, shouldCancel);
    if(result.invalid())
    {
      return ConvertResult(std::move(result));
    }
    if(result.value() != records.size())
    {
      return MakeErrorResult(-34065, "Interpolation accumulator temporary store returned a short page read.");
    }
    return {};
  }

  /**
   * @brief Returns the accumulator page size.
   * @return Number of records in one output page.
   */
  usize recordsPerPage() const
  {
    return static_cast<usize>(m_RecordsPerPage);
  }

private:
  uint64 m_RecordCount = 0;
  uint64 m_RecordsPerPage = 1;
  std::vector<std::vector<T>> m_Direct;
  std::vector<std::unique_ptr<ITemporaryRecordStore>> m_Stores;
  std::vector<std::unique_ptr<BoundedRecordPageCache<T>>> m_Caches;
};

/**
 * @brief Converts one accumulator vector to its output array in bounded pages.
 * @tparam RecordT Specifies the accumulator record type.
 * @tparam OutputT Specifies the output scalar type.
 * @tparam Converter Derives one output value from a record.
 * @param outputStore Receives converted output values.
 * @param records Provides accumulator records.
 * @param arrayIndex Identifies the source array.
 * @param recordCount Specifies output voxel count.
 * @param converter Derives the requested statistic.
 * @param shouldCancel Stops before later output pages when true.
 * @return Error from page reads or output writes, or success after cancellation.
 *
 * converter hides storage details from filter-specific output code.
 */
template <typename RecordT, typename OutputT, typename Converter>
Result<> WriteAccumulatorOutput(AbstractDataStore<OutputT>& outputStore, const AccumulatorStorage<RecordT>& records, usize arrayIndex, usize recordCount, Converter&& converter,
                                const std::atomic_bool& shouldCancel)
{
  const usize pageSize = std::min(recordCount, records.recordsPerPage());
  std::vector<RecordT> recordPage(pageSize);
  auto outputPage = std::make_unique<OutputT[]>(pageSize);
  for(usize offset = 0; offset < recordCount; offset += pageSize)
  {
    if(shouldCancel)
    {
      return {};
    }
    const usize count = std::min(pageSize, recordCount - offset);
    if(Result<> result = records.readPage(arrayIndex, offset, nonstd::span<RecordT>(recordPage.data(), count), shouldCancel); result.invalid())
    {
      return result;
    }
    for(usize i = 0; i < count; ++i)
    {
      outputPage[i] = static_cast<OutputT>(converter(recordPage[i]));
    }
    if(Result<> result = outputStore.copyFromBuffer(offset, nonstd::span<const OutputT>(outputPage.get(), count)); result.invalid())
    {
      return result;
    }
  }
  return {};
}

/**
 * @struct ExtractAsFloat64Functor
 * @brief Converts a selected source array to a float64 vector.
 */
struct ExtractAsFloat64Functor
{
  /**
   * @brief Creates a resident float64 copy for repeated kernel traversal.
   * @tparam T Specifies the source scalar type.
   * @param sourceArray Provides source values.
   * @return Float64 values in source tuple order.
   */
  template <typename T>
  std::vector<float64> operator()(IDataArray* sourceArray)
  {
    auto& store = sourceArray->template getIDataStoreRefAs<AbstractDataStore<T>>();
    usize numTuples = store.getNumberOfTuples();
    std::vector<float64> result(numTuples);
    for(usize i = 0; i < numTuples; i++)
    {
      result[i] = static_cast<float64>(store[i]);
    }
    return result;
  }
};

/**
 * @struct WriteWeightedAverageFunctor
 * @brief Writes copy-mode weighted averages to a typed output array.
 */
struct WriteWeightedAverageFunctor
{
  /**
   * @brief Converts one CopyAccumulator vector to a typed output store.
   * @tparam T Specifies the output scalar type.
   * @param outputArray Receives weighted averages.
   * @param accumulators Provides copy-mode records.
   * @param arrayIndex Identifies the source array.
   * @param numVoxels Specifies output voxel count.
   * @param shouldCancel Stops before later output pages when true.
   * @return Error from accumulator or output access, or success after cancellation.
   */
  template <typename T>
  Result<> operator()(IDataArray* outputArray, const AccumulatorStorage<CopyAccumulator>& accumulators, usize arrayIndex, usize numVoxels, const std::atomic_bool& shouldCancel)
  {
    auto& store = outputArray->template getIDataStoreRefAs<AbstractDataStore<T>>();
    return WriteAccumulatorOutput(
        store, accumulators, arrayIndex, numVoxels, [](const CopyAccumulator& accumulator) { return accumulator.weight_sum > 0.0 ? accumulator.weighted_sum / accumulator.weight_sum : 0.0; },
        shouldCancel);
  }
};

/**
 * @brief Precomputes uniform or Gaussian weights for the small 3D kernel.
 * @param interpolationTechnique Selects uniform or Gaussian weights.
 * @param sigmas Provides Gaussian standard deviations.
 * @param kernel Receives flattened kernel weights.
 * @param layout Provides checked kernel radii, dimensions and element count.
 *
 * The kernel is reused for every vertex, avoiding repeated exponential work.
 */
void ComputeKernel(uint64 interpolationTechnique, const std::vector<float32>& sigmas, std::vector<float32>& kernel, const InterpolationKernelLayout& layout)
{
  const auto& kernelNumVoxels = layout.radii;
  const usize kDimX = layout.dimensions[0];
  const usize kDimY = layout.dimensions[1];

  for(int64 z = -kernelNumVoxels[2]; z <= kernelNumVoxels[2]; z++)
  {
    for(int64 y = -kernelNumVoxels[1]; y <= kernelNumVoxels[1]; y++)
    {
      for(int64 x = -kernelNumVoxels[0]; x <= kernelNumVoxels[0]; x++)
      {
        const auto kx = static_cast<usize>(x + kernelNumVoxels[0]);
        const auto ky = static_cast<usize>(y + kernelNumVoxels[1]);
        const auto kz = static_cast<usize>(z + kernelNumVoxels[2]);
        const usize idx = kz * kDimY * kDimX + ky * kDimX + kx;

        if(interpolationTechnique == InterpolatePointCloudToRegularGrid::k_Uniform)
        {
          kernel[idx] = 1.0f;
        }
        else if(interpolationTechnique == InterpolatePointCloudToRegularGrid::k_Gaussian)
        {
          kernel[idx] = std::exp(-((InterpolatePointCloudToRegularGrid::ComputeSquaredKernelOffset(x) / (2.0f * sigmas[0] * sigmas[0])) +
                                   (InterpolatePointCloudToRegularGrid::ComputeSquaredKernelOffset(y) / (2.0f * sigmas[1] * sigmas[1])) +
                                   (InterpolatePointCloudToRegularGrid::ComputeSquaredKernelOffset(z) / (2.0f * sigmas[2] * sigmas[2]))));
        }
      }
    }
  }
}
} // namespace

InterpolatePointCloudToRegularGrid::InterpolatePointCloudToRegularGrid(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                                       InterpolatePointCloudToRegularGridInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

const std::atomic_bool& InterpolatePointCloudToRegularGrid::getCancel()
{
  return m_ShouldCancel;
}

Result<> InterpolatePointCloudToRegularGrid::operator()()
{
  const auto* verticesPtr = m_DataStructure.getDataAs<VertexGeom>(m_InputValues->vertex_geom_path);
  const auto* imagePtr = m_DataStructure.getDataAs<ImageGeom>(m_InputValues->image_geom_path);
  const DataPath interpolatedGroupPath = imagePtr->getCellDataPath();
  const SizeVec3Type dims = imagePtr->getDimensions();

  const usize dimX = dims[0];
  const usize dimY = dims[1];
  const usize dimZ = dims[2];
  const usize numVoxels = dimX * dimY * dimZ;

  const usize numVerts = verticesPtr->getNumberOfVertices();

  auto kernelLayout = ComputeKernelLayout(*imagePtr, *m_InputValues);
  if(kernelLayout.invalid())
  {
    return ConvertResult(std::move(kernelLayout));
  }
  const auto& layout = kernelLayout.value();
  const auto& kernelNumVoxels = layout.radii;
  const usize kDimX = layout.dimensions[0];
  const usize kDimY = layout.dimensions[1];
  const usize totalKernel = layout.element_count;
  std::vector<float32> kernel(totalKernel, 0.0F);
  ComputeKernel(m_InputValues->interpolation_technique, m_InputValues->sigmas, kernel, layout);

  std::unique_ptr<mask_compare_utilities::MaskCompare> maskCompare = nullptr;
  if(m_InputValues->use_mask)
  {
    try
    {
      maskCompare = mask_compare_utilities::InstantiateMaskCompare(m_DataStructure, m_InputValues->mask_data_path);
    } catch(const std::exception& exception)
    {
      // Filter validation normally rejects this state. Direct algorithm callers
      // can still reach it.
      std::string message = fmt::format("Mask Array DataPath does not exist or is not of the correct type (Bool | UInt8) {}", m_InputValues->mask_data_path.toString());
      return MakeErrorResult(-34060, message);
    }
  }

  const bool needWelford = m_InputValues->find_std_deviation;

  // Kernel traversal reuses source values many times. This resident conversion
  // can be large for selected source arrays.
  std::vector<std::vector<float64>> interpSourceData;
  std::vector<IDataArray*> interpSourceArrays;
  for(const auto& path : m_InputValues->interpolated_data_paths)
  {
    auto* sourceArrayPtr = m_DataStructure.getDataAs<IDataArray>(path);
    if(sourceArrayPtr->getDataType() == DataType::boolean)
    {
      continue;
    }
    interpSourceArrays.push_back(sourceArrayPtr);
    interpSourceData.push_back(ExecuteDataFunction(ExtractAsFloat64Functor{}, sourceArrayPtr->getDataType(), sourceArrayPtr));
  }

  std::vector<std::vector<float64>> copySourceData;
  std::vector<IDataArray*> copySourceArrays;
  for(const auto& path : m_InputValues->copy_data_paths)
  {
    auto* sourceArrayPtr = m_DataStructure.getDataAs<IDataArray>(path);
    if(sourceArrayPtr->getDataType() == DataType::boolean)
    {
      continue;
    }
    copySourceArrays.push_back(sourceArrayPtr);
    copySourceData.push_back(ExecuteDataFunction(ExtractAsFloat64Functor{}, sourceArrayPtr->getDataType(), sourceArrayPtr));
  }

  const usize numInterpArrays = interpSourceArrays.size();
  const usize numCopyArrays = copySourceArrays.size();

  bool usesOutOfCoreStore = false;
  const auto observeOutput = [&](const DataPath& path) {
    if(const auto* outputPtr = m_DataStructure.getDataAs<IDataArray>(path); outputPtr != nullptr && IsOutOfCore(*outputPtr))
    {
      usesOutOfCoreStore = true;
    }
  };
  for(const IDataArray* sourceArrayPtr : interpSourceArrays)
  {
    const std::string& arrayName = sourceArrayPtr->getName();
    observeOutput(interpolatedGroupPath.createChildPath(arrayName));
    if(m_InputValues->find_length)
    {
      observeOutput(interpolatedGroupPath.createChildPath(arrayName + m_InputValues->length_suffix));
    }
    if(m_InputValues->find_min)
    {
      observeOutput(interpolatedGroupPath.createChildPath(arrayName + m_InputValues->min_suffix));
    }
    if(m_InputValues->find_max)
    {
      observeOutput(interpolatedGroupPath.createChildPath(arrayName + m_InputValues->max_suffix));
    }
    if(m_InputValues->find_mean)
    {
      observeOutput(interpolatedGroupPath.createChildPath(arrayName + m_InputValues->mean_suffix));
    }
    if(m_InputValues->find_std_deviation)
    {
      observeOutput(interpolatedGroupPath.createChildPath(arrayName + m_InputValues->std_deviation_suffix));
    }
    if(m_InputValues->find_summation)
    {
      observeOutput(interpolatedGroupPath.createChildPath(arrayName + m_InputValues->summation_suffix));
    }
  }
  for(const IDataArray* sourceArrayPtr : copySourceArrays)
  {
    observeOutput(interpolatedGroupPath.createChildPath(sourceArrayPtr->getName()));
  }

  const bool useExternalState = !ForceInCoreAlgorithm() && (usesOutOfCoreStore || ForceOocAlgorithm());
  RecordAlgorithmPathExecution(useExternalState ? AlgorithmPath::OutOfCore : AlgorithmPath::InCore, usesOutOfCoreStore);

  auto interpStorageResult = AccumulatorStorage<VoxelAccumulator>::Create(numInterpArrays, numVoxels, useExternalState, usesOutOfCoreStore);
  if(interpStorageResult.invalid())
  {
    return ConvertResult(std::move(interpStorageResult));
  }
  AccumulatorStorage<VoxelAccumulator> interpAccum = std::move(interpStorageResult.value());

  auto copyStorageResult = AccumulatorStorage<CopyAccumulator>::Create(numCopyArrays, numVoxels, useExternalState, usesOutOfCoreStore);
  if(copyStorageResult.invalid())
  {
    return ConvertResult(std::move(copyStorageResult));
  }
  AccumulatorStorage<CopyAccumulator> copyAccum = std::move(copyStorageResult.value());

  // Each accepted point updates its clipped kernel neighborhood. Accumulators
  // can reside behind bounded external pages.
  ThrottledMessageHandler progressThrottle(m_MessageHandler);
  progressThrottle.reset(numVerts, "Interpolating Point Cloud");

  for(usize i = 0; i < numVerts; i++)
  {
    if(i > 0 && i % 1024 == 0)
    {
      progressThrottle.updatePercent(i);
    }
    if(m_ShouldCancel)
    {
      return {};
    }

    if(m_InputValues->use_mask && !maskCompare->isTrue(i)) // Short-circuit avoids a disabled-mask dereference.
    {
      continue;
    }

    const Vec3<float32> coords = verticesPtr->getVertexCoordinate(i);
    auto mapped = ComputeCheckedVertexIndex(*imagePtr, coords, *m_InputValues, i);
    if(mapped.invalid())
    {
      return ConvertResult(std::move(mapped));
    }
    const auto optIndex = mapped.value();
    if(!optIndex.has_value())
    {
      continue;
    }
    const usize index = optIndex.value();

    const usize curX = index % dimX;
    const usize curY = (index / dimX) % dimY;
    const usize curZ = index / (dimX * dimY);

    // Clip the symmetric kernel at image boundaries.
    const int64 startX = std::max(static_cast<int64>(0), static_cast<int64>(curX) - kernelNumVoxels[0]);
    const int64 startY = std::max(static_cast<int64>(0), static_cast<int64>(curY) - kernelNumVoxels[1]);
    const int64 startZ = std::max(static_cast<int64>(0), static_cast<int64>(curZ) - kernelNumVoxels[2]);
    const int64 endX = std::min(static_cast<int64>(dimX) - 1, static_cast<int64>(curX) + kernelNumVoxels[0]);
    const int64 endY = std::min(static_cast<int64>(dimY) - 1, static_cast<int64>(curY) + kernelNumVoxels[1]);
    const int64 endZ = std::min(static_cast<int64>(dimZ) - 1, static_cast<int64>(curZ) + kernelNumVoxels[2]);

    for(int64 gz = startZ; gz <= endZ; gz++)
    {
      for(int64 gy = startY; gy <= endY; gy++)
      {
        for(int64 gx = startX; gx <= endX; gx++)
        {
          const auto kx = static_cast<usize>(gx - static_cast<int64>(curX) + kernelNumVoxels[0]);
          const auto ky = static_cast<usize>(gy - static_cast<int64>(curY) + kernelNumVoxels[1]);
          const auto kz = static_cast<usize>(gz - static_cast<int64>(curZ) + kernelNumVoxels[2]);
          const usize kernelIdx = kz * kDimY * kDimX + ky * kDimX + kx;

          const float32 weight = kernel[kernelIdx];
          const usize voxelIdx = static_cast<usize>(gz) * dimX * dimY + static_cast<usize>(gy) * dimX + static_cast<usize>(gx);

          if(weight != 0.0f)
          {
            const auto w = static_cast<float64>(weight);
            for(usize a = 0; a < numInterpArrays; a++)
            {
              const float64 sourceVal = interpSourceData[a][i];
              const float64 weightedVal = w * sourceVal;

              Result<VoxelAccumulator> accumulatorResult = interpAccum.read(a, voxelIdx, m_ShouldCancel);
              if(accumulatorResult.invalid())
              {
                return ConvertResult(std::move(accumulatorResult));
              }
              VoxelAccumulator accum = accumulatorResult.value();
              if(accum.count == 0)
              {
                accum.min = weightedVal;
                accum.max = weightedVal;
              }
              accum.count++;
              accum.weighted_sum += weightedVal;
              accum.weight_sum += w;
              accum.min = std::min(accum.min, weightedVal);
              accum.max = std::max(accum.max, weightedVal);

              if(needWelford)
              {
                const float64 delta = weightedVal - accum.welford_mean;
                accum.welford_mean += delta / static_cast<float64>(accum.count);
                const float64 delta2 = weightedVal - accum.welford_mean;
                accum.welford_m2 += delta * delta2;
              }
              if(Result<> result = interpAccum.write(a, voxelIdx, accum, m_ShouldCancel); result.invalid())
              {
                return result;
              }
            }
          }

          // Copy-mode arrays use unweighted point counts in every kernel voxel.
          for(usize a = 0; a < numCopyArrays; a++)
          {
            const float64 sourceVal = copySourceData[a][i];
            Result<CopyAccumulator> accumulatorResult = copyAccum.read(a, voxelIdx, m_ShouldCancel);
            if(accumulatorResult.invalid())
            {
              return ConvertResult(std::move(accumulatorResult));
            }
            CopyAccumulator accumulator = accumulatorResult.value();
            accumulator.weighted_sum += sourceVal;
            accumulator.weight_sum += 1.0;
            if(Result<> result = copyAccum.write(a, voxelIdx, accumulator, m_ShouldCancel); result.invalid())
            {
              return result;
            }
          }
        }
      }
    }
  }

  progressThrottle.updatePercent(numVerts);
  m_MessageHandler.sendInfoMessage("Writing interpolated results");
  if(Result<> result = interpAccum.flush(m_ShouldCancel); result.invalid())
  {
    return result;
  }
  if(Result<> result = copyAccum.flush(m_ShouldCancel); result.invalid())
  {
    return result;
  }

  for(usize a = 0; a < numInterpArrays; a++)
  {
    const std::string& arrayName = interpSourceArrays[a]->getName();

    auto& interpOutput = m_DataStructure.getDataRefAs<Float64ArrayType>(interpolatedGroupPath.createChildPath(arrayName));
    if(Result<> result = WriteAccumulatorOutput(
           interpOutput.getDataStoreRef(), interpAccum, a, numVoxels,
           [](const VoxelAccumulator& accumulator) { return accumulator.weight_sum > 0.0 ? accumulator.weighted_sum / accumulator.weight_sum : 0.0; }, m_ShouldCancel);
       result.invalid())
    {
      return result;
    }

    if(m_InputValues->find_length)
    {
      auto& lengthOutput = m_DataStructure.getDataRefAs<UInt64ArrayType>(interpolatedGroupPath.createChildPath(arrayName + m_InputValues->length_suffix));
      if(Result<> result = WriteAccumulatorOutput(
             lengthOutput.getDataStoreRef(), interpAccum, a, numVoxels, [](const VoxelAccumulator& accumulator) { return accumulator.count; }, m_ShouldCancel);
         result.invalid())
      {
        return result;
      }
    }
    if(m_InputValues->find_min)
    {
      auto& minOutput = m_DataStructure.getDataRefAs<Float32ArrayType>(interpolatedGroupPath.createChildPath(arrayName + m_InputValues->min_suffix));
      if(Result<> result = WriteAccumulatorOutput(
             minOutput.getDataStoreRef(), interpAccum, a, numVoxels, [](const VoxelAccumulator& accumulator) { return accumulator.count > 0 ? accumulator.min : 0.0; }, m_ShouldCancel);
         result.invalid())
      {
        return result;
      }
    }
    if(m_InputValues->find_max)
    {
      auto& maxOutput = m_DataStructure.getDataRefAs<Float32ArrayType>(interpolatedGroupPath.createChildPath(arrayName + m_InputValues->max_suffix));
      if(Result<> result = WriteAccumulatorOutput(
             maxOutput.getDataStoreRef(), interpAccum, a, numVoxels, [](const VoxelAccumulator& accumulator) { return accumulator.count > 0 ? accumulator.max : 0.0; }, m_ShouldCancel);
         result.invalid())
      {
        return result;
      }
    }
    if(m_InputValues->find_mean)
    {
      auto& meanOutput = m_DataStructure.getDataRefAs<Float32ArrayType>(interpolatedGroupPath.createChildPath(arrayName + m_InputValues->mean_suffix));
      if(Result<> result = WriteAccumulatorOutput(
             meanOutput.getDataStoreRef(), interpAccum, a, numVoxels,
             [](const VoxelAccumulator& accumulator) { return accumulator.count > 0 ? accumulator.weighted_sum / static_cast<float64>(accumulator.count) : 0.0; }, m_ShouldCancel);
         result.invalid())
      {
        return result;
      }
    }
    if(m_InputValues->find_std_deviation)
    {
      auto& stdDevOutput = m_DataStructure.getDataRefAs<Float32ArrayType>(interpolatedGroupPath.createChildPath(arrayName + m_InputValues->std_deviation_suffix));
      if(Result<> result = WriteAccumulatorOutput(
             stdDevOutput.getDataStoreRef(), interpAccum, a, numVoxels,
             [](const VoxelAccumulator& accumulator) { return accumulator.count > 0 ? std::sqrt(accumulator.welford_m2 / static_cast<float64>(accumulator.count)) : 0.0; }, m_ShouldCancel);
         result.invalid())
      {
        return result;
      }
    }
    if(m_InputValues->find_summation)
    {
      auto& sumOutput = m_DataStructure.getDataRefAs<Float32ArrayType>(interpolatedGroupPath.createChildPath(arrayName + m_InputValues->summation_suffix));
      if(Result<> result = WriteAccumulatorOutput(
             sumOutput.getDataStoreRef(), interpAccum, a, numVoxels, [](const VoxelAccumulator& accumulator) { return accumulator.weighted_sum; }, m_ShouldCancel);
         result.invalid())
      {
        return result;
      }
    }
  }

  for(usize a = 0; a < numCopyArrays; a++)
  {
    auto* outputArrayPtr = m_DataStructure.getDataAs<IDataArray>(interpolatedGroupPath.createChildPath(copySourceArrays[a]->getName()));
    if(Result<> result = ExecuteDataFunction(WriteWeightedAverageFunctor{}, outputArrayPtr->getDataType(), outputArrayPtr, copyAccum, a, numVoxels, m_ShouldCancel); result.invalid())
    {
      return result;
    }
  }

  return {};
}

// -----------------------------------------------------------------------------
float32 InterpolatePointCloudToRegularGrid::ComputeSquaredKernelOffset(int64 offset)
{
  return static_cast<float32>(static_cast<float64>(offset) * static_cast<float64>(offset));
}

// -----------------------------------------------------------------------------
Result<InterpolationKernelLayout> InterpolatePointCloudToRegularGrid::ComputeKernelLayout(const ImageGeom& image, const InterpolatePointCloudToRegularGridInputValues& inputValues)
{
  InterpolationKernelLayout layout;
  const auto spacing = image.getSpacing();
  for(usize axis = 0; axis < 3; ++axis)
  {
    if(std::isfinite(spacing[axis]) && spacing[axis] <= 0)
    {
      return MakeErrorResult<InterpolationKernelLayout>(k_InvalidImageSpacing,
                                                        fmt::format("Interpolated Image Geometry '{}' has invalid spacing on the {} axis ({}). Correct the image spacing to a positive value.",
                                                                    inputValues.image_geom_path.toString(), "XYZ"[axis], spacing[axis]));
    }
    const float32 radius = inputValues.kernel_size[axis] < spacing[axis] ? 0.0F : std::ceil((inputValues.kernel_size[axis] / spacing[axis]) * 0.5F);
    const float64 exclusiveBound = std::ldexp(1.0, 62);
    if(!std::isfinite(radius) || radius < 0 || static_cast<float64>(radius) >= exclusiveBound)
    {
      return MakeErrorResult<InterpolationKernelLayout>(
          k_KernelRadiusRepresentation, fmt::format("Kernel Size ({}) {} gives an invalid radius ({}) for Image Geometry '{}' with spacing {}. Reduce Kernel Size or check the image spacing.",
                                                    "XYZ"[axis], inputValues.kernel_size[axis], radius, inputValues.image_geom_path.toString(), spacing[axis]));
    }
    layout.radii[axis] = static_cast<int64>(radius);
    const uint64 width = 2 * static_cast<uint64>(layout.radii[axis]) + 1;
    if(width > std::numeric_limits<usize>::max())
    {
      return MakeErrorResult<InterpolationKernelLayout>(
          k_KernelWidthTooLarge, fmt::format("Kernel Size ({}) {} gives a width of {} cells. Reduce Kernel Size on this axis.", "XYZ"[axis], inputValues.kernel_size[axis], width));
    }
    layout.dimensions[axis] = static_cast<usize>(width);
  }
  for(usize axis = 0; axis < 3; ++axis)
  {
    if(layout.dimensions[axis] > std::numeric_limits<usize>::max() / layout.element_count)
    {
      return MakeErrorResult<InterpolationKernelLayout>(k_KernelProductRepresentation,
                                                        fmt::format("Kernel Size for Image Geometry '{}' would use too many kernel cells (X={}, Y={}, Z={}). Reduce Kernel Size.",
                                                                    inputValues.image_geom_path.toString(), layout.dimensions[0], layout.dimensions[1], layout.dimensions[2]));
    }
    layout.element_count *= layout.dimensions[axis];
  }
  if(layout.element_count > std::numeric_limits<usize>::max() / sizeof(float32))
  {
    return MakeErrorResult<InterpolationKernelLayout>(k_KernelStorageRepresentation,
                                                      fmt::format("Kernel Size for Image Geometry '{}' would use too much memory for the kernel ({} cells at {} bytes each). Reduce Kernel Size.",
                                                                  inputValues.image_geom_path.toString(), layout.element_count, sizeof(float32)));
  }
  const usize containerLimit = std::vector<float32>{}.max_size();
  if(layout.element_count > containerLimit)
  {
    return MakeErrorResult<InterpolationKernelLayout>(k_KernelContainerTooLarge, fmt::format("Kernel Size for Image Geometry '{}' would use {} kernel cells. The maximum is {}. Reduce Kernel Size.",
                                                                                             inputValues.image_geom_path.toString(), layout.element_count, containerLimit));
  }
  return {layout};
}
