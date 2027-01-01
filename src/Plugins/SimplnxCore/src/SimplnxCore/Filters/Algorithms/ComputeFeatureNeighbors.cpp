#include "ComputeFeatureNeighbors.hpp"

#include "ComputeFeatureNeighborsDirect.hpp"
#include "ComputeFeatureNeighborsScanline.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"

using namespace nx::core;

ComputeFeatureNeighbors::ComputeFeatureNeighbors(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                 ComputeFeatureNeighborsInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

Result<> ComputeFeatureNeighbors::operator()()
{
  auto* featureIdsArrayPtr = m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->feature_ids_path);
  if(featureIdsArrayPtr->getSize() == 0)
  {
    constexpr int32 k_EmptyFeatureIds = -24502;
    return MakeErrorResult(k_EmptyFeatureIds, fmt::format("Feature Ids '{}' has 0 tuples. Check the filter that creates this array.", m_InputValues->feature_ids_path.toString()));
  }
  return DispatchAlgorithm<ComputeFeatureNeighborsDirect, ComputeFeatureNeighborsScanline>({featureIdsArrayPtr}, m_DataStructure, m_MessageHandler, m_ShouldCancel, m_InputValues);
}
