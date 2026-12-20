#include "SliceTriangleGeometryFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/SliceTriangleGeometry.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateAttributeMatrixAction.hpp"
#include "simplnx/Filter/Actions/CreateGeometry1DAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <cmath>

using namespace nx::core;

namespace
{

} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string SliceTriangleGeometryFilter::name() const
{
  return FilterTraits<SliceTriangleGeometryFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string SliceTriangleGeometryFilter::className() const
{
  return FilterTraits<SliceTriangleGeometryFilter>::className;
}

//------------------------------------------------------------------------------
Uuid SliceTriangleGeometryFilter::uuid() const
{
  return FilterTraits<SliceTriangleGeometryFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string SliceTriangleGeometryFilter::humanName() const
{
  return "Slice Triangle Geometry";
}

//------------------------------------------------------------------------------
std::vector<std::string> SliceTriangleGeometryFilter::defaultTags() const
{
  return {className(), "Sampling", "Geometry", "Slice", "Scan Vectors"};
}

//------------------------------------------------------------------------------
Parameters SliceTriangleGeometryFilter::parameters() const
{
  Parameters params;

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insertLinkableParameter(std::make_unique<ChoicesParameter>(k_SliceRange_Key, "Slice Range", "Type of slice range to use, either Full Range or User Defined Range", 0,
                                                                    ChoicesParameter::ChoicesType{"Full Range", "User Defined Range"}));
  params.insert(std::make_unique<Float32ParameterType>(k_Zstart_Key, "Slicing Start", "The z axis start value. Only needed for 'User Defined Range'", 0.0f));
  params.insert(std::make_unique<Float32ParameterType>(k_Zend_Key, "Slicing End", "The z axis stop value. Only needed for 'User Defined Range'", 0.0f));
  params.insert(std::make_unique<Float32ParameterType>(k_SliceResolution_Key, "Slice Spacing", "The spacing between slices", 1.0f));

  params.insertSeparator(Parameters::Separator{"Input Geometry"});

  params.insert(std::make_unique<GeometrySelectionParameter>(k_TriangleGeometryDataPath_Key, "Triangle Geometry", "The input triangle geometry to be sliced", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Triangle}));

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Optional Input Region Ids"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_HaveRegionIds_Key, "Have Region Ids", "Whether to supply an id array that propagates to the created edges", false));
  params.insert(std::make_unique<ArraySelectionParameter>(k_RegionIdArrayPath_Key, "Region Ids", "Optional identifier array, if Have Region Ids is selected", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::int32}, ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Output Edge Geometry"});
  params.insert(std::make_unique<DataGroupCreationParameter>(k_OutputEdgeGeometryPath_Key, "Created Edge Geometry", "The name of the created Edge Geometry", DataPath({"Edge Geometry"})));
  params.insert(std::make_unique<DataObjectNameParameter>(k_EdgeAttributeMatrixName_Key, "Edge Attribute Matrix", "Attribute Matrix to store information about the created edges", "Edge Data"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_SliceIdArrayName_Key, "Slice Ids", "Identifies the slice to which each edge belongs", "Slice Ids"));
  params.insert(
      std::make_unique<DataObjectNameParameter>(k_SliceAttributeMatrixName_Key, "Slice Attribute Matrix", "Attribute Matrix to store information about the created edges", "Slice Feature Data"));

  // Associate the Linkable Parameter(s) to the children parameters that they control
  params.linkParameters(k_HaveRegionIds_Key, k_RegionIdArrayPath_Key, true);

  params.linkParameters(k_SliceRange_Key, k_Zstart_Key, slice_triangle_geometry::constants::k_UserDefinedRange);
  params.linkParameters(k_SliceRange_Key, k_Zend_Key, slice_triangle_geometry::constants::k_UserDefinedRange);
  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType SliceTriangleGeometryFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType SliceTriangleGeometryFilter::clone() const
{
  return std::make_unique<SliceTriangleGeometryFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult SliceTriangleGeometryFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                    const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pSliceRangeValue = filterArgs.value<ChoicesParameter::ValueType>(k_SliceRange_Key);
  auto pZStartValue = filterArgs.value<float32>(k_Zstart_Key);
  auto pZEndValue = filterArgs.value<float32>(k_Zend_Key);
  auto pHaveRegionIdsValue = filterArgs.value<bool>(k_HaveRegionIds_Key);
  auto pCADDataContainerNameValue = filterArgs.value<DataPath>(k_TriangleGeometryDataPath_Key);
  auto pRegionIdArrayPathValue = filterArgs.value<DataPath>(k_RegionIdArrayPath_Key);
  auto pSliceDataContainerNameValue = filterArgs.value<DataGroupCreationParameter::ValueType>(k_OutputEdgeGeometryPath_Key);
  auto pEdgeAttributeMatrixNameValue = filterArgs.value<DataObjectNameParameter::ValueType>(k_EdgeAttributeMatrixName_Key);
  auto pSliceIdArrayNameValue = filterArgs.value<DataObjectNameParameter::ValueType>(k_SliceIdArrayName_Key);
  auto pSliceAttributeMatrixNameValue = filterArgs.value<DataObjectNameParameter::ValueType>(k_SliceAttributeMatrixName_Key);

  Result<OutputActions> resultOutputActions;

  if(pSliceRangeValue == slice_triangle_geometry::constants::k_UserDefinedRange)
  {
    if(pZStartValue >= pZEndValue)
    {
      return MakePreflightErrorResult(-62100, "Z end range must be larger than Z start range.");
    }
  }

  const auto pSliceResolutionValue = filterArgs.value<float32>(k_SliceResolution_Key);
  if(!std::isfinite(pSliceResolutionValue) || pSliceResolutionValue <= 0.0f)
  {
    return MakePreflightErrorResult(-62103, fmt::format("Slice Spacing must be a finite value greater than 0. Value given: {}", pSliceResolutionValue));
  }

  const auto& triGeom = dataStructure.getDataRefAs<TriangleGeom>(pCADDataContainerNameValue);

  // create the edge geometry
  {
    auto createGeometryAction = std::make_unique<CreateEdgeGeometryActionType>(pSliceDataContainerNameValue, 1, 2, INodeGeometry0D::k_VertexAttributeMatrixName, pEdgeAttributeMatrixNameValue,
                                                                               EdgeGeom::k_SharedVertexListName, EdgeGeom::k_SharedEdgeListName, triGeom.getUnits());
    resultOutputActions.value().appendAction(std::move(createGeometryAction));
  }

  const TupleShapeType tDims({1});
  const std::vector<size_t> compDims = {1};
  {
    DataPath path = pSliceDataContainerNameValue.createChildPath(pEdgeAttributeMatrixNameValue).createChildPath(pSliceIdArrayNameValue);
    auto createArray = std::make_unique<CreateArrayAction>(DataType::int32, tDims, compDims, path);
    resultOutputActions.value().appendAction(std::move(createArray));
  }

  if(pHaveRegionIdsValue)
  {
    const auto& regionIds = dataStructure.getDataRefAs<Int32ArrayType>(pRegionIdArrayPathValue);
    const auto regionIdsCount = regionIds.getNumberOfTuples();
    if(regionIdsCount.has_value() && regionIdsCount->value != triGeom.getNumberOfFaces())
    {
      return MakePreflightErrorResult(-62104, fmt::format("Region Ids '{}' has {} tuples but the Triangle Geometry '{}' has {} faces. Select a face (triangle) array.",
                                                          pRegionIdArrayPathValue.toString(), regionIdsCount->value, pCADDataContainerNameValue.toString(), triGeom.getNumberOfFaces()));
    }

    DataPath path = pSliceDataContainerNameValue.createChildPath(pEdgeAttributeMatrixNameValue).createChildPath(pRegionIdArrayPathValue.getTargetName());
    auto createArray = std::make_unique<CreateArrayAction>(DataType::int32, tDims, compDims, path);
    resultOutputActions.value().appendAction(std::move(createArray));
  }

  DataPath featureSliceAttrMatPath = pSliceDataContainerNameValue.createChildPath(pSliceAttributeMatrixNameValue);
  {
    auto createAttributeMatrixAction = std::make_unique<CreateAttributeMatrixAction>(featureSliceAttrMatPath, tDims);
    resultOutputActions.value().appendAction(std::move(createAttributeMatrixAction));
  }

  // Return both the resultOutputActions and the preflightUpdatedValues via std::move()
  return {.output_actions = std::move(resultOutputActions)};
}

//------------------------------------------------------------------------------
Result<> SliceTriangleGeometryFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                  const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  SliceTriangleGeometryInputValues inputValues;

  inputValues.slice_range = filterArgs.value<ChoicesParameter::ValueType>(k_SliceRange_Key);
  inputValues.zstart = filterArgs.value<float32>(k_Zstart_Key);
  inputValues.zend = filterArgs.value<float32>(k_Zend_Key);
  inputValues.slice_resolution = filterArgs.value<float32>(k_SliceResolution_Key);
  inputValues.have_region_ids = filterArgs.value<bool>(k_HaveRegionIds_Key);
  inputValues.cad_data_container_name = filterArgs.value<DataPath>(k_TriangleGeometryDataPath_Key);
  inputValues.region_id_array_path = filterArgs.value<DataPath>(k_RegionIdArrayPath_Key);
  inputValues.slice_data_container_name = filterArgs.value<DataGroupCreationParameter::ValueType>(k_OutputEdgeGeometryPath_Key);
  inputValues.edge_attribute_matrix_name = filterArgs.value<DataObjectNameParameter::ValueType>(k_EdgeAttributeMatrixName_Key);
  inputValues.slice_id_array_name = filterArgs.value<DataObjectNameParameter::ValueType>(k_SliceIdArrayName_Key);
  inputValues.slice_attribute_matrix_name = filterArgs.value<DataObjectNameParameter::ValueType>(k_SliceAttributeMatrixName_Key);

  auto result = SliceTriangleGeometry(dataStructure, messageHandler, shouldCancel, &inputValues)();
  if(result.valid() && dataStructure.getDataRefAs<TriangleGeom>(inputValues.cad_data_container_name).getNumberOfFaces() == 0)
  {
    result.warnings().push_back(
        Warning{.code = -62105, .message = fmt::format("The Triangle Geometry '{}' has no triangles, so there is nothing to slice.", inputValues.cad_data_container_name.toString())});
  }
  return result;
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_SliceRange_Key = "SliceRange";
constexpr StringLiteralType k_Zstart_Key = "Zstart";
constexpr StringLiteralType k_Zend_Key = "Zend";
constexpr StringLiteralType k_SliceResolution_Key = "SliceResolution";
constexpr StringLiteralType k_HaveRegionIds_Key = "HaveRegionIds";
constexpr StringLiteralType k_RegionIdArrayPath_Key = "RegionIdArrayPath";

constexpr StringLiteralType k_TriangleGeometryDataPath_Key = "CADDataContainerName";

constexpr StringLiteralType k_OutputEdgeGeometryPath_Key = "SliceDataContainerName";
constexpr StringLiteralType k_EdgeAttributeMatrixName_Key = "EdgeAttributeMatrixName";

constexpr StringLiteralType k_SliceAttributeMatrixName_Key = "SliceAttributeMatrixName";
constexpr StringLiteralType k_SliceIdArrayName_Key = "SliceIdArrayName";
} // namespace simpl
} // namespace

//------------------------------------------------------------------------------
Result<Arguments> SliceTriangleGeometryFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = SliceTriangleGeometryFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedChoicesFilterParameterConverter>(args, json, simpl::k_SliceRange_Key, k_SliceRange_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatFilterParameterConverter<float32>>(args, json, simpl::k_Zstart_Key, k_Zstart_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatFilterParameterConverter<float32>>(args, json, simpl::k_Zend_Key, k_Zend_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatFilterParameterConverter<float32>>(args, json, simpl::k_SliceResolution_Key, k_SliceResolution_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::BooleanFilterParameterConverter>(args, json, simpl::k_HaveRegionIds_Key, k_HaveRegionIds_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_RegionIdArrayPath_Key, k_RegionIdArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_TriangleGeometryDataPath_Key, k_TriangleGeometryDataPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::StringToDataPathFilterParameterConverter>(args, json, simpl::k_OutputEdgeGeometryPath_Key, k_OutputEdgeGeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_EdgeAttributeMatrixName_Key, k_EdgeAttributeMatrixName_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_SliceAttributeMatrixName_Key, k_SliceAttributeMatrixName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_SliceIdArrayName_Key, k_SliceIdArrayName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}

} // namespace nx::core
