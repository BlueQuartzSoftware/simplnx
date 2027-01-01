#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include <catch2/catch.hpp>
#include <filesystem>
#include <fstream>

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/UnitTest/PendingDataStore.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include "SimplnxCore/Filters/Algorithms/ComputeBiasedFeatures.hpp"
#include "SimplnxCore/Filters/ComputeBiasedFeaturesFilter.hpp"

using namespace nx::core;
namespace fs = std::filesystem;

namespace
{
const std::string k_ComputedBiasedFeaturesName = "ComputedBiasedFeatures";
const std::string k_ExemplarBiasedFeaturesName = "BiasedFeatures";
const DataPath k_GeometryPath({constants::k_SmallIN100});
const DataPath k_Geometry2DPath({constants::k_SmallIN1002});
const DataPath k_CentroidsPath({constants::k_SmallIN100, constants::k_GrainDataWithSpaces, constants::k_Centroids});
const DataPath k_SurfaceFeaturesPath({constants::k_SmallIN100, constants::k_GrainDataWithSpaces, constants::k_SurfaceFeatures});
const DataPath k_PhasesPath({constants::k_SmallIN100, constants::k_GrainDataWithSpaces, constants::k_Phases});
const DataPath k_Centroids2DPath({constants::k_SmallIN1002, constants::k_GrainDataWithSpaces, constants::k_Centroids});
const DataPath k_SurfaceFeatures2DPath({constants::k_SmallIN1002, constants::k_GrainDataWithSpaces, constants::k_SurfaceFeatures});
const DataPath k_Phases2DPath({constants::k_SmallIN1002, constants::k_GrainDataWithSpaces, constants::k_Phases});
const DataPath k_ExemplarBiasedFeaturesPath({constants::k_SmallIN100, constants::k_GrainDataWithSpaces, k_ExemplarBiasedFeaturesName});
const DataPath k_ComputedBiasedFeaturesPath({constants::k_SmallIN100, constants::k_GrainDataWithSpaces, k_ComputedBiasedFeaturesName});
const DataPath k_ExemplarBiasedFeatures2DPath({constants::k_SmallIN1002, constants::k_GrainDataWithSpaces, k_ExemplarBiasedFeaturesName});
const DataPath k_ComputedBiasedFeatures2DPath({constants::k_SmallIN1002, constants::k_GrainDataWithSpaces, k_ComputedBiasedFeaturesName});
const DataPath k_WrongSurfaceFeaturePath({constants::k_SmallIN100, constants::k_EbsdScanData, constants::k_FeatureIds});
} // namespace

TEST_CASE("SimplnxCore::ComputeBiasedFeatures: unresolved centroids leave prior values intact", "[SimplnxCore][ComputeBiasedFeaturesFilter][TupleShape]")
{
  const usize layers = GENERATE(as<usize>{}, 1, 2);
  DataStructure data;
  auto* gridPtr = ImageGeom::Create(data, "Image");
  REQUIRE(gridPtr != nullptr);
  gridPtr->setDimensions({2, 2, layers});
  REQUIRE(Float32ArrayType::Create(data, "Points", std::make_shared<unit_test::PendingDataStore<float32>>(3)) != nullptr);
  REQUIRE(BoolArrayType::CreateWithStore<DataStore<bool>>(data, "Surface", {2}, {1}) != nullptr);
  auto* outputPtr = BoolArrayType::CreateWithStore<DataStore<bool>>(data, "Biased", {2}, {1});
  REQUIRE(outputPtr != nullptr);
  outputPtr->fill(true);
  ComputeBiasedFeaturesInputValues inputs;
  inputs.image_geometry_path = DataPath({"Image"});
  inputs.centroids_array_path = DataPath({"Points"});
  inputs.surface_features_array_path = DataPath({"Surface"});
  inputs.biased_features_array_name = DataPath({"Biased"});
  const auto result = ComputeBiasedFeatures(data, {}, false, &inputs)();
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == 1);
  CHECK(result.errors().front().code == TupleShapeType::k_UnresolvedCount);
  CHECK(result.errors().front().message.find("Points") != std::string::npos);
  CHECK((*outputPtr)[0]);
  CHECK((*outputPtr)[1]);
}

TEST_CASE("SimplnxCore::ComputeBiasedFeaturesFilter: Valid filter execution", "[ComputeBiasedFeaturesFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_find_biased_features.tar.gz", "6_6_find_biased_features.dream3d");

  // Read Exemplar DREAM3D File Filter
  auto exemplarFilePath = fs::path(fmt::format("{}/6_6_find_biased_features.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(exemplarFilePath);

  // Instantiate the filter, a DataStructure object and an Arguments Object
  ComputeBiasedFeaturesFilter filter;
  Arguments args;

  args.insertOrAssign(ComputeBiasedFeaturesFilter::k_CalcByPhase_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeBiasedFeaturesFilter::k_BiasedFeaturesArrayName_Key, std::make_any<std::string>(k_ComputedBiasedFeaturesName));

  SECTION("3D")
  {
    args.insertOrAssign(ComputeBiasedFeaturesFilter::k_GeometryPath_Key, std::make_any<DataPath>(k_GeometryPath));
    args.insertOrAssign(ComputeBiasedFeaturesFilter::k_CentroidsArrayPath_Key, std::make_any<DataPath>(k_CentroidsPath));
    args.insertOrAssign(ComputeBiasedFeaturesFilter::k_SurfaceFeaturesArrayPath_Key, std::make_any<DataPath>(k_SurfaceFeaturesPath));
    args.insertOrAssign(ComputeBiasedFeaturesFilter::k_PhasesArrayPath_Key, std::make_any<DataPath>(k_PhasesPath));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

    unit_test::CompareArrays<bool>(dataStructure, k_ExemplarBiasedFeaturesPath, k_ComputedBiasedFeaturesPath);
  }
  SECTION("2D")
  {
    args.insertOrAssign(ComputeBiasedFeaturesFilter::k_GeometryPath_Key, std::make_any<DataPath>(k_Geometry2DPath));
    args.insertOrAssign(ComputeBiasedFeaturesFilter::k_CentroidsArrayPath_Key, std::make_any<DataPath>(k_Centroids2DPath));
    args.insertOrAssign(ComputeBiasedFeaturesFilter::k_SurfaceFeaturesArrayPath_Key, std::make_any<DataPath>(k_SurfaceFeatures2DPath));
    args.insertOrAssign(ComputeBiasedFeaturesFilter::k_PhasesArrayPath_Key, std::make_any<DataPath>(k_Phases2DPath));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

    unit_test::CompareArrays<bool>(dataStructure, k_ExemplarBiasedFeatures2DPath, k_ComputedBiasedFeatures2DPath);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeBiasedFeaturesFilter: Invalid filter execution", "[ComputeBiasedFeaturesFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_find_biased_features.tar.gz", "6_6_find_biased_features.dream3d");

  // Read Exemplar DREAM3D File Filter
  auto exemplarFilePath = fs::path(fmt::format("{}/6_6_find_biased_features.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(exemplarFilePath);

  // Instantiate the filter, a DataStructure object and an Arguments Object
  ComputeBiasedFeaturesFilter filter;
  Arguments args;

  // Create default Parameters for the filter.
  args.insertOrAssign(ComputeBiasedFeaturesFilter::k_CalcByPhase_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeBiasedFeaturesFilter::k_GeometryPath_Key, std::make_any<DataPath>(k_GeometryPath));
  args.insertOrAssign(ComputeBiasedFeaturesFilter::k_CentroidsArrayPath_Key, std::make_any<DataPath>(k_CentroidsPath));
  args.insertOrAssign(ComputeBiasedFeaturesFilter::k_SurfaceFeaturesArrayPath_Key, std::make_any<DataPath>(k_WrongSurfaceFeaturePath));
  args.insertOrAssign(ComputeBiasedFeaturesFilter::k_PhasesArrayPath_Key, std::make_any<DataPath>(k_PhasesPath));
  args.insertOrAssign(ComputeBiasedFeaturesFilter::k_BiasedFeaturesArrayName_Key, std::make_any<std::string>(k_ComputedBiasedFeaturesName));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result)

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeBiasedFeaturesFilter: SIMPL Backwards Compatibility", "[SimplnxCore][ComputeBiasedFeaturesFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ComputeBiasedFeaturesFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ComputeBiasedFeaturesFilter>::uuid);
  CHECK(args.value<bool>(ComputeBiasedFeaturesFilter::k_CalcByPhase_Key) == true);
  CHECK(args.value<DataPath>(ComputeBiasedFeaturesFilter::k_GeometryPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<DataPath>(ComputeBiasedFeaturesFilter::k_CentroidsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeBiasedFeaturesFilter::k_SurfaceFeaturesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeBiasedFeaturesFilter::k_PhasesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<std::string>(ComputeBiasedFeaturesFilter::k_BiasedFeaturesArrayName_Key) == "TestName");
}

namespace
{
void CheckPlanarBias(usize plane, bool spacingFixture)
{
  const std::array<std::array<usize, 2>, 3> activeAxes = {{{0, 1}, {1, 2}, {0, 2}}};
  const auto axes = activeAxes[plane];
  SizeVec3Type dims = {1, 1, 1};
  dims[axes[0]] = 2;
  dims[axes[1]] = 3;
  FloatVec3Type spacing = {8, 8, 8};
  FloatVec3Type origin = {0, 0, 0};
  std::array<float32, 3> centroid = {4, 4, 4};
  if(spacingFixture)
  {
    spacing = {2, 4, 8};
    const std::array<FloatVec3Type, 3> origins = {FloatVec3Type{18, 10, 16}, FloatVec3Type{19, 14, 0}, FloatVec3Type{18, 18, 0}};
    origin = origins[plane];
    centroid = {20, 20, 20};
  }
  else
  {
    spacing[axes[0]] = 2;
    spacing[axes[1]] = 4;
    origin[axes[0]] = 10;
    origin[axes[1]] = 20;
    centroid[axes[0]] = 12;
    centroid[axes[1]] = 22;
  }
  DataStructure dataStructure;
  const DataPath geomPath({"Planar"});
  const DataPath featurePath = geomPath.createChildPath("Features");
  auto* geomPtr = ImageGeom::Create(dataStructure, "Planar");
  geomPtr->setDimensions(dims);
  REQUIRE(geomPtr->setSpacing(spacing).valid());
  REQUIRE(geomPtr->setOrigin(origin).valid());
  auto* featuresPtr = AttributeMatrix::Create(dataStructure, "Features", TupleShapeType({2}), geomPtr->getId());
  auto* centroidsPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "Centroids", {2}, {3}, featuresPtr->getId());
  auto* surfacePtr = BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, "Surface", {2}, {1}, featuresPtr->getId());
  auto* phasesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Phases", {2}, {1}, featuresPtr->getId());
  surfacePtr->fill(false);
  phasesPtr->fill(1);
  centroidsPtr->fill(0);
  for(usize axis = 0; axis < 3; axis++)
  {
    (*centroidsPtr)[3 + axis] = centroid[axis];
  }
  ComputeBiasedFeaturesFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeBiasedFeaturesFilter::k_CalcByPhase_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeBiasedFeaturesFilter::k_GeometryPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(ComputeBiasedFeaturesFilter::k_CentroidsArrayPath_Key, std::make_any<DataPath>(featurePath.createChildPath("Centroids")));
  args.insertOrAssign(ComputeBiasedFeaturesFilter::k_SurfaceFeaturesArrayPath_Key, std::make_any<DataPath>(featurePath.createChildPath("Surface")));
  args.insertOrAssign(ComputeBiasedFeaturesFilter::k_PhasesArrayPath_Key, std::make_any<DataPath>(featurePath.createChildPath("Phases")));
  args.insertOrAssign(ComputeBiasedFeaturesFilter::k_BiasedFeaturesArrayName_Key, std::make_any<std::string>("Biased"));
  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto* biasedPtr = dataStructure.getDataAs<BoolArrayType>(featurePath.createChildPath("Biased"));
  REQUIRE(biasedPtr != nullptr);
  // Active-axis bounds are [10,14] x [20,32]; (12,22) is strictly inside.
  // Spacing fixtures: XY [18,22] x [10,22], YZ [14,22] x [0,24], XZ [18,22] x [0,24].
  // The centroid (20,20) is strictly inside each spacing fixture. No surface feature shrinks the bounds.
  CHECK_FALSE((*biasedPtr)[1]);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace

TEST_CASE("SimplnxCore::ComputeBiasedFeaturesFilter: Planar bias classification uses active centroid axes", "[SimplnxCore][ComputeBiasedFeaturesFilter]")
{
  const usize plane = GENERATE(0, 1, 2);
  CAPTURE(plane);
  CheckPlanarBias(plane, false);
}

TEST_CASE("SimplnxCore::ComputeBiasedFeaturesFilter: Planar bias bounds use active spacing", "[SimplnxCore][ComputeBiasedFeaturesFilter]")
{
  const usize plane = GENERATE(0, 1, 2);
  CAPTURE(plane);
  CheckPlanarBias(plane, true);
}
