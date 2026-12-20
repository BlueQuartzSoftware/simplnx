#include "SimplnxCore/Filters/MultiThresholdObjectsFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Parameters/NumberBounds.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <cmath>

#include <catch2/catch.hpp>
#include <filesystem>
#include <limits>

using namespace nx::core;
using namespace nx::core::constants;
namespace fs = std::filesystem;

namespace
{
const std::string k_TestArrayFloatName = "TestArrayFloat";
const std::string k_TestArrayIntName = "TestArrayInt";
const std::string k_ThresholdArrayName = "ThresholdArray";
const std::string k_MultiComponentArrayName = "MultiComponent";

const DataPath k_ImageCellDataName({k_ImageGeometry, k_CellData});
const DataPath k_TestArrayFloatPath = k_ImageCellDataName.createChildPath(k_TestArrayFloatName);
const DataPath k_TestArrayIntPath = k_ImageCellDataName.createChildPath(k_TestArrayIntName);
const DataPath k_MultiComponentArrayPath = k_ImageCellDataName.createChildPath(k_MultiComponentArrayName);
const DataPath k_ThresholdArrayPath = k_ImageCellDataName.createChildPath(k_ThresholdArrayName);

const DataPath k_MismatchingTuplesArrayPath({"MismatchingTuplesArray"});

constexpr int8 k_TupleCount = 8;
constexpr int8 k_MultiComponentCount = 3;

constexpr float64 k_FloatValueIncrement = 0.01;

// The "Valid Execution, Mask DataType" test thresholds the float fixture (InputFloatValue(i) == (i + 1) *
// k_FloatValueIncrement) with GreaterThan. Tuple i is true exactly when i >= k_MaskTypeFirstTrueTuple, so the
// comparison value is derived from the split rather than the other way around.
constexpr usize k_MaskTypeFirstTrueTuple = 5;
constexpr float64 k_MaskTypeComparisonValue = k_MaskTypeFirstTrueTuple * k_FloatValueIncrement;
static_assert(k_MaskTypeFirstTrueTuple > 0 && k_MaskTypeFirstTrueTuple < static_cast<usize>(k_TupleCount),
              "The comparison value must split the fixture so both the false and true branches are exercised");

constexpr std::array<bool, k_TupleCount> k_ExemplarInt4{false, false, false, false, false, true, true, true};
constexpr std::array<bool, k_TupleCount> k_ExemplarFloat02{false, true, false, false, false, false, false, false};

constexpr int32 InputIntValue(int32 index)
{
  return index;
}

constexpr int32 InputIntComponentValue(int32 tuple, int32 component)
{
  return (tuple + component) % 2 == 0 ? -tuple : tuple;
}

constexpr float64 InputFloatValue(int32 index)
{
  return (index + 1) * k_FloatValueIncrement;
}

DataStructure CreateTestDataStructure()
{
  DataStructure dataStructure;
  // Create two test arrays, a float array and a int array
  // Set up geometry for tuples, a cuboid with dimensions k_TupleCount, 1, 1
  ImageGeom* imagePtr = ImageGeom::Create(dataStructure, k_ImageGeometry);
  std::vector<usize> dims = {k_TupleCount, 1, 1};
  imagePtr->setDimensions(dims);

  ShapeType tDims = {k_TupleCount};
  ShapeType cDims = {1};
  ShapeType cDimsMulti = {k_MultiComponentCount};

  AttributeMatrix* amPtr = AttributeMatrix::Create(dataStructure, k_CellData, TupleShapeType::FromStorage(tDims), imagePtr->getId());
  Float32ArrayType* dataPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, k_TestArrayFloatName, tDims, cDims, amPtr->getId());
  Int32ArrayType* data1Ptr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, k_TestArrayIntName, tDims, cDims, amPtr->getId());
  Int32ArrayType* multiComponentDataPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, k_MultiComponentArrayName, tDims, cDimsMulti, amPtr->getId());

  // Mismatched tuple count throws an error.
  // This is not true for mismatched component shapes.
  Float32ArrayType* problemArrayPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, k_MismatchingTuplesArrayPath.getTargetName(), std::vector<usize>{10}, cDims);
  problemArrayPtr->fill(2.0);

  // Fill the float array with {.01,.02,.03,.04,.05,.06,.07,.08}
  // Fill the int array with {0,1,2,3,4,5,6,7}
  // Fill multi-component array with {{0, 0, 0}, {1, -1, 1}, {-2, 2, -2}, {3, -3, 3}, {-4, 4, -4}, {5, -5, 5}, {-6, 6, -6}, {7, -7, 7}}
  for(usize i = 0; i < k_TupleCount; i++)
  {
    (*dataPtr)[i] = static_cast<float32>(InputFloatValue(static_cast<int32>(i))); // float array
    (*data1Ptr)[i] = InputIntValue(static_cast<int32>(i));                        // int array

    for(usize j = 0; j < k_MultiComponentCount; j++)
    {
      multiComponentDataPtr->setComponent(i, j, InputIntComponentValue(static_cast<int32>(i), static_cast<int32>(j)));
    }
  }
  return dataStructure;
}

template <typename T>
void SetArrayValues(DataArray<T>& dataArray)
{
  auto& dataStore = dataArray.getDataStoreRef();
  usize count = dataStore.size();
  for(usize i = 0; i < count; i++)
  {
    dataStore[i] = static_cast<T>(i);
  }
}

DataStructure CreateTestDataStructure2()
{
  DataStructure dataStructure;
  // Create two test arrays, a float array and a int array
  // Set up geometry for tuples, a cuboid with dimensions k_TupleCount, 1, 1
  ImageGeom* imagePtr = ImageGeom::Create(dataStructure, k_ImageGeometry);
  std::vector<usize> dims = {k_TupleCount, 1, 1};
  imagePtr->setDimensions(dims);

  ShapeType tDims = {k_TupleCount};
  ShapeType cDims = {1};
  ShapeType cDimsMulti = {k_MultiComponentCount};

  AttributeMatrix* amPtr = AttributeMatrix::Create(dataStructure, k_CellData, TupleShapeType::FromStorage(tDims), imagePtr->getId());
  auto* int8ArrayPtr = Int8ArrayType::CreateWithStore<Int8DataStoreType>(dataStructure, "int8", tDims, cDims, amPtr->getId());
  auto* int16ArrayPtr = Int16ArrayType::CreateWithStore<Int16DataStoreType>(dataStructure, "int16", tDims, cDims, amPtr->getId());
  auto* int32ArrayPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, "int32", tDims, cDims, amPtr->getId());
  auto* int64ArrayPtr = Int64ArrayType::CreateWithStore<Int64DataStoreType>(dataStructure, "int64", tDims, cDims, amPtr->getId());
  auto* uint8ArrayPtr = UInt8ArrayType::CreateWithStore<UInt8DataStoreType>(dataStructure, "uint8", tDims, cDims, amPtr->getId());
  auto* uint16ArrayPtr = UInt16ArrayType::CreateWithStore<UInt16DataStoreType>(dataStructure, "uint16", tDims, cDims, amPtr->getId());
  auto* uint32ArrayPtr = UInt32ArrayType::CreateWithStore<UInt32DataStoreType>(dataStructure, "uint32", tDims, cDims, amPtr->getId());
  auto* uint64ArrayPtr = UInt64ArrayType::CreateWithStore<UInt64DataStoreType>(dataStructure, "uint64", tDims, cDims, amPtr->getId());
  auto* float32ArrayPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "float32", tDims, cDims, amPtr->getId());
  auto* float64ArrayPtr = Float64ArrayType::CreateWithStore<Float64DataStoreType>(dataStructure, "float64", tDims, cDims, amPtr->getId());
  auto* boolArrayPtr = BoolArrayType::CreateWithStore<BoolDataStoreType>(dataStructure, "bool", tDims, cDims, amPtr->getId());

  SetArrayValues<int8>(*int8ArrayPtr);
  SetArrayValues<int16>(*int16ArrayPtr);
  SetArrayValues<int32>(*int32ArrayPtr);
  SetArrayValues<int64>(*int64ArrayPtr);
  SetArrayValues<uint8>(*uint8ArrayPtr);
  SetArrayValues<uint16>(*uint16ArrayPtr);
  SetArrayValues<uint32>(*uint32ArrayPtr);
  SetArrayValues<uint64>(*uint64ArrayPtr);
  SetArrayValues<float32>(*float32ArrayPtr);
  SetArrayValues<float64>(*float64ArrayPtr);
  SetArrayValues<bool>(*boolArrayPtr);

  return dataStructure;
}

/**
 * @brief Creates a single threshold for the filter to use.
 * @param arrayPath Input DataArray path
 * @param comparisonType type of comparison
 * @param value Value to threshold against
 * @param isInverted Should the threshold output be inverted
 * componentIndex Component index of the array to threshold against.
 */
ArrayThresholdSet CreateSingleThreshold(const DataPath& arrayPath, ArrayThreshold::ComparisonType comparisonType, double value, bool isInverted, int componentIndex)
{
  ArrayThresholdSet thresholdSet;
  auto threshold = std::make_shared<ArrayThreshold>();
  threshold->setArrayPath(arrayPath);
  threshold->setComparisonType(comparisonType);
  threshold->setComparisonValue(value);
  threshold->setComponentIndex(componentIndex);
  threshold->setInverted(isInverted);
  thresholdSet.setArrayThresholds({threshold});

  return thresholdSet;
}

/**
 * @brief Runs the MultiThresholdObjects filter on the provided threshold set
 * @param dataStructure
 * @param thresholdSet ThresholdSet to use for the MultiThresholdObjectsFilter
 */
void RunThresholdSetTest(DataStructure& dataStructure, const ArrayThresholdSet& thresholdSet)
{
  const auto scenario = GENERATE_COPY(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  MultiThresholdObjectsFilter filter;
  Arguments args;

  args.insertOrAssign(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key, std::make_any<ArrayThresholdSet>(thresholdSet));
  args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedDataName_Key, std::make_any<std::string>(k_ThresholdArrayName));
  args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedMaskType_Key, std::make_any<DataType>(DataType::boolean));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  // Execute the filter and check the result
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  // Require that the mask array only has one component
  const auto* thresholdArrayPtr = dataStructure.getDataAs<BoolArrayType>(k_ThresholdArrayPath);
  REQUIRE(thresholdArrayPtr != nullptr);

  REQUIRE(thresholdArrayPtr->getNumberOfComponents() == 1);
}

/**
 * @brief Runs the MultiThresholdObjects filter on the provided DataStructure using a single array threshold.
 * @param dataStructure
 * @param arrayPath Path to use for the threshold DataArray
 * @param comparisonType Type of comparison to perform
 * @param value Value to threshold against
 * @param isInverted should the output mask value be inverted
 * @param componentIndex Which component of the array the threshold should use.
 */
void RunSingleThresholdTest(DataStructure& dataStructure, const DataPath& arrayPath, ArrayThreshold::ComparisonType comparisonType, double value, bool isInverted, int32 componentIndex = 0)
{
  auto thresholdSet = CreateSingleThreshold(arrayPath, comparisonType, value, isInverted, componentIndex);
  RunThresholdSetTest(dataStructure, thresholdSet);
}

// Integer checks
bool ExpectedIntSingleComponentMask(ArrayThreshold::ComparisonType comparisonType, int32 i, double thresholdValue, bool isInverted)
{
  bool expected = false;

  // The filter truncates the comparison value to the input array's type and compares in that type, matching
  // legacy DREAM3D. A threshold of 5.5 against an int32 array therefore compares against 5.
  const int32 comparisonValue = static_cast<int32>(thresholdValue);

  switch(comparisonType)
  {
  case ArrayThreshold::ComparisonType::GreaterThan:
    expected = InputIntValue(i) > comparisonValue;
    break;
  case ArrayThreshold::ComparisonType::LessThan:
    expected = InputIntValue(i) < comparisonValue;
    break;
  case ArrayThreshold::ComparisonType::Operator_Equal:
    expected = InputIntValue(i) == comparisonValue;
    break;
  case ArrayThreshold::ComparisonType::Operator_NotEqual:
    expected = InputIntValue(i) != comparisonValue;
    break;
  }

  if(isInverted)
  {
    expected = !expected;
  }
  return expected;
}

void CheckIntTestDataSingleComponent(const DataStructure& dataStructure, ArrayThreshold::ComparisonType comparisonType, double thresholdValue, bool isInverted)
{
  const auto* thresholdArrayPtr = dataStructure.getDataAs<BoolArrayType>(k_ThresholdArrayPath);
  REQUIRE(thresholdArrayPtr != nullptr);

  const auto& thresholdStore = thresholdArrayPtr->getDataStoreRef();

  for(usize i = 0; i < k_TupleCount; i++)
  {
    REQUIRE(thresholdStore[i] == ExpectedIntSingleComponentMask(comparisonType, i, thresholdValue, isInverted));
  }
}

// Floating point checks
bool ExpectedFloatSingleComponentMask(ArrayThreshold::ComparisonType comparisonType, int32 i, double thresholdValue, bool isInverted)
{
  bool expected = false;

  // The target array is a Float32Array and the filter truncates the comparison value to the array's type
  // before comparing, so the oracle rounds both operands through float32 the same way. Comparing the raw
  // float64 values instead would diverge on exact-equality thresholds such as 0.03.
  const float32 inputValue = static_cast<float32>(InputFloatValue(i));
  const float32 comparisonValue = static_cast<float32>(thresholdValue);

  switch(comparisonType)
  {
  case ArrayThreshold::ComparisonType::GreaterThan:
    expected = inputValue > comparisonValue;
    break;
  case ArrayThreshold::ComparisonType::LessThan:
    expected = inputValue < comparisonValue;
    break;
  case ArrayThreshold::ComparisonType::Operator_Equal:
    expected = inputValue == comparisonValue;
    break;
  case ArrayThreshold::ComparisonType::Operator_NotEqual:
    expected = inputValue != comparisonValue;
    break;
  }

  if(isInverted)
  {
    expected = !expected;
  }
  return expected;
}

void CheckFloatTestDataSingleComponent(const DataStructure& dataStructure, ArrayThreshold::ComparisonType comparisonType, double thresholdValue, bool isInverted)
{
  const auto* thresholdArrayPtr = dataStructure.getDataAs<BoolArrayType>(k_ThresholdArrayPath);
  REQUIRE(thresholdArrayPtr != nullptr);

  const auto& thresholdStore = thresholdArrayPtr->getDataStoreRef();

  for(usize i = 0; i < k_TupleCount; i++)
  {
    REQUIRE(thresholdStore[i] == ExpectedFloatSingleComponentMask(comparisonType, i, thresholdValue, isInverted));
  }
}

// Multi-component checks
bool ExpectedIntMultiComponentMask(ArrayThreshold::ComparisonType comparisonType, int32 i, double thresholdValue, bool isInverted, int32 componentIndex)
{
  bool expected = false;

  // Same comparison-value truncation as the single-component int oracle above.
  const int32 comparisonValue = static_cast<int32>(thresholdValue);

  switch(comparisonType)
  {
  case ArrayThreshold::ComparisonType::GreaterThan:
    expected = InputIntComponentValue(i, componentIndex) > comparisonValue;
    break;
  case ArrayThreshold::ComparisonType::LessThan:
    expected = InputIntComponentValue(i, componentIndex) < comparisonValue;
    break;
  case ArrayThreshold::ComparisonType::Operator_Equal:
    expected = InputIntComponentValue(i, componentIndex) == comparisonValue;
    break;
  case ArrayThreshold::ComparisonType::Operator_NotEqual:
    expected = InputIntComponentValue(i, componentIndex) != comparisonValue;
    break;
  }

  if(isInverted)
  {
    expected = !expected;
  }
  return expected;
}

void CheckIntTestDataMultiComponent(const DataStructure& dataStructure, ArrayThreshold::ComparisonType comparisonType, double thresholdValue, bool isInverted, int32 componentIndex)
{
  const auto* thresholdArrayPtr = dataStructure.getDataAs<BoolArrayType>(k_ThresholdArrayPath);
  REQUIRE(thresholdArrayPtr != nullptr);

  const auto& thresholdStore = thresholdArrayPtr->getDataStoreRef();

  for(usize i = 0; i < k_TupleCount; i++)
  {
    REQUIRE(thresholdStore[i] == ExpectedIntMultiComponentMask(comparisonType, i, thresholdValue, isInverted, componentIndex));
  }
}

} // namespace

namespace multi_threshold_objects_vv
{

namespace
{
void CheckExemplar(const DataStructure& dataStructure, const std::array<bool, k_TupleCount>& exemplarMask)
{
  const auto* thresholdArrayPtr = dataStructure.getDataAs<BoolArrayType>(k_ThresholdArrayPath);
  REQUIRE(thresholdArrayPtr != nullptr);
  const auto& thresholdStore = thresholdArrayPtr->getDataStoreRef();

  for(usize i = 0; i < k_TupleCount; i++)
  {
    REQUIRE(thresholdStore[i] == exemplarMask[i]);
  }
}
} // namespace

TEST_CASE("SimplnxCore::MultiThresholdObjects V&V: Exemplar Single Thresholds: Int", "[SimplnxCore][MultiThresholdObjectsFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure = CreateTestDataStructure();
  const DataPath targetArray = k_TestArrayIntPath;
  double thresholdValue = 4.0;
  bool isInverted = false;

  RunSingleThresholdTest(dataStructure, targetArray, ArrayThreshold::ComparisonType::GreaterThan, thresholdValue, isInverted);
  CheckExemplar(dataStructure, k_ExemplarInt4);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::MultiThresholdObjects V&V: Exemplar Single Thresholds: Float", "[SimplnxCore][MultiThresholdObjectsFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure = CreateTestDataStructure();
  const DataPath targetArray = k_TestArrayFloatPath;
  double thresholdValue = 0.02;
  bool isInverted = false;

  RunSingleThresholdTest(dataStructure, targetArray, ArrayThreshold::ComparisonType::Operator_Equal, thresholdValue, isInverted);
  CheckExemplar(dataStructure, k_ExemplarFloat02);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::MultiThresholdObjects V&V: Valid Single Thresholds: Int", "[SimplnxCore][MultiThresholdObjectsFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure = CreateTestDataStructure();
  const DataPath targetArray = k_TestArrayIntPath;
  double thresholdValue = GENERATE(-1.0, 0.0, 1.0, 2.0, 3.0, 4.0, 22.0, 5.5);
  bool isInverted = GENERATE(false, true);

  SECTION("ArrayThreshold: >")
  {
    RunSingleThresholdTest(dataStructure, targetArray, ArrayThreshold::ComparisonType::GreaterThan, thresholdValue, isInverted);
    CheckIntTestDataSingleComponent(dataStructure, ArrayThreshold::ComparisonType::GreaterThan, thresholdValue, isInverted);
  }

  SECTION("ArrayThreshold: <")
  {
    RunSingleThresholdTest(dataStructure, targetArray, ArrayThreshold::ComparisonType::LessThan, thresholdValue, isInverted);
    CheckIntTestDataSingleComponent(dataStructure, ArrayThreshold::ComparisonType::LessThan, thresholdValue, isInverted);
  }

  SECTION("ArrayThreshold: ==")
  {
    RunSingleThresholdTest(dataStructure, targetArray, ArrayThreshold::ComparisonType::Operator_Equal, thresholdValue, isInverted);
    CheckIntTestDataSingleComponent(dataStructure, ArrayThreshold::ComparisonType::Operator_Equal, thresholdValue, isInverted);
  }
  SECTION("ArrayThreshold: !=")
  {
    RunSingleThresholdTest(dataStructure, targetArray, ArrayThreshold::ComparisonType::Operator_NotEqual, thresholdValue, isInverted);
    CheckIntTestDataSingleComponent(dataStructure, ArrayThreshold::ComparisonType::Operator_NotEqual, thresholdValue, isInverted);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::MultiThresholdObjects V&V: Valid Single Thresholds: Float", "[SimplnxCore][MultiThresholdObjectsFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure = CreateTestDataStructure();
  const DataPath targetArray = k_TestArrayFloatPath;
  double thresholdValue = GENERATE(0.0, 0.01, 0.02, 0.03, 0.04, 26.2);
  bool isInverted = GENERATE(false, true);

  SECTION("ArrayThreshold: >")
  {
    RunSingleThresholdTest(dataStructure, targetArray, ArrayThreshold::ComparisonType::GreaterThan, thresholdValue, isInverted);
    CheckFloatTestDataSingleComponent(dataStructure, ArrayThreshold::ComparisonType::GreaterThan, thresholdValue, isInverted);
  }

  SECTION("ArrayThreshold: <")
  {
    RunSingleThresholdTest(dataStructure, targetArray, ArrayThreshold::ComparisonType::LessThan, thresholdValue, isInverted);
    CheckFloatTestDataSingleComponent(dataStructure, ArrayThreshold::ComparisonType::LessThan, thresholdValue, isInverted);
  }

  SECTION("ArrayThreshold: ==")
  {
    RunSingleThresholdTest(dataStructure, targetArray, ArrayThreshold::ComparisonType::Operator_Equal, thresholdValue, isInverted);
    CheckFloatTestDataSingleComponent(dataStructure, ArrayThreshold::ComparisonType::Operator_Equal, thresholdValue, isInverted);
  }
  SECTION("ArrayThreshold: !=")
  {
    RunSingleThresholdTest(dataStructure, targetArray, ArrayThreshold::ComparisonType::Operator_NotEqual, thresholdValue, isInverted);
    CheckFloatTestDataSingleComponent(dataStructure, ArrayThreshold::ComparisonType::Operator_NotEqual, thresholdValue, isInverted);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::MultiThresholdObjects V&V: Valid Single Thresholds: Int Multi-Component", "[SimplnxCore][MultiThresholdObjectsFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure = CreateTestDataStructure();
  const DataPath targetArray = k_MultiComponentArrayPath;
  double thresholdValue = GENERATE(-1.0, 0.0, 1.0, 2.0, 3.0, 4.0, 22.0, 5.5);
  bool isInverted = GENERATE(false, true);
  int32 componentIndex = GENERATE(0, 1, 2);

  SECTION("ArrayThreshold: >")
  {
    RunSingleThresholdTest(dataStructure, targetArray, ArrayThreshold::ComparisonType::GreaterThan, thresholdValue, isInverted, componentIndex);
    CheckIntTestDataMultiComponent(dataStructure, ArrayThreshold::ComparisonType::GreaterThan, thresholdValue, isInverted, componentIndex);
  }

  SECTION("ArrayThreshold: <")
  {
    RunSingleThresholdTest(dataStructure, targetArray, ArrayThreshold::ComparisonType::LessThan, thresholdValue, isInverted, componentIndex);
    CheckIntTestDataMultiComponent(dataStructure, ArrayThreshold::ComparisonType::LessThan, thresholdValue, isInverted, componentIndex);
  }

  SECTION("ArrayThreshold: ==")
  {
    RunSingleThresholdTest(dataStructure, targetArray, ArrayThreshold::ComparisonType::Operator_Equal, thresholdValue, isInverted, componentIndex);
    CheckIntTestDataMultiComponent(dataStructure, ArrayThreshold::ComparisonType::Operator_Equal, thresholdValue, isInverted, componentIndex);
  }
  SECTION("ArrayThreshold: !=")
  {
    RunSingleThresholdTest(dataStructure, targetArray, ArrayThreshold::ComparisonType::Operator_NotEqual, thresholdValue, isInverted, componentIndex);
    CheckIntTestDataMultiComponent(dataStructure, ArrayThreshold::ComparisonType::Operator_NotEqual, thresholdValue, isInverted, componentIndex);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

namespace
{
/**
 * @brief Creates a single threshold for the filter to use.
 * @param arrayPath Input DataArray path
 * @param comparisonType type of comparison
 * @param value Value to threshold against
 * @param isInverted Should the threshold output be inverted
 * componentIndex Component index of the array to threshold against.
 * unionOperator Union operator to apply on the threshold. Defaults to And
 */
std::shared_ptr<ArrayThreshold> CreateArrayThreshold(const DataPath& arrayPath, ArrayThreshold::ComparisonType comparisonType, double value, bool isInverted, int componentIndex,
                                                     ArrayThreshold::UnionOperator unionOperator = ArrayThreshold::UnionOperator::And)
{
  auto threshold = std::make_shared<ArrayThreshold>();
  threshold->setArrayPath(arrayPath);
  threshold->setComparisonType(comparisonType);
  threshold->setComparisonValue(value);
  threshold->setComponentIndex(componentIndex);
  threshold->setInverted(isInverted);
  threshold->setUnionOperator(unionOperator);

  return threshold;
}

ArrayThresholdSet CreateThresholdSet1()
{
  ArrayThresholdSet thresholdSet;

  // Threshold: Int > 2
  auto threshold1 = CreateArrayThreshold(k_TestArrayIntPath, ArrayThreshold::ComparisonType::GreaterThan, 2.0, false, 0, ArrayThreshold::UnionOperator::And);
  // Threshold: Float < 0.025
  auto threshold2 = CreateArrayThreshold(k_TestArrayFloatPath, ArrayThreshold::ComparisonType::LessThan, 0.025, false, 0, ArrayThreshold::UnionOperator::And);
  // Threshold: Int[1] > 0.0 : inverted
  auto threshold3 = CreateArrayThreshold(k_MultiComponentArrayPath, ArrayThreshold::ComparisonType::GreaterThan, 0.0, true, 1, ArrayThreshold::UnionOperator::And);

  thresholdSet.setArrayThresholds({threshold1, threshold2, threshold3});

  return thresholdSet;
}

bool ExpectedThresholdSet1Mask(usize index, bool inverted)
{
  bool expectedThreshold1 = ExpectedIntSingleComponentMask(ArrayThreshold::ComparisonType::GreaterThan, static_cast<int32>(index), 2.0, false);
  bool expectedThreshold2 = ExpectedFloatSingleComponentMask(ArrayThreshold::ComparisonType::LessThan, static_cast<int32>(index), 0.025, false);
  bool expectedThreshold3 = ExpectedIntMultiComponentMask(ArrayThreshold::ComparisonType::GreaterThan, static_cast<int32>(index), 0.0, true, 1);

  bool expected = expectedThreshold1 && expectedThreshold2 && expectedThreshold3;
  if(inverted)
  {
    expected = !expected;
  }
  return expected;
}

ArrayThresholdSet CreateThresholdSet2()
{
  ArrayThresholdSet thresholdSet;

  // Threshold: Int == 1
  auto threshold1 = CreateArrayThreshold(k_TestArrayIntPath, ArrayThreshold::ComparisonType::Operator_Equal, 1.0, false, 0, ArrayThreshold::UnionOperator::And);
  // Threshold: Float != 5.0
  auto threshold2 = CreateArrayThreshold(k_TestArrayFloatPath, ArrayThreshold::ComparisonType::Operator_NotEqual, 5.0, false, 0, ArrayThreshold::UnionOperator::Or);
  // Threshold: Int[0] < 0.0 : inverted
  auto threshold3 = CreateArrayThreshold(k_MultiComponentArrayPath, ArrayThreshold::ComparisonType::LessThan, 0.0, true, 0, ArrayThreshold::UnionOperator::And);

  thresholdSet.setArrayThresholds({threshold1, threshold2, threshold3});

  return thresholdSet;
}

bool ExpectedThresholdSet2Mask(usize index, bool inverted)
{
  bool expectedThreshold1 = ExpectedIntSingleComponentMask(ArrayThreshold::ComparisonType::Operator_Equal, static_cast<int32>(index), 1.0, false);
  bool expectedThreshold2 = ExpectedFloatSingleComponentMask(ArrayThreshold::ComparisonType::Operator_NotEqual, static_cast<int32>(index), 5.0, false);
  bool expectedThreshold3 = ExpectedIntMultiComponentMask(ArrayThreshold::ComparisonType::LessThan, static_cast<int32>(index), 0.0, true, 0);

  bool expected = (expectedThreshold1 || expectedThreshold2) && expectedThreshold3;
  if(inverted)
  {
    expected = !expected;
  }
  return expected;
}

ArrayThresholdSet CreateThresholdSet3()
{
  ArrayThresholdSet thresholdSet;

  auto set1 = std::make_shared<ArrayThresholdSet>(CreateThresholdSet1());
  auto set2 = std::make_shared<ArrayThresholdSet>(CreateThresholdSet2());

  thresholdSet.setArrayThresholds({set1, set2});

  return thresholdSet;
}

ArrayThresholdSet CreateThresholdSet4()
{
  ArrayThresholdSet thresholdSet;

  auto set1 = std::make_shared<ArrayThresholdSet>(CreateThresholdSet1());
  auto set2 = std::make_shared<ArrayThresholdSet>(CreateThresholdSet2());
  set2->setUnionOperator(ArrayThreshold::UnionOperator::Or);

  thresholdSet.setArrayThresholds({set1, set2});

  return thresholdSet;
}

ArrayThresholdSet CreateThresholdSet5()
{
  ArrayThresholdSet thresholdSet;

  auto set1 = std::make_shared<ArrayThresholdSet>(CreateThresholdSet1());
  auto set2 = std::make_shared<ArrayThresholdSet>(CreateThresholdSet2());
  set2->setUnionOperator(ArrayThreshold::UnionOperator::Or);
  set2->setInverted(true);

  thresholdSet.setArrayThresholds({set1, set2});

  return thresholdSet;
}

/**
 * @brief Creates a ThresholdSet whose children mix a leaf ArrayThreshold with a sibling nested ArrayThresholdSet.
 *
 * This is the shape that triggered MultiThresholdObjectsFilter-D1, where the mask came back all-false
 * regardless of input. Every other CreateThresholdSet* helper passes either all leaves or all nested sets, so
 * this shape had no in-repo coverage.
 */
ArrayThresholdSet CreateThresholdSet6()
{
  ArrayThresholdSet thresholdSet;

  // Threshold: Int > 2
  auto leafThreshold = CreateArrayThreshold(k_TestArrayIntPath, ArrayThreshold::ComparisonType::GreaterThan, 2.0, false, 0, ArrayThreshold::UnionOperator::And);
  auto nestedSet = std::make_shared<ArrayThresholdSet>(CreateThresholdSet2());

  thresholdSet.setArrayThresholds({leafThreshold, nestedSet});

  return thresholdSet;
}

/**
 * @brief Creates a ThresholdSet mixing a leaf ArrayThreshold with a sibling *inverted* nested ArrayThresholdSet.
 *
 * This is the shape that triggered MultiThresholdObjectsFilter-D2, where inversion of a nested set reversed
 * the tuple order instead of flipping each tuple's value.
 */
ArrayThresholdSet CreateThresholdSet7()
{
  ArrayThresholdSet thresholdSet;

  // Threshold: Int > 2
  auto leafThreshold = CreateArrayThreshold(k_TestArrayIntPath, ArrayThreshold::ComparisonType::GreaterThan, 2.0, false, 0, ArrayThreshold::UnionOperator::And);
  auto nestedSet = std::make_shared<ArrayThresholdSet>(CreateThresholdSet2());
  nestedSet->setUnionOperator(ArrayThreshold::UnionOperator::Or);
  nestedSet->setInverted(true);

  thresholdSet.setArrayThresholds({leafThreshold, nestedSet});

  return thresholdSet;
}

void CheckThresholdSet1(DataStructure& dataStructure, bool inverted)
{
  const auto* thresholdArrayPtr = dataStructure.getDataAs<BoolArrayType>(k_ThresholdArrayPath);
  REQUIRE(thresholdArrayPtr != nullptr);

  const auto& thresholdStore = thresholdArrayPtr->getDataStoreRef();

  for(usize i = 0; i < k_TupleCount; i++)
  {
    REQUIRE(thresholdStore[i] == ExpectedThresholdSet1Mask(i, inverted));
  }
}

void CheckThresholdSet2(DataStructure& dataStructure, bool inverted)
{
  const auto* thresholdArrayPtr = dataStructure.getDataAs<BoolArrayType>(k_ThresholdArrayPath);
  REQUIRE(thresholdArrayPtr != nullptr);

  const auto& thresholdStore = thresholdArrayPtr->getDataStoreRef();

  for(usize i = 0; i < k_TupleCount; i++)
  {
    REQUIRE(thresholdStore[i] == ExpectedThresholdSet2Mask(i, inverted));
  }
}

void CheckThresholdSet3(DataStructure& dataStructure, bool inverted)
{
  const auto* thresholdArrayPtr = dataStructure.getDataAs<BoolArrayType>(k_ThresholdArrayPath);
  REQUIRE(thresholdArrayPtr != nullptr);

  const auto& thresholdStore = thresholdArrayPtr->getDataStoreRef();

  for(usize i = 0; i < k_TupleCount; i++)
  {
    bool expectedMask1 = ExpectedThresholdSet1Mask(i, false);
    bool expectedMask2 = ExpectedThresholdSet2Mask(i, false);

    bool expected = expectedMask1 && expectedMask2;
    if(inverted)
    {
      expected = !expected;
    }

    REQUIRE(thresholdStore[i] == expected);
  }
}

void CheckThresholdSet4(DataStructure& dataStructure, bool inverted)
{
  const auto* thresholdArrayPtr = dataStructure.getDataAs<BoolArrayType>(k_ThresholdArrayPath);
  REQUIRE(thresholdArrayPtr != nullptr);

  const auto& thresholdStore = thresholdArrayPtr->getDataStoreRef();

  for(usize i = 0; i < k_TupleCount; i++)
  {
    bool expectedMask1 = ExpectedThresholdSet1Mask(i, false);
    bool expectedMask2 = ExpectedThresholdSet2Mask(i, false);

    bool expected = expectedMask1 || expectedMask2;
    if(inverted)
    {
      expected = !expected;
    }

    REQUIRE(thresholdStore[i] == expected);
  }
}

void CheckThresholdSet5(DataStructure& dataStructure, bool inverted)
{
  const auto* thresholdArrayPtr = dataStructure.getDataAs<BoolArrayType>(k_ThresholdArrayPath);
  REQUIRE(thresholdArrayPtr != nullptr);

  const auto& thresholdStore = thresholdArrayPtr->getDataStoreRef();

  for(usize i = 0; i < k_TupleCount; i++)
  {
    bool expectedMask1 = ExpectedThresholdSet1Mask(i, false);
    bool expectedMask2 = ExpectedThresholdSet2Mask(i, true);

    bool expected = expectedMask1 || expectedMask2;
    if(inverted)
    {
      expected = !expected;
    }

    REQUIRE(thresholdStore[i] == expected);
  }
}

void CheckThresholdSet6(DataStructure& dataStructure, bool inverted)
{
  const auto* thresholdArrayPtr = dataStructure.getDataAs<BoolArrayType>(k_ThresholdArrayPath);
  REQUIRE(thresholdArrayPtr != nullptr);

  const auto& thresholdStore = thresholdArrayPtr->getDataStoreRef();

  for(usize i = 0; i < k_TupleCount; i++)
  {
    // The leaf is the first child, so it seeds the set's accumulator; the nested set then combines with its
    // own And union operator.
    bool expectedLeaf = ExpectedIntSingleComponentMask(ArrayThreshold::ComparisonType::GreaterThan, static_cast<int32>(i), 2.0, false);
    bool expectedNested = ExpectedThresholdSet2Mask(i, false);

    bool expected = expectedLeaf && expectedNested;
    if(inverted)
    {
      expected = !expected;
    }

    REQUIRE(thresholdStore[i] == expected);
  }
}

void CheckThresholdSet7(DataStructure& dataStructure, bool inverted)
{
  const auto* thresholdArrayPtr = dataStructure.getDataAs<BoolArrayType>(k_ThresholdArrayPath);
  REQUIRE(thresholdArrayPtr != nullptr);

  const auto& thresholdStore = thresholdArrayPtr->getDataStoreRef();

  for(usize i = 0; i < k_TupleCount; i++)
  {
    bool expectedLeaf = ExpectedIntSingleComponentMask(ArrayThreshold::ComparisonType::GreaterThan, static_cast<int32>(i), 2.0, false);
    // The nested set is inverted, which must flip each tuple's value rather than reverse the tuple order.
    bool expectedNested = ExpectedThresholdSet2Mask(i, true);

    bool expected = expectedLeaf || expectedNested;
    if(inverted)
    {
      expected = !expected;
    }

    REQUIRE(thresholdStore[i] == expected);
  }
}
} // namespace

TEST_CASE("SimplnxCore::MultiThresholdObjects V&V: Valid Threshold Sets", "[SimplnxCore][MultiThresholdObjectsFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure = CreateTestDataStructure();
  bool isInverted = GENERATE(false, true);

  SECTION("ArraySet 1")
  {
    auto thresholdSet = CreateThresholdSet1();
    thresholdSet.setInverted(isInverted);
    RunThresholdSetTest(dataStructure, thresholdSet);
    CheckThresholdSet1(dataStructure, isInverted);
  }

  SECTION("ArraySet 2")
  {
    auto thresholdSet = CreateThresholdSet2();
    thresholdSet.setInverted(isInverted);
    RunThresholdSetTest(dataStructure, thresholdSet);
    CheckThresholdSet2(dataStructure, isInverted);
  }

  SECTION("ArraySet 3")
  {
    auto thresholdSet = CreateThresholdSet3();
    thresholdSet.setInverted(isInverted);
    RunThresholdSetTest(dataStructure, thresholdSet);
    CheckThresholdSet3(dataStructure, isInverted);
  }

  SECTION("ArraySet 4")
  {
    auto thresholdSet = CreateThresholdSet4();
    thresholdSet.setInverted(isInverted);
    RunThresholdSetTest(dataStructure, thresholdSet);
    CheckThresholdSet4(dataStructure, isInverted);
  }

  SECTION("ArraySet 5")
  {
    auto thresholdSet = CreateThresholdSet5();
    thresholdSet.setInverted(isInverted);
    RunThresholdSetTest(dataStructure, thresholdSet);
    CheckThresholdSet5(dataStructure, isInverted);
  }

  // Regression coverage for MultiThresholdObjectsFilter-D1: a set mixing a leaf threshold with a sibling
  // nested set produced an all-false mask regardless of input.
  SECTION("ArraySet 6: leaf + nested set")
  {
    auto thresholdSet = CreateThresholdSet6();
    thresholdSet.setInverted(isInverted);
    RunThresholdSetTest(dataStructure, thresholdSet);
    CheckThresholdSet6(dataStructure, isInverted);
  }

  // Regression coverage for MultiThresholdObjectsFilter-D2: an inverted nested set reversed the tuple order
  // instead of flipping each tuple's value.
  SECTION("ArraySet 7: leaf + inverted nested set")
  {
    auto thresholdSet = CreateThresholdSet7();
    thresholdSet.setInverted(isInverted);
    RunThresholdSetTest(dataStructure, thresholdSet);
    CheckThresholdSet7(dataStructure, isInverted);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

// Invalid executions

TEST_CASE("SimplnxCore::MultiThresholdObjects V&V: Invalid Execution", "[SimplnxCore][MultiThresholdObjectsFilter]")
{
  MultiThresholdObjectsFilter filter;
  DataStructure dataStructure = CreateTestDataStructure();
  Arguments args;
  args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedDataName_Key, std::make_any<std::string>(k_ThresholdArrayName));

  int32 expectedCode = 0;
  SECTION("Empty ArrayThresholdSet")
  {
    expectedCode = -4000;
    ArrayThresholdSet thresholdSet;

    args.insertOrAssign(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key, std::make_any<ArrayThresholdSet>(thresholdSet));
  }
  SECTION("Empty ArrayThreshold DataPath")
  {
    expectedCode = filter_parameter::constants::k_ValidateEmptyValue;
    ArrayThresholdSet thresholdSet;
    auto threshold = std::make_shared<ArrayThreshold>();
    threshold->setComparisonType(ArrayThreshold::ComparisonType::GreaterThan);
    threshold->setComparisonValue(0.1);
    thresholdSet.setArrayThresholds({threshold});

    args.insertOrAssign(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key, std::make_any<ArrayThresholdSet>(thresholdSet));
  }
  SECTION("Out of Bounds Component Index")
  {
    expectedCode = MultiThresholdObjectsFilter::ErrorCodes::InvalidComponentIndex;
    ArrayThresholdSet thresholdSet;
    auto threshold = std::make_shared<ArrayThreshold>();
    threshold->setArrayPath(k_TestArrayFloatPath);
    threshold->setComparisonType(ArrayThreshold::ComparisonType::GreaterThan);
    threshold->setComparisonValue(0.1);
    threshold->setComponentIndex(1);
    thresholdSet.setArrayThresholds({threshold});

    args.insertOrAssign(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key, std::make_any<ArrayThresholdSet>(thresholdSet));
  }
  SECTION("Mismatching Tuples in Threshold Arrays")
  {
    expectedCode = MultiThresholdObjectsFilter::ErrorCodes::UnequalTuples;
    ArrayThresholdSet thresholdSet;
    auto threshold1 = std::make_shared<ArrayThreshold>();
    threshold1->setArrayPath(k_TestArrayFloatPath);
    threshold1->setComparisonType(ArrayThreshold::ComparisonType::GreaterThan);
    threshold1->setComparisonValue(0.1);
    auto threshold2 = std::make_shared<ArrayThreshold>();
    threshold2->setArrayPath(k_MismatchingTuplesArrayPath);
    threshold2->setComparisonType(ArrayThreshold::ComparisonType::GreaterThan);
    threshold2->setComparisonValue(0.1);
    thresholdSet.setArrayThresholds({threshold1, threshold2});

    args.insertOrAssign(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key, std::make_any<ArrayThresholdSet>(thresholdSet));
  }

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors().size() == 1);
  CHECK(preflightResult.output_actions.errors().front().code == expectedCode);

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE(executeResult.result.errors().size() == 1);
  CHECK(executeResult.result.errors().front().code == expectedCode);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEMPLATE_TEST_CASE("SimplnxCore::MultiThresholdObjects V&V: Invalid Execution - Out of Bounds Custom Values", "[SimplnxCore][MultiThresholdObjectsFilter]", int8, uint8, int16, uint16, int32, uint32,
                   int64, uint64, float32, float64)
{
  const bool customTrue = GENERATE(false, true);
  CAPTURE(customTrue);
  const float64 minimum = static_cast<float64>(std::numeric_limits<TestType>::lowest());
  float64 value = 0;
  bool valid = false;
  SECTION("Minimum is valid")
  {
    value = minimum;
    valid = true;
  }
  SECTION("Below minimum")
  {
    value = std::nextafter(minimum, -std::numeric_limits<float64>::infinity());
  }
  if constexpr(std::is_integral_v<TestType> && sizeof(TestType) == 8)
  {
    // The first invalid integer is an exact power of two. The preceding double fits.
    constexpr float64 k_FirstInvalid = std::is_signed_v<TestType> ? 0x1p63 : 0x1p64;
    SECTION("Largest representable input is valid")
    {
      value = std::nextafter(k_FirstInvalid, 0.0);
      valid = true;
    }
    SECTION("One past integer maximum")
    {
      value = k_FirstInvalid;
    }
  }
  else
  {
    const float64 maximum = static_cast<float64>(std::numeric_limits<TestType>::max());
    SECTION("Maximum is valid")
    {
      value = maximum;
      valid = true;
    }
    SECTION("Above maximum")
    {
      value = std::nextafter(maximum, std::numeric_limits<float64>::infinity());
    }
  }
  SECTION("NaN is rejected by the parameter")
  {
    value = std::numeric_limits<float64>::quiet_NaN();
  }

  MultiThresholdObjectsFilter filter;
  DataStructure dataStructure = CreateTestDataStructure();
  Arguments args;
  ArrayThresholdSet thresholdSet;
  auto threshold = std::make_shared<ArrayThreshold>();
  threshold->setArrayPath(k_TestArrayIntPath);
  threshold->setComparisonType(ArrayThreshold::ComparisonType::GreaterThan);
  threshold->setComparisonValue(15);
  thresholdSet.setArrayThresholds({threshold});

  args.insertOrAssign(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key, std::make_any<ArrayThresholdSet>(thresholdSet));
  args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedDataName_Key, std::make_any<std::string>(k_ThresholdArrayName));
  args.insertOrAssign(customTrue ? MultiThresholdObjectsFilter::k_UseCustomTrueValue : MultiThresholdObjectsFilter::k_UseCustomFalseValue, std::make_any<bool>(true));
  args.insertOrAssign(customTrue ? MultiThresholdObjectsFilter::k_CustomTrueValue : MultiThresholdObjectsFilter::k_CustomFalseValue, std::make_any<float64>(value));
  args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedMaskType_Key, std::make_any<DataType>(GetDataType<TestType>()));
  CAPTURE(value, valid);
  const auto preflight = filter.preflight(dataStructure, args);
  if(valid)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(preflight.output_actions);
    REQUIRE(preflight.output_actions.errors().size() == 1);
    // The parameter rejects values that are not finite before the filter checks the mask type range.
    const int64 rangeCode = customTrue ? MultiThresholdObjectsFilter::ErrorCodes::CustomTrueOutOfBounds : MultiThresholdObjectsFilter::ErrorCodes::CustomFalseOutOfBounds;
    CHECK(preflight.output_actions.errors().front().code == (std::isfinite(value) ? rangeCode : int64{k_NumberNotFinite}));
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::MultiThresholdObjects V&V: Invalid Execution - Boolean Custom Values", "[SimplnxCore][MultiThresholdObjectsFilter]")
{
  unit_test::LoadPlugins();

  MultiThresholdObjectsFilter filter;
  DataStructure dataStructure = CreateTestDataStructure();
  Arguments args;

  int32 code = 0;

  SECTION("Custom True Value")
  {
    code = MultiThresholdObjectsFilter::ErrorCodes::CustomTrueWithBoolean;
    args.insertOrAssign(MultiThresholdObjectsFilter::k_UseCustomTrueValue, std::make_any<bool>(true));
  }

  SECTION("Custom False Value")
  {
    code = MultiThresholdObjectsFilter::ErrorCodes::CustomFalseWithBoolean;
    args.insertOrAssign(MultiThresholdObjectsFilter::k_UseCustomFalseValue, std::make_any<bool>(true));
  }

  ArrayThresholdSet thresholdSet;
  auto threshold = std::make_shared<ArrayThreshold>();
  threshold->setArrayPath(k_TestArrayIntPath);
  threshold->setComparisonType(ArrayThreshold::ComparisonType::GreaterThan);
  threshold->setComparisonValue(15);
  thresholdSet.setArrayThresholds({threshold});

  args.insertOrAssign(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key, std::make_any<ArrayThresholdSet>(thresholdSet));
  args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedDataName_Key, std::make_any<std::string>(k_ThresholdArrayName));
  args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedMaskType_Key, std::make_any<DataType>(DataType::boolean));

  // Preflight the filter
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors().size() == 1);
  REQUIRE(preflightResult.output_actions.errors()[0].code == code);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

// DataType checks

namespace
{
template <typename T>
void CheckMaskValues(const DataStructure& dataStructure, const DataPath& thresholdArrayPath)
{
  auto* thresholdArrayPtr = dataStructure.getDataAs<DataArray<T>>(thresholdArrayPath);
  REQUIRE(thresholdArrayPtr != nullptr);

  auto& thresholdStore = thresholdArrayPtr->getDataStoreRef();

  // Tuples below k_MaskTypeFirstTrueTuple are false and the rest are true. The split is taken from the
  // fixture constants so that changing k_TupleCount cannot silently make one of the two branches unreachable.
  for(usize i = 0; i < k_TupleCount; i++)
  {
    if(i < k_MaskTypeFirstTrueTuple)
    {
      REQUIRE(thresholdStore[i] == static_cast<T>(0));
    }
    else
    {
      REQUIRE(thresholdStore[i] == static_cast<T>(1));
    }
  }
}

template <typename T>
void RunMaskTypeFilter(MultiThresholdObjectsFilter& filter, Arguments& args, DataStructure& dataStructure)
{
  const auto scenario = GENERATE_COPY(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  // Execute the filter and check the result
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  CheckMaskValues<T>(dataStructure, k_ThresholdArrayPath);
}
} // namespace

TEST_CASE("SimplnxCore::MultiThresholdObjects V&V: Valid Execution, Mask DataType", "[SimplnxCore][MultiThresholdObjectsFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure = CreateTestDataStructure();

  // Shared filter setup
  MultiThresholdObjectsFilter filter;
  Arguments args;

  ArrayThresholdSet thresholdSet;
  auto threshold = std::make_shared<ArrayThreshold>();
  threshold->setArrayPath(k_TestArrayFloatPath);
  threshold->setComparisonType(ArrayThreshold::ComparisonType::GreaterThan);
  threshold->setComparisonValue(k_MaskTypeComparisonValue);
  thresholdSet.setArrayThresholds({threshold});

  args.insertOrAssign(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key, std::make_any<ArrayThresholdSet>(thresholdSet));
  args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedDataName_Key, std::make_any<std::string>(k_ThresholdArrayName));

  // Signed
  SECTION("Int8 Threshold")
  {
    args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedMaskType_Key, std::make_any<DataType>(DataType::int8));

    RunMaskTypeFilter<int8>(filter, args, dataStructure);
  }

  SECTION("Int16 Threshold")
  {
    args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedMaskType_Key, std::make_any<DataType>(DataType::int16));

    RunMaskTypeFilter<int16>(filter, args, dataStructure);
  }

  SECTION("Int32 Threshold")
  {
    args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedMaskType_Key, std::make_any<DataType>(DataType::int32));

    RunMaskTypeFilter<int32>(filter, args, dataStructure);
  }

  SECTION("Int64 Threshold")
  {
    args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedMaskType_Key, std::make_any<DataType>(DataType::int64));

    RunMaskTypeFilter<int64>(filter, args, dataStructure);
  }

  // Unsigned
  SECTION("UInt8 Threshold")
  {
    args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedMaskType_Key, std::make_any<DataType>(DataType::uint8));

    RunMaskTypeFilter<uint8>(filter, args, dataStructure);
  }

  SECTION("UInt16 Threshold")
  {
    args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedMaskType_Key, std::make_any<DataType>(DataType::uint16));

    RunMaskTypeFilter<uint16>(filter, args, dataStructure);
  }

  SECTION("UInt32 Threshold")
  {
    args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedMaskType_Key, std::make_any<DataType>(DataType::uint32));

    RunMaskTypeFilter<uint32>(filter, args, dataStructure);
  }

  SECTION("UInt64 Threshold")
  {
    args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedMaskType_Key, std::make_any<DataType>(DataType::uint64));

    RunMaskTypeFilter<uint64>(filter, args, dataStructure);
  }

  // Floating Point
  SECTION("Float32 Threshold")
  {
    args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedMaskType_Key, std::make_any<DataType>(DataType::float32));

    RunMaskTypeFilter<float32>(filter, args, dataStructure);
  }

  SECTION("Float64 Threshold")
  {
    args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedMaskType_Key, std::make_any<DataType>(DataType::float64));

    RunMaskTypeFilter<float64>(filter, args, dataStructure);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

namespace
{
void TestMaskOutputForInputType(Int8AbstractDataStoreType& mask, float64 comparisonValue)
{
  usize count = mask.size();
  for(usize i = 0; i < count; i++)
  {
    int8 targetValue = (static_cast<float64>(i) < comparisonValue) ? 1 : 0;
    REQUIRE(mask[i] == targetValue);
  }
}
void TestMaskOutputForBoolInputType(Int8AbstractDataStoreType& mask, float64 comparisonValue)
{
  usize count = mask.size();
  for(usize i = 0; i < count; i++)
  {
    int8 targetValue = (static_cast<float64>(static_cast<bool>(i)) < comparisonValue) ? 1 : 0;
    REQUIRE(mask[i] == targetValue);
  }
}
} // namespace

TEST_CASE("SimplnxCore::MultiThresholdObjects V&V: Valid Execution, Input Array DataType", "[SimplnxCore][MultiThresholdObjectsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  unit_test::LoadPlugins();

  DataStructure dataStructure = CreateTestDataStructure2();

  float64 comparisonValue = 3.0;
  DataPath matrixPath({k_ImageGeometry, k_CellData});
  bool isBoolInput = false;

  // Shared filter setup
  MultiThresholdObjectsFilter filter;
  Arguments args;

  ArrayThresholdSet thresholdSet;
  auto threshold = std::make_shared<ArrayThreshold>();
  threshold->setComparisonType(ArrayThreshold::ComparisonType::LessThan);
  threshold->setComparisonValue(comparisonValue);
  thresholdSet.setArrayThresholds({threshold});

  // Signed
  SECTION("Int8")
  {
    threshold->setArrayPath(matrixPath.createChildPath("int8"));
    args.insertOrAssign(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key, std::make_any<ArrayThresholdSet>(thresholdSet));
  }
  SECTION("Int16")
  {
    threshold->setArrayPath(matrixPath.createChildPath("int16"));
    args.insertOrAssign(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key, std::make_any<ArrayThresholdSet>(thresholdSet));
  }
  SECTION("Int32")
  {
    threshold->setArrayPath(matrixPath.createChildPath("int32"));
    args.insertOrAssign(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key, std::make_any<ArrayThresholdSet>(thresholdSet));
  }
  SECTION("Int64")
  {
    threshold->setArrayPath(matrixPath.createChildPath("int64"));
    args.insertOrAssign(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key, std::make_any<ArrayThresholdSet>(thresholdSet));
  }
  // Unsigned
  SECTION("UInt8")
  {
    threshold->setArrayPath(matrixPath.createChildPath("uint8"));
    args.insertOrAssign(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key, std::make_any<ArrayThresholdSet>(thresholdSet));
  }
  SECTION("UInt16")
  {
    threshold->setArrayPath(matrixPath.createChildPath("uint16"));
    args.insertOrAssign(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key, std::make_any<ArrayThresholdSet>(thresholdSet));
  }
  SECTION("UInt32")
  {
    threshold->setArrayPath(matrixPath.createChildPath("uint32"));
    args.insertOrAssign(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key, std::make_any<ArrayThresholdSet>(thresholdSet));
  }
  SECTION("UInt64")
  {
    threshold->setArrayPath(matrixPath.createChildPath("uint64"));
    args.insertOrAssign(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key, std::make_any<ArrayThresholdSet>(thresholdSet));
  }
  // Floating Point
  SECTION("Float32")
  {
    threshold->setArrayPath(matrixPath.createChildPath("float32"));
    args.insertOrAssign(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key, std::make_any<ArrayThresholdSet>(thresholdSet));
  }
  SECTION("Float64")
  {
    threshold->setArrayPath(matrixPath.createChildPath("float64"));
    args.insertOrAssign(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key, std::make_any<ArrayThresholdSet>(thresholdSet));
  }
  // Bool
  SECTION("Boolean")
  {
    threshold->setArrayPath(matrixPath.createChildPath("bool"));
    comparisonValue = 0.9;
    threshold->setComparisonValue(comparisonValue);
    args.insertOrAssign(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key, std::make_any<ArrayThresholdSet>(thresholdSet));
    isBoolInput = true;
  }

  args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedDataName_Key, std::make_any<std::string>(k_ThresholdArrayName));
  args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedMaskType_Key, std::make_any<DataType>(DataType::int8));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  // Execute the filter and check the result
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  auto* maskArrayPtr = dataStructure.getDataAs<Int8ArrayType>(matrixPath.createChildPath(k_ThresholdArrayName));
  REQUIRE(maskArrayPtr != nullptr);
  auto& maskStore = maskArrayPtr->getDataStoreRef();
  // Bool input
  if(isBoolInput)
  {
    TestMaskOutputForBoolInputType(maskStore, comparisonValue);
  }
  else
  {
    TestMaskOutputForInputType(maskStore, comparisonValue);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::MultiThresholdObjectsFilter V&V: SIMPL Nested Set Conversion", "[SimplnxCore][MultiThresholdObjectsFilter][BackwardsCompatibility]")
{
  // A legacy "Threshold Objects (Advanced)" pipeline whose thresholds are a leaf sibling to an inverted
  // nested set, with the nested set's children joined by Or:
  //
  //   Int32 > 20 AND NOT( Float32 < 0.8 OR Int32 == 55 )
  //
  // The conversion used to flatten the nested set into the parent list and drop every union operator, which
  // silently turned this into a four-way AND over the leaves. Both the nesting and the Or must survive.
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / "6_5" / "MultiThresholdObjectsFilter_Nested.json";

  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<MultiThresholdObjectsFilter>::uuid);
  auto thresholds = args.value<ArrayThresholdSet>(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key);

  auto topLevel = thresholds.getArrayThresholds();
  REQUIRE(topLevel.size() == 2);

  // Child 0: the leaf. SIMPL encodes GreaterThan as 1 and SIMPLNX as 0, so the operator must be swapped.
  auto leaf = std::dynamic_pointer_cast<ArrayThreshold>(topLevel[0]);
  REQUIRE(leaf != nullptr);
  CHECK(leaf->getComparisonType() == ArrayThreshold::ComparisonType::GreaterThan);
  CHECK(leaf->getComparisonValue() == 20.0);
  CHECK(leaf->getArrayPath() == DataPath({"DataContainer", "CellData", "Int32"}));

  // Child 1: the nested set must still be a set, still inverted, and still hold both of its own children.
  auto nestedSet = std::dynamic_pointer_cast<ArrayThresholdSet>(topLevel[1]);
  REQUIRE(nestedSet != nullptr);
  CHECK(nestedSet->isInverted());
  CHECK(nestedSet->getUnionOperator() == IArrayThreshold::UnionOperator::And);

  auto nestedChildren = nestedSet->getArrayThresholds();
  REQUIRE(nestedChildren.size() == 2);

  auto nestedFirst = std::dynamic_pointer_cast<ArrayThreshold>(nestedChildren[0]);
  REQUIRE(nestedFirst != nullptr);
  CHECK(nestedFirst->getComparisonType() == ArrayThreshold::ComparisonType::LessThan);
  CHECK(nestedFirst->getComparisonValue() == 0.8);

  // The Or joining the nested set's children is the part the old flattening pass discarded.
  auto nestedSecond = std::dynamic_pointer_cast<ArrayThreshold>(nestedChildren[1]);
  REQUIRE(nestedSecond != nullptr);
  CHECK(nestedSecond->getComparisonType() == ArrayThreshold::ComparisonType::Operator_Equal);
  CHECK(nestedSecond->getComparisonValue() == 55.0);
  CHECK(nestedSecond->getUnionOperator() == IArrayThreshold::UnionOperator::Or);
}

TEST_CASE("SimplnxCore::MultiThresholdObjectsFilter V&V: SIMPL Backwards Compatibility", "[SimplnxCore][MultiThresholdObjectsFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const auto fixture = fs::path(unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "MultiThresholdObjectsFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixture, FilterTraits<MultiThresholdObjectsFilter>::uuid);
  CHECK(args.value<std::string>(MultiThresholdObjectsFilter::k_CreatedDataName_Key) == "TestName");
  CHECK(args.value<DataType>(MultiThresholdObjectsFilter::k_CreatedMaskType_Key) == DataType::int8);
  const auto& thresholds = args.valueRef<ArrayThresholdSet>(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key);
  const auto& children = thresholds.getArrayThresholds();
  REQUIRE(children.size() == 1);
  const auto leaf = std::dynamic_pointer_cast<ArrayThreshold>(children.front());
  REQUIRE(leaf != nullptr);
  CHECK(leaf->getArrayPath() == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(leaf->getComparisonType() == ArrayThreshold::ComparisonType::LessThan);
  CHECK(leaf->getComparisonValue() == 1.0);
}

TEMPLATE_TEST_CASE("SimplnxCore::MultiThresholdObjects V&V: Valid Execution - Custom Values", "[SimplnxCore][MultiThresholdObjectsFilter]", int8, uint8, int16, uint16, int32, uint32, int64, uint64,
                   float32, float64)
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  unit_test::LoadPlugins();

  MultiThresholdObjectsFilter filter;
  DataStructure dataStructure = CreateTestDataStructure();
  Arguments args;

  float64 trueValue = 25;
  float64 falseValue = 10;
  const int32 comparisonValue = 3;

  ArrayThresholdSet thresholdSet;
  auto threshold = std::make_shared<ArrayThreshold>();
  threshold->setArrayPath(k_TestArrayIntPath);
  threshold->setComparisonType(ArrayThreshold::ComparisonType::GreaterThan);
  threshold->setComparisonValue(comparisonValue);
  thresholdSet.setArrayThresholds({threshold});

  args.insertOrAssign(MultiThresholdObjectsFilter::k_ArrayThresholdsObject_Key, std::make_any<ArrayThresholdSet>(thresholdSet));
  args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedDataName_Key, std::make_any<std::string>(k_ThresholdArrayName));
  args.insertOrAssign(MultiThresholdObjectsFilter::k_UseCustomTrueValue, std::make_any<bool>(true));
  args.insertOrAssign(MultiThresholdObjectsFilter::k_CustomTrueValue, std::make_any<float64>(trueValue));
  args.insertOrAssign(MultiThresholdObjectsFilter::k_UseCustomFalseValue, std::make_any<bool>(true));
  args.insertOrAssign(MultiThresholdObjectsFilter::k_CustomFalseValue, std::make_any<float64>(falseValue));
  args.insertOrAssign(MultiThresholdObjectsFilter::k_CreatedMaskType_Key, std::make_any<DataType>(GetDataType<TestType>()));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  // Execute the filter and check the result
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  unit_test::CheckArraysInheritTupleDims(dataStructure);

  auto* thresholdArrayPtr = dataStructure.getDataAs<DataArray<TestType>>(k_ThresholdArrayPath);
  REQUIRE(thresholdArrayPtr != nullptr);
  auto& thresholdStore = thresholdArrayPtr->getDataStoreRef();

  // Use tuple count constant in case the underlying data size changes.
  for(usize i = 0; i < k_TupleCount; i++)
  {
    if(i <= comparisonValue)
    {
      REQUIRE(thresholdStore[i] == falseValue);
    }
    else
    {
      REQUIRE(thresholdStore[i] == trueValue);
    }
  }
}

} // namespace multi_threshold_objects_vv
