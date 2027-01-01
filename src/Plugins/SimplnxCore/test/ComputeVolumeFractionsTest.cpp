#include "SimplnxCore/Filters/ComputeVolumeFractionsFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <array>
#include <catch2/catch.hpp>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;
using namespace nx::core;

namespace
{
const std::string k_VolumeFractions("Volume Fractions");
const std::string k_VolumeFractionsNX("Volume Fractions NX");

const DataPath k_IncorrectCellPhasesPath({constants::k_DataContainer, constants::k_FeatureData, constants::k_Phases});

const DataPath k_VolumeFractionsPath = constants::k_CellEnsembleAttributeMatrixPath.createChildPath(k_VolumeFractions);
const DataPath k_VolumeFractionsPathNX = constants::k_CellEnsembleAttributeMatrixPath.createChildPath(k_VolumeFractionsNX);

const fs::path k_BaseDataFilePath = fs::path(fmt::format("{}/6_6_volume_fraction_feature_count.dream3d", unit_test::k_TestFilesDir));
} // namespace

TEST_CASE("SimplnxCore::ComputeVolumeFractionsFilter: Valid filter execution", "[SimplnxCore::ComputeVolumeFractionsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // Configure the filter arguments.
  ComputeVolumeFractionsFilter filter;
  Arguments args;

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_volume_fraction_feature_count.dream3d.tar.gz", "6_6_volume_fraction_feature_count.dream3d");

  DataStructure dataStructure = unit_test::LoadDataStructure(k_BaseDataFilePath);
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(constants::k_PhasesArrayPath));

  args.insertOrAssign(ComputeVolumeFractionsFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(constants::k_PhasesArrayPath));
  args.insertOrAssign(ComputeVolumeFractionsFilter::k_CellEnsembleAttributeMatrixPath_Key, std::make_any<DataPath>(constants::k_CellEnsembleAttributeMatrixPath));
  args.insertOrAssign(ComputeVolumeFractionsFilter::k_VolFractionsArrayName_Key, std::make_any<std::string>(k_VolumeFractionsNX));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  auto& d3dVolumeFractionsArrayRef = dataStructure.getDataRefAs<Float32ArrayType>(k_VolumeFractionsPath);
  auto& nxVolumeFractionsArrayRef = dataStructure.getDataRefAs<Float32ArrayType>(k_VolumeFractionsPathNX);
  scope.requireExpectedStore(nxVolumeFractionsArrayRef);

  for(usize index = 0; index < d3dVolumeFractionsArrayRef.getSize(); index++)
  {
    float32 result = fabsf(d3dVolumeFractionsArrayRef[index] - nxVolumeFractionsArrayRef[index]);
    REQUIRE(result < unit_test::k_Epsilon);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeVolumeFractionsFilter: InValid filter execution", "[SimplnxCore::ComputeVolumeFractionsFilter]")
{
  unit_test::LoadPlugins();

  // Configure the filter arguments.
  ComputeVolumeFractionsFilter filter;
  Arguments args;

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_volume_fraction_feature_count.dream3d.tar.gz", "6_6_volume_fraction_feature_count.dream3d");

  DataStructure dataStructure = unit_test::LoadDataStructure(k_BaseDataFilePath);

  args.insertOrAssign(ComputeVolumeFractionsFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(k_IncorrectCellPhasesPath));
  args.insertOrAssign(ComputeVolumeFractionsFilter::k_CellEnsembleAttributeMatrixPath_Key, std::make_any<DataPath>(constants::k_CellEnsembleAttributeMatrixPath));
  args.insertOrAssign(ComputeVolumeFractionsFilter::k_VolFractionsArrayName_Key, std::make_any<std::string>(k_VolumeFractionsNX));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  auto& d3dVolumeFractionsArrayRef = dataStructure.getDataRefAs<Float32ArrayType>(k_VolumeFractionsPath);
  auto& nxVolumeFractionsArrayRef = dataStructure.getDataRefAs<Float32ArrayType>(k_VolumeFractionsPathNX);

  for(usize index = 0; index < d3dVolumeFractionsArrayRef.getSize(); index++)
  {
    float32 result = fabsf(d3dVolumeFractionsArrayRef[index] - nxVolumeFractionsArrayRef[index]);
    REQUIRE(result > unit_test::k_Epsilon);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeVolumeFractionsFilter: SIMPL Backwards Compatibility", "[SimplnxCore][ComputeVolumeFractionsFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ComputeVolumeFractionsFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ComputeVolumeFractionsFilter>::uuid);
  CHECK(args.value<DataPath>(ComputeVolumeFractionsFilter::k_CellPhasesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeVolumeFractionsFilter::k_CellEnsembleAttributeMatrixPath_Key) == DataPath({"DataContainer", "CellData"}));
  CHECK(args.value<std::string>(ComputeVolumeFractionsFilter::k_VolFractionsArrayName_Key) == "TestArray");
}

TEST_CASE("SimplnxCore::ComputeVolumeFractionsFilter: Cell Phase range", "[SimplnxCore][ComputeVolumeFractionsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // Four cells and an Ensemble Attribute Matrix with three tuples, so the valid Cell Phases are 0, 1 and 2.
  const DataPath geomPath({"Geometry"});
  const DataPath cellPhasesPath = geomPath.createChildPath("Cell Data").createChildPath("Phases");
  const DataPath ensemblePath = geomPath.createChildPath("Ensemble Data");

  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Geometry");
  imageGeomPtr->setDimensions({4, 1, 1});
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, "Cell Data", TupleShapeType(ShapeType{1, 1, 4}), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellDataPtr);
  REQUIRE(AttributeMatrix::Create(dataStructure, "Ensemble Data", TupleShapeType(ShapeType{3}), imageGeomPtr->getId()) != nullptr);
  auto* cellPhasesPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "Phases", {1, 1, 4}, {1}, cellDataPtr->getId());

  ComputeVolumeFractionsFilter filter;
  Arguments args;
  args.insertOrAssign(ComputeVolumeFractionsFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(cellPhasesPath));
  args.insertOrAssign(ComputeVolumeFractionsFilter::k_CellEnsembleAttributeMatrixPath_Key, std::make_any<DataPath>(ensemblePath));
  args.insertOrAssign(ComputeVolumeFractionsFilter::k_VolFractionsArrayName_Key, std::make_any<std::string>(k_VolumeFractions));

  std::array<int32, 4> cellPhases = {1, 1, 2, 1};
  int32 expectedCode = 0;
  SECTION("Every Cell Phase is an Ensemble tuple")
  {
  }
  SECTION("A Cell Phase equal to the Ensemble tuple count")
  {
    cellPhases[3] = 3;
    expectedCode = -5351;
  }
  SECTION("A negative Cell Phase")
  {
    cellPhases[0] = -1;
    expectedCode = -5355;
  }
  for(usize i = 0; i < cellPhases.size(); i++)
  {
    (*cellPhasesPtr)[i] = cellPhases[i];
  }

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  if(expectedCode != 0)
  {
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors().front().code == expectedCode);
    return;
  }
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // Three of the four cells have phase 1 and one has phase 2.
  const auto& volumeFractions = dataStructure.getDataRefAs<Float32ArrayType>(ensemblePath.createChildPath(k_VolumeFractions));
  REQUIRE(RequireTupleCount(volumeFractions.getNumberOfTuples()) == 3);
  CHECK(volumeFractions[0] == 0.0F);
  CHECK(volumeFractions[1] == 0.75F);
  CHECK(volumeFractions[2] == 0.25F);
}
