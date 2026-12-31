#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include <catch2/catch.hpp>
#include <filesystem>
#include <fstream>

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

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
  auto* featuresPtr = AttributeMatrix::Create(dataStructure, "Features", {2}, geomPtr->getId());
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

TEST_CASE("SimplnxCore::ComputeBiasedFeaturesFilter: Planar bias is computed for each phase", "[SimplnxCore][ComputeBiasedFeaturesFilter]")
{
  constexpr std::array<std::array<usize, 3>, 3> k_Axes = {{{0, 1, 2}, {1, 2, 0}, {0, 2, 1}}}; // first in-plane, second in-plane, flat
  const auto axes = k_Axes[GENERATE(usize{0}, usize{1}, usize{2})];
  const bool byPhase = GENERATE(false, true);
  CAPTURE(axes[2], byPhase);

  constexpr usize k_NumTuples = 7;
  DataStructure dataStructure;
  auto* geomPtr = ImageGeom::Create(dataStructure, "Planar");
  REQUIRE(geomPtr != nullptr);
  SizeVec3Type dims = {10, 10, 10};
  dims[axes[2]] = 1;
  geomPtr->setDimensions(dims);
  auto* featuresPtr = AttributeMatrix::Create(dataStructure, "Features", {k_NumTuples}, geomPtr->getId());
  REQUIRE(featuresPtr != nullptr);
  auto* centroidsPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "Centroids", {k_NumTuples}, {3}, featuresPtr->getId());
  auto* surfacePtr = BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, "Surface", {k_NumTuples}, {1}, featuresPtr->getId());
  auto* phasesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Phases", {k_NumTuples}, {1}, featuresPtr->getId());

  // The image covers [0,10] x [0,10]. Surface Feature 1 (phase 1) moves the first minimum to 1.
  // Surface Feature 5 (phase 2) moves the second maximum to 9. A Feature on or outside its bounds is biased.
  constexpr std::array<std::array<float32, 2>, k_NumTuples> k_Centroids = {{{0.0F, 0.0F}, {1.0F, 5.0F}, {0.5F, 5.0F}, {0.8F, 5.0F}, {5.0F, 5.0F}, {5.0F, 9.0F}, {5.0F, 9.5F}}};
  constexpr std::array<int32, k_NumTuples> k_Phases = {0, 1, 2, 1, 2, 2, 1};
  constexpr std::array<bool, k_NumTuples> k_Surface = {false, true, false, false, false, true, false};
  // Together, both moved bounds apply to every Feature. By phase, Feature 2 (phase 2) and Feature 6 (phase 1) lie inside the bounds of their own phase.
  constexpr std::array<bool, k_NumTuples> k_Together = {false, true, true, true, false, true, true};
  constexpr std::array<bool, k_NumTuples> k_ByPhase = {false, true, false, true, false, true, false};
  for(usize i = 0; i < k_NumTuples; i++)
  {
    (*centroidsPtr)[3 * i + axes[0]] = k_Centroids[i][0];
    (*centroidsPtr)[3 * i + axes[1]] = k_Centroids[i][1];
    (*centroidsPtr)[3 * i + axes[2]] = 0.5F;
    (*surfacePtr)[i] = k_Surface[i];
    (*phasesPtr)[i] = k_Phases[i];
  }

  const DataPath featurePath({"Planar", "Features"});
  ComputeBiasedFeaturesFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeBiasedFeaturesFilter::k_CalcByPhase_Key, std::make_any<bool>(byPhase));
  args.insertOrAssign(ComputeBiasedFeaturesFilter::k_GeometryPath_Key, std::make_any<DataPath>(DataPath({"Planar"})));
  args.insertOrAssign(ComputeBiasedFeaturesFilter::k_CentroidsArrayPath_Key, std::make_any<DataPath>(featurePath.createChildPath("Centroids")));
  args.insertOrAssign(ComputeBiasedFeaturesFilter::k_SurfaceFeaturesArrayPath_Key, std::make_any<DataPath>(featurePath.createChildPath("Surface")));
  args.insertOrAssign(ComputeBiasedFeaturesFilter::k_PhasesArrayPath_Key, std::make_any<DataPath>(featurePath.createChildPath("Phases")));
  args.insertOrAssign(ComputeBiasedFeaturesFilter::k_BiasedFeaturesArrayName_Key, std::make_any<std::string>("Biased"));
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto* biasedPtr = dataStructure.getDataAs<BoolArrayType>(featurePath.createChildPath("Biased"));
  REQUIRE(biasedPtr != nullptr);
  for(usize i = 1; i < k_NumTuples; i++)
  {
    CAPTURE(i);
    CHECK((*biasedPtr)[i] == (byPhase ? k_ByPhase[i] : k_Together[i]));
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
