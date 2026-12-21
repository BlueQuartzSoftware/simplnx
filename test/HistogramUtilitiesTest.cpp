#include "simplnx/Utilities/HistogramUtilities.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <set>
#include <vector>

using namespace nx::core;

TEMPLATE_TEST_CASE("simplnx::HistogramUtilities: StatisticsLess orders NaN last as one value", "[simplnx][HistogramUtilities]", float32, float64)
{
  const histogram_utilities::StatisticsLess less;
  const TestType nan = std::numeric_limits<TestType>::quiet_NaN();
  const TestType infinity = std::numeric_limits<TestType>::infinity();

  // NaN follows every number, including infinity, and no NaN precedes another.
  CHECK(less(TestType{1}, nan));
  CHECK(less(infinity, nan));
  CHECK_FALSE(less(nan, TestType{1}));
  CHECK_FALSE(less(nan, -infinity));
  CHECK_FALSE(less(nan, nan));
  CHECK_FALSE(less(nan, -nan));

  // Signed zeros are equivalent, and numbers keep their usual order.
  CHECK_FALSE(less(TestType{-0.0}, TestType{0.0}));
  CHECK_FALSE(less(TestType{0.0}, TestType{-0.0}));
  CHECK(less(TestType{-2}, TestType{1}));
  CHECK_FALSE(less(TestType{1}, TestType{-2}));

  std::vector<TestType> values = {nan, TestType{3}, -nan, TestType{-1}, infinity, nan, TestType{0}};
  std::sort(values.begin(), values.end(), less);
  CHECK(values[0] == TestType{-1});
  CHECK(values[1] == TestType{0});
  CHECK(values[2] == TestType{3});
  CHECK(values[3] == infinity);
  CHECK(std::all_of(values.begin() + 4, values.end(), [](TestType value) { return std::isnan(value); }));

  const std::set<TestType, histogram_utilities::StatisticsLess> distinct(values.begin(), values.end());
  CHECK(distinct.size() == 5);
  const std::set<TestType, histogram_utilities::StatisticsLess> zeros = {TestType{-0.0}, TestType{0.0}};
  CHECK(zeros.size() == 1);
}

TEST_CASE("simplnx::HistogramUtilities: StatisticsLess keeps integer order", "[simplnx][HistogramUtilities]")
{
  const histogram_utilities::StatisticsLess less;
  CHECK(less(int32{-5}, int32{2}));
  CHECK_FALSE(less(int32{2}, int32{2}));
  CHECK(less(uint8{0}, uint8{255}));
  CHECK_FALSE(less(int64{std::numeric_limits<int64>::max()}, int64{std::numeric_limits<int64>::min()}));
}

TEST_CASE("simplnx::HistogramUtilities: bin range indices", "[simplnx][HistogramUtilities]")
{
  const usize bin = GENERATE(static_cast<usize>(std::numeric_limits<int32>::max()) - 1, static_cast<usize>(std::numeric_limits<int32>::max()));
  CAPTURE(bin);
  const usize lowerIndex = histogram_utilities::serial::BinRangeIndex(bin);
  if(bin == static_cast<usize>(std::numeric_limits<int32>::max()))
  {
    CHECK(lowerIndex == uint64{4294967294});
    CHECK(lowerIndex + 1 == uint64{4294967295});
  }
  else
  {
    CHECK(lowerIndex == uint64{4294967292});
    CHECK(lowerIndex + 1 == uint64{4294967293});
  }
}

TEST_CASE("simplnx::HistogramUtilities: paired bin ranges control", "[simplnx][HistogramUtilities]")
{
  std::array<float32, 10> ranges{};
  histogram_utilities::serial::FillBinRanges(ranges, std::pair<float32, float32>{0, 10}, 5);
  const std::array<float32, 10> expected = {0, 2, 2, 4, 4, 6, 6, 8, 8, 10};
  CHECK(ranges == expected);

  std::array<float32, 2> oneRange{};
  histogram_utilities::serial::FillBinRanges(oneRange, std::pair<float32, float32>{0, 10}, 1);
  CHECK(oneRange == std::array<float32, 2>{0, 10});
}

TEMPLATE_TEST_CASE("simplnx::HistogramUtilities: explicit and inferred histogram ranges", "[simplnx][HistogramUtilities]", float64, int32)
{
  DataStructure dataStructure;
  auto* inputPtr = DataArray<TestType>::Create(dataStructure, "Input", std::make_shared<DataStore<TestType>>(2, 0));
  auto* rangesPtr = DataArray<TestType>::Create(dataStructure, "Ranges", std::make_shared<DataStore<TestType>>(ShapeType{2}, ShapeType{2}, 0));
  auto* countsPtr = UInt64ArrayType::Create(dataStructure, "Counts", std::make_shared<DataStore<uint64>>(2, 0));
  REQUIRE(inputPtr != nullptr);
  REQUIRE(rangesPtr != nullptr);
  REQUIRE(countsPtr != nullptr);
  (*inputPtr)[0] = 2;
  (*inputPtr)[1] = 3;

  const histogram_utilities::serial::GenerateHistogramFunctor histogram;
  const std::atomic_bool shouldCancel{false};
  std::atomic<usize> overflow{0};
  SECTION("Temporary range [0, 8)")
  {
    const auto result = histogram.operator()<TestType>(inputPtr, rangesPtr, std::pair<float64, float64>{0, 8}, shouldCancel, 2, countsPtr->getDataStoreRef(), overflow);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    CHECK((*countsPtr)[0] == 2);
    CHECK((*countsPtr)[1] == 0);
  }
  SECTION("Inferred range [2, 4)")
  {
    const auto result = histogram.operator()<TestType>(inputPtr, rangesPtr, shouldCancel, 2, countsPtr->getDataStoreRef(), overflow);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    CHECK((*rangesPtr)[0] == 2);
    CHECK((*rangesPtr)[1] == 3);
    CHECK((*rangesPtr)[2] == 3);
    CHECK((*rangesPtr)[3] == 4);
    CHECK((*countsPtr)[0] == 1);
    CHECK((*countsPtr)[1] == 1);
  }
}
