#include "SimplnxCore/Filters/Algorithms/ConcatenateDataArrays.hpp"
#include "SimplnxCore/Filters/ConcatenateDataArraysFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/Parameters/DynamicTableParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

using namespace nx::core;

namespace
{
const std::string k_TestArray1Name = "TestArray1";
const std::string k_TestArray2Name = "TestArray2";
const std::string k_TestResultArrayName = "TestResultArray";
const std::vector<DataPath> k_InputArrayPaths = std::vector<DataPath>{DataPath({k_TestArray1Name}), DataPath({k_TestArray2Name})};
const DataPath k_OutputArrayPath = DataPath({k_TestResultArrayName});
} // namespace

TEMPLATE_TEST_CASE("SimplnxCore::ConcatenateDataArraysFilter: DataArrays Valid - 1 Tuple", "[SimplnxCore][ConcatenateDataArraysFilter]", bool, int8, int16, int32, int64, uint8, uint16, uint32, uint64,
                   float32, float64)
{
  using T = TestType;

  unit_test::LoadPlugins();

  ConcatenateDataArraysFilter filter;
  DataStructure dataStructure;
  Arguments args;

  auto array1Ptr = DataArray<T>::template CreateWithStore<DataStore<T>>(dataStructure, k_TestArray1Name, std::vector<usize>{1}, std::vector<usize>{3});
  array1Ptr->setComponent(0, 0, 0);
  array1Ptr->setComponent(0, 1, 1);
  array1Ptr->setComponent(0, 2, 0);
  auto array2Ptr = DataArray<T>::template CreateWithStore<DataStore<T>>(dataStructure, k_TestArray2Name, std::vector<usize>{1}, std::vector<usize>{3});
  array2Ptr->setComponent(0, 0, 1);
  array2Ptr->setComponent(0, 1, 1);
  array2Ptr->setComponent(0, 2, 1);

  args.insert(ConcatenateDataArraysFilter::k_InputArrays_Key, std::make_any<std::vector<DataPath>>(k_InputArrayPaths));
  args.insert(ConcatenateDataArraysFilter::k_OutputArray_Key, std::make_any<DataPath>(k_OutputArrayPath));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<DataArray<T>>(k_OutputArrayPath));
  auto outputArray = dataStructure.getDataRefAs<DataArray<T>>(k_OutputArrayPath);

  REQUIRE(outputArray.getTupleShape().copyDimensions() == std::vector<usize>{2});
  REQUIRE(outputArray.getNumberOfComponents() == 3);
  REQUIRE(outputArray[0] == 0);
  REQUIRE(outputArray[1] == 1);
  REQUIRE(outputArray[2] == 0);
  REQUIRE(outputArray[3] == 1);
  REQUIRE(outputArray[4] == 1);
  REQUIRE(outputArray[5] == 1);
}

TEMPLATE_TEST_CASE("SimplnxCore::ConcatenateDataArraysFilter: DataArrays Valid - 2 Tuples", "[SimplnxCore][ConcatenateDataArraysFilter]", bool, int8, int16, int32, int64, uint8, uint16, uint32,
                   uint64, float32, float64)
{
  using T = TestType;

  unit_test::LoadPlugins();

  ConcatenateDataArraysFilter filter;
  DataStructure dataStructure;
  Arguments args;

  auto array1Ptr = DataArray<T>::template CreateWithStore<DataStore<T>>(dataStructure, k_TestArray1Name, std::vector<usize>{2}, std::vector<usize>{2});
  array1Ptr->setComponent(0, 0, 0);
  array1Ptr->setComponent(0, 1, 1);
  array1Ptr->setComponent(1, 0, 0);
  array1Ptr->setComponent(1, 1, 0);
  auto array2Ptr = DataArray<T>::template CreateWithStore<DataStore<T>>(dataStructure, k_TestArray2Name, std::vector<usize>{2}, std::vector<usize>{2});
  array2Ptr->setComponent(0, 0, 1);
  array2Ptr->setComponent(0, 1, 1);
  array2Ptr->setComponent(1, 0, 1);
  array2Ptr->setComponent(1, 1, 0);

  args.insert(ConcatenateDataArraysFilter::k_InputArrays_Key, std::make_any<std::vector<DataPath>>(k_InputArrayPaths));
  args.insert(ConcatenateDataArraysFilter::k_OutputArray_Key, std::make_any<DataPath>(k_OutputArrayPath));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<DataArray<T>>(k_OutputArrayPath));
  auto outputArray = dataStructure.getDataRefAs<DataArray<T>>(k_OutputArrayPath);

  REQUIRE(outputArray.getTupleShape().copyDimensions() == std::vector<usize>{4});
  REQUIRE(outputArray.getNumberOfComponents() == 2);
  REQUIRE(outputArray[0] == 0);
  REQUIRE(outputArray[1] == 1);
  REQUIRE(outputArray[2] == 0);
  REQUIRE(outputArray[3] == 0);
  REQUIRE(outputArray[4] == 1);
  REQUIRE(outputArray[5] == 1);
  REQUIRE(outputArray[6] == 1);
  REQUIRE(outputArray[7] == 0);
}

TEMPLATE_TEST_CASE("SimplnxCore::ConcatenateDataArraysFilter: DataArrays Valid - 3 Tuples", "[SimplnxCore][ConcatenateDataArraysFilter]", bool, int8, int16, int32, int64, uint8, uint16, uint32,
                   uint64, float32, float64)
{
  using T = TestType;

  unit_test::LoadPlugins();

  ConcatenateDataArraysFilter filter;
  DataStructure dataStructure;
  Arguments args;

  auto array1Ptr = DataArray<T>::template CreateWithStore<DataStore<T>>(dataStructure, k_TestArray1Name, std::vector<usize>{3}, std::vector<usize>{1});
  array1Ptr->setValue(0, 0);
  array1Ptr->setValue(1, 1);
  array1Ptr->setValue(2, 0);
  auto array2Ptr = DataArray<T>::template CreateWithStore<DataStore<T>>(dataStructure, k_TestArray2Name, std::vector<usize>{3}, std::vector<usize>{1});
  array2Ptr->setValue(0, 1);
  array2Ptr->setValue(1, 1);
  array2Ptr->setValue(2, 1);

  args.insert(ConcatenateDataArraysFilter::k_InputArrays_Key, std::make_any<std::vector<DataPath>>(k_InputArrayPaths));
  args.insert(ConcatenateDataArraysFilter::k_OutputArray_Key, std::make_any<DataPath>(k_OutputArrayPath));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<DataArray<T>>(k_OutputArrayPath));
  auto outputArray = dataStructure.getDataRefAs<DataArray<T>>(k_OutputArrayPath);

  REQUIRE(outputArray.getTupleShape().copyDimensions() == std::vector<usize>{6});
  REQUIRE(outputArray.getNumberOfComponents() == 1);
  REQUIRE(outputArray[0] == 0);
  REQUIRE(outputArray[1] == 1);
  REQUIRE(outputArray[2] == 0);
  REQUIRE(outputArray[3] == 1);
  REQUIRE(outputArray[4] == 1);
  REQUIRE(outputArray[5] == 1);
}

TEMPLATE_TEST_CASE("SimplnxCore::ConcatenateDataArraysFilter: DataArrays Valid - 8 Tuples", "[SimplnxCore][ConcatenateDataArraysFilter]", bool, int8, int16, int32, int64, uint8, uint16, uint32,
                   uint64, float32, float64)
{
  using T = TestType;

  unit_test::LoadPlugins();

  ConcatenateDataArraysFilter filter;
  DataStructure dataStructure;
  Arguments args;

  auto array1Ptr = DataArray<T>::template CreateWithStore<DataStore<T>>(dataStructure, k_TestArray1Name, std::vector<usize>{2, 2}, std::vector<usize>{1});
  array1Ptr->setValue(0, 0);
  array1Ptr->setValue(1, 1);
  array1Ptr->setValue(2, 0);
  array1Ptr->setValue(3, 0);
  auto array2Ptr = DataArray<T>::template CreateWithStore<DataStore<T>>(dataStructure, k_TestArray2Name, std::vector<usize>{2, 2}, std::vector<usize>{1});
  array2Ptr->setValue(0, 1);
  array2Ptr->setValue(1, 1);
  array2Ptr->setValue(2, 1);
  array2Ptr->setValue(3, 0);

  args.insert(ConcatenateDataArraysFilter::k_InputArrays_Key, std::make_any<std::vector<DataPath>>(k_InputArrayPaths));
  args.insert(ConcatenateDataArraysFilter::k_OutputArray_Key, std::make_any<DataPath>(k_OutputArrayPath));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<DataArray<T>>(k_OutputArrayPath));
  auto outputArray = dataStructure.getDataRefAs<DataArray<T>>(k_OutputArrayPath);

  REQUIRE(outputArray.getTupleShape().copyDimensions() == std::vector<usize>{8});
  REQUIRE(outputArray.getNumberOfComponents() == 1);
  REQUIRE(outputArray[0] == 0);
  REQUIRE(outputArray[1] == 1);
  REQUIRE(outputArray[2] == 0);
  REQUIRE(outputArray[3] == 0);
  REQUIRE(outputArray[4] == 1);
  REQUIRE(outputArray[5] == 1);
  REQUIRE(outputArray[6] == 1);
  REQUIRE(outputArray[7] == 0);
}

TEMPLATE_TEST_CASE("SimplnxCore::ConcatenateDataArraysFilter: NeighborLists Valid - 1 List", "[SimplnxCore][ConcatenateDataArraysFilter]", int8, int16, int32, int64, uint8, uint16, uint32, uint64,
                   float32, float64)
{
  using T = TestType;

  unit_test::LoadPlugins();

  ConcatenateDataArraysFilter filter;
  DataStructure dataStructure;
  Arguments args;

  auto inputNeighborList1Ptr = NeighborList<T>::Create(dataStructure, k_TestArray1Name, ShapeType{1});
  typename NeighborList<T>::VectorType inputList1({0, 1, 0});
  inputNeighborList1Ptr->setList(0, inputList1);
  auto inputNeighborList2Ptr = NeighborList<T>::Create(dataStructure, k_TestArray2Name, ShapeType{1});
  typename NeighborList<T>::VectorType inputList2({1, 1, 1});
  inputNeighborList2Ptr->setList(0, inputList2);

  args.insert(ConcatenateDataArraysFilter::k_InputArrays_Key, std::make_any<std::vector<DataPath>>(k_InputArrayPaths));
  args.insert(ConcatenateDataArraysFilter::k_OutputArray_Key, std::make_any<DataPath>(k_OutputArrayPath));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<NeighborList<T>>(k_OutputArrayPath));
  auto outputNeighborList = dataStructure.getDataRefAs<NeighborList<T>>(k_OutputArrayPath);

  REQUIRE(outputNeighborList.getTupleShape().copyDimensions() == std::vector<usize>{2});
  auto outputList1 = outputNeighborList.getList(0);
  auto outputList2 = outputNeighborList.getList(1);

  REQUIRE(outputList1 == inputList1);
  REQUIRE(outputList2 == inputList2);
}

TEMPLATE_TEST_CASE("SimplnxCore::ConcatenateDataArraysFilter: NeighborLists Valid - 2 Lists", "[SimplnxCore][ConcatenateDataArraysFilter]", int8, int16, int32, int64, uint8, uint16, uint32, uint64,
                   float32, float64)
{
  using T = TestType;

  unit_test::LoadPlugins();

  ConcatenateDataArraysFilter filter;
  DataStructure dataStructure;
  Arguments args;

  auto inputNeighborList1Ptr = NeighborList<T>::Create(dataStructure, k_TestArray1Name, ShapeType{2});
  typename NeighborList<T>::VectorType inputList1({0, 1, 0});
  inputNeighborList1Ptr->setList(0, inputList1);
  typename NeighborList<T>::VectorType inputList2({1, 0, 0});
  inputNeighborList1Ptr->setList(1, inputList2);
  auto inputNeighborList2Ptr = NeighborList<T>::Create(dataStructure, k_TestArray2Name, ShapeType{2});
  typename NeighborList<T>::VectorType inputList3({1, 1, 1});
  inputNeighborList2Ptr->setList(0, inputList3);
  typename NeighborList<T>::VectorType inputList4({0, 0, 1});
  inputNeighborList2Ptr->setList(1, inputList4);

  args.insert(ConcatenateDataArraysFilter::k_InputArrays_Key, std::make_any<std::vector<DataPath>>(k_InputArrayPaths));
  args.insert(ConcatenateDataArraysFilter::k_OutputArray_Key, std::make_any<DataPath>(k_OutputArrayPath));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<NeighborList<T>>(k_OutputArrayPath));
  auto outputNeighborList = dataStructure.getDataRefAs<NeighborList<T>>(k_OutputArrayPath);

  REQUIRE(outputNeighborList.getTupleShape().copyDimensions() == std::vector<usize>{4});
  auto outputList1 = outputNeighborList.getList(0);
  auto outputList2 = outputNeighborList.getList(1);
  auto outputList3 = outputNeighborList.getList(2);
  auto outputList4 = outputNeighborList.getList(3);

  REQUIRE(outputList1 == inputList1);
  REQUIRE(outputList2 == inputList2);
  REQUIRE(outputList3 == inputList3);
  REQUIRE(outputList4 == inputList4);
}

TEMPLATE_TEST_CASE("SimplnxCore::ConcatenateDataArraysFilter: NeighborLists Valid - 3 Lists", "[SimplnxCore][ConcatenateDataArraysFilter]", int8, int16, int32, int64, uint8, uint16, uint32, uint64,
                   float32, float64)
{
  using T = TestType;

  unit_test::LoadPlugins();

  ConcatenateDataArraysFilter filter;
  DataStructure dataStructure;
  Arguments args;

  auto inputNeighborList1Ptr = NeighborList<T>::Create(dataStructure, k_TestArray1Name, ShapeType{3});
  typename NeighborList<T>::VectorType inputList1({0, 1, 0});
  inputNeighborList1Ptr->setList(0, inputList1);
  typename NeighborList<T>::VectorType inputList2({1, 0, 0});
  inputNeighborList1Ptr->setList(1, inputList2);
  typename NeighborList<T>::VectorType inputList3({2, 2, 1});
  inputNeighborList1Ptr->setList(2, inputList3);
  auto inputNeighborList2Ptr = NeighborList<T>::Create(dataStructure, k_TestArray2Name, ShapeType{3});
  typename NeighborList<T>::VectorType inputList4({1, 1, 1});
  inputNeighborList2Ptr->setList(0, inputList4);
  typename NeighborList<T>::VectorType inputList5({0, 0, 1});
  inputNeighborList2Ptr->setList(1, inputList5);
  typename NeighborList<T>::VectorType inputList6({4, 5, 6});
  inputNeighborList2Ptr->setList(2, inputList6);

  args.insert(ConcatenateDataArraysFilter::k_InputArrays_Key, std::make_any<std::vector<DataPath>>(k_InputArrayPaths));
  args.insert(ConcatenateDataArraysFilter::k_OutputArray_Key, std::make_any<DataPath>(k_OutputArrayPath));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<NeighborList<T>>(k_OutputArrayPath));
  auto outputNeighborList = dataStructure.getDataRefAs<NeighborList<T>>(k_OutputArrayPath);

  REQUIRE(outputNeighborList.getTupleShape().copyDimensions() == std::vector<usize>{6});
  auto outputList1 = outputNeighborList.getList(0);
  auto outputList2 = outputNeighborList.getList(1);
  auto outputList3 = outputNeighborList.getList(2);
  auto outputList4 = outputNeighborList.getList(3);
  auto outputList5 = outputNeighborList.getList(4);
  auto outputList6 = outputNeighborList.getList(5);

  REQUIRE(outputList1 == inputList1);
  REQUIRE(outputList2 == inputList2);
  REQUIRE(outputList3 == inputList3);
  REQUIRE(outputList4 == inputList4);
  REQUIRE(outputList5 == inputList5);
  REQUIRE(outputList6 == inputList6);
}

TEST_CASE("SimplnxCore::ConcatenateDataArraysFilter: StringArray Valid - 1 Tuple", "[SimplnxCore][ConcatenateDataArraysFilter]")
{
  unit_test::LoadPlugins();

  ConcatenateDataArraysFilter filter;
  DataStructure dataStructure;
  Arguments args;

  std::string value1 = "Foo";
  std::string value2 = "Bar";

  StringArray::CreateWithValues(dataStructure, k_TestArray1Name, ShapeType{1}, {value1});
  StringArray::CreateWithValues(dataStructure, k_TestArray2Name, ShapeType{1}, {value2});

  args.insert(ConcatenateDataArraysFilter::k_InputArrays_Key, std::make_any<std::vector<DataPath>>(k_InputArrayPaths));
  args.insert(ConcatenateDataArraysFilter::k_OutputArray_Key, std::make_any<DataPath>(k_OutputArrayPath));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<StringArray>(k_OutputArrayPath));
  auto outputArray = dataStructure.getDataRefAs<StringArray>(k_OutputArrayPath);

  REQUIRE(outputArray.getTupleShape().copyDimensions() == std::vector<usize>{2});
  REQUIRE(outputArray[0] == value1);
  REQUIRE(outputArray[1] == value2);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ConcatenateDataArraysFilter: StringArray Valid - 2 Tuples", "[SimplnxCore][ConcatenateDataArraysFilter]")
{
  unit_test::LoadPlugins();

  ConcatenateDataArraysFilter filter;
  DataStructure dataStructure;
  Arguments args;

  std::string value1 = "Foo";
  std::string value2 = "Bar";
  std::string value3 = "Baz";
  std::string value4 = "Fizzle";

  StringArray::CreateWithValues(dataStructure, k_TestArray1Name, ShapeType{2}, {value1, value2});
  StringArray::CreateWithValues(dataStructure, k_TestArray2Name, ShapeType{2}, {value3, value4});

  args.insert(ConcatenateDataArraysFilter::k_InputArrays_Key, std::make_any<std::vector<DataPath>>(k_InputArrayPaths));
  args.insert(ConcatenateDataArraysFilter::k_OutputArray_Key, std::make_any<DataPath>(k_OutputArrayPath));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<StringArray>(k_OutputArrayPath));
  auto outputArray = dataStructure.getDataRefAs<StringArray>(k_OutputArrayPath);

  REQUIRE(outputArray.getTupleShape().copyDimensions() == std::vector<usize>{4});
  REQUIRE(outputArray[0] == value1);
  REQUIRE(outputArray[1] == value2);
  REQUIRE(outputArray[2] == value3);
  REQUIRE(outputArray[3] == value4);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ConcatenateDataArraysFilter: StringArray Valid - 3 Tuples", "[SimplnxCore][ConcatenateDataArraysFilter]")
{
  unit_test::LoadPlugins();

  ConcatenateDataArraysFilter filter;
  DataStructure dataStructure;
  Arguments args;

  std::string value1 = "Foo";
  std::string value2 = "Bar";
  std::string value3 = "Baz";
  std::string value4 = "Fizzle";
  std::string value5 = "Sizzle";
  std::string value6 = "Twizzler";

  StringArray::CreateWithValues(dataStructure, k_TestArray1Name, ShapeType{3}, {value1, value2, value3});
  StringArray::CreateWithValues(dataStructure, k_TestArray2Name, ShapeType{3}, {value4, value5, value6});

  args.insert(ConcatenateDataArraysFilter::k_InputArrays_Key, std::make_any<std::vector<DataPath>>(k_InputArrayPaths));
  args.insert(ConcatenateDataArraysFilter::k_OutputArray_Key, std::make_any<DataPath>(k_OutputArrayPath));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<StringArray>(k_OutputArrayPath));
  auto outputArray = dataStructure.getDataRefAs<StringArray>(k_OutputArrayPath);

  REQUIRE(outputArray.getTupleShape().copyDimensions() == std::vector<usize>{6});
  REQUIRE(outputArray[0] == value1);
  REQUIRE(outputArray[1] == value2);
  REQUIRE(outputArray[2] == value3);
  REQUIRE(outputArray[3] == value4);
  REQUIRE(outputArray[4] == value5);
  REQUIRE(outputArray[5] == value6);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ConcatenateDataArraysFilter: Invalid Parameters", "[SimplnxCore][ConcatenateDataArraysFilter]")
{
  unit_test::LoadPlugins();

  ConcatenateDataArraysFilter filter;
  DataStructure dataStructure;
  Arguments args;

  SECTION("Empty Input Arrays")
  {
    Int8ArrayType::CreateWithStore<Int8DataStoreType>(dataStructure, k_TestArray1Name, std::vector<usize>{1}, std::vector<usize>{3});
    Int8ArrayType::CreateWithStore<Int8DataStoreType>(dataStructure, k_TestArray2Name, std::vector<usize>{1}, std::vector<usize>{3});

    args.insert(ConcatenateDataArraysFilter::k_InputArrays_Key, std::make_any<std::vector<DataPath>>(std::vector<DataPath>{}));
    args.insert(ConcatenateDataArraysFilter::k_OutputArray_Key, std::make_any<DataPath>(k_OutputArrayPath));

    auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
    REQUIRE(result.result.errors().size() == 1);
    REQUIRE(result.result.errors()[0].code == to_underlying(ConcatenateDataArrays::ErrorCodes::EmptyInputArrays));
  }
  SECTION("One Input Array")
  {
    Int8ArrayType::CreateWithStore<Int8DataStoreType>(dataStructure, k_TestArray1Name, std::vector<usize>{1}, std::vector<usize>{3});
    Int8ArrayType::CreateWithStore<Int8DataStoreType>(dataStructure, k_TestArray2Name, std::vector<usize>{1}, std::vector<usize>{3});

    args.insert(ConcatenateDataArraysFilter::k_InputArrays_Key, std::make_any<std::vector<DataPath>>(std::vector<DataPath>{DataPath({k_TestArray1Name})}));
    args.insert(ConcatenateDataArraysFilter::k_OutputArray_Key, std::make_any<DataPath>(k_OutputArrayPath));

    auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
    REQUIRE(result.result.errors().size() == 1);
    REQUIRE(result.result.errors()[0].code == to_underlying(ConcatenateDataArrays::ErrorCodes::OneInputArray));
  }
  SECTION("Mismatching Type Names 1")
  {
    Int8ArrayType::CreateWithStore<Int8DataStoreType>(dataStructure, k_TestArray1Name, std::vector<usize>{1}, std::vector<usize>{3});
    Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, k_TestArray2Name, std::vector<usize>{1}, std::vector<usize>{3});

    args.insert(ConcatenateDataArraysFilter::k_InputArrays_Key, std::make_any<std::vector<DataPath>>(std::vector<DataPath>{k_InputArrayPaths}));
    args.insert(ConcatenateDataArraysFilter::k_OutputArray_Key, std::make_any<DataPath>(k_OutputArrayPath));

    auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
    REQUIRE(result.result.errors().size() == 1);
    REQUIRE(result.result.errors()[0].code == to_underlying(ConcatenateDataArrays::ErrorCodes::TypeNameMismatch));
  }

  SECTION("Mismatching Type Names 2")
  {
    Int8ArrayType::CreateWithStore<Int8DataStoreType>(dataStructure, k_TestArray1Name, std::vector<usize>{1}, std::vector<usize>{3});
    StringArray::CreateWithValues(dataStructure, k_TestArray2Name, ShapeType{1}, {"Foo"});

    args.insert(ConcatenateDataArraysFilter::k_InputArrays_Key, std::make_any<std::vector<DataPath>>(std::vector<DataPath>{k_InputArrayPaths}));
    args.insert(ConcatenateDataArraysFilter::k_OutputArray_Key, std::make_any<DataPath>(k_OutputArrayPath));

    auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
    REQUIRE(result.result.errors().size() == 1);
    REQUIRE(result.result.errors()[0].code == to_underlying(ConcatenateDataArrays::ErrorCodes::TypeNameMismatch));
  }
  SECTION("Mismatching Component Dimensions")
  {
    Int8ArrayType::CreateWithStore<Int8DataStoreType>(dataStructure, k_TestArray1Name, std::vector<usize>{1}, std::vector<usize>{3, 4});
    Int8ArrayType::CreateWithStore<Int8DataStoreType>(dataStructure, k_TestArray2Name, std::vector<usize>{1}, std::vector<usize>{4, 3});

    args.insert(ConcatenateDataArraysFilter::k_InputArrays_Key, std::make_any<std::vector<DataPath>>(std::vector<DataPath>{k_InputArrayPaths}));
    args.insert(ConcatenateDataArraysFilter::k_OutputArray_Key, std::make_any<DataPath>(k_OutputArrayPath));

    auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
    REQUIRE(result.result.errors().size() == 1);
    REQUIRE(result.result.errors()[0].code == to_underlying(ConcatenateDataArrays::ErrorCodes::ComponentShapeMismatch));
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
