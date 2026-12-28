#include "simplnx/Utilities/Math/StatisticsCalculations.hpp"

#include <catch2/catch.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

using namespace nx::core;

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

TEMPLATE_TEST_CASE("simplnx::StatisticsCalculations: Native extrema for signed and unsigned inputs", "[simplnx][StatisticsCalculations]", bool, int8, uint8, int16, uint16, int32, uint32, int64,
                   uint64, float32, float64)
{
  constexpr auto k_Min = std::numeric_limits<TestType>::lowest();
  constexpr auto k_Max = std::numeric_limits<TestType>::max();
  const std::vector<TestType> values{k_Max, TestType{}, k_Min};
  CHECK(statistics_calculations::FindMinMax(values) == std::make_pair(k_Min, k_Max));
  CHECK(statistics_calculations::FindMinMax(std::vector<TestType>{}) == std::make_pair(TestType{}, TestType{}));
}
