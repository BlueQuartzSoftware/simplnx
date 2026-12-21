#include "simplnx/Utilities/HistogramUtilities.hpp"
#include "simplnx/Utilities/Histogram/HistogramBins.hpp"

#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <array>
#include <atomic>
#include <limits>

using namespace nx::core;

TEST_CASE("simplnx::HistogramUtilities: Large bin indices select the exact boundary pair", "[simplnx][HistogramUtilities]")
{
  static_assert(histogram_utilities::serial::BinRangeIndex(8388609) == 16777218);
  constexpr int32 k_Max = std::numeric_limits<int32>::max();
  const auto bins = histogram::MakeIndexedBins(histogram::Range::Custom(0, k_Max), k_Max);
  SIMPLNX_RESULT_REQUIRE_VALID(bins);
  // A Float32 offset for 2*8388609+1 rounds to 16777220. Test both that bin and the last pair.
  CHECK(bins.value().pair(8388609) == std::make_pair(8388609.0, 8388610.0));
  CHECK(bins.value().pair(k_Max - 1) == std::make_pair(2147483646.0, 2147483647.0));
}

TEMPLATE_TEST_CASE("simplnx::HistogramUtilities: Explicit and inferred ranges select the counted pair", "[simplnx][HistogramUtilities]", float64, int32)
{
  const std::atomic_bool cancel{false};
  histogram::Extent extent;
  extent.observe(TestType{2});
  extent.observe(TestType{3});
  const bool custom = GENERATE(false, true);
  const auto range = custom ? histogram::Range::Custom(0, 8) : histogram::Range::Automatic(extent);
  auto bins = histogram::MakeBins(range, 2, cancel);
  SIMPLNX_RESULT_REQUIRE_VALID(bins);
  auto prepared = histogram::Prepare<TestType>(bins.value(), 0, cancel);
  SIMPLNX_RESULT_REQUIRE_VALID(prepared);
  CHECK(prepared.value().classify(TestType{2}) == 0);
  const auto index = prepared.value().classify(TestType{3});
  if(custom)
  {
    REQUIRE(index == 0);
    CHECK(bins.value().pair(0) == std::make_pair(0.0, 4.0));
    CHECK_FALSE(prepared.value().classify(TestType{8}).has_value());
  }
  else
  {
    REQUIRE(index == 1);
    CHECK(bins.value().pair(1) == std::make_pair(2.5, 3.0));
  }
}

TEST_CASE("simplnx::HistogramUtilities: Integer values retain fractional boundaries", "[simplnx][HistogramUtilities]")
{
  const std::atomic_bool cancel{false};
  auto bins = histogram::MakeBins(histogram::Range::Custom(1, 6), 2, cancel);
  SIMPLNX_RESULT_REQUIRE_VALID(bins);
  auto prepared = histogram::Prepare<int32>(bins.value(), 256, cancel);
  SIMPLNX_RESULT_REQUIRE_VALID(prepared);
  // The midpoint is 3.5, so mode 3 belongs to the lower pair and 5 to the upper pair.
  REQUIRE(prepared.value().classify(3) == 0);
  REQUIRE(prepared.value().classify(5) == 1);
  CHECK(bins.value().pair(0) == std::make_pair(1.0, 3.5));
  CHECK(bins.value().pair(1) == std::make_pair(3.5, 6.0));
  CHECK_FALSE(prepared.value().classify(0).has_value());
  CHECK_FALSE(prepared.value().classify(7).has_value());
}
