#include "FileUtilities.hpp"

#include "simplnx/Common/Types.hpp"
#include "simplnx/Utilities/PathUtilities.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <fmt/format.h>

#include <array>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <system_error>
#include <utility>

#ifdef _WIN32
#include <io.h>
#define FSPP_ACCESS_FUNC_NAME _waccess
#else
#include <unistd.h>
#define FSPP_ACCESS_FUNC_NAME access
#endif

namespace fs = std::filesystem;

namespace
{
#ifdef _WIN32
constexpr int k_CheckWritable = 2;
#else
constexpr int k_CheckWritable = W_OK;
#endif

constexpr int k_HasAccess = 0;
}; // namespace

namespace nx::core::file_utilities
{
std::string PathToUtf8(const fs::path& path)
{
  const auto bytes = path.u8string();
  return {bytes.begin(), bytes.end()};
}

fs::path PathFromUtf8(std::string_view text)
{
  return {std::u8string(text.begin(), text.end())};
}

std::string detail::PathForDiagnostic(const fs::path& path)
{
  try
  {
    return PathToUtf8(path);
  } catch(const std::system_error&)
  {
    // Keep the original filesystem error if the path conversion fails.
    return "<path unavailable>";
  }
}

int64 LinesInFile(const std::string& filepath)
{
  const usize bufferSize = 16384;
  usize lines = 0;

  const std::unique_ptr<FILE, decltype(&fclose)> file(fopen(filepath.c_str(), "rb"), &fclose);
  if(file == nullptr)
  {
    return -1;
  }
  FILE* fdPtr = file.get();

  // Count a final line that has no newline terminator.
  if(fseek(fdPtr, -1, SEEK_END) != 0)
  {
    return -1;
  }
  char last = 0;
  usize bytesRead = fread(&last, 1, 1, fdPtr);
  if(bytesRead != 1)
  {
    return -1;
  }
  if(last != '\n')
  {
    lines++;
  }
  if(fseek(fdPtr, 0, SEEK_SET) != 0)
  {
    return -1;
  }

  std::array<char, bufferSize + 1> buf{};
  while(true)
  {
    memset(buf.data(), 0, bufferSize + 1);
    size_t chunkBytesRead = fread(buf.data(), 1, bufferSize, fdPtr);
    if(chunkBytesRead == 0)
    {
      break;
    }

    char* endPtr = buf.data() + chunkBytesRead;
    usize buflines = 0;

    for(char* pPtr = buf.data(); pPtr < endPtr; pPtr++)
    {
      buflines += static_cast<usize>(*pPtr == '\n');
    }
    lines += buflines;
    if(chunkBytesRead < bufferSize)
    {
      // A short read means the end of the file or a read error.
      break;
    }
  }
  return static_cast<int64>(lines);
}

Result<> ValidateCSVFile(const std::string& filePath)
{
  constexpr int32 k_CsvInputIsDirectory = -305;
  constexpr int32 k_CsvOpenFailed = -301;
  constexpr int64_t k_BufferSize = 2048;

  auto absPath = std::filesystem::absolute(filePath);

  if(!std::filesystem::exists({absPath}))
  {
    return MakeErrorResult(-300, fmt::format("CSV file does not exist: {}", absPath.string()));
  }
  if(std::filesystem::is_directory({absPath}))
  {
    return MakeErrorResult(k_CsvInputIsDirectory, fmt::format("CSV input file is a directory: {}", absPath.string()));
  }

  usize fileSize = std::filesystem::file_size(absPath);

  std::ifstream in(absPath.c_str(), std::ios_base::binary);
  if(!in.is_open())
  {
    return MakeErrorResult(k_CsvOpenFailed, fmt::format("Could not open file for reading: {}", absPath.string()));
  }

  auto isUtf8 = IsUtf8(absPath);
  if(isUtf8.first)
  {
    // Exclude the three-byte UTF-8 byte-order mark from the text probe.
    char a = '\0';
    char b = '\0';
    char c = '\0';
    in >> a >> b >> c;
    fileSize -= 3;
  }

  usize actualSize = k_BufferSize;
  if(fileSize <= k_BufferSize)
  {
    actualSize = fileSize;
  }

  std::vector<char> buffer(actualSize, 0);

  try
  {
    in.read(buffer.data(), static_cast<std::streamsize>(actualSize));
  } catch(const std::exception& e)
  {
    return MakeErrorResult(-302, fmt::format("There was an error reading the data from file: {}.  Exception: {}", absPath.string(), e.what()));
  }

  bool hasNewLines = false;
  bool hasCarriageReturns = false;
  bool hasTabs = false;
  // A line longer than the bounded probe can contain no observed delimiter and
  // can produce the possible-binary error below.
  for(size_t i = 0; i < actualSize; i++)
  {
    const char currentChar = buffer[i];

    if(currentChar < 32 && currentChar != 9 && currentChar != 10 && currentChar != 13)
    {
      return MakeErrorResult(-303, fmt::format("Unprintable characters have been detected in file: {}.  Please import a different file.", absPath.string()));
    }
    if(currentChar == 9)
    {
      hasTabs = true;
    }
    else if(currentChar == 10)
    {
      hasNewLines = true;
    }
    else if(currentChar == 13)
    {
      hasCarriageReturns = true;
    }
  }

  if(!hasNewLines && !hasCarriageReturns && !hasTabs)
  {
    return MakeErrorResult(-304, fmt::format("The file \"{}\" might be a binary file, because line-feed, tab, or carriage return characters have not been detected. Using this file may crash the "
                                             "program or cause unexpected results.  Please import a different file.",
                                             absPath.string()));
  }

  return {};
}

bool HasWriteAccess(const std::filesystem::path& path)
{
  return FSPP_ACCESS_FUNC_NAME(path.c_str(), k_CheckWritable) == k_HasAccess;
}

Result<> ValidateDirectoryWritePermission(const std::filesystem::path& path, bool isFile)
{
  if(path.empty())
  {
    return MakeErrorResult(-16, "ValidateDirectoryWritePermission() Error: Input path empty.");
  }

  auto checkedPath = path;
  auto parentPath = checkedPath.parent_path();
  if(isFile && !parentPath.empty())
  {
    checkedPath = parentPath;
  }
  // Resolve relative input before the ancestor walk so the root is explicit.
  if(!checkedPath.is_absolute())
  {
    try
    {
      checkedPath = std::filesystem::absolute(checkedPath);
    } catch(const std::filesystem::filesystem_error& error)
    {
      return MakeErrorResult(-15, fmt::format("ValidateDirectoryWritePermission() Error: Input Path '{}' was relative and trying to create an absolute path threw an exception with message '{}'. "
                                              "Further error code and message from the file system was: Code={} Message={}",
                                              detail::PathForDiagnostic(path), error.what(), error.code().value(), error.code().message()));
    }
  }

  constexpr int32 k_PathStatusError = -4092;
  const auto rootPath = checkedPath.root_path();
  bool checkedPathExists = false;

  // Check the deepest existing ancestor. A POSIX path reaches its root. A Windows
  // path with a nonexistent drive reaches a root that also does not exist.
  while(true)
  {
    std::error_code statusError;
    checkedPathExists = fs::exists(checkedPath, statusError);
    if(statusError)
    {
      return MakeErrorResult(k_PathStatusError, fmt::format("Unable to inspect path '{}' while checking write permission for '{}'. Check directory access. Operating system error {}: {}",
                                                            detail::PathForDiagnostic(checkedPath), detail::PathForDiagnostic(path), statusError.value(), statusError.message()));
    }
    if(checkedPathExists || checkedPath == rootPath)
    {
      break;
    }
    checkedPath = checkedPath.parent_path();
  }

  if(checkedPath.empty())
  {
    return MakeErrorResult(-19, fmt::format("ValidateDirectoryWritePermission() Error: Input path '{}' resolved to an empty path", detail::PathForDiagnostic(path)));
  }

  if(!checkedPathExists)
  {
    return MakeErrorResult(-11, fmt::format("ValidateDirectoryWritePermission() Error: Input Path '{}' resolved to '{}'. The drive does not exist on this system.", detail::PathForDiagnostic(path),
                                            detail::PathForDiagnostic(checkedPath)));
  }

  if(HasWriteAccess(checkedPath))
  {
    return {};
  }
  return MakeErrorResult(-8, fmt::format("ValidateDirectoryWritePermission() Error: User does not have write permissions to path '{}'", detail::PathForDiagnostic(path)));
}

std::pair<bool, int32> IsUtf8(const std::filesystem::path& filePath)
{
  FILE* fPtr = fopen(filePath.string().c_str(), "rb");
  if(nullptr == fPtr)
  {
    return {false, -1};
  }
  std::array<uint8, 3> buf = {0, 0, 0};
  if(fread(buf.data(), 1, 3, fPtr) != 3)
  {
    std::ignore = fclose(fPtr);
    return {false, -1};
  }
  std::ignore = fclose(fPtr);
  if(buf[0] == 0xEF && buf[1] == 0xBB && buf[2] == 0xBF)
  {
    return {true, 0};
  }
  return {false, 0};
}

namespace csv
{
const int32 k_InconsistentCols = -104;
const int32 k_InvalidArrayType = -106;
const int32 k_FileNotOpen = -108;
const int32 k_CannotSkipToLine = -115;
const int32 k_EmptyLine = -119;

namespace
{
/**
 * @brief Flushes each non-null parser and merges column-qualified errors.
 * @param dataParsers Supplies parsers aligned with all CSV columns.
 * @return Merged result from every attempted flush.
 */
Result<> FlushParsersImpl(const ParsersVectorType& dataParsers)
{
  std::vector<Result<>> flushResults;
  flushResults.reserve(dataParsers.size());
  for(const auto& dataParser : dataParsers)
  {
    if(dataParser == nullptr)
    {
      continue;
    }

    Result<> flushResult = dataParser->flush();
    if(flushResult.invalid())
    {
      for(Error& error : flushResult.errors())
      {
        error.message = fmt::format("Array \"{}\": ", dataParser->columnName()) + error.message;
      }
    }
    flushResults.push_back(std::move(flushResult));
  }
  return MergeResults(std::move(flushResults));
}
} // namespace

AbstractDataParser::AbstractDataParser(IArray& array, std::string columnName, usize columnIndex)
: m_Array(array)
, m_ColumnName(std::move(columnName))
, m_ColumnIndex(columnIndex)
{
}

std::string AbstractDataParser::columnName() const
{
  return m_ColumnName;
}

usize AbstractDataParser::columnIndex() const
{
  return m_ColumnIndex;
}

const IArray& AbstractDataParser::array() const
{
  return m_Array;
}

Result<ParsersVectorType> CreateParsers(const std::vector<CSVType>& dataTypes, const std::vector<bool>& skippedArrays, const DataPath& parentPath, const std::vector<std::string>& headers,
                                        DataStructure& dataStructure)
{
  ParsersVectorType dataParsers(dataTypes.size());

  for(usize i = 0; i < dataTypes.size() && i < headers.size() && i < skippedArrays.size(); i++)
  {
    CSVType csvType = dataTypes[i];
    std::string name = headers[i];
    bool skipped = skippedArrays[i];

    if(skipped)
    {
      continue;
    }

    DataPath arrayPath = parentPath;
    arrayPath = arrayPath.createChildPath(name);

    switch(csvType)
    {
    case nx::core::CSVType::int8: {
      auto& data = dataStructure.getDataRefAs<Int8ArrayType>(arrayPath);
      dataParsers[i] = std::make_unique<Int8ParserType>(data, name, i);
      break;
    }
    case nx::core::CSVType::uint8: {
      auto& data = dataStructure.getDataRefAs<UInt8ArrayType>(arrayPath);
      dataParsers[i] = std::make_unique<UInt8ParserType>(data, name, i);
      break;
    }
    case nx::core::CSVType::int16: {
      auto& data = dataStructure.getDataRefAs<Int16ArrayType>(arrayPath);
      dataParsers[i] = std::make_unique<Int16ParserType>(data, name, i);
      break;
    }
    case nx::core::CSVType::uint16: {
      auto& data = dataStructure.getDataRefAs<UInt16ArrayType>(arrayPath);
      dataParsers[i] = std::make_unique<UInt16ParserType>(data, name, i);
      break;
    }
    case nx::core::CSVType::int32: {
      auto& data = dataStructure.getDataRefAs<Int32ArrayType>(arrayPath);
      dataParsers[i] = std::make_unique<Int32ParserType>(data, name, i);
      break;
    }
    case nx::core::CSVType::uint32: {
      auto& data = dataStructure.getDataRefAs<UInt32ArrayType>(arrayPath);
      dataParsers[i] = std::make_unique<UInt32ParserType>(data, name, i);
      break;
    }
    case nx::core::CSVType::int64: {
      auto& data = dataStructure.getDataRefAs<Int64ArrayType>(arrayPath);
      dataParsers[i] = std::make_unique<Int64ParserType>(data, name, i);
      break;
    }
    case nx::core::CSVType::uint64: {
      auto& data = dataStructure.getDataRefAs<UInt64ArrayType>(arrayPath);
      dataParsers[i] = std::make_unique<UInt64ParserType>(data, name, i);
      break;
    }
    case nx::core::CSVType::float32: {
      auto& data = dataStructure.getDataRefAs<Float32ArrayType>(arrayPath);
      dataParsers[i] = std::make_unique<Float32ParserType>(data, name, i);
      break;
    }
    case nx::core::CSVType::float64: {
      auto& data = dataStructure.getDataRefAs<Float64ArrayType>(arrayPath);
      dataParsers[i] = std::make_unique<Float64ParserType>(data, name, i);
      break;
    }
    case nx::core::CSVType::boolean: {
      auto& data = dataStructure.getDataRefAs<BoolArrayType>(arrayPath);
      dataParsers[i] = std::make_unique<BoolParserType>(data, name, i);
      break;
    }
    case nx::core::CSVType::string: {
      auto& data = dataStructure.getDataRefAs<StringArray>(arrayPath);
      dataParsers[i] = std::make_unique<StringParserType>(data, name, i);
      break;
    }
    default:
      return {MakeErrorResult<ParsersVectorType>(k_InvalidArrayType, fmt::format("The data type that was chosen for column number {} is not a valid data array type.", std::to_string(i + 1)))};
    }
  }

  return {std::move(dataParsers)};
}

Result<> FlushParsers(const ParsersVectorType& dataParsers)
{
  return FlushParsersImpl(dataParsers);
}

Result<> ParseLine(std::fstream& inStream, const ParsersVectorType& dataParsers, const std::vector<std::string>& headers, const std::vector<char>& delimiters, bool consecutiveDelimiters,
                   usize lineNumber, usize beginIndex, bool& flushRequired)
{
  std::string line;
  std::getline(inStream, line);
  line = string_utilities::Replace(line, "\r", "");
  std::vector<std::string> tokens = string_utilities::Split(line, delimiters, !consecutiveDelimiters);
  if(tokens.empty())
  {
    // An empty interior row cannot provide one token for each configured column.
    return MakeErrorResult(k_EmptyLine, fmt::format("Line #{} is empty!  You should not have any empty lines in the file.", std::to_string(lineNumber)));
  }

  if(dataParsers.size() != tokens.size())
  {
    return MakeErrorResult(k_InconsistentCols, fmt::format("Expecting {} tokens but found {} tokens in the file at line #{}.\n\nInput line was:\n{}\n\nThis is because the data-"
                                                           "types/headers/skipped-array-mask all have a size of {} but the file data at line #{} has a column count of {}.",
                                                           std::to_string(dataParsers.size()), std::to_string(tokens.size()), std::to_string(lineNumber), line, std::to_string(dataParsers.size()),
                                                           std::to_string(lineNumber), std::to_string(tokens.size())));
  }

  for(int i = 0; i < dataParsers.size(); i++)
  {
    const auto& dataParser = dataParsers[i];
    if(dataParser == nullptr)
    {
      continue;
    }

    usize index = dataParser->columnIndex();

    Result<> result = dataParser->parse(tokens[index], lineNumber - beginIndex, flushRequired);
    if(result.invalid())
    {
      for(Error& error : result.errors())
      {
        error.message = fmt::format("Array \"{}\", Line {}: ", headers[i], lineNumber) + error.message;
      }
      return result;
    }
  }

  return {};
}

std::string TupleDimsToString(const ShapeType& tupleDims)
{
  std::string tupleDimsStr;
  for(usize i = 0; i < tupleDims.size(); ++i)
  {
    tupleDimsStr += std::to_string(tupleDims[i]);
    if(i != tupleDims.size() - 1)
    {
      tupleDimsStr += "x";
    }
  }
  return tupleDimsStr;
}

std::vector<std::string> RemoveIllegalCharacters(std::vector<std::string>& headers)
{
  for(auto& headerName : headers)
  {
    // Filter-level callers include Python and nxrunner, which do not apply GUI name validation.
    // Normalize each header before it becomes a data-array name.
    headerName = string_utilities::Replace(headerName, "&", "_");
    headerName = string_utilities::Replace(headerName, ":", "_");
    headerName = string_utilities::Replace(headerName, "/", "_");
    headerName = string_utilities::Replace(headerName, "\\", "_");
    headerName = string_utilities::Replace(headerName, "\"", "");
  }
  return headers;
}

bool SkipNumberOfLines(std::fstream& inStream, usize numberOfLines)
{
  for(usize i = 1; i < numberOfLines; i++)
  {
    if(inStream.eof())
    {
      return false;
    }

    std::string line;
    std::getline(inStream, line);
  }

  return true;
}

Result<std::vector<std::string>> ReadHeaders(const std::string& inputFilePath, usize headersLineNum, const std::vector<char>& delimiters, bool consecutiveDelimiters)
{
  std::fstream in(inputFilePath.c_str(), std::ios_base::in);
  if(!in.is_open())
  {
    return MakeErrorResult<std::vector<std::string>>(k_FileNotOpen, fmt::format("Could not open file for reading: {}", inputFilePath));
  }

  if(!SkipNumberOfLines(in, headersLineNum))
  {
    return MakeErrorResult<std::vector<std::string>>(k_CannotSkipToLine, fmt::format("Could not skip to the chosen header line ({}).", headersLineNum));
  }

  std::string headersLine;
  std::getline(in, headersLine);
  auto headers = string_utilities::Split(headersLine, delimiters, !consecutiveDelimiters);
  return {headers};
}
} // namespace csv
} // namespace nx::core::file_utilities
