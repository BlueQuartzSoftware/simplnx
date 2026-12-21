#pragma once

#include "simplnx/simplnx_export.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"

#include <nonstd/span.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace nx::core::histogram
{
using EndpointType = std::variant<int64, uint64, float64>;

namespace detail
{
template <typename T>
auto Widen(T value)
{
  if constexpr(std::is_floating_point_v<T>)
  {
    return value == 0 ? 0.0 : static_cast<float64>(value);
  }
  else if constexpr(std::is_signed_v<T>)
  {
    return static_cast<int64>(value);
  }
  else
  {
    return static_cast<uint64>(value);
  }
}

SIMPLNX_EXPORT int32 Compare(const EndpointType& left, const EndpointType& right);
} // namespace detail

/** Observe only selected samples. A nonfinite sample marks the selection but cannot set an extremum. */
class SIMPLNX_EXPORT Extent
{
public:
  Extent() = default;
  ~Extent() noexcept = default;
  Extent(const Extent&) = default;
  Extent(Extent&&) noexcept = default;
  Extent& operator=(const Extent&) = default;
  Extent& operator=(Extent&&) noexcept = default;

  template <typename T>
  void observe(T value)
  {
    m_Selected = true;
    if constexpr(std::is_floating_point_v<T>)
    {
      if(!std::isfinite(value))
      {
        return;
      }
    }
    const auto sample = detail::Widen(value);
    using NativeType = std::remove_const_t<decltype(sample)>;
    // The common case is a stream of one native type.
    if(m_HasFinite && std::holds_alternative<NativeType>(m_Lower) && std::holds_alternative<NativeType>(m_Upper))
    {
      auto& lower = std::get<NativeType>(m_Lower);
      auto& upper = std::get<NativeType>(m_Upper);
      lower = std::min(lower, sample);
      upper = std::max(upper, sample);
      return;
    }
    include(sample, sample);
  }

  void merge(const Extent& other);
  bool selected() const
  {
    return m_Selected;
  }
  bool hasFinite() const
  {
    return m_HasFinite;
  }

private:
  friend struct Range;
  void include(const EndpointType& lower, const EndpointType& upper);
  EndpointType m_Lower;
  EndpointType m_Upper;
  bool m_Selected = false;
  bool m_HasFinite = false;
};

enum class RangeOrigin : uint8
{
  Automatic,
  SharedAutomatic,
  Custom,
  Display
};

/** An automatic range retains native limits. Only a custom analytical range excludes its upper limit. */
struct SIMPLNX_EXPORT Range
{
  RangeOrigin origin = RangeOrigin::Automatic;
  EndpointType lower;
  EndpointType upper;
  bool empty = true;

  /** For a valid range, compare native limits before rounding either endpoint to Float64. */
  bool isConstant() const
  {
    return !empty && detail::Compare(lower, upper) == 0;
  }

  static Range Automatic(const Extent& extent);
  static Range SharedAutomatic(const Extent& extent);
  static Range Custom(float64 lower, float64 upper);
  static Range Display(float64 lower, float64 upper);
};

template <typename T>
class PreparedBins;

/** Immutable geometry. Copies share the same edge storage. An empty automatic range has NaN edges. */
class SIMPLNX_EXPORT BinDefinition
{
public:
  BinDefinition() = default;
  ~BinDefinition() noexcept = default;
  BinDefinition(const BinDefinition&) = default;
  BinDefinition(BinDefinition&&) noexcept = default;
  BinDefinition& operator=(const BinDefinition&) = default;
  BinDefinition& operator=(BinDefinition&&) noexcept = default;

  usize size() const;
  const Range& range() const;
  /** Size of the allocated edge and correction buffers, excluding fixed overhead. */
  usize storageBytes() const;
  /** Each shared edge is rounded once to binary64. Indices outside [0,size()] throw std::out_of_range. */
  float64 edge(usize index) const;
  /** Return the two stored boundaries of an existing bin. */
  std::pair<float64, float64> pair(usize bin) const;

private:
  template <typename T>
  friend class PreparedBins;
  struct Data
  {
    Range range;
    usize count = 0;
    std::vector<float64> edges;
    std::vector<int16> corrections;
  };
  std::shared_ptr<const Data> m_Data;
  static Result<BinDefinition> Build(const Range& range, int32 count, const std::atomic_bool* cancel, usize budgetBytes);
  int16 correction(usize index) const;
  friend SIMPLNX_EXPORT Result<BinDefinition> MakeBins(const Range& range, int32 count, const std::atomic_bool& cancel, usize budgetBytes);
  friend SIMPLNX_EXPORT Result<BinDefinition> MakeIndexedBins(const Range& range, int32 count);
};

/** Build one shared domain with at most budgetBytes of edge buffers. On cancellation discard the empty result. */
SIMPLNX_EXPORT Result<BinDefinition> MakeBins(const Range& range, int32 count, const std::atomic_bool& cancel, usize budgetBytes = std::numeric_limits<usize>::max());

/** Evaluate only selected indices, e.g. when validating very large domains. Avoid this in sample loops. */
SIMPLNX_EXPORT Result<BinDefinition> MakeIndexedBins(const Range& range, int32 count);

/** Return the lowest winning index and count. A cancelled or empty reduction returns {0,0}. */
SIMPLNX_EXPORT std::array<uint64, 2> FirstMaximum(nonstd::span<const uint64> counts, const std::atomic_bool& cancel = std::atomic_bool{false});

/** Normalize by the included mass. Zero mass gives zeros. Cancellation returns an empty vector. */
SIMPLNX_EXPORT Result<std::vector<float64>> NormalizedCdf(nonstd::span<const uint64> counts, const std::atomic_bool& cancel = std::atomic_bool{false});

/** Build an immutable classifier. The budget covers additional acceleration buffers only.
 * Check cancel before using a valid result. A stopped classifier admits no samples.
 */
template <typename T>
Result<PreparedBins<T>> Prepare(const BinDefinition& definition, usize budgetBytes, const std::atomic_bool& cancel);

/** Classify by stored lower edges, with true endpoints taking precedence. For 64-bit integers
 * beyond +/-2^53, the exact weighted boundary determines the native cutoff before rounding.
 * The classifier keeps the definition alive. Share it by const reference across readers.
 */
template <typename T>
class PreparedBins
{
public:
  PreparedBins() = default;
  ~PreparedBins() noexcept = default;
  PreparedBins(const PreparedBins&) = default;
  PreparedBins(PreparedBins&&) noexcept = default;
  PreparedBins& operator=(const PreparedBins&) = default;
  PreparedBins& operator=(PreparedBins&&) noexcept = default;

  usize storageBytes() const
  {
    return m_Cuts.capacity() * sizeof(CutType);
  }

  std::optional<usize> classify(T value) const
  {
    if constexpr(k_Byte)
    {
      if(!m_Cuts.empty())
      {
        const int32 index = m_Cuts[static_cast<uint8>(value)];
        if(index < 0)
        {
          return std::nullopt;
        }
        return static_cast<usize>(index);
      }
    }
    return locate(value);
  }

private:
  static constexpr bool k_Byte = std::is_same_v<T, int8> || std::is_same_v<T, uint8>;
  using CutType = std::conditional_t<k_Byte, int32, T>;

  std::optional<usize> locate(T value) const
  {
    if constexpr(std::is_floating_point_v<T>)
    {
      if(!std::isfinite(value))
      {
        return std::nullopt;
      }
    }
    if(m_Count == 0 || value < m_First || value > m_Last)
    {
      return std::nullopt;
    }
    if(m_Count == 1 || (m_ExactLower && value == m_First))
    {
      return 0;
    }
    if(m_ExactUpper && value == m_Last)
    {
      return m_Count - 1;
    }

    // Only the native cuts can confirm the estimate. A collapsed scale, repeated edges
    // or an inaccurate estimate falls back to a right-biased binary search.
    const auto reaches = [&](usize index) {
      if constexpr(!k_Byte)
      {
        if(!m_Cuts.empty())
        {
          return index <= m_Cuts.size() && value >= m_Cuts[index - 1];
        }
      }
      const auto cut = cutoff(index);
      return cut.has_value() && value >= *cut;
    };
    const float64 estimate = distance(value) * m_Factor;
    if(estimate >= 0 && estimate < static_cast<float64>(m_Count))
    {
      const usize bin = static_cast<usize>(estimate);
      if(bin != 0 && !reaches(bin))
      {
        if(bin == 1 || reaches(bin - 1))
        {
          return bin - 1;
        }
      }
      else if(bin + 1 == m_Count || !reaches(bin + 1))
      {
        return bin;
      }
      else if(bin + 2 == m_Count || !reaches(bin + 2))
      {
        return bin + 1;
      }
    }
    usize lower = 0;
    usize upper = m_Count;
    while(upper - lower > 1)
    {
      const usize middle = lower + (upper - lower) / 2;
      if(reaches(middle))
      {
        lower = middle;
      }
      else
      {
        upper = middle;
      }
    }
    return lower;
  }

  friend Result<PreparedBins<T>> Prepare<T>(const BinDefinition& definition, usize budgetBytes, const std::atomic_bool& cancel);
  BinDefinition m_Definition;
  std::vector<CutType> m_Cuts;
  usize m_Count = 0;
  T m_First = {};
  T m_Last = {};
  bool m_ExactLower = false;
  bool m_ExactUpper = false;
  float64 m_Scale = 1;
  float64 m_Origin = 0;
  float64 m_Factor = 0;
  bool m_NativeOffset = false;

  float64 distance(T value) const
  {
    if constexpr(std::is_integral_v<T>)
    {
      if(m_NativeOffset)
      {
        return static_cast<float64>(static_cast<uint64>(value) - static_cast<uint64>(m_First));
      }
    }
    return static_cast<float64>(value) * m_Scale - m_Origin;
  }

  std::optional<T> cutoff(usize index) const;
  bool initialize(const BinDefinition& definition);
};

namespace detail
{
// Select the nearest native candidate without converting an out-of-domain float to an integer.
// A directed one-step adjustment below then gives the actual inclusive bound.
template <typename T>
std::optional<T> Limit(const EndpointType& endpoint, bool lower, bool exclusive, bool& exact)
{
  constexpr T k_Min = std::numeric_limits<T>::lowest();
  constexpr T k_Max = std::numeric_limits<T>::max();
  T candidate = {};
  if(Compare(endpoint, Widen(k_Min)) < 0)
  {
    candidate = k_Min;
  }
  else if(Compare(endpoint, Widen(k_Max)) > 0)
  {
    candidate = k_Max;
  }
  else
  {
    candidate = std::visit([](auto value) { return static_cast<T>(value); }, endpoint);
  }
  const int32 order = Compare(Widen(candidate), endpoint);
  exact = order == 0 && !exclusive;
  if((lower && order < 0) || (!lower && (order > 0 || (exclusive && order == 0))))
  {
    const T target = lower ? k_Max : k_Min;
    if(candidate == target)
    {
      return std::nullopt;
    }
    if constexpr(std::is_integral_v<T>)
    {
      return static_cast<T>(lower ? candidate + 1 : candidate - 1);
    }
    else
    {
      return std::nextafter(candidate, target);
    }
  }
  return candidate;
}
} // namespace detail

template <typename T>
bool PreparedBins<T>::initialize(const BinDefinition& definition)
{
  if(definition.size() == 0 || definition.range().empty)
  {
    return false;
  }
  const auto& range = definition.range();
  const auto first = detail::Limit<T>(range.lower, true, false, m_ExactLower);
  const auto last = detail::Limit<T>(range.upper, false, range.origin == RangeOrigin::Custom, m_ExactUpper);
  if(!first || !last || *last < *first)
  {
    return false;
  }
  m_First = *first;
  m_Last = *last;
  m_Count = definition.size();
  m_Definition = definition;
  const float64 lower = definition.edge(0);
  const float64 upper = definition.edge(m_Count);
  m_Scale = lower < 0 && upper >= std::numeric_limits<float64>::max() + lower ? 0.5 : 1.0;
  m_Origin = lower * m_Scale;
  m_NativeOffset = std::is_integral_v<T> && m_ExactLower && m_ExactUpper;
  const float64 span = m_NativeOffset ? distance(m_Last) : upper * m_Scale - m_Origin;
  if(span > static_cast<float64>(m_Count) / std::numeric_limits<float64>::max())
  {
    m_Factor = static_cast<float64>(m_Count) / span;
  }
  return true;
}

template <typename T>
std::optional<T> PreparedBins<T>::cutoff(usize index) const
{
  const auto& edges = m_Definition.m_Data->edges;
  const float64 edge = edges.empty() ? m_Definition.edge(index) : edges[index];
  if constexpr(std::is_integral_v<T>)
  {
    // No native value reaches an edge at or above 2^digits unless the exact
    // boundary rounded up to that power of two. Avoid casting the power itself.
    const float64 limit = std::ldexp(1.0, std::numeric_limits<T>::digits);
    int16 correction = 0;
    if constexpr(sizeof(T) == sizeof(uint64))
    {
      if(std::abs(edge) >= 0x1p53)
      {
        correction = m_Definition.correction(index);
      }
    }
    const float64 rounded = std::ceil(edge);
    if(rounded >= limit)
    {
      if(edge == limit && correction < 0)
      {
        return static_cast<T>(std::numeric_limits<T>::max() + (correction + 1));
      }
      return std::nullopt;
    }
    constexpr T k_Min = std::numeric_limits<T>::lowest();
    if(edge <= static_cast<float64>(k_Min))
    {
      if(edge == static_cast<float64>(k_Min) && correction > 0)
      {
        return static_cast<T>(k_Min + correction);
      }
      return k_Min;
    }
    return static_cast<T>(static_cast<T>(rounded) + correction);
  }
  else if constexpr(std::is_same_v<T, float32>)
  {
    if(edge > std::numeric_limits<T>::max())
    {
      return std::nullopt;
    }
    if(edge < std::numeric_limits<T>::lowest())
    {
      return std::numeric_limits<T>::lowest();
    }
    const T rounded = static_cast<T>(edge);
    return rounded < edge ? std::nextafter(rounded, std::numeric_limits<T>::max()) : rounded;
  }
  else
  {
    return edge;
  }
}

template <typename T>
Result<PreparedBins<T>> Prepare(const BinDefinition& definition, usize budgetBytes, const std::atomic_bool& cancel)
{
  PreparedBins<T> bins;
  if(cancel || !bins.initialize(definition))
  {
    return {};
  }
  if constexpr(PreparedBins<T>::k_Byte)
  {
    constexpr usize k_Patterns = 256;
    if(budgetBytes >= k_Patterns * sizeof(int32))
    {
      try
      {
        bins.m_Cuts.reserve(k_Patterns);
      } catch(const std::bad_alloc&)
      {
        return {std::move(bins)};
      }
      for(usize i = 0; i < k_Patterns; ++i)
      {
        const auto index = bins.locate(static_cast<T>(i));
        bins.m_Cuts.push_back(index ? static_cast<int32>(*index) : -1);
      }
    }
  }
  else if constexpr(!std::is_same_v<T, float64> && !std::is_same_v<T, bool>)
  {
    const usize entries = bins.m_Count - 1;
    if(entries <= budgetBytes / sizeof(T) && entries <= bins.m_Cuts.max_size())
    {
      try
      {
        bins.m_Cuts.reserve(entries);
      } catch(const std::bad_alloc&)
      {
        // The shared definition retains all cuts needed by the compact classifier.
        return {std::move(bins)};
      }
      for(usize i = 1; i <= entries; ++i)
      {
        if(i % 4096 == 0 && cancel)
        {
          return {};
        }
        const auto cut = bins.cutoff(i);
        if(!cut)
        {
          break;
        }
        bins.m_Cuts.push_back(*cut);
      }
    }
  }
  if(cancel)
  {
    return {};
  }
  return {std::move(bins)};
}
} // namespace nx::core::histogram
