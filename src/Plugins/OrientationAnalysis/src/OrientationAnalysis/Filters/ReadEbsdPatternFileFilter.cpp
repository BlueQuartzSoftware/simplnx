#include "OrientationAnalysis/Filters/ReadEbsdPatternFileFilter.hpp"

#include "OrientationAnalysis/Filters/Algorithms/ReadEbsdPatternFile.hpp"
#include "OrientationAnalysis/utilities/EbsdPatternFileReaderFactory.hpp"
#include "OrientationAnalysis/utilities/EbsdPatternFileUtilities.hpp"

#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>

#include <filesystem>

namespace fs = std::filesystem;

namespace nx::core
{
std::string ReadEbsdPatternFileFilter::name() const
{
  return FilterTraits<ReadEbsdPatternFileFilter>::name.str();
}

std::string ReadEbsdPatternFileFilter::className() const
{
  return FilterTraits<ReadEbsdPatternFileFilter>::className;
}

Uuid ReadEbsdPatternFileFilter::uuid() const
{
  return FilterTraits<ReadEbsdPatternFileFilter>::uuid;
}

std::string ReadEbsdPatternFileFilter::humanName() const
{
  return "Read EBSD Pattern File";
}

std::vector<std::string> ReadEbsdPatternFileFilter::defaultTags() const
{
  return {className(), "IO", "Input", "Read", "Import", "EBSD", "Pattern"};
}

Parameters ReadEbsdPatternFileFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input File"});
  params.insert(std::make_unique<FileSystemPathParameter>(k_InputFile_Key, "Input File", "EDAX EBSD pattern file to read", fs::path(), FileSystemPathParameter::ExtensionsType{".up1", ".up2"},
                                                          FileSystemPathParameter::PathType::InputFile));

  params.insertSeparator(Parameters::Separator{"Version 1 Scan Dimensions"});
  params.insertLinkableParameter(
      std::make_unique<BoolParameter>(k_SetScanDimensions_Key, "Set Version 1 Scan Dimensions",
                                      "Use explicit scan rows and columns for a version 1 file created outside an Attribute Matrix. Version 1 files do not store scan geometry.", false));
  params.insert(std::make_unique<UInt64ParameterType>(k_NumberOfRows_Key, "Number of Rows", "Number of pattern rows for a version 1 file", 1));
  params.insert(std::make_unique<UInt64ParameterType>(k_NumberOfColumns_Key, "Number of Columns", "Number of pattern columns for a version 1 file", 1));

  params.insertSeparator(Parameters::Separator{"Output Data Array"});
  params.insert(std::make_unique<ArrayCreationParameter>(k_OutputArrayPath_Key, "Output Pattern Data Array", "Path to the created EBSD pattern DataArray", DataPath({"Patterns"})));

  params.linkParameters(k_SetScanDimensions_Key, k_NumberOfRows_Key, true);
  params.linkParameters(k_SetScanDimensions_Key, k_NumberOfColumns_Key, true);
  return params;
}

IFilter::VersionType ReadEbsdPatternFileFilter::parametersVersion() const
{
  return 1;
}

IFilter::UniquePointerType ReadEbsdPatternFileFilter::clone() const
{
  return std::make_unique<ReadEbsdPatternFileFilter>();
}

IFilter::PreflightResult ReadEbsdPatternFileFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                  const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& executionContext) const
{
  const fs::path inputFile = executionContext.getAbsolutePath(filterArgs.value<FileSystemPathParameter::ValueType>(k_InputFile_Key));
  const bool setScanDimensions = filterArgs.value<bool>(k_SetScanDimensions_Key);
  const uint64 numberOfRows = filterArgs.value<uint64>(k_NumberOfRows_Key);
  const uint64 numberOfColumns = filterArgs.value<uint64>(k_NumberOfColumns_Key);
  const DataPath outputArrayPath = filterArgs.value<DataPath>(k_OutputArrayPath_Key);

  auto readerResult = CreateEbsdPatternFileReader(inputFile);
  if(readerResult.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(readerResult))};
  }
  auto fileInfoResult = readerResult.value()->readFileInfo();
  if(fileInfoResult.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(fileInfoResult))};
  }
  const EbsdPatternFileInfo& fileInfo = fileInfoResult.value();

  auto patternCountSizeResult = ebsd_pattern_file_utilities::CheckedToSize(fileInfo.number_of_patterns, "the imported pattern count", inputFile);
  if(patternCountSizeResult.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(patternCountSizeResult))};
  }
  auto patternHeightSizeResult = ebsd_pattern_file_utilities::CheckedToSize(fileInfo.pattern_height, "the pattern height", inputFile);
  if(patternHeightSizeResult.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(patternHeightSizeResult))};
  }
  auto patternWidthSizeResult = ebsd_pattern_file_utilities::CheckedToSize(fileInfo.pattern_width, "the pattern width", inputFile);
  if(patternWidthSizeResult.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(patternWidthSizeResult))};
  }

  Result<OutputActions> outputActions;
  outputActions.warnings() = std::move(fileInfoResult.warnings());
  auto tupleShape = TupleShapeType::ExecutionDependent();
  const auto* parentAttributeMatrixPtr = dataStructure.getDataAs<AttributeMatrix>(outputArrayPath.getParent());
  if(parentAttributeMatrixPtr != nullptr)
  {
    tupleShape = parentAttributeMatrixPtr->getShape();
    const auto parentAttributeMatrixCount = parentAttributeMatrixPtr->getNumberOfTuples();
    if(parentAttributeMatrixCount.has_value() && parentAttributeMatrixCount->value != fileInfo.number_of_patterns)
    {
      return {
          .output_actions = MakeErrorResult<OutputActions>(
              -78040, fmt::format("Output Attribute Matrix '{}' has {} tuples, but EBSD pattern file '{}' contains {} importable patterns. Select an Attribute Matrix with exactly {} tuples or create "
                                  "the output array outside an Attribute Matrix.",
                                  outputArrayPath.getParent().toString(), parentAttributeMatrixCount->value, inputFile.string(), fileInfo.number_of_patterns, fileInfo.number_of_patterns))};
    }
    if(setScanDimensions)
    {
      outputActions.warnings().push_back({-78041, fmt::format("Version 1 scan dimensions were supplied, but output array '{}' is inside Attribute Matrix '{}'. The Attribute Matrix tuple shape "
                                                              "will be used.",
                                                              outputArrayPath.toString(), outputArrayPath.getParent().toString())});
    }
  }
  else if(fileInfo.header_version == 1 && setScanDimensions)
  {
    if(numberOfRows == 0 || numberOfColumns == 0)
    {
      return {.output_actions = MakeErrorResult<OutputActions>(
                  -78042, fmt::format("Version 1 scan dimensions for EBSD pattern file '{}' must be positive. Rows: {}. Columns: {}.", inputFile.string(), numberOfRows, numberOfColumns))};
    }
    auto patternCountResult = ebsd_pattern_file_utilities::CheckedMultiply(numberOfRows, numberOfColumns, "the user-supplied version 1 scan pattern count", inputFile);
    if(patternCountResult.invalid())
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(patternCountResult))};
    }
    if(patternCountResult.value() != fileInfo.number_of_patterns)
    {
      return {.output_actions = MakeErrorResult<OutputActions>(
                  -78043, fmt::format("Version 1 scan dimensions for EBSD pattern file '{}' describe {} patterns ({} rows x {} columns), but the file contains {} complete "
                                      "patterns.",
                                      inputFile.string(), patternCountResult.value(), numberOfRows, numberOfColumns, fileInfo.number_of_patterns))};
    }
    tupleShape = TupleShapeType({static_cast<usize>(numberOfRows), static_cast<usize>(numberOfColumns)});
  }
  else if(fileInfo.header_version == 1)
  {
    tupleShape = TupleShapeType({patternCountSizeResult.value()});
  }
  else if(!fileInfo.number_of_rows.has_value() || !fileInfo.number_of_columns.has_value())
  {
    return {.output_actions = MakeErrorResult<OutputActions>(
                -78046, fmt::format("EBSD pattern file '{}' has header version {}, but it does not store the scan grid dimensions.", inputFile.string(), fileInfo.header_version))};
  }
  else
  {
    auto numberOfRowsSizeResult = ebsd_pattern_file_utilities::CheckedToSize(*fileInfo.number_of_rows, "the stored scan row count", inputFile);
    if(numberOfRowsSizeResult.invalid())
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(numberOfRowsSizeResult))};
    }
    auto numberOfColumnsSizeResult = ebsd_pattern_file_utilities::CheckedToSize(*fileInfo.number_of_columns, "the stored scan column count", inputFile);
    if(numberOfColumnsSizeResult.invalid())
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(numberOfColumnsSizeResult))};
    }
    tupleShape = TupleShapeType({numberOfRowsSizeResult.value(), numberOfColumnsSizeResult.value()});
    if(setScanDimensions)
    {
      outputActions.warnings().push_back({-78044, fmt::format("Version 1 scan dimensions were supplied for EBSD pattern file '{}', but header version {} stores its own scan dimensions. The file "
                                                              "dimensions will be used.",
                                                              inputFile.string(), fileInfo.header_version)});
    }
  }

  const ShapeType componentShape = {patternHeightSizeResult.value(), patternWidthSizeResult.value()};
  outputActions.value().appendAction(std::make_unique<CreateArrayAction>(fileInfo.pixel_data_type, tupleShape, componentShape, outputArrayPath));

  std::vector<PreflightValue> updatedValues;
  std::string fileSummary = fmt::format("Format: {}\nHeader Version: {}\nPixel Type: {}\nPattern Size: {} x {} pixels\nImported Patterns: {}", fileInfo.format_name, fileInfo.header_version,
                                        DataTypeToString(fileInfo.pixel_data_type), fileInfo.pattern_width, fileInfo.pattern_height, fileInfo.number_of_patterns);
  if(fileInfo.number_of_rows.has_value() && fileInfo.number_of_columns.has_value())
  {
    fileSummary +=
        fmt::format("\nStored Scan Grid: {} rows x {} columns\nGrid Type: {}", fileInfo.number_of_rows.value(), fileInfo.number_of_columns.value(), fileInfo.is_hexagonal ? "Hexagonal" : "Square");
    fileSummary += fmt::format("\nX Step: {}\nY Step: {}", fileInfo.x_step.has_value() ? fmt::format("{} micrometers", fileInfo.x_step.value()) : std::string("unknown"),
                               fileInfo.y_step.has_value() ? fmt::format("{} micrometers", fileInfo.y_step.value()) : std::string("unknown"));
  }
  if(fileInfo.extra_patterns > 0)
  {
    fileSummary += fmt::format("\nSkipped Extra Patterns: {}", fileInfo.extra_patterns);
  }
  fileSummary += fmt::format("\nOutput Tuple Shape: [{}]\nOutput Component Shape: [{}]",
                             tupleShape.getNumberOfTuples().has_value() ? fmt::format("{}", fmt::join(tupleShape.requireDimensions(), ", ")) : "Execution-dependent", fmt::join(componentShape, ", "));
  updatedValues.push_back({"EBSD Pattern File Information", std::move(fileSummary)});
  return {.output_actions = std::move(outputActions), .output_values = std::move(updatedValues)};
}

Result<> ReadEbsdPatternFileFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                const std::atomic_bool& shouldCancel, const ExecutionContext& executionContext) const
{
  ReadEbsdPatternFileInputValues inputValues;
  inputValues.input_file = executionContext.getAbsolutePath(filterArgs.value<FileSystemPathParameter::ValueType>(k_InputFile_Key));
  inputValues.output_array_path = filterArgs.value<DataPath>(k_OutputArrayPath_Key);
  inputValues.set_scan_dimensions = filterArgs.value<bool>(k_SetScanDimensions_Key);
  inputValues.number_of_rows = filterArgs.value<uint64>(k_NumberOfRows_Key);
  inputValues.number_of_columns = filterArgs.value<uint64>(k_NumberOfColumns_Key);
  return ReadEbsdPatternFile(dataStructure, inputValues, shouldCancel, messageHandler)();
}

Result<Arguments> ReadEbsdPatternFileFilter::FromSIMPLJson(const nlohmann::json& /*json*/)
{
  return {ReadEbsdPatternFileFilter().getDefaultArguments()};
}
} // namespace nx::core
