#include "simplnx/Utilities/Math/StatisticsCalculations.hpp"

#include <catch2/catch.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

using namespace nx::core;
using statistics_calculations::CalculateBin;
using statistics_calculations::HistogramBinPolicy;

TEST_CASE("simplnx::StatisticsCalculations: Median preserves the middle pair", "[simplnx][StatisticsCalculations]")
{
  using statistics_calculations::FindMedian;
  // Issue #1874. The signed endpoints sum to -1, but converting them to Float64 first loses that difference.
  CHECK(FindMedian(std::vector<int64>{std::numeric_limits<int64>::max(), std::numeric_limits<int64>::lowest()}) == -0.5F);
  CHECK(FindMedian(std::vector<int64>{-6, -5}) == -5.5F);
  CHECK(FindMedian(std::vector<uint64>{std::numeric_limits<uint64>::max(), std::numeric_limits<uint64>::max()}) == 0x1p64F);
  CHECK(FindMedian(std::vector<float32>{2.0e38F, 3.0e38F}) == Approx(2.5e38F));
  CHECK(FindMedian(std::vector<float64>{-std::numeric_limits<float64>::max(), std::numeric_limits<float64>::max()}) == 0.0F);
  CHECK(FindMedian(std::vector<float64>{std::numeric_limits<float64>::max()}) == std::numeric_limits<float32>::infinity());
  CHECK(FindMedian(std::vector<bool>{false, true}) == 0.5F);
}

TEST_CASE("simplnx::StatisticsCalculations: Median preserves native integer precision", "[simplnx][StatisticsCalculations]")
{
  using statistics_calculations::FindMedian;
  // These native types can be distinct from the simplnx aliases even when both are 64 bits wide.
  if constexpr(std::numeric_limits<long long>::digits == 63)
  {
    CHECK(FindMedian(std::vector<long long>{std::numeric_limits<long long>::lowest(), std::numeric_limits<long long>::max()}) == -0.5F);
    CHECK(FindMedian(std::vector<long long>{(1LL << 62) + (1LL << 38) + 1}) == 0x1.000002p62F);
  }
  if constexpr(std::numeric_limits<unsigned long long>::digits == 64)
  {
    CHECK(FindMedian(std::vector<unsigned long long>{(1ULL << 63) + (1ULL << 39) + 1}) == 0x1.000002p63F);
  }
}

TEST_CASE("simplnx::StatisticsCalculations: Median preserves extended floating-point precision", "[simplnx][StatisticsCalculations]")
{
  using statistics_calculations::FindMedian;
  // A platform needs at least 64 significand bits to distinguish 2^63 from 2^63 + 1.
  if constexpr(std::numeric_limits<long double>::digits >= 64)
  {
    CHECK(FindMedian(std::vector<long double>{-0x1p63L, 0x1p63L + 1.0L}) == 0.5F);
  }
  // The last representable value below the Float32 overflow midpoint must stay finite.
  constexpr auto k_OverflowMidpoint = 0x1.ffffffp127L;
  CHECK(FindMedian(std::vector<long double>{std::nextafter(k_OverflowMidpoint, 0.0L)}) == std::numeric_limits<float32>::max());
  CHECK(FindMedian(std::vector<long double>{k_OverflowMidpoint}) == std::numeric_limits<float32>::infinity());
}

TEST_CASE("simplnx::StatisticsCalculations: Round 64-bit medians once at Float32 boundaries", "[simplnx][StatisticsCalculations]")
{
  using statistics_calculations::MedianFromMiddleValues;
  // The first two Float32 values starting at 2^62 are 2^39 apart. A half unit decides which is nearer.
  constexpr int64 k_Tie = (int64{1} << 62) + (int64{1} << 38);
  constexpr float32 k_Low = 0x1p62F;
  constexpr float32 k_High = 0x1.000002p62F;
  CHECK(MedianFromMiddleValues(k_Tie - 1, k_Tie) == k_Low);
  CHECK(MedianFromMiddleValues(k_Tie - 1, k_Tie + 1) == k_Low);
  CHECK(MedianFromMiddleValues(k_Tie, k_Tie + 1) == k_High);
  CHECK(MedianFromMiddleValues(-k_Tie - 1, -k_Tie) == -k_High);
  CHECK(MedianFromMiddleValues(int64{-1}, k_Tie + 2) == k_High / 2);
  // The unsigned sum also exceeds the range of the input type.
  constexpr uint64 k_UnsignedTie = (uint64{1} << 63) + (uint64{1} << 39);
  CHECK(MedianFromMiddleValues(k_UnsignedTie, k_UnsignedTie + 1) == 0x1.000002p63F);
  CHECK(MedianFromMiddleValues(k_UnsignedTie - 1, k_UnsignedTie) == 0x1p63F);
}

TEST_CASE("simplnx::StatisticsCalculations: Odd median index above the Float32 precision limit", "[simplnx][StatisticsCalculations]")
{
  // The middle element is the last zero. Dividing 16,777,219 by 2.0F selects the first one instead.
  std::vector<uint8> values(16777219, 1);
  std::fill_n(values.begin(), 8388610, uint8{0});
  CHECK(statistics_calculations::FindMedian(values) == 0.0F);
}

TEMPLATE_TEST_CASE("simplnx::StatisticsCalculations: Classifier policies preserve types and values", "[simplnx][StatisticsCalculations]", bool, int8, uint8, int16, uint16, int32, uint32, int64,
                   uint64, float32, float64)
{
  using ValueType = TestType;
  using RawResultType = std::conditional_t<std::is_same_v<ValueType, bool>, uint8, ValueType>;
  static_assert(std::is_same_v<decltype(CalculateBin(ValueType{1}, ValueType{0}, 1.0F)), RawResultType>);
  static_assert(std::is_same_v<decltype(CalculateBin<HistogramBinPolicy::LegacyInt32>(ValueType{1}, ValueType{0}, 1.0F)), int32>);
  // floor((1 - 0) / 1) = 1 for every supported type and both policies.
  CHECK(CalculateBin(ValueType{1}, ValueType{0}, 1.0F) == RawResultType{1});
  CHECK(CalculateBin<HistogramBinPolicy::LegacyInt32>(ValueType{1}, ValueType{0}, 1.0F) == int32{1});
}

TEST_CASE("simplnx::StatisticsCalculations: Preserve signed classifier conversion sequences", "[simplnx][StatisticsCalculations]")
{
  // int8 subtraction promotes to int: 100 - (-100) = 200, then 200 / 2 = 100.
  CHECK(CalculateBin(int8{100}, int8{-100}, 2.0F) == int8{100});
  // Legacy fallback converts the quotient directly to int32: 200/1 and 60000/1.
  CHECK(CalculateBin<HistogramBinPolicy::LegacyInt32>(int8{100}, int8{-100}, 1.0F) == int32{200});
  CHECK(CalculateBin<HistogramBinPolicy::LegacyInt32>(int16{30000}, int16{-30000}, 1.0F) == int32{60000});
  // Float32 subtraction gives 3500000000; floor(3500000000 / 1e9) = 3.
  CHECK(CalculateBin<HistogramBinPolicy::LegacyInt32>(int32{1500000000}, int32{-2000000000}, 1.0E9F) == int32{3});
}

TEMPLATE_TEST_CASE("simplnx::StatisticsCalculations: Modal lookup uses stored pairs", "[simplnx][StatisticsCalculations]", (std::integral_constant<HistogramBinPolicy, HistogramBinPolicy::Raw>),
                   (std::integral_constant<HistogramBinPolicy, HistogramBinPolicy::LegacyInt32>))
{
  constexpr auto k_Policy = TestType::value;
  const std::array<int32, 4> ranges = {1, 3, 3, 6};
  const nonstd::span<const int32> rangeSpan(ranges.data(), ranges.size());
  // floor((mode-1)/2.5): modes 1,3 -> bin 0; mode 5 -> bin 1; modes 0,7 -> -1,2.
  CHECK(statistics_calculations::FindModalBinRange<k_Policy>(int32{1}, int32{1}, 2.5F, 2, rangeSpan) == std::make_pair(int32{1}, int32{3}));
  CHECK(statistics_calculations::FindModalBinRange<k_Policy>(int32{3}, int32{1}, 2.5F, 2, rangeSpan) == std::make_pair(int32{1}, int32{3}));
  CHECK(statistics_calculations::FindModalBinRange<k_Policy>(int32{5}, int32{1}, 2.5F, 2, rangeSpan) == std::make_pair(int32{3}, int32{6}));
  CHECK_FALSE(statistics_calculations::FindModalBinRange<k_Policy>(int32{0}, int32{1}, 2.5F, 2, rangeSpan).has_value());
  CHECK_FALSE(statistics_calculations::FindModalBinRange<k_Policy>(int32{7}, int32{1}, 2.5F, 2, rangeSpan).has_value());
  CHECK_FALSE(statistics_calculations::FindModalBinRange<k_Policy>(int32{1}, int32{1}, 0.0F, 2, rangeSpan).has_value());
}

TEST_CASE("simplnx::StatisticsCalculations: Floating modal lookup uses stored pairs", "[simplnx][StatisticsCalculations]")
{
  const std::array<float32, 4> ranges = {0, 0.5F, 0.5F, 1};
  const nonstd::span<const float32> rangeSpan(ranges.data(), ranges.size());
  // floor(0.25/0.5)=0 and floor(0.75/0.5)=1 select the two literal pairs.
  CHECK(statistics_calculations::FindModalBinRange(0.25F, 0.0F, 0.5F, 2, rangeSpan) == std::make_pair(0.0F, 0.5F));
  CHECK(statistics_calculations::FindModalBinRange(0.75F, 0.0F, 0.5F, 2, rangeSpan) == std::make_pair(0.5F, 1.0F));
  CHECK_FALSE(statistics_calculations::FindModalBinRange(0.25F, 0.0F, 0.0F, 2, rangeSpan).has_value());
}

TEST_CASE("simplnx::StatisticsCalculations: Large modal offsets use integer arithmetic", "[simplnx][StatisticsCalculations]")
{
  // 2*8388609=16777218 and the upper offset is 16777219, below length 16777220.
  // Float32 2*bin+1 instead rounds to 16777220. This test-only buffer is about 64 MiB.
  std::vector<float32> ranges(16777220, 0.0F);
  ranges[16777218] = -1.0F;
  ranges[16777219] = -2.0F;
  CHECK(statistics_calculations::FindModalBinRange(8388609.0F, 0.0F, 1.0F, 8388610, nonstd::span<const float32>(ranges.data(), ranges.size())) == std::make_pair(-1.0F, -2.0F));
}
