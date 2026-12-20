#include "ReadStringDataArray.hpp"

#include "simplnx/Common/Range.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/GeometryUtilities.hpp"
#include "simplnx/Utilities/Parsing/Text/CsvParser.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <cstdio>
#include <utility>

using namespace nx::core;

namespace
{
constexpr int32_t k_RbrFileNotOpen = -1000;
constexpr int32_t k_RbrReadEof = -1030;
constexpr int32_t k_RbrReadError = 1040;
constexpr int32_t k_RbrFileNotExist = 1050;

constexpr size_t k_BufferSize = 10000;

std::string ConvertDelimiterIndexToString(uint64 index)
{
  switch(index)
  {
  case nx::core::read_string_data_array::k_CommaIndex:
    return {","};
  case nx::core::read_string_data_array::k_SemicolonIndex:
    return {";"};
  case nx::core::read_string_data_array::k_SpaceIndex:
    return {" "};
  case nx::core::read_string_data_array::k_ColonIndex:
    return {":"};
  case nx::core::read_string_data_array::k_TabIndex:
    return {"\t"};
  case nx::core::read_string_data_array::k_NewLineIndex:
    return {"\n"};
  default:
    return {""};
  }
}
} // End anonymous namespace

namespace nx::core
{
ReadStringDataArray::ReadStringDataArray(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                         const ReadStringDataArrayInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

Result<> ReadStringDataArray::operator()()
{
  auto& data = m_DataStructure.getDataRefAs<StringArray>(m_InputValues->output_array_path);
  char delimiter = nx::core::csv_parser::IndexToDelimiter(m_InputValues->delimiter_index);

  if(!std::filesystem::exists(m_InputValues->input_file_value))
  {
    return MakeErrorResult(k_RbrFileNotExist, fmt::format("Input file does not exist: {}", m_InputValues->input_file_value.string()));
  }

  std::ifstream in(m_InputValues->input_file_value.c_str(), std::ios_base::in | std::ios_base::binary);
  if(!in.is_open())
  {
    return MakeErrorResult(k_RbrFileNotOpen, fmt::format("Could not open file for reading: {}", m_InputValues->input_file_value.string()));
  }

  in.imbue(std::locale(std::locale(), new nx::core::csv_parser::DelimiterType(delimiter)));

  std::string headerLine;
  // Skip some header line by just reading those bytes into the pointer knowing that the next
  // thing we are going to do it over write those bytes with the real data that we are after.
  for(int i = 0; i < m_InputValues->skip_line_count; i++)
  {
    std::getline(in, headerLine);
    if(in.fail())
    {
      return MakeErrorResult(k_RbrReadError, fmt::format("Could not read data from file while skipping header lines: {}", m_InputValues->input_file_value.string()));
    }
  }

  auto numTuplesResult = ResolveTupleCount(data.getNumberOfTuples(), data.getName());
  if(numTuplesResult.invalid())
  {
    return ConvertResult(std::move(numTuplesResult));
  }
  const usize numTuples = numTuplesResult.value();
  usize scalarNumComp = data.getNumberOfComponents();

  usize totalSize = numTuples * scalarNumComp;
  usize lineNum = m_InputValues->skip_line_count;
  usize tupleIndex = 0;
  Result<> result;
  for(size_t i = 0; i < totalSize; ++i)
  {
    if(m_ShouldCancel)
    {
      return {};
    }

    std::string line;
    std::getline(in, line);
    line = string_utilities::Replace(line, "\r", "");
    std::vector<std::string> tokens = string_utilities::Split(line, ConvertDelimiterIndexToString(m_InputValues->delimiter_index), false);
    if(tokens.empty())
    {
      // This is an empty line in the middle of the CSV file, which just shouldn't happen
      return MakeErrorResult(-76509, fmt::format("Line #{} is empty!  You should not have any empty lines in the file.", std::to_string(lineNum)));
    }

    // Copy the data into the array
    for(const auto& value : tokens)
    {
      if(tupleIndex == totalSize)
      {
        result.warnings().push_back(Warning{
            .code = -76510,
            .message = fmt::format("Line #{} holds more values than the array's {} values (tuples x components). The extra values were ignored. Check the tuple dimensions.", lineNum + 1, totalSize)});
        break;
      }
      data[tupleIndex++] = value;
    }

    lineNum++;
    // Have we read enough data from the file
    if(tupleIndex == totalSize)
    {
      break;
    }
  }

  return result;
}

} // namespace nx::core
