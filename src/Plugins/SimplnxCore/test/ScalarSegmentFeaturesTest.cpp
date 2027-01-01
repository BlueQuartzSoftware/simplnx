#include "SimplnxCore/Filters/Algorithms/ScalarSegmentFeatures.hpp"
#include "SimplnxCore/Filters/ComputeFeatureCentroidsFilter.hpp"
#include "SimplnxCore/Filters/ComputeFeatureSizesFilter.hpp"
#include "SimplnxCore/Filters/CreateGeometryFilter.hpp"
#include "SimplnxCore/Filters/KeepRemoveRankedFeaturesFilter.hpp"
#include "SimplnxCore/Filters/ScalarSegmentFeaturesFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureWriter.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/UnitTest/CellTupleCountTest.hpp"
#include "simplnx/UnitTest/SegmentFeaturesTestUtils.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/Parsing/DREAM3D/Dream3dIO.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5FileIO.hpp"

#include <catch2/catch.hpp>

#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <set>

using namespace nx::core;
using namespace nx::core::unit_test;
using namespace nx::core::constants;

namespace
{
// These paths select the segmentation exemplar archive.
const std::string k_ArchiveName = "segment_features_exemplars.tar.gz";
const std::string k_DataDirName = "segment_features_exemplars";
const fs::path k_DataDir = fs::path(unit_test::k_TestFilesDir.view()) / k_DataDirName;
const fs::path k_SmallExemplarFile = k_DataDir / "scalar_small.dream3d";
const fs::path k_LargeExemplarFile = k_DataDir / "scalar_large.dream3d";

// These names define the generated geometry hierarchy.
constexpr StringLiteralType k_GeomName = "DataContainer";
constexpr StringLiteralType k_CellDataName = "CellData";
constexpr StringLiteralType k_FeatureDataName = "CellFeatureData";

// These paths select generated segmentation arrays.
const DataPath k_GeomPath({k_GeomName});
const DataPath k_FeatureIdsPath({k_GeomName, k_CellDataName, "FeatureIds"});
const DataPath k_ActivePath({k_GeomName, k_FeatureDataName, "Active"});
const DataPath k_MaskPath({k_GeomName, k_CellDataName, "Mask"});

// These dimensions define the small and large generated fixtures.
constexpr usize k_SmallDim = 15;
constexpr usize k_SmallBlockSize = 5;
constexpr usize k_LargeDim = 200;
constexpr usize k_LargeBlockSize = 25;

/**
 * @brief Populates ScalarSegmentFeaturesFilter arguments.
 * @param args Receives the filter arguments.
 * @param useMask True to use k_MaskPath.
 * @param isPeriodic True to connect cells across opposite geometry boundaries.
 * @param tolerance Maximum scalar difference within one feature.
 * @param neighborScheme 0 for face neighbors or 1 for all connected neighbors.
 * @param randomize True to randomize output feature identifiers.
 */
void SetupArgs(Arguments& args, bool useMask, bool isPeriodic, int tolerance, ChoicesParameter::ValueType neighborScheme = 0, bool randomize = false)
{
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_GridGeomPath_Key, std::make_any<DataPath>(k_GeomPath));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_InputArrayPathKey, std::make_any<DataPath>(DataPath({k_GeomName, k_CellDataName, "ScalarData"})));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_ScalarToleranceKey, std::make_any<int>(tolerance));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(useMask));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(useMask ? k_MaskPath : DataPath{}));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_NeighborScheme_Key, std::make_any<ChoicesParameter::ValueType>(neighborScheme));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_IsPeriodic_Key, std::make_any<bool>(isPeriodic));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_FeatureIdsName_Key, std::make_any<std::string>("FeatureIds"));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_CellFeatureName_Key, std::make_any<std::string>(std::string(k_FeatureDataName)));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>("Active"));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_RandomizeFeatures_Key, std::make_any<bool>(randomize));
}
} // namespace

TEST_CASE("SimplnxCore::ScalarSegmentFeatures: preflight reports an overflowing grid", "[SimplnxCore][ScalarSegmentFeatures]")
{
  DataStructure data;
  auto* gridPtr = ImageGeom::Create(data, "Image");
  REQUIRE(gridPtr != nullptr);
  // The unchecked cell count wraps to zero, matching the selected array.
  gridPtr->setDimensions({std::numeric_limits<usize>::max() / 2 + 1, 2, 1});
  auto* cellsPtr = AttributeMatrix::Create(data, "Cells", TupleShapeType({0}), gridPtr->getId());
  REQUIRE(cellsPtr != nullptr);
  gridPtr->setCellData(*cellsPtr);
  REQUIRE(Int32ArrayType::CreateWithStore<DataStore<int32>>(data, "Values", {0}, {1}, cellsPtr->getId()) != nullptr);
  const ScalarSegmentFeaturesFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_GridGeomPath_Key, DataPath({"Image"}));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_InputArrayPathKey, DataPath({"Image", "Cells", "Values"}));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_UseMask_Key, false);
  const auto result = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  CHECK(result.output_actions.errors().front().code == -79001);
  CHECK(result.output_actions.errors().front().message.find("Image") != std::string::npos);
}

TEST_CASE("SimplnxCore::ScalarSegmentFeatures: Rank features by size after segmentation", "[SimplnxCore][ScalarSegmentFeatures][ComputeFeatureSizes][KeepRemoveRankedFeatures]")
{
  const auto scenario = GENERATE(from_range(SelectAlgorithmTestScenariosForInMemoryStores()));
  const bool excludeAll = GENERATE(false, true);
  CAPTURE(scenario, excludeAll);
  AlgorithmTestScope scope(scenario);

  DataStructure data;
  const auto* cellsPtr = BuildSegmentFeaturesTestGeometry(data, {3, 2, 1}, std::string(k_GeomName), std::string(k_CellDataName));
  const ShapeType cellShape = {1, 2, 3};
  auto* signalPtr = CreateTestDataArray<int32>(data, "ScalarData", cellShape, {1}, cellsPtr->getId());
  constexpr std::array<int32, 6> k_Signal = {10, 10, 90, 10, 10, 90};
  const auto written = signalPtr->getDataStoreRef().copyFromBuffer(0, k_Signal);
  SIMPLNX_RESULT_REQUIRE_VALID(written);
  if(excludeAll)
  {
    CreateTestDataArray<uint8>(data, "Mask", cellShape, {1}, cellsPtr->getId())->fill(0);
  }

  const auto featuresPath = k_ActivePath.getParent();
  const auto volumesPath = featuresPath.createChildPath("Volumes");
  const auto diametersPath = featuresPath.createChildPath("EquivalentDiameters");
  const auto countsPath = featuresPath.createChildPath("NumElements");
  Pipeline pipeline;
  Arguments segment;
  SetupArgs(segment, excludeAll, false, 1);
  REQUIRE(pipeline.push_back(std::make_unique<ScalarSegmentFeaturesFilter>(), segment));
  Arguments sizes;
  sizes.insertOrAssign(ComputeFeatureSizesFilter::k_GeometryPath_Key, std::make_any<DataPath>(k_GeomPath));
  sizes.insertOrAssign(ComputeFeatureSizesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(k_FeatureIdsPath));
  sizes.insertOrAssign(ComputeFeatureSizesFilter::k_CellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(featuresPath));
  REQUIRE(pipeline.push_back(std::make_unique<ComputeFeatureSizesFilter>(), sizes));
  Arguments rank;
  rank.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(k_GeomPath));
  rank.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(k_FeatureIdsPath));
  rank.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_RankingArrayPath_Key, std::make_any<DataPath>(volumesPath));
  rank.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_NumFeatures_Key, std::make_any<uint64>(1));
  rank.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_FillRemovedFeatures_Key, std::make_any<bool>(false));
  REQUIRE(pipeline.push_back(std::make_unique<KeepRemoveRankedFeaturesFilter>(), rank));

  DataStructure preview = data;
  REQUIRE(pipeline.preflight(preview, false));
  const auto checkPreviews = [&] {
    for(usize index = 0; index < pipeline.size(); ++index)
    {
      CAPTURE(index);
      const auto& snapshot = pipeline.at(index)->getPreflightStructure();
      REQUIRE(GetRequiredData<Int32ArrayType>(snapshot, k_FeatureIdsPath).getTupleShape().copyDimensions() == cellShape);
      REQUIRE_FALSE(GetRequiredData<AttributeMatrix>(snapshot, featuresPath).getNumberOfTuples().has_value());
      for(const auto& path : {k_ActivePath, volumesPath, diametersPath, countsPath})
      {
        if(index == 0 && path != k_ActivePath)
        {
          REQUIRE_FALSE(snapshot.containsData(path));
          continue;
        }
        const auto& output = GetRequiredData<IDataArray>(snapshot, path);
        REQUIRE_FALSE(output.getNumberOfTuples().has_value());
        REQUIRE(output.getComponentShape() == ShapeType{1});
        REQUIRE(output.getStoreType() == IDataStore::StoreType::Empty);
      }
    }
  };
  checkPreviews();

  // Execute the actual pipeline nodes separately to witness each dispatch and inspect values before compaction.
  const bool segmented = scope.executeFilter(*pipeline.at(0), data, false);
  if(excludeAll)
  {
    REQUIRE_FALSE(segmented);
    const auto errors = dynamic_cast<PipelineFilter&>(*pipeline.at(0)).getErrors();
    REQUIRE(errors.size() == 1);
    REQUIRE(errors.front().code == -87000);
    return;
  }
  REQUIRE(segmented);
  const auto checkLabels = [&](const DataStructure& snapshot, bool ranked) {
    const ShapeType rows = {ranked ? 2U : 3U};
    REQUIRE(GetRequiredData<AttributeMatrix>(snapshot, featuresPath).getShape().requireDimensions() == rows);
    const auto& active = GetRequiredData<UInt8ArrayType>(snapshot, k_ActivePath);
    REQUIRE(active.getTupleShape().copyDimensions() == rows);
    REQUIRE(active[0] == 0);
    REQUIRE(active[1] == 1);
    if(!ranked)
    {
      REQUIRE(active[2] == 1);
    }
    const auto& ids = GetRequiredData<Int32ArrayType>(snapshot, k_FeatureIdsPath);
    REQUIRE(ids.getTupleShape().copyDimensions() == cellShape);
    const int32 rightColumnLabel = ranked ? 0 : 2;
    for(usize i = 0; i < k_Signal.size(); ++i)
    {
      const int32 expected = k_Signal[i] == 10 ? 1 : rightColumnLabel;
      REQUIRE(ids[i] == expected);
    }
  };
  checkLabels(pipeline.at(0)->getDataStructure(), false);
  REQUIRE(scope.executeFilter(*pipeline.at(1), data, false));
  const auto checkSizes = [&](const DataStructure& snapshot, bool ranked) {
    checkLabels(snapshot, ranked);
    const auto& counts = GetRequiredData<Int32ArrayType>(snapshot, countsPath);
    const auto& volumes = GetRequiredData<Float32ArrayType>(snapshot, volumesPath);
    const auto& diameters = GetRequiredData<Float32ArrayType>(snapshot, diametersPath);
    CheckArraysInheritTupleDims(snapshot);
    constexpr std::array<int32, 3> k_Areas = {0, 4, 2};
    for(usize row = 0; row < (ranked ? 2U : 3U); ++row)
    {
      REQUIRE(counts[row] == k_Areas[row]);
      REQUIRE(volumes[row] == static_cast<float32>(k_Areas[row]));
      REQUIRE(diameters[row] == Approx(2.0 * std::sqrt(k_Areas[row] / std::numbers::pi)).margin(1.0e-6));
    }
  };
  checkSizes(pipeline.at(1)->getDataStructure(), false);
  REQUIRE(pipeline.at(2)->execute(data, false));
  checkSizes(pipeline.at(2)->getDataStructure(), true);
  checkPreviews();

  const auto file = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "RankedScalarFeatures.dream3d";
  const auto saved = dream3d::WriteFile(file, data);
  SIMPLNX_RESULT_REQUIRE_VALID(saved);
  const auto reloaded = dream3d::LoadDataStructure(file);
  SIMPLNX_RESULT_REQUIRE_VALID(reloaded);
  checkSizes(reloaded.value(), true);
}

TEST_CASE("SimplnxCore::ScalarSegmentFeatures: FaceEdgeVertex Connectivity", "[SimplnxCore][ScalarSegmentFeatures]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // The shared test verifies vertex-connected and edge-connected region pairs.
  // Its setup callable creates four isolated cells and configures FaceEdgeVertex connectivity.
  auto setupScalar = [](Arguments& args, DataStructure& dataStructure, const DataPath& geomPath, const DataPath& cellDataPath, ChoicesParameter::ValueType neighborScheme) {
    const ShapeType cellShape = {3, 3, 3};
    auto& am = dataStructure.getDataRefAs<AttributeMatrix>(cellDataPath);
    const DataPath scalarPath = cellDataPath.createChildPath("ScalarData");
    auto scalarDS = data_store_utilities::CreateDataStore<int32>(dataStructure, scalarPath, cellShape, {1});
    auto* scalarArrPtr = DataArray<int32>::Create(dataStructure, "ScalarData", scalarDS, am.getId());
    auto& store = scalarArrPtr->getDataStoreRef();
    store.fill(0);
    store[0 * 9 + 0 * 3 + 0] = 1; // (0,0,0) — vertex pair A
    store[1 * 9 + 1 * 3 + 1] = 1; // (1,1,1) — vertex pair B
    store[0 * 9 + 0 * 3 + 2] = 2; // (2,0,0) — edge pair C
    store[1 * 9 + 1 * 3 + 2] = 2; // (2,1,1) — edge pair D

    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_GridGeomPath_Key, std::make_any<DataPath>(geomPath));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_InputArrayPathKey, std::make_any<DataPath>(cellDataPath.createChildPath("ScalarData")));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_ScalarToleranceKey, std::make_any<int>(0));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(false));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath{}));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_NeighborScheme_Key, std::make_any<ChoicesParameter::ValueType>(neighborScheme));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_IsPeriodic_Key, std::make_any<bool>(false));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_FeatureIdsName_Key, std::make_any<std::string>("FeatureIds"));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_CellFeatureName_Key, std::make_any<std::string>("CellFeatureData"));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>("Active"));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_RandomizeFeatures_Key, std::make_any<bool>(false));
  };

  RunFaceEdgeVertexConnectivityTest<ScalarSegmentFeaturesFilter>(
      scope, [&](Arguments& args, DataStructure& dataStructure, const DataPath& gp, const DataPath& cp) { setupScalar(args, dataStructure, gp, cp, 0); },
      [&](Arguments& args, DataStructure& dataStructure, const DataPath& gp, const DataPath& cp) { setupScalar(args, dataStructure, gp, cp, 1); });
}

TEST_CASE("SimplnxCore::ScalarSegmentFeatures: No Valid Voxels Returns Error", "[SimplnxCore][ScalarSegmentFeatures]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  RunNoValidVoxelsErrorTest<ScalarSegmentFeaturesFilter>(scope, [](Arguments& args, DataStructure& dataStructure, const DataPath& geomPath, const DataPath& cellDataPath, const DataPath& maskPath) {
    const ShapeType cellShape = {3, 3, 3};
    auto& am = dataStructure.getDataRefAs<AttributeMatrix>(cellDataPath);
    CreateTestDataArray<int32>(dataStructure, "ScalarData", cellShape, {1}, am.getId());

    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_GridGeomPath_Key, std::make_any<DataPath>(geomPath));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_InputArrayPathKey, std::make_any<DataPath>(cellDataPath.createChildPath("ScalarData")));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_ScalarToleranceKey, std::make_any<int>(0));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(true));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(maskPath));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_FeatureIdsName_Key, std::make_any<std::string>("FeatureIds"));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_CellFeatureName_Key, std::make_any<std::string>("FeatureData"));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>("Active"));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_RandomizeFeatures_Key, std::make_any<bool>(false));
  });
}

TEST_CASE("SimplnxCore::ScalarSegmentFeatures: Randomize Feature IDs", "[SimplnxCore][ScalarSegmentFeatures]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  constexpr usize k_ExpectedFeatures = 27; // 3^3
  const ShapeType cellShape = {k_SmallDim, k_SmallDim, k_SmallDim};

  DataStructure dataStructure;
  auto* amPtr = BuildSegmentFeaturesTestGeometry(dataStructure, {k_SmallDim, k_SmallDim, k_SmallDim}, std::string(k_GeomName), std::string(k_CellDataName));
  BuildScalarTestData(dataStructure, cellShape, amPtr->getId(), k_SmallBlockSize);

  ScalarSegmentFeaturesFilter filter;
  Arguments args;
  SetupArgs(args, /*useMask=*/false, /*isPeriodic=*/false, /*tolerance=*/0, /*neighborScheme=*/0, /*randomize=*/true);

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt8ArrayType>(k_ActivePath));
  const auto& actives = dataStructure.getDataRefAs<UInt8ArrayType>(k_ActivePath);
  REQUIRE(RequireTupleCount(actives.getNumberOfTuples()) == k_ExpectedFeatures + 1);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_FeatureIdsPath));
  const auto& featureIds = dataStructure.getDataRefAs<Int32ArrayType>(k_FeatureIdsPath);
  const auto& featureStore = featureIds.getDataStoreRef();
  std::set<int32> uniqueIds;
  int32 minId = std::numeric_limits<int32>::max();
  int32 maxId = std::numeric_limits<int32>::min();
  for(usize i = 0; i < RequireTupleCount(featureStore.getNumberOfTuples()); i++)
  {
    int32 fid = featureStore.getValue(i);
    uniqueIds.insert(fid);
    minId = std::min(minId, fid);
    maxId = std::max(maxId, fid);
  }
  REQUIRE(minId == 1);
  REQUIRE(maxId == static_cast<int32>(k_ExpectedFeatures));
  REQUIRE(uniqueIds.size() == k_ExpectedFeatures);
}

TEST_CASE("SimplnxCore::ScalarSegmentFeatures: Generate Test Data", "[SimplnxCore][ScalarSegmentFeatures][.GenerateTestData]")
{
  unit_test::LoadPlugins();

  const auto outputDir = fs::path(fmt::format("{}/generated_test_data/scalar_segment_features", unit_test::k_BinaryTestOutputDir));
  fs::create_directories(outputDir);

  // Each small test variant uses a separate 15-cubed geometry.
  {
    const ShapeType cellShape = {k_SmallDim, k_SmallDim, k_SmallDim};
    const std::array<usize, 3> dims = {k_SmallDim, k_SmallDim, k_SmallDim};

    DataStructure dataStructure;

    auto* amBasePtr = BuildSegmentFeaturesTestGeometry(dataStructure, dims, "Base", std::string(k_CellDataName));
    BuildScalarTestData(dataStructure, cellShape, amBasePtr->getId(), k_SmallBlockSize);

    auto* amMaskedPtr = BuildSegmentFeaturesTestGeometry(dataStructure, dims, "Masked", std::string(k_CellDataName));
    BuildScalarTestData(dataStructure, cellShape, amMaskedPtr->getId(), k_SmallBlockSize);
    BuildSphericalMask(dataStructure, cellShape, amMaskedPtr->getId());

    auto* amPeriodicPtr = BuildSegmentFeaturesTestGeometry(dataStructure, dims, "Periodic", std::string(k_CellDataName));
    BuildScalarTestData(dataStructure, cellShape, amPeriodicPtr->getId(), k_SmallBlockSize, "ScalarData", true);

    auto* amTolerancePtr = BuildSegmentFeaturesTestGeometry(dataStructure, dims, "Tolerance", std::string(k_CellDataName));
    BuildScalarTestData(dataStructure, cellShape, amTolerancePtr->getId(), k_SmallBlockSize);

    unit_test::WriteTestDataStructure(dataStructure, outputDir / "small_input.dream3d");
  }

  // The large 200-cubed fixture enables its mask and periodic boundaries.
  {
    const ShapeType cellShape = {k_LargeDim, k_LargeDim, k_LargeDim};
    const std::array<usize, 3> dims = {k_LargeDim, k_LargeDim, k_LargeDim};

    DataStructure dataStructure;
    auto* amPtr = BuildSegmentFeaturesTestGeometry(dataStructure, dims, std::string(k_GeomName), std::string(k_CellDataName));
    BuildScalarTestData(dataStructure, cellShape, amPtr->getId(), k_LargeBlockSize, "ScalarData", true);
    BuildSphericalMask(dataStructure, cellShape, amPtr->getId());

    unit_test::WriteTestDataStructure(dataStructure, outputDir / "large_input.dream3d");
  }
}

namespace
{
const std::string k_SharedEdgesInputArrayName = "Shared Edges";
const std::string k_SharedPointsInputArrayName = "Shared Points";
const std::string k_NothingSharedInputArrayName = "Nothing Shared";
const std::string k_CombinationInputArrayName = "Combination";
const std::string k_ExemplarySharedEdgesFaceOnlyFeatureIdsName = "Exemplary Shared Edges FeatureIds - Face Only";
const std::string k_ExemplarySharedEdgesAllConnectedFeatureIdsName = "Exemplary Shared Edges FeatureIds - All Connected";
const std::string k_ExemplarySharedPointsFaceOnlyFeatureIdsName = "Exemplary Shared Points FeatureIds - Face Only";
const std::string k_ExemplarySharedPointsAllConnectedFeatureIdsName = "Exemplary Shared Points FeatureIds - All Connected";
const std::string k_ExemplaryNothingSharedFaceOnlyFeatureIdsName = "Exemplary Nothing Shared FeatureIds - Face Only";
const std::string k_ExemplaryNothingSharedAllConnectedFeatureIdsName = "Exemplary Nothing Shared FeatureIds - All Connected";
const std::string k_ExemplaryCombinationFaceOnlyFeatureIdsName = "Exemplary Combination FeatureIds - Face Only";
const std::string k_ExemplaryCombinationAllConnectedFeatureIdsName = "Exemplary Combination FeatureIds - All Connected";
} // namespace

TEST_CASE("SimplnxCore::ScalarSegmentFeatures", "[SimplnxCore][ScalarSegmentFeatures]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_5_test_data_1_v2.tar.gz", "6_5_test_data_1_v2");

  // Load the Small IN100 input before scalar segmentation.
  auto baseDataFilePath = fs::path(fmt::format("{}/6_5_test_data_1_v2/6_5_test_data_1_v2.dream3d", nx::core::unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);

  {
    Arguments args;
    ScalarSegmentFeaturesFilter filter;

    DataPath smallIn100Group({k_DataContainer});
    DataPath ebsdScanDataPath = smallIn100Group.createChildPath(k_CellData);
    DataPath inputDataArrayPath = ebsdScanDataPath.createChildPath(k_FeatureIds);
    std::string outputFeatureIdsName = "Output_Feature_Ids";
    std::string computedCellDataName = "Computed_CellData";
    DataPath outputFeatureIdsPath = ebsdScanDataPath.createChildPath(outputFeatureIdsName);
    DataPath featureDataGroupPath = smallIn100Group.createChildPath(computedCellDataName);
    DataPath activeArrayDataPath = featureDataGroupPath.createChildPath(k_ActiveName);

    DataPath gridGeomDataPath({k_DataContainer});
    int scalarTolerance = 0;

    // Configure the unmasked scalar segmentation and its output hierarchy.
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_GridGeomPath_Key, std::make_any<DataPath>(gridGeomDataPath));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(false));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath{}));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_InputArrayPathKey, std::make_any<DataPath>(inputDataArrayPath));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_ScalarToleranceKey, std::make_any<int>(scalarTolerance));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_FeatureIdsName_Key, std::make_any<std::string>(outputFeatureIdsName));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_CellFeatureName_Key, std::make_any<std::string>(computedCellDataName));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>(k_ActiveName));
    // Randomization verifies the optional feature-identifier permutation.
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_RandomizeFeatures_Key, std::make_any<bool>(true));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

    UInt8ArrayType& actives = dataStructure.getDataRefAs<UInt8ArrayType>(activeArrayDataPath);
    size_t numFeatures = RequireTupleCount(actives.getNumberOfTuples());
    REQUIRE(numFeatures == 847);
  }

  {
    // This output supports manual inspection of the segmented arrays.
    std::string filePath = fmt::format("{}/ScalarSegmentFeatures.dream3d", unit_test::k_BinaryTestOutputDir);
    // std::cout << "Writing file to: " << filePath << std::endl;
    nx::core::hdf5::H5FileIO fileWriter = nx::core::hdf5::H5FileIO::WriteFile(filePath);

    auto resultH5 = hdf5::DataStructureWriter::WriteFile(dataStructure, fileWriter);
    SIMPLNX_RESULT_REQUIRE_VALID(resultH5);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ScalarSegmentFeatures: Neighbor Scheme", "[Reconstruction][ScalarSegmentFeatures]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  /*
   * Catch2 runs the remainder of this test once for each generated parameter tuple.
   */
  auto [sectionName, inputDataArrayName, exemplaryFeatureIdsArrayName, neighborSchemeIndex] =
      GENERATE(std::make_tuple("Shared Edges - Face Only", k_SharedEdgesInputArrayName, k_ExemplarySharedEdgesFaceOnlyFeatureIdsName, 0),
               std::make_tuple("Shared Edges - All Connected", k_SharedEdgesInputArrayName, k_ExemplarySharedEdgesAllConnectedFeatureIdsName, 1),
               std::make_tuple("Shared Points - Face Only", k_SharedPointsInputArrayName, k_ExemplarySharedPointsFaceOnlyFeatureIdsName, 0),
               std::make_tuple("Shared Points - All Connected", k_SharedPointsInputArrayName, k_ExemplarySharedPointsAllConnectedFeatureIdsName, 1),
               std::make_tuple("Nothing Shared - Face Only", k_NothingSharedInputArrayName, k_ExemplaryNothingSharedFaceOnlyFeatureIdsName, 0),
               std::make_tuple("Nothing Shared - All Connected", k_NothingSharedInputArrayName, k_ExemplaryNothingSharedAllConnectedFeatureIdsName, 1),
               std::make_tuple("Combination - Face Only", k_CombinationInputArrayName, k_ExemplaryCombinationFaceOnlyFeatureIdsName, 0),
               std::make_tuple("Combination - All Connected", k_CombinationInputArrayName, k_ExemplaryCombinationAllConnectedFeatureIdsName, 1));

  /*
   * Each tuple selects one input layout and one neighbor-connectivity mode.
   */
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "segment_features_neighbor_scheme_test.tar.gz", "segment_features_neighbor_scheme_test");
  auto baseDataFilePath = fs::path(fmt::format("{}/segment_features_neighbor_scheme_test/segment_features_neighbor_scheme_test.dream3d", nx::core::unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);

  {
    Arguments args;
    ScalarSegmentFeaturesFilter filter;

    DataPath smallIn100Group({k_SmallIn100ImageGeom});
    DataPath ebsdScanDataPath = smallIn100Group.createChildPath(k_CellDataWithSpaces);
    std::string outputFeatureIdsName = "Output_Feature_Ids";
    std::string computedCellDataName = "Computed_CellData";
    DataPath outputFeatureIdsPath = ebsdScanDataPath.createChildPath(outputFeatureIdsName);
    DataPath featureDataGroupPath = smallIn100Group.createChildPath(computedCellDataName);
    DataPath activeArrayDataPath = featureDataGroupPath.createChildPath(k_ActiveName);

    DataPath gridGeomDataPath({k_SmallIn100ImageGeom});
    int scalarTolerance = 0;

    // Configure the common output hierarchy for each generated scenario.
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_GridGeomPath_Key, std::make_any<DataPath>(gridGeomDataPath));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(false));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath{}));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_ScalarToleranceKey, std::make_any<int>(scalarTolerance));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_FeatureIdsName_Key, std::make_any<std::string>(outputFeatureIdsName));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_CellFeatureName_Key, std::make_any<std::string>(computedCellDataName));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>(k_ActiveName));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_RandomizeFeatures_Key, std::make_any<bool>(false));

    SECTION(sectionName)
    {
      DataPath inputDataArrayPath = ebsdScanDataPath.createChildPath(inputDataArrayName);
      DataPath exemplaryFeatureIdsArrayPath = ebsdScanDataPath.createChildPath(exemplaryFeatureIdsArrayName);
      DataPath computedFeatureIdsPath = ebsdScanDataPath.createChildPath(outputFeatureIdsName);
      args.insertOrAssign(ScalarSegmentFeaturesFilter::k_InputArrayPathKey, std::make_any<DataPath>(inputDataArrayPath));
      args.insertOrAssign(ScalarSegmentFeaturesFilter::k_NeighborScheme_Key, std::make_any<ChoicesParameter::ValueType>(neighborSchemeIndex));

      auto preflightResult = filter.preflight(dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

      auto executeResult = scope.executeFilter(filter, dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

      unit_test::CompareArrays<int32>(dataStructure, exemplaryFeatureIdsArrayPath, computedFeatureIdsPath);

      unit_test::CheckArraysInheritTupleDims(dataStructure);
    }
  }
}

TEST_CASE("SimplnxCore::ScalarSegmentFeatures: Masked Voxel 0 Seed Validation", "[SimplnxCore][ScalarSegmentFeatures]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // getSeed() must validate and stamp the first index exactly like each later seed.
  // The 5 by 1 by 1 fixture masks index 0 and uses values [9, 5, 5, 9, 7].
  // Tolerance 1 produces features {1, 2} and {4}. Masked cells keep identifier 0.
  // Starting directly at raw index 0 would create an empty feature and shift later identifiers.
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Geometry");
  imageGeomPtr->setDimensions({5, 1, 1});
  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", TupleShapeType({1, 1, 5}), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);
  auto* scalarArrayPtr = CreateTestDataArray<int32>(dataStructure, "ScalarValues", ShapeType{1, 1, 5}, {1}, cellAmPtr->getId());
  auto* maskArrayPtr = CreateTestDataArray<bool>(dataStructure, "Mask", ShapeType{1, 1, 5}, {1}, cellAmPtr->getId());

  const std::vector<int32> scalarValues = {9, 5, 5, 9, 7};
  const std::vector<bool> maskValues = {false, true, true, false, true};
  for(usize cellIdx = 0; cellIdx < scalarValues.size(); cellIdx++)
  {
    (*scalarArrayPtr)[cellIdx] = scalarValues[cellIdx];
    (*maskArrayPtr)[cellIdx] = maskValues[cellIdx];
  }

  ScalarSegmentFeaturesFilter filter;
  Arguments args;
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_GridGeomPath_Key, std::make_any<DataPath>(DataPath({"Geometry"})));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_ScalarToleranceKey, std::make_any<int32>(1));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_InputArrayPathKey, std::make_any<DataPath>(DataPath({"Geometry", "CellData", "ScalarValues"})));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(true));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Geometry", "CellData", "Mask"})));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_FeatureIdsName_Key, std::make_any<std::string>("FeatureIds"));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_CellFeatureName_Key, std::make_any<std::string>("CellFeatureData"));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>("Active"));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_RandomizeFeatures_Key, std::make_any<bool>(false));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_IsPeriodic_Key, std::make_any<bool>(false));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_NeighborScheme_Key, std::make_any<ChoicesParameter::ValueType>(0));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Geometry", "CellData", "FeatureIds"})));
  const auto& featureIdsRef = dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Geometry", "CellData", "FeatureIds"})).getDataStoreRef();
  const std::vector<int32> expectedFeatureIds = {0, 1, 1, 0, 2};
  for(usize cellIdx = 0; cellIdx < expectedFeatureIds.size(); cellIdx++)
  {
    INFO(fmt::format("cell index {}", cellIdx));
    REQUIRE(featureIdsRef[cellIdx] == expectedFeatureIds[cellIdx]);
  }
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt8ArrayType>(DataPath({"Geometry", "CellFeatureData", "Active"})));
  REQUIRE(RequireTupleCount(dataStructure.getDataRefAs<UInt8ArrayType>(DataPath({"Geometry", "CellFeatureData", "Active"})).getNumberOfTuples()) == 3);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ScalarSegmentFeatures: Periodic Boundary Wrap", "[SimplnxCore][ScalarSegmentFeatures]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);

  // The 4 by 1 by 1 fixture requires IsPeriodic to change boundary connectivity.
  // Without wrapping, values [5, 9, 9, 5] produce regions {0}, {1, 2}, and {3}.
  // With wrapping, the end cells join and produce regions {0, 3} and {1, 2}.
  // Face and FaceEdgeVertex modes must apply the same boundary wrap.
  auto runFilter = [scenario](bool isPeriodic, ChoicesParameter::ValueType neighborScheme) -> std::vector<int32> {
    unit_test::AlgorithmTestScope scope(scenario);
    DataStructure dataStructure;
    auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Geometry");
    imageGeomPtr->setDimensions({4, 1, 1});
    auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", TupleShapeType({1, 1, 4}), imageGeomPtr->getId());
    imageGeomPtr->setCellData(*cellAmPtr);
    auto* scalarArrayPtr = CreateTestDataArray<int32>(dataStructure, "ScalarValues", ShapeType{1, 1, 4}, {1}, cellAmPtr->getId());
    const std::vector<int32> scalarValues = {5, 9, 9, 5};
    for(usize cellIdx = 0; cellIdx < scalarValues.size(); cellIdx++)
    {
      (*scalarArrayPtr)[cellIdx] = scalarValues[cellIdx];
    }

    ScalarSegmentFeaturesFilter filter;
    Arguments args;
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_GridGeomPath_Key, std::make_any<DataPath>(DataPath({"Geometry"})));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_ScalarToleranceKey, std::make_any<int32>(1));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_InputArrayPathKey, std::make_any<DataPath>(DataPath({"Geometry", "CellData", "ScalarValues"})));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(false));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Geometry", "CellData", "Mask"})));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_FeatureIdsName_Key, std::make_any<std::string>("FeatureIds"));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_CellFeatureName_Key, std::make_any<std::string>("CellFeatureData"));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>("Active"));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_RandomizeFeatures_Key, std::make_any<bool>(false));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_IsPeriodic_Key, std::make_any<bool>(isPeriodic));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_NeighborScheme_Key, std::make_any<ChoicesParameter::ValueType>(neighborScheme));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Geometry", "CellData", "FeatureIds"})));
    const auto& featureIdsRef = dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Geometry", "CellData", "FeatureIds"})).getDataStoreRef();
    std::vector<int32> featureIds(RequireTupleCount(featureIdsRef.getNumberOfTuples()));
    for(usize cellIdx = 0; cellIdx < featureIds.size(); cellIdx++)
    {
      featureIds[cellIdx] = featureIdsRef[cellIdx];
    }
    unit_test::CheckArraysInheritTupleDims(dataStructure);
    return featureIds;
  };

  const std::vector<std::string> schemeNames = {"Face Neighbors", "All Connected Neighbors"};
  for(ChoicesParameter::ValueType neighborScheme = 0; neighborScheme < 2; neighborScheme++)
  {
    DYNAMIC_SECTION(schemeNames[neighborScheme])
    {
      REQUIRE(runFilter(false, neighborScheme) == std::vector<int32>{1, 2, 2, 3});
      REQUIRE(runFilter(true, neighborScheme) == std::vector<int32>{1, 2, 2, 1});
    }
  }
}

TEST_CASE("SimplnxCore::ScalarSegmentFeatures: Periodic Cross Slice Diagonals", "[SimplnxCore][ScalarSegmentFeatures]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);

  const usize dimZ = GENERATE(usize{2}, usize{3}, usize{4});
  const usize sourceZ = GENERATE_COPY(Catch::Generators::range(usize{0}, dimZ - 1));
  const usize offset = GENERATE(2, 6, 8); // X, Y, and X+Y wraps into the next Z slice.
  const usize source = sourceZ * 9;
  const usize target = (sourceZ + 1) * 9 + offset;
  CAPTURE(dimZ, source, target);

  // Only source and target match: 9 * dimZ cells minus one merge gives 9 * dimZ - 1 Features.
  // Two Z slices exercise partner reuse; three and four exercise successive buffer swaps.
  // Four Z slices prevent a Z-boundary wrap from hiding the original missing link.
  auto runFilter = [scenario, dimZ, source, target](bool isPeriodic, ChoicesParameter::ValueType neighborScheme) -> std::vector<int32> {
    CAPTURE(isPeriodic, neighborScheme);
    unit_test::AlgorithmTestScope scope(scenario);
    DataStructure dataStructure;
    auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Geometry");
    imageGeomPtr->setDimensions({3, 3, dimZ});
    auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", TupleShapeType({dimZ, 3, 3}), imageGeomPtr->getId());
    imageGeomPtr->setCellData(*cellAmPtr);
    auto* scalarArrayPtr = CreateTestDataArray<int32>(dataStructure, "ScalarValues", ShapeType{dimZ, 3, 3}, {1}, cellAmPtr->getId());
    std::vector<int32> scalarValues(9 * dimZ);
    for(usize i = 0; i < scalarValues.size(); i++)
    {
      scalarValues[i] = static_cast<int32>(i);
    }
    scalarValues[target] = scalarValues[source];
    for(usize cellIdx = 0; cellIdx < scalarValues.size(); cellIdx++)
    {
      (*scalarArrayPtr)[cellIdx] = scalarValues[cellIdx];
    }

    ScalarSegmentFeaturesFilter filter;
    Arguments args;
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_GridGeomPath_Key, std::make_any<DataPath>(DataPath({"Geometry"})));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_ScalarToleranceKey, std::make_any<int32>(0));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_InputArrayPathKey, std::make_any<DataPath>(DataPath({"Geometry", "CellData", "ScalarValues"})));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(false));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Geometry", "CellData", "Mask"})));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_FeatureIdsName_Key, std::make_any<std::string>("FeatureIds"));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_CellFeatureName_Key, std::make_any<std::string>("CellFeatureData"));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>("Active"));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_RandomizeFeatures_Key, std::make_any<bool>(false));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_IsPeriodic_Key, std::make_any<bool>(isPeriodic));
    args.insertOrAssign(ScalarSegmentFeaturesFilter::k_NeighborScheme_Key, std::make_any<ChoicesParameter::ValueType>(neighborScheme));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Geometry", "CellData", "FeatureIds"})));
    const auto& featureIdsRef = dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Geometry", "CellData", "FeatureIds"})).getDataStoreRef();
    std::vector<int32> featureIds(RequireTupleCount(featureIdsRef.getNumberOfTuples()));
    for(usize cellIdx = 0; cellIdx < featureIds.size(); cellIdx++)
    {
      featureIds[cellIdx] = featureIdsRef[cellIdx];
    }
    unit_test::CheckArraysInheritTupleDims(dataStructure);
    return featureIds;
  };

  const auto featureIds = runFilter(true, 1);
  CHECK(featureIds[source] == featureIds[target]);
  for(usize i = 0; i < featureIds.size(); i++)
  {
    int32 expected = 0;
    if(i == target)
    {
      expected = static_cast<int32>(source + 1);
    }
    else
    {
      expected = static_cast<int32>(i < target ? i + 1 : i);
    }
    CHECK(featureIds[i] == expected);
  }
  CHECK(*std::ranges::max_element(featureIds) == static_cast<int32>(9 * dimZ - 1));

  for(const auto& controlIds : {runFilter(false, 1), runFilter(true, 0)})
  {
    REQUIRE(controlIds.size() == 9 * dimZ);
    for(usize i = 0; i < controlIds.size(); i++)
    {
      CHECK(controlIds[i] == static_cast<int32>(i + 1));
    }
    CHECK(*std::ranges::max_element(controlIds) == static_cast<int32>(9 * dimZ));
  }
}

TEST_CASE("SimplnxCore::ScalarSegmentFeatures: Execute Error - All Cells Masked (-87000)", "[SimplnxCore][ScalarSegmentFeatures]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // No valid seed exists when the mask excludes every cell, so execution must return -87000.
  // Starting directly at raw index 0 would incorrectly create an empty feature.
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Geometry");
  imageGeomPtr->setDimensions({3, 1, 1});
  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", TupleShapeType({1, 1, 3}), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);
  auto* scalarArrayPtr = CreateTestDataArray<int32>(dataStructure, "ScalarValues", ShapeType{1, 1, 3}, {1}, cellAmPtr->getId());
  auto* maskArrayPtr = CreateTestDataArray<bool>(dataStructure, "Mask", ShapeType{1, 1, 3}, {1}, cellAmPtr->getId());
  for(usize cellIdx = 0; cellIdx < 3; cellIdx++)
  {
    (*scalarArrayPtr)[cellIdx] = 5;
    (*maskArrayPtr)[cellIdx] = false;
  }

  ScalarSegmentFeaturesFilter filter;
  Arguments args;
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_GridGeomPath_Key, std::make_any<DataPath>(DataPath({"Geometry"})));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_ScalarToleranceKey, std::make_any<int32>(1));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_InputArrayPathKey, std::make_any<DataPath>(DataPath({"Geometry", "CellData", "ScalarValues"})));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(true));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Geometry", "CellData", "Mask"})));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_FeatureIdsName_Key, std::make_any<std::string>("FeatureIds"));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_CellFeatureName_Key, std::make_any<std::string>("CellFeatureData"));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>("Active"));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_RandomizeFeatures_Key, std::make_any<bool>(false));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_IsPeriodic_Key, std::make_any<bool>(false));
  args.insertOrAssign(ScalarSegmentFeaturesFilter::k_NeighborScheme_Key, std::make_any<ChoicesParameter::ValueType>(0));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE(executeResult.result.errors()[0].code == -87000);
}

TEST_CASE("SimplnxCore::ScalarSegmentFeatures: Geometry cell tuple count", "[SimplnxCore][ScalarSegmentFeatures][TupleCount]")
{
  unit_test::LoadPlugins();
  using FilterType = ScalarSegmentFeaturesFilter;
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image");
  unit_test::SetGridDimensionsAndCellData(imageGeomPtr, {2, 3, 2}, {12});
  REQUIRE(imageGeomPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());

  const usize tuples = GENERATE(usize{0}, usize{11}, usize{12}, usize{13});
  CAPTURE(tuples);
  // A disabled mask must not be checked; an enabled mask must match the geometry.
  const int maskMode = GENERATE(0, 1, 2);
  CAPTURE(maskMode);
  const usize maskTuples = maskMode == 1 ? tuples : 5;

  // A matching input in another Attribute Matrix must remain valid.
  const auto inputPath = unit_test::CreateCellTupleCountInput<int32>(dataStructure, {tuples}, 1);
  auto* maskAMPtr = AttributeMatrix::Create(dataStructure, "Mask Data", TupleShapeType({maskTuples}));
  REQUIRE(maskAMPtr != nullptr);
  REQUIRE(DataArray<uint8>::Create(dataStructure, "Mask", std::make_shared<DataStore<uint8>>(ShapeType{maskTuples}, ShapeType{1}, 1), maskAMPtr->getId()) != nullptr);
  const DataPath maskPath({"Mask Data", "Mask"});

  FilterType filter;
  Arguments args;
  args.insertOrAssign(FilterType::k_GridGeomPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FilterType::k_InputArrayPathKey, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(FilterType::k_UseMask_Key, std::make_any<bool>(maskMode != 0));
  args.insertOrAssign(FilterType::k_MaskArrayPath_Key, std::make_any<DataPath>(maskPath));

  const auto result = filter.preflight(dataStructure, args);
  if(tuples == 12 && maskMode != 2)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    const DataPath expectedPath = tuples == 12 ? maskPath : inputPath;
    const usize expectedTuples = tuples == 12 ? maskTuples : tuples;
    unit_test::RequireCellTupleCountError(result.output_actions, -654, expectedPath, expectedTuples, "'Image' has 12 cells");
  }
}

TEMPLATE_TEST_CASE("SimplnxCore::ScalarSegmentFeatures: Exact 64-bit Integer Differences", "[SimplnxCore][ScalarSegmentFeatures][IntegerPrecision]", int64, uint64)
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  const bool alongZ = GENERATE(false, true);
  const auto neighborScheme = GENERATE(ChoicesParameter::ValueType{0}, ChoicesParameter::ValueType{1});
  CAPTURE(alongZ, neighborScheme);

  constexpr TestType k_Large = TestType{1} << 53;
  constexpr TestType k_Min = std::numeric_limits<TestType>::min();
  constexpr TestType k_Max = std::numeric_limits<TestType>::max();
  constexpr int32 k_MaxTolerance = std::numeric_limits<int32>::max();
  struct Fixture
  {
    std::array<TestType, 3> values;
    int32 tolerance;
    std::array<int32, 3> expected_ids;
  };
  // Hand oracle: unequal neighbors stay separate at tolerance zero; the repeated
  // pair joins. Differences of one join at tolerance one. The full type range
  // exceeds one, while max - (max - INT32_MAX) equals INT32_MAX exactly.
  const std::array<Fixture, 8> fixtures = {{
      {{k_Large, k_Large + 1, k_Large + 1}, 0, {1, 2, 2}},
      {{k_Large + 1, k_Large, k_Large}, 0, {1, 2, 2}},
      {{k_Max, k_Max - 1, k_Max - 1}, 0, {1, 2, 2}},
      {{k_Min, k_Min + 1, k_Min + 1}, 0, {1, 2, 2}},
      {{k_Min, k_Max, k_Max}, 0, {1, 2, 2}},
      {{k_Large, k_Large + 1, k_Large + 1}, 1, {1, 1, 1}},
      {{k_Max, k_Min, k_Min}, 1, {1, 2, 2}},
      {{k_Max, k_Max - k_MaxTolerance, k_Max - k_MaxTolerance}, k_MaxTolerance, {1, 1, 1}},
  }};
  for(usize fixtureIndex = 0; fixtureIndex < fixtures.size(); fixtureIndex++)
  {
    DYNAMIC_SECTION("Fixture " << fixtureIndex)
    {
      const auto& fixture = fixtures[fixtureIndex];
      CAPTURE(fixture.values, fixture.tolerance);
      DataStructure dataStructure;
      auto* imageGeomPtr = ImageGeom::Create(dataStructure, std::string(k_GeomName));
      REQUIRE(imageGeomPtr != nullptr);
      imageGeomPtr->setDimensions(alongZ ? SizeVec3Type{1, 1, 3} : SizeVec3Type{3, 1, 1});
      const ShapeType cellShape = alongZ ? ShapeType{3, 1, 1} : ShapeType{1, 1, 3};
      auto* cellAmPtr = AttributeMatrix::Create(dataStructure, std::string(k_CellDataName), TupleShapeType::FromStorage(cellShape), imageGeomPtr->getId());
      REQUIRE(cellAmPtr != nullptr);
      imageGeomPtr->setCellData(*cellAmPtr);
      const DataPath scalarPath = k_GeomPath.createChildPath(k_CellDataName).createChildPath("ScalarData");
      auto scalarStore = data_store_utilities::CreateDataStore<TestType>(dataStructure, scalarPath, cellShape, {1});
      auto* scalarArrayPtr = DataArray<TestType>::Create(dataStructure, "ScalarData", scalarStore, cellAmPtr->getId());
      REQUIRE(scalarArrayPtr != nullptr);
      auto writeResult = scalarStore->copyFromBuffer(0, nonstd::span<const TestType>(fixture.values.data(), fixture.values.size()));
      SIMPLNX_RESULT_REQUIRE_VALID(writeResult);

      ScalarSegmentFeaturesFilter filter;
      Arguments args;
      SetupArgs(args, false, false, fixture.tolerance, neighborScheme, false);
      auto preflightResult = filter.preflight(dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
      auto executeResult = scope.executeFilter(filter, dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

      REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_FeatureIdsPath));
      const auto& featureIds = dataStructure.getDataRefAs<Int32ArrayType>(k_FeatureIdsPath);
      std::array<int32, 3> actualIds = {};
      auto readResult = featureIds.getDataStoreRef().copyIntoBuffer(0, nonstd::span<int32>(actualIds.data(), actualIds.size()));
      SIMPLNX_RESULT_REQUIRE_VALID(readResult);
      CHECK(actualIds == fixture.expected_ids);
      REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt8ArrayType>(k_ActivePath));
      CHECK(RequireTupleCount(dataStructure.getDataRefAs<UInt8ArrayType>(k_ActivePath).getNumberOfTuples()) == static_cast<usize>(fixture.expected_ids.back() + 1));

      // The public CCL entry point remains callable after operator() releases its
      // slice buffers. Its native comparator must obey the same integer oracle.
      ScalarSegmentFeaturesInputValues inputValues{};
      inputValues.scalar_tolerance = fixture.tolerance;
      inputValues.neighbor_scheme = static_cast<SegmentFeatures::NeighborScheme>(neighborScheme);
      inputValues.image_geometry_path = k_GeomPath;
      inputValues.input_data_path = scalarPath;
      inputValues.feature_ids_array_path = k_FeatureIdsPath;
      inputValues.cell_feature_attribute_matrix_path = k_ActivePath.getParent();
      inputValues.active_array_path = k_ActivePath;
      const std::atomic_bool shouldCancel = false;
      const IFilter::MessageHandler messageHandler;
      ScalarSegmentFeatures algorithm(dataStructure, &inputValues, shouldCancel, messageHandler);
      auto initializeResult = scope.execute([&] { return algorithm(); });
      SIMPLNX_RESULT_REQUIRE_VALID(initializeResult);
      auto& featureIdsStoreRef = dataStructure.getDataRefAs<Int32ArrayType>(k_FeatureIdsPath).getDataStoreRef();
      auto unbufferedResult = scope.execute([&] { return algorithm.executeCCL(imageGeomPtr, featureIdsStoreRef); });
      SIMPLNX_RESULT_REQUIRE_VALID(unbufferedResult);
      auto unbufferedReadResult = featureIdsStoreRef.copyIntoBuffer(0, nonstd::span<int32>(actualIds.data(), actualIds.size()));
      SIMPLNX_RESULT_REQUIRE_VALID(unbufferedReadResult);
      INFO("Public CCL after slice-buffer release");
      CHECK(actualIds == fixture.expected_ids);
      unit_test::CheckArraysInheritTupleDims(dataStructure);
    }
  }
}

TEST_CASE("SimplnxCore::Mesh actions create a point cloud from segmentation centroids", "[SimplnxCore][ScalarSegmentFeatures][ComputeFeatureCentroids][CreateGeometry]")
{
  const auto scenario = GENERATE(from_range(SelectAlgorithmTestScenariosForInMemoryStores()));
  AlgorithmTestScope scope(scenario);
  DataStructure data;
  const auto* cellsPtr = BuildSegmentFeaturesTestGeometry(data, {3, 2, 1}, std::string(k_GeomName), std::string(k_CellDataName));
  auto* signalPtr = CreateTestDataArray<int32>(data, "ScalarData", {1, 2, 3}, {1}, cellsPtr->getId());
  constexpr std::array<int32, 6> k_Signal = {10, 10, 90, 10, 10, 90};
  const auto written = signalPtr->getDataStoreRef().copyFromBuffer(0, k_Signal);
  SIMPLNX_RESULT_REQUIRE_VALID(written);
  const DataPath cloud({"Points"});
  const auto features = k_ActivePath.getParent();
  const auto xyz = features.createChildPath("Centroids");

  Pipeline pipeline;
  Arguments segment;
  SetupArgs(segment, false, false, 1);
  REQUIRE(pipeline.push_back(std::make_unique<ScalarSegmentFeaturesFilter>(), segment));
  Arguments centroids;
  centroids.insertOrAssign(ComputeFeatureCentroidsFilter::k_SelectedImageGeometryPath_Key, k_GeomPath);
  centroids.insertOrAssign(ComputeFeatureCentroidsFilter::k_CellFeatureIdsArrayPath_Key, k_FeatureIdsPath);
  centroids.insertOrAssign(ComputeFeatureCentroidsFilter::k_FeatureAttributeMatrixPath_Key, features);
  centroids.insertOrAssign(ComputeFeatureCentroidsFilter::k_CentroidsArrayName_Key, std::string("Centroids"));
  REQUIRE(pipeline.push_back(std::make_unique<ComputeFeatureCentroidsFilter>(), centroids));
  Arguments points;
  points.insertOrAssign(CreateGeometryFilter::k_GeometryType_Key, ChoicesParameter::ValueType{CreateGeometryFilter::k_VertexGeometry});
  points.insertOrAssign(CreateGeometryFilter::k_ArrayHandling_Key, ChoicesParameter::ValueType{CreateGeometryFilter::k_CopyArray});
  points.insertOrAssign(CreateGeometryFilter::k_GeometryPath_Key, cloud);
  points.insertOrAssign(CreateGeometryFilter::k_VertexListPath_Key, xyz);
  points.insertOrAssign(CreateGeometryFilter::k_VertexAttributeMatrixName_Key, std::string("Vertex Data"));
  REQUIRE(pipeline.push_back(std::make_unique<CreateGeometryFilter>(), points));

  DataStructure preview = data;
  REQUIRE(pipeline.preflight(preview, false));
  const auto& staged = GetRequiredData<VertexGeom>(preview, cloud);
  CHECK_FALSE(staged.getVerticesRef().getNumberOfTuples().has_value());
  CHECK_FALSE(staged.getVertexAttributeMatrixRef().getNumberOfTuples().has_value());
  REQUIRE(scope.executeFilter(*pipeline.at(0), data, false));
  REQUIRE(pipeline.at(1)->execute(data, false));
  REQUIRE(pipeline.at(2)->execute(data, false));
  const auto& output = GetRequiredData<VertexGeom>(data, cloud);
  REQUIRE(output.getNumberOfVertices() == 3);
  CHECK(RequireTupleCount(output.getVertexAttributeMatrixRef().getNumberOfTuples()) == 3);
  const auto& source = GetRequiredData<Float32ArrayType>(data, xyz);
  CHECK(source.getId() != output.getVerticesRef().getId());
  for(usize i = 3; i < 9; ++i)
  {
    CHECK(source[i] == output.getVerticesRef()[i]);
  }
  CHECK_FALSE(staged.getVerticesRef().getNumberOfTuples().has_value());
}
