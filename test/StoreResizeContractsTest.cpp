#include "simplnx/Common/TupleShapeType.hpp"
#include "simplnx/DataStructure/IDataStore.hpp"
#include "simplnx/DataStructure/ListStore.hpp"
#include "simplnx/DataStructure/StringStore.hpp"
#include "simplnx/UnitTest/PendingDataStore.hpp"
#include <type_traits>
#include <utility>

#include <catch2/catch.hpp>

#include <limits>
#include <string>
#include <vector>

using namespace nx::core;

static_assert(std::is_same_v<decltype(std::declval<const IDataStore&>().getTupleShape()), const TupleShapeType&>);
static_assert(std::is_same_v<decltype(std::declval<const IDataStore&>().getNumberOfTuples()), TupleCountType>);
static_assert(std::is_same_v<decltype(std::declval<const AbstractStringStore&>().getTupleShape()), const TupleShapeType&>);
static_assert(std::is_same_v<decltype(std::declval<const AbstractStringStore&>().getNumberOfTuples()), TupleCountType>);
static_assert(std::is_same_v<decltype(std::declval<const IListStore&>().getTupleShape()), const TupleShapeType&>);
static_assert(std::is_same_v<decltype(std::declval<const IListStore&>().getNumberOfTuples()), TupleCountType>);

TEST_CASE("simplnx::DataStore: bounds checks distinguish pending, empty and overflowing sizes", "[simplnx][StoreResizeContracts][TupleShape]")
{
  const unit_test::PendingDataStore<uint8> pending;
  CHECK_FALSE(pending.getElementCount().has_value());
  CHECK_THROWS_AS(pending.getSize(), std::logic_error);
  CHECK_THROWS_AS(pending.at(0), std::logic_error);

  const DataStore<uint8> empty({0}, {2}, std::nullopt);
  CHECK(empty.getSize() == 0);
  CHECK_THROWS_AS(empty.at(0), std::out_of_range);

  // Unchecked multiplication of the tuple and component counts would wrap to zero.
  constexpr usize k_TooMany = std::numeric_limits<usize>::max() / 2 + 1;
  CHECK_THROWS_AS(DataStore<uint8>({k_TooMany}, {2}, std::nullopt), std::overflow_error);
}

TEST_CASE("StringStore resize preserves initialized values and rejects impossible lengths", "[simplnx][StoreResizeContracts]")
{
  StringStore store(std::vector<std::string>{"alpha", "beta"}, ShapeType{2, 1});

  SECTION("Growth initializes new strings and shrink retains the prefix")
  {
    REQUIRE(store.resizeTuples({2, 2}).valid());
    REQUIRE(store.getTupleShape().copyDimensions() == ShapeType{2, 2});
    REQUIRE(RequireTupleCount(store.getNumberOfTuples()) == 4);
    CHECK(store.getValue(0) == "alpha");
    CHECK(store.getValue(1) == "beta");
    CHECK(store.getValue(2).empty());
    CHECK(store.getValue(3).empty());

    REQUIRE(store.resizeTuples({1}).valid());
    REQUIRE(store.getTupleShape().copyDimensions() == ShapeType{1});
    REQUIRE(RequireTupleCount(store.getNumberOfTuples()) == 1);
    CHECK(store.getValue(0) == "alpha");
    REQUIRE(store.resizeTuples({0}).valid());
    REQUIRE(store.empty());
    REQUIRE(store.resizeTuples({2}).valid());
    CHECK(store.getValue(0).empty());
    CHECK(store.getValue(1).empty());
  }

  SECTION("Rejected length preserves the shape and values")
  {
    const usize impossibleSize = std::numeric_limits<usize>::max();
    REQUIRE(impossibleSize > std::vector<std::string>{}.max_size());
    Result<> result;
    REQUIRE_NOTHROW(result = store.resizeTuples({impossibleSize}));
    REQUIRE(result.invalid());
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors().front().code == -6035);
    CHECK(result.errors().front().message.find("StringStore") != std::string::npos);
    CHECK(store.getTupleShape().copyDimensions() == ShapeType{2, 1});
    REQUIRE(RequireTupleCount(store.getNumberOfTuples()) == 2);
    CHECK(store.getValue(0) == "alpha");
    CHECK(store.getValue(1) == "beta");
  }
}

TEST_CASE("ListStore resize preserves initialized lists and rejects impossible lengths", "[simplnx][StoreResizeContracts]")
{
  ListStore<int32> store(ShapeType{2, 1});
  store.setList(0, std::vector<int32>{7, 9});
  store.setList(1, std::vector<int32>{-4});

  SECTION("Growth initializes empty lists and shrink retains the prefix")
  {
    REQUIRE(store.resizeTuples({2, 2}).valid());
    REQUIRE(store.getTupleShape().copyDimensions() == ShapeType{2, 2});
    REQUIRE(RequireTupleCount(store.getNumberOfTuples()) == 4);
    CHECK(store.getList(0) == std::vector<int32>{7, 9});
    CHECK(store.getList(1) == std::vector<int32>{-4});
    CHECK(store.getList(2).empty());
    CHECK(store.getList(3).empty());

    REQUIRE(store.resizeTuples({1}).valid());
    CHECK(store.getTupleShape().copyDimensions() == ShapeType{1});
    REQUIRE(RequireTupleCount(store.getNumberOfTuples()) == 1);
    CHECK(store.getList(0) == std::vector<int32>{7, 9});
    REQUIRE(store.resizeTuples({0}).valid());
    REQUIRE(RequireTupleCount(store.getNumberOfTuples()) == 0);
    REQUIRE(store.resizeTuples({2}).valid());
    CHECK(store.getList(0).empty());
    CHECK(store.getList(1).empty());
  }

  SECTION("Rejected length preserves the shape and lists")
  {
    const usize impossibleSize = std::numeric_limits<usize>::max();
    REQUIRE(impossibleSize > std::vector<std::vector<int32>>{}.max_size());
    Result<> result;
    REQUIRE_NOTHROW(result = store.resizeTuples({impossibleSize}));
    REQUIRE(result.invalid());
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors().front().code == -6035);
    CHECK(result.errors().front().message.find("ListStore") != std::string::npos);
    CHECK(store.getTupleShape().copyDimensions() == ShapeType{2, 1});
    REQUIRE(RequireTupleCount(store.getNumberOfTuples()) == 2);
    CHECK(store.getList(0) == std::vector<int32>{7, 9});
    CHECK(store.getList(1) == std::vector<int32>{-4});
  }
}

TEST_CASE("simplnx::ListStore clearing values preserves row geometry", "[simplnx][StoreResizeContracts][TupleShape]")
{
  ListStore<int32> lists(ShapeType{2, 3});
  lists.addEntry(0, 42);
  lists.addEntry(5, 43);
  SECTION("clear")
  {
    lists.clear();
  }
  SECTION("clearAllLists")
  {
    lists.clearAllLists();
  }
  REQUIRE(lists.getTupleShape().requireDimensions() == ShapeType{2, 3});
  REQUIRE(lists.size() == 6);
  CHECK(lists.getList(0).empty());
  CHECK(lists.getList(5).empty());
}
