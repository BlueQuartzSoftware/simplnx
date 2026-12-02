#pragma once

#include "simplnx/Filter/ParameterTraits.hpp"
#include "simplnx/Filter/ValueParameter.hpp"
#include "simplnx/Parameters/NumberBounds.hpp"

namespace nx::core
{
template <class T>
class NumberParameter : public ValueParameter
{
public:
  using ValueType = T;
  using BoundsType = NumberBounds<T>;

  NumberParameter() = delete;
  NumberParameter(const std::string& name, const std::string& humanName, const std::string& helpText, ValueType defaultValue, std::optional<BoundsType> bounds = std::nullopt);
  ~NumberParameter() override = default;

  NumberParameter(const NumberParameter&) = delete;
  NumberParameter(NumberParameter&&) noexcept = delete;

  NumberParameter& operator=(const NumberParameter&) = delete;
  NumberParameter& operator=(NumberParameter&&) noexcept = delete;

  /**
   * @brief
   * @return
   */
  Uuid uuid() const override;

  /**
   * @brief
   * @return
   */
  AcceptedTypesType acceptedTypes() const override;

  /**
   * @brief
   * @return
   */
  UniquePointerType clone() const override;

  /**
   * @brief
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
  ValueType defaultNumber() const;

  /**
   * @brief
   * @param value
   * @return
   */
  Result<> validate(const std::any& value) const override;

  /**
   * @brief
   * @param value
   * @return
   */
  Result<> validateNumber(ValueType value) const;

  /**
   * @brief Returns the declared limits. Floating-point values must be finite by default.
   */
  const std::optional<BoundsType>& bounds() const;

protected:
  /**
   * @brief
   * @param value
   */
  nlohmann::json toJsonImpl(const std::any& value) const override;

  /**
   * @brief
   * @return
   */
  Result<std::any> fromJsonImpl(const nlohmann::json& json, VersionType version) const override;

private:
  ValueType m_DefaultValue = {};
  std::optional<BoundsType> m_Bounds;
};

extern template class NumberParameter<int8>;
extern template class NumberParameter<uint8>;

extern template class NumberParameter<int16>;
extern template class NumberParameter<uint16>;

extern template class NumberParameter<int32>;
extern template class NumberParameter<uint32>;

extern template class NumberParameter<int64>;
extern template class NumberParameter<uint64>;

extern template class NumberParameter<float32>;
extern template class NumberParameter<float64>;

using Int8ParameterType = NumberParameter<int8>;
using UInt8ParameterType = NumberParameter<uint8>;

using Int16ParameterType = NumberParameter<int16>;
using UInt16ParameterType = NumberParameter<uint16>;

using Int32ParameterType = NumberParameter<int32>;
using UInt32ParameterType = NumberParameter<uint32>;

using Int64ParameterType = NumberParameter<int64>;
using UInt64ParameterType = NumberParameter<uint64>;

using Float32ParameterType = NumberParameter<float32>;
using Float64ParameterType = NumberParameter<float64>;

namespace simpl_conversion
{
template <typename T>
struct IntFilterParameterConverter
{
  using ParameterType = NumberParameter<T>;
  using ValueType = typename ParameterType::ValueType;

  static Result<ValueType> Convert(const nlohmann::json& json);
};

extern template struct IntFilterParameterConverter<int8>;
extern template struct IntFilterParameterConverter<uint8>;

extern template struct IntFilterParameterConverter<int16>;
extern template struct IntFilterParameterConverter<uint16>;

extern template struct IntFilterParameterConverter<int32>;
extern template struct IntFilterParameterConverter<uint32>;

extern template struct IntFilterParameterConverter<int64>;
extern template struct IntFilterParameterConverter<uint64>;

using UInt64FilterParameterConverterType = IntFilterParameterConverter<uint64>;

template <typename T>
struct StringToIntFilterParameterConverter
{
  using ParameterType = NumberParameter<T>;
  using ValueType = typename ParameterType::ValueType;

  static Result<ValueType> Convert(const nlohmann::json& json);
};

extern template struct StringToIntFilterParameterConverter<int8>;
extern template struct StringToIntFilterParameterConverter<uint8>;

extern template struct StringToIntFilterParameterConverter<int16>;
extern template struct StringToIntFilterParameterConverter<uint16>;

extern template struct StringToIntFilterParameterConverter<int32>;
extern template struct StringToIntFilterParameterConverter<uint32>;

extern template struct StringToIntFilterParameterConverter<int64>;
extern template struct StringToIntFilterParameterConverter<uint64>;

template <class T = float32>
struct FloatFilterParameterConverter
{
  using ParameterType = NumberParameter<T>;
  using ValueType = typename ParameterType::ValueType;

  static Result<ValueType> Convert(const nlohmann::json& json);
};

extern template struct FloatFilterParameterConverter<float32>;
extern template struct FloatFilterParameterConverter<float64>;

using DoubleFilterParameterConverterType = FloatFilterParameterConverter<float64>;
} // namespace simpl_conversion
} // namespace nx::core

SIMPLNX_DEF_PARAMETER_TRAITS_NAMED(nx::core::Int8ParameterType, "nx::core::Int8Parameter", "cae73834-68f8-4235-b010-8bea87d8ff7a");
SIMPLNX_DEF_PARAMETER_TRAITS_NAMED(nx::core::UInt8ParameterType, "nx::core::UInt8Parameter", "6c3efeff-ce8f-47c0-83d1-262f2b2dd6cc");

SIMPLNX_DEF_PARAMETER_TRAITS_NAMED(nx::core::Int16ParameterType, "nx::core::Int16Parameter", "44ae56e8-e6e7-4e4d-8128-dd3dc2c6696e");
SIMPLNX_DEF_PARAMETER_TRAITS_NAMED(nx::core::UInt16ParameterType, "nx::core::UInt16Parameter", "156a6f46-77e5-41d8-8f5a-65ba1da52f2a");

SIMPLNX_DEF_PARAMETER_TRAITS_NAMED(nx::core::Int32ParameterType, "nx::core::Int32Parameter", "21acff45-a653-45db-a0d1-f43cd344b93a");
SIMPLNX_DEF_PARAMETER_TRAITS_NAMED(nx::core::UInt32ParameterType, "nx::core::UInt32Parameter", "e9521130-276c-40c7-95d7-0b4cb4f80649");

SIMPLNX_DEF_PARAMETER_TRAITS_NAMED(nx::core::Int64ParameterType, "nx::core::Int64Parameter", "b2039349-bd3a-4dbb-93d2-b4b5c633e697");
SIMPLNX_DEF_PARAMETER_TRAITS_NAMED(nx::core::UInt64ParameterType, "nx::core::UInt64Parameter", "36d91b23-5500-4ed4-bdf3-d680f54ee5d1");

SIMPLNX_DEF_PARAMETER_TRAITS_NAMED(nx::core::Float32ParameterType, "nx::core::Float32Parameter", "e4452dfe-2f70-4833-819e-0cbbec21289b");
SIMPLNX_DEF_PARAMETER_TRAITS_NAMED(nx::core::Float64ParameterType, "nx::core::Float64Parameter", "f2a18fff-a095-47d7-b436-ede41b5ea21a");
