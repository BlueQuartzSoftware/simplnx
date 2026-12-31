#include "SimplnxCore/Filters/Algorithms/InitializeData.hpp"
#include "SimplnxCore/Filters/CreateDataArrayAdvancedFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/Common/TypeTraits.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Parameters/DynamicTableParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <algorithm>
#include <catch2/catch.hpp>

#include <array>

#include <cmath>
#include <limits>

using namespace nx::core;

TEST_CASE("SimplnxCore::CreateDataArrayAdvancedFilter(Instantiate)", "[SimplnxCore][CreateDataArrayAdvancedFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  static constexpr uint64 k_NComp = 3;
  static constexpr uint64 k_NumTuples = 25;
  const static DynamicTableInfo::TableDataType kTupleDims = {{static_cast<double>(k_NumTuples)}};
  static const DataPath kDataPath({"foo"});

  SECTION("Component-specific fill values")
  {
    CreateDataArrayAdvancedFilter filter;
    DataStructure dataStructure;
    Arguments args;
    args.insert(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::int32));
    args.insert(CreateDataArrayAdvancedFilter::k_CompDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{static_cast<double>(k_NComp)}}));
    args.insert(CreateDataArrayAdvancedFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(kTupleDims));
    args.insert(CreateDataArrayAdvancedFilter::k_DataPath_Key, std::make_any<DataPath>(kDataPath));
    args.insert(CreateDataArrayAdvancedFilter::k_InitType_Key, std::make_any<uint64>(0));
    args.insert(CreateDataArrayAdvancedFilter::k_InitValue_Key, std::make_any<std::string>("5;17;-3"));

    const auto result = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(kDataPath));
    const auto& array = dataStructure.getDataRefAs<Int32ArrayType>(kDataPath);
    REQUIRE(array.getNumberOfTuples() == k_NumTuples);
    REQUIRE(array.getNumberOfComponents() == k_NComp);
    for(usize tupleIdx = 0; tupleIdx < k_NumTuples; tupleIdx++)
    {
      REQUIRE(array[tupleIdx * k_NComp] == 5);
      REQUIRE(array[tupleIdx * k_NComp + 1] == 17);
      REQUIRE(array[tupleIdx * k_NComp + 2] == -3);
    }
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }

  SECTION("Component-specific incremental values")
  {
    CreateDataArrayAdvancedFilter filter;
    DataStructure dataStructure;
    Arguments args;
    args.insert(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::int32));
    args.insert(CreateDataArrayAdvancedFilter::k_CompDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{static_cast<double>(k_NComp)}}));
    args.insert(CreateDataArrayAdvancedFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(kTupleDims));
    args.insert(CreateDataArrayAdvancedFilter::k_DataPath_Key, std::make_any<DataPath>(kDataPath));
    args.insert(CreateDataArrayAdvancedFilter::k_InitType_Key, std::make_any<uint64>(1));
    args.insert(CreateDataArrayAdvancedFilter::k_StartingFillValue_Key, std::make_any<std::string>("4;10;-8"));
    args.insert(CreateDataArrayAdvancedFilter::k_StepOperation_Key, std::make_any<uint64>(0));
    args.insert(CreateDataArrayAdvancedFilter::k_StepValue_Key, std::make_any<std::string>("2;-3;5"));

    const auto result = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(kDataPath));
    const auto& array = dataStructure.getDataRefAs<Int32ArrayType>(kDataPath);
    REQUIRE(array.getNumberOfTuples() == k_NumTuples);
    REQUIRE(array.getNumberOfComponents() == k_NComp);
    REQUIRE(array[0] == 4);
    REQUIRE(array[1] == 10);
    REQUIRE(array[2] == -8);
    REQUIRE(array[3] == 6);
    REQUIRE(array[4] == 7);
    REQUIRE(array[5] == -3);
    REQUIRE(array[6] == 8);
    REQUIRE(array[7] == 4);
    REQUIRE(array[8] == 2);
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }

  SECTION("Fixed-seed component-specific random range")
  {
    CreateDataArrayAdvancedFilter filter;
    DataStructure dataStructure;
    Arguments args;
    args.insert(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::int32));
    args.insert(CreateDataArrayAdvancedFilter::k_CompDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{static_cast<double>(k_NComp)}}));
    args.insert(CreateDataArrayAdvancedFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(kTupleDims));
    args.insert(CreateDataArrayAdvancedFilter::k_DataPath_Key, std::make_any<DataPath>(kDataPath));
    args.insert(CreateDataArrayAdvancedFilter::k_InitType_Key, std::make_any<uint64>(3));
    args.insert(CreateDataArrayAdvancedFilter::k_UseSeed_Key, std::make_any<bool>(true));
    args.insert(CreateDataArrayAdvancedFilter::k_SeedValue_Key, std::make_any<uint64>(8675309));
    args.insert(CreateDataArrayAdvancedFilter::k_StandardizeSeed_Key, std::make_any<bool>(false));
    args.insert(CreateDataArrayAdvancedFilter::k_InitStartRange_Key, std::make_any<std::string>("4;10;-8"));
    args.insert(CreateDataArrayAdvancedFilter::k_InitEndRange_Key, std::make_any<std::string>("6;12;-6"));

    const auto result = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(kDataPath));
    const auto& array = dataStructure.getDataRefAs<Int32ArrayType>(kDataPath);
    REQUIRE(array.getNumberOfTuples() == k_NumTuples);
    REQUIRE(array.getNumberOfComponents() == k_NComp);
    for(usize tupleIdx = 0; tupleIdx < k_NumTuples; tupleIdx++)
    {
      REQUIRE(array[tupleIdx * k_NComp] >= 4);
      REQUIRE(array[tupleIdx * k_NComp] <= 6);
      REQUIRE(array[tupleIdx * k_NComp + 1] >= 10);
      REQUIRE(array[tupleIdx * k_NComp + 1] <= 12);
      REQUIRE(array[tupleIdx * k_NComp + 2] >= -8);
      REQUIRE(array[tupleIdx * k_NComp + 2] <= -6);
    }
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("SimplnxCore::CreateDataArrayAdvancedFilter(Invalid Parameters)", "[SimplnxCore][CreateDataArrayAdvancedFilter]")
{
  unit_test::LoadPlugins();

  static constexpr uint64 k_NComp = 3;
  static constexpr uint64 k_NumTuples = 25;
  const static DynamicTableInfo::TableDataType kTupleDims = {{static_cast<double>(k_NumTuples)}};
  static const DataPath kDataPath({"foo"});

  CreateDataArrayAdvancedFilter filter;
  DataStructure dataStructure;
  Arguments args;

  SECTION("Section1")
  {
    args.insert(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::uint16));
    args.insert(CreateDataArrayAdvancedFilter::k_CompDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{static_cast<double>(k_NComp)}}));
    args.insert(CreateDataArrayAdvancedFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(kTupleDims));
    args.insert(CreateDataArrayAdvancedFilter::k_DataPath_Key, std::make_any<DataPath>(kDataPath));
    args.insert(CreateDataArrayAdvancedFilter::k_InitValue_Key, std::make_any<std::string>("-1"));

    auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  }
  SECTION("Section2")
  {
    args.insert(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::int8));
    args.insert(CreateDataArrayAdvancedFilter::k_CompDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{static_cast<double>(k_NComp)}}));
    args.insert(CreateDataArrayAdvancedFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(kTupleDims));
    args.insert(CreateDataArrayAdvancedFilter::k_DataPath_Key, std::make_any<DataPath>(kDataPath));
    args.insert(CreateDataArrayAdvancedFilter::k_InitValue_Key, std::make_any<std::string>("1024"));

    auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  }
  SECTION("Section3")
  {
    args.insert(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::float32));
    args.insert(CreateDataArrayAdvancedFilter::k_CompDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{0.0}}));
    args.insert(CreateDataArrayAdvancedFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(kTupleDims));
    args.insert(CreateDataArrayAdvancedFilter::k_DataPath_Key, std::make_any<DataPath>(kDataPath));
    args.insert(CreateDataArrayAdvancedFilter::k_InitValue_Key, std::make_any<std::string>("1"));

    auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  }
  SECTION("Section4")
  {
    args.insert(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::float32));
    args.insert(CreateDataArrayAdvancedFilter::k_CompDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{1.0}}));

    DynamicTableInfo::TableDataType tupleDims = {{0.0}};
    args.insert(CreateDataArrayAdvancedFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(tupleDims));
    args.insert(CreateDataArrayAdvancedFilter::k_DataPath_Key, std::make_any<DataPath>(kDataPath));
    args.insert(CreateDataArrayAdvancedFilter::k_InitValue_Key, std::make_any<std::string>("1"));

    auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  }
  SECTION("Section5")
  {
    args.insert(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::int8));
    args.insert(CreateDataArrayAdvancedFilter::k_CompDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{1.0}}));
    DynamicTableInfo::TableDataType tupleDims = {{1.0}};
    args.insert(CreateDataArrayAdvancedFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(tupleDims));
    args.insert(CreateDataArrayAdvancedFilter::k_DataPath_Key, std::make_any<DataPath>(kDataPath));
    args.insert(CreateDataArrayAdvancedFilter::k_InitValue_Key, std::make_any<std::string>(""));

    auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  }
  SECTION("Section6")
  {
    args.insert(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::int8));
    args.insert(CreateDataArrayAdvancedFilter::k_CompDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{1.0}}));
    DynamicTableInfo::TableDataType tupleDims = {{1.0}};
    args.insert(CreateDataArrayAdvancedFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(tupleDims));
    args.insert(CreateDataArrayAdvancedFilter::k_DataPath_Key, std::make_any<DataPath>(kDataPath));
    args.insert(CreateDataArrayAdvancedFilter::k_InitValue_Key, std::make_any<std::string>("1000"));

    auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);

    args.insert(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::uint8));
    args.insert(CreateDataArrayAdvancedFilter::k_InitValue_Key, std::make_any<std::string>("-1"));
    result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);

    args.insert(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::int16));
    args.insert(CreateDataArrayAdvancedFilter::k_InitValue_Key, std::make_any<std::string>("70000"));
    result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);

    args.insert(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::uint16));
    args.insert(CreateDataArrayAdvancedFilter::k_InitValue_Key, std::make_any<std::string>("-1"));
    result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);

    args.insert(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::int32));
    args.insert(CreateDataArrayAdvancedFilter::k_InitValue_Key, std::make_any<std::string>("4294967297"));
    result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);

    args.insert(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::int32));
    args.insert(CreateDataArrayAdvancedFilter::k_InitValue_Key, std::make_any<std::string>("-4294967297"));
    result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CreateDataArrayAdvancedFilter: Non-Integer Text Does Not Throw In Preflight", "[SimplnxCore][CreateDataArrayAdvancedFilter]")
{
  unit_test::LoadPlugins();

  CreateDataArrayAdvancedFilter filter;
  DataStructure dataStructure;
  const DataPath arrayPath({"Data"});
  Arguments args;
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_DataPath_Key, std::make_any<DataPath>(arrayPath));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_AdvancedOptions_Key, std::make_any<bool>(true));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitType_Key, std::make_any<uint64>(1));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_StepOperation_Key, std::make_any<uint64>(0));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_StepValue_Key, std::make_any<std::string>("1"));

  const auto checkValues = [&]<typename T, usize N>(const std::array<T, N>& expectedValues) {
    REQUIRE_NOTHROW(static_cast<void>(filter.preflight(dataStructure, args)));
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<DataArray<T>>(arrayPath));
    const auto& array = dataStructure.getDataRefAs<DataArray<T>>(arrayPath);
    REQUIRE(array.getSize() == N);
    for(usize valueIdx = 0; valueIdx < N; valueIdx++)
    {
      CAPTURE(valueIdx);
      REQUIRE(array[valueIdx] == expectedValues[valueIdx]);
    }
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  };

  SECTION("a: Fractional float32 incremental start")
  {
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::float32));
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{3}}));
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_CompDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{1}}));
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_StartingFillValue_Key, std::make_any<std::string>(".5"));
    checkValues(std::array<float32, 3>{0.5f, 1.5f, 2.5f});
  }
  SECTION("b: uint64 incremental start above int64 maximum")
  {
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::uint64));
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{2}}));
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_CompDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{1}}));
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_StartingFillValue_Key, std::make_any<std::string>("10000000000000000000"));
    checkValues(std::array<uint64, 2>{10000000000000000000ULL, 10000000000000000001ULL});
  }
  SECTION("c: Fractional float32 component fill values")
  {
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::float32));
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{1}}));
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_CompDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{3}}));
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitType_Key, std::make_any<uint64>(0));
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitValue_Key, std::make_any<std::string>(".25;.5;.75"));
    checkValues(std::array<float32, 3>{0.25f, 0.5f, 0.75f});
  }
  SECTION("e: A single step applies to all int32 components")
  {
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::int32));
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{2}}));
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_CompDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{3}}));
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_StartingFillValue_Key, std::make_any<std::string>("0;1;2"));
    checkValues(std::array<int32, 6>{0, 1, 2, 1, 2, 3});
  }
}

TEST_CASE("SimplnxCore::CreateDataArrayAdvancedFilter: Standardized Seeded Float Random Is Identical And Reproducible", "[SimplnxCore][CreateDataArrayAdvancedFilter]")
{
  unit_test::LoadPlugins();

  CreateDataArrayAdvancedFilter filter;
  const DataPath arrayPath({"Data"});
  Arguments args;
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_DataPath_Key, std::make_any<DataPath>(arrayPath));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_AdvancedOptions_Key, std::make_any<bool>(true));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{50}}));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_CompDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{3}}));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitType_Key, std::make_any<uint64>(2));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_UseSeed_Key, std::make_any<bool>(true));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_SeedValue_Key, std::make_any<uint64>(5489));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_StandardizeSeed_Key, std::make_any<bool>(true));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_SeedArrayName_Key, std::make_any<std::string>("SeedArray"));

  const auto checkRandom = [&](auto value) {
    using ValueType = decltype(value);
    DataStructure firstRun;
    DataStructure secondRun;
    auto firstResult = filter.execute(firstRun, args);
    SIMPLNX_RESULT_REQUIRE_VALID(firstResult.result);
    auto secondResult = filter.execute(secondRun, args);
    SIMPLNX_RESULT_REQUIRE_VALID(secondResult.result);

    REQUIRE_NOTHROW(firstRun.getDataRefAs<DataArray<ValueType>>(arrayPath));
    REQUIRE_NOTHROW(secondRun.getDataRefAs<DataArray<ValueType>>(arrayPath));
    const auto& firstArray = firstRun.getDataRefAs<DataArray<ValueType>>(arrayPath);
    const auto& secondArray = secondRun.getDataRefAs<DataArray<ValueType>>(arrayPath);
    REQUIRE(firstArray.getNumberOfTuples() == 50);
    REQUIRE(firstArray.getNumberOfComponents() == 3);
    REQUIRE(secondArray.getNumberOfTuples() == 50);
    REQUIRE(secondArray.getNumberOfComponents() == 3);
    for(usize tupleIdx = 0; tupleIdx < 50; tupleIdx++)
    {
      CAPTURE(tupleIdx);
      REQUIRE(firstArray[3 * tupleIdx] == firstArray[3 * tupleIdx + 1]);
      REQUIRE(firstArray[3 * tupleIdx] == firstArray[3 * tupleIdx + 2]);
      REQUIRE(secondArray[3 * tupleIdx] == secondArray[3 * tupleIdx + 1]);
      REQUIRE(secondArray[3 * tupleIdx] == secondArray[3 * tupleIdx + 2]);
    }
    for(usize valueIdx = 0; valueIdx < 150; valueIdx++)
    {
      CAPTURE(valueIdx);
      REQUIRE(firstArray[valueIdx] == secondArray[valueIdx]);
    }
    unit_test::CheckArraysInheritTupleDims(firstRun);
    unit_test::CheckArraysInheritTupleDims(secondRun);
  };

  SECTION("float32")
  {
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::float32));
    checkRandom(float32{});
  }
  SECTION("float64")
  {
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::float64));
    checkRandom(float64{});
  }
}

TEST_CASE("SimplnxCore::CreateDataArrayAdvancedFilter: Random Range Start Greater Than End Is Rejected", "[SimplnxCore][CreateDataArrayAdvancedFilter]")
{
  unit_test::LoadPlugins();

  CreateDataArrayAdvancedFilter filter;
  DataStructure dataStructure;
  const DataPath arrayPath({"Data"});
  Arguments args;
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_DataPath_Key, std::make_any<DataPath>(arrayPath));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_AdvancedOptions_Key, std::make_any<bool>(true));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::int32));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{3}}));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_CompDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{1}}));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitType_Key, std::make_any<uint64>(3));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_SeedArrayName_Key, std::make_any<std::string>("SeedArray"));

  SECTION("int32 reversed range")
  {
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitStartRange_Key, std::make_any<std::string>("10"));
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitEndRange_Key, std::make_any<std::string>("0"));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors().size() == 1);
    REQUIRE(preflightResult.output_actions.errors()[0].code == -11615);
  }
  SECTION("float64 reversed range")
  {
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::float64));
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitStartRange_Key, std::make_any<std::string>("1.5"));
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitEndRange_Key, std::make_any<std::string>("0.5"));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors().size() == 1);
    REQUIRE(preflightResult.output_actions.errors()[0].code == -11615);
  }
  SECTION("Equal endpoints are valid and produce the endpoint")
  {
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitStartRange_Key, std::make_any<std::string>("5"));
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitEndRange_Key, std::make_any<std::string>("5"));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(arrayPath));
    const auto& array = dataStructure.getDataRefAs<Int32ArrayType>(arrayPath);
    REQUIRE(array.getSize() == 3);
    REQUIRE(array[0] == 5);
    REQUIRE(array[1] == 5);
    REQUIRE(array[2] == 5);
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("SimplnxCore::CreateDataArrayAdvancedFilter: Non-Whole Tuple Dimensions Are Rejected", "[SimplnxCore][CreateDataArrayAdvancedFilter]")
{
  unit_test::LoadPlugins();

  const float64 tupleDim = GENERATE(0.5, 2.5, -1.0);
  CAPTURE(tupleDim);
  CreateDataArrayAdvancedFilter filter;
  DataStructure dataStructure;
  Arguments args;
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_DataPath_Key, std::make_any<DataPath>(DataPath({"Data"})));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_AdvancedOptions_Key, std::make_any<bool>(true));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::int32));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{tupleDim}}));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_CompDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{1}}));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitType_Key, std::make_any<uint64>(0));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitValue_Key, std::make_any<std::string>("1"));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors().size() == 1);
  REQUIRE(preflightResult.output_actions.errors()[0].code == -22101);
}

TEST_CASE("SimplnxCore::CreateDataArrayAdvancedFilter: Non-Whole Component Dimensions Are Rejected", "[SimplnxCore][CreateDataArrayAdvancedFilter]")
{
  unit_test::LoadPlugins();

  const float64 compDim = GENERATE(0.5, 2.5, -1.0);
  CAPTURE(compDim);
  CreateDataArrayAdvancedFilter filter;
  DataStructure dataStructure;
  Arguments args;
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_DataPath_Key, std::make_any<DataPath>(DataPath({"Data"})));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_AdvancedOptions_Key, std::make_any<bool>(true));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::int32));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{1}}));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_CompDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{compDim}}));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitType_Key, std::make_any<uint64>(0));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitValue_Key, std::make_any<std::string>("1"));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors().size() == 1);
  REQUIRE(preflightResult.output_actions.errors()[0].code == -22103);
}

TEST_CASE("SimplnxCore::CreateDataArrayAdvanced: Dimension RED component product", "[SimplnxCore][CreateDataArrayAdvanced][DimensionRed]")
{
  CreateDataArrayAdvancedFilter filter;
  DataStructure dataStructure;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitValue_Key, std::make_any<std::string>("1"));
  // (2^32 + 1) * (2^32 - 1) * (2^32 - 1) * (2^32 + 1) = (2^64 - 1)^2, wraps to 1.
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_CompDims_Key,
                      std::make_any<DynamicTableParameter::ValueType>(DynamicTableParameter::ValueType{{4294967297.0, 4294967295.0, 4294967295.0, 4294967297.0}}));
  auto result = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors()[0].code == -79001);
}

TEST_CASE("SimplnxCore::CreateDataArrayAdvanced: Dimension fixed-only tuples and inherited shapes", "[SimplnxCore][CreateDataArrayAdvanced]")
{
  CreateDataArrayAdvancedFilter filter;
  SECTION("Consumed explicit dimensions")
  {
    const std::vector<std::pair<float64, int32>> cases = {{-1.0, -22101},
                                                          {std::numeric_limits<float64>::quiet_NaN(), -22101},
                                                          {-std::numeric_limits<float64>::infinity(), -22101},
                                                          {std::numeric_limits<float64>::infinity(), -79000},
                                                          {std::ldexp(1.0, 64), -79000},
                                                          {0.0, -22101},
                                                          {1.5, -22101}};
    for(const auto& [value, expectedCode] : cases)
    {
      CAPTURE(value, expectedCode);
      DataStructure dataStructure;
      auto args = filter.getDefaultArguments();
      args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitValue_Key, std::make_any<std::string>("1"));

      args.insertOrAssign(CreateDataArrayAdvancedFilter::k_AdvancedOptions_Key, std::make_any<bool>(true));
      args.insertOrAssign(CreateDataArrayAdvancedFilter::k_DataPath_Key, std::make_any<DataPath>(DataPath({"Dimensions"})));
      args.insertOrAssign(CreateDataArrayAdvancedFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableParameter::ValueType{{value}}));
      auto result = filter.preflight(dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
      REQUIRE(result.output_actions.errors()[0].code == expectedCode);
      REQUIRE(result.output_actions.errors()[0].message.find("index 0") != std::string::npos);
      REQUIRE(result.output_actions.errors()[0].message.find("finite whole numbers") != std::string::npos);
    }
  }
  SECTION("Invalid ignored table, including an inherited empty matrix")
  {
    const usize count = GENERATE(usize{0}, usize{2});
    const bool useDimensions = GENERATE(false, true);
    DataStructure dataStructure;
    REQUIRE(AttributeMatrix::Create(dataStructure, "Parent", {count}) != nullptr);
    auto args = filter.getDefaultArguments();
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitValue_Key, std::make_any<std::string>("1"));

    const DataPath path({"Parent", "Dimensions"});
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_AdvancedOptions_Key, std::make_any<bool>(useDimensions));
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_DataPath_Key, std::make_any<DataPath>(path));
    args.insertOrAssign(CreateDataArrayAdvancedFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableParameter::ValueType{{-1}}));
    auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
    CHECK(std::ranges::any_of(result.output_actions.warnings(), [](const Warning& warning) { return warning.code == -22102; }) == useDimensions);
    auto applied = result.output_actions.value().applyAll(dataStructure, IDataAction::Mode::Preflight);
    SIMPLNX_RESULT_REQUIRE_VALID(applied);
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<IArray>(path));
    REQUIRE(dataStructure.getDataRefAs<IArray>(path).getTupleShape() == ShapeType{count});
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("SimplnxCore::CreateDataArrayAdvanced: Dimension tuple product overflow", "[SimplnxCore][CreateDataArrayAdvanced]")
{
  CreateDataArrayAdvancedFilter filter;
  DataStructure dataStructure;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitValue_Key, std::make_any<std::string>("1"));

  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_AdvancedOptions_Key, std::make_any<bool>(true));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_DataPath_Key, std::make_any<DataPath>(DataPath({"Overflow"})));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_TupleDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableParameter::ValueType{{4294967296.0, 4294967296.0}}));
  auto result = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors()[0].code == -79001);
  REQUIRE(result.output_actions.errors()[0].message.find("product") != std::string::npos);
}

TEST_CASE("SimplnxCore::CreateDataArrayAdvanced: Dimension component boundaries before previews", "[SimplnxCore][CreateDataArrayAdvanced]")
{
  const float64 value = GENERATE(std::numeric_limits<float64>::infinity(), std::ldexp(1.0, 64), std::ldexp(1.0, 63));
  const uint64 mode = GENERATE(uint64{0}, uint64{1}, uint64{3});
  CAPTURE(value, mode);
  CreateDataArrayAdvancedFilter filter;
  DataStructure dataStructure;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitValue_Key, std::make_any<std::string>("1"));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitType_Key, std::make_any<uint64>(mode));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_CompDims_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableParameter::ValueType{{value}}));
  auto result = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors()[0].code == (value == std::ldexp(1.0, 63) ? -79006 : -79000));
  REQUIRE(result.output_actions.errors()[0].message.find(value == std::ldexp(1.0, 63) ? "preview storage capacity" : "index 0") != std::string::npos);
}

// Fails on the earlier code only when the standard library checks its assertions. A Release build computed the same values.
TEST_CASE("SimplnxCore::CreateDataArrayAdvancedFilter: UInt64 random range across the signed limit", "[SimplnxCore][CreateDataArrayAdvancedFilter]")
{
  DataStructure ds;
  CreateDataArrayAdvancedFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_NumericType_Key, NumericType::uint64);
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_TupleDims_Key, DynamicTableParameter::ValueType{{128}});
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_DataPath_Key, DataPath({"Values"}));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitType_Key, to_underlying(InitializeType::RangedRandom));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_UseSeed_Key, true);
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_SeedValue_Key, uint64{5489});
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitStartRange_Key, std::string("9223372036854775807"));
  args.insertOrAssign(CreateDataArrayAdvancedFilter::k_InitEndRange_Key, std::string("9223372036854775808"));
  auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto& values = unit_test::GetRequiredData<UInt64ArrayType>(ds, DataPath({"Values"}));
  constexpr uint64 k_Lower = std::numeric_limits<int64>::max();
  usize upperCount = 0;
  for(usize i = 0; i < values.getSize(); i++)
  {
    REQUIRE(values[i] >= k_Lower);
    REQUIRE(values[i] <= k_Lower + 1);
    if(values[i] == k_Lower + 1)
    {
      ++upperCount;
    }
  }
  CHECK(upperCount > 0);
  CHECK(upperCount < values.getSize());
}
