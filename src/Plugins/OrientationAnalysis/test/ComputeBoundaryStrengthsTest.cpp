#include <array>
#include <bit>
#include <catch2/catch.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <utility>

#include <EbsdLib/Core/EbsdLibConstants.h>

#include "simplnx/Parameters/VectorParameter.hpp"

#include "OrientationAnalysis/Filters/ComputeBoundaryStrengthsFilter.hpp"
#include "OrientationAnalysis/OrientationAnalysis_test_dirs.hpp"

#include "simplnx/Core/Application.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

using namespace nx::core;
using namespace nx::core::unit_test;
namespace fs = std::filesystem;

namespace
{

const std::string k_F1s = "F1List_COMPUTED";
const std::string k_F1spts = "F1sptList_COMPUTED";
const std::string k_F7s = "F7List_COMPUTED";
const std::string k_MPrimes = "mPrimeList_COMPUTED";

const std::array<std::string, 4> k_BoundaryMetricOutputNames = {"mPrime", "F1", "F1spt", "F7"};
const std::array<uint32, 3> k_SymmetryCrystalStructures = {ebsdlib::CrystalStructure::UnknownCrystalStructure, ebsdlib::CrystalStructure::Hexagonal_High, ebsdlib::CrystalStructure::Cubic_High};
using BoundaryMetricsType = std::array<std::array<float32, 2>, 4>;

void CreateBoundaryStrengthInputs(DataStructure& dataStructure, int32 phase, const std::array<uint32, 3>& crystalStructures, usize numFaces = 1, const std::array<int32, 2>& faceLabels = {1, 2})
{
  const DataPath labelsPath({"FaceLabels"});
  auto labelsStore = data_store_utilities::CreateDataStore<int32>(dataStructure, labelsPath, {numFaces}, {2});
  REQUIRE(labelsStore != nullptr);
  auto* labelsArrayPtr = Int32ArrayType::Create(dataStructure, "FaceLabels", labelsStore);
  REQUIRE(labelsArrayPtr != nullptr);
  for(usize faceIdx = 0; faceIdx < numFaces; faceIdx++)
  {
    (*labelsArrayPtr)[2 * faceIdx] = faceLabels[0];
    (*labelsArrayPtr)[2 * faceIdx + 1] = faceLabels[1];
  }

  auto quatsStore = data_store_utilities::CreateDataStore<float32>(dataStructure, DataPath({"AvgQuats"}), {3}, {4});
  REQUIRE(quatsStore != nullptr);
  auto* quatsArrayPtr = Float32ArrayType::Create(dataStructure, "AvgQuats", quatsStore);
  REQUIRE(quatsArrayPtr != nullptr);
  quatsArrayPtr->fill(0.0F);
  (*quatsArrayPtr)[7] = 1.0F;
  (*quatsArrayPtr)[11] = 1.0F;

  auto phasesStore = data_store_utilities::CreateDataStore<int32>(dataStructure, DataPath({"FeaturePhases"}), {3}, {1});
  REQUIRE(phasesStore != nullptr);
  auto* phasesArrayPtr = Int32ArrayType::Create(dataStructure, "FeaturePhases", phasesStore);
  REQUIRE(phasesArrayPtr != nullptr);
  phasesArrayPtr->fill(phase);
  (*phasesArrayPtr)[0] = 0;

  auto structuresStore = data_store_utilities::CreateDataStore<uint32>(dataStructure, DataPath({"CrystalStructures"}), {3}, {1});
  REQUIRE(structuresStore != nullptr);
  auto* structuresArrayPtr = UInt32ArrayType::Create(dataStructure, "CrystalStructures", structuresStore);
  REQUIRE(structuresArrayPtr != nullptr);
  for(usize ensembleIdx = 0; ensembleIdx < crystalStructures.size(); ensembleIdx++)
  {
    (*structuresArrayPtr)[ensembleIdx] = crystalStructures[ensembleIdx];
  }
}

void RequireBoundaryStrengthStore(const DataStructure& dataStructure, const DataPath& path, bool requireOoc)
{
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(path));
  const auto& arrayRef = dataStructure.getDataRefAs<IDataArray>(path);
  CAPTURE(path.toString(), arrayRef.getIDataStoreRef().getDataFormat());
  if(requireOoc)
  {
    REQUIRE(arrayRef.getIDataStoreRef().getDataFormat() == "HDF5-OOC");
    REQUIRE(arrayRef.getIDataStoreRef().getStoreType() == IDataStore::StoreType::OutOfCore);
  }
  else
  {
    REQUIRE(arrayRef.getIDataStoreRef().getStoreType() == IDataStore::StoreType::InMemory);
  }
  std::cout << fmt::format("Boundary strength store path={} format={} expected={}\n", path.toString(), arrayRef.getIDataStoreRef().getDataFormat(), requireOoc ? "out-of-core" : "in-memory");
}

Result<> ExecuteBoundaryStrengths(DataStructure& dataStructure, bool requireOoc)
{
  for(const auto& name : {"FaceLabels", "AvgQuats", "FeaturePhases", "CrystalStructures"})
  {
    RequireBoundaryStrengthStore(dataStructure, DataPath({name}), requireOoc);
  }
  ComputeBoundaryStrengthsFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_Loading_Key, std::make_any<VectorFloat64ParameterType::ValueType>(std::vector<float64>{0.0, 0.0, 1.0}));
  args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_SurfaceMeshFaceLabelsArrayPath_Key, std::make_any<DataPath>(DataPath({"FaceLabels"})));
  args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_AvgQuatsArrayPath_Key, std::make_any<DataPath>(DataPath({"AvgQuats"})));
  args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"FeaturePhases"})));
  args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"CrystalStructures"})));
  args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_SurfaceMeshmPrimesArrayName_Key, std::make_any<std::string>(k_BoundaryMetricOutputNames[0]));
  args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_SurfaceMeshF1sArrayName_Key, std::make_any<std::string>(k_BoundaryMetricOutputNames[1]));
  args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_SurfaceMeshF1sptsArrayName_Key, std::make_any<std::string>(k_BoundaryMetricOutputNames[2]));
  args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_SurfaceMeshF7sArrayName_Key, std::make_any<std::string>(k_BoundaryMetricOutputNames[3]));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  for(const auto& name : k_BoundaryMetricOutputNames)
  {
    RequireBoundaryStrengthStore(dataStructure, DataPath({name}), requireOoc);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
  return std::move(executeResult.result);
}

BoundaryMetricsType ReadBoundaryMetrics(const DataStructure& dataStructure, const std::string& fixtureName)
{
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"FaceLabels"})));
  const auto& labelsRef = dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"FaceLabels"}));
  BoundaryMetricsType metrics{};
  for(usize metricIdx = 0; metricIdx < k_BoundaryMetricOutputNames.size(); metricIdx++)
  {
    const DataPath path({k_BoundaryMetricOutputNames[metricIdx]});
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(path));
    const auto& arrayRef = dataStructure.getDataRefAs<Float32ArrayType>(path);
    REQUIRE(arrayRef.getNumberOfComponents() == 2);
    REQUIRE(arrayRef.getTupleShape().copyDimensions() == labelsRef.getTupleShape().copyDimensions());
    REQUIRE(RequireTupleCount(arrayRef.getNumberOfTuples()) >= 1);
    for(usize directionIdx = 0; directionIdx < 2; directionIdx++)
    {
      metrics[metricIdx][directionIdx] = arrayRef[directionIdx];
    }
    for(usize faceIdx = 0; faceIdx < RequireTupleCount(arrayRef.getNumberOfTuples()); faceIdx++)
    {
      // Exact float bits let baseline and fixed logs supply a preservation check on the same build configuration.
      std::cout << fmt::format("Boundary strength metrics fixture={} store={} array={} face={} bits={:08x},{:08x}\n", fixtureName, arrayRef.getDataStoreRef().getDataFormat(),
                               k_BoundaryMetricOutputNames[metricIdx], faceIdx, std::bit_cast<uint32>(arrayRef[2 * faceIdx]), std::bit_cast<uint32>(arrayRef[2 * faceIdx + 1]));
      for(usize directionIdx = 0; faceIdx > 0 && directionIdx < 2; directionIdx++)
      {
        CHECK(std::bit_cast<uint32>(arrayRef[2 * faceIdx + directionIdx]) == std::bit_cast<uint32>(metrics[metricIdx][directionIdx]));
      }
    }
  }
  return metrics;
}

void CheckSymmetryWarning(const Result<>& result, bool expectWarning)
{
  if(expectWarning)
  {
    REQUIRE(result.warnings().size() == 1);
    CHECK(result.warnings()[0].code == -94739);
    CHECK(result.warnings()[0].message ==
          "Compute Boundary Strengths supports Cubic m-3m. A same-phase boundary uses another crystal structure. Check the Crystal Structures array 'CrystalStructures'.");
  }
  else
  {
    CHECK(result.warnings().empty());
  }
}

void CheckZeroBoundaryMetrics(const BoundaryMetricsType& metrics)
{
  for(const auto& directions : metrics)
  {
    for(const auto value : directions)
    {
      CHECK(value == 0.0F);
    }
  }
}

void CheckSymmetryWarningFixture(int32 phase, uint32 phaseZeroStructure, bool expectWarning, bool requireOoc, usize numFaces = 1)
{
  auto structures = k_SymmetryCrystalStructures;
  structures[0] = phaseZeroStructure;
  DataStructure dataStructure;
  CreateBoundaryStrengthInputs(dataStructure, phase, structures, numFaces);
  const auto result = ExecuteBoundaryStrengths(dataStructure, requireOoc);
  const auto metrics = ReadBoundaryMetrics(dataStructure, fmt::format("phase-{}-tuple0-{}-faces-{}", phase, phaseZeroStructure, numFaces));
  if(phase == 2)
  {
    CHECK(metrics[0][0] == Approx(1.0F).margin(1.0E-6F));
    CHECK(metrics[0][1] == Approx(1.0F).margin(1.0E-6F));
  }
  if(phase == 0)
  {
    CheckZeroBoundaryMetrics(metrics);
  }
  CheckSymmetryWarning(result, expectWarning);
}

void CheckBoundaryMetricPreservation(bool requireOoc)
{
  DataStructure cubicPhaseTwo;
  CreateBoundaryStrengthInputs(cubicPhaseTwo, 2, k_SymmetryCrystalStructures);
  const auto phaseTwoResult = ExecuteBoundaryStrengths(cubicPhaseTwo, requireOoc);
  const auto phaseTwoMetrics = ReadBoundaryMetrics(cubicPhaseTwo, "cubic-phase-2");

  auto relabeledStructures = k_SymmetryCrystalStructures;
  std::swap(relabeledStructures[1], relabeledStructures[2]);
  DataStructure cubicPhaseOne;
  CreateBoundaryStrengthInputs(cubicPhaseOne, 1, relabeledStructures);
  const auto phaseOneResult = ExecuteBoundaryStrengths(cubicPhaseOne, requireOoc);
  const auto phaseOneMetrics = ReadBoundaryMetrics(cubicPhaseOne, "cubic-phase-1-relabeled");
  for(usize metricIdx = 0; metricIdx < phaseTwoMetrics.size(); metricIdx++)
  {
    for(usize directionIdx = 0; directionIdx < 2; directionIdx++)
    {
      CHECK(std::bit_cast<uint32>(phaseTwoMetrics[metricIdx][directionIdx]) == std::bit_cast<uint32>(phaseOneMetrics[metricIdx][directionIdx]));
    }
  }
  CHECK(phaseTwoMetrics[0][0] == Approx(1.0F).margin(1.0E-6F));
  CHECK(phaseTwoMetrics[0][1] == Approx(1.0F).margin(1.0E-6F));

  DataStructure exteriorFace;
  CreateBoundaryStrengthInputs(exteriorFace, 1, k_SymmetryCrystalStructures, 1, {1, -1});
  const auto exteriorResult = ExecuteBoundaryStrengths(exteriorFace, requireOoc);
  CheckZeroBoundaryMetrics(ReadBoundaryMetrics(exteriorFace, "exterior-noncubic-phase-1"));
  CheckSymmetryWarning(exteriorResult, false);
  SIMPLNX_RESULT_REQUIRE_VALID(phaseTwoResult);
  SIMPLNX_RESULT_REQUIRE_VALID(phaseOneResult);
}
} // namespace

TEST_CASE("OrientationAnalysis::ComputeBoundaryStrengthsFilter: Valid Filter Execution", "[OrientationAnalysis][ComputeBoundaryStrengthsFilter]")
{
  const DataPath faceDataPath = DataPath({constants::k_TriangleDataContainerName, constants::k_FaceData});
  const DataPath faceLabelsPath = faceDataPath.createChildPath(constants::k_FaceLabels);
  const DataPath avgQuatsPath = DataPath({constants::k_SmallIN100, constants::k_GrainDataWithSpaces, constants::k_AvgQuats});
  const DataPath featurePhasesPath = DataPath({constants::k_SmallIN100, constants::k_GrainDataWithSpaces, constants::k_Phases});
  const DataPath crystalStructuresPath = DataPath({constants::k_SmallIN100, constants::k_PhaseData, constants::k_CrystalStructures});

  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "feature_boundary_neighbor_slip_transmission_1.tar.gz",
                                                               "feature_boundary_neighbor_slip_transmission");

  DataStructure dataStructure =
      unit_test::LoadDataStructure(fs::path(fmt::format("{}/feature_boundary_neighbor_slip_transmission_1/6_6_feature_boundary_neighbor_slip_transmission.dream3d", unit_test::k_TestFilesDir)));
  {
    // Instantiate the filter, a DataStructure object and an Arguments Object
    ComputeBoundaryStrengthsFilter filter;
    Arguments args;

    // Create default Parameters for the filter.
    args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_Loading_Key, std::make_any<VectorFloat64ParameterType::ValueType>(std::vector<float64>{0, 0, 1}));
    args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_SurfaceMeshFaceLabelsArrayPath_Key, std::make_any<DataPath>(faceLabelsPath));
    args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_AvgQuatsArrayPath_Key, std::make_any<DataPath>(avgQuatsPath));
    args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(featurePhasesPath));
    args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(crystalStructuresPath));
    args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_SurfaceMeshF1sArrayName_Key, std::make_any<std::string>(k_F1s));
    args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_SurfaceMeshF1sptsArrayName_Key, std::make_any<std::string>(k_F1spts));
    args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_SurfaceMeshF7sArrayName_Key, std::make_any<std::string>(k_F7s));
    args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_SurfaceMeshmPrimesArrayName_Key, std::make_any<std::string>(k_MPrimes));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  // #ifdef SIMPLNX_WRITE_TEST_OUTPUT
  WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/7_0_ComputeBoundaryStrengthsFilter.dream3d", unit_test::k_BinaryTestOutputDir)));
  // #endif

  unit_test::CompareArrays<float32>(dataStructure, faceDataPath.createChildPath("F1s"), faceDataPath.createChildPath(k_F1s));
  unit_test::CompareArrays<float32>(dataStructure, faceDataPath.createChildPath("F1spts"), faceDataPath.createChildPath(k_F1spts));
  unit_test::CompareArrays<float32>(dataStructure, faceDataPath.createChildPath("F7s"), faceDataPath.createChildPath(k_F7s));
  unit_test::CompareArrays<float32>(dataStructure, faceDataPath.createChildPath("mPrimes"), faceDataPath.createChildPath(k_MPrimes));

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ComputeBoundaryStrengthsFilter: SIMPL Backwards Compatibility", "[OrientationAnalysis][ComputeBoundaryStrengthsFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ComputeBoundaryStrengthsFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ComputeBoundaryStrengthsFilter>::uuid);
  CHECK(args.value<VectorFloat64ParameterType::ValueType>(ComputeBoundaryStrengthsFilter::k_Loading_Key) == std::vector<float64>{1, 2, 3});
  CHECK(args.value<DataPath>(ComputeBoundaryStrengthsFilter::k_SurfaceMeshFaceLabelsArrayPath_Key) == DataPath({"Mesh", "Faces", "Labels"}));
  CHECK(args.value<DataPath>(ComputeBoundaryStrengthsFilter::k_AvgQuatsArrayPath_Key) == DataPath({"Volume", "Features", "Quats"}));
  CHECK(args.value<DataPath>(ComputeBoundaryStrengthsFilter::k_FeaturePhasesArrayPath_Key) == DataPath({"Volume", "Features", "Phases"}));
  CHECK(args.value<DataPath>(ComputeBoundaryStrengthsFilter::k_CrystalStructuresArrayPath_Key) == DataPath({"Volume", "Ensembles", "Structures"}));
  CHECK(args.value<std::string>(ComputeBoundaryStrengthsFilter::k_SurfaceMeshF1sArrayName_Key) == "F1");
  CHECK(args.value<std::string>(ComputeBoundaryStrengthsFilter::k_SurfaceMeshF1sptsArrayName_Key) == "F1spt");
  CHECK(args.value<std::string>(ComputeBoundaryStrengthsFilter::k_SurfaceMeshF7sArrayName_Key) == "F7");
  CHECK(args.value<std::string>(ComputeBoundaryStrengthsFilter::k_SurfaceMeshmPrimesArrayName_Key) == "mPrime");
}

TEST_CASE("OrientationAnalysis::ComputeBoundaryStrengthsFilter: Phase and Laue Index Bounds", "[OrientationAnalysis][ComputeBoundaryStrengthsFilter]")
{
  unit_test::LoadPlugins();

  const int32 invalidPhaseIdx = GENERATE(-1, 2);
  CAPTURE(invalidPhaseIdx);
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);

  DataStructure dataStructure;
  auto faceLabelsStore = data_store_utilities::CreateDataStore<int32>(dataStructure, DataPath({"FaceLabels"}), {1}, {2});
  auto* faceLabelsArrayPtr = Int32ArrayType::Create(dataStructure, "FaceLabels", faceLabelsStore);
  if(Application::Instance()->getIOManager("HDF5-OOC") != nullptr)
  {
    REQUIRE(faceLabelsArrayPtr->getDataStoreRef().getDataFormat() == "HDF5-OOC");
  }
  (*faceLabelsArrayPtr)[0] = 1;
  (*faceLabelsArrayPtr)[1] = 2;

  auto avgQuatsStore = data_store_utilities::CreateDataStore<float32>(dataStructure, DataPath({"AvgQuats"}), {3}, {4});
  auto* avgQuatsArrayPtr = Float32ArrayType::Create(dataStructure, "AvgQuats", avgQuatsStore);
  avgQuatsArrayPtr->fill(0.0F);
  (*avgQuatsArrayPtr)[7] = 1.0F;
  (*avgQuatsArrayPtr)[11] = 1.0F;

  auto featurePhasesStore = data_store_utilities::CreateDataStore<int32>(dataStructure, DataPath({"FeaturePhases"}), {3}, {1});
  auto* featurePhasesArrayPtr = Int32ArrayType::Create(dataStructure, "FeaturePhases", featurePhasesStore);
  featurePhasesArrayPtr->fill(0);
  (*featurePhasesArrayPtr)[1] = 1;
  (*featurePhasesArrayPtr)[2] = 1;

  auto crystalStructuresStore = data_store_utilities::CreateDataStore<uint32>(dataStructure, DataPath({"CrystalStructures"}), {2}, {1});
  auto* crystalStructuresArrayPtr = UInt32ArrayType::Create(dataStructure, "CrystalStructures", crystalStructuresStore);
  (*crystalStructuresArrayPtr)[0] = ebsdlib::CrystalStructure::UnknownCrystalStructure;
  (*crystalStructuresArrayPtr)[1] = ebsdlib::CrystalStructure::Cubic_High;

  ComputeBoundaryStrengthsFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_Loading_Key, std::make_any<VectorFloat64ParameterType::ValueType>(std::vector<float64>{0.0, 0.0, 1.0}));
  args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_SurfaceMeshFaceLabelsArrayPath_Key, std::make_any<DataPath>(DataPath({"FaceLabels"})));
  args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_AvgQuatsArrayPath_Key, std::make_any<DataPath>(DataPath({"AvgQuats"})));
  args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"FeaturePhases"})));
  args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"CrystalStructures"})));

  SECTION("Participating Phase returns an error")
  {
    (*featurePhasesArrayPtr)[2] = invalidPhaseIdx;
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -94740);
  }

  SECTION("Participating Laue index returns an error")
  {
    (*crystalStructuresArrayPtr)[1] = 999U;
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -94741);
  }

  SECTION("External Face is ignored")
  {
    (*faceLabelsArrayPtr)[1] = -1;
    (*featurePhasesArrayPtr)[1] = invalidPhaseIdx;
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  SECTION("Face Label equal to the Feature tuple count returns an error")
  {
    // The Feature-level arrays have three tuples, so the valid Face Labels are 0, 1 and 2.
    (*faceLabelsArrayPtr)[1] = 3;
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -5351);
  }

  SECTION("Feature-level arrays with different tuple counts fail preflight")
  {
    REQUIRE(unit_test::CreateTestDataArray<float32>(dataStructure, "ShortAvgQuats", {2}, {4}) != nullptr);
    args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_AvgQuatsArrayPath_Key, std::make_any<DataPath>(DataPath({"ShortAvgQuats"})));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors()[0].code == -94745);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ComputeBoundaryStrengthsFilter: cubic phase 2 warning", "[OrientationAnalysis][ComputeBoundaryStrengthsFilter]")
{
  // PreferencesSentinel requires an application, but this direct filter test does not need plugin loading.
  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceInCore, 1);
  CheckSymmetryWarningFixture(2, ebsdlib::CrystalStructure::UnknownCrystalStructure, false, false);
}

TEST_CASE("OrientationAnalysis::ComputeBoundaryStrengthsFilter: noncubic phase 1 warning", "[OrientationAnalysis][ComputeBoundaryStrengthsFilter]")
{
  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceInCore, 1);
  const usize numFaces = GENERATE(1, 2);
  CAPTURE(numFaces);
  CheckSymmetryWarningFixture(1, ebsdlib::CrystalStructure::UnknownCrystalStructure, true, false, numFaces);
}

TEST_CASE("OrientationAnalysis::ComputeBoundaryStrengthsFilter: unknown phase 0 warning", "[OrientationAnalysis][ComputeBoundaryStrengthsFilter]")
{
  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceInCore, 1);
  CheckSymmetryWarningFixture(0, ebsdlib::CrystalStructure::UnknownCrystalStructure, true, false);
}

TEST_CASE("OrientationAnalysis::ComputeBoundaryStrengthsFilter: cubic phase 0 warning", "[OrientationAnalysis][ComputeBoundaryStrengthsFilter]")
{
  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceInCore, 1);
  CheckSymmetryWarningFixture(0, ebsdlib::CrystalStructure::Cubic_High, false, false);
}

TEST_CASE("OrientationAnalysis::ComputeBoundaryStrengthsFilter: numerical preservation", "[OrientationAnalysis][ComputeBoundaryStrengthsFilter]")
{
  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceInCore, 1);
  CheckBoundaryMetricPreservation(false);
}

TEST_CASE("OrientationAnalysis::ComputeBoundaryStrengthsFilter: real store warning and numerical preservation", "[OrientationAnalysis][ComputeBoundaryStrengthsFilter][.OocStoreContract]")
{
  REQUIRE(Application::GetOrCreateInstance()->getIOManager("HDF5-OOC") != nullptr);
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);
  SECTION("Cubic phase 2")
  {
    CheckSymmetryWarningFixture(2, ebsdlib::CrystalStructure::UnknownCrystalStructure, false, true);
  }
  SECTION("Noncubic phase 1")
  {
    CheckSymmetryWarningFixture(1, ebsdlib::CrystalStructure::UnknownCrystalStructure, true, true);
  }
  SECTION("Two unsupported faces produce one warning")
  {
    CheckSymmetryWarningFixture(1, ebsdlib::CrystalStructure::UnknownCrystalStructure, true, true, 2);
  }
  SECTION("Unknown phase 0")
  {
    CheckSymmetryWarningFixture(0, ebsdlib::CrystalStructure::UnknownCrystalStructure, true, true);
  }
  SECTION("Cubic phase 0")
  {
    CheckSymmetryWarningFixture(0, ebsdlib::CrystalStructure::Cubic_High, false, true);
  }
  SECTION("Numerical preservation")
  {
    CheckBoundaryMetricPreservation(true);
  }
}

TEST_CASE("OrientationAnalysis::ComputeBoundaryStrengthsFilter: Invalid Loading Direction", "[OrientationAnalysis][ComputeBoundaryStrengthsFilter]")
{
  // The Loading Direction parameter rejects NaN and infinity; the filter rejects a direction of length 0.
  const std::vector<float64> loading = {0.0, 0.0, 0.0};

  DataStructure dataStructure;
  auto* faceLabelsPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "FaceLabels", {1}, {2});
  (*faceLabelsPtr)[0] = 1;
  (*faceLabelsPtr)[1] = 2;
  auto* avgQuatsPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "AvgQuats", {3}, {4});
  avgQuatsPtr->fill(0.0F);
  (*avgQuatsPtr)[7] = 1.0F;
  (*avgQuatsPtr)[11] = 1.0F;
  auto* featurePhasesPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "FeaturePhases", {3}, {1});
  featurePhasesPtr->fill(1);
  auto* crystalStructuresPtr = unit_test::CreateTestDataArray<uint32>(dataStructure, "CrystalStructures", {2}, {1});
  (*crystalStructuresPtr)[0] = ebsdlib::CrystalStructure::UnknownCrystalStructure;
  (*crystalStructuresPtr)[1] = ebsdlib::CrystalStructure::Cubic_High;

  ComputeBoundaryStrengthsFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_Loading_Key, std::make_any<VectorFloat64ParameterType::ValueType>(loading));
  args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_SurfaceMeshFaceLabelsArrayPath_Key, std::make_any<DataPath>(DataPath({"FaceLabels"})));
  args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_AvgQuatsArrayPath_Key, std::make_any<DataPath>(DataPath({"AvgQuats"})));
  args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"FeaturePhases"})));
  args.insertOrAssign(ComputeBoundaryStrengthsFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"CrystalStructures"})));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors()[0].code == -94744);

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE(executeResult.result.errors()[0].code == -94744);
}

TEST_CASE("OrientationAnalysis::ComputeBoundaryStrengthsFilter: Default Loading Direction", "[OrientationAnalysis][ComputeBoundaryStrengthsFilter]")
{
  // DREAM3D 6.5 FindBoundaryStrengths used [1, 1, 1] as the default loading direction.
  const auto loading = ComputeBoundaryStrengthsFilter().getDefaultArguments().value<VectorFloat64ParameterType::ValueType>(ComputeBoundaryStrengthsFilter::k_Loading_Key);
  REQUIRE(loading == std::vector<float64>{1.0, 1.0, 1.0});
}
