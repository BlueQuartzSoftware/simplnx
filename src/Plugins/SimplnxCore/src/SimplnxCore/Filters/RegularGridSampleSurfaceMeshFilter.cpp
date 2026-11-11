#include "RegularGridSampleSurfaceMeshFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/RegularGridSampleSurfaceMesh.hpp"
#include "SurfaceNetsFilter.hpp"

#include "simplnx/Common/DataTypeUtilities.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/GeometryHelpers.hpp"
#include "simplnx/Utilities/GeometryUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <cmath>
#include <sstream>

using namespace nx::core;

namespace
{
constexpr int32 k_CreationOriginFinite = -86112;

RegularGridSampleSurfaceMeshFilter::GeometryOption ConvertIndexToGeometryOption(RegularGridSampleSurfaceMeshFilter::GeometryOption value)
{
  switch(value)
  {
  case RegularGridSampleSurfaceMeshFilter::GeometryOption::Create:
    return RegularGridSampleSurfaceMeshFilter::GeometryOption::Create;

  case RegularGridSampleSurfaceMeshFilter::GeometryOption::UseExisting:
    return RegularGridSampleSurfaceMeshFilter::GeometryOption::UseExisting;
  }
  throw std::runtime_error(fmt::format("RegularGridSampleSurfaceMeshFilter: Invalid value '{}' for GeometryOption", to_underlying(value)));
}
/**
 * @brief Checks the active spatial parameter domains before output actions.
 * @param origin Gives creation coordinates in XYZ order.
 * @pre origin has three components.
 * @return The first active parameter error, otherwise success.
 */
Result<> ValidateCreationOrigin(nonstd::span<const float32> origin)
{
  return geometry_utilities::ValidateFiniteVector(origin, "Origin", k_CreationOriginFinite);
}
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string RegularGridSampleSurfaceMeshFilter::name() const
{
  return FilterTraits<RegularGridSampleSurfaceMeshFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string RegularGridSampleSurfaceMeshFilter::className() const
{
  return FilterTraits<RegularGridSampleSurfaceMeshFilter>::className;
}

//------------------------------------------------------------------------------
Uuid RegularGridSampleSurfaceMeshFilter::uuid() const
{
  return FilterTraits<RegularGridSampleSurfaceMeshFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string RegularGridSampleSurfaceMeshFilter::humanName() const
{
  return "Sample Triangle Geometry on Regular Grid";
}

//------------------------------------------------------------------------------
std::vector<std::string> RegularGridSampleSurfaceMeshFilter::defaultTags() const
{
  return {className(), "Sampling", "Spacing"};
}

//------------------------------------------------------------------------------
Parameters RegularGridSampleSurfaceMeshFilter::parameters() const
{
  Parameters params;

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insertLinkableParameter(std::make_unique<ChoicesParameter>(k_UseExistingGeometry_Key, "Use existing geometry", "Should the filter create a new geometry or use an existing one",
                                                                    to_underlying(GeometryOption::Create), ChoicesParameter::ChoicesType{"Create geometry", "Use existing geometry"}));
  params.insert(std::make_unique<VectorUInt64ParameterType>(k_Dimensions_Key, "Dimensions (Voxels)", "The dimensions of the created Image geometry", std::vector<uint64>{128, 128, 128},
                                                            std::vector<std::string>{"x", "y", "z"}));
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_Origin_Key, "Origin", "The origin of the created Image geometry", std::vector<float32>{0.0F, 0.0F, 0.0F},
                                                             std::vector<std::string>{"x", "y", "z"}));
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_Spacing_Key, "Spacing", "The spacing of the created Image geometry", std::vector<float32>{1.0F, 1.0F, 1.0F},
                                                             std::vector<std::string>{"x", "y", "z"}));
  params.insert(std::make_unique<ChoicesParameter>(k_LengthUnit_Key, "Length Units (For Description Only)", "The units to be displayed below", to_underlying(IGeometry::LengthUnit::Micrometer),
                                                   IGeometry::GetAllLengthUnitStrings()));

  params.insertSeparator(Parameters::Separator{"Input Data Objects"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_TriangleGeometryPath_Key, "Triangle Geometry", "The geometry to be sampled onto grid", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{GeometrySelectionParameter::AllowedType ::Triangle}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_SurfaceMeshFaceLabelsArrayPath_Key, "Face Labels/Part Numbers",
                                                          "Array specifying which Features are on either side of each Face. Accepts 1-component (single part number per face) or 2-component arrays.",
                                                          DataPath{}, nx::core::GetIntegerDataTypes(), ArraySelectionParameter::AllowedComponentShapesType{{1}, {2}}));
  params.insert(std::make_unique<GeometrySelectionParameter>(k_ExistingImageGeomPath_Key, "Image Geometry", "The path to the existing image geometry to use", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{GeometrySelectionParameter::AllowedType::Image}));

  params.insertSeparator(Parameters::Separator{"Output Image Geometry"});
  params.insert(std::make_unique<DataGroupCreationParameter>(k_ImageGeomPath_Key, "Image Geometry", "The name and path for the image geometry to be created", DataPath{}));
  params.insertSeparator(Parameters::Separator{"Output Cell Attribute Matrix"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_CellAMName_Key, "Cell Attribute Matrix", "The name for the cell data Attribute Matrix within the Image geometry", "Cell Data"));
  params.insertSeparator(Parameters::Separator{"Output Cell Data"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseCustomOutputType_Key, "Use Custom Output Type",
                                                                 "If true user will be prompted for desired output type, else Face Labels/Part Numbers type will be used", false));
  params.insert(std::make_unique<ChoicesParameter>(k_OutputType_Key, "Output Type for Feature Ids", "The data type for the `Feature Ids` array",
                                                   static_cast<ChoicesParameter::ValueType>(to_underlying(DataType::int32)), GetIntegerDataTypesAsHumanStrings()));
  params.insert(std::make_unique<DataObjectNameParameter>(k_FeatureIdsArrayName_Key, "Feature Ids", "The name for the feature ids array in cell data Attribute Matrix", "Feature Ids"));

  params.linkParameters(k_UseCustomOutputType_Key, k_OutputType_Key, true);

  params.linkParameters(k_UseExistingGeometry_Key, k_Dimensions_Key, to_underlying(GeometryOption::Create));
  params.linkParameters(k_UseExistingGeometry_Key, k_Origin_Key, to_underlying(GeometryOption::Create));
  params.linkParameters(k_UseExistingGeometry_Key, k_Spacing_Key, to_underlying(GeometryOption::Create));
  params.linkParameters(k_UseExistingGeometry_Key, k_LengthUnit_Key, to_underlying(GeometryOption::Create));
  params.linkParameters(k_UseExistingGeometry_Key, k_ImageGeomPath_Key, to_underlying(GeometryOption::Create));
  params.linkParameters(k_UseExistingGeometry_Key, k_CellAMName_Key, to_underlying(GeometryOption::Create));

  params.linkParameters(k_UseExistingGeometry_Key, k_ExistingImageGeomPath_Key, to_underlying(GeometryOption::UseExisting));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType RegularGridSampleSurfaceMeshFilter::parametersVersion() const
{
  return 4;

  // Version 3->4
  // Description:
  // Expanded acceptable output types
  // Change 1:
  // Added - k_UseCustomOutputType_Key = "use_custom_output_type";
  // Solution - default functionality disables this so no change needed
  //
  // Change 2:
  // Added - k_OutputType_Key = "output_type_index";
  // Solution - accept default value for k_UseCustomOutputType_Key or manually set it to false
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType RegularGridSampleSurfaceMeshFilter::clone() const
{
  return std::make_unique<RegularGridSampleSurfaceMeshFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult RegularGridSampleSurfaceMeshFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                           const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pSurfaceMeshFaceLabelsArrayPathValue = filterArgs.value<DataPath>(k_SurfaceMeshFaceLabelsArrayPath_Key);
  auto pTriangleGeometryPathValue = filterArgs.value<DataPath>(k_TriangleGeometryPath_Key);
  auto pDimensionsValue = filterArgs.value<VectorUInt64ParameterType::ValueType>(k_Dimensions_Key);
  auto pSpacingValue = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_Spacing_Key);
  auto pOriginValue = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_Origin_Key);
  auto pLengthUnitValue = filterArgs.value<ChoicesParameter::ValueType>(k_LengthUnit_Key);
  auto pImageGeomPathValue = filterArgs.value<DataPath>(k_ImageGeomPath_Key);
  auto pCellAMNameValue = filterArgs.value<std::string>(k_CellAMName_Key);
  auto pFeatureIdsArrayNameValue = filterArgs.value<std::string>(k_FeatureIdsArrayName_Key);
  auto geometryOptionIndex = static_cast<GeometryOption>(filterArgs.value<ChoicesParameter::ValueType>(k_UseExistingGeometry_Key));
  auto existingImageGeomPathValue = filterArgs.value<DataPath>(k_ExistingImageGeomPath_Key);
  auto pUseCustomOutputType = filterArgs.value<BoolParameter::ValueType>(k_UseCustomOutputType_Key);
  auto pOutputTypeValue = filterArgs.value<ChoicesParameter::ValueType>(k_OutputType_Key);

  Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  DataPath cellAttributeMatrixPath;
  ShapeType tupleDims;

  const auto& triangleGeom = dataStructure.getDataRefAs<TriangleGeom>(pTriangleGeometryPathValue);
  const auto* faceAttributeMatrixPtr = triangleGeom.getFaceAttributeMatrix();
  if(faceAttributeMatrixPtr == nullptr || !IsChildOfAttributeMatrix(dataStructure, pSurfaceMeshFaceLabelsArrayPathValue, *faceAttributeMatrixPtr))
  {
    return {.output_actions =
                MakeErrorResult<OutputActions>(-11803, fmt::format("The **Face Labels/Part Numbers** DataArray '{}' must belong to the Face Data Attribute Matrix of **Triangle Geometry** '{}'. "
                                                                   "Select a Triangle Geometry with a Face Data Attribute Matrix and a DataArray from that Attribute Matrix.",
                                                                   pSurfaceMeshFaceLabelsArrayPathValue.toString(), pTriangleGeometryPathValue.toString()))};
  }

  if(geometryOptionIndex == GeometryOption::Create)
  {
    if(auto validation = ValidateCreationOrigin(pOriginValue); validation.invalid())
    {
      return {ConvertResultTo<OutputActions>(std::move(validation), {})};
    }

    if(!(std::isfinite(pSpacingValue[0]) && pSpacingValue[0] > 0.0F) || !(std::isfinite(pSpacingValue[1]) && pSpacingValue[1] > 0.0F) || !(std::isfinite(pSpacingValue[2]) && pSpacingValue[2] > 0.0F))
    {
      return {.output_actions = MakeErrorResult<OutputActions>(-11802, fmt::format("**Spacing** must be a finite value greater than zero on every axis when creating an Image Geometry. "
                                                                                   "Received X={}, Y={}, Z={}. Set each spacing component to a finite positive value.",
                                                                                   pSpacingValue[0], pSpacingValue[1], pSpacingValue[2]))};
    }

    tupleDims = {static_cast<usize>(pDimensionsValue[0]), static_cast<usize>(pDimensionsValue[1]), static_cast<usize>(pDimensionsValue[2])};

    auto createDataGroupAction = std::make_unique<CreateImageGeometryAction>(pImageGeomPathValue, tupleDims, std::vector<float32>(pOriginValue), std::vector<float32>(pSpacingValue), pCellAMNameValue);
    resultOutputActions.value().appendAction(std::move(createDataGroupAction));

    cellAttributeMatrixPath = pImageGeomPathValue.createChildPath(pCellAMNameValue);

    preflightUpdatedValues.push_back({"Input Geometry Info", geometry_helpers::description::GenerateGeometryInfo(tupleDims, pSpacingValue, pOriginValue, IGeometry::LengthUnit(pLengthUnitValue))});
    // Flip the dimensions
    tupleDims = {static_cast<usize>(pDimensionsValue[2]), static_cast<usize>(pDimensionsValue[1]), static_cast<usize>(pDimensionsValue[0])};
  }
  else
  {
    const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(existingImageGeomPathValue);
    cellAttributeMatrixPath = imageGeom.getCellDataPath();
    tupleDims = imageGeom.getCellDataRef().getShape();
  }

  // Create Feature Ids with user supplied type
  auto outputType = static_cast<DataType>(pOutputTypeValue);
  if(!pUseCustomOutputType)
  {
    // Create Feature Ids array with the same type as the input Face Labels array, but always single component
    const auto& faceLabelsArray = dataStructure.getDataRefAs<IDataArray>(pSurfaceMeshFaceLabelsArrayPathValue);
    outputType = faceLabelsArray.getDataType();
  }
  DataPath featIdsPath = cellAttributeMatrixPath.createChildPath(pFeatureIdsArrayNameValue);
  {
    auto createDataGroupAction = std::make_unique<CreateArrayAction>(outputType, tupleDims, ShapeType{1}, featIdsPath);
    resultOutputActions.value().appendAction(std::move(createDataGroupAction));
  }

  // Return both the resultOutputActions and the preflightUpdatedValues via std::move()
  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> RegularGridSampleSurfaceMeshFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                         const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  RegularGridSampleSurfaceMeshInputValues inputValues;

  auto geometryOptionIndex = static_cast<GeometryOption>(filterArgs.value<ChoicesParameter::ValueType>(k_UseExistingGeometry_Key));

  auto featureIdsArrayName = filterArgs.value<std::string>(k_FeatureIdsArrayName_Key);

  if(geometryOptionIndex == GeometryOption::Create)
  {
    auto imageGeomPath = filterArgs.value<DataPath>(k_ImageGeomPath_Key);

    inputValues.dimensions = filterArgs.value<VectorUInt64ParameterType::ValueType>(k_Dimensions_Key);
    inputValues.spacing = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_Spacing_Key);
    inputValues.origin = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_Origin_Key);
    inputValues.feature_ids_array_path = imageGeomPath.createChildPath(filterArgs.value<std::string>(k_CellAMName_Key)).createChildPath(featureIdsArrayName);
    inputValues.image_geometry_output_path = imageGeomPath;
  }
  else
  {
    auto existingImageGeomPathValue = filterArgs.value<DataPath>(k_ExistingImageGeomPath_Key);
    const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(existingImageGeomPathValue);
    inputValues.dimensions = imageGeom.getDimensions().toContainer<VectorUInt64ParameterType::ValueType>();
    inputValues.spacing = imageGeom.getSpacing().toContainer<VectorFloat32ParameterType::ValueType>();
    inputValues.origin = imageGeom.getOrigin().toContainer<VectorFloat32ParameterType::ValueType>();
    inputValues.image_geometry_output_path = existingImageGeomPathValue;
    inputValues.feature_ids_array_path = imageGeom.getCellDataPath().createChildPath(featureIdsArrayName);
  }

  inputValues.triangle_geometry_path = filterArgs.value<DataPath>(k_TriangleGeometryPath_Key);
  inputValues.surface_mesh_face_labels_array_path = filterArgs.value<DataPath>(k_SurfaceMeshFaceLabelsArrayPath_Key);

  return RegularGridSampleSurfaceMesh(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_SurfaceMeshFaceLabelsArrayPathKey = "SurfaceMeshFaceLabelsArrayPath";
constexpr StringLiteralType k_DimensionsKey = "Dimensions";
constexpr StringLiteralType k_SpacingKey = "Spacing";
constexpr StringLiteralType k_ResolutionKey = "Resolution";
constexpr StringLiteralType k_OriginKey = "Origin";
constexpr StringLiteralType k_LengthUnitKey = "LengthUnit";
constexpr StringLiteralType k_DataContainerNameKey = "DataContainerName";
constexpr StringLiteralType k_CellAttributeMatrixNameKey = "CellAttributeMatrixName";
constexpr StringLiteralType k_FeatureIdsArrayNameKey = "FeatureIdsArrayName";
constexpr StringLiteralType k_XPointsKey = "XPoints";
constexpr StringLiteralType k_YPointsKey = "YPoints";
constexpr StringLiteralType k_ZPointsKey = "ZPoints";
} // namespace simpl
} // namespace

Result<Arguments> RegularGridSampleSurfaceMeshFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = RegularGridSampleSurfaceMeshFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_SurfaceMeshFaceLabelsArrayPathKey, k_TriangleGeometryPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SurfaceMeshFaceLabelsArrayPathKey, k_SurfaceMeshFaceLabelsArrayPath_Key));
  Result<> dimsResult = simpl_conversion::ConvertParameter<simpl_conversion::UInt64Vec3FilterParameterConverterType>(args, json, simpl::k_DimensionsKey, k_Dimensions_Key);
  if(dimsResult.invalid())
  {
    // 6.5 stores dims as 3 parameter
    results.push_back(
        simpl_conversion::Convert3Parameters<simpl_conversion::UInt64ToVec3FilterParameterConverterType>(args, json, simpl::k_XPointsKey, simpl::k_YPointsKey, simpl::k_ZPointsKey, k_Dimensions_Key));
  }
  Result<> spacingResult = simpl_conversion::ConvertParameter<simpl_conversion::FloatVec3FilterParameterConverterType>(args, json, simpl::k_SpacingKey, k_Spacing_Key);
  if(spacingResult.invalid())
  {
    // 6.5 key for spacing was named resolution
    results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatVec3FilterParameterConverterType>(args, json, simpl::k_ResolutionKey, k_Spacing_Key));
  }
  else
  {
    results.push_back(std::move(spacingResult));
  }
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatVec3FilterParameterConverterType>(args, json, simpl::k_OriginKey, k_Origin_Key));
  Result<> lengthResult = simpl_conversion::ConvertParameter<simpl_conversion::ChoiceFilterParameterConverter>(args, json, simpl::k_LengthUnitKey, k_LengthUnit_Key);
  if(lengthResult.valid())
  {
    // This parameter does not appear in 6.5, thus we only include it in the output if it's valid
    results.push_back(std::move(lengthResult));
  }
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DCPathBuilderFilterParameterConverter>(args, json, simpl::k_DataContainerNameKey, k_ImageGeomPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_CellAttributeMatrixNameKey, k_CellAMName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_FeatureIdsArrayNameKey, k_FeatureIdsArrayName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
