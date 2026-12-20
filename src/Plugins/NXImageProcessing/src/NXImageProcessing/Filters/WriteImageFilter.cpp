#include "WriteImageFilter.hpp"

#include "NXImageProcessing/Filters/Algorithms/WriteImage.hpp"

#include "simplnx/Common/AtomicFile.hpp"
#include "simplnx/Common/DataTypeUtilities.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Filter/Actions/EmptyAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/CreateColorMapParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/ColorTableUtilities.hpp"
#include "simplnx/Utilities/ImageIO/ImageIOEnums.hpp"
#include "simplnx/Utilities/ImageIO/ImageIOFactory.hpp"
#include "simplnx/Utilities/ImageIO/ImageIOUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"
#include "simplnx/Utilities/ScaleBarRenderer.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <fmt/core.h>
#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <set>

namespace fs = std::filesystem;

using namespace nx::core;

namespace
{
bool IsValidFillCharacter(char fillCharacter)
{
  const bool isControlCharacter = fillCharacter >= 0 && fillCharacter <= 31;
  const std::string_view invalidCharacters = "{}\\/:*?\"<>|";
  return !isControlCharacter && invalidCharacters.find(fillCharacter) == std::string_view::npos;
}
} // namespace

namespace nx::core
{

//------------------------------------------------------------------------------
std::string WriteImageFilter::name() const
{
  return FilterTraits<WriteImageFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string WriteImageFilter::className() const
{
  return FilterTraits<WriteImageFilter>::className;
}

//------------------------------------------------------------------------------
Uuid WriteImageFilter::uuid() const
{
  return FilterTraits<WriteImageFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string WriteImageFilter::humanName() const
{
  return "Write Image";
}

//------------------------------------------------------------------------------
std::vector<std::string> WriteImageFilter::defaultTags() const
{
  return {className(), "io", "output", "write", "export", "image", "jpg", "tiff", "bmp", "png"};
}

//------------------------------------------------------------------------------
Parameters WriteImageFilter::parameters() const
{
  Parameters params;

  using ExtensionListType = std::unordered_set<std::string>;
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<ChoicesParameter>(k_Plane_Key, "Plane", "Selection for plane normal for writing the images (XY, XZ, or YZ)", 0, ChoicesParameter::ChoicesType{"XY", "XZ", "YZ"}));
  params.insert(std::make_unique<ChoicesParameter>(k_FlipMode_Key, "Flip Output Image",
                                                   "Optionally flip each output image about the X or Y axis before writing. This affects only the written image files; the input Image Geometry and "
                                                   "its data are not modified.",
                                                   0, ChoicesParameter::ChoicesType{"None", "Flip About X Axis", "Flip About Y Axis"}));

  params.insertSeparator(Parameters::Separator{"Input Data"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_ImageGeomPath_Key, "Image Geometry", "Select the Image Geometry Group from the DataStructure.", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_ImageArrayPath_Key, "Input Image Data Array", "The image data that will be processed by this filter.", DataPath{}, GetDataArrayOnlyTypes(),
                                                          GetAllNumericTypes()));

  params.insertSeparator(Parameters::Separator{"Optional Data Mask"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseMask_Key, "Use Mask Array", "When Create Color Table is enabled, use the mask to select pixels for the masked color.", false));
  params.insert(std::make_unique<ArraySelectionParameter>(k_MaskArrayPath_Key, "Mask Array", "A single-component Boolean or UInt8 array. Zero selects the masked color. Nonzero values use the preset.",
                                                          DataPath(), GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::boolean, DataType::uint8},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  std::vector<uint8> defaultMask(3, 0);
  params.insert(std::make_unique<VectorUInt8ParameterType>(k_InvalidColorValue_Key, "Masked Color (RGB)", "RGB channels to write where the mask is false or zero.", defaultMask,
                                                           std::vector<std::string>{"Red", "Green", "Blue"}));

  params.insertSeparator(Parameters::Separator{"Color Table (Optional)"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_CreateColorTable_Key, "Create Color Table",
                                                                 "When enabled, the single-component input array is converted to RGB using the selected preset before writing.", false));
  params.insert(std::make_unique<CreateColorMapParameter>(k_SelectedPreset_Key, "Select Preset...", "Select a preset color scheme to apply to the input array",
                                                          color_table_utilities::GetDefaultRGBPresetName()));

  params.insertSeparator(Parameters::Separator{"Scale Bar (Optional)"});
  params.insert(std::make_unique<BoolParameter>(k_AddScaleBar_Key, "Add Physical Scale Bar",
                                                "Appends a band below each written image containing a physical scale bar sized from the Image Geometry's spacing and units. Requires an 8-bit input "
                                                "image (1, 3 or 4 components) or 'Create Color Table' to be enabled. The written image becomes 8-bit RGB.",
                                                false));

  params.insertSeparator(Parameters::Separator{"Output File Options"});
  params.insert(
      std::make_unique<FileSystemPathParameter>(k_FileName_Key, "Output File", "Path to the output file to write.", fs::path(), ExtensionListType{}, FileSystemPathParameter::PathType::OutputFile));
  params.insert(std::make_unique<UInt64ParameterType>(k_IndexOffset_Key, "Index Offset", "This is the starting index when writing multiple images", 0));
  params.insert(std::make_unique<Int32ParameterType>(k_TotalIndexDigits_Key, "Total Number of Index Digits", "This is the total number of digits to use when generating the index", 3));
  params.insert(std::make_unique<StringParameter>(k_LeadingDigitCharacter_Key, "Fill Character", "The character to use for the leading digits if needed", "0"));

  params.linkParameters(k_CreateColorTable_Key, k_SelectedPreset_Key, true);
  // The mask is independent of color-table creation.
  // A linkable group cannot be the child of another linkable group.
  // Thus, the mask control stays at the top level and controls the mask parameters.
  params.linkParameters(k_UseMask_Key, k_MaskArrayPath_Key, true);
  params.linkParameters(k_UseMask_Key, k_InvalidColorValue_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType WriteImageFilter::parametersVersion() const
{
  // Version 2: Added optional inline color-table parameters (create_color_table, selected_preset, use_mask, mask_array_path, invalid_color_value).
  // Version 3: Widened input array to all numeric types (color-table mode colorizes any numeric type).
  // Version 4: Added optional output-image flip (flip_mode_index).
  // Version 5: Added optional physical scale bar (add_scale_bar).
  return 5;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType WriteImageFilter::clone() const
{
  return std::make_unique<WriteImageFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult WriteImageFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                         const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto plane = filterArgs.value<ChoicesParameter::ValueType>(k_Plane_Key);
  auto filePath = filterArgs.value<fs::path>(k_FileName_Key);
  auto indexOffset = filterArgs.value<uint64>(k_IndexOffset_Key);
  auto imageArrayPath = filterArgs.value<DataPath>(k_ImageArrayPath_Key);
  auto imageGeomPath = filterArgs.value<DataPath>(k_ImageGeomPath_Key);
  auto totalDigits = filterArgs.value<int32>(k_TotalIndexDigits_Key);
  auto fillChar = filterArgs.value<StringParameter::ValueType>(k_LeadingDigitCharacter_Key);
  auto createColorTable = filterArgs.value<bool>(k_CreateColorTable_Key);
  auto useMask = filterArgs.value<bool>(k_UseMask_Key);
  auto maskArrayPath = filterArgs.value<DataPath>(k_MaskArrayPath_Key);
  auto addScaleBar = filterArgs.value<bool>(k_AddScaleBar_Key);

  // Validate output file format is supported
  auto imageIOResult = CreateImageIO(filePath);
  if(imageIOResult.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(ConvertResult(std::move(imageIOResult)), {})};
  }
  const std::unique_ptr<IImageIO>& imageIO = imageIOResult.value();

  // Validate fill character is a single character
  if(fillChar.size() != 1)
  {
    return {.output_actions = MakeErrorResult<OutputActions>(-27010, fmt::format("The fill character must contain exactly one character, but it contains {} characters.", fillChar.size()))};
  }
  if(!IsValidFillCharacter(fillChar.front()))
  {
    return {.output_actions = MakeErrorResult<OutputActions>(
                -27018, fmt::format("The fill character '{}' is not valid in an output file name. Select one printable character that is not in the set '{}'.", fillChar, "{}\\/:*?\"<>|"))};
  }

  // Stored fastest to slowest i.e. X Y Z
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(imageGeomPath);
  const auto& imageArray = dataStructure.getDataRefAs<IDataArray>(imageArrayPath);

  DataType arrayDataType = imageArray.getDataType();

  if(!createColorTable)
  {
    // Direct pixel write: the array's own data type must be writable by the chosen format's backend.
    const std::set<DataType> supportedTypes = imageIO->supportedWriteDataTypes();
    if(supportedTypes.find(arrayDataType) == supportedTypes.end())
    {
      std::vector<std::string> typeNames;
      typeNames.reserve(supportedTypes.size());
      for(DataType t : supportedTypes)
      {
        typeNames.push_back(DataTypeToString(t).str());
      }
      return {.output_actions = MakeErrorResult<OutputActions>(
                  -27011,
                  fmt::format("The output file format for '{}' cannot write '{}' pixel data. Supported data types for this format: {}. Enable 'Create Color Table' to write this array as an RGB image "
                              "instead.",
                              filePath.filename().string(), DataTypeToString(arrayDataType), fmt::join(typeNames, ", ")))};
    }

    // Direct pixel write: the array's per-pixel component count must be writable by the chosen format's backend.
    const usize numComponents = imageArray.getNumberOfComponents();
    const std::set<usize> supportedComponentCounts = imageIO->supportedWriteComponentCounts();
    if(supportedComponentCounts.find(numComponents) == supportedComponentCounts.end())
    {
      std::vector<std::string> countStrings;
      countStrings.reserve(supportedComponentCounts.size());
      for(usize count : supportedComponentCounts)
      {
        countStrings.push_back(std::to_string(count));
      }
      std::string message = fmt::format("The output file format for '{}' cannot write image data with {} components per pixel. Supported component counts for this format: {}.",
                                        filePath.filename().string(), numComponents, fmt::join(countStrings, ", "));
      if(numComponents == 1)
      {
        message += " Enable 'Create Color Table' to write this single-component array as an RGB image instead.";
      }
      return {.output_actions = MakeErrorResult<OutputActions>(-27014, message)};
    }
  }

  if(createColorTable)
  {
    // Color mapping requires a single-component scalar input; RGB is produced by the filter.
    if(imageArray.getNumberOfComponents() != 1)
    {
      return {.output_actions = MakeErrorResult<OutputActions>(-27012, fmt::format("When 'Create Color Table' is enabled the input array must have a single component, but '{}' has {} components.",
                                                                                   imageArrayPath.toString(), imageArray.getNumberOfComponents()))};
    }

    // Validate the selected preset now so an unknown/empty/degenerate preset fails during preflight
    // rather than at execute. A valid preset defines at least 2 control colors (4 floats each => >= 8 floats).
    auto presetName = filterArgs.value<CreateColorMapParameter::ValueType>(k_SelectedPreset_Key);
    auto controlPointsResult = color_table_utilities::ExtractControlPoints(presetName);
    if(controlPointsResult.invalid() || controlPointsResult.value().empty() || controlPointsResult.value().size() < 8)
    {
      return {.output_actions = MakeErrorResult<OutputActions>(-27015, fmt::format("The selected color preset '{}' is invalid or does not define at least 2 control colors.", presetName))};
    }

    if(useMask)
    {
      auto tupleValidityCheck = dataStructure.validateNumberOfTuples({imageArrayPath, maskArrayPath});
      if(tupleValidityCheck.invalid())
      {
        return {.output_actions = MakeErrorResult<OutputActions>(-27013, fmt::format("The input array and mask array must have equal tuple counts.\n{}", tupleValidityCheck.errors().front().message))};
      }
    }
  }

  const IDataStore& imageArrayStore = imageArray.getIDataStoreRef();

  if(imageArrayStore.getNumberOfTuples().has_value() && !nx::core::DoDimensionsMatch(imageArrayStore, imageGeom))
  {
    return {.output_actions = MakeErrorResult<OutputActions>(-25600, fmt::format("Image array '{}' dimensions ({}) do not match image geometry '{}' dimensions ({}).", imageArrayPath.toString(),
                                                                                 string_utilities::FormatTupleShape3D(imageArrayStore.getTupleShape().requireDimensions()), imageGeomPath.toString(),
                                                                                 string_utilities::FormatDimensions3D(imageGeom.getDimensions())))};
  }

  // Compute slice count based on plane and geometry dims
  auto imageGeomDims = imageGeom.getDimensions();
  usize maxSlice = 1;
  usize sliceW = 0;
  usize sliceH = 0;
  switch(plane)
  {
  case 0: // XY
    maxSlice = imageGeomDims[2];
    sliceW = imageGeomDims[0];
    sliceH = imageGeomDims[1];
    break;
  case 1: // XZ
    maxSlice = imageGeomDims[1];
    sliceW = imageGeomDims[0];
    sliceH = imageGeomDims[2];
    break;
  case 2: // YZ
    maxSlice = imageGeomDims[0];
    sliceW = imageGeomDims[1];
    sliceH = imageGeomDims[2];
    break;
  default:
    break;
  }

  // Generate example filename for PreflightValues. A single-slice volume writes exactly the
  // user-specified file name; the index suffix is only appended when multiple slices are produced.
  const fs::path absoluteParentPath = fs::absolute(filePath).parent_path();
  std::string exampleFileName = (absoluteParentPath / fmt::format("{}{}", filePath.stem().string(), filePath.extension().string())).string();
  if(maxSlice > 1)
  {
    const std::string indexStr = CreateIndexString(indexOffset, static_cast<usize>(totalDigits), fillChar);
    exampleFileName = (absoluteParentPath / fmt::format("{}_{}{}", filePath.stem().string(), indexStr, filePath.extension().string())).string();
  }

  Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;
  preflightUpdatedValues.push_back({"Example Output File", exampleFileName});

  if(addScaleBar)
  {
    if(!createColorTable)
    {
      const usize numComponents = imageArray.getNumberOfComponents();
      const bool supportedComponents = (numComponents == 1 || numComponents == 3 || numComponents == 4);
      if(arrayDataType != DataType::uint8 || !supportedComponents)
      {
        return {.output_actions =
                    MakeErrorResult<OutputActions>(-27016, fmt::format("The scale bar can only be drawn on 8-bit images. '{}' is {} with {} component(s); supported inputs are uint8 with 1, 3 or 4 "
                                                                       "components. Enable 'Create Color Table' to convert this array to an 8-bit RGB image instead.",
                                                                       imageArrayPath.toString(), DataTypeToString(arrayDataType), numComponents))};
      }
    }

    const FloatVec3Type spacing = imageGeom.getSpacing();
    const float32 horizontalSpacing = (plane == 2) ? spacing[1] : spacing[0];
    if(!std::isfinite(horizontalSpacing) || horizontalSpacing <= 0.0f)
    {
      return {.output_actions = MakeErrorResult<OutputActions>(
                  -27017, fmt::format("The scale bar requires a positive, finite spacing along the written image's horizontal axis, but the Image Geometry's spacing is {}.", horizontalSpacing))};
    }

    const usize bandHeight = scale_bar_renderer::ComputeBandHeight(sliceH);
    preflightUpdatedValues.push_back({"Output Image Size (with scale bar)", fmt::format("{} x {}", sliceW, sliceH + bandHeight)});
  }

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> WriteImageFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                       const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  WriteImageInputValues inputValues;

  inputValues.output_file_path = filterArgs.value<fs::path>(k_FileName_Key);
  inputValues.plane_index = filterArgs.value<ChoicesParameter::ValueType>(k_Plane_Key);
  inputValues.index_offset = filterArgs.value<uint64>(k_IndexOffset_Key);
  inputValues.total_index_digits = filterArgs.value<int32>(k_TotalIndexDigits_Key);
  inputValues.leading_digit_character = filterArgs.value<StringParameter::ValueType>(k_LeadingDigitCharacter_Key);
  inputValues.image_geometry_path = filterArgs.value<DataPath>(k_ImageGeomPath_Key);
  inputValues.image_data_array_path = filterArgs.value<DataPath>(k_ImageArrayPath_Key);
  inputValues.create_color_table = filterArgs.value<bool>(k_CreateColorTable_Key);
  inputValues.preset_name = filterArgs.value<CreateColorMapParameter::ValueType>(k_SelectedPreset_Key);
  inputValues.use_mask = filterArgs.value<bool>(k_UseMask_Key);
  inputValues.mask_array_path = filterArgs.value<DataPath>(k_MaskArrayPath_Key);
  inputValues.invalid_color = filterArgs.value<std::vector<uint8>>(k_InvalidColorValue_Key);
  inputValues.flip_mode = static_cast<ImageFlipTransform>(filterArgs.value<ChoicesParameter::ValueType>(k_FlipMode_Key));
  inputValues.add_scale_bar = filterArgs.value<bool>(k_AddScaleBar_Key);

  return WriteImage(dataStructure, messageHandler, shouldCancel, inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_PlaneKey = "Plane";
constexpr StringLiteralType k_FileNameKey = "FileName";
constexpr StringLiteralType k_IndexOffsetKey = "IndexOffset";
constexpr StringLiteralType k_ImageArrayPathKey = "ImageArrayPath";
} // namespace simpl
} // namespace

Result<Arguments> WriteImageFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = WriteImageFilter().getDefaultArguments();

  std::vector<Result<>> results;

  Result<> planeResult = simpl_conversion::ConvertParameter<simpl_conversion::ChoiceFilterParameterConverter>(args, json, simpl::k_PlaneKey, k_Plane_Key);
  if(planeResult.valid())
  {
    // Some 6.5 pipelines omit this parameter, so include it only when conversion succeeds.
    results.push_back(std::move(planeResult));
  }
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::OutputFileFilterParameterConverter>(args, json, simpl::k_FileNameKey, k_FileName_Key));
  Result<> offsetResult = simpl_conversion::ConvertParameter<simpl_conversion::IntFilterParameterConverter<uint64>>(args, json, simpl::k_IndexOffsetKey, k_IndexOffset_Key);
  if(offsetResult.valid())
  {
    // 6.5 pipelines omit this parameter, so include it only when conversion succeeds.
    results.push_back(std::move(offsetResult));
  }
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_ImageArrayPathKey, k_ImageGeomPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_ImageArrayPathKey, k_ImageArrayPath_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
