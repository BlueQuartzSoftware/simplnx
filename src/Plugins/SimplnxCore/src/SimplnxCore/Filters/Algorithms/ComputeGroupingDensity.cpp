#include "ComputeGroupingDensity.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <unordered_set>

using namespace nx::core;

namespace
{
// Compile-time policy struct that selects between the 4 algorithm variants
// (UseNonContiguousNeighbors x FindCheckedFeatures). Resolving these flags
// at compile time via template specialization keeps the inner-loop hot path
// free of runtime branches on the flag values.
template <bool UseNonContiguousNeighbors, bool FindCheckedFeatures>
struct FindDensitySpecializations
{
  static constexpr bool k_UsingNonContiguousNeighbors = UseNonContiguousNeighbors;
  static constexpr bool k_FindingCheckedFeatures = FindCheckedFeatures;
};

// Core grouping-density computation. For each parent, walk its assigned
// features and their neighbors (contiguous always; non-contiguous when the
// template flag is set), accumulating totalFeatureCheckVolume, then write
// GroupingDensities[parent] = parentVolume / totalFeatureCheckVolume, or
// the sentinel -1.0f if no features touched the parent. When
// FindingCheckedFeatures is set, also write the largest-volume claiming
// parent into CheckedFeatures[feature] (ties go to first-encountered parent
// because the comparison uses strict `>`).
template <class FindDensitySpecializations = FindDensitySpecializations<true, true>>
class FindDensityGrouping
{
public:
  FindDensityGrouping(const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& mesgHandler, const Int32ArrayType& parentIds, const Float32ArrayType& parentVolumes,
                      const Float32ArrayType& featureVolumes, const Int32NeighborListType& contiguousNL, Float32ArrayType& groupingDensities, const Int32NeighborListType& nonContiguousNL,
                      Int32ArrayType& checkedFeatures)
  : m_ShouldCancel(shouldCancel)
  , m_MessageHandler(mesgHandler)
  , m_ParentIds(parentIds)
  , m_ParentVolumes(parentVolumes)
  , m_FeatureVolumes(featureVolumes)
  , m_ContiguousNL(contiguousNL)
  , m_GroupingDensities(groupingDensities)
  , m_NonContiguousNL(nonContiguousNL)
  , m_CheckedFeatures(checkedFeatures)
  {
  }
  ~FindDensityGrouping() noexcept = default;

  FindDensityGrouping(const FindDensityGrouping&) = delete;
  FindDensityGrouping(FindDensityGrouping&&) = delete;
  FindDensityGrouping& operator=(const FindDensityGrouping&) = delete;
  FindDensityGrouping& operator=(FindDensityGrouping&&) = delete;

  Result<> operator()()
  {
    // This is feature data, from 2 different Feature Attribute Matrix
    const auto& featureParentIdsRef = m_ParentIds.getDataStoreRef();
    const auto& parentVolumesRef = m_ParentVolumes.getDataStoreRef();
    const auto& featureVolumesRef = m_FeatureVolumes.getDataStoreRef();

    // These are output **Feature** level data arrays
    auto& outCheckedFeaturesRef = m_CheckedFeatures.getDataStoreRef();
    auto& outGroupingDensitiesRef = m_GroupingDensities.getDataStoreRef();

    auto numFeaturesResult = ResolveTupleCount(featureVolumesRef.getNumberOfTuples(), "feature volumes");
    if(numFeaturesResult.invalid())
    {
      return ConvertResult(std::move(numFeaturesResult));
    }
    const usize numFeatures = numFeaturesResult.value();
    auto numParentsResult = ResolveTupleCount(parentVolumesRef.getNumberOfTuples(), "parent volumes");
    if(numParentsResult.invalid())
    {
      return ConvertResult(std::move(numParentsResult));
    }
    const usize numParents = numParentsResult.value();

    float32 totalFeatureCheckVolume = 0.0f;
    float32 curParentVolume = 0.0f;
    std::unordered_set<int32> totalFeatureCheckList = {};

    std::vector<float32> checkedFeatureVolumes = {0.0f};
    if constexpr(FindDensitySpecializations::k_FindingCheckedFeatures)
    {
      // Default value-initialized to zeroes: https://en.cppreference.com/w/cpp/named_req/DefaultInsertable
      checkedFeatureVolumes.resize(numFeatures);
    }
    ThrottledMessageHandler progressThrottle(m_MessageHandler);

    // Start the Parent Outer Loop
    for(usize currentParentId = 1; currentParentId < numParents; currentParentId++)
    {
      progressThrottle.updateCount("Computing grouping density", currentParentId, numParents);

      if(m_ShouldCancel)
      {
        return {};
      }

      // Loop on each feature.
      for(usize currentFeatureId = 1; currentFeatureId < numFeatures; currentFeatureId++)
      {
        // If the currentParentId is the same as the parentIds[currentFeatureId] and we have not added it to the `totalCheckList`
        // then increment the volumes
        if(featureParentIdsRef[currentFeatureId] == currentParentId)
        {
          if(!totalFeatureCheckList.contains(static_cast<int32>(currentFeatureId)))
          {
            totalFeatureCheckVolume += m_FeatureVolumes[currentFeatureId];      // Increment the checked volume by aggregating volumes from each feature that made up the parent feature
            totalFeatureCheckList.insert(static_cast<int32>(currentFeatureId)); // This is to the list of checked features

            if constexpr(FindDensitySpecializations::k_FindingCheckedFeatures)
            {
              if(parentVolumesRef[currentParentId] > checkedFeatureVolumes[currentFeatureId])
              {
                checkedFeatureVolumes[currentFeatureId] = parentVolumesRef[currentParentId];
                outCheckedFeaturesRef[currentFeatureId] = static_cast<int32>(currentParentId);
              }
            }
          }
          processNeighborListData(m_ContiguousNL, currentFeatureId, currentParentId, totalFeatureCheckList, totalFeatureCheckVolume, parentVolumesRef, checkedFeatureVolumes, outCheckedFeaturesRef);
          if constexpr(FindDensitySpecializations::k_UsingNonContiguousNeighbors)
          {
            processNeighborListData(m_NonContiguousNL, currentFeatureId, currentParentId, totalFeatureCheckList, totalFeatureCheckVolume, parentVolumesRef, checkedFeatureVolumes,
                                    outCheckedFeaturesRef);
          }
        }
      } // END OF FEATURE ID LOOP

      curParentVolume = parentVolumesRef[currentParentId];
      if(totalFeatureCheckVolume == 0.0f)
      {
        // Sentinel: this parent had no assigned features (so no neighbors
        // were walked, and totalFeatureCheckVolume stayed at 0). Downstream
        // consumers treat -1.0f in GroupingDensities as "density is not
        // defined for this parent." See the filter documentation.
        outGroupingDensitiesRef[currentParentId] = -1.0f;
      }
      else
      {
        outGroupingDensitiesRef[currentParentId] = (curParentVolume / totalFeatureCheckVolume);
      }
      totalFeatureCheckList.clear();
      totalFeatureCheckVolume = 0.0f;
    } // END OF PARENT ID LOOP

    return {};
  }

  void processNeighborListData(const NeighborList<int32>& neighborList, usize currentFeatureId, usize currentParentId, std::unordered_set<int32>& totalFeatureCheckList,
                               float32& totalFeatureCheckVolume, const AbstractDataStore<float>& parentVolumesRef, std::vector<float32>& checkedFeatureVolumes,
                               AbstractDataStore<int>& outCheckedFeaturesRef)
  {
    const usize numNeighbors = neighborList.getListSize(static_cast<int32>(currentFeatureId));
    for(int32 neighborIdx = 0; neighborIdx < numNeighbors; neighborIdx++)
    {
      bool ok = false;
      int32 neighborId = neighborList.getValue(static_cast<int32>(currentFeatureId), neighborIdx, ok);
      if(!ok) // If trying to retrieve the value fails for some reason. This should never happen.
      {
        return;
      }

      // If the current neighbor is NOT in the checklist...
      if(!totalFeatureCheckList.contains(neighborId))
      {
        // update the volumes and the check list
        totalFeatureCheckVolume += m_FeatureVolumes[neighborId]; // Increment the total volume for this neighbor
        totalFeatureCheckList.insert(neighborId);
        if constexpr(FindDensitySpecializations::k_FindingCheckedFeatures)
        {
          if(parentVolumesRef[currentParentId] > checkedFeatureVolumes[neighborId])
          {
            checkedFeatureVolumes[neighborId] = parentVolumesRef[currentParentId];
            outCheckedFeaturesRef[neighborId] = static_cast<int32>(currentParentId);
          }
        }
      }
    }
  }

private:
  const std::atomic_bool& m_ShouldCancel;
  const IFilter::MessageHandler& m_MessageHandler;
  const Int32ArrayType& m_ParentIds;
  const Float32ArrayType& m_ParentVolumes;
  const Float32ArrayType& m_FeatureVolumes;
  const Int32NeighborListType& m_ContiguousNL;
  Float32ArrayType& m_GroupingDensities;
  const Int32NeighborListType& m_NonContiguousNL;
  Int32ArrayType& m_CheckedFeatures;
};
} // namespace

// -----------------------------------------------------------------------------
ComputeGroupingDensity::ComputeGroupingDensity(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                               ComputeGroupingDensityInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------
const std::atomic_bool& ComputeGroupingDensity::getCancel()
{
  return m_ShouldCancel;
}

// -----------------------------------------------------------------------------
Result<> ComputeGroupingDensity::operator()()
{
  const auto& parentIds = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->parent_ids_path);
  const auto& parentVolumes = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->parent_volumes_path);
  const auto& featureVolumes = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->volumes_path);
  const auto& contiguousNL = m_DataStructure.getDataRefAs<NeighborList<int32>>(m_InputValues->contiguous_nl_path);
  auto& groupingDensities = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->grouping_densities_path);

  // These may or may not be empty depending on the parameters
  // The filter created some temporary hidden data array and neighbor list that may or may not
  // get used for this. This setup does ensure the next 2 lines will actually return something.
  const auto& nonContiguousNL = m_DataStructure.getDataRefAs<NeighborList<int32>>(m_InputValues->non_contiguous_nl_path);
  auto& checkedFeatures = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->checked_features_path);

  if(m_InputValues->use_non_contiguous_neighbors)
  {
    if(m_InputValues->find_checked_features)
    {
      return ::FindDensityGrouping<FindDensitySpecializations<true, true>>(getCancel(), m_MessageHandler, parentIds, parentVolumes, featureVolumes, contiguousNL, groupingDensities, nonContiguousNL,
                                                                           checkedFeatures)();
    }
    return ::FindDensityGrouping<FindDensitySpecializations<true, false>>(getCancel(), m_MessageHandler, parentIds, parentVolumes, featureVolumes, contiguousNL, groupingDensities, nonContiguousNL,
                                                                          checkedFeatures)();
  }

  if(m_InputValues->find_checked_features)
  {
    return ::FindDensityGrouping<FindDensitySpecializations<false, true>>(getCancel(), m_MessageHandler, parentIds, parentVolumes, featureVolumes, contiguousNL, groupingDensities, nonContiguousNL,
                                                                          checkedFeatures)();
  }

  return ::FindDensityGrouping<FindDensitySpecializations<false, false>>(getCancel(), m_MessageHandler, parentIds, parentVolumes, featureVolumes, contiguousNL, groupingDensities, nonContiguousNL,
                                                                         checkedFeatures)();
}
