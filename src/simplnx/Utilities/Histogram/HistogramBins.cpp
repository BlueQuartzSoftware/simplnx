#include "HistogramBins.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <ranges>
#include <stdexcept>
#include <type_traits>

using namespace nx::core;
using namespace nx::core::histogram;

namespace
{
constexpr int32 k_InvalidCount = -9470;
constexpr int32 k_InvalidBounds = -9471;
constexpr int32 k_UnorderedRange = -9472;
constexpr int32 k_TooManyBins = -9473;
constexpr int32 k_InsufficientBudget = -9474;
constexpr int32 k_EdgeAllocation = -9475;
constexpr int32 k_CountOverflow = -9476;
constexpr int32 k_CdfAllocation = -9478;

float64 AsDouble(const EndpointType& endpoint)
{
  return std::visit([](auto value) { return static_cast<float64>(value); }, endpoint);
}

// Compare to the truncated integer only after checking both native limits.
// A fractional remainder can exist only where that integer is exactly representable.
template <typename T>
int32 CompareInteger(T integer, float64 value)
{
  const float64 end = std::ldexp(1.0, std::numeric_limits<T>::digits);
  if(value >= end)
  {
    return -1;
  }
  if(value < static_cast<float64>(std::numeric_limits<T>::lowest()))
  {
    return 1;
  }
  const T truncated = static_cast<T>(value);
  if(integer != truncated)
  {
    return integer < truncated ? -1 : 1;
  }
  return static_cast<int32>(value < static_cast<float64>(truncated)) - static_cast<int32>(value > static_cast<float64>(truncated));
}

/**
 * A finite double occupies at most 2098 bits in units of 2^-1074. Multiplication
 * by the positive Int32 count adds 31. Signed base-2^16 digits leave room for
 * two weighted endpoints, a subtracted edge and carries. Only setup needs this.
 */
class EdgeAccumulator
{
public:
  EdgeAccumulator() = default;
  ~EdgeAccumulator() noexcept = default;
  EdgeAccumulator(const EdgeAccumulator&) = delete;
  EdgeAccumulator(EdgeAccumulator&&) noexcept = delete;
  EdgeAccumulator& operator=(const EdgeAccumulator&) = delete;
  EdgeAccumulator& operator=(EdgeAccumulator&&) noexcept = delete;

  template <typename T>
  void add(T value, int64 weight)
  {
    uint64 magnitude = 0;
    usize shift = 1074;
    if constexpr(std::is_integral_v<T>)
    {
      using WideType = std::conditional_t<std::is_signed_v<T>, int64, uint64>;
      magnitude = static_cast<uint64>(static_cast<WideType>(value));
      if constexpr(std::is_signed_v<T>)
      {
        if(value < 0)
        {
          magnitude = uint64{0} - magnitude;
          weight = -weight;
        }
      }
    }
    else
    {
      static_assert(std::numeric_limits<float64>::is_iec559 && std::numeric_limits<float64>::digits == 53);
      const uint64 bits = std::bit_cast<uint64>(static_cast<float64>(value));
      const uint64 exponent = (bits >> 52) & 0x7ffU;
      magnitude = bits & ((uint64{1} << 52) - 1);
      shift = 0;
      if(exponent != 0)
      {
        magnitude |= uint64{1} << 52;
        shift = exponent - 1;
      }
      if(value < 0)
      {
        weight = -weight;
      }
    }
    usize index = shift / 16;
    weight *= int64{1} << (shift % 16);
    while(magnitude != 0)
    {
      m_Digits[index++] += static_cast<int64>(magnitude & 0xffffU) * weight;
      magnitude >>= 16;
    }
  }

  bool nonnegative() const
  {
    int64 carry = 0;
    for(const int64 digit : m_Digits)
    {
      // C++20 signed right shift rounds toward negative infinity.
      carry = (carry + digit) >> 16;
    }
    return carry >= 0;
  }

  /**
   * @brief Divide the exact weighted sum by the positive bin count and round
   * once to the nearest Float64. Each unit in the lowest digit is 2^-1074.
   */
  float64 dividedBy(uint64 divisor) const
  {
    const bool negative = !nonnegative();
    std::array<uint16, k_DigitCount> digits = {};
    int64 carry = 0;
    usize used = 0;
    for(usize i = 0; i < m_Digits.size(); ++i)
    {
      carry += negative ? -m_Digits[i] : m_Digits[i];
      digits[i] = static_cast<uint16>(carry);
      carry >>= 16;
      if(digits[i] != 0)
      {
        used = i + 1;
      }
    }

    // Divide from the most significant digit. On the final step, shift
    // the divisor to retain exactly 53 bits (fewer for subnormal results).
    uint64 significand = 0;
    uint64 remainder = 0;
    int32 exponent = -1074;
    while(used > 0)
    {
      const uint64 part = (remainder << 16) | digits[--used];
      const int32 discard = std::max(0, static_cast<int32>(std::bit_width(significand)) + 16 - std::numeric_limits<float64>::digits);
      divisor <<= discard;
      significand = (significand << (16 - discard)) | (part / divisor);
      remainder = part % divisor;
      if(discard != 0)
      {
        exponent += static_cast<int32>(16 * used) + discard;
        break;
      }
    }

    // Unread nonzero digits turn an apparent tie into a round up.
    // Otherwise an exact tie rounds to the even significand.
    const bool halfway = 2 * remainder == divisor;
    const bool roundUp = halfway && ((significand & 1U) != 0 || std::ranges::any_of(digits | std::views::take(used), [](uint16 word) { return word != 0; }));
    if(2 * remainder > divisor || roundUp)
    {
      ++significand;
    }
    const float64 result = std::ldexp(static_cast<float64>(significand), exponent);
    return negative ? -result : result;
  }

  /**
   * Retain the native cutoff as a small displacement from the reported edge.
   * In the 64-bit input domain, rounding displaces an edge by at most 2048.
   * Thus count*(edge-exact) fits in 43 signed magnitude bits. Compute its
   * floor by discarding 1074 fractional bits, then floor-divide by count.
   * Negating gives ceil(exact-edge), including a fractional residual of one
   * subnormal unit. No wider integer or extended-precision float is needed.
   */
  int16 correction(float64 edge, int64 count)
  {
    if(std::abs(edge) < 0x1p53 || edge < -0x1p63 || edge > 0x1p64)
    {
      return 0;
    }
    add(edge, -count);
    constexpr usize k_Units = 1074 / 16;
    int64 carry = 0;
    for(usize i = 0; i < k_Units; ++i)
    {
      carry = (carry - m_Digits[i]) >> 16;
    }
    // The low 64 bits suffice by the residual bound. Unsigned shifts and
    // subtraction also handle arbitrarily large cancelling endpoint terms.
    auto bits = static_cast<uint64>(carry);
    for(usize i = 0; i < 4; ++i)
    {
      bits -= static_cast<uint64>(m_Digits[k_Units + i]) << (16 * i);
    }
    const int64 whole = std::bit_cast<int64>(bits) >> (1074 % 16);
    const int64 offset = -(whole / count) + static_cast<int64>(whole % count < 0);
    // A boundary rounding down to -2^53 from within the consecutive domain
    // still uses the stored edge. On the positive side its ceiling already agrees.
    return edge == -0x1p53 && offset > 0 ? 0 : static_cast<int16>(offset);
  }

private:
  static constexpr usize k_DigitCount = 134;
  std::array<int64, k_DigitCount> m_Digits = {};
};

struct Boundary
{
  float64 edge = 0;
  int16 correction = 0;
};

Boundary Evaluate(const histogram::Range& range, usize count, usize index)
{
  if(range.empty)
  {
    return {.edge = std::numeric_limits<float64>::quiet_NaN()};
  }
  const float64 lower = AsDouble(range.lower);
  const float64 upper = AsDouble(range.upper);
  const auto left = static_cast<int64>(count - index);
  const auto right = static_cast<int64>(index);
  // Bound each weighted integer sum by 2^53 before using one hardware division.
  const uint64 integerLimit = (uint64{1} << 53) / count;
  const auto limit = static_cast<float64>(integerLimit);
  if(std::abs(lower) <= limit && std::abs(upper) <= limit && std::trunc(lower) == lower && std::trunc(upper) == upper)
  {
    return {.edge = (lower * static_cast<float64>(left) + upper * static_cast<float64>(right)) / static_cast<float64>(count)};
  }
  EdgeAccumulator numerator;
  std::visit([&](auto value) { numerator.add(value, left); }, range.lower);
  std::visit([&](auto value) { numerator.add(value, right); }, range.upper);
  const float64 edge = numerator.dividedBy(count);
  return {.edge = edge == 0 ? 0.0 : edge, .correction = numerator.correction(edge, static_cast<int64>(count))};
}
} // namespace

namespace nx::core::histogram
{
int32 detail::Compare(const EndpointType& left, const EndpointType& right)
{
  return std::visit(
      [](auto lhs, auto rhs) -> int32 {
        if constexpr(std::is_same_v<decltype(lhs), decltype(rhs)>)
        {
          return static_cast<int32>(lhs > rhs) - static_cast<int32>(lhs < rhs);
        }
        else if constexpr(std::is_floating_point_v<decltype(lhs)>)
        {
          return -CompareInteger(rhs, lhs);
        }
        else if constexpr(std::is_floating_point_v<decltype(rhs)>)
        {
          return CompareInteger(lhs, rhs);
        }
        else
        {
          return std::cmp_less(lhs, rhs) ? -1 : static_cast<int32>(std::cmp_greater(lhs, rhs));
        }
      },
      left, right);
}

void Extent::include(const EndpointType& lower, const EndpointType& upper)
{
  // Break ties by tag so partition order cannot change a shared range.
  const auto less = [](const EndpointType& lhs, const EndpointType& rhs) {
    const auto comparison = detail::Compare(lhs, rhs);
    return comparison < 0 || (comparison == 0 && lhs.index() < rhs.index());
  };
  if(!m_HasFinite || less(lower, m_Lower))
  {
    m_Lower = lower;
  }
  if(!m_HasFinite || less(m_Upper, upper))
  {
    m_Upper = upper;
  }
  m_HasFinite = true;
}

void Extent::merge(const Extent& other)
{
  m_Selected = m_Selected || other.selected();
  if(other.hasFinite())
  {
    include(other.m_Lower, other.m_Upper);
  }
}

Range Range::Automatic(const Extent& extent)
{
  return {.origin = RangeOrigin::Automatic, .lower = extent.m_Lower, .upper = extent.m_Upper, .empty = !extent.hasFinite()};
}

Range Range::SharedAutomatic(const Extent& extent)
{
  auto range = Automatic(extent);
  range.origin = RangeOrigin::SharedAutomatic;
  return range;
}

Range Range::Custom(float64 lower, float64 upper)
{
  return {.origin = RangeOrigin::Custom, .lower = detail::Widen(lower), .upper = detail::Widen(upper), .empty = false};
}

Range Range::Display(float64 lower, float64 upper)
{
  auto range = Custom(lower, upper);
  range.origin = RangeOrigin::Display;
  return range;
}

usize BinDefinition::size() const
{
  return m_Data ? m_Data->count : 0;
}

const Range& BinDefinition::range() const
{
  static const Range emptyRange;
  return m_Data ? m_Data->range : emptyRange;
}

usize BinDefinition::storageBytes() const
{
  return m_Data ? m_Data->edges.capacity() * sizeof(float64) + m_Data->corrections.capacity() * sizeof(int16) : 0;
}

float64 BinDefinition::edge(usize index) const
{
  if(!m_Data || index > size())
  {
    throw std::out_of_range("Histogram boundary index exceeds the number of bins.");
  }
  return m_Data->edges.empty() ? Evaluate(range(), size(), index).edge : m_Data->edges[index];
}

int16 BinDefinition::correction(usize index) const
{
  if(m_Data->edges.empty())
  {
    return Evaluate(range(), size(), index).correction;
  }
  return m_Data->corrections.empty() ? 0 : m_Data->corrections[index];
}

std::pair<float64, float64> BinDefinition::pair(usize bin) const
{
  if(bin >= size())
  {
    throw std::out_of_range("Histogram bin index must be less than the number of bins.");
  }
  return {edge(bin), edge(bin + 1)};
}

Result<BinDefinition> MakeIndexedBins(const Range& range, int32 count)
{
  return BinDefinition::Build(range, count, nullptr, 0);
}

Result<BinDefinition> MakeBins(const Range& range, int32 count, const std::atomic_bool& cancel, usize budgetBytes)
{
  return BinDefinition::Build(range, count, &cancel, budgetBytes);
}

Result<BinDefinition> BinDefinition::Build(const Range& range, int32 count, const std::atomic_bool* cancel, usize budgetBytes)
{
  if(count <= 0)
  {
    return MakeErrorResult<BinDefinition>(k_InvalidCount, fmt::format("The histogram bin count ({}) must be positive.", count));
  }
  const auto lower = AsDouble(range.lower);
  const auto upper = AsDouble(range.upper);
  const bool automatic = range.origin == RangeOrigin::Automatic || range.origin == RangeOrigin::SharedAutomatic;
  if((!automatic && range.empty) || !std::isfinite(lower) || !std::isfinite(upper))
  {
    return MakeErrorResult<BinDefinition>(k_InvalidBounds, fmt::format("Use two finite histogram limits. The supplied limits are {} and {}.", lower, upper));
  }
  const int32 comparison = detail::Compare(range.lower, range.upper);
  if(comparison > 0 || (!automatic && comparison == 0))
  {
    return MakeErrorResult<BinDefinition>(k_UnorderedRange, fmt::format("The histogram lower limit ({}) must be less than the upper limit ({}).", lower, upper));
  }
  if(static_cast<usize>(count) > std::numeric_limits<usize>::max() / (2 * sizeof(float64)))
  {
    return MakeErrorResult<BinDefinition>(k_TooManyBins, fmt::format("The byte count for {} histogram boundary pairs exceeds the addressable size. Reduce the bin count.", count));
  }
  if(cancel != nullptr && *cancel)
  {
    return {};
  }
  const usize entries = static_cast<usize>(count) + 1;
  const bool wide = lower <= -0x1p53 || upper >= 0x1p53;
  const usize required = cancel == nullptr ? 0 : entries * (sizeof(float64) + (wide ? sizeof(int16) : 0));
  if(required > budgetBytes)
  {
    return MakeErrorResult<BinDefinition>(k_InsufficientBudget,
                                          fmt::format("The histogram boundaries need {} bytes but only {} are available. Reduce the bin count or increase the memory budget.", required, budgetBytes));
  }
  BinDefinition definition;
  std::shared_ptr<Data> data;
  try
  {
    data = std::make_shared<Data>();
    data->range = range;
    data->count = static_cast<usize>(count);
    if(cancel == nullptr)
    {
      definition.m_Data = std::move(data);
      return {std::move(definition)};
    }
    data->edges.reserve(entries);
    if(wide)
    {
      data->corrections.reserve(entries);
    }
  } catch(const std::bad_alloc&)
  {
    return MakeErrorResult<BinDefinition>(k_EdgeAllocation, fmt::format("Cannot allocate the histogram definition for {} bins. Reduce the bin count or free memory.", count));
  }
  for(usize i = 0; i < entries; ++i)
  {
    if(i % 4096 == 0 && *cancel)
    {
      return {};
    }
    const auto boundary = Evaluate(range, data->count, i);
    data->edges.push_back(boundary.edge);
    if(wide)
    {
      data->corrections.push_back(boundary.correction);
    }
  }
  if(*cancel)
  {
    return {};
  }
  definition.m_Data = std::move(data);
  return {std::move(definition)};
}

std::array<uint64, 2> FirstMaximum(nonstd::span<const uint64> counts, const std::atomic_bool& cancel)
{
  std::array<uint64, 2> winner = {};
  for(usize i = 0; i < counts.size(); ++i)
  {
    if(i % 65536 == 0 && cancel)
    {
      return {};
    }
    if(counts[i] > winner[1])
    {
      winner = {i, counts[i]};
    }
  }
  return winner;
}

Result<std::vector<float64>> NormalizedCdf(nonstd::span<const uint64> counts, const std::atomic_bool& cancel)
{
  uint64 total = 0;
  for(usize i = 0; i < counts.size(); ++i)
  {
    if(i % 65536 == 0 && cancel)
    {
      return {};
    }
    if(counts[i] > std::numeric_limits<uint64>::max() - total)
    {
      return MakeErrorResult<std::vector<float64>>(k_CountOverflow, fmt::format("The cumulative histogram count exceeds UInt64 at bin {}. Reduce the input population.", i));
    }
    total += counts[i];
  }
  std::vector<float64> cdf;
  try
  {
    cdf.reserve(counts.size());
  } catch(const std::bad_alloc&)
  {
    return MakeErrorResult<std::vector<float64>>(k_CdfAllocation, fmt::format("Cannot allocate the cumulative histogram for {} bins. Reduce the bin count or free memory.", counts.size()));
  }
  uint64 sum = 0;
  for(usize i = 0; i < counts.size(); ++i)
  {
    if(i % 65536 == 0 && cancel)
    {
      return {};
    }
    sum += counts[i];
    cdf.push_back(total == 0 ? 0.0 : static_cast<float64>(sum) / static_cast<float64>(total));
  }
  return {std::move(cdf)};
}
} // namespace nx::core::histogram
