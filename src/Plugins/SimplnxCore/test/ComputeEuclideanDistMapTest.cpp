#include "SimplnxCore/Filters/ComputeEuclideanDistMapFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/UnitTest/CellTupleCountTest.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <array>
#include <catch2/catch.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>

using namespace nx::core;
using namespace nx::core::constants;
using namespace nx::core::unit_test;
namespace fs = std::filesystem;

namespace
{
const std::string k_CalculatedPrefix = "Calculated_";
const std::string k_GBDistancesArrayName = "GBManhattanDistances";
const std::string k_TJDistancesArrayName = "TJManhattanDistances";
const std::string k_QPDistancesArrayName = "QPManhattanDistances";

constexpr usize k_LargeDimX = 200;
constexpr usize k_LargeDimY = 200;
constexpr usize k_LargeDimZ = 200;
constexpr usize k_LargeBlockSize = 25;
constexpr usize k_LargeSliceSize = k_LargeDimX * k_LargeDimY;

const DataPath k_LargeGeomPath({"LargeImageGeom"});
const DataPath k_LargeCellDataPath = k_LargeGeomPath.createChildPath(constants::k_CellData);
const DataPath k_LargeFeatureIdsPath = k_LargeCellDataPath.createChildPath(constants::k_FeatureIds);

/**
 * @brief Builds a 200-cubed block-patterned feature volume for timing tests.
 * @param dataStructure Receives the ImageGeom and FeatureIds array.
 * @param includeBlockedCells True to add a negative-feature barrier with one opening.
 */
void BuildLargeTestData(DataStructure& dataStructure, bool includeBlockedCells = false)
{
  const ShapeType cellTupleShape = {k_LargeDimZ, k_LargeDimY, k_LargeDimX};

  auto* imageGeomPtr = ImageGeom::Create(dataStructure, k_LargeGeomPath.getTargetName());
  imageGeomPtr->setDimensions({k_LargeDimX, k_LargeDimY, k_LargeDimZ});
  REQUIRE(imageGeomPtr->setSpacing({0.5F, 0.75F, 1.25F}).valid());
  REQUIRE(imageGeomPtr->setOrigin({0.0F, 0.0F, 0.0F}).valid());

  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, constants::k_CellData, TupleShapeType::FromStorage(cellTupleShape), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellDataPtr);

  auto featureIdsStore = data_store_utilities::CreateDataStore<int32>(dataStructure, k_LargeFeatureIdsPath, cellTupleShape, {1});
  auto* featureIdsPtr = DataArray<int32>::Create(dataStructure, constants::k_FeatureIds, featureIdsStore, cellDataPtr->getId());
  auto& featureIdsRef = featureIdsPtr->getDataStoreRef();

  constexpr usize k_BlocksX = k_LargeDimX / k_LargeBlockSize;
  constexpr usize k_BlocksY = k_LargeDimY / k_LargeBlockSize;
  std::vector<int32> sliceBuffer(k_LargeSliceSize);
  for(usize z = 0; z < k_LargeDimZ; z++)
  {
    for(usize y = 0; y < k_LargeDimY; y++)
    {
      for(usize x = 0; x < k_LargeDimX; x++)
      {
        const bool isBlocked = includeBlockedCells && x == k_LargeDimX / 2 && y > 2 && y + 3 < k_LargeDimY && z > 2 && z + 3 < k_LargeDimZ && (y != k_LargeDimY / 2 || z != k_LargeDimZ / 2);
        if(isBlocked)
        {
          sliceBuffer[y * k_LargeDimX + x] = -1;
          continue;
        }

        const usize blockX = x / k_LargeBlockSize;
        const usize blockY = y / k_LargeBlockSize;
        const usize blockZ = z / k_LargeBlockSize;
        sliceBuffer[y * k_LargeDimX + x] = static_cast<int32>(blockZ * k_BlocksY * k_BlocksX + blockY * k_BlocksX + blockX + 1);
      }
    }
    auto featureIdsRefWriteResult = featureIdsRef.copyFromBuffer(z * k_LargeSliceSize, nonstd::span<const int32>(sliceBuffer.data(), sliceBuffer.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(featureIdsRefWriteResult);
  }
}

/**
 * @brief Creates arguments for the large distance-map test volume.
 * @param calcManhattanDist True to calculate integer Manhattan distances.
 * @param calculateAllMaps True to calculate boundary, triple-line, and quad-point maps.
 * @return Configured filter arguments.
 */
Arguments CreateDistanceMapArguments(bool calcManhattanDist, bool calculateAllMaps)
{
  Arguments args;
  args.insertOrAssign(ComputeEuclideanDistMapFilter::k_CalcManhattanDist_Key, std::make_any<bool>(calcManhattanDist));
  args.insertOrAssign(ComputeEuclideanDistMapFilter::k_DoBoundaries_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeEuclideanDistMapFilter::k_DoTripleLines_Key, std::make_any<bool>(calculateAllMaps));
  args.insertOrAssign(ComputeEuclideanDistMapFilter::k_DoQuadPoints_Key, std::make_any<bool>(calculateAllMaps));
  args.insertOrAssign(ComputeEuclideanDistMapFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(k_LargeGeomPath));
  args.insertOrAssign(ComputeEuclideanDistMapFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(k_LargeFeatureIdsPath));
  args.insertOrAssign(ComputeEuclideanDistMapFilter::k_GBDistancesArrayName_Key, std::make_any<std::string>(k_GBDistancesArrayName));
  args.insertOrAssign(ComputeEuclideanDistMapFilter::k_TJDistancesArrayName_Key, std::make_any<std::string>(k_TJDistancesArrayName));
  args.insertOrAssign(ComputeEuclideanDistMapFilter::k_QPDistancesArrayName_Key, std::make_any<std::string>(k_QPDistancesArrayName));
  return args;
}

/**
 * @brief Preflights and times one distance-map execution.
 * @param dataStructure Contains the large test volume and receives output maps.
 * @param calcManhattanDist True to calculate integer Manhattan distances.
 * @param calculateAllMaps True to calculate all three map types.
 * @return Filter execution time in seconds.
 */
float64 ExecuteTimedDistanceMap(DataStructure& dataStructure, bool calcManhattanDist, bool calculateAllMaps)
{
  ComputeEuclideanDistMapFilter filter;
  const Arguments args = CreateDistanceMapArguments(calcManhattanDist, calculateAllMaps);

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  const auto executeStart = std::chrono::steady_clock::now();
  auto executeResult = filter.execute(dataStructure, args);
  const auto executeStop = std::chrono::steady_clock::now();
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  return std::chrono::duration<float64>(executeStop - executeStart).count();
}

/**
 * @brief Computes a deterministic value hash for an int32 data store.
 * @param dataStore Store to read in bounded slices.
 * @return FNV-1a-style hash of the uint32 representation of each value.
 */
uint64 HashInt32Store(const AbstractDataStore<int32>& dataStore)
{
  constexpr uint64 k_OffsetBasis = 1469598103934665603ULL;
  constexpr uint64 k_Prime = 1099511628211ULL;

  uint64 hash = k_OffsetBasis;
  std::vector<int32> buffer(k_LargeSliceSize);
  for(usize offset = 0; offset < dataStore.getSize(); offset += buffer.size())
  {
    const usize count = std::min(buffer.size(), dataStore.getSize() - offset);
    auto dataStoreReadResult = dataStore.copyIntoBuffer(offset, nonstd::span<int32>(buffer.data(), count));
    SIMPLNX_RESULT_REQUIRE_VALID(dataStoreReadResult);
    for(usize index = 0; index < count; index++)
    {
      hash ^= static_cast<uint32>(buffer[index]);
      hash *= k_Prime;
    }
  }
  return hash;
}

/**
 * @brief Computes a bounded-memory hash of a data store's object bytes.
 * @tparam T Specifies the store element type.
 * @param dataStore Store to read in bounded slices.
 * @return FNV-1a-style hash of the host object representation.
 */
template <typename T>
uint64 HashDataStoreBytes(const AbstractDataStore<T>& dataStore)
{
  constexpr uint64 k_OffsetBasis = 1469598103934665603ULL;
  constexpr uint64 k_Prime = 1099511628211ULL;

  uint64 hash = k_OffsetBasis;
  std::vector<T> buffer(k_LargeSliceSize);
  for(usize offset = 0; offset < dataStore.getSize(); offset += buffer.size())
  {
    const usize count = std::min(buffer.size(), dataStore.getSize() - offset);
    auto dataStoreReadResult = dataStore.copyIntoBuffer(offset, nonstd::span<T>(buffer.data(), count));
    SIMPLNX_RESULT_REQUIRE_VALID(dataStoreReadResult);
    const auto* bytesPtr = reinterpret_cast<const uint8*>(buffer.data());
    for(usize byteIndex = 0; byteIndex < count * sizeof(T); byteIndex++)
    {
      hash ^= bytesPtr[byteIndex];
      hash *= k_Prime;
    }
  }
  return hash;
}

/**
 * @brief Hashes the distance maps that one test configuration creates.
 * @param dataStructure Contains the computed maps.
 * @param calcManhattanDist True if the maps contain int32 values.
 * @param calculateAllMaps True if all three map types exist.
 * @return Hashes in boundary, triple-line, and quad-point order. Missing maps use 0.
 */
std::array<uint64, 3> HashDistanceMaps(const DataStructure& dataStructure, bool calcManhattanDist, bool calculateAllMaps)
{
  const std::array<std::string, 3> kOutputNames = {k_GBDistancesArrayName, k_TJDistancesArrayName, k_QPDistancesArrayName};
  std::array<uint64, 3> hashes = {};
  const usize outputCount = calculateAllMaps ? kOutputNames.size() : 1;
  for(usize outputIndex = 0; outputIndex < outputCount; outputIndex++)
  {
    const DataPath outputPath = k_LargeCellDataPath.createChildPath(kOutputNames[outputIndex]);
    if(calcManhattanDist)
    {
      REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(outputPath));
      hashes[outputIndex] = HashDataStoreBytes(dataStructure.getDataRefAs<Int32ArrayType>(outputPath).getDataStoreRef());
    }
    else
    {
      REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(outputPath));
      hashes[outputIndex] = HashDataStoreBytes(dataStructure.getDataRefAs<Float32ArrayType>(outputPath).getDataStoreRef());
    }
  }
  return hashes;
}

/**
 * @brief Builds a 24-cubed block-patterned feature volume for algorithm comparisons.
 * @param dataStructure Receives the ImageGeom and FeatureIds array.
 * @param includeBlockedCells True to add a negative-feature barrier with one opening.
 */
void BuildComparisonTestData(DataStructure& dataStructure, bool includeBlockedCells)
{
  constexpr usize k_DimX = 24;
  constexpr usize k_DimY = 24;
  constexpr usize k_DimZ = 24;
  constexpr usize k_BlockSize = 6;
  constexpr usize k_SliceSize = k_DimX * k_DimY;
  constexpr usize k_BlocksX = k_DimX / k_BlockSize;
  constexpr usize k_BlocksY = k_DimY / k_BlockSize;
  const ShapeType cellTupleShape = {k_DimZ, k_DimY, k_DimX};

  auto* imageGeomPtr = ImageGeom::Create(dataStructure, k_LargeGeomPath.getTargetName());
  imageGeomPtr->setDimensions({k_DimX, k_DimY, k_DimZ});
  REQUIRE(imageGeomPtr->setSpacing({0.5F, 0.75F, 1.25F}).valid());
  REQUIRE(imageGeomPtr->setOrigin({0.0F, 0.0F, 0.0F}).valid());

  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, constants::k_CellData, TupleShapeType::FromStorage(cellTupleShape), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellDataPtr);

  auto featureIdsStore = data_store_utilities::CreateDataStore<int32>(dataStructure, k_LargeFeatureIdsPath, cellTupleShape, {1});
  auto* featureIdsPtr = DataArray<int32>::Create(dataStructure, constants::k_FeatureIds, featureIdsStore, cellDataPtr->getId());
  auto& featureIdsRef = featureIdsPtr->getDataStoreRef();

  std::vector<int32> sliceBuffer(k_SliceSize);
  for(usize z = 0; z < k_DimZ; z++)
  {
    for(usize y = 0; y < k_DimY; y++)
    {
      for(usize x = 0; x < k_DimX; x++)
      {
        const bool isBlocked = includeBlockedCells && x == k_DimX / 2 && y > 2 && y + 3 < k_DimY && z > 2 && z + 3 < k_DimZ && (y != k_DimY / 2 || z != k_DimZ / 2);
        if(isBlocked)
        {
          sliceBuffer[y * k_DimX + x] = -1;
          continue;
        }

        const usize blockX = x / k_BlockSize;
        const usize blockY = y / k_BlockSize;
        const usize blockZ = z / k_BlockSize;
        sliceBuffer[y * k_DimX + x] = static_cast<int32>(blockZ * k_BlocksY * k_BlocksX + blockY * k_BlocksX + blockX + 1);
      }
    }
    auto featureIdsRefWriteResult = featureIdsRef.copyFromBuffer(z * k_SliceSize, nonstd::span<const int32>(sliceBuffer.data(), sliceBuffer.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(featureIdsRefWriteResult);
  }
}

/**
 * @brief Executes all Euclidean distance maps for an algorithm-comparison volume.
 * @param dataStructure Contains the input volume and receives the three maps.
 */
void ExecuteComparisonDistanceMap(DataStructure& dataStructure)
{
  ComputeEuclideanDistMapFilter filter;
  Arguments args;
  args.insertOrAssign(ComputeEuclideanDistMapFilter::k_CalcManhattanDist_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeEuclideanDistMapFilter::k_DoBoundaries_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeEuclideanDistMapFilter::k_DoTripleLines_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeEuclideanDistMapFilter::k_DoQuadPoints_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeEuclideanDistMapFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(k_LargeGeomPath));
  args.insertOrAssign(ComputeEuclideanDistMapFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(k_LargeFeatureIdsPath));
  args.insertOrAssign(ComputeEuclideanDistMapFilter::k_GBDistancesArrayName_Key, std::make_any<std::string>(k_GBDistancesArrayName));
  args.insertOrAssign(ComputeEuclideanDistMapFilter::k_TJDistancesArrayName_Key, std::make_any<std::string>(k_TJDistancesArrayName));
  args.insertOrAssign(ComputeEuclideanDistMapFilter::k_QPDistancesArrayName_Key, std::make_any<std::string>(k_QPDistancesArrayName));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
}

/**
 * @brief Tests whether a calculated array exists in the Small IN100 CellData group.
 * @param dataStructure DataStructure to inspect.
 * @param name Base array name without the calculated prefix.
 * @return True if the calculated IDataArray exists.
 */
bool ArrayExists(const DataStructure& dataStructure, const std::string& name)
{
  const DataPath calculatedPath({k_DataContainer, k_CellData, std::string(k_CalculatedPrefix) + name});
  return dataStructure.getDataAs<IDataArray>(calculatedPath) != nullptr;
};
} // namespace

TEST_CASE("SimplnxCore::ComputeEuclideanDistMap", "[SimplnxCore][ComputeEuclideanDistMap]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_stats_test_v2.tar.gz", "6_6_stats_test_v2.dream3d");

  // Load the Small IN100 exemplar for the output-selection matrix.
  auto baseDataFilePath = fs::path(fmt::format("{}/6_6_stats_test_v2.dream3d", unit_test::k_TestFilesDir));
  const DataPath kCellFeatureDataAm = k_DataContainerPath.createChildPath("CellFeatureData");

  // Each scenario creates one selected map and compares it with its exemplar.
  auto [scenarioName, doBoundaries, doTripleLines, doQuadPoints, expectedArrayName] = GENERATE(std::make_tuple("Boundaries only (GB distances)", true, false, false, k_GBDistancesArrayName),
                                                                                               std::make_tuple("Triple lines only (TJ distances)", false, true, false, k_TJDistancesArrayName),
                                                                                               std::make_tuple("Quad points only (QP distances)", false, false, true, k_QPDistancesArrayName));

  INFO("Scenario: " << scenarioName);

  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);

  {
    ComputeEuclideanDistMapFilter filter;
    Arguments args;

    // Select one map type for this scenario.
    args.insert(ComputeEuclideanDistMapFilter::k_CalcManhattanDist_Key, std::make_any<bool>(true));
    args.insert(ComputeEuclideanDistMapFilter::k_DoBoundaries_Key, std::make_any<bool>(doBoundaries));
    args.insert(ComputeEuclideanDistMapFilter::k_DoTripleLines_Key, std::make_any<bool>(doTripleLines));
    args.insert(ComputeEuclideanDistMapFilter::k_DoQuadPoints_Key, std::make_any<bool>(doQuadPoints));

    args.insert(ComputeEuclideanDistMapFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(k_DataContainerPath));
    args.insert(ComputeEuclideanDistMapFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(k_CellAttributeMatrix.createChildPath(k_FeatureIds)));

    args.insert(ComputeEuclideanDistMapFilter::k_GBDistancesArrayName_Key, std::make_any<std::string>(k_CalculatedPrefix + k_GBDistancesArrayName));
    args.insert(ComputeEuclideanDistMapFilter::k_TJDistancesArrayName_Key, std::make_any<std::string>(k_CalculatedPrefix + k_TJDistancesArrayName));
    args.insert(ComputeEuclideanDistMapFilter::k_QPDistancesArrayName_Key, std::make_any<std::string>(k_CalculatedPrefix + k_QPDistancesArrayName));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
  }

  // Only the selected map can exist after this scenario.
  for(const auto& outputName : {k_GBDistancesArrayName, k_TJDistancesArrayName, k_QPDistancesArrayName})
  {
    const bool shouldExist = (outputName == expectedArrayName);
    INFO("  Output: " << outputName << " (expected " << (shouldExist ? "present" : "absent") << ")");

    if(shouldExist)
    {
      REQUIRE(ArrayExists(dataStructure, outputName));
    }
    else
    {
      REQUIRE_FALSE(ArrayExists(dataStructure, outputName));
    }
  }

  // The selected output must match its exemplar array.
  const DataPath exemplarPath({k_DataContainer, k_CellData, expectedArrayName});
  const DataPath calculatedPath({k_DataContainer, k_CellData, k_CalculatedPrefix + expectedArrayName});
  const auto& exemplarData = dataStructure.getDataRefAs<IDataArray>(exemplarPath);
  const auto& calculatedData = dataStructure.getDataRefAs<IDataArray>(calculatedPath);
  unit_test::CompareDataArrays<int32>(exemplarData, calculatedData);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeEuclideanDistMap: physical distances at row and slice boundaries", "[SimplnxCore][ComputeEuclideanDistMap]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  DataStructure dataStructure;
  auto* geomPtr = ImageGeom::Create(dataStructure, k_LargeGeomPath.getTargetName());
  REQUIRE(geomPtr != nullptr);
  geomPtr->setDimensions({49, 4, 3});
  const auto spacingResult = geomPtr->setSpacing({2.0F, 3.0F, 5.0F});
  SIMPLNX_RESULT_REQUIRE_VALID(spacingResult);
  const ShapeType tupleShape = {3, 4, 49};
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, constants::k_CellData, TupleShapeType::FromStorage(tupleShape), geomPtr->getId());
  REQUIRE(cellsPtr != nullptr);
  geomPtr->setCellData(*cellsPtr);
  auto store = std::make_shared<DataStore<int32>>(tupleShape, ShapeType{1}, 1);
  REQUIRE(Int32ArrayType::Create(dataStructure, constants::k_FeatureIds, store, cellsPtr->getId()) != nullptr);

  // The three face neighbors of this single background voxel are boundary seeds.
  store->setValue(0, 0);

  ComputeEuclideanDistMapFilter filter;
  const auto result = scope.executeFilter(filter, dataStructure, CreateDistanceMapArguments(false, false));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto& distances = dataStructure.getDataRefAs<Float32ArrayType>(k_LargeCellDataPath.createChildPath(k_GBDistancesArrayName));
  CHECK(distances[49] == 0.0F);  // (0, 1, 0) is a seed.
  CHECK(distances[98] == 3.0F);  // (0, 2, 0) is one Y spacing away.
  CHECK(distances[196] == 0.0F); // (0, 0, 1) is a seed.
  CHECK(distances[392] == 5.0F); // (0, 0, 2) is one Z spacing away.
}

TEST_CASE("SimplnxCore::ComputeEuclideanDistMap: Euclidean direct and OOC equivalence", "[SimplnxCore][ComputeEuclideanDistMap]")
{
  unit_test::LoadPlugins();
  const bool includeBlockedCells = GENERATE(false, true);

  DYNAMIC_SECTION("blocked cells: " << includeBlockedCells)
  {
    std::array<std::vector<float32>, 3> referenceOutputs;
    bool hasReferenceOutputs = false;
    const auto scenarios = unit_test::SelectAlgorithmTestScenariosForInMemoryStores();
    for(const auto scenario : scenarios)
    {
      CAPTURE(scenario);
      unit_test::AlgorithmTestScope scope(scenario);
      DataStructure dataStructure;
      BuildComparisonTestData(dataStructure, includeBlockedCells);
      scope.requireExpectedStore(dataStructure.getDataRefAs<Int32ArrayType>(k_LargeFeatureIdsPath));
      scope.execute([&dataStructure] { ExecuteComparisonDistanceMap(dataStructure); });

      const std::array<std::string, 3> outputNames = {k_GBDistancesArrayName, k_TJDistancesArrayName, k_QPDistancesArrayName};
      for(usize outputIndex = 0; outputIndex < outputNames.size(); outputIndex++)
      {
        const DataPath outputPath = k_LargeCellDataPath.createChildPath(outputNames[outputIndex]);
        REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(outputPath));
        const auto& outputArray = dataStructure.getDataRefAs<Float32ArrayType>(outputPath);
        std::vector<float32> outputValues(outputArray.getSize());
        auto outputArrayReadResult = outputArray.getDataStoreRef().copyIntoBuffer(0, nonstd::span<float32>(outputValues.data(), outputValues.size()));
        SIMPLNX_RESULT_REQUIRE_VALID(outputArrayReadResult);
        if(hasReferenceOutputs)
        {
          CHECK(outputValues == referenceOutputs[outputIndex]);
        }
        else
        {
          referenceOutputs[outputIndex] = std::move(outputValues);
        }
      }

      hasReferenceOutputs = true;
      unit_test::CheckArraysInheritTupleDims(dataStructure);
    }
  }
}

TEST_CASE("SimplnxCore::ComputeEuclideanDistMap: 200x200x200 same-storage algorithm matrix", "[SimplnxCore][ComputeEuclideanDistMap][.Performance]")
{
  unit_test::LoadPlugins();

  auto [caseName, calcManhattanDist, includeBlockedCells, calculateAllMaps] =
      GENERATE(std::make_tuple("Manhattan, unblocked, boundaries only", true, false, false), std::make_tuple("Manhattan, unblocked, all maps", true, false, true),
               std::make_tuple("Manhattan, blocked, boundaries only", true, true, false), std::make_tuple("Manhattan, blocked, all maps", true, true, true),
               std::make_tuple("Euclidean, unblocked, boundaries only", false, false, false), std::make_tuple("Euclidean, unblocked, all maps", false, false, true),
               std::make_tuple("Euclidean, blocked, boundaries only", false, true, false), std::make_tuple("Euclidean, blocked, all maps", false, true, true));
  const bool shouldCalculateManhattanDistance = calcManhattanDist;
  const bool shouldCalculateAllMaps = calculateAllMaps;

  DYNAMIC_SECTION(caseName)
  {
    std::array<uint64, 3> expectedHashes = {};
    bool hasExpectedHashes = false;
    const auto scenarios = unit_test::SelectAlgorithmTestScenariosForInMemoryStores();
    for(const auto scenario : scenarios)
    {
      CAPTURE(scenario);
      unit_test::AlgorithmTestScope scope(scenario);
      DataStructure dataStructure;
      BuildLargeTestData(dataStructure, includeBlockedCells);
      REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_LargeFeatureIdsPath));
      scope.requireExpectedStore(dataStructure.getDataRefAs<Int32ArrayType>(k_LargeFeatureIdsPath));
      scope.execute(
          [&dataStructure, shouldCalculateManhattanDistance, shouldCalculateAllMaps] { return ExecuteTimedDistanceMap(dataStructure, shouldCalculateManhattanDistance, shouldCalculateAllMaps); });
      const auto hashes = HashDistanceMaps(dataStructure, calcManhattanDist, calculateAllMaps);
      // The first block interface is at coordinates 24/25, far from the
      // optional x=100 barrier. These sites are seeds or one x-step from
      // the only nearest seed, so anisotropic spacing has no tie ambiguity.
      const std::array<std::string, 3> outputNames = {k_GBDistancesArrayName, k_TJDistancesArrayName, k_QPDistancesArrayName};
      const std::array<std::array<usize, 3>, 3> nearSeed = {{{23, 12, 12}, {23, 24, 12}, {23, 24, 24}}};
      for(usize mapIdx = 0; mapIdx < (calculateAllMaps ? 3 : 1); ++mapIdx)
      {
        const DataPath outputPath = k_LargeCellDataPath.createChildPath(outputNames[mapIdx]);
        const auto requireDistance = [&](usize x, usize y, usize z, float64 expected) {
          const usize index = z * k_LargeSliceSize + y * k_LargeDimX + x;
          if(calcManhattanDist)
          {
            REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(outputPath));
            CHECK(dataStructure.getDataRefAs<Int32ArrayType>(outputPath)[index] == static_cast<int32>(expected));
          }
          else
          {
            REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(outputPath));
            CHECK(dataStructure.getDataRefAs<Float32ArrayType>(outputPath)[index] == Approx(expected));
          }
        };
        CAPTURE(mapIdx);
        requireDistance(24, 24, 24, 0.0);
        requireDistance(nearSeed[mapIdx][0], nearSeed[mapIdx][1], nearSeed[mapIdx][2], calcManhattanDist ? 1.0 : 0.5);
        if(includeBlockedCells)
        {
          requireDistance(100, 10, 10, -1.0);
        }
      }
      if(hasExpectedHashes)
      {
        CHECK(hashes == expectedHashes);
      }
      else
      {
        expectedHashes = hashes;
        hasExpectedHashes = true;
      }
      unit_test::CheckArraysInheritTupleDims(dataStructure);
    }
  }
}

TEST_CASE("SimplnxCore::ComputeEuclideanDistMapFilter: SIMPL Backwards Compatibility", "[SimplnxCore][ComputeEuclideanDistMapFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ComputeEuclideanDistMapFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ComputeEuclideanDistMapFilter>::uuid);
  CHECK(args.value<bool>(ComputeEuclideanDistMapFilter::k_CalcManhattanDist_Key) == true);
  CHECK(args.value<bool>(ComputeEuclideanDistMapFilter::k_DoBoundaries_Key) == true);
  CHECK(args.value<bool>(ComputeEuclideanDistMapFilter::k_DoTripleLines_Key) == true);
  CHECK(args.value<bool>(ComputeEuclideanDistMapFilter::k_DoQuadPoints_Key) == true);
  CHECK(args.value<DataPath>(ComputeEuclideanDistMapFilter::k_SelectedImageGeometryPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<DataPath>(ComputeEuclideanDistMapFilter::k_CellFeatureIdsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<std::string>(ComputeEuclideanDistMapFilter::k_GBDistancesArrayName_Key) == "TestName");
  CHECK(args.value<std::string>(ComputeEuclideanDistMapFilter::k_TJDistancesArrayName_Key) == "TestName");
  CHECK(args.value<std::string>(ComputeEuclideanDistMapFilter::k_QPDistancesArrayName_Key) == "TestName");
}

TEST_CASE("SimplnxCore::ComputeEuclideanDistMapFilter: Geometry cell tuple count", "[SimplnxCore][ComputeEuclideanDistMapFilter][TupleCount]")
{
  using FilterType = ComputeEuclideanDistMapFilter;
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image");
  unit_test::SetGridDimensionsAndCellData(imageGeomPtr, {2, 3, 2}, {2, 3, 2});
  REQUIRE(imageGeomPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());

  // Matching arrays remain valid outside the geometry's Cell Attribute Matrix, with a different tuple shape.
  const usize tuples = GENERATE(usize{0}, usize{11}, usize{12}, usize{13});
  CAPTURE(tuples);
  const auto inputPath = unit_test::CreateCellTupleCountInput<int32>(dataStructure, {tuples}, 0);

  FilterType filter;
  Arguments args;
  args.insertOrAssign(FilterType::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FilterType::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(FilterType::k_DoBoundaries_Key, std::make_any<bool>(true));

  const auto result = filter.preflight(dataStructure, args);
  if(tuples == 12)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    unit_test::RequireCellTupleCountError(result.output_actions, -12805, inputPath, tuples, "'Image' has 12 cells");
  }
}
