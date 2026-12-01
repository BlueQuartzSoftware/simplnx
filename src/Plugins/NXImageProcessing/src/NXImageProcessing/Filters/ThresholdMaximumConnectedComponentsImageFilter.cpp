#include "ThresholdMaximumConnectedComponentsImageFilter.hpp"

#include "NXImageProcessing/utils/ImageFilterExecutors.hpp"

#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingFilterUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/ThresholdMaximumConnectedComponentsEngine.hpp"

using namespace nx::core;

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
  params.insert(std::make_unique<Float64ParameterType>(k_UpperBoundary_Key, "Upper Boundary", "Inclusive finite upper intensity limit, in input units.", 65536.0));
  params.insert(std::make_unique<UInt8ParameterType>(k_InsideValue_Key, "Inside Value", "UInt8 output value for a finite input inside the selected intensity band.", 1u));
  params.insert(std::make_unique<UInt8ParameterType>(k_OutsideValue_Key, "Outside Value", "UInt8 output value for an input outside the band, including NaN or infinity.", 0u));

  params.insertSeparator(Parameters::Separator{"Input Cell Data"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_InputImageGeomPath_Key, "Image Geometry", "Select the Image Geometry Group from the DataStructure.", DataPath({"Image Geometry"}),
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_InputImageDataPath_Key, "Input Cell Data", "The image data that will be processed by this filter.", DataPath{},
                                                          nx::core::image_processing::GetScalarNumericTypes()));

  params.insertSeparator(Parameters::Separator{"Output Cell Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_OutputImageArrayName_Key, "Output Cell Data",
                                                          "The result of the processing will be stored in this Data Array inside the same group as the input data.", "Output Image Data"));
  return params;
}

IFilter::VersionType ThresholdMaximumConnectedComponentsImageFilter::parametersVersion() const
{
  return 1;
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
  Result<OutputActions> resultOutputActions = image_processing::PreflightFullOverwriteImageFilter<image_processing::AllNumeric, image_processing::AlwaysUInt8Type>(
      dataStructure, selectedInputArray, imageGeomPath, outputArrayPath, /*requireScalar=*/true);
  if(resultOutputActions.valid())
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

  auto minimumObjectSizeInPixels = filterArgs.value<uint32>(k_MinimumObjectSizeInPixels_Key);
  auto upperBoundary = filterArgs.value<float64>(k_UpperBoundary_Key);
  auto insideValue = filterArgs.value<uint8>(k_InsideValue_Key);
  auto outsideValue = filterArgs.value<uint8>(k_OutsideValue_Key);

  return image_processing::ExecuteThresholdMaximumConnectedComponentsImageFilter(dataStructure, imageGeomPath, selectedInputArray, outputArrayPath, minimumObjectSizeInPixels, upperBoundary,
                                                                                 insideValue, outsideValue, shouldCancel, messageHandler);
}
} // namespace nx::core
