#include "simplnx/Common/TupleShapeType.hpp"

#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"

#include <catch2/catch.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <utility>

using namespace nx::core;

namespace
{
// These expressions must fail at the call site, including comparisons that compile for std::optional<usize>.
template <class T>
concept LessThanTwo = requires(T count) { count < 2; };
template <class T>
concept Nonzero = requires(T count) { count != 0; };
template <class T>
concept Comparable = requires(T a, T b) { a == b; };
template <class T>
concept SubtractOne = requires(T count) { count - 1; };
template <class T>
concept TemporaryDimensions = requires { T::ExecutionDependent().dimensions(); };

static_assert(!std::is_default_constructible_v<TupleShapeType>);
static_assert(!std::is_convertible_v<ShapeType, TupleShapeType>);
static_assert(!std::is_convertible_v<TupleShapeType, ShapeType>);
static_assert(!std::is_convertible_v<TupleCountType, usize>);
static_assert(!std::is_convertible_v<KnownTupleCount, usize>);
static_assert(!std::is_convertible_v<ShapeComparison, bool>);
static_assert(!Nonzero<TupleCountType>);
static_assert(!LessThanTwo<TupleCountType> && !Comparable<TupleCountType> && !SubtractOne<TupleCountType>);
static_assert(!Comparable<TupleShapeType> && !TemporaryDimensions<TupleShapeType>);

constexpr TupleCountType k_KnownEmpty = KnownTupleCount{0};
static_assert(static_cast<bool>(k_KnownEmpty));
static_assert(!TupleCountType{});

constexpr usize k_Max = std::numeric_limits<usize>::max();
} // namespace

TEST_CASE("simplnx::TupleShape: execution-dependent, empty and singleton counts", "[simplnx][TupleShape]")
{
  const auto pending = TupleShapeType::ExecutionDependent();
  CHECK_FALSE(pending.dimensions().has_value());
  CHECK_FALSE(pending.getNumberOfTuples().has_value());

  for(const usize extent : {usize{0}, usize{1}, k_Max})
  {
    CAPTURE(extent);
    const TupleShapeType shape({extent});
    const auto count = shape.getNumberOfTuples();
    CHECK((count.has_value() && count->value == extent));
  }
}

TEST_CASE("simplnx::TupleShape: a rank-zero scalar has one tuple and no axes", "[simplnx][TupleShape]")
{
  const auto scalar = TupleShapeType::Scalar();
  const auto axes = scalar.dimensions();
  CHECK((axes.has_value() && axes->empty()));
  const auto count = scalar.getNumberOfTuples();
  CHECK((count.has_value() && count->value == 1));

  const TupleShapeType singleton({1});
  CHECK(scalar.compareShape(singleton) == ShapeComparison::Different);
  CHECK(scalar.compareTupleCount(singleton) == ShapeComparison::Equal);
  CHECK(scalar.compareTupleCount(TupleShapeType({0})) == ShapeComparison::Different);
  CHECK(scalar.compareShape(TupleShapeType::ExecutionDependent()) == ShapeComparison::Undetermined);
}

TEST_CASE("simplnx::TupleShape: compare ordered dimensions separately from tuple count", "[simplnx][TupleShape]")
{
  const TupleShapeType grid({2, 3});
  const TupleShapeType flat({6});
  const TupleShapeType transposed({3, 2});
  const auto pending = TupleShapeType::ExecutionDependent();

  CHECK(grid.compareShape(transposed) == ShapeComparison::Different);
  CHECK(grid.compareShape(flat) == ShapeComparison::Different);
  CHECK(grid.compareTupleCount(flat) == ShapeComparison::Equal);
  CHECK(grid.compareTupleCount(TupleShapeType({7})) == ShapeComparison::Different);
  CHECK(grid.compareShape(pending) == ShapeComparison::Undetermined);
  CHECK(pending.compareShape(grid) == ShapeComparison::Undetermined);
  CHECK(pending.compareShape(pending) == ShapeComparison::Undetermined);
  CHECK(grid.compareTupleCount(pending) == ShapeComparison::Undetermined);
  CHECK(pending.compareTupleCount(grid) == ShapeComparison::Undetermined);
  CHECK(pending.compareTupleCount(pending) == ShapeComparison::Undetermined);
}

TEST_CASE("simplnx::TupleShape: copying and moving preserve the complete shape", "[simplnx][TupleShape]")
{
  const ShapeType dimensions{10, 100, 100};
  const TupleShapeType original(dimensions);
  auto copy = original;
  const auto moved = std::move(copy);
  // Inspect the moved-from source to verify that both parts of the shape were cleared.
  CHECK_FALSE(copy.dimensions().has_value()); // NOLINT(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
  CHECK_FALSE(copy.getNumberOfTuples().has_value());
  CHECK(moved.compareShape(original) == ShapeComparison::Equal);
  const auto view = moved.dimensions();
  CHECK((view.has_value() && std::ranges::equal(*view, dimensions)));
  const auto count = moved.getNumberOfTuples();
  CHECK((count.has_value() && count->value == 100000));

  auto assigned = TupleShapeType::ExecutionDependent();
  assigned = original;
  CHECK(assigned.compareShape(original) == ShapeComparison::Equal);
  TupleShapeType source({2, 3, 5});
  assigned = std::move(source);
  // Move assignment must leave the same source state as move construction.
  CHECK_FALSE(source.dimensions().has_value()); // NOLINT(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
  CHECK_FALSE(source.getNumberOfTuples().has_value());
  CHECK(assigned.compareShape(TupleShapeType({2, 3, 5})) == ShapeComparison::Equal);
  const auto assignedCount = assigned.getNumberOfTuples();
  CHECK((assignedCount.has_value() && assignedCount->value == 30));

  assigned = TupleShapeType::ExecutionDependent();
  CHECK_FALSE(assigned.getNumberOfTuples().has_value());
  const auto pendingCopy = assigned;
  CHECK_FALSE(pendingCopy.dimensions().has_value());
}

TEST_CASE("simplnx::TupleShape: checked construction distinguishes invalid dimensions from unknown", "[simplnx][TupleShape]")
{
  const auto empty = TupleShapeType::Create({}, "Feature Data");
  SIMPLNX_RESULT_REQUIRE_INVALID(empty);
  REQUIRE(empty.errors().size() == 1);
  CHECK(empty.errors().front().code == TupleShapeType::k_EmptyDimensions);
  CHECK(empty.errors().front().message.find("Feature Data") != std::string::npos);
  CHECK_THROWS_AS(TupleShapeType(ShapeType{}), std::invalid_argument);

  const auto overflow = TupleShapeType::Create({k_Max, 2}, "Feature Data");
  SIMPLNX_RESULT_REQUIRE_INVALID(overflow);
  REQUIRE(overflow.errors().size() == 1);
  CHECK(overflow.errors().front().code == dimension_conversion::k_ProductOverflow);
  CHECK(overflow.errors().front().message.find("Feature Data") != std::string::npos);
  CHECK_THROWS_AS(TupleShapeType({k_Max, 2}), std::overflow_error);

  const auto zero = TupleShapeType::Create({k_Max, 2, 0}, "Feature Data");
  SIMPLNX_RESULT_REQUIRE_VALID(zero);
  const auto count = zero.value().getNumberOfTuples();
  CHECK((count.has_value() && count->value == 0));
}

TEST_CASE("simplnx::TupleShape: retained input references cannot change validated dimensions", "[simplnx][TupleShape]")
{
  // Exercise the rvalue call sites explicitly. Transferring the vector buffer would preserve these aliases.
  ShapeType input{2, 3};
  auto& firstExtent = input.front();
  const TupleShapeType shape(static_cast<ShapeType&&>(input));
  firstExtent = 4;
  CHECK(shape.compareShape(TupleShapeType({2, 3})) == ShapeComparison::Equal);
  const auto count = shape.getNumberOfTuples();
  CHECK((count.has_value() && count->value == 6));

  ShapeType runtimeInput{2, 3};
  auto& secondExtent = runtimeInput.back();
  const auto checked = TupleShapeType::Create(static_cast<ShapeType&&>(runtimeInput), "Feature Data");
  SIMPLNX_RESULT_REQUIRE_VALID(checked);
  secondExtent = 5;
  CHECK(checked.value().compareShape(TupleShapeType({2, 3})) == ShapeComparison::Equal);
}

TEST_CASE("simplnx::TupleShape: checked access distinguishes absent metadata from zero", "[simplnx][TupleShape]")
{
  const auto pending = TupleShapeType::ExecutionDependent();
  const auto known = TupleShapeType::FromStorage({0, 3});
  CHECK_FALSE(ComputeElementCount(pending.getNumberOfTuples(), 2).has_value());
  CHECK(ComputeElementCount(known.getNumberOfTuples(), 2) == 0);
  CHECK_THROWS_AS(ComputeElementCount(KnownTupleCount{k_Max}, 2), std::overflow_error);
  CHECK_THROWS_AS(pending.requireDimensions(), std::logic_error);
  CHECK_THROWS_AS(pending.copyDimensions(), std::logic_error);
  CHECK_THROWS_AS(RequireTupleCount(pending.getNumberOfTuples()), std::logic_error);
  CHECK(RequireTupleCount(known.getNumberOfTuples()) == 0);
  CHECK(known.copyDimensions() == ShapeType{0, 3});
  CHECK(TupleShapeType::FromStorage({}).compareShape(TupleShapeType::Scalar()) == ShapeComparison::Equal);
  const auto unresolved = ResolveTupleCount(pending.getNumberOfTuples(), "Feature Data");
  SIMPLNX_RESULT_REQUIRE_INVALID(unresolved);
  REQUIRE(unresolved.errors().size() == 1);
  CHECK(unresolved.errors().front().code == TupleShapeType::k_UnresolvedCount);
  CHECK(unresolved.errors().front().message.find("Feature Data") != std::string::npos);
  const auto zero = ResolveTupleCount(known.getNumberOfTuples(), "Empty");
  SIMPLNX_RESULT_REQUIRE_VALID(zero);
  CHECK(zero.value() == 0);
}

TEST_CASE("simplnx::TupleShape: compare every known count regardless of order", "[simplnx][TupleShape]")
{
  const TupleCountType pending;
  const TupleCountType zero = KnownTupleCount{0};
  const TupleCountType one = KnownTupleCount{1};
  const TupleCountType maximum = KnownTupleCount{k_Max};
  const auto check = [](const std::array<TupleCountType, 3>& counts, ShapeComparison expected) {
    std::array<usize, 3> order = {0, 1, 2};
    do
    {
      CAPTURE(order);
      const std::array<TupleCountType, 3> inputs = {counts[order[0]], counts[order[1]], counts[order[2]]};
      CHECK(CompareTupleCounts(inputs) == expected);
    } while(std::next_permutation(order.begin(), order.end()));
  };
  check({pending, KnownTupleCount{3}, KnownTupleCount{4}}, ShapeComparison::Different);
  check({pending, maximum, one}, ShapeComparison::Different);
  check({pending, zero, one}, ShapeComparison::Different);
  check({pending, one, one}, ShapeComparison::Undetermined);
  check({pending, pending, pending}, ShapeComparison::Undetermined);
  check({pending, pending, zero}, ShapeComparison::Undetermined);
  check({pending, zero, zero}, ShapeComparison::Undetermined);
  check({one, one, one}, ShapeComparison::Equal);
  check({zero, zero, zero}, ShapeComparison::Equal);
  check({maximum, maximum, maximum}, ShapeComparison::Equal);
  check({maximum, maximum, zero}, ShapeComparison::Different);
  check({pending, maximum, maximum}, ShapeComparison::Undetermined);
}
