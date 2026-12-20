#include "CombineAttributeArraysFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/CombineAttributeArrays.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/DeleteDataAction.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"

#include "simplnx/Utilities/SIMPLConversion.hpp"

#include "simplnx/Utilities/DataArrayUtilities.hpp"

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string CombineAttributeArraysFilter::name() const
{
  return FilterTraits<CombineAttributeArraysFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string CombineAttributeArraysFilter::className() const
{
  return FilterTraits<CombineAttributeArraysFilter>::className;
}

//------------------------------------------------------------------------------
Uuid CombineAttributeArraysFilter::uuid() const
{
  return FilterTraits<CombineAttributeArraysFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string CombineAttributeArraysFilter::humanName() const
{
  return "Combine Attribute Arrays";
}

//------------------------------------------------------------------------------
std::vector<std::string> CombineAttributeArraysFilter::defaultTags() const
{
  return {className(), "Core", "Memory Management", "Combine", "Arrays"};
}

//------------------------------------------------------------------------------
Parameters CombineAttributeArraysFilter::parameters() const
{
  Parameters params;

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});

  params.insert(std::make_unique<BoolParameter>(k_NormalizeData_Key, "Normalize Array (Float32 or Float64 output)",
                                                "Scale each component independently to [0, 1]. Float64 inputs keep Float64. All other inputs produce Float32. "
                                                "Constant components become zero. When off, keep the input values and type.",
                                                false));
  params.insert(std::make_unique<BoolParameter>(k_MoveValues_Key, "Move Data", "Whether to remove the original arrays after combining the data", false));

  params.insertSeparator(Parameters::Separator{"Input Data Objects"});
  params.insert(std::make_unique<MultiArraySelectionParameter>(k_SelectedDataArrayPaths_Key, "Attribute Arrays to Combine", "The complete path to each of the Attribute Arrays to combine",
                                                               MultiArraySelectionParameter::ValueType{}, MultiArraySelectionParameter::AllowedArrayTypesType{IArray::ArrayType::DataArray},
                                                               GetAllDataTypes()));

  params.insertSeparator(Parameters::Separator{"Output Data Array"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_StackedDataArrayName_Key, "Created Data Array", "This is the name of the created output array of the combined attribute arrays.",
                                                          "Combined DataArray"));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType CombineAttributeArraysFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType CombineAttributeArraysFilter::clone() const
{
  return std::make_unique<CombineAttributeArraysFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult CombineAttributeArraysFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                     const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  const bool normalize = filterArgs.value<bool>(k_NormalizeData_Key);
  auto moveValuesValue = filterArgs.value<bool>(k_MoveValues_Key);
  auto selectedDataArrayPathsValue = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_SelectedDataArrayPaths_Key);
  auto stackedDataArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_StackedDataArrayName_Key);

  PreflightResult preflightResult;

  nx::core::Result<OutputActions> resultOutputActions;

  std::vector<PreflightValue> preflightUpdatedValues;

  if(selectedDataArrayPathsValue.empty())
  {
    return {.output_actions = MakeErrorResult<OutputActions>(-66005, "Please select arrays to combine")};
  }

  bool result = nx::core::CheckArraysAreSameType(dataStructure, selectedDataArrayPathsValue);
  if(!result)
  {
    return {.output_actions = MakeErrorResult<OutputActions>(-66006, "All selected arrays must be of the same type")};
  }
  if(nx::core::CheckArraysHaveSameTupleCount(dataStructure, selectedDataArrayPathsValue) == ShapeComparison::Different)
  {
    return {.output_actions = MakeErrorResult<OutputActions>(-66007, "All selected arrays must have the same number of tuples")};
  }

  // Figure out the total number of components
  size_t numComps = 0;
  for(const auto& dataPath : selectedDataArrayPathsValue)
  {
    const auto* dataArrayPtr = dataStructure.getDataAs<IDataArray>(dataPath);
    numComps += dataArrayPtr->getNumberOfComponents();
  }

  // Create the output array
  {
    const auto* dataArrayPtr = dataStructure.getDataAs<IDataArray>(selectedDataArrayPathsValue[0]);
    auto tupleShape = dataArrayPtr->getTupleShape();
    const DataType outputType = CombineAttributeArrays::GetOutputType(dataArrayPtr->getDataType(), normalize);
    auto action = std::make_unique<CreateArrayAction>(outputType, tupleShape, std::vector<usize>{numComps}, selectedDataArrayPathsValue[0].replaceName(stackedDataArrayName));
    resultOutputActions.value().appendAction(std::move(action));
  }

  // If we are MOVING the data arrays, then we need to delete the data arrays at
  // the end of the execute method.
  if(moveValuesValue)
  {
    for(const auto& dataPath : selectedDataArrayPathsValue)
    {
      auto action = std::make_unique<DeleteDataAction>(dataPath, DeleteDataAction::DeleteType::JustObject);
      resultOutputActions.value().appendDeferredAction(std::move(action));
    }
  }

  // Return both the resultOutputActions and the preflightUpdatedValues via std::move()
  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> CombineAttributeArraysFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                   const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  CombineAttributeArraysInputValues inputValues;

  inputValues.normalize_data = filterArgs.value<bool>(k_NormalizeData_Key);
  inputValues.selected_data_array_paths = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_SelectedDataArrayPaths_Key);

  inputValues.stacked_data_array_path = inputValues.selected_data_array_paths[0].replaceName(filterArgs.value<DataObjectNameParameter::ValueType>(k_StackedDataArrayName_Key));

  return CombineAttributeArrays(dataStructure, messageHandler, shouldCancel, &inputValues)();
}
} // namespace nx::core

namespace
{
namespace simpl
{
constexpr StringLiteralType k_NormalizeDataKey = "NormalizeData";
constexpr StringLiteralType k_MoveValuesKey = "MoveValues";
constexpr StringLiteralType k_SelectedDataArrayPathsKey = "SelectedDataArrayPaths";
constexpr StringLiteralType k_StackedDataArrayNameKey = "StackedDataArrayName";
} // namespace simpl
} // namespace

Result<Arguments> CombineAttributeArraysFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = CombineAttributeArraysFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::BooleanFilterParameterConverter>(args, json, simpl::k_NormalizeDataKey, k_NormalizeData_Key));
  Result<> moveResult = simpl_conversion::ConvertParameter<simpl_conversion::BooleanFilterParameterConverter>(args, json, simpl::k_MoveValuesKey, k_MoveValues_Key);
  if(moveResult.valid())
  {
    // This parameter does not appear in 6.5, thus we only include it in the output if it's valid
    results.push_back(std::move(moveResult));
  }
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::MultiDataArraySelectionFilterParameterConverter>(args, json, simpl::k_SelectedDataArrayPathsKey, k_SelectedDataArrayPaths_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::StringFilterParameterConverter>(args, json, simpl::k_StackedDataArrayNameKey, k_StackedDataArrayName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
