#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include <catch2/catch.hpp>
#include <nonstd/span.hpp>

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/IParameter.hpp"
#include "simplnx/Parameters/NumberBounds.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>

#include "SimplnxCore/Filters/AddBadDataFilter.hpp"

#include "simplnx/Core/Application.hpp"
#include "simplnx/UnitTest/CellTupleCountTest.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

namespace fs = std::filesystem;
using namespace nx::core;

namespace
{
const DataPath k_ImageGeom = DataPath({constants::k_SmallIN100});
const DataPath k_CellDataAM = k_ImageGeom.createChildPath(constants::k_EbsdScanData);
const DataPath k_EuclideanDistances = k_CellDataAM.createChildPath("GBManhattanDistances");
} // namespace

TEST_CASE("SimplnxCore::AddBadDataFilter: Valid Filter Execution", "[SimplnxCore][AddBadDataFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "add_bad_data_test.tar.gz", "add_bad_data_test");

  DataStructure exemplarDataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/add_bad_data_test/6_6_add_bad_data_test.dream3d", unit_test::k_TestFilesDir)));

  // Create the filter arguments for the calculation.
  AddBadDataFilter filter;
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/add_bad_data_test/6_6_add_bad_data_baseline.dream3d", unit_test::k_TestFilesDir)));
  Arguments args;

  args.insertOrAssign(AddBadDataFilter::k_UseSeed_Key, std::make_any<bool>(true));
  args.insertOrAssign(AddBadDataFilter::k_SeedValue_Key, std::make_any<uint64>(5489ULL));
  args.insertOrAssign(AddBadDataFilter::k_PoissonNoise_Key, std::make_any<bool>(true));
  args.insertOrAssign(AddBadDataFilter::k_PoissonVolFraction_Key, std::make_any<float32>(0.5f));
  args.insertOrAssign(AddBadDataFilter::k_BoundaryNoise_Key, std::make_any<bool>(true));
  args.insertOrAssign(AddBadDataFilter::k_BoundaryVolFraction_Key, std::make_any<float32>(0.5f));
  args.insertOrAssign(AddBadDataFilter::k_GBEuclideanDistancesArrayPath_Key, std::make_any<DataPath>(k_EuclideanDistances));
  args.insertOrAssign(AddBadDataFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(k_ImageGeom));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  unit_test::CompareExemplarToGeneratedData(dataStructure, exemplarDataStructure, k_CellDataAM, constants::k_SmallIN100);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::AddBadDataFilter: SIMPL Backwards Compatibility", "[SimplnxCore][AddBadDataFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "AddBadDataFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<AddBadDataFilter>::uuid);
  CHECK(args.value<bool>(AddBadDataFilter::k_UseSeed_Key) == true);
  CHECK(args.value<uint64>(AddBadDataFilter::k_SeedValue_Key) == 5);
  CHECK(args.value<bool>(AddBadDataFilter::k_PoissonNoise_Key) == true);
  CHECK(args.value<float32>(AddBadDataFilter::k_PoissonVolFraction_Key) == 2.5f);
  CHECK(args.value<bool>(AddBadDataFilter::k_BoundaryNoise_Key) == true);
  CHECK(args.value<float32>(AddBadDataFilter::k_BoundaryVolFraction_Key) == 2.5f);
  CHECK(args.value<DataPath>(AddBadDataFilter::k_ImageGeometryPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<DataPath>(AddBadDataFilter::k_GBEuclideanDistancesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
}

TEST_CASE("SimplnxCore::AddBadDataFilter: Geometry cell tuple count", "[SimplnxCore][AddBadDataFilter][TupleCount]")
{
  using FilterType = AddBadDataFilter;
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
  args.insertOrAssign(FilterType::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FilterType::k_GBEuclideanDistancesArrayPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(FilterType::k_PoissonNoise_Key, std::make_any<bool>(true));

  const auto result = filter.preflight(dataStructure, args);
  if(tuples == 12)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    unit_test::RequireCellTupleCountError(result.output_actions, -76238, inputPath, tuples, "'Image' has 12 cells");
  }
}

TEST_CASE("SimplnxCore::AddBadData component contract", "[SimplnxCore][AddBadDataFilter][ComponentContract]")
{
  const auto appPtr = Application::GetOrCreateInstance();
  REQUIRE(appPtr != nullptr);
  const usize components = GENERATE(usize{1}, usize{3});
  CAPTURE(components);

  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({4, 3, 2});
  REQUIRE(imageGeomPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());
  const ShapeType tupleShape{2, 3, 4};
  auto* cellAMPtr = AttributeMatrix::Create(dataStructure, "Cell Data", tupleShape, imageGeomPtr->getId());
  REQUIRE(cellAMPtr != nullptr);
  imageGeomPtr->setCellData(*cellAMPtr);

  const DataPath distancesPath({"Image", "Cell Data", "Distances"});
  auto store = data_store_utilities::CreateDataStore<int32>(dataStructure, distancesPath, tupleShape, ShapeType{components});
  REQUIRE(store != nullptr);
  auto* distancesPtr = Int32ArrayType::Create(dataStructure, "Distances", store, cellAMPtr->getId());
  REQUIRE(distancesPtr != nullptr);
  REQUIRE(imageGeomPtr->getNumberOfCells() == 24);
  REQUIRE(distancesPtr->getNumberOfTuples() == 24);
  REQUIRE(distancesPtr->getNumberOfTuples() == imageGeomPtr->getNumberOfCells());
  REQUIRE(distancesPtr->getNumberOfComponents() == components);
  unit_test::CheckArraysInheritTupleDims(dataStructure);

  const AddBadDataFilter filter;
  Arguments args;
  args.insertOrAssign(AddBadDataFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(AddBadDataFilter::k_GBEuclideanDistancesArrayPath_Key, std::make_any<DataPath>(distancesPath));
  args.insertOrAssign(AddBadDataFilter::k_PoissonNoise_Key, std::make_any<bool>(true));
  args.insertOrAssign(AddBadDataFilter::k_PoissonVolFraction_Key, std::make_any<float32>(0.5F));
  args.insertOrAssign(AddBadDataFilter::k_BoundaryNoise_Key, std::make_any<bool>(true));
  args.insertOrAssign(AddBadDataFilter::k_BoundaryVolFraction_Key, std::make_any<float32>(0.5F));

  const auto result = filter.preflight(dataStructure, args);
  if(components == 1)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    REQUIRE(result.output_actions.errors()[0].code == filter_parameter::constants::k_ValidateTupleShapeValue);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::AddBadData: rejects nonnumeric input arrays", "[SimplnxCore][AddBadDataFilter]")
{
  DataStructure dataStructure;
  auto* imagePtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imagePtr != nullptr);
  imagePtr->setDimensions({2, 1, 1});
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cell Data", {1, 1, 2}, imagePtr->getId());
  REQUIRE(cellsPtr != nullptr);
  imagePtr->setCellData(*cellsPtr);
  REQUIRE(StringArray::CreateWithValues(dataStructure, "Input", {2}, {"one", "two"}) != nullptr);

  const AddBadDataFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(AddBadDataFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(AddBadDataFilter::k_GBEuclideanDistancesArrayPath_Key, std::make_any<DataPath>(DataPath({"Input"})));
  args.insertOrAssign(AddBadDataFilter::k_PoissonNoise_Key, std::make_any<bool>(true));
  IFilter::PreflightResult preflight;
  REQUIRE_NOTHROW(preflight = filter.preflight(dataStructure, args));
  SIMPLNX_RESULT_REQUIRE_INVALID(preflight.output_actions);
  REQUIRE(preflight.output_actions.errors().front().code == filter_parameter::constants::k_ValidateArrayTypeError);
  REQUIRE(preflight.output_actions.errors().front().message.find("Input") != std::string::npos);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::AddBadDataFilter: Reject nonnumeric cell arrays", "[SimplnxCore][AddBadDataFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  const bool useStrings = GENERATE(true, false);
  CAPTURE(useStrings);

  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({1, 1, 1});
  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "Cell Data", ShapeType{1, 1, 1}, imageGeomPtr->getId());
  REQUIRE(cellAmPtr != nullptr);
  imageGeomPtr->setCellData(*cellAmPtr);
  REQUIRE(Int32ArrayType::Create(dataStructure, "Distances", std::make_shared<DataStore<int32>>(ShapeType{1, 1, 1}, ShapeType{1}, 0), cellAmPtr->getId()) != nullptr);
  if(useStrings)
  {
    REQUIRE(StringArray::CreateWithValues(dataStructure, "Unsupported", cellAmPtr->getShape(), {"label"}, cellAmPtr->getId()) != nullptr);
  }
  else
  {
    REQUIRE(NeighborList<int32>::Create(dataStructure, "Unsupported", cellAmPtr->getShape(), cellAmPtr->getId()) != nullptr);
  }

  AddBadDataFilter filter;
  Arguments args;
  args.insertOrAssign(AddBadDataFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(AddBadDataFilter::k_GBEuclideanDistancesArrayPath_Key, std::make_any<DataPath>(DataPath({"Image", "Cell Data", "Distances"})));
  args.insertOrAssign(AddBadDataFilter::k_PoissonNoise_Key, std::make_any<bool>(true));
  args.insertOrAssign(AddBadDataFilter::k_PoissonVolFraction_Key, std::make_any<float32>(1.0F));
  args.insertOrAssign(AddBadDataFilter::k_UseSeed_Key, std::make_any<bool>(true));

  // Type-contract oracle: zeroing numeric components is undefined for strings and variable-length lists.
  // Reject either type in preflight, before execution can cast it to IDataArray.
  const auto preflight = filter.preflight(dataStructure, args);
  CHECK(preflight.output_actions.invalid());
  const auto execute = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(execute.result);
  REQUIRE(execute.result.errors().size() == 1);
  CHECK(execute.result.errors()[0].code == -76239);
  CHECK(execute.result.errors()[0].message.find("Image/Cell Data/Unsupported") != std::string::npos);
  if(preflight.output_actions.invalid())
  {
    REQUIRE(preflight.output_actions.errors().size() == 1);
    CHECK(preflight.output_actions.errors()[0].code == -76239);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

namespace
{
// Creates a 1,000-cell image. Every Values cell is 1, so a zero marks a bad cell.
void CreateNoiseInput(DataStructure& dataStructure)
{
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({10, 10, 10});
  auto* cellAMPtr = AttributeMatrix::Create(dataStructure, "Cell Data", ShapeType{10, 10, 10}, imageGeomPtr->getId());
  REQUIRE(cellAMPtr != nullptr);
  imageGeomPtr->setCellData(*cellAMPtr);
  unit_test::CreateTestDataArray<int32>(dataStructure, "Distances", {10, 10, 10}, {1}, cellAMPtr->getId())->fill(5);
  unit_test::CreateTestDataArray<int32>(dataStructure, "Values", {10, 10, 10}, {1}, cellAMPtr->getId())->fill(1);
}

Arguments CreateNoiseArguments()
{
  Arguments args = AddBadDataFilter().getDefaultArguments();
  args.insertOrAssign(AddBadDataFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(AddBadDataFilter::k_GBEuclideanDistancesArrayPath_Key, std::make_any<DataPath>(DataPath({"Image", "Cell Data", "Distances"})));
  args.insertOrAssign(AddBadDataFilter::k_PoissonNoise_Key, std::make_any<bool>(true));
  args.insertOrAssign(AddBadDataFilter::k_PoissonVolFraction_Key, std::make_any<float32>(0.5F));
  args.insertOrAssign(AddBadDataFilter::k_SeedArrayName_Key, std::make_any<std::string>("Seed"));
  return args;
}
} // namespace

TEST_CASE("SimplnxCore::AddBadDataFilter: The stored seed repeats an unseeded run", "[SimplnxCore][AddBadDataFilter]")
{
  const AddBadDataFilter filter;
  Arguments args = CreateNoiseArguments();
  args.insertOrAssign(AddBadDataFilter::k_UseSeed_Key, std::make_any<bool>(false));
  DataStructure unseeded;
  CreateNoiseInput(unseeded);
  const auto unseededResult = filter.execute(unseeded, args);
  SIMPLNX_RESULT_REQUIRE_VALID(unseededResult.result);
  REQUIRE_NOTHROW(unseeded.getDataRefAs<UInt64ArrayType>(DataPath({"Seed"})));
  const uint64 storedSeed = unseeded.getDataRefAs<UInt64ArrayType>(DataPath({"Seed"}))[0];

  args.insertOrAssign(AddBadDataFilter::k_UseSeed_Key, std::make_any<bool>(true));
  args.insertOrAssign(AddBadDataFilter::k_SeedValue_Key, std::make_any<uint64>(storedSeed));
  DataStructure seeded;
  CreateNoiseInput(seeded);
  const auto seededResult = filter.execute(seeded, args);
  SIMPLNX_RESULT_REQUIRE_VALID(seededResult.result);

  const DataPath valuesPath({"Image", "Cell Data", "Values"});
  const auto& unseededValues = unseeded.getDataRefAs<Int32ArrayType>(valuesPath);
  const auto& seededValues = seeded.getDataRefAs<Int32ArrayType>(valuesPath);
  const auto badCells = std::count(unseededValues.begin(), unseededValues.end(), 0);
  REQUIRE(badCells > 0);
  REQUIRE(badCells < 1000);
  CHECK(std::vector<int32>(unseededValues.begin(), unseededValues.end()) == std::vector<int32>(seededValues.begin(), seededValues.end()));
  unit_test::CheckArraysInheritTupleDims(unseeded);
  unit_test::CheckArraysInheritTupleDims(seeded);
}

TEST_CASE("SimplnxCore::AddBadDataFilter: Only an active volume fraction is limited", "[SimplnxCore][AddBadDataFilter]")
{
  const bool randomNoise = GENERATE(false, true);
  const bool badRandomFraction = GENERATE(false, true);
  const float32 badFraction = GENERATE(-0.5F, 2.5F);
  CAPTURE(randomNoise, badRandomFraction, badFraction);
  DataStructure dataStructure;
  CreateNoiseInput(dataStructure);
  Arguments args = CreateNoiseArguments();
  args.insertOrAssign(AddBadDataFilter::k_PoissonNoise_Key, std::make_any<bool>(randomNoise));
  args.insertOrAssign(AddBadDataFilter::k_BoundaryNoise_Key, std::make_any<bool>(!randomNoise));
  args.insertOrAssign(AddBadDataFilter::k_PoissonVolFraction_Key, std::make_any<float32>(badRandomFraction ? badFraction : 0.5F));
  args.insertOrAssign(AddBadDataFilter::k_BoundaryVolFraction_Key, std::make_any<float32>(badRandomFraction ? 0.5F : badFraction));

  const auto result = AddBadDataFilter().preflight(dataStructure, args);
  if(badRandomFraction == randomNoise)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    CHECK(result.output_actions.errors()[0].code == (badFraction < 0.0F ? k_NumberBelowLowerBound : k_NumberAboveUpperBound));
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
}
