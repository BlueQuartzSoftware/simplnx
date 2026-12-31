#include "SimplnxCore/Filters/SharedFeatureFaceFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Filter/Arguments.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <catch2/catch.hpp>
#include <utility>
#include <vector>

#include <any>
#include <array>
#include <string>

using namespace nx::core;
using namespace nx::core::unit_test;

namespace shared_feature_face_filter_test
{
const std::string k_TriangleGeometryName = "TriangleDataContainer";
const std::string k_FaceLabelsName = "FaceLabels";
const std::string k_FaceFeatureName = "FaceFeatureData";
const std::string k_FaceAttributeMatrixName = "FaceData";
const std::string k_GrainBoundaryName = "GrainBoundaryData";

const std::string k_FeatureFaceIdsArrayName = "SharedFeatureFaceId [NX Computed]";
const std::string k_GrainBoundaryAttributeMatrixName = "SharedFeatureFace [NX Computed]";
const std::string k_FeatureNumTrianglesArrayName = "NumTriangles [NX Computed]";
const std::string k_FeatureFaceLabelsArrayName = "FaceLabels [NX Computed]";

const DataPath k_GeometryPath = DataPath({k_TriangleGeometryName});
const DataPath k_FeatureAttributeMatrixPath = k_GeometryPath.createChildPath(k_FaceFeatureName);
const DataPath k_FaceLabelsPath = k_GeometryPath.createChildPath(k_FaceAttributeMatrixName).createChildPath(k_FaceLabelsName);

namespace
{
/**
 * @brief Builds one disjoint triangle per label pair, runs the filter without randomization, and checks every output.
 * @param pairs Face label pair for each triangle.
 * @param expectedIds Expected shared feature face ID for each triangle.
 * @param expectedLabels Expected label pair for each boundary row, including the reserved row 0.
 * @param expectedCounts Expected triangle count for each boundary row, including the reserved row 0.
 */
void ExecuteAndCheckLabelPairs(const std::vector<std::pair<int32, int32>>& pairs, const std::vector<int32>& expectedIds, const std::vector<std::pair<int32, int32>>& expectedLabels,
                               const std::vector<int32>& expectedCounts)
{
  DataStructure dataStructure;
  auto* meshGeomPtr = TriangleGeom::Create(dataStructure, "Mesh");
  REQUIRE(meshGeomPtr != nullptr);
  auto* verticesPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "Vertices", {pairs.size() * 3}, {3}, meshGeomPtr->getId());
  auto* trianglesPtr = unit_test::CreateTestDataArray<uint64>(dataStructure, "Triangles", {pairs.size()}, {3}, meshGeomPtr->getId());
  auto* faceDataPtr = AttributeMatrix::Create(dataStructure, "Faces", ShapeType{pairs.size()}, meshGeomPtr->getId());
  REQUIRE(verticesPtr != nullptr);
  REQUIRE(trianglesPtr != nullptr);
  REQUIRE(faceDataPtr != nullptr);
  meshGeomPtr->setVertices(*verticesPtr);
  meshGeomPtr->setFaceList(*trianglesPtr);
  meshGeomPtr->setFaceDataId(faceDataPtr->getId());
  auto* labelsPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "Labels", {pairs.size()}, {2}, faceDataPtr->getId());
  REQUIRE(labelsPtr != nullptr);
  for(usize tupleIdx = 0; tupleIdx < pairs.size(); ++tupleIdx)
  {
    const auto x = static_cast<float32>(2 * tupleIdx);
    const std::array<float32, 9> xyz{x, 0, 0, x + 1, 0, 0, x, 1, 0};
    for(usize compIdx = 0; compIdx < xyz.size(); ++compIdx)
    {
      (*verticesPtr)[9 * tupleIdx + compIdx] = xyz[compIdx];
    }
    for(usize compIdx = 0; compIdx < 3; ++compIdx)
    {
      (*trianglesPtr)[3 * tupleIdx + compIdx] = 3 * tupleIdx + compIdx;
    }
    (*labelsPtr)[2 * tupleIdx] = pairs[tupleIdx].first;
    (*labelsPtr)[2 * tupleIdx + 1] = pairs[tupleIdx].second;
  }
  SharedFeatureFaceFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(SharedFeatureFaceFilter::k_TriGeometryDataPath_Key, std::make_any<DataPath>(DataPath({"Mesh"})));
  args.insertOrAssign(SharedFeatureFaceFilter::k_FaceLabelsArrayPath_Key, std::make_any<DataPath>(DataPath({"Mesh", "Faces", "Labels"})));
  args.insertOrAssign(SharedFeatureFaceFilter::k_RandomizeFeatures_Key, std::make_any<bool>(false));
  args.insertOrAssign(SharedFeatureFaceFilter::k_FeatureFaceIdsArrayName_Key, std::make_any<std::string>("Ids"));
  args.insertOrAssign(SharedFeatureFaceFilter::k_GrainBoundaryAttributeMatrixName_Key, std::make_any<std::string>("Boundaries"));
  args.insertOrAssign(SharedFeatureFaceFilter::k_FeatureFaceLabelsArrayName_Key, std::make_any<std::string>("Labels"));
  args.insertOrAssign(SharedFeatureFaceFilter::k_FeatureNumTrianglesArrayName_Key, std::make_any<std::string>("Counts"));
  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Mesh", "Faces", "Ids"})));
  const auto& idsRef = dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Mesh", "Faces", "Ids"}));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Mesh", "Boundaries", "Labels"})));
  const auto& outLabelsRef = dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Mesh", "Boundaries", "Labels"}));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Mesh", "Boundaries", "Counts"})));
  const auto& countsRef = dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Mesh", "Boundaries", "Counts"}));
  REQUIRE(idsRef.getNumberOfTuples() == expectedIds.size());
  REQUIRE(outLabelsRef.getNumberOfTuples() == expectedLabels.size());
  REQUIRE(countsRef.getNumberOfTuples() == expectedCounts.size());
  for(usize tupleIdx = 0; tupleIdx < expectedIds.size(); ++tupleIdx)
  {
    CHECK(idsRef[tupleIdx] == expectedIds[tupleIdx]);
  }
  for(usize row = 0; row < expectedLabels.size(); ++row)
  {
    CHECK(outLabelsRef[2 * row] == expectedLabels[row].first);
    CHECK(outLabelsRef[2 * row + 1] == expectedLabels[row].second);
    CHECK(countsRef[row] == expectedCounts[row]);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace

} // namespace shared_feature_face_filter_test

using namespace shared_feature_face_filter_test;

TEST_CASE("SimplnxCore::SharedFeatureFaceFilter", "[SimplnxCore][SharedFeatureFaceFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "12_IN625_GBCD.tar.gz", "12_IN625_GBCD");

  // Read Exemplar DREAM3D File Filter
  auto exemplarFilePath = fs::path(fmt::format("{}/12_IN625_GBCD/12_IN625_GBCD.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = LoadDataStructure(exemplarFilePath);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(k_FaceLabelsPath));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(k_FaceLabelsPath));

  {
    // Instantiate the filter and an Arguments Object
    SharedFeatureFaceFilter filter;
    Arguments args;

    // Create default Parameters for the filter.
    args.insertOrAssign(SharedFeatureFaceFilter::k_TriGeometryDataPath_Key, std::make_any<GeometrySelectionParameter::ValueType>(k_GeometryPath));
    args.insertOrAssign(SharedFeatureFaceFilter::k_FaceLabelsArrayPath_Key, std::make_any<DataPath>(k_FaceLabelsPath));
    // Output Variables
    args.insertOrAssign(SharedFeatureFaceFilter::k_FeatureFaceIdsArrayName_Key, std::make_any<DataObjectNameParameter::ValueType>(k_FeatureFaceIdsArrayName));
    args.insertOrAssign(SharedFeatureFaceFilter::k_GrainBoundaryAttributeMatrixName_Key, std::make_any<DataObjectNameParameter::ValueType>(k_GrainBoundaryAttributeMatrixName));
    args.insertOrAssign(SharedFeatureFaceFilter::k_FeatureNumTrianglesArrayName_Key, std::make_any<DataObjectNameParameter::ValueType>(k_FeatureNumTrianglesArrayName));
    args.insertOrAssign(SharedFeatureFaceFilter::k_FeatureFaceLabelsArrayName_Key, std::make_any<DataObjectNameParameter::ValueType>(k_FeatureFaceLabelsArrayName));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    // Execute the filter and check the result
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  // Compare the results
  {
    const std::string kExemplarArrayName = "FeatureFaceId";
    const DataPath kExemplarArrayPath = k_GeometryPath.createChildPath(k_FaceAttributeMatrixName).createChildPath(kExemplarArrayName);
    const DataPath kNxArrayPath = k_GeometryPath.createChildPath(k_FaceAttributeMatrixName).createChildPath(k_FeatureFaceIdsArrayName);

    const auto& kExemplarsArray = dataStructure.getDataRefAs<IDataArray>(kExemplarArrayPath);
    const auto& kNxArray = dataStructure.getDataRefAs<IDataArray>(kNxArrayPath);
    scope.requireExpectedStore(kNxArray);

    unit_test::CompareDataArrays<int32>(kExemplarsArray, kNxArray);
  }
  {
    const std::string kExemplarArrayName = "FaceLabels";
    const DataPath kExemplarArrayPath = k_GeometryPath.createChildPath(k_GrainBoundaryName).createChildPath(kExemplarArrayName);
    const DataPath kNxArrayPath = k_GeometryPath.createChildPath(k_GrainBoundaryAttributeMatrixName).createChildPath(k_FeatureFaceLabelsArrayName);

    const auto& kExemplarsArray = dataStructure.getDataRefAs<IDataArray>(kExemplarArrayPath);
    const auto& kNxArray = dataStructure.getDataRefAs<IDataArray>(kNxArrayPath);
    scope.requireExpectedStore(kNxArray);

    unit_test::CompareDataArrays<int32>(kExemplarsArray, kNxArray);
  }
  {
    const std::string kExemplarArrayName = "NumTriangles";
    const DataPath kExemplarArrayPath = k_GeometryPath.createChildPath(k_GrainBoundaryName).createChildPath(kExemplarArrayName);
    const DataPath kNxArrayPath = k_GeometryPath.createChildPath(k_GrainBoundaryAttributeMatrixName).createChildPath(k_FeatureNumTrianglesArrayName);

    const auto& kExemplarsArray = dataStructure.getDataRefAs<IDataArray>(kExemplarArrayPath);
    const auto& kNxArray = dataStructure.getDataRefAs<IDataArray>(kNxArrayPath);
    scope.requireExpectedStore(kNxArray);

    unit_test::CompareDataArrays<int32>(kExemplarsArray, kNxArray);
  }

#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/shared_feature_faces.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::SharedFeatureFace: Missing zero pair rotation race", "[SimplnxCore][SharedFeatureFaceFilter][Regression]")
{
  unit_test::LoadPlugins();
  // The first distinct pairs create map keys 2 and 1. Key zero is absent, so the reserved row must receive
  // count zero without changing the shared map.
  const std::vector<std::pair<int32, int32>> pairs{{0, 2}, {0, 2}, {0, 1}};
  const std::vector<int32> expectedIds{1, 1, 2};
  const std::vector<std::pair<int32, int32>> expectedLabels{{0, 0}, {0, 2}, {0, 1}};
  const std::vector<int32> expectedCounts{0, 2, 1};
  for(usize repetition = 0; repetition < 300; ++repetition)
  {
    CAPTURE(repetition);
    ExecuteAndCheckLabelPairs(pairs, expectedIds, expectedLabels, expectedCounts);
  }
}

TEST_CASE("SimplnxCore::SharedFeatureFace: Real zero pair counts", "[SimplnxCore][SharedFeatureFaceFilter]")
{
  unit_test::LoadPlugins();
  // Pair (0,0) creates map key zero, so the reserved row and boundary row 1 share that key and both report
  // its two triangles.
  const std::vector<std::pair<int32, int32>> pairs{{0, 0}, {0, 2}, {0, 0}};
  const std::vector<int32> expectedIds{1, 2, 1};
  const std::vector<std::pair<int32, int32>> expectedLabels{{0, 0}, {0, 0}, {0, 2}};
  const std::vector<int32> expectedCounts{2, 2, 1};
  ExecuteAndCheckLabelPairs(pairs, expectedIds, expectedLabels, expectedCounts);
}

TEST_CASE("SimplnxCore::SharedFeatureFaceFilter: hand-counted labels and reserved row", "[SimplnxCore][SharedFeatureFaceFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const bool realZeroPair = GENERATE(false, true);
  CAPTURE(scenario, realZeroPair);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure;
  const DataPath geometryPath({"Mesh"});
  const DataPath faceDataPath = geometryPath.createChildPath("FaceData");
  const DataPath labelsPath = faceDataPath.createChildPath("Labels");
  auto* geometryPtr = TriangleGeom::Create(dataStructure, "Mesh");
  REQUIRE(geometryPtr != nullptr);
  auto* faceDataPtr = AttributeMatrix::Create(dataStructure, "FaceData", {6}, geometryPtr->getId());
  REQUIRE(faceDataPtr != nullptr);
  geometryPtr->setFaceAttributeMatrix(*faceDataPtr);
  auto connectivityStore = data_store_utilities::CreateDataStore<IGeometry::MeshIndexType>(dataStructure, geometryPath.createChildPath("Faces"), {6}, {3});
  auto* connectivityPtr = DataArray<IGeometry::MeshIndexType>::Create(dataStructure, "Faces", connectivityStore, geometryPtr->getId());
  REQUIRE(connectivityPtr != nullptr);
  geometryPtr->setFaceList(*connectivityPtr);
  auto inputStore = data_store_utilities::CreateDataStore<int32>(dataStructure, labelsPath, {6}, {2});
  auto* inputPtr = Int32ArrayType::Create(dataStructure, "Labels", inputStore, faceDataPtr->getId());
  REQUIRE(inputPtr != nullptr);
  const std::array<int32, 12> inputLabels{2, 1, 1, 2, 3, -1, 9, 4, 4, 9, 0, realZeroPair ? 0 : 5};
  REQUIRE(inputStore->copyFromBuffer(0, {inputLabels.data(), inputLabels.size()}).valid());
  scope.requireExpectedStore(*inputPtr);
  SharedFeatureFaceFilter filter;
  Arguments args;
  args.insertOrAssign(SharedFeatureFaceFilter::k_TriGeometryDataPath_Key, std::make_any<DataPath>(geometryPath));
  args.insertOrAssign(SharedFeatureFaceFilter::k_FaceLabelsArrayPath_Key, std::make_any<DataPath>(labelsPath));
  args.insertOrAssign(SharedFeatureFaceFilter::k_FeatureFaceIdsArrayName_Key, std::make_any<std::string>("Ids"));
  args.insertOrAssign(SharedFeatureFaceFilter::k_GrainBoundaryAttributeMatrixName_Key, std::make_any<std::string>("FeatureData"));
  args.insertOrAssign(SharedFeatureFaceFilter::k_FeatureNumTrianglesArrayName_Key, std::make_any<std::string>("Counts"));
  args.insertOrAssign(SharedFeatureFaceFilter::k_FeatureFaceLabelsArrayName_Key, std::make_any<std::string>("Pairs"));
  args.insertOrAssign(SharedFeatureFaceFilter::k_RandomizeFeatures_Key, std::make_any<bool>(false));
  const auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  const DataPath idsPath = faceDataPath.createChildPath("Ids");
  const DataPath pairsPath = geometryPath.createChildPath("FeatureData").createChildPath("Pairs");
  const DataPath countsPath = geometryPath.createChildPath("FeatureData").createChildPath("Counts");
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(idsPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(pairsPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(countsPath));
  const auto& ids = dataStructure.getDataRefAs<Int32ArrayType>(idsPath);
  const auto& pairs = dataStructure.getDataRefAs<Int32ArrayType>(pairsPath);
  const auto& counts = dataStructure.getDataRefAs<Int32ArrayType>(countsPath);
  scope.requireExpectedStore(ids);
  scope.requireExpectedStore(pairs);
  scope.requireExpectedStore(counts);
  REQUIRE(ids.getSize() == 6);
  REQUIRE(pairs.getSize() == 10);
  REQUIRE(counts.getSize() == 5);
  std::array<int32, 6> actualIds{};
  std::array<int32, 10> actualPairs{};
  std::array<int32, 5> actualCounts{};
  REQUIRE(ids.getDataStoreRef().copyIntoBuffer(0, {actualIds.data(), actualIds.size()}).valid());
  REQUIRE(pairs.getDataStoreRef().copyIntoBuffer(0, {actualPairs.data(), actualPairs.size()}).valid());
  REQUIRE(counts.getDataStoreRef().copyIntoBuffer(0, {actualCounts.data(), actualCounts.size()}).valid());
  const std::array<int32, 6> expectedIds{1, 1, 2, 3, 3, 4};
  const std::array<int32, 10> expectedPairs{0, 0, 1, 2, -1, 3, 4, 9, 0, realZeroPair ? 0 : 5};
  const std::array<int32, 5> expectedCounts{realZeroPair ? 1 : 0, 2, 1, 2, 1};
  CHECK(actualIds == expectedIds);
  CHECK(actualPairs == expectedPairs);
  CHECK(actualCounts == expectedCounts);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::SharedFeatureFaceFilter: Randomized Ids keep their labels and counts", "[SimplnxCore][SharedFeatureFaceFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // Boundary k separates Features k and k + 20 and has k triangles, so each boundary has its own labels and count.
  constexpr int32 k_NumBoundaries = 8;
  std::vector<int32> labels;
  for(int32 boundary = 1; boundary <= k_NumBoundaries; boundary++)
  {
    for(int32 triangle = 0; triangle < boundary; triangle++)
    {
      labels.push_back(boundary);
      labels.push_back(boundary + 20);
    }
  }
  const usize numTriangles = labels.size() / 2;

  DataStructure dataStructure;
  const DataPath geometryPath({"Mesh"});
  const DataPath faceDataPath = geometryPath.createChildPath("FaceData");
  const DataPath labelsPath = faceDataPath.createChildPath("Labels");
  auto* geometryPtr = TriangleGeom::Create(dataStructure, "Mesh");
  REQUIRE(geometryPtr != nullptr);
  auto* faceDataPtr = AttributeMatrix::Create(dataStructure, "FaceData", {numTriangles}, geometryPtr->getId());
  REQUIRE(faceDataPtr != nullptr);
  geometryPtr->setFaceAttributeMatrix(*faceDataPtr);
  auto connectivityStore = data_store_utilities::CreateDataStore<IGeometry::MeshIndexType>(dataStructure, geometryPath.createChildPath("Faces"), {numTriangles}, {3});
  auto* connectivityPtr = DataArray<IGeometry::MeshIndexType>::Create(dataStructure, "Faces", connectivityStore, geometryPtr->getId());
  REQUIRE(connectivityPtr != nullptr);
  geometryPtr->setFaceList(*connectivityPtr);
  auto inputStore = data_store_utilities::CreateDataStore<int32>(dataStructure, labelsPath, {numTriangles}, {2});
  auto* inputPtr = Int32ArrayType::Create(dataStructure, "Labels", inputStore, faceDataPtr->getId());
  REQUIRE(inputPtr != nullptr);
  REQUIRE(inputStore->copyFromBuffer(0, {labels.data(), labels.size()}).valid());

  const SharedFeatureFaceFilter filter;
  Arguments args;
  args.insertOrAssign(SharedFeatureFaceFilter::k_TriGeometryDataPath_Key, std::make_any<DataPath>(geometryPath));
  args.insertOrAssign(SharedFeatureFaceFilter::k_FaceLabelsArrayPath_Key, std::make_any<DataPath>(labelsPath));
  args.insertOrAssign(SharedFeatureFaceFilter::k_FeatureFaceIdsArrayName_Key, std::make_any<std::string>("Ids"));
  args.insertOrAssign(SharedFeatureFaceFilter::k_GrainBoundaryAttributeMatrixName_Key, std::make_any<std::string>("FeatureData"));
  args.insertOrAssign(SharedFeatureFaceFilter::k_FeatureNumTrianglesArrayName_Key, std::make_any<std::string>("Counts"));
  args.insertOrAssign(SharedFeatureFaceFilter::k_FeatureFaceLabelsArrayName_Key, std::make_any<std::string>("Pairs"));
  args.insertOrAssign(SharedFeatureFaceFilter::k_RandomizeFeatures_Key, std::make_any<bool>(true));
  const auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  const auto& ids = dataStructure.getDataRefAs<Int32ArrayType>(faceDataPath.createChildPath("Ids"));
  const auto& pairs = dataStructure.getDataRefAs<Int32ArrayType>(geometryPath.createChildPath("FeatureData").createChildPath("Pairs"));
  const auto& counts = dataStructure.getDataRefAs<Int32ArrayType>(geometryPath.createChildPath("FeatureData").createChildPath("Counts"));
  REQUIRE(counts.getNumberOfTuples() == k_NumBoundaries + 1);
  CHECK(counts[0] == 0);
  bool anyIdMoved = false;
  for(usize triangle = 0; triangle < numTriangles; triangle++)
  {
    CAPTURE(triangle);
    const int32 boundary = labels[2 * triangle];
    const int32 id = ids[triangle];
    REQUIRE(id >= 1);
    REQUIRE(id <= k_NumBoundaries);
    anyIdMoved = anyIdMoved || id != boundary;
    const auto row = static_cast<usize>(id);
    CHECK(pairs[2 * row] == boundary);
    CHECK(pairs[2 * row + 1] == boundary + 20);
    CHECK(counts[row] == boundary);
  }
  // Without this check, the test would also pass if nothing were shuffled.
  CHECK(anyIdMoved);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
