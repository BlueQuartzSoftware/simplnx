#include "ArrayComparisonRecordingStore.hpp"

#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <cmath>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

using namespace nx::core;

namespace
{
using unit_test::array_comparison::RecordingStore;
using ReadRangesType = std::vector<std::pair<usize, usize>>;

template <typename T>
struct ComponentArrays
{
  DataStructure data;
  std::shared_ptr<RecordingStore<T>> expected_store;
  std::shared_ptr<RecordingStore<T>> actual_store;
  DataArray<T>* expected;
  DataArray<T>* actual;

  ComponentArrays(usize tuples, usize components)
  : expected_store(std::make_shared<RecordingStore<T>>(ShapeType{tuples}, ShapeType{components}, T{}))
  , actual_store(std::make_shared<RecordingStore<T>>(ShapeType{tuples}, ShapeType{components}, T{}))
  , expected(DataArray<T>::Create(data, "Expected", expected_store))
  , actual(DataArray<T>::Create(data, "Actual", actual_store))
  {
    REQUIRE(expected != nullptr);
    REQUIRE(actual != nullptr);
  }

  Result<> compare(usize startTuple, usize component) const
  {
    return unit_test::EvaluateNumericArrays(*expected, *actual, GetDataType<T>(), startTuple, component);
  }
};
} // namespace

TEST_CASE("Numeric component comparison bounds reads when a tuple exceeds 40000 elements", "[simplnx][NumericComponentComparison]")
{
  ComponentArrays<uint64> arrays(4, 40001);
  constexpr uint64 k_MaxValue = std::numeric_limits<uint64>::max();
  // The first tuple and every other component are outside the requested selection.
  arrays.actual_store->fill(1);
  for(const usize index : {80001, 120002, 160003})
  {
    arrays.expected_store->setValue(index, k_MaxValue);
    arrays.actual_store->setValue(index, k_MaxValue);
  }
  SECTION("Only the requested component is compared")
  {
    const auto result = arrays.compare(1, 40000);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }
  SECTION("Adjacent unsigned values in the last selected tuple differ")
  {
    arrays.actual_store->setValue(160003, k_MaxValue - 1);
    const auto result = arrays.compare(1, 40000);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -90074);
  }
  const ReadRangesType expectedReads = {{80001, 1}, {120002, 1}, {160003, 1}};
  CHECK(arrays.expected_store->reads == expectedReads);
  CHECK(arrays.actual_store->reads == expectedReads);
}

TEST_CASE("Numeric component comparison resumes at the selected component across a block boundary", "[simplnx][NumericComponentComparison]")
{
  ComponentArrays<int64> arrays(13337, 3);
  arrays.actual_store->setValue(2, 1);     // The selected component in skipped tuple 0.
  arrays.actual_store->setValue(6, 1);     // An unselected component inside the first read.
  arrays.actual_store->setValue(40005, 1); // An unselected component between the two reads.
  constexpr usize k_FirstSelectedIndexInSecondBlock = 40007;
  arrays.expected_store->setValue(k_FirstSelectedIndexInSecondBlock, std::numeric_limits<int64>::min());
  arrays.actual_store->setValue(k_FirstSelectedIndexInSecondBlock, std::numeric_limits<int64>::min());
  ReadRangesType expectedReads = {{5, 40000}, {40007, 4}};
  SECTION("Equal signed values")
  {
    unit_test::CompareDataArraysByComponent<int64>(*arrays.expected, *arrays.actual, 1, 2);
  }
  SECTION("Last selected element in the first block differs")
  {
    arrays.actual_store->setValue(40004, 1);
    const auto result = arrays.compare(1, 2);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -90074);
    expectedReads = {{5, 40000}};
  }
  SECTION("Opposite signed limits")
  {
    arrays.actual_store->setValue(k_FirstSelectedIndexInSecondBlock, std::numeric_limits<int64>::max());
    const auto result = arrays.compare(1, 2);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -90074);
  }
  CHECK(arrays.expected_store->reads == expectedReads);
  CHECK(arrays.actual_store->reads == expectedReads);
}

TEST_CASE("Numeric component comparison validates the selection before reading", "[simplnx][NumericComponentComparison]")
{
  ComponentArrays<int32> arrays(2, 3);
  SECTION("Start tuple equals the tuple count")
  {
    const auto result = arrays.compare(2, 0);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -90073);
  }
  SECTION("Component equals the component count")
  {
    const auto result = arrays.compare(0, 3);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -90073);
  }
  SECTION("Arrays with equal total sizes have incompatible tuple strides")
  {
    ComponentArrays<int32> other(3, 2);
    const auto result = unit_test::EvaluateNumericArrays(*arrays.expected, *other.actual, DataType::int32, 0, 1);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -90072);
    CHECK(other.actual_store->reads.empty());
  }
  CHECK(arrays.expected_store->reads.empty());
  CHECK(arrays.actual_store->reads.empty());
}

TEST_CASE("Numeric component comparison retains floating point precision and its NaN policy", "[simplnx][NumericComponentComparison]")
{
  ComponentArrays<float64> arrays(2, 3);
  constexpr float64 k_Tolerance = static_cast<float64>(unit_test::k_Epsilon);
  SECTION("An absolute difference at the inclusive tolerance matches")
  {
    arrays.actual_store->setValue(5, k_Tolerance);
    const auto result = arrays.compare(1, 2);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }
  SECTION("The next representable double exceeds the tolerance")
  {
    arrays.actual_store->setValue(5, std::nextafter(k_Tolerance, std::numeric_limits<float64>::infinity()));
    const auto result = arrays.compare(1, 2);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -90074);
  }
  SECTION("Paired NaNs in the selected component fail")
  {
    arrays.expected_store->setValue(5, std::numeric_limits<float64>::quiet_NaN());
    arrays.actual_store->setValue(5, std::numeric_limits<float64>::quiet_NaN());
    const auto result = arrays.compare(1, 2);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -90074);
  }
}
