#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <catch2/catch.hpp>
#include <cmath>
#include <filesystem>
#include <fmt/format.h>
#include <fstream>
#include <limits>
#include <memory>
#include <nonstd/span.hpp>
#include <string>
#include <vector>

#include "SimplnxCore/Filters/Algorithms/ComputeMomentInvariants2D.hpp"
#include "SimplnxCore/Filters/ComputeFeatureRectFilter.hpp"
#include "SimplnxCore/Filters/ComputeMomentInvariants2DFilter.hpp"

#include "simplnx/Common/Numbers.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Filter/Arguments.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/UnitTest/AlgorithmTestScope.hpp"
#include "simplnx/UnitTest/CellTupleCountTest.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

using namespace nx::core;
using namespace nx::core::constants;
namespace fs = std::filesystem;

namespace
{

DataStructure CreateInvalidTestData()
{
  DataStructure dataStructure;

  ImageGeom* imageGeomPtr = ImageGeom::Create(dataStructure, k_ImageGeometry);
  constexpr std::array<size_t, 3> k_DimsIn = {5, 5, 5};
  imageGeomPtr->setDimensions(k_DimsIn.data());
  REQUIRE(imageGeomPtr->setOrigin({0, 0, 0}).valid());
  REQUIRE(imageGeomPtr->setSpacing({1, 1, 1}).valid());
  std::vector<size_t> dims(3, 0);
  dims[0] = 5;
  dims[1] = 5;
  dims[2] = 5;
  AttributeMatrix* cellAmPtr = AttributeMatrix::Create(dataStructure, k_CellData, TupleShapeType::FromStorage(dims), imageGeomPtr->getId());

  Int32ArrayType* featureIdsPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, k_FeatureIds, dims, std::vector<usize>{1}, cellAmPtr->getId());
  featureIdsPtr->fill(0);
  (*featureIdsPtr)[6] = 1;
  (*featureIdsPtr)[7] = 1;
  (*featureIdsPtr)[8] = 1;
  (*featureIdsPtr)[11] = 1;
  (*featureIdsPtr)[12] = 1;
  (*featureIdsPtr)[13] = 1;
  (*featureIdsPtr)[16] = 1;
  (*featureIdsPtr)[17] = 1;
  (*featureIdsPtr)[18] = 1;

  dims.resize(1);
  dims[0] = 2;
  AttributeMatrix* featureAmPtr = AttributeMatrix::Create(dataStructure, k_FeatureData, TupleShapeType::FromStorage(dims), imageGeomPtr->getId());

  // Feature IDs in the z = 0 slice.
  // 0 0 0 0 0
  // 0 1 1 1 0
  // 0 1 1 1 0
  // 0 1 1 1 0
  // 0 0 0 0 0
  const std::vector<size_t> compDims(1, 6);
  UInt32ArrayType* rectPtr = UInt32ArrayType::CreateWithStore<DataStore<uint32>>(dataStructure, k_RectCoords, dims, compDims, featureAmPtr->getId());
  rectPtr->fill(0);
  (*rectPtr)[6] = 1;
  (*rectPtr)[7] = 1;
  (*rectPtr)[8] = 0;
  (*rectPtr)[9] = 3;
  (*rectPtr)[10] = 3;
  (*rectPtr)[11] = 0;

  return dataStructure;
}

DataStructure CreateTestData()
{
  DataStructure dataStructure;

  ImageGeom* imageGeomPtr = ImageGeom::Create(dataStructure, k_ImageGeometry);
  constexpr std::array<size_t, 3> k_DimsIn = {5, 5, 1};
  imageGeomPtr->setDimensions(k_DimsIn.data());
  REQUIRE(imageGeomPtr->setOrigin({0, 0, 0}).valid());
  REQUIRE(imageGeomPtr->setSpacing({1, 1, 1}).valid());
  std::vector<size_t> dims(3, 0);
  dims[0] = 1;
  dims[1] = 5;
  dims[2] = 5;
  AttributeMatrix* cellAmPtr = AttributeMatrix::Create(dataStructure, k_CellData, TupleShapeType::FromStorage(dims), imageGeomPtr->getId());

  Int32ArrayType* featureIdsPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, k_FeatureIds, dims, std::vector<usize>{1}, cellAmPtr->getId());
  featureIdsPtr->fill(0);
  (*featureIdsPtr)[6] = 1;
  (*featureIdsPtr)[7] = 1;
  (*featureIdsPtr)[8] = 1;
  (*featureIdsPtr)[11] = 1;
  (*featureIdsPtr)[12] = 1;
  (*featureIdsPtr)[13] = 1;
  (*featureIdsPtr)[16] = 1;
  (*featureIdsPtr)[17] = 1;
  (*featureIdsPtr)[18] = 1;

  dims.resize(1);
  dims[0] = 2;
  AttributeMatrix* featureAmPtr = AttributeMatrix::Create(dataStructure, k_FeatureData, TupleShapeType::FromStorage(dims), imageGeomPtr->getId());

  // Feature IDs in the z = 0 slice.
  // 0 0 0 0 0
  // 0 1 1 1 0
  // 0 1 1 1 0
  // 0 1 1 1 0
  // 0 0 0 0 0
  const std::vector<size_t> compDims(1, 6);
  UInt32ArrayType* rectPtr = UInt32ArrayType::CreateWithStore<DataStore<uint32>>(dataStructure, k_RectCoords, dims, compDims, featureAmPtr->getId());
  rectPtr->fill(0);
  (*rectPtr)[6] = 1;
  (*rectPtr)[7] = 1;
  (*rectPtr)[8] = 0;
  (*rectPtr)[9] = 3;
  (*rectPtr)[10] = 3;
  (*rectPtr)[11] = 0;

  return dataStructure;
}

const DataPath k_Omega1Path({k_ImageGeometry, k_FeatureData, k_Omega1});
const DataPath k_Omega2Path({k_ImageGeometry, k_FeatureData, k_Omega2});
const DataPath k_FeatureDataPath({k_ImageGeometry, k_FeatureData});
const DataPath k_FeatureIdsPath({k_ImageGeometry, k_CellData, k_FeatureIds});
const DataPath k_RectCoordsPath = k_FeatureDataPath.createChildPath(k_RectCoords);
const DataPath k_CentralMomentsPath = k_FeatureDataPath.createChildPath(k_CentralMoments);

DataStructure CreateUnusedFeatureTestData(int32 liveId)
{
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, k_ImageGeometry);
  REQUIRE((imageGeomPtr != nullptr));
  imageGeomPtr->setDimensions({5, 5, 1});
  REQUIRE(imageGeomPtr->setOrigin({0, 0, 0}).valid());
  REQUIRE(imageGeomPtr->setSpacing({1, 1, 1}).valid());
  imageGeomPtr->setUnits(IGeometry::LengthUnit::Micrometer);
  auto* cellAMPtr = AttributeMatrix::Create(dataStructure, k_CellData, TupleShapeType({1, 5, 5}), imageGeomPtr->getId());
  REQUIRE((cellAMPtr != nullptr));
  imageGeomPtr->setCellData(*cellAMPtr);
  auto* featureAMPtr = AttributeMatrix::Create(dataStructure, k_FeatureData, TupleShapeType({65537}), imageGeomPtr->getId());
  REQUIRE((featureAMPtr != nullptr));
  auto featureIdsStorePtr = data_store_utilities::CreateDataStore<int32>(dataStructure, k_FeatureIdsPath, ShapeType{1, 5, 5}, ShapeType{1});
  REQUIRE((featureIdsStorePtr != nullptr));
  auto* featureIdsPtr = Int32ArrayType::Create(dataStructure, k_FeatureIds, featureIdsStorePtr, cellAMPtr->getId());
  REQUIRE((featureIdsPtr != nullptr));
  featureIdsPtr->fill(0);
  for(usize row = 1; row <= 3; ++row)
  {
    for(usize column = 1; column <= 3; ++column)
    {
      (*featureIdsPtr)[(5 * row) + column] = liveId;
    }
  }

  const ComputeFeatureRectFilter cornerFilter;
  auto cornerArgs = cornerFilter.getDefaultArguments();
  cornerArgs.insertOrAssign(ComputeFeatureRectFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(k_FeatureIdsPath));
  cornerArgs.insertOrAssign(ComputeFeatureRectFilter::k_FeatureDataAttributeMatrixPath_Key, std::make_any<DataPath>(k_FeatureDataPath));
  cornerArgs.insertOrAssign(ComputeFeatureRectFilter::k_FeatureRectArrayName_Key, std::make_any<std::string>(k_RectCoords));
  const auto cornerResult = cornerFilter.execute(dataStructure, cornerArgs);
  SIMPLNX_RESULT_REQUIRE_VALID(cornerResult.result);

  const auto* rectPtr = dataStructure.getDataAs<UInt32ArrayType>(k_RectCoordsPath);
  REQUIRE((rectPtr != nullptr));
  constexpr std::array<uint32, 6> k_ExpectedRect = {1, 1, 0, 3, 3, 0};
  for(usize component = 0; component < k_ExpectedRect.size(); ++component)
  {
    REQUIRE(((*rectPtr)[(static_cast<usize>(liveId) * 6) + component] == k_ExpectedRect.at(component)));
    if(liveId == 2)
    {
      const uint32 expectedUnused = component < 3 ? std::numeric_limits<uint32>::max() : 0U;
      REQUIRE(((*rectPtr)[6 + component] == expectedUnused));
    }
  }
  return dataStructure;
}

Arguments CreateUnusedFeatureArguments(bool saveCentralMoments)
{
  const ComputeMomentInvariants2DFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({k_ImageGeometry})));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(k_FeatureIdsPath));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_FeatureRectArrayPath_Key, std::make_any<DataPath>(k_RectCoordsPath));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_FeatureAttributeMatrixPath_Key, std::make_any<DataPath>(k_FeatureDataPath));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_NormalizeMomentInvariants_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_SaveCentralMoments_Key, std::make_any<bool>(saveCentralMoments));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_Omega1ArrayName_Key, std::make_any<std::string>(k_Omega1));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_Omega2ArrayName_Key, std::make_any<std::string>(k_Omega2));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_CentralMomentsArrayName_Key, std::make_any<std::string>(k_CentralMoments));
  return args;
}
} // namespace

TEST_CASE("SimplnxCore::ComputeMomentInvariants2DFilter: Feature rectangle tuple counts", "[SimplnxCore][ComputeMomentInvariants2DFilter][TupleCount]")
{
  using FilterType = ComputeMomentInvariants2DFilter;
  const usize featureCount = GENERATE(1, 2, 3);
  CAPTURE(featureCount);
  auto dataStructure = CreateTestData();
  REQUIRE(AttributeMatrix::Create(dataStructure, "Output Features", TupleShapeType({featureCount})) != nullptr);

  FilterType filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(FilterType::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({k_ImageGeometry})));
  args.insertOrAssign(FilterType::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(k_FeatureIdsPath));
  args.insertOrAssign(FilterType::k_FeatureRectArrayPath_Key, std::make_any<DataPath>(k_RectCoordsPath));
  args.insertOrAssign(FilterType::k_FeatureAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Output Features"})));

  if(featureCount != 2)
  {
    const auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    const auto& error = result.output_actions.errors().front();
    CHECK(error.code == -95900);
    CHECK(error.message.find(fmt::format("'{}' has 2 tuples", k_RectCoordsPath.toString())) != std::string::npos);
    CHECK(error.message.find(fmt::format("'Output Features' has {} tuples", featureCount)) != std::string::npos);
  }
  else
  {
    const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
    CAPTURE(scenario);
    unit_test::AlgorithmTestScope scope(scenario);
    const auto result = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  }
}

TEST_CASE("SimplnxCore::ComputeMomentInvariants2DFilter: Unused feature regression 1775", "[SimplnxCore][ComputeMomentInvariants2DFilter]")
{
  const auto appPtr = Application::GetOrCreateInstance();
  REQUIRE((appPtr != nullptr));
  const bool saveCentralMoments = GENERATE(false, true);
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(saveCentralMoments, scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  std::array<float32, 2> referenceOmega{};
  std::array<float32, 9> referenceCentral{};
  constexpr std::array<int32, 2> k_LiveIds = {1, 2};

  // A centered square of side 3 has area 9, mu20 = mu02 = 27/4, and mu22 = 81/16.
  constexpr float64 k_ExpectedOmega1 = 3.0 / numbers::k_Pi;
  constexpr float64 k_ExpectedOmega2 = 9.0 / (numbers::k_Pi * numbers::k_Pi);
  constexpr std::array<float64, 9> k_ExpectedCentral = {9.0, 0.0, 6.75, 0.0, 0.0, 0.0, 6.75, 0.0, 5.0625};
  constexpr float64 k_Tolerance = 0.00001;
  for(const int32 liveId : k_LiveIds)
  {
    CAPTURE(liveId);
    DataStructure dataStructure = CreateUnusedFeatureTestData(liveId);
    const ComputeMomentInvariants2DFilter filter;
    const auto args = CreateUnusedFeatureArguments(saveCentralMoments);
    std::atomic_bool reportedNonXY = false;
    const IFilter::MessageHandler messageHandler{[&reportedNonXY](const IFilter::Message& message) {
      if(message.message.find("NOT strictly 2D") != std::string::npos)
      {
        reportedNonXY = true;
      }
    }};
    const auto executeResult = scope.execute([&] { return filter.execute(dataStructure, args, nullptr, messageHandler); });
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    CHECK_FALSE(reportedNonXY.load());

    const auto* omega1Ptr = dataStructure.getDataAs<Float32ArrayType>(k_Omega1Path);
    const auto* omega2Ptr = dataStructure.getDataAs<Float32ArrayType>(k_Omega2Path);
    REQUIRE((omega1Ptr != nullptr));
    REQUIRE((omega2Ptr != nullptr));
    scope.requireExpectedStore(*omega1Ptr);
    scope.requireExpectedStore(*omega2Ptr);
    const usize liveFeatureIndex = static_cast<usize>(liveId);
    CHECK((std::fabs(static_cast<float64>((*omega1Ptr)[liveFeatureIndex]) - k_ExpectedOmega1) < k_Tolerance));
    CHECK((std::fabs(static_cast<float64>((*omega2Ptr)[liveFeatureIndex]) - k_ExpectedOmega2) < k_Tolerance));
    CHECK(((*omega1Ptr)[0] == 0.0F));
    CHECK(((*omega2Ptr)[0] == 0.0F));
    CHECK(((*omega1Ptr)[65536] == 0.0F));
    CHECK(((*omega2Ptr)[65536] == 0.0F));
    if(liveId == 1)
    {
      referenceOmega = {(*omega1Ptr)[1], (*omega2Ptr)[1]};
    }
    else
    {
      CHECK(((*omega1Ptr)[2] == referenceOmega[0]));
      CHECK(((*omega2Ptr)[2] == referenceOmega[1]));
      CHECK(((*omega1Ptr)[1] == 0.0F));
      CHECK(((*omega2Ptr)[1] == 0.0F));
    }

    const auto* centralPtr = dataStructure.getDataAs<Float32ArrayType>(k_CentralMomentsPath);
    if(saveCentralMoments)
    {
      REQUIRE((centralPtr != nullptr));
      scope.requireExpectedStore(*centralPtr);
      for(usize component = 0; component < k_ExpectedCentral.size(); ++component)
      {
        CAPTURE(component);
        const float32 value = (*centralPtr)[(liveFeatureIndex * 9) + component];
        CHECK((std::fabs(static_cast<float64>(value) - k_ExpectedCentral.at(component)) < k_Tolerance));
        CHECK(((*centralPtr)[component] == 0.0F));
        CHECK(((*centralPtr)[(usize{65536} * 9) + component] == 0.0F));
        if(liveId == 1)
        {
          referenceCentral.at(component) = value;
        }
        else
        {
          CHECK((value == referenceCentral.at(component)));
          CHECK(((*centralPtr)[9 + component] == 0.0F));
        }
      }
    }
    else
    {
      CHECK((centralPtr == nullptr));
    }
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("SimplnxCore::ComputeMomentInvariants2DFilter: Cancel after non-XY rectangle", "[SimplnxCore][ComputeMomentInvariants2DFilter]")
{
  const auto appPtr = Application::GetOrCreateInstance();
  REQUIRE((appPtr != nullptr));
  const bool saveCentralMoments = GENERATE(false, true);
#ifndef SIMPLNX_ENABLE_MULTICORE
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
#else
  const auto scenarios = unit_test::SelectAlgorithmTestScenariosForInMemoryStores();
  const auto scanlineIter = std::ranges::find(scenarios, unit_test::AlgorithmTestScenario::OutOfCoreAlgorithmOnInMemoryStore);
  if(scanlineIter == scenarios.cend())
  {
    SUCCEED("The Scanline cancellation case requires the Scanline test scenario.");
    return;
  }
  const auto scenario = *scanlineIter;
#endif
  CAPTURE(saveCentralMoments, scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure = CreateUnusedFeatureTestData(2);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt32ArrayType>(k_RectCoordsPath));
  auto& rectRef = dataStructure.getDataRefAs<UInt32ArrayType>(k_RectCoordsPath);
  // A supplied nonempty rectangle with two Z cells exercises the skip branch in an XY geometry.
  constexpr std::array<uint32, 6> k_NonXyRect = {0, 0, 0, 0, 0, 1};
  for(usize component = 0; component < k_NonXyRect.size(); ++component)
  {
    rectRef[6 + component] = k_NonXyRect.at(component);
  }
  const ComputeMomentInvariants2DFilter filter;
  const auto args = CreateUnusedFeatureArguments(saveCentralMoments);
  std::atomic_bool shouldCancel = false;
  const IFilter::MessageHandler messageHandler{[&shouldCancel](const IFilter::Message& message) {
    if(message.message == "Feature 1 is NOT strictly 2D in the XY plane. Skipping this feature.")
    {
      shouldCancel = true;
    }
  }};

  // The first serial skip reports immediately, before the worker reaches live feature 2.
  const auto executeResult = scope.execute([&] { return filter.execute(dataStructure, args, nullptr, messageHandler, shouldCancel); });
  REQUIRE(shouldCancel.load());
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE((executeResult.result.errors().size() == 1));
  CHECK((executeResult.result.errors()[0].code == -1));
  CHECK((executeResult.result.errors()[0].message == "Filter cancelled"));

  const auto* omega1Ptr = dataStructure.getDataAs<Float32ArrayType>(k_Omega1Path);
  const auto* omega2Ptr = dataStructure.getDataAs<Float32ArrayType>(k_Omega2Path);
  REQUIRE((omega1Ptr != nullptr));
  REQUIRE((omega2Ptr != nullptr));
  CHECK(((*omega1Ptr)[2] == 0.0F));
  CHECK(((*omega2Ptr)[2] == 0.0F));
  if(saveCentralMoments)
  {
    const auto* centralPtr = dataStructure.getDataAs<Float32ArrayType>(k_CentralMomentsPath);
    REQUIRE((centralPtr != nullptr));
    for(usize component = 0; component < 9; ++component)
    {
      CHECK(((*centralPtr)[18 + component] == 0.0F));
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeMomentInvariants2DFilter: Valid Filter Execution", "[SimplnxCore][ComputeMomentInvariants2DFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  unit_test::LoadPlugins();

  // Configure the filter arguments.
  ComputeMomentInvariants2DFilter filter;
  DataStructure dataStructure = CreateTestData();
  Arguments args;

  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({k_ImageGeometry})));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({k_ImageGeometry, k_CellData, k_FeatureIds})));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_FeatureRectArrayPath_Key, std::make_any<DataPath>(DataPath({k_ImageGeometry, k_FeatureData, k_RectCoords})));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_NormalizeMomentInvariants_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_FeatureAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({k_ImageGeometry, k_FeatureData})));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_Omega1ArrayName_Key, std::make_any<std::string>(k_Omega1));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_Omega2ArrayName_Key, std::make_any<std::string>(k_Omega2));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_SaveCentralMoments_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_CentralMomentsArrayName_Key, std::make_any<std::string>(k_CentralMoments));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  const Float32ArrayType* omega1Ptr = dataStructure.getDataAs<Float32ArrayType>(k_Omega1Path);
  const Float32ArrayType* omega2Ptr = dataStructure.getDataAs<Float32ArrayType>(k_Omega2Path);
  REQUIRE(omega1Ptr != nullptr);
  REQUIRE(omega2Ptr != nullptr);
  float32 value1 = (*omega1Ptr)[1];
  float32 value2 = (*omega2Ptr)[1];
  REQUIRE(std::fabs(value1 - 0.95493) < 0.00001);
  REQUIRE(std::fabs(value2 - 0.911891) < 0.00001);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeMomentInvariants2DFilter: InValid Filter Execution", "[SimplnxCore][ComputeMomentInvariants2DFilter]")
{
  unit_test::LoadPlugins();

  // Configure the filter arguments.
  ComputeMomentInvariants2DFilter filter;
  DataStructure dataStructure = CreateInvalidTestData(); // create invalid data structure input with 3D Image geometry
  Arguments args;

  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({k_ImageGeometry})));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({k_ImageGeometry, k_CellData, k_FeatureIds})));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_FeatureRectArrayPath_Key, std::make_any<DataPath>(DataPath({k_ImageGeometry, k_FeatureData, k_RectCoords})));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_NormalizeMomentInvariants_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_FeatureAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({k_ImageGeometry, k_FeatureData})));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_Omega1ArrayName_Key, std::make_any<std::string>(k_Omega1));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_Omega2ArrayName_Key, std::make_any<std::string>(k_Omega2));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_SaveCentralMoments_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeMomentInvariants2DFilter::k_CentralMomentsArrayName_Key, std::make_any<std::string>(k_CentralMoments));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result)

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeMomentInvariants2DFilter: SIMPL Backwards Compatibility", "[SimplnxCore][ComputeMomentInvariants2DFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ComputeMomentInvariants2DFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ComputeMomentInvariants2DFilter>::uuid);
  CHECK(args.value<DataPath>(ComputeMomentInvariants2DFilter::k_ImageGeometryPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<DataPath>(ComputeMomentInvariants2DFilter::k_FeatureIdsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeMomentInvariants2DFilter::k_FeatureRectArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<bool>(ComputeMomentInvariants2DFilter::k_NormalizeMomentInvariants_Key) == true);
  CHECK(args.value<DataPath>(ComputeMomentInvariants2DFilter::k_FeatureAttributeMatrixPath_Key) == DataPath({"DataContainer", "CellData"}));
  CHECK(args.value<std::string>(ComputeMomentInvariants2DFilter::k_Omega1ArrayName_Key) == "TestArray");
  CHECK(args.value<std::string>(ComputeMomentInvariants2DFilter::k_Omega2ArrayName_Key) == "TestArray");
  CHECK(args.value<bool>(ComputeMomentInvariants2DFilter::k_SaveCentralMoments_Key) == true);
  CHECK(args.value<std::string>(ComputeMomentInvariants2DFilter::k_CentralMomentsArrayName_Key) == "TestArray");
}

TEST_CASE("SimplnxCore::ComputeMomentInvariants2DFilter: Geometry cell tuple count", "[SimplnxCore][ComputeMomentInvariants2DFilter][TupleCount]")
{
  using FilterType = ComputeMomentInvariants2DFilter;
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Grid");
  unit_test::SetGridDimensionsAndCellData(imageGeomPtr, {4, 3, 1}, {1, 3, 4});

  // Equal counts remain valid in another Attribute Matrix with a different tuple shape.
  const usize tuples = GENERATE(usize{0}, usize{11}, usize{12}, usize{13});
  CAPTURE(tuples);
  const auto inputPath = unit_test::CreateCellTupleCountInput<int32>(dataStructure, {tuples}, 0);

  FilterType filter;
  Arguments args;
  args.insertOrAssign(FilterType::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Grid"})));
  args.insertOrAssign(FilterType::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(inputPath));
  auto* featureAMPtr = AttributeMatrix::Create(dataStructure, "Feature Data", TupleShapeType({2}), imageGeomPtr->getId());
  REQUIRE(featureAMPtr != nullptr);
  args.insertOrAssign(FilterType::k_FeatureAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Grid", "Feature Data"})));
  REQUIRE(DataArray<uint32>::Create(dataStructure, "Feature Rect", std::make_shared<DataStore<uint32>>(ShapeType{2}, ShapeType{6}, 0), featureAMPtr->getId()) != nullptr);
  args.insertOrAssign(FilterType::k_FeatureRectArrayPath_Key, std::make_any<DataPath>(DataPath({"Grid", "Feature Data", "Feature Rect"})));

  const auto result = filter.preflight(dataStructure, args);
  if(tuples == 12)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    unit_test::RequireCellTupleCountError(result.output_actions, -9511, inputPath, tuples, "'Grid' has 12 cells");
  }
}
