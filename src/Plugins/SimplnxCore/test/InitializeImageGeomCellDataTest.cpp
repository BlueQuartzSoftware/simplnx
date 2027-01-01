#include "SimplnxCore/Filters/InitializeImageGeomCellDataFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/Common/TypeTraits.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/UnitTest/CellTupleCountTest.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"

#include <algorithm>
#include <catch2/catch.hpp>
#include <nonstd/span.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <random>
#include <stdexcept>

using namespace nx::core;
namespace fs = std::filesystem;

namespace
{
const DataPath k_ImageGeomPath{{"ImageGeom"}};
const DataPath k_Int32ArrayPath = k_ImageGeomPath.createChildPath("Int32Array");
const DataPath k_Float32ArrayPath = k_ImageGeomPath.createChildPath("Float32Array");

const std::vector<usize> k_ImageDims = {23, 24, 25};
const std::vector<usize> k_ComponentDims = {3};

Arguments CreateArgs(std::vector<DataPath> cellArrayPaths, DataPath imageGeomPath, uint64 xMin, uint64 yMin, uint64 zMin, uint64 xMax, uint64 yMax, uint64 zMax,
                     InitializeImageGeomCellDataFilter::InitType initType, float64 initValue, std::pair<float64, float64> initRange, uint64 seed = 5489)
{
  Arguments args;

  args.insert(InitializeImageGeomCellDataFilter::k_CellArrayPaths_Key, std::make_any<std::vector<DataPath>>(std::move(cellArrayPaths)));
  args.insert(InitializeImageGeomCellDataFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(std::move(imageGeomPath)));
  args.insert(InitializeImageGeomCellDataFilter::k_MinPoint_Key, std::make_any<std::vector<uint64>>({xMin, yMin, zMin}));
  args.insert(InitializeImageGeomCellDataFilter::k_MaxPoint_Key, std::make_any<std::vector<uint64>>({xMax, yMax, zMax}));
  args.insert(InitializeImageGeomCellDataFilter::k_InitType_Key, std::make_any<uint64>(to_underlying(initType)));
  args.insert(InitializeImageGeomCellDataFilter::k_InitValue_Key, std::make_any<float64>(initValue));
  args.insert(InitializeImageGeomCellDataFilter::k_InitRange_Key, std::make_any<std::vector<float64>>({initRange.first, initRange.second}));
  args.insert(InitializeImageGeomCellDataFilter::k_UseSeed_Key, std::make_any<bool>(true));
  args.insert(InitializeImageGeomCellDataFilter::k_SeedValue_Key, std::make_any<uint64>(seed));
  args.insert(InitializeImageGeomCellDataFilter::k_SeedArrayName_Key, std::make_any<std::string>("InitializeImageGeomCellData Seed"));

  return args;
}

DataStructure CreateDataStructure(const std::vector<usize>& imageDims = k_ImageDims, bool useConfiguredStores = false)
{
  DataStructure dataStructure;

  ImageGeom* imageGeomPtr = ImageGeom::Create(dataStructure, k_ImageGeomPath.getTargetName());
  REQUIRE(imageGeomPtr != nullptr);

  imageGeomPtr->setDimensions(imageDims);
  const std::vector<usize> arrayDims(imageDims.crbegin(), imageDims.crend());

  auto int32Store = useConfiguredStores ? data_store_utilities::CreateDataStore<int32>(dataStructure, k_Int32ArrayPath, arrayDims, k_ComponentDims) :
                                          std::make_shared<Int32DataStoreType>(arrayDims, k_ComponentDims, std::nullopt);
  Int32ArrayType* int32ArrayPtr = Int32ArrayType::Create(dataStructure, k_Int32ArrayPath.getTargetName(), int32Store, imageGeomPtr->getId());
  REQUIRE(int32ArrayPtr != nullptr);

  int32ArrayPtr->fill(0);

  auto float32Store = useConfiguredStores ? data_store_utilities::CreateDataStore<float32>(dataStructure, k_Float32ArrayPath, arrayDims, k_ComponentDims) :
                                            std::make_shared<Float32DataStoreType>(arrayDims, k_ComponentDims, std::nullopt);
  Float32ArrayType* float32ArrayPtr = Float32ArrayType::Create(dataStructure, k_Float32ArrayPath.getTargetName(), float32Store, imageGeomPtr->getId());
  REQUIRE(float32ArrayPtr != nullptr);

  float32ArrayPtr->fill(0.0f);

  return dataStructure;
}

template <class T>
std::vector<T> ReadValues(const DataStructure& dataStructure, const DataPath& path)
{
  const DataArray<T>* arrayPtr = nullptr;
  REQUIRE_NOTHROW(arrayPtr = &dataStructure.getDataRefAs<DataArray<T>>(path));
  std::vector<T> values(RequireTupleCount(arrayPtr->getNumberOfTuples()) * arrayPtr->getNumberOfComponents());
  auto arrayReadResult = arrayPtr->getDataStoreRef().copyIntoBuffer(0, nonstd::span<T>(values.data(), values.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(arrayReadResult);
  return values;
}

template <class T>
std::vector<T> ExpectedValues(const std::vector<usize>& imageDims, uint64 xMin, uint64 yMin, uint64 zMin, uint64 xMax, uint64 yMax, uint64 zMax, InitializeImageGeomCellDataFilter::InitType initType,
                              float64 initValue, std::pair<float64, float64> initRange, uint64 seed)
{
  constexpr usize k_NumComponents = 3;
  const usize tupleCount = imageDims[0] * imageDims[1] * imageDims[2];
  std::vector<T> values(tupleCount * k_NumComponents, 0);
  std::mt19937_64 generator(seed);

  if constexpr(std::is_integral_v<T>)
  {
    std::uniform_int_distribution<> distribution(initType == InitializeImageGeomCellDataFilter::InitType::RandomWithRange ? static_cast<T>(initRange.first) : std::numeric_limits<T>::min(),
                                                 initType == InitializeImageGeomCellDataFilter::InitType::RandomWithRange ? static_cast<T>(initRange.second) : std::numeric_limits<T>::max());
    for(uint64 z = zMin; z <= zMax; z++)
    {
      for(uint64 y = yMin; y <= yMax; y++)
      {
        for(uint64 x = xMin; x <= xMax; x++)
        {
          const T value = initType == InitializeImageGeomCellDataFilter::InitType::Manual ? static_cast<T>(initValue) : distribution(generator);
          const usize tupleIndex = (z * imageDims[0] * imageDims[1]) + (y * imageDims[0]) + x;
          std::fill_n(values.data() + (tupleIndex * k_NumComponents), k_NumComponents, value);
        }
      }
    }
  }
  else
  {
    std::uniform_real_distribution<T> distribution(initType == InitializeImageGeomCellDataFilter::InitType::RandomWithRange ? static_cast<T>(initRange.first) : std::numeric_limits<T>::min(),
                                                   initType == InitializeImageGeomCellDataFilter::InitType::RandomWithRange ? static_cast<T>(initRange.second) : std::numeric_limits<T>::max());
    for(uint64 z = zMin; z <= zMax; z++)
    {
      for(uint64 y = yMin; y <= yMax; y++)
      {
        for(uint64 x = xMin; x <= xMax; x++)
        {
          const T value = initType == InitializeImageGeomCellDataFilter::InitType::Manual ? static_cast<T>(initValue) : distribution(generator);
          const usize tupleIndex = (z * imageDims[0] * imageDims[1]) + (y * imageDims[0]) + x;
          std::fill_n(values.data() + (tupleIndex * k_NumComponents), k_NumComponents, value);
        }
      }
    }
  }

  return values;
}

struct InitializationOutputs
{
  std::vector<int32> int32_values;
  std::vector<float32> float32_values;
};

InitializationOutputs ExecuteInitialization(unit_test::AlgorithmTestScenario scenario, const std::vector<usize>& imageDims, InitializeImageGeomCellDataFilter::InitType initType, float64 initValue,
                                            std::pair<float64, float64> initRange, uint64 seed, bool useConfiguredStores)
{
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure = CreateDataStructure(imageDims, useConfiguredStores);
  const auto cellArrayPaths = std::vector<DataPath>{k_Int32ArrayPath, k_Float32ArrayPath};
  const IDataArray* int32ArrayPtr = nullptr;
  const IDataArray* float32ArrayPtr = nullptr;
  REQUIRE_NOTHROW(int32ArrayPtr = &dataStructure.getDataRefAs<IDataArray>(k_Int32ArrayPath));
  REQUIRE_NOTHROW(float32ArrayPtr = &dataStructure.getDataRefAs<IDataArray>(k_Float32ArrayPath));
  scope.requireExpectedStore(*int32ArrayPtr);
  scope.requireExpectedStore(*float32ArrayPtr);

  InitializeImageGeomCellDataFilter filter;
  constexpr uint64 k_XMin = 1;
  constexpr uint64 k_YMin = 0;
  constexpr uint64 k_ZMin = 0;
  const uint64 xMax = imageDims[0] - 2;
  const uint64 yMax = imageDims[1] - 1;
  const uint64 zMax = imageDims[2] - 1;
  Arguments args = CreateArgs(cellArrayPaths, k_ImageGeomPath, k_XMin, k_YMin, k_ZMin, xMax, yMax, zMax, initType, initValue, initRange, seed);

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const UInt64ArrayType* storedSeedPtr = nullptr;
  REQUIRE_NOTHROW(storedSeedPtr = &dataStructure.getDataRefAs<UInt64ArrayType>(DataPath({"InitializeImageGeomCellData Seed"})));
  REQUIRE((*storedSeedPtr)[0] == seed);
  return {.int32_values = ReadValues<int32>(dataStructure, k_Int32ArrayPath), .float32_values = ReadValues<float32>(dataStructure, k_Float32ArrayPath)};
}

template <class T, class PredicateT>
bool DoesRangeSatisfyCondition(const IDataStore& dataStore, uint64 xMin, uint64 yMin, uint64 zMin, uint64 xMax, uint64 yMax, uint64 zMax, const PredicateT& predicate)
{
  auto& dataStoreTyped = dynamic_cast<const AbstractDataStore<T>&>(dataStore);
  // Tuple dimensions use {Z, Y, X} order.
  auto dims = dataStoreTyped.getTupleShape().copyDimensions();
  usize numComps = dataStoreTyped.getNumberOfComponents();

  for(uint64 k = zMin; k < zMax + 1; k++)
  {
    for(uint64 j = yMin; j < yMax + 1; j++)
    {
      for(uint64 i = xMin; i < xMax + 1; i++)
      {
        usize tuple = (k * dims[1] * dims[2]) + (j * dims[2]) + i;
        for(usize c = 0; c < numComps; c++)
        {
          T value = dataStoreTyped.getComponentValue(tuple, c);
          if(!predicate(value))
          {
            return false;
          }
        }
      }
    }
  }

  return true;
}

struct DoesRangeEqualValueFunctor
{
  template <class T>
  bool operator()(const IDataStore& dataStore, uint64 xMin, uint64 xMax, uint64 yMin, uint64 yMax, uint64 zMin, uint64 zMax, float64 expectedValue)
  {
    return DoesRangeSatisfyCondition<T>(dataStore, xMin, yMin, zMin, xMax, yMax, zMax, [expectedValue](T value) { return value == expectedValue; });
  }
};

struct IsDataWithinInclusiveRangeFunctor
{
  template <class T>
  bool operator()(const IDataStore& dataStore, uint64 xMin, uint64 xMax, uint64 yMin, uint64 yMax, uint64 zMin, uint64 zMax, std::pair<float64, float64> range)
  {
    return DoesRangeSatisfyCondition<T>(dataStore, xMin, yMin, zMin, xMax, yMax, zMax, [range](T value) { return value >= range.first && value <= range.second; });
  }
};
} // namespace

TEST_CASE("SimplnxCore::InitializeImageGeomCellDataFilter: Bounded Bulk Write Semantics", "[SimplnxCore][InitializeImageGeomCellDataFilter]")
{
  unit_test::LoadPlugins();

  constexpr uint64 k_Seed = 8421;
  const std::vector<usize> imageDims = {22000, 3, 2};
  constexpr uint64 k_XMin = 1;
  constexpr uint64 k_YMin = 0;
  constexpr uint64 k_ZMin = 0;
  const uint64 xMax = imageDims[0] - 2;
  const uint64 yMax = imageDims[1] - 1;
  const uint64 zMax = imageDims[2] - 1;

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);

  SECTION("Manual")
  {
    const auto actual = ExecuteInitialization(scenario, imageDims, InitializeImageGeomCellDataFilter::InitType::Manual, 42.0, {0.0, 0.0}, k_Seed, true);
    REQUIRE(actual.int32_values == ExpectedValues<int32>(imageDims, k_XMin, k_YMin, k_ZMin, xMax, yMax, zMax, InitializeImageGeomCellDataFilter::InitType::Manual, 42.0, {0.0, 0.0}, k_Seed));
    REQUIRE(actual.float32_values == ExpectedValues<float32>(imageDims, k_XMin, k_YMin, k_ZMin, xMax, yMax, zMax, InitializeImageGeomCellDataFilter::InitType::Manual, 42.0, {0.0, 0.0}, k_Seed + 1));
  }

  SECTION("Random")
  {
    const auto actual = ExecuteInitialization(scenario, imageDims, InitializeImageGeomCellDataFilter::InitType::Random, 0.0, {0.0, 0.0}, k_Seed, true);
    REQUIRE(actual.int32_values == ExpectedValues<int32>(imageDims, k_XMin, k_YMin, k_ZMin, xMax, yMax, zMax, InitializeImageGeomCellDataFilter::InitType::Random, 0.0, {0.0, 0.0}, k_Seed));
    REQUIRE(actual.float32_values == ExpectedValues<float32>(imageDims, k_XMin, k_YMin, k_ZMin, xMax, yMax, zMax, InitializeImageGeomCellDataFilter::InitType::Random, 0.0, {0.0, 0.0}, k_Seed + 1));
  }
}

#if SIMPLNX_TEST_ALGORITHM_PATH == 0
TEST_CASE("SimplnxCore::InitializeImageGeomCellDataFilter: Direct and Forced OOC Parity", "[SimplnxCore][InitializeImageGeomCellDataFilter]")
{
  unit_test::LoadPlugins();

  constexpr uint64 k_Seed = 8421;
  const std::vector<usize> imageDims = {22000, 3, 2};
  const auto scenarios = unit_test::SelectAlgorithmTestScenariosForInMemoryStores();
  const auto directScenario = std::ranges::find(scenarios, unit_test::AlgorithmTestScenario::InCoreAlgorithmOnInMemoryStore);
  const auto forcedScenario = std::ranges::find(scenarios, unit_test::AlgorithmTestScenario::OutOfCoreAlgorithmOnInMemoryStore);
  REQUIRE(directScenario != scenarios.cend());
  REQUIRE(forcedScenario != scenarios.cend());

  SECTION("Manual")
  {
    const auto direct = ExecuteInitialization(*directScenario, imageDims, InitializeImageGeomCellDataFilter::InitType::Manual, 42.0, {0.0, 0.0}, k_Seed, true);
    const auto forced = ExecuteInitialization(*forcedScenario, imageDims, InitializeImageGeomCellDataFilter::InitType::Manual, 42.0, {0.0, 0.0}, k_Seed, true);
    REQUIRE(forced.int32_values == direct.int32_values);
    REQUIRE(forced.float32_values == direct.float32_values);
  }

  SECTION("Random")
  {
    const auto direct = ExecuteInitialization(*directScenario, imageDims, InitializeImageGeomCellDataFilter::InitType::Random, 0.0, {0.0, 0.0}, k_Seed, true);
    const auto forced = ExecuteInitialization(*forcedScenario, imageDims, InitializeImageGeomCellDataFilter::InitType::Random, 0.0, {0.0, 0.0}, k_Seed, true);
    REQUIRE(forced.int32_values == direct.int32_values);
    REQUIRE(forced.float32_values == direct.float32_values);
  }
}
#endif

TEST_CASE("SimplnxCore::InitializeImageGeomCellDataFilter(Manual)", "[SimplnxCore][InitializeImageGeomCellDataFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  InitializeImageGeomCellDataFilter filter;
  DataStructure dataStructure = CreateDataStructure();

  constexpr uint64 k_XMin = 3;
  constexpr uint64 k_YMin = 4;
  constexpr uint64 k_ZMin = 0;
  constexpr uint64 k_XMax = 13;
  constexpr uint64 k_YMax = 14;
  constexpr uint64 k_ZMax = 24;
  constexpr float64 k_InitValue = 42.0;
  const std::vector<DataPath> cellArrayPaths = {k_Int32ArrayPath, k_Float32ArrayPath};
  Arguments args = CreateArgs(cellArrayPaths, k_ImageGeomPath, k_XMin, k_YMin, k_ZMin, k_XMax, k_YMax, k_ZMax, InitializeImageGeomCellDataFilter::InitType::Manual, k_InitValue, {0.0, 0.0});

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  for(const auto& path : cellArrayPaths)
  {
    const auto& dataArray = dataStructure.getDataRefAs<IDataArray>(path);
    const auto& dataStore = dataArray.getIDataStoreRef();

    DataType type = dataStore.getDataType();

    // Values inside the range must change. Values outside it must remain unchanged.
    REQUIRE(ExecuteNeighborFunction(DoesRangeEqualValueFunctor{}, type, dataStore, 0, k_XMin - 1, 0, k_YMin - 1, 0, k_ZMin - 1, 0.0));                                                    // No bool
    REQUIRE(ExecuteNeighborFunction(DoesRangeEqualValueFunctor{}, type, dataStore, k_XMin, k_XMax, k_YMin, k_YMax, k_ZMin, k_ZMax, k_InitValue));                                         // No bool
    REQUIRE(ExecuteNeighborFunction(DoesRangeEqualValueFunctor{}, type, dataStore, k_XMax + 1, k_ImageDims[0] - 1, k_YMax + 1, k_ImageDims[1] - 1, k_ZMax + 1, k_ImageDims[2] - 1, 0.0)); // No bool
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeImageGeomCellDataFilter(Random)", "[SimplnxCore][InitializeImageGeomCellDataFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  InitializeImageGeomCellDataFilter filter;
  DataStructure dataStructure = CreateDataStructure();

  constexpr uint64 k_XMin = 3;
  constexpr uint64 k_YMin = 4;
  constexpr uint64 k_ZMin = 0;
  constexpr uint64 k_XMax = 13;
  constexpr uint64 k_YMax = 14;
  constexpr uint64 k_ZMax = 24;
  const std::vector<DataPath> cellArrayPaths = {k_Int32ArrayPath, k_Float32ArrayPath};
  Arguments args = CreateArgs(cellArrayPaths, k_ImageGeomPath, k_XMin, k_YMin, k_ZMin, k_XMax, k_YMax, k_ZMax, InitializeImageGeomCellDataFilter::InitType::Random, 0.0, {0.0, 0.0});

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  for(const auto& path : cellArrayPaths)
  {
    const auto& dataArray = dataStructure.getDataRefAs<IDataArray>(path);
    const auto& dataStore = dataArray.getIDataStoreRef();

    DataType type = dataStore.getDataType();

    // Values outside the range must remain unchanged. The range values are random.

    REQUIRE(ExecuteNeighborFunction(DoesRangeEqualValueFunctor{}, type, dataStore, 0, k_XMin - 1, 0, k_YMin - 1, 0, k_ZMin - 1, 0.0));                                                    // No bool
    REQUIRE(ExecuteNeighborFunction(DoesRangeEqualValueFunctor{}, type, dataStore, k_XMax + 1, k_ImageDims[0] - 1, k_YMax + 1, k_ImageDims[1] - 1, k_ZMax + 1, k_ImageDims[2] - 1, 0.0)); // No bool
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeImageGeomCellDataFilter(RandomWithRange)", "[SimplnxCore][InitializeImageGeomCellDataFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  InitializeImageGeomCellDataFilter filter;
  DataStructure dataStructure = CreateDataStructure();

  constexpr uint64 k_XMin = 3;
  constexpr uint64 k_YMin = 4;
  constexpr uint64 k_ZMin = 0;
  constexpr uint64 k_XMax = 13;
  constexpr uint64 k_YMax = 14;
  constexpr uint64 k_ZMax = 24;
  constexpr std::pair<float64, float64> k_InitRange = {1.0, 25.0};
  const std::vector<DataPath> cellArrayPaths = {k_Int32ArrayPath, k_Float32ArrayPath};
  Arguments args = CreateArgs(cellArrayPaths, k_ImageGeomPath, k_XMin, k_YMin, k_ZMin, k_XMax, k_YMax, k_ZMax, InitializeImageGeomCellDataFilter::InitType::RandomWithRange, 0.0, k_InitRange);

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  for(const auto& path : cellArrayPaths)
  {
    const auto& dataArray = dataStructure.getDataRefAs<IDataArray>(path);
    const auto& dataStore = dataArray.getIDataStoreRef();

    DataType type = dataStore.getDataType();

    // Values inside the range must use the requested range. Values outside it must remain unchanged.
    REQUIRE(ExecuteNeighborFunction(DoesRangeEqualValueFunctor{}, type, dataStore, 0, k_XMin - 1, 0, k_YMin - 1, 0, k_ZMin - 1, 0.0));                                                    // No bool
    REQUIRE(ExecuteNeighborFunction(IsDataWithinInclusiveRangeFunctor{}, type, dataStore, k_XMin, k_XMax, k_YMin, k_YMax, k_ZMin, k_ZMax, k_InitRange));                                  // No bool
    REQUIRE(ExecuteNeighborFunction(DoesRangeEqualValueFunctor{}, type, dataStore, k_XMax + 1, k_ImageDims[0] - 1, k_YMax + 1, k_ImageDims[1] - 1, k_ZMax + 1, k_ImageDims[2] - 1, 0.0)); // No bool
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeImageGeomCellDataFilter: SIMPL Backwards Compatibility", "[SimplnxCore][InitializeImageGeomCellDataFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "InitializeImageGeomCellDataFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<InitializeImageGeomCellDataFilter>::uuid);
  CHECK(args.value<ChoicesParameter::ValueType>(InitializeImageGeomCellDataFilter::k_InitType_Key) == 0);
  CHECK(args.value<float64>(InitializeImageGeomCellDataFilter::k_InitValue_Key) == 2.5);
  CHECK(args.value<std::vector<float64>>(InitializeImageGeomCellDataFilter::k_InitRange_Key) == std::vector<float64>{0.0, 1.0});
  CHECK(args.value<std::vector<uint64>>(InitializeImageGeomCellDataFilter::k_MinPoint_Key) == std::vector<uint64>{0, 0, 0});
  CHECK(args.value<std::vector<uint64>>(InitializeImageGeomCellDataFilter::k_MaxPoint_Key) == std::vector<uint64>{5, 5, 5});
}

TEST_CASE("SimplnxCore::InitializeImageGeomCellDataFilter: Geometry cell tuple count", "[SimplnxCore][InitializeImageGeomCellDataFilter][TupleCount]")
{
  using FilterType = InitializeImageGeomCellDataFilter;
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image");
  unit_test::SetGridDimensionsAndCellData(imageGeomPtr, {2, 3, 2}, {12});
  REQUIRE(imageGeomPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());

  // A matching array is valid outside Cell Data; short and long arrays must fail preflight.
  const usize tuples = GENERATE(usize{0}, usize{11}, usize{12}, usize{13});
  CAPTURE(tuples);
  const auto inputPath = unit_test::CreateCellTupleCountInput<int32>(dataStructure, {1, 1, tuples}, 0);
  const bool shortSecondInput = GENERATE(false, true);
  CAPTURE(shortSecondInput);
  auto* secondAMPtr = AttributeMatrix::Create(dataStructure, "Second Data", TupleShapeType::FromStorage(ShapeType{1, 1, shortSecondInput ? usize{10} : usize{12}}));
  REQUIRE(secondAMPtr != nullptr);
  REQUIRE(DataArray<int32>::Create(dataStructure, "Second Values", std::make_shared<DataStore<int32>>(secondAMPtr->getShape().requireDimensions(), ShapeType{1}, 0), secondAMPtr->getId()) != nullptr);
  const DataPath secondPath({"Second Data", "Second Values"});

  FilterType filter;
  Arguments args;
  args.insertOrAssign(FilterType::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FilterType::k_CellArrayPaths_Key, std::make_any<std::vector<DataPath>>(std::vector<DataPath>{inputPath, secondPath}));

  const auto result = filter.preflight(dataStructure, args);
  if(tuples == 12 && !shortSecondInput)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    const DataPath expectedPath = tuples != 12 ? inputPath : secondPath;
    const usize expectedTuples = tuples != 12 ? tuples : usize{10};
    unit_test::RequireCellTupleCountError(result.output_actions, -3557, expectedPath, expectedTuples, "'Image' has 12 cells");
  }
}

TEST_CASE("SimplnxCore::InitializeImageGeomCellDataFilter: External tuple shapes", "[SimplnxCore][InitializeImageGeomCellDataFilter][TupleCount]")
{
  const auto tupleShape = GENERATE((ShapeType{12}), (ShapeType{3, 4}), (ShapeType{1, 1, 12}));
  CAPTURE(tupleShape);
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({3, 4, 1});
  auto* cellAMPtr = AttributeMatrix::Create(dataStructure, "Cell Data", TupleShapeType({1, 4, 3}), imageGeomPtr->getId());
  REQUIRE(cellAMPtr != nullptr);
  imageGeomPtr->setCellData(*cellAMPtr);
  auto* otherAMPtr = AttributeMatrix::Create(dataStructure, "Other Data", TupleShapeType::FromStorage(tupleShape));
  REQUIRE(otherAMPtr != nullptr);
  REQUIRE(Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Values", tupleShape, ShapeType{1}, otherAMPtr->getId()) != nullptr);

  InitializeImageGeomCellDataFilter filter;
  Arguments args;
  args.insertOrAssign(InitializeImageGeomCellDataFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(InitializeImageGeomCellDataFilter::k_CellArrayPaths_Key, std::make_any<std::vector<DataPath>>(std::vector<DataPath>{DataPath({"Other Data", "Values"})}));
  args.insertOrAssign(InitializeImageGeomCellDataFilter::k_MinPoint_Key, std::make_any<std::vector<uint64>>(std::vector<uint64>{0, 0, 0}));
  args.insertOrAssign(InitializeImageGeomCellDataFilter::k_MaxPoint_Key, std::make_any<std::vector<uint64>>(std::vector<uint64>{2, 3, 0}));

  const auto result = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::InitializeImageGeomCellDataFilter: Rejects Boolean arrays in preflight", "[SimplnxCore][InitializeImageGeomCellDataFilter]")
{
  DataStructure dataStructure = CreateDataStructure({1, 1, 1});
  const auto& image = dataStructure.getDataRefAs<ImageGeom>(k_ImageGeomPath);
  const auto arrayPath = k_ImageGeomPath.createChildPath("Boolean Values");
  REQUIRE(BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, arrayPath.getTargetName(), {1, 1, 1}, {1}, image.getId()) != nullptr);

  const auto args = CreateArgs({arrayPath}, k_ImageGeomPath, 0, 0, 0, 0, 0, 0, InitializeImageGeomCellDataFilter::InitType::Manual, 1.0, {0.0, 1.0});
  const auto result = InitializeImageGeomCellDataFilter{}.preflight(dataStructure, args);

  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  const auto& error = result.output_actions.errors().front();
  CHECK(error.code == filter_parameter::constants::k_ValidateAllowedTypeError);
  CHECK(error.message.find(arrayPath.toString()) != std::string::npos);
}

// The uint32 case fails on the earlier code only when the standard library checks its assertions. A Release build computed the same values.
TEMPLATE_TEST_CASE("SimplnxCore::InitializeImageGeomCellDataFilter: Wide integer random ranges", "[SimplnxCore][InitializeImageGeomCellDataFilter]", uint32, int64, uint64)
{
  DataStructure ds;
  auto* imagePtr = ImageGeom::Create(ds, k_ImageGeomPath.getTargetName());
  REQUIRE(imagePtr != nullptr);
  imagePtr->setDimensions({128, 1, 1});
  auto* valuesPtr = unit_test::CreateTestDataArray<TestType>(ds, "Wide", {1, 1, 128}, {1}, imagePtr->getId());
  REQUIRE(valuesPtr != nullptr);
  const auto path = k_ImageGeomPath.createChildPath("Wide");
  using InitType = InitializeImageGeomCellDataFilter::InitType;
  InitializeImageGeomCellDataFilter filter;
  SECTION("Full range")
  {
    auto result = filter.execute(ds, CreateArgs({path}, k_ImageGeomPath, 0, 0, 0, 127, 0, 0, InitType::Random, 0, {}, 5489));
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    TestType high = 0;
    for(usize i = 0; i < valuesPtr->getSize(); i++)
    {
      high = std::max(high, valuesPtr->at(i));
    }
    CHECK(high > std::numeric_limits<TestType>::max() / 2);
  }
  SECTION("Random interval beyond INT32_MAX")
  {
    constexpr float64 k_Lower = std::is_same_v<TestType, uint32> ? 0x1p31 - 8 : 0x1p50;
    const auto args = CreateArgs({path}, k_ImageGeomPath, 0, 0, 0, 127, 0, 0, InitType::RandomWithRange, 0, {k_Lower, k_Lower + 16}, 5489);
    auto result = filter.execute(ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    for(usize i = 0; i < valuesPtr->getSize(); i++)
    {
      REQUIRE((*valuesPtr)[i] >= static_cast<TestType>(k_Lower));
      REQUIRE((*valuesPtr)[i] <= static_cast<TestType>(k_Lower + 16));
    }
  }
  SECTION("Upper bound one past the type maximum")
  {
    const float64 upper = std::ldexp(1.0, std::numeric_limits<TestType>::digits);
    const auto args = CreateArgs({path}, k_ImageGeomPath, 0, 0, 0, 127, 0, 0, InitType::RandomWithRange, 0, {0, upper});
    auto result = filter.preflight(ds, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    CHECK(result.output_actions.errors().front().code == -4001);
    auto manual = filter.preflight(ds, CreateArgs({path}, k_ImageGeomPath, 0, 0, 0, 127, 0, 0, InitType::Manual, upper, {}));
    SIMPLNX_RESULT_REQUIRE_INVALID(manual.output_actions);
    CHECK(manual.output_actions.errors().front().code == -4000);
  }
}
