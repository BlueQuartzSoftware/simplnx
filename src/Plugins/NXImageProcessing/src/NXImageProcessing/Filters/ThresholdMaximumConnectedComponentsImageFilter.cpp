#include "ThresholdMaximumConnectedComponentsImageFilter.hpp"

#include "NXImageProcessing/utils/ImageFilterExecutors.hpp"

#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingFilterUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/ThresholdMaximumConnectedComponentsEngine.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <cmath>
#include <stdexcept>

using namespace nx::core;
using ImageProcessing::ThresholdMaxCCOptions;
using ImageProcessing::ThresholdMaxCCUpperBoundaryMode;

namespace
{
constexpr int32 k_AmbiguousUpperBoundary = -28619;
constexpr int32 k_InvalidLegacyBoundaryVersion = -28639;
constexpr int32 k_InvalidFilterVersion = -28640;
constexpr int32 k_InvalidSavedMode = -28641;

std::string InvalidModeMessage(const nlohmann::json& value)
{
  return fmt::format("Threshold Maximum Connected Components Upper Boundary Mode {} is invalid. Choose 0 (Enter a cutoff), 1 (Use full image range), or 2 (Select no pixels).", value.dump());
}
} // namespace

namespace nx::core
{
std::string ThresholdMaximumConnectedComponentsImageFilter::name() const
{
  return FilterTraits<ThresholdMaximumConnectedComponentsImageFilter>::name;
}
std::string ThresholdMaximumConnectedComponentsImageFilter::className() const
{
  return FilterTraits<ThresholdMaximumConnectedComponentsImageFilter>::className;
}
Uuid ThresholdMaximumConnectedComponentsImageFilter::uuid() const
{
  return FilterTraits<ThresholdMaximumConnectedComponentsImageFilter>::uuid;
}
std::string ThresholdMaximumConnectedComponentsImageFilter::humanName() const
{
  return "Threshold Maximum Connected Components Image Filter";
}
std::vector<std::string> ThresholdMaximumConnectedComponentsImageFilter::defaultTags() const
{
  return {className(), "NXImageProcessing", "Segmentation", "Threshold"};
}

Parameters ThresholdMaximumConnectedComponentsImageFilter::parameters() const
{
  Parameters params;
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<UInt32ParameterType>(k_MinimumObjectSizeInPixels_Key, "Minimum Object Size In Pixels",
                                                      "Count face-connected nonzero regions with at least this many pixels or voxels when comparing thresholds.", 0u));
  constexpr auto numericMode = static_cast<ChoicesParameter::ValueType>(ThresholdMaxCCUpperBoundaryMode::EnterCutoff);
  params.insertLinkableParameter(std::make_unique<ChoicesParameter>(k_UpperBoundaryMode_Key, "Upper Boundary Mode", "Choose how to set the upper intensity limit.", numericMode,
                                                                    ChoicesParameter::ChoicesType{"Enter a cutoff", "Use full image range", "Select no pixels"}));
  params.insert(std::make_unique<Float64ParameterType>(k_UpperBoundary_Key, "Upper Boundary", "Inclusive upper intensity in input units.", ThresholdMaxCCOptions{}.upper_boundary));
  params.linkParameters(k_UpperBoundaryMode_Key, k_UpperBoundary_Key, numericMode);
  params.insert(std::make_unique<UInt8ParameterType>(k_InsideValue_Key, "Inside Value", "UInt8 output value for a finite input inside the selected intensity band.", 1u));
  params.insert(std::make_unique<UInt8ParameterType>(k_OutsideValue_Key, "Outside Value", "UInt8 output value for an input outside the band, including NaN or infinity.", 0u));

  params.insertSeparator(Parameters::Separator{"Input Cell Data"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_InputImageGeomPath_Key, "Image Geometry", "Select the Image Geometry Group from the DataStructure.", DataPath({"Image Geometry"}),
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_InputImageDataPath_Key, "Input Cell Data", "The image data that will be processed by this filter.", DataPath{},
                                                          nx::core::ImageProcessing::GetScalarNumericTypes()));

  params.insertSeparator(Parameters::Separator{"Output Cell Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_OutputImageArrayName_Key, "Output Cell Data",
                                                          "The result of the processing will be stored in this Data Array inside the same group as the input data.", "Output Image Data"));
  return params;
}

IFilter::VersionType ThresholdMaximumConnectedComponentsImageFilter::parametersVersion() const
{
  return 3;
}

nlohmann::json ThresholdMaximumConnectedComponentsImageFilter::toJson(const Arguments& args) const
{
  auto json = IFilter::toJson(args);
  const auto& savedMode = json.at(k_UpperBoundaryMode_Key.view()).at("value");
  const auto mode = static_cast<ThresholdMaxCCUpperBoundaryMode>(savedMode.get<ChoicesParameter::ValueType>());
  if(mode > ThresholdMaxCCUpperBoundaryMode::SelectNoPixels)
  {
    throw std::runtime_error(InvalidModeMessage(savedMode));
  }
  auto& cutoff = json.at(k_UpperBoundary_Key.view()).at("value");
  if(!std::isfinite(cutoff.get<float64>()))
  {
    if(mode != ThresholdMaxCCUpperBoundaryMode::FullImageRange && mode != ThresholdMaxCCUpperBoundaryMode::SelectNoPixels)
    {
      throw std::runtime_error("Threshold Maximum Connected Components cannot save a nonfinite Upper Boundary. Enter a finite cutoff or choose Use full image range or Select no pixels.");
    }
    // JSON converts a nonfinite number to null, losing its value on reopen.
    cutoff = ThresholdMaxCCOptions{}.upper_boundary;
  }
  return json;
}

Result<Arguments> ThresholdMaximumConnectedComponentsImageFilter::fromJson(const nlohmann::json& json) const
{
  auto result = readSavedArguments(json);
  if(result.valid() && result.value().value<ChoicesParameter::ValueType>(k_UpperBoundaryMode_Key) > static_cast<ChoicesParameter::ValueType>(ThresholdMaxCCUpperBoundaryMode::SelectNoPixels))
  {
    const auto& saved = json.at(k_UpperBoundaryMode_Key.view());
    const auto value = saved.find("value");
    auto warnings = std::move(result.warnings());
    result = MakeErrorResult<Arguments>(k_InvalidSavedMode, InvalidModeMessage(value == saved.end() ? saved : *value));
    result.warnings() = std::move(warnings);
  }
  if(result.invalid())
  {
    result.errors().push_back({.code = k_RequiresPipelineRepair, .message = "Repair the saved Threshold Maximum Connected Components arguments before reopening the pipeline."});
  }
  return result;
}

Result<Arguments> ThresholdMaximumConnectedComponentsImageFilter::readSavedArguments(const nlohmann::json& json) const
{
  const auto version = json.find("parameters_version");
  if(version != json.end() && (!version->is_number_integer() || *version < 1))
  {
    return MakeErrorResult<Arguments>(k_InvalidFilterVersion, "Threshold Maximum Connected Components requires a positive integer for parameters_version. Check the saved filter version.");
  }
  if((version != json.end() && *version >= 3) || json.contains(k_UpperBoundaryMode_Key.view()) || !json.is_object())
  {
    return IFilter::fromJson(json);
  }

  nlohmann::json migrated = json;
  auto mode = ThresholdMaxCCUpperBoundaryMode::EnterCutoff;
  const auto boundary = migrated.find(k_UpperBoundary_Key.view());
  if(boundary != migrated.end())
  {
    const auto wrapperVersion = boundary->find("version");
    if(wrapperVersion != boundary->end())
    {
      if(!wrapperVersion->is_number_unsigned())
      {
        return IFilter::fromJson(json);
      }
      if(*wrapperVersion != 1 && *wrapperVersion != 2)
      {
        return MakeErrorResult<Arguments>(k_InvalidLegacyBoundaryVersion,
                                          "Threshold Maximum Connected Components requires Upper Boundary parameter version 1 or 2 in a legacy pipeline. Check the saved parameter version.");
      }
    }
    // Old parameters can be a plain value or a versioned object with a value field.
    const auto wrapped = boundary->find("value");
    auto& value = wrapped == boundary->end() ? *boundary : *wrapped;
    if(value.is_null())
    {
      return MakeErrorResult<Arguments>(k_AmbiguousUpperBoundary,
                                        "Threshold Maximum Connected Components cannot recover the sign of a null Upper Boundary. Choose Use full image range or Select no pixels. "
                                        "To repair the legacy pipeline file, replace null with \"+Infinity\" or \"-Infinity\", respectively, then open and save the pipeline.");
    }
    if(value == "+Infinity" || value == "-Infinity")
    {
      mode = value == "+Infinity" ? ThresholdMaxCCUpperBoundaryMode::FullImageRange : ThresholdMaxCCUpperBoundaryMode::SelectNoPixels;
      value = ThresholdMaxCCOptions{}.upper_boundary;
    }
  }
  migrated[k_UpperBoundaryMode_Key.view()] = {{"value", static_cast<ChoicesParameter::ValueType>(mode)}, {"version", 1u}};
  return IFilter::fromJson(migrated);
}
IFilter::UniquePointerType ThresholdMaximumConnectedComponentsImageFilter::clone() const
{
  return std::make_unique<ThresholdMaximumConnectedComponentsImageFilter>();
}

IFilter::PreflightResult ThresholdMaximumConnectedComponentsImageFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                                       const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto imageGeomPath = filterArgs.value<DataPath>(k_InputImageGeomPath_Key);
  auto selectedInputArray = filterArgs.value<DataPath>(k_InputImageDataPath_Key);
  auto outputArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_OutputImageArrayName_Key);
  const DataPath outputArrayPath = selectedInputArray.replaceName(outputArrayName);

  // requireScalar=true: the bisection search operates on a scalar image. The output is a FIXED uint8 binary image
  // (matching the legacy ITK FilterOutputType), so AlwaysUInt8Type maps every input type to a uint8 output array.
  // AllNumeric admits every scalar numeric type (the legacy ScalarPixelIdTypeList), incl. float32/float64.
  Result<OutputActions> resultOutputActions = ImageProcessing::PreflightFullOverwriteImageFilter<ImageProcessing::AllNumeric, ImageProcessing::AlwaysUInt8Type>(
      dataStructure, selectedInputArray, imageGeomPath, outputArrayPath, /*requireScalar=*/true);
  const auto mode = static_cast<ThresholdMaxCCUpperBoundaryMode>(filterArgs.value<ChoicesParameter::ValueType>(k_UpperBoundaryMode_Key));
  if(resultOutputActions.valid() && mode == ThresholdMaxCCUpperBoundaryMode::EnterCutoff)
  {
    auto cutoffCheck = ImageProcessing::ValidateThresholdMaxCCUpperBoundary(filterArgs.value<float64>(k_UpperBoundary_Key));
    if(cutoffCheck.invalid())
    {
      return {.output_actions = MergeResults(std::move(resultOutputActions), ConvertResultTo<OutputActions>(std::move(cutoffCheck), OutputActions{}))};
    }
  }
  return {.output_actions = std::move(resultOutputActions)};
}

Result<> ThresholdMaximumConnectedComponentsImageFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/,
                                                                     const MessageHandler& messageHandler, const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  auto imageGeomPath = filterArgs.value<DataPath>(k_InputImageGeomPath_Key);
  auto selectedInputArray = filterArgs.value<DataPath>(k_InputImageDataPath_Key);
  auto outputArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_OutputImageArrayName_Key);
  const DataPath outputArrayPath = selectedInputArray.replaceName(outputArrayName);

  ThresholdMaxCCOptions options;
  options.minimum_object_size = filterArgs.value<uint32>(k_MinimumObjectSizeInPixels_Key);
  options.upper_boundary_mode = static_cast<ThresholdMaxCCUpperBoundaryMode>(filterArgs.value<ChoicesParameter::ValueType>(k_UpperBoundaryMode_Key));
  if(options.upper_boundary_mode == ThresholdMaxCCUpperBoundaryMode::EnterCutoff)
  {
    options.upper_boundary = filterArgs.value<float64>(k_UpperBoundary_Key);
  }
  options.inside_value = filterArgs.value<uint8>(k_InsideValue_Key);
  options.outside_value = filterArgs.value<uint8>(k_OutsideValue_Key);
  return ImageProcessing::ExecuteThresholdMaximumConnectedComponentsImageFilterWithOptions(dataStructure, imageGeomPath, selectedInputArray, outputArrayPath, options, shouldCancel, messageHandler);
}
} // namespace nx::core
