#include "ComputeArrayHistogramFilter.hpp"
#include "Algorithms/ComputeArrayHistogram.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateDataGroupAction.hpp"
#include "simplnx/Filter/Actions/CreateNeighborListAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/MultiPathSelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"

#include "simplnx/Utilities/SIMPLConversion.hpp"

#include "simplnx/Parameters/StringParameter.hpp"

#include <limits>

using namespace nx::core;

namespace
{
constexpr int32 k_OutputSizeOverflow = -57297;
constexpr int32 k_InvalidCustomRange = -57298;
constexpr int32 k_InvalidNumberOfBins = -57299;

Result<> ValidateNumberOfBins(int32 numberOfBins)
{
  if(numberOfBins < 1)
  {
    return MakeErrorResult(k_InvalidNumberOfBins, fmt::format("Number of Bins must be at least 1, but was {}.", numberOfBins));
  }
  // A pair of Float64 bounds is the largest per-bin output. This also covers
  // the count array and the B+1 edges of every positive bin count.
  if(static_cast<usize>(numberOfBins) > std::numeric_limits<usize>::max() / (2 * sizeof(float64)))
  {
    return MakeErrorResult(k_OutputSizeOverflow, fmt::format("The byte count for {} histogram boundary pairs exceeds the addressable size. Reduce Number of Bins.", numberOfBins));
  }
  return {};
}

constexpr int32 k_MaskTupleCountError = -57207;

ComputeArrayHistogramInputValues CreateInputValues(const Arguments& filterArgs)
{
  ComputeArrayHistogramInputValues inputValues;

  inputValues.number_of_bins = filterArgs.value<int32>(ComputeArrayHistogramFilter::k_NumberOfBins_Key);
  inputValues.user_defined_range = filterArgs.value<bool>(ComputeArrayHistogramFilter::k_UserDefinedRange_Key);
  inputValues.min_range = filterArgs.value<float64>(ComputeArrayHistogramFilter::k_MinRange_Key);
  inputValues.max_range = filterArgs.value<float64>(ComputeArrayHistogramFilter::k_MaxRange_Key);
  inputValues.selected_array_paths = filterArgs.value<MultiArraySelectionParameter::ValueType>(ComputeArrayHistogramFilter::k_SelectedArrayPaths_Key);

  if(filterArgs.value<bool>(ComputeArrayHistogramFilter::k_UseMask_Key))
  {
    inputValues.mask_path = filterArgs.value<DataPath>(ComputeArrayHistogramFilter::k_MaskArrayPath_Key);
  }
  return inputValues;
}
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ComputeArrayHistogramFilter::name() const
{
  return FilterTraits<ComputeArrayHistogramFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ComputeArrayHistogramFilter::className() const
{
  return FilterTraits<ComputeArrayHistogramFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ComputeArrayHistogramFilter::uuid() const
{
  return FilterTraits<ComputeArrayHistogramFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ComputeArrayHistogramFilter::humanName() const
{
  return "Compute Attribute Array Frequency Histogram";
}

//------------------------------------------------------------------------------
std::vector<std::string> ComputeArrayHistogramFilter::defaultTags() const
{
  return {className(), "Statistics", "Ensemble", "Histogram"};
}

//------------------------------------------------------------------------------
Parameters ComputeArrayHistogramFilter::parameters() const
{
  Parameters params;

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<Int32ParameterType>(k_NumberOfBins_Key, "Number of Bins", "Specifies number of histogram bins (greater than zero)", 10));
  params.insertLinkableParameter(
      std::make_unique<BoolParameter>(k_UserDefinedRange_Key, "Use Custom Min & Max Range", "Whether the user can set the min and max values to consider for the histogram", false));
  params.insert(std::make_unique<Float64ParameterType>(k_MinRange_Key, "Min Value", "Specifies the inclusive lower bound of the histogram.", 0.0));
  params.insert(std::make_unique<Float64ParameterType>(k_MaxRange_Key, "Max Value", "Specifies the exclusive upper bound of the histogram.", 1.0));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_CalculateModalBinRanges_Key, "Calculate Modal Bin Ranges",
                                                                 "Report the Float64 bounds of the bin containing each selected finite mode that falls in range.", false));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseMask_Key, "Use Mask Array", "Specifies whether or not to use a mask array", false));
  params.insert(std::make_unique<ArraySelectionParameter>(k_MaskArrayPath_Key, "Mask Array", "A true Boolean or nonzero UInt8 value selects all components of the corresponding tuple.", DataPath{},
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::boolean, DataType::uint8},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Input Data"});
  params.insert(std::make_unique<MultiArraySelectionParameter>(k_SelectedArrayPaths_Key, "Input Data Arrays", "The list of arrays to calculate histogram(s) for",
                                                               MultiArraySelectionParameter::ValueType{}, MultiArraySelectionParameter::AllowedArrayTypesType{IArray::ArrayType::DataArray},
                                                               nx::core::GetAllNumericTypes()));

  params.insertSeparator(Parameters::Separator{"Output Parameters"});
  params.insertLinkableParameter(
      std::make_unique<BoolParameter>(k_CreateNewDataGroup_Key, "Create New DataGroup for Histograms", "Whether or not to store the calculated histogram(s) in a new DataGroup", true));
  params.insert(std::make_unique<DataGroupCreationParameter>(k_NewDataGroupPath_Key, "New DataGroup Path", "The path to the new DataGroup in which to store the calculated histogram(s)", DataPath{}));
  params.insert(std::make_unique<DataGroupSelectionParameter>(k_DataGroupPath_Key, "Output DataGroup Path", "The complete path to the DataGroup in which to store the calculated histogram(s)",
                                                              DataPath{}, DataGroupSelectionParameter::AllowedTypeSetType{BaseGroup::GroupType::AttributeMatrix, BaseGroup::GroupType::DataGroup}));
  params.insert(std::make_unique<StringParameter>(k_HistoBinCountName_Key, "Histogram Bin Counts Array Name", "Name of the created \"Bin Counts\" array for each input array.", "Bin Counts"));
  params.insert(
      std::make_unique<StringParameter>(k_HistoBinRangeName_Key, "Histogram Bin Ranges Array Name", "Name of the Float64 array of lower and upper bin bounds for each input array.", "Bin Ranges"));
  params.insert(std::make_unique<StringParameter>(k_HistoMostPopulatedBinName_Key, "Most Populated Bin Array Name", "Name of the created \"Most Populated Bin\" array for each input array.",
                                                  "Most Populated Bin"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_HistoModalBinRangesName_Key, "Modal Bin Ranges Array Name", "Name of the created \"Modal Bin Ranges\" array for each input array.",
                                                          "Modal Bin Ranges"));

  // Associate the Linkable Parameter(s) to the children parameters that they control
  params.linkParameters(k_UserDefinedRange_Key, k_MinRange_Key, true);
  params.linkParameters(k_UserDefinedRange_Key, k_MaxRange_Key, true);
  params.linkParameters(k_CreateNewDataGroup_Key, k_NewDataGroupPath_Key, true);
  params.linkParameters(k_CreateNewDataGroup_Key, k_DataGroupPath_Key, false);
  params.linkParameters(k_CalculateModalBinRanges_Key, k_HistoModalBinRangesName_Key, true);
  params.linkParameters(k_UseMask_Key, k_MaskArrayPath_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ComputeArrayHistogramFilter::parametersVersion() const
{
  return 2;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ComputeArrayHistogramFilter::clone() const
{
  return std::make_unique<ComputeArrayHistogramFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ComputeArrayHistogramFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                    const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pNumberOfBinsValue = filterArgs.value<int32>(k_NumberOfBins_Key);
  Result<> binCountResult = ValidateNumberOfBins(pNumberOfBinsValue);
  if(binCountResult.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(std::move(binCountResult), {})};
  }
  if(filterArgs.value<bool>(k_UserDefinedRange_Key))
  {
    const auto minimum = filterArgs.value<float64>(k_MinRange_Key);
    const auto maximum = filterArgs.value<float64>(k_MaxRange_Key);
    if(!(minimum < maximum))
    {
      return MakePreflightErrorResult(k_InvalidCustomRange,
                                      fmt::format("Min Value ({}) must be less than Max Value ({}). Increase Max Value or disable Use Custom Min & Max Range.", minimum, maximum));
    }
  }
  auto pNewDataGroupValue = filterArgs.value<bool>(k_CreateNewDataGroup_Key);
  auto pDataGroupNameValue = filterArgs.value<DataPath>(k_DataGroupPath_Key);
  auto pSelectedArrayPathsValue = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_SelectedArrayPaths_Key);
  auto pNewDataGroupNameValue = filterArgs.value<DataPath>(k_NewDataGroupPath_Key); // sanity check if is Attribute matrix after impending simplnx update
  auto pBinCountName = filterArgs.value<std::string>(k_HistoBinCountName_Key);
  auto pBinRangeName = filterArgs.value<std::string>(k_HistoBinRangeName_Key);
  auto pBinMostPopulatedName = filterArgs.value<std::string>(k_HistoMostPopulatedBinName_Key);
  auto pCalculateModalBinRanges = filterArgs.value<bool>(k_CalculateModalBinRanges_Key);
  auto pBinModalBinRangesName = filterArgs.value<std::string>(k_HistoModalBinRangesName_Key);
  bool useMask = filterArgs.value<bool>(k_UseMask_Key);
  auto maskArrayPath = filterArgs.value<DataPath>(k_MaskArrayPath_Key);

  const IDataArray* maskArrayPtr = nullptr;
  if(useMask)
  {
    maskArrayPtr = &dataStructure.getDataRefAs<IDataArray>(maskArrayPath);
  }

  nx::core::Result<OutputActions> resultOutputActions;

  if(pNewDataGroupValue)
  {
    auto createDataGroupAction = std::make_unique<CreateDataGroupAction>(pNewDataGroupNameValue);
    resultOutputActions.value().appendAction(std::move(createDataGroupAction));
  }

  DataPath parentPath = {};
  if(pNewDataGroupValue)
  {
    parentPath = pNewDataGroupNameValue;
  }
  else
  {
    parentPath = pDataGroupNameValue;
  }

  for(auto& selectedArrayPath : pSelectedArrayPathsValue)
  {
    const auto* dataArrayPtr = dataStructure.getDataAs<IDataArray>(selectedArrayPath);
    if(maskArrayPtr != nullptr && maskArrayPtr->getNumberOfTuples() != dataArrayPtr->getNumberOfTuples())
    {
      return {.output_actions = MakeErrorResult<OutputActions>(
                  k_MaskTupleCountError, fmt::format("Mask array '{}' has {} tuples, but input array '{}' has {} tuples. Select a mask with one tuple per input tuple.", maskArrayPath.toString(),
                                                     maskArrayPtr->getNumberOfTuples(), selectedArrayPath.toString(), dataArrayPtr->getNumberOfTuples()))};
    }

    auto arrayGroupPath = parentPath.createChildPath(fmt::format("\"{}\" Histogram", dataArrayPtr->getName()));
    resultOutputActions.value().appendAction(std::make_unique<CreateDataGroupAction>(arrayGroupPath));

    {
      auto createArrayAction = std::make_unique<CreateArrayAction>(nx::core::DataType::uint64, std::vector<usize>{static_cast<usize>(pNumberOfBinsValue)}, std::vector<usize>{1},
                                                                   arrayGroupPath.createChildPath(pBinCountName));
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }

    {
      auto createArrayAction =
          std::make_unique<CreateArrayAction>(DataType::float64, std::vector<usize>{static_cast<usize>(pNumberOfBinsValue)}, std::vector<usize>{2}, arrayGroupPath.createChildPath(pBinRangeName));
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }

    {
      auto createArrayAction = std::make_unique<CreateArrayAction>(nx::core::DataType::uint64, std::vector<usize>{1}, std::vector<usize>{2}, arrayGroupPath.createChildPath(pBinMostPopulatedName));
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
    if(pCalculateModalBinRanges)
    {
      auto createArrayAction = std::make_unique<CreateNeighborListAction>(DataType::float64, std::vector<usize>{1}, arrayGroupPath.createChildPath(pBinModalBinRangesName));
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
  }

  return {.output_actions = std::move(resultOutputActions)};
}

//------------------------------------------------------------------------------
Result<> ComputeArrayHistogramFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                  const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  auto inputValues = CreateInputValues(filterArgs);

  auto binCountName = filterArgs.value<std::string>(k_HistoBinCountName_Key);
  auto binRangeName = filterArgs.value<std::string>(k_HistoBinRangeName_Key);
  auto binMostPopulatedName = filterArgs.value<std::string>(k_HistoMostPopulatedBinName_Key);
  auto calculateModalRanges = filterArgs.value<bool>(k_CalculateModalBinRanges_Key);
  auto binModalRangesName = filterArgs.value<std::string>(k_HistoModalBinRangesName_Key);

  DataPath dataGroupPath;
  if(filterArgs.value<bool>(k_CreateNewDataGroup_Key))
  {
    dataGroupPath = filterArgs.value<DataPath>(k_NewDataGroupPath_Key);
  }
  else
  {
    dataGroupPath = filterArgs.value<DataPath>(k_DataGroupPath_Key);
  }
  std::vector<DataPath> createdCountsDataPaths;
  std::vector<DataPath> createdRangesDataPaths;
  std::vector<DataPath> createdMostPopulatedDataPaths;
  std::vector<DataPath> createdModalRangesDataPaths;
  for(auto& selectedArrayPath : inputValues.selected_array_paths) // regenerate based on preflight
  {
    const auto& dataArray = dataStructure.getDataAs<IDataArray>(selectedArrayPath);
    auto arrayGroupPath = dataGroupPath.createChildPath(fmt::format("\"{}\" Histogram", dataArray->getName()));
    auto countsPath = arrayGroupPath.createChildPath(binCountName);
    createdCountsDataPaths.push_back(countsPath);
    auto rangesPath = arrayGroupPath.createChildPath(binRangeName);
    createdRangesDataPaths.push_back(rangesPath);
    auto mostPopulatedPath = arrayGroupPath.createChildPath(binMostPopulatedName);
    createdMostPopulatedDataPaths.push_back(mostPopulatedPath);

    if(calculateModalRanges)
    {
      auto modalRangesPath = arrayGroupPath.createChildPath(binModalRangesName);
      createdModalRangesDataPaths.push_back(modalRangesPath);
    }
  }

  inputValues.created_histogram_counts_data_paths = createdCountsDataPaths;
  inputValues.created_bin_range_data_paths = createdRangesDataPaths;
  inputValues.created_bin_most_populated_data_paths = createdMostPopulatedDataPaths;
  if(calculateModalRanges)
  {
    inputValues.created_bin_modal_ranges_data_paths = createdModalRangesDataPaths;
  }

  return ComputeArrayHistogram(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_NumberOfBinsKey = "NumberOfBins";
constexpr StringLiteralType k_UserDefinedRangeKey = "UserDefinedRange";
constexpr StringLiteralType k_MinRangeKey = "MinRange";
constexpr StringLiteralType k_MaxRangeKey = "MaxRange";
constexpr StringLiteralType k_NewDataContainerKey = "NewDataContainer";
constexpr StringLiteralType k_SelectedArrayPathKey = "SelectedArrayPath";
constexpr StringLiteralType k_NewDataContainerNameKey = "NewDataContainerName";
constexpr StringLiteralType k_NewAttributeMatrixNameKey = "NewAttributeMatrixName";
constexpr StringLiteralType k_NewDataArrayNameKey = "NewDataArrayName";
} // namespace simpl
} // namespace

Result<Arguments> ComputeArrayHistogramFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ComputeArrayHistogramFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::IntFilterParameterConverter<int32>>(args, json, simpl::k_NumberOfBinsKey, k_NumberOfBins_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedBooleanFilterParameterConverter>(args, json, simpl::k_UserDefinedRangeKey, k_UserDefinedRange_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DoubleFilterParameterConverterType>(args, json, simpl::k_MinRangeKey, k_MinRange_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DoubleFilterParameterConverterType>(args, json, simpl::k_MaxRangeKey, k_MaxRange_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedBooleanFilterParameterConverter>(args, json, simpl::k_NewDataContainerKey, k_CreateNewDataGroup_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::SingleToMultiDataPathSelectionFilterParameterConverter>(args, json, simpl::k_SelectedArrayPathKey, k_SelectedArrayPaths_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DCPathBuilderFilterParameterConverter>(args, json, simpl::k_NewDataContainerNameKey, k_NewDataGroupPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_NewDataArrayNameKey, k_HistoBinCountName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
