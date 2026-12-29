#include "ComputeFeatureSizesFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/ComputeFeatureSizes.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/IGridGeometry.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/AttributeMatrixSelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <algorithm>

namespace nx::core
{
namespace
{
constexpr int32 k_InvalidInputDimensions = -74770;
} // namespace

std::string ComputeFeatureSizesFilter::name() const
{
  return FilterTraits<ComputeFeatureSizesFilter>::name;
}

std::string ComputeFeatureSizesFilter::className() const
{
  return FilterTraits<ComputeFeatureSizesFilter>::className;
}

Uuid ComputeFeatureSizesFilter::uuid() const
{
  return FilterTraits<ComputeFeatureSizesFilter>::uuid;
}

std::string ComputeFeatureSizesFilter::humanName() const
{
  return "Compute Feature Sizes";
}

//------------------------------------------------------------------------------
std::vector<std::string> ComputeFeatureSizesFilter::defaultTags() const
{
  return {className(), "Statistics", "Morphological", "Feature Calculation", "Find Feature Sizes"};
}

Parameters ComputeFeatureSizesFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<BoolParameter>(k_SaveElementSizes_Key, "Generate Missing Element Sizes",
                                                "If checked this will generate and store the element sizes ONLY if the geometry does not already contain them.", false));

  params.insertSeparator(Parameters::Separator{"Input Cell Data"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_GeometryPath_Key, "Input Grid Geometry", "DataPath to input Image or Rectilinear Grid Geometry", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image, IGeometry::Type::RectGrid}));

  params.insert(std::make_unique<ArraySelectionParameter>(k_CellFeatureIdsArrayPath_Key, "Cell Feature Ids", "Specifies to which feature each cell belongs.", DataPath({"Cell Data", "FeatureIds"}),
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insertSeparator(Parameters::Separator{"Input Feature Data"});
  params.insert(std::make_unique<AttributeMatrixSelectionParameter>(k_CellFeatureAttributeMatrixPath_Key, "Feature Attribute Matrix", "Feature Attribute Matrix of the selected Feature Ids",
                                                                    DataPath({"Cell Feature Data"})));

  params.insertSeparator(Parameters::Separator{"Output Feature Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_EquivalentDiametersName_Key, "Feature Equivalent Diameters Name",
                                                          "Name of the array that will store the equivalent spherical/circular diameters of each feature", "EquivalentDiameters"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_NumElementsName_Key, "Feature Voxel Counts Name", "Name of the array that will store the number of voxels per feature", "NumElements"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_VolumesName_Key, "Volumes/Area Name", "Name of the array that will store the volumes/area of each feature", "Volumes"));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ComputeFeatureSizesFilter::parametersVersion() const
{
  return 2;
  // Version 1 -> 2
  // Description:
  // Enabled RectGrid Geom for Input Grid Geom (key: "input_image_geometry_path")
  //
  // Change 1:
  // Expanded existing parameter acceptable types
  // Solution - No change needed;
}

IFilter::UniquePointerType ComputeFeatureSizesFilter::clone() const
{
  return std::make_unique<ComputeFeatureSizesFilter>();
}

IFilter::PreflightResult ComputeFeatureSizesFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                  const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto geometryPath = filterArgs.value<DataPath>(k_GeometryPath_Key);

  auto featureIdsPath = filterArgs.value<DataPath>(k_CellFeatureIdsArrayPath_Key);
  auto featureAttributeMatrixPath = filterArgs.value<DataPath>(k_CellFeatureAttributeMatrixPath_Key);
  auto volumesName = filterArgs.value<std::string>(k_VolumesName_Key);
  auto equivalentDiametersName = filterArgs.value<std::string>(k_EquivalentDiametersName_Key);
  auto numElementsName = filterArgs.value<std::string>(k_NumElementsName_Key);
  auto tupleCountResult = ValidateCellTupleCount(dataStructure, geometryPath, {featureIdsPath}, -74771);
  if(tupleCountResult.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(std::move(tupleCountResult), {})};
  }

  DataPath volumesPath = featureAttributeMatrixPath.createChildPath(volumesName);
  DataPath equivalentDiametersPath = featureAttributeMatrixPath.createChildPath(equivalentDiametersName);
  DataPath numElementsPath = featureAttributeMatrixPath.createChildPath(numElementsName);

  const auto& gridGeom = dataStructure.getDataRefAs<IGridGeometry>(geometryPath);
  if(std::ranges::count(gridGeom.getActiveAxes(), true) < 2)
  {
    return MakePreflightErrorResult(
        k_InvalidInputDimensions,
        fmt::format("This filter requires at least 2 valid dimensions (more than one cell) in the {} '{}', but its dimensions are ({}). Two or more 1's were found. Select a 3D grid or a 2D grid that "
                    "has only one dimension equal to 1.",
                    gridGeom.getGeomType() == IGeometry::Type::Image ? "Image Geometry" : "Rectilinear Grid Geometry", geometryPath.toString(),
                    string_utilities::FormatDimensions3D(gridGeom.getDimensions())));
  }

  const auto& featAttributeMatrix = dataStructure.getDataRefAs<AttributeMatrix>(featureAttributeMatrixPath);

  ShapeType tupleDimensions = featAttributeMatrix.getShape();
  usize numberOfComponents = 1;

  auto createVolumesAction = std::make_unique<CreateArrayAction>(DataType::float32, tupleDimensions, std::vector<usize>{numberOfComponents}, volumesPath);
  auto createEquivalentDiametersAction = std::make_unique<CreateArrayAction>(DataType::float32, tupleDimensions, std::vector<usize>{numberOfComponents}, equivalentDiametersPath);
  auto createNumElementsAction = std::make_unique<CreateArrayAction>(DataType::int32, tupleDimensions, std::vector<usize>{numberOfComponents}, numElementsPath);

  OutputActions actions;
  actions.appendAction(std::move(createVolumesAction));
  actions.appendAction(std::move(createEquivalentDiametersAction));
  actions.appendAction(std::move(createNumElementsAction));

  return {.output_actions = {std::move(actions)}};
}

Result<> ComputeFeatureSizesFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ComputeFeatureSizesInputValues inputValues;

  inputValues.equivalent_diameters_name = filterArgs.value<DataObjectNameParameter::ValueType>(k_EquivalentDiametersName_Key);
  inputValues.feature_attribute_matrix_path = filterArgs.value<AttributeMatrixSelectionParameter::ValueType>(k_CellFeatureAttributeMatrixPath_Key);
  inputValues.feature_ids_path = filterArgs.value<ArraySelectionParameter::ValueType>(k_CellFeatureIdsArrayPath_Key);
  inputValues.input_image_geometry_path = filterArgs.value<GeometrySelectionParameter::ValueType>(k_GeometryPath_Key);
  inputValues.num_elements_name = filterArgs.value<DataObjectNameParameter::ValueType>(k_NumElementsName_Key);
  inputValues.save_element_sizes = filterArgs.value<BoolParameter::ValueType>(k_SaveElementSizes_Key);
  inputValues.volumes_name = filterArgs.value<DataObjectNameParameter::ValueType>(k_VolumesName_Key);

  return ComputeFeatureSizes(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_SaveElementSizesKey = "SaveElementSizes";
constexpr StringLiteralType k_FeatureIdsArrayPathKey = "FeatureIdsArrayPath";
constexpr StringLiteralType k_FeatureAttributeMatrixNameKey = "FeatureAttributeMatrixName";
constexpr StringLiteralType k_EquivalentDiametersArrayNameKey = "EquivalentDiametersArrayName";
constexpr StringLiteralType k_NumElementsArrayNameKey = "NumElementsArrayName";
constexpr StringLiteralType k_VolumesArrayNameKey = "VolumesArrayName";
} // namespace simpl
} // namespace

Result<Arguments> ComputeFeatureSizesFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ComputeFeatureSizesFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::BooleanFilterParameterConverter>(args, json, simpl::k_SaveElementSizesKey, k_SaveElementSizes_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_FeatureIdsArrayPathKey, k_GeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_FeatureIdsArrayPathKey, k_CellFeatureIdsArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixSelectionFilterParameterConverter>(args, json, simpl::k_FeatureAttributeMatrixNameKey, k_CellFeatureAttributeMatrixPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_EquivalentDiametersArrayNameKey, k_EquivalentDiametersName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_NumElementsArrayNameKey, k_NumElementsName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_VolumesArrayNameKey, k_VolumesName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
