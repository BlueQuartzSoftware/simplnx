#include "simplnx/Utilities/HistogramUtilities.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <array>
#include <limits>
#include <vector>

using namespace nx::core;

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

TEST_CASE("simplnx::HistogramUtilities: component index bounds", "[simplnx][HistogramUtilities]")
{
  const usize componentIndex = GENERATE(usize{0}, usize{1}, usize{2}, usize{3});
  CAPTURE(componentIndex);
  // Component 0 holds 1 and 1. Component 1 holds 1 and 3.
  DataStore<int32> input(ShapeType{2}, ShapeType{2}, 1);
  input[3] = 3;
  std::vector<int32> ranges(4);
  std::vector<uint64> counts(2);
  const std::atomic_bool shouldCancel{false};
  std::atomic<usize> overflow{0};
  const auto result = histogram_utilities::serial::GenerateHistogramAtComponent(input, ranges, std::pair<int32, int32>{0, 4}, shouldCancel, 2, counts, overflow, componentIndex);
  if(componentIndex >= 2)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    CHECK(result.errors()[0].code == -23765);
    return;
  }
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  CHECK(counts == (componentIndex == 0 ? std::vector<uint64>{2, 0} : std::vector<uint64>{1, 1}));
}
