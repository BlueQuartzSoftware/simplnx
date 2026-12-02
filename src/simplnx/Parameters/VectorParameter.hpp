#pragma once

#include "simplnx/Filter/ParameterTraits.hpp"
#include "simplnx/Filter/ValueParameter.hpp"
#include "simplnx/Parameters/NumberBounds.hpp"

#include <concepts>
#include <utility>
#include <vector>

namespace nx::core
{
class VectorParameterBase : public ValueParameter
{
public:
  using NamesType = std::vector<std::string>;

  /**
   * @brief
   * @return
   */
  virtual const NamesType& names() const = 0;

  /**
   * @brief
   * @return
   */
  virtual usize size() const = 0;

protected:
  using ValueParameter::ValueParameter;
};

template <class T>
class VectorParameter : public VectorParameterBase
{
public:
  using ValueType = std::vector<T>;
  using ElementType = typename ValueType::value_type;
  using BoundsType = NumberBounds<T>;

  VectorParameter() = delete;
  VectorParameter(const std::string& name, const std::string& humanName, const std::string& helpText, ValueType defaultValue, NamesType names, std::optional<BoundsType> bounds = std::nullopt);
  VectorParameter(const std::string& name, const std::string& humanName, const std::string& helpText, const ValueType& defaultValue);

  // Deduce the bounds argument so that a bare {} still selects the named constructor.
  template <class BoundsArg>
  requires std::constructible_from<std::optional<BoundsType>, BoundsArg>
  VectorParameter(const std::string& name, const std::string& humanName, const std::string& helpText, const ValueType& defaultValue, BoundsArg&& bounds)
  : VectorParameter(name, humanName, helpText, defaultValue, NamesType(defaultValue.size()), std::optional<BoundsType>(std::forward<BoundsArg>(bounds)))
  {
  }

  ~VectorParameter() override = default;

  VectorParameter(const VectorParameter&) = delete;
  VectorParameter(VectorParameter&&) noexcept = delete;

  VectorParameter& operator=(const VectorParameter&) = delete;
  VectorParameter& operator=(VectorParameter&&) noexcept = delete;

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
  const ValueType& defaultVector() const;

  /**
   * @brief
   * @return
   */
  const NamesType& names() const override;

  /**
   * @brief
   * @return
   */
  usize size() const override;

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
  Result<> validateVector(const ValueType& value) const;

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
  NamesType m_Names;
  std::optional<BoundsType> m_Bounds;
};

// The bounds constructor above is defined inline, so code outside simplnx that calls it needs the vtable of the
// instantiation. On MSVC an extern template without dllimport neither emits nor imports that vtable, so code outside
// simplnx imports the instantiations. simplnx itself compiles them in VectorParameter.cpp.
#if defined(_MSC_VER) && !defined(simplnx_EXPORTS)
#define SIMPLNX_VECTOR_PARAMETER_IMPORT SIMPLNX_EXPORT
#else
#define SIMPLNX_VECTOR_PARAMETER_IMPORT
#endif

extern template class SIMPLNX_VECTOR_PARAMETER_IMPORT VectorParameter<int8>;
extern template class SIMPLNX_VECTOR_PARAMETER_IMPORT VectorParameter<uint8>;

extern template class SIMPLNX_VECTOR_PARAMETER_IMPORT VectorParameter<int16>;
extern template class SIMPLNX_VECTOR_PARAMETER_IMPORT VectorParameter<uint16>;

extern template class SIMPLNX_VECTOR_PARAMETER_IMPORT VectorParameter<int32>;
extern template class SIMPLNX_VECTOR_PARAMETER_IMPORT VectorParameter<uint32>;

extern template class SIMPLNX_VECTOR_PARAMETER_IMPORT VectorParameter<int64>;
extern template class SIMPLNX_VECTOR_PARAMETER_IMPORT VectorParameter<uint64>;

extern template class SIMPLNX_VECTOR_PARAMETER_IMPORT VectorParameter<float32>;
extern template class SIMPLNX_VECTOR_PARAMETER_IMPORT VectorParameter<float64>;

using VectorInt8ParameterType = VectorParameter<int8>;
using VectorUInt8ParameterType = VectorParameter<uint8>;

using VectorInt16ParameterType = VectorParameter<int16>;
using VectorUInt16ParameterType = VectorParameter<uint16>;

using VectorInt32ParameterType = VectorParameter<int32>;
using VectorUInt32ParameterType = VectorParameter<uint32>;

using VectorInt64ParameterType = VectorParameter<int64>;
using VectorUInt64ParameterType = VectorParameter<uint64>;

using VectorFloat32ParameterType = VectorParameter<float32>;
using VectorFloat64ParameterType = VectorParameter<float64>;

namespace simpl_conversion
{
struct SIMPLNX_EXPORT RangeFilterParameterConverter
{
  using ParameterType = VectorParameter<float64>;
  using ValueType = ParameterType::ValueType;

  static Result<ValueType> Convert(const nlohmann::json& json);
};

template <typename T>
struct MultiToVec3FilterParameterConverter
{
  using ParameterType = VectorParameter<T>;
  using ValueType = typename ParameterType::ValueType;

  static Result<ValueType> Convert(const nlohmann::json& json1, const nlohmann::json& json2, const nlohmann::json& json3);
};

extern template struct MultiToVec3FilterParameterConverter<int8>;
extern template struct MultiToVec3FilterParameterConverter<uint8>;

extern template struct MultiToVec3FilterParameterConverter<int16>;
extern template struct MultiToVec3FilterParameterConverter<uint16>;

extern template struct MultiToVec3FilterParameterConverter<int32>;
extern template struct MultiToVec3FilterParameterConverter<uint32>;

extern template struct MultiToVec3FilterParameterConverter<int64>;
extern template struct MultiToVec3FilterParameterConverter<uint64>;

extern template struct MultiToVec3FilterParameterConverter<float32>;
extern template struct MultiToVec3FilterParameterConverter<float64>;

using UInt64ToVec3FilterParameterConverterType = MultiToVec3FilterParameterConverter<uint64>;
using FloatToVec3FilterParameterConverterType = MultiToVec3FilterParameterConverter<float32>;
using DoubleToVec3FilterParameterConverterType = MultiToVec3FilterParameterConverter<float64>;

template <typename T>
struct Vec2FilterParameterConverter
{
  using ParameterType = VectorParameter<T>;
  using ValueType = typename ParameterType::ValueType;

  static Result<ValueType> Convert(const nlohmann::json& json);
};

extern template struct Vec2FilterParameterConverter<int8>;
extern template struct Vec2FilterParameterConverter<uint8>;

extern template struct Vec2FilterParameterConverter<int16>;
extern template struct Vec2FilterParameterConverter<uint16>;

extern template struct Vec2FilterParameterConverter<int32>;
extern template struct Vec2FilterParameterConverter<uint32>;

extern template struct Vec2FilterParameterConverter<int64>;
extern template struct Vec2FilterParameterConverter<uint64>;

extern template struct Vec2FilterParameterConverter<float32>;
extern template struct Vec2FilterParameterConverter<float64>;

using IntVec2FilterParameterConverterType = Vec2FilterParameterConverter<int32>;
using UInt32Vec2FilterParameterConverterType = Vec2FilterParameterConverter<uint32>;
using UInt64Vec2FilterParameterConverterType = Vec2FilterParameterConverter<uint64>;
using FloatVec2FilterParameterConverterType = Vec2FilterParameterConverter<float32>;
using DoubleVec2FilterParameterConverterType = Vec2FilterParameterConverter<float64>;

template <typename T>
struct Vec3FilterParameterConverter
{
  using ParameterType = VectorParameter<T>;
  using ValueType = typename ParameterType::ValueType;

  static Result<ValueType> Convert(const nlohmann::json& json);
};

extern template struct Vec3FilterParameterConverter<int8>;
extern template struct Vec3FilterParameterConverter<uint8>;

extern template struct Vec3FilterParameterConverter<int16>;
extern template struct Vec3FilterParameterConverter<uint16>;

extern template struct Vec3FilterParameterConverter<int32>;
extern template struct Vec3FilterParameterConverter<uint32>;

extern template struct Vec3FilterParameterConverter<int64>;
extern template struct Vec3FilterParameterConverter<uint64>;

extern template struct Vec3FilterParameterConverter<float32>;
extern template struct Vec3FilterParameterConverter<float64>;

using IntVec3FilterParameterConverterType = Vec3FilterParameterConverter<int32>;
using UInt32Vec3FilterParameterConverterType = Vec3FilterParameterConverter<uint32>;
using UInt64Vec3FilterParameterConverterType = Vec3FilterParameterConverter<uint64>;
using FloatVec3FilterParameterConverterType = Vec3FilterParameterConverter<float32>;
using DoubleVec3FilterParameterConverterType = Vec3FilterParameterConverter<float64>;

template <typename T>
struct Vec4FilterParameterConverter
{
  using ParameterType = VectorParameter<T>;
  using ValueType = typename ParameterType::ValueType;

  static Result<ValueType> Convert(const nlohmann::json& json);
};

extern template struct Vec4FilterParameterConverter<int8>;
extern template struct Vec4FilterParameterConverter<uint8>;

extern template struct Vec4FilterParameterConverter<int16>;
extern template struct Vec4FilterParameterConverter<uint16>;

extern template struct Vec4FilterParameterConverter<int32>;
extern template struct Vec4FilterParameterConverter<uint32>;

extern template struct Vec4FilterParameterConverter<int64>;
extern template struct Vec4FilterParameterConverter<uint64>;

extern template struct Vec4FilterParameterConverter<float32>;
extern template struct Vec4FilterParameterConverter<float64>;

using FloatVec4FilterParameterConverterType = Vec4FilterParameterConverter<float32>;

template <typename T>
struct AxisAngleFilterParameterConverter
{
  using ParameterType = VectorParameter<T>;
  using ValueType = typename ParameterType::ValueType;

  static Result<ValueType> Convert(const nlohmann::json& json);
};

extern template struct AxisAngleFilterParameterConverter<int8>;
extern template struct AxisAngleFilterParameterConverter<uint8>;

extern template struct AxisAngleFilterParameterConverter<int16>;
extern template struct AxisAngleFilterParameterConverter<uint16>;

extern template struct AxisAngleFilterParameterConverter<int32>;
extern template struct AxisAngleFilterParameterConverter<uint32>;

extern template struct AxisAngleFilterParameterConverter<int64>;
extern template struct AxisAngleFilterParameterConverter<uint64>;

extern template struct AxisAngleFilterParameterConverter<float32>;
extern template struct AxisAngleFilterParameterConverter<float64>;

template <typename T>
struct Vec3p1FilterParameterConverter
{
  using ParameterType = VectorParameter<T>;
  using ValueType = typename ParameterType::ValueType;

  static Result<ValueType> Convert(const nlohmann::json& json1, const nlohmann::json& json2);
};

extern template struct Vec3p1FilterParameterConverter<int8>;
extern template struct Vec3p1FilterParameterConverter<uint8>;

extern template struct Vec3p1FilterParameterConverter<int16>;
extern template struct Vec3p1FilterParameterConverter<uint16>;

extern template struct Vec3p1FilterParameterConverter<int32>;
extern template struct Vec3p1FilterParameterConverter<uint32>;

extern template struct Vec3p1FilterParameterConverter<int64>;
extern template struct Vec3p1FilterParameterConverter<uint64>;

extern template struct Vec3p1FilterParameterConverter<float32>;
extern template struct Vec3p1FilterParameterConverter<float64>;

using FloatVec3p1FilterParameterConverterType = Vec3p1FilterParameterConverter<float32>;
} // namespace simpl_conversion
} // namespace nx::core

SIMPLNX_DEF_PARAMETER_TRAITS_NAMED(nx::core::VectorInt8ParameterType, "nx::core::VectorInt8Parameter", "9f5f9683-e492-4a79-8378-79d727b2356a");

SIMPLNX_DEF_PARAMETER_TRAITS_NAMED(nx::core::VectorUInt8ParameterType, "nx::core::VectorUInt8Parameter", "bff78ff3-35ef-482a-b3b1-df8806e7f7ef");

SIMPLNX_DEF_PARAMETER_TRAITS_NAMED(nx::core::VectorInt16ParameterType, "nx::core::VectorInt16Parameter", "43810a29-1a5f-4472-bec6-41de9ffe27f7");

SIMPLNX_DEF_PARAMETER_TRAITS_NAMED(nx::core::VectorUInt16ParameterType, "nx::core::VectorUInt16Parameter", "2f1ba2f4-c5d5-403c-8b90-0bf60d2bde9b");

SIMPLNX_DEF_PARAMETER_TRAITS_NAMED(nx::core::VectorInt32ParameterType, "nx::core::VectorInt32Parameter", "d3188e18-e383-4727-ab32-88b5fda56ae8");

SIMPLNX_DEF_PARAMETER_TRAITS_NAMED(nx::core::VectorUInt32ParameterType, "nx::core::VectorUInt32Parameter", "37322aa6-1a2f-4ecb-9aa1-8922d7ac1e49");

SIMPLNX_DEF_PARAMETER_TRAITS_NAMED(nx::core::VectorInt64ParameterType, "nx::core::VectorInt64Parameter", "4ceaffc1-7326-4f65-a33a-eae263dc22d1");

SIMPLNX_DEF_PARAMETER_TRAITS_NAMED(nx::core::VectorUInt64ParameterType, "nx::core::VectorUInt64Parameter", "17309744-c4e8-4d1e-807e-e7012387f1ec");

SIMPLNX_DEF_PARAMETER_TRAITS_NAMED(nx::core::VectorFloat32ParameterType, "nx::core::VectorFloat32Parameter", "88f231a1-7956-41f5-98b7-4471705d2805");

SIMPLNX_DEF_PARAMETER_TRAITS_NAMED(nx::core::VectorFloat64ParameterType, "nx::core::VectorFloat64Parameter", "57cbdfdf-9d1a-4de8-95d7-71d0c01c5c96");
