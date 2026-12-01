#include "ErodeObjectMorphologyImageFilter.hpp"

#include "NXImageProcessing/utils/ImageFilterExecutors.hpp"

#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingFilterUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/MorphologyLayout.hpp"
#include "simplnx/Utilities/ImageProcessing/StructuringElement.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <fmt/core.h>

using namespace nx::core;

namespace
{
// Error/warning codes for this filter. Verified free by grepping the whole src/Plugins/NXImageProcessing tree
// (and all of src/) for -85xx codes: the -8520 block is used by Dilate Object Morphology, so this filter uses
// the still-unused -8530 block.
constexpr int32 k_NonScalarInput = -8530;
constexpr int32 k_NonFiniteValue = -8531;
constexpr int32 k_ValueOutOfRange = -8532;
constexpr int32 k_ValueTruncated = -8533;
} // namespace

namespace nx::core
{
std::string ErodeObjectMorphologyImageFilter::name() const
{
  return FilterTraits<ErodeObjectMorphologyImageFilter>::name;
}
std::string ErodeObjectMorphologyImageFilter::className() const
{
  return FilterTraits<ErodeObjectMorphologyImageFilter>::className;
}
Uuid ErodeObjectMorphologyImageFilter::uuid() const
{
  return FilterTraits<ErodeObjectMorphologyImageFilter>::uuid;
}
std::string ErodeObjectMorphologyImageFilter::humanName() const
{
  return "Erode Object Morphology Image Filter";
}
std::vector<std::string> ErodeObjectMorphologyImageFilter::defaultTags() const
{
  return {className(), "NXImageProcessing", "ErodeObjectMorphology", "ObjectMorphology", "Morphology", "BinaryMathematicalMorphology"};
}
Parameters ErodeObjectMorphologyImageFilter::parameters() const
{
  Parameters params;
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<VectorParameter<uint32>>(k_KernelRadius_Key, "Kernel Radius", "The radius of the kernel structuring element.", std::vector<uint32>(3, 1),
                                                          std::vector<std::string>{"X", "Y", "Z"}));
  params.insert(std::make_unique<ChoicesParameter>(k_KernelType_Key, "Kernel Type", "Set the kernel or structuring element used for the morphology.",
                                                   static_cast<uint64>(image_processing::KernelType::Ball), ChoicesParameter::ChoicesType{"Annulus", "Ball", "Box", "Cross"}));
  params.insert(std::make_unique<Float64ParameterType>(k_ObjectValue_Key, "Object Value",
                                                       "The pixel value of the 'Object' to be eroded. Voxels equal to this value are the object; every other value is background. For an integer input "
                                                       "image the value must be finite and within the image type's range.",
                                                       1.0));
  params.insert(
      std::make_unique<Float64ParameterType>(k_BackgroundValue_Key, "Background Value",
                                             "The value assigned to eroded pixels (painted over the border of the object). For an integer input image the value must be finite and within the "
                                             "image type's range.",
                                             0.0));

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
IFilter::VersionType ErodeObjectMorphologyImageFilter::parametersVersion() const
{
  return 1;
}
IFilter::UniquePointerType ErodeObjectMorphologyImageFilter::clone() const
{
  return std::make_unique<ErodeObjectMorphologyImageFilter>();
}
IFilter::PreflightResult ErodeObjectMorphologyImageFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                         const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto imageGeomPath = filterArgs.value<DataPath>(k_InputImageGeomPath_Key);
  auto selectedInputArray = filterArgs.value<DataPath>(k_InputImageDataPath_Key);
  auto outputArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_OutputImageArrayName_Key);
  auto objectValue = filterArgs.value<float64>(k_ObjectValue_Key);
  auto backgroundValue = filterArgs.value<float64>(k_BackgroundValue_Key);
  const DataPath outputArrayPath = selectedInputArray.replaceName(outputArrayName);

  const auto kernelRadius = filterArgs.value<VectorUInt32ParameterType::ValueType>(k_KernelRadius_Key);
  if(auto radiusResult = image_processing::ValidateKernelRadius(kernelRadius); radiusResult.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(std::move(radiusResult), OutputActions{})};
  }
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(imageGeomPath);
  const auto& layoutInputArray = dataStructure.getDataRefAs<IDataArray>(selectedInputArray);
  if(auto layoutResult = image_processing::ValidateMorphologyLayout(imageGeom.getDimensions(), kernelRadius, false, GetDataTypeSize(layoutInputArray.getDataType())); layoutResult.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(image_processing::AddMorphologyLayoutGeometryContext(std::move(layoutResult), imageGeomPath), OutputActions{})};
  }

  const auto& inputArray = dataStructure.getDataRefAs<IDataArray>(selectedInputArray);
  if(inputArray.getNumberOfComponents() != 1)
  {
    return {.output_actions = MakeErrorResult<OutputActions>(k_NonScalarInput, fmt::format("Erode Object Morphology requires a single-component (scalar) input array, but '{}' has {} components.",
                                                                                           selectedInputArray.toString(), inputArray.getNumberOfComponents()))};
  }

  Result<OutputActions> resultOutputActions =
      image_processing::PreflightFullOverwriteImageFilter<image_processing::AllNumeric, image_processing::SameAsInputType>(dataStructure, selectedInputArray, imageGeomPath, outputArrayPath);
  if(resultOutputActions.invalid())
  {
    return {.output_actions = std::move(resultOutputActions)};
  }

  // Both the Float64 Object Value and Background Value are cast to the input element type by the
  // object-morphology façade. That conversion is UNDEFINED for a non-finite or out-of-range value on an
  // integer type (and non-finite would break the exact-equality object test on any type). Validate the Object
  // Value first, then the Background Value; return early on the FIRST error and accumulate any truncation
  // warnings from both (the array is guaranteed present/scalar by the checks above).
  const DataType inputType = inputArray.getDataType();
  Result<> objectGuard = image_processing::ValidateScalarValueForType(inputType, objectValue, "Object Value", k_NonFiniteValue, k_ValueOutOfRange, k_ValueTruncated);
  if(objectGuard.invalid())
  {
    // Intentional: on an error we abort preflight and drop any warning accumulated so far (mirrors
    // ValidateBinaryFgBgInRange); the warning reappears once the erroring value is fixed.
    return {.output_actions = ConvertResultTo<OutputActions>(std::move(objectGuard), OutputActions{})};
  }
  Result<> backgroundGuard = image_processing::ValidateScalarValueForType(inputType, backgroundValue, "Background Value", k_NonFiniteValue, k_ValueOutOfRange, k_ValueTruncated);
  if(backgroundGuard.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(std::move(backgroundGuard), OutputActions{})};
  }
  for(Warning& warning : objectGuard.warnings())
  {
    resultOutputActions.warnings().push_back(std::move(warning));
  }
  for(Warning& warning : backgroundGuard.warnings())
  {
    resultOutputActions.warnings().push_back(std::move(warning));
  }
  return {.output_actions = std::move(resultOutputActions)};
}
Result<> ErodeObjectMorphologyImageFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                       const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  auto imageGeomPath = filterArgs.value<DataPath>(k_InputImageGeomPath_Key);
  auto selectedInputArray = filterArgs.value<DataPath>(k_InputImageDataPath_Key);
  auto outputArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_OutputImageArrayName_Key);
  const DataPath outputArrayPath = selectedInputArray.replaceName(outputArrayName);

  auto kernelRadius = filterArgs.value<VectorParameter<uint32>::ValueType>(k_KernelRadius_Key);
  auto kernelType = filterArgs.value<ChoicesParameter::ValueType>(k_KernelType_Key);
  auto objectValue = filterArgs.value<float64>(k_ObjectValue_Key);
  auto backgroundValue = filterArgs.value<float64>(k_BackgroundValue_Key);

  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(imageGeomPath);
  const auto& inputArray = dataStructure.getDataRefAs<IDataArray>(selectedInputArray);
  if(auto layoutResult = image_processing::ValidateMorphologyLayout(imageGeom.getDimensions(), kernelRadius, false, GetDataTypeSize(inputArray.getDataType())); layoutResult.invalid())
  {
    return image_processing::AddMorphologyLayoutGeometryContext(std::move(layoutResult), imageGeomPath);
  }
  auto kernelResult = image_processing::MakeCheckedStructuringElement(static_cast<image_processing::KernelType>(kernelType), kernelRadius);
  if(kernelResult.invalid())
  {
    return ConvertInvalidResult<void>(std::move(kernelResult));
  }
  const image_processing::StructuringElement& se = kernelResult.value();

  return image_processing::ExecuteObjectMorphologyImageFilter(dataStructure, imageGeomPath, selectedInputArray, outputArrayPath, se, image_processing::ObjectMorphOp::Erode, objectValue,
                                                              backgroundValue, shouldCancel, messageHandler);
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_KernelTypeKey = "KernelType";
constexpr StringLiteralType k_ObjectValueKey = "ObjectValue";
constexpr StringLiteralType k_BackgroundValueKey = "BackgroundValue";
constexpr StringLiteralType k_KernelRadiusKey = "KernelRadius";
constexpr StringLiteralType k_SelectedCellArrayPathKey = "SelectedCellArrayPath";
constexpr StringLiteralType k_NewCellArrayNameKey = "NewCellArrayName";
} // namespace simpl
} // namespace

Result<Arguments> ErodeObjectMorphologyImageFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ErodeObjectMorphologyImageFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::ChoiceFilterParameterConverter>(args, json, simpl::k_KernelTypeKey, k_KernelType_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DoubleFilterParameterConverterType>(args, json, simpl::k_ObjectValueKey, k_ObjectValue_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DoubleFilterParameterConverterType>(args, json, simpl::k_BackgroundValueKey, k_BackgroundValue_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::UInt32Vec3FilterParameterConverterType>(args, json, simpl::k_KernelRadiusKey, k_KernelRadius_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_SelectedCellArrayPathKey, k_InputImageGeomPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SelectedCellArrayPathKey, k_InputImageDataPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::StringFilterParameterConverter>(args, json, simpl::k_NewCellArrayNameKey, k_OutputImageArrayName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
