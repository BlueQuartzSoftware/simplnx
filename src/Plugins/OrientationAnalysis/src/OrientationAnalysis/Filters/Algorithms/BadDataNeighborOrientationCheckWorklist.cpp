#include "BadDataNeighborOrientationCheckWorklist.hpp"

#include "BadDataNeighborOrientationCheck.hpp"

#include "simplnx/Common/Numbers.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/MaskCompareUtilities.hpp"
#include "simplnx/Utilities/NeighborUtilities.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <EbsdLib/LaueOps/LaueOps.h>

#include <deque>

using namespace nx::core;

// -----------------------------------------------------------------------------
BadDataNeighborOrientationCheckWorklist::BadDataNeighborOrientationCheckWorklist(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                                                 const BadDataNeighborOrientationCheckInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
Result<> BadDataNeighborOrientationCheckWorklist::operator()()
{
  // Double-precision pi keeps the strict comparison aligned with boundary-exact analytical fixtures.
  const double misorientationTolerance = static_cast<double>(m_InputValues->misorientation_tolerance) * numbers::k_PiV<double> / 180.0;

  const auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->image_geom_path);
  SizeVec3Type udims = imageGeom.getDimensions();
  const auto& cellPhases = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->cell_phases_array_path);
  const auto& quats = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->quats_array_path);
  const auto& crystalStructures = m_DataStructure.getDataRefAs<UInt32ArrayType>(m_InputValues->crystal_structures_array_path);
  auto totalPointsResult = ResolveTupleCount(quats.getNumberOfTuples(), quats.getName());
  if(totalPointsResult.invalid())
  {
    return ConvertResult(std::move(totalPointsResult));
  }
  const usize totalPoints = totalPointsResult.value();
  auto numCrystalStructuresResult = ResolveTupleCount(crystalStructures.getNumberOfTuples(), crystalStructures.getName());
  if(numCrystalStructuresResult.invalid())
  {
    return ConvertResult(std::move(numCrystalStructuresResult));
  }
  const usize numCrystalStructures = numCrystalStructuresResult.value();

  std::unique_ptr<mask_compare_utilities::MaskCompare> maskCompare;
  try
  {
    maskCompare = mask_compare_utilities::InstantiateMaskCompare(m_DataStructure, m_InputValues->mask_array_path);
  } catch(const std::out_of_range& exception)
  {
    // Direct callers can bypass preflight, so mask type errors return a Result.
    return MakeErrorResult(-54900,
                           fmt::format("Mask Array at '{}' could not be loaded; expected Bool or UInt8 backing. Underlying error: {}", m_InputValues->mask_array_path.toString(), exception.what()));
  }

  std::array<int64, 3> dims = {
      static_cast<int64>(udims[0]),
      static_cast<int64>(udims[1]),
      static_cast<int64>(udims[2]),
  };

  const int64 xyStride = dims[0] * dims[1];

  // The Image3D offsets retain six positions; runtime bounds checks omit Z neighbors for one-slice geometries.
  constexpr FaceNeighborType k_NumFaceNeighbors = VoxelNeighbors<Image3DType>::k_FaceNeighborCount;
  const std::array<int64, k_NumFaceNeighbors> neighborVoxelIndexOffsets = InitializeFaceNeighborOffsets(dims);
  constexpr std::array<FaceNeighborType, k_NumFaceNeighbors> k_FaceNeighborInternalIdx = InitializeFaceNeighborInternalIdx();

  const std::vector<ebsdlib::LaueOps::Pointer> orientationOps = ebsdlib::LaueOps::GetAllOrientationOps();

  // Validate indexes before orientationOps access. UnknownCrystalStructure remains a supported sentinel.
  const usize numOrientationOps = orientationOps.size();
  for(usize i = 0; i < crystalStructures.getSize(); ++i)
  {
    if(crystalStructures[i] >= numOrientationOps && crystalStructures[i] != ebsdlib::CrystalStructure::UnknownCrystalStructure)
    {
      return MakeErrorResult(
          -54901, fmt::format("Crystal structure at ensemble index {} has value {}, which is not a valid Laue-group index. Valid range is [0, {}).", i, crystalStructures[i], numOrientationOps));
    }
  }

  // The count array uses four bytes per voxel and retains cascade state separately from the mask.
  std::vector<int32> neighborCount(totalPoints, 0);

  const IFilter::MessageHandler& messageHandler = m_MessageHandler;
  ThrottledMessageHandler progressThrottle(messageHandler);

  constexpr usize k_ProgressStride = 4096;
  m_MessageHandler.sendInfoMessage("Initializing Matching Neighbor Counts");
  progressThrottle.reset(totalPoints, "Initializing Matching Neighbor Counts");

  // Initialize matching-neighbor counts before worklist propagation.
  for(usize voxelIndex = 0; voxelIndex < totalPoints; voxelIndex++)
  {
    if(voxelIndex % k_ProgressStride == 0)
    {
      if(m_ShouldCancel)
      {
        return {};
      }
      progressThrottle.updatePercent(voxelIndex);
    }
    if(!maskCompare->isTrue(voxelIndex))
    {
      ebsdlib::QuatD quat1(quats[voxelIndex * 4], quats[voxelIndex * 4 + 1], quats[voxelIndex * 4 + 2], quats[voxelIndex * 4 + 3]);
      quat1.positiveOrientation();
      const int32 currentPhaseIdx = cellPhases[voxelIndex];
      if(currentPhaseIdx <= 0)
      {
        continue;
      }
      if(static_cast<usize>(currentPhaseIdx) >= numCrystalStructures)
      {
        return MakeErrorResult(-54902, fmt::format("Cell Phases array '{}' has value {} at voxel index {}, but Crystal Structures array '{}' has {} tuples. Valid Phase indices are in [0, {}).",
                                                   m_InputValues->cell_phases_array_path.toString(), currentPhaseIdx, voxelIndex, m_InputValues->crystal_structures_array_path.toString(),
                                                   numCrystalStructures, numCrystalStructures));
      }
      const uint32 currentLaueIndex = crystalStructures[currentPhaseIdx];
      // UnknownCrystalStructure has no LaueOps entry and cannot participate in a match.
      if(currentLaueIndex >= numOrientationOps)
      {
        continue;
      }

      const int64 xIdx = static_cast<int64>(voxelIndex) % dims[0];
      const int64 yIdx = (static_cast<int64>(voxelIndex) / dims[0]) % dims[1];
      const int64 zIdx = static_cast<int64>(voxelIndex) / xyStride;

      const std::array<bool, k_NumFaceNeighbors> isValidFaceNeighbor = ComputeValidFaceNeighbors(xIdx, yIdx, zIdx, dims);
      for(const auto& faceIndex : k_FaceNeighborInternalIdx)
      {
        if(!isValidFaceNeighbor[faceIndex])
        {
          continue;
        }
        const int64 neighborPoint = static_cast<int64>(voxelIndex) + neighborVoxelIndexOffsets[faceIndex];

        if(maskCompare->isTrue(neighborPoint))
        {
          if(cellPhases[voxelIndex] == cellPhases[neighborPoint] && cellPhases[voxelIndex] > 0)
          {
            ebsdlib::QuatD quat2(quats[neighborPoint * 4], quats[neighborPoint * 4 + 1], quats[neighborPoint * 4 + 2], quats[neighborPoint * 4 + 3]);
            quat2.positiveOrientation();
            ebsdlib::AxisAngleDType axisAngle = orientationOps[currentLaueIndex]->calculateMisorientation(quat1, quat2);
            if(axisAngle[3] < misorientationTolerance)
            {
              neighborCount[voxelIndex]++;
            }
          }
        }
      }
    }
  }

  progressThrottle.updatePercent(totalPoints);
  progressThrottle.flush();

  // Descend from six face neighbors to the requested count. One-slice geometries cannot meet the top levels.
  constexpr int32 k_StartLevel = static_cast<int32>(k_NumFaceNeighbors);
  const int32 totalLevels = k_StartLevel - m_InputValues->number_of_neighbors + 1;
  const usize levelTotal = totalLevels > 0 ? static_cast<usize>(totalLevels) : 0;
  m_MessageHandler.sendProgressCount("Propagating Levels", 0, levelTotal);

  for(int32 currentLevel = k_StartLevel; currentLevel >= m_InputValues->number_of_neighbors; currentLevel--)
  {
    if(m_ShouldCancel)
    {
      return {};
    }

    std::deque<usize> worklist;
    for(usize voxelIndex = 0; voxelIndex < totalPoints; voxelIndex++)
    {
      if(voxelIndex % k_ProgressStride == 0 && m_ShouldCancel)
      {
        return {};
      }
      if(neighborCount[voxelIndex] >= currentLevel && !maskCompare->isTrue(voxelIndex))
      {
        worklist.push_back(voxelIndex);
      }
    }

    usize processedEntries = 0;
    while(!worklist.empty())
    {
      if(processedEntries++ % k_ProgressStride == 0 && m_ShouldCancel)
      {
        return {};
      }
      const usize voxelIndex = worklist.front();
      worklist.pop_front();

      // Duplicate queue entries and prior flips cannot cause a second mask update.
      if(maskCompare->isTrue(voxelIndex) || neighborCount[voxelIndex] < currentLevel)
      {
        continue;
      }

      maskCompare->setValue(voxelIndex, true);

      ebsdlib::QuatD quat1(quats[voxelIndex * 4], quats[voxelIndex * 4 + 1], quats[voxelIndex * 4 + 2], quats[voxelIndex * 4 + 3]);
      quat1.positiveOrientation();
      const int32 currentPhaseIdx = cellPhases[voxelIndex];
      if(currentPhaseIdx <= 0)
      {
        continue;
      }
      if(static_cast<usize>(currentPhaseIdx) >= numCrystalStructures)
      {
        return MakeErrorResult(-54902, fmt::format("Cell Phases array '{}' has value {} at voxel index {}, but Crystal Structures array '{}' has {} tuples. Valid Phase indices are in [0, {}).",
                                                   m_InputValues->cell_phases_array_path.toString(), currentPhaseIdx, voxelIndex, m_InputValues->crystal_structures_array_path.toString(),
                                                   numCrystalStructures, numCrystalStructures));
      }
      const uint32 currentLaueIndex = crystalStructures[currentPhaseIdx];
      // UnknownCrystalStructure has no LaueOps entry and cannot update neighbors.
      if(currentLaueIndex >= numOrientationOps)
      {
        continue;
      }

      const int64 xIdx = static_cast<int64>(voxelIndex) % dims[0];
      const int64 yIdx = (static_cast<int64>(voxelIndex) / dims[0]) % dims[1];
      const int64 zIdx = static_cast<int64>(voxelIndex) / xyStride;

      // A new good voxel can make an adjacent bad voxel eligible for the current level.
      const std::array<bool, k_NumFaceNeighbors> isValidFaceNeighbor = ComputeValidFaceNeighbors(xIdx, yIdx, zIdx, dims);
      for(const auto& faceIndex : k_FaceNeighborInternalIdx)
      {
        if(!isValidFaceNeighbor[faceIndex])
        {
          continue;
        }

        const int64 neighborPoint = static_cast<int64>(voxelIndex) + neighborVoxelIndexOffsets[faceIndex];

        if(!maskCompare->isTrue(neighborPoint))
        {
          if(cellPhases[voxelIndex] == cellPhases[neighborPoint] && cellPhases[voxelIndex] > 0)
          {
            ebsdlib::QuatD quat2(quats[neighborPoint * 4], quats[neighborPoint * 4 + 1], quats[neighborPoint * 4 + 2], quats[neighborPoint * 4 + 3]);
            quat2.positiveOrientation();
            // Keep quaternion order because misorientation calculation is directional.
            ebsdlib::AxisAngleDType axisAngle = orientationOps[currentLaueIndex]->calculateMisorientation(quat1, quat2);
            if(axisAngle[3] < misorientationTolerance)
            {
              neighborCount[neighborPoint]++;
              if(neighborCount[neighborPoint] >= currentLevel)
              {
                worklist.push_back(static_cast<usize>(neighborPoint));
              }
            }
          }
        }
      }
    }
    m_MessageHandler.sendProgressCount("Propagating Levels", static_cast<usize>(k_StartLevel - currentLevel) + 1, levelTotal);
  }

  return {};
}
