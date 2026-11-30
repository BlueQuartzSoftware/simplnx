#include "OrientationAnalysis/Filters/Algorithms/ComputeKernelAvgMisorientationsScanline.hpp"
#include "OrientationAnalysis/Filters/ComputeKernelAvgMisorientationsFilter.hpp"
#include "OrientationAnalysis/OrientationAnalysis_test_dirs.hpp"

#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <EbsdLib/Core/EbsdLibConstants.h>

#include <algorithm>
#include <catch2/catch.hpp>
#include <fmt/format.h>
#include <nonstd/span.hpp>

#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <numbers>

namespace fs = std::filesystem;
using namespace nx::core;
using namespace nx::core::constants;
using namespace nx::core::unit_test;

namespace
{
/**
 * @class CacheMemoryBudgetSentinel
 * @brief Restores the shared cache budget after a bounded-cache test.
 *
 * The sentinel clears cached state before it changes or restores the budget.
 */
class CacheMemoryBudgetSentinel
{
public:
  explicit CacheMemoryBudgetSentinel(uint64 budget)
  : m_Manager(CacheMemoryBudgetManager::Instance())
  , m_PreviousBudget(m_Manager.budgetBytes())
  {
    m_Manager.clear();
    m_Manager.setBudgetBytes(budget);
  }

  ~CacheMemoryBudgetSentinel()
  {
    m_Manager.clear();
    m_Manager.setBudgetBytes(m_PreviousBudget);
  }

  CacheMemoryBudgetSentinel(const CacheMemoryBudgetSentinel&) = delete;
  CacheMemoryBudgetSentinel(CacheMemoryBudgetSentinel&&) noexcept = delete;
  CacheMemoryBudgetSentinel& operator=(const CacheMemoryBudgetSentinel&) = delete;
  CacheMemoryBudgetSentinel& operator=(CacheMemoryBudgetSentinel&&) noexcept = delete;

private:
  CacheMemoryBudgetManager& m_Manager;
  uint64 m_PreviousBudget = 0;
};

namespace analytical_fixtures
{
const std::string k_GeomName = "ImageGeometry";
const DataPath k_ImageGeomPath = DataPath({k_GeomName});
const DataPath k_CellDataPath = k_ImageGeomPath.createChildPath("CellData");
const DataPath k_EnsembleDataPath = k_ImageGeomPath.createChildPath("EnsembleData");

const std::string k_FeatureIdsName = "FeatureIds";
const std::string k_CellPhasesName = "Phases";
const std::string k_QuatsName = "Quats";
const std::string k_CrystalStructuresName = "CrystalStructures";

const std::string k_KAMOutName = "KernelAverageMisorientationsOut";

std::array<float32, 4> QuatFromPhi1Deg(float32 phi1Deg)
{
  const float32 halfAngleRad = (phi1Deg * 0.5f) * std::numbers::pi_v<float> / 180.0f;
  return {0.0f, 0.0f, std::sin(halfAngleRad), std::cos(halfAngleRad)};
}

/**
 * @struct FixtureData
 * @brief Holds the arrays for one analytical KAM fixture.
 */
struct FixtureData
{
  DataStructure ds;
  ImageGeom* geom = nullptr;
  AttributeMatrix* cell_am = nullptr;
  AttributeMatrix* ensemble_am = nullptr;
  Int32ArrayType* feature_ids = nullptr;
  Int32ArrayType* cell_phases = nullptr;
  Float32ArrayType* quats = nullptr;
  UInt32ArrayType* crystal_structures = nullptr;
  usize total_cells = 0;
};

// Build valid image, cell, and ensemble arrays. Cells start in feature and
// phase one with identity quaternions. Ensemble index one is Cubic_High.
FixtureData CreateScaffold(usize nX, usize ny, usize nz, usize numCrystalStructures = 2)
{
  FixtureData td;
  td.total_cells = nX * ny * nz;

  td.geom = ImageGeom::Create(td.ds, k_GeomName);
  REQUIRE(td.geom->setSpacing({1.0f, 1.0f, 1.0f}).valid());
  REQUIRE(td.geom->setOrigin({0.0f, 0.0f, 0.0f}).valid());
  td.geom->setDimensions({nX, ny, nz});

  td.cell_am = AttributeMatrix::Create(td.ds, "CellData", ShapeType{nz, ny, nX}, td.geom->getId());
  td.ensemble_am = AttributeMatrix::Create(td.ds, "EnsembleData", ShapeType{numCrystalStructures}, td.geom->getId());

  td.feature_ids = CreateTestDataArray<int32>(td.ds, k_FeatureIdsName, {nz, ny, nX}, {1}, td.cell_am->getId());
  td.cell_phases = CreateTestDataArray<int32>(td.ds, k_CellPhasesName, {nz, ny, nX}, {1}, td.cell_am->getId());
  td.quats = CreateTestDataArray<float32>(td.ds, k_QuatsName, {nz, ny, nX}, {4}, td.cell_am->getId());
  td.crystal_structures = CreateTestDataArray<uint32>(td.ds, k_CrystalStructuresName, {numCrystalStructures}, {1}, td.ensemble_am->getId());

  for(usize i = 0; i < td.total_cells; ++i)
  {
    (*td.feature_ids)[i] = 1;
    (*td.cell_phases)[i] = 1;
    (*td.quats)[i * 4 + 0] = 0.0f;
    (*td.quats)[i * 4 + 1] = 0.0f;
    (*td.quats)[i * 4 + 2] = 0.0f;
    (*td.quats)[i * 4 + 3] = 1.0f;
  }
  (*td.crystal_structures)[0] = 999u;
  if(numCrystalStructures > 1)
  {
    (*td.crystal_structures)[1] = 1u;
  }
  return td;
}

void SetCellQuat(FixtureData& td, usize cellIdx, const std::array<float32, 4>& q)
{
  (*td.quats)[cellIdx * 4 + 0] = q[0];
  (*td.quats)[cellIdx * 4 + 1] = q[1];
  (*td.quats)[cellIdx * 4 + 2] = q[2];
  (*td.quats)[cellIdx * 4 + 3] = q[3];
}

Arguments BuildArgs(const std::vector<int32>& kernelRadius, bool useFeatureIds = true)
{
  Arguments args;
  args.insertOrAssign(ComputeKernelAvgMisorientationsFilter::k_KernelSize_Key, std::make_any<VectorInt32ParameterType::ValueType>(kernelRadius));
  args.insertOrAssign(ComputeKernelAvgMisorientationsFilter::k_UseFeatureIds_Key, std::make_any<bool>(useFeatureIds));
  args.insertOrAssign(ComputeKernelAvgMisorientationsFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(k_ImageGeomPath));
  args.insertOrAssign(ComputeKernelAvgMisorientationsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(k_CellDataPath.createChildPath(k_FeatureIdsName)));
  args.insertOrAssign(ComputeKernelAvgMisorientationsFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(k_CellDataPath.createChildPath(k_CellPhasesName)));
  args.insertOrAssign(ComputeKernelAvgMisorientationsFilter::k_QuatsArrayPath_Key, std::make_any<DataPath>(k_CellDataPath.createChildPath(k_QuatsName)));
  args.insertOrAssign(ComputeKernelAvgMisorientationsFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(k_EnsembleDataPath.createChildPath(k_CrystalStructuresName)));
  args.insertOrAssign(ComputeKernelAvgMisorientationsFilter::k_KernelAverageMisorientationsArrayName_Key, std::make_any<std::string>(k_KAMOutName));
  return args;
}

const Float32ArrayType& GetOutputKAM(const DataStructure& dataStructure)
{
  return dataStructure.getDataRefAs<Float32ArrayType>(k_CellDataPath.createChildPath(k_KAMOutName));
}
} // namespace analytical_fixtures

analytical_fixtures::FixtureData CreateOocFixture(usize nX, usize ny, usize nz)
{
  analytical_fixtures::FixtureData td;
  td.total_cells = nX * ny * nz;
  const ShapeType tupleShape = {nz, ny, nX};

  td.geom = ImageGeom::Create(td.ds, analytical_fixtures::k_GeomName);
  REQUIRE(td.geom->setSpacing({1.0F, 1.0F, 1.0F}).valid());
  REQUIRE(td.geom->setOrigin({0.0F, 0.0F, 0.0F}).valid());
  td.geom->setDimensions({nX, ny, nz});

  td.cell_am = AttributeMatrix::Create(td.ds, "CellData", tupleShape, td.geom->getId());
  td.geom->setCellData(*td.cell_am);
  td.ensemble_am = AttributeMatrix::Create(td.ds, "EnsembleData", {2}, td.geom->getId());

  auto featureIdsStore = data_store_utilities::CreateDataStore<int32>(td.ds, analytical_fixtures::k_CellDataPath.createChildPath(analytical_fixtures::k_FeatureIdsName), tupleShape, {1});
  td.feature_ids = Int32ArrayType::Create(td.ds, analytical_fixtures::k_FeatureIdsName, featureIdsStore, td.cell_am->getId());

  auto phasesStore = data_store_utilities::CreateDataStore<int32>(td.ds, analytical_fixtures::k_CellDataPath.createChildPath(analytical_fixtures::k_CellPhasesName), tupleShape, {1});
  td.cell_phases = Int32ArrayType::Create(td.ds, analytical_fixtures::k_CellPhasesName, phasesStore, td.cell_am->getId());

  auto quatsStore = data_store_utilities::CreateDataStore<float32>(td.ds, analytical_fixtures::k_CellDataPath.createChildPath(analytical_fixtures::k_QuatsName), tupleShape, {4});
  td.quats = Float32ArrayType::Create(td.ds, analytical_fixtures::k_QuatsName, quatsStore, td.cell_am->getId());

  auto crystalStructuresStore = data_store_utilities::CreateDataStore<uint32>(td.ds, analytical_fixtures::k_EnsembleDataPath.createChildPath(analytical_fixtures::k_CrystalStructuresName), {2}, {1});
  td.crystal_structures = UInt32ArrayType::Create(td.ds, analytical_fixtures::k_CrystalStructuresName, crystalStructuresStore, td.ensemble_am->getId());

  REQUIRE(td.feature_ids != nullptr);
  REQUIRE(td.cell_phases != nullptr);
  REQUIRE(td.quats != nullptr);
  REQUIRE(td.crystal_structures != nullptr);
  return td;
}
} // namespace

// Analytical and invariant fixtures replace the archived KAM output because it
// is a circular oracle. The shared archive remains for other filter tests. See
// vv/provenance/ComputeKernelAvgMisorientationsFilter.md.

TEST_CASE("OrientationAnalysis::ComputeKernelAvgMisorientations: Working Set Plan", "[OrientationAnalysis][ComputeKernelAvgMisorientationsFilter]")
{
  const DataPath geomPath({"ImageGeometry"});

  SECTION("normal kernel selects rolling window")
  {
    auto result = CreateComputeKernelAvgMisorientationsWorkingSet(SizeVec3Type{200, 200, 200}, {1, 1, 1}, 1024ULL * 1024ULL * 1024ULL, 0, geomPath);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(result.value().use_rolling_window);
    REQUIRE(result.value().window_slices == 3);
    REQUIRE(result.value().rolling_bytes == 3040000);
    REQUIRE(result.value().rolling_bytes <= result.value().cap_bytes);
  }

  SECTION("live cache use reduces the algorithm cap")
  {
    auto result = CreateComputeKernelAvgMisorientationsWorkingSet(SizeVec3Type{1, 1, 1}, {0, 0, 0}, 1024, 768, geomPath);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(result.value().cap_bytes == 128);
  }

  SECTION("large window selects bounded blocks")
  {
    auto result = CreateComputeKernelAvgMisorientationsWorkingSet(SizeVec3Type{64, 64, 5}, {0, 0, 4}, 1024ULL * 1024ULL, 0, geomPath);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE_FALSE(result.value().use_rolling_window);
    REQUIRE(result.value().cap_bytes == 262144);
    REQUIRE(result.value().rolling_bytes == 507904);
    // Keep blocks aligned to complete X rows and provide eight fully
    // associative slots for the five active Z-row blocks. This prevents the
    // bounded fallback from evicting every input block for each focal tuple.
    REQUIRE(result.value().block_tuples == 1280);
    REQUIRE(result.value().cache_slots == 8);
  }

  SECTION("slice tuple overflow reports complete context")
  {
    constexpr uint64 k_Budget = 1024ULL * 1024ULL * 1024ULL;
    constexpr usize k_MaxSize = std::numeric_limits<usize>::max();
    auto result = CreateComputeKernelAvgMisorientationsWorkingSet(SizeVec3Type{k_MaxSize, 2, 1}, {1, 1, 1}, k_Budget, 0, geomPath);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    REQUIRE(result.errors()[0].code == -67200);
    const std::string expectedMessage =
        fmt::format("Compute Kernel Average Misorientations cannot size its working set for Image Geometry 'ImageGeometry' with dimensions (Z=1, Y=2, X={}) and kernel radius (1, 1, 1) "
                    "under cache budget 1073741824 bytes because the slice tuple count overflows.",
                    k_MaxSize);
    CHECK(result.errors()[0].message == expectedMessage);
  }
}

TEST_CASE("OrientationAnalysis::ComputeKernelAvgMisorientations: Working Set Input Validation", "[OrientationAnalysis][ComputeKernelAvgMisorientationsFilter]")
{
  const DataPath geomPath({"ImageGeometry"});
  constexpr int32 k_InputError = -67202;

  SECTION("oversized kernel is rejected")
  {
    auto result = CreateComputeKernelAvgMisorientationsWorkingSet(SizeVec3Type{4, 5, 6}, {1, 2, 3, 4}, 4096, 0, geomPath);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    REQUIRE(result.errors()[0].code == k_InputError);
    CHECK(result.errors()[0].message ==
          "Compute Kernel Average Misorientations cannot size its working set for Image Geometry 'ImageGeometry' with dimensions (Z=6, Y=5, X=4) under cache budget 4096 bytes because kernel "
          "radius must contain exactly 3 values (X, Y, Z), but 4 values were provided: [1, 2, 3, 4].");
  }

  SECTION("negative kernel radius is rejected as invalid input")
  {
    auto result = CreateComputeKernelAvgMisorientationsWorkingSet(SizeVec3Type{4, 5, 6}, {1, -2, 3}, 4096, 0, geomPath);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    REQUIRE(result.errors()[0].code == k_InputError);
    CHECK(result.errors()[0].message ==
          "Compute Kernel Average Misorientations cannot size its working set for Image Geometry 'ImageGeometry' with dimensions (Z=6, Y=5, X=4) and kernel radius (1, -2, 3) under cache "
          "budget 4096 bytes because all kernel radii must be nonnegative.");
  }

  SECTION("INT32_MAX radii remain valid")
  {
    constexpr int32 k_MaxRadius = std::numeric_limits<int32>::max();
    auto result = CreateComputeKernelAvgMisorientationsWorkingSet(SizeVec3Type{1, 1, 1}, {k_MaxRadius, k_MaxRadius, k_MaxRadius}, 1024, 0, geomPath);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(result.value().cap_bytes == 256);
    REQUIRE(result.value().slice_tuples == 1);
    REQUIRE(result.value().window_slices == 1);
    REQUIRE(result.value().rolling_bytes == 28);
    REQUIRE(result.value().use_rolling_window);
  }

  SECTION("short kernel is rejected before indexing")
  {
    const VectorInt32ParameterType::ValueType kernelSize = {1, 2};
    auto result = CreateComputeKernelAvgMisorientationsWorkingSet(SizeVec3Type{4, 5, 6}, kernelSize, 4096, 0, geomPath);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    REQUIRE(result.errors()[0].code == k_InputError);
    CHECK(result.errors()[0].message ==
          "Compute Kernel Average Misorientations cannot size its working set for Image Geometry 'ImageGeometry' with dimensions (Z=6, Y=5, X=4) under cache budget 4096 bytes because kernel "
          "radius must contain exactly 3 values (X, Y, Z), but 2 values were provided: [1, 2].");
  }
}

TEST_CASE("OrientationAnalysis::ComputeKernelAvgMisorientations: Working Set Budget Boundaries", "[OrientationAnalysis][ComputeKernelAvgMisorientationsFilter]")
{
  const DataPath geomPath({"ImageGeometry"});

  SECTION("zero budget uses irreducible fallback")
  {
    auto result = CreateComputeKernelAvgMisorientationsWorkingSet(SizeVec3Type{1, 1, 1}, {0, 0, 0}, 0, 0, geomPath);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(result.value().cap_bytes == 0);
    REQUIRE(result.value().rolling_bytes == 28);
    REQUIRE_FALSE(result.value().use_rolling_window);
    REQUIRE(result.value().block_tuples == 1);
    REQUIRE(result.value().cache_slots == 1);
  }

  SECTION("cache use at or above budget leaves no policy cap")
  {
    auto fullyUsedResult = CreateComputeKernelAvgMisorientationsWorkingSet(SizeVec3Type{1, 1, 1}, {0, 0, 0}, 1024, 1024, geomPath);
    SIMPLNX_RESULT_REQUIRE_VALID(fullyUsedResult);
    REQUIRE(fullyUsedResult.value().cap_bytes == 0);
    REQUIRE_FALSE(fullyUsedResult.value().use_rolling_window);
    REQUIRE(fullyUsedResult.value().block_tuples == 1);
    REQUIRE(fullyUsedResult.value().cache_slots == 1);

    auto overusedResult = CreateComputeKernelAvgMisorientationsWorkingSet(SizeVec3Type{1, 1, 1}, {0, 0, 0}, 1024, 2048, geomPath);
    SIMPLNX_RESULT_REQUIRE_VALID(overusedResult);
    REQUIRE(overusedResult.value().cap_bytes == 0);
    REQUIRE_FALSE(overusedResult.value().use_rolling_window);
    REQUIRE(overusedResult.value().block_tuples == 1);
    REQUIRE(overusedResult.value().cache_slots == 1);
  }

  SECTION("cap below one tuple keeps fixed executor overhead")
  {
    auto result = CreateComputeKernelAvgMisorientationsWorkingSet(SizeVec3Type{1, 1, 1}, {0, 0, 0}, 100, 0, geomPath);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(result.value().cap_bytes == 25);
    REQUIRE(result.value().rolling_bytes == 28);
    REQUIRE_FALSE(result.value().use_rolling_window);
    REQUIRE(result.value().block_tuples == 1);
    REQUIRE(result.value().cache_slots == 1);
  }

  SECTION("zero dimensions have an empty rolling working set")
  {
    auto result = CreateComputeKernelAvgMisorientationsWorkingSet(SizeVec3Type{0, 0, 0}, {0, 0, 0}, 0, 0, geomPath);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(result.value().cap_bytes == 0);
    REQUIRE(result.value().slice_tuples == 0);
    REQUIRE(result.value().window_slices == 0);
    REQUIRE(result.value().rolling_bytes == 0);
    REQUIRE(result.value().use_rolling_window);
    REQUIRE(result.value().block_tuples == 1);
    REQUIRE(result.value().cache_slots == 1);
  }
}

TEST_CASE("OrientationAnalysis::ComputeKernelAvgMisorientations: Working Set Overflow Boundaries", "[OrientationAnalysis][ComputeKernelAvgMisorientationsFilter]")
{
  const DataPath geomPath({"ImageGeometry"});
  constexpr int32 k_OverflowError = -67200;
  constexpr uint64 k_Budget = 4096;
  constexpr usize k_MaxSize = std::numeric_limits<usize>::max();
  constexpr uint64 k_MaxBytes = std::numeric_limits<uint64>::max();
  constexpr uint64 k_InputBytesPerTuple = 24;
  constexpr uint64 k_FocalAndOutputBytesPerTuple = 4;
  constexpr uint64 k_TotalRollingBytesPerTuple = k_InputBytesPerTuple + k_FocalAndOutputBytesPerTuple;

  constexpr bool k_CanRepresentInputByteOverflow = k_MaxSize > k_MaxBytes / k_InputBytesPerTuple;
  constexpr bool k_CanRepresentFocalByteOverflow = k_MaxSize > k_MaxBytes / k_FocalAndOutputBytesPerTuple;
  constexpr bool k_CanRepresentTotalRollingOverflow = k_MaxSize > k_MaxBytes / k_TotalRollingBytesPerTuple;
  constexpr uint64 k_MaxDimensionRollingBytes = !k_CanRepresentTotalRollingOverflow ? static_cast<uint64>(k_MaxSize) * k_TotalRollingBytesPerTuple : 0;
  constexpr uint64 k_MaxDimensionFocalBytes = !k_CanRepresentFocalByteOverflow ? static_cast<uint64>(k_MaxSize) * k_FocalAndOutputBytesPerTuple : 0;

  const auto expectedOverflowMessage = [](const SizeVec3Type& dimensions, const char* quantity) {
    return fmt::format(
        "Compute Kernel Average Misorientations cannot size its working set for Image Geometry 'ImageGeometry' with dimensions (Z={}, Y={}, X={}) and kernel radius (0, 0, 0) under cache budget "
        "4096 bytes because {} overflows.",
        dimensions[2], dimensions[1], dimensions[0], quantity);
  };

  SECTION("total tuple count overflow")
  {
    const SizeVec3Type dimensions = {2, k_MaxSize / 2, 2};
    auto result = CreateComputeKernelAvgMisorientationsWorkingSet(dimensions, {0, 0, 0}, k_Budget, 0, geomPath);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    REQUIRE(result.errors()[0].code == k_OverflowError);
    CHECK(result.errors()[0].message == expectedOverflowMessage(dimensions, "the total tuple count"));
  }

  SECTION("total quaternion value count overflow")
  {
    const SizeVec3Type dimensions = {1, 1, k_MaxSize};
    auto result = CreateComputeKernelAvgMisorientationsWorkingSet(dimensions, {0, 0, 0}, k_Budget, 0, geomPath);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    REQUIRE(result.errors()[0].code == k_OverflowError);
    const std::string overflowedQuantity = fmt::format("the total quaternion value count ({} tuples * 4 components)", k_MaxSize);
    CHECK(result.errors()[0].message == expectedOverflowMessage(dimensions, overflowedQuantity.c_str()));
  }

  SECTION("rolling input byte count overflow")
  {
    if constexpr(k_CanRepresentInputByteOverflow)
    {
      const SizeVec3Type dimensions = {static_cast<usize>(k_MaxBytes / k_InputBytesPerTuple + 1), 1, 1};
      auto result = CreateComputeKernelAvgMisorientationsWorkingSet(dimensions, {0, 0, 0}, k_Budget, 0, geomPath);
      SIMPLNX_RESULT_REQUIRE_INVALID(result);
      REQUIRE(result.errors().size() == 1);
      REQUIRE(result.errors()[0].code == k_OverflowError);
      CHECK(result.errors()[0].message == expectedOverflowMessage(dimensions, "the rolling-window input byte count"));
    }
    else if constexpr(!k_CanRepresentTotalRollingOverflow)
    {
      const SizeVec3Type dimensions = {k_MaxSize, 1, 1};
      auto result = CreateComputeKernelAvgMisorientationsWorkingSet(dimensions, {0, 0, 0}, k_Budget, 0, geomPath);
      SIMPLNX_RESULT_REQUIRE_VALID(result);
      REQUIRE(result.value().cap_bytes == 1024);
      REQUIRE(result.value().slice_tuples == k_MaxSize);
      REQUIRE(result.value().window_slices == 1);
      REQUIRE(result.value().rolling_bytes == k_MaxDimensionRollingBytes);
      REQUIRE(result.value().use_rolling_window == (k_MaxDimensionRollingBytes <= result.value().cap_bytes));
      REQUIRE(result.value().block_tuples >= 1);
      REQUIRE(result.value().cache_slots >= 1);
    }
    else
    {
      const SizeVec3Type dimensions = {k_MaxSize, 1, 1};
      auto result = CreateComputeKernelAvgMisorientationsWorkingSet(dimensions, {0, 0, 0}, k_Budget, 0, geomPath);
      SIMPLNX_RESULT_REQUIRE_INVALID(result);
      REQUIRE(result.errors().size() == 1);
      REQUIRE(result.errors()[0].code == k_OverflowError);
      CHECK(result.errors()[0].message == expectedOverflowMessage(dimensions, "the total rolling byte count"));
    }
  }

  SECTION("focal and output byte count overflow")
  {
    if constexpr(k_CanRepresentFocalByteOverflow)
    {
      const SizeVec3Type dimensions = {static_cast<usize>(k_MaxBytes / k_FocalAndOutputBytesPerTuple + 1), 1, 0};
      auto result = CreateComputeKernelAvgMisorientationsWorkingSet(dimensions, {0, 0, 0}, k_Budget, 0, geomPath);
      SIMPLNX_RESULT_REQUIRE_INVALID(result);
      REQUIRE(result.errors().size() == 1);
      REQUIRE(result.errors()[0].code == k_OverflowError);
      CHECK(result.errors()[0].message == expectedOverflowMessage(dimensions, "the focal/output byte count"));
    }
    else
    {
      const SizeVec3Type dimensions = {k_MaxSize, 1, 0};
      auto result = CreateComputeKernelAvgMisorientationsWorkingSet(dimensions, {0, 0, 0}, k_Budget, 0, geomPath);
      SIMPLNX_RESULT_REQUIRE_VALID(result);
      REQUIRE(result.value().cap_bytes == 1024);
      REQUIRE(result.value().slice_tuples == k_MaxSize);
      REQUIRE(result.value().window_slices == 0);
      REQUIRE(result.value().rolling_bytes == k_MaxDimensionFocalBytes);
      REQUIRE(result.value().use_rolling_window == (k_MaxDimensionFocalBytes <= result.value().cap_bytes));
      REQUIRE(result.value().block_tuples >= 1);
      REQUIRE(result.value().cache_slots >= 1);
    }
  }

  SECTION("total rolling byte count overflow")
  {
    if constexpr(k_CanRepresentTotalRollingOverflow)
    {
      const SizeVec3Type dimensions = {static_cast<usize>(k_MaxBytes / k_TotalRollingBytesPerTuple + 1), 1, 1};
      auto result = CreateComputeKernelAvgMisorientationsWorkingSet(dimensions, {0, 0, 0}, k_Budget, 0, geomPath);
      SIMPLNX_RESULT_REQUIRE_INVALID(result);
      REQUIRE(result.errors().size() == 1);
      REQUIRE(result.errors()[0].code == k_OverflowError);
      CHECK(result.errors()[0].message == expectedOverflowMessage(dimensions, "the total rolling byte count"));
    }
    else
    {
      const SizeVec3Type dimensions = {k_MaxSize, 1, 1};
      auto result = CreateComputeKernelAvgMisorientationsWorkingSet(dimensions, {0, 0, 0}, k_Budget, 0, geomPath);
      SIMPLNX_RESULT_REQUIRE_VALID(result);
      REQUIRE(result.value().cap_bytes == 1024);
      REQUIRE(result.value().slice_tuples == k_MaxSize);
      REQUIRE(result.value().window_slices == 1);
      REQUIRE(result.value().rolling_bytes == k_MaxDimensionRollingBytes);
      REQUIRE(result.value().use_rolling_window == (k_MaxDimensionRollingBytes <= result.value().cap_bytes));
      REQUIRE(result.value().block_tuples >= 1);
      REQUIRE(result.value().cache_slots >= 1);
    }
  }
}

TEST_CASE("OrientationAnalysis::ComputeKernelAvgMisorientationsFilter: Scanline Handles Maximum Kernel Radius", "[OrientationAnalysis][ComputeKernelAvgMisorientationsFilter][Scanline]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  analytical_fixtures::FixtureData td = analytical_fixtures::CreateScaffold(1, 1, 1);
  constexpr int32 k_MaxRadius = std::numeric_limits<int32>::max();

  ComputeKernelAvgMisorientationsFilter filter;
  Arguments args = analytical_fixtures::BuildArgs({k_MaxRadius, k_MaxRadius, k_MaxRadius});

  auto preflightResult = filter.preflight(td.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, td.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const Float32ArrayType* kamPtr = nullptr;
  REQUIRE_NOTHROW(kamPtr = &analytical_fixtures::GetOutputKAM(td.ds));
  REQUIRE(kamPtr != nullptr);
  REQUIRE(kamPtr->getNumberOfTuples() == 1);
  CHECK((*kamPtr)[0] == 0.0f);
}

TEST_CASE("OrientationAnalysis::ComputeKernelAvgMisorientationsFilter: Scanline Handles Empty Image Geometry", "[OrientationAnalysis][ComputeKernelAvgMisorientationsFilter][Scanline]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const std::array<SizeVec3Type, 3> emptyDimensions = {SizeVec3Type{0, 1, 1}, SizeVec3Type{1, 0, 1}, SizeVec3Type{1, 1, 0}};
  for(const SizeVec3Type& dimensions : emptyDimensions)
  {
    DYNAMIC_SECTION("dimensions = " << dimensions[0] << " x " << dimensions[1] << " x " << dimensions[2])
    {
      analytical_fixtures::FixtureData td = analytical_fixtures::CreateScaffold(dimensions[0], dimensions[1], dimensions[2]);

      ComputeKernelAvgMisorientationsFilter filter;
      Arguments args = analytical_fixtures::BuildArgs({1, 1, 1});

      auto preflightResult = filter.preflight(td.ds, args);
      SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
      auto executeResult = scope.executeFilter(filter, td.ds, args);
      SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

      const Float32ArrayType* kamPtr = nullptr;
      REQUIRE_NOTHROW(kamPtr = &analytical_fixtures::GetOutputKAM(td.ds));
      REQUIRE(kamPtr != nullptr);
      CHECK(kamPtr->getNumberOfTuples() == 0);
    }
  }
}

TEST_CASE("OrientationAnalysis::ComputeKernelAvgMisorientationsFilter: SIMPL Backwards Compatibility", "[OrientationAnalysis][ComputeKernelAvgMisorientationsFilter][BackwardsCompatibility]")
{
  auto app = Application::GetOrCreateInstance();
  unit_test::LoadPlugins();
  auto* filterListPtr = app->getFilterList();

  const fs::path conversionDir = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion";

  const std::vector<std::pair<std::string, fs::path>> fixtures = {
      {"SIMPL 6.5 (UUID)", conversionDir / "6_5" / "ComputeKernelAvgMisorientationsFilter.json"},
      {"SIMPL 6.4 (Filter_Name)", conversionDir / "6_4" / "ComputeKernelAvgMisorientationsFilter.json"},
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
      REQUIRE(filterPtr->uuid() == FilterTraits<ComputeKernelAvgMisorientationsFilter>::uuid);

      CHECK(pipelineFilterPtr->getComments().empty());

      const Arguments args = pipelineFilterPtr->getArguments();
      // Pipeline loading verifies IntVec3FilterParameterConverter.
      CHECK(args.value<DataPath>(ComputeKernelAvgMisorientationsFilter::k_CellFeatureIdsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<DataPath>(ComputeKernelAvgMisorientationsFilter::k_CellPhasesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<DataPath>(ComputeKernelAvgMisorientationsFilter::k_QuatsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<DataPath>(ComputeKernelAvgMisorientationsFilter::k_SelectedImageGeometryPath_Key) == DataPath({"DataContainer"}));
      CHECK(args.value<DataPath>(ComputeKernelAvgMisorientationsFilter::k_CrystalStructuresArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<std::string>(ComputeKernelAvgMisorientationsFilter::k_KernelAverageMisorientationsArrayName_Key) == "TestName");
    }
  }
}

// Pure phi1 Bunge rotations give closed-form cubic misorientations. Differences
// at or below 45 degrees equal the symmetry-reduced angle in degrees.

TEST_CASE("OrientationAnalysis::ComputeKernelAvgMisorientationsFilter: Class 1 - Uniform 2D Single Feature", "[OrientationAnalysis][ComputeKernelAvgMisorientationsFilter]")
{
  unit_test::LoadPlugins();
  // AlgorithmTestScope forces the selected path and records its target-call
  // witness.
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // Identity orientations make every valid 2D kernel average zero. This checks
  // feature matching and boundary clamping.
  analytical_fixtures::FixtureData td = analytical_fixtures::CreateScaffold(3, 3, 1);

  ComputeKernelAvgMisorientationsFilter filter;
  Arguments args = analytical_fixtures::BuildArgs({1, 1, 0});

  auto preflightResult = filter.preflight(td.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, td.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto& kam = analytical_fixtures::GetOutputKAM(td.ds);
  for(usize i = 0; i < td.total_cells; ++i)
  {
    REQUIRE(kam[i] == Approx(0.0f).margin(1e-4f));
  }

  unit_test::CheckArraysInheritTupleDims(td.ds);
}

TEST_CASE("OrientationAnalysis::ComputeKernelAvgMisorientationsFilter: Phase and Laue Index Bounds", "[OrientationAnalysis][ComputeKernelAvgMisorientationsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  unit_test::LoadPlugins();

  analytical_fixtures::FixtureData fixture = analytical_fixtures::CreateScaffold(3, 1, 1);
  ComputeKernelAvgMisorientationsFilter filter;
  Arguments args = analytical_fixtures::BuildArgs({1, 0, 0});

  SECTION("Participating Phase returns an error")
  {
    (*fixture.cell_phases)[1] = static_cast<int32>(fixture.crystal_structures->getNumberOfTuples());
    auto executeResult = scope.executeFilter(filter, fixture.ds, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -67203);
  }

  SECTION("Participating Laue index returns an error")
  {
    (*fixture.crystal_structures)[1] = 999U;
    auto executeResult = scope.executeFilter(filter, fixture.ds, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -67204);
  }

  SECTION("Phase on a background Feature is ignored")
  {
    (*fixture.feature_ids)[1] = 0;
    (*fixture.cell_phases)[1] = static_cast<int32>(fixture.crystal_structures->getNumberOfTuples());
    auto executeResult = scope.executeFilter(filter, fixture.ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  unit_test::CheckArraysInheritTupleDims(fixture.ds);
}

TEST_CASE("OrientationAnalysis::ComputeKernelAvgMisorientationsFilter: Class 1 - 1D x-axis Gradient", "[OrientationAnalysis][ComputeKernelAvgMisorientationsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // A 5-degree x gradient gives {2.5, 10/3, 10/3, 10/3, 2.5}. This checks
  // one-dimensional averaging and boundary clamping.
  analytical_fixtures::FixtureData td = analytical_fixtures::CreateScaffold(5, 1, 1);
  const std::array<float32, 5> phi1Deg = {0.0f, 5.0f, 10.0f, 15.0f, 20.0f};
  for(usize i = 0; i < 5; ++i)
  {
    analytical_fixtures::SetCellQuat(td, i, analytical_fixtures::QuatFromPhi1Deg(phi1Deg[i]));
  }

  ComputeKernelAvgMisorientationsFilter filter;
  Arguments args = analytical_fixtures::BuildArgs({1, 0, 0});
  auto preflightResult = filter.preflight(td.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, td.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto& kam = analytical_fixtures::GetOutputKAM(td.ds);
  const std::array<float32, 5> expected = {2.5f, 10.0f / 3.0f, 10.0f / 3.0f, 10.0f / 3.0f, 2.5f};
  for(usize i = 0; i < 5; ++i)
  {
    REQUIRE(kam[i] == Approx(expected[i]).margin(1e-3f));
  }

  unit_test::CheckArraysInheritTupleDims(td.ds);
}

TEST_CASE("OrientationAnalysis::ComputeKernelAvgMisorientationsFilter: Class 1 - 1D z-axis Gradient (3D path)", "[OrientationAnalysis][ComputeKernelAvgMisorientationsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // A 10-degree z gradient gives {5, 20/3, 5}. This checks the outer z loop
  // and z-boundary clamping.
  analytical_fixtures::FixtureData td = analytical_fixtures::CreateScaffold(1, 1, 3);
  const std::array<float32, 3> phi1Deg = {0.0f, 10.0f, 20.0f};
  for(usize i = 0; i < 3; ++i)
  {
    analytical_fixtures::SetCellQuat(td, i, analytical_fixtures::QuatFromPhi1Deg(phi1Deg[i]));
  }

  ComputeKernelAvgMisorientationsFilter filter;
  Arguments args = analytical_fixtures::BuildArgs({0, 0, 1});
  auto preflightResult = filter.preflight(td.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, td.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto& kam = analytical_fixtures::GetOutputKAM(td.ds);
  const std::array<float32, 3> expected = {5.0f, 20.0f / 3.0f, 5.0f};
  for(usize i = 0; i < 3; ++i)
  {
    REQUIRE(kam[i] == Approx(expected[i]).margin(1e-3f));
  }

  unit_test::CheckArraysInheritTupleDims(td.ds);
}

TEST_CASE("OrientationAnalysis::ComputeKernelAvgMisorientationsFilter: Class 1 - Multi-Feature Multi-Voxel + Background", "[OrientationAnalysis][ComputeKernelAvgMisorientationsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // Mixed feature IDs verify same-feature accumulation, background zero, and
  // isolated-feature handling.
  analytical_fixtures::FixtureData td = analytical_fixtures::CreateScaffold(6, 1, 1);
  (*td.feature_ids)[0] = 1;
  (*td.feature_ids)[1] = 1;
  (*td.feature_ids)[2] = 2;
  (*td.feature_ids)[3] = 2;
  (*td.feature_ids)[4] = 0;
  (*td.feature_ids)[5] = 1;
  (*td.cell_phases)[0] = 1;
  (*td.cell_phases)[1] = 1;
  (*td.cell_phases)[2] = 1;
  (*td.cell_phases)[3] = 1;
  (*td.cell_phases)[4] = 0;
  (*td.cell_phases)[5] = 1;
  analytical_fixtures::SetCellQuat(td, 0, analytical_fixtures::QuatFromPhi1Deg(0.0f));
  analytical_fixtures::SetCellQuat(td, 1, analytical_fixtures::QuatFromPhi1Deg(10.0f));
  analytical_fixtures::SetCellQuat(td, 2, analytical_fixtures::QuatFromPhi1Deg(0.0f));
  analytical_fixtures::SetCellQuat(td, 3, analytical_fixtures::QuatFromPhi1Deg(20.0f));
  analytical_fixtures::SetCellQuat(td, 5, analytical_fixtures::QuatFromPhi1Deg(30.0f));

  ComputeKernelAvgMisorientationsFilter filter;
  Arguments args = analytical_fixtures::BuildArgs({1, 0, 0});
  auto preflightResult = filter.preflight(td.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, td.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto& kam = analytical_fixtures::GetOutputKAM(td.ds);
  const std::array<float32, 6> expected = {5.0f, 5.0f, 10.0f, 10.0f, 0.0f, 0.0f};
  for(usize i = 0; i < 6; ++i)
  {
    REQUIRE(kam[i] == Approx(expected[i]).margin(1e-3f));
  }
  // The background short-circuit must write exact zero.
  REQUIRE(kam[4] == 0.0f);

  unit_test::CheckArraysInheritTupleDims(td.ds);
}

TEST_CASE("OrientationAnalysis::ComputeKernelAvgMisorientationsFilter: Class 1 - Per-Voxel Mode (use_feature_ids = false)", "[OrientationAnalysis][ComputeKernelAvgMisorientationsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  unit_test::LoadPlugins();

  // Per-voxel mode admits positive same-phase neighbors across feature
  // boundaries. Feature zero remains excluded.
  analytical_fixtures::FixtureData td = analytical_fixtures::CreateScaffold(6, 1, 1);
  (*td.feature_ids)[0] = 1;
  (*td.feature_ids)[1] = 1;
  (*td.feature_ids)[2] = 2;
  (*td.feature_ids)[3] = 2;
  (*td.feature_ids)[4] = 0;
  (*td.feature_ids)[5] = 1;
  (*td.cell_phases)[0] = 1;
  (*td.cell_phases)[1] = 1;
  (*td.cell_phases)[2] = 1;
  (*td.cell_phases)[3] = 1;
  (*td.cell_phases)[4] = 0;
  (*td.cell_phases)[5] = 1;
  analytical_fixtures::SetCellQuat(td, 0, analytical_fixtures::QuatFromPhi1Deg(0.0f));
  analytical_fixtures::SetCellQuat(td, 1, analytical_fixtures::QuatFromPhi1Deg(10.0f));
  analytical_fixtures::SetCellQuat(td, 2, analytical_fixtures::QuatFromPhi1Deg(0.0f));
  analytical_fixtures::SetCellQuat(td, 3, analytical_fixtures::QuatFromPhi1Deg(20.0f));
  analytical_fixtures::SetCellQuat(td, 5, analytical_fixtures::QuatFromPhi1Deg(30.0f));

  ComputeKernelAvgMisorientationsFilter filter;
  Arguments args = analytical_fixtures::BuildArgs({1, 0, 0}, false);
  auto preflightResult = filter.preflight(td.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, td.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto& kam = analytical_fixtures::GetOutputKAM(td.ds);
  const std::array<float32, 6> expected = {5.0f, 20.0f / 3.0f, 10.0f, 10.0f, 0.0f, 0.0f};
  for(usize i = 0; i < 6; ++i)
  {
    REQUIRE(kam[i] == Approx(expected[i]).margin(1e-3f));
  }
  REQUIRE(kam[4] == 0.0f);

  unit_test::CheckArraysInheritTupleDims(td.ds);
}

TEST_CASE("OrientationAnalysis::ComputeKernelAvgMisorientationsFilter: Class 1 - Per-Voxel Mode Two-Phase Gates", "[OrientationAnalysis][ComputeKernelAvgMisorientationsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  unit_test::LoadPlugins();

  // Two cubic phases verify the per-voxel phase and feature-ID gates.
  analytical_fixtures::FixtureData td = analytical_fixtures::CreateScaffold(5, 1, 1, 3);
  (*td.crystal_structures)[2] = 1u;
  const std::array<int32, 5> featureIds = {1, 2, 3, 4, 0};
  const std::array<int32, 5> phases = {1, 1, 2, 1, 1};
  const std::array<float32, 5> phi1Deg = {0.0f, 10.0f, 20.0f, 30.0f, 40.0f};
  for(usize i = 0; i < 5; ++i)
  {
    (*td.feature_ids)[i] = featureIds[i];
    (*td.cell_phases)[i] = phases[i];
    analytical_fixtures::SetCellQuat(td, i, analytical_fixtures::QuatFromPhi1Deg(phi1Deg[i]));
  }

  ComputeKernelAvgMisorientationsFilter filter;
  Arguments args = analytical_fixtures::BuildArgs({1, 0, 0}, false);
  auto preflightResult = filter.preflight(td.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, td.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto& kam = analytical_fixtures::GetOutputKAM(td.ds);
  const std::array<float32, 5> expected = {5.0f, 5.0f, 0.0f, 0.0f, 0.0f};
  for(usize i = 0; i < 5; ++i)
  {
    REQUIRE(kam[i] == Approx(expected[i]).margin(1e-3f));
  }
  // An invalid focal cell must receive exact zero.
  REQUIRE(kam[4] == 0.0f);

  unit_test::CheckArraysInheritTupleDims(td.ds);
}

TEST_CASE("OrientationAnalysis::ComputeKernelAvgMisorientationsFilter: Class 4 - Mode Equivalence on Single Feature", "[OrientationAnalysis][ComputeKernelAvgMisorientationsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  unit_test::LoadPlugins();

  // A single-feature, single-phase gradient gives both modes the same neighbor
  // set. Compare the full three-dimensional outputs bit-for-bit.
  auto buildFixture = []() {
    analytical_fixtures::FixtureData td = analytical_fixtures::CreateScaffold(3, 3, 3);
    for(usize z = 0; z < 3; ++z)
    {
      for(usize y = 0; y < 3; ++y)
      {
        for(usize x = 0; x < 3; ++x)
        {
          const usize idx = (z * 9) + (y * 3) + x;
          const auto phi1 = static_cast<float32>(2 * x + 3 * y + 4 * z);
          analytical_fixtures::SetCellQuat(td, idx, analytical_fixtures::QuatFromPhi1Deg(phi1));
        }
      }
    }
    return td;
  };

  analytical_fixtures::FixtureData tdPerGrain = buildFixture();
  analytical_fixtures::FixtureData tdPerVoxel = buildFixture();

  ComputeKernelAvgMisorientationsFilter filter;
  auto runFilter = [&filter, &scope](analytical_fixtures::FixtureData& td, bool useFeatureIds) {
    Arguments args = analytical_fixtures::BuildArgs({1, 1, 1}, useFeatureIds);
    auto preflightResult = filter.preflight(td.ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = scope.executeFilter(filter, td.ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  };
  runFilter(tdPerGrain, true);
  runFilter(tdPerVoxel, false);

  const auto& kamPerGrain = analytical_fixtures::GetOutputKAM(tdPerGrain.ds);
  const auto& kamPerVoxel = analytical_fixtures::GetOutputKAM(tdPerVoxel.ds);
  bool anyNonzero = false;
  for(usize i = 0; i < tdPerGrain.total_cells; ++i)
  {
    REQUIRE(kamPerGrain[i] == kamPerVoxel[i]);
    if(kamPerGrain[i] > 1e-4f)
    {
      anyNonzero = true;
    }
  }
  // Require nonzero output so an all-zero result cannot pass the equality check.
  REQUIRE(anyNonzero);

  unit_test::CheckArraysInheritTupleDims(tdPerGrain.ds);
  unit_test::CheckArraysInheritTupleDims(tdPerVoxel.ds);
}

TEST_CASE("OrientationAnalysis::ComputeKernelAvgMisorientationsFilter: Class 4 - Invariants", "[OrientationAnalysis][ComputeKernelAvgMisorientationsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // Class 4 checks zero for uniform and background cells, nonnegative output,
  // the 62.8-degree cubic bound, and nonzero output for a gradient.
  constexpr float32 k_CubicMaxAngleDeg = 62.8f;

  SECTION("(i) Uniform-orientation single-feature => KAM == 0")
  {
    analytical_fixtures::FixtureData td = analytical_fixtures::CreateScaffold(3, 3, 3);
    ComputeKernelAvgMisorientationsFilter filter;
    Arguments args = analytical_fixtures::BuildArgs({1, 1, 1});
    auto preflightResult = filter.preflight(td.ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = scope.executeFilter(filter, td.ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    const auto& kam = analytical_fixtures::GetOutputKAM(td.ds);
    for(usize i = 0; i < td.total_cells; ++i)
    {
      REQUIRE(kam[i] == Approx(0.0f).margin(1e-4f));
    }
  }

  SECTION("(ii) Background cell => KAM == 0 exactly")
  {
    // The middle cell is background.
    analytical_fixtures::FixtureData td = analytical_fixtures::CreateScaffold(3, 1, 1);
    (*td.feature_ids)[1] = 0;
    (*td.cell_phases)[1] = 0;
    analytical_fixtures::SetCellQuat(td, 0, analytical_fixtures::QuatFromPhi1Deg(0.0f));
    analytical_fixtures::SetCellQuat(td, 2, analytical_fixtures::QuatFromPhi1Deg(10.0f));
    ComputeKernelAvgMisorientationsFilter filter;
    Arguments args = analytical_fixtures::BuildArgs({1, 0, 0});
    auto preflightResult = filter.preflight(td.ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = scope.executeFilter(filter, td.ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    const auto& kam = analytical_fixtures::GetOutputKAM(td.ds);
    REQUIRE(kam[1] == 0.0f);
  }

  SECTION("(iii, iv, v) Range and non-triviality invariants on x-axis gradient")
  {
    analytical_fixtures::FixtureData td = analytical_fixtures::CreateScaffold(5, 1, 1);
    const std::array<float32, 5> phi1Deg = {0.0f, 5.0f, 10.0f, 15.0f, 20.0f};
    for(usize i = 0; i < 5; ++i)
    {
      analytical_fixtures::SetCellQuat(td, i, analytical_fixtures::QuatFromPhi1Deg(phi1Deg[i]));
    }
    ComputeKernelAvgMisorientationsFilter filter;
    Arguments args = analytical_fixtures::BuildArgs({1, 0, 0});
    auto preflightResult = filter.preflight(td.ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = scope.executeFilter(filter, td.ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    const auto& kam = analytical_fixtures::GetOutputKAM(td.ds);
    for(usize i = 0; i < td.total_cells; ++i)
    {
      REQUIRE(kam[i] >= 0.0f);
      REQUIRE(kam[i] <= k_CubicMaxAngleDeg);
    }
    // Require nonzero output from the gradient fixture.
    bool anyNonzero = false;
    for(usize i = 0; i < td.total_cells; ++i)
    {
      if(kam[i] > 1e-4f)
      {
        anyNonzero = true;
      }
    }
    REQUIRE(anyNonzero);
  }
}

TEST_CASE("OrientationAnalysis::ComputeKernelAvgMisorientationsFilter: Bounded Cache Full-Depth Kernel", "[OrientationAnalysis][ComputeKernelAvgMisorientationsFilter]")
{
  unit_test::LoadPlugins();
  // The cache budget forces the bounded block-cache traversal for a full-depth
  // kernel.
  constexpr usize k_X = 64;
  constexpr usize k_Y = 64;
  constexpr usize k_Z = 5;
  constexpr usize k_SliceTuples = k_X * k_Y;
  constexpr uint64 k_CacheBudget = 1024ULL * 1024ULL;
  constexpr int64 k_BytesPerQuatSlice = static_cast<int64>(k_SliceTuples * 4 * sizeof(float32));

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  const CacheMemoryBudgetSentinel budget(k_CacheBudget);

  auto td = CreateOocFixture(k_X, k_Y, k_Z);
  scope.requireExpectedStore(*td.feature_ids);
  scope.requireExpectedStore(*td.cell_phases);
  scope.requireExpectedStore(*td.quats);

  const std::vector<int32> ids(k_SliceTuples, 1);
  const std::vector<int32> phases(k_SliceTuples, 1);
  std::vector<float32> quats(k_SliceTuples * 4);
  const std::array<float32, k_Z> phi1Deg = {0.0F, 5.0F, 10.0F, 15.0F, 20.0F};

  for(usize z = 0; z < k_Z; z++)
  {
    const auto q = analytical_fixtures::QuatFromPhi1Deg(phi1Deg[z]);
    for(usize tuple = 0; tuple < k_SliceTuples; tuple++)
    {
      std::ranges::copy(q, quats.begin() + tuple * 4);
    }

    const usize tupleOffset = z * k_SliceTuples;
    auto featureIdsWriteResult = td.feature_ids->getDataStoreRef().copyFromBuffer(tupleOffset, nonstd::span<const int32>(ids.data(), ids.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(featureIdsWriteResult);
    auto cellPhasesWriteResult = td.cell_phases->getDataStoreRef().copyFromBuffer(tupleOffset, nonstd::span<const int32>(phases.data(), phases.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(cellPhasesWriteResult);
    auto quatsWriteResult = td.quats->getDataStoreRef().copyFromBuffer(tupleOffset * 4, nonstd::span<const float32>(quats.data(), quats.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(quatsWriteResult);
  }

  const std::array<uint32, 2> structures = {ebsdlib::CrystalStructure::UnknownCrystalStructure, ebsdlib::CrystalStructure::Cubic_High};
  auto crystalStructuresWriteResult = td.crystal_structures->getDataStoreRef().copyFromBuffer(0, nonstd::span<const uint32>(structures.data(), structures.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(crystalStructuresWriteResult);

  auto planResult =
      CreateComputeKernelAvgMisorientationsWorkingSet(SizeVec3Type{k_X, k_Y, k_Z}, {0, 0, 4}, k_CacheBudget, CacheMemoryBudgetManager::Instance().usedBytes(), analytical_fixtures::k_ImageGeomPath);
  SIMPLNX_RESULT_REQUIRE_VALID(planResult);
  REQUIRE_FALSE(planResult.value().use_rolling_window);

  ComputeKernelAvgMisorientationsFilter filter;
  Arguments args = analytical_fixtures::BuildArgs({0, 0, 4});
  auto result = scope.executeFilter(filter, td.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  const std::array<float32, 5> expected = {10.0F, 7.0F, 6.0F, 7.0F, 10.0F};
  const auto& output = analytical_fixtures::GetOutputKAM(td.ds);
  scope.requireExpectedStore(output);
  std::vector<float32> outputSlice(k_SliceTuples);
  for(usize z = 0; z < k_Z; z++)
  {
    auto outputReadResult = output.getDataStoreRef().copyIntoBuffer(z * k_SliceTuples, nonstd::span<float32>(outputSlice.data(), outputSlice.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(outputReadResult);
    for(const float32 value : outputSlice)
    {
      REQUIRE(value == Approx(expected[z]).margin(1.0e-3F));
    }
  }
}

TEST_CASE("OrientationAnalysis::ComputeKernelAvgMisorientationsFilter: Geometry cell tuple counts", "[OrientationAnalysis][ComputeKernelAvgMisorientationsFilter][TupleCount]")
{
  // Cases: all short, all long, all matching outside Cell Data, then each input short.
  const int testCase = GENERATE(0, 1, 2, 3, 4, 5);
  CAPTURE(testCase);
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "TupleGeometry");
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({2, 2, 2});
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, "Cell Data", {2, 2, 2}, imageGeomPtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  imageGeomPtr->setCellData(*cellDataPtr);

  ComputeKernelAvgMisorientationsFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeKernelAvgMisorientationsFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"TupleGeometry"})));
  const usize commonCount = testCase == 0 ? 4 : (testCase == 1 ? 12 : 8);
  const usize count0 = testCase == 3 ? 4 : commonCount;
  auto* inputAM0Ptr = AttributeMatrix::Create(dataStructure, "Input0", {count0});
  REQUIRE(inputAM0Ptr != nullptr);
  REQUIRE(DataArray<int32>::CreateWithStore<DataStore<int32>>(dataStructure, "FeatureIds", {count0}, {1}, inputAM0Ptr->getId()) != nullptr);
  args.insertOrAssign(ComputeKernelAvgMisorientationsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Input0", "FeatureIds"})));
  const usize count1 = testCase == 4 ? 4 : commonCount;
  auto* inputAM1Ptr = AttributeMatrix::Create(dataStructure, "Input1", {count1});
  REQUIRE(inputAM1Ptr != nullptr);
  REQUIRE(DataArray<int32>::CreateWithStore<DataStore<int32>>(dataStructure, "Phases", {count1}, {1}, inputAM1Ptr->getId()) != nullptr);
  args.insertOrAssign(ComputeKernelAvgMisorientationsFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"Input1", "Phases"})));
  const usize count2 = testCase == 5 ? 4 : commonCount;
  auto* inputAM2Ptr = AttributeMatrix::Create(dataStructure, "Input2", {count2});
  REQUIRE(inputAM2Ptr != nullptr);
  REQUIRE(DataArray<float32>::CreateWithStore<DataStore<float32>>(dataStructure, "Quats", {count2}, {4}, inputAM2Ptr->getId()) != nullptr);
  args.insertOrAssign(ComputeKernelAvgMisorientationsFilter::k_QuatsArrayPath_Key, std::make_any<DataPath>(DataPath({"Input2", "Quats"})));
  REQUIRE(UInt32ArrayType::CreateWithStore<DataStore<uint32>>(dataStructure, "CrystalStructures", {2}, {1}) != nullptr);
  args.insertOrAssign(ComputeKernelAvgMisorientationsFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"CrystalStructures"})));
  const bool useFeatureIds = GENERATE(true, false);
  CAPTURE(useFeatureIds);
  args.insertOrAssign(ComputeKernelAvgMisorientationsFilter::k_UseFeatureIds_Key, std::make_any<bool>(useFeatureIds));

  const auto result = filter.preflight(dataStructure, args);
  if(testCase == 2)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    {
      const auto& errorRef = result.output_actions.errors()[0];
      CHECK(errorRef.code == -67205);
      const std::vector<DataPath> inputPaths = {DataPath({"Input0", "FeatureIds"}), DataPath({"Input1", "Phases"}), DataPath({"Input2", "Quats"})};
      const usize inputIndex = testCase >= 3 ? static_cast<usize>(testCase - 3) : 0;
      CHECK(errorRef.message.find(inputPaths[inputIndex].toString()) != std::string::npos);
      CHECK(errorRef.message.find(testCase == 1 ? "12 tuples" : "4 tuples") != std::string::npos);
      CHECK(errorRef.message.find("8 cells") != std::string::npos);
      CHECK(errorRef.message.find("TupleGeometry") != std::string::npos);
    }
  }
}
