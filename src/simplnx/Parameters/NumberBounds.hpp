#pragma once

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"

#include <fmt/format.h>

#include <cmath>
#include <concepts>
#include <optional>

namespace nx::core
{
inline constexpr int32 k_NumberNotFinite = -86200;
inline constexpr int32 k_NumberBelowLowerBound = -86201;
inline constexpr int32 k_NumberAboveUpperBound = -86202;

/**
 * @brief Optional limits for a scalar or for each element of a vector.
 */
template <class T>
struct NumberBounds
{
  struct Limit
  {
    T value;
    bool inclusive;
  };

  /**
   * @brief Returns the lower endpoint, if any.
   */
  constexpr const std::optional<Limit>& lower() const
  {
    return m_Lower;
  }

  /**
   * @brief Returns the upper endpoint, if any.
   */
  constexpr const std::optional<Limit>& upper() const
  {
    return m_Upper;
  }

  /**
   * @brief Changes the default finite-value requirement for a floating-point parameter.
   */
  constexpr void setAllowNonFinite(bool allow)
  requires std::floating_point<T>
  {
    m_AllowNonFinite = allow;
  }

  /**
   * @brief Reports whether validation can accept NaN or infinity.
   */
  constexpr bool allowsNonFinite() const
  requires std::floating_point<T>
  {
    return m_AllowNonFinite;
  }

  /**
   * @brief Accepts values greater than zero. Zero is excluded.
   */
  static constexpr NumberBounds Positive()
  {
    return GreaterThan(T{0});
  }

  /**
   * @brief Accepts zero and positive values.
   */
  static constexpr NumberBounds NonNegative()
  {
    return AtLeast(T{0});
  }

  /**
   * @brief Sets an exclusive lower endpoint with no upper endpoint.
   */
  static constexpr NumberBounds GreaterThan(T value)
  {
    NumberBounds bounds;
    bounds.m_Lower = Limit{value, false};
    return bounds;
  }

  /**
   * @brief Sets an inclusive lower endpoint with no upper endpoint.
   */
  static constexpr NumberBounds AtLeast(T value)
  {
    NumberBounds bounds;
    bounds.m_Lower = Limit{value, true};
    return bounds;
  }

  /**
   * @brief Sets an exclusive upper endpoint with no lower endpoint.
   */
  static constexpr NumberBounds LessThan(T value)
  {
    NumberBounds bounds;
    bounds.m_Upper = Limit{value, false};
    return bounds;
  }

  /**
   * @brief Sets an inclusive upper endpoint with no lower endpoint.
   */
  static constexpr NumberBounds AtMost(T value)
  {
    NumberBounds bounds;
    bounds.m_Upper = Limit{value, true};
    return bounds;
  }

  /**
   * @brief Sets a closed interval. Both endpoints are valid.
   */
  static constexpr NumberBounds Between(T lowerValue, T upperValue)
  {
    NumberBounds bounds = AtLeast(lowerValue);
    bounds.m_Upper = Limit{upperValue, true};
    return bounds;
  }

  /**
   * @brief Returns a copy of these bounds with an inclusive upper endpoint.
   *
   * The copy keeps the lower endpoint and replaces any upper endpoint. Use it to build a range whose
   * lower endpoint is exclusive, for example `GreaterThan(0.0F).andAtMost(180.0F)` for 0 < x <= 180.
   */
  constexpr NumberBounds andAtMost(T value) const
  {
    NumberBounds bounds = *this;
    bounds.m_Upper = Limit{value, true};
    return bounds;
  }

  /**
   * @brief Returns a copy of these bounds with an exclusive upper endpoint.
   *
   * The copy keeps the lower endpoint and replaces any upper endpoint, for example
   * `AtLeast(0.0F).andLessThan(360.0F)` for 0 <= x < 360.
   */
  constexpr NumberBounds andLessThan(T value) const
  {
    NumberBounds bounds = *this;
    bounds.m_Upper = Limit{value, false};
    return bounds;
  }

private:
  std::optional<Limit> m_Lower;
  std::optional<Limit> m_Upper;
  bool m_AllowNonFinite = false;
};

namespace detail
{
template <class T, class GetName>
Result<> ValidateNumberBounds(T value, const std::optional<NumberBounds<T>>& bounds, GetName getName)
{
  if constexpr(std::floating_point<T>)
  {
    if(!std::isfinite(value) && (!bounds || !bounds->allowsNonFinite()))
    {
      return MakeErrorResult(k_NumberNotFinite, fmt::format("{} must be a finite number. The value is {}.", getName(), value));
    }
  }
  if(bounds)
  {
    if(const auto& lower = bounds->lower(); lower && (value < lower->value || (!lower->inclusive && value == lower->value)))
    {
      return MakeErrorResult(k_NumberBelowLowerBound, fmt::format("{} must be greater than{} {}. The value is {}.", getName(), lower->inclusive ? " or equal to" : "", lower->value, value));
    }
    if(const auto& upper = bounds->upper(); upper && (value > upper->value || (!upper->inclusive && value == upper->value)))
    {
      return MakeErrorResult(k_NumberAboveUpperBound, fmt::format("{} must be less than{} {}. The value is {}.", getName(), upper->inclusive ? " or equal to" : "", upper->value, value));
    }
  }
  return {};
}
} // namespace detail
} // namespace nx::core
