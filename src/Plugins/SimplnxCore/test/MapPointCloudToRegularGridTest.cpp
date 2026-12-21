#include "SimplnxCore/Filters/MapPointCloudToRegularGridFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/Filter/Actions/CreateVertexGeometryAction.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/NumberBounds.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <string>

namespace fs = std::filesystem;
using namespace nx::core;
using namespace nx::core::constants;

namespace
{
const std::string k_Existing = "[Existing]";
const std::string k_Masked = "[Mask]";
const std::string k_Computed = "[Computed]";

const DataPath k_ExistingImageGeomPath({k_ImageGeometry.str() + " " + k_Existing});
const DataPath k_VertexGeometryPath({k_PointCloudContainerName});
const DataPath k_VertexDataPath = k_VertexGeometryPath.createChildPath(k_VertexData);
const DataPath k_MaskPath = k_VertexDataPath.createChildPath(k_Mask);

const DataPath k_ManualImageGeomPathExemplar({k_ImageGeometry});
const DataPath k_ManualMaskImageGeomPathExemplar({k_ImageGeometry.str() + " " + k_Masked});

const DataPath k_ManualImageGeomPathComputed({k_ImageGeometry.str() + " " + k_Computed});
const DataPath k_ManualMaskImageGeomPathComputed({k_ImageGeometry.str() + " " + k_Masked + " " + k_Computed});

const DataPath k_VoxelIndicesManualExemplar = k_VertexDataPath.createChildPath(k_VoxelIndices);
const DataPath k_VoxelIndicesManualMaskExemplar = k_VertexDataPath.createChildPath(k_VoxelIndices.str() + " " + k_Masked);
const DataPath k_VoxelIndicesExistingMaskExemplar = k_VertexDataPath.createChildPath(k_VoxelIndices.str() + " " + k_Existing);

const DataPath k_VoxelIndicesManualComputed = k_VertexDataPath.createChildPath(k_VoxelIndices.str() + " " + k_Computed);
const DataPath k_VoxelIndicesManualMaskComputed = k_VertexDataPath.createChildPath(k_VoxelIndices.str() + " " + k_Masked + " " + k_Computed);
const DataPath k_VoxelIndicesExistingMaskComputed = k_VertexDataPath.createChildPath(k_VoxelIndices.str() + " " + k_Existing + " " + k_Computed);
} // namespace

TEST_CASE("SimplnxCore::MapPointCloudToRegularGridFilter: Valid Filter Execution - Manual Geometry", "[MapPointCloudToRegularGridFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_map_point_cloud_to_regular_grid.tar.gz", "6_6_map_point_cloud_to_regular_grid");

  // Read Exemplar DREAM3D File Filter
  auto exemplarFilePath = fs::path(fmt::format("{}/6_6_map_point_cloud_to_regular_grid/6_6_map_point_cloud_to_regular_grid.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(exemplarFilePath);
  auto* vertexGeomPtr = dataStructure.getDataAs<VertexGeom>(k_VertexGeometryPath);
  REQUIRE(vertexGeomPtr != nullptr);
  vertexGeomPtr->setUnits(IGeometry::LengthUnit::Millimeter);

  MapPointCloudToRegularGridFilter filter;
  Arguments args;

  uint64 samplingGridType = 0;
  std::vector<int32> gridDimensions = {5, 5, 10};

  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_SamplingGridType_Key, std::make_any<uint64>(samplingGridType));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_GridDimensions_Key, std::make_any<std::vector<int32>>(gridDimensions));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_SelectedVertexGeometryPath_Key, std::make_any<DataPath>(k_VertexGeometryPath));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(k_ManualImageGeomPathComputed));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_UseMask_Key, std::make_any<bool>(false));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_VoxelIndicesName_Key, std::make_any<std::string>(k_VoxelIndicesManualComputed.getTargetName()));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_CellDataName_Key, std::make_any<std::string>(k_CellData));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  unit_test::CompareImageGeometry(dataStructure, k_ManualImageGeomPathExemplar, k_ManualImageGeomPathComputed);
  CHECK(unit_test::GetRequiredData<ImageGeom>(dataStructure, k_ManualImageGeomPathComputed).getUnits() == IGeometry::LengthUnit::Millimeter);
  unit_test::CompareArrays<uint64>(dataStructure, k_VoxelIndicesManualExemplar, k_VoxelIndicesManualComputed);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::MapPointCloudToRegularGridFilter: Valid Filter Execution - Manual Geometry with Mask", "[MapPointCloudToRegularGridFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_map_point_cloud_to_regular_grid.tar.gz", "6_6_map_point_cloud_to_regular_grid");

  // Read Exemplar DREAM3D File Filter
  auto exemplarFilePath = fs::path(fmt::format("{}/6_6_map_point_cloud_to_regular_grid/6_6_map_point_cloud_to_regular_grid.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(exemplarFilePath);

  MapPointCloudToRegularGridFilter filter;
  Arguments args;

  uint64 samplingGridType = 0;
  std::vector<int32> gridDimensions{11, 11, 26};

  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_SamplingGridType_Key, std::make_any<uint64>(samplingGridType));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_GridDimensions_Key, std::make_any<std::vector<int32>>(gridDimensions));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_SelectedVertexGeometryPath_Key, std::make_any<DataPath>(k_VertexGeometryPath));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(k_ManualMaskImageGeomPathComputed));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_UseMask_Key, std::make_any<bool>(true));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_InputMaskPath_Key, std::make_any<DataPath>(k_MaskPath));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_VoxelIndicesName_Key, std::make_any<std::string>(k_VoxelIndicesManualMaskComputed.getTargetName()));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_CellDataName_Key, std::make_any<std::string>(k_CellData));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  unit_test::CompareImageGeometry(dataStructure, k_ManualMaskImageGeomPathExemplar, k_ManualMaskImageGeomPathComputed);
  unit_test::CompareArrays<uint64>(dataStructure, k_VoxelIndicesManualMaskExemplar, k_VoxelIndicesManualMaskComputed);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::MapPointCloudToRegularGridFilter: Manual grid with default dimensions honors Bool and UInt8 masks", "[MapPointCloudToRegularGridFilter]")
{
  unit_test::LoadPlugins();

  const DataType maskType = GENERATE(DataType::boolean, DataType::uint8);
  DYNAMIC_SECTION(fmt::format("Mask type = {}", DataTypeToString(maskType)))
  {
    // The third point lies far outside the other two. The mask excludes it, so it must not enlarge the grid.
    DataStructure dataStructure;
    auto* vertexGeomPtr = VertexGeom::Create(dataStructure, "Points");
    REQUIRE(vertexGeomPtr != nullptr);
    auto* verticesPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "Vertices", {3}, {3}, vertexGeomPtr->getId());
    vertexGeomPtr->setVertices(*verticesPtr);
    vertexGeomPtr->setVertexCoordinate(0, {0.0F, 0.0F, 0.0F});
    vertexGeomPtr->setVertexCoordinate(1, {2.0F, 6.0F, 12.0F});
    vertexGeomPtr->setVertexCoordinate(2, {100.0F, 100.0F, 100.0F});
    auto* vertexDataPtr = AttributeMatrix::Create(dataStructure, "Vertex Data", {3}, vertexGeomPtr->getId());
    REQUIRE(vertexDataPtr != nullptr);
    vertexGeomPtr->setVertexAttributeMatrix(*vertexDataPtr);
    if(maskType == DataType::boolean)
    {
      auto* maskPtr = unit_test::CreateTestDataArray<bool>(dataStructure, "Mask", {3}, {1}, vertexDataPtr->getId());
      (*maskPtr)[0] = true;
      (*maskPtr)[1] = true;
      (*maskPtr)[2] = false;
    }
    else
    {
      auto* maskPtr = unit_test::CreateTestDataArray<uint8>(dataStructure, "Mask", {3}, {1}, vertexDataPtr->getId());
      (*maskPtr)[0] = 1;
      (*maskPtr)[1] = 1;
      (*maskPtr)[2] = 0;
    }

    // Grid Dimensions keeps its default of {10, 10, 10}.
    MapPointCloudToRegularGridFilter filter;
    Arguments args = filter.getDefaultArguments();
    args.insertOrAssign(MapPointCloudToRegularGridFilter::k_SelectedVertexGeometryPath_Key, std::make_any<DataPath>(DataPath({"Points"})));
    args.insertOrAssign(MapPointCloudToRegularGridFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Grid"})));
    args.insertOrAssign(MapPointCloudToRegularGridFilter::k_UseMask_Key, std::make_any<bool>(true));
    args.insertOrAssign(MapPointCloudToRegularGridFilter::k_InputMaskPath_Key, std::make_any<DataPath>(DataPath({"Points", "Vertex Data", "Mask"})));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

    // Each axis spans the two selected points in 10 steps, plus one cell for the half cell on each side.
    const auto& gridGeom = dataStructure.getDataRefAs<ImageGeom>(DataPath({"Grid"}));
    CHECK(gridGeom.getDimensions() == SizeVec3Type{11, 11, 11});
    const FloatVec3Type spacing = gridGeom.getSpacing();
    CHECK(spacing[0] == Approx(0.2F));
    CHECK(spacing[1] == Approx(0.6F));
    CHECK(spacing[2] == Approx(1.2F));
    const FloatVec3Type origin = gridGeom.getOrigin();
    CHECK(origin[0] == Approx(-0.1F));
    CHECK(origin[1] == Approx(-0.3F));
    CHECK(origin[2] == Approx(-0.6F));

    const auto& voxelIndices = dataStructure.getDataRefAs<UInt64ArrayType>(DataPath({"Points", "Vertex Data", "Voxel Indices"}));
    CHECK(voxelIndices[0] == 0);
    CHECK(voxelIndices[1] == 1330); // Cell (10, 10, 10) of the 11 x 11 x 11 grid.

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("SimplnxCore::MapPointCloudToRegularGridFilter: Valid Filter Execution - Existing Geometry with Mask", "[MapPointCloudToRegularGridFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_map_point_cloud_to_regular_grid.tar.gz", "6_6_map_point_cloud_to_regular_grid");

  // Read Exemplar DREAM3D File Filter
  auto exemplarFilePath = fs::path(fmt::format("{}/6_6_map_point_cloud_to_regular_grid/6_6_map_point_cloud_to_regular_grid.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(exemplarFilePath);

  MapPointCloudToRegularGridFilter filter;
  Arguments args;

  uint64 samplingGridType = 1;

  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_SamplingGridType_Key, std::make_any<uint64>(samplingGridType));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_SelectedVertexGeometryPath_Key, std::make_any<DataPath>(k_VertexGeometryPath));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(k_ExistingImageGeomPath));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_UseMask_Key, std::make_any<bool>(true));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_InputMaskPath_Key, std::make_any<DataPath>(k_MaskPath));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_VoxelIndicesName_Key, std::make_any<std::string>(k_VoxelIndicesExistingMaskComputed.getTargetName()));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  unit_test::CompareArrays<uint64>(dataStructure, k_VoxelIndicesExistingMaskExemplar, k_VoxelIndicesExistingMaskComputed);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::MapPointCloudToRegularGridFilter: Invalid Filter Execution", "[MapPointCloudToRegularGridFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_map_point_cloud_to_regular_grid.tar.gz", "6_6_map_point_cloud_to_regular_grid");

  // Read Exemplar DREAM3D File Filter
  auto exemplarFilePath = fs::path(fmt::format("{}/6_6_map_point_cloud_to_regular_grid/6_6_map_point_cloud_to_regular_grid.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(exemplarFilePath);

  MapPointCloudToRegularGridFilter filter;
  Arguments args;

  uint64 samplingGridType = 0;
  std::vector<int32> gridDimensions{11, 11, 26};

  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_SamplingGridType_Key, std::make_any<uint64>(samplingGridType));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_SelectedVertexGeometryPath_Key, std::make_any<DataPath>(k_VertexGeometryPath));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(k_ManualMaskImageGeomPathComputed));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_UseMask_Key, std::make_any<bool>(true));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_VoxelIndicesName_Key, std::make_any<std::string>(k_VoxelIndicesManualMaskComputed.getTargetName()));
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_CellDataName_Key, std::make_any<std::string>(k_CellData));

  SECTION("Invalid Grid Dimensions")
  {
    gridDimensions[2] = 0;
    args.insertOrAssign(MapPointCloudToRegularGridFilter::k_GridDimensions_Key, std::make_any<std::vector<int32>>(gridDimensions));
    args.insertOrAssign(MapPointCloudToRegularGridFilter::k_InputMaskPath_Key, std::make_any<DataPath>(k_MaskPath));
    const auto boundResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(boundResult.output_actions);
    REQUIRE(boundResult.output_actions.errors().size() == 1);
    CHECK(boundResult.output_actions.errors().front().code == k_NumberBelowLowerBound);
  }
  SECTION("Mismatching mask & voxel indices array tuples")
  {
    const std::string invalidMask = "Invalid Mask Array";
    unit_test::CreateTestDataArray<bool>(dataStructure, invalidMask, std::vector<usize>{100}, std::vector<usize>{1});
    args.insertOrAssign(MapPointCloudToRegularGridFilter::k_GridDimensions_Key, std::make_any<std::vector<int32>>(gridDimensions));
    args.insertOrAssign(MapPointCloudToRegularGridFilter::k_InputMaskPath_Key, std::make_any<DataPath>(DataPath({invalidMask})));
  }

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result)

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::MapPointCloudToRegularGridFilter: SIMPL Backwards Compatibility", "[SimplnxCore][MapPointCloudToRegularGridFilter][BackwardsCompatibility]")
{
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / "6_5" / "MapPointCloudToRegularGridFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<MapPointCloudToRegularGridFilter>::uuid);
  CHECK(args.value<ChoicesParameter::ValueType>(MapPointCloudToRegularGridFilter::k_SamplingGridType_Key) == 0);
  CHECK(args.value<DataPath>(MapPointCloudToRegularGridFilter::k_SelectedImageGeometryPath_Key) == DataPath({"ImageDataContainer"}));
  CHECK(args.value<DataPath>(MapPointCloudToRegularGridFilter::k_SelectedVertexGeometryPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<bool>(MapPointCloudToRegularGridFilter::k_UseMask_Key) == true);
  CHECK(args.value<DataPath>(MapPointCloudToRegularGridFilter::k_InputMaskPath_Key) == DataPath({"DataContainer", "VertexData", "Mask"}));
  CHECK(args.value<std::string>(MapPointCloudToRegularGridFilter::k_VoxelIndicesName_Key) == "VoxelIndices");
  CHECK(args.value<DataPath>(MapPointCloudToRegularGridFilter::k_CreatedImageGeometryPath_Key) == DataPath({"CreatedImageDataContainer"}));
}

TEST_CASE("SimplnxCore::MapPointCloudToRegularGridFilter: Manual grid with a byte mask", "[SimplnxCore][MapPointCloudToRegularGridFilter]")
{
  DataStructure ds;
  auto created = CreateVertexGeometryAction(k_VertexGeometryPath, 3, k_VertexData, "Vertices").apply(ds, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  REQUIRE_NOTHROW(ds.getDataRefAs<VertexGeom>(k_VertexGeometryPath));
  auto& points = ds.getDataRefAs<VertexGeom>(k_VertexGeometryPath);
  points.setVertexCoordinate(0, {0, 0, 0});
  points.setVertexCoordinate(1, {2, 4, 6});
  points.setVertexCoordinate(2, {100, 100, 100});
  auto* maskPtr = unit_test::CreateTestDataArray<uint8>(ds, k_Mask, {3}, {1}, points.getVertexAttributeMatrix()->getId());
  REQUIRE(maskPtr != nullptr);
  (*maskPtr)[0] = 1;
  (*maskPtr)[1] = 255;
  (*maskPtr)[2] = 0;

  MapPointCloudToRegularGridFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_GridDimensions_Key, std::vector<int32>{2, 2, 2});
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_SelectedVertexGeometryPath_Key, k_VertexGeometryPath);
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_CreatedImageGeometryPath_Key, k_ManualImageGeomPathComputed);
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_UseMask_Key, true);
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_InputMaskPath_Key, k_MaskPath);
  args.insertOrAssign(MapPointCloudToRegularGridFilter::k_VoxelIndicesName_Key, k_VoxelIndicesManualComputed.getTargetName());
  auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  // The two selected points are the first and last centers of a 3 x 3 x 3 grid.
  const auto& grid = unit_test::GetRequiredData<ImageGeom>(ds, k_ManualImageGeomPathComputed);
  CHECK(grid.getSpacing() == FloatVec3Type{1, 2, 3});
  CHECK(grid.getOrigin() == FloatVec3Type{-0.5F, -1, -1.5F});
  const auto& indices = unit_test::GetRequiredData<UInt64ArrayType>(ds, k_VoxelIndicesManualComputed);
  CHECK(indices[0] == 0);
  CHECK(indices[1] == 26);
  CHECK(indices[2] == 0);
}
