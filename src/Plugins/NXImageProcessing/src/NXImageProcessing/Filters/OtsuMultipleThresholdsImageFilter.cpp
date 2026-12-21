#include "OtsuMultipleThresholdsImageFilter.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Filter/Arguments.hpp"
#include "simplnx/Filter/Parameters.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingFilterUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/OtsuImageEngine.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <fmt/format.h>

#include <atomic>
#include <memory>
#include <utility>
#include <vector>

using namespace nx::core;

namespace
{
constexpr int32 k_OtsuClassIntervalOverflow = -8312;

constexpr int32 k_OtsuExcludedLabelCollision = -28907;
} // namespace

namespace nx::core
{
std::string OtsuMultipleThresholdsImageFilter::name() const
{
  return FilterTraits<OtsuMultipleThresholdsImageFilter>::name;
}
std::string OtsuMultipleThresholdsImageFilter::className() const
{
  return FilterTraits<OtsuMultipleThresholdsImageFilter>::className;
}
Uuid OtsuMultipleThresholdsImageFilter::uuid() const
{
  return FilterTraits<OtsuMultipleThresholdsImageFilter>::uuid;
}
std::string OtsuMultipleThresholdsImageFilter::humanName() const
{
  return "Otsu Multiple Thresholds Image Filter";
}
std::vector<std::string> OtsuMultipleThresholdsImageFilter::defaultTags() const
{
  return {className(), "NXImageProcessing", "OtsuMultipleThresholds", "Thresholding"};
}
Parameters OtsuMultipleThresholdsImageFilter::parameters() const
{
  Parameters params;
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<UInt8ParameterType>(k_NumberOfThresholds_Key, "Number Of Thresholds", "Set/Get the number of thresholds. Default is 1.", 1u));
  params.insert(std::make_unique<UInt8ParameterType>(k_LabelOffset_Key, "Label Offset", "Set/Get the offset which labels have to start from. Default is 0.", 0u));
  params.insert(std::make_unique<UInt32ParameterType>(k_NumberOfHistogramBins_Key, "Number Of Histogram Bins", "Set/Get the number of histogram bins. Default is 128.", 128u));
  params.insert(std::make_unique<BoolParameter>(k_ValleyEmphasis_Key, "Valley Emphasis", "Set/Get the use of valley emphasis. Default is false.", false));
  params.insert(
      std::make_unique<BoolParameter>(k_ReturnBinMidpoint_Key, "ReturnBinMidpoint", "Should the threshold value be mid-point of the bin or the maximum? Default is to return bin maximum.", false));

  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseMaskArray_Key, "Use Mask Array", "Explicitly exclude pixels with a zero/false mask value before fitting the histogram.", false));
  params.insert(std::make_unique<ArraySelectionParameter>(k_MaskArrayPath_Key, "Mask Array", "Select a scalar bool or uint8 mask with one value per input tuple. Nonzero values select pixels.",
                                                          DataPath{}, GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::boolean, DataType::uint8},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insert(
      std::make_unique<UInt8ParameterType>(k_MaskedLabel_Key, "Excluded Label", "Label for pixels excluded by the input mask. Choose a value outside the ordinary class interval.", uint8{255}));
  params.linkParameters(k_UseMaskArray_Key, k_MaskArrayPath_Key, true);
  params.linkParameters(k_UseMaskArray_Key, k_MaskedLabel_Key, true);

  params.insertSeparator(Parameters::Separator{"Input Cell Data"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_InputImageGeomPath_Key, "Image Geometry", "Select the Image Geometry Group from the DataStructure.", DataPath({"Image Geometry"}),
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_InputImageDataPath_Key, "Input Cell Data", "The image data that will be processed by this filter.", DataPath{}, GetDataArrayOnlyTypes(),
                                                          nx::core::image_processing::GetScalarNumericTypes(), ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Output Cell Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_OutputImageArrayName_Key, "Output Cell Data",
                                                          "The result of the processing will be stored in this Data Array inside the same group as the input data.", "Output Image Data"));

  return params;
}
IFilter::VersionType OtsuMultipleThresholdsImageFilter::parametersVersion() const
{
  return 2;
}
IFilter::UniquePointerType OtsuMultipleThresholdsImageFilter::clone() const
{
  return std::make_unique<OtsuMultipleThresholdsImageFilter>();
}
IFilter::PreflightResult OtsuMultipleThresholdsImageFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                          const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto imageGeomPath = filterArgs.value<DataPath>(k_InputImageGeomPath_Key);
  auto selectedInputArray = filterArgs.value<DataPath>(k_InputImageDataPath_Key);
  auto outputArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_OutputImageArrayName_Key);
  auto numberOfThresholds = filterArgs.value<uint8>(k_NumberOfThresholds_Key);
  auto numberOfHistogramBins = filterArgs.value<uint32>(k_NumberOfHistogramBins_Key);
  const DataPath outputArrayPath = selectedInputArray.replaceName(outputArrayName);

  // Data-independent guard: an out-of-range threshold count makes the backend return an empty threshold
  // set, which would silently classify every voxel into a single (labelOffset-valued) class.
  if(numberOfThresholds == 0 || numberOfThresholds >= numberOfHistogramBins)
  {
    return {.output_actions = MakeErrorResult<OutputActions>(
                -8311, fmt::format("NumberOfThresholds ({}) must be >= 1 and < NumberOfHistogramBins ({}).", static_cast<uint32>(numberOfThresholds), numberOfHistogramBins))};
  }

  const uint32 labelOffset = filterArgs.value<uint8>(k_LabelOffset_Key);
  const uint32 lastLabel = labelOffset + static_cast<uint32>(numberOfThresholds);
  if(lastLabel > 255)
  {
    return {.output_actions = MakeErrorResult<OutputActions>(k_OtsuClassIntervalOverflow,
                                                             fmt::format("Label Offset ({}) plus Number Of Thresholds ({}) exceeds 255. Reduce either value to keep every class label within uint8.",
                                                                         labelOffset, static_cast<uint32>(numberOfThresholds)))};
  }

  const bool useMask = filterArgs.value<bool>(k_UseMaskArray_Key);
  if(useMask)
  {
    const auto maskPath = filterArgs.value<DataPath>(k_MaskArrayPath_Key);
    if(CheckArraysHaveSameTupleCount(dataStructure, {selectedInputArray, maskPath}) == ShapeComparison::Different)
    {
      const auto maskTuples = dataStructure.getDataRefAs<IDataArray>(maskPath).getNumberOfTuples();
      const auto inputTuples = dataStructure.getDataRefAs<IDataArray>(selectedInputArray).getNumberOfTuples();
      return {.output_actions = MakeErrorResult<OutputActions>(image_processing::k_OtsuMaskTupleMismatch,
                                                               fmt::format("Mask Array '{}' has {} tuples, but input '{}' has {}. Select a scalar mask with one value per input tuple.",
                                                                           maskPath.toString(), FormatTupleCount(maskTuples), selectedInputArray.toString(), FormatTupleCount(inputTuples)))};
    }
    const uint32 maskedLabel = filterArgs.value<uint8>(k_MaskedLabel_Key);
    if(maskedLabel >= labelOffset && maskedLabel <= lastLabel)
    {
      return {.output_actions = MakeErrorResult<OutputActions>(
                  k_OtsuExcludedLabelCollision,
                  fmt::format("Excluded Label ({}) collides with the configured class interval [{}, {}]. Select an Excluded Label outside this interval or reduce the class interval.", maskedLabel,
                              labelOffset, lastLabel))};
    }
  }

  // Output is a uint8 label image regardless of the (numeric) input element type.
  Result<OutputActions> resultOutputActions = image_processing::PreflightFullOverwriteImageFilter<image_processing::AlwaysUInt8Type>(dataStructure, selectedInputArray, imageGeomPath, outputArrayPath);
  return {.output_actions = std::move(resultOutputActions)};
}
Result<> OtsuMultipleThresholdsImageFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                        const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  auto selectedInputArray = filterArgs.value<DataPath>(k_InputImageDataPath_Key);
  auto outputArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_OutputImageArrayName_Key);
  const DataPath outputArrayPath = selectedInputArray.replaceName(outputArrayName);

  const image_processing::OtsuImageOptions options{.number_of_bins = filterArgs.value<uint32>(k_NumberOfHistogramBins_Key),
                                                   .number_of_thresholds = filterArgs.value<uint8>(k_NumberOfThresholds_Key),
                                                   .label_offset = filterArgs.value<uint8>(k_LabelOffset_Key),
                                                   .excluded_label = filterArgs.value<uint8>(k_MaskedLabel_Key),
                                                   .valley_emphasis = filterArgs.value<bool>(k_ValleyEmphasis_Key),
                                                   .return_bin_midpoint = filterArgs.value<bool>(k_ReturnBinMidpoint_Key)};
  const auto& inputArrayRef = dataStructure.getDataRefAs<IDataArray>(selectedInputArray);
  const IDataArray* maskPtr = filterArgs.value<bool>(k_UseMaskArray_Key) ? &dataStructure.getDataRefAs<IDataArray>(filterArgs.value<DataPath>(k_MaskArrayPath_Key)) : nullptr;
  // IFilter::execute runs preflight before dispatch. The checked engine entry points serve callers that run without the filter.
  return image_processing::AllNumeric::Dispatch(inputArrayRef.getDataType(), [&]<class T>() -> Result<> {
    const auto& inputStoreRef = dataStructure.getDataRefAs<DataArray<T>>(selectedInputArray).getDataStoreRef();
    auto& outputStoreRef = dataStructure.getDataRefAs<DataArray<uint8>>(outputArrayPath).getDataStoreRef();
    if(maskPtr != nullptr && maskPtr->getDataType() == DataType::boolean)
    {
      return image_processing::detail::ApplyOtsuImageImpl<false>(inputStoreRef, outputStoreRef, &maskPtr->getIDataStoreRefAs<AbstractDataStore<bool>>(), options, shouldCancel, messageHandler);
    }
    const auto* maskStorePtr = maskPtr == nullptr ? nullptr : &maskPtr->getIDataStoreRefAs<AbstractDataStore<uint8>>();
    return image_processing::detail::ApplyOtsuImageImpl<false>(inputStoreRef, outputStoreRef, maskStorePtr, options, shouldCancel, messageHandler);
  });
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_NumberOfThresholdsKey = "NumberOfThresholds";
constexpr StringLiteralType k_LabelOffsetKey = "LabelOffset";
constexpr StringLiteralType k_NumberOfHistogramBinsKey = "NumberOfHistogramBins";
constexpr StringLiteralType k_ValleyEmphasisKey = "ValleyEmphasis";
constexpr StringLiteralType k_SelectedCellArrayPathKey = "SelectedCellArrayPath";
constexpr StringLiteralType k_NewCellArrayNameKey = "NewCellArrayName";
} // namespace simpl
} // namespace

Result<Arguments> OtsuMultipleThresholdsImageFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = OtsuMultipleThresholdsImageFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::IntFilterParameterConverter<uint8>>(args, json, simpl::k_NumberOfThresholdsKey, k_NumberOfThresholds_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::IntFilterParameterConverter<uint8>>(args, json, simpl::k_LabelOffsetKey, k_LabelOffset_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::IntFilterParameterConverter<uint32>>(args, json, simpl::k_NumberOfHistogramBinsKey, k_NumberOfHistogramBins_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::BooleanFilterParameterConverter>(args, json, simpl::k_ValleyEmphasisKey, k_ValleyEmphasis_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_SelectedCellArrayPathKey, k_InputImageGeomPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SelectedCellArrayPathKey, k_InputImageDataPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::StringFilterParameterConverter>(args, json, simpl::k_NewCellArrayNameKey, k_OutputImageArrayName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
