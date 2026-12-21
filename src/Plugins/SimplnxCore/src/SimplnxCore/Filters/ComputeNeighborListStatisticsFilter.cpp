#include "ComputeNeighborListStatisticsFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/ComputeNeighborListStatistics.hpp"

#include "simplnx/DataStructure/INeighborList.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/NeighborListSelectionParameter.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

namespace nx::core
{
namespace
{
constexpr int64 k_NoAction = -6800;
constexpr int64 k_MissingInputArray = -6801;

//------------------------------------------------------------------------------
OutputActions CreateCompatibleArrays(const DataStructure& dataStructure, const Arguments& filterArgs)
{
  auto findLength = filterArgs.value<bool>(ComputeNeighborListStatisticsFilter::k_FindLength_Key);
  auto findMin = filterArgs.value<bool>(ComputeNeighborListStatisticsFilter::k_FindMinimum_Key);
  auto findMax = filterArgs.value<bool>(ComputeNeighborListStatisticsFilter::k_FindMaximum_Key);
  auto findMean = filterArgs.value<bool>(ComputeNeighborListStatisticsFilter::k_FindMean_Key);
  auto findMedian = filterArgs.value<bool>(ComputeNeighborListStatisticsFilter::k_FindMedian_Key);
  auto findStdDeviation = filterArgs.value<bool>(ComputeNeighborListStatisticsFilter::k_FindStandardDeviation_Key);
  auto findSummation = filterArgs.value<bool>(ComputeNeighborListStatisticsFilter::k_FindSummation_Key);

  auto inputArrayPath = filterArgs.value<DataPath>(ComputeNeighborListStatisticsFilter::k_InputNeighborListPath_Key);
  const auto* inputArrayPtr = dataStructure.getDataAs<INeighborList>(inputArrayPath);
  const auto inputCount = inputArrayPtr->getNumberOfTuples();
  const auto tupleDims = inputCount.has_value() ? TupleShapeType({inputCount->value}) : TupleShapeType::ExecutionDependent();
  DataType dataType = inputArrayPtr->getDataType();
  const DataPath outputGroupPath = inputArrayPath.getParent();

  OutputActions actions;
  if(findLength)
  {
    auto arrayPath = outputGroupPath.createChildPath(filterArgs.value<std::string>(ComputeNeighborListStatisticsFilter::k_LengthName_Key));
    auto action = std::make_unique<CreateArrayAction>(DataType::uint64, tupleDims, std::vector<usize>{1}, arrayPath);
    actions.appendAction(std::move(action));
  }
  if(findMin)
  {
    auto arrayPath = outputGroupPath.createChildPath(filterArgs.value<std::string>(ComputeNeighborListStatisticsFilter::k_MinimumName_Key));
    auto action = std::make_unique<CreateArrayAction>(dataType, tupleDims, std::vector<usize>{1}, arrayPath);
    actions.appendAction(std::move(action));
  }
  if(findMax)
  {
    auto arrayPath = outputGroupPath.createChildPath(filterArgs.value<std::string>(ComputeNeighborListStatisticsFilter::k_MaximumName_Key));
    auto action = std::make_unique<CreateArrayAction>(dataType, tupleDims, std::vector<usize>{1}, arrayPath);
    actions.appendAction(std::move(action));
  }
  if(findMean)
  {
    auto arrayPath = outputGroupPath.createChildPath(filterArgs.value<std::string>(ComputeNeighborListStatisticsFilter::k_MeanName_Key));
    auto action = std::make_unique<CreateArrayAction>(DataType::float32, tupleDims, std::vector<usize>{1}, arrayPath);
    actions.appendAction(std::move(action));
  }
  if(findMedian)
  {
    auto arrayPath = outputGroupPath.createChildPath(filterArgs.value<std::string>(ComputeNeighborListStatisticsFilter::k_MedianName_Key));
    auto action = std::make_unique<CreateArrayAction>(DataType::float32, tupleDims, std::vector<usize>{1}, arrayPath);
    actions.appendAction(std::move(action));
  }
  if(findStdDeviation)
  {
    auto arrayPath = outputGroupPath.createChildPath(filterArgs.value<std::string>(ComputeNeighborListStatisticsFilter::k_StandardDeviationName_Key));
    auto action = std::make_unique<CreateArrayAction>(DataType::float32, tupleDims, std::vector<usize>{1}, arrayPath);
    actions.appendAction(std::move(action));
  }
  if(findSummation)
  {
    auto arrayPath = outputGroupPath.createChildPath(filterArgs.value<std::string>(ComputeNeighborListStatisticsFilter::k_SummationName_Key));
    auto action = std::make_unique<CreateArrayAction>(DataType::float32, tupleDims, std::vector<usize>{1}, arrayPath);
    actions.appendAction(std::move(action));
  }

  return actions;
}
} // namespace

//------------------------------------------------------------------------------
std::string ComputeNeighborListStatisticsFilter::name() const
{
  return FilterTraits<ComputeNeighborListStatisticsFilter>::name;
}

//------------------------------------------------------------------------------
std::string ComputeNeighborListStatisticsFilter::className() const
{
  return FilterTraits<ComputeNeighborListStatisticsFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ComputeNeighborListStatisticsFilter::uuid() const
{
  return FilterTraits<ComputeNeighborListStatisticsFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ComputeNeighborListStatisticsFilter::humanName() const
{
  return "Compute Neighbor List Statistics";
}

//------------------------------------------------------------------------------
std::vector<std::string> ComputeNeighborListStatisticsFilter::defaultTags() const
{
  return {className(), "NeighborList", "Statistics", "Analytics", "Find", "Generate", "Calculate", "Determine"};
}

//------------------------------------------------------------------------------
Parameters ComputeNeighborListStatisticsFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_FindLength_Key, "Find Length", "Specifies whether or not the filter creates the Length array during calculations", true));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_FindMinimum_Key, "Find Minimum", "Specifies whether or not the filter creates the Minimum array during calculations", true));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_FindMaximum_Key, "Find Maximum", "Specifies whether or not the filter creates the Maximum array during calculations", true));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_FindMean_Key, "Find Mean", "Specifies whether or not the filter creates the Mean array during calculations", true));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_FindMedian_Key, "Find Median", "Specifies whether or not the filter creates the Median array during calculations", true));
  params.insertLinkableParameter(
      std::make_unique<BoolParameter>(k_FindStandardDeviation_Key, "Find Standard Deviation", "Specifies whether or not the filter creates the Standard Deviation array during calculations", true));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_FindSummation_Key, "Find Summation", "Specifies whether or not the filter creates the Summation array during calculations", true));

  params.insertSeparator(Parameters::Separator{"Input Data Objects"});
  params.insert(std::make_unique<NeighborListSelectionParameter>(k_InputNeighborListPath_Key, "NeighborList to Compute Statistics", "Input Data Array to compute statistics", DataPath(),
                                                                 nx::core::GetAllDataTypes()));

  params.insertSeparator(Parameters::Separator{"Output Data Object(s)"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_LengthName_Key, "Length", "Path to create the Length array during calculations", "Length"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_MinimumName_Key, "Minimum", "Path to create the Minimum array during calculations", "Minimum"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_MaximumName_Key, "Maximum", "Path to create the Maximum array during calculations", "Maximum"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_MeanName_Key, "Mean", "Path to create the Mean array during calculations", "Mean"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_MedianName_Key, "Median", "Path to create the Median array during calculations", "Median"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_StandardDeviationName_Key, "Standard Deviation", "Path to create the Standard Deviation array during calculations", "StandardDeviation"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_SummationName_Key, "Summation", "Path to create the Summation array during calculations", "Summation"));

  // Associate the Linkable Parameter(s) to the children parameters that they control
  params.linkParameters(k_FindLength_Key, k_LengthName_Key, true);
  params.linkParameters(k_FindMinimum_Key, k_MinimumName_Key, true);
  params.linkParameters(k_FindMaximum_Key, k_MaximumName_Key, true);
  params.linkParameters(k_FindMean_Key, k_MeanName_Key, true);
  params.linkParameters(k_FindMedian_Key, k_MedianName_Key, true);
  params.linkParameters(k_FindStandardDeviation_Key, k_StandardDeviationName_Key, true);
  params.linkParameters(k_FindSummation_Key, k_SummationName_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ComputeNeighborListStatisticsFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ComputeNeighborListStatisticsFilter::clone() const
{
  return std::make_unique<ComputeNeighborListStatisticsFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ComputeNeighborListStatisticsFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                            const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto findLength = filterArgs.value<bool>(k_FindLength_Key);
  auto findMin = filterArgs.value<bool>(k_FindMinimum_Key);
  auto findMax = filterArgs.value<bool>(k_FindMaximum_Key);
  auto findMean = filterArgs.value<bool>(k_FindMean_Key);
  auto findMedian = filterArgs.value<bool>(k_FindMedian_Key);
  auto findStdDeviation = filterArgs.value<bool>(k_FindStandardDeviation_Key);
  auto findSummation = filterArgs.value<bool>(k_FindSummation_Key);

  auto inputArrayPath = filterArgs.value<DataPath>(k_InputNeighborListPath_Key);

  if(!findMin && !findMax && !findMean && !findMedian && !findStdDeviation && !findSummation && !findLength)
  {
    return MakePreflightErrorResult(k_NoAction, "No statistics have been selected");
  }

  std::vector<DataPath> dataArrayPaths;

  const auto* inputArrayPtr = dataStructure.getDataAs<INeighborList>(inputArrayPath);
  if(inputArrayPtr == nullptr)
  {
    return MakePreflightErrorResult(k_MissingInputArray, "Missing input array");
  }

  dataArrayPaths.push_back(inputArrayPath);

  return {.output_actions = {CreateCompatibleArrays(dataStructure, filterArgs)}};
}

//------------------------------------------------------------------------------
Result<> ComputeNeighborListStatisticsFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                          const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ComputeNeighborListStatisticsInputValues inputValues;

  inputValues.find_length = filterArgs.value<bool>(k_FindLength_Key);
  inputValues.find_min = filterArgs.value<bool>(k_FindMinimum_Key);
  inputValues.find_max = filterArgs.value<bool>(k_FindMaximum_Key);
  inputValues.find_mean = filterArgs.value<bool>(k_FindMean_Key);
  inputValues.find_median = filterArgs.value<bool>(k_FindMedian_Key);
  inputValues.find_std_deviation = filterArgs.value<bool>(k_FindStandardDeviation_Key);
  inputValues.find_summation = filterArgs.value<bool>(k_FindSummation_Key);

  if(!inputValues.find_min && !inputValues.find_max && !inputValues.find_mean && !inputValues.find_median && !inputValues.find_std_deviation && !inputValues.find_summation && !inputValues.find_length)
  {
    return {};
  }

  inputValues.target_neighbor_list_path = filterArgs.value<DataPath>(k_InputNeighborListPath_Key);
  const DataPath outputGroupPath = inputValues.target_neighbor_list_path.getParent();

  if(inputValues.find_length)
  {
    inputValues.length_path = outputGroupPath.createChildPath(filterArgs.value<std::string>(k_LengthName_Key));
  }
  if(inputValues.find_min)
  {
    inputValues.min_path = outputGroupPath.createChildPath(filterArgs.value<std::string>(k_MinimumName_Key));
  }
  if(inputValues.find_max)
  {
    inputValues.max_path = outputGroupPath.createChildPath(filterArgs.value<std::string>(k_MaximumName_Key));
  }
  if(inputValues.find_mean)
  {
    inputValues.mean_path = outputGroupPath.createChildPath(filterArgs.value<std::string>(k_MeanName_Key));
  }
  if(inputValues.find_median)
  {
    inputValues.median_path = outputGroupPath.createChildPath(filterArgs.value<std::string>(k_MedianName_Key));
  }
  if(inputValues.find_std_deviation)
  {
    inputValues.std_deviation_path = outputGroupPath.createChildPath(filterArgs.value<std::string>(k_StandardDeviationName_Key));
  }
  if(inputValues.find_summation)
  {
    inputValues.summation_path = outputGroupPath.createChildPath(filterArgs.value<std::string>(k_SummationName_Key));
  }

  return ComputeNeighborListStatistics(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_FindLengthKey = "FindLength";
constexpr StringLiteralType k_FindMinKey = "FindMin";
constexpr StringLiteralType k_FindMaxKey = "FindMax";
constexpr StringLiteralType k_FindMeanKey = "FindMean";
constexpr StringLiteralType k_FindMedianKey = "FindMedian";
constexpr StringLiteralType k_FindStdDeviationKey = "FindStdDeviation";
constexpr StringLiteralType k_FindSummationKey = "FindSummation";
constexpr StringLiteralType k_SelectedArrayPathKey = "SelectedArrayPath";
constexpr StringLiteralType k_DestinationAttributeMatrixKey = "DestinationAttributeMatrix";
constexpr StringLiteralType k_LengthArrayNameKey = "LengthArrayName";
constexpr StringLiteralType k_MinimumArrayNameKey = "MinimumArrayName";
constexpr StringLiteralType k_MaximumArrayNameKey = "MaximumArrayName";
constexpr StringLiteralType k_MeanArrayNameKey = "MeanArrayName";
constexpr StringLiteralType k_MedianArrayNameKey = "MedianArrayName";
constexpr StringLiteralType k_StdDeviationArrayNameKey = "StdDeviationArrayName";
constexpr StringLiteralType k_SummationArrayNameKey = "SummationArrayName";
} // namespace simpl
} // namespace

Result<Arguments> ComputeNeighborListStatisticsFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ComputeNeighborListStatisticsFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedBooleanFilterParameterConverter>(args, json, simpl::k_FindLengthKey, k_FindLength_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedBooleanFilterParameterConverter>(args, json, simpl::k_FindMinKey, k_FindMinimum_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedBooleanFilterParameterConverter>(args, json, simpl::k_FindMaxKey, k_FindMaximum_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedBooleanFilterParameterConverter>(args, json, simpl::k_FindMeanKey, k_FindMean_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedBooleanFilterParameterConverter>(args, json, simpl::k_FindMedianKey, k_FindMedian_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedBooleanFilterParameterConverter>(args, json, simpl::k_FindStdDeviationKey, k_FindStandardDeviation_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedBooleanFilterParameterConverter>(args, json, simpl::k_FindSummationKey, k_FindSummation_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SelectedArrayPathKey, k_InputNeighborListPath_Key));
  // No destination attribute matrix parameter in NX
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_LengthArrayNameKey, k_LengthName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_MinimumArrayNameKey, k_MinimumName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_MaximumArrayNameKey, k_MaximumName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_MeanArrayNameKey, k_MeanName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_MedianArrayNameKey, k_MedianName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_StdDeviationArrayNameKey, k_StandardDeviationName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_SummationArrayNameKey, k_SummationName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
