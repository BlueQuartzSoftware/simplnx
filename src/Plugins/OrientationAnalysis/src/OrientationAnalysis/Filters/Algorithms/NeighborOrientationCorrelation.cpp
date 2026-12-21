#include "NeighborOrientationCorrelation.hpp"

#include "simplnx/Common/Numbers.hpp"
#include "simplnx/DataStructure/BaseGroup.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/IArray.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/DataStructure/INeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Utilities/NeighborUtilities.hpp"
#include "simplnx/Utilities/SliceBufferedTransfer.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <EbsdLib/LaueOps/LaueOps.h>

#include <algorithm>
#include <memory>
#include <set>
#include <vector>

using namespace nx::core;

namespace
{
void CopyArrayTuple(IArray& array, usize from, usize to)
{
  if(auto* dataArrayPtr = dynamic_cast<IDataArray*>(&array); dataArrayPtr != nullptr)
  {
    dataArrayPtr->copyTuple(from, to);
  }
  else if(auto* neighborListPtr = dynamic_cast<INeighborList*>(&array); neighborListPtr != nullptr)
  {
    neighborListPtr->copyTuple(from, to);
  }
  else if(auto* stringArrayPtr = dynamic_cast<StringArray*>(&array); stringArrayPtr != nullptr)
  {
    (*stringArrayPtr)[to] = (*stringArrayPtr)[from];
  }
}

std::vector<std::shared_ptr<IArray>> GenerateTransferArrayList(const DataStructure& dataStructure, const DataPath& referencePath, const std::vector<DataPath>& ignoredDataPaths)
{
  std::vector<std::shared_ptr<IArray>> arrays;
  const DataPath parentPath = referencePath.getParent();
  const auto& parentGroup = dataStructure.getDataRefAs<BaseGroup>(parentPath);
  const std::set<std::shared_ptr<IArray>> childArrays = parentGroup.findAllChildrenOfType<IArray>();
  for(const auto& childArray : childArrays)
  {
    DataPath childArrayPath;
    for(const auto& childDataPath : childArray->getDataPaths())
    {
      if(parentPath == childDataPath.getParent())
      {
        childArrayPath = childDataPath;
      }
    }
    if(std::ranges::find(ignoredDataPaths, childArrayPath) == ignoredDataPaths.cend())
    {
      arrays.push_back(childArray);
    }
  }
  return arrays;
}
} // namespace

// -----------------------------------------------------------------------------
NeighborOrientationCorrelation::NeighborOrientationCorrelation(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                               NeighborOrientationCorrelationInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
, m_Throttle(m_MessageHandler)
{
}

// -----------------------------------------------------------------------------
NeighborOrientationCorrelation::~NeighborOrientationCorrelation() noexcept = default;

// -----------------------------------------------------------------------------
Result<> NeighborOrientationCorrelation::operator()()
{
  const std::vector<ebsdlib::LaueOps::Pointer> orientationOps = ebsdlib::LaueOps::GetAllOrientationOps();

  auto& confidenceIndexArrayRef = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->confidence_index_array_path);
  auto& cellPhasesArrayRef = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->cell_phases_array_path);
  auto& quatsArrayRef = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->quats_array_path);
  const auto& crystalStructuresArrayRef = m_DataStructure.getDataRefAs<UInt32ArrayType>(m_InputValues->crystal_structures_array_path);

  // Cache ensemble-level arrays locally to avoid per-element virtual dispatch in hot loops
  const auto& crystalStructuresStoreRef = crystalStructuresArrayRef.getDataStoreRef();
  auto numCrystalStructuresResult = ResolveTupleCount(crystalStructuresStoreRef.getNumberOfTuples(), "crystal structures");
  if(numCrystalStructuresResult.invalid())
  {
    return ConvertResult(std::move(numCrystalStructuresResult));
  }
  const usize numCrystalStructures = numCrystalStructuresResult.value();
  std::vector<uint32> crystalStructuresCache(numCrystalStructures);
  if(Result<> ioResult = crystalStructuresStoreRef.copyIntoBuffer(0, nonstd::span<uint32>(crystalStructuresCache.data(), numCrystalStructures)); ioResult.invalid())
  {
    return ConvertResult(std::move(ioResult));
  }

  const auto& confidenceIndexStoreRef = confidenceIndexArrayRef.getDataStoreRef();
  const auto& cellPhasesStoreRef = cellPhasesArrayRef.getDataStoreRef();
  const auto& quatsStoreRef = quatsArrayRef.getDataStoreRef();

  auto totalVoxelsResult = ResolveTupleCount(confidenceIndexArrayRef.getNumberOfTuples(), confidenceIndexArrayRef.getName());
  if(totalVoxelsResult.invalid())
  {
    return ConvertResult(std::move(totalVoxelsResult));
  }
  const usize totalVoxels = totalVoxelsResult.value();

  float32 misorientationToleranceR = m_InputValues->misorientation_tolerance * numbers::k_PiV<float32> / 180.0f;

  const auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->image_geom_path);
  SizeVec3Type udims = imageGeom.getDimensions();

  std::array<int64, 3> dims = {
      static_cast<int64>(udims[0]),
      static_cast<int64>(udims[1]),
      static_cast<int64>(udims[2]),
  };

  constexpr FaceNeighborType k_NumFaceNeighbors = VoxelNeighbors<Image3DType>::k_FaceNeighborCount;
  const std::array<int64, k_NumFaceNeighbors> neighborVoxelIndexOffsets = InitializeFaceNeighborOffsets(dims);

  std::array<int32, k_NumFaceNeighbors> neighborSimCount = {};
  const int32 startLevel = 6;

  auto& progressThrottle = m_Throttle;

  // Z-slice buffering: read 3 adjacent Z-slices of the most-accessed arrays
  // into local memory to eliminate OOC chunk thrashing. The algorithm accesses
  // each voxel's 6 face neighbors, requiring data from z-1, z, and z+1 slices.
  // By buffering these slices, all neighbor lookups become local memory reads.
  const usize sliceSize = static_cast<usize>(dims[0]) * static_cast<usize>(dims[1]);

  // Rolling window: slot 0 = z-1, slot 1 = z (current), slot 2 = z+1
  std::array<std::vector<float32>, 3> quatSlices;
  std::array<std::vector<int32>, 3> phaseSlices;
  std::vector<float32> ciSlice(sliceSize);

  for(auto& qs : quatSlices)
  {
    qs.resize(sliceSize * 4);
  }
  for(auto& ps : phaseSlices)
  {
    ps.resize(sliceSize);
  }

  // Bulk-read a Z-slice using copyIntoBuffer for OOC efficiency
  auto readQuatSlice = [&](int64 z, usize slot) -> Result<> {
    const usize zOffset = static_cast<usize>(z) * sliceSize * 4;
    return quatsStoreRef.copyIntoBuffer(zOffset, nonstd::span<float32>(quatSlices[slot].data(), sliceSize * 4));
  };

  auto readPhaseSlice = [&](int64 z, usize slot) -> Result<> {
    const usize zOffset = static_cast<usize>(z) * sliceSize;
    return cellPhasesStoreRef.copyIntoBuffer(zOffset, nonstd::span<int32>(phaseSlices[slot].data(), sliceSize));
  };

  auto readCISlice = [&](int64 z) -> Result<> {
    const usize zOffset = static_cast<usize>(z) * sliceSize;
    return confidenceIndexStoreRef.copyIntoBuffer(zOffset, nonstd::span<float32>(ciSlice.data(), sliceSize));
  };

  // Per-slice best neighbor marks (replaces O(totalPoints) bestNeighbor array)
  std::vector<int64> sliceBestNeighbor(sliceSize, -1);
  const usize dimZ = static_cast<usize>(dims[2]);
  const std::vector<std::shared_ptr<IArray>> voxelArrays = GenerateTransferArrayList(m_DataStructure, m_InputValues->confidence_index_array_path, m_InputValues->ignored_data_array_paths);

  for(int32 currentLevel = startLevel; currentLevel > m_InputValues->level; currentLevel--)
  {
    usize processedVoxels = 0;
    const std::string progressLabel = fmt::format("Processing Level {}/{}", (startLevel - currentLevel) + 1, startLevel - m_InputValues->level);
    progressThrottle.reset(totalVoxels, progressLabel);

    // Initialize rolling window: load z=0 into slot 1, z=1 into slot 2
    if(Result<> ioResult = readQuatSlice(0, 1); ioResult.invalid())
    {
      return ConvertResult(std::move(ioResult));
    }
    if(Result<> ioResult = readPhaseSlice(0, 1); ioResult.invalid())
    {
      return ConvertResult(std::move(ioResult));
    }
    if(dims[2] > 1)
    {
      if(Result<> ioResult = readQuatSlice(1, 2); ioResult.invalid())
      {
        return ConvertResult(std::move(ioResult));
      }
      if(Result<> ioResult = readPhaseSlice(1, 2); ioResult.invalid())
      {
        return ConvertResult(std::move(ioResult));
      }
    }

    for(int64 zIdx = 0; zIdx < dims[2] && !m_ShouldCancel; zIdx++)
    {
      // Advance rolling window for z > 0
      if(zIdx > 0)
      {
        std::swap(quatSlices[0], quatSlices[1]);
        std::swap(quatSlices[1], quatSlices[2]);
        std::swap(phaseSlices[0], phaseSlices[1]);
        std::swap(phaseSlices[1], phaseSlices[2]);
        if(zIdx + 1 < dims[2])
        {
          if(Result<> ioResult = readQuatSlice(zIdx + 1, 2); ioResult.invalid())
          {
            return ConvertResult(std::move(ioResult));
          }
          if(Result<> ioResult = readPhaseSlice(zIdx + 1, 2); ioResult.invalid())
          {
            return ConvertResult(std::move(ioResult));
          }
        }
      }

      if(Result<> ioResult = readCISlice(zIdx); ioResult.invalid())
      {
        return ConvertResult(std::move(ioResult));
      }

      for(int64 yIdx = 0; yIdx < dims[1]; yIdx++)
      {
        for(int64 xIdx = 0; xIdx < dims[0]; xIdx++)
        {
          int64 voxelIndex = xIdx + yIdx * dims[0] + zIdx * static_cast<int64>(sliceSize);
          usize inSlice = static_cast<usize>(yIdx * dims[0] + xIdx);

          if(processedVoxels % 10000 == 0)
          {
            progressThrottle.updatePercent(processedVoxels);
          }

          if(ciSlice[inSlice] < m_InputValues->min_confidence)
          {
            const std::array<bool, k_NumFaceNeighbors> isValidFaceNeighbor = ComputeValidFaceNeighbors(xIdx, yIdx, zIdx, dims);

            // Local slots map the six face neighbors to three Z-slice buffers.
            constexpr std::array<usize, k_NumFaceNeighbors> k_NeighborSlot = {0, 1, 1, 1, 1, 2};
            const std::array<int64, k_NumFaceNeighbors> neighborBufX = {xIdx, xIdx, xIdx - 1, xIdx + 1, xIdx, xIdx};
            const std::array<int64, k_NumFaceNeighbors> neighborBufY = {yIdx, yIdx - 1, yIdx, yIdx, yIdx + 1, yIdx};

            std::array<ebsdlib::QuatD, k_NumFaceNeighbors> nQuats{};
            std::array<int32, k_NumFaceNeighbors> nPhases = {};

            for(usize f = 0; f < k_NumFaceNeighbors; f++)
            {
              if(isValidFaceNeighbor[f])
              {
                usize nIdx = static_cast<usize>(neighborBufY[f] * dims[0] + neighborBufX[f]);
                usize nIdx4 = nIdx * 4;
                nPhases[f] = phaseSlices[k_NeighborSlot[f]][nIdx];
                nQuats[f] =
                    ebsdlib::QuatD(quatSlices[k_NeighborSlot[f]][nIdx4], quatSlices[k_NeighborSlot[f]][nIdx4 + 1], quatSlices[k_NeighborSlot[f]][nIdx4 + 2], quatSlices[k_NeighborSlot[f]][nIdx4 + 3]);
              }
            }

            // Compute neighbor-neighbor similarity counts
            neighborSimCount.fill(0);

            for(usize faceIndexJ = 0; faceIndexJ < k_NumFaceNeighbors; faceIndexJ++)
            {
              if(!isValidFaceNeighbor[faceIndexJ])
              {
                continue;
              }

              for(usize faceIndexK = faceIndexJ + 1; faceIndexK < k_NumFaceNeighbors; faceIndexK++)
              {
                if(!isValidFaceNeighbor[faceIndexK])
                {
                  continue;
                }

                if(nPhases[faceIndexK] == nPhases[faceIndexJ] && nPhases[faceIndexK] > 0)
                {
                  const int32 currentPhaseIdx = nPhases[faceIndexK];
                  if(static_cast<usize>(currentPhaseIdx) >= numCrystalStructures)
                  {
                    return MakeErrorResult(
                        -580096,
                        fmt::format(
                            "Cell Phases array '{}' has value {} at neighbor voxel index {}, but Crystal Structures array '{}' contains {} tuples. Valid positive Phase indices are in [1, {}).",
                            m_InputValues->cell_phases_array_path.toString(), currentPhaseIdx, voxelIndex + neighborVoxelIndexOffsets[faceIndexK],
                            m_InputValues->crystal_structures_array_path.toString(), numCrystalStructures, numCrystalStructures));
                  }
                  const uint32 currentLaueIndex = crystalStructuresCache[currentPhaseIdx];
                  if(currentLaueIndex >= orientationOps.size())
                  {
                    return MakeErrorResult(-580097,
                                           fmt::format("Crystal Structures array '{}' has value {} at Phase index {}, but only {} Laue operations are available. Valid Laue indices are in [0, {}).",
                                                       m_InputValues->crystal_structures_array_path.toString(), currentLaueIndex, currentPhaseIdx, orientationOps.size(), orientationOps.size()));
                  }
                  ebsdlib::AxisAngleDType axisAngle = orientationOps[currentLaueIndex]->calculateMisorientation(nQuats[faceIndexK], nQuats[faceIndexJ]);
                  if(axisAngle[3] < misorientationToleranceR)
                  {
                    neighborSimCount[faceIndexJ]++;
                    neighborSimCount[faceIndexK]++;
                  }
                }
              }
            }

            // Keep the highest similarity count. Ties resolve to the last neighbor in
            // scan order, matching the V&V oracle and the legacy fully-tied behavior.
            int32 best = 0;
            for(usize faceIndex = 0; faceIndex < k_NumFaceNeighbors; faceIndex++)
            {
              if(!isValidFaceNeighbor[faceIndex])
              {
                continue;
              }

              if(neighborSimCount[faceIndex] > 0 && neighborSimCount[faceIndex] >= best)
              {
                best = neighborSimCount[faceIndex];
                sliceBestNeighbor[inSlice] = voxelIndex + neighborVoxelIndexOffsets[faceIndex];
              }
            }
          }

          processedVoxels++;
        }
      }

      // Transfer this Z-slice immediately (bestNeighbor only marks the current voxel)
      for(const auto& arrayPtr : voxelArrays)
      {
        if(auto* dataArrayPtr = dynamic_cast<IDataArray*>(arrayPtr.get()); dataArrayPtr != nullptr)
        {
          if(Result<> transferResult = SliceBufferedTransferOneZ(*dataArrayPtr, sliceBestNeighbor, sliceSize, static_cast<usize>(zIdx), dimZ); transferResult.invalid())
          {
            return ConvertResult(std::move(transferResult));
          }
          continue;
        }

        const usize sliceOffset = static_cast<usize>(zIdx) * sliceSize;
        for(usize inSlice = 0; inSlice < sliceSize; inSlice++)
        {
          const int64 sourceIndex = sliceBestNeighbor[inSlice];
          if(sourceIndex >= 0)
          {
            CopyArrayTuple(*arrayPtr, static_cast<usize>(sourceIndex), sliceOffset + inSlice);
          }
        }
      }
      std::ranges::fill(sliceBestNeighbor, -1);
    }

    if(m_ShouldCancel)
    {
      return {};
    }
    // Every voxel of this level is processed, so the level ends at 100% instead of the last multiple of 10000.
    progressThrottle.updatePercent(totalVoxels);
    progressThrottle.flush();
  }

  return {};
}
