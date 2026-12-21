#include "ReadImageStackFilter.hpp"

#include "NXImageProcessing/Filters/Algorithms/ReadImageStack.hpp"
#include "NXImageProcessing/Filters/Algorithms/ReadImageStackCropping.hpp"
#include "NXImageProcessing/Filters/ReadImageFilter.hpp"

#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Filter/Actions/DeleteDataAction.hpp"
#include "simplnx/Filter/Actions/RenameDataAction.hpp"
#include "simplnx/Filter/Actions/UpdateImageGeomAction.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/CropGeometryParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeneratedFileListParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/GeometryHelpers.hpp"
#include "simplnx/Utilities/GeometryUtilities.hpp"
#include "simplnx/Utilities/ImageIO/ImageIOUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/ColorToGrayScale.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageGeometryResample.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <array>
#include <filesystem>
#include <limits>
#include <string_view>

using namespace nx::core;

namespace
{
const ChoicesParameter::ChoicesType k_SliceOperationChoices = {"None", "Flip about X axis", "Flip about Y axis"};

constexpr nx::core::StringLiteralType k_NoResamplingMode = "Do Not Resample (0)";
constexpr nx::core::StringLiteralType k_ScalingMode = "Scaling (1)";
constexpr nx::core::StringLiteralType k_ExactDimensions = "Exact X/Y Dimensions (2)";
const nx::core::ChoicesParameter::ChoicesType k_ResamplingChoices = {k_NoResamplingMode, k_ScalingMode, k_ExactDimensions};
const nx::core::ChoicesParameter::ValueType k_NoResampleModeIndex = 0;
const nx::core::ChoicesParameter::ValueType k_ScalingModeIndex = 1;
const nx::core::ChoicesParameter::ValueType k_ExactDimensionsModeIndex = 2;

constexpr int32 k_ExactDimensionsProduct = -86175;
constexpr int32 k_ResampledStackProduct = -86235;

// Walks the action list returned by a sub-filter's preflight and returns the first action of
// the requested concrete type, or nullptr if none match. Replaces brittle index-based lookups
// like actions.at(0) that silently break if the sub-filter starts emitting actions in a
// different order or interleaves new ones.
template <typename ActionT>
const ActionT* FindFirstActionOfType(const std::vector<nx::core::AnyDataActionType>& actions)
{
  for(const auto& action : actions)
  {
    if(const auto* typedPtr = dynamic_cast<const ActionT*>(action.get()); typedPtr != nullptr)
    {
      return typedPtr;
    }
  }
  return nullptr;
}
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ReadImageStackFilter::name() const
{
  return FilterTraits<ReadImageStackFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ReadImageStackFilter::className() const
{
  return FilterTraits<ReadImageStackFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ReadImageStackFilter::uuid() const
{
  return FilterTraits<ReadImageStackFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ReadImageStackFilter::humanName() const
{
  return "Read Images [3D Stack]";
}

//------------------------------------------------------------------------------
std::vector<std::string> ReadImageStackFilter::defaultTags() const
{
  return {className(), "IO", "Input", "Read", "Import", "Image", "Tif", "JPEG", "PNG"};
}

//------------------------------------------------------------------------------
Parameters ReadImageStackFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(
      std::make_unique<GeneratedFileListParameter>(k_InputFileListInfo_Key, "Input File List", "The list of 2D image files to be read in to a 3D volume", GeneratedFileListParameter::ValueType{}));

  params.insertSeparator(Parameters::Separator{"Cropping Options"});
  params.insert(std::make_unique<CropGeometryParameter>(
      k_CroppingOptions_Key, "Cropping Options",
      "The cropping options used to crop images.  These include picking the cropping type, the cropping dimensions, and the cropping ranges for each chosen dimension.",
      CropGeometryParameter::ValueType{}));

  params.insertSeparator(Parameters::Separator{"Geometry Metadata Overrides"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_ChangeOrigin_Key, "Set Origin", "Specifies if the origin should be changed", false));
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_Origin_Key, "Origin (Physical Units)", "The origin of the 3D volume", std::vector<float32>{0.0F, 0.0F, 0.0F},
                                                             std::vector<std::string>{"X", "Y", "Z"}));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_ChangeSpacing_Key, "Set Spacing", "Specifies if the spacing should be changed", false));
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_Spacing_Key, "Spacing (Physical Units)", "The spacing of the 3D volume", std::vector<float32>{1.0F, 1.0F, 1.0F},
                                                             std::vector<std::string>{"X", "Y", "Z"}));
  params.insert(std::make_unique<ChoicesParameter>(k_OriginSpacingProcessing_Key, "Origin & Spacing Processing", "Whether the origin & spacing should be preprocessed or postprocessed.", 1,
                                                   ChoicesParameter::ChoicesType{"Preprocessed", "Postprocessed"}));

  params.insertSeparator(Parameters::Separator{"Resampling Options"});
  params.insertLinkableParameter(std::make_unique<ChoicesParameter>(k_ResampleImagesChoice_Key, "Resample Images",
                                                                    "Mode can be [0] Do Not Rescale, [1] Scaling as Percent, [2] Exact X/Y Dimensions For Resampling Along Z Axis",
                                                                    ::k_NoResampleModeIndex, ::k_ResamplingChoices));
  params.insert(std::make_unique<Float32ParameterType>(
      k_Scaling_Key, "Scaling (%)",
      "The scaling of the 3D volume, in percentages. Percentage must be greater than or equal to 1.0f. Larger percentages will cause more voxels, smaller percentages "
      "will cause less voxels. For example, 10.0 is one-tenth the original number of pixels.  200.0 is double the number of pixels.",
      100.0f, Float32ParameterType::BoundsType::AtLeast(1.0F)));
  params.insert(
      std::make_unique<VectorUInt64ParameterType>(k_ExactXYDimensions_Key, "Exact 2D Dimensions (Pixels)",
                                                  "The supplied dimensions will be used to determine the resampled output geometry size. See associated Filter documentation for further detail.",
                                                  std::vector<uint64>{100, 100}, std::vector<std::string>({"X", "Y"}), VectorUInt64ParameterType::BoundsType::AtLeast(1)));

  params.insertSeparator(Parameters::Separator{"Other Slice Options"});
  params.insertLinkableParameter(
      std::make_unique<BoolParameter>(k_ConvertToGrayScale_Key, "Convert To GrayScale", "The filter will show an error if the images are already in grayscale format", false));
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_ColorWeights_Key, "Color Weighting", "RGB weights for the grayscale conversion using the luminosity algorithm.",
                                                             std::vector<float32>{0.2125f, 0.7154f, 0.0721f}, std::vector<std::string>({"Red", "Green", "Blue"}),
                                                             VectorFloat32ParameterType::BoundsType::NonNegative()));
  params.insertLinkableParameter(
      std::make_unique<ChoicesParameter>(k_ImageTransformChoice_Key, "Flip Slice", "Operation that is performed on each slice. 0=None, 1=Flip about X, 2=Flip about Y", 0, k_SliceOperationChoices));

  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_ChangeDataType_Key, "Set Image Data Type", "Set the final created image data type.", false));
  params.insert(std::make_unique<ChoicesParameter>(k_ImageDataType_Key, "Output Data Type", "Numeric Type of data to create", 0ULL,
                                                   ChoicesParameter::ChoicesType{"uint8", "uint16", "uint32"})); // Sequence Dependent DO NOT REORDER

  params.insertSeparator(Parameters::Separator{"Output Data"});
  params.insert(std::make_unique<DataGroupCreationParameter>(k_ImageGeometryPath_Key, "Created Image Geometry", "The path to the created Image Geometry", DataPath({"ImageDataContainer"})));
  params.insert(std::make_unique<DataObjectNameParameter>(k_CellDataName_Key, "Cell Data Name", "The name of the created cell attribute matrix", ImageGeom::k_CellAttributeMatrixName));
  params.insert(std::make_unique<DataObjectNameParameter>(k_ImageDataArrayPath_Key, "Created Image Data", "The path to the created image data array", "ImageData"));

  params.linkParameters(k_ConvertToGrayScale_Key, k_ColorWeights_Key, true);
  params.linkParameters(k_ResampleImagesChoice_Key, k_Scaling_Key, ::k_ScalingModeIndex);
  params.linkParameters(k_ResampleImagesChoice_Key, k_ExactXYDimensions_Key, ::k_ExactDimensionsModeIndex);
  params.linkParameters(k_ChangeDataType_Key, k_ImageDataType_Key, true);
  params.linkParameters(k_ChangeOrigin_Key, k_Origin_Key, true);
  params.linkParameters(k_ChangeSpacing_Key, k_Spacing_Key, true);
  params.linkParameters(k_ChangeOrigin_Key, k_OriginSpacingProcessing_Key, true);
  params.linkParameters(k_ChangeSpacing_Key, k_OriginSpacingProcessing_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ReadImageStackFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ReadImageStackFilter::clone() const
{
  return std::make_unique<ReadImageStackFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ReadImageStackFilter::preflightImpl(const DataStructure& /*dataStructure*/, const Arguments& filterArgs, const MessageHandler& messageHandler,
                                                             const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  auto inputFileListInfo = filterArgs.value<GeneratedFileListParameter::ValueType>(k_InputFileListInfo_Key);
  auto shouldChangeOrigin = filterArgs.value<bool>(k_ChangeOrigin_Key);
  auto shouldChangeSpacing = filterArgs.value<bool>(k_ChangeSpacing_Key);
  auto origin = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_Origin_Key);
  auto spacing = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_Spacing_Key);
  auto originSpacingProcessing = static_cast<OriginSpacingProcessing>(filterArgs.value<ChoicesParameter::ValueType>(k_OriginSpacingProcessing_Key));
  auto imageGeomPath = filterArgs.value<DataPath>(k_ImageGeometryPath_Key);
  auto imageDataArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_ImageDataArrayPath_Key);
  auto cellDataName = filterArgs.value<DataObjectNameParameter::ValueType>(k_CellDataName_Key);
  auto convertToGrayScale = filterArgs.value<bool>(k_ConvertToGrayScale_Key);
  auto colorWeights = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_ColorWeights_Key);
  auto resampleImagesChoice = filterArgs.value<ChoicesParameter::ValueType>(k_ResampleImagesChoice_Key);
  auto scalingValue = filterArgs.value<Float32ParameterType::ValueType>(k_Scaling_Key);
  auto exactXYDims = filterArgs.value<VectorUInt64ParameterType::ValueType>(k_ExactXYDimensions_Key);

  usize requestedSlicePixels = 0;
  if(resampleImagesChoice == k_ExactDimensionsModeIndex)
  {
    const std::array<uint64, 3> dimensions = {exactXYDims[0], exactXYDims[1], 1};
    auto validation = geometry_utilities::ValidateImageDimensionProduct(dimensions, "Exact 2D Dimensions (Pixels)", k_ExactDimensionsProduct);
    if(validation.invalid())
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(validation))};
    }
    requestedSlicePixels = validation.value()[0] * validation.value()[1];
  }

  auto changeDataType = filterArgs.value<bool>(k_ChangeDataType_Key);
  auto imageDataTypeChoice = filterArgs.value<ChoicesParameter::ValueType>(k_ImageDataType_Key);
  auto croppingOptions = filterArgs.value<CropGeometryParameter::ValueType>(k_CroppingOptions_Key);

  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  std::vector<std::string> files = inputFileListInfo.generate();

  if(files.empty())
  {
    return {.output_actions = MakeErrorResult<OutputActions>(-1, "GeneratedFileList must not be empty")};
  }

  DataStructure tmpDs;
  std::vector<usize> outputDims;
  std::vector<float32> outputSpacing;
  std::vector<float32> outputOrigin;
  IGeometry::LengthUnit outputUnits = IGeometry::LengthUnit::Micrometer;

  // Preflight the first slice through ReadImageFilter to get the 2D geometry/array actions; the Z
  // dimension is adjusted below from the file-list length (and any Z cropping) before we append our
  // own actions.
  ReadImageSubFilterConfig subConfig{};
  subConfig.file_path = files.at(0);
  subConfig.image_geometry_path = imageGeomPath;
  subConfig.cell_data_name = cellDataName;
  subConfig.image_data_array_name = imageDataArrayName;
  subConfig.change_origin = shouldChangeOrigin;
  subConfig.change_spacing = shouldChangeSpacing;
  subConfig.origin = origin;
  subConfig.spacing = spacing;
  subConfig.origin_spacing_processing = originSpacingProcessing;
  subConfig.change_data_type = changeDataType;
  subConfig.image_data_type = ChoiceToImageDataType(imageDataTypeChoice);
  subConfig.cropping_options = croppingOptions;

  ReadImageFilter imageReader;
  // The stack reads one slice per file, so the per-file preflight must describe a single-page (Z == 1)
  // 2D read; the Z dimension is set from the file-list length below. Without this hint a multi-page first
  // file would report its own page count here (and could attempt a per-file Z crop that does not apply).
  imageReader.setReadSinglePageOnly(true);
  PreflightResult imageReaderResult = imageReader.preflight(tmpDs, BuildReadImageFilterArgs(subConfig), messageHandler, shouldCancel);
  if(imageReaderResult.output_actions.invalid())
  {
    return imageReaderResult;
  }

  resultOutputActions.warnings() = imageReaderResult.output_actions.warnings();

  const auto* createImageGeomActionPtr = FindFirstActionOfType<CreateImageGeometryAction>(imageReaderResult.output_actions.value().actions);
  if(createImageGeomActionPtr == nullptr)
  {
    return MakePreflightErrorResult(-23530, "Internal error: ReadImageFilter preflight did not produce a CreateImageGeometryAction.");
  }
  {
    outputDims = createImageGeomActionPtr->dims();
    outputSpacing = createImageGeomActionPtr->spacing();
    outputOrigin = createImageGeomActionPtr->origin();
    outputUnits = createImageGeomActionPtr->units();

    const auto zRangeResult = ComputeCroppedZRange(croppingOptions, files.size(), origin, spacing, shouldChangeOrigin, shouldChangeSpacing, originSpacingProcessing);
    if(zRangeResult.invalid())
    {
      const Error& zRangeError = zRangeResult.errors().front();
      return MakePreflightErrorResult(zRangeError.code, zRangeError.message);
    }
    resultOutputActions.warnings().insert(resultOutputActions.warnings().end(), zRangeResult.warnings().begin(), zRangeResult.warnings().end());
    const auto& zRange = zRangeResult.value();
    outputDims.back() = zRange.z_max - zRange.z_min + 1;
    outputOrigin.back() += static_cast<float32>(zRange.z_min) * outputSpacing.back();

    resultOutputActions.value().appendAction(std::make_unique<CreateImageGeometryAction>(createImageGeomActionPtr->path(), outputDims, outputOrigin, outputSpacing,
                                                                                         createImageGeomActionPtr->cellAttributeMatrixName(), createImageGeomActionPtr->units()));
    const auto* createArrayActionPtr = FindFirstActionOfType<CreateArrayAction>(imageReaderResult.output_actions.value().actions);
    if(createArrayActionPtr == nullptr)
    {
      return MakePreflightErrorResult(-23531, "Internal error: ReadImageFilter preflight did not produce a CreateArrayAction.");
    }
    auto stackShapeResult = TupleShapeType::Create(std::vector<usize>(outputDims.rbegin(), outputDims.rend()), createArrayActionPtr->path().toString());
    if(stackShapeResult.invalid())
    {
      return {.output_actions = MergeResults(std::move(resultOutputActions), ConvertInvalidResult<OutputActions>(std::move(stackShapeResult)))};
    }
    resultOutputActions.value().appendAction(std::make_unique<CreateArrayAction>(createArrayActionPtr->type(), stackShapeResult.value(), createArrayActionPtr->componentDims(),
                                                                                 createArrayActionPtr->path(), createArrayActionPtr->dataFormat(), createArrayActionPtr->fillValue()));

    // The resampler sees one decoded slice at a time. Use its metadata to plan X/Y.
    const auto& previewActions = resampleImagesChoice == k_NoResampleModeIndex ? resultOutputActions.value() : imageReaderResult.output_actions.value();
    Result<> actionsResult = previewActions.applyAll(tmpDs, IDataAction::Mode::Preflight);
    if(actionsResult.invalid())
    {
      return {.output_actions = ConvertResultTo<OutputActions>(std::move(actionsResult), {})};
    }
  }

  DataPath currentImageGeomPath = imageGeomPath;
  std::vector<DataPath> pathsToDelete;

  if(resampleImagesChoice != k_NoResampleModeIndex)
  {
    ResampleImageGeomInputValues resampleInputValues{};
    resampleInputValues.selected_image_geometry_path = currentImageGeomPath;
    resampleInputValues.remove_original_image_geom = false;
    resampleInputValues.created_image_geometry_path = ResampledTemporaryGeometryPath(imageGeomPath);
    resampleInputValues.resampling_mode = resampleImagesChoice;
    if(resampleImagesChoice == k_ScalingModeIndex)
    {
      resampleInputValues.scaling = {scalingValue, scalingValue, 100.0F};
    }
    else if(resampleImagesChoice == k_ExactDimensionsModeIndex)
    {
      resampleInputValues.exact_dimensions = {exactXYDims[0], exactXYDims[1], 1};
    }
    PreflightResult resampleImageResult = PreflightImageGeometryResample(tmpDs, resampleInputValues);
    if(resampleImageResult.output_actions.invalid())
    {
      return resampleImageResult;
    }

    resultOutputActions.warnings().insert(resultOutputActions.warnings().end(), resampleImageResult.output_actions.warnings().begin(), resampleImageResult.output_actions.warnings().end());

    createImageGeomActionPtr = FindFirstActionOfType<CreateImageGeometryAction>(resampleImageResult.output_actions.value().actions);
    if(createImageGeomActionPtr == nullptr)
    {
      return MakePreflightErrorResult(-23532, "Internal error: ResampleImageGeomFilter preflight did not produce a CreateImageGeometryAction.");
    }

    std::vector<usize> dims = createImageGeomActionPtr->dims();
    dims.back() = outputDims.back();
    // Check the requested size even when invalid derived spacing gives a one-cell preview.
    const usize plannedSlicePixels = dims[0] * dims[1];
    const bool requestedSliceIsLarger = requestedSlicePixels > plannedSlicePixels;
    const usize largestSlicePixels = requestedSliceIsLarger ? requestedSlicePixels : plannedSlicePixels;
    if(largestSlicePixels > std::numeric_limits<usize>::max() / dims[2])
    {
      const uint64 x = requestedSliceIsLarger ? exactXYDims[0] : dims[0];
      const uint64 y = requestedSliceIsLarger ? exactXYDims[1] : dims[1];
      const std::string_view parameter = resampleImagesChoice == k_ScalingModeIndex ? "Scaling (%)" : "Exact 2D Dimensions (Pixels)";
      return MakePreflightErrorResult(k_ResampledStackProduct,
                                      fmt::format("The resampled stack (X={}, Y={}, Z={} slices) would have too many pixels. Decrease {} or select fewer slices.", x, y, dims[2], parameter));
    }

    outputDims = dims;
    const auto stackZSpacing = outputSpacing.back();
    outputSpacing = createImageGeomActionPtr->spacing();
    outputSpacing.back() = stackZSpacing;
    outputUnits = createImageGeomActionPtr->units();
    resultOutputActions.value().appendAction(
        std::make_unique<CreateImageGeometryAction>(createImageGeomActionPtr->path(), outputDims, outputOrigin, outputSpacing, createImageGeomActionPtr->cellAttributeMatrixName(), outputUnits));

    const auto* createArrayActionPtr = FindFirstActionOfType<CreateArrayAction>(resampleImageResult.output_actions.value().actions);
    if(createArrayActionPtr == nullptr)
    {
      return MakePreflightErrorResult(-23533, "Internal error: ResampleImageGeomFilter preflight did not produce a CreateArrayAction.");
    }
    resultOutputActions.value().appendAction(std::make_unique<CreateArrayAction>(createArrayActionPtr->type(), TupleShapeType::FromStorage(std::vector<usize>(outputDims.rbegin(), outputDims.rend())),
                                                                                 createArrayActionPtr->componentDims(), createArrayActionPtr->path(), createArrayActionPtr->dataFormat(),
                                                                                 createArrayActionPtr->fillValue()));

    tmpDs = DataStructure();
    Result<> actionsResult = resultOutputActions.value().applyAll(tmpDs, IDataAction::Mode::Preflight);
    if(actionsResult.invalid())
    {
      return {.output_actions = ConvertResultTo<OutputActions>(std::move(actionsResult), {})};
    }

    pathsToDelete.push_back(currentImageGeomPath);
    currentImageGeomPath = resampleInputValues.created_image_geometry_path;
  }

  const DataPath imageDataPath = currentImageGeomPath.createChildPath(cellDataName).createChildPath(imageDataArrayName);
  auto& imageData = tmpDs.getDataRefAs<IDataArray>(imageDataPath);
  if(convertToGrayScale)
  {
    if(imageData.getDataType() != DataType::uint8)
    {
      return MakePreflightErrorResult(-23504, fmt::format("The input DataType is {} which cannot be converted to grayscale. Please turn off the 'Convert To Grayscale' option.",
                                                          nx::core::DataTypeToString(imageData.getDataType())));
    }

    if(imageData.getNumberOfComponents() < 3)
    {
      return MakePreflightErrorResult(
          -23507, fmt::format("'Convert To GrayScale' requires at least 3 components. DataArray '{}' has {} components. Turn off 'Convert To GrayScale' or select RGB input images.",
                              imageDataPath.toString(), imageData.getNumberOfComponents()));
    }

    ConvertColorToGrayScaleInputValues grayscaleInputValues;
    grayscaleInputValues.conversion_algorithm = 0;
    grayscaleInputValues.color_weights = colorWeights;
    grayscaleInputValues.color_channel = 0;
    grayscaleInputValues.input_data_array_paths = {imageDataPath};
    grayscaleInputValues.output_array_prefix = "grayscale_";
    auto weightsResult = PreflightLuminosityWeights(colorWeights);
    if(weightsResult.invalid())
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(weightsResult))};
    }
    auto& weightValues = weightsResult.value();
    preflightUpdatedValues.insert(preflightUpdatedValues.end(), weightValues.begin(), weightValues.end());
    PreflightResult grayscaleImageResult = PreflightColorToGrayScale(tmpDs, grayscaleInputValues);
    if(grayscaleImageResult.output_actions.invalid())
    {
      return grayscaleImageResult;
    }
    Result<> actionsResult = grayscaleImageResult.output_actions.value().applyAll(tmpDs, IDataAction::Mode::Preflight);
    if(actionsResult.invalid())
    {
      return {.output_actions = ConvertResultTo<OutputActions>(std::move(actionsResult), {})};
    }

    resultOutputActions = MergeOutputActionResults(resultOutputActions, grayscaleImageResult.output_actions);

    resultOutputActions.value().appendDeferredAction(std::make_unique<DeleteDataAction>(imageDataPath));
    const DataPath grayscaleImageDataPath = currentImageGeomPath.createChildPath(cellDataName).createChildPath("grayscale_" + imageDataArrayName);
    resultOutputActions.value().appendDeferredAction(std::make_unique<RenameDataAction>(grayscaleImageDataPath, imageDataArrayName));
  }
  else
  {
    if(changeDataType && imageData.getComponentShape().at(0) != 1)
    {
      return MakePreflightErrorResult(
          -23506, fmt::format("Changing the array type requires the input image data to be a scalar value OR the image data can be RGB but you must also select 'Convert to Grayscale'"));
    }
  }

  for(const DataPath& pathToDelete : pathsToDelete)
  {
    resultOutputActions.value().appendDeferredAction(std::make_unique<DeleteDataAction>(pathToDelete));
  }

  if(originSpacingProcessing == OriginSpacingProcessing::Postprocessed && (shouldChangeOrigin || shouldChangeSpacing))
  {
    resultOutputActions.value().appendDeferredAction(std::make_unique<UpdateImageGeomAction>(shouldChangeOrigin ? FloatVec3Type(origin) : std::optional<FloatVec3Type>{},
                                                                                             shouldChangeSpacing ? FloatVec3Type(spacing) : std::optional<FloatVec3Type>{}, currentImageGeomPath));
    outputSpacing = spacing;
    outputOrigin = origin;
  }

  if(currentImageGeomPath != imageGeomPath)
  {
    resultOutputActions.value().appendDeferredAction(std::make_unique<RenameDataAction>(currentImageGeomPath, imageGeomPath.getTargetName()));
  }

  preflightUpdatedValues.push_back({"Output Geometry", nx::core::geometry_helpers::description::GenerateGeometryInfo(outputDims, outputSpacing, outputOrigin, outputUnits)});

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ReadImageStackFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                           const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  auto inputFileListInfo = filterArgs.value<GeneratedFileListParameter::ValueType>(k_InputFileListInfo_Key);

  ReadImageStackInputValues inputValues;
  inputValues.file_list = inputFileListInfo.generate();
  inputValues.image_geometry_path = filterArgs.value<DataPath>(k_ImageGeometryPath_Key);
  inputValues.image_data_array_name = filterArgs.value<DataObjectNameParameter::ValueType>(k_ImageDataArrayPath_Key);
  inputValues.cell_data_name = filterArgs.value<DataObjectNameParameter::ValueType>(k_CellDataName_Key);
  inputValues.change_origin = filterArgs.value<bool>(k_ChangeOrigin_Key);
  inputValues.origin = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_Origin_Key);
  inputValues.change_spacing = filterArgs.value<bool>(k_ChangeSpacing_Key);
  inputValues.spacing = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_Spacing_Key);
  inputValues.origin_spacing_processing = static_cast<OriginSpacingProcessing>(filterArgs.value<ChoicesParameter::ValueType>(k_OriginSpacingProcessing_Key));
  inputValues.image_transform = static_cast<ImageFlipTransform>(filterArgs.value<ChoicesParameter::ValueType>(k_ImageTransformChoice_Key));
  inputValues.convert_to_gray_scale = filterArgs.value<bool>(k_ConvertToGrayScale_Key);
  inputValues.color_weights = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_ColorWeights_Key);
  inputValues.resample_images_choice = filterArgs.value<ChoicesParameter::ValueType>(k_ResampleImagesChoice_Key);
  inputValues.scaling = filterArgs.value<Float32ParameterType::ValueType>(k_Scaling_Key);
  inputValues.exact_xy_dimensions = filterArgs.value<VectorUInt64ParameterType::ValueType>(k_ExactXYDimensions_Key);
  inputValues.change_data_type = filterArgs.value<bool>(k_ChangeDataType_Key);
  inputValues.image_data_type = ChoiceToImageDataType(filterArgs.value<ChoicesParameter::ValueType>(k_ImageDataType_Key));
  inputValues.cropping_options = filterArgs.value<CropGeometryParameter::ValueType>(k_CroppingOptions_Key);

  return ReadImageStack(dataStructure, messageHandler, shouldCancel, inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_InputFileListInfoKey = "InputFileListInfo";
constexpr StringLiteralType k_OriginKey = "Origin";
constexpr StringLiteralType k_SpacingKey = "Spacing";
constexpr StringLiteralType k_ResolutionKey = "Resolution";
constexpr StringLiteralType k_ImageTransformChoiceKey = "ImageTransformChoice";
constexpr StringLiteralType k_DataContainerNameKey = "DataContainerName";
constexpr StringLiteralType k_CellAttributeMatrixNameKey = "CellAttributeMatrixName";
constexpr StringLiteralType k_ImageDataArrayNameKey = "ImageDataArrayName";
} // namespace simpl
} // namespace

Result<Arguments> ReadImageStackFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ReadImageStackFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FileListInfoFilterParameterConverter>(args, json, simpl::k_InputFileListInfoKey, k_InputFileListInfo_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatVec3FilterParameterConverterType>(args, json, simpl::k_OriginKey, k_Origin_Key));
  Result<> spacingResult = simpl_conversion::ConvertParameter<simpl_conversion::FloatVec3FilterParameterConverterType>(args, json, simpl::k_SpacingKey, k_Spacing_Key);
  if(spacingResult.invalid())
  {
    // The 6.5 key for spacing was named resolution.
    results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatVec3FilterParameterConverterType>(args, json, simpl::k_ResolutionKey, k_Spacing_Key));
  }
  else
  {
    results.push_back(std::move(spacingResult));
  }
  Result<> transformResult = simpl_conversion::ConvertParameter<simpl_conversion::ChoiceFilterParameterConverter>(args, json, simpl::k_ImageTransformChoiceKey, k_ImageTransformChoice_Key);
  if(transformResult.valid())
  {
    // This parameter does not appear in 6.5, so include it only when conversion succeeds.
    results.push_back(std::move(transformResult));
  }
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DCPathBuilderFilterParameterConverter>(args, json, simpl::k_DataContainerNameKey, k_ImageGeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_CellAttributeMatrixNameKey, k_CellDataName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_ImageDataArrayNameKey, k_ImageDataArrayPath_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
