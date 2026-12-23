#pragma once

#include "simplnx/DataStructure/Geometry/IGeometry.hpp"
#include "simplnx/Filter/MutableDataParameter.hpp"
#include "simplnx/Filter/ParameterTraits.hpp"
#include "simplnx/simplnx_export.hpp"

#include <set>
#include <string>

namespace nx::core
{
/**
 * @brief This Filter Parameter describes a specific DataPath where the last DataObject in
 * the path is a geometry of the specified type. Node geometries must have structurally valid
 * vertex and primary connectivity lists. Validation reads metadata only.
 */
class SIMPLNX_EXPORT GeometrySelectionParameter : public MutableDataParameter
{
public:
  using ValueType = DataPath;
  using AllowedType = IGeometry::Type;
  using AllowedTypeSetType = std::set<AllowedType>;

  GeometrySelectionParameter() = delete;
  GeometrySelectionParameter(const std::string& name, const std::string& humanName, const std::string& helpText, ValueType defaultValue, AllowedTypeSetType allowedTypes);
  ~GeometrySelectionParameter() override = default;

  GeometrySelectionParameter(const GeometrySelectionParameter&) = delete;
  GeometrySelectionParameter(GeometrySelectionParameter&&) noexcept = delete;

  GeometrySelectionParameter& operator=(const GeometrySelectionParameter&) = delete;
  GeometrySelectionParameter& operator=(GeometrySelectionParameter&&) noexcept = delete;

  /**
   * @brief Returns the parameter's uuid.
   * @return
   */
  Uuid uuid() const override;

  /**
   * @brief Returns a list of accpeted input types.
   * @return
   */
  AcceptedTypesType acceptedTypes() const override;

  /**
   * @brief Creates a copy of the parameter.
   * @return
   */
  UniquePointerType clone() const override;

  /**
   * @brief Returns the user defined default value.
   * @return
   */
  std::any defaultValue() const override;

  /**
   * @brief Returns version integer.
   * The Initial version should always be 1.
   * Should be incremented everytime the json format changes.
   * @return uint64
   */
  VersionType getVersion() const override;

  /**
   * @brief Returns the default path.
   * @return
   */
  const ValueType& defaultPath() const;

  /**
   * @brief Returns the list of allowed DataObject types.
   * @return
   */
  const AllowedTypeSetType& allowedTypes() const;

  /**
   * @brief Validates the given value against the given DataStructure. Returns warnings/errors.
   * @param dataStructure The active DataStructure to use during validation
   * @param value The value to validate
   * @return
   */
  Result<> validate(const DataStructure& dataStructure, const std::any& value) const override;

  /**
   * @brief Validates the given value against the given DataStructure. Returns warnings/errors.
   * @param dataStructure The active DataStructure to use during validation
   * @param value The value to validate
   * @return
   */
  Result<> validatePath(const DataStructure& dataStructure, const DataPath& value) const;

  /**
   * @brief Takes the value and a mutable DataStructure and attempts store the actual derived DataObject in the std::any.
   * Returns any warnings/errors.
   * @param dataStructure
   * @param value
   * @return
   */
  Result<std::any> resolve(DataStructure& dataStructure, const std::any& value) const override;

protected:
  /**
   * @brief Converts the given value to JSON.
   * Throws if value is not an accepted type.
   * @param value
   */
  nlohmann::json toJsonImpl(const std::any& value) const override;

  /**
   * @brief Converts the given JSON to a std::any containing the appropriate input type.
   * Returns any warnings/errors.
   * @return
   */
  Result<std::any> fromJsonImpl(const nlohmann::json& json, VersionType version) const override;

private:
  ValueType m_DefaultValue;
  AllowedTypeSetType m_AllowedTypes;
};

namespace simpl_conversion
{
struct SIMPLNX_EXPORT DataArraySelectionToGeometrySelectionFilterParameterConverter
{
  using ParameterType = GeometrySelectionParameter;
  using ValueType = ParameterType::ValueType;

  static Result<ValueType> Convert(const nlohmann::json& json);
};
} // namespace simpl_conversion
} // namespace nx::core

SIMPLNX_DEF_PARAMETER_TRAITS(nx::core::GeometrySelectionParameter, "3804cd7f-4ee4-400f-80ad-c5af17735de2");
