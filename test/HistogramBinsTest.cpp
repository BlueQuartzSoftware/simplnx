#include "simplnx/Utilities/Histogram/HistogramBins.hpp"

#include "simplnx/UnitTest/HistogramFixtures.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <optional>
#include <vector>

using namespace nx::core;
using namespace nx::core::histogram;
namespace fixtures = nx::core::unit_test::histogram;

namespace
{
const std::atomic_bool k_Run = false;
constexpr usize k_Full = std::numeric_limits<usize>::max();

template <typename T, usize N>
histogram::Range Automatic(const std::array<T, N>& samples)
{
  histogram::Extent extent;
  for(T value : samples)
  {
    extent.observe(value);
  }
  return histogram::Range::Automatic(extent);
}

template <typename T, usize N>
BinDefinition CheckBins(const std::array<T, N>& samples, const histogram::Range& range, int32 count, const std::array<int32, N>& expected, std::optional<usize> preparedBytes = std::nullopt)
{
  const auto definition = MakeBins(range, count, k_Run);
  SIMPLNX_RESULT_REQUIRE_VALID(definition);
  for(const usize budget : {usize{0}, k_Full})
  {
    CAPTURE(budget);
    const auto prepared = Prepare<T>(definition.value(), budget, k_Run);
    SIMPLNX_RESULT_REQUIRE_VALID(prepared);
    if(budget == 0)
    {
      CHECK(prepared.value().storageBytes() == 0);
    }
    else if(preparedBytes)
    {
      CHECK(prepared.value().storageBytes() == *preparedBytes);
    }
    for(usize i = 0; i < N; ++i)
    {
      CAPTURE(i, samples[i]);
      const auto index = prepared.value().classify(samples[i]);
      if(expected[i] < 0)
      {
        CHECK_FALSE(index.has_value());
      }
      else
      {
        CHECK(index == static_cast<usize>(expected[i]));
      }
    }
  }
  return definition.value();
}

template <usize N>
void CheckEdges(const BinDefinition& definition, const std::array<float64, N>& expected)
{
  REQUIRE(definition.size() + 1 == N);
  for(usize i = 0; i < N; ++i)
  {
    CAPTURE(i);
    CHECK(definition.edge(i) == expected[i]);
    if(i + 1 < N)
    {
      CHECK(definition.pair(i) == std::pair{expected[i], expected[i + 1]});
    }
  }
}
} // namespace

TEST_CASE("simplnx::HistogramBins - stored decimal boundaries start the next bin", "[simplnx][HistogramBins]")
{
  using namespace fixtures;
  const auto definition = MakeBins(histogram::Range::Custom(0, 1), 10, k_Run);
  SIMPLNX_RESULT_REQUIRE_VALID(definition);
  const auto prepared = Prepare<float64>(definition.value(), k_Full, k_Run);
  SIMPLNX_RESULT_REQUIRE_VALID(prepared);
  std::array<uint64, 10> counts = {};
  for(usize i = 0; i < k_Tenths.size(); ++i)
  {
    const usize bin = prepared.value().classify(k_Tenths[i]).value_or(counts.size());
    REQUIRE(bin == k_TenthIndices[i]);
    ++counts.at(bin);
  }
  CHECK(counts == k_TenthCounts);
  CHECK(FirstMaximum(counts) == std::array<uint64, 2>{3, 3});
  CHECK(definition.value().pair(3) == std::pair{k_TenthModes[0], k_TenthModes[1]});
  CHECK(definition.value().pair(6) == std::pair{k_TenthModes[2], k_TenthModes[3]});
}

TEST_CASE("simplnx::HistogramBins - native extrema, byte lookup and custom exclusion", "[simplnx][HistogramBins]")
{
  using namespace fixtures;
  const auto definition = MakeBins(Automatic(k_Bytes), 2, k_Run);
  SIMPLNX_RESULT_REQUIRE_VALID(definition);
  CHECK(definition.value().pair(0) == std::pair{k_BytePairs[0], k_BytePairs[1]});
  CHECK(definition.value().pair(1) == std::pair{k_BytePairs[2], k_BytePairs[3]});
  CheckBins(k_Bytes, Automatic(k_Bytes), 2, {0, 0, 1, 1});
  const std::array<int8, 4> signedBytes = {-128, -1, 0, 127};
  CheckBins(signedBytes, Automatic(signedBytes), 2, {0, 0, 1, 1});
  const std::array<uint16, 4> words = {0, 32767, 32768, 65535};
  CheckBins(words, Automatic(words), 2, {0, 0, 1, 1}, sizeof(uint16));
  CheckBins(k_FineBytes, histogram::Range::Custom(0, 10), 1000, {900, -1});
  CheckBins(std::array<int8, 3>{-1, 9, 10}, histogram::Range::Custom(0, 10), 1000, {-1, 900, -1});
  CheckBins(k_CroppedBytes, histogram::Range::Custom(200, 250), 2, {-1, 0, 1, -1});
  CheckBins(k_Bytes, histogram::Range::Custom(-1000, 1000), 2, {1, 1, 1, 1});
  CheckBins(k_Bytes, histogram::Range::Custom(256, 257), 2, {-1, -1, -1, -1});
  CheckBins(k_Bytes, histogram::Range::Custom(-2, -1), 2, {-1, -1, -1, -1});
  // A fractional edge can be inside the conversion interval even though its ceiling is not.
  CheckBins(std::array<int8, 3>{0, 1, 127}, histogram::Range::Custom(0, 255), 2, {0, 0, 0});
  CheckBins(std::array<uint8, 1>{255}, histogram::Range::Custom(0, 256), 1000, {996});
}

TEST_CASE("simplnx::HistogramBins - constant ranges compare native limits", "[simplnx][HistogramBins]")
{
  nx::core::histogram::Extent extent;
  CHECK_FALSE(nx::core::histogram::Range::Automatic(extent).isConstant());
  extent.observe(fixtures::k_Nan);
  CHECK_FALSE(nx::core::histogram::Range::SharedAutomatic(extent).isConstant());
  extent.observe(int64{7});
  extent.observe(uint64{7});
  extent.observe(7.0);
  CHECK(nx::core::histogram::Range::SharedAutomatic(extent).isConstant());
  CHECK_FALSE(Automatic(fixtures::k_Adjacent).isConstant());
  CHECK_FALSE(nx::core::histogram::Range::Custom(0, 1).isConstant());
}

TEST_CASE("simplnx::HistogramBins - finite selection and constant populations", "[simplnx][HistogramBins]")
{
  using namespace fixtures;
  CheckEdges(CheckBins(k_NanFirst, Automatic(k_NanFirst), 2, {-1, 0, 1, 1, -1, -1}), k_FiniteEdges);
  CheckEdges(CheckBins(k_NanSecond, Automatic(k_NanSecond), 2, {0, -1, 1, 1}), k_FiniteEdges);
  CheckBins(k_LargeFloats, Automatic(k_LargeFloats), 2, {0, 1, 1});
  CheckEdges(CheckBins(k_LargeConstant, Automatic(k_LargeConstant), 2, {0, 0}), k_LargeConstantEdges);
  const std::array<float32, 3> negative = {-3, -2, -1};
  CheckBins(negative, Automatic(negative), 2, {0, 1, 1});
  histogram::Extent extent;
  CHECK_FALSE(extent.selected());
  extent.observe(k_Nan);
  extent.observe(k_Inf);
  CHECK(extent.selected());
  CHECK_FALSE(extent.hasFinite());
  const auto empty = MakeBins(histogram::Range::Automatic(extent), 4, k_Run);
  SIMPLNX_RESULT_REQUIRE_VALID(empty);
  for(usize i = 0; i <= 4; ++i)
  {
    CHECK(std::isnan(empty.value().edge(i)));
  }
  const std::array<float32, 5> constant = {6, 6, k_Nan, k_Inf, -k_Inf};
  CheckBins(constant, histogram::Range::Automatic(extent), 4, {-1, -1, -1, -1, -1});
  CheckBins(constant, Automatic(constant), 4, {0, 0, -1, -1, -1});
  CheckBins(constant, histogram::Range::Custom(0, 8), 4, {3, 3, -1, -1, -1});
  const auto point = MakeBins(Automatic(constant), 4, k_Run);
  SIMPLNX_RESULT_REQUIRE_VALID(point);
  for(usize i = 0; i < 4; ++i)
  {
    CHECK(point.value().pair(i) == std::pair{6.0, 6.0});
  }
}

TEST_CASE("simplnx::HistogramBins - one rounding of exact weighted endpoints", "[simplnx][HistogramBins]")
{
  using namespace fixtures;
  CheckBins(k_Sevens, Automatic(k_Sevens), 25, {0, 7, 7, 24});
  CheckBins(k_Sevens, histogram::Range::Custom(0, 25), 25, {0, 7, 7, -1});
  for(const float64 offset : {0.0, -12.0, 1.0e15})
  {
    const auto bins = MakeBins(histogram::Range::Custom(offset, offset + 25), 25, k_Run);
    SIMPLNX_RESULT_REQUIRE_VALID(bins);
    for(usize i = 0; i <= 25; ++i)
    {
      CHECK(bins.value().edge(i) == offset + static_cast<float64>(i));
    }
  }
  CheckBins(k_Overflow, Automatic(k_Overflow), 4, {0, 2, 2, 3});
  CheckBins(k_Overflow, histogram::Range::Custom(k_Low, k_High), 4, {0, 2, 2, -1});
  const auto bins = MakeBins(Automatic(k_Overflow), 4, k_Run);
  SIMPLNX_RESULT_REQUIRE_VALID(bins);
  CHECK(bins.value().pair(2) == std::pair{k_OverflowMode[0], k_OverflowMode[1]});
  CheckBins(k_Fractional, histogram::Range::Custom(-0.5, 2.5), 2, {-1, 0, 1, 1, -1});
  CheckBins(std::array<int32, 6>{-1, -1, 0, 1, 2, 2}, histogram::Range::Custom(0, 2), 2, {-1, -1, 0, 1, -1, -1});
}

TEST_CASE("simplnx::HistogramBins - wide integer cutoffs preserve adjacent samples", "[simplnx][HistogramBins]")
{
  using namespace fixtures;
  CheckBins(k_Rounded, Automatic(k_Rounded), 16, {0, 1, 15});
  CheckEdges(CheckBins(k_Adjacent, Automatic(k_Adjacent), 3, {0, 1, 2, 2}), k_AdjacentEdges);
  constexpr uint64 k_Half = uint64{1} << 63;
  CheckBins(std::array<uint64, 4>{0, k_Half - 1, k_Half, k_Max}, histogram::Range::Custom(0, 0x1p64), 2, {0, 0, 1, 1});
  constexpr int64 k_Step = int64{1} << 53;
  constexpr int64 k_Min = std::numeric_limits<int64>::min();
  constexpr int64 k_Top = std::numeric_limits<int64>::max();
  const std::array<int64, 4> extremes = {k_Min, -1, 0, k_Top};
  CheckBins(extremes, Automatic(extremes), 2, {0, 0, 1, 1});
  CheckBins(extremes, histogram::Range::Custom(-0x1p63, 0x1p63), 2, {0, 0, 1, 1});
  // Both midpoints round to a magnitude of 2^53. Native cutoffs still move by one.
  CheckBins(std::array<int64, 3>{k_Step, k_Step + 1, k_Step + 2}, histogram::Range::Custom(2, 0x1p54), 2, {0, 1, 1});
  CheckBins(std::array<int64, 3>{-k_Step - 2, -k_Step - 1, -k_Step}, histogram::Range::Custom(-0x1p54, -2), 2, {0, 1, 1});
  CheckBins(std::array<int64, 3>{k_Min, k_Min + 1, k_Min + 2}, Automatic(std::array<int64, 2>{k_Min, k_Min + 3}), 3, {0, 1, 2});
}

TEST_CASE("simplnx::HistogramBins - shared automatic limits and CDF", "[simplnx][HistogramBins]")
{
  histogram::Extent first;
  first.observe(int64{0});
  first.observe(int64{1});
  histogram::Extent last;
  last.observe(uint64{2});
  first.merge(last);
  first.merge(histogram::Extent{});
  const auto shared = histogram::Range::SharedAutomatic(first);
  CheckBins(std::array<int64, 2>{0, 1}, shared, 2, {0, 1});
  CheckBins(std::array<uint64, 1>{2}, shared, 2, {1});
  CheckBins(std::array<float64, 3>{0, 1, 2}, shared, 2, {0, 1, 1});
  CheckBins(std::array<uint64, 1>{2}, histogram::Range::Custom(0, 2), 2, {-1});
  CheckBins(std::array<uint64, 1>{2}, histogram::Range::Display(0, 2), 2, {1});
  last.observe(2.0);
  CheckBins(std::array<int32, 3>{1, 2, 3}, histogram::Range::SharedAutomatic(last), 2, {-1, 0, -1});

  histogram::Extent mixed;
  mixed.observe(fixtures::k_Max);
  mixed.observe(0x1p64);
  mixed.observe(int64{-1});
  const auto wide = histogram::Range::SharedAutomatic(mixed);
  CheckBins(std::array<float64, 2>{-1, 0x1p64}, wide, 2, {0, 1});
  CheckBins(std::array<uint64, 2>{(uint64{1} << 63) - 1, uint64{1} << 63}, wide, 2, {0, 1});
  const std::array<uint64, 2> counts = {1, 1};
  const auto cdf = NormalizedCdf(counts);
  SIMPLNX_RESULT_REQUIRE_VALID(cdf);
  CHECK(cdf.value() == std::vector<float64>{0.5, 1});
  const std::array<uint64, 2> zeros = {0, 0};
  const auto empty = NormalizedCdf(zeros);
  SIMPLNX_RESULT_REQUIRE_VALID(empty);
  CHECK(empty.value() == std::vector<float64>{0, 0});
  CHECK(FirstMaximum(zeros) == zeros);
  const std::array<uint64, 2> overflow = {fixtures::k_Max, 1};
  const auto invalid = NormalizedCdf(overflow);
  SIMPLNX_RESULT_REQUIRE_INVALID(invalid);
}

TEST_CASE("simplnx::HistogramBins - repeated subnormal boundaries and signed zeros", "[simplnx][HistogramBins]")
{
  using namespace fixtures;
  const std::array<float64, 3> tiny = {k_Unit, 2 * k_Unit, 2 * k_Unit};
  const auto custom = histogram::Range::Custom(0, 3 * k_Unit);
  CheckBins(tiny, custom, 2, {0, 1, 1});
  const auto bins = MakeBins(custom, 2, k_Run);
  SIMPLNX_RESULT_REQUIRE_VALID(bins);
  CHECK(bins.value().pair(1) == std::pair{2 * k_Unit, 3 * k_Unit});
  CheckEdges(CheckBins(k_Repeated, Automatic(k_Repeated), 4, {0, 0, 2, 3}), k_RepeatedEdges);
  CheckBins(k_Repeated, Automatic(k_Repeated), 1, {0, 0, 0, 0});
}

TEST_CASE("simplnx::HistogramBins - exact small rational reference", "[simplnx][HistogramBins]")
{
  // Generate exact integer numerators below 2^53, then round once by division.
  // Count crossed boundaries directly instead of estimating a bin from the sample.
  for(int32 count = 1; count <= 33; ++count)
  {
    const auto bins = MakeBins(histogram::Range::Custom(-3, 4), count, k_Run);
    SIMPLNX_RESULT_REQUIRE_VALID(bins);
    const auto prepared = Prepare<float64>(bins.value(), k_Full, k_Run);
    SIMPLNX_RESULT_REQUIRE_VALID(prepared);
    for(int32 i = 1; i < count; ++i)
    {
      const float64 edge = static_cast<float64>(7 * i - 3 * count) / count;
      REQUIRE(bins.value().edge(static_cast<usize>(i)) == edge);
      CHECK(prepared.value().classify(std::nextafter(edge, -4.0)) == static_cast<usize>(i - 1));
      CHECK(prepared.value().classify(edge) == static_cast<usize>(i));
      CHECK(prepared.value().classify(std::nextafter(edge, 5.0)) == static_cast<usize>(i));
    }
  }
}

TEST_CASE("simplnx::HistogramBins - invalid geometry, cancellation and maximum bin count", "[simplnx][HistogramBins]")
{
  const auto custom = histogram::Range::Custom(0, 1);
  const auto zero = MakeBins(custom, 0, k_Run);
  SIMPLNX_RESULT_REQUIRE_INVALID(zero);
  const auto equal = MakeBins(histogram::Range::Custom(1, 1), 2, k_Run);
  SIMPLNX_RESULT_REQUIRE_INVALID(equal);
  const auto infinite = MakeBins(histogram::Range::Custom(0, std::numeric_limits<float64>::infinity()), 2, k_Run);
  SIMPLNX_RESULT_REQUIRE_INVALID(infinite);
  constexpr int32 k_Count = std::numeric_limits<int32>::max();
  const auto insufficient = MakeBins(custom, k_Count, k_Run, 1024);
  SIMPLNX_RESULT_REQUIRE_INVALID(insufficient);
  const auto indexed = MakeIndexedBins(custom, k_Count);
  SIMPLNX_RESULT_REQUIRE_VALID(indexed);
  CHECK(indexed.value().edge(k_Count - 1) == static_cast<float64>(k_Count - 1) / k_Count);
  const auto prepared = Prepare<float64>(indexed.value(), 0, k_Run);
  SIMPLNX_RESULT_REQUIRE_VALID(prepared);
  CHECK(prepared.value().classify(0.5) == static_cast<usize>(k_Count / 2));
  const std::atomic_bool cancel = true;
  const auto stopped = MakeBins(custom, k_Count, cancel);
  SIMPLNX_RESULT_REQUIRE_VALID(stopped);
  CHECK(stopped.value().size() == 0);
  const auto discarded = Prepare<float64>(indexed.value(), 0, cancel);
  SIMPLNX_RESULT_REQUIRE_VALID(discarded);
  CHECK_FALSE(discarded.value().classify(0.5).has_value());
}

TEST_CASE("simplnx::HistogramBins - byte budgets and plan lifetime", "[simplnx][HistogramBins]")
{
  // Four bins per native integer. Check every pattern against the literal linear mapping.
  auto bins = MakeBins(histogram::Range::Custom(-128, 128), 1024, k_Run);
  SIMPLNX_RESULT_REQUIRE_VALID(bins);
  CHECK(bins.value().storageBytes() == 1025 * sizeof(float64));
  const auto compact = Prepare<int8>(bins.value(), 0, k_Run);
  SIMPLNX_RESULT_REQUIRE_VALID(compact);
  CHECK(compact.value().storageBytes() == 0);
  const auto table = Prepare<int8>(bins.value(), 1024, k_Run);
  SIMPLNX_RESULT_REQUIRE_VALID(table);
  CHECK(table.value().storageBytes() == 256 * sizeof(int32));
  bins.value() = {};
  for(int32 i = -128; i < 128; ++i)
  {
    const int32 offset = i + 128;
    const usize expected = static_cast<usize>(offset) * 4;
    CHECK(table.value().classify(static_cast<int8>(i)) == expected);
    CHECK(compact.value().classify(static_cast<int8>(i)) == expected);
  }
}

TEST_CASE("simplnx::HistogramBins - native endpoint precedence in a mixed union", "[simplnx][HistogramBins]")
{
  // The UInt64 maximum and its successor have the same binary64 representation.
  // The range is nonconstant and includes only one sample of each source type.
  histogram::Extent integer;
  integer.observe(fixtures::k_Max);
  histogram::Extent floating;
  floating.observe(0x1p64);
  histogram::Extent reverse = floating;
  reverse.merge(integer);
  integer.merge(floating);
  for(const auto& extent : {integer, reverse})
  {
    const auto range = histogram::Range::SharedAutomatic(extent);
    CheckBins(std::array<uint64, 2>{fixtures::k_Max - 1, fixtures::k_Max}, range, 4, {-1, 0});
    CheckBins(std::array<float64, 2>{std::nextafter(0x1p64, 0.0), 0x1p64}, range, 4, {-1, 3});
  }
  // Adjacent Float32 values straddle the exact binary64 edge.
  const auto above = std::nextafter(0.3F, 1.0F);
  const auto below = std::nextafter(0.3F, 0.0F);
  CheckBins(std::array<float32, 3>{below, 0.3F, above}, histogram::Range::Custom(0, 1), 10, {2, 3, 3});
  CheckBins(std::array<float32, 3>{-above, -0.3F, -below}, histogram::Range::Custom(-1, 0), 10, {6, 6, 7});
}
