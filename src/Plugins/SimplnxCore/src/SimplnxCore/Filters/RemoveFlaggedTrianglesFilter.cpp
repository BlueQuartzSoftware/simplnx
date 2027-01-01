#include "RemoveFlaggedTrianglesFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/RemoveFlaggedTriangles.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/Filter/Actions/CreateGeometry2DAction.hpp"
#include "simplnx/Filter/Actions/EmptyAction.hpp"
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
std::string RemoveFlaggedTrianglesFilter::name() const
{
  return FilterTraits<RemoveFlaggedTrianglesFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string RemoveFlaggedTrianglesFilter::className() const
{
  return FilterTraits<RemoveFlaggedTrianglesFilter>::className;
}

//------------------------------------------------------------------------------
Uuid RemoveFlaggedTrianglesFilter::uuid() const
{
  return FilterTraits<RemoveFlaggedTrianglesFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string RemoveFlaggedTrianglesFilter::humanName() const
{
  return "Remove Flagged Triangles";
}

//------------------------------------------------------------------------------
std::vector<std::string> RemoveFlaggedTrianglesFilter::defaultTags() const
{
  return {"Surface Meshing", "Cleanup", "Remove", "Delete"};
}

//------------------------------------------------------------------------------
Parameters RemoveFlaggedTrianglesFilter::parameters() const
{
  Parameters params;

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Data Objects"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_SelectedTriangleGeometryPath_Key, "Triangle Geometry", "The Triangle Geometry that will be processed.", DataPath(),
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Triangle}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_MaskArrayPath_Key, "Mask", "The DataArrayPath to the mask array that marks each face as either true (remove) or false(keep).", DataPath{},
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::boolean, DataType::uint8},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Output Geometry"});
  params.insert(std::make_unique<DataGroupCreationParameter>(k_CreatedTriangleGeometryPath_Key, "Created Geometry", "The name of the created Triangle Geometry", DataPath({"ReducedGeometry"})));

  // Vertex Data Handling
  params.insertSeparator(Parameters::Separator{"Vertex Data Handling"});
  params.insertLinkableParameter(std::make_unique<ChoicesParameter>(k_VertexDataHandling_Key, "Vertex Data Handling", "How to handle Data that resides on the triangles",
                                                                    detail::k_CopySelectedVertexArraysIdx, detail::k_VertexDataHandlingChoices));
  params.insert(
      std::make_unique<AttributeMatrixSelectionParameter>(k_VertexDataSelectedAttributeMatrix_Key, "Vertex Data", "Vertex Attribute Matrix that will be copied to the reduced geometry", DataPath{}));
  params.insert(std::make_unique<MultiArraySelectionParameter>(k_VertexDataSelectedArrays_Key, "Vertex Attribute Arrays to Copy", "Vertex DataPaths to copy", std::vector<DataPath>(),
                                                               MultiArraySelectionParameter::AllowedArrayTypesType{IArray::ArrayType::DataArray}, GetAllDataTypes()));

  params.linkParameters(k_VertexDataHandling_Key, k_VertexDataSelectedAttributeMatrix_Key, detail::k_CopyAllVertexArraysIdx);
  params.linkParameters(k_VertexDataHandling_Key, k_VertexDataSelectedArrays_Key, detail::k_CopySelectedVertexArraysIdx);

  // Triangle Data Handling
  params.insertSeparator(Parameters::Separator{"Triangle Data Handling"});
  params.insertLinkableParameter(std::make_unique<ChoicesParameter>(k_TriangleDataHandling_Key, "Triangle Data Handling", "How to handle Data that resides on the triangles",
                                                                    detail::k_CopySelectedTriangleArraysIdx, detail::k_TriangleDataHandlingChoices));
  params.insert(std::make_unique<AttributeMatrixSelectionParameter>(k_TriangleDataSelectedAttributeMatrix_Key, "Triangle Data", "Triangle Attribute Matrix that will be copied to the reduced geometry",
                                                                    DataPath{}));
  params.insert(std::make_unique<MultiArraySelectionParameter>(k_TriangleDataSelectedArrays_Key, "Triangle Attribute Arrays to Copy", "Triangle DataPaths to copy", std::vector<DataPath>(),
                                                               MultiArraySelectionParameter::AllowedArrayTypesType{IArray::ArrayType::DataArray}, GetAllDataTypes()));

  params.linkParameters(k_TriangleDataHandling_Key, k_TriangleDataSelectedArrays_Key, detail::k_CopySelectedTriangleArraysIdx);
  params.linkParameters(k_TriangleDataHandling_Key, k_TriangleDataSelectedAttributeMatrix_Key, detail::k_CopyAllTriangleArraysIdx);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType RemoveFlaggedTrianglesFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType RemoveFlaggedTrianglesFilter::clone() const
{
  return std::make_unique<RemoveFlaggedTrianglesFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult RemoveFlaggedTrianglesFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                     const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pInitialGeometryPathValue = filterArgs.value<DataPath>(k_SelectedTriangleGeometryPath_Key);
  auto pReducedGeometryPathValue = filterArgs.value<DataPath>(k_CreatedTriangleGeometryPath_Key);
  auto pTriangleArrayHandling = filterArgs.value<ChoicesParameter::ValueType>(k_TriangleDataHandling_Key);
  auto selectedTriangleArrays = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_TriangleDataSelectedArrays_Key);
  auto selectedTriangleAttrMatPath = filterArgs.value<DataPath>(k_TriangleDataSelectedAttributeMatrix_Key);

  auto pVertexArrayHandling = filterArgs.value<ChoicesParameter::ValueType>(k_VertexDataHandling_Key);
  auto selectedVertexArrays = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_VertexDataSelectedArrays_Key);
  auto selectedVertexAttrMatPath = filterArgs.value<DataPath>(k_VertexDataSelectedAttributeMatrix_Key);

  Result<OutputActions> resultOutputActions;

  const auto& geometry = dataStructure.getDataRefAs<TriangleGeom>(pInitialGeometryPathValue);
  const auto* vertexDataPtr = geometry.getVertexAttributeMatrix();
  const auto* elementDataPtr = geometry.getFaceAttributeMatrix();
  const auto& elements = geometry.getFacesRef();
  const auto& vertices = geometry.getVerticesRef();
  constexpr int32 k_MaskCountMismatch = -52550;
  const auto maskPath = filterArgs.value<DataPath>(k_MaskArrayPath_Key);
  auto maskResult = ValidateMeshTupleCount(dataStructure, pInitialGeometryPathValue, elements, elementDataPtr, maskPath, k_MaskCountMismatch);
  if(maskResult.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(maskResult))};
  }

  const auto pending = TupleShapeType::ExecutionDependent();
  const std::string vertexName = vertexDataPtr != nullptr ? vertexDataPtr->getName() : "Vertex Data";
  const std::string elementName = elementDataPtr != nullptr ? elementDataPtr->getName() : "Face Data";
  resultOutputActions.value().appendAction(
      std::make_unique<CreateTriangleGeometryActionType>(pReducedGeometryPathValue, pending, pending, vertexName, elementName, vertices.getName(), elements.getName(), geometry.getUnits()));

  const bool allTriangleData = pTriangleArrayHandling == detail::k_CopyAllTriangleArraysIdx;
  if(elementDataPtr == nullptr && (allTriangleData || !selectedTriangleArrays.empty()))
  {
    return MakePreflightErrorResult(allTriangleData ? -5252 : -5251, fmt::format("'{}' must have a Face Attribute Matrix to copy face data.", pInitialGeometryPathValue.toString()));
  }
  if(allTriangleData)
  {
    selectedTriangleArrays = GetAllChildArrayDataPaths(dataStructure, selectedTriangleAttrMatPath).value_or(std::vector<DataPath>{});
  }
  constexpr int32 k_TriangleCountMismatch = -52551;
  selectedTriangleArrays.push_back(maskPath);
  auto elementResult = ValidateMeshTupleCounts(dataStructure, pInitialGeometryPathValue, elements, elementDataPtr, selectedTriangleArrays, k_TriangleCountMismatch);
  if(elementResult.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(elementResult))};
  }
  selectedTriangleArrays.pop_back();
  transfer_geometry_element_data::CreateDataArrayActions(dataStructure, pending, selectedTriangleArrays, pReducedGeometryPathValue.createChildPath(elementName), resultOutputActions);

  const bool allVertexData = pVertexArrayHandling == detail::k_CopyAllVertexArraysIdx;
  if(vertexDataPtr == nullptr && (allVertexData || !selectedVertexArrays.empty()))
  {
    return MakePreflightErrorResult(allVertexData ? -5554 : -5553, fmt::format("'{}' must have a Vertex Attribute Matrix to copy vertex data.", pInitialGeometryPathValue.toString()));
  }
  if(allVertexData)
  {
    selectedVertexArrays = GetAllChildArrayDataPaths(dataStructure, selectedVertexAttrMatPath).value_or(std::vector<DataPath>{});
  }
  constexpr int32 k_VertexCountMismatch = -52552;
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
Result<> RemoveFlaggedTrianglesFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                   const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  RemoveFlaggedTrianglesInputValues inputValues;

  inputValues.triangle_geometry = filterArgs.value<DataPath>(k_SelectedTriangleGeometryPath_Key);
  inputValues.mask_array_path = filterArgs.value<DataPath>(k_MaskArrayPath_Key);
  inputValues.reduced_triangle_geometry = filterArgs.value<DataPath>(k_CreatedTriangleGeometryPath_Key);

  inputValues.triangle_data_handling = filterArgs.value<ChoicesParameter::ValueType>(k_TriangleDataHandling_Key);
  inputValues.triangle_attribute_matrix_path = filterArgs.value<DataPath>(k_TriangleDataSelectedAttributeMatrix_Key);
  inputValues.selected_triangle_data = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_TriangleDataSelectedArrays_Key);

  inputValues.vertex_data_handling = filterArgs.value<ChoicesParameter::ValueType>(k_VertexDataHandling_Key);
  inputValues.vertex_attribute_matrix_path = filterArgs.value<DataPath>(k_VertexDataSelectedAttributeMatrix_Key);
  inputValues.selected_vertex_data = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_VertexDataSelectedArrays_Key);

  return RemoveFlaggedTriangles(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_TriangleGeometryKey = "TriangleGeometry";
constexpr StringLiteralType k_MaskArrayPathKey = "MaskArrayPath";
constexpr StringLiteralType k_ReducedTriangleGeometryKey = "ReducedTriangleGeometry";
} // namespace simpl
} // namespace

Result<Arguments> RemoveFlaggedTrianglesFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = RemoveFlaggedTrianglesFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionToGeometrySelectionFilterParameterConverter>(args, json, simpl::k_TriangleGeometryKey,
                                                                                                                                        k_SelectedTriangleGeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_MaskArrayPathKey, k_MaskArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataContainerCreationFilterParameterConverter>(args, json, simpl::k_ReducedTriangleGeometryKey, k_CreatedTriangleGeometryPath_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
