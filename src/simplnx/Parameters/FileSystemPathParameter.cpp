#include "FileSystemPathParameter.hpp"

#include "simplnx/Common/Any.hpp"
#include "simplnx/Common/StringLiteral.hpp"
#include "simplnx/Common/StringLiteralFormatting.hpp"
#include "simplnx/Utilities/FileUtilities.hpp"
#include "simplnx/Utilities/PathUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <fmt/core.h>

#include <nlohmann/json.hpp>

#include <cctype>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace fs = std::filesystem;

using namespace nx::core;

namespace
{
//-----------------------------------------------------------------------------
Result<> ValidateInputFile(const FileSystemPathParameter::ValueType& path)
{
  try
  {
    if(!fs::exists(path))
    {
      return MakeErrorResult(-2, fmt::format("File System Path '{}' does not exist", file_utilities::PathToUtf8(path)));
    }

    if(!fs::is_regular_file(path))
    {
      return MakeErrorResult(-3, fmt::format("File System Path '{}' is not a file", file_utilities::PathToUtf8(path)));
    }
  } catch(const fs::filesystem_error& exception)
  {
    return MakeErrorResult(-9, fmt::format("Filesystem exception: {}", exception.what()));
  }
  return {};
}

//-----------------------------------------------------------------------------
Result<> ValidateInputDir(const FileSystemPathParameter::ValueType& path)
{

  try
  {
    if(!fs::exists(path))
    {
      return MakeErrorResult(-4, fmt::format("File System Path '{}' does not exist", file_utilities::PathToUtf8(path)));
    }
    if(!fs::is_directory(path))
    {
      return MakeErrorResult(-5, fmt::format("File System Path '{}' is not a file", file_utilities::PathToUtf8(path)));
    }
  } catch(const fs::filesystem_error& exception)
  {
    return MakeErrorResult(-10, fmt::format("Filesystem exception: {}", exception.what()));
  }

  return {};
}

//-----------------------------------------------------------------------------
Result<> ValidateOutputFile(const FileSystemPathParameter::ValueType& path)
{
  try
  {
    if(fs::exists(path) && fs::is_directory(path))
    {
      return MakeErrorResult(-8, fmt::format("File System Path '{}' exists AND is a directory. The Parameter is set to save a file.", file_utilities::PathToUtf8(path)));
    }

    auto result = file_utilities::ValidateDirectoryWritePermission(path, true);
    if(result.invalid())
    {
      return result;
    }
    if(fs::exists(path))
    {
      return MakeWarningVoidResult(-6, fmt::format("File System Path '{}' already exists. It will be OVERWRITTEN during execution.", file_utilities::PathToUtf8(path)));
    }
  } catch(const fs::filesystem_error& exception)
  {
    return MakeErrorResult(-11, fmt::format("Filesystem exception: {}", exception.what()));
  }

  return {};
}

//-----------------------------------------------------------------------------
Result<> ValidateOutputDir(const FileSystemPathParameter::ValueType& path)
{
  try
  {
    auto result = file_utilities::ValidateDirectoryWritePermission(path, false);
    if(result.invalid())
    {
      return result;
    }
    if(!fs::exists(path))
    {
      return MakeWarningVoidResult(-17, fmt::format("File System Directory Path '{}' does not exist. It will be created during execution.", file_utilities::PathToUtf8(path)));
    }
  } catch(const fs::filesystem_error& exception)
  {
    return MakeErrorResult(-12, fmt::format("Filesystem exception: {}", exception.what()));
  }
  return {};
}
} // namespace

namespace nx::core
{
//-----------------------------------------------------------------------------
FileSystemPathParameter::FileSystemPathParameter(const std::string& name, const std::string& humanName, const std::string& helpText, ValueType defaultValue, ExtensionsType extensionsType,
                                                 PathType pathType, bool acceptAllExtensions)
: ValueParameter(name, humanName, helpText)
, m_DefaultValue(std::move(defaultValue))
, m_PathType(pathType)
, m_AvailableExtensions(std::move(extensionsType))
, m_AcceptAllExtensions(acceptAllExtensions)
{
  ExtensionsType validatedExtensions;
  for(const auto& ext : m_AvailableExtensions)
  {
    if(ext.empty())
    {
      throw std::runtime_error("FileSystemPathParameter: One of the given extensions was empty. The filter is required to use non-emtpy extensions");
    }
    if(ext.at(0) != '.')
    {
      validatedExtensions.insert('.' + nx::core::string_utilities::ToLower(ext));
    }
    else
    {
      validatedExtensions.insert(nx::core::string_utilities::ToLower(ext));
    }
  }
  m_AvailableExtensions = validatedExtensions;
}

//-----------------------------------------------------------------------------
Uuid FileSystemPathParameter::uuid() const
{
  return ParameterTraits<FileSystemPathParameter>::uuid;
}

//-----------------------------------------------------------------------------
IParameter::AcceptedTypesType FileSystemPathParameter::acceptedTypes() const
{
  return {typeid(ValueType)};
}

//------------------------------------------------------------------------------
IParameter::VersionType FileSystemPathParameter::getVersion() const
{
  return 1;
}

//-----------------------------------------------------------------------------
bool FileSystemPathParameter::acceptAllExtensions() const
{
  return m_AcceptAllExtensions;
}

//-----------------------------------------------------------------------------
nlohmann::json FileSystemPathParameter::toJsonImpl(const std::any& value) const
{
  const auto& path = GetAnyRef<ValueType>(value);
  nlohmann::json json = file_utilities::PathToUtf8(path);
  return json;
}

//-----------------------------------------------------------------------------
Result<std::any> FileSystemPathParameter::fromJsonImpl(const nlohmann::json& json, VersionType /*version*/) const
{
  static constexpr StringLiteralType k_Prefix = "FilterParameter 'FileSystemPathParameter' JSON Error: ";

  if(!json.is_string())
  {
    return MakeErrorResult<std::any>(-2, fmt::format("{}JSON value for key '{}' is not a string", k_Prefix, name()));
  }
  auto pathString = json.get<std::string>();
  std::filesystem::path path = file_utilities::PathFromUtf8(pathString);
  return {{path}};
}

//-----------------------------------------------------------------------------
IParameter::UniquePointerType FileSystemPathParameter::clone() const
{
  return std::make_unique<FileSystemPathParameter>(name(), humanName(), helpText(), m_DefaultValue, m_AvailableExtensions, m_PathType, m_AcceptAllExtensions);
}

//-----------------------------------------------------------------------------
std::any FileSystemPathParameter::construct(const Arguments& args, const ExecutionContext& executionContext) const
{
  return executionContext.getAbsolutePath(args.valueRef<ValueType>(name()));
}

//-----------------------------------------------------------------------------
std::any FileSystemPathParameter::defaultValue() const
{
  return defaultPath();
}

//-----------------------------------------------------------------------------
typename FileSystemPathParameter::ValueType FileSystemPathParameter::defaultPath() const
{
  return m_DefaultValue;
}

//-----------------------------------------------------------------------------
FileSystemPathParameter::PathType FileSystemPathParameter::getPathType() const
{
  return m_PathType;
}

//-----------------------------------------------------------------------------
FileSystemPathParameter::ExtensionsType FileSystemPathParameter::getAvailableExtensions() const
{
  return m_AvailableExtensions;
}

//-----------------------------------------------------------------------------
std::optional<std::string> FileSystemPathParameter::MatchExtension(std::string_view filename, const ExtensionsType& accepted)
{
  if(accepted.empty() || filename.empty())
  {
    return std::nullopt;
  }

  const std::string lowerName = nx::core::string_utilities::ToLower(std::string(filename));

  std::optional<std::string> best;
  usize bestLen = 0;
  for(const auto& ext : accepted)
  {
    if(ext.empty() || ext.size() > lowerName.size())
    {
      continue;
    }
    const std::string lowerExt = nx::core::string_utilities::ToLower(ext);
    const auto offset = lowerName.size() - lowerExt.size();
    if(lowerName.compare(offset, lowerExt.size(), lowerExt) == 0 && ext.size() > bestLen)
    {
      best = ext;
      bestLen = ext.size();
    }
  }
  return best;
}

//-----------------------------------------------------------------------------
Result<> FileSystemPathParameter::validate(const std::any& value) const
{
  const auto& path = GetAnyRef<ValueType>(value);
  return validatePath(path);
}

//-----------------------------------------------------------------------------
Result<> FileSystemPathParameter::validatePath(const ValueType& path) const
{
  try
  {
    const std::string prefix = fmt::format("Parameter Name: '{}'\n    Parameter Key: '{}'\n    Validation Error: ", humanName(), name());

    if(path.empty())
    {
      return nx::core::MakeErrorResult(-3001, fmt::format("{} File System Path must not be empty", prefix));
    }

    if(!m_AcceptAllExtensions && (m_PathType == nx::core::FileSystemPathParameter::PathType::InputFile || m_PathType == nx::core::FileSystemPathParameter::PathType::OutputFile))
    {
      if(!path.has_extension())
      {
        return MakeErrorResult(-3002, fmt::format("{} File System Path must include a file extension.\n  FilePath: '{}'", prefix, file_utilities::PathToUtf8(path)));
      }
      if(!m_AvailableExtensions.empty() && !MatchExtension(file_utilities::PathToUtf8(path.filename()), m_AvailableExtensions).has_value())
      {
        return MakeErrorResult(-3003, fmt::format("{} File extension '{}' is not a valid file extension", prefix, file_utilities::PathToUtf8(path.extension())));
      }
    }

    switch(m_PathType)
    {
    case nx::core::FileSystemPathParameter::PathType::InputFile:
      return ValidateInputFile(path);
    case nx::core::FileSystemPathParameter::PathType::InputDir:
      return ValidateInputDir(path);
    case nx::core::FileSystemPathParameter::PathType::OutputFile:
      return ValidateOutputFile(path);
    case nx::core::FileSystemPathParameter::PathType::OutputDir:
      return ValidateOutputDir(path);
    }
  } catch(const fs::filesystem_error& exception)
  {
    return MakeErrorResult(-9, fmt::format("Filesystem exception: {}", exception.what()));
  }

  return {};
}

namespace simpl_conversion
{
Result<InputFileFilterParameterConverter::ValueType> InputFileFilterParameterConverter::Convert(const nlohmann::json& json)
{
  auto filePathReult = ReadInputFilePath(json, "InputFileFilterParameter");
  if(filePathReult.invalid())
  {
    return ConvertInvalidResult<ValueType>(std::move(filePathReult));
  }

  return {filePathReult.value()};
}

Result<OutputFileFilterParameterConverter::ValueType> OutputFileFilterParameterConverter::Convert(const nlohmann::json& json)
{
  auto filePathReult = ReadInputFilePath(json, "OutputFileFilterParameter");
  if(filePathReult.invalid())
  {
    return ConvertInvalidResult<ValueType>(std::move(filePathReult));
  }

  return {filePathReult.value()};
}
} // namespace simpl_conversion
} // namespace nx::core
