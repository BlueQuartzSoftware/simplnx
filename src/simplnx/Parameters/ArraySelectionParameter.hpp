#pragma once

#include "simplnx/DataStructure/IArray.hpp"
#include "simplnx/Filter/MutableDataParameter.hpp"
#include "simplnx/Filter/ParameterTraits.hpp"
#include "simplnx/Parameters/ArraySelectionDataTypes.hpp"
#include "simplnx/simplnx_export.hpp"

#include <set>
#include <string>

namespace nx::core
{
/**
 * @brief Selects an array by DataPath and validates its kind, element type, component shape, and storage location.
 *
 * String arrays and neighbor lists have a single component. Element types apply to data arrays and
 * neighbor lists, and storage location applies only to data arrays. A required component shape matches
 * any array with the same number of components (see IsComponentShapeCompatible()).
 */
class SIMPLNX_EXPORT ArraySelectionParameter : public MutableDataParameter
{
public:
  using ValueType = DataPath;
  using AllowedArrayTypesType = std::set<IArray::ArrayType>;
  using AllowedDataTypesType = ArraySelectionDataTypes;
  using AllowedComponentShapesType = std::vector<ShapeType>;

  enum class DataLocation : uint8
  {
    Any = 0,
    InMemory = 1,
    OutOfCore = 2
  };

  ArraySelectionParameter() = delete;
  /**
   * @param allowedDataTypes Element types for data arrays and neighbor lists. Use
   * AllowedDataTypesType::StringOnly() when StringArray is the only allowed kind.
   * @throws std::runtime_error If the array kinds are empty or include Any, or if a data array
   * or neighbor list is allowed without specifying element types.
   */
  ArraySelectionParameter(const std::string& name, const std::string& humanName, const std::string& helpText, ValueType defaultValue, const AllowedArrayTypesType& allowedArrayTypes,
                          const AllowedDataTypesType& allowedDataTypes, AllowedComponentShapesType requiredComps = {}, DataLocation location = DataLocation::Any);
  ~ArraySelectionParameter() override = default;

  ArraySelectionParameter(const ArraySelectionParameter&) = delete;
  ArraySelectionParameter(ArraySelectionParameter&&) noexcept = delete;

  ArraySelectionParameter& operator=(const ArraySelectionParameter&) = delete;
  ArraySelectionParameter& operator=(ArraySelectionParameter&&) noexcept = delete;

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
   * @brief
   * @return
   */
  ValueType defaultPath() const;

  /**
   * @brief Returns the array kinds accepted by this parameter.
   * @return The allowed array kinds.
   */
  AllowedArrayTypesType allowedArrayTypes() const;

  /**
   * @brief Returns the element types accepted for data arrays and neighbor lists.
   * @return The allowed element types. The set can be empty for a string-array-only selection.
   */
  DataTypeSetType allowedDataTypes() const;

  /**
   * @brief Returns the declared component shapes. An array matches one when it has the same number of components.
   * If the return value is empty, then there is no component requirement.
   * @return
   */
  AllowedComponentShapesType requiredComponentShapes() const;

  /**
   * @brief Checks and returns if out-of-core data is allowed.
   * @return
   */
  bool allowsOutOfCore() const;

  /**
   * @brief Checks and returns if in-memory data is allowed.
   * @return
   */
  bool allowsInMemory() const;

  /**
   * @brief Returns an enum value containing the allowed data locations.
   * @return DataLocation flags
   */
  DataLocation allowedDataLocations() const;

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
  AllowedArrayTypesType m_AllowedArrayTypes;
  AllowedDataTypesType m_AllowedDataTypes;
  AllowedComponentShapesType m_RequiredComponentShapes;
  DataLocation m_Location = DataLocation::Any;
};

namespace simpl_conversion
{
struct SIMPLNX_EXPORT DataArraySelectionFilterParameterConverter
{
  using ParameterType = ArraySelectionParameter;
  using ValueType = ParameterType::ValueType;

  static Result<ValueType> Convert(const nlohmann::json& json);
};
} // namespace simpl_conversion
} // namespace nx::core

SIMPLNX_DEF_PARAMETER_TRAITS(nx::core::ArraySelectionParameter, "ab047a7f-f9ab-4e6f-99b5-610e7b69fc5b");
