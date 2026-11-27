#include "SqrtImageFilter.hpp"

#include "NXImageProcessing/utils/ImageFilterTemplateExecutors.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Filter/Output.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingFilterUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/TerminalImageConversion.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <cmath>

using namespace nx::core;

namespace
{
struct SqrtOperation
{
  template <class T, class U>
  auto makeMapOp() const
  {
    return [](T value) -> U { return image_processing::NarrowFloatingImageValue<U>(std::sqrt(static_cast<float64>(value))); };
  }
};
} // namespace

namespace nx::core
{
std::string SqrtImageFilter::name() const
{
  return FilterTraits<SqrtImageFilter>::name;
}
std::string SqrtImageFilter::className() const
{
  return FilterTraits<SqrtImageFilter>::className;
}
Uuid SqrtImageFilter::uuid() const
{
  return FilterTraits<SqrtImageFilter>::uuid;
}
std::string SqrtImageFilter::humanName() const
{
  return "Sqrt Image Filter";
}
std::vector<std::string> SqrtImageFilter::defaultTags() const
{
  return {className(), "NXImageProcessing", "Sqrt", "Pointwise"};
}
Parameters SqrtImageFilter::parameters() const
{
  Parameters params;
  params.insertSeparator(Parameters::Separator{"Input Cell Data"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_InputImageGeomPath_Key, "Image Geometry", "Select the Image Geometry Group from the DataStructure.", DataPath({"Image Geometry"}),
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_InputImageDataPath_Key, "Input Cell Data", "The image data that will be processed by this filter.", DataPath{}, GetDataArrayOnlyTypes(),
                                                          nx::core::image_processing::GetScalarNumericTypes()));
  params.insertSeparator(Parameters::Separator{"Output Cell Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_OutputImageArrayName_Key, "Output Cell Data",
                                                          "The result of the processing will be stored in this Data Array inside the same group as the input data.", "Output Image Data"));
  return params;
}
IFilter::VersionType SqrtImageFilter::parametersVersion() const
{
  return 1;
}
IFilter::UniquePointerType SqrtImageFilter::clone() const
{
  return std::make_unique<SqrtImageFilter>();
}
IFilter::PreflightResult SqrtImageFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                        const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto imageGeomPath = filterArgs.value<DataPath>(k_InputImageGeomPath_Key);
  auto selectedInputArray = filterArgs.value<DataPath>(k_InputImageDataPath_Key);
  auto outputArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_OutputImageArrayName_Key);
  const DataPath outputArrayPath = selectedInputArray.replaceName(outputArrayName);

  Result<OutputActions> resultOutputActions =
      image_processing::PreflightFullOverwriteImageFilter<image_processing::AllNumeric, image_processing::IntegerToFloat64Type>(dataStructure, selectedInputArray, imageGeomPath, outputArrayPath);
  return {.output_actions = std::move(resultOutputActions)};
}
Result<> SqrtImageFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                      const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  auto selectedInputArray = filterArgs.value<DataPath>(k_InputImageDataPath_Key);
  auto outputArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_OutputImageArrayName_Key);
  const DataPath outputArrayPath = selectedInputArray.replaceName(outputArrayName);

  const SqrtOperation operation{};
  return image_processing::ExecuteImageFilter<image_processing::AllNumeric, image_processing::IntegerToFloat64Type>(dataStructure, selectedInputArray, outputArrayPath, operation, shouldCancel,
                                                                                                                    messageHandler);
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_SelectedCellArrayPathKey = "SelectedCellArrayPath";
constexpr StringLiteralType k_NewCellArrayNameKey = "NewCellArrayName";
} // namespace simpl
} // namespace

Result<Arguments> SqrtImageFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = SqrtImageFilter().getDefaultArguments();
  std::vector<Result<>> results;
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_SelectedCellArrayPathKey, k_InputImageGeomPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SelectedCellArrayPathKey, k_InputImageDataPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::StringFilterParameterConverter>(args, json, simpl::k_NewCellArrayNameKey, k_OutputImageArrayName_Key));
  Result<> conversionResult = MergeResults(std::move(results));
  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
