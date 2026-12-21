#include "GroupMicroTextureRegions.hpp"

#include <cmath>

#include "simplnx/Common/Constants.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/Utilities/Math/GeometryMath.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include "EbsdLib/LaueOps/LaueOps.h"

#include <memory>
#include <random>

using namespace nx::core;

namespace
{
constexpr usize k_CellRemapChunkSize = 65536;
}

// -----------------------------------------------------------------------------
GroupMicroTextureRegions::GroupMicroTextureRegions(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                   GroupMicroTextureRegionsInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
, m_FeaturePhases(m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_phases_array_path))
, m_FeatureParentIds(m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_parent_ids_array_name))
, m_CrystalStructures(m_DataStructure.getDataRefAs<UInt32ArrayType>(m_InputValues->crystal_structures_array_path))
, m_AvgQuats(m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->avg_quats_array_path))
, m_Volumes(m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->volumes_array_path))
{
}

// -----------------------------------------------------------------------------
GroupMicroTextureRegions::~GroupMicroTextureRegions() noexcept = default;

// -----------------------------------------------------------------------------
const std::atomic_bool& GroupMicroTextureRegions::getCancel()
{
  return m_ShouldCancel;
}

// -----------------------------------------------------------------------------
void GroupMicroTextureRegions::randomizeParentIds(usize totalParentIds)
{
  // Shuffle parent IDs in [1, totalParentIds-1] via Fisher-Yates with the same
  // RNG state already seeded by operator(). Parent ID 0 is reserved (unassigned)
  // and is excluded from the shuffle so cells with no parent stay at 0.
  std::vector<int32> shuffle(totalParentIds);
  for(usize i = 0; i < totalParentIds; i++)
  {
    shuffle[i] = static_cast<int32>(i);
  }

  std::uniform_int_distribution<usize> intDist(1, totalParentIds - 1);
  for(usize i = 1; i < totalParentIds; i++)
  {
    usize r = intDist(m_Generator);
    std::swap(shuffle[i], shuffle[r]);
  }

  // Remap feature parent IDs first so cell parent IDs can index through the new mapping
  const usize numFeatures = m_FeatureParentIdsCache.size();
  for(usize f = 0; f < numFeatures; f++)
  {
    const int32 oldId = m_FeatureParentIdsCache[f];
    if(oldId >= 0 && static_cast<usize>(oldId) < totalParentIds)
    {
      m_FeatureParentIdsCache[f] = shuffle[oldId];
    }
  }
}

// -----------------------------------------------------------------------------
Result<> GroupMicroTextureRegions::cacheFeatureData()
{
  auto numFeaturesResult = ResolveTupleCount(m_FeaturePhases.getNumberOfTuples(), m_FeaturePhases.getName());
  if(numFeaturesResult.invalid())
  {
    return ConvertResult(std::move(numFeaturesResult));
  }
  const usize numFeatures = numFeaturesResult.value();
  m_FeaturePhasesCache.resize(numFeatures);
  m_FeatureParentIdsCache.assign(numFeatures, -1);
  m_CrystalStructuresCache.resize(RequireTupleCount(m_CrystalStructures.getNumberOfTuples()));
  m_AvgQuatsCache.resize(m_AvgQuats.getSize());
  m_VolumesCache.resize(RequireTupleCount(m_Volumes.getNumberOfTuples()));

  if(Result<> result = m_FeaturePhases.getDataStoreRef().copyIntoBuffer(0, nonstd::span<int32>(m_FeaturePhasesCache.data(), m_FeaturePhasesCache.size())); result.invalid())
  {
    return result;
  }
  if(Result<> result = m_CrystalStructures.getDataStoreRef().copyIntoBuffer(0, nonstd::span<uint32>(m_CrystalStructuresCache.data(), m_CrystalStructuresCache.size())); result.invalid())
  {
    return result;
  }
  if(Result<> result = m_AvgQuats.getDataStoreRef().copyIntoBuffer(0, nonstd::span<float32>(m_AvgQuatsCache.data(), m_AvgQuatsCache.size())); result.invalid())
  {
    return result;
  }
  return m_Volumes.getDataStoreRef().copyIntoBuffer(0, nonstd::span<float32>(m_VolumesCache.data(), m_VolumesCache.size()));
}

// -----------------------------------------------------------------------------
Result<> GroupMicroTextureRegions::remapCellParentIds()
{
  auto& cellParentIds = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->cell_parent_ids_array_name);
  const auto& featureIds = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_ids_array_path);
  const auto& featureIdsStore = featureIds.getDataStoreRef();
  auto& cellParentIdsStore = cellParentIds.getDataStoreRef();
  auto totalPointsResult = ResolveTupleCount(featureIds.getNumberOfTuples(), featureIds.getName());
  if(totalPointsResult.invalid())
  {
    return ConvertResult(std::move(totalPointsResult));
  }
  const usize totalPoints = totalPointsResult.value();
  auto featureIdsBuffer = std::make_unique<int32[]>(k_CellRemapChunkSize);
  auto cellParentIdsBuffer = std::make_unique<int32[]>(k_CellRemapChunkSize);

  for(usize offset = 0; offset < totalPoints; offset += k_CellRemapChunkSize)
  {
    if(m_ShouldCancel)
    {
      return {};
    }

    const usize count = std::min(k_CellRemapChunkSize, totalPoints - offset);
    if(Result<> result = featureIdsStore.copyIntoBuffer(offset, nonstd::span<int32>(featureIdsBuffer.get(), count)); result.invalid())
    {
      return result;
    }

    for(usize i = 0; i < count; i++)
    {
      cellParentIdsBuffer[i] = m_FeatureParentIdsCache[featureIdsBuffer[i]];
    }

    if(Result<> result = cellParentIdsStore.copyFromBuffer(offset, nonstd::span<const int32>(cellParentIdsBuffer.get(), count)); result.invalid())
    {
      return result;
    }
  }

  return {};
}

// -----------------------------------------------------------------------------
Result<> GroupMicroTextureRegions::execute()
{
  const IFilter::MessageHandler& messageHandler = m_MessageHandler;
  ThrottledMessageHandler progressThrottle(messageHandler);

  NeighborList<int32>& featureNeighborListRef = m_DataStructure.getDataRefAs<NeighborList<int32>>(m_InputValues->contiguous_neighbor_list_array_path);
  NeighborList<int32>* nonContigNeighListPtr = nullptr;
  if(m_InputValues->use_non_contiguous_neighbors)
  {
    nonContigNeighListPtr = m_DataStructure.getDataAs<NeighborList<int32>>(m_InputValues->non_contiguous_neighbor_list_array_path);
    if(nullptr == nonContigNeighListPtr)
    {
      return MakeErrorResult(-99345, "There was an error getting the Non-contiguous neighborlist from the DataStructure");
    }
  }

  std::vector<int32> groupList;
  // Each visited Feature's neighbor lists are copied once. Indexing a NeighborList returns a copy of the
  // whole list, so reading one neighbor at a time costs a full copy per neighbor.
  std::vector<int32> contiguousNeighbors;
  std::vector<int32> nonContiguousNeighbors;

  int32 parentCount = 0;
  int32 featureSeed = 0;

  while(featureSeed >= 0)
  {
    if(m_ShouldCancel)
    {
      return {};
    }

    parentCount++;
    featureSeed = getSeed(parentCount);
    if(featureSeed < 0)
    {
      continue;
    }

    groupList.clear();
    groupList.push_back(featureSeed);
    for(std::vector<int32>::size_type groupListIdx = 0; groupListIdx < groupList.size(); groupListIdx++)
    {
      const int32 currentFeatureIdx = groupList[groupListIdx];
      contiguousNeighbors = featureNeighborListRef.getList(currentFeatureIdx);
      if(m_InputValues->use_non_contiguous_neighbors)
      {
        nonContiguousNeighbors = nonContigNeighListPtr->getList(currentFeatureIdx);
      }
      // Walk contiguous neighbors first, then the optional non-contiguous neighbors
      for(const std::vector<int32>* neighborsPtr : {&contiguousNeighbors, &nonContiguousNeighbors})
      {
        for(const int32 neighborFeatureIdx : *neighborsPtr)
        {
          if(neighborFeatureIdx >= 0 && neighborFeatureIdx != currentFeatureIdx)
          {
            Result<bool> groupingResult = determineGrouping(currentFeatureIdx, neighborFeatureIdx, parentCount);
            if(groupingResult.invalid())
            {
              return ConvertResult(std::move(groupingResult));
            }
            if(groupingResult.value())
            {
              groupList.push_back(neighborFeatureIdx);
            }
          }
        }
      }
    }

    progressThrottle.queueMessage([&]() { return fmt::format("Parent Count: {}", parentCount); });
  }
  return {};
}

// -----------------------------------------------------------------------------
Result<> GroupMicroTextureRegions::operator()()
{
  const IFilter::MessageHandler& messageHandler = m_MessageHandler;

  m_Generator = std::mt19937_64(m_InputValues->seed_value);
  m_Distribution = std::uniform_real_distribution<float32>(0.0f, 1.0f);

  // Initialize Data
  m_AvgCAxes[0] = 0.0f;
  m_AvgCAxes[1] = 0.0f;
  m_AvgCAxes[2] = 0.0f;
  m_FeatureParentIds.fill(-1);
  if(Result<> result = cacheFeatureData(); result.invalid())
  {
    return result;
  }

  // Execute the main grouping algorithm
  messageHandler.sendInfoMessage(fmt::format("Start Grouping....."));

  // Execute the grouping algorithm
  Result<> result = execute();
  if(result.invalid())
  {
    return result;
  }
  if(m_ShouldCancel)
  {
    return {};
  }

  // Grouping determines the number of parent rows.
  if(m_NumTuples < 2)
  {
    return MakeErrorResult(-87000, fmt::format("The number of grouped Features was {} which means no grouped features were detected. A grouping value may be set too high", m_NumTuples));
  }
  if(Result<> resizeResult = m_DataStructure.getDataRefAs<AttributeMatrix>(m_InputValues->new_cell_feature_attribute_matrix_name).resizeTuples(ShapeType{m_NumTuples}); resizeResult.invalid())
  {
    return ConvertResult(std::move(resizeResult));
  }

  if(m_InputValues->randomize_parent_ids)
  {
    messageHandler.sendInfoMessage(fmt::format("Randomizing Parent Ids"));
    randomizeParentIds(m_NumTuples);
  }

  if(Result<> writeFeatureParentIdsResult = m_FeatureParentIds.getDataStoreRef().copyFromBuffer(0, nonstd::span<const int32>(m_FeatureParentIdsCache.data(), m_FeatureParentIdsCache.size()));
     writeFeatureParentIdsResult.invalid())
  {
    return writeFeatureParentIdsResult;
  }
  if(Result<> remapCellParentIdsResult = remapCellParentIds(); remapCellParentIdsResult.invalid())
  {
    return remapCellParentIdsResult;
  }

  return {};
}

// -----------------------------------------------------------------------------
int GroupMicroTextureRegions::getSeed(int32 newFid)
{
  const usize numFeatures = m_FeaturePhasesCache.size();

  int32 featureIdSeed = -1;

  // Precalculate some constants
  const int32 totalFMinus1 = static_cast<int32>(numFeatures) - 1;

  usize counter = 0;
  // This section finds a feature id that has not been grouped yet. It starts by
  // randomly selecting a feature id between 0 and numFeatures-1. We then start
  // looping. If the initial random value is valid then we exit the loop after
  // a single iteration. If that feature has already been grouped, then we add one
  // to the `randFeature` value and try again. If we get to the end of the range of
  // featureIds then the algorithm will loop back to featureId = 0 and start incrementing
  // from there. This is reasonably efficient as we only generate random numbers
  // as needed.
  auto randFeature = static_cast<int32>(m_Distribution(m_Generator) * static_cast<float32>(totalFMinus1));
  while(featureIdSeed == -1 && counter < numFeatures)
  {
    if(randFeature > totalFMinus1)
    {
      randFeature = static_cast<int32>(randFeature - numFeatures);
    }
    if(m_FeatureParentIdsCache[randFeature] == -1)
    {
      featureIdSeed = randFeature;
    }
    randFeature++;
    counter++;
  }

  //  // Used for debugging and demonstration
  //  if(newFid == 1)
  //  {
  //    auto& centroids = m_DataStructure.getDataRefAs<Float32Array>(m_InputValues->VolumesArrayPath.replaceName("Centroids"));
  //    std::ofstream fout ("/tmp/GroupMicroTextureInitialVoxelSeeds.txt", std::ios_base::out | std::ios_base::app);
  //    fout << fmt::format("Feature Parent Id: {} | X: {}, Y: {}\n", voxelSeed, centroids.getComponent(voxelSeed, 0), centroids.getComponent(voxelSeed, 1));
  //  }

  if(featureIdSeed >= 0)
  {
    m_FeatureParentIdsCache[featureIdSeed] = newFid;
    m_NumTuples = static_cast<usize>(newFid) + 1;

    if(m_InputValues->use_running_average)
    {
      usize index = static_cast<usize>(featureIdSeed) * 4;
      // Get the orientation matrix (which is passive) and then transpose it to make it active transform
      ebsdlib::Matrix3X3F g1t =
          ebsdlib::Quaternion<float32>(m_AvgQuatsCache[index + 0], m_AvgQuatsCache[index + 1], m_AvgQuatsCache[index + 2], m_AvgQuatsCache[index + 3]).toOrientationMatrix().toGMatrix().transpose();
      ebsdlib::Matrix3X1F cAxis(0.0f, 0.0f, 1.0f);
      // normalize so that the dot product can be taken below without
      // dividing by the magnitudes (they would be 1)
      const ebsdlib::Matrix3X1F c1 = (g1t * cAxis).normalize();

      m_AvgCAxes = c1 * m_VolumesCache[featureIdSeed];
    }
  }

  return featureIdSeed;
}

// -----------------------------------------------------------------------------
Result<bool> GroupMicroTextureRegions::determineGrouping(int32 referenceFeatureIdx, int32 neighborFeatureIdx, int32 newFid)
{
  const int32 neighborParentId = m_FeatureParentIdsCache[neighborFeatureIdx];
  const int32 referenceFeaturePhaseIdx = m_FeaturePhasesCache[referenceFeatureIdx];
  const int32 neighborFeaturePhaseIdx = m_FeaturePhasesCache[neighborFeatureIdx];

  if(neighborParentId == -1 && referenceFeaturePhaseIdx > 0 && neighborFeaturePhaseIdx > 0)
  {
    const usize numCrystalStructures = m_CrystalStructuresCache.size();
    if(static_cast<usize>(referenceFeaturePhaseIdx) >= numCrystalStructures)
    {
      return MakeErrorResult<bool>(
          -87001,
          fmt::format("Feature Phases array '{}' has value {} at reference Feature index {}, but Crystal Structures array '{}' contains {} tuples. Valid positive Phase indices are in [1, {}).",
                      m_InputValues->feature_phases_array_path.toString(), referenceFeaturePhaseIdx, referenceFeatureIdx, m_InputValues->crystal_structures_array_path.toString(), numCrystalStructures,
                      numCrystalStructures));
    }
    if(static_cast<usize>(neighborFeaturePhaseIdx) >= numCrystalStructures)
    {
      return MakeErrorResult<bool>(
          -87001, fmt::format("Feature Phases array '{}' has value {} at neighbor Feature index {}, but Crystal Structures array '{}' contains {} tuples. Valid positive Phase indices are in [1, {}).",
                              m_InputValues->feature_phases_array_path.toString(), neighborFeaturePhaseIdx, neighborFeatureIdx, m_InputValues->crystal_structures_array_path.toString(),
                              numCrystalStructures, numCrystalStructures));
    }

    ebsdlib::Matrix3X1F c1 = {0.0f, 0.0f, 0.0f};
    ebsdlib::Matrix3X1F cAxis(0.0f, 0.0f, 1.0f);

    if(!m_InputValues->use_running_average)
    {
      const usize index = static_cast<usize>(referenceFeatureIdx) * 4;
      // The transposed matrix maps crystal [001] into the sample frame.
      ebsdlib::Matrix3X3F g1t =
          ebsdlib::Quaternion<float32>(m_AvgQuatsCache[index + 0], m_AvgQuatsCache[index + 1], m_AvgQuatsCache[index + 2], m_AvgQuatsCache[index + 3]).toOrientationMatrix().toGMatrix().transpose();
      c1 = (g1t * cAxis).normalize();
    }
    const uint32 referenceLaueIndex = m_CrystalStructuresCache[referenceFeaturePhaseIdx];
    const uint32 neighborLaueIndex = m_CrystalStructuresCache[neighborFeaturePhaseIdx];
    if(referenceLaueIndex == neighborLaueIndex && referenceLaueIndex == ebsdlib::CrystalStructure::Hexagonal_High)
    {
      const usize index = static_cast<usize>(neighborFeatureIdx) * 4;
      // The transposed matrix maps crystal [001] into the sample frame.
      ebsdlib::Matrix3X3F g2t =
          ebsdlib::Quaternion<float32>(m_AvgQuatsCache[index + 0], m_AvgQuatsCache[index + 1], m_AvgQuatsCache[index + 2], m_AvgQuatsCache[index + 3]).toOrientationMatrix().toGMatrix().transpose();
      ebsdlib::Matrix3X1F c2 = (g2t * cAxis).normalize();

      float32 w = NAN;
      if(m_InputValues->use_running_average)
      {
        w = m_AvgCAxes.cosTheta(c2);
      }
      else
      {
        w = c1.cosTheta(c2);
      }
      w = std::acos(std::clamp(w, -1.0f, 1.0f));

      // Convert user defined tolerance to radians.
      float32 cAxisToleranceRad = m_InputValues->c_axis_tolerance * nx::core::constants::k_PiF / 180.0f;
      if(w <= cAxisToleranceRad || (nx::core::constants::k_PiD - w) <= cAxisToleranceRad)
      {
        m_FeatureParentIdsCache[neighborFeatureIdx] = newFid;
        if(m_InputValues->use_running_average)
        {
          c2 = c2 * m_VolumesCache[neighborFeatureIdx];
          m_AvgCAxes = m_AvgCAxes + c2;
        }
        return {true};
      }
    }
  }
  return {false};
}
