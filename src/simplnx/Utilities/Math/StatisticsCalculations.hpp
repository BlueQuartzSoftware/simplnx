#pragma once

#include "simplnx/Common/Types.hpp"
#include "simplnx/Utilities/ImageProcessing/TerminalImageConversion.hpp"

#include <nonstd/span.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <type_traits>
#include <utility>
#include <vector>

namespace statistics_calculations
{
/**
 * @enum HistogramBinPolicy
 * @brief Selects the arithmetic and conversion sequence that CalculateBin uses to classify a value.
 *
 * Histogram counting and modal-range lookup must use the same policy. Otherwise a mode can be read from
 * a different bin than the one that counted it.
 */
enum class HistogramBinPolicy
{
  /// Computes value - minimum with the usual arithmetic conversions, so types narrower than int are promoted.
  /// Converts the difference to float32, divides by the increment, floors, and converts to T (uint8 for bool).
  Raw,
  /// Uses the Raw sequence and converts its result to int32.
  /// For a signed integer T with value > 0, minimum < 0 and value > max(T) + minimum, the difference is computed in
  /// float32 instead.
  LegacyInt32
};

/**
 * @brief Classifies a value into a histogram bin with the selected arithmetic and conversion sequence.
 *
 * The result is not clamped. Callers must satisfy the arithmetic and conversion preconditions before
 * checking the returned index against their bin count.
 * @tparam Policy Classification policy; see HistogramBinPolicy.
 * @tparam T Value type of the classified array.
 * @param value Value to classify.
 * @param minimum Histogram minimum, the lower bound of bin 0.
 * @param increment Bin width.
 * @pre increment is finite and nonzero.
 * @pre Raw: value - minimum is representable in its promoted type. The floored quotient is representable
 * in T, or in uint8 for bool.
 * @pre LegacyInt32: the Raw preconditions hold, and the Raw result is representable in int32. The one
 * exception is a signed integer T with value > 0, minimum < 0 and value > max(T) + minimum. LegacyInt32
 * computes that difference in float32, and the floored quotient must be representable in int32.
 * @return The bin index: uint8 for bool and T otherwise with Raw, int32 with LegacyInt32.
 */
template <HistogramBinPolicy Policy = HistogramBinPolicy::Raw, typename T>
auto CalculateBin(T value, T minimum, nx::core::float32 increment)
{
  if constexpr(Policy == HistogramBinPolicy::LegacyInt32)
  {
    if constexpr(std::is_signed_v<T> && std::is_integral_v<T>)
    {
      if(value > 0 && minimum < 0 && value > std::numeric_limits<T>::max() + minimum)
      {
        return static_cast<nx::core::int32>(std::floor((static_cast<nx::core::float32>(value) - static_cast<nx::core::float32>(minimum)) / increment));
      }
    }
    return static_cast<nx::core::int32>(CalculateBin<HistogramBinPolicy::Raw>(value, minimum, increment));
  }
  else if constexpr(std::is_same_v<T, bool>)
  {
    return static_cast<nx::core::uint8>(std::floor(static_cast<nx::core::float32>(static_cast<nx::core::uint8>(value) - static_cast<nx::core::uint8>(minimum)) / increment));
  }
  else
  {
    return static_cast<T>(std::floor(static_cast<nx::core::float32>(value - minimum) / increment));
  }
}

// -----------------------------------------------------------------------------
template <template <typename, typename...> class C, typename T, typename... Ts>
T FindMin(const C<T, Ts...>& source)
{
  if(source.empty())
  {
    return static_cast<T>(0);
  }
  return (*std::min_element(std::cbegin(source), std::cend(source)));
}

// -----------------------------------------------------------------------------
template <template <typename, typename...> class C, typename T, typename... Ts>
T FindMax(const C<T, Ts...>& source)
{
  if(source.empty())
  {
    return static_cast<T>(0);
  }
  return (*std::max_element(std::cbegin(source), std::cend(source)));
}

// -----------------------------------------------------------------------------
template <template <typename, typename...> class C, typename T, typename... Ts>
std::pair<T, T> FindMinMax(const C<T, Ts...>& source)
{
  if(source.empty())
  {
    return {static_cast<T>(0), static_cast<T>(0)};
  }
  // We use minmax_element due to std::vector<bool> specialization with bits...
  const auto [min, max] = std::minmax_element(std::cbegin(source), std::cend(source));
  return {*min, *max};
}

// -----------------------------------------------------------------------------
template <class Container>
auto ComputeSum(const Container& source)
{
  using T = typename Container::value_type;
  if constexpr(std::is_integral_v<T>)
  {
    if constexpr(std::is_signed_v<T>)
    {
      return std::accumulate(std::cbegin(source), std::cend(source), static_cast<int64_t>(0));
    }
    else
    {
      return std::accumulate(std::cbegin(source), std::cend(source), static_cast<uint64_t>(0));
    }
  }
  else
  {
    return std::accumulate(std::cbegin(source), std::cend(source), 0.0);
  }
}

// -----------------------------------------------------------------------------
template <template <typename, typename...> class C, typename T, typename... Ts>
float FindMean(const C<T, Ts...>& source)
{
  if(source.empty())
  {
    return 0.0f;
  }
  float sum = static_cast<float>(ComputeSum(source));

  return sum / static_cast<float>(source.size());
}

// -----------------------------------------------------------------------------
template <template <typename, typename...> class C, typename... Ts>
bool FindMean(const C<bool, Ts...>& source)
{
  if(source.empty())
  {
    return false;
  }
  size_t count = std::count(std::cbegin(source), std::cend(source), true);
  return count >= (source.size() - count);
}

// -----------------------------------------------------------------------------
template <template <typename, typename...> class C, typename T, typename... Ts>
std::pair<float, float> FindSumMean(const C<T, Ts...>& source)
{
  if(source.empty())
  {
    return {0.0f, 0.0f};
  }
  float sum = static_cast<float>(ComputeSum(source));
  return {sum, sum / static_cast<float>(source.size())};
}

/**
 * @brief Averages the two middle values without overflowing the input type.
 * @tparam T Scalar type of the ordered values.
 * @param lower Value at zero-based rank (count - 1) / 2.
 * @param upper Value at zero-based rank count / 2. For an odd count both ranks select the same value.
 * @return The median rounded to Float32. Integer medians round only once.
 */
template <typename T>
nx::core::float32 MedianFromMiddleValues(T lower, T upper)
{
  using nx::core::float32;
  using nx::core::float64;
  // A 64-bit integer can be a different C++ type from the platform's int64 or uint64 alias.
  if constexpr(std::is_integral_v<T> && sizeof(T) == sizeof(nx::core::int64))
  {
    if(lower == upper)
    {
      return static_cast<float32>(lower);
    }
    // Round the exact sum directly to Float32. Scaling by a power of two is exact here.
    if(upper > 0 ? lower <= std::numeric_limits<T>::max() - upper : lower >= std::numeric_limits<T>::lowest() - upper)
    {
      return static_cast<float32>(lower + upper) * 0.5F;
    }

    // When the sum overflows, the Float32 rounding boundaries are even integers.
    // midpoint rounds toward lower. For a half-integer, setting its low bit puts
    // it on the correct side of any boundary without forming the sum.
    const T whole = std::midpoint(lower, upper);
    const T half = (lower ^ upper) & T{1};
    return static_cast<float32>(whole | half);
  }
  // Keep any extra precision in the input through the midpoint and the final conversion.
  using WorkingType = std::common_type_t<T, float64>;
  const auto midpoint = std::midpoint(static_cast<WorkingType>(lower), static_cast<WorkingType>(upper));
  return nx::core::image_processing::NarrowFloatingImageValue<float32>(midpoint);
}

/**
 * @brief Finds the median of a sorted range without copying its values.
 * @tparam T Scalar type of the values.
 * @param values Values in ascending order.
 * @return The Float32 median, or zero for an empty range.
 */
template <typename T>
nx::core::float32 FindSortedMedian(const std::vector<T>& values)
{
  if(values.empty())
  {
    return 0.0F;
  }
  return MedianFromMiddleValues(values[(values.size() - 1) / 2], values[values.size() / 2]);
}

/**
 * @brief Sorts a copy of the input to find its median.
 * @tparam C Input container template.
 * @tparam T Scalar type of the input.
 * @tparam Ts Remaining container template arguments.
 * @param source Values to include in the calculation.
 * @return The Float32 median, or zero for an empty input.
 */
template <template <typename, typename...> class C, typename T, typename... Ts>
nx::core::float32 FindMedian(const C<T, Ts...>& source)
{
  std::vector<T> values{std::cbegin(source), std::cend(source)};
  std::sort(values.begin(), values.end());
  return FindSortedMedian(values);
}

// -----------------------------------------------------------------------------
template <class Container, typename T>
std::vector<T> ComputeMode(const Container& source)
{
  std::map<T, uint64_t> modalMap;
  for(const auto val : source)
  {
    modalMap[val]++;
  }

  // Find the maximum occurrence
  auto pr = std::max_element(modalMap.begin(), modalMap.end(), [](const auto& x, const auto& y) { return x.second < y.second; });
  int maxCount = pr->second;

  // Store all values that have this maximum occurrence under the proper feature id
  std::vector<T> modes;
  for(const auto& modalPair : modalMap)
  {
    if(modalPair.second == maxCount)
    {
      modes.push_back(modalPair.first);
    }
  }

  return modes;
}

// -----------------------------------------------------------------------------
template <template <typename, typename...> class C, typename T, typename... Ts>
std::vector<T> FindModes(const C<T, Ts...>& source)
{
  if(source.empty())
  {
    return {};
  }

  return ComputeMode<C<T, Ts...>, T>(source);
}

// -----------------------------------------------------------------------------
template <template <typename, typename...> class C, typename T, typename... Ts>
float FindStdDeviation(const C<T, Ts...>& source)
{
  if(source.empty())
  {
    return 0.0f;
  }
  std::vector<double> difference(source.size());

  const std::pair<float, float> sumMeanValues = FindSumMean(source);

  std::transform(std::cbegin(source), std::cend(source), std::begin(difference), [sumMeanValues](T a) { return static_cast<double>(a - sumMeanValues.second); });
  const double squaredSum = std::inner_product(std::cbegin(difference), std::cend(difference), std::cbegin(difference), 0.0);
  return static_cast<float>(std::sqrt(squaredSum / static_cast<double>(source.size())));
}

// -----------------------------------------------------------------------------
template <template <typename, typename...> class C, typename... Ts>
bool FindStdDeviation(const C<bool, Ts...>& source)
{
  if(source.empty())
  {
    return false;
  }
  size_t count = std::count(std::cbegin(source), std::cend(source), true);
  return count >= (source.size() - count);
}

// -----------------------------------------------------------------------------
template <template <typename, typename...> class C, typename T, typename... Ts>
float FindStdDeviation(const C<T, Ts...>& source, const std::pair<float, float> sumMeanValues)
{
  if(source.empty())
  {
    return 0.0f;
  }
  std::vector<double> difference(source.size());
  std::transform(std::cbegin(source), std::cend(source), std::begin(difference), [sumMeanValues](T a) { return static_cast<double>(a - sumMeanValues.second); });
  const double squaredSum = std::inner_product(std::cbegin(difference), std::cend(difference), std::cbegin(difference), 0.0);
  return static_cast<float>(std::sqrt(squaredSum / static_cast<double>(source.size())));
}

// -----------------------------------------------------------------------------
template <template <typename, typename...> class C, typename T, typename... Ts>
double FindSummation(const C<T, Ts...>& source)
{
  if(source.empty())
  {
    return 0.0f;
  }
  float sum = static_cast<float>(ComputeSum(source));
  return sum;
}

// -----------------------------------------------------------------------------
template <template <typename, typename...> class C, typename T, typename... Ts>
size_t FindNumUniqueValues(const C<T, Ts...>& source)
{
  if(source.empty())
  {
    return 0;
  }
  std::set<T> sourceSet(std::begin(source), std::end(source));
  return sourceSet.size();
}

// -----------------------------------------------------------------------------
template <template <typename, typename...> class C, typename T, typename... Ts>
std::pair<T, T> FindHistogramRange(const C<T, Ts...>& source, T histmin, T histmax, bool histfullrange)
{
  if(histfullrange)
  {
    return FindMinMax(source);
  }

  return {histmin, histmax};
}

/**
 * @brief Returns the stored lower/upper pair selected by a mode's legacy bin classifier.
 * @tparam Policy Classification arithmetic and conversion policy.
 * @tparam T Input and stored range value type.
 * @param mode Value whose bin range is requested.
 * @param histMin Histogram minimum used during counting.
 * @param increment Counting bin width.
 * @param numBins Counting bin count.
 * @param binRanges Stored lower/upper pairs for one histogram.
 * @pre binRanges.size() >= usize{2} * static_cast<usize>(numBins).
 * @return The stored pair, or nullopt for a degenerate width or an out-of-bin mode.
 *
 * The lookup allocates no memory and performs no I/O. Callers retain their own eligibility
 * checks and degenerate-width output policy. Duplicate modes can select the same pair.
 */
template <HistogramBinPolicy Policy = HistogramBinPolicy::Raw, typename T>
std::optional<std::pair<T, T>> FindModalBinRange(T mode, T histMin, nx::core::float32 increment, nx::core::int32 numBins, nonstd::span<const T> binRanges)
{
  using nx::core::usize;
  assert(binRanges.size() >= usize{2} * static_cast<usize>(numBins));
  if(std::fabs(increment) < 1E-10)
  {
    return std::nullopt;
  }
  const auto bin = CalculateBin<Policy>(mode, histMin, increment);
  if((bin >= 0) && (bin < numBins))
  {
    const usize offset = usize{2} * static_cast<usize>(bin);
    return std::pair<T, T>{binRanges[offset], binRanges[offset + usize{1}]};
  }
  return std::nullopt;
}
} // namespace statistics_calculations
