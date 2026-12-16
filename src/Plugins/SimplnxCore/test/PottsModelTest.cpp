#include "SimplnxCore/Filters/PottsModelFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <catch2/catch.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <random>
#include <set>
#include <vector>

namespace fs = std::filesystem;
using namespace nx::core;

namespace
{
const DataPath k_ImageGeomPath({"ImageGeometry"});
const DataPath k_CellDataPath = k_ImageGeomPath.createChildPath("CellData");
const DataPath k_FeatureIdsPath = k_CellDataPath.createChildPath("FeatureIds");
const DataPath k_MaskPath = k_CellDataPath.createChildPath("Mask");
const DataPath k_PhasesPath = k_CellDataPath.createChildPath("Phases");
const DataPath k_EulerAnglesPath = k_CellDataPath.createChildPath("EulerAngles");
constexpr StringLiteralType k_SeedArrayName = "PottsModel SeedValue";

struct TestData
{
  DataStructure data_structure;
  std::vector<int32> input_feature_ids;
};

std::vector<int32> CreateRandomFeatureIds(usize count, int32 maximumFeatureId, uint32 seed)
{
  std::mt19937 generator(seed);
  std::uniform_int_distribution<int32> distribution(1, maximumFeatureId);
  std::vector<int32> values(count);
  std::ranges::generate(values, [&] { return distribution(generator); });
  return values;
}

TestData CreateTestData(const SizeVec3Type& dimensions, const std::vector<int32>& featureIds)
{
  TestData testData;
  testData.input_feature_ids = featureIds;

  const ShapeType cellShape = {dimensions[2], dimensions[1], dimensions[0]};
  auto* imageGeomPtr = ImageGeom::Create(testData.data_structure, k_ImageGeomPath.getTargetName());
  imageGeomPtr->setDimensions(dimensions);
  auto* cellDataPtr = AttributeMatrix::Create(testData.data_structure, k_CellDataPath.getTargetName(), cellShape, imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellDataPtr);

  auto featureIdsStore = data_store_utilities::CreateDataStore<int32>(testData.data_structure, k_FeatureIdsPath, cellShape, {1});
  auto* featureIdsArrayPtr = Int32ArrayType::Create(testData.data_structure, k_FeatureIdsPath.getTargetName(), featureIdsStore, cellDataPtr->getId());
  REQUIRE(featureIdsArrayPtr != nullptr);
  REQUIRE(featureIds.size() == featureIdsArrayPtr->getNumberOfTuples());
  auto output = featureIdsArrayPtr->begin();
  for(const int32 featureId : featureIds)
  {
    *output++ = featureId;
  }

  return testData;
}

void AddGrainConstantCellData(DataStructure& dataStructure, const ShapeType& tupleShape, const std::vector<int32>& featureIds)
{
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(k_CellDataPath));
  const auto& cellData = dataStructure.getDataRefAs<AttributeMatrix>(k_CellDataPath);

  auto phasesStore = data_store_utilities::CreateDataStore<int32>(dataStructure, k_PhasesPath, tupleShape, {1});
  auto* phasesPtr = Int32ArrayType::Create(dataStructure, k_PhasesPath.getTargetName(), phasesStore, cellData.getId());
  REQUIRE(phasesPtr != nullptr);

  auto eulerAnglesStore = data_store_utilities::CreateDataStore<float32>(dataStructure, k_EulerAnglesPath, tupleShape, {3});
  auto* eulerAnglesPtr = Float32ArrayType::Create(dataStructure, k_EulerAnglesPath.getTargetName(), eulerAnglesStore, cellData.getId());
  REQUIRE(eulerAnglesPtr != nullptr);

  for(usize cellIndex = 0; cellIndex < featureIds.size(); cellIndex++)
  {
    const int32 featureId = featureIds[cellIndex];
    (*phasesPtr)[cellIndex] = featureId * 2 + 1;
    (*eulerAnglesPtr)[cellIndex * 3] = static_cast<float32>(featureId);
    (*eulerAnglesPtr)[cellIndex * 3 + 1] = static_cast<float32>(featureId) + 0.25F;
    (*eulerAnglesPtr)[cellIndex * 3 + 2] = static_cast<float32>(featureId) + 0.5F;
  }
}

Arguments CreateArguments(int32 iterations = 10, float64 temperature = 273.0, bool periodicBoundaries = false, uint64 seed = 12345)
{
  PottsModelFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(PottsModelFilter::k_Iterations_Key, std::make_any<int32>(iterations));
  args.insertOrAssign(PottsModelFilter::k_Temperature_Key, std::make_any<float64>(temperature));
  args.insertOrAssign(PottsModelFilter::k_PeriodicBoundaries_Key, std::make_any<bool>(periodicBoundaries));
  args.insertOrAssign(PottsModelFilter::k_UseSeed_Key, std::make_any<bool>(true));
  args.insertOrAssign(PottsModelFilter::k_SeedValue_Key, std::make_any<uint64>(seed));
  args.insertOrAssign(PottsModelFilter::k_SeedArrayName_Key, std::make_any<std::string>(k_SeedArrayName));
  args.insertOrAssign(PottsModelFilter::k_UseMask_Key, std::make_any<bool>(false));
  args.insertOrAssign(PottsModelFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(k_MaskPath));
  args.insertOrAssign(PottsModelFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(k_FeatureIdsPath));
  return args;
}

std::vector<int32> CopyFeatureIds(const DataStructure& dataStructure)
{
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_FeatureIdsPath));
  const auto& featureIds = dataStructure.getDataRefAs<Int32ArrayType>(k_FeatureIdsPath);
  return {featureIds.cbegin(), featureIds.cend()};
}

uint64 ComputeFeatureIdsChecksum(const std::vector<int32>& featureIds)
{
  // Hash each int32 as four little-endian bytes so the checksum is independent of host byte order.
  uint64 checksum = 14695981039346656037ULL;
  for(const int32 featureId : featureIds)
  {
    const uint32 value = static_cast<uint32>(featureId);
    for(uint32 shift = 0; shift < 32; shift += 8)
    {
      checksum ^= (value >> shift) & 0xFFU;
      checksum *= 1099511628211ULL;
    }
  }
  return checksum;
}

usize CountDistinctNonzeroIds(const std::vector<int32>& featureIds)
{
  std::set<int32> distinctIds;
  for(const int32 featureId : featureIds)
  {
    if(featureId != 0)
    {
      distinctIds.insert(featureId);
    }
  }
  return distinctIds.size();
}

void RequireCellDataMatchesFeatureIds(const DataStructure& dataStructure, bool checkEulerAngles)
{
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_FeatureIdsPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_PhasesPath));
  const auto& featureIds = dataStructure.getDataRefAs<Int32ArrayType>(k_FeatureIdsPath);
  const auto& phases = dataStructure.getDataRefAs<Int32ArrayType>(k_PhasesPath);

  const Float32ArrayType* eulerAnglesPtr = nullptr;
  if(checkEulerAngles)
  {
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(k_EulerAnglesPath));
    eulerAnglesPtr = &dataStructure.getDataRefAs<Float32ArrayType>(k_EulerAnglesPath);
  }

  for(usize cellIndex = 0; cellIndex < featureIds.getNumberOfTuples(); cellIndex++)
  {
    const int32 featureId = featureIds[cellIndex];
    REQUIRE(phases[cellIndex] == featureId * 2 + 1);
    if(eulerAnglesPtr != nullptr)
    {
      REQUIRE((*eulerAnglesPtr)[cellIndex * 3] == static_cast<float32>(featureId));
      REQUIRE((*eulerAnglesPtr)[cellIndex * 3 + 1] == static_cast<float32>(featureId) + 0.25F);
      REQUIRE((*eulerAnglesPtr)[cellIndex * 3 + 2] == static_cast<float32>(featureId) + 0.5F);
    }
  }
}

template <typename T>
void AddMask(DataStructure& dataStructure, const ShapeType& tupleShape, const std::vector<uint8>& maskValues)
{
  auto maskStore = data_store_utilities::CreateDataStore<T>(dataStructure, k_MaskPath, tupleShape, {1});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(k_CellDataPath));
  auto* maskPtr = DataArray<T>::Create(dataStructure, k_MaskPath.getTargetName(), maskStore, dataStructure.getDataRefAs<AttributeMatrix>(k_CellDataPath).getId());
  REQUIRE(maskPtr != nullptr);
  REQUIRE(maskValues.size() == maskPtr->getNumberOfTuples());
  for(usize index = 0; index < maskValues.size(); index++)
  {
    (*maskPtr)[index] = maskValues[index] != 0;
  }
}

void RequirePreflightError(const DataStructure& dataStructure, const Arguments& args, int32 expectedCode)
{
  PottsModelFilter filter;
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors()[0].code == expectedCode);
}
} // namespace

TEST_CASE("SimplnxCore::PottsModelFilter: Preflight Errors", "[SimplnxCore][PottsModelFilter]")
{
  unit_test::LoadPlugins();

  SECTION("Iterations must be positive")
  {
    auto testData = CreateTestData({4, 4, 1}, std::vector<int32>(16, 1));
    auto args = CreateArguments();
    args.insertOrAssign(PottsModelFilter::k_Iterations_Key, std::make_any<int32>(0));
    RequirePreflightError(testData.data_structure, args, -72000);
  }

  SECTION("Temperature must be positive")
  {
    auto testData = CreateTestData({4, 4, 1}, std::vector<int32>(16, 1));
    auto args = CreateArguments();
    args.insertOrAssign(PottsModelFilter::k_Temperature_Key, std::make_any<float64>(0.0));
    RequirePreflightError(testData.data_structure, args, -72001);
  }

  SECTION("Feature IDs must be in image cell data")
  {
    DataStructure dataStructure;
    auto featureIdsStore = data_store_utilities::CreateDataStore<int32>(dataStructure, DataPath({"FeatureIds"}), {4, 4, 1}, {1});
    REQUIRE(Int32ArrayType::Create(dataStructure, "FeatureIds", featureIdsStore) != nullptr);
    auto args = CreateArguments();
    args.insertOrAssign(PottsModelFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"FeatureIds"})));
    RequirePreflightError(dataStructure, args, -72002);
  }

  SECTION("Mask must be in image cell data")
  {
    auto testData = CreateTestData({4, 4, 1}, std::vector<int32>(16, 1));
    auto maskStore = data_store_utilities::CreateDataStore<uint8>(testData.data_structure, DataPath({"Mask"}), {4, 4, 1}, {1});
    REQUIRE(UInt8ArrayType::Create(testData.data_structure, "Mask", maskStore) != nullptr);
    auto args = CreateArguments();
    args.insertOrAssign(PottsModelFilter::k_UseMask_Key, std::make_any<bool>(true));
    args.insertOrAssign(PottsModelFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Mask"})));
    RequirePreflightError(testData.data_structure, args, -72003);
  }

  SECTION("Mask and Feature IDs tuple counts must match")
  {
    auto testData = CreateTestData({4, 4, 1}, std::vector<int32>(16, 1));
    auto* maskImageGeomPtr = ImageGeom::Create(testData.data_structure, "MaskGeometry");
    maskImageGeomPtr->setDimensions({2, 2, 1});
    auto* maskCellDataPtr = AttributeMatrix::Create(testData.data_structure, "CellData", {1, 2, 2}, maskImageGeomPtr->getId());
    maskImageGeomPtr->setCellData(*maskCellDataPtr);
    auto maskStore = data_store_utilities::CreateDataStore<uint8>(testData.data_structure, DataPath({"MaskGeometry", "CellData", "Mask"}), {1, 2, 2}, {1});
    REQUIRE(UInt8ArrayType::Create(testData.data_structure, "Mask", maskStore, maskCellDataPtr->getId()) != nullptr);
    auto args = CreateArguments();
    args.insertOrAssign(PottsModelFilter::k_UseMask_Key, std::make_any<bool>(true));
    args.insertOrAssign(PottsModelFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"MaskGeometry", "CellData", "Mask"})));
    RequirePreflightError(testData.data_structure, args, -72004);
  }

  SECTION("More than one singleton dimension is invalid")
  {
    auto testData = CreateTestData({1, 1, 8}, std::vector<int32>(8, 1));
    RequirePreflightError(testData.data_structure, CreateArguments(), -72006);
  }

  SECTION("Ignored arrays must be in the Feature IDs attribute matrix")
  {
    auto testData = CreateTestData({4, 4, 1}, std::vector<int32>(16, 1));
    const DataPath outsideArrayPath({"OutsideArray"});
    auto outsideArrayStore = data_store_utilities::CreateDataStore<float32>(testData.data_structure, outsideArrayPath, {16}, {1});
    REQUIRE(Float32ArrayType::Create(testData.data_structure, outsideArrayPath.getTargetName(), outsideArrayStore) != nullptr);
    auto args = CreateArguments();
    args.insertOrAssign(PottsModelFilter::k_IgnoredDataArrayPaths_Key, std::make_any<std::vector<DataPath>>(std::vector<DataPath>{outsideArrayPath}));
    PottsModelFilter filter;
    auto preflightResult = filter.preflight(testData.data_structure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors()[0].code == -72007);
    REQUIRE(preflightResult.output_actions.errors()[0].message.find(outsideArrayPath.toString()) != std::string::npos);
  }
}

TEST_CASE("SimplnxCore::PottsModelFilter: Execute Error With No Eligible Cells", "[SimplnxCore][PottsModelFilter]")
{
  unit_test::LoadPlugins();
  auto testData = CreateTestData({4, 4, 1}, std::vector<int32>(16, 0));

  PottsModelFilter filter;
  auto executeResult = filter.execute(testData.data_structure, CreateArguments());
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE(executeResult.result.errors()[0].code == -72005);
}

TEST_CASE("SimplnxCore::PottsModelFilter: Deterministic Seed", "[SimplnxCore][PottsModelFilter]")
{
  unit_test::LoadPlugins();
  constexpr usize k_CellCount = usize{32} * 32;
  const auto inputFeatureIds = CreateRandomFeatureIds(k_CellCount, 200, 89421);
  auto first = CreateTestData({32, 32, 1}, inputFeatureIds);
  auto second = CreateTestData({32, 32, 1}, inputFeatureIds);

  PottsModelFilter filter;
  const auto args = CreateArguments(10, 273.0, false, 12345);
  auto firstResult = filter.execute(first.data_structure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(firstResult.result);
  auto secondResult = filter.execute(second.data_structure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(secondResult.result);

  const auto firstOutput = CopyFeatureIds(first.data_structure);
  REQUIRE(firstOutput == CopyFeatureIds(second.data_structure));
  REQUIRE(firstOutput != inputFeatureIds);
  const uint64 checksum = ComputeFeatureIdsChecksum(firstOutput);
  INFO("FeatureIds FNV-1a checksum: " << checksum);
  REQUIRE(checksum == 11889281029680066244ULL);
  REQUIRE_NOTHROW(first.data_structure.getDataRefAs<UInt64ArrayType>(DataPath({k_SeedArrayName})));
  REQUIRE(first.data_structure.getDataRefAs<UInt64ArrayType>(DataPath({k_SeedArrayName}))[0] == 12345);
}

TEST_CASE("SimplnxCore::PottsModelFilter: Progress Feedback", "[SimplnxCore][PottsModelFilter]")
{
  unit_test::LoadPlugins();
  constexpr usize k_Dimension = 64;
  constexpr usize k_CellCount = k_Dimension * k_Dimension * k_Dimension;
  constexpr int32 k_Iterations = 120;
  const auto inputFeatureIds = CreateRandomFeatureIds(k_CellCount, 200, 98461);
  auto testData = CreateTestData({k_Dimension, k_Dimension, k_Dimension}, inputFeatureIds);

  std::mutex progressMutex;
  std::condition_variable progressCondition;
  std::vector<std::string> progressMessages;
  std::vector<std::string> iterationMessages;
  IFilter::MessageHandler messageHandler{[&](const IFilter::Message& message) {
    const bool isProgressMessage = message.message.find("Coarsening: ") != std::string::npos;
    const bool isIterationMessage = message.message.starts_with("Iteration ");
    if(!isProgressMessage && !isIterationMessage)
    {
      return;
    }

    {
      std::lock_guard lock(progressMutex);
      if(isProgressMessage)
      {
        progressMessages.push_back(message.message);
      }
      if(isIterationMessage)
      {
        iterationMessages.push_back(message.message);
      }
    }
    progressCondition.notify_one();
  }};

  PottsModelFilter filter;
  const auto startTime = std::chrono::steady_clock::now();
  auto executeResult = filter.execute(testData.data_structure, CreateArguments(k_Iterations, 273.0, false, 12345), nullptr, messageHandler);
  const auto executionDuration = std::chrono::steady_clock::now() - startTime;
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  INFO("Execution duration: " << std::chrono::duration_cast<std::chrono::milliseconds>(executionDuration).count() << " ms");
  REQUIRE(executionDuration >= std::chrono::seconds(1));

  std::string exampleProgressMessage;
  std::string exampleIterationMessage;
  {
    std::unique_lock lock(progressMutex);
    progressCondition.wait_for(lock, std::chrono::seconds(2), [&] { return !progressMessages.empty() && !iterationMessages.empty(); });
    if(!progressMessages.empty())
    {
      exampleProgressMessage = progressMessages.front();
    }
    if(!iterationMessages.empty())
    {
      exampleIterationMessage = iterationMessages.front();
    }
  }

  REQUIRE_FALSE(exampleProgressMessage.empty());
  INFO("Example progress message: " << exampleProgressMessage);
  REQUIRE(exampleProgressMessage.find("Coarsening: ") != std::string::npos);
  REQUIRE(exampleProgressMessage.ends_with("%"));
  INFO("Example iteration message: " << exampleIterationMessage);
  REQUIRE(exampleIterationMessage.starts_with("Iteration "));
  REQUIRE(exampleIterationMessage.find(" of ") != std::string::npos);
  unit_test::CheckArraysInheritTupleDims(testData.data_structure);
}

TEST_CASE("SimplnxCore::PottsModelFilter: Timing", "[.PottsTiming]")
{
  unit_test::LoadPlugins();
  constexpr usize k_Dimension = 128;
  constexpr usize k_CellCount = k_Dimension * k_Dimension * k_Dimension;
  const auto inputFeatureIds = CreateRandomFeatureIds(k_CellCount, 2000, 57291);
  auto testData = CreateTestData({k_Dimension, k_Dimension, k_Dimension}, inputFeatureIds);

  PottsModelFilter filter;
  const auto startTime = std::chrono::steady_clock::now();
  auto executeResult = filter.execute(testData.data_structure, CreateArguments(3, 273.0, false, 12345));
  const auto executionDuration = std::chrono::steady_clock::now() - startTime;
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  std::cout << "Potts execution time: " << std::chrono::duration_cast<std::chrono::milliseconds>(executionDuration).count() << " ms\n";
}

TEST_CASE("SimplnxCore::PottsModelFilter: Cell Data Follows Accepted Spin", "[SimplnxCore][PottsModelFilter]")
{
  unit_test::LoadPlugins();
  constexpr usize k_Dimension = 16;
  const ShapeType tupleShape = {1, k_Dimension, k_Dimension};
  const auto inputFeatureIds = CreateRandomFeatureIds(k_Dimension * k_Dimension, 20, 61927);

  SECTION("Cell arrays follow the donor spin")
  {
    auto testData = CreateTestData({k_Dimension, k_Dimension, 1}, inputFeatureIds);
    AddGrainConstantCellData(testData.data_structure, tupleShape, inputFeatureIds);

    PottsModelFilter filter;
    auto executeResult = filter.execute(testData.data_structure, CreateArguments(5, 273.0, false, 12345));
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    REQUIRE(CopyFeatureIds(testData.data_structure) != inputFeatureIds);
    RequireCellDataMatchesFeatureIds(testData.data_structure, true);
    unit_test::CheckArraysInheritTupleDims(testData.data_structure);
  }

  SECTION("Ignored arrays retain their input tuples")
  {
    auto testData = CreateTestData({k_Dimension, k_Dimension, 1}, inputFeatureIds);
    AddGrainConstantCellData(testData.data_structure, tupleShape, inputFeatureIds);
    REQUIRE_NOTHROW(testData.data_structure.getDataRefAs<Float32ArrayType>(k_EulerAnglesPath));
    const auto& inputEulerAnglesArray = testData.data_structure.getDataRefAs<Float32ArrayType>(k_EulerAnglesPath);
    const std::vector<float32> inputEulerAngles(inputEulerAnglesArray.cbegin(), inputEulerAnglesArray.cend());

    auto args = CreateArguments(5, 273.0, false, 12345);
    args.insertOrAssign(PottsModelFilter::k_IgnoredDataArrayPaths_Key, std::make_any<std::vector<DataPath>>(std::vector<DataPath>{k_EulerAnglesPath}));
    PottsModelFilter filter;
    auto executeResult = filter.execute(testData.data_structure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    REQUIRE(CopyFeatureIds(testData.data_structure) != inputFeatureIds);
    RequireCellDataMatchesFeatureIds(testData.data_structure, false);
    REQUIRE_NOTHROW(testData.data_structure.getDataRefAs<Float32ArrayType>(k_EulerAnglesPath));
    const auto& outputEulerAnglesArray = testData.data_structure.getDataRefAs<Float32ArrayType>(k_EulerAnglesPath);
    const std::vector<float32> outputEulerAngles(outputEulerAnglesArray.cbegin(), outputEulerAnglesArray.cend());
    REQUIRE(std::memcmp(outputEulerAngles.data(), inputEulerAngles.data(), inputEulerAngles.size() * sizeof(float32)) == 0);
    unit_test::CheckArraysInheritTupleDims(testData.data_structure);
  }

  SECTION("The mask array remains unchanged")
  {
    auto testData = CreateTestData({k_Dimension, k_Dimension, 1}, inputFeatureIds);
    AddGrainConstantCellData(testData.data_structure, tupleShape, inputFeatureIds);
    std::vector<uint8> maskValues(inputFeatureIds.size(), 1);
    for(usize index = 0; index < maskValues.size(); index += 7)
    {
      maskValues[index] = 0;
    }
    AddMask<uint8>(testData.data_structure, tupleShape, maskValues);

    auto args = CreateArguments(5, 273.0, false, 12345);
    args.insertOrAssign(PottsModelFilter::k_UseMask_Key, std::make_any<bool>(true));
    PottsModelFilter filter;
    auto executeResult = filter.execute(testData.data_structure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    REQUIRE(CopyFeatureIds(testData.data_structure) != inputFeatureIds);
    REQUIRE_NOTHROW(testData.data_structure.getDataRefAs<UInt8ArrayType>(k_MaskPath));
    const auto& outputMask = testData.data_structure.getDataRefAs<UInt8ArrayType>(k_MaskPath);
    REQUIRE(std::vector<uint8>(outputMask.cbegin(), outputMask.cend()) == maskValues);
    RequireCellDataMatchesFeatureIds(testData.data_structure, true);
    unit_test::CheckArraysInheritTupleDims(testData.data_structure);
  }
}

TEST_CASE("SimplnxCore::PottsModelFilter: Coarsening", "[SimplnxCore][PottsModelFilter]")
{
  unit_test::LoadPlugins();
  constexpr usize k_CellCount = usize{32} * 32;
  const auto inputFeatureIds = CreateRandomFeatureIds(k_CellCount, 200, 72631);
  auto testData = CreateTestData({32, 32, 1}, inputFeatureIds);
  const usize beforeCount = CountDistinctNonzeroIds(inputFeatureIds);

  PottsModelFilter filter;
  auto executeResult = filter.execute(testData.data_structure, CreateArguments(40, 273.0, false, 12345));
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  const usize afterCount = CountDistinctNonzeroIds(CopyFeatureIds(testData.data_structure));

  INFO("Distinct nonzero FeatureIds before: " << beforeCount << ", after: " << afterCount);
  REQUIRE(afterCount < beforeCount);
}

TEST_CASE("SimplnxCore::PottsModelFilter: Three-Dimensional Execution", "[SimplnxCore][PottsModelFilter]")
{
  unit_test::LoadPlugins();
  constexpr usize k_CellCount = usize{16} * 16 * 16;
  const auto inputFeatureIds = CreateRandomFeatureIds(k_CellCount, 200, 65390);

  SECTION("Non-periodic boundaries")
  {
    auto testData = CreateTestData({16, 16, 16}, inputFeatureIds);
    PottsModelFilter filter;
    auto executeResult = filter.execute(testData.data_structure, CreateArguments(5, 273.0, false, 12345));
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    REQUIRE(CopyFeatureIds(testData.data_structure) != inputFeatureIds);
  }

  SECTION("Periodic boundaries")
  {
    auto testData = CreateTestData({16, 16, 16}, inputFeatureIds);
    PottsModelFilter filter;
    auto executeResult = filter.execute(testData.data_structure, CreateArguments(5, 273.0, true, 12345));
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    REQUIRE(CopyFeatureIds(testData.data_structure) != inputFeatureIds);
  }
}

TEST_CASE("SimplnxCore::PottsModelFilter: Zero Feature IDs Remain Unchanged", "[SimplnxCore][PottsModelFilter]")
{
  unit_test::LoadPlugins();
  auto inputFeatureIds = CreateRandomFeatureIds(usize{32} * 32, 100, 45190);
  for(usize index = 0; index < inputFeatureIds.size(); index += 17)
  {
    inputFeatureIds[index] = 0;
  }
  auto testData = CreateTestData({32, 32, 1}, inputFeatureIds);

  PottsModelFilter filter;
  auto executeResult = filter.execute(testData.data_structure, CreateArguments());
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  const auto outputFeatureIds = CopyFeatureIds(testData.data_structure);
  for(usize index = 0; index < inputFeatureIds.size(); index++)
  {
    if(inputFeatureIds[index] == 0)
    {
      REQUIRE(outputFeatureIds[index] == 0);
    }
  }
}

TEST_CASE("SimplnxCore::PottsModelFilter: Masked Cells Remain Unchanged", "[SimplnxCore][PottsModelFilter]")
{
  unit_test::LoadPlugins();
  constexpr usize k_Dimension = 32;
  const auto inputFeatureIds = CreateRandomFeatureIds(k_Dimension * k_Dimension, 100, 18274);
  std::vector<uint8> maskValues(inputFeatureIds.size(), 1);
  for(usize y = 8; y < 16; y++)
  {
    for(usize x = 8; x < 16; x++)
    {
      maskValues[y * k_Dimension + x] = 0;
    }
  }

  auto runMaskedTest = [&](auto maskType) {
    using MaskType = decltype(maskType);
    auto testData = CreateTestData({k_Dimension, k_Dimension, 1}, inputFeatureIds);
    AddMask<MaskType>(testData.data_structure, {1, k_Dimension, k_Dimension}, maskValues);
    auto args = CreateArguments();
    args.insertOrAssign(PottsModelFilter::k_UseMask_Key, std::make_any<bool>(true));

    PottsModelFilter filter;
    auto executeResult = filter.execute(testData.data_structure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    const auto outputFeatureIds = CopyFeatureIds(testData.data_structure);
    for(usize index = 0; index < maskValues.size(); index++)
    {
      if(maskValues[index] == 0)
      {
        REQUIRE(outputFeatureIds[index] == inputFeatureIds[index]);
      }
    }
  };

  SECTION("Boolean mask")
  {
    runMaskedTest(bool{});
  }

  SECTION("UInt8 mask")
  {
    runMaskedTest(uint8{});
  }
}

TEST_CASE("SimplnxCore::PottsModelFilter: FromSIMPLJson", "[SimplnxCore][PottsModelFilter]")
{
  REQUIRE(PottsModelFilter().parametersVersion() == 2);

  const nlohmann::json legacyJson = {
      {"Iterations", 17},
      {"Temperature", 650.0},
      {"PeriodicBoundaries", true},
      {"UseMask", 1},
      {"MaskArrayPath", {{"Data Container Name", "DataContainer"}, {"Attribute Matrix Name", "CellData"}, {"Data Array Name", "Mask"}}},
      {"FeatureIdsArrayPath", {{"Data Container Name", "DataContainer"}, {"Attribute Matrix Name", "CellData"}, {"Data Array Name", "FeatureIds"}}},
  };

  auto conversionResult = PottsModelFilter::FromSIMPLJson(legacyJson);
  SIMPLNX_RESULT_REQUIRE_VALID(conversionResult);
  const Arguments& args = conversionResult.value();
  REQUIRE(args.value<int32>(PottsModelFilter::k_Iterations_Key) == 17);
  REQUIRE(args.value<float64>(PottsModelFilter::k_Temperature_Key) == 650.0);
  REQUIRE(args.value<bool>(PottsModelFilter::k_PeriodicBoundaries_Key));
  REQUIRE(args.value<bool>(PottsModelFilter::k_UseMask_Key));
  REQUIRE(args.value<DataPath>(PottsModelFilter::k_MaskArrayPath_Key) == DataPath({"DataContainer", "CellData", "Mask"}));
  REQUIRE(args.value<DataPath>(PottsModelFilter::k_FeatureIdsArrayPath_Key) == DataPath({"DataContainer", "CellData", "FeatureIds"}));
  REQUIRE(args.value<std::vector<DataPath>>(PottsModelFilter::k_IgnoredDataArrayPaths_Key).empty());
}

TEST_CASE("SimplnxCore::PottsModelFilter: SIMPL Backwards Compatibility", "[SimplnxCore][PottsModelFilter][BackwardsCompatibility]")
{
  auto app = Application::GetOrCreateInstance();
  unit_test::LoadPlugins();
  auto* filterListPtr = app->getFilterList();

  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / "6_5" / "PottsModelFilter.json";
  auto pipelineResult = Pipeline::FromSIMPLFile(fixturePath, filterListPtr);
  REQUIRE(pipelineResult.valid());

  auto& pipeline = pipelineResult.value();
  REQUIRE(pipeline.size() == 1);

  auto* pipelineFilterPtr = dynamic_cast<PipelineFilter*>(pipeline.at(0));
  REQUIRE(pipelineFilterPtr != nullptr);

  const IFilter* filterPtr = pipelineFilterPtr->getFilter();
  REQUIRE(filterPtr != nullptr);
  REQUIRE(filterPtr->uuid() == FilterTraits<PottsModelFilter>::uuid);

  REQUIRE(pipelineFilterPtr->getComments().empty());

  const Arguments args = pipelineFilterPtr->getArguments();
  REQUIRE(args.value<int32>(PottsModelFilter::k_Iterations_Key) == 37);
  REQUIRE(args.value<float64>(PottsModelFilter::k_Temperature_Key) == 456.75);
  REQUIRE(args.value<bool>(PottsModelFilter::k_PeriodicBoundaries_Key));
  REQUIRE(args.value<bool>(PottsModelFilter::k_UseMask_Key));
  REQUIRE(args.value<std::vector<DataPath>>(PottsModelFilter::k_IgnoredDataArrayPaths_Key).empty());
}
