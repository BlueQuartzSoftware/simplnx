#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include <catch2/catch.hpp>
#include <nonstd/span.hpp>

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include <filesystem>
#include <fstream>
#include <memory>

#include "simplnx/UnitTest/CellTupleCountTest.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include "SimplnxCore/Filters/ComputeBoundaryElementFractionsFilter.hpp"

using namespace nx::core;
namespace fs = std::filesystem;

namespace
{
const std::string k_BCFName = "Boundary Cell Fractions";

const DataPath k_FeatureDataAMPath = DataPath({constants::k_SmallIN100, constants::k_GrainDataWithSpaces});

const DataPath k_ExemplarBCFPath = k_FeatureDataAMPath.createChildPath(" Surface Element Fractions");
const DataPath k_GeneratedBCFPath = k_FeatureDataAMPath.createChildPath(k_BCFName);

constexpr usize k_BenchmarkDim = 200;
constexpr usize k_BenchmarkFeatureCount = 4;
constexpr usize k_BenchmarkBoundaryPatternPeriod = 5;
constexpr usize k_BenchmarkSliceTuples = k_BenchmarkDim * k_BenchmarkDim;
constexpr StringLiteralType k_BenchmarkGeomName = "Benchmark ImageGeom";
constexpr StringLiteralType k_BenchmarkCellDataName = "Cell Data";
constexpr StringLiteralType k_BenchmarkFeatureDataName = "Feature Data";
constexpr StringLiteralType k_BenchmarkFeatureIdsName = "FeatureIds";
constexpr StringLiteralType k_BenchmarkBoundaryCellsName = "BoundaryCells";
constexpr StringLiteralType k_BenchmarkFractionsName = "Boundary Cell Fractions";
const DataPath k_BenchmarkGeomPath({k_BenchmarkGeomName});
const DataPath k_BenchmarkCellDataPath = k_BenchmarkGeomPath.createChildPath(k_BenchmarkCellDataName);
const DataPath k_BenchmarkFeatureDataPath = k_BenchmarkGeomPath.createChildPath(k_BenchmarkFeatureDataName);
const DataPath k_BenchmarkFeatureIdsPath = k_BenchmarkCellDataPath.createChildPath(k_BenchmarkFeatureIdsName);
const DataPath k_BenchmarkBoundaryCellsPath = k_BenchmarkCellDataPath.createChildPath(k_BenchmarkBoundaryCellsName);
const DataPath k_BenchmarkFractionsPath = k_BenchmarkFeatureDataPath.createChildPath(k_BenchmarkFractionsName);

void BuildBenchmarkInput(DataStructure& dataStructure)
{
  const ShapeType cellTupleShape = {k_BenchmarkDim, k_BenchmarkDim, k_BenchmarkDim};

  auto* imageGeomPtr = ImageGeom::Create(dataStructure, k_BenchmarkGeomName);
  imageGeomPtr->setDimensions({k_BenchmarkDim, k_BenchmarkDim, k_BenchmarkDim});
  REQUIRE(imageGeomPtr->setOrigin({0.0f, 0.0f, 0.0f}).valid());
  REQUIRE(imageGeomPtr->setSpacing({1.0f, 1.0f, 1.0f}).valid());

  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, k_BenchmarkCellDataName, TupleShapeType::FromStorage(cellTupleShape), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellDataPtr);

  auto featureIdsStore = data_store_utilities::CreateDataStore<int32>(dataStructure, k_BenchmarkFeatureIdsPath, cellTupleShape, {1});
  auto* featureIdsPtr = Int32ArrayType::Create(dataStructure, k_BenchmarkFeatureIdsName, featureIdsStore, cellDataPtr->getId());
  REQUIRE(featureIdsPtr != nullptr);

  auto boundaryCellsStore = data_store_utilities::CreateDataStore<int8>(dataStructure, k_BenchmarkBoundaryCellsPath, cellTupleShape, {1});
  auto* boundaryCellsPtr = Int8ArrayType::Create(dataStructure, k_BenchmarkBoundaryCellsName, boundaryCellsStore, cellDataPtr->getId());
  REQUIRE(boundaryCellsPtr != nullptr);

  auto featureIdsBuffer = std::make_unique<int32[]>(k_BenchmarkSliceTuples);
  auto boundaryCellsBuffer = std::make_unique<int8[]>(k_BenchmarkSliceTuples);
  for(usize y = 0; y < k_BenchmarkDim; y++)
  {
    for(usize x = 0; x < k_BenchmarkDim; x++)
    {
      const usize index = (y * k_BenchmarkDim) + x;
      const usize featureId = (x % k_BenchmarkFeatureCount) + 1;
      const usize featureOccurrence = x / k_BenchmarkFeatureCount;
      featureIdsBuffer[index] = static_cast<int32>(featureId);
      boundaryCellsBuffer[index] = static_cast<int8>((featureOccurrence % k_BenchmarkBoundaryPatternPeriod) < featureId);
    }
  }

  for(usize z = 0; z < k_BenchmarkDim; z++)
  {
    const usize offset = z * k_BenchmarkSliceTuples;
    auto featureIdsStoreWriteResult = featureIdsStore->copyFromBuffer(offset, nonstd::span<const int32>(featureIdsBuffer.get(), k_BenchmarkSliceTuples));
    SIMPLNX_RESULT_REQUIRE_VALID(featureIdsStoreWriteResult);
    auto boundaryCellsStoreWriteResult = boundaryCellsStore->copyFromBuffer(offset, nonstd::span<const int8>(boundaryCellsBuffer.get(), k_BenchmarkSliceTuples));
    SIMPLNX_RESULT_REQUIRE_VALID(boundaryCellsStoreWriteResult);
  }

  auto* featureDataPtr = AttributeMatrix::Create(dataStructure, k_BenchmarkFeatureDataName, TupleShapeType({k_BenchmarkFeatureCount + 1}), imageGeomPtr->getId());
  REQUIRE(featureDataPtr != nullptr);
}
} // namespace

TEST_CASE("SimplnxCore::ComputeBoundaryElementFractionsFilter: Surface element tuple counts", "[SimplnxCore][ComputeBoundaryElementFractionsFilter][TupleCount]")
{
  using FilterType = ComputeBoundaryElementFractionsFilter;
  const usize surfaceCount = GENERATE(1, 2, 3);
  CAPTURE(surfaceCount);
  DataStructure dataStructure;
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cells", TupleShapeType({1, 2}));
  REQUIRE(cellsPtr != nullptr);
  unit_test::CreateTestDataArray<int32>(dataStructure, "FeatureIds", {1, 2}, {1}, cellsPtr->getId());
  const auto surfacePath = unit_test::CreateCellTupleCountInput<int8>(dataStructure, {surfaceCount}, 0);
  REQUIRE(AttributeMatrix::Create(dataStructure, "Features", TupleShapeType({3})) != nullptr);

  FilterType filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(FilterType::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Cells", "FeatureIds"})));
  args.insertOrAssign(FilterType::k_BoundaryCellsArrayPath_Key, std::make_any<DataPath>(surfacePath));
  args.insertOrAssign(FilterType::k_FeatureDataAMPath_Key, std::make_any<DataPath>(DataPath({"Features"})));

  const auto result = filter.preflight(dataStructure, args);
  if(surfaceCount != 2)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    const auto& error = result.output_actions.errors().front();
    CHECK(error.code == -95800);
    CHECK(error.message == fmt::format("**Cell Feature Ids** 'Cells/FeatureIds' has 2 tuples and **Surface Elements** '{}' has {} tuples. Select arrays with the same number of tuples.",
                                       surfacePath.toString(), surfaceCount));
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
}

TEST_CASE("SimplnxCore::ComputeBoundaryElementFractionsFilter: Valid Filter Execution", "[SimplnxCore][ComputeBoundaryElementFractionsFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_find_feature_boundary_element_fractions.tar.gz",
                                                               "6_6_find_feature_boundary_element_fractions");

  DataStructure dataStructure =
      unit_test::LoadDataStructure(fs::path(fmt::format("{}/6_6_find_feature_boundary_element_fractions/6_6_find_feature_boundary_element_fractions.dream3d", unit_test::k_TestFilesDir)));

  {
    // Create the filter arguments for the calculation.
    ComputeBoundaryElementFractionsFilter filter;
    Arguments args;

    args.insertOrAssign(ComputeBoundaryElementFractionsFilter::k_FeatureIdsArrayPath_Key,
                        std::make_any<DataPath>(DataPath({constants::k_SmallIN100, constants::k_EbsdScanData, constants::k_FeatureIds})));
    args.insertOrAssign(ComputeBoundaryElementFractionsFilter::k_BoundaryCellsArrayPath_Key, std::make_any<DataPath>(DataPath({constants::k_SmallIN100, constants::k_EbsdScanData, "BoundaryCells"})));
    args.insertOrAssign(ComputeBoundaryElementFractionsFilter::k_FeatureDataAMPath_Key, std::make_any<DataPath>(k_FeatureDataAMPath));
    args.insertOrAssign(ComputeBoundaryElementFractionsFilter::k_BoundaryCellFractionsArrayName_Key, std::make_any<std::string>(::k_BCFName));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  unit_test::CompareArrays<float32>(dataStructure, k_ExemplarBCFPath, k_GeneratedBCFPath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeBoundaryElementFractionsFilter: SIMPL Backwards Compatibility", "[SimplnxCore][ComputeBoundaryElementFractionsFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ComputeBoundaryElementFractionsFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ComputeBoundaryElementFractionsFilter>::uuid);
  CHECK(args.value<DataPath>(ComputeBoundaryElementFractionsFilter::k_FeatureIdsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeBoundaryElementFractionsFilter::k_FeatureDataAMPath_Key) == DataPath({"DataContainer", "CellData"}));
  CHECK(args.value<DataPath>(ComputeBoundaryElementFractionsFilter::k_BoundaryCellsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<std::string>(ComputeBoundaryElementFractionsFilter::k_BoundaryCellFractionsArrayName_Key) == "TestArray");
}

TEST_CASE("SimplnxCore::ComputeBoundaryElementFractionsFilter: Feature Id range", "[SimplnxCore][ComputeBoundaryElementFractionsFilter]")
{
  // Four cells and a Feature Attribute Matrix with three tuples, so the valid Feature Ids are 0, 1 and 2.
  const DataPath geomPath({"Geometry"});
  const DataPath cellDataPath = geomPath.createChildPath("Cell Data");
  const DataPath featureDataPath = geomPath.createChildPath("Feature Data");
  const DataPath featureIdsPath = cellDataPath.createChildPath("FeatureIds");
  const DataPath boundaryCellsPath = cellDataPath.createChildPath("BoundaryCells");

  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Geometry");
  imageGeomPtr->setDimensions({4, 1, 1});
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, "Cell Data", TupleShapeType(ShapeType{1, 1, 4}), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellDataPtr);
  REQUIRE(AttributeMatrix::Create(dataStructure, "Feature Data", TupleShapeType(ShapeType{3}), imageGeomPtr->getId()) != nullptr);
  auto* featureIdsPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "FeatureIds", {1, 1, 4}, {1}, cellDataPtr->getId());
  auto* boundaryCellsPtr = unit_test::CreateTestDataArray<int8>(dataStructure, "BoundaryCells", {1, 1, 4}, {1}, cellDataPtr->getId());
  const std::array<int8, 4> boundaryCells = {1, 0, 1, 1};
  for(usize i = 0; i < boundaryCells.size(); i++)
  {
    (*boundaryCellsPtr)[i] = boundaryCells[i];
  }

  ComputeBoundaryElementFractionsFilter filter;
  Arguments args;
  args.insertOrAssign(ComputeBoundaryElementFractionsFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(featureIdsPath));
  args.insertOrAssign(ComputeBoundaryElementFractionsFilter::k_BoundaryCellsArrayPath_Key, std::make_any<DataPath>(boundaryCellsPath));
  args.insertOrAssign(ComputeBoundaryElementFractionsFilter::k_FeatureDataAMPath_Key, std::make_any<DataPath>(featureDataPath));
  args.insertOrAssign(ComputeBoundaryElementFractionsFilter::k_BoundaryCellFractionsArrayName_Key, std::make_any<std::string>(k_BCFName));

  std::array<int32, 4> featureIds = {1, 1, 2, 2};
  int32 expectedCode = 0;
  SECTION("Every Feature Id is a Feature tuple")
  {
  }
  SECTION("A Feature Id equal to the Feature tuple count")
  {
    featureIds[3] = 3;
    expectedCode = -5351;
  }
  SECTION("A negative Feature Id")
  {
    featureIds[1] = -1;
    expectedCode = -5355;
  }
  for(usize i = 0; i < featureIds.size(); i++)
  {
    (*featureIdsPtr)[i] = featureIds[i];
  }

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  if(expectedCode != 0)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors().front().code == expectedCode);
    return;
  }
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // Feature 1 owns cells 0 and 1, and one is a boundary cell. Feature 2 owns cells 2 and 3, and both are boundary cells.
  const auto& fractions = dataStructure.getDataRefAs<Float32ArrayType>(featureDataPath.createChildPath(k_BCFName));
  REQUIRE(RequireTupleCount(fractions.getNumberOfTuples()) == 3);
  CHECK(fractions[1] == 0.5F);
  CHECK(fractions[2] == 1.0F);
}
