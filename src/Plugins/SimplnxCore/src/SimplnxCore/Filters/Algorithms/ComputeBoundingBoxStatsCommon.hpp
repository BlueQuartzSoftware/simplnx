#pragma once

#include "SimplnxCore/SimplnxCore_export.hpp"

#include "simplnx/Common/Types.hpp"
#include "simplnx/Utilities/ImageProcessing/TerminalImageConversion.hpp"

#include <cmath>
#include <limits>
#include <type_traits>

namespace nx::core::bounding_box_stats
{
/**
 * @brief Accumulates a single box in Float64. Only floating-point terms need Neumaier compensation.
 * @tparam T Source type, or Float64 for squared deviations.
 * @tparam NonNegative True for squared deviations, which need no absolute values in the inner loop.
 */
template <typename T, bool NonNegative = false>
class BoxSum
{
public:
  void add(T value)
  {
    const float64 term = static_cast<float64>(value);
    const float64 next = m_Sum + term;
    if constexpr(std::is_floating_point_v<T>)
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
    if constexpr(NonNegative)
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
};

/** @brief Adds the frequency statistics when requested. */
template <typename T>
struct CompleteStatsCache : StatsCache<T>
{
  float32 median_value = std::numeric_limits<float32>::quiet_NaN();
  usize unique_val_count = 0;
};

/** @brief Second pass over the same cells, using the unrounded mean even when Mean is not an output. */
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
  BoxSum<float64, true> m_Squares;
};
} // namespace nx::core::bounding_box_stats
