#pragma once

#include "SimplnxCore/SimplnxCore_export.hpp"

#include "simplnx/Common/Types.hpp"
#include "simplnx/Utilities/ImageProcessing/TerminalImageConversion.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <type_traits>

namespace nx::core::bounding_box_stats
{
/**
 * @brief Accumulates a single box in Float64, compensating floating-point inputs and all squared deviations.
 * @tparam T Original cell type.
 * @tparam SquaredDeviation True when adding squared differences from the mean in the second pass.
 */
template <typename T, bool SquaredDeviation = false>
class BoxSum
{
public:
  void add(std::conditional_t<SquaredDeviation, float64, T> value)
  {
    const float64 term = static_cast<float64>(value);
    const float64 next = m_Sum + term;
    if constexpr(SquaredDeviation && std::is_integral_v<T>)
    {
      // Integer differences are bounded by the 64-bit input range. Even 2^64 squared terms fit in Float64.
      // Both addends are nonnegative, so Neumaier's larger-magnitude term is simply the larger value.
      m_Correction += (std::max(m_Sum, term) - next) + std::min(m_Sum, term);
    }
    else if constexpr(std::is_floating_point_v<T>)
    {
      // A nonfinite sum already carries the IEEE result. Avoid inf - inf in the correction.
      if(magnitude(next) <= std::numeric_limits<float64>::max())
      {
        m_Correction += magnitude(m_Sum) >= magnitude(term) ? (m_Sum - next) + term : (term - next) + m_Sum;
      }
    }
    m_Sum = next;
  }

  [[nodiscard]] float64 value() const
  {
    return m_Sum + m_Correction;
  }

private:
  static float64 magnitude(float64 value)
  {
    if constexpr(SquaredDeviation)
    {
      return value;
    }
    return std::abs(value);
  }

  float64 m_Sum = 0;
  float64 m_Correction = 0;
};

/**
 * @brief Stores the base statistics after the first pass. Keep the sum wide until all requested results have been derived.
 */
template <typename T>
struct StatsCache
{
  using value_type = T;
  T min_value = std::numeric_limits<T>::quiet_NaN();
  T max_value = std::numeric_limits<T>::quiet_NaN();
  usize count = 0;
  float64 summation_value = 0;

  /// @pre The box contains at least one cell.
  [[nodiscard]] float64 mean() const
  {
    return summation_value / static_cast<float64>(count);
  }

  /// Equal extrema alone can hide NaNs. Only skip the pass if every subtraction would give zero.
  [[nodiscard]] bool hasZeroDeviation(float64 boxMean) const
  {
    return min_value == max_value && std::isfinite(boxMean) && static_cast<float64>(min_value) == boxMean;
  }
};

/** @brief Adds the frequency statistics when requested. */
template <typename T>
struct CompleteStatsCache : StatsCache<T>
{
  float32 median_value = std::numeric_limits<float32>::quiet_NaN();
  usize unique_val_count = 0;
};

/** @brief Second pass over cells of type T, using the unrounded mean even when Mean is not an output. */
template <typename T>
class PopulationDeviation
{
public:
  explicit PopulationDeviation(float64 mean)
  : m_Mean(mean)
  {
  }

  void add(float64 value)
  {
    const float64 difference = value - m_Mean;
    m_Squares.add(difference * difference);
  }

  /// @pre The box contains at least one cell.
  [[nodiscard]] float32 result(usize count) const
  {
    return image_processing::NarrowFloatingImageValue<float32>(std::sqrt(m_Squares.value() / static_cast<float64>(count)));
  }

private:
  float64 m_Mean;
  BoxSum<T, true> m_Squares;
};
} // namespace nx::core::bounding_box_stats
