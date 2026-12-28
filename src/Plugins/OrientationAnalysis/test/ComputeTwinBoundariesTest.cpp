#include "OrientationAnalysis/Filters/ComputeTwinBoundariesFilter.hpp"
#include "OrientationAnalysis/OrientationAnalysis_test_dirs.hpp"
#include "simplnx/Common/Constants.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <EbsdLib/Core/EbsdLibConstants.h>

#include <Eigen/Core>
#include <cmath>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;
using namespace nx::core;

namespace twin_boundaries_constants
{
// uint8 mask type
const ChoicesParameter::ValueType k_OutputType = 1ULL; // represents uint8

// Tolerances used for generation
const float32 k_AxisToleranceValue = 1.0f;
const float32 k_AngleToleranceValue = 1.0f;

// Feature Level Data
const DataPath k_AvgQuatsPath({constants::k_SmallIN100, constants::k_GrainDataWithSpaces, constants::k_AvgQuats});
const DataPath k_PhasesPath({constants::k_SmallIN100, constants::k_GrainDataWithSpaces, constants::k_Phases});

// Ensemble Level Data
const DataPath k_CrystalStructuresPath({constants::k_SmallIN100, constants::k_PhaseData, constants::k_CrystalStructures});

// Face Level Data
const StringLiteralType k_TriangleContainerName = "TriangleDataContainer";
const DataPath k_FaceDataPath({k_TriangleContainerName, constants::k_FaceData});
const DataPath k_FaceLabelsPath = k_FaceDataPath.createChildPath(constants::k_FaceLabels);
const DataPath k_FaceNormalsPath = k_FaceDataPath.createChildPath(constants::k_FaceNormals);

// Created Data Names/Paths
const StringLiteralType k_ExemplarBoundariesName = "NX Twin Boundaries";
const StringLiteralType k_ExemplarIncoherenceName = "NX Twin Boundaries Incoherence";

const StringLiteralType k_GeneratedBoundariesName = "Generated Twin Boundaries";
const StringLiteralType k_GeneratedIncoherenceName = "Generated Twin Boundaries Incoherence";

const DataPath k_ExemplarBoundariesPath = k_FaceDataPath.createChildPath(k_ExemplarBoundariesName);
const DataPath k_ExemplarIncoherencePath = k_FaceDataPath.createChildPath(k_ExemplarIncoherenceName);

const DataPath k_GeneratedBoundariesPath = k_FaceDataPath.createChildPath(k_GeneratedBoundariesName);
const DataPath k_GeneratedIncoherencePath = k_FaceDataPath.createChildPath(k_GeneratedIncoherenceName);
} // namespace twin_boundaries_constants

TEST_CASE("OrientationAnalysis::ComputeTwinBoundariesFilter: Face normal tuple counts", "[OrientationAnalysis][ComputeTwinBoundariesFilter][TupleCount]")
{
  using FilterType = ComputeTwinBoundariesFilter;
  const auto [normalCount, findCoherence] = GENERATE(table<usize, bool>({{0, true}, {1, true}, {2, true}, {3, true}, {1, false}}));
  CAPTURE(normalCount, findCoherence);
  DataStructure dataStructure;
  auto* facesPtr = AttributeMatrix::Create(dataStructure, "Faces", TupleShapeType({2}));
  REQUIRE(facesPtr != nullptr);
  unit_test::CreateTestDataArray<int32>(dataStructure, "Labels", {2}, {2}, facesPtr->getId());
  auto* otherPtr = AttributeMatrix::Create(dataStructure, "Other Faces", TupleShapeType({normalCount}));
  REQUIRE(otherPtr != nullptr);
  unit_test::CreateTestDataArray<float64>(dataStructure, "Normals", {normalCount}, {3}, otherPtr->getId());
  unit_test::CreateTestDataArray<float32>(dataStructure, "Quats", {3}, {4});
  unit_test::CreateTestDataArray<int32>(dataStructure, "Phases", {3}, {1});
  unit_test::CreateTestDataArray<uint32>(dataStructure, "Structures", {2}, {1});

  FilterType filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(FilterType::k_FindCoherence_Key, std::make_any<bool>(findCoherence));
  args.insertOrAssign(FilterType::k_FaceLabelsArrayPath_Key, std::make_any<DataPath>(DataPath({"Faces", "Labels"})));
  args.insertOrAssign(FilterType::k_FaceNormalsArrayPath_Key, std::make_any<DataPath>(DataPath({"Other Faces", "Normals"})));
  args.insertOrAssign(FilterType::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"Phases"})));
  args.insertOrAssign(FilterType::k_AvgQuatsArrayPath_Key, std::make_any<DataPath>(DataPath({"Quats"})));
  args.insertOrAssign(FilterType::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"Structures"})));

  const auto result = filter.preflight(dataStructure, args);
  if(findCoherence && normalCount != 2)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    const auto& error = result.output_actions.errors().front();
    CHECK(error.code == -93217);
    CHECK(error.message ==
          fmt::format("**Face Labels** 'Faces/Labels' has 2 tuples and **Face Normals** 'Other Faces/Normals' has {} tuples. Select arrays with the same number of tuples.", normalCount));
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
}

TEST_CASE("OrientationAnalysis::ComputeTwinBoundariesFilter: Baseline Incoherence", "[SimplnxCore][ComputeTwinBoundariesFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "compute_twin_boundaries_test_v2.tar.gz", "compute_twin_boundaries_test");

  // Read the modified Small IN100 Data set
  auto baseDataFilePath = fs::path(fmt::format("{}/compute_twin_boundaries_test/validation/7_0_Compute_Twin_Boundaries_Test.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);

  // Instantiate ComputeTwinBoundariesFilter
  {
    ComputeTwinBoundariesFilter filter;
    Arguments args;

    // Create default Parameters for the filter.
    args.insertOrAssign(ComputeTwinBoundariesFilter::k_AxisTolerance_Key, std::make_any<float32>(twin_boundaries_constants::k_AxisToleranceValue));
    args.insertOrAssign(ComputeTwinBoundariesFilter::k_AngleTolerance_Key, std::make_any<float32>(twin_boundaries_constants::k_AngleToleranceValue));
    args.insertOrAssign(ComputeTwinBoundariesFilter::k_BoundariesArrayType_Key, std::make_any<ChoicesParameter::ValueType>(twin_boundaries_constants::k_OutputType));
    args.insertOrAssign(ComputeTwinBoundariesFilter::k_FindCoherence_Key, std::make_any<bool>(true));

    args.insertOrAssign(ComputeTwinBoundariesFilter::k_FaceLabelsArrayPath_Key, std::make_any<DataPath>(twin_boundaries_constants::k_FaceLabelsPath));
    args.insertOrAssign(ComputeTwinBoundariesFilter::k_FaceNormalsArrayPath_Key, std::make_any<DataPath>(twin_boundaries_constants::k_FaceNormalsPath));

    args.insertOrAssign(ComputeTwinBoundariesFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(twin_boundaries_constants::k_PhasesPath));
    args.insertOrAssign(ComputeTwinBoundariesFilter::k_AvgQuatsArrayPath_Key, std::make_any<DataPath>(twin_boundaries_constants::k_AvgQuatsPath));

    args.insertOrAssign(ComputeTwinBoundariesFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(twin_boundaries_constants::k_CrystalStructuresPath));

    args.insertOrAssign(ComputeTwinBoundariesFilter::k_TwinBoundariesName_Key, std::make_any<std::string>(twin_boundaries_constants::k_GeneratedBoundariesName));
    args.insertOrAssign(ComputeTwinBoundariesFilter::k_TwinBoundariesIncoherenceName_Key, std::make_any<std::string>(twin_boundaries_constants::k_GeneratedIncoherenceName));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
  }

  // Compare the output arrays with those precalculated from the file
  {
    unit_test::CompareArrays<float32>(dataStructure, twin_boundaries_constants::k_ExemplarIncoherencePath, twin_boundaries_constants::k_GeneratedIncoherencePath);
    unit_test::CompareArrays<uint8>(dataStructure, twin_boundaries_constants::k_ExemplarBoundariesPath, twin_boundaries_constants::k_GeneratedBoundariesPath);
  }

// Write the DataStructure out to the file system
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/compute_twin_boundaries/base_incoherence.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ComputeTwinBoundariesFilter: No Incoherence", "[SimplnxCore][ComputeTwinBoundariesFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "compute_twin_boundaries_test_v2.tar.gz", "compute_twin_boundaries_test");

  // Read the modified Small IN100 Data set
  auto baseDataFilePath = fs::path(fmt::format("{}/compute_twin_boundaries_test/validation/7_0_Compute_Twin_Boundaries_Test.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);

  // Instantiate ComputeTwinBoundariesFilter
  {
    ComputeTwinBoundariesFilter filter;
    Arguments args;

    // Create default Parameters for the filter.
    args.insertOrAssign(ComputeTwinBoundariesFilter::k_AxisTolerance_Key, std::make_any<float32>(twin_boundaries_constants::k_AxisToleranceValue));
    args.insertOrAssign(ComputeTwinBoundariesFilter::k_AngleTolerance_Key, std::make_any<float32>(twin_boundaries_constants::k_AngleToleranceValue));
    args.insertOrAssign(ComputeTwinBoundariesFilter::k_BoundariesArrayType_Key, std::make_any<ChoicesParameter::ValueType>(twin_boundaries_constants::k_OutputType));
    args.insertOrAssign(ComputeTwinBoundariesFilter::k_FindCoherence_Key, std::make_any<bool>(false));

    args.insertOrAssign(ComputeTwinBoundariesFilter::k_FaceLabelsArrayPath_Key, std::make_any<DataPath>(twin_boundaries_constants::k_FaceLabelsPath));

    args.insertOrAssign(ComputeTwinBoundariesFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(twin_boundaries_constants::k_PhasesPath));
    args.insertOrAssign(ComputeTwinBoundariesFilter::k_AvgQuatsArrayPath_Key, std::make_any<DataPath>(twin_boundaries_constants::k_AvgQuatsPath));

    args.insertOrAssign(ComputeTwinBoundariesFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(twin_boundaries_constants::k_CrystalStructuresPath));

    args.insertOrAssign(ComputeTwinBoundariesFilter::k_TwinBoundariesName_Key, std::make_any<std::string>(twin_boundaries_constants::k_GeneratedBoundariesName));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
  }

  // Compare the output arrays with those precalculated from the file
  {
    // The exemplar algorithm skips invalid values. This algorithm lacks prior face-normal knowledge, so the test simulates that behavior here.
    auto& faceNormals = dataStructure.getDataRefAs<Float64ArrayType>(twin_boundaries_constants::k_FaceNormalsPath);
    auto& exemplarBoundaries = dataStructure.getDataRefAs<UInt8ArrayType>(twin_boundaries_constants::k_ExemplarBoundariesPath);
    auto& generatedBoundaries = dataStructure.getDataRefAs<UInt8ArrayType>(twin_boundaries_constants::k_GeneratedBoundariesPath);
    for(usize i = 0; i < RequireTupleCount(faceNormals.getNumberOfTuples()); i++)
    {
      const Eigen::Vector3d normals{faceNormals[3 * i], faceNormals[(3 * i) + 1], faceNormals[(3 * i) + 2]};

      if(normals.hasNaN())
      {
        continue;
      }

      REQUIRE(exemplarBoundaries[i] == generatedBoundaries[i]);
    }
  }

// Write the DataStructure out to the file system
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/compute_twin_boundaries/no_incoherence.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ComputeTwinBoundariesFilter: Phase Index Bounds", "[OrientationAnalysis][ComputeTwinBoundariesFilter]")
{
  unit_test::LoadPlugins();
  const bool findCoherence = GENERATE(false, true);
  CAPTURE(findCoherence);
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);
  const unit_test::TestFileSentinel testDataSentinel(unit_test::k_TestFilesDir, "compute_twin_boundaries_test_v2.tar.gz", "compute_twin_boundaries_test");
  const fs::path inputFile = fs::path(unit_test::k_TestFilesDir.view()) / "compute_twin_boundaries_test" / "validation" / "7_0_Compute_Twin_Boundaries_Test.dream3d";
  DataStructure dataStructure = unit_test::LoadDataStructure(inputFile);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(twin_boundaries_constants::k_PhasesPath));
  auto& featurePhasesArrayRef = dataStructure.getDataRefAs<Int32ArrayType>(twin_boundaries_constants::k_PhasesPath);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt32ArrayType>(twin_boundaries_constants::k_CrystalStructuresPath));
  const auto& crystalStructuresArrayRef = dataStructure.getDataRefAs<UInt32ArrayType>(twin_boundaries_constants::k_CrystalStructuresPath);
  auto& featurePhasesStoreRef = featurePhasesArrayRef.getDataStoreRef();

  ComputeTwinBoundariesFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_AxisTolerance_Key, std::make_any<float32>(twin_boundaries_constants::k_AxisToleranceValue));
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_AngleTolerance_Key, std::make_any<float32>(twin_boundaries_constants::k_AngleToleranceValue));
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_BoundariesArrayType_Key, std::make_any<ChoicesParameter::ValueType>(twin_boundaries_constants::k_OutputType));
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_FindCoherence_Key, std::make_any<bool>(findCoherence));
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_FaceLabelsArrayPath_Key, std::make_any<DataPath>(twin_boundaries_constants::k_FaceLabelsPath));
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_FaceNormalsArrayPath_Key, std::make_any<DataPath>(twin_boundaries_constants::k_FaceNormalsPath));
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(twin_boundaries_constants::k_PhasesPath));
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_AvgQuatsArrayPath_Key, std::make_any<DataPath>(twin_boundaries_constants::k_AvgQuatsPath));
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(twin_boundaries_constants::k_CrystalStructuresPath));
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_TwinBoundariesName_Key, std::make_any<std::string>("Bounds Twin Boundaries"));
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_TwinBoundariesIncoherenceName_Key, std::make_any<std::string>("Bounds Incoherence"));

  SECTION("Participating Phase returns an error")
  {
    for(usize featureIdx = 1; featureIdx < RequireTupleCount(featurePhasesStoreRef.getNumberOfTuples()); featureIdx++)
    {
      featurePhasesStoreRef[featureIdx] = static_cast<int32>(RequireTupleCount(crystalStructuresArrayRef.getNumberOfTuples()));
    }
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -93215);
  }

  SECTION("Face Label equal to the Feature tuple count returns an error")
  {
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(twin_boundaries_constants::k_FaceLabelsPath));
    dataStructure.getDataRefAs<Int32ArrayType>(twin_boundaries_constants::k_FaceLabelsPath).getDataStoreRef()[1] = static_cast<int32>(RequireTupleCount(featurePhasesStoreRef.getNumberOfTuples()));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -5351);
  }

  SECTION("Feature-level arrays with different tuple counts fail preflight")
  {
    REQUIRE(unit_test::CreateTestDataArray<float32>(dataStructure, "ShortAvgQuats", {RequireTupleCount(featurePhasesStoreRef.getNumberOfTuples()) - 1}, {4}) != nullptr);
    args.insertOrAssign(ComputeTwinBoundariesFilter::k_AvgQuatsArrayPath_Key, std::make_any<DataPath>(DataPath({"ShortAvgQuats"})));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors()[0].code == -93216);
  }
}

TEST_CASE("OrientationAnalysis::ComputeTwinBoundariesFilter: NaN Warning Check", "[SimplnxCore][ComputeTwinBoundariesFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "compute_twin_boundaries_test_v2.tar.gz", "compute_twin_boundaries_test");

  // Read the modified Small IN100 Data set
  auto baseDataFilePath = fs::path(fmt::format("{}/compute_twin_boundaries_test/validation/7_0_Compute_Twin_Boundaries_Test.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);

  // Instantiate ComputeTwinBoundariesFilter
  {
    ComputeTwinBoundariesFilter filter;
    Arguments args;

    // Create default Parameters for the filter.
    args.insertOrAssign(ComputeTwinBoundariesFilter::k_AxisTolerance_Key, std::make_any<float32>(twin_boundaries_constants::k_AxisToleranceValue));
    args.insertOrAssign(ComputeTwinBoundariesFilter::k_AngleTolerance_Key, std::make_any<float32>(twin_boundaries_constants::k_AngleToleranceValue));
    args.insertOrAssign(ComputeTwinBoundariesFilter::k_FindCoherence_Key, std::make_any<bool>(true));

    args.insertOrAssign(ComputeTwinBoundariesFilter::k_FaceLabelsArrayPath_Key, std::make_any<DataPath>(twin_boundaries_constants::k_FaceLabelsPath));
    args.insertOrAssign(ComputeTwinBoundariesFilter::k_FaceNormalsArrayPath_Key, std::make_any<DataPath>(twin_boundaries_constants::k_FaceNormalsPath));

    args.insertOrAssign(ComputeTwinBoundariesFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(twin_boundaries_constants::k_PhasesPath));
    args.insertOrAssign(ComputeTwinBoundariesFilter::k_AvgQuatsArrayPath_Key, std::make_any<DataPath>(twin_boundaries_constants::k_AvgQuatsPath));

    args.insertOrAssign(ComputeTwinBoundariesFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(twin_boundaries_constants::k_CrystalStructuresPath));

    args.insertOrAssign(ComputeTwinBoundariesFilter::k_TwinBoundariesName_Key, std::make_any<std::string>(twin_boundaries_constants::k_GeneratedBoundariesName));
    args.insertOrAssign(ComputeTwinBoundariesFilter::k_TwinBoundariesIncoherenceName_Key, std::make_any<std::string>(twin_boundaries_constants::k_GeneratedIncoherenceName));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

    REQUIRE(!executeResult.result.warnings().empty());

    bool found = false;
    for(const auto& warning : executeResult.result.warnings())
    {
      if(warning.code == -93213)
      {
        found = true;
      }
    }

    REQUIRE(found);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ComputeTwinBoundariesFilter: SIMPL Backwards Compatibility", "[OrientationAnalysis][ComputeTwinBoundariesFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ComputeTwinBoundariesFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ComputeTwinBoundariesFilter>::uuid);
  CHECK(args.value<bool>(ComputeTwinBoundariesFilter::k_FindCoherence_Key) == true);
  CHECK(args.value<float32>(ComputeTwinBoundariesFilter::k_AxisTolerance_Key) == 2.5f);
  CHECK(args.value<float32>(ComputeTwinBoundariesFilter::k_AngleTolerance_Key) == 2.5f);
  CHECK(args.value<DataPath>(ComputeTwinBoundariesFilter::k_FaceLabelsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeTwinBoundariesFilter::k_FaceNormalsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeTwinBoundariesFilter::k_AvgQuatsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeTwinBoundariesFilter::k_FeaturePhasesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeTwinBoundariesFilter::k_CrystalStructuresArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<std::string>(ComputeTwinBoundariesFilter::k_TwinBoundariesName_Key) == "TestName");
  CHECK(args.value<std::string>(ComputeTwinBoundariesFilter::k_TwinBoundariesIncoherenceName_Key) == "TestName");
}

TEST_CASE("OrientationAnalysis::ComputeTwinBoundariesFilter: Exact Sigma 3 Twin With Parallel Normal", "[OrientationAnalysis][ComputeTwinBoundariesFilter]")
{
  // Feature 1 has the identity orientation. Feature 2 is rotated 60 degrees about [111], the Sigma 3 twin.
  // Every face normal is a positive multiple of [111], so every face is a coherent twin: twin flag 1 and
  // incoherence 0 (hand calculation). For some lengths the cosine between the twin axis and the normal rounds to
  // 1 + 1 ulp; acos() of that value is NaN unless the cosine is clamped.
  constexpr usize k_NumFaces = 4000;

  DataStructure dataStructure;
  auto* faceLabelsPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "FaceLabels", {k_NumFaces}, {2});
  auto* faceNormalsPtr = unit_test::CreateTestDataArray<float64>(dataStructure, "FaceNormals", {k_NumFaces}, {3});
  for(usize faceIdx = 0; faceIdx < k_NumFaces; faceIdx++)
  {
    (*faceLabelsPtr)[2 * faceIdx] = 1;
    (*faceLabelsPtr)[2 * faceIdx + 1] = 2;
    const float64 length = 0.01 + 0.0137 * static_cast<float64>(faceIdx);
    for(usize comp = 0; comp < 3; comp++)
    {
      (*faceNormalsPtr)[3 * faceIdx + comp] = length;
    }
  }
  const float32 halfAngleSin = static_cast<float32>(0.5 / std::numbers::sqrt3);
  const float32 halfAngleCos = static_cast<float32>(std::numbers::sqrt3 / 2.0);
  auto* avgQuatsPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "AvgQuats", {3}, {4});
  avgQuatsPtr->fill(0.0F);
  (*avgQuatsPtr)[7] = 1.0F; // Feature 1: identity, stored as (x, y, z, w)
  (*avgQuatsPtr)[8] = halfAngleSin;
  (*avgQuatsPtr)[9] = halfAngleSin;
  (*avgQuatsPtr)[10] = halfAngleSin;
  (*avgQuatsPtr)[11] = halfAngleCos;
  auto* phasesPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "Phases", {3}, {1});
  (*phasesPtr)[0] = 0;
  (*phasesPtr)[1] = 1;
  (*phasesPtr)[2] = 1;
  auto* crystalStructuresPtr = unit_test::CreateTestDataArray<uint32>(dataStructure, "CrystalStructures", {2}, {1});
  (*crystalStructuresPtr)[0] = ebsdlib::CrystalStructure::UnknownCrystalStructure;
  (*crystalStructuresPtr)[1] = ebsdlib::CrystalStructure::Cubic_High;

  ComputeTwinBoundariesFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_AxisTolerance_Key, std::make_any<float32>(1.0F));
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_AngleTolerance_Key, std::make_any<float32>(1.0F));
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_BoundariesArrayType_Key, std::make_any<ChoicesParameter::ValueType>(twin_boundaries_constants::k_OutputType));
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_FindCoherence_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_FaceLabelsArrayPath_Key, std::make_any<DataPath>(DataPath({"FaceLabels"})));
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_FaceNormalsArrayPath_Key, std::make_any<DataPath>(DataPath({"FaceNormals"})));
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"Phases"})));
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_AvgQuatsArrayPath_Key, std::make_any<DataPath>(DataPath({"AvgQuats"})));
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"CrystalStructures"})));
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_TwinBoundariesName_Key, std::make_any<std::string>("Twin Boundaries"));
  args.insertOrAssign(ComputeTwinBoundariesFilter::k_TwinBoundariesIncoherenceName_Key, std::make_any<std::string>("Incoherence"));

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto& twinBoundaries = dataStructure.getDataRefAs<UInt8ArrayType>(DataPath({"Twin Boundaries"}));
  const auto& incoherence = dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Incoherence"}));
  std::vector<usize> missedFaces;
  for(usize faceIdx = 0; faceIdx < k_NumFaces; faceIdx++)
  {
    if(twinBoundaries[faceIdx] != 1 || std::isnan(incoherence[faceIdx]) || incoherence[faceIdx] < 0.0F || incoherence[faceIdx] >= 0.01F)
    {
      missedFaces.push_back(faceIdx);
    }
  }
  CAPTURE(missedFaces);
  CHECK(missedFaces.empty());
}
