#include "SimplnxCore/Filters/Algorithms/InitializeData.hpp"
#include "SimplnxCore/Filters/InitializeDataFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/Common/TypeTraits.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <catch2/catch.hpp>
#include <nonstd/span.hpp>

#include <limits>
#include <memory>
#include <optional>

using namespace nx::core;

namespace
{
const DataPath k_BaselinePath = DataPath({"baseline"});
const DataPath k_ExemplarPath = DataPath({"exemplar"});
const DataPath k_BulkIntPath = DataPath({"BulkInt"});
const DataPath k_BulkBoolPath = DataPath({"BulkBool"});

constexpr usize k_BulkTupleCount = 25000;
constexpr usize k_BulkComponentCount = 3;

DataStructure CreateBulkInitializationData(bool configuredStores)
{
  DataStructure dataStructure;
  std::shared_ptr<AbstractDataStore<int32>> intStore;
  std::shared_ptr<AbstractDataStore<bool>> boolStore;
  if(configuredStores)
  {
    intStore = data_store_utilities::CreateDataStore<int32>(dataStructure, k_BulkIntPath, {k_BulkTupleCount}, {k_BulkComponentCount});
    boolStore = data_store_utilities::CreateDataStore<bool>(dataStructure, k_BulkBoolPath, {k_BulkTupleCount}, {k_BulkComponentCount});
  }
  else
  {
    intStore = std::make_shared<Int32DataStoreType>(std::vector<usize>{k_BulkTupleCount}, std::vector<usize>{k_BulkComponentCount}, std::optional<int32>{});
    boolStore = std::make_shared<BoolDataStoreType>(std::vector<usize>{k_BulkTupleCount}, std::vector<usize>{k_BulkComponentCount}, std::optional<bool>{});
  }
  REQUIRE(Int32ArrayType::Create(dataStructure, k_BulkIntPath.getTargetName(), intStore) != nullptr);
  REQUIRE(BoolArrayType::Create(dataStructure, k_BulkBoolPath.getTargetName(), boolStore) != nullptr);
  return dataStructure;
}

Arguments CreateIncrementalArguments(const DataPath& path, std::string start, std::string step)
{
  Arguments args;
  args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(path));
  args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(1));
  args.insertOrAssign(InitializeDataFilter::k_StartingFillValue_Key, std::make_any<std::string>(std::move(start)));
  args.insertOrAssign(InitializeDataFilter::k_StepOperation_Key, std::make_any<uint64>(0));
  args.insertOrAssign(InitializeDataFilter::k_StepValue_Key, std::make_any<std::string>(std::move(step)));
  return args;
}

template <typename T>
std::vector<T> ReadBulkValues(const DataStructure& dataStructure, const DataPath& path)
{
  const auto& array = dataStructure.getDataRefAs<DataArray<T>>(path);
  auto values = std::make_unique<T[]>(array.getSize());
  auto arrayReadResult = array.getDataStoreRef().copyIntoBuffer(0, nonstd::span<T>(values.get(), array.getSize()));
  SIMPLNX_RESULT_REQUIRE_VALID(arrayReadResult);
  return std::vector<T>(values.get(), values.get() + array.getSize());
}

template <typename T, bool Standardized = false>
void BoundsCheck(const DataArray<T>& dataArray, const std::vector<T>& compBounds)
{
  usize numTup = RequireTupleCount(dataArray.getNumberOfTuples());
  usize numComp = dataArray.getNumberOfComponents();

  REQUIRE(compBounds.size() == numComp * 2);

  for(usize tup = 0; tup < numTup; tup++)
  {
    T currentComp = dataArray[tup * numComp];
    for(usize comp = 0; comp < numComp; comp++)
    {
      T value = dataArray[tup * numComp + comp];
      if constexpr(!std::is_same_v<T, bool>)
      {
        REQUIRE(value >= compBounds[comp * 2]);
        REQUIRE(value <= compBounds[comp * 2 + 1]);

        if(comp != 0)
        {
          if constexpr(Standardized)
          {
            REQUIRE(currentComp == value);
          }

          if constexpr(!Standardized)
          {
            REQUIRE(currentComp != value);
          }
        }
      }

      if constexpr(std::is_same_v<T, bool>)
      {
        REQUIRE((value == compBounds[comp * 2] || value == compBounds[comp * 2 + 1]));
      }
    }
  }
}

} // namespace

TEST_CASE("SimplnxCore::InitializeDataFilter 1: Single Component Fill Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_single_comp_fill.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(0));
    args.insertOrAssign(InitializeDataFilter::k_InitValue_Key, std::make_any<std::string>("-3.14"));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  unit_test::CompareArrays<float32>(dataStructure, ::k_ExemplarPath, ::k_BaselinePath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter 2: Multi Component Single-Value Fill Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_multi_comp_single_val_fill.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(0));
    args.insertOrAssign(InitializeDataFilter::k_InitValue_Key, std::make_any<std::string>("53"));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  unit_test::CompareArrays<int32>(dataStructure, ::k_ExemplarPath, ::k_BaselinePath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter 3: Multi Component Multi-Value Fill Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_multi_comp_multi_val_fill.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(0));
    args.insertOrAssign(InitializeDataFilter::k_InitValue_Key, std::make_any<std::string>("123;0;-38"));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  unit_test::CompareArrays<int32>(dataStructure, ::k_ExemplarPath, ::k_BaselinePath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter 4: Single Component Incremental-Addition Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_single_comp_inc_add.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(1));
    args.insertOrAssign(InitializeDataFilter::k_StartingFillValue_Key, std::make_any<std::string>("-2.09"));
    args.insertOrAssign(InitializeDataFilter::k_StepOperation_Key, std::make_any<uint64>(0));
    args.insertOrAssign(InitializeDataFilter::k_StepValue_Key, std::make_any<std::string>("10.67"));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  unit_test::CompareArrays<float32>(dataStructure, ::k_ExemplarPath, ::k_BaselinePath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter 5: Multi Component Single-Value Incremental-Addition Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_multi_comp_single_val_inc_add.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(1));
    args.insertOrAssign(InitializeDataFilter::k_StartingFillValue_Key, std::make_any<std::string>("-126"));
    args.insertOrAssign(InitializeDataFilter::k_StepOperation_Key, std::make_any<uint64>(0));
    args.insertOrAssign(InitializeDataFilter::k_StepValue_Key, std::make_any<std::string>("43"));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  unit_test::CompareArrays<int32>(dataStructure, ::k_ExemplarPath, ::k_BaselinePath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter 6: Multi Component Multi-Value Incremental-Addition Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_multi_comp_multi_val_inc_add.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(1));
    args.insertOrAssign(InitializeDataFilter::k_StartingFillValue_Key, std::make_any<std::string>("34;0;-71"));
    args.insertOrAssign(InitializeDataFilter::k_StepOperation_Key, std::make_any<uint64>(0));
    args.insertOrAssign(InitializeDataFilter::k_StepValue_Key, std::make_any<std::string>("-3;0;7"));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  unit_test::CompareArrays<int32>(dataStructure, ::k_ExemplarPath, ::k_BaselinePath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter 7: Single Component Incremental-Subtraction Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_single_comp_inc_sub.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(1));
    args.insertOrAssign(InitializeDataFilter::k_StartingFillValue_Key, std::make_any<std::string>("0.567"));
    args.insertOrAssign(InitializeDataFilter::k_StepOperation_Key, std::make_any<uint64>(1));
    args.insertOrAssign(InitializeDataFilter::k_StepValue_Key, std::make_any<std::string>("1.43"));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  unit_test::CompareArrays<float32>(dataStructure, ::k_ExemplarPath, ::k_BaselinePath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter 8: Multi Component Single-Value Incremental-Subtraction Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_multi_comp_single_val_inc_sub.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(1));
    args.insertOrAssign(InitializeDataFilter::k_StartingFillValue_Key, std::make_any<std::string>("7"));
    args.insertOrAssign(InitializeDataFilter::k_StepOperation_Key, std::make_any<uint64>(1));
    args.insertOrAssign(InitializeDataFilter::k_StepValue_Key, std::make_any<std::string>("-1"));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  unit_test::CompareArrays<int32>(dataStructure, ::k_ExemplarPath, ::k_BaselinePath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter 9: Multi Component Multi-Value Incremental-Subtraction Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_multi_comp_multi_val_inc_sub.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(1));
    args.insertOrAssign(InitializeDataFilter::k_StartingFillValue_Key, std::make_any<std::string>("100;0;-1"));
    args.insertOrAssign(InitializeDataFilter::k_StepOperation_Key, std::make_any<uint64>(1));
    args.insertOrAssign(InitializeDataFilter::k_StepValue_Key, std::make_any<std::string>("2;16;-10"));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  unit_test::CompareArrays<int32>(dataStructure, ::k_ExemplarPath, ::k_BaselinePath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter 10: Single Component Random-With-Range Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_single_comp_rwr.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(3));
    args.insertOrAssign(InitializeDataFilter::k_UseSeed_Key, std::make_any<bool>(true));
    args.insertOrAssign(InitializeDataFilter::k_SeedValue_Key, std::make_any<uint64>(5489));
    args.insertOrAssign(InitializeDataFilter::k_SeedArrayName_Key, std::make_any<std::string>("InitializeDataFilter SeedValue Test"));
    args.insertOrAssign(InitializeDataFilter::k_StandardizeSeed_Key, std::make_any<bool>(false));
    args.insertOrAssign(InitializeDataFilter::k_InitStartRange_Key, std::make_any<std::string>("2.62"));
    args.insertOrAssign(InitializeDataFilter::k_InitEndRange_Key, std::make_any<std::string>("6666.66"));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  ::BoundsCheck<float32, false>(dataStructure.getDataRefAs<Float32ArrayType>(::k_BaselinePath), {2.62f, 6666.66f});

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter 11: Multi Component Single-Value Standardized Random-With-Range Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_multi_comp_single_val_stand_rwr.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(3));
    args.insertOrAssign(InitializeDataFilter::k_UseSeed_Key, std::make_any<bool>(true));
    args.insertOrAssign(InitializeDataFilter::k_SeedValue_Key, std::make_any<uint64>(5489));
    args.insertOrAssign(InitializeDataFilter::k_SeedArrayName_Key, std::make_any<std::string>("InitializeDataFilter SeedValue Test"));
    args.insertOrAssign(InitializeDataFilter::k_StandardizeSeed_Key, std::make_any<bool>(true));
    args.insertOrAssign(InitializeDataFilter::k_InitStartRange_Key, std::make_any<std::string>("-6.283185")); // -2 pi
    args.insertOrAssign(InitializeDataFilter::k_InitEndRange_Key, std::make_any<std::string>("6.283185"));    // 2 pi

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  ::BoundsCheck<float32, true>(dataStructure.getDataRefAs<Float32ArrayType>(::k_BaselinePath), {-6.283185f, 6.283185f, -6.28318f, 6.283185f, -6.28318f, 6.283185f});

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter 12: Multi Component Single-Value Non-Standardized Random-With-Range Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_multi_comp_single_val_non_stand_rwr.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(3));
    args.insertOrAssign(InitializeDataFilter::k_UseSeed_Key, std::make_any<bool>(true));
    args.insertOrAssign(InitializeDataFilter::k_SeedValue_Key, std::make_any<uint64>(5489));
    args.insertOrAssign(InitializeDataFilter::k_SeedArrayName_Key, std::make_any<std::string>("InitializeDataFilter SeedValue Test"));
    args.insertOrAssign(InitializeDataFilter::k_StandardizeSeed_Key, std::make_any<bool>(false));
    args.insertOrAssign(InitializeDataFilter::k_InitStartRange_Key, std::make_any<std::string>("-1000"));
    args.insertOrAssign(InitializeDataFilter::k_InitEndRange_Key, std::make_any<std::string>("1000"));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  ::BoundsCheck<int32, false>(dataStructure.getDataRefAs<Int32ArrayType>(::k_BaselinePath), {-1000, 1000, -1000, 1000, -1000, 1000});

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter 13: Multi Component Multi-Value Non-Standardized Random-With-Range Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_multi_comp_multi_val_non_stand_rwr.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(3));
    args.insertOrAssign(InitializeDataFilter::k_UseSeed_Key, std::make_any<bool>(true));
    args.insertOrAssign(InitializeDataFilter::k_SeedValue_Key, std::make_any<uint64>(5489));
    args.insertOrAssign(InitializeDataFilter::k_SeedArrayName_Key, std::make_any<std::string>("InitializeDataFilter SeedValue Test"));
    args.insertOrAssign(InitializeDataFilter::k_StandardizeSeed_Key, std::make_any<bool>(false));
    args.insertOrAssign(InitializeDataFilter::k_InitStartRange_Key, std::make_any<std::string>("-500;0;19"));
    args.insertOrAssign(InitializeDataFilter::k_InitEndRange_Key, std::make_any<std::string>("-1;0;1000"));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  ::BoundsCheck<int32, false>(dataStructure.getDataRefAs<Int32ArrayType>(::k_BaselinePath), {-500, -1, 0, 0, 19, 1000});

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter 14: Boolean Multi Component Single-Value Fill Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_multi_comp_bool_single_val_fill.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(0));
    args.insertOrAssign(InitializeDataFilter::k_InitValue_Key, std::make_any<std::string>("False"));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  unit_test::CompareArrays<bool>(dataStructure, ::k_ExemplarPath, ::k_BaselinePath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter 15: Boolean Multi Component Incremental-Addition Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_multi_comp_bool_inc_addition.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(1));
    args.insertOrAssign(InitializeDataFilter::k_StartingFillValue_Key, std::make_any<std::string>("1;0;0"));
    args.insertOrAssign(InitializeDataFilter::k_StepOperation_Key, std::make_any<uint64>(0));
    args.insertOrAssign(InitializeDataFilter::k_StepValue_Key, std::make_any<std::string>("1;0;1"));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  unit_test::CompareArrays<bool>(dataStructure, ::k_ExemplarPath, ::k_BaselinePath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter 16: Boolean Multi Component Incremental-Subtraction Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_multi_comp_bool_inc_subtraction.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(1));
    args.insertOrAssign(InitializeDataFilter::k_StartingFillValue_Key, std::make_any<std::string>("0;1;1"));
    args.insertOrAssign(InitializeDataFilter::k_StepOperation_Key, std::make_any<uint64>(1));
    args.insertOrAssign(InitializeDataFilter::k_StepValue_Key, std::make_any<std::string>("1;0;1"));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  unit_test::CompareArrays<bool>(dataStructure, ::k_ExemplarPath, ::k_BaselinePath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter 17: Boolean Multi Component Standardized Random-With-Range Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_multi_comp_bool_stand_rwr.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(3));
    args.insertOrAssign(InitializeDataFilter::k_UseSeed_Key, std::make_any<bool>(true));
    args.insertOrAssign(InitializeDataFilter::k_SeedValue_Key, std::make_any<uint64>(5489));
    args.insertOrAssign(InitializeDataFilter::k_SeedArrayName_Key, std::make_any<std::string>("InitializeDataFilter SeedValue Test"));
    args.insertOrAssign(InitializeDataFilter::k_StandardizeSeed_Key, std::make_any<bool>(true));
    args.insertOrAssign(InitializeDataFilter::k_InitStartRange_Key, std::make_any<std::string>("0"));
    args.insertOrAssign(InitializeDataFilter::k_InitEndRange_Key, std::make_any<std::string>("1;0;1"));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  ::BoundsCheck<bool, true>(dataStructure.getDataRefAs<BoolArrayType>(::k_BaselinePath), {false, true, false, false, false, true});

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter 18: Single Component Random Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_single_comp_rand.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(2));
    args.insertOrAssign(InitializeDataFilter::k_UseSeed_Key, std::make_any<bool>(true));
    args.insertOrAssign(InitializeDataFilter::k_SeedValue_Key, std::make_any<uint64>(5489));
    args.insertOrAssign(InitializeDataFilter::k_SeedArrayName_Key, std::make_any<std::string>("InitializeDataFilter SeedValue Test"));
    args.insertOrAssign(InitializeDataFilter::k_StandardizeSeed_Key, std::make_any<bool>(false));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  ::BoundsCheck<uint8, false>(dataStructure.getDataRefAs<UInt8ArrayType>(::k_BaselinePath), {std::numeric_limits<uint8>::min(), std::numeric_limits<uint8>::max()});

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter 19: Multi Component Standardized-Random Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_multi_comp_stand_rand.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(2));
    args.insertOrAssign(InitializeDataFilter::k_UseSeed_Key, std::make_any<bool>(true));
    args.insertOrAssign(InitializeDataFilter::k_SeedValue_Key, std::make_any<uint64>(5489));
    args.insertOrAssign(InitializeDataFilter::k_SeedArrayName_Key, std::make_any<std::string>("InitializeDataFilter SeedValue Test"));
    args.insertOrAssign(InitializeDataFilter::k_StandardizeSeed_Key, std::make_any<bool>(true));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  ::BoundsCheck<uint32, true>(dataStructure.getDataRefAs<UInt32ArrayType>(::k_BaselinePath),
                              {std::numeric_limits<uint32>::min(), std::numeric_limits<uint32>::max(), std::numeric_limits<uint32>::min(), std::numeric_limits<uint32>::max(),
                               std::numeric_limits<uint32>::min(), std::numeric_limits<uint32>::max()});

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter 20: Multi Component Non-Standardized-Random Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_multi_comp_non_stand_rand.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(2));
    args.insertOrAssign(InitializeDataFilter::k_UseSeed_Key, std::make_any<bool>(true));
    args.insertOrAssign(InitializeDataFilter::k_SeedValue_Key, std::make_any<uint64>(5489));
    args.insertOrAssign(InitializeDataFilter::k_SeedArrayName_Key, std::make_any<std::string>("InitializeDataFilter SeedValue Test"));
    args.insertOrAssign(InitializeDataFilter::k_StandardizeSeed_Key, std::make_any<bool>(false));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  ::BoundsCheck<float32, false>(dataStructure.getDataRefAs<Float32ArrayType>(::k_BaselinePath),
                                {(-1 * (std::numeric_limits<float32>::max() - 1)), std::numeric_limits<float32>::max(), (-1 * (std::numeric_limits<float32>::max() - 1)),
                                 std::numeric_limits<float32>::max(), (-1 * (std::numeric_limits<float32>::max() - 1)), std::numeric_limits<float32>::max()});

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter 21: Boolean Single Component Fill Initialization", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "initialize_data_test_files.tar.gz", "initialize_data_test_files");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/initialize_data_test_files/7_0_single_comp_bool_fill.dream3d", unit_test::k_TestFilesDir)));

  {
    // Configure the filter arguments.
    InitializeDataFilter filter;
    Arguments args;

    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(::k_BaselinePath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(0));
    args.insertOrAssign(InitializeDataFilter::k_InitValue_Key, std::make_any<std::string>("False"));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  unit_test::CompareArrays<bool>(dataStructure, ::k_ExemplarPath, ::k_BaselinePath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter: Bounded Multi-Component Incremental Writes", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);

  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure = CreateBulkInitializationData(false);
  auto& array = dataStructure.getDataRefAs<IDataArray>(k_BulkIntPath);
  scope.requireExpectedStore(array);

  InitializeDataFilter filter;
  const Arguments args = CreateIncrementalArguments(k_BulkIntPath, "1;10;-5", "2;-3;4");
  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  const auto values = ReadBulkValues<int32>(dataStructure, k_BulkIntPath);
  for(usize tuple = 0; tuple < k_BulkTupleCount; tuple++)
  {
    REQUIRE(values[tuple * k_BulkComponentCount] == 1 + static_cast<int32>(tuple) * 2);
    REQUIRE(values[tuple * k_BulkComponentCount + 1] == 10 - static_cast<int32>(tuple) * 3);
    REQUIRE(values[tuple * k_BulkComponentCount + 2] == -5 + static_cast<int32>(tuple) * 4);
  }
}

TEST_CASE("SimplnxCore::InitializeDataFilter: Boolean Incremental Text Does Not Throw In Preflight", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  InitializeDataFilter filter;
  DataStructure dataStructure;
  const DataPath arrayPath({"Data"});
  auto store = data_store_utilities::CreateDataStore<bool>(dataStructure, arrayPath, {2}, {1});
  REQUIRE(store != nullptr);
  REQUIRE(BoolArrayType::Create(dataStructure, arrayPath.getTargetName(), store) != nullptr);

  // CreateDataArrayAdvancedFilter has no boolean NumericType; boolean steps use uint8 text.
  auto args = CreateIncrementalArguments(arrayPath, "false", "1");
  REQUIRE_NOTHROW(static_cast<void>(filter.preflight(dataStructure, args)));
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<BoolArrayType>(arrayPath));
  const auto& array = dataStructure.getDataRefAs<BoolArrayType>(arrayPath);
  REQUIRE(array.getSize() == 2);
  REQUIRE(array[0] == false);
  REQUIRE(array[1] == true);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeDataFilter: Random Range Start Greater Than End Is Rejected", "[SimplnxCore][InitializeDataFilter]")
{
  unit_test::LoadPlugins();

  InitializeDataFilter filter;
  DataStructure dataStructure;
  const DataPath arrayPath({"Data"});
  auto store = data_store_utilities::CreateDataStore<int32>(dataStructure, arrayPath, {3}, {1});
  REQUIRE(store != nullptr);
  REQUIRE(Int32ArrayType::Create(dataStructure, arrayPath.getTargetName(), store) != nullptr);

  SECTION("int32 reversed range")
  {
    Arguments args;
    args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, std::make_any<DataPath>(arrayPath));
    args.insertOrAssign(InitializeDataFilter::k_InitType_Key, std::make_any<uint64>(3));
    args.insertOrAssign(InitializeDataFilter::k_InitStartRange_Key, std::make_any<std::string>("10"));
    args.insertOrAssign(InitializeDataFilter::k_InitEndRange_Key, std::make_any<std::string>("0"));
    args.insertOrAssign(InitializeDataFilter::k_SeedArrayName_Key, std::make_any<std::string>("SeedArray"));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors().size() == 1);
    REQUIRE(preflightResult.output_actions.errors()[0].code == -11615);
  }
}

// Fails on the earlier code only when the standard library checks its assertions. A Release build computed the same values.
TEST_CASE("SimplnxCore::InitializeDataFilter: Full UInt64 random range", "[SimplnxCore][InitializeDataFilter]")
{
  DataStructure ds;
  auto* valuesPtr = UInt64ArrayType::CreateWithStore<DataStore<uint64>>(ds, "Values", {128}, {1});
  REQUIRE(valuesPtr != nullptr);
  InitializeDataFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(InitializeDataFilter::k_ArrayPath_Key, DataPath({"Values"}));
  args.insertOrAssign(InitializeDataFilter::k_InitType_Key, to_underlying(InitializeType::Random));
  args.insertOrAssign(InitializeDataFilter::k_UseSeed_Key, true);
  args.insertOrAssign(InitializeDataFilter::k_SeedValue_Key, uint64{5489});
  auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  // A fixed seed should sample both halves of the unsigned domain.
  usize upperHalf = 0;
  for(usize i = 0; i < valuesPtr->getSize(); i++)
  {
    if((*valuesPtr)[i] > std::numeric_limits<int64>::max())
    {
      ++upperHalf;
    }
  }
  CHECK(upperHalf > 0);
  CHECK(upperHalf < valuesPtr->getSize());
}
