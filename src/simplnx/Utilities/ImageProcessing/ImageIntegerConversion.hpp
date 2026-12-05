#pragma once

#include "simplnx/Common/Types.hpp"

#include <cmath>
#include <limits>
#include <type_traits>

namespace nx::core::image_processing
{
/**
 * @enum TerminalImageConversionStatus
 * @brief Reports the final conversion without allocating diagnostics inside a pixel loop.
 */
enum class TerminalImageConversionStatus : uint8
{
  Valid,    ///< A converted result is available without integer clipping.
  Clipped,  ///< A finite integer result was clipped after truncation.
  NonFinite ///< A nonfinite integer result was rejected; output is unchanged.
};

namespace detail
{
/**
 * @brief Clips a finite value to the destination range before converting it to an integer.
 * @param value Finite value. Callers truncate first when clipping is measured after truncation.
 * @param output Receives the converted value.
 * @return Valid for a value within range or Clipped for a value outside the range.
 */
template <class U>
[[nodiscard]] TerminalImageConversionStatus SaturateFiniteIntegerFromDouble(float64 value, U& output) noexcept
{
  static_assert(std::is_integral_v<U> && !std::is_same_v<U, bool>);
  // The exclusive bound is an exact power of two even when the integer maximum rounds up in Float64.
  constexpr float64 k_UpperExclusive = 2.0 * static_cast<float64>((std::numeric_limits<U>::max() >> 1) + 1);
  constexpr float64 k_LowerInclusive = static_cast<float64>(std::numeric_limits<U>::lowest());
  if(value < k_LowerInclusive)
  {
    output = std::numeric_limits<U>::lowest();
    return TerminalImageConversionStatus::Clipped;
  }
  if(value >= k_UpperExclusive)
  {
    output = std::numeric_limits<U>::max();
    return TerminalImageConversionStatus::Clipped;
  }
  output = static_cast<U>(value);
  return TerminalImageConversionStatus::Valid;
}

/**
 * @brief Narrows a Float64 value using the established saturation behavior.
 * @details Integer output maps NaN to zero and infinities to the destination bounds.
 */
template <class U>
inline U SaturateCastFromDouble(float64 value)
{
  if constexpr(std::is_same_v<U, bool>)
  {
    return value > 0.0;
  }
  else if constexpr(std::is_integral_v<U>)
  {
    if(!std::isfinite(value))
    {
      if(std::isnan(value))
      {
        return U{0};
      }
      return std::signbit(value) ? std::numeric_limits<U>::lowest() : std::numeric_limits<U>::max();
    }
    U output{};
    static_cast<void>(SaturateFiniteIntegerFromDouble(value, output));
    return output;
  }
  else
  {
    return static_cast<U>(value);
  }
}

/**
 * @brief Converts a finite Float64 value to integer output and reports clipping after truncation.
 * @param value Computed value.
 * @param output Receives the converted value. A nonfinite value leaves it unchanged.
 * @return Valid or Clipped for a finite value, or NonFinite for a rejected value.
 */
template <class U>
[[nodiscard]] TerminalImageConversionStatus SaturateCastFromDouble(float64 value, U& output) noexcept
{
  if(!std::isfinite(value))
  {
    return TerminalImageConversionStatus::NonFinite;
  }
  return SaturateFiniteIntegerFromDouble(std::trunc(value), output);
}
} // namespace detail
} // namespace nx::core::image_processing
