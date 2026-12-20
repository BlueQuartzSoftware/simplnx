#include "CreateColorMapFilter.hpp"

#include "Algorithms/CreateColorMap.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/CreateColorMapParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/ColorTableUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

using namespace nx::core;
namespace
{
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string CreateColorMapFilter::name() const
{
  return FilterTraits<CreateColorMapFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string CreateColorMapFilter::className() const
{
  return FilterTraits<CreateColorMapFilter>::className;
}

//------------------------------------------------------------------------------
Uuid CreateColorMapFilter::uuid() const
{
  return FilterTraits<CreateColorMapFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string CreateColorMapFilter::humanName() const
{
  return "Create Color Map";
}

//------------------------------------------------------------------------------
std::vector<std::string> CreateColorMapFilter::defaultTags() const
{
  return {className(), "Core", "Image", "Color Table", "Generate"};
}

//------------------------------------------------------------------------------
Parameters CreateColorMapFilter::parameters() const
{
  Parameters params;

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<CreateColorMapParameter>(k_SelectedPreset_Key, "Select Preset...", "Select a preset color scheme to apply to the created array",
                                                          color_table_utilities::GetDefaultRGBPresetName()));
  params.insertSeparator(Parameters::Separator{"Input Data Objects"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_SelectedDataArrayPath_Key, "Data Array",
                                                          "The complete path to the data array from which to create the rgb array by applying the selected preset color scheme", DataPath{},
                                                          GetDataArrayOnlyTypes(), nx::core::GetAllDataTypes(), ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Optional Data Mask"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseMask_Key, "Use Mask Array", "Whether to assign a black color to 'bad' Elements", false));
  params.insert(std::make_unique<ArraySelectionParameter>(k_MaskArrayPath_Key, "Mask Array", "Path to the data array used to define Elements as good or bad.", DataPath(), GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::boolean, DataType::uint8}, ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  std::vector<uint8> defaultMask(3, 0);
  params.insert(std::make_unique<VectorUInt8ParameterType>(k_InvalidColorValue_Key, "Masked Color (RGB)", "The color to assign to voxels that have a mask value of FALSE", defaultMask,
                                                           std::vector<std::string>{"Red", "Green", "Blue"}));
  // Associate the Linkable Parameter(s) to the children parameters that they control
  params.linkParameters(k_UseMask_Key, k_MaskArrayPath_Key, true);
  params.linkParameters(k_UseMask_Key, k_InvalidColorValue_Key, true);

  params.insertSeparator(Parameters::Separator{"Output Data Object(s)"});
  params.insert(std::make_unique<DataObjectNameParameter>(
      k_RgbArrayPath_Key, "Output RGB Array", "The rgb array created by normalizing each element of the input array and converting to a color based on the selected preset color scheme", ""));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType CreateColorMapFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType CreateColorMapFilter::clone() const
{
  return std::make_unique<CreateColorMapFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult CreateColorMapFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                             const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pSelectedDataArrayPathValue = filterArgs.value<DataPath>(k_SelectedDataArrayPath_Key);
  auto pRgbArrayPathValue = pSelectedDataArrayPathValue.replaceName(filterArgs.value<std::string>(k_RgbArrayPath_Key));

  auto pUseGoodVoxelsValue = filterArgs.value<bool>(k_UseMask_Key);
  auto pGoodVoxelsArrayPathValue = filterArgs.value<DataPath>(k_MaskArrayPath_Key);

  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  const auto& dataArray = dataStructure.getDataRefAs<IDataArray>(pSelectedDataArrayPathValue);
  auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::uint8, dataArray.getTupleShape(), std::vector<usize>{3}, pRgbArrayPathValue);
  resultOutputActions.value().appendAction(std::move(createArrayAction));

  std::vector<DataPath> dataPaths;
  dataPaths.push_back(pSelectedDataArrayPathValue);

  // Validate the GoodVoxels/Mask Array combination
  if(pUseGoodVoxelsValue)
  {
    dataPaths.push_back(pGoodVoxelsArrayPathValue);
  }

  auto tupleValidityCheck = dataStructure.validateNumberOfTuples(dataPaths);
  if(tupleValidityCheck.invalid())
  {
    return {.output_actions = MakeErrorResult<OutputActions>(
                -651, fmt::format("The following DataArrays all must have equal number of tuples but this was not satisfied.\n{}", tupleValidityCheck.errors().front().message))};
  }

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> CreateColorMapFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                           const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  CreateColorMapInputValues inputValues;

  inputValues.preset_name = filterArgs.value<CreateColorMapParameter::ValueType>(k_SelectedPreset_Key);
  inputValues.selected_data_array_path = filterArgs.value<DataPath>(k_SelectedDataArrayPath_Key);
  inputValues.rgb_array_path = inputValues.selected_data_array_path.replaceName(filterArgs.value<std::string>(k_RgbArrayPath_Key));
  inputValues.use_mask = filterArgs.value<bool>(k_UseMask_Key);
  inputValues.mask_array_path = filterArgs.value<DataPath>(k_MaskArrayPath_Key);
  inputValues.invalid_color = filterArgs.value<std::vector<uint8>>(k_InvalidColorValue_Key);

  return CreateColorMap(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_SelectedPresetNameKey = "SelectedPresetName";
constexpr StringLiteralType k_SelectedDataArrayPathKey = "SelectedDataArrayPath";
constexpr StringLiteralType k_RgbArrayNameKey = "RgbArrayName";
} // namespace simpl
} // namespace

Result<Arguments> CreateColorMapFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = CreateColorMapFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::StringFilterParameterConverter>(args, json, simpl::k_SelectedPresetNameKey, k_SelectedPreset_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SelectedDataArrayPathKey, k_SelectedDataArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_RgbArrayNameKey, k_RgbArrayPath_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
