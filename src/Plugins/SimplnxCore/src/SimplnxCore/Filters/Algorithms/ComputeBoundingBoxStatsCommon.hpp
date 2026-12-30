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
 * @brief Compensates 32-bit and 64-bit integer terms, floating-point sums and all squared deviations.
 * @tparam T Original cell type.
 * @tparam SquaredDeviation True when adding squared differences from the mean in the second pass.
 */
template <typename T, bool SquaredDeviation = false>
class Float64Sum
{
public:
  void add(std::conditional_t<SquaredDeviation, float64, T> value)
  {
    const float64 term = static_cast<float64>(value);
    const float64 next = m_Sum + term;
    if constexpr((SquaredDeviation && std::is_integral_v<T>) || std::is_same_v<T, uint32> || std::is_same_v<T, uint64>)
    {
      // Rounding a large unsigned sum can bias the mean and inflate the deviation of nearly uniform cells.
      // Integer terms and their squared deviations stay finite in Float64 even at the maximum cell count.
      // Both addends are nonnegative, so Neumaier's larger-magnitude term is simply the larger value.
      m_Correction += (std::max(m_Sum, term) - next) + std::min(m_Sum, term);
    }
    else if constexpr(std::is_floating_point_v<T> || std::is_same_v<T, int32> || std::is_same_v<T, int64>)
    {
      // Even 2^64 Int64 cells sum to at most 2^127 in magnitude. Only floating inputs need a finiteness check.
      if(std::is_integral_v<T> || Magnitude(next) <= std::numeric_limits<float64>::max())
      {
        m_Correction += Magnitude(m_Sum) >= Magnitude(term) ? (m_Sum - next) + term : (term - next) + m_Sum;
      }
    }
    m_Sum = next;
  }

  [[nodiscard]] float64 value() const
  {
    return m_Sum + m_Correction;
  }

private:
  static float64 Magnitude(float64 value)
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
 * @brief Keeps an exact Int64 subtotal until the next addition would exceed either limit.
 * The first unsafe addition switches this box to compensated Float64 for the rest of the pass.
 */
class Int64Sum
{
public:
  void add(int64 value)
  {
    if(!m_UsingFallback)
    {
      const bool fits = value > 0 ? m_ExactSum <= std::numeric_limits<int64>::max() - value : m_ExactSum >= std::numeric_limits<int64>::min() - value;
      if(fits)
      {
        m_ExactSum += value;
        return;
      }
      addSplitValue(m_ExactSum);
      m_UsingFallback = true;
    }
    if(value >= -k_Scale && value <= k_Scale)
    {
      m_Fallback.add(value);
    }
    else
    {
      addSplitValue(value);
    }
  }

  [[nodiscard]] float64 value() const
  {
    return m_UsingFallback ? m_Fallback.value() : static_cast<float64>(m_ExactSum);
  }

private:
  static constexpr int64 k_Scale = int64{1} << std::numeric_limits<float64>::digits;

  /// @brief Preserves low bits that can become significant after cancellation.
  void addSplitValue(int64 value);

  int64 m_ExactSum = 0;
  bool m_UsingFallback = false;
  Float64Sum<int64> m_Fallback;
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

  /// @brief Returns the arithmetic mean in Float64.
  /// @pre The box contains at least one cell and its sum was collected.
  [[nodiscard]] float64 mean() const
  {
    return summation_value / static_cast<float64>(count);
  }

  /// @brief Returns whether the box has a constant value and a finite mean.
  /// Equal extrema can hide NaNs, so a nonfinite mean requires the second pass.
  /// @pre The box is nonempty and boxMean is its Float64 mean.
  [[nodiscard]] bool canSkipDeviationPass(float64 boxMean) const
  {
    return min_value == max_value && std::isfinite(boxMean);
  }
};

/**
 * @brief Collects first-pass statistics locally for one box.
 * @tparam CollectBaseStatsV When false, frequency-only scans compile out extrema and summation.
 */
template <typename T, bool CollectBaseStatsV = true>
class BoxAccumulator
{
public:
  void add(T value, bool collectSum)
  {
    m_Count++;
    if constexpr(CollectBaseStatsV)
    {
      m_Min = std::min(m_Min, value);
      m_Max = std::max(m_Max, value);
      if(collectSum)
      {
        m_Sum.add(value);
      }
    }
  }

  /// @brief Publishes the completed count and any collected statistics.
  /// @pre The cache entry is default-initialized so empty boxes retain their default values.
  void store(StatsCache<T>& stats) const
  {
    stats.count = m_Count;
    if constexpr(CollectBaseStatsV)
    {
      if(m_Count > 0)
      {
        stats.min_value = m_Min;
        stats.max_value = m_Max;
        stats.summation_value = m_Sum.value();
      }
    }
  }

private:
  usize m_Count = 0;
  T m_Min = std::numeric_limits<T>::max();
  T m_Max = std::numeric_limits<T>::lowest();
  std::conditional_t<std::is_same_v<T, int64>, Int64Sum, Float64Sum<T>> m_Sum;
};

/** @brief Adds the frequency statistics when requested. */
template <typename T>
struct CompleteStatsCache : StatsCache<T>
{
  float32 median_value = std::numeric_limits<float32>::quiet_NaN();
  usize unique_val_count = 0;
};

/** @brief Computes population standard deviation using the Float64 mean, even when Mean is not an output. */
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
  Float64Sum<T, true> m_Squares;
};
} // namespace nx::core::bounding_box_stats
