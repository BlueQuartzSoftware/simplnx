#include "ImportFijiMontageFilter.hpp"

#include "NXImageProcessing/Filters/Algorithms/ReadImage.hpp"
#include "NXImageProcessing/utils/FijiMontageUtilities.hpp"

#include "simplnx/Common/Aliases.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/TypeTraits.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/DataStructure/IO/Generic/IDataIOManager.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateDataGroupAction.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Filter/Actions/DeleteDataAction.hpp"
#include "simplnx/Filter/Output.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/ImageIO/ImageIOFactory.hpp"
#include "simplnx/Utilities/ImageIO/ImageIOUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/ColorToGrayScale.hpp"

#include <fmt/format.h>

#include <filesystem>
#include <memory>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

using namespace nx::core;

namespace
{
/**
 * @class CreateMontageGrayscaleArrayAction
 * @brief Plans the final scalar shape and creates the temporary color array for the reader.
 *
 * componentDims() reports the final shape after grayscale conversion. Execute mode
 * temporarily creates the file component count so the reader can import every channel.
 */
class CreateMontageGrayscaleArrayAction : public CreateArrayAction
{
public:
  CreateMontageGrayscaleArrayAction(const TupleShapeType& tupleDims, usize fileComponentCount, const DataPath& arrayPath)
  : CreateArrayAction(DataType::uint8, tupleDims, {1}, arrayPath)
  , m_FileComponentCount(fileComponentCount)
  {
  }

  ~CreateMontageGrayscaleArrayAction() override = default;
  CreateMontageGrayscaleArrayAction(const CreateMontageGrayscaleArrayAction&) = delete;
  CreateMontageGrayscaleArrayAction(CreateMontageGrayscaleArrayAction&&) = delete;
  CreateMontageGrayscaleArrayAction& operator=(const CreateMontageGrayscaleArrayAction&) = delete;
  CreateMontageGrayscaleArrayAction& operator=(CreateMontageGrayscaleArrayAction&&) = delete;

  Result<> apply(DataStructure& dataStructure, Mode mode) const override
  {
    if(mode == Mode::Preflight)
    {
      return CreateArrayAction::apply(dataStructure, mode);
    }
    const CreateArrayAction readAction(type(), dims(), {m_FileComponentCount}, path(), dataFormat(), fillValue(), chunkShapeHint(), initializationMode());
    return readAction.apply(dataStructure, mode);
  }

  UniquePointerType clone() const override
  {
    return std::make_unique<CreateMontageGrayscaleArrayAction>(dims(), m_FileComponentCount, path());
  }

private:
  usize m_FileComponentCount;
};

bool IsGrayscaleConvertible(DataType type, usize components)
{
  return type == DataType::uint8 && (components == 3 || components == 4);
}

// Resolves a single tile's geometry + array DataPaths given the montage naming options.
struct TilePaths
{
  DataPath geom_path;
  DataPath array_path;
};
TilePaths MakeTilePaths(const fiji::FijiTile& tile, bool parentGroup, const std::string& groupName, const std::string& cellAmName, const std::string& arrayName)
{
  const DataPath geomPath = parentGroup ? DataPath({groupName, tile.image_name}) : DataPath({tile.image_name});
  return {.geom_path = geomPath, .array_path = geomPath.createChildPath(cellAmName).createChildPath(arrayName)};
}
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ImportFijiMontageFilter::name() const
{
  return FilterTraits<ImportFijiMontageFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ImportFijiMontageFilter::className() const
{
  return FilterTraits<ImportFijiMontageFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ImportFijiMontageFilter::uuid() const
{
  return FilterTraits<ImportFijiMontageFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ImportFijiMontageFilter::humanName() const
{
  return "Read Fiji Montage";
}

//------------------------------------------------------------------------------
std::vector<std::string> ImportFijiMontageFilter::defaultTags() const
{
  return {className(), "IO", "Input", "Read", "Import", "Fiji", "Montage", "Image"};
}

//------------------------------------------------------------------------------
Parameters ImportFijiMontageFilter::parameters() const
{
  Parameters params;
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<FileSystemPathParameter>(k_InputFile_Key, "Fiji Configuration File",
                                                          "The Fiji TileConfiguration[.registered].txt file, located alongside the tile images it references.", fs::path(""),
                                                          FileSystemPathParameter::ExtensionsType{}, FileSystemPathParameter::PathType::InputFile));
  params.insert(std::make_unique<ChoicesParameter>(k_LengthUnit_Key, "Length Unit", "The length unit that will be set into every created image geometry.",
                                                   to_underlying(IGeometry::LengthUnit::Micrometer), IGeometry::GetAllLengthUnitStrings()));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_ChangeOrigin_Key, "Change Origin", "Rebase the montage so its minimum corner sits at a user-defined origin.", false));
  params.insert(
      std::make_unique<VectorFloat32ParameterType>(k_Origin_Key, "Origin", "The new origin of the montage's minimum corner.", std::vector<float32>(3), std::vector<std::string>{"X", "Y", "Z"}));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_ConvertToGrayScale_Key, "Convert To GrayScale", "Convert each imported RGB tile to a single-channel grayscale image.", false));
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_ColorWeights_Key, "Color Weighting", "The luminosity weights used for the grayscale conversion.",
                                                             std::vector<float32>{0.2125f, 0.7154f, 0.0721f}, std::vector<std::string>{"R", "G", "B"},
                                                             VectorFloat32ParameterType::BoundsType::NonNegative()));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_ChangeDataType_Key, "Set Image Data Type", "Cast every imported tile array to a chosen data type.", false));
  params.insert(std::make_unique<ChoicesParameter>(k_ImageDataType_Key, "Output Data Type", "Numeric type of the created image arrays.", 0ULL,
                                                   ChoicesParameter::ChoicesType{"uint8", "uint16", "uint32"})); // Sequence Dependent DO NOT REORDER
  params.insertLinkableParameter(
      std::make_unique<BoolParameter>(k_ParentDataGroup_Key, "Parent Imported Images Under a DataGroup", "Create one parent DataGroup that holds all imported tile geometries.", true));

  params.insertSeparator(Parameters::Separator{"Output Data Object(s)"});
  params.insert(std::make_unique<StringParameter>(k_DataGroupName_Key, "Name of Created DataGroup", "Name of the parent DataGroup.", "Zen DataGroup"));
  params.insert(std::make_unique<StringParameter>(k_DataContainerPath_Key, "Image Geometry Prefix", "Prefix prepended to each tile's file-stem to name its Image Geometry.", "Mosaic-"));
  params.insert(std::make_unique<StringParameter>(k_CellAttributeMatrixName_Key, "Cell Attribute Matrix Name", "Name of the created cell Attribute Matrix in each tile geometry.", "Tile Data"));
  params.insert(std::make_unique<StringParameter>(k_ImageDataArrayName_Key, "Image DataArray Name", "Name of the created image data array in each tile geometry.", "Image"));

  params.linkParameters(k_ChangeDataType_Key, k_ImageDataType_Key, true);
  params.linkParameters(k_ChangeOrigin_Key, k_Origin_Key, true);
  params.linkParameters(k_ConvertToGrayScale_Key, k_ColorWeights_Key, true);
  params.linkParameters(k_ParentDataGroup_Key, k_DataGroupName_Key, true);
  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ImportFijiMontageFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ImportFijiMontageFilter::clone() const
{
  return std::make_unique<ImportFijiMontageFilter>();
}

//------------------------------------------------------------------------------
Result<std::vector<fiji::FijiTile>> ImportFijiMontageFilter::loadTiles(const fs::path& inputFile, const std::string& prefix, bool needMetadata) const
{
  // The cache is keyed on the config file's identity + last-write-time. Anything derived from the
  // live parameters (names, origin rebasing, output type) is recomputed by the callers on every
  // run, so the cache holds ONLY the file-I/O-bound results (the parse + the per-tile metadata).
  std::error_code ec;
  const fs::file_time_type currentTimeStamp = fs::last_write_time(inputFile, ec);
  const bool cacheHit = m_Cache.tiles_valid && !ec && m_Cache.input_file == inputFile && m_Cache.time_stamp == currentTimeStamp;

  if(!cacheHit)
  {
    auto parseResult = fiji::ParseTileConfiguration(inputFile);
    if(parseResult.invalid())
    {
      m_Cache = MetadataCache{}; // never serve a half-populated cache after a failed refresh
      return parseResult;        // propagate the parser's own error (-35900/-35901/-35903)
    }
    m_Cache.raw_tiles = std::move(parseResult.value());
    m_Cache.metadata.clear();
    m_Cache.metadata_valid = false;
    m_Cache.input_file = inputFile;
    m_Cache.time_stamp = currentTimeStamp;
    m_Cache.tiles_valid = true;
  }

  if(needMetadata && !m_Cache.metadata_valid)
  {
    std::vector<ImageMetadata> metadata;
    metadata.reserve(m_Cache.raw_tiles.size());
    for(const auto& tile : m_Cache.raw_tiles)
    {
      auto ioResult = CreateImageIO(tile.file_path);
      if(ioResult.invalid())
      {
        return ConvertResultTo<std::vector<fiji::FijiTile>>(ConvertResult(std::move(ioResult)), {}); // propagate the ImageIO factory's error (unknown/unsupported format)
      }
      auto metadataResult = ioResult.value()->readMetadata(tile.file_path);
      if(metadataResult.invalid())
      {
        return ConvertResultTo<std::vector<fiji::FijiTile>>(ConvertResult(std::move(metadataResult)), {}); // propagate the reader's metadata error
      }
      metadata.push_back(std::move(metadataResult.value()));
    }
    m_Cache.metadata = std::move(metadata);
    m_Cache.metadata_valid = true;
  }

  std::vector<fiji::FijiTile> tiles = m_Cache.raw_tiles; // copy: names (and, in preflight, origins) are per-run
  fiji::AssignTileNames(tiles, prefix);
  return {std::move(tiles)};
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ImportFijiMontageFilter::preflightImpl(const DataStructure& /*dataStructure*/, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto inputFile = filterArgs.value<FileSystemPathParameter::ValueType>(k_InputFile_Key);
  auto parentDataGroup = filterArgs.value<bool>(k_ParentDataGroup_Key);
  auto dataGroupName = filterArgs.value<StringParameter::ValueType>(k_DataGroupName_Key);
  auto changeOrigin = filterArgs.value<bool>(k_ChangeOrigin_Key);
  auto originValues = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_Origin_Key);
  auto convertToGrayScale = filterArgs.value<bool>(k_ConvertToGrayScale_Key);
  auto colorWeights = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_ColorWeights_Key);
  auto imagePrefix = filterArgs.value<StringParameter::ValueType>(k_DataContainerPath_Key);
  auto cellAmName = filterArgs.value<StringParameter::ValueType>(k_CellAttributeMatrixName_Key);
  auto imageArrayName = filterArgs.value<StringParameter::ValueType>(k_ImageDataArrayName_Key);
  auto changeDataType = filterArgs.value<bool>(k_ChangeDataType_Key);
  auto dataTypeChoice = filterArgs.value<ChoicesParameter::ValueType>(k_ImageDataType_Key);
  const auto lengthUnit = IGeometry::GetLengthUnitFromChoiceIndex(filterArgs.value<ChoicesParameter::ValueType>(k_LengthUnit_Key));

  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  if(!fs::exists(inputFile))
  {
    return MakePreflightErrorResult(-35920, fmt::format("The Fiji TileConfiguration file does not exist: '{}'", inputFile.string()));
  }

  // Guard the hand-editable data-type index before ChoiceToImageDataType (which throws on an
  // out-of-range choice) can turn a bad pipeline JSON into an unhandled exception.
  if(changeDataType && dataTypeChoice > 2)
  {
    return MakePreflightErrorResult(-35924, fmt::format("'Set Image Data Type' is enabled but the Output Data Type index {} is out of range (valid: 0=uint8, 1=uint16, 2=uint32).", dataTypeChoice));
  }

  // loadTiles memoizes the config parse + per-tile metadata read (see MetadataCache); needMetadata=true
  // because preflight needs each tile's dims/type/components to declare the geometry and array.
  auto tilesResult = loadTiles(inputFile, imagePrefix, /*needMetadata=*/true);
  if(tilesResult.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(ConvertResult(std::move(tilesResult)), {})};
  }
  std::vector<fiji::FijiTile> tiles = std::move(tilesResult.value());

  // Rebase origins here (a preflight-only concern: origins are baked into the geometry below, and
  // execute never reads them). Guard the Origin vector against a short hand-edited JSON value.
  if(changeOrigin)
  {
    if(originValues.size() < 3)
    {
      return MakePreflightErrorResult(-35925, fmt::format("'Change Origin' is enabled but the Origin vector has {} value(s); exactly 3 (X, Y, Z) are required.", originValues.size()));
    }
    fiji::RebaseOrigins(tiles, FloatVec3Type{originValues[0], originValues[1], originValues[2]});
  }

  // Invariant guaranteed by loadTiles(needMetadata=true); a defensive check keeps the index-based
  // pairing below memory-safe even if that ever regresses.
  if(m_Cache.metadata.size() != tiles.size())
  {
    return MakePreflightErrorResult(-35926, fmt::format("Internal error: cached metadata count ({}) does not match tile count ({}).", m_Cache.metadata.size(), tiles.size()));
  }

  if(parentDataGroup)
  {
    resultOutputActions.value().appendAction(std::make_unique<CreateDataGroupAction>(DataPath({dataGroupName})));
  }

  const DataType destType = changeDataType ? ChoiceToImageDataType(dataTypeChoice) : DataType::uint8;
  bool grayscaleWeightsChecked = false;

  for(usize i = 0; i < tiles.size(); i++)
  {
    const fiji::FijiTile& tile = tiles[i];
    const ImageMetadata& md = m_Cache.metadata[i];
    if(convertToGrayScale && md.num_components != 1 && md.num_components != 3 && md.num_components != 4)
    {
      return MakePreflightErrorResult(
          -35927,
          fmt::format("Tile '{}' has {} components. Grayscale conversion supports images with 1, 3, or 4 components. Turn off 'Convert To GrayScale' or convert the tile to grayscale, RGB, or RGBA.",
                      tile.file_path.string(), md.num_components));
    }

    const TilePaths paths = MakeTilePaths(tile, parentDataGroup, dataGroupName, cellAmName, imageArrayName);

    const std::vector<usize> geomDims = {md.width, md.height, 1}; // X, Y, Z
    auto arrayTupleDimsResult = TupleShapeType::Create({1, md.height, md.width}, tile.file_path.string());
    if(arrayTupleDimsResult.invalid())
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(arrayTupleDimsResult))};
    }
    const auto& arrayTupleDims = arrayTupleDimsResult.value(); // Z, Y, X
    const std::vector<usize> componentDims = {md.num_components};
    const std::vector<float32> originVec = {tile.origin[0], tile.origin[1], tile.origin[2]};
    const std::vector<float32> spacingVec = {1.0f, 1.0f, 1.0f};

    resultOutputActions.value().appendAction(std::make_unique<CreateImageGeometryAction>(paths.geom_path, geomDims, originVec, spacingVec, cellAmName, lengthUnit));

    const DataType arrayType = changeDataType ? destType : md.data_type;
    if(convertToGrayScale && IsGrayscaleConvertible(arrayType, md.num_components))
    {
      if(!grayscaleWeightsChecked)
      {
        auto weightsResult = PreflightLuminosityWeights(colorWeights);
        if(weightsResult.invalid())
        {
          return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(weightsResult))};
        }
        auto& values = weightsResult.value();
        preflightUpdatedValues.insert(preflightUpdatedValues.end(), values.begin(), values.end());
        grayscaleWeightsChecked = true;
      }
      resultOutputActions.value().appendAction(std::make_unique<CreateMontageGrayscaleArrayAction>(arrayTupleDims, md.num_components, paths.array_path));
    }
    else
    {
      resultOutputActions.value().appendAction(std::make_unique<CreateArrayAction>(arrayType, arrayTupleDims, componentDims, paths.array_path));
    }
  }

  if(convertToGrayScale)
  {
    preflightUpdatedValues.push_back({.name = "GrayScale",
                                      .value = fmt::format("Grayscale conversion runs during execution for uint8 RGB and RGBA '{}' arrays. Scalar tiles skip grayscale conversion. Other RGB and RGBA "
                                                           "tiles are imported without grayscale conversion and produce a warning.",
                                                           imageArrayName)});
  }

  preflightUpdatedValues.push_back({"Import Information", fmt::format("Imported Image Count: {}", tiles.size())});
  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ImportFijiMontageFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                              const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  auto inputFile = filterArgs.value<FileSystemPathParameter::ValueType>(k_InputFile_Key);
  auto parentDataGroup = filterArgs.value<bool>(k_ParentDataGroup_Key);
  auto dataGroupName = filterArgs.value<StringParameter::ValueType>(k_DataGroupName_Key);
  auto convertToGrayScale = filterArgs.value<bool>(k_ConvertToGrayScale_Key);
  auto colorWeights = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_ColorWeights_Key);
  auto imagePrefix = filterArgs.value<StringParameter::ValueType>(k_DataContainerPath_Key);
  auto cellAmName = filterArgs.value<StringParameter::ValueType>(k_CellAttributeMatrixName_Key);
  auto imageArrayName = filterArgs.value<StringParameter::ValueType>(k_ImageDataArrayName_Key);
  auto changeDataType = filterArgs.value<bool>(k_ChangeDataType_Key);
  auto dataTypeChoice = filterArgs.value<ChoicesParameter::ValueType>(k_ImageDataType_Key);

  // Same guard as preflight: reject a hand-edited out-of-range index before ChoiceToImageDataType throws.
  if(changeDataType && dataTypeChoice > 2)
  {
    return MakeErrorResult(-35942, fmt::format("'Set Image Data Type' is enabled but the Output Data Type index {} is out of range (valid: 0=uint8, 1=uint16, 2=uint32).", dataTypeChoice));
  }

  // Re-derive the same tile list preflight produced (framework re-runs preflight before execute, so the
  // geometries + arrays already exist; here we only fill pixels + optionally grayscale). needMetadata=false:
  // execute needs only the tile names + file paths — origins were baked into the geometry at preflight — so
  // it neither rebases origins nor re-reads metadata (a warm cache from preflight makes this a no-op).
  auto tilesResult = loadTiles(inputFile, imagePrefix, /*needMetadata=*/false);
  if(tilesResult.invalid())
  {
    return ConvertResult(std::move(tilesResult));
  }
  const std::vector<fiji::FijiTile> tiles = std::move(tilesResult.value());

  Result<> result;
  usize successfulTileCount = 0;
  for(const auto& tile : tiles)
  {
    if(shouldCancel)
    {
      return {};
    }
    messageHandler.sendInfoMessage(fmt::format("Importing {}", tile.file_path.filename().string()));

    const TilePaths paths = MakeTilePaths(tile, parentDataGroup, dataGroupName, cellAmName, imageArrayName);

    ReadImageInputValues iv;
    iv.input_file_path = tile.file_path;
    iv.image_geometry_path = paths.geom_path;
    iv.image_data_array_path = paths.array_path;
    iv.cell_data_name = cellAmName;
    iv.change_origin = false; // origin already set by CreateImageGeometryAction; do not let ReadImage move it
    iv.change_spacing = false;
    iv.change_data_type = changeDataType;
    iv.image_data_type = changeDataType ? ChoiceToImageDataType(dataTypeChoice) : DataType::uint8;
    iv.cropping_options.type = CropGeometryParameter::CropValues::TypeEnum::NoCropping;

    auto readResult = ReadImage(dataStructure, messageHandler, shouldCancel, iv)();
    if(readResult.invalid())
    {
      for(const auto& error : readResult.errors())
      {
        messageHandler.sendWarningMessage(fmt::format("|-- Error reading tile ({}): code {} - {}", tile.file_path.filename().string(), error.code, error.message));
      }
      result.warnings().emplace_back(Warning{.code = -35940, .message = fmt::format("Tile '{}' could not be read and was skipped.", tile.file_path.filename().string())});
      const auto& failedArray = dataStructure.getDataRefAs<IDataArray>(paths.array_path);
      if(convertToGrayScale && IsGrayscaleConvertible(failedArray.getDataType(), failedArray.getNumberOfComponents()))
      {
        const TupleShapeType tupleShape = failedArray.getIDataStoreRef().getTupleShape();
        const DeleteDataAction deleteAction(paths.array_path);
        auto deleteResult = deleteAction.apply(dataStructure, IDataAction::Mode::Execute);
        if(deleteResult.invalid())
        {
          return MergeResults(std::move(result), std::move(deleteResult));
        }
        result = MergeResults(std::move(result), std::move(deleteResult));
        const CreateArrayAction scalarAction(DataType::uint8, tupleShape, {1}, paths.array_path, "", "", {}, DataStoreInitializationMode::DeferredZeroFill);
        auto createResult = scalarAction.apply(dataStructure, IDataAction::Mode::Execute);
        if(createResult.invalid())
        {
          return MergeResults(std::move(result), std::move(createResult));
        }
        result = MergeResults(std::move(result), std::move(createResult));
      }
      continue; // mirror legacy: try to continue with the remaining tiles
    }
    ++successfulTileCount; // the tile's pixel data was read; grayscale (below) is a further transform, not a read

    if(convertToGrayScale)
    {
      const auto& imageArray = dataStructure.getDataRefAs<IDataArray>(paths.array_path);
      if(imageArray.getNumberOfComponents() == 1)
      {
        continue;
      }
      if(!IsGrayscaleConvertible(imageArray.getDataType(), imageArray.getNumberOfComponents()))
      {
        result.warnings().emplace_back(Warning{.code = -35932, .message = fmt::format("Tile array '{}' is not uint8; grayscale conversion skipped.", paths.array_path.getTargetName())});
        continue;
      }

      ConvertColorToGrayScaleInputValues grayscaleInputValues;
      grayscaleInputValues.conversion_algorithm = 0;
      grayscaleInputValues.color_weights = colorWeights;
      grayscaleInputValues.color_channel = 0;
      grayscaleInputValues.input_data_array_paths = {paths.array_path};
      grayscaleInputValues.output_array_prefix = "gray";

      auto grayscalePreflight = PreflightColorToGrayScale(dataStructure, grayscaleInputValues);
      if(grayscalePreflight.output_actions.invalid())
      {
        return ConvertResult(std::move(grayscalePreflight.output_actions));
      }
      Result<> actionResult = grayscalePreflight.output_actions.value().applyAll(dataStructure, IDataAction::Mode::Execute);
      if(actionResult.invalid())
      {
        return actionResult;
      }

      Result<> grayResult = ConvertColorToGrayScaleArrays(dataStructure, grayscaleInputValues, messageHandler, shouldCancel);
      if(grayResult.invalid())
      {
        return grayResult;
      }

      // Delete the color array, then rename gray<name> -> <name> so the tile keeps its declared array name.
      const DataObject::IdType colorId = dataStructure.getDataRefAs<IDataArray>(paths.array_path).getId();
      dataStructure.removeData(colorId);
      auto& gray = dataStructure.getDataRefAs<IDataArray>(paths.array_path.replaceName("gray" + imageArrayName));
      if(!gray.canRename(imageArrayName))
      {
        return MakeErrorResult(-35933, fmt::format("Unable to rename the grayscale array back to '{}'.", imageArrayName));
      }
      gray.rename(imageArrayName);
    }
  }

  // A total wipe-out (every tile failed to read) must fail loudly rather than reporting success with
  // zero-initialized arrays. Partial success (some tiles read) still returns valid, keeping the
  // per-tile -35940 warnings, to match the legacy filter's best-effort behavior.
  if(!tiles.empty() && successfulTileCount == 0)
  {
    return MakeErrorResult(-35941,
                           fmt::format("None of the {} montage tile(s) referenced by '{}' could be read; no image data was imported. See the per-tile warnings for the underlying reader errors.",
                                       tiles.size(), inputFile.string()));
  }

  return result;
}
} // namespace nx::core
