#include "GeometrySelectionParameter.hpp"

#include "simplnx/Common/Any.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry0D.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <fmt/core.h>
#include <fmt/ranges.h>
#include <nlohmann/json.hpp>
#include <utility>

namespace nx::core
{
GeometrySelectionParameter::GeometrySelectionParameter(const std::string& name, const std::string& humanName, const std::string& helpText, ValueType defaultValue, AllowedTypeSetType allowedTypes)
: MutableDataParameter(name, humanName, helpText, Category::Required)
, m_DefaultValue(std::move(defaultValue))
, m_AllowedTypes(std::move(allowedTypes))
{
}

Uuid GeometrySelectionParameter::uuid() const
{
  return ParameterTraits<GeometrySelectionParameter>::uuid;
}

IParameter::AcceptedTypesType GeometrySelectionParameter::acceptedTypes() const
{
  return {typeid(ValueType)};
}

//------------------------------------------------------------------------------
IParameter::VersionType GeometrySelectionParameter::getVersion() const
{
  return 1;
}

nlohmann::json GeometrySelectionParameter::toJsonImpl(const std::any& value) const
{
  const auto& path = GetAnyRef<ValueType>(value);
  nlohmann::json json = path.toString();
  return json;
}

Result<std::any> GeometrySelectionParameter::fromJsonImpl(const nlohmann::json& json, VersionType /*version*/) const
{
  static constexpr StringLiteralType k_Prefix = "FilterParameter 'GeometrySelectionParameter' JSON Error: ";
  if(!json.is_string())
  {
    return MakeErrorResult<std::any>(-2, fmt::format("{}JSON value for key '{}' is not a string", k_Prefix, name()));
  }
  auto string = json.get<std::string>();
  std::optional<DataPath> path = DataPath::FromString(string);
  if(!path.has_value())
  {
    return MakeErrorResult<std::any>(filter_parameter::constants::k_JsonValueNotValueType, fmt::format("{}Failed to parse '{}' as DataPath", k_Prefix.view(), string));
  }
  return {{std::move(*path)}};
}

IParameter::UniquePointerType GeometrySelectionParameter::clone() const
{
  return std::make_unique<GeometrySelectionParameter>(name(), humanName(), helpText(), m_DefaultValue, m_AllowedTypes);
}

std::any GeometrySelectionParameter::defaultValue() const
{
  return defaultPath();
}

const GeometrySelectionParameter::AllowedTypeSetType& GeometrySelectionParameter::allowedTypes() const
{
  return m_AllowedTypes;
}

const GeometrySelectionParameter::ValueType& GeometrySelectionParameter::defaultPath() const
{
  return m_DefaultValue;
}

Result<> GeometrySelectionParameter::validate(const DataStructure& dataStructure, const std::any& value) const
{
  const auto& path = GetAnyRef<ValueType>(value);

  return validatePath(dataStructure, path);
}

Result<> GeometrySelectionParameter::validatePath(const DataStructure& dataStructure, const DataPath& value) const
{
  const std::string prefix = fmt::format("Parameter Name: '{}'\n    Parameter Key: '{}'\n    Validation Error: ", humanName(), name());

  if(value.empty())
  {
    return nx::core::MakeErrorResult(nx::core::filter_parameter::constants::k_ValidateEmptyValue, fmt::format("{}Geometry Path cannot be empty", prefix));
  }

  const DataObject* objectPtr = dataStructure.getData(value);
  if(objectPtr == nullptr)
  {
    return nx::core::MakeErrorResult<>(nx::core::filter_parameter::constants::k_ValidateDoesNotExist, fmt::format("{}Object does not exist at path '{}'", prefix, value.toString()));
  }

  const IGeometry* geometryPtr = dynamic_cast<const IGeometry*>(objectPtr);
  if(geometryPtr == nullptr)
  {
    return MakeErrorResult(-3, fmt::format("Object at path '{}' is not a subclass of IGeometry.", value.toString()));
  }

  // Look for the actual geometry type that the user selected in the allowed set
  if(m_AllowedTypes.contains(geometryPtr->getGeomType()))
  {
    if(const auto* meshPtr = dynamic_cast<const INodeGeometry0D*>(geometryPtr); meshPtr != nullptr)
    {
      auto result = meshPtr->validate();
      if(result.invalid())
      {
        for(auto& error : result.errors())
        {
          error.message = fmt::format("{}Geometry at '{}': {}", prefix, value.toString(), error.message);
        }
      }
      return result;
    }
    return {};
  }

  return nx::core::MakeErrorResult(
      nx::core::filter_parameter::constants::k_ValidateAllowedTypeError,
      fmt::format("{}Geometry at path '{}' was of type '{}', but only {} are allowed", prefix, value.toString(), geometryPtr->getTypeName(), IGeometry::StringListFromGeometryType(m_AllowedTypes)));
}

Result<std::any> GeometrySelectionParameter::resolve(DataStructure& dataStructure, const std::any& value) const
{
  const auto& path = GetAnyRef<ValueType>(value);
  IGeometry* objectPtr = dataStructure.getDataAs<IGeometry>(path);
  return {{objectPtr}};
}

namespace simpl_conversion
{
Result<DataArraySelectionToGeometrySelectionFilterParameterConverter::ValueType> DataArraySelectionToGeometrySelectionFilterParameterConverter::Convert(const nlohmann::json& json)
{
  // 6.5 compatibility
  if(json.is_string())
  {
    return {DataPath({json.get<std::string>()})};
  }

  auto dataContainerNameResult = ReadDataContainerName(json, "DataArraySelectionFilterParameter");
  if(dataContainerNameResult.invalid())
  {
    return ConvertInvalidResult<ValueType>(std::move(dataContainerNameResult));
  }

  DataPath dataPath({std::move(dataContainerNameResult.value())});

  return {std::move(dataPath)};
}
} // namespace simpl_conversion
} // namespace nx::core
