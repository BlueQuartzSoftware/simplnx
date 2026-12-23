#include "OrientationAnalysis/Filters/ComputeGBCDFilter.hpp"
#include "OrientationAnalysis/OrientationAnalysis_test_dirs.hpp"

#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Filter/Actions/CreateGeometry2DAction.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <catch2/catch.hpp>

#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <span>

namespace fs = std::filesystem;
using namespace nx::core;
using namespace nx::core::unit_test;

namespace
{
constexpr StringLiteralType k_FaceEnsembleDataPath("FaceEnsembleData [NX]");

constexpr usize k_GbcdChunkBoundaryFaceCount = 100003;
// These placements cross two full 50,000-face chunks and the partial final chunk.
constexpr std::array<usize, 6> k_GbcdContributorFaceIndices = {0, 49999, 50000, 99999, 100000, 100002};
constexpr std::array<std::array<float64, 3>, 6> k_GbcdContributorNormals = {
    std::array<float64, 3>{3.0, 2.0, 1.0}, std::array<float64, 3>{3.0, 1.0, 2.0}, std::array<float64, 3>{2.0, 3.0, 1.0},
    std::array<float64, 3>{1.0, 3.0, 2.0}, std::array<float64, 3>{2.0, 1.0, 3.0}, std::array<float64, 3>{1.0, 2.0, 3.0},
};
constexpr std::array<float64, 6> k_GbcdContributorAreas = {1.0, 2.0, 4.0, 8.0, 16.0, 32.0};

struct GbcdBoundaryFixture
{
  DataStructure data_structure;
  DataPath triangle_geometry_path;
  DataPath face_labels_path;
  DataPath face_normals_path;
  DataPath face_areas_path;
  DataPath feature_euler_angles_path;
  DataPath feature_phases_path;
  DataPath crystal_structures_path;
  DataPath output_path;
};

/**
 * @brief Creates an in-core GBCD fixture with selected contributing faces.
 * @param faceCount Specifies the number of face tuples.
 * @param contributorFaceIndices Identifies the face tuple for each contributor.
 * @param contributorIndices Identifies the normal and area for each contributor.
 * @return Fixture with zero values and negative labels for skipped faces.
 */
GbcdBoundaryFixture CreateGbcdBoundaryFixture(const usize faceCount, const std::span<const usize> contributorFaceIndices, const std::span<const usize> contributorIndices)
{
  REQUIRE(contributorFaceIndices.size() == contributorIndices.size());

  GbcdBoundaryFixture fixture;
  fixture.triangle_geometry_path = DataPath({"GBCD Triangle Geometry"});
  const DataPath faceDataPath = fixture.triangle_geometry_path.createChildPath(constants::k_FaceData);
  const DataPath featureDataPath = fixture.triangle_geometry_path.createChildPath(constants::k_GrainDataWithSpaces);
  const DataPath phaseDataPath = fixture.triangle_geometry_path.createChildPath(constants::k_PhaseData);
  fixture.face_labels_path = faceDataPath.createChildPath(constants::k_FaceLabels);
  fixture.face_normals_path = faceDataPath.createChildPath(constants::k_FaceNormals);
  fixture.face_areas_path = faceDataPath.createChildPath(constants::k_FaceAreas);
  fixture.feature_euler_angles_path = featureDataPath.createChildPath(constants::k_AvgEulerAngles);
  fixture.feature_phases_path = featureDataPath.createChildPath(constants::k_Phases);
  fixture.crystal_structures_path = phaseDataPath.createChildPath(constants::k_CrystalStructures);
  fixture.output_path = fixture.triangle_geometry_path.createChildPath("GBCD Face Ensemble Data").createChildPath(constants::k_GbcdName);

  const auto created = CreateTriangleGeometryActionType(fixture.triangle_geometry_path, faceCount, 3, "Vertex Data", faceDataPath.getTargetName(), "Vertices", "Faces")
                           .apply(fixture.data_structure, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  const auto* triangleGeomPtr = fixture.data_structure.getDataAs<TriangleGeom>(fixture.triangle_geometry_path);
  REQUIRE(triangleGeomPtr != nullptr);
  const auto* faceDataPtr = triangleGeomPtr->getFaceAttributeMatrix();
  REQUIRE(faceDataPtr != nullptr);
  auto* featureDataPtr = AttributeMatrix::Create(fixture.data_structure, featureDataPath.getTargetName(), TupleShapeType({3}), triangleGeomPtr->getId());
  REQUIRE(featureDataPtr != nullptr);
  auto* phaseDataPtr = AttributeMatrix::Create(fixture.data_structure, phaseDataPath.getTargetName(), TupleShapeType({2}), triangleGeomPtr->getId());
  REQUIRE(phaseDataPtr != nullptr);

  auto faceLabelsStore = data_store_utilities::CreateDataStore<int32>(fixture.data_structure, fixture.face_labels_path, {faceCount}, {2});
  auto* faceLabelsArrayPtr = Int32ArrayType::Create(fixture.data_structure, fixture.face_labels_path.getTargetName(), faceLabelsStore, faceDataPtr->getId());
  REQUIRE(faceLabelsArrayPtr != nullptr);
  faceLabelsStore->fill(-1);

  auto faceNormalsStore = data_store_utilities::CreateDataStore<float64>(fixture.data_structure, fixture.face_normals_path, {faceCount}, {3});
  auto* faceNormalsArrayPtr = Float64ArrayType::Create(fixture.data_structure, fixture.face_normals_path.getTargetName(), faceNormalsStore, faceDataPtr->getId());
  REQUIRE(faceNormalsArrayPtr != nullptr);
  faceNormalsStore->fill(0.0);

  auto faceAreasStore = data_store_utilities::CreateDataStore<float64>(fixture.data_structure, fixture.face_areas_path, {faceCount}, {1});
  auto* faceAreasArrayPtr = Float64ArrayType::Create(fixture.data_structure, fixture.face_areas_path.getTargetName(), faceAreasStore, faceDataPtr->getId());
  REQUIRE(faceAreasArrayPtr != nullptr);
  faceAreasStore->fill(0.0);

  auto eulerAnglesStore = data_store_utilities::CreateDataStore<float32>(fixture.data_structure, fixture.feature_euler_angles_path, {3}, {3});
  auto* eulerAnglesArrayPtr = Float32ArrayType::Create(fixture.data_structure, fixture.feature_euler_angles_path.getTargetName(), eulerAnglesStore, featureDataPtr->getId());
  REQUIRE(eulerAnglesArrayPtr != nullptr);
  eulerAnglesStore->fill(0.0F);

  auto featurePhasesStore = data_store_utilities::CreateDataStore<int32>(fixture.data_structure, fixture.feature_phases_path, {3}, {1});
  auto* featurePhasesArrayPtr = Int32ArrayType::Create(fixture.data_structure, fixture.feature_phases_path.getTargetName(), featurePhasesStore, featureDataPtr->getId());
  REQUIRE(featurePhasesArrayPtr != nullptr);
  featurePhasesStore->fill(0);
  (*featurePhasesStore)[1] = 1;
  (*featurePhasesStore)[2] = 1;

  auto crystalStructuresStore = data_store_utilities::CreateDataStore<uint32>(fixture.data_structure, fixture.crystal_structures_path, {2}, {1});
  auto* crystalStructuresArrayPtr = UInt32ArrayType::Create(fixture.data_structure, fixture.crystal_structures_path.getTargetName(), crystalStructuresStore, phaseDataPtr->getId());
  REQUIRE(crystalStructuresArrayPtr != nullptr);
  crystalStructuresStore->fill(0);
  (*crystalStructuresStore)[1] = 4;

  const float64 normalization = 1.0 / std::sqrt(14.0);
  for(usize contributorIdx = 0; contributorIdx < contributorIndices.size(); contributorIdx++)
  {
    const usize faceIdx = contributorFaceIndices[contributorIdx];
    const usize sourceIdx = contributorIndices[contributorIdx];
    REQUIRE(faceIdx < faceCount);
    REQUIRE(sourceIdx < k_GbcdContributorNormals.size());
    (*faceLabelsStore)[faceIdx * 2] = 1;
    (*faceLabelsStore)[faceIdx * 2 + 1] = 2;
    for(usize componentIdx = 0; componentIdx < 3; componentIdx++)
    {
      (*faceNormalsStore)[faceIdx * 3 + componentIdx] = k_GbcdContributorNormals[sourceIdx][componentIdx] * normalization;
    }
    (*faceAreasStore)[faceIdx] = k_GbcdContributorAreas[sourceIdx];
  }

  return fixture;
}

Arguments CreateGbcdArguments(const GbcdBoundaryFixture& fixture, float32 spacing)
{
  ComputeGBCDFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeGBCDFilter::k_GBCDRes_Key, std::make_any<float32>(spacing));
  args.insertOrAssign(ComputeGBCDFilter::k_SelectedTriangleGeometryPath_Key, std::make_any<DataPath>(fixture.triangle_geometry_path));
  args.insertOrAssign(ComputeGBCDFilter::k_SurfaceMeshFaceLabelsArrayPath_Key, std::make_any<DataPath>(fixture.face_labels_path));
  args.insertOrAssign(ComputeGBCDFilter::k_SurfaceMeshFaceNormalsArrayPath_Key, std::make_any<DataPath>(fixture.face_normals_path));
  args.insertOrAssign(ComputeGBCDFilter::k_SurfaceMeshFaceAreasArrayPath_Key, std::make_any<DataPath>(fixture.face_areas_path));
  args.insertOrAssign(ComputeGBCDFilter::k_FeatureEulerAnglesArrayPath_Key, std::make_any<DataPath>(fixture.feature_euler_angles_path));
  args.insertOrAssign(ComputeGBCDFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(fixture.feature_phases_path));
  args.insertOrAssign(ComputeGBCDFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(fixture.crystal_structures_path));
  args.insertOrAssign(ComputeGBCDFilter::k_FaceEnsembleAttributeMatrixName_Key, std::make_any<std::string>("GBCD Face Ensemble Data"));
  args.insertOrAssign(ComputeGBCDFilter::k_GBCDArrayName_Key, std::make_any<std::string>(constants::k_GbcdName));
  return args;
}

void ExecuteGbcd(GbcdBoundaryFixture& fixture)
{
  ComputeGBCDFilter filter;
  const auto args = CreateGbcdArguments(fixture, 9.0F);
  const auto executeResult = filter.execute(fixture.data_structure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  unit_test::CheckArraysInheritTupleDims(fixture.data_structure);
}

/**
 * @brief Gets the finite positive GBCD bins.
 * @param gbcdArrayRef Contains the GBCD output.
 * @return Indices of finite positive bins.
 */
std::set<usize> GetPositiveGbcdBins(const Float64ArrayType& gbcdArrayRef)
{
  std::set<usize> populatedBins;
  for(usize binIdx = 0; binIdx < gbcdArrayRef.getSize(); binIdx++)
  {
    const float64 value = gbcdArrayRef[binIdx];
    if(std::isnan(value))
    {
      continue;
    }
    REQUIRE(std::isfinite(value));
    if(value > 0.0)
    {
      populatedBins.insert(binIdx);
    }
  }
  return populatedBins;
}

/**
 * @brief Requires exact GBCD equality with matching NaN classification.
 * @param actualArrayRef Contains the expanded output.
 * @param expectedArrayRef Contains the compact oracle output.
 */
void RequireExactGbcdEquality(const Float64ArrayType& actualArrayRef, const Float64ArrayType& expectedArrayRef)
{
  REQUIRE(actualArrayRef.getSize() == expectedArrayRef.getSize());
  for(usize binIdx = 0; binIdx < actualArrayRef.getSize(); binIdx++)
  {
    const float64 actual = actualArrayRef[binIdx];
    const float64 expected = expectedArrayRef[binIdx];
    // The shared comparison helper cannot reject a one-sided NaN.
    REQUIRE(std::isnan(actual) == std::isnan(expected));
    if(!std::isnan(actual))
    {
      REQUIRE(std::isfinite(actual));
      REQUIRE(std::isfinite(expected));
      REQUIRE(actual == expected);
    }
  }
}

} // namespace

TEST_CASE("OrientationAnalysis::ComputeGBCD", "[OrientationAnalysis][ComputeGBCD]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_Small_IN100_GBCD.tar.gz", "6_6_Small_IN100_GBCD");

  // Read the Small IN100 Data set
  auto baseDataFilePath = fs::path(fmt::format("{}/6_6_Small_IN100_GBCD/6_6_Small_IN100_GBCD.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);
  DataPath smallIn100Group({nx::core::constants::k_SmallIN100});
  DataPath featureDataPath = smallIn100Group.createChildPath(constants::k_GrainDataWithSpaces);
  DataPath avgEulerAnglesPath = featureDataPath.createChildPath(constants::k_AvgEulerAngles);
  DataPath featurePhasesPath = featureDataPath.createChildPath(constants::k_Phases);

  DataPath ensembleDataPath = smallIn100Group.createChildPath(constants::k_PhaseData);
  DataPath crystalStructurePath = ensembleDataPath.createChildPath(constants::k_CrystalStructures);

  DataPath triangleDataContainerPath({constants::k_TriangleDataContainerName});
  DataPath faceDataGroup = triangleDataContainerPath.createChildPath(constants::k_FaceData);
  DataPath faceEnsemblePath = triangleDataContainerPath.createChildPath(k_FaceEnsembleDataPath);

  DataPath faceLabels = faceDataGroup.createChildPath(constants::k_FaceLabels);
  DataPath faceNormals = faceDataGroup.createChildPath(constants::k_FaceNormals);
  DataPath faceAreas = faceDataGroup.createChildPath(constants::k_FaceAreas);

  {
    // Instantiate the filter, a DataStructure object and an Arguments Object
    ComputeGBCDFilter filter;
    Arguments args;

    // Create default Parameters for the filter.
    args.insertOrAssign(ComputeGBCDFilter::k_GBCDRes_Key, std::make_any<Float32ParameterType::ValueType>(9.0F));

    args.insertOrAssign(ComputeGBCDFilter::k_SelectedTriangleGeometryPath_Key, std::make_any<GeometrySelectionParameter::ValueType>(triangleDataContainerPath));

    args.insertOrAssign(ComputeGBCDFilter::k_SurfaceMeshFaceLabelsArrayPath_Key, std::make_any<ArraySelectionParameter::ValueType>(faceLabels));
    args.insertOrAssign(ComputeGBCDFilter::k_SurfaceMeshFaceNormalsArrayPath_Key, std::make_any<ArraySelectionParameter::ValueType>(faceNormals));
    args.insertOrAssign(ComputeGBCDFilter::k_SurfaceMeshFaceAreasArrayPath_Key, std::make_any<ArraySelectionParameter::ValueType>(faceAreas));
    args.insertOrAssign(ComputeGBCDFilter::k_FeatureEulerAnglesArrayPath_Key, std::make_any<ArraySelectionParameter::ValueType>(avgEulerAnglesPath));
    args.insertOrAssign(ComputeGBCDFilter::k_FeaturePhasesArrayPath_Key, std::make_any<ArraySelectionParameter::ValueType>(featurePhasesPath));
    args.insertOrAssign(ComputeGBCDFilter::k_CrystalStructuresArrayPath_Key, std::make_any<ArraySelectionParameter::ValueType>(crystalStructurePath));
    args.insertOrAssign(ComputeGBCDFilter::k_FaceEnsembleAttributeMatrixName_Key, std::make_any<DataObjectNameParameter::ValueType>(k_FaceEnsembleDataPath));
    args.insertOrAssign(ComputeGBCDFilter::k_GBCDArrayName_Key, std::make_any<DataObjectNameParameter::ValueType>(constants::k_GbcdName));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  // Compare the Output GBCD Data
  {
    const DataPath kGeneratedDataPath = faceEnsemblePath.createChildPath(constants::k_GbcdName);
    const DataPath kExemplarArrayPath = triangleDataContainerPath.createChildPath("FaceEnsembleData").createChildPath(constants::k_GbcdName);

    unit_test::CompareFloatArraysWithNans<float64>(dataStructure, kExemplarArrayPath, kGeneratedDataPath);
  }

#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/find_gbcd.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ComputeGBCDFilter: Bin spacing limits", "[OrientationAnalysis][ComputeGBCDFilter]")
{
  const auto [spacing, expectedCode] = GENERATE(table<float32, int32>({
      {std::nextafter(2.0F, 0.0F), k_NumberBelowLowerBound},
      {std::nextafter(180.0F, 181.0F), k_NumberAboveUpperBound},
  }));
  CAPTURE(spacing);
  auto fixture = CreateGbcdBoundaryFixture(1, {}, {});
  ComputeGBCDFilter filter;
  const auto result = filter.preflight(fixture.data_structure, CreateGbcdArguments(fixture, spacing));
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().front().code == expectedCode);
}

// Issue #1874. Check the shape at both supported endpoints without allocating the full histogram.
TEST_CASE("OrientationAnalysis::ComputeGBCDFilter: Bin dimensions at spacing limits", "[OrientationAnalysis][ComputeGBCDFilter]")
{
  const float32 spacing = GENERATE(2.0F, 180.0F);
  CAPTURE(spacing);
  auto fixture = CreateGbcdBoundaryFixture(1, {}, {});
  ComputeGBCDFilter filter;
  const auto result = filter.preflight(fixture.data_structure, CreateGbcdArguments(fixture, spacing));
  SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  const auto actionsResult = result.output_actions.value().applyAll(fixture.data_structure, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(actionsResult);
  REQUIRE_NOTHROW(fixture.data_structure.getDataRefAs<Float64ArrayType>(fixture.output_path));
  const auto& gbcd = fixture.data_structure.getDataRefAs<Float64ArrayType>(fixture.output_path);
  if(spacing == 180.0F)
  {
    REQUIRE(gbcd.getComponentShape() == ShapeType{1, 1, 1, 1, 1, 2});
  }
  else
  {
    REQUIRE(gbcd.getComponentShape() == ShapeType{45, 45, 45, 90, 90, 2});
  }
}

TEST_CASE("OrientationAnalysis::ComputeGBCDFilter: Chunk Boundaries", "[OrientationAnalysis][ComputeGBCDFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceInCore, 1);
  constexpr std::array<usize, 6> k_CompactContributorFaceIndices = {0, 1, 2, 3, 4, 5};
  constexpr std::array<usize, 6> k_ContributorIndices = {0, 1, 2, 3, 4, 5};

  std::array<std::set<usize>, 6> singleFaceBinSets;
  std::set<usize> singleFaceBinUnion;
  // Per-face support prevents MRD normalization from hiding a dropped contributor.
  for(usize contributorIdx = 0; contributorIdx < k_ContributorIndices.size(); contributorIdx++)
  {
    const std::array<usize, 1> faceIndices = {0};
    const std::array<usize, 1> contributorIndices = {contributorIdx};
    GbcdBoundaryFixture singleFaceFixture = CreateGbcdBoundaryFixture(1, faceIndices, contributorIndices);
    ExecuteGbcd(singleFaceFixture);

    REQUIRE_NOTHROW(singleFaceFixture.data_structure.getDataRefAs<Float64ArrayType>(singleFaceFixture.output_path));
    const auto& singleFaceGbcdArrayRef = singleFaceFixture.data_structure.getDataRefAs<Float64ArrayType>(singleFaceFixture.output_path);
    singleFaceBinSets[contributorIdx] = GetPositiveGbcdBins(singleFaceGbcdArrayRef);
    REQUIRE(singleFaceBinSets[contributorIdx].size() == 2);
    const float64 expectedPopulatedValue = static_cast<float64>(singleFaceGbcdArrayRef.getNumberOfComponents()) / 2.0;
    for(const usize binIdx : singleFaceBinSets[contributorIdx])
    {
      REQUIRE(singleFaceGbcdArrayRef[binIdx] == expectedPopulatedValue);
    }
    singleFaceBinUnion.insert(singleFaceBinSets[contributorIdx].begin(), singleFaceBinSets[contributorIdx].end());
  }

  bool allSingleFaceBinSetsIdentical = true;
  for(usize contributorIdx = 1; contributorIdx < singleFaceBinSets.size(); contributorIdx++)
  {
    if(singleFaceBinSets[contributorIdx] != singleFaceBinSets.front())
    {
      allSingleFaceBinSetsIdentical = false;
      break;
    }
  }
  REQUIRE_FALSE(allSingleFaceBinSetsIdentical);

  for(usize contributorIdx = 0; contributorIdx < singleFaceBinSets.size(); contributorIdx++)
  {
    bool hasBinExclusiveToContributor = false;
    for(const usize binIdx : singleFaceBinSets[contributorIdx])
    {
      bool presentInAnotherContributor = false;
      for(usize otherContributorIdx = 0; otherContributorIdx < singleFaceBinSets.size(); otherContributorIdx++)
      {
        if(otherContributorIdx != contributorIdx && singleFaceBinSets[otherContributorIdx].contains(binIdx))
        {
          presentInAnotherContributor = true;
          break;
        }
      }
      if(!presentInAnotherContributor)
      {
        hasBinExclusiveToContributor = true;
        break;
      }
    }
    REQUIRE(hasBinExclusiveToContributor);
  }

  GbcdBoundaryFixture compactFixture = CreateGbcdBoundaryFixture(k_CompactContributorFaceIndices.size(), k_CompactContributorFaceIndices, k_ContributorIndices);
  ExecuteGbcd(compactFixture);
  REQUIRE_NOTHROW(compactFixture.data_structure.getDataRefAs<Float64ArrayType>(compactFixture.output_path));
  const auto& expectedGbcdArrayRef = compactFixture.data_structure.getDataRefAs<Float64ArrayType>(compactFixture.output_path);
  const std::set<usize> compactBinSet = GetPositiveGbcdBins(expectedGbcdArrayRef);
  REQUIRE(compactBinSet == singleFaceBinUnion);

  GbcdBoundaryFixture expandedFixture = CreateGbcdBoundaryFixture(k_GbcdChunkBoundaryFaceCount, k_GbcdContributorFaceIndices, k_ContributorIndices);
  ExecuteGbcd(expandedFixture);
  REQUIRE_NOTHROW(expandedFixture.data_structure.getDataRefAs<Float64ArrayType>(expandedFixture.output_path));
  const auto& actualGbcdArrayRef = expandedFixture.data_structure.getDataRefAs<Float64ArrayType>(expandedFixture.output_path);
  RequireExactGbcdEquality(actualGbcdArrayRef, expectedGbcdArrayRef);
}

TEST_CASE("OrientationAnalysis::ComputeGBCDFilter: Phase and Laue Index Bounds", "[OrientationAnalysis][ComputeGBCDFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);
  const unit_test::TestFileSentinel testDataSentinel(unit_test::k_TestFilesDir, "6_6_Small_IN100_GBCD.tar.gz", "6_6_Small_IN100_GBCD");
  const fs::path inputFile = fs::path(unit_test::k_TestFilesDir.view()) / "6_6_Small_IN100_GBCD" / "6_6_Small_IN100_GBCD.dream3d";
  DataStructure dataStructure = unit_test::LoadDataStructure(inputFile);

  const DataPath featureDataPath = DataPath({constants::k_SmallIN100}).createChildPath(constants::k_GrainDataWithSpaces);
  const DataPath avgEulerAnglesPath = featureDataPath.createChildPath(constants::k_AvgEulerAngles);
  const DataPath featurePhasesPath = featureDataPath.createChildPath(constants::k_Phases);
  const DataPath crystalStructuresPath = DataPath({constants::k_SmallIN100}).createChildPath(constants::k_PhaseData).createChildPath(constants::k_CrystalStructures);
  const DataPath triangleGeometryPath({constants::k_TriangleDataContainerName});
  const DataPath faceDataPath = triangleGeometryPath.createChildPath(constants::k_FaceData);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(featurePhasesPath));
  auto& featurePhasesArrayRef = dataStructure.getDataRefAs<Int32ArrayType>(featurePhasesPath);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt32ArrayType>(crystalStructuresPath));
  auto& crystalStructuresArrayRef = dataStructure.getDataRefAs<UInt32ArrayType>(crystalStructuresPath);

  ComputeGBCDFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeGBCDFilter::k_GBCDRes_Key, std::make_any<Float32ParameterType::ValueType>(9.0F));
  args.insertOrAssign(ComputeGBCDFilter::k_SelectedTriangleGeometryPath_Key, std::make_any<DataPath>(triangleGeometryPath));
  args.insertOrAssign(ComputeGBCDFilter::k_SurfaceMeshFaceLabelsArrayPath_Key, std::make_any<DataPath>(faceDataPath.createChildPath(constants::k_FaceLabels)));
  args.insertOrAssign(ComputeGBCDFilter::k_SurfaceMeshFaceNormalsArrayPath_Key, std::make_any<DataPath>(faceDataPath.createChildPath(constants::k_FaceNormals)));
  args.insertOrAssign(ComputeGBCDFilter::k_SurfaceMeshFaceAreasArrayPath_Key, std::make_any<DataPath>(faceDataPath.createChildPath(constants::k_FaceAreas)));
  args.insertOrAssign(ComputeGBCDFilter::k_FeatureEulerAnglesArrayPath_Key, std::make_any<DataPath>(avgEulerAnglesPath));
  args.insertOrAssign(ComputeGBCDFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(featurePhasesPath));
  args.insertOrAssign(ComputeGBCDFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(crystalStructuresPath));
  args.insertOrAssign(ComputeGBCDFilter::k_FaceEnsembleAttributeMatrixName_Key, std::make_any<std::string>("Bounds Face Ensemble Data"));
  args.insertOrAssign(ComputeGBCDFilter::k_GBCDArrayName_Key, std::make_any<std::string>("Bounds GBCD"));

  SECTION("Participating Phase returns an error")
  {
    auto& featurePhasesStoreRef = featurePhasesArrayRef.getDataStoreRef();
    for(usize featureIdx = 1; featureIdx < RequireTupleCount(featurePhasesStoreRef.getNumberOfTuples()); featureIdx++)
    {
      featurePhasesStoreRef[featureIdx] = static_cast<int32>(RequireTupleCount(crystalStructuresArrayRef.getNumberOfTuples()));
    }
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -75000);
  }

  SECTION("Participating Laue index returns an error")
  {
    crystalStructuresArrayRef.getDataStoreRef()[1] = 999U;
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -75001);
  }

  SECTION("Face Label equal to the Feature tuple count returns an error")
  {
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(faceDataPath.createChildPath(constants::k_FaceLabels)));
    auto& faceLabelsArrayRef = dataStructure.getDataRefAs<Int32ArrayType>(faceDataPath.createChildPath(constants::k_FaceLabels));
    faceLabelsArrayRef.getDataStoreRef()[1] = static_cast<int32>(RequireTupleCount(featurePhasesArrayRef.getNumberOfTuples()));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -5351);
  }

  SECTION("Feature-level arrays with different tuple counts fail preflight")
  {
    REQUIRE(unit_test::CreateTestDataArray<float32>(dataStructure, "ShortEulerAngles", {RequireTupleCount(featurePhasesArrayRef.getNumberOfTuples()) - 1}, {3}) != nullptr);
    args.insertOrAssign(ComputeGBCDFilter::k_FeatureEulerAnglesArrayPath_Key, std::make_any<DataPath>(DataPath({"ShortEulerAngles"})));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors()[0].code == -75002);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ComputeGBCDFilter: SIMPL Backwards Compatibility", "[OrientationAnalysis][ComputeGBCDFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ComputeGBCDFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ComputeGBCDFilter>::uuid);
  CHECK(args.value<float32>(ComputeGBCDFilter::k_GBCDRes_Key) == 2.5f);
  CHECK(args.value<DataPath>(ComputeGBCDFilter::k_SelectedTriangleGeometryPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<DataPath>(ComputeGBCDFilter::k_SurfaceMeshFaceLabelsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeGBCDFilter::k_SurfaceMeshFaceNormalsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeGBCDFilter::k_SurfaceMeshFaceAreasArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeGBCDFilter::k_FeatureEulerAnglesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeGBCDFilter::k_FeaturePhasesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeGBCDFilter::k_CrystalStructuresArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<std::string>(ComputeGBCDFilter::k_FaceEnsembleAttributeMatrixName_Key) == "TestName");
  CHECK(args.value<std::string>(ComputeGBCDFilter::k_GBCDArrayName_Key) == "TestName");
}
