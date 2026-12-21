#include <catch2/catch.hpp>

#include "OrientationAnalysis/Filters/EBSDSegmentFeaturesFilter.hpp"
#include "OrientationAnalysis/OrientationAnalysis_test_dirs.hpp"
#include "OrientationAnalysisTestUtils.hpp"

#include <EbsdLib/Core/EbsdLibConstants.h>

#include "simplnx/Common/Constants.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/DataStructure/IO/Generic/DataIOCollection.hpp"
#include "simplnx/Filter/Arguments.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/Dream3dImportParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/UnitTest/AlgorithmTestScope.hpp"
#include "simplnx/UnitTest/SegmentFeaturesTestUtils.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <fmt/format.h>

#include <any>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace nx::core;
using namespace nx::core::constants;
using namespace nx::core::unit_test;

namespace
{
const std::string k_ArchiveName = "segment_features_exemplars.tar.gz";
const std::string k_DataDirName = "segment_features_exemplars";
const fs::path k_DataDir = fs::path(unit_test::k_TestFilesDir.view()) / k_DataDirName;
const fs::path k_SmallExemplarFile = k_DataDir / "ebsd_small.dream3d";
const fs::path k_LargeExemplarFile = k_DataDir / "ebsd_large.dream3d";

constexpr StringLiteralType k_GeomName = "DataContainer";
constexpr StringLiteralType k_CellDataName = "CellData";
constexpr StringLiteralType k_FeatureDataName = "CellFeatureData";
constexpr StringLiteralType k_EnsembleName = "CellEnsembleData";

const DataPath k_GeomPath({k_GeomName});
const DataPath k_FeatureIdsPath({k_GeomName, k_CellDataName, "FeatureIds"});
const DataPath k_ActivePath({k_GeomName, k_FeatureDataName, "Active"});
const DataPath k_MaskPath({k_GeomName, k_CellDataName, "Mask"});
const DataPath k_QuatsPath({k_GeomName, k_CellDataName, "Quats"});
const DataPath k_PhasesPath({k_GeomName, k_CellDataName, "Phases"});
const DataPath k_CrystalStructuresPath({k_GeomName, k_EnsembleName, "CrystalStructures"});

constexpr usize k_SmallDim = 15;
constexpr usize k_SmallBlockSize = 5;
constexpr usize k_LargeDim = 200;
constexpr usize k_LargeBlockSize = 25;

template <typename T>
DataArray<T>& CreateEbsdInputArray(DataStructure& dataStructure, const DataPath& path, const AttributeMatrix& parent, usize componentCount)
{
  auto store = data_store_utilities::CreateDataStore<T>(dataStructure, path, parent.getShape().requireDimensions(), {componentCount});
  REQUIRE((store != nullptr));
  auto* arrayPtr = DataArray<T>::Create(dataStructure, path.getTargetName(), store, parent.getId());
  REQUIRE((arrayPtr != nullptr));
  return *arrayPtr;
}

void CheckExternalQuaternions(unit_test::AlgorithmTestScope* scopePtr)
{
  const DataPath geometryPath({"Group", "Geometry"});
  const DataPath cellDataPath = geometryPath.createChildPath("Geometry Cell Data");
  const DataPath externalDataPath({"External Geometry Inputs"});
  const DataPath quatsPath = externalDataPath.createChildPath("Quats");
  const DataPath phasesPath = externalDataPath.createChildPath("Phases");
  const DataPath decoyPath = externalDataPath.createChildPath("Geometry FeatureIds");
  const DataPath ensemblePath({"Ensemble Data"});
  const DataPath crystalsPath = ensemblePath.createChildPath("CrystalStructures");
  const DataPath featureIdsPath = cellDataPath.createChildPath("Geometry FeatureIds");
  const DataPath featureDataPath = geometryPath.createChildPath("Geometry Feature Data");
  const DataPath activePath = featureDataPath.createChildPath("Active");
  constexpr std::array<int32, 5> k_InputPhases = {1, 1, 0, 1, 1};
  constexpr std::array<int32, 5> k_InputDecoy = {73, 74, 75, 76, 77};
  constexpr std::array<uint32, 2> k_InputCrystals = {ebsdlib::CrystalStructure::UnknownCrystalStructure, ebsdlib::CrystalStructure::Hexagonal_High};

  DataStructure dataStructure;
  auto* groupPtr = DataGroup::Create(dataStructure, "Group");
  REQUIRE((groupPtr != nullptr));
  auto* geometryPtr = ImageGeom::Create(dataStructure, geometryPath.getTargetName(), groupPtr->getId());
  REQUIRE((geometryPtr != nullptr));
  geometryPtr->setDimensions({5, 1, 1});
  REQUIRE(geometryPtr->setOrigin({0.0F, 0.0F, 0.0F}).valid());
  REQUIRE(geometryPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, cellDataPath.getTargetName(), TupleShapeType({1, 1, 5}), geometryPtr->getId());
  auto* externalPtr = AttributeMatrix::Create(dataStructure, externalDataPath.getTargetName(), TupleShapeType({5}));
  auto* ensemblesPtr = AttributeMatrix::Create(dataStructure, ensemblePath.getTargetName(), TupleShapeType({2}));
  REQUIRE((cellsPtr != nullptr));
  REQUIRE((externalPtr != nullptr));
  REQUIRE((ensemblesPtr != nullptr));
  geometryPtr->setCellData(*cellsPtr);

  auto& quats = CreateEbsdInputArray<float32>(dataStructure, quatsPath, *externalPtr, 4);
  auto& phases = CreateEbsdInputArray<int32>(dataStructure, phasesPath, *externalPtr, 1);
  auto& decoy = CreateEbsdInputArray<int32>(dataStructure, decoyPath, *externalPtr, 1);
  auto& crystals = CreateEbsdInputArray<uint32>(dataStructure, crystalsPath, *ensemblesPtr, 1);
  quats.fill(0.0F);
  for(usize cell = 0; cell < k_InputPhases.size(); ++cell)
  {
    quats[(cell * 4) + 3] = 1.0F;
    phases[cell] = k_InputPhases.at(cell);
    decoy[cell] = k_InputDecoy.at(cell);
  }
  for(usize phase = 0; phase < k_InputCrystals.size(); ++phase)
  {
    crystals[phase] = k_InputCrystals.at(phase);
  }
  for(const IDataArray* arrayPtr : std::array<const IDataArray*, 4>{&quats, &phases, &decoy, &crystals})
  {
    if(scopePtr != nullptr)
    {
      scopePtr->requireExpectedStore(*arrayPtr);
    }
    else
    {
      unit_test::RequireDiskBackedStore(*arrayPtr);
    }
  }

  EBSDSegmentFeaturesFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(geometryPath));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_QuatsArrayPath_Key, std::make_any<DataPath>(quatsPath));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(phasesPath));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(crystalsPath));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MisorientationTolerance_Key, std::make_any<float32>(5.0F));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_NeighborScheme_Key, std::make_any<ChoicesParameter::ValueType>(0));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(false));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_IsPeriodic_Key, std::make_any<bool>(false));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_RandomizeFeatureIds_Key, std::make_any<bool>(false));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>(featureIdsPath.getTargetName()));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellFeatureAttributeMatrixName_Key, std::make_any<std::string>(featureDataPath.getTargetName()));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>(activePath.getTargetName()));
  // All selected arrays may agree with each other yet be too short for the selected geometry.
  DataStructure shortInput(dataStructure);
  auto* shortGeometryPtr = shortInput.getDataAs<ImageGeom>(geometryPath);
  REQUIRE(shortGeometryPtr != nullptr);
  shortGeometryPtr->setDimensions({6, 1, 1});
  const auto mismatch = filter.preflight(shortInput, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(mismatch.output_actions);
  REQUIRE_FALSE(mismatch.output_actions.errors().empty());
  CHECK(mismatch.output_actions.errors().front().code == -651);

  auto preflightResult = filter.preflight(dataStructure, args);
  // The shared result-check macro uses a do-while wrapper.
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-do-while)
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  DataStructure preview(dataStructure);
  const auto applied = preflightResult.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  CHECK_FALSE(unit_test::GetRequiredData<AttributeMatrix>(preview, featureDataPath).getNumberOfTuples().has_value());
  CHECK_FALSE(unit_test::GetRequiredData<UInt8ArrayType>(preview, activePath).getNumberOfTuples().has_value());
  CHECK(unit_test::GetRequiredData<Int32ArrayType>(preview, featureIdsPath).getTupleShape().compareShape(cellsPtr->getShape()) == ShapeComparison::Equal);

  const auto before = GetAlgorithmPathExecutionCounts();
  auto executeResult = scopePtr != nullptr ? scopePtr->executeFilter(filter, dataStructure, args) : filter.execute(dataStructure, args);
  // The shared result-check macro uses a do-while wrapper.
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-do-while)
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  if(scopePtr == nullptr)
  {
    const auto after = GetAlgorithmPathExecutionCounts();
    REQUIRE((after.out_of_core == before.out_of_core + 1));
    REQUIRE((after.out_of_core_on_out_of_core_store == before.out_of_core_on_out_of_core_store + 1));
    REQUIRE((after.out_of_core_on_in_memory_store == before.out_of_core_on_in_memory_store));
    REQUIRE((after.in_core == before.in_core));
    REQUIRE((after.in_core_on_in_memory_store == before.in_core_on_in_memory_store));
    REQUIRE((after.in_core_on_out_of_core_store == before.in_core_on_out_of_core_store));
  }

  const auto& featureIds = unit_test::GetRequiredData<Int32ArrayType>(dataStructure, featureIdsPath);
  const auto& active = unit_test::GetRequiredData<UInt8ArrayType>(dataStructure, activePath);
  REQUIRE((geometryPtr->getCellDataPath() == cellDataPath));
  REQUIRE((featureIds.getTupleShape().copyDimensions() == ShapeType{1, 1, 5}));
  REQUIRE((featureIds.getNumberOfComponents() == 1));
  REQUIRE((RequireTupleCount(active.getNumberOfTuples()) == 3));
  REQUIRE((active.getNumberOfComponents() == 1));
  if(scopePtr != nullptr)
  {
    scopePtr->requireExpectedStore(featureIds);
    scopePtr->requireExpectedStore(active);
  }
  else
  {
    unit_test::RequireDiskBackedStore(featureIds);
    unit_test::RequireDiskBackedStore(active);
  }

  // Identity quaternions have zero misorientation. Phase zero separates two
  // connected pairs, so deterministic labels are [1, 1, 0, 2, 2].
  constexpr std::array<int32, 5> k_ExpectedFeatureIds = {1, 1, 0, 2, 2};
  constexpr std::array<uint8, 3> k_ExpectedActive = {0, 1, 1};
  for(usize cell = 0; cell < k_InputPhases.size(); ++cell)
  {
    CAPTURE(cell);
    CHECK((featureIds[cell] == k_ExpectedFeatureIds.at(cell)));
    CHECK((decoy[cell] == k_InputDecoy.at(cell)));
    CHECK((phases[cell] == k_InputPhases.at(cell)));
    for(usize component = 0; component < 4; ++component)
    {
      CHECK((quats[(cell * 4) + component] == (component == 3 ? 1.0F : 0.0F)));
    }
  }
  for(usize feature = 0; feature < k_ExpectedActive.size(); ++feature)
  {
    CHECK((active[feature] == k_ExpectedActive.at(feature)));
  }
  for(usize phase = 0; phase < k_InputCrystals.size(); ++phase)
  {
    CHECK((crystals[phase] == k_InputCrystals.at(phase)));
  }
  CHECK((dataStructure.getDataAs<DataGroup>(DataPath({"Geometry"})) == nullptr));
  CHECK((dataStructure.getDataAs<IDataArray>(DataPath({"Geometry FeatureIds"})) == nullptr));
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

void SetupArgs(Arguments& args, bool useMask, bool isPeriodic = false, float32 tolerance = 5.0f, ChoicesParameter::ValueType neighborScheme = 0, bool randomize = false)
{
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MisorientationTolerance_Key, std::make_any<float32>(tolerance));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_NeighborScheme_Key, std::make_any<ChoicesParameter::ValueType>(neighborScheme));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(useMask));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(useMask ? k_MaskPath : DataPath{}));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_IsPeriodic_Key, std::make_any<bool>(isPeriodic));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(k_GeomPath));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_QuatsArrayPath_Key, std::make_any<DataPath>(k_QuatsPath));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(k_PhasesPath));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(k_CrystalStructuresPath));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>("FeatureIds"));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellFeatureAttributeMatrixName_Key, std::make_any<std::string>(std::string(k_FeatureDataName)));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>("Active"));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_RandomizeFeatureIds_Key, std::make_any<bool>(randomize));
}
} // namespace

TEST_CASE("OrientationAnalysis::EBSDSegmentFeaturesFilter: external quaternions keep Feature Ids in geometry cell data", "[OrientationAnalysis][EBSDSegmentFeatures][NestedPaths]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  CheckExternalQuaternions(&scope);
}

TEST_CASE("OrientationAnalysis::EBSDSegmentFeaturesFilter: external quaternions keep Feature Ids in geometry cell data with real OOC stores",
          "[OrientationAnalysis][EBSDSegmentFeatures][NestedPaths][.OocStoreContract]")
{
  REQUIRE(data_store_utilities::GetIOCollection().hasDataStoreCreationFunction("HDF5-OOC"));
  REQUIRE_FALSE(ForceInCoreAlgorithm());
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceOutOfCore, 1);
  CheckExternalQuaternions(nullptr);
}

TEST_CASE("OrientationAnalysis::EBSDSegmentFeatures: No Valid Voxels Returns Error", "[OrientationAnalysis][EBSDSegmentFeatures]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  RunNoValidVoxelsErrorTest<EBSDSegmentFeaturesFilter>(scope, [](Arguments& args, DataStructure& dataStructure, const DataPath& geomPath, const DataPath& cellDataPath, const DataPath& maskPath) {
    const ShapeType cellShape = {3, 3, 3};
    auto& am = dataStructure.getDataRefAs<AttributeMatrix>(cellDataPath);
    auto& geom = dataStructure.getDataRefAs<ImageGeom>(geomPath);
    BuildOrientationTestData(dataStructure, cellShape, geom.getId(), am.getId(), 1, 3); // Cubic_High

    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MisorientationTolerance_Key, std::make_any<float32>(5.0F));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_NeighborScheme_Key, std::make_any<ChoicesParameter::ValueType>(0));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(true));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(maskPath));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_IsPeriodic_Key, std::make_any<bool>(false));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(geomPath));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_QuatsArrayPath_Key, std::make_any<DataPath>(cellDataPath.createChildPath("Quats")));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(cellDataPath.createChildPath("Phases")));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"Geom", "CellEnsembleData", "CrystalStructures"})));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>("FeatureIds"));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellFeatureAttributeMatrixName_Key, std::make_any<std::string>("Grain Data"));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>("Active"));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_RandomizeFeatureIds_Key, std::make_any<bool>(false));
  });
}

TEST_CASE("OrientationAnalysis::EBSDSegmentFeatures: Phase Index Bounds", "[OrientationAnalysis][EBSDSegmentFeatures]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  const ShapeType cellShape = {1, 1, 2};
  const std::array<usize, 3> dimensions = {2, 1, 1};

  DataStructure dataStructure;
  auto* cellDataPtr = BuildSegmentFeaturesTestGeometry(dataStructure, dimensions, std::string(k_GeomName), std::string(k_CellDataName));
  REQUIRE(cellDataPtr != nullptr);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(k_GeomPath));
  auto& imageGeomRef = dataStructure.getDataRefAs<ImageGeom>(k_GeomPath);

  auto quatsStore = data_store_utilities::CreateDataStore<float32>(dataStructure, k_QuatsPath, cellShape, {4});
  auto* quatsArrayPtr = Float32ArrayType::Create(dataStructure, k_QuatsPath.getTargetName(), quatsStore, cellDataPtr->getId());
  REQUIRE(quatsArrayPtr != nullptr);
  for(usize voxelIdx = 0; voxelIdx < 2; voxelIdx++)
  {
    quatsStore->setComponent(voxelIdx, 0, 0.0F);
    quatsStore->setComponent(voxelIdx, 1, 0.0F);
    quatsStore->setComponent(voxelIdx, 2, 0.0F);
    quatsStore->setComponent(voxelIdx, 3, 1.0F);
  }

  auto cellPhasesStore = data_store_utilities::CreateDataStore<int32>(dataStructure, k_PhasesPath, cellShape, {1});
  auto* cellPhasesArrayPtr = Int32ArrayType::Create(dataStructure, k_PhasesPath.getTargetName(), cellPhasesStore, cellDataPtr->getId());
  REQUIRE(cellPhasesArrayPtr != nullptr);
  cellPhasesStore->fill(1);

  auto maskStore = data_store_utilities::CreateDataStore<uint8>(dataStructure, k_MaskPath, cellShape, {1});
  auto* maskArrayPtr = UInt8ArrayType::Create(dataStructure, k_MaskPath.getTargetName(), maskStore, cellDataPtr->getId());
  REQUIRE(maskArrayPtr != nullptr);
  maskStore->fill(1);

  const ShapeType ensembleShape = {2};
  auto* ensembleDataPtr = AttributeMatrix::Create(dataStructure, k_EnsembleName, TupleShapeType::FromStorage(ensembleShape), imageGeomRef.getId());
  REQUIRE(ensembleDataPtr != nullptr);
  auto crystalStructuresStore = data_store_utilities::CreateDataStore<uint32>(dataStructure, k_CrystalStructuresPath, ensembleShape, {1});
  auto* crystalStructuresArrayPtr = UInt32ArrayType::Create(dataStructure, k_CrystalStructuresPath.getTargetName(), crystalStructuresStore, ensembleDataPtr->getId());
  REQUIRE(crystalStructuresArrayPtr != nullptr);
  (*crystalStructuresStore)[0] = ebsdlib::CrystalStructure::UnknownCrystalStructure;
  (*crystalStructuresStore)[1] = ebsdlib::CrystalStructure::Cubic_High;

  EBSDSegmentFeaturesFilter filter;
  Arguments args;
  SetupArgs(args, /*useMask=*/true);

  SECTION("Participating Phase returns an error")
  {
    (*cellPhasesStore)[1] = static_cast<int32>(RequireTupleCount(crystalStructuresStore->getNumberOfTuples()));
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -485092);
    const auto activePath = k_ActivePath;
    CHECK_FALSE(unit_test::GetRequiredData<AttributeMatrix>(dataStructure, activePath.getParent()).getNumberOfTuples().has_value());
    CHECK_FALSE(unit_test::GetRequiredData<IArray>(dataStructure, activePath).getNumberOfTuples().has_value());
    unit_test::CheckArraysInheritTupleDims(dataStructure, {activePath});
    return;
  }

  SECTION("Masked Phase is ignored")
  {
    (*cellPhasesStore)[1] = static_cast<int32>(RequireTupleCount(crystalStructuresStore->getNumberOfTuples()));
    (*maskStore)[1] = 0;
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::EBSDSegmentFeatures: Randomize Feature IDs", "[OrientationAnalysis][EBSDSegmentFeatures]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // Three Z layers with one merge-pair pillar yield three features.
  constexpr usize k_ExpectedFeatures = 3;
  const ShapeType cellShape = {k_SmallDim, k_SmallDim, k_SmallDim};
  const std::array<usize, 3> dims = {k_SmallDim, k_SmallDim, k_SmallDim};

  DataStructure dataStructure;
  auto* amPtr = BuildSegmentFeaturesTestGeometry(dataStructure, dims, std::string(k_GeomName), std::string(k_CellDataName));
  auto& geom = dataStructure.getDataRefAs<ImageGeom>(k_GeomPath);
  BuildOrientationTestData(dataStructure, cellShape, geom.getId(), amPtr->getId(), 1, k_SmallBlockSize); // Cubic_High

  EBSDSegmentFeaturesFilter filter;
  Arguments args;
  SetupArgs(args, /*useMask=*/false, /*isPeriodic=*/false, /*tolerance=*/5.0f, /*neighborScheme=*/0, /*randomize=*/true);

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

TEST_CASE("OrientationAnalysis::EBSDSegmentFeatures: High Tolerance Merges All", "[OrientationAnalysis][EBSDSegmentFeatures]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const ShapeType cellShape = {k_SmallDim, k_SmallDim, k_SmallDim};
  const std::array<usize, 3> dims = {k_SmallDim, k_SmallDim, k_SmallDim};

  DataStructure dataStructure;
  auto* amPtr = BuildSegmentFeaturesTestGeometry(dataStructure, dims, std::string(k_GeomName), std::string(k_CellDataName));
  auto& geom = dataStructure.getDataRefAs<ImageGeom>(k_GeomPath);
  BuildOrientationTestData(dataStructure, cellShape, geom.getId(), amPtr->getId(), 1, k_SmallBlockSize); // Cubic_High

  EBSDSegmentFeaturesFilter filter;
  Arguments args;
  SetupArgs(args, /*useMask=*/false, /*isPeriodic=*/false, /*tolerance=*/90.0f);

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // Cubic misorientations do not exceed 62.8 degrees, so tolerance 90 merges
  // all valid cells.
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt8ArrayType>(k_ActivePath));
  const auto& actives = dataStructure.getDataRefAs<UInt8ArrayType>(k_ActivePath);
  REQUIRE(RequireTupleCount(actives.getNumberOfTuples()) == 2); // Feature index zero is reserved.

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_FeatureIdsPath));
  const auto& featureIds = dataStructure.getDataRefAs<Int32ArrayType>(k_FeatureIdsPath);
  const auto& featureStore = featureIds.getDataStoreRef();
  for(usize i = 0; i < RequireTupleCount(featureStore.getNumberOfTuples()); i++)
  {
    REQUIRE(featureStore.getValue(i) == 1);
  }
}

TEST_CASE("OrientationAnalysis::EBSDSegmentFeatures: FaceEdgeVertex Connectivity", "[OrientationAnalysis][EBSDSegmentFeatures]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // The fixture differentiates face, edge, and vertex connectivity at a
  // 5-degree tolerance.
  constexpr float32 k_DegToRad = std::numbers::pi_v<float> / 180.0f;

  auto setupEBSD = [&](Arguments& args, DataStructure& dataStructure, const DataPath& geomPath, const DataPath& cellDataPath, ChoicesParameter::ValueType neighborScheme) {
    const ShapeType cellShape = {3, 3, 3};
    auto& am = dataStructure.getDataRefAs<AttributeMatrix>(cellDataPath);
    auto& geom = dataStructure.getDataRefAs<ImageGeom>(geomPath);

    // Background cells use 60-degree X rotations. Paired cells use identity
    // quaternions in EbsdLib x,y,z,w order.
    const float32 bgHalf = 60.0f * k_DegToRad * 0.5f;
    auto quatsDS = data_store_utilities::CreateDataStore<float32>(dataStructure, cellDataPath.createChildPath("Quats"), cellShape, {4});
    auto* quatsArrPtr = DataArray<float32>::Create(dataStructure, "Quats", quatsDS, am.getId());
    auto& quatsStore = quatsArrPtr->getDataStoreRef();
    for(usize i = 0; i < 27; i++)
    {
      quatsStore[i * 4 + 0] = std::sin(bgHalf);
      quatsStore[i * 4 + 1] = 0.0f;
      quatsStore[i * 4 + 2] = 0.0f;
      quatsStore[i * 4 + 3] = std::cos(bgHalf);
    }
    for(usize idx : {static_cast<usize>(0), static_cast<usize>(1 * 9 + 1 * 3 + 1)})
    {
      quatsStore[idx * 4 + 0] = 0.0f;
      quatsStore[idx * 4 + 1] = 0.0f;
      quatsStore[idx * 4 + 2] = 0.0f;
      quatsStore[idx * 4 + 3] = 1.0f;
    }
    const float32 pairHalf = 30.0f * k_DegToRad * 0.5f;
    for(usize idx : {static_cast<usize>(0 * 9 + 0 * 3 + 2), static_cast<usize>(1 * 9 + 1 * 3 + 2)})
    {
      quatsStore[idx * 4 + 0] = std::sin(pairHalf);
      quatsStore[idx * 4 + 1] = 0.0f;
      quatsStore[idx * 4 + 2] = 0.0f;
      quatsStore[idx * 4 + 3] = std::cos(pairHalf);
    }

    auto phasesDS = data_store_utilities::CreateDataStore<int32>(dataStructure, cellDataPath.createChildPath("Phases"), cellShape, {1});
    auto* phasesArrPtr = DataArray<int32>::Create(dataStructure, "Phases", phasesDS, am.getId());
    phasesArrPtr->fill(1);

    const ShapeType ensShape = {2};
    auto* ensAmPtr = AttributeMatrix::Create(dataStructure, "CellEnsembleData", TupleShapeType::FromStorage(ensShape), geom.getId());
    const DataPath crystStructsPath = geomPath.createChildPath("CellEnsembleData").createChildPath("CrystalStructures");
    auto crystDS = data_store_utilities::CreateDataStore<uint32>(dataStructure, crystStructsPath, ensShape, {1});
    auto* crystArrPtr = DataArray<uint32>::Create(dataStructure, "CrystalStructures", crystDS, ensAmPtr->getId());
    auto& crystStore = crystArrPtr->getDataStoreRef();
    crystStore[0] = 999;
    crystStore[1] = 1;

    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MisorientationTolerance_Key, std::make_any<float32>(5.0f));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_NeighborScheme_Key, std::make_any<ChoicesParameter::ValueType>(neighborScheme));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(false));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath{}));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_IsPeriodic_Key, std::make_any<bool>(false));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(geomPath));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_QuatsArrayPath_Key, std::make_any<DataPath>(cellDataPath.createChildPath("Quats")));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(cellDataPath.createChildPath("Phases")));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"Geom", "CellEnsembleData", "CrystalStructures"})));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>("FeatureIds"));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellFeatureAttributeMatrixName_Key, std::make_any<std::string>("CellFeatureData"));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>("Active"));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_RandomizeFeatureIds_Key, std::make_any<bool>(false));
  };

  RunFaceEdgeVertexConnectivityTest<EBSDSegmentFeaturesFilter>(
      scope, [&](Arguments& args, DataStructure& dataStructure, const DataPath& gp, const DataPath& cp) { setupEBSD(args, dataStructure, gp, cp, 0); },
      [&](Arguments& args, DataStructure& dataStructure, const DataPath& gp, const DataPath& cp) { setupEBSD(args, dataStructure, gp, cp, 1); });
}

TEST_CASE("OrientationAnalysis::EBSDSegmentFeatures: Generate Test Data", "[OrientationAnalysis][EBSDSegmentFeatures][.GenerateTestData]")
{
  unit_test::LoadPlugins();

  const auto outputDir = fs::path(fmt::format("{}/generated_test_data/ebsd_segment_features", unit_test::k_BinaryTestOutputDir));
  fs::create_directories(outputDir);

  // The small variants cover base, mask, and periodic configurations.
  {
    const ShapeType cellShape = {k_SmallDim, k_SmallDim, k_SmallDim};
    const std::array<usize, 3> dims = {k_SmallDim, k_SmallDim, k_SmallDim};

    DataStructure dataStructure;

    auto* amBasePtr = BuildSegmentFeaturesTestGeometry(dataStructure, dims, "Base", std::string(k_CellDataName));
    auto& geomBase = dataStructure.getDataRefAs<ImageGeom>(DataPath({"Base"}));
    BuildOrientationTestData(dataStructure, cellShape, geomBase.getId(), amBasePtr->getId(), 1, k_SmallBlockSize);

    auto* amMaskedPtr = BuildSegmentFeaturesTestGeometry(dataStructure, dims, "Masked", std::string(k_CellDataName));
    auto& geomMasked = dataStructure.getDataRefAs<ImageGeom>(DataPath({"Masked"}));
    BuildOrientationTestData(dataStructure, cellShape, geomMasked.getId(), amMaskedPtr->getId(), 1, k_SmallBlockSize);
    BuildSphericalMask(dataStructure, cellShape, amMaskedPtr->getId());

    auto* amPeriodicPtr = BuildSegmentFeaturesTestGeometry(dataStructure, dims, "Periodic", std::string(k_CellDataName));
    auto& geomPeriodic = dataStructure.getDataRefAs<ImageGeom>(DataPath({"Periodic"}));
    BuildOrientationTestData(dataStructure, cellShape, geomPeriodic.getId(), amPeriodicPtr->getId(), 1, k_SmallBlockSize, true); // wrapBoundary

    unit_test::WriteTestDataStructure(dataStructure, outputDir / "small_input.dream3d");
  }

  // The large periodic fixture omits a mask so boundary cells can exercise
  // wrapping.
  {
    const ShapeType cellShape = {k_LargeDim, k_LargeDim, k_LargeDim};
    const std::array<usize, 3> dims = {k_LargeDim, k_LargeDim, k_LargeDim};

    DataStructure dataStructure;
    auto* amPtr = BuildSegmentFeaturesTestGeometry(dataStructure, dims, std::string(k_GeomName), std::string(k_CellDataName));
    auto& geom = dataStructure.getDataRefAs<ImageGeom>(k_GeomPath);
    BuildOrientationTestData(dataStructure, cellShape, geom.getId(), amPtr->getId(), 1, k_LargeBlockSize, true); // wrapBoundary

    unit_test::WriteTestDataStructure(dataStructure, outputDir / "large_input.dream3d");
  }
}

namespace ebsd_segment_features_constants
{
inline constexpr StringLiteralType k_InputGeometryName = "DataContainer";
inline const DataPath k_InputGeometryPath({k_InputGeometryName});
inline constexpr StringLiteralType k_CellDataName = "CellData";
inline constexpr StringLiteralType k_EnsembleName = "CellEnsembleData";
inline const DataPath k_QuatsArrayPath = k_InputGeometryPath.createChildPath(k_CellDataName).createChildPath("Quats");
inline const DataPath k_PhasesArrayPath = k_InputGeometryPath.createChildPath(k_CellDataName).createChildPath("Phases");
inline const DataPath k_MaskArrayPath = k_InputGeometryPath.createChildPath(k_CellDataName).createChildPath("Mask (Y Pos)");

inline const DataPath k_CrystalStructuresArrayPath = k_InputGeometryPath.createChildPath(k_EnsembleName).createChildPath("CrystalStructures");

inline const DataPath k_ActivesArrayPath = k_InputGeometryPath.createChildPath(k_GrainDataWithSpaces).createChildPath(k_ActiveName);

inline const DataPath k_FeatureIdsArrayPath = k_InputGeometryPath.createChildPath(k_CellDataName).createChildPath(k_FeatureIds);

inline const DataPath k_FeatureIdsFacePath = k_InputGeometryPath.createChildPath(k_CellDataName).createChildPath("Ebsd_FeatureIds_Face");
inline const DataPath k_FeatureIdsAllPath = k_InputGeometryPath.createChildPath(k_CellDataName).createChildPath("Ebsd_FeatureIds_All");
inline const DataPath k_FeatureIdsMaskFacePath = k_InputGeometryPath.createChildPath(k_CellDataName).createChildPath("Ebsd_FeatureIds_Mask_Face");
inline const DataPath k_FeatureIdsMaskAllPath = k_InputGeometryPath.createChildPath(k_CellDataName).createChildPath("Ebsd_FeatureIds_Mask_All");
} // namespace ebsd_segment_features_constants

TEST_CASE("OrientationAnalysis::EBSDSegmentFeatures:Face", "[OrientationAnalysis][EBSDSegmentFeatures]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "segment_features_test_data.tar.gz", "segment_features_test_data");
  auto exemplarFilePath = fs::path(fmt::format("{}/segment_features_test_data/segment_features_test_data.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(exemplarFilePath);

  {
    EBSDSegmentFeaturesFilter filter;
    Arguments args;

    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MisorientationTolerance_Key, std::make_any<float32>(5.0F));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_NeighborScheme_Key, std::make_any<ChoicesParameter::ValueType>(0));

    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(false));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(ebsd_segment_features_constants::k_MaskArrayPath));

    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(ebsd_segment_features_constants::k_InputGeometryPath));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_QuatsArrayPath_Key, std::make_any<DataPath>(ebsd_segment_features_constants::k_QuatsArrayPath));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(ebsd_segment_features_constants::k_PhasesArrayPath));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(ebsd_segment_features_constants::k_CrystalStructuresArrayPath));

    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>(k_FeatureIds));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellFeatureAttributeMatrixName_Key, std::make_any<std::string>(k_GrainDataWithSpaces));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>(k_ActiveName));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_RandomizeFeatureIds_Key, std::make_any<bool>(false));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  {
    UInt8ArrayType& actives = dataStructure.getDataRefAs<UInt8ArrayType>(ebsd_segment_features_constants::k_ActivesArrayPath);
    size_t numFeatures = RequireTupleCount(actives.getNumberOfTuples());
    REQUIRE(numFeatures == 83);
  }

  {
    const auto& generatedDataArray = dataStructure.getDataRefAs<Int32ArrayType>(ebsd_segment_features_constants::k_FeatureIdsArrayPath);
    const auto& exemplarDataArray = dataStructure.getDataRefAs<Int32ArrayType>(ebsd_segment_features_constants::k_FeatureIdsFacePath);

    unit_test::CompareDataArrays<int32>(generatedDataArray, exemplarDataArray);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure, small_in100::k_TupleCheckIgnoredPaths);
}

TEST_CASE("OrientationAnalysis::EBSDSegmentFeatures:All", "[OrientationAnalysis][EBSDSegmentFeatures]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "segment_features_test_data.tar.gz", "segment_features_test_data");
  auto exemplarFilePath = fs::path(fmt::format("{}/segment_features_test_data/segment_features_test_data.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(exemplarFilePath);

  {
    EBSDSegmentFeaturesFilter filter;
    Arguments args;

    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MisorientationTolerance_Key, std::make_any<float32>(5.0F));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_NeighborScheme_Key, std::make_any<ChoicesParameter::ValueType>(1));

    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(false));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(ebsd_segment_features_constants::k_MaskArrayPath));

    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(ebsd_segment_features_constants::k_InputGeometryPath));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_QuatsArrayPath_Key, std::make_any<DataPath>(ebsd_segment_features_constants::k_QuatsArrayPath));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(ebsd_segment_features_constants::k_PhasesArrayPath));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(ebsd_segment_features_constants::k_CrystalStructuresArrayPath));

    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>(k_FeatureIds));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellFeatureAttributeMatrixName_Key, std::make_any<std::string>(k_GrainDataWithSpaces));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>(k_ActiveName));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_RandomizeFeatureIds_Key, std::make_any<bool>(false));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  {
    UInt8ArrayType& actives = dataStructure.getDataRefAs<UInt8ArrayType>(ebsd_segment_features_constants::k_ActivesArrayPath);
    size_t numFeatures = RequireTupleCount(actives.getNumberOfTuples());
    REQUIRE(numFeatures == 77);
  }

  {
    const auto& generatedDataArray = dataStructure.getDataRefAs<Int32ArrayType>(ebsd_segment_features_constants::k_FeatureIdsArrayPath);
    const auto& exemplarDataArray = dataStructure.getDataRefAs<Int32ArrayType>(ebsd_segment_features_constants::k_FeatureIdsAllPath);

    unit_test::CompareDataArrays<int32>(generatedDataArray, exemplarDataArray);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure, small_in100::k_TupleCheckIgnoredPaths);
}

TEST_CASE("OrientationAnalysis::EBSDSegmentFeatures:MaskFace", "[OrientationAnalysis][EBSDSegmentFeatures]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "segment_features_test_data.tar.gz", "segment_features_test_data");
  auto exemplarFilePath = fs::path(fmt::format("{}/segment_features_test_data/segment_features_test_data.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(exemplarFilePath);

  {
    EBSDSegmentFeaturesFilter filter;
    Arguments args;

    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MisorientationTolerance_Key, std::make_any<float32>(5.0F));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_NeighborScheme_Key, std::make_any<ChoicesParameter::ValueType>(0));

    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(true));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(ebsd_segment_features_constants::k_MaskArrayPath));

    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(ebsd_segment_features_constants::k_InputGeometryPath));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_QuatsArrayPath_Key, std::make_any<DataPath>(ebsd_segment_features_constants::k_QuatsArrayPath));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(ebsd_segment_features_constants::k_PhasesArrayPath));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(ebsd_segment_features_constants::k_CrystalStructuresArrayPath));

    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>(k_FeatureIds));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellFeatureAttributeMatrixName_Key, std::make_any<std::string>(k_GrainDataWithSpaces));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>(k_ActiveName));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_RandomizeFeatureIds_Key, std::make_any<bool>(false));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  {
    UInt8ArrayType& actives = dataStructure.getDataRefAs<UInt8ArrayType>(ebsd_segment_features_constants::k_ActivesArrayPath);
    size_t numFeatures = RequireTupleCount(actives.getNumberOfTuples());
    REQUIRE(numFeatures == 36);
  }

  {
    const auto& generatedDataArray = dataStructure.getDataRefAs<Int32ArrayType>(ebsd_segment_features_constants::k_FeatureIdsArrayPath);
    const auto& exemplarDataArray = dataStructure.getDataRefAs<Int32ArrayType>(ebsd_segment_features_constants::k_FeatureIdsMaskFacePath);

    unit_test::CompareDataArrays<int32>(generatedDataArray, exemplarDataArray);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure, small_in100::k_TupleCheckIgnoredPaths);
}

TEST_CASE("OrientationAnalysis::EBSDSegmentFeatures:MaskAll", "[OrientationAnalysis][EBSDSegmentFeatures]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "segment_features_test_data.tar.gz", "segment_features_test_data");
  auto exemplarFilePath = fs::path(fmt::format("{}/segment_features_test_data/segment_features_test_data.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(exemplarFilePath);

  {
    EBSDSegmentFeaturesFilter filter;
    Arguments args;

    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MisorientationTolerance_Key, std::make_any<float32>(5.0F));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_NeighborScheme_Key, std::make_any<ChoicesParameter::ValueType>(1));

    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(true));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(ebsd_segment_features_constants::k_MaskArrayPath));

    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(ebsd_segment_features_constants::k_InputGeometryPath));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_QuatsArrayPath_Key, std::make_any<DataPath>(ebsd_segment_features_constants::k_QuatsArrayPath));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(ebsd_segment_features_constants::k_PhasesArrayPath));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(ebsd_segment_features_constants::k_CrystalStructuresArrayPath));

    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>(k_FeatureIds));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellFeatureAttributeMatrixName_Key, std::make_any<std::string>(k_GrainDataWithSpaces));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>(k_ActiveName));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_RandomizeFeatureIds_Key, std::make_any<bool>(false));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  {
    UInt8ArrayType& actives = dataStructure.getDataRefAs<UInt8ArrayType>(ebsd_segment_features_constants::k_ActivesArrayPath);
    size_t numFeatures = RequireTupleCount(actives.getNumberOfTuples());
    REQUIRE(numFeatures == 32);
  }

  {
    const auto& generatedDataArray = dataStructure.getDataRefAs<Int32ArrayType>(ebsd_segment_features_constants::k_FeatureIdsArrayPath);
    const auto& exemplarDataArray = dataStructure.getDataRefAs<Int32ArrayType>(ebsd_segment_features_constants::k_FeatureIdsMaskAllPath);

    unit_test::CompareDataArrays<int32>(generatedDataArray, exemplarDataArray);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure, small_in100::k_TupleCheckIgnoredPaths);
}

TEST_CASE("OrientationAnalysis::EBSDSegmentFeaturesFilter: SIMPL Backwards Compatibility", "[OrientationAnalysis][EBSDSegmentFeaturesFilter][BackwardsCompatibility]")
{
  const std::string version = GENERATE("6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "EBSDSegmentFeaturesFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<EBSDSegmentFeaturesFilter>::uuid);
  if(version == "6_5")
  {
    CHECK(args.value<bool>(EBSDSegmentFeaturesFilter::k_RandomizeFeatureIds_Key) == true);
  }
  CHECK(args.value<float32>(EBSDSegmentFeaturesFilter::k_MisorientationTolerance_Key) == 2.5f);
  CHECK(args.value<bool>(EBSDSegmentFeaturesFilter::k_UseMask_Key) == true);
  CHECK(args.value<DataPath>(EBSDSegmentFeaturesFilter::k_QuatsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(EBSDSegmentFeaturesFilter::k_SelectedImageGeometryPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<DataPath>(EBSDSegmentFeaturesFilter::k_CellPhasesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(EBSDSegmentFeaturesFilter::k_MaskArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(EBSDSegmentFeaturesFilter::k_CrystalStructuresArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<std::string>(EBSDSegmentFeaturesFilter::k_FeatureIdsArrayName_Key) == "TestName");
  CHECK(args.value<std::string>(EBSDSegmentFeaturesFilter::k_CellFeatureAttributeMatrixName_Key) == "TestName");
  CHECK(args.value<std::string>(EBSDSegmentFeaturesFilter::k_ActiveArrayName_Key) == "TestName");
}

TEST_CASE("OrientationAnalysis::EBSDSegmentFeaturesFilter: Masked Voxel 0 Seed Validation", "[OrientationAnalysis][EBSDSegmentFeatures]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // getSeed() must reject the masked first cell. Otherwise, the driver creates
  // a phantom feature and shifts later identifiers.
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Geometry");
  imageGeomPtr->setDimensions({5, 1, 1});
  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", TupleShapeType({1, 1, 5}), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);
  auto* quatsArrayPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "Quats", ShapeType{1, 1, 5}, {4}, cellAmPtr->getId());
  auto* phasesArrayPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "Phases", ShapeType{1, 1, 5}, {1}, cellAmPtr->getId());
  auto* maskArrayPtr = unit_test::CreateTestDataArray<bool>(dataStructure, "Mask", ShapeType{1, 1, 5}, {1}, cellAmPtr->getId());
  auto* ensembleAmPtr = AttributeMatrix::Create(dataStructure, "CellEnsembleData", TupleShapeType({2}), imageGeomPtr->getId());
  auto* crystalStructuresArrayPtr = unit_test::CreateTestDataArray<uint32>(dataStructure, "CrystalStructures", ShapeType{2}, {1}, ensembleAmPtr->getId());

  const std::vector<float32> phiDegrees = {0.0f, 20.0f, 22.0f, 0.0f, 90.0f};
  const std::vector<bool> maskValues = {false, true, true, false, true};
  for(usize cellIdx = 0; cellIdx < phiDegrees.size(); cellIdx++)
  {
    const float32 halfAngleRad = (phiDegrees[cellIdx] * 0.5f) * constants::k_PiOver180F;
    (*quatsArrayPtr)[cellIdx * 4 + 0] = std::sin(halfAngleRad);
    (*quatsArrayPtr)[cellIdx * 4 + 1] = 0.0f;
    (*quatsArrayPtr)[cellIdx * 4 + 2] = 0.0f;
    (*quatsArrayPtr)[cellIdx * 4 + 3] = std::cos(halfAngleRad);
    (*phasesArrayPtr)[cellIdx] = 1;
    (*maskArrayPtr)[cellIdx] = maskValues[cellIdx];
  }
  (*crystalStructuresArrayPtr)[0] = ebsdlib::CrystalStructure::UnknownCrystalStructure;
  (*crystalStructuresArrayPtr)[1] = ebsdlib::CrystalStructure::Hexagonal_High;

  EBSDSegmentFeaturesFilter filter;
  Arguments args;
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MisorientationTolerance_Key, std::make_any<float32>(10.0F));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_NeighborScheme_Key, std::make_any<ChoicesParameter::ValueType>(0));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(true));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Geometry", "CellData", "Mask"})));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Geometry"})));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_QuatsArrayPath_Key, std::make_any<DataPath>(DataPath({"Geometry", "CellData", "Quats"})));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"Geometry", "CellData", "Phases"})));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"Geometry", "CellEnsembleData", "CrystalStructures"})));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>("FeatureIds"));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellFeatureAttributeMatrixName_Key, std::make_any<std::string>("CellFeatureData"));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>("Active"));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_RandomizeFeatureIds_Key, std::make_any<bool>(false));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_IsPeriodic_Key, std::make_any<bool>(false));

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

TEST_CASE("OrientationAnalysis::EBSDSegmentFeaturesFilter: Periodic Boundary Wrap", "[OrientationAnalysis][EBSDSegmentFeatures]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // Periodic mode must join the compatible first and last cells across the x
  // boundary.
  auto runFilter = [&scope](bool isPeriodic) -> std::vector<int32> {
    DataStructure dataStructure;
    auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Geometry");
    imageGeomPtr->setDimensions({4, 1, 1});
    auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", TupleShapeType({1, 1, 4}), imageGeomPtr->getId());
    imageGeomPtr->setCellData(*cellAmPtr);
    auto* quatsArrayPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "Quats", ShapeType{1, 1, 4}, {4}, cellAmPtr->getId());
    auto* phasesArrayPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "Phases", ShapeType{1, 1, 4}, {1}, cellAmPtr->getId());
    auto* ensembleAmPtr = AttributeMatrix::Create(dataStructure, "CellEnsembleData", TupleShapeType({2}), imageGeomPtr->getId());
    auto* crystalStructuresArrayPtr = unit_test::CreateTestDataArray<uint32>(dataStructure, "CrystalStructures", ShapeType{2}, {1}, ensembleAmPtr->getId());

    const std::vector<float32> phiDegrees = {0.0f, 30.0f, 30.0f, 2.0f};
    for(usize cellIdx = 0; cellIdx < phiDegrees.size(); cellIdx++)
    {
      const float32 halfAngleRad = (phiDegrees[cellIdx] * 0.5f) * constants::k_PiOver180F;
      (*quatsArrayPtr)[cellIdx * 4 + 0] = std::sin(halfAngleRad);
      (*quatsArrayPtr)[cellIdx * 4 + 1] = 0.0f;
      (*quatsArrayPtr)[cellIdx * 4 + 2] = 0.0f;
      (*quatsArrayPtr)[cellIdx * 4 + 3] = std::cos(halfAngleRad);
      (*phasesArrayPtr)[cellIdx] = 1;
    }
    (*crystalStructuresArrayPtr)[0] = ebsdlib::CrystalStructure::UnknownCrystalStructure;
    (*crystalStructuresArrayPtr)[1] = ebsdlib::CrystalStructure::Hexagonal_High;

    EBSDSegmentFeaturesFilter filter;
    Arguments args;
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MisorientationTolerance_Key, std::make_any<float32>(10.0F));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_NeighborScheme_Key, std::make_any<ChoicesParameter::ValueType>(0));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(false));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Geometry", "CellData", "Mask"})));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Geometry"})));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_QuatsArrayPath_Key, std::make_any<DataPath>(DataPath({"Geometry", "CellData", "Quats"})));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"Geometry", "CellData", "Phases"})));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"Geometry", "CellEnsembleData", "CrystalStructures"})));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>("FeatureIds"));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellFeatureAttributeMatrixName_Key, std::make_any<std::string>("CellFeatureData"));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>("Active"));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_RandomizeFeatureIds_Key, std::make_any<bool>(false));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_IsPeriodic_Key, std::make_any<bool>(isPeriodic));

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

  REQUIRE(runFilter(false) == std::vector<int32>{1, 2, 2, 3});
  REQUIRE(runFilter(true) == std::vector<int32>{1, 2, 2, 1});
}

TEST_CASE("OrientationAnalysis::EBSDSegmentFeaturesFilter: Periodic Cross Slice Diagonals", "[OrientationAnalysis][EBSDSegmentFeatures]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const usize sourceZ = GENERATE(0, 1, 2);
  const usize offset = GENERATE(2, 6, 8); // X, Y, and X+Y wraps into the next Z slice.
  const usize source = sourceZ * 9;
  const usize target = (sourceZ + 1) * 9 + offset;
  CAPTURE(source, target);

  // Only source and target match: 36 cells minus one merge gives 35 Features.
  // Four Z slices prevent a Z-boundary wrap from hiding the missing link.
  auto runFilter = [&scope, source, target](bool isPeriodic, ChoicesParameter::ValueType neighborScheme) -> std::vector<int32> {
    CAPTURE(isPeriodic, neighborScheme);
    DataStructure dataStructure;
    auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Geometry");
    imageGeomPtr->setDimensions({3, 3, 4});
    auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", TupleShapeType({4, 3, 3}), imageGeomPtr->getId());
    imageGeomPtr->setCellData(*cellAmPtr);
    auto* quatsArrayPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "Quats", ShapeType{4, 3, 3}, {4}, cellAmPtr->getId());
    auto* phasesArrayPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "Phases", ShapeType{4, 3, 3}, {1}, cellAmPtr->getId());
    auto* ensembleAmPtr = AttributeMatrix::Create(dataStructure, "CellEnsembleData", TupleShapeType({2}), imageGeomPtr->getId());
    auto* crystalStructuresArrayPtr = unit_test::CreateTestDataArray<uint32>(dataStructure, "CrystalStructures", ShapeType{2}, {1}, ensembleAmPtr->getId());

    std::vector<float32> phiDegrees(36);
    for(usize i = 0; i < phiDegrees.size(); i++)
    {
      phiDegrees[i] = static_cast<float32>(i * 2);
    }
    phiDegrees[target] = phiDegrees[source];
    for(usize cellIdx = 0; cellIdx < phiDegrees.size(); cellIdx++)
    {
      const float32 halfAngleRad = (phiDegrees[cellIdx] * 0.5f) * constants::k_PiOver180F;
      (*quatsArrayPtr)[cellIdx * 4 + 0] = std::sin(halfAngleRad);
      (*quatsArrayPtr)[cellIdx * 4 + 1] = 0.0f;
      (*quatsArrayPtr)[cellIdx * 4 + 2] = 0.0f;
      (*quatsArrayPtr)[cellIdx * 4 + 3] = std::cos(halfAngleRad);
      (*phasesArrayPtr)[cellIdx] = 1;
    }
    (*crystalStructuresArrayPtr)[0] = ebsdlib::CrystalStructure::UnknownCrystalStructure;
    (*crystalStructuresArrayPtr)[1] = ebsdlib::CrystalStructure::Hexagonal_High;

    EBSDSegmentFeaturesFilter filter;
    Arguments args;
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MisorientationTolerance_Key, std::make_any<float32>(0.1F));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_NeighborScheme_Key, std::make_any<ChoicesParameter::ValueType>(neighborScheme));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(false));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Geometry", "CellData", "Mask"})));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Geometry"})));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_QuatsArrayPath_Key, std::make_any<DataPath>(DataPath({"Geometry", "CellData", "Quats"})));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"Geometry", "CellData", "Phases"})));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"Geometry", "CellEnsembleData", "CrystalStructures"})));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>("FeatureIds"));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellFeatureAttributeMatrixName_Key, std::make_any<std::string>("CellFeatureData"));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>("Active"));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_RandomizeFeatureIds_Key, std::make_any<bool>(false));
    args.insertOrAssign(EBSDSegmentFeaturesFilter::k_IsPeriodic_Key, std::make_any<bool>(isPeriodic));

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
  CHECK(*std::ranges::max_element(featureIds) == 35);

  for(const auto& controlIds : {runFilter(false, 1), runFilter(true, 0)})
  {
    REQUIRE(controlIds.size() == 36);
    for(usize i = 0; i < controlIds.size(); i++)
    {
      CHECK(controlIds[i] == static_cast<int32>(i + 1));
    }
    CHECK(*std::ranges::max_element(controlIds) == static_cast<int32>(36));
  }
}

TEST_CASE("OrientationAnalysis::EBSDSegmentFeaturesFilter: Execute Error - All Cells Masked (-87000)", "[OrientationAnalysis][EBSDSegmentFeatures]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // An all-masked fixture has no seed and must return -87000.
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Geometry");
  imageGeomPtr->setDimensions({3, 1, 1});
  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", TupleShapeType({1, 1, 3}), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);
  auto* quatsArrayPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "Quats", ShapeType{1, 1, 3}, {4}, cellAmPtr->getId());
  auto* phasesArrayPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "Phases", ShapeType{1, 1, 3}, {1}, cellAmPtr->getId());
  auto* maskArrayPtr = unit_test::CreateTestDataArray<bool>(dataStructure, "Mask", ShapeType{1, 1, 3}, {1}, cellAmPtr->getId());
  auto* ensembleAmPtr = AttributeMatrix::Create(dataStructure, "CellEnsembleData", TupleShapeType({2}), imageGeomPtr->getId());
  auto* crystalStructuresArrayPtr = unit_test::CreateTestDataArray<uint32>(dataStructure, "CrystalStructures", ShapeType{2}, {1}, ensembleAmPtr->getId());

  for(usize cellIdx = 0; cellIdx < 3; cellIdx++)
  {
    (*quatsArrayPtr)[cellIdx * 4 + 0] = 0.0f;
    (*quatsArrayPtr)[cellIdx * 4 + 1] = 0.0f;
    (*quatsArrayPtr)[cellIdx * 4 + 2] = 0.0f;
    (*quatsArrayPtr)[cellIdx * 4 + 3] = 1.0f;
    (*phasesArrayPtr)[cellIdx] = 1;
    (*maskArrayPtr)[cellIdx] = false;
  }
  (*crystalStructuresArrayPtr)[0] = ebsdlib::CrystalStructure::UnknownCrystalStructure;
  (*crystalStructuresArrayPtr)[1] = ebsdlib::CrystalStructure::Hexagonal_High;

  EBSDSegmentFeaturesFilter filter;
  Arguments args;
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MisorientationTolerance_Key, std::make_any<float32>(10.0F));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_NeighborScheme_Key, std::make_any<ChoicesParameter::ValueType>(0));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(true));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Geometry", "CellData", "Mask"})));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Geometry"})));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_QuatsArrayPath_Key, std::make_any<DataPath>(DataPath({"Geometry", "CellData", "Quats"})));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"Geometry", "CellData", "Phases"})));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"Geometry", "CellEnsembleData", "CrystalStructures"})));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>("FeatureIds"));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_CellFeatureAttributeMatrixName_Key, std::make_any<std::string>("CellFeatureData"));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>("Active"));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_RandomizeFeatureIds_Key, std::make_any<bool>(false));
  args.insertOrAssign(EBSDSegmentFeaturesFilter::k_IsPeriodic_Key, std::make_any<bool>(false));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE(executeResult.result.errors()[0].code == -87000);
}
