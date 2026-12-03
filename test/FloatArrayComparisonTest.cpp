#include "ArrayComparisonRecordingStore.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace nx::core;

namespace
{
using unit_test::array_comparison::k_InjectedReadError;
using unit_test::array_comparison::k_InjectedReadWarning;
using unit_test::array_comparison::RecordingStore;

const DataPath k_ExemplarPath({"Exemplar"});
const DataPath k_ComputedPath({"Computed"});

/**
 * @brief Checks every stored value without calling the comparison helper or its bulk read path.
 * @tparam T Floating-point scalar type.
 * @param store Resident values to verify.
 * @param expected Independent snapshot supplied by the fixture.
 */
template <typename T>
void CheckPreservedValues(const RecordingStore<T>& store, const std::vector<T>& expected)
{
  REQUIRE(store.getSize() == expected.size());
  for(usize valueIndex = 0; valueIndex < expected.size(); ++valueIndex)
  {
    CAPTURE(valueIndex);
    const T actualValue = store.getValue(valueIndex);
    if(std::isnan(expected[valueIndex]))
    {
      CHECK(std::isnan(actualValue));
    }
    else
    {
      CHECK(actualValue == expected[valueIndex]);
      CHECK(std::signbit(actualValue) == std::signbit(expected[valueIndex]));
    }
  }
}

/**
 * @struct FloatComparisonFixture
 * @brief Owns two real arrays and independent copies of all their original values.
 * @tparam T Floating-point scalar type.
 */
template <typename T>
struct FloatComparisonFixture
{
  DataStructure data_structure;
  std::vector<T> exemplary_values;
  std::vector<T> computed_values;
  std::shared_ptr<RecordingStore<T>> exemplary_store;
  std::shared_ptr<RecordingStore<T>> computed_store;
  DataArray<T>* exemplary_array = nullptr;
  DataArray<T>* computed_array = nullptr;

  /**
   * @brief Creates and initializes both resident arrays before a test can enable read failures.
   * @param exemplary Exemplar snapshot.
   * @param computed Computed snapshot.
   * @param exemplaryTuples Exemplar tuple shape; an empty shape selects one tuple per value.
   * @param exemplaryComponents Exemplar component shape.
   * @param computedTuples Computed tuple shape; an empty shape selects one tuple per value.
   * @param computedComponents Computed component shape.
   */
  FloatComparisonFixture(std::vector<T> exemplary, std::vector<T> computed, ShapeType exemplaryTuples = {}, const ShapeType& exemplaryComponents = {1}, ShapeType computedTuples = {},
                         const ShapeType& computedComponents = {1})
  : exemplary_values(std::move(exemplary))
  , computed_values(std::move(computed))
  {
    if(exemplaryTuples.empty())
    {
      exemplaryTuples = {exemplary_values.size()};
    }
    if(computedTuples.empty())
    {
      computedTuples = {computed_values.size()};
    }
    exemplary_store = std::make_shared<RecordingStore<T>>(exemplaryTuples, exemplaryComponents, T{});
    computed_store = std::make_shared<RecordingStore<T>>(computedTuples, computedComponents, T{});
    REQUIRE(exemplary_store->getSize() == exemplary_values.size());
    REQUIRE(computed_store->getSize() == computed_values.size());
    exemplary_array = DataArray<T>::Create(data_structure, k_ExemplarPath.getTargetName(), exemplary_store);
    computed_array = DataArray<T>::Create(data_structure, k_ComputedPath.getTargetName(), computed_store);
    REQUIRE(exemplary_array != nullptr);
    REQUIRE(computed_array != nullptr);
    auto exemplaryWriteResult = exemplary_store->copyFromBuffer(0, nonstd::span<const T>(exemplary_values.data(), exemplary_values.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(exemplaryWriteResult);
    auto computedWriteResult = computed_store->copyFromBuffer(0, nonstd::span<const T>(computed_values.data(), computed_values.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(computedWriteResult);
    requireUnchanged();
    REQUIRE(exemplary_store->reads.empty());
    REQUIRE(computed_store->reads.empty());
  }

  ~FloatComparisonFixture() = default;
  FloatComparisonFixture(const FloatComparisonFixture&) = default;
  FloatComparisonFixture(FloatComparisonFixture&&) = default;
  FloatComparisonFixture& operator=(const FloatComparisonFixture&) = default;
  FloatComparisonFixture& operator=(FloatComparisonFixture&&) = default;

  /**
   * @brief Evaluates the actual arrays and verifies that every source value stays unchanged.
   * @param epsilon Exclusive absolute-difference limit.
   * @param checkNans Selects the NaN-position policy.
   * @return Actual evaluator result, including any setup or read error.
   */
  Result<unit_test::float_array_comparison_detail::FloatArrayComparison<T>> evaluate(T epsilon, bool checkNans)
  {
    auto result = unit_test::float_array_comparison_detail::EvaluateFloatArraysWithNans(*exemplary_array, *computed_array, epsilon, checkNans);
    requireUnchanged();
    return result;
  }

  /**
   * @brief Verifies full source values and the fixture's array hierarchy.
   */
  void requireUnchanged() const
  {
    CheckPreservedValues(*exemplary_store, exemplary_values);
    CheckPreservedValues(*computed_store, computed_values);
    unit_test::CheckArraysInheritTupleDims(data_structure);
  }
};
} // namespace

TEMPLATE_TEST_CASE("UnitTest::CompareFloatArraysWithNans: equal values and public wrapper", "[UnitTest][FloatArrayComparison]", float32, float64)
{
  const TestType nanValue = std::numeric_limits<TestType>::quiet_NaN();
  FloatComparisonFixture<TestType> fixture({0, TestType{-0.0}, 2, nanValue}, {0, TestType{-0.0}, 2, nanValue});
  auto result = fixture.evaluate(TestType{0.5}, true);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  CHECK(result.value().matches);
  CHECK(result.value().maximum_difference == TestType{0});
  CHECK(result.value().maximum_difference_index == 0);
  CHECK_FALSE(result.value().first_nan_mismatch_index.has_value());
  unit_test::CompareFloatArraysWithNans<TestType>(fixture.data_structure, k_ExemplarPath, k_ComputedPath);
  fixture.requireUnchanged();
}

TEMPLATE_TEST_CASE("UnitTest::CompareFloatArraysWithNans: NaN positions and full scan", "[UnitTest][FloatArrayComparison]", float32, float64)
{
  const bool reverseInputs = GENERATE(false, true);
  const bool differentNanPositions = GENERATE(false, true);
  const bool checkNans = GENERATE(false, true);
  const bool finiteMismatch = GENERATE(false, true);
  const TestType nanValue = std::numeric_limits<TestType>::quiet_NaN();
  std::vector<TestType> exemplary = {1, nanValue, 3, 4, 5};
  std::vector<TestType> computed = {1, 2, differentNanPositions ? nanValue : TestType{3}, finiteMismatch ? TestType{6} : TestType{4}, finiteMismatch ? TestType{8} : TestType{5}};
  if(reverseInputs)
  {
    std::swap(exemplary, computed);
  }
  CAPTURE(reverseInputs, differentNanPositions, checkNans, finiteMismatch);
  FloatComparisonFixture<TestType> fixture(exemplary, computed);
  auto result = fixture.evaluate(TestType{0.5}, checkNans);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  CHECK(result.value().matches == (!checkNans && !finiteMismatch));
  if(checkNans)
  {
    REQUIRE(result.value().first_nan_mismatch_index == std::optional<usize>{1});
    CHECK(std::isnan(result.value().exemplary_nan_mismatch_value) == !reverseInputs);
    CHECK(std::isnan(result.value().generated_nan_mismatch_value) == reverseInputs);
    CHECK((reverseInputs ? result.value().exemplary_nan_mismatch_value : result.value().generated_nan_mismatch_value) == TestType{2});
  }
  else
  {
    CHECK_FALSE(result.value().first_nan_mismatch_index.has_value());
  }
  CHECK(result.value().maximum_difference == (finiteMismatch ? TestType{3} : TestType{0}));
  CHECK(result.value().maximum_difference_index == (finiteMismatch ? 4 : 0));
  if(!checkNans && !finiteMismatch)
  {
    unit_test::CompareFloatArraysWithNans<TestType>(fixture.data_structure, k_ExemplarPath, k_ComputedPath, TestType{0.5}, false);
    fixture.requireUnchanged();
  }
}

TEMPLATE_TEST_CASE("UnitTest::CompareFloatArraysWithNans: exclusive tolerance and maximum", "[UnitTest][FloatArrayComparison]", float32, float64)
{
  const TestType difference = GENERATE(TestType{0.25}, TestType{0.5}, TestType{0.75});
  FloatComparisonFixture<TestType> fixture({0, 0, 0, 0}, {TestType{0.125}, difference, TestType{0.125}, difference});
  auto result = fixture.evaluate(TestType{0.5}, true);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  CHECK(result.value().matches == (difference < TestType{0.5}));
  CHECK(result.value().maximum_difference == difference);
  CHECK(result.value().maximum_difference_index == 1);
  CHECK_FALSE(result.value().first_nan_mismatch_index.has_value());
}

TEST_CASE("UnitTest::CompareFloatArraysWithNans: double precision", "[UnitTest][FloatArrayComparison]")
{
  const float64 difference = 1.0 + std::ldexp(1.0, -40);
  const float64 epsilon = 1.0 + std::ldexp(1.0, -41);
  FloatComparisonFixture<float64> fixture({0.0}, {difference});
  auto result = fixture.evaluate(epsilon, true);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  CHECK_FALSE(result.value().matches);
  CHECK(result.value().maximum_difference == difference);
  CHECK(result.value().maximum_difference_index == 0);
}

TEMPLATE_TEST_CASE("UnitTest::CompareFloatArraysWithNans: infinity pairs", "[UnitTest][FloatArrayComparison]", float32, float64)
{
  const int pairIndex = GENERATE(0, 1, 2, 3, 4, 5);
  const TestType infinity = std::numeric_limits<TestType>::infinity();
  const std::vector<std::pair<TestType, TestType>> pairs = {{infinity, infinity},  {-infinity, -infinity},  {infinity, -infinity},
                                                            {-infinity, infinity}, {TestType{2}, infinity}, {infinity, TestType{2}}};
  CAPTURE(pairIndex);
  FloatComparisonFixture<TestType> fixture({pairs[pairIndex].first}, {pairs[pairIndex].second});
  auto result = fixture.evaluate(TestType{0.5}, true);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  CHECK(result.value().matches == (pairIndex < 2));
  CHECK(result.value().maximum_difference == (pairIndex < 2 ? TestType{0} : infinity));
  CHECK_FALSE(result.value().first_nan_mismatch_index.has_value());
  if(pairIndex < 2)
  {
    unit_test::CompareFloatArraysWithNans<TestType>(fixture.data_structure, k_ExemplarPath, k_ComputedPath);
    fixture.requireUnchanged();
  }
}

TEMPLATE_TEST_CASE("UnitTest::CompareFloatArraysWithNans: bounded tail and read failures", "[UnitTest][FloatArrayComparison]", float32, float64)
{
  const bool reverseInputs = GENERATE(false, true);
  // The fault variants reuse this one large fixture to check a short final read on either input.
  const int failingSide = GENERATE(0, 1, 2);
  std::vector<TestType> exemplary(40001, TestType{7});
  std::vector<TestType> computed = exemplary;
  exemplary[40000] = std::numeric_limits<TestType>::quiet_NaN();
  if(reverseInputs)
  {
    std::swap(exemplary, computed);
  }
  CAPTURE(reverseInputs, failingSide);
  FloatComparisonFixture<TestType> fixture(exemplary, computed);
  fixture.exemplary_store->failing_read_call = failingSide == 1 ? 2 : 0;
  fixture.computed_store->failing_read_call = failingSide == 2 ? 2 : 0;
  fixture.exemplary_store->warn_on_read = true;
  fixture.computed_store->warn_on_read = true;
  auto result = fixture.evaluate(TestType{0.5}, true);
  const std::vector<std::pair<usize, usize>> fullReads = {{0, 40000}, {40000, 1}};
  const std::vector<std::pair<usize, usize>> firstRead = {{0, 40000}};
  CHECK(fixture.exemplary_store->reads == fullReads);
  CHECK(fixture.computed_store->reads == (failingSide == 1 ? firstRead : fullReads));
  REQUIRE(result.warnings().size() == (failingSide == 1 ? 3 : 4));
  for(const auto& warning : result.warnings())
  {
    CHECK(warning.code == k_InjectedReadWarning);
    CHECK(warning.message == "Injected floating-array read warning");
  }
  if(failingSide == 0)
  {
    REQUIRE(result.valid());
    CHECK_FALSE(result.value().matches);
    CHECK(result.value().first_nan_mismatch_index == std::optional<usize>{40000});
    CHECK(std::isnan(result.value().exemplary_nan_mismatch_value) == !reverseInputs);
    CHECK(std::isnan(result.value().generated_nan_mismatch_value) == reverseInputs);
    CHECK(result.value().maximum_difference == TestType{0});
  }
  else
  {
    REQUIRE(result.invalid());
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors()[0].code == k_InjectedReadError);
    CHECK(result.errors()[0].message == "Injected floating-array read error");
  }
}

TEMPLATE_TEST_CASE("UnitTest::CompareFloatArraysWithNans: shape counts before reads", "[UnitTest][FloatArrayComparison]", float32, float64)
{
  SECTION("Unequal tuple counts in either direction")
  {
    const bool reverseInputs = GENERATE(false, true);
    const usize exemplaryCount = reverseInputs ? 3 : 2;
    const usize computedCount = reverseInputs ? 2 : 3;
    FloatComparisonFixture<TestType> fixture(std::vector<TestType>(exemplaryCount, 1), std::vector<TestType>(computedCount, 1));
    auto result = fixture.evaluate(TestType{0.5}, true);
    REQUIRE(result.invalid());
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors()[0].code == -90051);
    CHECK(result.errors()[0].message == fmt::format("Floating-array comparison requires equal tuple counts: exemplar {}, computed {}.", exemplaryCount, computedCount));
    CHECK(fixture.exemplary_store->reads.empty());
    CHECK(fixture.computed_store->reads.empty());
  }
  SECTION("Fewer or more computed components")
  {
    const usize computedComponents = GENERATE(usize{1}, usize{3});
    FloatComparisonFixture<TestType> fixture(std::vector<TestType>(4, 1), std::vector<TestType>(2 * computedComponents, 1), {2}, {2}, {2}, {computedComponents});
    auto result = fixture.evaluate(TestType{0.5}, true);
    REQUIRE(result.invalid());
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors()[0].code == -90052);
    CHECK(result.errors()[0].message == fmt::format("Floating-array comparison requires equal component counts: exemplar 2, computed {}.", computedComponents));
    CHECK(fixture.exemplary_store->reads.empty());
    CHECK(fixture.computed_store->reads.empty());
  }
  SECTION("Different shape vectors with equal tuple and component counts")
  {
    const std::vector<TestType> values = {1, 2, 3, 4, 5, 6, 7, 8};
    FloatComparisonFixture<TestType> fixture(values, values, {2, 2}, {2}, {4}, {1, 2});
    auto result = fixture.evaluate(TestType{0.5}, true);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    CHECK(result.value().matches);
    const std::vector<std::pair<usize, usize>> reads = {{0, 8}};
    CHECK(fixture.exemplary_store->reads == reads);
    CHECK(fixture.computed_store->reads == reads);
    unit_test::CompareFloatArraysWithNans<TestType>(fixture.data_structure, k_ExemplarPath, k_ComputedPath);
    fixture.requireUnchanged();
  }
}

TEMPLATE_TEST_CASE("UnitTest::CompareFloatArraysWithNans: empty arrays and unusual tolerances", "[UnitTest][FloatArrayComparison]", float32, float64)
{
  const int epsilonIndex = GENERATE(0, 1, 2, 3, 4);
  const bool emptyArrays = GENERATE(false, true);
  const std::vector<TestType> epsilons = {TestType{0.5}, TestType{0}, TestType{-0.5}, std::numeric_limits<TestType>::quiet_NaN(), std::numeric_limits<TestType>::infinity()};
  const std::vector<TestType> values = emptyArrays ? std::vector<TestType>{} : std::vector<TestType>{1};
  CAPTURE(epsilonIndex, emptyArrays);
  FloatComparisonFixture<TestType> fixture(values, values);
  auto result = fixture.evaluate(epsilons[epsilonIndex], true);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  CHECK(result.value().matches == (epsilonIndex == 0 || epsilonIndex == 4));
  CHECK(result.value().maximum_difference == TestType{0});
  CHECK(result.value().maximum_difference_index == 0);
  if(emptyArrays)
  {
    CHECK(fixture.exemplary_store->reads.empty());
    CHECK(fixture.computed_store->reads.empty());
  }
}

namespace
{
void RequireFullComparisonError(const Result<>& result, int32 expectedCode)
{
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == 1);
  CHECK(result.errors().front().code == expectedCode);
}
} // namespace

TEMPLATE_TEST_CASE("simplnx::Numeric array comparison preserves compatible factorizations and special values", "[simplnx][NumericArrayComparison]", float32, float64)
{
  const TestType nan = std::numeric_limits<TestType>::quiet_NaN();
  const TestType inf = std::numeric_limits<TestType>::infinity();
  const TestType epsilon = static_cast<TestType>(unit_test::k_Epsilon);
  const TestType below = std::nextafter(epsilon, TestType{0});
  FloatComparisonFixture<TestType> fixture({0, nan, inf, -inf, -1, 0, 2, -3}, {below, nan, inf, -inf, -1, TestType{-0.0}, 2, -3}, {2, 2}, {2}, {4}, {1, 2});

  unit_test::CompareDataArrays<TestType>(*fixture.exemplary_array, *fixture.computed_array);
  unit_test::CompareArrays<TestType>(fixture.data_structure, k_ExemplarPath, k_ComputedPath);
  fixture.requireUnchanged();
}

TEMPLATE_TEST_CASE("simplnx::Numeric array comparison distinguishes epsilon boundaries", "[simplnx][NumericArrayComparison]", float32, float64)
{
  const TestType epsilon = static_cast<TestType>(unit_test::k_Epsilon);
  SECTION("The flat wrapper includes the boundary and the path policy excludes it")
  {
    FloatComparisonFixture<TestType> fixture({0}, {epsilon});
    unit_test::CompareDataArrays<TestType>(*fixture.exemplary_array, *fixture.computed_array);
    const auto result = unit_test::EvaluateNumericArrays(*fixture.exemplary_array, *fixture.computed_array, GetDataType<TestType>(), 0, std::nullopt, unit_test::NumericTolerance::Exclusive);
    RequireFullComparisonError(result, -90074);
  }
  SECTION("The first value above the boundary fails even at float64 precision")
  {
    const TestType above = std::nextafter(epsilon, std::numeric_limits<TestType>::infinity());
    FloatComparisonFixture<TestType> fixture({0}, {above});
    const auto result = unit_test::EvaluateNumericArrays(*fixture.exemplary_array, *fixture.computed_array, GetDataType<TestType>());
    RequireFullComparisonError(result, -90074);
  }
}

TEMPLATE_TEST_CASE("simplnx::Numeric array comparison rejects one-sided NaNs and unequal infinities", "[simplnx][NumericArrayComparison]", float32, float64)
{
  const bool reverse = GENERATE(false, true);
  const TestType inf = std::numeric_limits<TestType>::infinity();
  TestType exemplar = -inf;
  TestType computed = inf;
  SECTION("Only one value is NaN")
  {
    exemplar = std::numeric_limits<TestType>::quiet_NaN();
    computed = TestType{7};
  }
  SECTION("Infinities of opposite signs")
  {
  }
  if(reverse)
  {
    std::swap(exemplar, computed);
  }
  const auto tolerance = GENERATE(unit_test::NumericTolerance::Inclusive, unit_test::NumericTolerance::Exclusive);
  FloatComparisonFixture<TestType> fixture({exemplar}, {computed});
  const auto result = unit_test::EvaluateNumericArrays(*fixture.exemplary_array, *fixture.computed_array, GetDataType<TestType>(), 0, std::nullopt, tolerance);
  RequireFullComparisonError(result, -90074);
}

TEST_CASE("simplnx::Numeric array comparison validates counts and ranges before reading", "[simplnx][NumericArrayComparison]")
{
  SECTION("Equal flat size with different tuple and component counts")
  {
    FloatComparisonFixture<float32> fixture({1, 2, 3, 4}, {1, 2, 3, 4}, {2}, {2}, {4}, {1});
    const auto result = unit_test::EvaluateNumericArrays(*fixture.exemplary_array, *fixture.computed_array, DataType::float32);
    RequireFullComparisonError(result, -90072);
    CHECK(fixture.exemplary_store->reads.empty());
    CHECK(fixture.computed_store->reads.empty());
  }
  SECTION("Computed array has an extra component after its matching prefix")
  {
    FloatComparisonFixture<float32> fixture({7}, {7, 8}, {1}, {1}, {1}, {2});
    const auto result = unit_test::EvaluateNumericArrays(*fixture.exemplary_array, *fixture.computed_array, DataType::float32);
    RequireFullComparisonError(result, -90072);
    CHECK(fixture.exemplary_store->reads.empty());
    CHECK(fixture.computed_store->reads.empty());
  }
  SECTION("Incorrect requested type and starts at or past the end")
  {
    FloatComparisonFixture<float32> fixture({7}, {8});
    RequireFullComparisonError(unit_test::EvaluateNumericArrays(*fixture.exemplary_array, *fixture.computed_array, DataType::float64), -90071);
    RequireFullComparisonError(unit_test::EvaluateNumericArrays(*fixture.exemplary_array, *fixture.computed_array, DataType::float32, 2), -90073);
    unit_test::CompareDataArrays<float32>(*fixture.exemplary_array, *fixture.computed_array, 1);
    CHECK(fixture.exemplary_store->reads.empty());
    CHECK(fixture.computed_store->reads.empty());
  }
}

TEMPLATE_TEST_CASE("simplnx::Numeric array comparison uses exact integer and boolean values", "[simplnx][NumericArrayComparison]", int64, uint64, bool)
{
  DataStructure ds;
  const TestType high = std::numeric_limits<TestType>::max();
  auto* exemplarPtr = DataArray<TestType>::Create(ds, "Exemplar", std::make_shared<DataStore<TestType>>(2, high));
  auto* computedPtr = DataArray<TestType>::Create(ds, "Computed", std::make_shared<DataStore<TestType>>(2, high));
  REQUIRE(exemplarPtr != nullptr);
  REQUIRE(computedPtr != nullptr);
  exemplarPtr->setValue(0, std::numeric_limits<TestType>::lowest());
  computedPtr->setValue(0, std::numeric_limits<TestType>::lowest());
  unit_test::CompareArrays<TestType>(ds, k_ExemplarPath, k_ComputedPath);
  unit_test::CompareDataArrays<TestType>(*exemplarPtr, *computedPtr);
  SECTION("Adjacent high values")
  {
    computedPtr->setValue(1, static_cast<TestType>(high - 1));
  }
  SECTION("Opposite limits")
  {
    computedPtr->setValue(0, high);
  }
  const auto result = unit_test::EvaluateNumericArrays(*exemplarPtr, *computedPtr, GetDataType<TestType>());
  RequireFullComparisonError(result, -90074);
}

TEST_CASE("simplnx::Numeric array comparison reads the requested flat suffix in bounded blocks", "[simplnx][NumericArrayComparison]")
{
  DataStructure ds;
  auto left = std::make_shared<RecordingStore<float64>>(ShapeType{20002}, ShapeType{2}, 3.0);
  auto right = std::make_shared<RecordingStore<float64>>(ShapeType{20002}, ShapeType{2}, 3.0);
  auto* exemplarPtr = Float64ArrayType::Create(ds, "Exemplar", left);
  auto* computedPtr = Float64ArrayType::Create(ds, "Computed", right);
  REQUIRE(exemplarPtr != nullptr);
  REQUIRE(computedPtr != nullptr);
  right->setValue(2, -3.0); // Start at the second component of tuple 1.
  const std::vector<std::pair<usize, usize>> fullReads{{3, 40000}, {40003, 1}};
  const std::vector<std::pair<usize, usize>> firstRead{{3, 40000}};
  SECTION("Equal suffix through the public wrapper")
  {
    unit_test::CompareDataArrays<float64>(*exemplarPtr, *computedPtr, 3);
    CHECK(left->reads == fullReads);
    CHECK(right->reads == fullReads);
  }
  SECTION("A mismatched value stops before the next read")
  {
    right->setValue(3, 4.0);
    left->failing_read_call = 2;
    RequireFullComparisonError(unit_test::EvaluateNumericArrays(*exemplarPtr, *computedPtr, DataType::float64, 3), -90074);
    CHECK(left->reads == firstRead);
    CHECK(right->reads == firstRead);
  }
  SECTION("Either input can fail on the short final block")
  {
    const bool failExemplar = GENERATE(false, true);
    (failExemplar ? left : right)->failing_read_call = 2;
    left->warn_on_read = true;
    right->warn_on_read = true;
    const auto result = unit_test::EvaluateNumericArrays(*exemplarPtr, *computedPtr, DataType::float64, 3);
    RequireFullComparisonError(result, k_InjectedReadError);
    REQUIRE(result.warnings().size() == (failExemplar ? 3 : 4));
    for(const auto& warning : result.warnings())
    {
      CHECK(warning.code == k_InjectedReadWarning);
    }
    CHECK(left->reads == fullReads);
    CHECK(right->reads == (failExemplar ? firstRead : fullReads));
  }
}

TEST_CASE("simplnx::Numeric array comparison through paths rejects the exact tolerance boundary", "[simplnx][NumericArrayComparison][!shouldfail]")
{
  FloatComparisonFixture<float64> fixture({0}, {static_cast<float64>(unit_test::k_Epsilon)});
  unit_test::CompareArrays<float64>(fixture.data_structure, k_ExemplarPath, k_ComputedPath);
}
