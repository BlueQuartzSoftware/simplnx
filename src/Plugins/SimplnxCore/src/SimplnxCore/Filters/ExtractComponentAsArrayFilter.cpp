#include "ExtractComponentAsArrayFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/ExtractComponentAsArray.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/DeleteDataAction.hpp"
#include "simplnx/Filter/Actions/RenameDataAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ExtractComponentAsArrayFilter::name() const
{
  return FilterTraits<ExtractComponentAsArrayFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ExtractComponentAsArrayFilter::className() const
{
  return FilterTraits<ExtractComponentAsArrayFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ExtractComponentAsArrayFilter::uuid() const
{
  return FilterTraits<ExtractComponentAsArrayFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ExtractComponentAsArrayFilter::humanName() const
{
  return "Remove/Extract Components";
}

//------------------------------------------------------------------------------
std::vector<std::string> ExtractComponentAsArrayFilter::defaultTags() const
{
  return {className(), "Core", "Memory Management"};
}

//------------------------------------------------------------------------------
Parameters ExtractComponentAsArrayFilter::parameters() const
{
  Parameters params;

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<Int32ParameterType>(k_CompNumber_Key, "Component Index to Extract", "The index of the component in each tuple to be removed", 0));
  params.insertLinkableParameter(
      std::make_unique<BoolParameter>(k_MoveComponentsToNewArray_Key, "Move Extracted Components to New Array", "If true the extracted components will be placed in a new array", false));
  params.insert(std::make_unique<BoolParameter>(k_RemoveComponentsFromArray_Key, "Remove Extracted Components from Old Array", "If true the extracted components will be deleted", false));

  params.insertSeparator(Parameters::Separator{"Input Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_SelectedArrayPath_Key, "Multi-Component Attribute Array", "The array to extract components from", DataPath{}, GetDataArrayOnlyTypes(),
                                                          nx::core::GetAllNumericTypes()));

  params.insertSeparator(Parameters::Separator{"Output Data Array"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_NewArrayName_Key, "Scalar Attribute Array", "The DataArray to store the extracted components", "Extracted Component"));

  params.linkParameters(k_MoveComponentsToNewArray_Key, k_NewArrayName_Key, true);
  params.linkParameters(k_MoveComponentsToNewArray_Key, k_RemoveComponentsFromArray_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ExtractComponentAsArrayFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ExtractComponentAsArrayFilter::clone() const
{
  return std::make_unique<ExtractComponentAsArrayFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ExtractComponentAsArrayFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                      const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pMoveComponentsToNewArrayValue = filterArgs.value<bool>(k_MoveComponentsToNewArray_Key);
  auto pRemoveComponentsFromArrayValue = filterArgs.value<bool>(k_RemoveComponentsFromArray_Key);
  auto pCompNumberValue = filterArgs.value<int32>(k_CompNumber_Key);
  auto pSelectedArrayPathValue = filterArgs.value<DataPath>(k_SelectedArrayPath_Key);
  auto pNewArrayPathValue = pSelectedArrayPathValue.replaceName(filterArgs.value<std::string>(k_NewArrayName_Key));

  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  const auto& selectedArray = dataStructure.getDataRefAs<IDataArray>(pSelectedArrayPathValue);

  // Verify Components
  const usize selectedArrayComp = selectedArray.getNumberOfComponents();
  if(selectedArrayComp < 2)
  {
    return {.output_actions = MakeErrorResult<OutputActions>(-45630, fmt::format("The array component count must be more than 1, this component count is: {} ", selectedArrayComp))};
  }
  if(selectedArrayComp <= pCompNumberValue)
  {
    return {.output_actions = MakeErrorResult<OutputActions>(-45631, fmt::format("The component index '{}' is not valid for an array with {} components. Valid values are between 0 and {} inclusive.",
                                                                                 pCompNumberValue, selectedArrayComp, selectedArrayComp - 1))};
  }

  if(pMoveComponentsToNewArrayValue)
  {
    // Create new array to hold extracted components
    auto createNewComponentArrayAction = std::make_unique<CreateArrayAction>(selectedArray.getDataType(), selectedArray.getTupleShape(), std::vector<usize>{1}, pNewArrayPathValue);
    resultOutputActions.value().appendAction(std::move(createNewComponentArrayAction));
  }

  // Default to removal if user elects to not extract components because parameter is hidden if move extracted components is false
  if((!pMoveComponentsToNewArrayValue) || pRemoveComponentsFromArrayValue)
  {
    // Set up the array to replace original
    auto tempSelectedArrayName = pSelectedArrayPathValue.getTargetName() + "Temp";
    DataPath baseSelectedArrayPath = pSelectedArrayPathValue;

    // Rename original array to temp
    auto renameSelectedArrayAction = std::make_unique<RenameDataAction>(pSelectedArrayPathValue, tempSelectedArrayName);
    resultOutputActions.value().appendAction(std::move(renameSelectedArrayAction));

    // Create new array with old DataPath of new size
    auto createNewSelectedArrayAction =
        std::make_unique<CreateArrayAction>(selectedArray.getDataType(), selectedArray.getTupleShape(), std::vector<usize>{selectedArray.getNumberOfComponents() - 1}, baseSelectedArrayPath);
    resultOutputActions.value().appendAction(std::move(createNewSelectedArrayAction));

    // Remove the old array after execution
    auto removeTempArrayAction = std::make_unique<DeleteDataAction>(pSelectedArrayPathValue.replaceName(tempSelectedArrayName));
    resultOutputActions.value().appendDeferredAction(std::move(removeTempArrayAction));
  }

  // Return both the resultOutputActions and the preflightUpdatedValues via std::move()
  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ExtractComponentAsArrayFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                    const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ExtractComponentAsArrayInputValues inputValues;

  inputValues.move_components_to_new_array = filterArgs.value<bool>(k_MoveComponentsToNewArray_Key);
  inputValues.remove_components_from_array = filterArgs.value<bool>(k_RemoveComponentsFromArray_Key);
  inputValues.comp_number = filterArgs.value<int32>(k_CompNumber_Key);
  // This is the original array if remove components is true OR  move components is false
  const auto selectedArrayPath = filterArgs.value<DataPath>(k_SelectedArrayPath_Key);
  inputValues.temp_array_path = selectedArrayPath.replaceName(selectedArrayPath.getTargetName() + "Temp");
  // This is the array on the original array path whether it's removed or not
  inputValues.base_array_path = selectedArrayPath;
  // If move components to new array is true this is a valid path
  inputValues.new_array_path = inputValues.base_array_path.replaceName(filterArgs.value<std::string>(k_NewArrayName_Key));

  return ExtractComponentAsArray(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_CompNumberKey = "CompNumber";
constexpr StringLiteralType k_SelectedArrayPathKey = "SelectedArrayPath";
constexpr StringLiteralType k_NewArrayArrayNameKey = "NewArrayArrayName";
constexpr StringLiteralType k_ReducedArrayArrayNameKey = "ReducedArrayArrayName";
constexpr StringLiteralType k_SaveRemovedComponentKey = "SaveRemovedComponent";
} // namespace simpl
constexpr int32 k_ReducedArrayNameNotConverted = -45632;
} // namespace

Result<Arguments> ExtractComponentAsArrayFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ExtractComponentAsArrayFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::IntFilterParameterConverter<int32>>(args, json, simpl::k_CompNumberKey, k_CompNumber_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SelectedArrayPathKey, k_SelectedArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_NewArrayArrayNameKey, k_NewArrayName_Key));

  // Two legacy filters convert to this filter. Only RemoveComponentFromArray has a reduced array.
  if(json.contains(simpl::k_ReducedArrayArrayNameKey.str()))
  {
    results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedBooleanFilterParameterConverter>(args, json, simpl::k_SaveRemovedComponentKey, k_MoveComponentsToNewArray_Key));
    args.insertOrAssign(k_RemoveComponentsFromArray_Key, std::make_any<bool>(true));
    results.push_back(
        MakeWarningVoidResult(k_ReducedArrayNameNotConverted,
                              fmt::format("RemoveComponentFromArray stored the remaining components in a new array, '{}'. This filter stores them in the selected array instead. Update later "
                                          "filters that use the new array or the original values.",
                                          json[simpl::k_ReducedArrayArrayNameKey.str()].dump())));
  }
  else
  {
    // ExtractComponentAsArray copies the component and leaves the selected array unchanged.
    args.insertOrAssign(k_MoveComponentsToNewArray_Key, std::make_any<bool>(true));
  }

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
