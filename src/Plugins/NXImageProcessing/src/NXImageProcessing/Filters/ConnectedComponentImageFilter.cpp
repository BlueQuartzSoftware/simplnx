#include "ConnectedComponentImageFilter.hpp"

#include "NXImageProcessing/utils/ImageFilterExecutors.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/TypeTraits.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingFilterUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingOperationTypes.hpp"

#include <memory>
#include <utility>

using namespace nx::core;

namespace nx::core
{
std::string ConnectedComponentImageFilter::name() const
{
  return FilterTraits<ConnectedComponentImageFilter>::name;
}
std::string ConnectedComponentImageFilter::className() const
{
  return FilterTraits<ConnectedComponentImageFilter>::className;
}
Uuid ConnectedComponentImageFilter::uuid() const
{
  return FilterTraits<ConnectedComponentImageFilter>::uuid;
}
std::string ConnectedComponentImageFilter::humanName() const
{
  return "Connected Component Image Filter";
}
std::vector<std::string> ConnectedComponentImageFilter::defaultTags() const
{
  return {className(), "NXImageProcessing", "Segmentation", "Labeling"};
}

Parameters ConnectedComponentImageFilter::parameters() const
{
  Parameters params;
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<BoolParameter>(k_FullyConnected_Key, "Fully Connected",
                                                "Set/Get whether the connected components are defined strictly by face connectivity or by face+edge+vertex connectivity. Default is FullyConnectedOff. "
                                                "For objects that are 1 pixel wide, use FullyConnectedOn.",
                                                false));
  params.insert(std::make_unique<ChoicesParameter>(
      k_ProvisionalLabelLimitHandling_Key, "Provisional Label Limit Handling",
      "Error (default) stops if a provisional label would exceed 4,294,967,295. Warn and Continue allows labels to wrap, which can remove foreground or merge objects and make counts incorrect.",
      to_underlying(image_processing::ConnectedComponentLabelLimitHandling::Error), ChoicesParameter::ChoicesType{"Error", "Warn and Continue (Legacy Behavior)"}));

  params.insertSeparator(Parameters::Separator{"Input Cell Data"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_InputImageGeomPath_Key, "Image Geometry", "Select the Image Geometry Group from the DataStructure.", DataPath({"Image Geometry"}),
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_InputImageDataPath_Key, "Input Cell Data", "The image data that will be processed by this filter.", DataPath{},
                                                          nx::core::image_processing::GetIntegerScalarTypes()));

  params.insertSeparator(Parameters::Separator{"Output Cell Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_OutputImageArrayName_Key, "Output Cell Data",
                                                          "The result of the processing will be stored in this Data Array inside the same group as the input data.", "Output Image Data"));
  return params;
}

IFilter::VersionType ConnectedComponentImageFilter::parametersVersion() const
{
  return 2;
}
IFilter::UniquePointerType ConnectedComponentImageFilter::clone() const
{
  return std::make_unique<ConnectedComponentImageFilter>();
}

IFilter::PreflightResult ConnectedComponentImageFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                      const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto imageGeomPath = filterArgs.value<DataPath>(k_InputImageGeomPath_Key);
  auto selectedInputArray = filterArgs.value<DataPath>(k_InputImageDataPath_Key);
  auto outputArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_OutputImageArrayName_Key);
  const DataPath outputArrayPath = selectedInputArray.replaceName(outputArrayName);

  // requireScalar=true: connected-component labeling is defined on scalar images. The output is a FIXED uint32
  // (matching the legacy ITK FilterOutputType), so AlwaysUInt32Type maps every input type to a uint32 output array.
  // IntegerOnly admits ONLY integer scalar types (the legacy IntegerScalarPixelIdTypeList). There is no minimum-
  // dimension requirement (no dim guard follows).
  Result<OutputActions> resultOutputActions = image_processing::PreflightFullOverwriteImageFilter<image_processing::IntegerOnly, image_processing::AlwaysUInt32Type>(
      dataStructure, selectedInputArray, imageGeomPath, outputArrayPath, /*requireScalar=*/true);
  return {.output_actions = std::move(resultOutputActions)};
}

Result<> ConnectedComponentImageFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                    const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  auto imageGeomPath = filterArgs.value<DataPath>(k_InputImageGeomPath_Key);
  auto selectedInputArray = filterArgs.value<DataPath>(k_InputImageDataPath_Key);
  auto outputArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_OutputImageArrayName_Key);
  const DataPath outputArrayPath = selectedInputArray.replaceName(outputArrayName);

  auto fullyConnected = filterArgs.value<bool>(k_FullyConnected_Key);
  const auto labelLimitHandling = static_cast<image_processing::ConnectedComponentLabelLimitHandling>(filterArgs.value<ChoicesParameter::ValueType>(k_ProvisionalLabelLimitHandling_Key));

  return image_processing::ExecuteConnectedComponentImageFilter(dataStructure, imageGeomPath, selectedInputArray, outputArrayPath, fullyConnected, shouldCancel, messageHandler, labelLimitHandling);
}
} // namespace nx::core
