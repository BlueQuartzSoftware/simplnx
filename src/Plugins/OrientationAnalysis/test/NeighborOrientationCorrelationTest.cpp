#include "OrientationAnalysis/Filters/NeighborOrientationCorrelationFilter.hpp"
#include "OrientationAnalysis/OrientationAnalysis_test_dirs.hpp"
#include "OrientationAnalysisTestUtils.hpp"

#include <EbsdLib/Core/EbsdLibConstants.h>

#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/Dream3dImportParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include "simplnx/Common/Numbers.hpp"

#include <algorithm>
#include <catch2/catch.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <numbers>
#include <set>

namespace fs = std::filesystem;
using namespace nx::core;
using namespace nx::core::constants;
using namespace nx::core::unit_test;

namespace
{
// Oracle rotations give closed-form misorientations. Decisions are at least one
// degree from the 5-degree tolerance. Derivations and the independent reference
// are in oracle/DERIVATIONS.md and oracle/reference_noc.py. The deviation
// document is src/Plugins/OrientationAnalysis/vv/deviations/NeighborOrientationCorrelationFilter.md.
// Ties select the final valid neighbor in -Z, -Y, -X, +X, +Y, +Z order.
namespace noc_oracle
{
constexpr float32 k_GoodCI = 0.9f;
constexpr float32 k_BadCI = 0.01f;
constexpr float32 k_MinConfidence = 0.1f;
constexpr float32 k_ToleranceDeg = 5.0f;

const std::string k_DCName = "DataContainer";
const DataPath k_GeomPath({k_DCName});
const DataPath k_CellAMPath = k_GeomPath.createChildPath("CellData");
const DataPath k_CIPath = k_CellAMPath.createChildPath("Confidence Index");
const DataPath k_CellPhasesPath = k_CellAMPath.createChildPath("Phases");
const DataPath k_CellQuatsPath = k_CellAMPath.createChildPath("Quats");
const DataPath k_SourceIndexPath = k_CellAMPath.createChildPath("SourceIndex");
const DataPath k_Payload2Path = k_CellAMPath.createChildPath("Payload2");
const DataPath k_MaskPath = k_CellAMPath.createChildPath("Mask");
const DataPath k_EnsembleAMPath = k_GeomPath.createChildPath("Ensemble Data");
const DataPath k_XtalPath = k_EnsembleAMPath.createChildPath("CrystalStructures");

/**
 * @struct OracleFixture
 * @brief Holds one analytical neighbor-correlation fixture.
 */
struct OracleFixture
{
  usize nx = 0;
  usize ny = 0;
  usize nz = 0;
  std::vector<float64> angles_deg;
  std::vector<int32> phases;
  std::vector<float32> ci;
  std::vector<uint32> crystal_structures;

  OracleFixture(usize dimX, usize dimY, usize dimZ, std::vector<uint32> xtal)
  : nx(dimX)
  , ny(dimY)
  , nz(dimZ)
  , angles_deg(dimX * dimY * dimZ, 0.0)
  , phases(dimX * dimY * dimZ, 1)
  , ci(dimX * dimY * dimZ, k_GoodCI)
  , crystal_structures(std::move(xtal))
  {
  }

  usize idx(usize x, usize y, usize z) const
  {
    return z * ny * nx + y * nx + x;
  }

  usize count() const
  {
    return nx * ny * nz;
  }
};

DataStructure BuildDataStructure(const OracleFixture& fixture)
{
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, k_DCName);
  imageGeomPtr->setDimensions({fixture.nx, fixture.ny, fixture.nz});

  const std::vector<usize> tupleShape = {fixture.nz, fixture.ny, fixture.nx};
  auto* cellAMPtr = AttributeMatrix::Create(dataStructure, "CellData", tupleShape, imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAMPtr);

  auto* ciArrayPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "Confidence Index", tupleShape, {1}, cellAMPtr->getId());
  auto phasesStore = data_store_utilities::CreateDataStore<int32>(dataStructure, k_CellPhasesPath, tupleShape, {1});
  auto* phasesArrayPtr = Int32ArrayType::Create(dataStructure, "Phases", phasesStore, cellAMPtr->getId());
  auto* quatsArrayPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "Quats", tupleShape, {4}, cellAMPtr->getId());
  auto* sourceIndexArrayPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "SourceIndex", tupleShape, {1}, cellAMPtr->getId());
  auto* payload2ArrayPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "Payload2", tupleShape, {1}, cellAMPtr->getId());
  auto* maskArrayPtr = unit_test::CreateTestDataArray<uint8>(dataStructure, "Mask", tupleShape, {1}, cellAMPtr->getId());

  for(usize i = 0; i < fixture.count(); i++)
  {
    (*ciArrayPtr)[i] = fixture.ci[i];
    (*phasesArrayPtr)[i] = fixture.phases[i];
    const float64 halfAngle = fixture.angles_deg[i] * numbers::k_PiV<float64> / 360.0;
    (*quatsArrayPtr)[i * 4 + 0] = 0.0f;
    (*quatsArrayPtr)[i * 4 + 1] = 0.0f;
    (*quatsArrayPtr)[i * 4 + 2] = static_cast<float32>(std::sin(halfAngle));
    (*quatsArrayPtr)[i * 4 + 3] = static_cast<float32>(std::cos(halfAngle));
    (*sourceIndexArrayPtr)[i] = static_cast<int32>(i);
    (*payload2ArrayPtr)[i] = static_cast<int32>(1000 + i);
    (*maskArrayPtr)[i] = static_cast<uint8>(i % 251);
  }

  auto* ensembleAMPtr = AttributeMatrix::Create(dataStructure, "Ensemble Data", {fixture.crystal_structures.size()}, imageGeomPtr->getId());
  auto crystalStructuresStore = data_store_utilities::CreateDataStore<uint32>(dataStructure, k_XtalPath, {fixture.crystal_structures.size()}, {1});
  auto* xtalArrayPtr = UInt32ArrayType::Create(dataStructure, "CrystalStructures", crystalStructuresStore, ensembleAMPtr->getId());
  for(usize i = 0; i < fixture.crystal_structures.size(); i++)
  {
    (*xtalArrayPtr)[i] = fixture.crystal_structures[i];
  }
  return dataStructure;
}

void ExecuteFixture(DataStructure& dataStructure, int32 level, const std::vector<DataPath>& ignoredPaths = {})
{
  NeighborOrientationCorrelationFilter filter;
  Arguments args;
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(k_GeomPath));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_MinConfidence_Key, std::make_any<float32>(k_MinConfidence));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_MisorientationTolerance_Key, std::make_any<float32>(k_ToleranceDeg));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_Level_Key, std::make_any<int32>(level));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_CorrelationArrayPath_Key, std::make_any<DataPath>(k_CIPath));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(k_CellPhasesPath));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_QuatsArrayPath_Key, std::make_any<DataPath>(k_CellQuatsPath));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(k_XtalPath));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_IgnoredDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(ignoredPaths));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
}

/**
 * @struct CellSnapshot
 * @brief Stores all transferable tuples before execution.
 */
struct CellSnapshot
{
  std::vector<float32> ci;
  std::vector<int32> phases;
  std::vector<float32> quats;
  std::vector<int32> source_index;
  std::vector<int32> payload2;
  std::vector<uint8> mask;
};

CellSnapshot Capture(const DataStructure& dataStructure)
{
  CellSnapshot snapshot;
  const auto& ciRef = dataStructure.getDataRefAs<Float32ArrayType>(k_CIPath).getDataStoreRef();
  const auto& phasesRef = dataStructure.getDataRefAs<Int32ArrayType>(k_CellPhasesPath).getDataStoreRef();
  const auto& quatsRef = dataStructure.getDataRefAs<Float32ArrayType>(k_CellQuatsPath).getDataStoreRef();
  const auto& sourceRef = dataStructure.getDataRefAs<Int32ArrayType>(k_SourceIndexPath).getDataStoreRef();
  const auto& payloadRef = dataStructure.getDataRefAs<Int32ArrayType>(k_Payload2Path).getDataStoreRef();
  const auto& maskRef = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath).getDataStoreRef();
  const usize numCells = ciRef.getNumberOfTuples();
  for(usize i = 0; i < numCells; i++)
  {
    snapshot.ci.push_back(ciRef[i]);
    snapshot.phases.push_back(phasesRef[i]);
    snapshot.source_index.push_back(sourceRef[i]);
    snapshot.payload2.push_back(payloadRef[i]);
    snapshot.mask.push_back(maskRef[i]);
    for(usize c = 0; c < 4; c++)
    {
      snapshot.quats.push_back(quatsRef[i * 4 + c]);
    }
  }
  return snapshot;
}

/**
 * @brief Verifies tuple transfers after one pass.
 * @param dataStructure Contains the post-execution arrays.
 * @param before Captures the original tuple values.
 * @param expectedSource Maps a replaced cell to its source cell.
 * @param ignoredArrayNames Identifies arrays that must retain destination values.
 *
 * Replaced cells copy the original source tuple. Other cells remain unchanged.
 */
void VerifyAgainstSnapshot(const DataStructure& dataStructure, const CellSnapshot& before, const std::map<usize, usize>& expectedSource, const std::set<std::string>& ignoredArrayNames = {})
{
  const CellSnapshot after = Capture(dataStructure);
  const usize numCells = before.ci.size();
  for(usize i = 0; i < numCells; i++)
  {
    auto it = expectedSource.find(i);
    const bool ignoreSourceLookup = it == expectedSource.end();
    const usize src = ignoreSourceLookup ? i : it->second;
    const usize ciSrc = ignoredArrayNames.contains("Confidence Index") ? i : src;
    const usize phasesSrc = ignoredArrayNames.contains("Phases") ? i : src;
    const usize quatsSrc = ignoredArrayNames.contains("Quats") ? i : src;
    const usize sourceIndexSrc = ignoredArrayNames.contains("SourceIndex") ? i : src;
    const usize payloadSrc = ignoredArrayNames.contains("Payload2") ? i : src;
    const usize maskSrc = ignoredArrayNames.contains("Mask") ? i : src;
    CAPTURE(i, src);
    REQUIRE(after.ci[i] == before.ci[ciSrc]);
    REQUIRE(after.phases[i] == before.phases[phasesSrc]);
    REQUIRE(after.source_index[i] == before.source_index[sourceIndexSrc]);
    REQUIRE(after.payload2[i] == before.payload2[payloadSrc]);
    REQUIRE(after.mask[i] == before.mask[maskSrc]);
    for(usize c = 0; c < 4; c++)
    {
      REQUIRE(after.quats[i * 4 + c] == before.quats[quatsSrc * 4 + c]);
    }
  }
}
} // namespace noc_oracle

namespace small_in100_invariants
{
/**
 * @brief Widens a numeric cell array for snapshot comparison.
 * @tparam T Specifies the array value type.
 * @param iDataArray Provides the source array.
 * @return Values widened to float64.
 *
 * Small IN100 values are exactly representable as float64.
 */
template <typename T>
std::vector<float64> ToDoubles(const IDataArray& iDataArray)
{
  const auto& storeRef = dynamic_cast<const DataArray<T>&>(iDataArray).getDataStoreRef();
  std::vector<float64> values(storeRef.getSize());
  for(usize i = 0; i < storeRef.getSize(); i++)
  {
    values[i] = static_cast<float64>(storeRef[i]);
  }
  return values;
}

std::vector<float64> SnapshotArray(const IDataArray& iDataArray)
{
  switch(iDataArray.getDataType())
  {
  case DataType::boolean:
    return ToDoubles<bool>(iDataArray);
  case DataType::int8:
    return ToDoubles<int8>(iDataArray);
  case DataType::int16:
    return ToDoubles<int16>(iDataArray);
  case DataType::int32:
    return ToDoubles<int32>(iDataArray);
  case DataType::uint8:
    return ToDoubles<uint8>(iDataArray);
  case DataType::uint16:
    return ToDoubles<uint16>(iDataArray);
  case DataType::uint32:
    return ToDoubles<uint32>(iDataArray);
  case DataType::float32:
    return ToDoubles<float32>(iDataArray);
  case DataType::float64:
    return ToDoubles<float64>(iDataArray);
  default: {
    // int64/uint64 are not exactly representable as float64 above 2^53; none occur in
    // the Small IN100 cell data. Fail loudly if that ever changes.
    FAIL("Unsupported cell array type in Small IN100 invariant snapshot");
    return {};
  }
  }
}

/**
 * @struct CellArraySnapshot
 * @brief Stores one numeric cell-array snapshot.
 */
struct CellArraySnapshot
{
  DataPath path;
  usize num_components = 0;
  std::vector<float64> values;
};

std::vector<CellArraySnapshot> SnapshotCellArrays(const DataStructure& dataStructure, const DataPath& cellAMPath)
{
  std::vector<CellArraySnapshot> snapshots;
  const auto& cellDataGroup = dataStructure.getDataRefAs<AttributeMatrix>(cellAMPath);
  for(const auto& child : cellDataGroup)
  {
    const DataPath arrayPath = cellAMPath.createChildPath(child.second->getName());
    const auto* arrayPtr = dataStructure.getDataAs<IDataArray>(arrayPath);
    if(arrayPtr == nullptr)
    {
      // This snapshot supports numeric IDataArrays. Oracle F13 covers
      // NeighborList and StringArray transfer.
      continue;
    }
    snapshots.push_back({arrayPath, arrayPtr->getNumberOfComponents(), SnapshotArray(*arrayPtr)});
  }
  return snapshots;
}
} // namespace small_in100_invariants
} // namespace

// Verifies production-scale array-transfer invariants after the Small IN100 pipeline.
TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: Small IN100 Pipeline", "[OrientationAnalysis][NeighborOrientationCorrelationFilter]")
{
  unit_test::LoadPlugins();
  // One quaternion Z slice uses 607824 bytes. An OOC-enabled build keeps the full array disk-backed.
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceOutOfCore, 600000);

  const nx::core::unit_test::TestFileSentinel testDataSentinel1(nx::core::unit_test::k_TestFilesDir, "Small_IN100_dream3d_v3.tar.gz", "Small_IN100.dream3d");

  auto* filterListPtr = Application::Instance()->getFilterList();

  auto baseDataFilePath = fs::path(fmt::format("{}/Small_IN100.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);
  if(Application::Instance()->getIOManager("HDF5-OOC") != nullptr)
  {
    REQUIRE(dataStructure.getDataRefAs<Int32ArrayType>(k_PhasesArrayPath).getDataStoreRef().getDataFormat() == "HDF5-OOC");
  }

  small_in100::ExecuteMultiThresholdObjects(dataStructure, *filterListPtr);
  small_in100::ExecuteConvertOrientations(dataStructure, *filterListPtr);
  small_in100::ExecuteAlignSectionsMisorientation(dataStructure, *filterListPtr, fs::path(fmt::format("{}/AlignSectionsMisorientation_1.txt", unit_test::k_BinaryDir)));
  small_in100::ExecuteIdentifySample(dataStructure, *filterListPtr);
  small_in100::ExecuteAlignSectionsFeatureCentroid(dataStructure, *filterListPtr, fs::path(fmt::format("{}/AlignSectionsFeatureCentroid_1.txt", unit_test::k_BinaryDir)));
  small_in100::ExecuteBadDataNeighborOrientationCheck(dataStructure, *filterListPtr);

  // The snapshot supports production-scale transfer invariants without an exemplar output file.
  const std::vector<small_in100_invariants::CellArraySnapshot> preFilterCellData = small_in100_invariants::SnapshotCellArrays(dataStructure, k_CellAttributeMatrix);
  REQUIRE(!preFilterCellData.empty());

  constexpr float32 k_SmallIn100MinConfidence = 0.2f;

  {
    auto filter = filterListPtr->createFilter(k_NeighborOrientationCorrelationFilterHandle);
    REQUIRE(nullptr != filter);

    Arguments args;
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(k_DataContainerPath));
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_MinConfidence_Key, std::make_any<float32>(k_SmallIn100MinConfidence));
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_MisorientationTolerance_Key, std::make_any<float32>(5.0f));
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_Level_Key, std::make_any<int32>(2));
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_CorrelationArrayPath_Key, std::make_any<DataPath>(k_ConfidenceIndexArrayPath));
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(k_PhasesArrayPath));
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_QuatsArrayPath_Key, std::make_any<DataPath>(k_QuatsArrayPath));
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(k_CrystalStructuresArrayPath));
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_IgnoredDataArrayPaths_Key, std::make_any<std::vector<DataPath>>());

    auto preflightResult = filter->preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    auto executeResult = filter->execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
  }

  // The snapshot checks three invariants without an exemplar file.
  // High-confidence cells stay unchanged. Each changed cell had low confidence. At least one low-confidence cell changes.
  {
    const std::vector<small_in100_invariants::CellArraySnapshot> postFilterCellData = small_in100_invariants::SnapshotCellArrays(dataStructure, k_CellAttributeMatrix);
    REQUIRE(postFilterCellData.size() == preFilterCellData.size());

    const std::vector<float64>* preCIPtr = nullptr;
    for(const auto& snapshot : preFilterCellData)
    {
      if(snapshot.path == k_ConfidenceIndexArrayPath)
      {
        preCIPtr = &snapshot.values;
      }
    }
    REQUIRE(preCIPtr != nullptr);
    const std::vector<float64>& preCI = *preCIPtr;
    const usize numCells = preCI.size();

    // Combine changes across all arrays so each changed cell is counted once.
    std::vector<bool> cellModified(numCells, false);
    for(usize arrayIdx = 0; arrayIdx < preFilterCellData.size(); arrayIdx++)
    {
      const auto& before = preFilterCellData[arrayIdx];
      const auto& after = postFilterCellData[arrayIdx];
      REQUIRE(after.path == before.path);
      REQUIRE(after.values.size() == before.values.size());
      const usize comps = before.num_components;
      for(usize valueIdx = 0; valueIdx < before.values.size(); valueIdx++)
      {
        if(before.values[valueIdx] != after.values[valueIdx])
        {
          cellModified[valueIdx / comps] = true;
        }
      }
    }

    usize modifiedCount = 0;
    usize highConfidenceViolations = 0;
    for(usize cell = 0; cell < numCells; cell++)
    {
      if(cellModified[cell])
      {
        modifiedCount++;
        if(preCI[cell] >= static_cast<float64>(k_SmallIn100MinConfidence))
        {
          highConfidenceViolations++;
        }
      }
    }
    INFO(fmt::format("{} of {} cells modified; {} high-confidence cells illegally modified", modifiedCount, numCells, highConfidenceViolations));
    REQUIRE(highConfidenceViolations == 0);
    REQUIRE(modifiedCount > 0);
  }

#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  WriteTestDataStructure(dataStructure, fmt::format("{}/neighbor_orientation_correlation.dream3d", unit_test::k_BinaryTestOutputDir));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure, small_in100::k_TupleCheckIgnoredPaths);
}

TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: Preflight Error - Cell array tuple count mismatch (-580093)",
          "[OrientationAnalysis][NeighborOrientationCorrelationFilter][preflight]")
{
  unit_test::LoadPlugins();

  // Cell arrays have different tuple counts and must report -580093.
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "DataContainer");
  imageGeomPtr->setDimensions({10, 1, 1});

  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", {10}, imageGeomPtr->getId());
  unit_test::CreateTestDataArray<float32>(dataStructure, "ConfidenceIndex", {10}, {1}, cellAmPtr->getId());
  unit_test::CreateTestDataArray<float32>(dataStructure, "Quats", {10}, {4}, cellAmPtr->getId());

  // The separate group gives CellPhases nine tuples instead of ten.
  auto* mismatchAmPtr = AttributeMatrix::Create(dataStructure, "MismatchData", {9}, imageGeomPtr->getId());
  unit_test::CreateTestDataArray<int32>(dataStructure, "Phases", {9}, {1}, mismatchAmPtr->getId());

  auto* ensembleAmPtr = AttributeMatrix::Create(dataStructure, "Ensemble Data", {2}, imageGeomPtr->getId());
  unit_test::CreateTestDataArray<uint32>(dataStructure, "CrystalStructures", {2}, {1}, ensembleAmPtr->getId());

  NeighborOrientationCorrelationFilter filter;
  Arguments args;
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"DataContainer"})));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_MinConfidence_Key, std::make_any<float32>(0.1f));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_MisorientationTolerance_Key, std::make_any<float32>(5.0f));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_Level_Key, std::make_any<int32>(6));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_CorrelationArrayPath_Key, std::make_any<DataPath>(DataPath({"DataContainer", "CellData", "ConfidenceIndex"})));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"DataContainer", "MismatchData", "Phases"})));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_QuatsArrayPath_Key, std::make_any<DataPath>(DataPath({"DataContainer", "CellData", "Quats"})));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"DataContainer", "Ensemble Data", "CrystalStructures"})));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_IgnoredDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{}));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors()[0].code == -580093);
}

TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: Preflight - Level validation (-580094 error, -580095 warning)",
          "[OrientationAnalysis][NeighborOrientationCorrelationFilter][preflight]")
{
  using namespace noc_oracle;
  unit_test::LoadPlugins();

  OracleFixture fixture(5, 5, 5, {999, 1});
  DataStructure dataStructure = BuildDataStructure(fixture);

  NeighborOrientationCorrelationFilter filter;
  Arguments args;
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(k_GeomPath));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_MinConfidence_Key, std::make_any<float32>(k_MinConfidence));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_MisorientationTolerance_Key, std::make_any<float32>(k_ToleranceDeg));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_CorrelationArrayPath_Key, std::make_any<DataPath>(k_CIPath));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(k_CellPhasesPath));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_QuatsArrayPath_Key, std::make_any<DataPath>(k_CellQuatsPath));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(k_XtalPath));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_IgnoredDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{}));

  SECTION("negative Level is a preflight error")
  {
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_Level_Key, std::make_any<int32>(-1));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors()[0].code == -580094);
  }

  SECTION("Level >= 6 preflights valid but warns that zero passes will run")
  {
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_Level_Key, std::make_any<int32>(6));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    bool foundWarning = false;
    for(const auto& warning : preflightResult.output_actions.warnings())
    {
      if(warning.code == -580095)
      {
        foundWarning = true;
      }
    }
    REQUIRE(foundWarning);
  }

  SECTION("Level below 6 does not warn")
  {
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_Level_Key, std::make_any<int32>(2));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    for(const auto& warning : preflightResult.output_actions.warnings())
    {
      REQUIRE(warning.code != -580095);
    }
  }
}

TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: Phase and Laue Index Bounds", "[OrientationAnalysis][NeighborOrientationCorrelationFilter]")
{
  using namespace noc_oracle;

  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);

  OracleFixture fixture(3, 1, 1, {ebsdlib::CrystalStructure::UnknownCrystalStructure, ebsdlib::CrystalStructure::Cubic_High});
  fixture.ci[fixture.idx(1, 0, 0)] = k_BadCI;

  auto executeFixture = [&](const OracleFixture& configuredFixture) {
    DataStructure dataStructure = BuildDataStructure(configuredFixture);
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_CellPhasesPath));
    const auto& cellPhasesArrayRef = dataStructure.getDataRefAs<Int32ArrayType>(k_CellPhasesPath);
    if(Application::Instance()->getIOManager("HDF5-OOC") != nullptr)
    {
      REQUIRE(cellPhasesArrayRef.getDataStoreRef().getDataFormat() == "HDF5-OOC");
    }

    NeighborOrientationCorrelationFilter filter;
    Arguments args;
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(k_GeomPath));
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_MinConfidence_Key, std::make_any<float32>(k_MinConfidence));
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_MisorientationTolerance_Key, std::make_any<float32>(k_ToleranceDeg));
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_Level_Key, std::make_any<int32>(5));
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_CorrelationArrayPath_Key, std::make_any<DataPath>(k_CIPath));
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(k_CellPhasesPath));
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_QuatsArrayPath_Key, std::make_any<DataPath>(k_CellQuatsPath));
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(k_XtalPath));
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_IgnoredDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(std::vector<DataPath>{}));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    return filter.execute(dataStructure, args);
  };

  SECTION("Participating Phase returns an error")
  {
    std::ranges::fill(fixture.phases, 2);
    auto executeResult = executeFixture(fixture);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -580096);
  }

  SECTION("Participating Laue index returns an error")
  {
    fixture.crystal_structures[1] = 999U;
    auto executeResult = executeFixture(fixture);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -580097);
  }

  SECTION("Nonpositive neighbor Phases are ignored")
  {
    std::ranges::fill(fixture.phases, 0);
    auto executeResult = executeFixture(fixture);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }
}

TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: SIMPL Backwards Compatibility", "[OrientationAnalysis][NeighborOrientationCorrelationFilter][BackwardsCompatibility]")
{
  auto app = Application::GetOrCreateInstance();
  unit_test::LoadPlugins();
  auto* filterListPtr = app->getFilterList();

  const fs::path conversionDir = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion";

  const std::vector<std::pair<std::string, fs::path>> fixtures = {
      {"SIMPL 6.5 (UUID)", conversionDir / "6_5" / "NeighborOrientationCorrelationFilter.json"},
      {"SIMPL 6.4 (Filter_Name)", conversionDir / "6_4" / "NeighborOrientationCorrelationFilter.json"},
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
      REQUIRE(filterPtr->uuid() == FilterTraits<NeighborOrientationCorrelationFilter>::uuid);

      CHECK(pipelineFilterPtr->getComments().empty());

      const Arguments args = pipelineFilterPtr->getArguments();
      CHECK(args.value<float32>(NeighborOrientationCorrelationFilter::k_MinConfidence_Key) == 2.5f);
      CHECK(args.value<float32>(NeighborOrientationCorrelationFilter::k_MisorientationTolerance_Key) == 2.5f);
      CHECK(args.value<int32>(NeighborOrientationCorrelationFilter::k_Level_Key) == 5);
      CHECK(args.value<DataPath>(NeighborOrientationCorrelationFilter::k_ImageGeometryPath_Key) == DataPath({"DataContainer"}));
      CHECK(args.value<DataPath>(NeighborOrientationCorrelationFilter::k_CorrelationArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<DataPath>(NeighborOrientationCorrelationFilter::k_CellPhasesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<DataPath>(NeighborOrientationCorrelationFilter::k_QuatsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<DataPath>(NeighborOrientationCorrelationFilter::k_CrystalStructuresArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      // Pipeline loading verifies MultiDataArraySelectionFilterParameterConverter.
    }
  }
}

// Oracle fixtures use z*ny*nx + y*nx + x linear indexing.

TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: Oracle F01 - uniform neighbors 3D", "[OrientationAnalysis][NeighborOrientationCorrelationFilter]")
{
  using namespace noc_oracle;
  unit_test::LoadPlugins();

  // Fully tied neighbors select the final +Z neighbor at index 87.
  OracleFixture fixture(5, 5, 5, {999, 1});
  const usize center = fixture.idx(2, 2, 2);
  fixture.ci[center] = k_BadCI;
  fixture.angles_deg[center] = 30.0;

  DataStructure dataStructure = BuildDataStructure(fixture);
  const CellSnapshot before = Capture(dataStructure);
  ExecuteFixture(dataStructure, 5);

  // Only the center receives the original tuple from index 87.
  VerifyAgainstSnapshot(dataStructure, before, {{62, 87}});
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: Oracle F02 - dissimilar neighbors untouched", "[OrientationAnalysis][NeighborOrientationCorrelationFilter]")
{
  using namespace noc_oracle;
  unit_test::LoadPlugins();

  // All neighbor pairs exceed the tolerance, so no tuple is replaced.
  OracleFixture fixture(5, 5, 5, {999, 1});
  const usize center = fixture.idx(2, 2, 2);
  fixture.ci[center] = k_BadCI;
  fixture.angles_deg[center] = 44.0;
  const std::array<usize, 6> neighbors = {37, 57, 61, 63, 67, 87};
  const std::array<float64, 6> angles = {10.0, 17.0, 24.0, 31.0, 38.0, 45.0};
  for(usize j = 0; j < 6; j++)
  {
    fixture.angles_deg[neighbors[j]] = angles[j];
  }

  DataStructure dataStructure = BuildDataStructure(fixture);
  const CellSnapshot before = Capture(dataStructure);
  ExecuteFixture(dataStructure, 5);

  VerifyAgainstSnapshot(dataStructure, before, {});
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

namespace noc_ooc_test
{
const std::string k_GeomName("Image Geometry");
const std::string k_CellDataName("Cell Data");

const DataPath k_GeomPath({k_GeomName});
const DataPath k_CellDataPath = k_GeomPath.createChildPath(k_CellDataName);
const DataPath k_CIPath = k_CellDataPath.createChildPath("Confidence Index");
const DataPath k_QuatsPath = k_CellDataPath.createChildPath("Quats");
const DataPath k_PhasesPath = k_CellDataPath.createChildPath("Phases");
const DataPath k_CrystalStructuresPath = k_GeomPath.createChildPath("Ensemble Data").createChildPath("CrystalStructures");

static void BuildTestData(DataStructure& dataStructure, usize dimX, usize dimY, usize dimZ, usize blockSize)
{
  const ShapeType cellTupleShape = {dimZ, dimY, dimX};
  const usize sliceSize = dimX * dimY;

  auto* imageGeomPtr = ImageGeom::Create(dataStructure, k_GeomName);
  imageGeomPtr->setDimensions({dimX, dimY, dimZ});
  REQUIRE(imageGeomPtr->setSpacing({1.0f, 1.0f, 1.0f}).valid());
  REQUIRE(imageGeomPtr->setOrigin({0.0f, 0.0f, 0.0f}).valid());

  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, k_CellDataName, cellTupleShape, imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);

  auto quatsDataStore = data_store_utilities::CreateDataStore<float32>(dataStructure, k_QuatsPath, cellTupleShape, {4});
  auto* quatsArrayPtr = DataArray<float32>::Create(dataStructure, "Quats", quatsDataStore, cellAmPtr->getId());
  auto& quatsStore = quatsArrayPtr->getDataStoreRef();

  auto phasesDataStore = data_store_utilities::CreateDataStore<int32>(dataStructure, k_PhasesPath, cellTupleShape, {1});
  auto* phasesArrayPtr = DataArray<int32>::Create(dataStructure, "Phases", phasesDataStore, cellAmPtr->getId());
  auto& phasesStore = phasesArrayPtr->getDataStoreRef();

  auto ciDataStore = data_store_utilities::CreateDataStore<float32>(dataStructure, k_CIPath, cellTupleShape, {1});
  auto* ciArrayPtr = DataArray<float32>::Create(dataStructure, "Confidence Index", ciDataStore, cellAmPtr->getId());
  auto& ciStore = ciArrayPtr->getDataStoreRef();

  const usize blocksPerDimX = dimX / blockSize;
  const usize blocksPerDimY = dimY / blockSize;

  std::vector<float32> quatsBuf(sliceSize * 4);
  std::vector<int32> phasesBuf(sliceSize);
  std::vector<float32> ciBuf(sliceSize);

  for(usize z = 0; z < dimZ; z++)
  {
    for(usize y = 0; y < dimY; y++)
    {
      for(usize x = 0; x < dimX; x++)
      {
        const usize inSlice = y * dimX + x;
        phasesBuf[inSlice] = 1;

        usize bx = x / blockSize;
        usize by = y / blockSize;
        usize bz = z / blockSize;
        float32 angle = static_cast<float32>(bz * blocksPerDimY * blocksPerDimX + by * blocksPerDimX + bx) * 0.1f;
        float32 sinHalf = std::sin(angle * 0.5f);
        float32 cosHalf = std::cos(angle * 0.5f);

        const usize qIdx = inSlice * 4;
        quatsBuf[qIdx] = cosHalf;
        quatsBuf[qIdx + 1] = sinHalf * std::numbers::inv_sqrt3_v<float>; // 1/sqrt(3)
        quatsBuf[qIdx + 2] = sinHalf * std::numbers::inv_sqrt3_v<float>;
        quatsBuf[qIdx + 3] = sinHalf * std::numbers::inv_sqrt3_v<float>;

        bool isBoundary = (x % blockSize == 0) || (y % blockSize == 0) || (z % blockSize == 0);
        bool isNoisy = ((x * 7 + y * 13 + z * 29) % 10 == 0);
        ciBuf[inSlice] = (isBoundary || isNoisy) ? 0.05f : 0.9f;
      }
    }
    const usize zOffset = z * sliceSize;
    auto quatsStoreWriteResult = quatsStore.copyFromBuffer(zOffset * 4, nonstd::span<const float32>(quatsBuf.data(), sliceSize * 4));
    SIMPLNX_RESULT_REQUIRE_VALID(quatsStoreWriteResult);
    auto phasesStoreWriteResult = phasesStore.copyFromBuffer(zOffset, nonstd::span<const int32>(phasesBuf.data(), sliceSize));
    SIMPLNX_RESULT_REQUIRE_VALID(phasesStoreWriteResult);
    auto ciStoreWriteResult = ciStore.copyFromBuffer(zOffset, nonstd::span<const float32>(ciBuf.data(), sliceSize));
    SIMPLNX_RESULT_REQUIRE_VALID(ciStoreWriteResult);
  }

  auto* ensembleAmPtr = AttributeMatrix::Create(dataStructure, "Ensemble Data", {2}, imageGeomPtr->getId());
  auto crystalStructuresDataStore = data_store_utilities::CreateDataStore<uint32>(dataStructure, k_CrystalStructuresPath, {2}, {1});
  auto* crystalStructuresArrayPtr = DataArray<uint32>::Create(dataStructure, "CrystalStructures", crystalStructuresDataStore, ensembleAmPtr->getId());
  std::array<uint32, 2> csData = {999, 1};
  auto crystalStructuresArrayWriteResult = crystalStructuresArrayPtr->getDataStoreRef().copyFromBuffer(0, nonstd::span<const uint32>(csData.data(), 2));
  SIMPLNX_RESULT_REQUIRE_VALID(crystalStructuresArrayWriteResult);
}
} // namespace noc_ooc_test

TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: Generate Test Data", "[OrientationAnalysis][NeighborOrientationCorrelationFilter][.GenerateTestData]")
{
  using namespace noc_ooc_test;
  const auto outputDir = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "generated_test_data" / "neighbor_orientation_correlation";
  fs::create_directories(outputDir);

  // The 200-cubed fixture uses 25-tuple blocks to exercise bounded I/O.
  {
    DataStructure buildDS;
    BuildTestData(buildDS, 200, 200, 200, 25);
    unit_test::WriteTestDataStructure(buildDS, outputDir / "large_input.dream3d");
  }
}

TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: Oracle F03 - argmax selection (D3 regression)", "[OrientationAnalysis][NeighborOrientationCorrelationFilter]")
{
  using namespace noc_oracle;
  unit_test::LoadPlugins();

  // The four-neighbor clique must choose +X, the final highest-count neighbor.
  // This prevents a lower-count +Z neighbor from winning.
  OracleFixture fixture(5, 5, 5, {999, 1});
  const usize center = fixture.idx(2, 2, 2);
  fixture.ci[center] = k_BadCI;
  fixture.angles_deg[center] = 10.0;
  const std::array<usize, 6> neighbors = {37, 57, 61, 63, 67, 87};
  const std::array<float64, 6> angles = {0.0, 1.0, 2.0, 1.5, 20.0, 21.0};
  for(usize j = 0; j < 6; j++)
  {
    fixture.angles_deg[neighbors[j]] = angles[j];
  }

  DataStructure dataStructure = BuildDataStructure(fixture);
  const CellSnapshot before = Capture(dataStructure);
  ExecuteFixture(dataStructure, 5);

  VerifyAgainstSnapshot(dataStructure, before, {{62, 63}});
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

namespace
{
// A dissimilar 3x3x3 bad cube needs three erosion passes. This fixture detects
// an incorrect cleanup-pass count.
noc_oracle::OracleFixture BuildCascadeFixture()
{
  noc_oracle::OracleFixture fixture(7, 7, 7, {999, 1});
  for(usize z = 2; z <= 4; z++)
  {
    for(usize y = 2; y <= 4; y++)
    {
      for(usize x = 2; x <= 4; x++)
      {
        const usize i = fixture.idx(x, y, z);
        fixture.ci[i] = noc_oracle::k_BadCI;
        fixture.angles_deg[i] = 6.0 + 6.0 * static_cast<float64>((x + 2 * y + 3 * z) % 7);
      }
    }
  }
  return fixture;
}
} // namespace

TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: Oracle F04 - pass schedule Level 2 (D2 regression)", "[OrientationAnalysis][NeighborOrientationCorrelationFilter]")
{
  using namespace noc_oracle;
  unit_test::LoadPlugins();

  // Level two gives four passes, enough to fill the three-pass cascade.
  OracleFixture fixture = BuildCascadeFixture();
  DataStructure dataStructure = BuildDataStructure(fixture);
  ExecuteFixture(dataStructure, 2);

  const auto& ciRef = dataStructure.getDataRefAs<Float32ArrayType>(k_CIPath).getDataStoreRef();
  const auto& quatsRef = dataStructure.getDataRefAs<Float32ArrayType>(k_CellQuatsPath).getDataStoreRef();
  for(usize i = 0; i < fixture.count(); i++)
  {
    CAPTURE(i);
    REQUIRE(ciRef[i] >= k_MinConfidence);
    // Filled cells must copy an identity quaternion from the good region.
    REQUIRE(quatsRef[i * 4 + 2] == 0.0f);
    REQUIRE(quatsRef[i * 4 + 3] == 1.0f);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: Oracle F10 - pass schedule Level 4 (D2 regression)", "[OrientationAnalysis][NeighborOrientationCorrelationFilter]")
{
  using namespace noc_oracle;
  unit_test::LoadPlugins();

  // Level four gives two passes and leaves only the cube center.
  OracleFixture fixture = BuildCascadeFixture();
  DataStructure dataStructure = BuildDataStructure(fixture);
  ExecuteFixture(dataStructure, 4);

  const usize cubeCenter = fixture.idx(3, 3, 3);
  const auto& ciRef = dataStructure.getDataRefAs<Float32ArrayType>(k_CIPath).getDataStoreRef();
  for(usize i = 0; i < fixture.count(); i++)
  {
    CAPTURE(i);
    if(i == cubeCenter)
    {
      REQUIRE(ciRef[i] < k_MinConfidence);
    }
    else
    {
      REQUIRE(ciRef[i] >= k_MinConfidence);
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: Oracle F05 - mixed-phase pair never similar (D1 regression)", "[OrientationAnalysis][NeighborOrientationCorrelationFilter]")
{
  using namespace noc_oracle;
  unit_test::LoadPlugins();

  // Only same-phase neighbors can contribute. The mixed-phase +X neighbor must
  // not replace the center.
  OracleFixture fixture(5, 5, 1, {999, 1, 1});
  const usize center = fixture.idx(2, 2, 0);
  fixture.ci[center] = k_BadCI;
  fixture.angles_deg[center] = 10.0;
  fixture.angles_deg[fixture.idx(2, 1, 0)] = 0.0;
  fixture.angles_deg[fixture.idx(1, 2, 0)] = 1.0;
  fixture.angles_deg[fixture.idx(3, 2, 0)] = 2.0;
  fixture.phases[fixture.idx(3, 2, 0)] = 2;
  fixture.angles_deg[fixture.idx(2, 3, 0)] = 40.0;

  DataStructure dataStructure = BuildDataStructure(fixture);
  const CellSnapshot before = Capture(dataStructure);
  ExecuteFixture(dataStructure, 5);

  VerifyAgainstSnapshot(dataStructure, before, {{12, 11}});
  const auto& phasesRef = dataStructure.getDataRefAs<Int32ArrayType>(k_CellPhasesPath).getDataStoreRef();
  REQUIRE(phasesRef[center] == 1);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: Oracle F06 - phase-0 neighbors never counted", "[OrientationAnalysis][NeighborOrientationCorrelationFilter]")
{
  using namespace noc_oracle;
  unit_test::LoadPlugins();

  // Phase-zero neighbors must not contribute or become source tuples.
  OracleFixture fixture(5, 5, 5, {999, 1, 1});
  const usize center = fixture.idx(2, 2, 2);
  fixture.ci[center] = k_BadCI;
  fixture.angles_deg[center] = 10.0;
  fixture.angles_deg[37] = 0.0;
  fixture.angles_deg[57] = 1.0;
  fixture.angles_deg[61] = 30.0;
  fixture.angles_deg[63] = 38.0;
  fixture.phases[67] = 0;
  fixture.phases[87] = 0;

  DataStructure dataStructure = BuildDataStructure(fixture);
  const CellSnapshot before = Capture(dataStructure);
  ExecuteFixture(dataStructure, 5);

  VerifyAgainstSnapshot(dataStructure, before, {{62, 57}});
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: Oracle F07 - 2D image", "[OrientationAnalysis][NeighborOrientationCorrelationFilter]")
{
  using namespace noc_oracle;
  unit_test::LoadPlugins();

  // A z-degenerate image selects the final in-plane +Y neighbor.
  OracleFixture fixture(5, 5, 1, {999, 1});
  const usize center = fixture.idx(2, 2, 0);
  fixture.ci[center] = k_BadCI;
  fixture.angles_deg[center] = 30.0;

  DataStructure dataStructure = BuildDataStructure(fixture);
  const CellSnapshot before = Capture(dataStructure);
  ExecuteFixture(dataStructure, 5);

  VerifyAgainstSnapshot(dataStructure, before, {{12, 17}});
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: Oracle F08 - Laue-class folding (hex vs cubic)", "[OrientationAnalysis][NeighborOrientationCorrelationFilter]")
{
  using namespace noc_oracle;
  unit_test::LoadPlugins();

  // The 37/87 pair differs by 58 degrees. Hexagonal folds it to 2 degrees;
  // cubic folds it to 32. Hex replaces the center with 87; cubic keeps it.
  const std::array<usize, 6> neighbors = {37, 57, 61, 63, 67, 87};
  const std::array<float64, 6> angles = {0.0, 20.0, 27.0, 34.0, 41.0, 58.0};

  SECTION("Hexagonal-High: 58 deg folds to 2 deg -> center replaced by +Z neighbor 87")
  {
    OracleFixture fixture(5, 5, 5, {999, 0});
    const usize center = fixture.idx(2, 2, 2);
    fixture.ci[center] = k_BadCI;
    for(usize j = 0; j < 6; j++)
    {
      fixture.angles_deg[neighbors[j]] = angles[j];
    }
    DataStructure dataStructure = BuildDataStructure(fixture);
    const CellSnapshot before = Capture(dataStructure);
    ExecuteFixture(dataStructure, 5);
    VerifyAgainstSnapshot(dataStructure, before, {{62, 87}});
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }

  SECTION("Cubic-High: 58 deg folds to 32 deg -> no similar pair, center untouched")
  {
    OracleFixture fixture(5, 5, 5, {999, 1});
    const usize center = fixture.idx(2, 2, 2);
    fixture.ci[center] = k_BadCI;
    for(usize j = 0; j < 6; j++)
    {
      fixture.angles_deg[neighbors[j]] = angles[j];
    }
    DataStructure dataStructure = BuildDataStructure(fixture);
    const CellSnapshot before = Capture(dataStructure);
    ExecuteFixture(dataStructure, 5);
    VerifyAgainstSnapshot(dataStructure, before, {});
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: Oracle F09 - ignored arrays untouched (I2)", "[OrientationAnalysis][NeighborOrientationCorrelationFilter]")
{
  using namespace noc_oracle;
  unit_test::LoadPlugins();

  // Ignored Payload2 must retain its original tuple while other arrays transfer.
  OracleFixture fixture(5, 5, 5, {999, 1});
  const usize center = fixture.idx(2, 2, 2);
  fixture.ci[center] = k_BadCI;
  fixture.angles_deg[center] = 30.0;

  DataStructure dataStructure = BuildDataStructure(fixture);
  const CellSnapshot before = Capture(dataStructure);
  ExecuteFixture(dataStructure, 5, {k_Payload2Path});

  VerifyAgainstSnapshot(dataStructure, before, {{62, 87}}, {"Payload2"});
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: Oracle F13 - NeighborList and String cell arrays transferred", "[OrientationAnalysis][NeighborOrientationCorrelationFilter]")
{
  using namespace noc_oracle;
  unit_test::LoadPlugins();

  // F13 adds NeighborList and StringArray to F01. Their transfer matches legacy
  // DREAM3D 6.5.171 behavior: a replaced cell copies the complete source tuple.
  OracleFixture fixture(5, 5, 5, {999, 1});
  const usize center = fixture.idx(2, 2, 2);
  const usize source = 87;
  fixture.ci[center] = k_BadCI;
  fixture.angles_deg[center] = 30.0;

  DataStructure dataStructure = BuildDataStructure(fixture);
  auto* cellAMPtr = dataStructure.getDataAs<AttributeMatrix>(k_CellAMPath);
  REQUIRE(cellAMPtr != nullptr);
  const std::vector<usize> tupleShape = {fixture.nz, fixture.ny, fixture.nx};

  auto* neighborListPtr = NeighborList<int32>::Create(dataStructure, "NeighborIds", tupleShape, cellAMPtr->getId());
  std::vector<std::string> strings(fixture.count());
  for(usize i = 0; i < fixture.count(); i++)
  {
    neighborListPtr->setList(static_cast<int32>(i), std::vector<int32>{static_cast<int32>(i)});
    strings[i] = fmt::format("cell_{}", i);
  }
  const DataPath neighborListPath = k_CellAMPath.createChildPath("NeighborIds");
  auto* stringArrayPtr = StringArray::CreateWithValues(dataStructure, "Labels", tupleShape, strings, cellAMPtr->getId());
  REQUIRE(stringArrayPtr != nullptr);
  const DataPath stringArrayPath = k_CellAMPath.createChildPath("Labels");

  const CellSnapshot before = Capture(dataStructure);
  ExecuteFixture(dataStructure, 5);

  VerifyAgainstSnapshot(dataStructure, before, {{center, source}});

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<NeighborList<int32>>(neighborListPath));
  const auto& resultNeighborList = dataStructure.getDataRefAs<NeighborList<int32>>(neighborListPath);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<StringArray>(stringArrayPath));
  const auto& resultStrings = dataStructure.getDataRefAs<StringArray>(stringArrayPath);
  for(usize i = 0; i < fixture.count(); i++)
  {
    const usize expected = (i == center) ? source : i;
    CAPTURE(i, expected);
    REQUIRE(resultNeighborList.getList(static_cast<int32>(i)) == std::vector<int32>{static_cast<int32>(expected)});
    REQUIRE(resultStrings[i] == fmt::format("cell_{}", expected));
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: Oracle F11 - volume corner", "[OrientationAnalysis][NeighborOrientationCorrelationFilter]")
{
  using namespace noc_oracle;
  unit_test::LoadPlugins();

  // A corner has three valid neighbors and selects the final +Z neighbor.
  OracleFixture fixture(4, 4, 4, {999, 1});
  fixture.ci[0] = k_BadCI;
  fixture.angles_deg[0] = 20.0;
  fixture.angles_deg[fixture.idx(1, 0, 0)] = 0.0;
  fixture.angles_deg[fixture.idx(0, 1, 0)] = 1.0;
  fixture.angles_deg[fixture.idx(0, 0, 1)] = 2.0;

  DataStructure dataStructure = BuildDataStructure(fixture);
  const CellSnapshot before = Capture(dataStructure);
  ExecuteFixture(dataStructure, 5);

  VerifyAgainstSnapshot(dataStructure, before, {{0, 16}});
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: Oracle F12 - anisotropic dims", "[OrientationAnalysis][NeighborOrientationCorrelationFilter]")
{
  using namespace noc_oracle;
  unit_test::LoadPlugins();

  // Asymmetric dimensions detect x, y, or z stride swaps. The highest-count
  // tie must select -X.
  OracleFixture fixture(4, 5, 3, {999, 1});
  const usize center = fixture.idx(1, 2, 1);
  REQUIRE(center == 29);
  fixture.ci[center] = k_BadCI;
  fixture.angles_deg[center] = 10.0;
  const std::array<usize, 6> neighbors = {9, 25, 28, 30, 33, 49};
  const std::array<float64, 6> angles = {0.0, 1.0, 2.0, 20.0, 21.0, 40.0};
  for(usize j = 0; j < 6; j++)
  {
    fixture.angles_deg[neighbors[j]] = angles[j];
  }

  DataStructure dataStructure = BuildDataStructure(fixture);
  const CellSnapshot before = Capture(dataStructure);
  ExecuteFixture(dataStructure, 5);

  VerifyAgainstSnapshot(dataStructure, before, {{29, 28}});
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: Class 4 - Level >= 6 is a no-op (I4)", "[OrientationAnalysis][NeighborOrientationCorrelationFilter]")
{
  using namespace noc_oracle;
  unit_test::LoadPlugins();

  // The level loop runs 6 - Level passes; Level = 6 (the parameter default) runs zero
  // passes, so the output must be bit-identical to the input.
  OracleFixture fixture(5, 5, 5, {999, 1});
  const usize center = fixture.idx(2, 2, 2);
  fixture.ci[center] = k_BadCI;
  fixture.angles_deg[center] = 30.0;

  DataStructure dataStructure = BuildDataStructure(fixture);
  const CellSnapshot before = Capture(dataStructure);
  ExecuteFixture(dataStructure, 6);

  VerifyAgainstSnapshot(dataStructure, before, {});
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::NeighborOrientationCorrelationFilter: Geometry cell tuple counts", "[OrientationAnalysis][NeighborOrientationCorrelationFilter][TupleCount]")
{
  // Cases 0-5 cover short, long, and matching inputs. Case 6 keeps matching
  // inputs in separate matrices to check the repair boundary.
  const int testCase = GENERATE(0, 1, 2, 3, 4, 5, 6);
  CAPTURE(testCase);
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "TupleGeometry");
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({2, 2, 2});
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, "Cell Data", {2, 2, 2}, imageGeomPtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  imageGeomPtr->setCellData(*cellDataPtr);

  NeighborOrientationCorrelationFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"TupleGeometry"})));
  const usize commonCount = testCase == 0 ? 4 : (testCase == 1 ? 12 : 8);
  const usize count0 = testCase == 3 ? 4 : commonCount;
  auto* inputAM0Ptr = AttributeMatrix::Create(dataStructure, "Input0", {count0});
  REQUIRE(inputAM0Ptr != nullptr);
  REQUIRE(DataArray<float32>::CreateWithStore<DataStore<float32>>(dataStructure, "Confidence", {count0}, {1}, inputAM0Ptr->getId()) != nullptr);
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_CorrelationArrayPath_Key, std::make_any<DataPath>(DataPath({"Input0", "Confidence"})));
  const usize count1 = testCase == 4 ? 4 : commonCount;
  const std::string phasesParentName = testCase == 2 ? "Input0" : "Input1";
  auto* inputAM1Ptr = testCase == 2 ? inputAM0Ptr : AttributeMatrix::Create(dataStructure, phasesParentName, {count1});
  REQUIRE(inputAM1Ptr != nullptr);
  REQUIRE(DataArray<int32>::CreateWithStore<DataStore<int32>>(dataStructure, "Phases", {count1}, {1}, inputAM1Ptr->getId()) != nullptr);
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(DataPath({phasesParentName, "Phases"})));
  const usize count2 = testCase == 5 ? 4 : commonCount;
  const std::string quatsParentName = testCase == 2 ? "Input0" : "Input2";
  auto* inputAM2Ptr = testCase == 2 ? inputAM0Ptr : AttributeMatrix::Create(dataStructure, quatsParentName, {count2});
  REQUIRE(inputAM2Ptr != nullptr);
  REQUIRE(DataArray<float32>::CreateWithStore<DataStore<float32>>(dataStructure, "Quats", {count2}, {4}, inputAM2Ptr->getId()) != nullptr);
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_QuatsArrayPath_Key, std::make_any<DataPath>(DataPath({quatsParentName, "Quats"})));
  REQUIRE(UInt32ArrayType::CreateWithStore<DataStore<uint32>>(dataStructure, "CrystalStructures", {2}, {1}) != nullptr);
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"CrystalStructures"})));
  args.insertOrAssign(NeighborOrientationCorrelationFilter::k_Level_Key, std::make_any<int32>(5));

  const auto result = filter.preflight(dataStructure, args);
  if(testCase == 2 || testCase == 6)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Input0", "Confidence"})));
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(args.value<DataPath>(NeighborOrientationCorrelationFilter::k_CellPhasesArrayPath_Key)));
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(args.value<DataPath>(NeighborOrientationCorrelationFilter::k_QuatsArrayPath_Key)));
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt32ArrayType>(DataPath({"CrystalStructures"})));
    auto& confidence = dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Input0", "Confidence"}));
    auto& phases = dataStructure.getDataRefAs<Int32ArrayType>(args.value<DataPath>(NeighborOrientationCorrelationFilter::k_CellPhasesArrayPath_Key));
    auto& quats = dataStructure.getDataRefAs<Float32ArrayType>(args.value<DataPath>(NeighborOrientationCorrelationFilter::k_QuatsArrayPath_Key));
    auto& crystalStructures = dataStructure.getDataRefAs<UInt32ArrayType>(DataPath({"CrystalStructures"}));
    confidence.fill(0.9F);
    phases.fill(1);
    quats.fill(0.0F);
    crystalStructures.fill(ebsdlib::CrystalStructure::Cubic_High);
    for(usize cell = 0; cell < 8; cell++)
    {
      quats[cell * 4 + 3] = 1.0F;
    }
    // At corner 0, neighbors 1, 2, and 4 form one identical phase-1 group.
    // All similarity counts tie, so the final +Z neighbor (4) supplies the repair.
    confidence[0] = 0.01F;
    phases[0] = 0;
    quats[2] = 1.0F;
    quats[3] = 0.0F;

    auto* ignoredPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Ignored", {8}, {1}, inputAM0Ptr->getId());
    REQUIRE(ignoredPtr != nullptr);
    for(usize cell = 0; cell < 8; cell++)
    {
      (*ignoredPtr)[cell] = static_cast<int32>(100 + cell);
    }
    args.insertOrAssign(NeighborOrientationCorrelationFilter::k_IgnoredDataArrayPaths_Key, std::make_any<std::vector<DataPath>>(std::vector<DataPath>{DataPath({"Input0", "Ignored"})}));

    const auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    for(usize cell = 0; cell < 8; cell++)
    {
      CAPTURE(cell);
      const bool externalBadCell = testCase == 6 && cell == 0;
      CHECK(confidence[cell] == 0.9F);
      CHECK(phases[cell] == (externalBadCell ? 0 : 1));
      CHECK(quats[cell * 4] == 0.0F);
      CHECK(quats[cell * 4 + 1] == 0.0F);
      CHECK(quats[cell * 4 + 2] == (externalBadCell ? 1.0F : 0.0F));
      CHECK(quats[cell * 4 + 3] == (externalBadCell ? 0.0F : 1.0F));
      CHECK((*ignoredPtr)[cell] == static_cast<int32>(100 + cell));
    }
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    const auto& errorRef = result.output_actions.errors()[0];
    const std::vector<DataPath> inputPaths = {DataPath({"Input0", "Confidence"}), DataPath({"Input1", "Phases"}), DataPath({"Input2", "Quats"})};
    if(testCase >= 3)
    {
      CHECK(errorRef.code == -580093);
      CHECK(errorRef.message.find(fmt::format("DataPath: {}    | Tuple Count: 4", inputPaths[static_cast<usize>(testCase - 3)].toString())) != std::string::npos);
    }
    else
    {
      CHECK(errorRef.code == -580098);
      CHECK(errorRef.message.find(inputPaths[0].toString()) != std::string::npos);
      CHECK(errorRef.message.find(testCase == 1 ? "12 tuples" : "4 tuples") != std::string::npos);
      CHECK(errorRef.message.find("8 cells") != std::string::npos);
      CHECK(errorRef.message.find("TupleGeometry") != std::string::npos);
    }
  }
}
