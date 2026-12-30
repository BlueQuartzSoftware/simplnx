#include "ComputeFeatureBounds.hpp"

#include "ComputeFeatureBoundsDirect.hpp"
#include "ComputeFeatureBoundsScanline.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"

using namespace nx::core;

ComputeFeatureBounds::ComputeFeatureBounds(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, ComputeFeatureBoundsInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

Result<> ComputeFeatureBounds::operator()()
{
  const auto& featureIds = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_ids_array_path);
  if(featureIds.getSize() == 0)
  {
    constexpr int32 k_EmptyFeatureIds = -89475;
    return MakeErrorResult(k_EmptyFeatureIds, fmt::format("Feature Ids '{}' has 0 tuples. Check the filter that creates this array.", m_InputValues->feature_ids_array_path.toString()));
  }
  return DispatchAlgorithm<ComputeFeatureBoundsDirect, ComputeFeatureBoundsScanline>({&featureIds}, m_DataStructure, m_MessageHandler, m_ShouldCancel, m_InputValues);
}
