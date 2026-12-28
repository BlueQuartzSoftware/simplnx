#include "ComputeFeatureBounds.hpp"

#include "ComputeFeatureBoundsDirect.hpp"
#include "ComputeFeatureBoundsScanline.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/GeometryHelpers.hpp"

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
  const auto& geom = m_DataStructure.getDataRefAs<IGeometry>(m_InputValues->geometry_path);
  std::vector<DataObject::IdType> required = {featureIds.getId(), m_DataStructure.getDataRefAs<AttributeMatrix>(m_InputValues->feature_am_path).getId()};
  if(const auto* meshPtr = dynamic_cast<const INodeGeometry0D*>(&geom); meshPtr != nullptr)
  {
    required.push_back(meshPtr->getVerticesRef().getId());
    required.push_back(geometry_helpers::GetMeshElements(*meshPtr).first.getId());
  }
  auto resolved = m_DataStructure.validateResolvedTupleShapes(required);
  if(resolved.invalid())
  {
    return resolved;
  }
  if(featureIds.getSize() == 0)
  {
    constexpr int32 k_EmptyFeatureIds = -89475;
    return MakeErrorResult(k_EmptyFeatureIds, fmt::format("Feature Ids '{}' has 0 tuples. Check the filter that creates this array.", m_InputValues->feature_ids_array_path.toString()));
  }
  return DispatchAlgorithm<ComputeFeatureBoundsDirect, ComputeFeatureBoundsScanline>({&featureIds}, m_DataStructure, m_MessageHandler, m_ShouldCancel, m_InputValues);
}
