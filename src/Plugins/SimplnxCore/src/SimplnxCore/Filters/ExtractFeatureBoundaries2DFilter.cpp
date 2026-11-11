#include "ExtractFeatureBoundaries2DFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/ExtractFeatureBoundaries2D.hpp"

#include "simplnx/Common/TypeTraits.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Filter/Actions/CreateGeometry1DAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"

#include <cmath>

using namespace nx::core;

namespace
{
constexpr int32 k_CustomZFinite = -86111;

Result<> ValidateCustomZ(ExtractFeatureBoundaries2DInputValues::ZValueChoiceType choice, float32 value)
{
  if(choice == ExtractFeatureBoundaries2DInputValues::ZValueChoiceType::UseCustomZValue && !std::isfinite(value))
  {
    return MakeErrorResult(k_CustomZFinite, fmt::format("Custom Z Value {} must be finite when Use Custom Z Value is selected.", value));
  }
  return {};
}
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ExtractFeatureBoundaries2DFilter::name() const
{
  return FilterTraits<ExtractFeatureBoundaries2DFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ExtractFeatureBoundaries2DFilter::className() const
{
  return FilterTraits<ExtractFeatureBoundaries2DFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ExtractFeatureBoundaries2DFilter::uuid() const
{
  return FilterTraits<ExtractFeatureBoundaries2DFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ExtractFeatureBoundaries2DFilter::humanName() const
{
  return "Create Feature Boundaries (2D)";
}

//------------------------------------------------------------------------------
std::vector<std::string> ExtractFeatureBoundaries2DFilter::defaultTags() const
{
  return {className(), "Geometry", "Edge", "Boundary", "Feature"};
}

//------------------------------------------------------------------------------
Parameters ExtractFeatureBoundaries2DFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Geometry"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_InputImageGeometryPath_Key, "Input Image Geometry", "The input image geometry to create grain boundaries.", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image}));

  params.insertSeparator(Parameters::Separator{"Input Cell Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(
      k_FeatureIdsArrayPath_Key, "Feature Ids", "The feature ids that will be used to draw the boundary edge geometry.", DataPath{},
      ArraySelectionParameter::AllowedTypeSetType{DataType::int8, DataType::int16, DataType::int32, DataType::int64, DataType::uint8, DataType::uint16, DataType::uint32, DataType::uint64},
      ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Z Value Options"});
  params.insertLinkableParameter(std::make_unique<ChoicesParameter>(
      k_ZValueChoice_Key, "Z Value Source", "Select the source for the Z coordinate of the generated vertices", to_underlying(ExtractFeatureBoundaries2DInputValues::ZValueChoiceType::UseMinZValue),
      ChoicesParameter::ChoicesType{"Use min z value from Image geometry", "Use max z value from Image geometry", "Use Custom z Offset"}));
  params.insert(std::make_unique<Float32ParameterType>(k_CustomZValue_Key, "Custom Z Value", "The custom Z offset value for the generated vertices", 0.0f));

  // Link the custom Z value parameter to only show when "Use Custom z Offset" is selected
  params.linkParameters(k_ZValueChoice_Key, k_CustomZValue_Key, static_cast<ChoicesParameter::ValueType>(to_underlying(ExtractFeatureBoundaries2DInputValues::ZValueChoiceType::UseCustomZValue)));

  params.insertSeparator(Parameters::Separator{"Edge Extraction Options"});
  params.insert(std::make_unique<BoolParameter>(k_ExtractVirtualSampleEdges_Key, "Extract Edges of Virtual Sample", "Whether to extract the outer edges of the image geometry", true));

  params.insertSeparator(Parameters::Separator{"Output Geometry"});
  params.insert(std::make_unique<DataGroupCreationParameter>(k_OutputEdgeGeometryPath_Key, "Output Edge Geometry", "The name of the created Edge Geometry", DataPath({"Feature Boundaries"})));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ExtractFeatureBoundaries2DFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ExtractFeatureBoundaries2DFilter::clone() const
{
  return std::make_unique<ExtractFeatureBoundaries2DFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ExtractFeatureBoundaries2DFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                         const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pInputImageGeometryPathValue = filterArgs.value<DataPath>(k_InputImageGeometryPath_Key);
  auto pFeatureIdsArrayPathValue = filterArgs.value<DataPath>(k_FeatureIdsArrayPath_Key);
  auto pOutputEdgeGeometryPathValue = filterArgs.value<DataPath>(k_OutputEdgeGeometryPath_Key);
  auto pZValueChoice = filterArgs.value<ChoicesParameter::ValueType>(k_ZValueChoice_Key);
  auto pCustomZValue = filterArgs.value<float32>(k_CustomZValue_Key);
  auto pExtractVirtualSampleEdges = filterArgs.value<bool>(k_ExtractVirtualSampleEdges_Key);

  if(auto validation = ValidateCustomZ(static_cast<ExtractFeatureBoundaries2DInputValues::ZValueChoiceType>(pZValueChoice), pCustomZValue); validation.invalid())
  {
    return {ConvertResultTo<OutputActions>(std::move(validation), {})};
  }

  if(auto result = ValidateCellTupleCount(dataStructure, pInputImageGeometryPathValue, {pFeatureIdsArrayPathValue}, -1019); result.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(std::move(result), {})};
  }

  PreflightResult preflightResult;
  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(pInputImageGeometryPathValue);

  SizeVec3Type dims = imageGeom.getDimensions();
  if(dims.getZ() != 1)
  {
    return {.output_actions = MakeErrorResult<OutputActions>(-1001, fmt::format("Input image geometry must have a Z dimension of 1. Current Z dimension is {}", dims.getZ()))};
  }

  // Estimate the maximum number of edges:
  // Vertical internal edges: (dimX - 1) * dimY
  // Horizontal internal edges: dimX * (dimY - 1)
  // Outer boundary edges (if enabled): 2 * dimX + 2 * dimY
  usize dimX = dims.getX();
  usize dimY = dims.getY();
  usize maxEdges = (dimX - 1) * dimY + dimX * (dimY - 1);
  if(pExtractVirtualSampleEdges)
  {
    maxEdges += 2 * dimX + 2 * dimY;
  }
  usize maxVertices = maxEdges * 2; // Conservative estimate. It will be reduced by deduplication

  // Create the Edge Geometry action
  auto createEdgeGeomAction =
      std::make_unique<CreateEdgeGeometryActionType>(pOutputEdgeGeometryPathValue, maxEdges, maxVertices, INodeGeometry0D::k_VertexAttributeMatrixName, INodeGeometry1D::k_EdgeAttributeMatrixName,
                                                     INodeGeometry0D::k_SharedVertexListName, INodeGeometry1D::k_SharedEdgeListName);
  resultOutputActions.value().appendAction(std::move(createEdgeGeomAction));

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ExtractFeatureBoundaries2DFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                       const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ExtractFeatureBoundaries2DInputValues inputValues;

  inputValues.input_image_geometry_path = filterArgs.value<DataPath>(k_InputImageGeometryPath_Key);
  inputValues.feature_ids_array_path = filterArgs.value<DataPath>(k_FeatureIdsArrayPath_Key);
  inputValues.output_edge_geometry_path = filterArgs.value<DataPath>(k_OutputEdgeGeometryPath_Key);
  inputValues.z_value_choice = static_cast<ExtractFeatureBoundaries2DInputValues::ZValueChoiceType>(filterArgs.value<ChoicesParameter::ValueType>(k_ZValueChoice_Key));
  inputValues.custom_z_value = filterArgs.value<float32>(k_CustomZValue_Key);
  inputValues.extract_virtual_sample_edges = filterArgs.value<bool>(k_ExtractVirtualSampleEdges_Key);

  return ExtractFeatureBoundaries2D(dataStructure, messageHandler, shouldCancel, &inputValues)();
}
} // namespace nx::core
