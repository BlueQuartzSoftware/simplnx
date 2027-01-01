#include "RemoveFlaggedEdgesFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/RemoveFlaggedEdges.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateAttributeMatrixAction.hpp"
#include "simplnx/Filter/Actions/CreateGeometry1DAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/AttributeMatrixSelectionParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/DataGroupUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string RemoveFlaggedEdgesFilter::name() const
{
  return FilterTraits<RemoveFlaggedEdgesFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string RemoveFlaggedEdgesFilter::className() const
{
  return FilterTraits<RemoveFlaggedEdgesFilter>::className;
}

//------------------------------------------------------------------------------
Uuid RemoveFlaggedEdgesFilter::uuid() const
{
  return FilterTraits<RemoveFlaggedEdgesFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string RemoveFlaggedEdgesFilter::humanName() const
{
  return "Remove Flagged Edges";
}

//------------------------------------------------------------------------------
std::vector<std::string> RemoveFlaggedEdgesFilter::defaultTags() const
{
  return {"Surface Meshing", "Cleanup", "Edge Geometry", "Remove", "Delete"};
}

//------------------------------------------------------------------------------
Parameters RemoveFlaggedEdgesFilter::parameters() const
{
  Parameters params;

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Data Objects"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_InputEdgeGeometryPath_Key, "Edge Geometry", "The Edge Geometry that will be processed.", DataPath(),
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Edge}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_MaskArrayPath_Key, "Mask", "The DataArrayPath to the mask array that marks each edge as either true (remove) or false(keep).", DataPath{},
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::boolean, DataType::uint8},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Output Geometry"});
  params.insert(std::make_unique<DataGroupCreationParameter>(k_OutputEdgeGeometryPath_Key, "Created Geometry", "The name of the created Edge Geometry", DataPath({"ReducedGeometry"})));

  // Vertex Data Handling
  params.insertSeparator(Parameters::Separator{"Vertex Data Handling"});
  params.insertLinkableParameter(std::make_unique<ChoicesParameter>(k_VertexDataHandling_Key, "Vertex Data Handling", "How to handle Data that resides on the edges",
                                                                    detail::k_CopySelectedVertexArraysIdx, detail::k_VertexDataHandlingChoices));
  params.insert(
      std::make_unique<AttributeMatrixSelectionParameter>(k_VertexDataSelectedAttributeMatrix_Key, "Vertex Data", "Vertex Attribute Matrix that will be copied to the reduced geometry", DataPath{}));
  params.insert(std::make_unique<MultiArraySelectionParameter>(k_VertexDataSelectedArrays_Key, "Vertex Attribute Arrays to Copy", "Vertex DataPaths to copy", std::vector<DataPath>(),
                                                               MultiArraySelectionParameter::AllowedArrayTypesType{IArray::ArrayType::DataArray}, GetAllDataTypes()));

  params.linkParameters(k_VertexDataHandling_Key, k_VertexDataSelectedAttributeMatrix_Key, detail::k_CopyAllVertexArraysIdx);
  params.linkParameters(k_VertexDataHandling_Key, k_VertexDataSelectedArrays_Key, detail::k_CopySelectedVertexArraysIdx);

  // Edge Data Handling
  params.insertSeparator(Parameters::Separator{"Edge Data Handling"});
  params.insertLinkableParameter(std::make_unique<ChoicesParameter>(k_EdgeDataHandling_Key, "Edge Data Handling", "How to handle Data that resides on the edges", detail::k_CopySelectedEdgeArraysIdx,
                                                                    detail::k_EdgeDataHandlingChoices));
  params.insert(
      std::make_unique<AttributeMatrixSelectionParameter>(k_EdgeDataSelectedAttributeMatrix_Key, "Edge Data", "Edge Attribute Matrix that will be copied to the reduced geometry", DataPath{}));
  params.insert(std::make_unique<MultiArraySelectionParameter>(k_EdgeDataSelectedArrays_Key, "Edge Attribute Arrays to Copy", "Edge DataPaths to copy", std::vector<DataPath>(),
                                                               MultiArraySelectionParameter::AllowedArrayTypesType{IArray::ArrayType::DataArray}, GetAllDataTypes()));

  params.linkParameters(k_EdgeDataHandling_Key, k_EdgeDataSelectedArrays_Key, detail::k_CopySelectedEdgeArraysIdx);
  params.linkParameters(k_EdgeDataHandling_Key, k_EdgeDataSelectedAttributeMatrix_Key, detail::k_CopyAllEdgeArraysIdx);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType RemoveFlaggedEdgesFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType RemoveFlaggedEdgesFilter::clone() const
{
  return std::make_unique<RemoveFlaggedEdgesFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult RemoveFlaggedEdgesFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                 const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pInitialGeometryPathValue = filterArgs.value<DataPath>(k_InputEdgeGeometryPath_Key);
  auto pReducedGeometryPathValue = filterArgs.value<DataPath>(k_OutputEdgeGeometryPath_Key);
  auto pEdgeArrayHandling = filterArgs.value<ChoicesParameter::ValueType>(k_EdgeDataHandling_Key);
  auto selectedEdgeArrays = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_EdgeDataSelectedArrays_Key);
  auto selectedEdgeAttrMatPath = filterArgs.value<DataPath>(k_EdgeDataSelectedAttributeMatrix_Key);
  auto pVertexArrayHandling = filterArgs.value<ChoicesParameter::ValueType>(k_VertexDataHandling_Key);
  auto selectedVertexArrays = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_VertexDataSelectedArrays_Key);
  auto selectedVertexAttrMatPath = filterArgs.value<DataPath>(k_VertexDataSelectedAttributeMatrix_Key);

  Result<OutputActions> resultOutputActions;

  const auto& geometry = dataStructure.getDataRefAs<EdgeGeom>(pInitialGeometryPathValue);
  const auto* vertexDataPtr = geometry.getVertexAttributeMatrix();
  const auto* elementDataPtr = geometry.getEdgeAttributeMatrix();
  const auto& elements = geometry.getEdgesRef();
  const auto& vertices = geometry.getVerticesRef();
  constexpr int32 k_MaskCountMismatch = -56550;
  const auto maskPath = filterArgs.value<DataPath>(k_MaskArrayPath_Key);
  auto maskResult = ValidateMeshTupleCount(dataStructure, pInitialGeometryPathValue, elements, elementDataPtr, maskPath, k_MaskCountMismatch);
  if(maskResult.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(maskResult))};
  }

  const auto pending = TupleShapeType::ExecutionDependent();
  const std::string vertexName = vertexDataPtr != nullptr ? vertexDataPtr->getName() : "Vertex Data";
  const std::string elementName = elementDataPtr != nullptr ? elementDataPtr->getName() : "Edge Data";
  resultOutputActions.value().appendAction(
      std::make_unique<CreateEdgeGeometryActionType>(pReducedGeometryPathValue, pending, pending, vertexName, elementName, vertices.getName(), elements.getName(), geometry.getUnits()));

  const bool allEdgeData = pEdgeArrayHandling == detail::k_CopyAllEdgeArraysIdx;
  if(elementDataPtr == nullptr && (allEdgeData || !selectedEdgeArrays.empty()))
  {
    return MakePreflightErrorResult(allEdgeData ? -5652 : -5651, fmt::format("'{}' must have an Edge Attribute Matrix to copy edge data.", pInitialGeometryPathValue.toString()));
  }
  if(allEdgeData)
  {
    selectedEdgeArrays = GetAllChildArrayDataPaths(dataStructure, selectedEdgeAttrMatPath).value_or(std::vector<DataPath>{});
  }
  constexpr int32 k_EdgeCountMismatch = -56551;
  selectedEdgeArrays.push_back(maskPath);
  auto elementResult = ValidateMeshTupleCounts(dataStructure, pInitialGeometryPathValue, elements, elementDataPtr, selectedEdgeArrays, k_EdgeCountMismatch);
  if(elementResult.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(elementResult))};
  }
  selectedEdgeArrays.pop_back();
  transfer_geometry_element_data::CreateDataArrayActions(dataStructure, pending, selectedEdgeArrays, pReducedGeometryPathValue.createChildPath(elementName), resultOutputActions);

  const bool allVertexData = pVertexArrayHandling == detail::k_CopyAllVertexArraysIdx;
  if(vertexDataPtr == nullptr && (allVertexData || !selectedVertexArrays.empty()))
  {
    return MakePreflightErrorResult(allVertexData ? -5654 : -5653, fmt::format("'{}' must have a Vertex Attribute Matrix to copy vertex data.", pInitialGeometryPathValue.toString()));
  }
  if(allVertexData)
  {
    selectedVertexArrays = GetAllChildArrayDataPaths(dataStructure, selectedVertexAttrMatPath).value_or(std::vector<DataPath>{});
  }
  constexpr int32 k_VertexCountMismatch = -56552;
  auto vertexResult = ValidateMeshTupleCounts(dataStructure, pInitialGeometryPathValue, vertices, vertexDataPtr, selectedVertexArrays, k_VertexCountMismatch);
  if(vertexResult.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(vertexResult))};
  }
  transfer_geometry_element_data::CreateDataArrayActions(dataStructure, pending, selectedVertexArrays, pReducedGeometryPathValue.createChildPath(vertexName), resultOutputActions);

  // Return both the resultOutputActions and the preflightUpdatedValues via std::move()
  return {.output_actions = std::move(resultOutputActions)};
}

//------------------------------------------------------------------------------
Result<> RemoveFlaggedEdgesFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                               const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  RemoveFlaggedEdgesInputValues inputValues;

  inputValues.edge_geometry = filterArgs.value<DataPath>(k_InputEdgeGeometryPath_Key);
  inputValues.mask_array_path = filterArgs.value<DataPath>(k_MaskArrayPath_Key);
  inputValues.reduced_edge_geometry = filterArgs.value<DataPath>(k_OutputEdgeGeometryPath_Key);

  inputValues.edge_data_handling = filterArgs.value<ChoicesParameter::ValueType>(k_EdgeDataHandling_Key);
  inputValues.edge_attribute_matrix_path = filterArgs.value<DataPath>(k_EdgeDataSelectedAttributeMatrix_Key);
  inputValues.selected_edge_data = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_EdgeDataSelectedArrays_Key);

  inputValues.vertex_data_handling = filterArgs.value<ChoicesParameter::ValueType>(k_VertexDataHandling_Key);
  inputValues.vertex_attribute_matrix_path = filterArgs.value<DataPath>(k_VertexDataSelectedAttributeMatrix_Key);
  inputValues.selected_vertex_data = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_VertexDataSelectedArrays_Key);

  return RemoveFlaggedEdges(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_TriangleGeometryKey = "EdgeGeometry";
constexpr StringLiteralType k_MaskArrayPathKey = "MaskArrayPath";
constexpr StringLiteralType k_ReducedTriangleGeometryKey = "ReducedEdgeGeometry";
} // namespace simpl
} // namespace

Result<Arguments> RemoveFlaggedEdgesFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = RemoveFlaggedEdgesFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedChoicesFilterParameterConverter>(args, json, simpl::k_TriangleGeometryKey, k_InputEdgeGeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::OutputFileFilterParameterConverter>(args, json, simpl::k_MaskArrayPathKey, k_MaskArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::StringFilterParameterConverter>(args, json, simpl::k_ReducedTriangleGeometryKey, k_OutputEdgeGeometryPath_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
