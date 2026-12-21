#include "ComputeArrayHistogramByFeatureFilter.hpp"

#include "Algorithms/ComputeArrayHistogramByFeature.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateDataGroupAction.hpp"
#include "simplnx/Filter/Actions/CreateNeighborListAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"

#include <limits>
#include <set>

using namespace nx::core;

namespace
{
constexpr int32 k_InvalidCustomRange = -23814;
constexpr int32 k_DuplicateOutput = -23816;
constexpr int32 k_InvalidOutputName = -23817;
constexpr int32 k_InputTooLarge = -23818;
constexpr int32 k_MaskTupleCount = -23819;
constexpr int32 k_IdTupleCount = -57209;
constexpr int32 k_OutputSizeOverflow = -57210;

using FilterType = ComputeArrayHistogramByFeatureFilter;

DataPath ParentPath(const Arguments& args)
{
  return args.value<DataPath>(args.value<bool>(FilterType::k_CreateNewDataGroup_Key) ? FilterType::k_NewDataGroupPath_Key : FilterType::k_DataGroupPath_Key);
}

DataPath ArrayGroupPath(const DataPath& parent, const DataPath& input)
{
  return parent.createChildPath(fmt::format("\"{}\" Histogram", input.getTargetName()));
}

ComputeArrayHistogramByFeatureInputValues InputValues(const Arguments& args)
{
  ComputeArrayHistogramByFeatureInputValues values;
  values.number_of_bins = args.value<int32>(FilterType::k_NumberOfBins_Key);
  values.user_defined_range = args.value<bool>(FilterType::k_UserDefinedRange_Key);
  values.min_range = args.value<float64>(FilterType::k_MinRange_Key);
  values.max_range = args.value<float64>(FilterType::k_MaxRange_Key);
  values.selected_array_paths = args.value<MultiArraySelectionParameter::ValueType>(FilterType::k_SelectedArrayPaths_Key);
  values.feature_ids_array_path = args.value<DataPath>(FilterType::k_CellFeatureIdsArrayPath_Key);
  values.use_mask = args.value<bool>(FilterType::k_UseMask_Key);
  values.mask_array_path = args.value<DataPath>(FilterType::k_MaskArrayPath_Key);
  if(args.value<bool>(FilterType::k_CalculateModalBinRanges_Key))
  {
    values.created_bin_modal_ranges_data_paths.emplace();
  }
  const auto parent = ParentPath(args);
  for(const auto& input : values.selected_array_paths)
  {
    const auto path = ArrayGroupPath(parent, input);
    values.created_histogram_counts_data_paths.push_back(path.createChildPath(args.value<std::string>(FilterType::k_HistoBinCountName_Key)));
    values.created_bin_range_data_paths.push_back(path.createChildPath(args.value<std::string>(FilterType::k_HistoBinRangeName_Key)));
    values.created_bin_most_populated_data_paths.push_back(path.createChildPath(args.value<std::string>(FilterType::k_HistoMostPopulatedBinName_Key)));
    if(values.created_bin_modal_ranges_data_paths)
    {
      values.created_bin_modal_ranges_data_paths->push_back(path.createChildPath(args.value<std::string>(FilterType::k_HistoModalBinRangesName_Key)));
    }
  }
  return values;
}
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ComputeArrayHistogramByFeatureFilter::name() const
{
  return FilterTraits<ComputeArrayHistogramByFeatureFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ComputeArrayHistogramByFeatureFilter::className() const
{
  return FilterTraits<ComputeArrayHistogramByFeatureFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ComputeArrayHistogramByFeatureFilter::uuid() const
{
  return FilterTraits<ComputeArrayHistogramByFeatureFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ComputeArrayHistogramByFeatureFilter::humanName() const
{
  return "Compute Attribute Array Frequency Histogram (Feature)";
}

//------------------------------------------------------------------------------
std::vector<std::string> ComputeArrayHistogramByFeatureFilter::defaultTags() const
{
  return {className(), "Statistics", "Ensemble", "Histogram", "Feature"};
}

//------------------------------------------------------------------------------
Parameters ComputeArrayHistogramByFeatureFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<Int32ParameterType>(k_NumberOfBins_Key, "Number of Bins", "Specifies number of histogram bins (greater than zero)", 10, Int32ParameterType::BoundsType::AtLeast(1)));
  params.insertLinkableParameter(
      std::make_unique<BoolParameter>(k_UserDefinedRange_Key, "Use Custom Min & Max Range", "Whether the user can set the min and max values to consider for the histogram", false));
  params.insert(std::make_unique<Float64ParameterType>(k_MinRange_Key, "Min Value", "Specifies the inclusive lower bound of the histogram.", 0.0));
  params.insert(std::make_unique<Float64ParameterType>(k_MaxRange_Key, "Max Value", "Specifies the exclusive upper bound of the histogram.", 1.0));
  params.insertLinkableParameter(
      std::make_unique<BoolParameter>(k_CalculateModalBinRanges_Key, "Calculate Modal Bin Ranges", "Whether to compute the histogram bin ranges that contain the mode values.", false));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseMask_Key, "Use Mask Array", "Specifies whether or not to use a mask array", false));
  params.insert(std::make_unique<ArraySelectionParameter>(k_MaskArrayPath_Key, "Mask Array", "A true Boolean or nonzero UInt8 value selects all components of the tuple.", DataPath{},
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::boolean, DataType::uint8},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Input Data"});
  params.insert(std::make_unique<MultiArraySelectionParameter>(k_SelectedArrayPaths_Key, "Input Data Arrays", "Each finite component of an eligible tuple contributes a sample.",
                                                               MultiArraySelectionParameter::ValueType{}, MultiArraySelectionParameter::AllowedArrayTypesType{IArray::ArrayType::DataArray},
                                                               nx::core::GetAllNumericTypes()));
  params.insert(std::make_unique<ArraySelectionParameter>(k_CellFeatureIdsArrayPath_Key, "Cell Feature Ids", "Positive IDs select features. ID zero is background. Negative IDs are ignored.",
                                                          DataPath({"Cell Data", "FeatureIds"}), GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Output Parameters"});
  params.insertLinkableParameter(
      std::make_unique<BoolParameter>(k_CreateNewDataGroup_Key, "Create New DataGroup for Histograms", "Whether or not to store the calculated histogram(s) in a new DataGroup", true));
  params.insert(std::make_unique<DataGroupCreationParameter>(k_NewDataGroupPath_Key, "New DataGroup Path", "The path to the new DataGroup in which to store the calculated histogram(s)", DataPath{}));
  params.insert(std::make_unique<DataGroupSelectionParameter>(k_DataGroupPath_Key, "Output DataGroup Path", "The complete path to the DataGroup in which to store the calculated histogram(s)",
                                                              DataPath{}, DataGroupSelectionParameter::AllowedTypeSetType{BaseGroup::GroupType::AttributeMatrix, BaseGroup::GroupType::DataGroup}));
  params.insert(std::make_unique<StringParameter>(k_HistoBinCountName_Key, "Histogram Bin Counts Array Name", "Name of the created \"Bin Counts\" array for each input array.", "Bin Counts"));
  params.insert(std::make_unique<StringParameter>(k_HistoBinRangeName_Key, "Histogram Bin Ranges Array Name", "Name of the Float64 array of lower and upper bounds for each bin.", "Bin Ranges"));
  params.insert(std::make_unique<StringParameter>(k_HistoMostPopulatedBinName_Key, "Most Populated Bin Array Name", "Name of the UInt64 array that stores the winning bin index and its count.",
                                                  "Most Populated Bin"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_HistoModalBinRangesName_Key, "Modal Bin Ranges Array Name",
                                                          "Name of the Float64 neighbor list of lower and upper bounds for each in-range mode.", "Modal Bin Ranges"));

  params.linkParameters(k_UserDefinedRange_Key, k_MinRange_Key, true);
  params.linkParameters(k_UserDefinedRange_Key, k_MaxRange_Key, true);
  params.linkParameters(k_CreateNewDataGroup_Key, k_NewDataGroupPath_Key, true);
  params.linkParameters(k_CreateNewDataGroup_Key, k_DataGroupPath_Key, false);
  params.linkParameters(k_CalculateModalBinRanges_Key, k_HistoModalBinRangesName_Key, true);
  params.linkParameters(k_UseMask_Key, k_MaskArrayPath_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ComputeArrayHistogramByFeatureFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ComputeArrayHistogramByFeatureFilter::clone() const
{
  return std::make_unique<ComputeArrayHistogramByFeatureFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ComputeArrayHistogramByFeatureFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                             const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  std::set<std::string> names;
  for(const auto key : {k_HistoBinCountName_Key, k_HistoBinRangeName_Key, k_HistoMostPopulatedBinName_Key, k_HistoModalBinRangesName_Key})
  {
    const bool isModalName = key.view() == k_HistoModalBinRangesName_Key.view();
    if(isModalName && !filterArgs.value<bool>(k_CalculateModalBinRanges_Key))
    {
      continue;
    }
    const auto name = filterArgs.value<std::string>(key);
    if(!isModalName && !DataObject::IsValidName(name))
    {
      return MakePreflightErrorResult(k_InvalidOutputName, fmt::format("The histogram array name '{}' is invalid. Use a nonempty name without a path separator.", name));
    }
    if(!names.insert(name).second)
    {
      return MakePreflightErrorResult(k_DuplicateOutput, fmt::format("Two histogram outputs use the name '{}'. Choose distinct array names.", name));
    }
  }
  constexpr int32 k_GroupCollision = -23820;
  const auto values = InputValues(filterArgs);
  if(values.user_defined_range && !(values.min_range < values.max_range))
  {
    return MakePreflightErrorResult(k_InvalidCustomRange,
                                    fmt::format("Min Value ({}) must be less than Max Value ({}). Increase Max Value or disable Use Custom Min & Max Range.", values.min_range, values.max_range));
  }
  const usize bins = static_cast<usize>(values.number_of_bins);
  if(bins > std::numeric_limits<usize>::max() / (2 * sizeof(float64)))
  {
    return MakePreflightErrorResult(k_OutputSizeOverflow, fmt::format("The boundary pairs for {} bins exceed the addressable size. Reduce Number of Bins.", bins));
  }
  const auto& ids = dataStructure.getDataRefAs<IDataArray>(values.feature_ids_array_path);
  const auto parent = ParentPath(filterArgs);
  Result<OutputActions> actions;
  if(filterArgs.value<bool>(k_CreateNewDataGroup_Key))
  {
    actions.value().appendAction(std::make_unique<CreateDataGroupAction>(parent));
  }
  std::set<DataPath> groups;
  for(usize i = 0; i < values.selected_array_paths.size(); ++i)
  {
    const auto& inputPath = values.selected_array_paths[i];
    const auto& input = dataStructure.getDataRefAs<IDataArray>(inputPath);
    const usize tuples = input.getNumberOfTuples();
    if(tuples != ids.getNumberOfTuples())
    {
      return MakePreflightErrorResult(k_IdTupleCount, fmt::format("Cell Feature Ids '{}' has {} tuples. Select an array with {} tuples to match '{}'.", values.feature_ids_array_path.toString(),
                                                                  ids.getNumberOfTuples(), tuples, inputPath.toString()));
    }
    if(values.use_mask)
    {
      const usize maskTuples = dataStructure.getDataRefAs<IDataArray>(values.mask_array_path).getNumberOfTuples();
      if(maskTuples != tuples)
      {
        return MakePreflightErrorResult(
            k_MaskTupleCount, fmt::format("Mask Array '{}' has {} tuples. Select a mask with {} tuples to match '{}'.", values.mask_array_path.toString(), maskTuples, tuples, inputPath.toString()));
      }
    }
    const usize components = input.getNumberOfComponents();
    if(components == 0 || tuples > std::numeric_limits<usize>::max() / components / input.getIDataStoreRef().getTypeSize() || tuples > std::numeric_limits<usize>::max() / sizeof(int32))
    {
      return MakePreflightErrorResult(k_InputTooLarge, fmt::format("The shape of '{}' ({} tuples with {} components) cannot be read. Select a smaller array with at least one component.",
                                                                   inputPath.toString(), tuples, components));
    }
    const auto group = ArrayGroupPath(parent, inputPath);
    if(!groups.insert(group).second || dataStructure.containsData(group))
    {
      return MakePreflightErrorResult(k_GroupCollision, fmt::format("The histogram group '{}' is already in use. Select a different output group or inputs with distinct names.", group.toString()));
    }
    actions.value().appendAction(std::make_unique<CreateDataGroupAction>(group));
    // IDs are data, unavailable in preflight. Defer the allocation until the row count is known.
    const ShapeType rows{0};
    actions.value().appendAction(std::make_unique<CreateArrayAction>(DataType::uint64, rows, ShapeType{bins}, values.created_histogram_counts_data_paths[i]));
    actions.value().appendAction(std::make_unique<CreateArrayAction>(DataType::float64, rows, ShapeType{2 * bins}, values.created_bin_range_data_paths[i]));
    actions.value().appendAction(std::make_unique<CreateArrayAction>(DataType::uint64, rows, ShapeType{2}, values.created_bin_most_populated_data_paths[i]));
    if(values.created_bin_modal_ranges_data_paths)
    {
      actions.value().appendAction(std::make_unique<CreateNeighborListAction>(DataType::float64, rows, (*values.created_bin_modal_ranges_data_paths)[i]));
    }
  }
  return {.output_actions = std::move(actions)};
}

Result<> ComputeArrayHistogramByFeatureFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                           const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  auto values = InputValues(filterArgs);
  return ComputeArrayHistogramByFeature(dataStructure, messageHandler, shouldCancel, &values)();
}
} // namespace nx::core
