#include "SimplnxCore/Filters/Algorithms/InterpolatePointCloudToRegularGrid.hpp"
#include "SimplnxCore/Filters/InterpolatePointCloudToRegularGridFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/NumberBounds.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include "SimplnxCore/Filters/ApplyTransformationToGeometryFilter.hpp"
#include "SimplnxCore/Filters/SetImageGeomOriginScalingFilter.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Filter/Actions/CreateVertexGeometryAction.hpp"
#include <cmath>
#include <limits>

namespace fs = std::filesystem;
using namespace nx::core;

namespace
{
const DataPath k_VertexGeomPath({"VertexGeom"});
const DataPath k_ImageGeomPath({"ImageGeom"});
const DataPath k_VertexDataPath = k_VertexGeomPath.createChildPath("VertexData");
const DataPath k_FaceAreasPath = k_VertexDataPath.createChildPath("FaceAreas");
const DataPath k_MaskPath = k_VertexDataPath.createChildPath("Mask");

const std::string k_InterpolatedGroupName = "InterpolatedData";
const DataPath k_InterpGroupPath = k_ImageGeomPath.createChildPath(k_InterpolatedGroupName);

// Convert a linear voxel index (in a 4x4x1 grid with spacing=1, origin=0) to cell-center coordinates
void SetVertexCoordsForVoxelIndex(Float32ArrayType& vertices, usize vertexIdx, uint64 voxelIndex, usize dimX = 4, usize dimY = 4)
{
  usize x = voxelIndex % dimX;
  usize y = (voxelIndex / dimX) % dimY;
  usize z = voxelIndex / (dimX * dimY);

  // Place vertex at the center of the voxel (spacing=1, origin=0)
  vertices[vertexIdx * 3 + 0] = static_cast<float32>(x) + 0.5f;
  vertices[vertexIdx * 3 + 1] = static_cast<float32>(y) + 0.5f;
  vertices[vertexIdx * 3 + 2] = static_cast<float32>(z) + 0.5f;
}

// Create a test DataStructure with a 4x4x1 ImageGeom and a VertexGeom with known data.
// Vertex coordinates are set to map to the given voxel indices.
DataStructure CreateTestDataStructure(const std::vector<uint64>& voxelIndices, const std::vector<float64>& faceAreas, bool allMasked = true, usize maskedOutIndex = 0)
{
  DataStructure dataStructure;
  usize numVertices = voxelIndices.size();

  // Vertex Geometry
  auto* vertexGeomPtr = VertexGeom::Create(dataStructure, "VertexGeom");
  auto* verticesPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "SharedVertexList", {numVertices}, {3}, vertexGeomPtr->getId());
  vertexGeomPtr->setVertices(*verticesPtr);

  // Set vertex coordinates to map to the desired voxel indices
  for(usize i = 0; i < numVertices; i++)
  {
    SetVertexCoordsForVoxelIndex(*verticesPtr, i, voxelIndices[i]);
  }

  auto* vertexAmPtr = AttributeMatrix::Create(dataStructure, "VertexData", {numVertices}, vertexGeomPtr->getId());
  vertexGeomPtr->setVertexAttributeMatrix(*vertexAmPtr);

  auto* faceArrPtr = Float64ArrayType::CreateWithStore<DataStore<float64>>(dataStructure, "FaceAreas", {numVertices}, {1}, vertexAmPtr->getId());
  for(usize i = 0; i < numVertices; i++)
  {
    (*faceArrPtr)[i] = faceAreas[i];
  }

  auto* maskArrPtr = BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, "Mask", {numVertices}, {1}, vertexAmPtr->getId());
  maskArrPtr->fill(true);
  if(!allMasked)
  {
    auto& maskStore = maskArrPtr->getDataStoreRef();
    maskStore.setValue(maskedOutIndex, false);
  }

  // Image Geometry: 4x4x1
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "ImageGeom");
  imageGeomPtr->setDimensions({4, 4, 1});
  REQUIRE(imageGeomPtr->setSpacing({1.0f, 1.0f, 1.0f}).valid());
  REQUIRE(imageGeomPtr->setOrigin({0.0f, 0.0f, 0.0f}).valid());

  // Cell data attribute matrix (required for getCellDataPath())
  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, k_InterpolatedGroupName, {1, 4, 4}, imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);

  return dataStructure;
}

Arguments GetBaseArgs(bool useMask, uint64 technique, const std::vector<float32>& kernelSize, bool findLength = false, bool findMin = false, bool findMax = false, bool findMean = false,
                      bool findStdDev = false, bool findSum = false)
{
  using F = InterpolatePointCloudToRegularGridFilter;
  Arguments args;

  args.insertOrAssign(F::k_UseMask_Key, std::make_any<bool>(useMask));
  args.insertOrAssign(F::k_InterpolationTechnique_Key, std::make_any<uint64>(technique));
  args.insertOrAssign(F::k_KernelSize_Key, std::make_any<std::vector<float32>>(kernelSize));
  args.insertOrAssign(F::k_GaussianSigmas_Key, std::make_any<std::vector<float32>>(std::vector<float32>{1.0f, 1.0f, 1.0f}));
  args.insertOrAssign(F::k_SelectedVertexGeometryPath_Key, std::make_any<DataPath>(k_VertexGeomPath));
  args.insertOrAssign(F::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(k_ImageGeomPath));
  args.insertOrAssign(F::k_InputMaskPath_Key, std::make_any<DataPath>(k_MaskPath));
  args.insertOrAssign(F::k_InterpolateArrays_Key, std::make_any<std::vector<DataPath>>(std::vector<DataPath>{k_FaceAreasPath}));
  args.insertOrAssign(F::k_CopyArrays_Key, std::make_any<std::vector<DataPath>>(std::vector<DataPath>{}));

  args.insertOrAssign(F::k_FindLength_Key, std::make_any<bool>(findLength));
  args.insertOrAssign(F::k_FindMin_Key, std::make_any<bool>(findMin));
  args.insertOrAssign(F::k_FindMax_Key, std::make_any<bool>(findMax));
  args.insertOrAssign(F::k_FindMean_Key, std::make_any<bool>(findMean));
  args.insertOrAssign(F::k_FindStdDeviation_Key, std::make_any<bool>(findStdDev));
  args.insertOrAssign(F::k_FindSummation_Key, std::make_any<bool>(findSum));

  args.insertOrAssign(F::k_LengthSuffix_Key, std::make_any<std::string>("_Length"));
  args.insertOrAssign(F::k_MinSuffix_Key, std::make_any<std::string>("_Minimum"));
  args.insertOrAssign(F::k_MaxSuffix_Key, std::make_any<std::string>("_Maximum"));
  args.insertOrAssign(F::k_MeanSuffix_Key, std::make_any<std::string>("_Mean"));
  args.insertOrAssign(F::k_StdDeviationSuffix_Key, std::make_any<std::string>("_StdDeviation"));
  args.insertOrAssign(F::k_SummationSuffix_Key, std::make_any<std::string>("_Summation"));

  return args;
}
} // namespace

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Uniform No Spreading With Statistics", "[SimplnxCore][InterpolatePointCloudToRegularGridFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);

  // 5 vertices: 2 map to voxel 0, 1 each to voxels 5, 10, 15
  // ImageGeom: 4x4x1 (16 voxels), kernel < spacing means no spreading
  std::vector<uint64> voxelIndices = {0, 0, 5, 10, 15};
  std::vector<float64> faceAreas = {10.0, 20.0, 30.0, 40.0, 50.0};

  DataStructure dataStructure = CreateTestDataStructure(voxelIndices, faceAreas);

  InterpolatePointCloudToRegularGridFilter filter;
  Arguments args = GetBaseArgs(false, InterpolatePointCloudToRegularGrid::k_Uniform, {0.5f, 0.5f, 0.5f}, true, true, true, true, true, true);

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  unit_test::AlgorithmTestScope algorithmTestScope(scenario);
  auto executeResult = algorithmTestScope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  // Interpolated FaceAreas (weighted average, float64)
  auto& interpFA = dataStructure.getDataRefAs<Float64ArrayType>(k_InterpGroupPath.createChildPath("FaceAreas"));
  REQUIRE(interpFA[0] == Approx(15.0));  // (10+20)/2
  REQUIRE(interpFA[5] == Approx(30.0));  // 30/1
  REQUIRE(interpFA[10] == Approx(40.0)); // 40/1
  REQUIRE(interpFA[15] == Approx(50.0)); // 50/1
  REQUIRE(interpFA[1] == Approx(0.0));   // no contribution

  // Length (uint64)
  auto& length = dataStructure.getDataRefAs<UInt64ArrayType>(k_InterpGroupPath.createChildPath("FaceAreas_Length"));
  REQUIRE(length[0] == 2);
  REQUIRE(length[5] == 1);
  REQUIRE(length[10] == 1);
  REQUIRE(length[15] == 1);
  REQUIRE(length[1] == 0);

  // Minimum (float32)
  auto& minArr = dataStructure.getDataRefAs<Float32ArrayType>(k_InterpGroupPath.createChildPath("FaceAreas_Minimum"));
  REQUIRE(minArr[0] == Approx(10.0f));
  REQUIRE(minArr[5] == Approx(30.0f));

  // Maximum (float32)
  auto& maxArr = dataStructure.getDataRefAs<Float32ArrayType>(k_InterpGroupPath.createChildPath("FaceAreas_Maximum"));
  REQUIRE(maxArr[0] == Approx(20.0f));
  REQUIRE(maxArr[5] == Approx(30.0f));

  // Mean (float32)
  auto& meanArr = dataStructure.getDataRefAs<Float32ArrayType>(k_InterpGroupPath.createChildPath("FaceAreas_Mean"));
  REQUIRE(meanArr[0] == Approx(15.0f));
  REQUIRE(meanArr[5] == Approx(30.0f));

  // Standard Deviation (float32) - population stddev via Welford
  auto& stdArr = dataStructure.getDataRefAs<Float32ArrayType>(k_InterpGroupPath.createChildPath("FaceAreas_StdDeviation"));
  REQUIRE(stdArr[0] == Approx(5.0f)); // sqrt(((10-15)^2 + (20-15)^2)/2) = 5
  REQUIRE(stdArr[5] == Approx(0.0f)); // single value

  // Summation (float32)
  auto& sumArr = dataStructure.getDataRefAs<Float32ArrayType>(k_InterpGroupPath.createChildPath("FaceAreas_Summation"));
  REQUIRE(sumArr[0] == Approx(30.0f));  // 10+20
  REQUIRE(sumArr[5] == Approx(30.0f));  // 30
  REQUIRE(sumArr[10] == Approx(40.0f)); // 40
}

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Uniform With Kernel Spreading", "[SimplnxCore][InterpolatePointCloudToRegularGridFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);

  // 1 vertex at voxel 5 (x=1,y=1,z=0) in a 4x4x1 grid
  // Kernel size 2.0, spacing 1.0 -> kernelNumVoxels = (1,1,1) -> 3x3x1 effective kernel
  // With Uniform kernel, all weights = 1.0
  // Vertex affects voxels: (0,0,0)=0, (1,0,0)=1, (2,0,0)=2,
  //                        (0,1,0)=4, (1,1,0)=5, (2,1,0)=6,
  //                        (0,2,0)=8, (1,2,0)=9, (2,2,0)=10
  std::vector<uint64> voxelIndices = {5};
  std::vector<float64> faceAreas = {10.0};

  DataStructure dataStructure = CreateTestDataStructure(voxelIndices, faceAreas);

  InterpolatePointCloudToRegularGridFilter filter;
  Arguments args = GetBaseArgs(false, InterpolatePointCloudToRegularGrid::k_Uniform, {2.0f, 2.0f, 2.0f}, true);

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  unit_test::AlgorithmTestScope algorithmTestScope(scenario);
  auto executeResult = algorithmTestScope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  auto& interpFA = dataStructure.getDataRefAs<Float64ArrayType>(k_InterpGroupPath.createChildPath("FaceAreas"));
  auto& length = dataStructure.getDataRefAs<UInt64ArrayType>(k_InterpGroupPath.createChildPath("FaceAreas_Length"));

  // All 9 affected voxels should have interp = 10.0 and length = 1
  std::vector<usize> affectedVoxels = {0, 1, 2, 4, 5, 6, 8, 9, 10};
  for(usize v : affectedVoxels)
  {
    REQUIRE(interpFA[v] == Approx(10.0));
    REQUIRE(length[v] == 1);
  }

  // Unaffected voxels should be 0
  std::vector<usize> unaffectedVoxels = {3, 7, 11, 12, 13, 14, 15};
  for(usize v : unaffectedVoxels)
  {
    REQUIRE(interpFA[v] == Approx(0.0));
    REQUIRE(length[v] == 0);
  }
}

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Gaussian With Kernel Spreading", "[SimplnxCore][InterpolatePointCloudToRegularGridFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);

  // 2 vertices: voxel 5 (x=1,y=1,z=0) FaceArea=10.0, voxel 6 (x=2,y=1,z=0) FaceArea=20.0
  // Kernel size 2.0, spacing 1.0 -> 3x3x1 Gaussian kernel, sigmas=(1,1,1)
  std::vector<uint64> voxelIndices = {5, 6};
  std::vector<float64> faceAreas = {10.0, 20.0};

  DataStructure dataStructure = CreateTestDataStructure(voxelIndices, faceAreas);

  InterpolatePointCloudToRegularGridFilter filter;
  Arguments args = GetBaseArgs(false, InterpolatePointCloudToRegularGrid::k_Gaussian, {2.0f, 2.0f, 2.0f});

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  unit_test::AlgorithmTestScope algorithmTestScope(scenario);
  auto executeResult = algorithmTestScope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  auto& interpFA = dataStructure.getDataRefAs<Float64ArrayType>(k_InterpGroupPath.createChildPath("FaceAreas"));

  // Voxel 5 (x=1,y=1): vertex0 at dx=0 w=1.0, vertex1 at dx=1 w=exp(-0.5)
  float64 wCenter = 1.0;
  float64 wAdj = std::exp(-0.5);
  float64 expected5 = (wCenter * 10.0 + wAdj * 20.0) / (wCenter + wAdj);
  REQUIRE(interpFA[5] == Approx(expected5).epsilon(1e-6));

  // Voxel 6 (x=2,y=1): vertex0 at dx=-1 w=exp(-0.5), vertex1 at dx=0 w=1.0
  float64 expected6 = (wAdj * 10.0 + wCenter * 20.0) / (wAdj + wCenter);
  REQUIRE(interpFA[6] == Approx(expected6).epsilon(1e-6));

  // Voxel 5 should be < 15 (weighted toward 10.0 since vertex 0 is at center)
  // Voxel 6 should be > 15 (weighted toward 20.0 since vertex 1 is at center)
  REQUIRE(interpFA[5] < 15.0);
  REQUIRE(interpFA[6] > 15.0);
}

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Masked Vertices", "[SimplnxCore][InterpolatePointCloudToRegularGridFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);

  // 5 vertices, mask out vertex 1 (second vertex at voxel 0 with FaceArea=20.0)
  std::vector<uint64> voxelIndices = {0, 0, 5, 10, 15};
  std::vector<float64> faceAreas = {10.0, 20.0, 30.0, 40.0, 50.0};

  DataStructure dataStructure = CreateTestDataStructure(voxelIndices, faceAreas, false, 1);

  InterpolatePointCloudToRegularGridFilter filter;
  Arguments args = GetBaseArgs(true, InterpolatePointCloudToRegularGrid::k_Uniform, {0.5f, 0.5f, 0.5f}, true);

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  unit_test::AlgorithmTestScope algorithmTestScope(scenario);
  auto executeResult = algorithmTestScope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  auto& interpFA = dataStructure.getDataRefAs<Float64ArrayType>(k_InterpGroupPath.createChildPath("FaceAreas"));
  auto& length = dataStructure.getDataRefAs<UInt64ArrayType>(k_InterpGroupPath.createChildPath("FaceAreas_Length"));

  // Voxel 0: only vertex 0 (vertex 1 masked out)
  REQUIRE(interpFA[0] == Approx(10.0));
  REQUIRE(length[0] == 1);

  // Others unchanged
  REQUIRE(interpFA[5] == Approx(30.0));
  REQUIRE(interpFA[10] == Approx(40.0));
  REQUIRE(interpFA[15] == Approx(50.0));
}

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Non-Float64 Interpolated Arrays Output Float64", "[SimplnxCore][InterpolatePointCloudToRegularGridFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  DataStructure dataStructure = CreateTestDataStructure({0, 0, 5}, {10.0, 20.0, 30.0});
  auto* vertexDataPtr = dataStructure.getDataAs<AttributeMatrix>(k_VertexDataPath);
  REQUIRE(vertexDataPtr != nullptr);

  auto* float32ArrayPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "F32", {3}, {1}, vertexDataPtr->getId());
  REQUIRE(float32ArrayPtr != nullptr);
  (*float32ArrayPtr)[0] = 1.0f;
  (*float32ArrayPtr)[1] = 2.0f;
  (*float32ArrayPtr)[2] = 4.0f;

  auto* int32ArrayPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "I32", {3}, {1}, vertexDataPtr->getId());
  REQUIRE(int32ArrayPtr != nullptr);
  (*int32ArrayPtr)[0] = 1;
  (*int32ArrayPtr)[1] = 2;
  (*int32ArrayPtr)[2] = 4;

  InterpolatePointCloudToRegularGridFilter filter;
  Arguments args = GetBaseArgs(false, InterpolatePointCloudToRegularGrid::k_Uniform, {0.5f, 0.5f, 0.5f}, true);
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_InterpolateArrays_Key,
                      std::make_any<std::vector<DataPath>>(std::vector<DataPath>{k_VertexDataPath.createChildPath("F32"), k_VertexDataPath.createChildPath("I32")}));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  for(const auto* arrayNamePtr : {"F32", "I32"})
  {
    CAPTURE(arrayNamePtr);
    const auto* outputArrayPtr = dataStructure.getDataAs<Float64ArrayType>(k_InterpGroupPath.createChildPath(arrayNamePtr));
    REQUIRE(outputArrayPtr != nullptr);

    // With no kernel spreading, voxel 0 receives (1 + 2) / 2, voxel 5 receives 4, and voxel 1 receives no contributions.
    REQUIRE((*outputArrayPtr)[0] == Approx(1.5));
    REQUIRE((*outputArrayPtr)[5] == Approx(4.0));
    REQUIRE((*outputArrayPtr)[1] == Approx(0.0));
  }
}

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Boolean Interpolate Array Is Rejected", "[SimplnxCore][InterpolatePointCloudToRegularGridFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure = CreateTestDataStructure({0, 5}, {10.0, 20.0});
  InterpolatePointCloudToRegularGridFilter filter;
  Arguments args = GetBaseArgs(false, InterpolatePointCloudToRegularGrid::k_Uniform, {0.5f, 0.5f, 0.5f});
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_InterpolateArrays_Key, std::make_any<std::vector<DataPath>>(std::vector<DataPath>{k_MaskPath}));
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_CopyArrays_Key, std::make_any<std::vector<DataPath>>(std::vector<DataPath>{}));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)
  REQUIRE(preflightResult.output_actions.errors()[0].code == -205);
  REQUIRE(preflightResult.output_actions.errors()[0].message.find("for interpolation") != std::string::npos);
}

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Boolean Copy Array Is Rejected", "[SimplnxCore][InterpolatePointCloudToRegularGridFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure = CreateTestDataStructure({0, 5}, {10.0, 20.0});
  InterpolatePointCloudToRegularGridFilter filter;
  Arguments args = GetBaseArgs(false, InterpolatePointCloudToRegularGrid::k_Uniform, {0.5f, 0.5f, 0.5f});
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_CopyArrays_Key, std::make_any<std::vector<DataPath>>(std::vector<DataPath>{k_MaskPath}));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)
  REQUIRE(preflightResult.output_actions.errors()[0].code == -205);
  REQUIRE(preflightResult.output_actions.errors()[0].message.find("for copying") != std::string::npos);
}

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Invalid Filter Execution", "[SimplnxCore][InterpolatePointCloudToRegularGridFilter]")
{
  unit_test::LoadPlugins();

  std::vector<uint64> voxelIndices = {0, 5};
  std::vector<float64> faceAreas = {10.0, 20.0};
  DataStructure dataStructure = CreateTestDataStructure(voxelIndices, faceAreas);

  InterpolatePointCloudToRegularGridFilter filter;

  SECTION("Invalid Kernel Size")
  {
    Arguments args = GetBaseArgs(false, InterpolatePointCloudToRegularGrid::k_Gaussian, {-1.0f, 1.0f, 1.0f});
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)
  }
  SECTION("Invalid Gaussian Sigma")
  {
    Arguments args = GetBaseArgs(false, InterpolatePointCloudToRegularGrid::k_Gaussian, {1.0f, 1.0f, 1.0f});
    args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_GaussianSigmas_Key, std::make_any<std::vector<float32>>(std::vector<float32>{0.0f, 0.0f, 0.0f}));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)
  }
}

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: SIMPL Backwards Compatibility", "[SimplnxCore][InterpolatePointCloudToRegularGridFilter][BackwardsCompatibility]")
{
  auto app = Application::GetOrCreateInstance();
  unit_test::LoadPlugins();
  auto* filterListPtr = app->getFilterList();

  const fs::path conversionDir = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion";

  const std::vector<std::pair<std::string, fs::path>> fixtures = {
      {"SIMPL 6.5 (UUID)", conversionDir / "6_5" / "InterpolatePointCloudToRegularGridFilter.json"},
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
      REQUIRE(filterPtr->uuid() == FilterTraits<InterpolatePointCloudToRegularGridFilter>::uuid);

      CHECK(pipelineFilterPtr->getComments().empty());

      const Arguments args = pipelineFilterPtr->getArguments();
      CHECK(args.value<bool>(InterpolatePointCloudToRegularGridFilter::k_UseMask_Key) == true);
      CHECK(args.value<ChoicesParameter::ValueType>(InterpolatePointCloudToRegularGridFilter::k_InterpolationTechnique_Key) == 0);
      CHECK(args.value<DataPath>(InterpolatePointCloudToRegularGridFilter::k_SelectedImageGeometryPath_Key) == DataPath({"DataContainer"}));
      CHECK(args.value<DataPath>(InterpolatePointCloudToRegularGridFilter::k_SelectedVertexGeometryPath_Key) == DataPath({"VertexDataContainer"}));
      CHECK(args.value<DataPath>(InterpolatePointCloudToRegularGridFilter::k_InputMaskPath_Key) == DataPath({"DataContainer", "CellData", "Mask"}));
      // Complex type (MultiDataArraySelectionFilterParameterConverter) - verified by successful pipeline loading
    }
  }
}

namespace
{
void CreateSamplingVertices(DataStructure& ds)
{
  auto result = CreateVertexGeometryAction(DataPath({"Points"}), 2, "Vertex Data", "Vertices").apply(ds, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE_NOTHROW(ds.getDataRefAs<VertexGeom>(DataPath({"Points"})));
  auto& vertices = ds.getDataRefAs<VertexGeom>(DataPath({"Points"})).getVerticesRef();
  const std::array<float32, 6> coords = {0, 0, 0, 2, 0, 0};
  auto write = vertices.getDataStoreRef().copyFromBuffer(0, nonstd::span<const float32>(coords));
  SIMPLNX_RESULT_REQUIRE_VALID(write);
}
} // namespace

namespace
{
void CreateSamplingImage(DataStructure& ds)
{
  auto result = CreateImageGeometryAction(DataPath({"Image"}), {2, 1, 1}, {0, 0, 0}, {1, 1, 1}, "Cell Data").apply(ds, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  auto array = CreateArrayAction(DataType::int32, {1, 1, 2}, {1}, DataPath({"Image", "Cell Data", "Marker"})).apply(ds, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(array);
  REQUIRE_NOTHROW(ds.getDataRefAs<Int32ArrayType>(DataPath({"Image", "Cell Data", "Marker"})));
  auto& values = ds.getDataRefAs<Int32ArrayType>(DataPath({"Image", "Cell Data", "Marker"}));
  values[0] = 7;
  values[1] = 9;
}
} // namespace

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Spatial parameter domains", "[SimplnxCore][InterpolatePointCloudToRegularGridFilter][SpatialParameterDomains]")
{
  using Filter = InterpolatePointCloudToRegularGridFilter;
  auto dataStructure = CreateTestDataStructure({0}, {7.0});
  Filter filter;
  auto args = GetBaseArgs(false, InterpolatePointCloudToRegularGrid::k_Gaussian, {0.0f, 0.0f, 0.0f});

  SECTION("Reject invalid Gaussian sigmas on each axis")
  {
    const auto axis = GENERATE(0, 1, 2);
    const auto [value, expectedCode] = GENERATE(table<float32, int32>({{std::nextafter(0.001f, 0.0f), k_NumberBelowLowerBound},
                                                                       {std::nextafter(1000.0f, std::numeric_limits<float32>::infinity()), k_NumberAboveUpperBound},
                                                                       {std::numeric_limits<float32>::quiet_NaN(), k_NumberNotFinite},
                                                                       {std::numeric_limits<float32>::infinity(), k_NumberNotFinite}}));
    const char elementName = "xyz"[axis];
    DYNAMIC_SECTION("Gaussian Sigmas (" << elementName << ") = " << fmt::format("{}", value))
    {
      std::vector<float32> sigmas = {1.0f, 1.0f, 1.0f};
      sigmas[axis] = value;
      args.insertOrAssign(Filter::k_GaussianSigmas_Key, sigmas);

      auto result = filter.preflight(dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
      REQUIRE(result.output_actions.errors().size() == 1);
      const auto& error = result.output_actions.errors().front();
      CHECK(error.code == expectedCode);
      CHECK(error.message.find(fmt::format("Gaussian Sigmas ({})", elementName)) != std::string::npos);
      CHECK(error.message.find(fmt::format("The value is {}.", value)) != std::string::npos);
    }
  }

  SECTION("Accept both endpoints for all Gaussian sigmas")
  {
    const auto endpoint = GENERATE(0.001f, 1000.0f);
    CAPTURE(endpoint);
    args.insertOrAssign(Filter::k_GaussianSigmas_Key, std::vector<float32>(3, endpoint));

    auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }

  SECTION("Accept the default Gaussian sigmas")
  {
    const auto sigmas = filter.getDefaultArguments().value<std::vector<float32>>(Filter::k_GaussianSigmas_Key);
    CHECK(sigmas == std::vector<float32>{1.0f, 1.0f, 1.0f});
    args.insertOrAssign(Filter::k_GaussianSigmas_Key, sigmas);

    auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }

  SECTION("Ignore out-of-range Gaussian sigmas for uniform interpolation")
  {
    args.insertOrAssign(Filter::k_InterpolationTechnique_Key, InterpolatePointCloudToRegularGrid::k_Uniform);
    args.insertOrAssign(Filter::k_GaussianSigmas_Key, std::vector<float32>{std::nextafter(0.001f, 0.0f), std::nextafter(1000.0f, std::numeric_limits<float32>::infinity()), 1.0f});

    auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
}

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Gaussian controls", "[SimplnxCore][InterpolatePointCloudToRegularGridFilter][SpatialSamplingControls]")
{
  using Filter = InterpolatePointCloudToRegularGridFilter;
  auto dataStructure = CreateTestDataStructure({0}, {7.0});
  Filter filter;
  auto args = GetBaseArgs(false, InterpolatePointCloudToRegularGrid::k_Gaussian, {0.0f, 0.0f, 0.0f});

  SECTION("Reject zero sigma")
  {
    args.insertOrAssign(Filter::k_GaussianSigmas_Key, std::vector<float32>{0.0f, 1.0f, 1.0f});
    auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    CHECK(result.output_actions.errors().front().code == k_NumberBelowLowerBound);
  }
  SECTION("Require three Gaussian sigmas")
  {
    args.insertOrAssign(Filter::k_GaussianSigmas_Key, std::vector<float32>{1.0f, 1.0f});
    auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    CHECK(result.output_actions.errors().front().code == -1);
    CHECK(filter.parameters().at(Filter::k_GaussianSigmas_Key)->humanName() == "Gaussian Sigmas");
    CHECK(result.output_actions.errors().front().message == "VectorParameter requires size 3. Received size 2.");
  }
}

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Gaussian and uniform execution", "[SimplnxCore][InterpolatePointCloudToRegularGridFilter][SpatialSamplingControls]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);

  DataStructure ds;
  CreateSamplingVertices(ds);
  CreateSamplingImage(ds);
  REQUIRE_NOTHROW(ds.getDataRefAs<VertexGeom>(DataPath({"Points"})));
  auto resize = ds.getDataRefAs<VertexGeom>(DataPath({"Points"})).getVertexAttributeMatrixRef().resizeTuples({1});
  SIMPLNX_RESULT_REQUIRE_VALID(resize);
  auto scalar = CreateArrayAction(DataType::float32, {1}, {1}, DataPath({"Points", "Vertex Data", "Value"})).apply(ds, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(scalar);
  auto vertexResize = ds.getDataRefAs<VertexGeom>(DataPath({"Points"})).getVerticesRef().resizeTuples({1});
  SIMPLNX_RESULT_REQUIRE_VALID(vertexResize);
  auto& coords = ds.getDataRefAs<VertexGeom>(DataPath({"Points"})).getVerticesRef();
  coords[0] = 0.5F;
  coords[1] = 0.5F;
  coords[2] = 0.5F;
  REQUIRE_NOTHROW(ds.getDataRefAs<ImageGeom>(DataPath({"Image"})));
  auto& image = ds.getDataRefAs<ImageGeom>(DataPath({"Image"}));
  image.setDimensions({1, 1, 1});
  auto imageResize = image.getCellDataRef().resizeTuples({1, 1, 1});
  SIMPLNX_RESULT_REQUIRE_VALID(imageResize);
  InterpolatePointCloudToRegularGridFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_SelectedVertexGeometryPath_Key, DataPath({"Points"}));
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_SelectedImageGeometryPath_Key, DataPath({"Image"}));
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_InterpolationTechnique_Key, uint64{1});
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_KernelSize_Key, std::vector<float32>{0, 0, 0});
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_UseMask_Key, false);
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_InterpolateArrays_Key, std::vector<DataPath>{DataPath({"Points", "Vertex Data", "Value"})});
  const auto row = GENERATE(3, 4);
  CAPTURE(row);
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_FindLength_Key, false);
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_FindMin_Key, false);
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_FindMax_Key, false);
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_FindMean_Key, true);
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_FindStdDeviation_Key, false);
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_FindSummation_Key, false);
  REQUIRE_NOTHROW(ds.getDataRefAs<Float32ArrayType>(DataPath({"Points", "Vertex Data", "Value"})));
  ds.getDataRefAs<Float32ArrayType>(DataPath({"Points", "Vertex Data", "Value"}))[0] = 7;
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_GaussianSigmas_Key, row == 0 ? std::vector<float32>{0, 1, 1} :
                                                                                      row == 1 ? std::vector<float32>{1, 1} :
                                                                                      row == 2 ? std::vector<float32>{std::ldexp(1.0F, -70), 1, 1} :
                                                                                      row == 3 ? std::vector<float32>{} :
                                                                                                 std::vector<float32>{1, 2, 3});
  if(row == 3)
  {
    args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_InterpolationTechnique_Key, uint64{0});
  }
  auto result = scope.executeFilter(filter, ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE_NOTHROW(ds.getDataRefAs<Float64ArrayType>(DataPath({"Image", "Cell Data", "Value"})));
  CHECK(ds.getDataRefAs<Float64ArrayType>(DataPath({"Image", "Cell Data", "Value"}))[0] == 7);
  REQUIRE_NOTHROW(ds.getDataRefAs<Float32ArrayType>(DataPath({"Image", "Cell Data", "Value_Mean"})));
  CHECK(ds.getDataRefAs<Float32ArrayType>(DataPath({"Image", "Cell Data", "Value_Mean"}))[0] == 7);
  unit_test::CheckArraysInheritTupleDims(ds);
}

namespace
{
Arguments CreateCountInterpolationFixture(DataStructure& ds)
{
  CreateSamplingVertices(ds);
  CreateSamplingImage(ds);
  REQUIRE_NOTHROW(ds.getDataRefAs<VertexGeom>(DataPath({"Points"})));
  auto resize = ds.getDataRefAs<VertexGeom>(DataPath({"Points"})).getVertexAttributeMatrixRef().resizeTuples({1});
  SIMPLNX_RESULT_REQUIRE_VALID(resize);
  auto scalar = CreateArrayAction(DataType::float32, {1}, {1}, DataPath({"Points", "Vertex Data", "Value"})).apply(ds, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(scalar);
  auto vertexResize = ds.getDataRefAs<VertexGeom>(DataPath({"Points"})).getVerticesRef().resizeTuples({1});
  SIMPLNX_RESULT_REQUIRE_VALID(vertexResize);
  auto& coords = ds.getDataRefAs<VertexGeom>(DataPath({"Points"})).getVerticesRef();
  coords[0] = 0.5F;
  coords[1] = 0.5F;
  coords[2] = 0.5F;
  REQUIRE_NOTHROW(ds.getDataRefAs<ImageGeom>(DataPath({"Image"})));
  auto& image = ds.getDataRefAs<ImageGeom>(DataPath({"Image"}));
  image.setDimensions({1, 1, 1});
  auto imageResize = image.getCellDataRef().resizeTuples({1, 1, 1});
  SIMPLNX_RESULT_REQUIRE_VALID(imageResize);
  InterpolatePointCloudToRegularGridFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_SelectedVertexGeometryPath_Key, DataPath({"Points"}));
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_SelectedImageGeometryPath_Key, DataPath({"Image"}));
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_InterpolationTechnique_Key, uint64{1});
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_KernelSize_Key, std::vector<float32>{0, 0, 0});
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_UseMask_Key, false);
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_InterpolateArrays_Key, std::vector<DataPath>{DataPath({"Points", "Vertex Data", "Value"})});
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_InterpolationTechnique_Key, uint64{0});
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_GaussianSigmas_Key, std::vector<float32>{1, 1, 1});
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_FindLength_Key, false);
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_FindMin_Key, false);
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_FindMax_Key, false);
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_FindMean_Key, true);
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_FindStdDeviation_Key, false);
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_FindSummation_Key, false);
  REQUIRE_NOTHROW(ds.getDataRefAs<Float32ArrayType>(DataPath({"Points", "Vertex Data", "Value"})));
  ds.getDataRefAs<Float32ArrayType>(DataPath({"Points", "Vertex Data", "Value"}))[0] = 7;
  return args;
}
} // namespace

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Finite physical kernel domain", "[SimplnxCore][InterpolatePointCloudToRegularGridFilter][CountParameterDomains]")
{

  DataStructure ds;
  auto args = CreateCountInterpolationFixture(ds);
  InterpolatePointCloudToRegularGridFilter filter;
  const auto value = GENERATE(std::numeric_limits<float32>::quiet_NaN(), std::numeric_limits<float32>::infinity(), -std::numeric_limits<float32>::infinity());
  CAPTURE(value);
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_KernelSize_Key, std::vector<float32>{value, 0, 0});
  const int32 expectedCode = k_NumberNotFinite;

  auto result = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  CHECK(result.output_actions.errors()[0].code == expectedCode);
  CHECK(result.output_actions.errors()[0].message.find("Kernel Size (x)") != std::string::npos);
  CHECK(result.output_actions.errors()[0].message.find(fmt::format("{}", value)) != std::string::npos);
}

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Kernel layout arithmetic", "[SimplnxCore][GeometryCountControls]")
{
  DataStructure ds;
  auto* image = ImageGeom::Create(ds, "Image");
  REQUIRE(image != nullptr);
  image->setDimensions({1, 1, 1});
  REQUIRE(image->setOrigin({0, 0, 0}).valid());
  REQUIRE(image->setSpacing({1, 1, 1}).valid());
  InterpolatePointCloudToRegularGridInputValues input{};
  input.image_geom_path = DataPath({"Image"});
  int32 expectedCode = 0;
  SizeVec3Type expectedDimensions = {1, 1, 1};
  usize expectedCount = 1;
  std::string context;
  SECTION("Radius bound")
  {
    input.kernel_size = {1e20F, 0, 0};
    expectedCode = -86165;
    context = "radius";
  }
  SECTION("Invalid geometry spacing")
  {
    REQUIRE(image->setSpacing({0, 1, 1}).invalid());
    input.kernel_size = {1, 1, 1};
    expectedCode = -86224;
    context = "invalid spacing";
  }
  SECTION("Infinite spacing")
  {
    const auto spacing = GENERATE(std::numeric_limits<float32>::infinity(), -std::numeric_limits<float32>::infinity());
    REQUIRE(image->setSpacing({spacing, 1, 1}).valid());
    input.kernel_size = {1, 0, 0};
  }
  SECTION("NaN radius")
  {
    REQUIRE(image->setSpacing({std::numeric_limits<float32>::quiet_NaN(), 1, 1}).invalid());
    input.kernel_size = {1, 0, 0};
    expectedCode = -86165;
    context = "radius";
  }
  SECTION("Product overflow")
  {
    input.kernel_size = std::vector<float32>(3, std::ldexp(1.0F, 22));
    expectedCode = -86166;
    context = "too many kernel cells";
  }
  SECTION("Byte overflow")
  {
    input.kernel_size = {std::ldexp(1.0F, 31), std::ldexp(1.0F, 31), 0};
    expectedCode = -86167;
    context = "too much memory";
  }
  SECTION("Valid large layout")
  {
    input.kernel_size = {std::ldexp(1.0F, 22), 0, 0};
    expectedDimensions = {4194305, 1, 1};
    expectedCount = 4194305;
  }
  SECTION("Fraction below spacing")
  {
    REQUIRE(image->setSpacing({1, 2, 3}).valid());
    input.kernel_size = {0.5F, 1, 1.5F};
  }
  SECTION("Fraction above spacing")
  {
    REQUIRE(image->setSpacing({1, 2, 3}).valid());
    input.kernel_size = {1.5F, 2.5F, 3.5F};
    expectedDimensions = {3, 3, 3};
    expectedCount = 27;
  }
  SECTION("Equality boundary")
  {
    REQUIRE(image->setSpacing({1, 2, 3}).valid());
    input.kernel_size = {1, 2, 3};
    expectedDimensions = {3, 3, 3};
    expectedCount = 27;
  }
  auto result = InterpolatePointCloudToRegularGrid::ComputeKernelLayout(*image, input);
  if(expectedCode == 0)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    CHECK(result.warnings().empty());
    CHECK(result.value().dimensions == expectedDimensions);
    CHECK(result.value().element_count == expectedCount);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors()[0].code == expectedCode);
    CHECK(result.errors()[0].message.find(context) != std::string::npos);
  }
}

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Kernel execution representation", "[SimplnxCore][GeometryCountControls]")
{
  const auto row = GENERATE(0, 1, 2);
  CAPTURE(row);
  DataStructure ds;
  auto args = CreateCountInterpolationFixture(ds);
  InterpolatePointCloudToRegularGridFilter filter;
  const auto extent = row == 0 ? std::vector<float32>{1e20F, 0, 0} : row == 1 ? std::vector<float32>(3, std::ldexp(1.0F, 22)) : std::vector<float32>{std::ldexp(1.0F, 31), std::ldexp(1.0F, 31), 0};
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_KernelSize_Key, extent);
  DataStructure preflightDs = ds;
  auto preflight = filter.preflight(preflightDs, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  REQUIRE(preflight.output_actions.warnings().size() == 1);
  CHECK(preflight.output_actions.warnings()[0].code == -86168 - row);
  auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().size() == 1);
  CHECK(result.result.errors()[0].code == -86165 - row);
}

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Invalid spacing warning", "[SimplnxCore][GeometryCountControls]")
{
  DataStructure ds;
  auto args = CreateCountInterpolationFixture(ds);
  const DataPath imagePath({"Image"});
  REQUIRE_NOTHROW(ds.getDataRefAs<ImageGeom>(imagePath));
  const bool nanSpacing = GENERATE(false, true);
  REQUIRE(ds.getDataRefAs<ImageGeom>(imagePath).setSpacing({nanSpacing ? std::numeric_limits<float32>::quiet_NaN() : 0.0F, 1, 1}).invalid());

  const InterpolatePointCloudToRegularGridFilter filter;
  const auto preflight = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  REQUIRE(preflight.output_actions.warnings().size() == 1);
  CHECK(preflight.output_actions.warnings()[0].code == (nanSpacing ? -86168 : -86244));
  CHECK(preflight.output_actions.warnings()[0].message.find(nanSpacing ? "radius" : "invalid spacing") != std::string::npos);

  const auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().size() == 1);
  CHECK(result.result.errors()[0].code == (nanSpacing ? -86165 : -86224));
}

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Kernel container boundary", "[SimplnxCore][GeometryCountControls]")
{
  const usize count = (usize{1} << 61) + 3 * (usize{1} << 30) + 1;
  const usize limit = std::vector<float32>{}.max_size();
  const bool mustReject = count > limit;
  DataStructure ds;
  auto* image = ImageGeom::Create(ds, "Image");
  REQUIRE(image != nullptr);
  image->setDimensions({1, 1, 1});
  REQUIRE(image->setOrigin({0, 0, 0}).valid());
  REQUIRE(image->setSpacing({1, 1, 1}).valid());
  InterpolatePointCloudToRegularGridInputValues input{};
  input.kernel_size = {std::ldexp(1.0F, 30), std::ldexp(1.0F, 31), 0};
  input.image_geom_path = DataPath({"Image"});
  auto result = InterpolatePointCloudToRegularGrid::ComputeKernelLayout(*image, input);
  if(mustReject)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    CHECK(result.errors()[0].code == -86226);
    CHECK(result.errors()[0].message.find("kernel cells") != std::string::npos);
    DataStructure executionDs;
    auto args = CreateCountInterpolationFixture(executionDs);
    args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_KernelSize_Key, input.kernel_size);
    InterpolatePointCloudToRegularGridFilter filter;
    auto preflight = filter.preflight(executionDs, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
    REQUIRE(preflight.output_actions.warnings().size() == 1);
    CHECK(preflight.output_actions.warnings()[0].code == -86246);
    auto executed = filter.execute(executionDs, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executed.result);
    CHECK(executed.result.errors()[0].code == -86226);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    CHECK(result.value().element_count == count);
    CHECK(result.value().dimensions == SizeVec3Type{(usize{1} << 30) + 1, (usize{1} << 31) + 1, 1});
    CHECK(count <= std::numeric_limits<usize>::max() / sizeof(float32));
  }
}

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Kernel offset squares", "[SimplnxCore][GeometryCountControls]")
{
  const int64 large = int64{1} << 32;
  CHECK(InterpolatePointCloudToRegularGrid::ComputeSquaredKernelOffset(large) == std::ldexp(1.0F, 64));
  CHECK(InterpolatePointCloudToRegularGrid::ComputeSquaredKernelOffset(-large) == std::ldexp(1.0F, 64));
  CHECK(InterpolatePointCloudToRegularGrid::ComputeSquaredKernelOffset(-3) == 9);
  const auto maximum = InterpolatePointCloudToRegularGrid::ComputeSquaredKernelOffset(std::numeric_limits<int64>::max());
  CHECK(std::isfinite(maximum));
  CHECK(maximum > 0);
  CHECK(maximum < std::numeric_limits<float32>::max());
}

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Kernel parameter boundaries", "[SimplnxCore][GeometryCountControls]")
{
  DataStructure ds;
  auto args = CreateCountInterpolationFixture(ds);
  InterpolatePointCloudToRegularGridFilter filter;
  const bool length = GENERATE(false, true);
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_KernelSize_Key, length ? std::vector<float32>{0, 0} : std::vector<float32>{-1, 0, 0});
  auto result = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  CHECK(result.output_actions.errors()[0].code == (length ? -1 : k_NumberBelowLowerBound));
  if(length)
  {
    CHECK(filter.parameters().at(InterpolatePointCloudToRegularGridFilter::k_KernelSize_Key)->humanName() == "Kernel Size");
    CHECK(result.output_actions.errors()[0].message == "VectorParameter requires size 3. Received size 2.");
  }
}

namespace
{
// The scope surrounds only the interpolation node, after a dispatched pipeline producer finishes.
class ScopedInterpolationFilter : public InterpolatePointCloudToRegularGridFilter
{
public:
  explicit ScopedInterpolationFilter(unit_test::AlgorithmTestScope& scope)
  : m_Scope(scope)
  {
  }
  ~ScopedInterpolationFilter() noexcept override = default;
  ScopedInterpolationFilter(const ScopedInterpolationFilter&) = delete;
  ScopedInterpolationFilter(ScopedInterpolationFilter&&) = delete;
  ScopedInterpolationFilter& operator=(const ScopedInterpolationFilter&) = delete;
  ScopedInterpolationFilter& operator=(ScopedInterpolationFilter&&) = delete;

protected:
  Result<> executeImpl(DataStructure& ds, const Arguments& args, const PipelineFilter* node, const MessageHandler& handler, const std::atomic_bool& cancel,
                       const ExecutionContext& context) const override
  {
    return m_Scope.execute([&] { return InterpolatePointCloudToRegularGridFilter::executeImpl(ds, args, node, handler, cancel, context); });
  }

private:
  unit_test::AlgorithmTestScope& m_Scope;
};
} // namespace

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Provisional kernel metadata", "[SimplnxCore][GeometryCountControls]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  const bool rotation = GENERATE(false, true);
  CAPTURE(scenario, rotation);
  for(const bool execute : {false, true})
  {
    DataStructure ds;
    auto args = CreateCountInterpolationFixture(ds);
    REQUIRE_NOTHROW(ds.getDataRefAs<ImageGeom>(DataPath({"Image"})));
    REQUIRE(ds.getDataRefAs<ImageGeom>(DataPath({"Image"})).setSpacing({1e-20F, 1, 1}).valid());
    args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_KernelSize_Key, std::vector<float32>{1, 0, 0});
    Pipeline pipeline;
    if(rotation)
    {
      REQUIRE_NOTHROW(ds.getDataRefAs<VertexGeom>(DataPath({"Points"})));
      auto& vertex = ds.getDataRefAs<VertexGeom>(DataPath({"Points"})).getVerticesRef();
      vertex[0] = -0.5F;
      vertex[1] = 5e-21F;
      vertex[2] = 0.5F;
      auto created = CreateArrayAction(DataType::float32, {1}, {16}, DataPath({"Matrix"})).apply(ds, IDataAction::Mode::Execute);
      SIMPLNX_RESULT_REQUIRE_VALID(created);
      REQUIRE_NOTHROW(ds.getDataRefAs<Float32ArrayType>(DataPath({"Matrix"})));
      auto& matrix = ds.getDataRefAs<Float32ArrayType>(DataPath({"Matrix"}));
      const std::array<float32, 16> values = {0, -1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
      for(usize index = 0; index < 16; ++index)
      {
        matrix[index] = values[index];
      }
      ApplyTransformationToGeometryFilter producer;
      auto first = producer.getDefaultArguments();
      first.insertOrAssign(ApplyTransformationToGeometryFilter::k_SelectedImageGeometryPath_Key, DataPath({"Image"}));
      first.insertOrAssign(ApplyTransformationToGeometryFilter::k_CellAttributeMatrixPath_Key, DataPath({"Image", "Cell Data"}));
      first.insertOrAssign(ApplyTransformationToGeometryFilter::k_TransformationType_Key, uint64{1});
      first.insertOrAssign(ApplyTransformationToGeometryFilter::k_InterpolationType_Key, uint64{0});
      first.insertOrAssign(ApplyTransformationToGeometryFilter::k_ComputedTransformationMatrix_Key, DataPath({"Matrix"}));
      REQUIRE(pipeline.push_back(std::make_unique<ApplyTransformationToGeometryFilter>(), first));
    }
    else
    {
      SetImageGeomOriginScalingFilter producer;
      auto first = producer.getDefaultArguments();
      first.insertOrAssign(SetImageGeomOriginScalingFilter::k_SelectedImageGeometryPath_Key, DataPath({"Image"}));
      first.insertOrAssign(SetImageGeomOriginScalingFilter::k_ChangeSpacing_Key, true);
      first.insertOrAssign(SetImageGeomOriginScalingFilter::k_Spacing_Key, std::vector<float32>{1, 1, 1});
      REQUIRE(pipeline.push_back(std::make_unique<SetImageGeomOriginScalingFilter>(), first));
    }
    REQUIRE(pipeline.push_back(std::make_unique<ScopedInterpolationFilter>(scope), args));
    if(!execute)
    {
      REQUIRE(pipeline.preflight(ds, false));
      if(rotation)
      {
        const auto* node = dynamic_cast<const PipelineFilter*>(pipeline.at(1));
        REQUIRE(node != nullptr);
        bool found = false;
        for(const auto& warning : node->getWarnings())
        {
          if(warning.code == -86168)
          {
            CHECK(warning.message.find("invalid radius") != std::string::npos);
            found = true;
          }
        }
        CHECK(found);
      }
    }
    else
    {
      REQUIRE(pipeline.execute(ds, false));
      REQUIRE_NOTHROW(ds.getDataRefAs<Float64ArrayType>(DataPath({"Image", "Cell Data", "Value"})));
      CHECK(ds.getDataRefAs<Float64ArrayType>(DataPath({"Image", "Cell Data", "Value"}))[0] == 7);
      REQUIRE_NOTHROW(ds.getDataRefAs<ImageGeom>(DataPath({"Image"})));
      InterpolatePointCloudToRegularGridInputValues input{};
      input.kernel_size = {1, 0, 0};
      input.image_geom_path = DataPath({"Image"});
      auto layout = InterpolatePointCloudToRegularGrid::ComputeKernelLayout(ds.getDataRefAs<ImageGeom>(DataPath({"Image"})), input);
      SIMPLNX_RESULT_REQUIRE_VALID(layout);
      CHECK(layout.value().dimensions == SizeVec3Type{3, 1, 1});
      unit_test::CheckArraysInheritTupleDims(ds);
    }
  }
}

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Zero physical kernel", "[SimplnxCore][GeometryCountControls]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  CAPTURE(scenario);
  DataStructure ds;
  auto args = CreateCountInterpolationFixture(ds);
  args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_KernelSize_Key, std::vector<float32>{0, 0, 0});
  InterpolatePointCloudToRegularGridFilter filter;
  auto result = scope.executeFilter(filter, ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE_NOTHROW(ds.getDataRefAs<Float64ArrayType>(DataPath({"Image", "Cell Data", "Value"})));
  CHECK(ds.getDataRefAs<Float64ArrayType>(DataPath({"Image", "Cell Data", "Value"}))[0] == 7);
  REQUIRE_NOTHROW(ds.getDataRefAs<Float32ArrayType>(DataPath({"Image", "Cell Data", "Value_Mean"})));
  CHECK(ds.getDataRefAs<Float32ArrayType>(DataPath({"Image", "Cell Data", "Value_Mean"}))[0] == 7);
  unit_test::CheckArraysInheritTupleDims(ds);
}

TEST_CASE("SimplnxCore::InterpolatePointCloudToRegularGridFilter: Checked vertex mapping", "[SimplnxCore][InterpolatePointCloudToRegularGridFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  CAPTURE(scenario);
  DataStructure ds;
  auto args = CreateCountInterpolationFixture(ds);
  const DataPath pointsPath({"Points"});
  const DataPath imagePath({"Image"});
  REQUIRE_NOTHROW(ds.getDataRefAs<VertexGeom>(pointsPath));
  REQUIRE_NOTHROW(ds.getDataRefAs<ImageGeom>(imagePath));
  auto& vertices = ds.getDataRefAs<VertexGeom>(pointsPath).getVerticesRef();
  auto& image = ds.getDataRefAs<ImageGeom>(imagePath);
  constexpr auto k_Nan = std::numeric_limits<float32>::quiet_NaN();
  constexpr auto k_Inf = std::numeric_limits<float32>::infinity();
  const auto executeAndCheck = [&](bool invalid, float32 expected = 0) {
    const InterpolatePointCloudToRegularGridFilter filter;
    const auto result = scope.executeFilter(filter, ds, args);
    if(invalid)
    {
      SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
      REQUIRE(result.result.errors().size() == 1);
      CHECK(result.result.errors()[0].code == -86251);
      CHECK(result.result.errors()[0].message.find("vertex 0") != std::string::npos);
    }
    else
    {
      SIMPLNX_RESULT_REQUIRE_VALID(result.result);
      const DataPath meanPath({"Image", "Cell Data", "Value_Mean"});
      REQUIRE_NOTHROW(ds.getDataRefAs<Float32ArrayType>(meanPath));
      CHECK(ds.getDataRefAs<Float32ArrayType>(meanPath)[0] == expected);
    }
  };
  SECTION("NaN origin")
  {
    REQUIRE(image.setOrigin({k_Nan, 0, 0}).invalid());
    executeAndCheck(true);
  }
  SECTION("NaN vertex")
  {
    vertices[0] = k_Nan;
    executeAndCheck(true);
  }
  SECTION("Infinite offset and spacing")
  {
    vertices[0] = k_Inf;
    REQUIRE(image.setSpacing({k_Inf, 1, 1}).invalid());
    executeAndCheck(true);
  }
  SECTION("Masked NaN vertex")
  {
    vertices[0] = k_Nan;
    const auto maskPath = pointsPath.createChildPath("Vertex Data").createChildPath("Mask");
    auto mask = CreateArrayAction(DataType::boolean, {1}, {1}, maskPath).apply(ds, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(mask);
    REQUIRE_NOTHROW(ds.getDataRefAs<BoolArrayType>(maskPath));
    ds.getDataRefAs<BoolArrayType>(maskPath)[0] = false;
    args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_UseMask_Key, true);
    args.insertOrAssign(InterpolatePointCloudToRegularGridFilter::k_InputMaskPath_Key, maskPath);
    executeAndCheck(false);
  }
  SECTION("Exterior on any axis")
  {
    const usize axis = GENERATE(usize{0}, usize{1}, usize{2});
    CAPTURE(axis);
    vertices[axis] = 2;
    vertices[(axis + 1) % 3] = k_Nan;
    executeAndCheck(false);
  }
  SECTION("Earlier axis at the upper boundary")
  {
    const usize axis = GENERATE(usize{0}, usize{1});
    CAPTURE(axis);
    vertices[axis] = 1;
    vertices[axis + 1] = k_Nan;
    executeAndCheck(false);
  }
  SECTION("Infinite spacing")
  {
    const auto spacing = GENERATE_COPY(k_Inf, -k_Inf);
    CAPTURE(spacing);
    REQUIRE(image.setSpacing({spacing, 1, 1}).valid());
    executeAndCheck(false, spacing > 0 ? 7 : 0);
  }
}
