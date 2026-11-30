#include "DataStoreFormatParameter.hpp"

#include "simplnx/Common/Any.hpp"
#include "simplnx/Core/Application.hpp"

#include <algorithm>
#include <fmt/core.h>
#include <nlohmann/json.hpp>
#include <utility>

namespace
{
constexpr nx::core::int64 k_BadFormatCode = -780;
}

namespace nx::core
{
DataStoreFormatParameter::DataStoreFormatParameter(const std::string& name, const std::string& humanName, const std::string& helpText, ValueType defaultValue)
: ValueParameter(name, humanName, helpText)
, m_DefaultValue(std::move(defaultValue))
{
}

Uuid DataStoreFormatParameter::uuid() const
{
  return ParameterTraits<DataStoreFormatParameter>::uuid;
}

IParameter::AcceptedTypesType DataStoreFormatParameter::acceptedTypes() const
{
  return {typeid(ValueType)};
}

IParameter::VersionType DataStoreFormatParameter::getVersion() const
{
  return 1;
}

nlohmann::json DataStoreFormatParameter::toJsonImpl(const std::any& value) const
{
  return GetAnyRef<ValueType>(value);
}

Result<std::any> DataStoreFormatParameter::fromJsonImpl(const nlohmann::json& json, VersionType /*version*/) const
{
  if(!json.is_string())
  {
    return MakeErrorResult<std::any>(-2, fmt::format("FilterParameter 'DataStoreFormatParameter' JSON Error: JSON value for key '{}' is not a string", name()));
  }
  return {{json.get<ValueType>()}};
}

IParameter::UniquePointerType DataStoreFormatParameter::clone() const
{
  return std::make_unique<DataStoreFormatParameter>(name(), humanName(), helpText(), m_DefaultValue);
}

std::any DataStoreFormatParameter::defaultValue() const
{
  return defaultString();
}

typename DataStoreFormatParameter::ValueType DataStoreFormatParameter::defaultString() const
{
  return m_DefaultValue;
}

typename DataStoreFormatParameter::AvailableValuesType DataStoreFormatParameter::AvailableValues()
{
  const auto displayNames = Application::GetOrCreateInstance()->getDataStoreFormatDisplayNames();
  AvailableValuesType result;
  result.reserve(displayNames.size());
  for(const auto& [formatName, displayName] : displayNames)
  {
    result.push_back(formatName);
  }
  return result;
}

std::vector<std::pair<std::string, std::string>> DataStoreFormatParameter::AvailableFormatsWithDisplayNames()
{
  return Application::GetOrCreateInstance()->getDataStoreFormatDisplayNames();
}

Result<> DataStoreFormatParameter::validate(const std::any& value) const
{
  [[maybe_unused]] const auto& stringValue = GetAnyRef<ValueType>(value);
  // An empty value delegates storage selection to the data-structure resolver.
  if(stringValue.empty())
  {
    return {};
  }
  const auto formats = AvailableValues();
  if(std::ranges::find(formats, stringValue) == formats.end())
  {
    std::string ss = fmt::format("DataStore format not known: '{}'", stringValue);
    return MakeErrorResult(k_BadFormatCode, ss);
  }
  return {};
}
} // namespace nx::core
