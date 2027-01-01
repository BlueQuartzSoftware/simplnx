#include "SimplnxCore/Filters/Algorithms/ReshapeDataArray.hpp"
#include "SimplnxCore/Filters/ReshapeDataArrayFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Parameters/DynamicTableParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <cmath>
#include <limits>

using namespace nx::core;

namespace
{
const std::string k_TestArrayName = "TestArray";
const std::string k_TestResultArrayName = "TestResultArray";
const DataPath k_InputArrayPath = DataPath({k_TestArrayName});
} // namespace

TEMPLATE_TEST_CASE("SimplnxCore::ReshapeDataArraysFilter: Valid DataArrays - Same Size", "[SimplnxCore][ConcatenateDataArraysFilter]", bool, int8, int16, int32, int64, uint8, uint16, uint32, uint64,
                   float32, float64)
{
  using T = TestType;

  unit_test::LoadPlugins();

  ReshapeDataArrayFilter filter;
  DataStructure dataStructure;
  Arguments args;

  auto array1Ptr = DataArray<T>::template CreateWithStore<DataStore<T>>(dataStructure, k_TestArrayName, std::vector<usize>{4}, std::vector<usize>{2});
  array1Ptr->setComponent(0, 0, 0);
  array1Ptr->setComponent(0, 1, 1);
  array1Ptr->setComponent(1, 0, 0);
  array1Ptr->setComponent(1, 1, 0);
  array1Ptr->setComponent(2, 0, 1);
  array1Ptr->setComponent(2, 1, 0);
  array1Ptr->setComponent(3, 0, 1);
  array1Ptr->setComponent(3, 1, 0);

  args.insert(ReshapeDataArrayFilter::k_InputArrayKey, std::make_any<DataPath>(k_InputArrayPath));
  args.insert(ReshapeDataArrayFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{2.0, 2.0}}));

  auto preflight = filter.preflight(dataStructure, args);
  unit_test::RequireAutomaticCreateArrayActions(preflight.output_actions, 1);
  unit_test::RequireAutomaticCreateArrayActions(preflight.output_actions, std::vector<DataPath>{DataPath({".TestArray"})});

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<DataArray<T>>(k_InputArrayPath));
  auto reshapedArray = dataStructure.getDataRefAs<DataArray<T>>(k_InputArrayPath);

  REQUIRE(reshapedArray.getTupleShape().copyDimensions() == std::vector<usize>{2, 2});
  REQUIRE(reshapedArray.getNumberOfComponents() == 2);
  REQUIRE(reshapedArray[0] == 0);
  REQUIRE(reshapedArray[1] == 1);
  REQUIRE(reshapedArray[2] == 0);
  REQUIRE(reshapedArray[3] == 0);
  REQUIRE(reshapedArray[4] == 1);
  REQUIRE(reshapedArray[5] == 0);
  REQUIRE(reshapedArray[6] == 1);
  REQUIRE(reshapedArray[7] == 0);
}

TEMPLATE_TEST_CASE("SimplnxCore::ReshapeDataArraysFilter: Valid DataArrays - Shrink", "[SimplnxCore][ConcatenateDataArraysFilter]", bool, int8, int16, int32, int64, uint8, uint16, uint32, uint64,
                   float32, float64)
{
  using T = TestType;

  unit_test::LoadPlugins();

  ReshapeDataArrayFilter filter;
  DataStructure dataStructure;
  Arguments args;

  auto array1Ptr = DataArray<T>::template CreateWithStore<DataStore<T>>(dataStructure, k_TestArrayName, std::vector<usize>{3, 2}, std::vector<usize>{2});
  array1Ptr->setComponent(0, 0, 0);
  array1Ptr->setComponent(0, 1, 1);
  array1Ptr->setComponent(1, 0, 0);
  array1Ptr->setComponent(1, 1, 0);
  array1Ptr->setComponent(2, 0, 1);
  array1Ptr->setComponent(2, 1, 0);
  array1Ptr->setComponent(3, 0, 1);
  array1Ptr->setComponent(3, 1, 0);
  array1Ptr->setComponent(4, 0, 1);
  array1Ptr->setComponent(4, 1, 0);
  array1Ptr->setComponent(5, 0, 1);
  array1Ptr->setComponent(5, 1, 0);

  args.insert(ReshapeDataArrayFilter::k_InputArrayKey, std::make_any<DataPath>(k_InputArrayPath));
  args.insert(ReshapeDataArrayFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{2.0, 2.0}}));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<DataArray<T>>(k_InputArrayPath));
  auto reshapedArray = dataStructure.getDataRefAs<DataArray<T>>(k_InputArrayPath);

  REQUIRE(reshapedArray.getTupleShape().copyDimensions() == std::vector<usize>{2, 2});
  REQUIRE(reshapedArray.getNumberOfComponents() == 2);
  REQUIRE(reshapedArray[0] == 0);
  REQUIRE(reshapedArray[1] == 1);
  REQUIRE(reshapedArray[2] == 0);
  REQUIRE(reshapedArray[3] == 0);
  REQUIRE(reshapedArray[4] == 1);
  REQUIRE(reshapedArray[5] == 0);
  REQUIRE(reshapedArray[6] == 1);
  REQUIRE(reshapedArray[7] == 0);
}

TEMPLATE_TEST_CASE("SimplnxCore::ReshapeDataArraysFilter: Valid DataArrays - Expand", "[SimplnxCore][ConcatenateDataArraysFilter]", bool, int8, int16, int32, int64, uint8, uint16, uint32, uint64,
                   float32, float64)
{
  using T = TestType;

  unit_test::LoadPlugins();

  ReshapeDataArrayFilter filter;
  DataStructure dataStructure;
  Arguments args;

  auto array1Ptr = DataArray<T>::template CreateWithStore<DataStore<T>>(dataStructure, k_TestArrayName, std::vector<usize>{1}, std::vector<usize>{2});
  array1Ptr->setComponent(0, 0, 0);
  array1Ptr->setComponent(0, 1, 1);

  args.insert(ReshapeDataArrayFilter::k_InputArrayKey, std::make_any<DataPath>(k_InputArrayPath));
  args.insert(ReshapeDataArrayFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{2.0, 2.0}}));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<DataArray<T>>(k_InputArrayPath));
  auto reshapedArray = dataStructure.getDataRefAs<DataArray<T>>(k_InputArrayPath);

  REQUIRE(reshapedArray.getTupleShape().copyDimensions() == std::vector<usize>{2, 2});
  REQUIRE(reshapedArray.getNumberOfComponents() == 2);
  REQUIRE(reshapedArray[0] == 0);
  REQUIRE(reshapedArray[1] == 1);
  REQUIRE(reshapedArray[2] == 0);
  REQUIRE(reshapedArray[3] == 0);
  REQUIRE(reshapedArray[4] == 0);
  REQUIRE(reshapedArray[5] == 0);
  REQUIRE(reshapedArray[6] == 0);
  REQUIRE(reshapedArray[7] == 0);
}

TEMPLATE_TEST_CASE("SimplnxCore::ReshapeDataArraysFilter: Valid NeighborLists - Shrink", "[SimplnxCore][ConcatenateDataArraysFilter]", int8, int16, int32, int64, uint8, uint16, uint32, uint64,
                   float32, float64)
{
  using T = TestType;

  unit_test::LoadPlugins();

  ReshapeDataArrayFilter filter;
  DataStructure dataStructure;
  Arguments args;

  auto inputNeighborListPtr = NeighborList<T>::Create(dataStructure, k_TestArrayName, ShapeType{2});
  typename NeighborList<T>::VectorType inputList({0, 1, 0});
  inputNeighborListPtr->setList(0, inputList);
  typename NeighborList<T>::VectorType inputList2({1, 0, 0});
  inputNeighborListPtr->setList(1, inputList2);

  args.insert(ReshapeDataArrayFilter::k_InputArrayKey, std::make_any<DataPath>(k_InputArrayPath));
  args.insert(ReshapeDataArrayFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{1.0}}));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<NeighborList<T>>(k_InputArrayPath));
  auto reshapedNeighborList = dataStructure.getDataRefAs<NeighborList<T>>(k_InputArrayPath);

  REQUIRE(reshapedNeighborList.getTupleShape().copyDimensions() == std::vector<usize>{1});
  auto reshapedList1 = reshapedNeighborList.getList(0);

  REQUIRE(reshapedList1 == inputList);
}

TEMPLATE_TEST_CASE("SimplnxCore::ReshapeDataArraysFilter: Valid NeighborLists - Expand", "[SimplnxCore][ConcatenateDataArraysFilter]", int8, int16, int32, int64, uint8, uint16, uint32, uint64,
                   float32, float64)
{
  using T = TestType;

  unit_test::LoadPlugins();

  ReshapeDataArrayFilter filter;
  DataStructure dataStructure;
  Arguments args;

  auto inputNeighborListPtr = NeighborList<T>::Create(dataStructure, k_TestArrayName, ShapeType{1});
  typename NeighborList<T>::VectorType inputList({0, 1, 0});
  inputNeighborListPtr->setList(0, inputList);

  args.insert(ReshapeDataArrayFilter::k_InputArrayKey, std::make_any<DataPath>(k_InputArrayPath));
  args.insert(ReshapeDataArrayFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{2.0}}));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<NeighborList<T>>(k_InputArrayPath));
  auto reshapedNeighborList = dataStructure.getDataRefAs<NeighborList<T>>(k_InputArrayPath);

  REQUIRE(reshapedNeighborList.getTupleShape().copyDimensions() == std::vector<usize>{2});
  auto reshapedList1 = reshapedNeighborList.getList(0);
  auto reshapedList2 = reshapedNeighborList.getList(1);

  REQUIRE(reshapedList1 == inputList);
  REQUIRE((reshapedList2).empty());
}

TEMPLATE_TEST_CASE("SimplnxCore::ReshapeDataArraysFilter: Valid StringArrays - Shrink", "[SimplnxCore][ConcatenateDataArraysFilter]", bool, int8, int16, int32, int64, uint8, uint16, uint32, uint64,
                   float32, float64)
{
  unit_test::LoadPlugins();
  ReshapeDataArrayFilter filter;
  DataStructure dataStructure;
  Arguments args;

  std::string value1 = "Foo";
  std::string value2 = "Bar";
  std::string value3 = "Baz";
  std::string value4 = "Fizz";
  std::string value5 = "Buzz";
  std::string value6 = "FizzBuzz";

  StringArray::CreateWithValues(dataStructure, k_TestArrayName, ShapeType{6}, {value1, value2, value3, value4, value5, value6});

  args.insert(ReshapeDataArrayFilter::k_InputArrayKey, std::make_any<DataPath>(k_InputArrayPath));
  args.insert(ReshapeDataArrayFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{4.0}}));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<StringArray>(k_InputArrayPath));
  auto reshapedArray = dataStructure.getDataRefAs<StringArray>(k_InputArrayPath);

  REQUIRE(reshapedArray.getTupleShape().copyDimensions() == std::vector<usize>{4});
  REQUIRE(reshapedArray[0] == value1);
  REQUIRE(reshapedArray[1] == value2);
  REQUIRE(reshapedArray[2] == value3);
  REQUIRE(reshapedArray[3] == value4);
}

TEMPLATE_TEST_CASE("SimplnxCore::ReshapeDataArraysFilter: Valid StringArrays - Expand", "[SimplnxCore][ConcatenateDataArraysFilter]", bool, int8, int16, int32, int64, uint8, uint16, uint32, uint64,
                   float32, float64)
{
  unit_test::LoadPlugins();
  ReshapeDataArrayFilter filter;
  DataStructure dataStructure;
  Arguments args;

  std::string value1 = "Foo";
  std::string value2 = "Bar";

  StringArray::CreateWithValues(dataStructure, k_TestArrayName, ShapeType{2}, {value1, value2});

  args.insert(ReshapeDataArrayFilter::k_InputArrayKey, std::make_any<DataPath>(k_InputArrayPath));
  args.insert(ReshapeDataArrayFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{4.0}}));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<StringArray>(k_InputArrayPath));
  auto reshapedArray = dataStructure.getDataRefAs<StringArray>(k_InputArrayPath);

  REQUIRE(reshapedArray.getTupleShape().copyDimensions() == std::vector<usize>{4});
  REQUIRE(reshapedArray[0] == value1);
  REQUIRE(reshapedArray[1] == value2);
  REQUIRE(reshapedArray[2].empty());
  REQUIRE(reshapedArray[3].empty());
}

TEMPLATE_TEST_CASE("SimplnxCore::ReshapeDataArraysFilter: Invalid - Same Size", "[SimplnxCore][ConcatenateDataArraysFilter]", int8, int16, int32, int64, uint8, uint16, uint32, uint64, float32,
                   float64)
{
  using T = TestType;

  unit_test::LoadPlugins();

  ReshapeDataArrayFilter filter;
  DataStructure dataStructure;
  Arguments args;

  SECTION("DataArrays")
  {
    auto array1Ptr = DataArray<T>::template CreateWithStore<DataStore<T>>(dataStructure, k_TestArrayName, std::vector<usize>{2, 2}, std::vector<usize>{2});
    array1Ptr->setComponent(0, 0, 0);
    array1Ptr->setComponent(0, 1, 1);
    array1Ptr->setComponent(1, 0, 0);
    array1Ptr->setComponent(1, 1, 0);
    array1Ptr->setComponent(2, 0, 1);
    array1Ptr->setComponent(2, 1, 0);
    array1Ptr->setComponent(3, 0, 1);
    array1Ptr->setComponent(3, 1, 0);

    args.insert(ReshapeDataArrayFilter::k_InputArrayKey, std::make_any<DataPath>(k_InputArrayPath));
    args.insert(ReshapeDataArrayFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{2.0, 2.0}}));
  }
  SECTION("NeighborLists")
  {
    auto inputNeighborListPtr = NeighborList<T>::Create(dataStructure, k_TestArrayName, ShapeType{1});
    typename NeighborList<T>::VectorType inputList({0, 1, 0});
    inputNeighborListPtr->setList(0, inputList);

    args.insert(ReshapeDataArrayFilter::k_InputArrayKey, std::make_any<DataPath>(k_InputArrayPath));
    args.insert(ReshapeDataArrayFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{1.0}}));
  }
  SECTION("StringArrays")
  {
    std::string value1 = "Foo";
    std::string value2 = "Bar";

    StringArray::CreateWithValues(dataStructure, k_TestArrayName, ShapeType{2}, {value1, value2});

    args.insert(ReshapeDataArrayFilter::k_InputArrayKey, std::make_any<DataPath>(k_InputArrayPath));
    args.insert(ReshapeDataArrayFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{2.0}}));
  }

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().size() == 1);
  REQUIRE(result.result.errors()[0].code == to_underlying(ReshapeDataArray::ErrorCodes::TupleShapesEqual));
}

TEMPLATE_TEST_CASE("SimplnxCore::ReshapeDataArraysFilter: NeighborList Warning - Expand", "[SimplnxCore][ConcatenateDataArraysFilter]", int8, int16, int32, int64, uint8, uint16, uint32, uint64,
                   float32, float64)
{
  using T = TestType;

  unit_test::LoadPlugins();

  ReshapeDataArrayFilter filter;
  DataStructure dataStructure;
  Arguments args;

  auto inputNeighborListPtr = NeighborList<T>::Create(dataStructure, k_TestArrayName, ShapeType{1});
  typename NeighborList<T>::VectorType inputList({0, 1, 0});
  inputNeighborListPtr->setList(0, inputList);

  args.insert(ReshapeDataArrayFilter::k_InputArrayKey, std::make_any<DataPath>(k_InputArrayPath));
  args.insert(ReshapeDataArrayFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{2.0, 2.0}}));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<NeighborList<T>>(k_InputArrayPath));
  auto reshapedNeighborList = dataStructure.getDataRefAs<NeighborList<T>>(k_InputArrayPath);

  REQUIRE(reshapedNeighborList.getTupleShape().copyDimensions() == std::vector<usize>{2, 2});
  auto reshapedList1 = reshapedNeighborList.getList(0);
  auto reshapedList2 = reshapedNeighborList.getList(1);
  auto reshapedList3 = reshapedNeighborList.getList(2);
  auto reshapedList4 = reshapedNeighborList.getList(3);

  REQUIRE(reshapedList1 == inputList);
  REQUIRE((reshapedList2).empty());
  REQUIRE((reshapedList3).empty());
  REQUIRE((reshapedList4).empty());
}

TEMPLATE_TEST_CASE("SimplnxCore::ReshapeDataArraysFilter: StringArray Warning - Expand", "[SimplnxCore][ConcatenateDataArraysFilter]", int8, int16, int32, int64, uint8, uint16, uint32, uint64,
                   float32, float64)
{
  unit_test::LoadPlugins();
  ReshapeDataArrayFilter filter;
  DataStructure dataStructure;
  Arguments args;

  std::string value1 = "Foo";
  std::string value2 = "Bar";

  StringArray::CreateWithValues(dataStructure, k_TestArrayName, ShapeType{2}, {value1, value2});

  args.insert(ReshapeDataArrayFilter::k_InputArrayKey, std::make_any<DataPath>(k_InputArrayPath));
  args.insert(ReshapeDataArrayFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{2.0, 3.0}}));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<StringArray>(k_InputArrayPath));
  auto reshapedArray = dataStructure.getDataRefAs<StringArray>(k_InputArrayPath);

  REQUIRE(reshapedArray.getTupleShape().copyDimensions() == std::vector<usize>{2, 3});
  REQUIRE(reshapedArray[0] == value1);
  REQUIRE(reshapedArray[1] == value2);
  REQUIRE(reshapedArray[2].empty());
  REQUIRE(reshapedArray[3].empty());
  REQUIRE(reshapedArray[4].empty());
  REQUIRE(reshapedArray[5].empty());
}

TEST_CASE("SimplnxCore::ReshapeDataArraysFilter: Invalid Tuple Dimensions", "[SimplnxCore][ConcatenateDataArraysFilter]")
{
  unit_test::LoadPlugins();

  ReshapeDataArrayFilter filter;
  DataStructure dataStructure;
  Arguments args;

  std::string value1 = "Foo";
  std::string value2 = "Bar";

  StringArray::CreateWithValues(dataStructure, k_TestArrayName, ShapeType{2}, {value1, value2});

  args.insert(ReshapeDataArrayFilter::k_InputArrayKey, std::make_any<DataPath>(k_InputArrayPath));
  args.insert(ReshapeDataArrayFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{0.0, 3.0}}));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().size() == 1);
  REQUIRE(result.result.errors()[0].code == to_underlying(ReshapeDataArray::ErrorCodes::NonPositiveTupleDimValue));

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ReshapeDataArray: Dimension RED fractional", "[SimplnxCore][ReshapeDataArray][DimensionRed]")
{
  ReshapeDataArrayFilter filter;
  DataStructure dataStructure;
  REQUIRE(Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Input", ShapeType{2}, ShapeType{1}) != nullptr);
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ReshapeDataArrayFilter::k_InputArrayKey, std::make_any<DataPath>(DataPath({"Input"})));
  args.insertOrAssign(ReshapeDataArrayFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableParameter::ValueType{{1.5}}));
  auto result = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors()[0].code == -79000);
}

TEST_CASE("SimplnxCore::ReshapeDataArray: Dimension fixed-only boundaries", "[SimplnxCore][ReshapeDataArray]")
{
  const float64 value = GENERATE(-1.0, 0.0, 1.5, std::numeric_limits<float64>::quiet_NaN(), std::numeric_limits<float64>::infinity(), std::ldexp(1.0, 64));
  ReshapeDataArrayFilter filter;
  DataStructure dataStructure;
  REQUIRE(Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Input", ShapeType{2}, ShapeType{1}) != nullptr);
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ReshapeDataArrayFilter::k_InputArrayKey, std::make_any<DataPath>(DataPath({"Input"})));
  args.insertOrAssign(ReshapeDataArrayFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableParameter::ValueType{{value}}));
  auto result = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors()[0].code == (value == 0 ? to_underlying(ReshapeDataArray::ErrorCodes::NonPositiveTupleDimValue) : -79000));
  REQUIRE(result.output_actions.errors()[0].message.find("index 0") != std::string::npos);
}

TEST_CASE("SimplnxCore::ReshapeDataArray: Dimension product overflow", "[SimplnxCore][ReshapeDataArray]")
{
  ReshapeDataArrayFilter filter;
  DataStructure dataStructure;
  REQUIRE(Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Input", ShapeType{2}, ShapeType{1}) != nullptr);
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ReshapeDataArrayFilter::k_InputArrayKey, std::make_any<DataPath>(DataPath({"Input"})));
  args.insertOrAssign(ReshapeDataArrayFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableParameter::ValueType{{4294967296.0, 4294967296.0}}));
  auto result = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors()[0].code == -79001);
  REQUIRE(result.output_actions.errors()[0].message.find("product") != std::string::npos);
}

TEST_CASE("SimplnxCore::ReshapeDataArray: pending source preserves the requested shape", "[SimplnxCore][ReshapeDataArray][TupleShape]")
{
  ReshapeDataArrayFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ReshapeDataArrayFilter::k_InputArrayKey, std::make_any<DataPath>(k_InputArrayPath));
  args.insertOrAssign(ReshapeDataArrayFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableParameter::ValueType{{3}}));
  DataStructure preview;
  const CreateArrayAction source(DataType::int32, TupleShapeType::ExecutionDependent(), {2}, k_InputArrayPath);
  const auto created = source.apply(preview, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  const auto preflight = filter.preflight(preview, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto applied = preflight.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto& projected = unit_test::GetRequiredData<Int32ArrayType>(preview, k_InputArrayPath);
  CHECK(projected.getTupleShape().copyDimensions() == ShapeType{3});
  CHECK(projected.getNumberOfComponents() == 2);
  const auto rows = GENERATE(usize{2}, usize{3}, usize{4});
  DataStructure live;
  auto* inputPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(live, k_TestArrayName, {rows}, {2});
  REQUIRE(inputPtr != nullptr);
  inputPtr->fill(9);
  const auto result = filter.execute(live, args);
  if(rows == 3)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
    CHECK(result.result.errors().front().code == to_underlying(ReshapeDataArray::ErrorCodes::TupleShapesEqual));
    return;
  }
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto& output = unit_test::GetRequiredData<Int32ArrayType>(live, k_InputArrayPath);
  REQUIRE(RequireTupleCount(output.getNumberOfTuples()) == 3);
  CHECK(output[0] == 9);
  CHECK(output[5] == (rows < 3 ? 0 : 9));
}
