#include "ComputeSurfaceAreaToVolumeFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/ComputeSurfaceAreaToVolume.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Output.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"

#include "simplnx/Utilities/SIMPLConversion.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include "simplnx/Parameters/GeometrySelectionParameter.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <utility>

using namespace nx::core;

namespace
{
constexpr int32 k_TooFewActiveAxes = -12808;
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ComputeSurfaceAreaToVolumeFilter::name() const
{
  return FilterTraits<ComputeSurfaceAreaToVolumeFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ComputeSurfaceAreaToVolumeFilter::className() const
{
  return FilterTraits<ComputeSurfaceAreaToVolumeFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ComputeSurfaceAreaToVolumeFilter::uuid() const
{
  return FilterTraits<ComputeSurfaceAreaToVolumeFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ComputeSurfaceAreaToVolumeFilter::humanName() const
{
  return "Compute Surface Area to Volume & Sphericity";
}

//------------------------------------------------------------------------------
std::vector<std::string> ComputeSurfaceAreaToVolumeFilter::defaultTags() const
{
  return {className(), "Statistics", "Morphological", "Volumes", "Surface Area", "Find", "Generate", "Calculate", "Determine"};
}

//------------------------------------------------------------------------------
Parameters ComputeSurfaceAreaToVolumeFilter::parameters() const
{
  Parameters params;

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insertLinkableParameter(
      std::make_unique<BoolParameter>(k_CalculateSphericity_Key, "Calculate Sphericity", "Whether or not to calculate the sphericity (3D image) or circularity (2D image) of each Feature", false));

  params.insertSeparator(Parameters::Separator{"Input Cell Data"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_SelectedImageGeometryPath_Key, "Selected Image Geometry", "The target geometry", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_CellFeatureIdsArrayPath_Key, "Cell Feature Ids", "Specifies to which feature each cell belongs.", DataPath({"Cell Data", "FeatureIds"}),
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insertSeparator(Parameters::Separator{"Input Feature Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_NumCellsArrayPath_Key, "Number of Cells",
                                                          "Number of Cells that are owned by the Feature. This value does not place any distinction between Cells that may be of a different size",
                                                          DataPath({"Cell Feature Data", "NumElements"}), GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insertSeparator(Parameters::Separator{"Output Feature Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_SurfaceAreaVolumeRatioArrayName_Key, "Surface Area to Volume Ratio",
                                                          "Ratio of surface area to volume (3D image) or of boundary length to area (2D image) for each Feature. The units are inverse length",
                                                          "SurfaceAreaVolumeRatio"));
  params.insert(
      std::make_unique<DataObjectNameParameter>(k_SphericityArrayName_Key, "Sphericity Array Name", "The sphericity of each Feature for a 3D image, or its circularity for a 2D image", "Sphericity"));
  // Associate the Linkable Parameter(s) to the children parameters that they control
  params.linkParameters(k_CalculateSphericity_Key, k_SphericityArrayName_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ComputeSurfaceAreaToVolumeFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ComputeSurfaceAreaToVolumeFilter::clone() const
{
  return std::make_unique<ComputeSurfaceAreaToVolumeFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ComputeSurfaceAreaToVolumeFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                         const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pFeatureIdsArrayPathValue = filterArgs.value<DataPath>(k_CellFeatureIdsArrayPath_Key);
  auto pNumCellsArrayPathValue = filterArgs.value<DataPath>(k_NumCellsArrayPath_Key);
  auto pCalculateSphericityValue = filterArgs.value<bool>(k_CalculateSphericity_Key);
  auto pImageGeometryPathValue = filterArgs.value<DataPath>(k_SelectedImageGeometryPath_Key);

  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(pImageGeometryPathValue);

  const auto* featureIdsPtr = dataStructure.getDataAs<Int32ArrayType>(pFeatureIdsArrayPathValue);
  auto tupleCountResult = ValidateCellTupleCount(imageGeom, pImageGeometryPathValue, featureIdsPtr->getNumberOfTuples(), pFeatureIdsArrayPathValue, -12804);
  if(tupleCountResult.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(tupleCountResult))};
  }

  if(std::ranges::count(imageGeom.getActiveAxes(), true) < 2)
  {
    return MakePreflightErrorResult(k_TooFewActiveAxes, fmt::format("Image Geometry '{}' has dimensions ({}), but this filter needs more than one cell along at least two axes. Select a 3D image or "
                                                                    "a 2D image that has only one dimension equal to 1.",
                                                                    pImageGeometryPathValue.toString(), string_utilities::FormatDimensions3D(imageGeom.getDimensions())));
  }

  PreflightResult preflightResult;

  nx::core::Result<OutputActions> resultOutputActions;

  const auto* cellFeatureDataPtr = dataStructure.getDataAs<AttributeMatrix>(pNumCellsArrayPathValue.getParent());
  if(cellFeatureDataPtr == nullptr)
  {
    return MakePreflightErrorResult(-12802, fmt::format("The selected number of cells array {} is not located in an attribute matrix. Make sure you have selected the number of cells array "
                                                        "located in the cell feature attribute matrix of the selected geometry",
                                                        pNumCellsArrayPathValue.toString()));
  }
  ShapeType tupleShape = cellFeatureDataPtr->getShape();
  // Create the SurfaceAreaVolumeRatio
  {
    auto arrayPath = pNumCellsArrayPathValue.replaceName(filterArgs.value<std::string>(k_SurfaceAreaVolumeRatioArrayName_Key));
    auto action = std::make_unique<CreateArrayAction>(DataType::float32, tupleShape, std::vector<usize>{1ULL}, arrayPath);
    resultOutputActions.value().appendAction(std::move(action));
  }
  // Create the SphericityArray
  if(pCalculateSphericityValue)
  {
    auto arrayPath = pNumCellsArrayPathValue.replaceName(filterArgs.value<std::string>(k_SphericityArrayName_Key));
    auto action = std::make_unique<CreateArrayAction>(DataType::float32, tupleShape, std::vector<usize>{1ULL}, arrayPath);
    resultOutputActions.value().appendAction(std::move(action));
  }

  std::vector<PreflightValue> preflightUpdatedValues;

  // Return both the resultOutputActions and the preflightUpdatedValues via std::move()
  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ComputeSurfaceAreaToVolumeFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                       const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ComputeSurfaceAreaToVolumeInputValues inputValues;

  inputValues.feature_ids_array_path = filterArgs.value<DataPath>(k_CellFeatureIdsArrayPath_Key);
  inputValues.num_cells_array_path = filterArgs.value<DataPath>(k_NumCellsArrayPath_Key);
  inputValues.surface_area_volume_ratio_array_name = inputValues.num_cells_array_path.replaceName(filterArgs.value<std::string>(k_SurfaceAreaVolumeRatioArrayName_Key));
  inputValues.calculate_sphericity = filterArgs.value<bool>(k_CalculateSphericity_Key);
  inputValues.sphericity_array_name = inputValues.num_cells_array_path.replaceName(filterArgs.value<std::string>(k_SphericityArrayName_Key));
  inputValues.input_image_geometry = filterArgs.value<DataPath>(k_SelectedImageGeometryPath_Key);

  return ComputeSurfaceAreaToVolume(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_FeatureIdsArrayPathKey = "FeatureIdsArrayPath";
constexpr StringLiteralType k_NumCellsArrayPathKey = "NumCellsArrayPath";
constexpr StringLiteralType k_SurfaceAreaVolumeRatioArrayNameKey = "SurfaceAreaVolumeRatioArrayName";
constexpr StringLiteralType k_CalculateSphericityKey = "CalculateSphericity";
constexpr StringLiteralType k_SphericityArrayNameKey = "SphericityArrayName";
} // namespace simpl
} // namespace

Result<Arguments> ComputeSurfaceAreaToVolumeFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ComputeSurfaceAreaToVolumeFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionToGeometrySelectionFilterParameterConverter>(args, json, simpl::k_FeatureIdsArrayPathKey,
                                                                                                                                        k_SelectedImageGeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_FeatureIdsArrayPathKey, k_CellFeatureIdsArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_NumCellsArrayPathKey, k_NumCellsArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_SurfaceAreaVolumeRatioArrayNameKey, k_SurfaceAreaVolumeRatioArrayName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::BooleanFilterParameterConverter>(args, json, simpl::k_CalculateSphericityKey, k_CalculateSphericity_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_SphericityArrayNameKey, k_SphericityArrayName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
