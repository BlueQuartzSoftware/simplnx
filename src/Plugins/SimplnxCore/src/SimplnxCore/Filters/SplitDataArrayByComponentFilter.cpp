#include "SplitDataArrayByComponentFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/SplitDataArrayByComponent.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/DeleteDataAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DynamicTableParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string SplitDataArrayByComponentFilter::name() const
{
  return FilterTraits<SplitDataArrayByComponentFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string SplitDataArrayByComponentFilter::className() const
{
  return FilterTraits<SplitDataArrayByComponentFilter>::className;
}

//------------------------------------------------------------------------------
Uuid SplitDataArrayByComponentFilter::uuid() const
{
  return FilterTraits<SplitDataArrayByComponentFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string SplitDataArrayByComponentFilter::humanName() const
{
  return "Split Data Array (By Component)";
}

//------------------------------------------------------------------------------
std::vector<std::string> SplitDataArrayByComponentFilter::defaultTags() const
{
  return {className(), "Core", "Split", "Data", "Multi-Component", "Component"};
}

//------------------------------------------------------------------------------
Parameters SplitDataArrayByComponentFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_MultiCompArrayPath_Key, "Multi-Component Attribute Array", "The multi-component data array to split", DataPath{}, GetDataArrayOnlyTypes(),
                                                          GetAllDataTypes()));
  params.insert(std::make_unique<StringParameter>(k_Postfix_Key, "Postfix", "Postfix to add to the end of the split data arrays", "_Component"));
  params.insert(std::make_unique<BoolParameter>(k_DeleteOriginal_Key, "Remove Original Array", "Whether or not to remove the original multi-component data array after splitting", false));

  DynamicTableInfo tableInfo;
  tableInfo.setRowsInfo(DynamicTableInfo::StaticVectorInfo(1));
  tableInfo.setColsInfo(DynamicTableInfo::DynamicVectorInfo(1, "COMP {}"));
  params.insertLinkableParameter(
      std::make_unique<BoolParameter>(k_SelectComponents_Key, "Select Specific Components to Extract", "Whether or not to specify only certain components to be extracted", false));
  params.insert(std::make_unique<DynamicTableParameter>(k_ComponentsToExtract_Key, "Components to Extract", "The components from the input array to be extracted into separate arrays", tableInfo));
  params.linkParameters(k_SelectComponents_Key, k_ComponentsToExtract_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType SplitDataArrayByComponentFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType SplitDataArrayByComponentFilter::clone() const
{
  return std::make_unique<SplitDataArrayByComponentFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult SplitDataArrayByComponentFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                        const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pInputArrayPath = filterArgs.value<ArraySelectionParameter::ValueType>(k_MultiCompArrayPath_Key);
  auto pPostfix = filterArgs.value<std::string>(k_Postfix_Key);
  auto pRemoveOriginal = filterArgs.value<bool>(k_DeleteOriginal_Key);
  auto pSelectComponents = filterArgs.value<bool>(k_SelectComponents_Key);

  PreflightResult preflightResult;
  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  const auto& inputArrayRef = dataStructure.getDataRefAs<IDataArray>(pInputArrayPath);
  const auto* inputArrayPtr = &inputArrayRef;
  usize numComponents = inputArrayPtr->getNumberOfComponents();
  if(numComponents <= 1)
  {
    return {.output_actions = MakeErrorResult<OutputActions>(-65401, fmt::format("Selected Array '{}' must have more than 1 component", pInputArrayPath.toString()))};
  }

  TupleShapeType tDims = inputArrayPtr->getIDataStoreRef().getTupleShape();
  ShapeType cDims(1, 1);

  if(pSelectComponents)
  {
    auto pExtractComponents = filterArgs.value<DynamicTableParameter::ValueType>(k_ComponentsToExtract_Key)[0];
    for(const auto& comp : pExtractComponents)
    {
      auto compIndex = static_cast<usize>(comp);
      if(comp >= static_cast<float64>(numComponents) || comp < 0)
      {
        return {
            .output_actions = MakeErrorResult<OutputActions>(
                -65402, fmt::format("Selected component '{}' is not a valid component. Input array at path '{}' only has {} components, please choose a component number between 0 and {} to extract.",
                                    comp, pInputArrayPath.toString(), numComponents, numComponents - 1))};
      }
      std::string arrayName = pInputArrayPath.getTargetName() + pPostfix + string_utilities::GenerateIndexString(static_cast<int32>(compIndex), static_cast<int32>(numComponents - 1));
      DataPath newArrayPath = pInputArrayPath.replaceName(arrayName);
      resultOutputActions.value().appendAction(std::make_unique<CreateArrayAction>(inputArrayPtr->getDataType(), tDims, cDims, newArrayPath));
    }
  }
  else
  {
    for(usize i = 0; i < numComponents; i++)
    {
      std::string arrayName = pInputArrayPath.getTargetName() + pPostfix + string_utilities::GenerateIndexString(static_cast<int32>(i), static_cast<int32>(numComponents - 1));
      DataPath newArrayPath = pInputArrayPath.replaceName(arrayName);
      resultOutputActions.value().appendAction(std::make_unique<CreateArrayAction>(inputArrayPtr->getDataType(), tDims, cDims, newArrayPath));
    }
  }

  if(pRemoveOriginal)
  {
    resultOutputActions.value().appendDeferredAction(std::make_unique<DeleteDataAction>(pInputArrayPath, DeleteDataAction::DeleteType::JustObject));
  }

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> SplitDataArrayByComponentFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                      const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  SplitDataArrayByComponentInputValues inputValues;
  inputValues.input_array_path = filterArgs.value<ArraySelectionParameter::ValueType>(k_MultiCompArrayPath_Key);
  inputValues.split_arrays_suffix = filterArgs.value<std::string>(k_Postfix_Key);
  if(filterArgs.value<bool>(k_SelectComponents_Key))
  {
    auto pExtractComponents = filterArgs.value<DynamicTableParameter::ValueType>(k_ComponentsToExtract_Key)[0];
    ShapeType components;
    inputValues.extract_components.reserve(pExtractComponents.size());
    for(auto floatValue : pExtractComponents)
    {
      inputValues.extract_components.push_back(static_cast<usize>(floatValue));
    }
  }
  else
  {
    usize numComponents = dataStructure.getDataAs<IDataArray>(inputValues.input_array_path)->getNumberOfComponents();
    inputValues.extract_components.reserve(numComponents);
    for(usize i = 0; i < numComponents; ++i)
    {
      inputValues.extract_components.push_back(i);
    }
  }

  return SplitDataArrayByComponent(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_InputArrayPathKey = "InputArrayPath";
constexpr StringLiteralType k_SplitArraysSuffixKey = "SplitArraysSuffix";
} // namespace simpl
} // namespace

Result<Arguments> SplitDataArrayByComponentFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = SplitDataArrayByComponentFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_InputArrayPathKey, k_MultiCompArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::StringFilterParameterConverter>(args, json, simpl::k_SplitArraysSuffixKey, k_Postfix_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
