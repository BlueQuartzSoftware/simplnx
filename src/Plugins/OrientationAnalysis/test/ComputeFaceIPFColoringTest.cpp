#include "OrientationAnalysis/Filters/ComputeFaceIPFColoringFilter.hpp"
#include "OrientationAnalysis/OrientationAnalysis_test_dirs.hpp"

#include <EbsdLib/Core/EbsdLibConstants.h>

#include "simplnx/Common/Constants.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/UnitTest/AlgorithmTestScope.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <algorithm>
#include <catch2/catch.hpp>

#include <array>
#include <filesystem>
#include <fstream>

using namespace nx::core;
using namespace nx::core::unit_test;
namespace fs = std::filesystem;

namespace
{
constexpr StringLiteralType k_FirstNXFaceIPFColors("NXFaceIPFColors 0");
constexpr StringLiteralType k_SecondNXFaceIPFColors("NXFaceIPFColors 1");

DataPath SmallIn100Group({nx::core::constants::k_SmallIN100});
DataPath FeatureDataPath = SmallIn100Group.createChildPath(nx::core::constants::k_GrainDataWithSpaces);
DataPath AvgEulerAnglesPath = FeatureDataPath.createChildPath(nx::core::constants::k_AvgEulerAngles);
DataPath FeaturePhasesPath = FeatureDataPath.createChildPath(nx::core::constants::k_Phases);
DataPath CrystalStructurePath = SmallIn100Group.createChildPath(nx::core::constants::k_PhaseData).createChildPath(nx::core::constants::k_CrystalStructures);
DataPath AvgQuatsPath = FeatureDataPath.createChildPath("AvgQuats");

DataPath TriangleDataContainerPath({nx::core::constants::k_TriangleDataContainerName});
DataPath FaceDataGroup = TriangleDataContainerPath.createChildPath(nx::core::constants::k_FaceData);

DataPath FaceLabels = FaceDataGroup.createChildPath(nx::core::constants::k_FaceLabels);
DataPath FaceNormals = FaceDataGroup.createChildPath(nx::core::constants::k_FaceNormals);
DataPath FaceAreas = FaceDataGroup.createChildPath(nx::core::constants::k_FaceAreas);

const DataPath k_BoundsFaceLabelsPath({"Bounds Data", "FaceLabels"});
const DataPath k_BoundsFaceNormalsPath({"Bounds Data", "FaceNormals"});
const DataPath k_BoundsEulerAnglesPath({"Bounds Data", "FeatureEulerAngles"});
const DataPath k_BoundsFeaturePhasesPath({"Bounds Data", "FeaturePhases"});
const DataPath k_BoundsCrystalStructuresPath({"Bounds Data", "CrystalStructures"});

Arguments BuildPhaseBoundsFixture(DataStructure& dataStructure)
{
  auto* dataGroupPtr = DataGroup::Create(dataStructure, "Bounds Data");
  REQUIRE(dataGroupPtr != nullptr);

  auto faceLabelsStore = data_store_utilities::CreateDataStore<int32>(dataStructure, k_BoundsFaceLabelsPath, {1}, {2});
  auto* faceLabelsArrayPtr = Int32ArrayType::Create(dataStructure, k_BoundsFaceLabelsPath.getTargetName(), faceLabelsStore, dataGroupPtr->getId());
  REQUIRE(faceLabelsArrayPtr != nullptr);
  (*faceLabelsStore)[0] = 1;
  (*faceLabelsStore)[1] = 0;

  auto faceNormalsStore = data_store_utilities::CreateDataStore<float64>(dataStructure, k_BoundsFaceNormalsPath, {1}, {3});
  auto* faceNormalsArrayPtr = Float64ArrayType::Create(dataStructure, k_BoundsFaceNormalsPath.getTargetName(), faceNormalsStore, dataGroupPtr->getId());
  REQUIRE(faceNormalsArrayPtr != nullptr);
  (*faceNormalsStore)[2] = 1.0;

  auto eulerAnglesStore = data_store_utilities::CreateDataStore<float32>(dataStructure, k_BoundsEulerAnglesPath, {2}, {3});
  auto* eulerAnglesArrayPtr = Float32ArrayType::Create(dataStructure, k_BoundsEulerAnglesPath.getTargetName(), eulerAnglesStore, dataGroupPtr->getId());
  REQUIRE(eulerAnglesArrayPtr != nullptr);

  auto featurePhasesStore = data_store_utilities::CreateDataStore<int32>(dataStructure, k_BoundsFeaturePhasesPath, {2}, {1});
  auto* featurePhasesArrayPtr = Int32ArrayType::Create(dataStructure, k_BoundsFeaturePhasesPath.getTargetName(), featurePhasesStore, dataGroupPtr->getId());
  REQUIRE(featurePhasesArrayPtr != nullptr);
  (*featurePhasesStore)[0] = 0;
  (*featurePhasesStore)[1] = 2;

  auto crystalStructuresStore = data_store_utilities::CreateDataStore<uint32>(dataStructure, k_BoundsCrystalStructuresPath, {2}, {1});
  auto* crystalStructuresArrayPtr = UInt32ArrayType::Create(dataStructure, k_BoundsCrystalStructuresPath.getTargetName(), crystalStructuresStore, dataGroupPtr->getId());
  REQUIRE(crystalStructuresArrayPtr != nullptr);
  (*crystalStructuresStore)[0] = ebsdlib::CrystalStructure::UnknownCrystalStructure;
  (*crystalStructuresStore)[1] = ebsdlib::CrystalStructure::Cubic_High;

  ComputeFaceIPFColoringFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeFaceIPFColoringFilter::k_SurfaceMeshFaceLabelsArrayPath_Key, std::make_any<DataPath>(k_BoundsFaceLabelsPath));
  args.insertOrAssign(ComputeFaceIPFColoringFilter::k_SurfaceMeshFaceNormalsArrayPath_Key, std::make_any<DataPath>(k_BoundsFaceNormalsPath));
  args.insertOrAssign(ComputeFaceIPFColoringFilter::k_FeatureEulerAnglesArrayPath_Key, std::make_any<DataPath>(k_BoundsEulerAnglesPath));
  args.insertOrAssign(ComputeFaceIPFColoringFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(k_BoundsFeaturePhasesPath));
  args.insertOrAssign(ComputeFaceIPFColoringFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(k_BoundsCrystalStructuresPath));
  args.insertOrAssign(ComputeFaceIPFColoringFilter::k_FirstFaceIPFColorsArrayName_Key, std::make_any<std::string>("First Bounds Colors"));
  args.insertOrAssign(ComputeFaceIPFColoringFilter::k_SecondFaceIPFColorsArrayName_Key, std::make_any<std::string>("Second Bounds Colors"));
  return args;
}
} // namespace

// =============================================================================
// Class 1 (Analytical) oracle for issue #1635.
//
// The filter colors each side of a surface-mesh face with the IPF color of the
// adjacent feature: the FIRST color uses feature1's orientation + the face
// normal; the SECOND color uses feature2's orientation + the *negated* face
// normal. Each side must use ITS OWN phase's Laue symmetry operator.
//
// Oracle: IPF colors are a closed-form function of (orientation, reference
// direction, Laue symmetry). At the standard-triangle corners the color is a
// pure primary, independent of any implementation detail (EbsdLib 3.0.0,
// TSL color key):
//   - Cubic-high <100>  -> (255,  0,  0)  (red corner)
//   - Cubic-high <111>  -> (  0,  0,255)  (blue corner)
//   - Hex-high  c-axis  -> (255,  0,  0)  (red corner)
//   - Hex-high  basal   -> (  0,255,  0)  (green corner; RED channel is exactly
//                                          0 because a basal direction sits at
//                                          chi = chiMax, so r = 1 - chi/chiMax = 0)
// The crystal-structure enum values that index ops[] are Hexagonal_High = 0,
// Cubic_High = 1 (EbsdLib/Core/EbsdLibConstants.h).
//
// Every feature carries a DISTINCT orientation so a wrong-Euler-index bug (the
// Euler analogue of the #1635 wrong-phase-index bug) changes the output. The
// orientations are chosen so the expected corner colors remain hand-derivable:
//   Feature 1 (cubic): Euler (pi/2, 0, 0) -- a 90-degree rotation about Z. It maps
//     <100>-family reference directions to other <100> directions and <111> to
//     <111>, so the cubic corner colors are IDENTICAL to the identity's. The
//     derivation is insensitive to the active/passive convention (both give a
//     <100>/<111> family member).
//   Feature 2 (hex):   Euler (pi/3, 0, 0) -- a 60-degree rotation about c, which
//     is a 6/mmm symmetry operation, so every IPF color is IDENTICAL to the
//     identity's (again convention-insensitive).
//   Feature 3 (cubic): identity (0, 0, 0), distinct from feature 1.
// If the algorithm ever reads the wrong feature's Euler angles (e.g. feature1's
// on the phase-2 side), the hex side sees a 90-degree Z rotation instead of its
// own 60-degree one: reference (1,0,0) then lands ~30 degrees away in eta -- the
// opposite corner of the hex wedge -- and the exact-value assertions fail.
//
// The fixture builds five faces:
//   Face 0  labels (1,2)  n=(-1,0,0)  mixed cubic/hex  -- the headline discriminator
//   Face 1  labels (-1,2) n=(-1,0,0)  feature1 invalid -- boundary discriminator
//   Face 2  labels (1,-1) n=(-1,0,0)  feature2 invalid -- control (second black)
//   Face 3  labels (1,3)  n=(1,1,1)   same-phase cubic -- control (bug cannot manifest)
//   Face 4  labels (2,1)  n=(0,0,1)   hex first side   -- hex c-axis corner (red)
//
// Why each side's expected color is what it is (FIX = correct behavior):
//   F0 first  = cubic Rz(90)(-1,0,0) = <100> red    = (255,  0,  0)
//   F0 second = hex Rz(60)(-(-1,0,0)=(1,0,0)) basal = (  0,255,  0)   [BUG -> cubic ops = red]
//   F1 first  = black (feature1 = -1 -> phase1 = 0)               = (  0,  0,  0)
//   F1 second = hex Rz(60)(1,0,0) basal              = (  0,255,  0)   [BUG -> guard reads CrystalStructures[0]
//                                                                    sentinel, fails, leaves black (0,0,0)]
//   F2 first  = cubic Rz(90)(-1,0,0) = <100> red     = (255,  0,  0)
//   F2 second = black (feature2 = -1 -> phase2 = 0)              = (  0,  0,  0)
//   F3 first  = cubic Rz(90)(1,1,1) = <111> blue     = (  0,  0,255)
//   F3 second = cubic identity(-(1,1,1)) = <111> blue = (  0,  0,255)  [phase1==phase2, bug cannot manifest]
//   F4 first  = hex Rz(60)(0,0,1) = c-axis           = (255,  0,  0)   [chi = 0 -> pure red corner]
//   F4 second = cubic Rz(90)(-(0,0,1)) = <100> red    = (255,  0,  0)
//
// Faces 0 and 1 are the discriminators: under the pre-fix bug both their SECOND
// colors are wrong (F0 -> red, F1 -> black); after the fix they are green.
TEST_CASE("OrientationAnalysis::ComputeFaceIPFColoringFilter: Class 1 Oracle - mixed-phase analytical", "[OrientationAnalysis][ComputeFaceIPFColoringFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // EbsdLib crystal-structure enum values used as ops[] indices.
  constexpr uint32 k_HexHigh = 0;   // Hexagonal_High (6/mmm)
  constexpr uint32 k_CubicHigh = 1; // Cubic_High (m-3m)
  constexpr uint32 k_Unknown = 999; // UnknownCrystalStructure sentinel

  DataStructure dataStructure;
  auto* topGroupPtr = DataGroup::Create(dataStructure, "Data");

  const DataPath faceLabelsPath({"Data", "FaceLabels"});
  const DataPath faceNormalsPath({"Data", "FaceNormals"});
  const DataPath eulerAnglesPath({"Data", "FeatureEulerAngles"});
  const DataPath phasesPath({"Data", "FeaturePhases"});
  const DataPath crystalStructuresPath({"Data", "CrystalStructures"});

  // 5 faces, 2-component (feature1, feature2)
  auto* faceLabelsArrayPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "FaceLabels", {5}, {2}, topGroupPtr->getId());
  const std::vector<int32> faceLabelValues = {1, 2, -1, 2, 1, -1, 1, 3, 2, 1};
  // NOLINTNEXTLINE(modernize-use-ranges) simplnx array and store iterators return a proxy that the std::ranges algorithms cannot write through.
  std::copy(faceLabelValues.begin(), faceLabelValues.end(), faceLabelsArrayPtr->begin());

  // 5 faces, 3-component face normals (not normalized; EbsdLib normalizes internally)
  auto* faceNormalsArrayPtr = unit_test::CreateTestDataArray<float64>(dataStructure, "FaceNormals", {5}, {3}, topGroupPtr->getId());
  const std::vector<float64> faceNormalValues = {-1.0, 0.0, 0.0, -1.0, 0.0, 0.0, -1.0, 0.0, 0.0, 1.0, 1.0, 1.0, 0.0, 0.0, 1.0};
  // NOLINTNEXTLINE(modernize-use-ranges) simplnx array and store iterators return a proxy that the std::ranges algorithms cannot write through.
  std::copy(faceNormalValues.begin(), faceNormalValues.end(), faceNormalsArrayPtr->begin());

  // The fixture has four features, and index zero is unused. Each real feature has a distinct orientation:
  //   feature 1 (cubic): (pi/2, 0, 0)  feature 2 (hex): (pi/3, 0, 0)  feature 3 (cubic): identity
  auto* eulerAnglesPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "FeatureEulerAngles", {4}, {3}, topGroupPtr->getId());
  eulerAnglesPtr->fill(0.0F);
  (*eulerAnglesPtr)[3 * 1 + 0] = nx::core::constants::k_PiOver2F; // feature 1: phi1 = 90 degrees
  (*eulerAnglesPtr)[3 * 2 + 0] = nx::core::constants::k_PiOver3F; // feature 2: phi1 = 60 degrees (hex symmetry op)

  // Feature phases: feature 1 -> phase 1 (cubic), feature 2 -> phase 2 (hex), feature 3 -> phase 1 (cubic)
  auto* phasesPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "FeaturePhases", {4}, {1}, topGroupPtr->getId());
  const std::vector<int32> phaseValues = {0, 1, 2, 1};
  // NOLINTNEXTLINE(modernize-use-ranges) simplnx array and store iterators return a proxy that the std::ranges algorithms cannot write through.
  std::copy(phaseValues.begin(), phaseValues.end(), phasesPtr->begin());

  // Crystal structures per phase: phase 0 -> unknown, phase 1 -> cubic-high, phase 2 -> hex-high
  auto* crystalStructuresPtr = unit_test::CreateTestDataArray<uint32>(dataStructure, "CrystalStructures", {3}, {1}, topGroupPtr->getId());
  (*crystalStructuresPtr)[0] = k_Unknown;
  (*crystalStructuresPtr)[1] = k_CubicHigh;
  (*crystalStructuresPtr)[2] = k_HexHigh;

  ComputeFaceIPFColoringFilter filter;
  Arguments args;
  args.insertOrAssign(ComputeFaceIPFColoringFilter::k_SurfaceMeshFaceLabelsArrayPath_Key, std::make_any<DataPath>(faceLabelsPath));
  args.insertOrAssign(ComputeFaceIPFColoringFilter::k_SurfaceMeshFaceNormalsArrayPath_Key, std::make_any<DataPath>(faceNormalsPath));
  args.insertOrAssign(ComputeFaceIPFColoringFilter::k_FeatureEulerAnglesArrayPath_Key, std::make_any<DataPath>(eulerAnglesPath));
  args.insertOrAssign(ComputeFaceIPFColoringFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(phasesPath));
  args.insertOrAssign(ComputeFaceIPFColoringFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(crystalStructuresPath));
  args.insertOrAssign(ComputeFaceIPFColoringFilter::k_FirstFaceIPFColorsArrayName_Key, std::make_any<std::string>(::k_FirstNXFaceIPFColors));
  args.insertOrAssign(ComputeFaceIPFColoringFilter::k_SecondFaceIPFColorsArrayName_Key, std::make_any<std::string>(::k_SecondNXFaceIPFColors));
  args.insertOrAssign(ComputeFaceIPFColoringFilter::k_ColorKey_Key, std::make_any<ChoicesParameter::ValueType>(0)); // TSL

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(faceLabelsPath));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(faceLabelsPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(faceNormalsPath));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(faceNormalsPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(eulerAnglesPath));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(eulerAnglesPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(phasesPath));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(phasesPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(crystalStructuresPath));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(crystalStructuresPath));

  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(faceLabelsPath.replaceName(::k_FirstNXFaceIPFColors)));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(faceLabelsPath.replaceName(::k_FirstNXFaceIPFColors)));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(faceLabelsPath.replaceName(::k_SecondNXFaceIPFColors)));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(faceLabelsPath.replaceName(::k_SecondNXFaceIPFColors)));

  const auto& first = dataStructure.getDataRefAs<UInt8ArrayType>(faceLabelsPath.replaceName(::k_FirstNXFaceIPFColors));
  const auto& second = dataStructure.getDataRefAs<UInt8ArrayType>(faceLabelsPath.replaceName(::k_SecondNXFaceIPFColors));

  // Expected colors (the FIX = correct behavior). Each row is one face.
  const std::array<std::array<uint8, 3>, 5> expectedFirst = {{{255, 0, 0}, {0, 0, 0}, {255, 0, 0}, {0, 0, 255}, {255, 0, 0}}};
  const std::array<std::array<uint8, 3>, 5> expectedSecond = {{{0, 255, 0}, {0, 255, 0}, {0, 0, 0}, {0, 0, 255}, {255, 0, 0}}};

  for(usize face = 0; face < 5; face++)
  {
    INFO(fmt::format("face {}", face));
    REQUIRE(first[face * 3 + 0] == expectedFirst[face][0]);
    REQUIRE(first[face * 3 + 1] == expectedFirst[face][1]);
    REQUIRE(first[face * 3 + 2] == expectedFirst[face][2]);

    REQUIRE(second[face * 3 + 0] == expectedSecond[face][0]);
    REQUIRE(second[face * 3 + 1] == expectedSecond[face][1]);
    REQUIRE(second[face * 3 + 2] == expectedSecond[face][2]);
  }

  // Class 4 companion invariant: the Phase-2 (hex) side of a basal-plane face has
  // a RED channel of exactly 0. The pre-fix bug colored it with cubic <100> ops,
  // which produces (255,0,0) -- a non-zero red channel. This single byte is the
  // crispest signature of the wrong-Laue-operator bug.
  REQUIRE(second[0 * 3 + 0] == 0); // Face 0 hex second color, red channel

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ComputeFaceIPFColoringFilter: working headroom applies only to OOC computation", "[OrientationAnalysis][ComputeFaceIPFColoringFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure;
  Arguments args = BuildPhaseBoundsFixture(dataStructure);
  Int32ArrayType* phasesPtr = nullptr;
  REQUIRE_NOTHROW(phasesPtr = &dataStructure.getDataRefAs<Int32ArrayType>(k_BoundsFeaturePhasesPath));
  (*phasesPtr)[1] = 1;
  auto& budget = CacheMemoryBudgetManager::Instance();
  REQUIRE(budget.reservedWorkingMemoryBytes() == 0);
  auto pressure = budget.reserveWorkingMemory(budget.maximumWorkingMemoryBytes());
  REQUIRE(pressure.sizeBytes() == budget.maximumWorkingMemoryBytes());
  ComputeFaceIPFColoringFilter filter;
  auto result = scope.executeFilter(filter, dataStructure, args);
  if(scenario == unit_test::AlgorithmTestScenario::OutOfCoreAlgorithmOnInMemoryStore)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
    REQUIRE(result.result.errors()[0].code == -24359);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    const UInt8ArrayType* firstPtr = nullptr;
    REQUIRE_NOTHROW(firstPtr = &dataStructure.getDataRefAs<UInt8ArrayType>(k_BoundsFaceLabelsPath.replaceName("First Bounds Colors")));
    const std::array<uint8, 3> expected = {255, 0, 0};
    for(usize component = 0; component < 3; ++component)
    {
      REQUIRE((*firstPtr)[component] == expected.at(component));
    }
  }
  CHECK(budget.reservedWorkingMemoryBytes() == pressure.sizeBytes());
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ComputeFaceIPFColoringFilter: Phase Index Bounds", "[OrientationAnalysis][ComputeFaceIPFColoringFilter]")
{
  unit_test::LoadPlugins();

  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);
  DataStructure dataStructure;
  Arguments args = BuildPhaseBoundsFixture(dataStructure);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_BoundsFaceLabelsPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_BoundsFeaturePhasesPath));

  if(Application::Instance()->getIOManager("HDF5-OOC") != nullptr)
  {
    REQUIRE(dataStructure.getDataRefAs<Int32ArrayType>(k_BoundsFeaturePhasesPath).getDataStoreRef().getDataFormat() == "HDF5-OOC");
    REQUIRE(dataStructure.getDataRefAs<Int32ArrayType>(k_BoundsFaceLabelsPath).getDataStoreRef().getDataFormat() == "HDF5-OOC");
  }

  ComputeFaceIPFColoringFilter filter;

  SECTION("First Feature Phase returns an error")
  {
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -24341);
  }

  SECTION("Second Feature Phase returns an error")
  {
    auto& faceLabelsStore = dataStructure.getDataRefAs<Int32ArrayType>(k_BoundsFaceLabelsPath).getDataStoreRef();
    faceLabelsStore[0] = 0;
    faceLabelsStore[1] = 1;
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -24341);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ComputeFaceIPFColoringFilter: Unreferenced Feature Phase resident scenarios", "[OrientationAnalysis][ComputeFaceIPFColoringFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  DataStructure dataStructure;
  Arguments args = BuildPhaseBoundsFixture(dataStructure);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_BoundsFaceLabelsPath));
  auto& faceLabelsStore = dataStructure.getDataRefAs<Int32ArrayType>(k_BoundsFaceLabelsPath).getDataStoreRef();
  faceLabelsStore[0] = 0;
  faceLabelsStore[1] = 0;

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(k_BoundsFaceLabelsPath));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(k_BoundsFaceLabelsPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(k_BoundsFaceNormalsPath));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(k_BoundsFaceNormalsPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(k_BoundsEulerAnglesPath));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(k_BoundsEulerAnglesPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(k_BoundsFeaturePhasesPath));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(k_BoundsFeaturePhasesPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(k_BoundsCrystalStructuresPath));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(k_BoundsCrystalStructuresPath));

  ComputeFaceIPFColoringFilter filter;
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(k_BoundsFaceLabelsPath.replaceName("First Bounds Colors")));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(k_BoundsFaceLabelsPath.replaceName("First Bounds Colors")));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(k_BoundsFaceLabelsPath.replaceName("Second Bounds Colors")));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(k_BoundsFaceLabelsPath.replaceName("Second Bounds Colors")));

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ComputeFaceIPFColoringFilter: Invalid filter execution", "[OrientationAnalysis][ComputeFaceIPFColoringFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_Small_IN100_GBCD.tar.gz", "6_6_Small_IN100_GBCD");

  // Read the Small IN100 Data set
  auto baseDataFilePath = fs::path(fmt::format("{}/6_6_Small_IN100_GBCD/6_6_Small_IN100_GBCD.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);

  // Instantiate the filter, a DataStructure object and an Arguments Object
  ComputeFaceIPFColoringFilter filter;
  Arguments args;

  SECTION("Inconsistent face data tuple dimensions")
  {
    args.insertOrAssign(ComputeFaceIPFColoringFilter::k_SurfaceMeshFaceLabelsArrayPath_Key, std::make_any<DataPath>(FaceLabels));
    args.insertOrAssign(ComputeFaceIPFColoringFilter::k_SurfaceMeshFaceNormalsArrayPath_Key, std::make_any<DataPath>(AvgQuatsPath));
    args.insertOrAssign(ComputeFaceIPFColoringFilter::k_FeatureEulerAnglesArrayPath_Key, std::make_any<DataPath>(AvgEulerAnglesPath));
    args.insertOrAssign(ComputeFaceIPFColoringFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(FeaturePhasesPath));
    args.insertOrAssign(ComputeFaceIPFColoringFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(CrystalStructurePath));
  }
  SECTION("Inconsistent cell data tuple dimensions")
  {
    args.insertOrAssign(ComputeFaceIPFColoringFilter::k_SurfaceMeshFaceLabelsArrayPath_Key, std::make_any<DataPath>(FaceLabels));
    args.insertOrAssign(ComputeFaceIPFColoringFilter::k_SurfaceMeshFaceNormalsArrayPath_Key, std::make_any<DataPath>(FaceNormals));
    args.insertOrAssign(ComputeFaceIPFColoringFilter::k_FeatureEulerAnglesArrayPath_Key, std::make_any<DataPath>(AvgEulerAnglesPath));
    args.insertOrAssign(ComputeFaceIPFColoringFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(FaceAreas));
    args.insertOrAssign(ComputeFaceIPFColoringFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(CrystalStructurePath));
  }

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

// -----------------------------------------------------------------------------
// This plumbing test routes k_ColorKey_Key through executeImpl to the selected ebsdlib::ColorKeyKind.
// EbsdLib's ColorKeyKindTest verifies per-Laue-class correctness for TSL, PUCM, and Nolze-Hielscher.
// This test verifies that each nondefault choice produces different output from TSL for the same input.
TEST_CASE("OrientationAnalysis::ComputeFaceIPFColoringFilter: ColorKey choice reaches algorithm", "[OrientationAnalysis][ComputeFaceIPFColoringFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_Small_IN100_GBCD.tar.gz", "6_6_Small_IN100_GBCD");

  auto baseDataFilePath = fs::path(fmt::format("{}/6_6_Small_IN100_GBCD/6_6_Small_IN100_GBCD.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(FaceLabels));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(FaceLabels));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(FaceNormals));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(FaceNormals));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(AvgEulerAnglesPath));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(AvgEulerAnglesPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(FeaturePhasesPath));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(FeaturePhasesPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(CrystalStructurePath));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(CrystalStructurePath));

  // Run the filter once per kind, writing into uniquely-named output arrays.
  auto runWithKind = [&](ChoicesParameter::ValueType kindIndex, const std::string& firstName, const std::string& secondName) {
    ComputeFaceIPFColoringFilter filter;
    Arguments args;
    args.insertOrAssign(ComputeFaceIPFColoringFilter::k_SurfaceMeshFaceLabelsArrayPath_Key, std::make_any<DataPath>(FaceLabels));
    args.insertOrAssign(ComputeFaceIPFColoringFilter::k_SurfaceMeshFaceNormalsArrayPath_Key, std::make_any<DataPath>(FaceNormals));
    args.insertOrAssign(ComputeFaceIPFColoringFilter::k_FeatureEulerAnglesArrayPath_Key, std::make_any<DataPath>(AvgEulerAnglesPath));
    args.insertOrAssign(ComputeFaceIPFColoringFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(FeaturePhasesPath));
    args.insertOrAssign(ComputeFaceIPFColoringFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(CrystalStructurePath));
    args.insertOrAssign(ComputeFaceIPFColoringFilter::k_FirstFaceIPFColorsArrayName_Key, std::make_any<std::string>(firstName));
    args.insertOrAssign(ComputeFaceIPFColoringFilter::k_SecondFaceIPFColorsArrayName_Key, std::make_any<std::string>(secondName));
    args.insertOrAssign(ComputeFaceIPFColoringFilter::k_ColorKey_Key, std::make_any<ChoicesParameter::ValueType>(kindIndex));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    const DataPath firstColorsPath = FaceLabels.replaceName(firstName);
    const DataPath secondColorsPath = FaceLabels.replaceName(secondName);
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(firstColorsPath));
    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(firstColorsPath));
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(secondColorsPath));
    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(secondColorsPath));
  };

  runWithKind(0, "FirstIPF_TSL", "SecondIPF_TSL");
  runWithKind(1, "FirstIPF_PUCM", "SecondIPF_PUCM");
  runWithKind(2, "FirstIPF_NH", "SecondIPF_NH");

  const auto& tslFirst = dataStructure.getDataRefAs<UInt8ArrayType>(FaceDataGroup.createChildPath("FirstIPF_TSL"));
  const auto& pucmFirst = dataStructure.getDataRefAs<UInt8ArrayType>(FaceDataGroup.createChildPath("FirstIPF_PUCM"));
  const auto& nhFirst = dataStructure.getDataRefAs<UInt8ArrayType>(FaceDataGroup.createChildPath("FirstIPF_NH"));

  REQUIRE(tslFirst.getSize() == pucmFirst.getSize());
  REQUIRE(tslFirst.getSize() == nhFirst.getSize());

  // Sanity: at least one tuple must differ between TSL and each other kind. If
  // the switch in executeImpl ever silently collapsed every kind onto TSL,
  // these arrays would be identical.
  REQUIRE(!std::equal(tslFirst.cbegin(), tslFirst.cend(), pucmFirst.cbegin()));
  REQUIRE(!std::equal(tslFirst.cbegin(), tslFirst.cend(), nhFirst.cbegin()));
}

TEST_CASE("OrientationAnalysis::ComputeFaceIPFColoringFilter: SIMPL Backwards Compatibility", "[OrientationAnalysis][ComputeFaceIPFColoringFilter][BackwardsCompatibility]")
{
  auto app = Application::GetOrCreateInstance();
  unit_test::LoadPlugins();
  auto* filterListPtr = app->getFilterList();

  const fs::path conversionDir = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion";

  const std::vector<std::pair<std::string, fs::path>> fixtures = {
      {"SIMPL 6.5 (UUID)", conversionDir / "6_5" / "ComputeFaceIPFColoringFilter.json"},
      {"SIMPL 6.4 (Filter_Name)", conversionDir / "6_4" / "ComputeFaceIPFColoringFilter.json"},
  };

  for(const auto& [label, fixturePath] : fixtures)
  {
    DYNAMIC_SECTION(label)
    {
      auto pipelineResult = Pipeline::FromSIMPLFile(fixturePath, filterListPtr);
      REQUIRE(pipelineResult.valid());

      auto& pipeline = pipelineResult.value();
      REQUIRE(pipeline.size() == 1);

      auto* pipelineFilterPtr = dynamic_cast<PipelineFilter*>(pipeline.at(0));
      REQUIRE(pipelineFilterPtr != nullptr);

      const IFilter* filterPtr = pipelineFilterPtr->getFilter();
      REQUIRE(filterPtr != nullptr);
      REQUIRE(filterPtr->uuid() == FilterTraits<ComputeFaceIPFColoringFilter>::uuid);

      CHECK(pipelineFilterPtr->getComments().empty());

      const Arguments args = pipelineFilterPtr->getArguments();
      CHECK(args.value<DataPath>(ComputeFaceIPFColoringFilter::k_SurfaceMeshFaceLabelsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<DataPath>(ComputeFaceIPFColoringFilter::k_SurfaceMeshFaceNormalsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<DataPath>(ComputeFaceIPFColoringFilter::k_FeatureEulerAnglesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<DataPath>(ComputeFaceIPFColoringFilter::k_FeaturePhasesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<DataPath>(ComputeFaceIPFColoringFilter::k_CrystalStructuresArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<std::string>(ComputeFaceIPFColoringFilter::k_FirstFaceIPFColorsArrayName_Key) == "TestName");
    }
  }
}
