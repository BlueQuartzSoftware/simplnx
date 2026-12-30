/* ============================================================================
 * Copyright (c) 2022-2022 BlueQuartz Software, LLC
 *
 * Redistribution and use in source and binary forms, with or without modification,
 * are permitted provided that the following conditions are met:
 *
 * Redistributions of source code must retain the above copyright notice, this
 * list of conditions and the following disclaimer.
 *
 * Redistributions in binary form must reproduce the above copyright notice, this
 * list of conditions and the following disclaimer in the documentation and/or
 * other materials provided with the distribution.
 *
 * Neither the name of BlueQuartz Software, the US Air Force, nor the names of its
 * contributors may be used to endorse or promote products derived from this software
 * without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
 * CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
 * OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE
 * USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 * ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~ */

#include "ReadCSVFileParameter.hpp"

#include <algorithm>
#include <utility>

#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/Utilities/PathUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

namespace nx::core
{
// -----------------------------------------------------------------------------
ReadCSVFileParameter::ReadCSVFileParameter(const std::string& name, const std::string& humanName, const std::string& helpText, ValueType defaultValue)
: ValueParameter(name, humanName, helpText)
, m_DefaultValue(std::move(defaultValue))
{
}

// -----------------------------------------------------------------------------
Uuid ReadCSVFileParameter::uuid() const
{
  return ParameterTraits<ReadCSVFileParameter>::uuid;
}

// -----------------------------------------------------------------------------
IParameter::AcceptedTypesType ReadCSVFileParameter::acceptedTypes() const
{
  return {typeid(ValueType)};
}

//------------------------------------------------------------------------------
IParameter::VersionType ReadCSVFileParameter::getVersion() const
{
  return 1;
}

// -----------------------------------------------------------------------------
nlohmann::json ReadCSVFileParameter::toJsonImpl(const std::any& value) const
{
  const auto& readCsvData = GetAnyRef<ValueType>(value);
  nlohmann::json json = readCsvData.writeJson();
  return json;
}

// -----------------------------------------------------------------------------
Result<std::any> ReadCSVFileParameter::fromJsonImpl(const nlohmann::json& json, VersionType /*version*/) const
{
  return {ConvertResultTo<std::any>(ReadCSVData::ReadJson(json))};
}

// -----------------------------------------------------------------------------
IParameter::UniquePointerType ReadCSVFileParameter::clone() const
{
  return std::make_unique<ReadCSVFileParameter>(name(), humanName(), helpText(), m_DefaultValue);
}

// -----------------------------------------------------------------------------
std::any ReadCSVFileParameter::defaultValue() const
{
  return m_DefaultValue;
}

//-----------------------------------------------------------------------------
std::any ReadCSVFileParameter::construct(const Arguments& args, const ExecutionContext& executionContext) const
{
  auto value = args.value<ValueType>(name());
  std::filesystem::path absolutePath = executionContext.getAbsolutePath(file_utilities::PathFromUtf8(value.input_file_path));
  value.input_file_path = file_utilities::PathToUtf8(absolutePath);
  return value;
}

// -----------------------------------------------------------------------------
Result<> ReadCSVFileParameter::validate(const std::any& value) const
{
  [[maybe_unused]] auto data = std::any_cast<ReadCSVData>(value);
  return {};
}

namespace simpl_conversion
{
namespace
{
constexpr StringLiteralType k_InputFilePathKey = "Wizard_InputFilePath";
constexpr StringLiteralType k_DataHeadersKey = "Wizard_DataHeaders";
constexpr StringLiteralType k_BeginIndexKey = "Wizard_BeginIndex";
constexpr StringLiteralType k_NumberOfLinesKey = "Wizard_NumberOfLines";
constexpr StringLiteralType k_DataTypesKey = "Wizard_DataTypes";
constexpr StringLiteralType k_DelimitersKey = "Wizard_Delimiters";
constexpr StringLiteralType k_HeaderLineKey = "Wizard_HeaderLine";
constexpr StringLiteralType k_HeaderIsCustomKey = "Wizard_HeaderIsCustom";
constexpr StringLiteralType k_HeaderUsesDefaultsKey = "Wizard_HeaderUseDefaults";
constexpr StringLiteralType k_TupleDimsKey = "Wizard_TupleDims";

std::vector<CSVType> ConvertCSVTypeStrings(const std::vector<std::string>& dataTypes)
{
  std::vector<CSVType> output;

  for(const auto& dataType : dataTypes)
  {
    try
    {
      output.push_back(nx::core::StringToCSVType(dataType));
    } catch(const std::exception& e)
    {
      output.push_back(CSVType::int8);
    }
  }

  return output;
}

std::vector<char> ConvertToChars(const std::string& string)
{
  return {string.begin(), string.end()};
}
} // namespace

Result<ReadASCIIWizardDataFilterParameterConverter::ValueType> ReadASCIIWizardDataFilterParameterConverter::Convert(const nlohmann::json& json)
{
  std::vector<std::string> dataTypeStrings = json[k_DataTypesKey].get<std::vector<std::string>>();
  auto result = simpl_conversion::ConvertDataTypeStrings(dataTypeStrings);
  if(result.invalid())
  {
    return ConvertResultTo<ReadASCIIWizardDataFilterParameterConverter::ValueType>(ConvertResult(std::move(result)), {});
  }
  dataTypeStrings = result.value();

  ValueType value;
  value.input_file_path = json[k_InputFilePathKey].get<std::string>();
  value.custom_headers = json[k_DataHeadersKey].get<std::vector<std::string>>();
  auto beginIndex = json[k_BeginIndexKey].get<int32>();
  if(beginIndex < 0)
  {
    value.start_import_row = 0;
  }
  else
  {
    value.start_import_row = json[k_BeginIndexKey].get<int32>();
  }
  value.data_types = ConvertCSVTypeStrings(dataTypeStrings);
  value.delimiters = ConvertToChars(json[k_DelimitersKey].get<std::string>());
  int64 headersLineNum = json[k_HeaderLineKey].get<int64>();
  headersLineNum = headersLineNum < 0 ? 0 : headersLineNum;
  value.headers_line = static_cast<usize>(headersLineNum);
  value.tuple_dims = json[k_TupleDimsKey].get<std::vector<usize>>();

  value.skipped_array_mask.resize(dataTypeStrings.size());
  // NOLINTNEXTLINE(modernize-use-ranges) std::ranges algorithms cannot write through std::vector<bool> iterators before C++23.
  std::transform(dataTypeStrings.begin(), dataTypeStrings.end(), value.skipped_array_mask.begin(), [](auto const& s) { return s == "Skip"; });

  bool headerIsCustom = json[k_HeaderIsCustomKey].get<bool>();
  // bool headerUsesDefaults = json[k_HeaderUsesDefaultsKey].get<bool>();

  if(headerIsCustom)
  {
    value.header_mode = ValueType::HeaderMode::CUSTOM;
  }
  else
  {
    value.header_mode = ValueType::HeaderMode::LINE;
  }

  // DREAM.3D 6.x dropped every empty token whatever Wizard_ConsecutiveDelimiters was, and saved its column counts that way.
  // Collapse delimiters so converted pipelines read the same columns.
  value.consecutive_delimiters = true;

  return {std::move(value)};
}
} // namespace simpl_conversion
} // namespace nx::core
