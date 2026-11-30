#include "SignedDanielssonDistanceMapImageFilter.hpp"

#include "NXImageProcessing/utils/ImageFilterExecutors.hpp"

#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingFilterUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

using namespace nx::core;

namespace nx::core
{
std::string SignedDanielssonDistanceMapImageFilter::name() const
{
  return FilterTraits<SignedDanielssonDistanceMapImageFilter>::name;
}
std::string SignedDanielssonDistanceMapImageFilter::className() const
{
  return FilterTraits<SignedDanielssonDistanceMapImageFilter>::className;
}
Uuid SignedDanielssonDistanceMapImageFilter::uuid() const
{
  return FilterTraits<SignedDanielssonDistanceMapImageFilter>::uuid;
}
std::string SignedDanielssonDistanceMapImageFilter::humanName() const
{
  return "Signed Danielsson Distance Map Image Filter";
}
std::vector<std::string> SignedDanielssonDistanceMapImageFilter::defaultTags() const
{
  return {className(), "NXImageProcessing", "SignedDanielssonDistanceMap", "DistanceMap", "MathematicalMorphology", "Morphology"};
}
Parameters SignedDanielssonDistanceMapImageFilter::parameters() const
{
  Parameters params;
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<BoolParameter>(k_InsideIsPositive_Key, "Inside Is Positive",
                                                "Whether the distance is positive inside the object and negative outside (On) or negative inside and positive outside (Off). Default is Off.", false));
  params.insert(std::make_unique<BoolParameter>(k_SquaredDistance_Key, "Squared Distance",
                                                "Whether the output stores the squared Euclidean distance (On) or the true Euclidean distance (Off). Default is Off.", false));
  params.insert(std::make_unique<BoolParameter>(k_UseImageSpacing_Key, "Use Image Spacing",
                                                "Whether distances are measured in physical units using the Image Geometry's per-axis spacing (On) or in voxel units (Off). Default is Off.", false));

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
IFilter::VersionType SignedDanielssonDistanceMapImageFilter::parametersVersion() const
{
  return 1;
}
IFilter::UniquePointerType SignedDanielssonDistanceMapImageFilter::clone() const
{
  return std::make_unique<SignedDanielssonDistanceMapImageFilter>();
}
IFilter::PreflightResult SignedDanielssonDistanceMapImageFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                               const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto imageGeomPath = filterArgs.value<DataPath>(k_InputImageGeomPath_Key);
  auto selectedInputArray = filterArgs.value<DataPath>(k_InputImageDataPath_Key);
  auto outputArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_OutputImageArrayName_Key);
  const DataPath outputArrayPath = selectedInputArray.replaceName(outputArrayName);

  // requireScalar=true: the distance transform is defined on scalar images. The distance output is a FIXED float32
  // (matching the legacy ITK Signed Danielsson FilterOutputType), so AlwaysFloat32Type maps every integer input type to a
  // float32 output array. IntegerOnly restricts the input to the integer scalar types.
  Result<OutputActions> resultOutputActions = image_processing::PreflightFullOverwriteImageFilter<image_processing::IntegerOnly, image_processing::AlwaysFloat32Type>(
      dataStructure, selectedInputArray, imageGeomPath, outputArrayPath, /*requireScalar=*/true);
  return {.output_actions = std::move(resultOutputActions)};
}
Result<> SignedDanielssonDistanceMapImageFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                             const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  auto imageGeomPath = filterArgs.value<DataPath>(k_InputImageGeomPath_Key);
  auto selectedInputArray = filterArgs.value<DataPath>(k_InputImageDataPath_Key);
  auto outputArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_OutputImageArrayName_Key);
  const DataPath outputArrayPath = selectedInputArray.replaceName(outputArrayName);

  auto insideIsPositive = filterArgs.value<bool>(k_InsideIsPositive_Key);
  auto squaredDistance = filterArgs.value<bool>(k_SquaredDistance_Key);
  auto useImageSpacing = filterArgs.value<bool>(k_UseImageSpacing_Key);

  return image_processing::ExecuteSignedDanielssonDistanceMapImageFilter(dataStructure, imageGeomPath, selectedInputArray, outputArrayPath, insideIsPositive, squaredDistance, useImageSpacing,
                                                                         shouldCancel, messageHandler);
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_InsideIsPositiveKey = "InsideIsPositive";
constexpr StringLiteralType k_SquaredDistanceKey = "SquaredDistance";
constexpr StringLiteralType k_UseImageSpacingKey = "UseImageSpacing";
constexpr StringLiteralType k_SelectedCellArrayPathKey = "SelectedCellArrayPath";
constexpr StringLiteralType k_NewCellArrayNameKey = "NewCellArrayName";
} // namespace simpl
} // namespace

Result<Arguments> SignedDanielssonDistanceMapImageFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = SignedDanielssonDistanceMapImageFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::BooleanFilterParameterConverter>(args, json, simpl::k_InsideIsPositiveKey, k_InsideIsPositive_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::BooleanFilterParameterConverter>(args, json, simpl::k_SquaredDistanceKey, k_SquaredDistance_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::BooleanFilterParameterConverter>(args, json, simpl::k_UseImageSpacingKey, k_UseImageSpacing_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_SelectedCellArrayPathKey, k_InputImageGeomPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SelectedCellArrayPathKey, k_InputImageDataPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::StringFilterParameterConverter>(args, json, simpl::k_NewCellArrayNameKey, k_OutputImageArrayName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
