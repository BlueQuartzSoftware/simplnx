#include "Dream3dImportParameter.hpp"

#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"

#include "simplnx/Common/Any.hpp"
#include "simplnx/Common/StringLiteral.hpp"
#include "simplnx/Common/StringLiteralFormatting.hpp"

#include <fmt/core.h>
#include <nlohmann/json.hpp>
#include <utility>

namespace fs = std::filesystem;

using namespace nx::core;

namespace
{
constexpr StringLiteralType k_FilePathKey = "file_path";
constexpr StringLiteralType k_DataPathsKey = "data_paths";
constexpr StringLiteralType k_PathImportPolicyKey = "path_import_policy";
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
void Dream3dImportParameter::AddImageGeometryImportHint(std::vector<Error>& errors)
{
  for(auto& error : errors)
  {
    if(error.code == ImageGeom::k_InvalidOrigin || error.code == ImageGeom::k_InvalidSpacing)
    {
      error.message += fmt::format(" The file has invalid image geometry metadata. You can import it with the {} filter with '{}' enabled.", k_ReadFilterHumanName, k_UseDefaultGeometryValuesLabel);
    }
  }
}

//-----------------------------------------------------------------------------
Dream3dImportParameter::Dream3dImportParameter(const std::string& name, const std::string& humanName, const std::string& helpText, ValueType defaultValue)
: ValueParameter(name, humanName, helpText)
, m_DefaultValue(std::move(defaultValue))
{
}

//-----------------------------------------------------------------------------
Uuid Dream3dImportParameter::uuid() const
{
  return ParameterTraits<Dream3dImportParameter>::uuid;
}

//-----------------------------------------------------------------------------
IParameter::AcceptedTypesType Dream3dImportParameter::acceptedTypes() const
{
  return {typeid(ValueType)};
}

//------------------------------------------------------------------------------
IParameter::VersionType Dream3dImportParameter::getVersion() const
{
  return 2;
}

//-----------------------------------------------------------------------------
std::any Dream3dImportParameter::construct(const Arguments& args, const ExecutionContext& executionContext) const
{
  auto value = args.value<ValueType>(name());
  std::filesystem::path absolutePath = executionContext.getAbsolutePath(value.file_path);
  value.file_path = absolutePath;
  return value;
}

//-----------------------------------------------------------------------------
nlohmann::json Dream3dImportParameter::toJsonImpl(const std::any& value) const
{
  const auto& importData = GetAnyRef<ValueType>(value);
  nlohmann::json json;
  // File path
  json[k_FilePathKey] = importData.file_path.string();

  // DataPaths
  nlohmann::json dataPathsJson = nlohmann::json::array();
  for(const auto& dataPath : importData.data_paths)
  {
    dataPathsJson.push_back(dataPath.toString());
  }
  json[k_DataPathsKey] = std::move(dataPathsJson);

  json[k_PathImportPolicyKey] = importData.import_policy;

  return json;
}

//-----------------------------------------------------------------------------
Result<std::any> Dream3dImportParameter::fromJsonImpl(const nlohmann::json& json, VersionType version) const
{
  static constexpr StringLiteralType k_Prefix = "FilterParameter 'Dream3dImportParameter' JSON Error: ";
  if(!json.is_object())
  {
    return MakeErrorResult<std::any>(-2, fmt::format("{}JSON value for key '{}' is not an object", k_Prefix, name()));
  }

  if(!json.contains(k_FilePathKey.view()))
  {
    return MakeErrorResult<std::any>(-3, fmt::format("{}JSON does not contain key '{} / {}'", k_Prefix, name(), k_FilePathKey.view()));
  }

  if(!json.contains(k_DataPathsKey.view()))
  {
    return MakeErrorResult<std::any>(-4, fmt::format("{}JSON does not contain key '{} / {}'", k_Prefix, name(), k_DataPathsKey.view()));
  }

  const auto& jsonFilePath = json[k_FilePathKey];
  if(!jsonFilePath.is_string())
  {
    return MakeErrorResult<std::any>(-5, fmt::format("{}JSON value for key '{} / {}' is not an string", k_Prefix, name(), k_FilePathKey));
  }
  auto filePath = fs::path(jsonFilePath.get<std::string>());

  const auto& jsonDataPaths = json[k_DataPathsKey];
  std::vector<DataPath> dataPaths;
  if(!jsonDataPaths.is_null())
  {
    if(!jsonDataPaths.is_array())
    {
      return MakeErrorResult<std::any>(-6, fmt::format("{}JSON value for key '{} / {}' is not an array", k_Prefix, name(), k_DataPathsKey));
    }
    auto dataPathStrings = jsonDataPaths.get<std::vector<std::string>>();
    std::vector<Error> errors;
    for(const auto& dataPathString : dataPathStrings)
    {
      std::optional<DataPath> dataPath = DataPath::FromString(dataPathString);
      if(!dataPath.has_value())
      {
        errors.push_back(Error{.code = filter_parameter::constants::k_JsonValueNotValueType, .message = fmt::format("{}Failed to parse '{}' as DataPath", k_Prefix.view(), dataPathString)});
        continue;
      }
      dataPaths.push_back(std::move(*dataPath));
    }

    if(!errors.empty())
    {
      return {{nonstd::make_unexpected(std::move(errors))}};
    }
  }

  PathImportPolicy pathImportPolicy = PathImportPolicy::All;
  if(version == 2)
  {
    const auto& pathImportPolicyJson = json[k_PathImportPolicyKey];
    if(!pathImportPolicyJson.is_number_integer())
    {
      return MakeErrorResult<std::any>(-5, fmt::format("{}JSON value for key '{} / {}' is not an integer", k_Prefix, name(), k_PathImportPolicyKey));
    }
    pathImportPolicy = PathImportPolicy(pathImportPolicyJson.get<uint8>());
  }
  else if(!dataPaths.empty())
  {
    pathImportPolicy = PathImportPolicy::IncludeList;
  }

  ImportData importData(filePath, pathImportPolicy, dataPaths);
  return {{std::move(importData)}};
}

//-----------------------------------------------------------------------------
IParameter::UniquePointerType Dream3dImportParameter::clone() const
{
  return std::make_unique<Dream3dImportParameter>(name(), humanName(), helpText(), m_DefaultValue);
}

//-----------------------------------------------------------------------------
std::any Dream3dImportParameter::defaultValue() const
{
  return m_DefaultValue;
}

//-----------------------------------------------------------------------------
Result<> Dream3dImportParameter::validate(const std::any& value) const
{
  const auto& importData = GetAnyRef<ValueType>(value);
  return ValidatePath(importData);
}

//-----------------------------------------------------------------------------
Result<> Dream3dImportParameter::ValidatePath(const ValueType& importData)
{
  try
  {
    std::filesystem::path path = importData.file_path;
    if(!fs::exists(path))
    {
      return MakeErrorResult(-2, fmt::format("Path '{}' does not exist", path.string()));
    }

    if(!fs::is_regular_file(path))
    {
      return MakeErrorResult(-3, fmt::format("Path '{}' is not a file", path.string()));
    }

    // Opening the file to confirm it is readable HDF5 is left to the consuming
    // filter's preflight (e.g. ReadDREAM3DFilter via Dream3dPreflightCache),
    // which already performs that open to read the file's metadata. Doing it
    // again here would be a second HDF5 open per parameter validation, and
    // validation runs on every pipeline edit, so on high-latency storage that
    // is a repeated, redundant round-trip for a check the preflight already
    // makes authoritatively.
  } catch(const fs::filesystem_error& exception)
  {
    return MakeErrorResult(-5, fmt::format("Filesystem exception: {}", exception.what()));
  }
  return {};
}

namespace simpl_conversion
{
namespace
{
constexpr StringLiteralType k_InputFileKey = "InputFile";
constexpr StringLiteralType k_InputFileDataContainerArrayProxyKey = "InputFileDataContainerArrayProxy";
constexpr StringLiteralType k_DataContainerProxyKey = "Data Containers";
constexpr StringLiteralType k_AttributeMatrixProxyKey = "Attribute Matricies";
constexpr StringLiteralType k_DataArrayProxyKey = "Data Arrays";
constexpr StringLiteralType k_DataObjectNameKey = "Name";
constexpr StringLiteralType k_CellEnsembleDataName = "CellEnsembleData";
constexpr StringLiteralType k_StatisticsName = "Statistics";
} // namespace

Result<DataContainerReaderFilterParameterConverter::ValueType> DataContainerReaderFilterParameterConverter::Convert(const nlohmann::json& json)
{
  if(!json[k_InputFileKey].is_string())
  {
    return MakeErrorResult<ValueType>(-2, fmt::format("H5EbsdReaderParameterConverter json '{}' is not a string", json[k_InputFileKey].dump()));
  }
  if(!json[k_InputFileDataContainerArrayProxyKey].is_object())
  {
    return MakeErrorResult<ValueType>(-1, fmt::format("H5EbsdReaderParameterConverter json '{}' is not an object", json[k_InputFileDataContainerArrayProxyKey].dump()));
  }

  std::string inputFilePath = json[k_InputFileKey].get<std::string>();
  std::vector<nx::core::DataPath> dataPaths;

  auto dcaProxyJson = json[k_InputFileDataContainerArrayProxyKey];
  if(!dcaProxyJson[k_DataContainerProxyKey].is_array())
  {
    return MakeErrorResult<ValueType>(-3, fmt::format("H5EbsdReaderParameterConverter json '{}' is not an array", dcaProxyJson[k_DataContainerProxyKey].dump()));
  }

  for(const auto& dcIter : dcaProxyJson[k_DataContainerProxyKey])
  {
    std::string dcName = dcIter[k_DataObjectNameKey].get<std::string>();
    DataPath dcPath({dcName});

    for(const auto& amIter : dcIter[k_AttributeMatrixProxyKey])
    {
      std::string amName = amIter[k_DataObjectNameKey].get<std::string>();
      DataPath amPath = dcPath.createChildPath(amName);

      for(const auto& daIter : amIter[k_DataArrayProxyKey])
      {
        std::string daName = daIter[k_DataObjectNameKey].get<std::string>();
        if(amName == k_CellEnsembleDataName && daName == k_StatisticsName)
        {
          // The legacy importer creates a Statistics group under the DataContainer instead of under CellEnsembleData.
          dataPaths.emplace_back(dcPath.createChildPath(daName));
        }
        else
        {
          dataPaths.emplace_back(amPath.createChildPath(daName));
        }
      }

      dataPaths.push_back(std::move(amPath));
    }

    dataPaths.push_back(std::move(dcPath));
  }

  auto filePath = std::filesystem::path(inputFilePath);
  auto pathImportPolicy = dataPaths.empty() ? Dream3dImportParameter::PathImportPolicy::All : Dream3dImportParameter::PathImportPolicy::IncludeList;
  ParameterType::ValueType value(filePath, pathImportPolicy, dataPaths);
  return {std::move(value)};
}
} // namespace simpl_conversion
} // namespace nx::core
