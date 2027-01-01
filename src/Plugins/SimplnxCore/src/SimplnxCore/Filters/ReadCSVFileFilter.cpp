#include "ReadCSVFileFilter.hpp"

#include "simplnx/Common/TypeTraits.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/BaseGroup.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateAttributeMatrixAction.hpp"
#include "simplnx/Filter/Actions/CreateStringArrayAction.hpp"
#include "simplnx/Parameters/AttributeMatrixSelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/DynamicTableParameter.hpp"
#include "simplnx/Parameters/ReadCSVFileParameter.hpp"
#include "simplnx/Utilities/FileUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include "SimplnxCore/Filters/Algorithms/ReadCSVFile.hpp"

#include <algorithm>
#include <fstream>
#include <optional>

using namespace nx::core;

namespace fs = std::filesystem;

namespace
{
struct ReadCSVFileFilterCache
{
  std::string file_path;
  usize total_lines = 0;
  usize headers_line = 0;
  std::vector<char> delimiters;
  bool consecutive_delimiters = false;
  std::vector<std::string> headers;
  fs::file_time_type last_modified_time;
};

// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables) Unsynchronized per-instance header cache pending replacement in #1876.
std::atomic_int32_t SInstanceId = 0;
std::map<int32, ReadCSVFileFilterCache> SHeaderCache;
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

// -----------------------------------------------------------------------------
Result<OutputActions> ValidateExistingGroup(const DataPath& groupPath, const DataStructure& dataStructure, const std::vector<std::string>& headers)
{
  if(groupPath.empty())
  {
    return {MakeErrorResult<OutputActions>(to_underlying(ReadCSVFile::IssueCodes::EMPTY_EXISTING_DG), "'Existing Data Group or Attribute Matrix' - Data path is empty.")};
  }

  const auto& selectedGroup = dataStructure.getDataRefAs<BaseGroup>(groupPath);
  const auto arrays = selectedGroup.findAllChildrenOfType<IDataArray>();
  for(const std::shared_ptr<IDataArray>& array : arrays)
  {
    std::string arrayName = array->getName();
    for(const std::string& headerName : headers)
    {
      if(arrayName == headerName)
      {
        return {MakeErrorResult<OutputActions>(to_underlying(ReadCSVFile::IssueCodes::DUPLICATE_NAMES),
                                               fmt::format("The header name \"{}\" matches an array name that already exists in the selected container.", headerName))};
      }
    }
  }

  return {};
}

// -----------------------------------------------------------------------------
Result<OutputActions> ValidateNewGroup(const DataPath& groupPath, const DataStructure& dataStructure)
{
  if(groupPath.empty())
  {
    return {MakeErrorResult<OutputActions>(to_underlying(ReadCSVFile::IssueCodes::EMPTY_NEW_DG), "'New Data Group' - Data path is empty.")};
  }

  if(dataStructure.getData(groupPath) != nullptr)
  {
    return {MakeErrorResult<OutputActions>(to_underlying(ReadCSVFile::IssueCodes::NEW_DG_EXISTS),
                                           fmt::format("The group at the path '{}' cannot be created because it already exists.", groupPath.toString()))};
  }

  return {};
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ReadHeaders(const std::string& inputFilePath, usize headersLineNum, const std::vector<char>& delimiters, bool consecutiveDelimiters, ReadCSVFileFilterCache& headerCache)
{
  auto result = file_utilities::csv::ReadHeaders(inputFilePath, headersLineNum, delimiters, consecutiveDelimiters);
  if(result.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(std::move(ConvertResult(std::move(result))), {})};
  }

  // Read the headers line
  headerCache.headers = result.value();
  headerCache.headers_line = headersLineNum;
  return {};
}

Result<> CacheHeaders(int32 instanceId, const ReadCSVData& readCsvData)
{
  std::fstream in(readCsvData.input_file_path.c_str(), std::ios_base::in);
  if(!in.is_open())
  {
    return MakeErrorResult(to_underlying(ReadCSVFile::IssueCodes::FILE_NOT_OPEN), fmt::format("Could not open file for reading: {}", readCsvData.input_file_path));
  }

  usize currentLine = 0;
  while(!in.eof())
  {
    std::string line;
    std::getline(in, line);
    currentLine++;

    if(currentLine == readCsvData.headers_line)
    {
      auto headers = string_utilities::Split(line, readCsvData.delimiters, !readCsvData.consecutive_delimiters);
      SHeaderCache[instanceId].headers = headers;
      SHeaderCache[instanceId].headers_line = readCsvData.headers_line;
      SHeaderCache[instanceId].delimiters = readCsvData.delimiters;
      SHeaderCache[instanceId].consecutive_delimiters = readCsvData.consecutive_delimiters;
      break;
    }
  }

  return {};
}

// -----------------------------------------------------------------------------
/**
 * @brief Tells whether the cached header tokens came from a different header line or split settings.
 * @param cache Supplies the cached header tokens and the settings that produced them.
 * @param readCsvData Supplies the current header line and split settings.
 * @return True when the header line must be read and split again.
 */
bool HeadersNeedReload(const ReadCSVFileFilterCache& cache, const ReadCSVData& readCsvData)
{
  return readCsvData.headers_line != cache.headers_line || readCsvData.delimiters != cache.delimiters || readCsvData.consecutive_delimiters != cache.consecutive_delimiters;
}

// -----------------------------------------------------------------------------
/**
 * @brief Finds the first checked line that splits into an empty field when delimiters are kept separate.
 *
 * The check covers the header line in LINE mode and the first import row. It reads at most the
 * first import row of the file.
 * @param readCsvData Supplies the file, the header mode, the line numbers and the delimiters.
 * @param headers Supplies the header tokens that preflight uses.
 * @return The one-based line number, or no value when the checked lines have no empty field or
 * the file cannot be read here. The import reports read failures.
 */
std::optional<usize> FindLineWithEmptyField(const ReadCSVData& readCsvData, const std::vector<std::string>& headers)
{
  const auto isEmpty = [](const std::string& token) { return token.empty(); };
  if(readCsvData.header_mode == ReadCSVData::HeaderMode::LINE && std::ranges::any_of(headers, isEmpty))
  {
    return readCsvData.headers_line;
  }

  std::fstream in(readCsvData.input_file_path.c_str(), std::ios_base::in);
  if(!in.is_open() || !file_utilities::csv::SkipNumberOfLines(in, readCsvData.start_import_row))
  {
    return std::nullopt;
  }
  std::string line;
  std::getline(in, line);
  line = string_utilities::Replace(line, "\r", "");
  // An empty row has its own import error.
  if(line.empty())
  {
    return std::nullopt;
  }
  const std::vector<std::string> tokens = string_utilities::Split(line, readCsvData.delimiters, true);
  if(std::ranges::any_of(tokens, isEmpty))
  {
    return readCsvData.start_import_row;
  }
  return std::nullopt;
}

// -----------------------------------------------------------------------------
/**
 * @brief Makes a preflight error that keeps the warnings found before it.
 * @param code Specifies the error code.
 * @param message Describes the error.
 * @param warnings Supplies the warnings found before the error.
 * @return The error result with the warnings attached.
 */
IFilter::PreflightResult MakePreflightError(ReadCSVFile::IssueCodes code, std::string message, std::vector<Warning> warnings)
{
  Result<OutputActions> result = MakeErrorResult<OutputActions>(to_underlying(code), std::move(message));
  result.warnings() = std::move(warnings);
  return {.output_actions = std::move(result)};
}

Result<> CacheFullFile(int32 instanceId, const ReadCSVData& readCsvData)
{
  SHeaderCache[instanceId].file_path = readCsvData.input_file_path;
  if(readCsvData.header_mode == ReadCSVData::HeaderMode::LINE && HeadersNeedReload(SHeaderCache[instanceId], readCsvData))
  {
    auto result = CacheHeaders(instanceId, readCsvData);
    if(result.invalid())
    {
      return result;
    }
  }

  SHeaderCache[instanceId].total_lines = nx::core::file_utilities::LinesInFile(readCsvData.input_file_path);
  SHeaderCache[instanceId].last_modified_time = fs::last_write_time(readCsvData.input_file_path);

  return {};
}
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
ReadCSVFileFilter::ReadCSVFileFilter()
: m_InstanceId(SInstanceId.fetch_add(1))
{
  SHeaderCache[m_InstanceId] = {};
}

// -----------------------------------------------------------------------------
ReadCSVFileFilter::~ReadCSVFileFilter() noexcept
{
  SHeaderCache.erase(m_InstanceId);
}

// -----------------------------------------------------------------------------
std::string ReadCSVFileFilter::name() const
{
  return FilterTraits<ReadCSVFileFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ReadCSVFileFilter::className() const
{
  return FilterTraits<ReadCSVFileFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ReadCSVFileFilter::uuid() const
{
  return FilterTraits<ReadCSVFileFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ReadCSVFileFilter::humanName() const
{
  return "Read CSV File";
}

//------------------------------------------------------------------------------
std::vector<std::string> ReadCSVFileFilter::defaultTags() const
{
  return {className(), "IO", "Input", "Read", "Import", "ASCII", "CSV", "Column", "Delimited", "Text"};
}

//------------------------------------------------------------------------------
Parameters ReadCSVFileFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});

  params.insert(std::make_unique<ReadCSVFileParameter>(k_ReadCSVData_Key, "CSV Importer Data", "Holds all relevant csv file data collected from the custom interface", ReadCSVData()));

  params.insertSeparator(Parameters::Separator{"Attribute Matrix Options"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseExistingGroup_Key, "Use Existing Data Group or Attribute Matrix",
                                                                 "Store the imported CSV data arrays in an existing data group or attribute matrix.", false));
  params.insert(std::make_unique<DataGroupSelectionParameter>(k_SelectedAttributeMatrixPath_Key, "Existing Data Group or Attribute Matrix",
                                                              "Store the imported CSV data arrays in an existing data group or attribute matrix.", DataPath{},
                                                              DataGroupSelectionParameter::AllowedTypeSetType{BaseGroup::GroupType::AttributeMatrix, BaseGroup::GroupType::DataGroup}));
  params.insert(std::make_unique<DataGroupCreationParameter>(k_CreatedDataGroup_Key, "New Attribute Matrix", "Store the imported CSV data arrays in a newly created attribute matrix.",
                                                             DataPath{{"Imported Data"}}));

  // Associate the Linkable Parameter(s) to the children parameters that they control
  params.linkParameters(k_UseExistingGroup_Key, k_SelectedAttributeMatrixPath_Key, true);
  params.linkParameters(k_UseExistingGroup_Key, k_CreatedDataGroup_Key, false);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ReadCSVFileFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ReadCSVFileFilter::clone() const
{
  return std::make_unique<ReadCSVFileFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ReadCSVFileFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                          const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto readCSVData = filterArgs.value<ReadCSVData>(k_ReadCSVData_Key);
  auto useExistingGroupOrAM = filterArgs.value<bool>(k_UseExistingGroup_Key);
  auto selectedGroupOrAM = filterArgs.value<DataPath>(k_SelectedAttributeMatrixPath_Key);
  auto createdDataAM = filterArgs.value<DataPath>(k_CreatedDataGroup_Key);

  std::string inputFilePath = readCSVData.input_file_path;
  ReadCSVData::HeaderMode headerMode = readCSVData.header_mode;

  nx::core::Result<OutputActions> resultOutputActions;

  // Validate the input file path
  if(inputFilePath.empty())
  {
    return {.output_actions = MakeErrorResult<OutputActions>(to_underlying(ReadCSVFile::IssueCodes::EMPTY_FILE), "A file has not been chosen to import. Please pick a file to import.")};
  }

  Result<> csvResult = file_utilities::ValidateCSVFile(inputFilePath);
  if(csvResult.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(ConvertResult(std::move(csvResult)), {}), .output_values = {}};
  }

  std::vector<std::string> headers;
  auto lastModifiedTime = fs::last_write_time(readCSVData.input_file_path);
  if(readCSVData.input_file_path != SHeaderCache[m_InstanceId].file_path || lastModifiedTime != SHeaderCache[m_InstanceId].last_modified_time)
  {
    // File path changed or file was modified, so clear the cache and cache the full file again
    SHeaderCache[m_InstanceId] = ReadCSVFileFilterCache{};
    auto result = CacheFullFile(m_InstanceId, readCSVData);
    if(result.invalid())
    {
      return {.output_actions = ConvertResultTo<OutputActions>(ConvertResult(std::move(result)), {})};
    }
  }
  else if(headerMode == ReadCSVData::HeaderMode::LINE && HeadersNeedReload(SHeaderCache[m_InstanceId], readCSVData))
  {
    // We are in header line mode and the header line number or the split settings changed
    auto result = CacheHeaders(m_InstanceId, readCSVData);
    if(result.invalid())
    {
      return {.output_actions = ConvertResultTo<OutputActions>(ConvertResult(std::move(result)), {})};
    }
  }

  headers = (headerMode == ReadCSVData::HeaderMode::LINE) ? SHeaderCache[m_InstanceId].headers : readCSVData.custom_headers;
  usize totalLines = SHeaderCache[m_InstanceId].total_lines;

  // Check that we have a valid start import row
  if(readCSVData.start_import_row == 0)
  {
    std::string errMsg = "'Start import at row' value is out of range.  The 'Start import at row' value cannot be set to line #0.";
    return {.output_actions = MakeErrorResult<OutputActions>(to_underlying(ReadCSVFile::IssueCodes::START_IMPORT_ROW_OUT_OF_RANGE), errMsg), .output_values = {}};
  }

  if(readCSVData.start_import_row > totalLines)
  {
    std::string errMsg = fmt::format("'Start import at row' value ({}) is larger than the total number of lines in the file ({}).", readCSVData.start_import_row, totalLines);
    return {.output_actions = MakeErrorResult<OutputActions>(to_underlying(ReadCSVFile::IssueCodes::START_IMPORT_ROW_OUT_OF_RANGE), errMsg), .output_values = {}};
  }

  // Check that we have a valid header line number
  if(headerMode == ReadCSVData::HeaderMode::LINE && readCSVData.headers_line == 0)
  {
    std::string errMsg = "The header line number is out of range.  The header line number cannot be set to line #0.";
    return {.output_actions = MakeErrorResult<OutputActions>(to_underlying(ReadCSVFile::IssueCodes::HEADER_LINE_OUT_OF_RANGE), errMsg), .output_values = {}};
  }

  if(headerMode == ReadCSVData::HeaderMode::LINE && readCSVData.headers_line > totalLines)
  {
    std::string errMsg = fmt::format("The header line number is out of range.  There are {} lines in the file and the header line number is set to line #{}.", totalLines, readCSVData.headers_line);
    return {.output_actions = MakeErrorResult<OutputActions>(to_underlying(ReadCSVFile::IssueCodes::HEADER_LINE_OUT_OF_RANGE), errMsg), .output_values = {}};
  }

  if(headerMode == ReadCSVData::HeaderMode::LINE && readCSVData.headers_line > readCSVData.start_import_row)
  {
    std::string errMsg = fmt::format(
        "The header line number is out of range.  The start import row is set to line #{} and the header line number is set to line #{}.  The header line number must be in the range 1-{}.",
        readCSVData.start_import_row, readCSVData.headers_line, readCSVData.start_import_row - 1);
    return {.output_actions = MakeErrorResult<OutputActions>(to_underlying(ReadCSVFile::IssueCodes::HEADER_LINE_OUT_OF_RANGE), errMsg), .output_values = {}};
  }

  // Kept empty fields change the column count. Attach this warning to the column-count errors below.
  if(!readCSVData.consecutive_delimiters)
  {
    if(const std::optional<usize> lineNumber = FindLineWithEmptyField(readCSVData, headers); lineNumber.has_value())
    {
      std::string msg = fmt::format("Line #{} of '{}' has empty fields because 'Ignore Consecutive Delimiters' is off. To treat a run of delimiters as one separator (for example, "
                                    "space-aligned columns), turn it on.",
                                    *lineNumber, inputFilePath);
      resultOutputActions.warnings().push_back(Warning{.code = to_underlying(ReadCSVFile::IssueCodes::EMPTY_FIELDS), .message = std::move(msg)});
    }
  }

  // Check that we have valid headers
  if(headers.empty())
  {
    std::string errMsg = "There are 0 imported array headers.  This is either because there are 0 headers being read from the header line or the custom headers are empty.  Please either choose a "
                         "different header line number or input at least 1 custom header.";
    return {.output_actions = MakeErrorResult<OutputActions>(to_underlying(ReadCSVFile::IssueCodes::EMPTY_HEADERS), errMsg), .output_values = {}};
  }

  if(readCSVData.data_types.size() != headers.size())
  {
    std::string errMsg =
        fmt::format("The number of data types ({}) does not match the number of imported array headers ({}).  The number of data types must match the number of imported array headers.",
                    readCSVData.data_types.size(), headers.size());
    return MakePreflightError(ReadCSVFile::IssueCodes::INCORRECT_DATATYPE_COUNT, std::move(errMsg), resultOutputActions.warnings());
  }

  if(readCSVData.skipped_array_mask.size() != headers.size())
  {
    std::string errMsg = fmt::format(
        "The number of booleans in the skipped array mask ({}) does not match the number of imported array headers ({}).  The number of booleans in the skipped array mask must match the number "
        "of imported array headers.",
        readCSVData.skipped_array_mask.size(), headers.size());
    return MakePreflightError(ReadCSVFile::IssueCodes::INCORRECT_MASK_COUNT, std::move(errMsg), resultOutputActions.warnings());
  }

  headers = file_utilities::csv::RemoveIllegalCharacters(headers);

  for(int i = 0; i < headers.size(); i++)
  {
    auto& headerName = headers[i];
    if(headerName.empty())
    {
      std::string errMsg = fmt::format("The header for column #{} is empty.  Please fill in a header for column #{}.", i + 1, i + 1);
      return MakePreflightError(ReadCSVFile::IssueCodes::EMPTY_NAMES, std::move(errMsg), resultOutputActions.warnings());
    }

    if(string_utilities::Contains(headerName, '&') || string_utilities::Contains(headerName, ':') || string_utilities::Contains(headerName, '/') || string_utilities::Contains(headerName, '\\'))
    {
      return {.output_actions = MakeErrorResult<OutputActions>(
                  to_underlying(ReadCSVFile::IssueCodes::ILLEGAL_NAMES),
                  fmt::format(R"(The header name "{}" contains a character that will cause problems. Do Not use '&',':', '/' or '\' in the header names.)", headerName))};
    }

    for(int j = 0; j < headers.size(); j++)
    {
      std::string otherHeaderName = headers[j];

      if(i != j && !headerName.empty() && !otherHeaderName.empty() && headerName == otherHeaderName)
      {
        std::string errMsg = fmt::format("Header '{}' (column #{}) and header '{}' (column #{}) have the same name.  Headers may not have duplicate names.", headerName, i + 1, otherHeaderName, j + 1);
        return {.output_actions = MakeErrorResult<OutputActions>(to_underlying(ReadCSVFile::IssueCodes::DUPLICATE_NAMES), errMsg), .output_values = {}};
      }
    }
  }

  // Check that we have a valid tuple count
  usize totalImportedLines = totalLines - readCSVData.start_import_row + 1;
  if(std::ranges::find(readCSVData.tuple_dims, usize{0}) != readCSVData.tuple_dims.end())
  {
    std::string tupleDimsStr = file_utilities::csv::TupleDimsToString(readCSVData.tuple_dims);
    std::string errMsg = fmt::format("Error: The current tuple dimensions ({}) has 0 total tuples.  At least 1 tuple is required.", tupleDimsStr);
    return MakePreflightError(ReadCSVFile::IssueCodes::INCORRECT_TUPLES, std::move(errMsg), resultOutputActions.warnings());
  }
  const auto* existingMatrixPtr = useExistingGroupOrAM ? dataStructure.getDataAs<AttributeMatrix>(selectedGroupOrAM) : nullptr;
  // Keep the existing storage convention for an empty dimension list.
  auto tupleDims = TupleShapeType::Scalar();
  if(existingMatrixPtr != nullptr)
  {
    tupleDims = existingMatrixPtr->getShape();
  }
  else if(!readCSVData.tuple_dims.empty())
  {
    auto shapeResult = TupleShapeType::Create(readCSVData.tuple_dims, inputFilePath);
    if(shapeResult.invalid())
    {
      return {.output_actions = MergeResults(std::move(resultOutputActions), ConvertInvalidResult<OutputActions>(std::move(shapeResult)))};
    }
    tupleDims = std::move(shapeResult).value();
  }
  const auto tupleTotal = tupleDims.getNumberOfTuples();
  if(!useExistingGroupOrAM && tupleTotal.has_value() && tupleTotal->value > totalImportedLines)
  {
    std::string tupleDimsStr = file_utilities::csv::TupleDimsToString(readCSVData.tuple_dims);
    std::string errMsg = fmt::format("Error: The current tuple dimensions ({}) has {} total tuples, but this is larger than the total number of available lines to import ({}).", tupleDimsStr,
                                     tupleTotal->value, totalImportedLines);
    return MakePreflightError(ReadCSVFile::IssueCodes::INCORRECT_TUPLES, std::move(errMsg), resultOutputActions.warnings());
  }

  // Validate the existing/created group
  DataPath groupPath;
  if(useExistingGroupOrAM)
  {
    Result<OutputActions> result = ValidateExistingGroup(selectedGroupOrAM, dataStructure, headers);
    if(result.invalid())
    {
      return {.output_actions = std::move(result)};
    }
    groupPath = selectedGroupOrAM;
  }
  else
  {
    Result<OutputActions> result = ValidateNewGroup(createdDataAM, dataStructure);
    if(result.invalid())
    {
      return {.output_actions = std::move(result)};
    }
    groupPath = createdDataAM;
    resultOutputActions.value().appendAction(std::make_unique<CreateAttributeMatrixAction>(createdDataAM, tupleDims));
  }

  if(existingMatrixPtr != nullptr)
  {
    std::string msg = fmt::format("The Array Tuple Dimensions ({}) will be ignored and the Existing Attribute Matrix tuple dimensions ({}) will be used. The total number of lines read will be {}.",
                                  fmt::join(readCSVData.tuple_dims, "x"), tupleTotal.has_value() ? fmt::format("{}", fmt::join(tupleDims.requireDimensions(), "x")) : "Execution-dependent",
                                  FormatTupleCount(tupleTotal));
    resultOutputActions.warnings().push_back(Warning{.code = to_underlying(ReadCSVFile::IssueCodes::IGNORED_TUPLE_DIMS), .message = msg});
  }

  // Create the arrays
  for(usize i = 0; i < headers.size(); i++)
  {
    if(readCSVData.skipped_array_mask[i])
    {
      // The user decided to skip importing this array
      continue;
    }

    CSVType csvType = readCSVData.data_types[i];
    const std::string& name = headers[i];

    DataPath arrayPath = groupPath;
    arrayPath = arrayPath.createChildPath(name);
    if(csvType == CSVType::string)
    {
      resultOutputActions.value().appendAction(std::make_unique<CreateStringArrayAction>(tupleDims, arrayPath));
    }
    else
    {
      resultOutputActions.value().appendAction(std::make_unique<CreateArrayAction>(ConvertCSVTypeToDataType(csvType), tupleDims, std::vector<usize>{1}, arrayPath));
    }
  }

  return {.output_actions = std::move(resultOutputActions), .output_values = {}};
}

//------------------------------------------------------------------------------
Result<> ReadCSVFileFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                        const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  auto readCSVData = filterArgs.value<ReadCSVData>(k_ReadCSVData_Key);
  auto useExistingGroup = filterArgs.value<bool>(k_UseExistingGroup_Key);
  auto selectedDataGroupOrAM = filterArgs.value<DataPath>(k_SelectedAttributeMatrixPath_Key);
  auto createdDataGroup = filterArgs.value<DataPath>(k_CreatedDataGroup_Key);

  std::vector<std::string> headers = SHeaderCache[m_InstanceId].headers;

  if(readCSVData.header_mode == ReadCSVData::HeaderMode::CUSTOM)
  {
    headers = readCSVData.custom_headers;
  }

  DataPath groupPath = createdDataGroup;
  auto tupleDims = readCSVData.tuple_dims;
  if(useExistingGroup)
  {
    groupPath = selectedDataGroupOrAM;
    const AttributeMatrix* amPtr = dataStructure.getDataAs<AttributeMatrix>(groupPath);
    if(amPtr != nullptr)
    {
      tupleDims = amPtr->getShape().copyDimensions();
    }
  }

  return ReadCSVFile::ReadFile(dataStructure, readCSVData.input_file_path, readCSVData.start_import_row, headers, readCSVData.data_types, readCSVData.skipped_array_mask, groupPath, tupleDims,
                               readCSVData.delimiters, readCSVData.consecutive_delimiters, shouldCancel, messageHandler);
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_AutomaticAttrMatrixKey = "Wizard_AutomaticAM";
constexpr StringLiteralType k_SelectedPathKey = "Wizard_SelectedPath";
} // namespace simpl
} // namespace

Result<Arguments> ReadCSVFileFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ReadCSVFileFilter().getDefaultArguments();

  std::vector<Result<>> results;

  // Convert the wizard data
  {
    auto result = simpl_conversion::ReadASCIIWizardDataFilterParameterConverter::Convert(json);
    if(result.valid())
    {
      args.insertOrAssign(k_ReadCSVData_Key, std::make_any<typename simpl_conversion::ReadASCIIWizardDataFilterParameterConverter::ValueType>(std::move(result.value())));
    }
    results.push_back(ConvertResult(std::move(result)));
  }

  // Convert the existing attr matrix boolean
  {
    auto result = simpl_conversion::BooleanFilterParameterConverter::Convert(json[simpl::k_AutomaticAttrMatrixKey]);
    if(result.invalid())
    {
      results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixSelectionFilterParameterConverter>(args, json, simpl::k_SelectedPathKey, k_CreatedDataGroup_Key));
    }
    else
    {
      auto isCreatedDataGroup = result.value();
      if(isCreatedDataGroup)
      {
        results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixCreationFilterParameterConverter>(args, json, simpl::k_SelectedPathKey, k_CreatedDataGroup_Key));
      }
      else
      {
        results.push_back(
            simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixSelectionFilterParameterConverter>(args, json, simpl::k_SelectedPathKey, k_SelectedAttributeMatrixPath_Key));
      }
    }
    results.push_back(ConvertResult(std::move(result)));
  }

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
