#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <limits>

using namespace nx::core;

namespace
{
template <class T>
NeighborList<T>* MakeList(DataStructure& ds, const std::string& name, const std::vector<std::vector<T>>& rows)
{
  auto* listPtr = NeighborList<T>::Create(ds, name, {rows.size()});
  REQUIRE(listPtr != nullptr);
  for(usize i = 0; i < rows.size(); ++i)
  {
    listPtr->setList(static_cast<int32>(i), rows[i]);
  }
  return listPtr;
}
} // namespace

TEST_CASE("NeighborList comparison checks lengths even for empty rows", "[simplnx][NeighborListComparison]")
{
  DataStructure ds;
  const auto* expectedPtr = MakeList<int32>(ds, "Expected", {{}, {3}});
  const auto* actualPtr = MakeList<int32>(ds, "Actual", {{}, {}});
  const bool reverse = GENERATE(false, true);
  const auto result = unit_test::EvaluateNeighborLists(reverse ? actualPtr : expectedPtr, reverse ? expectedPtr : actualPtr, DataType::int32);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  CHECK(result.errors().front().code == -90064);
  CHECK(result.errors().front().message.find("tuple 1") != std::string::npos);
}

TEST_CASE("NeighborList comparison checks all values and preserves integer precision", "[simplnx][NeighborListComparison]")
{
  DataStructure ds;
  SECTION("A small floating-point difference precedes a large one")
  {
    const auto* expectedPtr = MakeList<float64>(ds, "Expected", {{1, 8}});
    const auto* actualPtr = MakeList<float64>(ds, "Actual", {{1.00001, 99}});
    const auto result = unit_test::EvaluateNeighborLists(expectedPtr, actualPtr, DataType::float64);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    CHECK(result.errors().front().code == -90065);
    CHECK(result.errors().front().message.find("slot 1") != std::string::npos);
  }
  SECTION("Adjacent 64-bit integers above the exact double range")
  {
    constexpr int64 k_Value = 9007199254740992LL;
    const auto* expectedPtr = MakeList<int64>(ds, "Expected", {{k_Value}});
    const auto* actualPtr = MakeList<int64>(ds, "Actual", {{k_Value + 1}});
    const auto result = unit_test::EvaluateNeighborLists(expectedPtr, actualPtr, DataType::int64);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    CHECK(result.errors().front().code == -90065);
  }
}

TEST_CASE("NeighborList comparison preserves ordering contracts and source values", "[simplnx][NeighborListComparison]")
{
  DataStructure ds;
  const auto* expectedPtr = MakeList<int32>(ds, "Expected", {{2, 1, 1}});
  const auto* actualPtr = MakeList<int32>(ds, "Actual", {{1, 2, 1}});
  unit_test::CompareNeighborLists<int32>(ds, DataPath({"Expected"}), DataPath({"Actual"}));
  const auto ordered = unit_test::EvaluateNeighborLists(expectedPtr, actualPtr, DataType::int32, unit_test::NeighborListOrder::Ordered);
  SIMPLNX_RESULT_REQUIRE_INVALID(ordered);
  CHECK(ordered.errors().front().code == -90065);
  CHECK(expectedPtr->at(usize{0}) == std::vector<int32>{2, 1, 1});
  CHECK(actualPtr->at(usize{0}) == std::vector<int32>{1, 2, 1});
}

TEST_CASE("NeighborList comparison handles NaNs and the exclusive tolerance", "[simplnx][NeighborListComparison]")
{
  using namespace nx::core::unit_test;
  DataStructure ds;
  constexpr float64 k_Nan = std::numeric_limits<float64>::quiet_NaN();
  constexpr float64 k_Inf = std::numeric_limits<float64>::infinity();
  const auto* expectedPtr = MakeList<float64>(ds, "Expected", {{k_Nan, -k_Inf, 2}});
  auto* actualPtr = MakeList<float64>(ds, "Actual", {{2.125, k_Nan, -k_Inf}});
  const auto unordered = NeighborListOrder::Unordered;
  CompareNeighborListFloatArraysWithNans(ds, DataPath({"Expected"}), DataPath({"Actual"}), 0.25);
  const auto atLimit = EvaluateNeighborLists(expectedPtr, actualPtr, DataType::float64, unordered, 0.125, NeighborListNaNs::Match);
  SIMPLNX_RESULT_REQUIRE_INVALID(atLimit);
  actualPtr->setList(0, std::vector<float64>{2, k_Inf, -k_Inf});
  const auto differentNanCount = EvaluateNeighborLists(expectedPtr, actualPtr, DataType::float64, unordered, 0.25, NeighborListNaNs::Match);
  SIMPLNX_RESULT_REQUIRE_INVALID(differentNanCount);
  CompareNeighborListFloatArraysWithNans(ds, DataPath({"Expected"}), DataPath({"Actual"}), 0.25, false);
  const auto rejectNans = EvaluateNeighborLists(expectedPtr, expectedPtr, DataType::float64);
  SIMPLNX_RESULT_REQUIRE_INVALID(rejectNans);
}

TEST_CASE("NeighborList comparison requires two supported lists and equal tuple counts", "[simplnx][NeighborListComparison]")
{
  DataStructure ds;
  const auto* onePtr = MakeList<int32>(ds, "One", {{}});
  const auto* twoPtr = MakeList<int32>(ds, "Two", {{}, {}});
  const auto wrongCount = unit_test::EvaluateNeighborLists(onePtr, twoPtr, DataType::int32);
  SIMPLNX_RESULT_REQUIRE_INVALID(wrongCount);
  CHECK(wrongCount.errors().front().code == -90063);
  const auto missing = unit_test::EvaluateNeighborLists(onePtr, nullptr, DataType::int32);
  SIMPLNX_RESULT_REQUIRE_INVALID(missing);
  CHECK(missing.errors().front().code == -90061);
  const auto wrongType = unit_test::EvaluateNeighborLists(onePtr, onePtr, DataType::float32);
  SIMPLNX_RESULT_REQUIRE_INVALID(wrongType);
  CHECK(wrongType.errors().front().code == -90062);
}
