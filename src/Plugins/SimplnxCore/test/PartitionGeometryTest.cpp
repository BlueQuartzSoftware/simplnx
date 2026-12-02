#include <algorithm>
#include <catch2/catch.hpp>
#include <fmt/format.h>
#include <nonstd/span.hpp>

#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

#include "simplnx/Common/Aliases.hpp"
#include "simplnx/Common/Array.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/EdgeGeom.hpp"
#include "simplnx/DataStructure/Geometry/IGridGeometry.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/RectGridGeom.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateGeometry2DAction.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Filter/Actions/CreateRectGridGeometryAction.hpp"
#include "simplnx/Filter/Actions/CreateVertexGeometryAction.hpp"
#include "simplnx/Filter/Arguments.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/Dream3dImportParameter.hpp"
#include "simplnx/Parameters/NumberBounds.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include "SimplnxCore/Filters/Algorithms/PartitionGeometry.hpp"
#include "SimplnxCore/Filters/ExtractTripleLinesFilter.hpp"
#include "SimplnxCore/Filters/PartitionGeometryFilter.hpp"
#include "SimplnxCore/Filters/ReadDREAM3DFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

using namespace nx::core;
namespace fs = std::filesystem;

namespace
{
const fs::path k_TestFilesPath = fs::path(unit_test::k_DREAM3DDataDir.str()) / fs::path("TestFiles") / fs::path("PartitionGeometryTest");
const fs::path k_ImageGeomTestFilePath = k_TestFilesPath / fs::path("image_geom.dream3d");
const fs::path k_RectGridGeomTestFilePath = k_TestFilesPath / fs::path("rectgrid_geom.dream3d");
const fs::path k_EdgeGeomTestFilePath = k_TestFilesPath / fs::path("edge_geom.dream3d");
const fs::path k_HexahedralGeomTestFilePath = k_TestFilesPath / fs::path("hexahedral_geom.dream3d");
const fs::path k_QuadGeomTestFilePath = k_TestFilesPath / fs::path("quad_geom.dream3d");
const fs::path k_TetrahedralGeomTestFilePath = k_TestFilesPath / fs::path("tetrahedral_geom.dream3d");
const fs::path k_TriangleGeomTestFilePath = k_TestFilesPath / fs::path("triangle_geom.dream3d");
const fs::path k_VertexGeomTestFilePath = k_TestFilesPath / fs::path("vertex_geom.dream3d");
const fs::path k_PlanalXYNodeGeomTestFilePath = k_TestFilesPath / fs::path("planal_xy_node_geom.dream3d");
const fs::path k_PlanalXZNodeGeomTestFilePath = k_TestFilesPath / fs::path("planal_xz_node_geom.dream3d");
const fs::path k_PlanalYZNodeGeomTestFilePath = k_TestFilesPath / fs::path("planal_yz_node_geom.dream3d");

constexpr usize k_BenchmarkDim = 200;
constexpr usize k_BenchmarkPartitionsPerAxis = 20;
constexpr usize k_BenchmarkCellsPerPartition = k_BenchmarkDim / k_BenchmarkPartitionsPerAxis;
constexpr usize k_BenchmarkSliceTuples = k_BenchmarkDim * k_BenchmarkDim;
constexpr usize k_BenchmarkTotalTuples = k_BenchmarkSliceTuples * k_BenchmarkDim;
constexpr usize k_BenchmarkFeatureCount = k_BenchmarkPartitionsPerAxis * k_BenchmarkPartitionsPerAxis * k_BenchmarkPartitionsPerAxis;
constexpr int32 k_BenchmarkStartingFeatureId = 7;
const std::string k_BenchmarkGeomName = "Partition Benchmark Geometry";
const std::string k_BenchmarkCellDataName = "Cell Data";
const std::string k_BenchmarkInputArrayName = "Input Values";
const std::string k_BenchmarkPartitionIdsName = "Partition Ids";
const std::string k_BenchmarkPartitionDataName = "Partition Data";
const std::string k_BenchmarkPartitionGridName = "Partition Grid";
const std::string k_BenchmarkPartitionGridCellDataName = "Cell Data";
const std::string k_BenchmarkPartitionGridFeatureIdsName = "Feature Ids";
const DataPath k_BenchmarkGeomPath({k_BenchmarkGeomName});
const DataPath k_BenchmarkCellDataPath = k_BenchmarkGeomPath.createChildPath(k_BenchmarkCellDataName);
const DataPath k_BenchmarkInputArrayPath = k_BenchmarkCellDataPath.createChildPath(k_BenchmarkInputArrayName);
const DataPath k_BenchmarkPartitionIdsPath = k_BenchmarkCellDataPath.createChildPath(k_BenchmarkPartitionIdsName);
const DataPath k_BenchmarkPartitionGridPath({k_BenchmarkPartitionGridName});
const DataPath k_BenchmarkPartitionGridFeatureIdsPath = k_BenchmarkPartitionGridPath.createChildPath(k_BenchmarkPartitionGridCellDataName).createChildPath(k_BenchmarkPartitionGridFeatureIdsName);

/**
 * @brief Builds a 200-cubed ImageGeom with sequential cell values for timing tests.
 * @param dataStructure Receives the geometry and input array.
 */
void BuildPartitionGeometryBenchmarkInput(DataStructure& dataStructure)
{
  const ShapeType cellTupleShape = {k_BenchmarkDim, k_BenchmarkDim, k_BenchmarkDim};
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, k_BenchmarkGeomName);
  imageGeomPtr->setDimensions({k_BenchmarkDim, k_BenchmarkDim, k_BenchmarkDim});
  REQUIRE(imageGeomPtr->setOrigin({0.0f, 0.0f, 0.0f}).valid());
  REQUIRE(imageGeomPtr->setSpacing({1.0f, 1.0f, 1.0f}).valid());

  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, k_BenchmarkCellDataName, cellTupleShape, imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellDataPtr);

  auto inputStore = data_store_utilities::CreateDataStore<int32>(dataStructure, k_BenchmarkInputArrayPath, cellTupleShape, {1});
  auto* inputArrayPtr = Int32ArrayType::Create(dataStructure, k_BenchmarkInputArrayName, inputStore, cellDataPtr->getId());
  auto& inputStoreRef = inputArrayPtr->getDataStoreRef();
  auto sliceBuffer = std::make_unique<int32[]>(k_BenchmarkSliceTuples);
  for(usize z = 0; z < k_BenchmarkDim; z++)
  {
    const usize sliceOffset = z * k_BenchmarkSliceTuples;
    for(usize index = 0; index < k_BenchmarkSliceTuples; index++)
    {
      sliceBuffer[index] = static_cast<int32>(sliceOffset + index);
    }

    const Result<> writeResult = inputStoreRef.copyFromBuffer(sliceOffset, nonstd::span<const int32>(sliceBuffer.get(), k_BenchmarkSliceTuples));
    SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  }
}

/**
 * @brief Calculates the expected partition identifier for one benchmark cell.
 * @param x Zero-based X cell coordinate.
 * @param y Zero-based Y cell coordinate.
 * @param z Zero-based Z cell coordinate.
 * @return Expected identifier with the configured starting offset.
 */
constexpr int32 ExpectedPartitionId(usize x, usize y, usize z)
{
  const usize partitionX = x / k_BenchmarkCellsPerPartition;
  const usize partitionY = y / k_BenchmarkCellsPerPartition;
  const usize partitionZ = z / k_BenchmarkCellsPerPartition;
  return k_BenchmarkStartingFeatureId + static_cast<int32>(partitionX + (partitionY * k_BenchmarkPartitionsPerAxis) + (partitionZ * k_BenchmarkPartitionsPerAxis * k_BenchmarkPartitionsPerAxis));
}

/**
 * @brief Creates arguments for basic partitioning by partition count.
 * @param inputGeometryPath Geometry to partition.
 * @param attrMatrixPath AttributeMatrix that receives partition identifiers.
 * @param partitionIdsArrayName Output identifier array name.
 * @param numOfPartitionsPerAxis Partition counts in {X, Y, Z} order.
 * @param maskArrayPath Optional vertex mask path.
 * @return Configured basic-mode arguments.
 */
Arguments CreateBasicPartitionGeometryArguments(const DataPath& inputGeometryPath, const DataPath& attrMatrixPath, const std::string& partitionIdsArrayName, const IntVec3Type& numOfPartitionsPerAxis,
                                                const std::optional<DataPath>& maskArrayPath)
{
  Arguments args;
  args.insert(PartitionGeometryFilter::k_PartitioningMode_Key, static_cast<ChoicesParameter::ValueType>(PartitionGeometryFilter::PartitioningMode::Basic));
  args.insert(PartitionGeometryFilter::k_NumberOfCellsPerAxis_Key, std::vector<int32>{numOfPartitionsPerAxis.getX(), numOfPartitionsPerAxis.getY(), numOfPartitionsPerAxis.getZ()});
  args.insert(PartitionGeometryFilter::k_InputGeometryCellAttributeMatrixPath_Key, attrMatrixPath);
  args.insert(PartitionGeometryFilter::k_PartitionIdsArrayName_Key, partitionIdsArrayName);
  args.insert(PartitionGeometryFilter::k_InputGeometryToPartition_Key, inputGeometryPath);

  if(maskArrayPath.has_value())
  {
    args.insert(PartitionGeometryFilter::k_UseVertexMask_Key, true);
    args.insert(PartitionGeometryFilter::k_VertexMaskPath_Key, *maskArrayPath);
  }

  return args;
}

/**
 * @brief Creates arguments for an explicit regular partition grid.
 * @param inputGeometryPath Geometry to partition.
 * @param attrMatrixPath AttributeMatrix that receives partition identifiers.
 * @param partitionIdsArrayName Output identifier array name.
 * @param numOfPartitionsPerAxis Partition counts in {X, Y, Z} order.
 * @param partitioningSchemeOrigin Partition-grid origin in geometry units.
 * @param lengthPerPartition Partition lengths in geometry units.
 * @return Configured advanced-mode arguments.
 */
Arguments CreateAdvancedPartitionGeometryArguments(const DataPath& inputGeometryPath, const DataPath& attrMatrixPath, const std::string& partitionIdsArrayName,
                                                   const IntVec3Type& numOfPartitionsPerAxis, const FloatVec3Type& partitioningSchemeOrigin, const FloatVec3Type& lengthPerPartition)
{
  Arguments args;
  args.insert(PartitionGeometryFilter::k_PartitioningMode_Key, static_cast<ChoicesParameter::ValueType>(PartitionGeometryFilter::PartitioningMode::Advanced));
  args.insert(PartitionGeometryFilter::k_NumberOfCellsPerAxis_Key, std::vector<int32>{numOfPartitionsPerAxis.getX(), numOfPartitionsPerAxis.getY(), numOfPartitionsPerAxis.getZ()});
  args.insert(PartitionGeometryFilter::k_PartitionGridOrigin_Key, std::vector<float>{partitioningSchemeOrigin.getX(), partitioningSchemeOrigin.getY(), partitioningSchemeOrigin.getZ()});
  args.insert(PartitionGeometryFilter::k_CellLength_Key, std::vector<float>{lengthPerPartition.getX(), lengthPerPartition.getY(), lengthPerPartition.getZ()});
  args.insert(PartitionGeometryFilter::k_InputGeometryCellAttributeMatrixPath_Key, attrMatrixPath);
  args.insert(PartitionGeometryFilter::k_PartitionIdsArrayName_Key, partitionIdsArrayName);
  args.insert(PartitionGeometryFilter::k_InputGeometryToPartition_Key, inputGeometryPath);
  return args;
}

/**
 * @brief Creates arguments for partitioning within an explicit bounding box.
 * @param inputGeometryPath Geometry to partition.
 * @param attrMatrixPath AttributeMatrix that receives partition identifiers.
 * @param partitionIdsArrayName Output identifier array name.
 * @param numOfPartitionsPerAxis Partition counts in {X, Y, Z} order.
 * @param lowerLeftCoord Minimum grid coordinates in geometry units.
 * @param upperRightCoord Maximum grid coordinates in geometry units.
 * @return Configured bounding-box-mode arguments.
 */
Arguments CreateBoundingBoxPartitionGeometryArguments(const DataPath& inputGeometryPath, const DataPath& attrMatrixPath, const std::string& partitionIdsArrayName,
                                                      const IntVec3Type& numOfPartitionsPerAxis, const FloatVec3Type& lowerLeftCoord, const FloatVec3Type& upperRightCoord)
{
  Arguments args;
  args.insert(PartitionGeometryFilter::k_PartitioningMode_Key, static_cast<ChoicesParameter::ValueType>(PartitionGeometryFilter::PartitioningMode::BoundingBox));
  args.insert(PartitionGeometryFilter::k_NumberOfCellsPerAxis_Key, std::vector<int32>{numOfPartitionsPerAxis.getX(), numOfPartitionsPerAxis.getY(), numOfPartitionsPerAxis.getZ()});
  args.insert(PartitionGeometryFilter::k_MinGridCoord_Key, std::vector<float>{lowerLeftCoord.getX(), lowerLeftCoord.getY(), lowerLeftCoord.getZ()});
  args.insert(PartitionGeometryFilter::k_MaxGridCoord_Key, std::vector<float>{upperRightCoord.getX(), upperRightCoord.getY(), upperRightCoord.getZ()});
  args.insert(PartitionGeometryFilter::k_InputGeometryCellAttributeMatrixPath_Key, attrMatrixPath);
  args.insert(PartitionGeometryFilter::k_PartitionIdsArrayName_Key, partitionIdsArrayName);
  args.insert(PartitionGeometryFilter::k_InputGeometryToPartition_Key, inputGeometryPath);

  return args;
}

/**
 * @brief Creates arguments that use an existing partition grid.
 * @param inputGeometryPath Geometry to partition.
 * @param attrMatrixPath AttributeMatrix that receives partition identifiers.
 * @param partitionIdsArrayName Output identifier array name.
 * @param existingPSPath Existing partition-grid geometry path.
 * @return Configured existing-grid-mode arguments.
 */
Arguments CreateExistingPartitioningSchemeGeometryArguments(const DataPath& inputGeometryPath, const DataPath& attrMatrixPath, const std::string& partitionIdsArrayName, const DataPath& existingPSPath)
{
  Arguments args;
  args.insert(PartitionGeometryFilter::k_PartitioningMode_Key, static_cast<ChoicesParameter::ValueType>(PartitionGeometryFilter::PartitioningMode::ExistingPartitionGrid));
  args.insert(PartitionGeometryFilter::k_InputGeometryCellAttributeMatrixPath_Key, attrMatrixPath);
  args.insert(PartitionGeometryFilter::k_PartitionIdsArrayName_Key, partitionIdsArrayName);
  args.insert(PartitionGeometryFilter::k_ExistingPartitionGridPath_Key, existingPSPath);
  args.insert(PartitionGeometryFilter::k_InputGeometryToPartition_Key, inputGeometryPath);
  return args;
}

using FileSentinelType = nx::core::unit_test::TestFileSentinel;
using SharedFileSentinelType = std::shared_ptr<FileSentinelType>;
// One shared sentinel keeps the extracted geometry fixtures available across each parameterized loop.
SharedFileSentinelType SFileSentinel;

const DataPath k_SelectedTupleGeometryPath({"Selected", "Geometries", "Geometry"});
const DataPath k_SelectedTupleMatrixPath({"Selected", "Arrays", "CellData"});
const DataPath k_SelectedVertexTupleMatrixPath({"Selected", "Arrays", "VertexData"});
const DataPath k_ExistingTuplePartitionGridPath({"ExistingTuplePartitionGrid"});

/**
 * @brief Creates an eight-cell grid and separately stored selected cell data.
 * @param dataStructure Receives the fixture and linked selected paths.
 * @param rectilinear Chooses a rectilinear grid instead of an image geometry.
 * @param tupleCount Number of tuples in the selected AttributeMatrix.
 */
void CreateCellTupleValidationInput(DataStructure& dataStructure, bool rectilinear, usize tupleCount)
{
  auto* storedGeometryGroupPtr = DataGroup::Create(dataStructure, "StoredGeometry");
  REQUIRE(storedGeometryGroupPtr != nullptr);
  IGridGeometry* geometryPtr = nullptr;
  if(rectilinear)
  {
    auto* rectGridPtr = RectGridGeom::Create(dataStructure, "Geometry", storedGeometryGroupPtr->getId());
    REQUIRE(rectGridPtr != nullptr);
    rectGridPtr->setDimensions({2, 2, 2});
    auto* xBoundsPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "XBounds", {3}, {1}, rectGridPtr->getId());
    auto* yBoundsPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "YBounds", {3}, {1}, rectGridPtr->getId());
    auto* zBoundsPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "ZBounds", {3}, {1}, rectGridPtr->getId());
    REQUIRE(xBoundsPtr != nullptr);
    REQUIRE(yBoundsPtr != nullptr);
    REQUIRE(zBoundsPtr != nullptr);
    for(usize index = 0; index < 3; index++)
    {
      (*xBoundsPtr)[index] = static_cast<float32>(index);
      (*yBoundsPtr)[index] = static_cast<float32>(index);
      (*zBoundsPtr)[index] = static_cast<float32>(index);
    }
    const auto boundsResult = rectGridPtr->setBounds(xBoundsPtr, yBoundsPtr, zBoundsPtr);
    SIMPLNX_RESULT_REQUIRE_VALID(boundsResult);
    geometryPtr = rectGridPtr;
  }
  else
  {
    auto* imagePtr = ImageGeom::Create(dataStructure, "Geometry", storedGeometryGroupPtr->getId());
    REQUIRE(imagePtr != nullptr);
    imagePtr->setDimensions({2, 2, 2});
    REQUIRE(imagePtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());
    REQUIRE(imagePtr->setOrigin({0.0F, 0.0F, 0.0F}).valid());
    geometryPtr = imagePtr;
  }
  auto* geometryCellDataPtr = AttributeMatrix::Create(dataStructure, "GeometryCellData", {2, 2, 2}, geometryPtr->getId());
  REQUIRE(geometryCellDataPtr != nullptr);
  geometryPtr->setCellData(*geometryCellDataPtr);
  auto* storedDataGroupPtr = DataGroup::Create(dataStructure, "StoredData");
  REQUIRE(storedDataGroupPtr != nullptr);
  // {4, 2} has eight tuples, with neither shape nor ownership matching the grid.
  const ShapeType tupleShape = tupleCount == 8 ? ShapeType{4, 2} : ShapeType{tupleCount};
  auto* selectedMatrixPtr = AttributeMatrix::Create(dataStructure, "CellData", tupleShape, storedDataGroupPtr->getId());
  REQUIRE(selectedMatrixPtr != nullptr);
  auto* selectedPtr = DataGroup::Create(dataStructure, "Selected");
  REQUIRE(selectedPtr != nullptr);
  auto* selectedGeometriesPtr = DataGroup::Create(dataStructure, "Geometries", selectedPtr->getId());
  auto* selectedArraysPtr = DataGroup::Create(dataStructure, "Arrays", selectedPtr->getId());
  REQUIRE(selectedGeometriesPtr != nullptr);
  REQUIRE(selectedArraysPtr != nullptr);
  REQUIRE(dataStructure.setAdditionalParent(geometryPtr->getId(), selectedGeometriesPtr->getId()));
  REQUIRE(dataStructure.setAdditionalParent(selectedMatrixPtr->getId(), selectedArraysPtr->getId()));
}

/**
 * @brief Configures one of the three modes that creates a partition grid.
 * @param mode Basic, advanced, or bounding-box mode index.
 * @return Arguments using the linked selected geometry and matrix paths.
 */
Arguments CreateCellTupleValidationArguments(ChoicesParameter::ValueType mode)
{
  Arguments args = CreateBasicPartitionGeometryArguments(k_SelectedTupleGeometryPath, k_SelectedTupleMatrixPath, "PartitionIds", {2, 2, 2}, {});
  args.insertOrAssign(PartitionGeometryFilter::k_PartitioningMode_Key, mode);
  args.insertOrAssign(PartitionGeometryFilter::k_CellLength_Key, std::vector<float32>{1.0F, 1.0F, 1.0F});
  args.insertOrAssign(PartitionGeometryFilter::k_MinGridCoord_Key, std::vector<float32>{0.0F, 0.0F, 0.0F});
  args.insertOrAssign(PartitionGeometryFilter::k_MaxGridCoord_Key, std::vector<float32>{2.0F, 2.0F, 2.0F});
  return args;
}

/**
 * @brief Creates eight cube corners and separately stored selected vertex data.
 * @param dataStructure Receives the geometry, linked selections, and an existing partition grid.
 * @param tupleCount Number of tuples in the selected AttributeMatrix.
 */
void CreateVertexTupleValidationInput(DataStructure& dataStructure, usize tupleCount)
{
  auto* storedGeometryGroupPtr = DataGroup::Create(dataStructure, "StoredGeometry");
  REQUIRE(storedGeometryGroupPtr != nullptr);
  auto* geometryPtr = VertexGeom::Create(dataStructure, "Geometry", storedGeometryGroupPtr->getId());
  REQUIRE(geometryPtr != nullptr);
  const DataPath coordinatesPath({"StoredGeometry", "Geometry", "Coordinates"});
  auto vertexStorePtr = data_store_utilities::CreateDataStore<float32>(dataStructure, coordinatesPath, {8}, {3});
  REQUIRE(vertexStorePtr != nullptr);
  auto* coordinatesPtr = Float32ArrayType::Create(dataStructure, coordinatesPath.getTargetName(), vertexStorePtr, geometryPtr->getId());
  REQUIRE(coordinatesPtr != nullptr);
  constexpr std::array<float32, 24> k_CubeCorners = {0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 1.0F, 1.0F, 0.0F, 0.0F, 0.0F, 1.0F, 1.0F, 0.0F, 1.0F, 0.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F};
  const auto writeResult = vertexStorePtr->copyFromBuffer(0, nonstd::span<const float32>(k_CubeCorners.data(), k_CubeCorners.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  geometryPtr->setVertices(*coordinatesPtr);
  auto* geometryVertexDataPtr = AttributeMatrix::Create(dataStructure, "GeometryVertexData", {8}, geometryPtr->getId());
  REQUIRE(geometryVertexDataPtr != nullptr);
  geometryPtr->setVertexAttributeMatrix(*geometryVertexDataPtr);

  auto* storedDataGroupPtr = DataGroup::Create(dataStructure, "StoredData");
  REQUIRE(storedDataGroupPtr != nullptr);
  // The selected matrix can have a different tuple shape and parent than the vertex list.
  const ShapeType tupleShape = tupleCount == 8 ? ShapeType{4, 2} : ShapeType{tupleCount};
  auto* selectedMatrixPtr = AttributeMatrix::Create(dataStructure, "VertexData", tupleShape, storedDataGroupPtr->getId());
  REQUIRE(selectedMatrixPtr != nullptr);
  auto* selectedPtr = DataGroup::Create(dataStructure, "Selected");
  REQUIRE(selectedPtr != nullptr);
  auto* selectedGeometriesPtr = DataGroup::Create(dataStructure, "Geometries", selectedPtr->getId());
  auto* selectedArraysPtr = DataGroup::Create(dataStructure, "Arrays", selectedPtr->getId());
  REQUIRE(selectedGeometriesPtr != nullptr);
  REQUIRE(selectedArraysPtr != nullptr);
  REQUIRE(dataStructure.setAdditionalParent(geometryPtr->getId(), selectedGeometriesPtr->getId()));
  REQUIRE(dataStructure.setAdditionalParent(selectedMatrixPtr->getId(), selectedArraysPtr->getId()));
  REQUIRE(dataStructure.getDataAs<VertexGeom>(k_SelectedTupleGeometryPath) == geometryPtr);
  REQUIRE(dataStructure.getDataAs<AttributeMatrix>(k_SelectedVertexTupleMatrixPath) == selectedMatrixPtr);
  REQUIRE(geometryPtr->getNumberOfVertices() == 8);
  REQUIRE(selectedMatrixPtr->getNumberOfTuples() == tupleCount);

  auto* existingGridPtr = ImageGeom::Create(dataStructure, k_ExistingTuplePartitionGridPath.getTargetName());
  REQUIRE(existingGridPtr != nullptr);
  existingGridPtr->setDimensions({2, 2, 2});
  REQUIRE(existingGridPtr->setOrigin({0.0F, 0.0F, 0.0F}).valid());
  REQUIRE(existingGridPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());
}

/**
 * @brief Configures valid partition settings for the selected vertex fixture.
 * @param mode Basic, advanced, bounding-box, or existing-grid mode index.
 * @return Arguments using the linked selected geometry and vertex matrix paths.
 */
Arguments CreateVertexTupleValidationArguments(ChoicesParameter::ValueType mode)
{
  Arguments args = CreateCellTupleValidationArguments(mode);
  args.insertOrAssign(PartitionGeometryFilter::k_InputGeometryCellAttributeMatrixPath_Key, k_SelectedVertexTupleMatrixPath);
  args.insertOrAssign(PartitionGeometryFilter::k_ExistingPartitionGridPath_Key, k_ExistingTuplePartitionGridPath);
  args.insertOrAssign(PartitionGeometryFilter::k_PartitionGridGeometry_Key, DataPath({"CreatedTuplePartitionGrid"}));
  args.insertOrAssign(PartitionGeometryFilter::k_FeatureAttrMatrixName_Key, std::string("PartitionData"));
  return args;
}
} // namespace

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Feature matrix partition count", "[SimplnxCore][PartitionGeometryFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  const auto mode = GENERATE(ChoicesParameter::ValueType{0}, ChoicesParameter::ValueType{1}, ChoicesParameter::ValueType{2}, ChoicesParameter::ValueType{3});
  const int32 start = GENERATE(-1, 0, 1, 5);
  CAPTURE(scenario, mode, start);

  DataStructure dataStructure;
  const DataPath geomPath({"Image"});
  const auto cellPath = geomPath.createChildPath("Cells");
  const auto featurePath = geomPath.createChildPath("Partitions");
  auto* imagePtr = ImageGeom::Create(dataStructure, "Image");
  imagePtr->setDimensions({2, 2, 1});
  REQUIRE(imagePtr->setOrigin({0.0F, 0.0F, 0.0F}).valid());
  REQUIRE(imagePtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cells", {1, 2, 2}, imagePtr->getId());
  imagePtr->setCellData(*cellsPtr);

  auto args = CreateBasicPartitionGeometryArguments(geomPath, cellPath, "Ids", {2, 2, 1}, std::nullopt);
  args.insertOrAssign(PartitionGeometryFilter::k_PartitioningMode_Key, mode);
  args.insertOrAssign(PartitionGeometryFilter::k_StartingFeatureID_Key, start);
  args.insertOrAssign(PartitionGeometryFilter::k_FeatureAttrMatrixName_Key, std::string("Partitions"));
  args.insertOrAssign(PartitionGeometryFilter::k_CellLength_Key, std::vector<float32>{1.0F, 1.0F, 1.0F});
  args.insertOrAssign(PartitionGeometryFilter::k_MinGridCoord_Key, std::vector<float32>{0.0F, 0.0F, 0.0F});
  args.insertOrAssign(PartitionGeometryFilter::k_MaxGridCoord_Key, std::vector<float32>{2.0F, 2.0F, 1.0F});
  if(mode == 3)
  {
    auto* gridPtr = ImageGeom::Create(dataStructure, "ExistingGrid");
    gridPtr->setDimensions({2, 2, 1});
    REQUIRE(gridPtr->setOrigin({0.0F, 0.0F, 0.0F}).valid());
    REQUIRE(gridPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());
    args.insertOrAssign(PartitionGeometryFilter::k_ExistingPartitionGridPath_Key, DataPath({"ExistingGrid"}));
    // Existing mode must use the existing grid dimensions, not these inactive counts.
    args.insertOrAssign(PartitionGeometryFilter::k_NumberOfCellsPerAxis_Key, std::vector<int32>{7, 8, 9});
  }

  CHECK(PartitionGeometryFilter().parameters().isParameterActive(PartitionGeometryFilter::k_StartingFeatureID_Key, args));

  // Four partitions have IDs start through start + 3; the feature shape is {start + 4}.
  const ShapeType expectedShape = {static_cast<usize>(start + 4)};
  auto preflight = PartitionGeometryFilter().preflight(dataStructure, args);
  if(start < 0)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(preflight.output_actions);
    for(const auto& error : preflight.output_actions.errors())
    {
      CHECK(error.code == k_NumberBelowLowerBound);
      CHECK(error.message.find("Starting Feature ID") != std::string::npos);
    }
    unit_test::CheckArraysInheritTupleDims(dataStructure);
    return;
  }
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  DataStructure preflightData(dataStructure);
  const auto applyResult = preflight.output_actions.value().applyRegular(preflightData, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applyResult);
  REQUIRE_NOTHROW(preflightData.getDataRefAs<AttributeMatrix>(featurePath));
  CHECK(preflightData.getDataRefAs<AttributeMatrix>(featurePath).getShape() == expectedShape);

  const auto execute = scope.executeFilter(PartitionGeometryFilter(), dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(execute.result);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(featurePath));
  const auto& features = dataStructure.getDataRefAs<AttributeMatrix>(featurePath);
  CHECK(features.getShape() == expectedShape);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(cellPath.createChildPath("Ids")));
  const auto& ids = dataStructure.getDataRefAs<Int32ArrayType>(cellPath.createChildPath("Ids"));
  REQUIRE(ids.getNumberOfTuples() == 4);
  for(usize index = 0; index < 4; index++)
  {
    CHECK(ids[index] == start + static_cast<int32>(index));
    CHECK(ids[index] >= 0);
    CHECK(static_cast<usize>(ids[index]) < features.getNumberOfTuples());
  }
  unit_test::CheckArraysInheritTupleDims(preflightData);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Basic RectGrid bounds", "[Plugins][PartitionGeometryFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  std::vector<float32> xBounds;
  std::vector<float32> yBounds;
  std::vector<float32> zBounds;
  SECTION("Z spacing uses Z bounds with zero origins")
  {
    xBounds = {0, 1, 3, 6};
    yBounds = {0, 1, 2, 3, 5};
    zBounds = {0, 4, 10};
  }
  SECTION("Spacing uses extents with nonzero origins")
  {
    xBounds = {1, 2, 4, 7};
    yBounds = {-2, -1, 0, 1, 3};
    zBounds = {10, 14, 20};
  }

  DataStructure dataStructure;
  const DataPath geomPath({"RectGrid"});
  const DataPath cellDataPath = geomPath.createChildPath("Cell Data");
  const DataPath partitionGridPath({"Partition Grid"});
  auto* rectGeomPtr = RectGridGeom::Create(dataStructure, "RectGrid");
  REQUIRE(rectGeomPtr != nullptr);
  rectGeomPtr->setDimensions({3, 4, 2});
  auto* xArrayPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "X Bounds", {xBounds.size()}, {1}, rectGeomPtr->getId());
  auto* yArrayPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "Y Bounds", {yBounds.size()}, {1}, rectGeomPtr->getId());
  auto* zArrayPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "Z Bounds", {zBounds.size()}, {1}, rectGeomPtr->getId());
  REQUIRE(xArrayPtr != nullptr);
  REQUIRE(yArrayPtr != nullptr);
  REQUIRE(zArrayPtr != nullptr);
  // NOLINTNEXTLINE(modernize-use-ranges) simplnx array and store iterators return a proxy that the std::ranges algorithms cannot write through.
  std::copy(xBounds.begin(), xBounds.end(), xArrayPtr->begin());
  // NOLINTNEXTLINE(modernize-use-ranges) simplnx array and store iterators return a proxy that the std::ranges algorithms cannot write through.
  std::copy(yBounds.begin(), yBounds.end(), yArrayPtr->begin());
  // NOLINTNEXTLINE(modernize-use-ranges) simplnx array and store iterators return a proxy that the std::ranges algorithms cannot write through.
  std::copy(zBounds.begin(), zBounds.end(), zArrayPtr->begin());
  const auto boundsResult = rectGeomPtr->setBounds(xArrayPtr, yArrayPtr, zArrayPtr);
  SIMPLNX_RESULT_REQUIRE_VALID(boundsResult);
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, "Cell Data", {2, 4, 3}, rectGeomPtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  rectGeomPtr->setCellData(*cellDataPtr);

  auto args = CreateBasicPartitionGeometryArguments(geomPath, cellDataPath, "Partition Ids", {3, 5, 2}, std::nullopt);
  args.insertOrAssign(PartitionGeometryFilter::k_PartitionGridGeometry_Key, partitionGridPath);
  const PartitionGeometryFilter filter;
  const auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(partitionGridPath));
  const auto& partitionGeom = dataStructure.getDataRefAs<ImageGeom>(partitionGridPath);
  REQUIRE(partitionGeom.getDimensions() == SizeVec3Type{3, 5, 2});
  REQUIRE(partitionGeom.getOrigin() == FloatVec3Type{xBounds.front(), yBounds.front(), zBounds.front()});
  const auto spacing = partitionGeom.getSpacing();
  REQUIRE(spacing[0] == Approx(2.0f).margin(1.0e-5f));
  REQUIRE(spacing[1] == Approx(1.0f).margin(1.0e-5f));
  REQUIRE(spacing[2] == Approx(5.0f).margin(1.0e-5f));

  const auto partitionIdsPath = cellDataPath.createChildPath("Partition Ids");
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(partitionIdsPath));
  const auto& partitionIds = dataStructure.getDataRefAs<Int32ArrayType>(partitionIdsPath);
  // Cell centers map to partition coordinates (0,0,0), (1,1,0), and (2,4,1).
  // With starting ID 1, the partition ID is 1 + x + 3*y + 15*z.
  REQUIRE(partitionIds[0] == 1);
  REQUIRE(partitionIds[4] == 5);
  REQUIRE(partitionIds[23] == 30);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Selected cell tuple counts", "[Plugins][PartitionGeometryFilter]")
{
  unit_test::LoadPlugins();
  const bool rectilinear = GENERATE(false, true);
  const auto mode = GENERATE(ChoicesParameter::ValueType{0}, ChoicesParameter::ValueType{1}, ChoicesParameter::ValueType{2});
  const usize tupleCount = GENERATE(usize{7}, usize{8}, usize{9});
  CAPTURE(rectilinear, mode, tupleCount);
  DataStructure dataStructure;
  CreateCellTupleValidationInput(dataStructure, rectilinear, tupleCount);
  const PartitionGeometryFilter filter;
  const auto preflightResult = filter.preflight(dataStructure, CreateCellTupleValidationArguments(mode));
  if(tupleCount == 8)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors().size() == 1);
    const auto& error = preflightResult.output_actions.errors()[0];
    CHECK(error.code == (rectilinear ? -3010 : -3009));
    CHECK(error.message.find(k_SelectedTupleGeometryPath.toString()) != std::string::npos);
    CHECK(error.message.find(k_SelectedTupleMatrixPath.toString()) != std::string::npos);
    CHECK(error.message.find(fmt::format("has {} tuples", tupleCount)) != std::string::npos);
    CHECK(error.message.find("has 8 cells") != std::string::npos);
    CHECK(error.message.find("one tuple per geometry cell") != std::string::npos);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Partition counts precede image tuple validation", "[Plugins][PartitionGeometryFilter]")
{
  unit_test::LoadPlugins();
  const auto mode = GENERATE(ChoicesParameter::ValueType{0}, ChoicesParameter::ValueType{1}, ChoicesParameter::ValueType{2});
  const usize axis = GENERATE(usize{0}, usize{1}, usize{2});
  CAPTURE(mode, axis);
  DataStructure dataStructure;
  CreateCellTupleValidationInput(dataStructure, false, 7);
  Arguments args = CreateCellTupleValidationArguments(mode);
  std::vector<int32> partitionCounts = {2, 2, 2};
  partitionCounts[axis] = 0;
  args.insertOrAssign(PartitionGeometryFilter::k_NumberOfCellsPerAxis_Key, partitionCounts);
  // Valid advanced lengths isolate partition-count errors from parameter-domain errors.
  args.insertOrAssign(PartitionGeometryFilter::k_CellLength_Key, std::vector<float32>{1.0F, 1.0F, 1.0F});
  args.insertOrAssign(PartitionGeometryFilter::k_MinGridCoord_Key, std::vector<float32>{3.0F, 3.0F, 3.0F});
  const auto preflightResult = PartitionGeometryFilter().preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  for(const auto& error : preflightResult.output_actions.errors())
  {
    CHECK(error.code == k_NumberBelowLowerBound);
    CHECK(error.message.find(fmt::format("Number Of Cells Per Axis ({})", "XYZ"[axis])) != std::string::npos);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Selected vertex tuple counts", "[Plugins][PartitionGeometryFilter]")
{
  unit_test::LoadPlugins();
  const auto mode = GENERATE(ChoicesParameter::ValueType{0}, ChoicesParameter::ValueType{1}, ChoicesParameter::ValueType{2}, ChoicesParameter::ValueType{3});
  const usize tupleCount = GENERATE(usize{7}, usize{8}, usize{9});
  CAPTURE(mode, tupleCount);
  DataStructure dataStructure;
  CreateVertexTupleValidationInput(dataStructure, tupleCount);
  const auto initialSize = dataStructure.getSize();
  const PartitionGeometryFilter filter;
  IFilter::PreflightResult preflightResult;
  REQUIRE_NOTHROW(preflightResult = filter.preflight(dataStructure, CreateVertexTupleValidationArguments(mode)));
  if(tupleCount == 8)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors().size() == 1);
    const auto& error = preflightResult.output_actions.errors()[0];
    CHECK(error.code == -3043);
    CHECK(error.message.find(k_SelectedTupleGeometryPath.toString()) != std::string::npos);
    CHECK(error.message.find(k_SelectedVertexTupleMatrixPath.toString()) != std::string::npos);
    CHECK(error.message.find(fmt::format("has {} tuples", tupleCount)) != std::string::npos);
    CHECK(error.message.find("has 8 vertices") != std::string::npos);
    CHECK(error.message.find("one tuple per geometry vertex") != std::string::npos);
    CHECK(error.message.find(filter.humanName() + ":") == std::string::npos);
  }
  CHECK(dataStructure.getSize() == initialSize);
  CHECK_FALSE(dataStructure.containsData(k_SelectedVertexTupleMatrixPath.createChildPath("PartitionIds")));
  CHECK_FALSE(dataStructure.containsData(k_SelectedVertexTupleMatrixPath.getParent().createChildPath("PartitionData")));
  CHECK_FALSE(dataStructure.containsData(DataPath({"CreatedTuplePartitionGrid"})));
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Rejects unsupported active vertex mask kinds", "[Plugins][PartitionGeometryFilter]")
{
  unit_test::LoadPlugins();
  const auto mode = GENERATE(ChoicesParameter::ValueType{0}, ChoicesParameter::ValueType{1}, ChoicesParameter::ValueType{2}, ChoicesParameter::ValueType{3});
  const bool useStringArray = GENERATE(false, true);
  CAPTURE(mode, useStringArray);
  DataStructure dataStructure;
  CreateVertexTupleValidationInput(dataStructure, 8);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(k_SelectedVertexTupleMatrixPath));
  const auto& parent = dataStructure.getDataRefAs<AttributeMatrix>(k_SelectedVertexTupleMatrixPath);
  const DataPath maskPath = k_SelectedVertexTupleMatrixPath.createChildPath("RejectedMask");
  if(useStringArray)
  {
    REQUIRE(StringArray::CreateWithValues(dataStructure, maskPath.getTargetName(), parent.getShape(), std::vector<std::string>(8, "true"), parent.getId()) != nullptr);
  }
  else
  {
    auto* listsPtr = NeighborList<int32>::Create(dataStructure, maskPath.getTargetName(), parent.getShape(), parent.getId());
    REQUIRE(listsPtr != nullptr);
    for(usize index = 0; index < parent.getNumberOfTuples(); index++)
    {
      listsPtr->setList(static_cast<int32>(index), std::vector<int32>{1});
    }
    REQUIRE(listsPtr->getTupleShape() == parent.getShape());
  }
  auto args = CreateVertexTupleValidationArguments(mode);
  args.insertOrAssign(PartitionGeometryFilter::k_UseVertexMask_Key, true);
  args.insertOrAssign(PartitionGeometryFilter::k_VertexMaskPath_Key, maskPath);
  const auto initialPaths = dataStructure.getAllDataPaths();
  const auto initialNextId = dataStructure.getNextId();
  IFilter::PreflightResult preflightResult;
  REQUIRE_NOTHROW(preflightResult = PartitionGeometryFilter().preflight(dataStructure, args));
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors().size() == 1);
  const auto& error = preflightResult.output_actions.errors().front();
  CHECK(error.code == -3044);
  CHECK(error.message.find(maskPath.toString()) != std::string::npos);
  CHECK(error.message.find(useStringArray ? "StringArray" : "NeighborList<int32>") != std::string::npos);
  CHECK(error.message.find("scalar Boolean DataArray") != std::string::npos);
  CHECK(error.message.find("Select a scalar Boolean DataArray") != std::string::npos);
  CHECK(dataStructure.getAllDataPaths() == initialPaths);
  CHECK(dataStructure.getNextId() == initialNextId);
  CHECK_FALSE(dataStructure.containsData(k_SelectedVertexTupleMatrixPath.createChildPath("PartitionIds")));
  CHECK_FALSE(dataStructure.containsData(k_SelectedVertexTupleMatrixPath.getParent().createChildPath("PartitionData")));
  CHECK_FALSE(dataStructure.containsData(DataPath({"CreatedTuplePartitionGrid"})));
  if(useStringArray)
  {
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<StringArray>(maskPath));
    CHECK(dataStructure.getDataRefAs<StringArray>(maskPath)[0] == "true");
  }
  else
  {
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<NeighborList<int32>>(maskPath));
    CHECK(dataStructure.getDataRefAs<NeighborList<int32>>(maskPath).getList(0) == std::vector<int32>{1});
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Inactive mask selections and active Boolean arrays pass preflight", "[Plugins][PartitionGeometryFilter]")
{
  unit_test::LoadPlugins();
  const usize maskKind = GENERATE(usize{0}, usize{1}, usize{2}, usize{3}, usize{4});
  CAPTURE(maskKind);
  DataStructure dataStructure;
  CreateVertexTupleValidationInput(dataStructure, 8);
  const DataPath maskPath({"OptionalMask"});
  if(maskKind == 0)
  {
    REQUIRE(StringArray::CreateWithValues(dataStructure, maskPath.getTargetName(), {1}, {"unused"}) != nullptr);
  }
  else if(maskKind == 1)
  {
    REQUIRE(NeighborList<int32>::Create(dataStructure, maskPath.getTargetName(), {1}) != nullptr);
  }
  else if(maskKind >= 3)
  {
    auto maskStorePtr = data_store_utilities::CreateDataStore<bool>(dataStructure, maskPath, {8}, {1});
    auto* maskPtr = BoolArrayType::Create(dataStructure, maskPath.getTargetName(), maskStorePtr);
    REQUIRE(maskPtr != nullptr);
    maskPtr->fill(true);
  }
  auto args = CreateVertexTupleValidationArguments(0);
  args.insertOrAssign(PartitionGeometryFilter::k_UseVertexMask_Key, maskKind == 4);
  args.insertOrAssign(PartitionGeometryFilter::k_VertexMaskPath_Key, maskPath);
  const auto initialPaths = dataStructure.getAllDataPaths();
  IFilter::PreflightResult preflightResult;
  REQUIRE_NOTHROW(preflightResult = PartitionGeometryFilter().preflight(dataStructure, args));
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  CHECK(dataStructure.getAllDataPaths() == initialPaths);
  CHECK_FALSE(dataStructure.containsData(k_SelectedVertexTupleMatrixPath.createChildPath("PartitionIds")));
  CHECK_FALSE(dataStructure.containsData(DataPath({"CreatedTuplePartitionGrid"})));
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Geometry errors precede vertex mask kind errors", "[Plugins][PartitionGeometryFilter]")
{
  unit_test::LoadPlugins();
  const usize geometryKind = GENERATE(usize{0}, usize{1}, usize{2});
  const bool tupleMismatch = GENERATE(false, true);
  const bool useStringArray = GENERATE(false, true);
  CAPTURE(geometryKind, tupleMismatch, useStringArray);
  DataStructure dataStructure;
  const usize tupleCount = tupleMismatch ? 7 : 8;
  Arguments args;
  if(geometryKind == 0)
  {
    CreateVertexTupleValidationInput(dataStructure, tupleCount);
    args = CreateVertexTupleValidationArguments(0);
  }
  else
  {
    CreateCellTupleValidationInput(dataStructure, geometryKind == 2, tupleCount);
    args = CreateCellTupleValidationArguments(0);
  }
  const DataPath maskPath({"RejectedMask"});
  if(useStringArray)
  {
    REQUIRE(StringArray::CreateWithValues(dataStructure, maskPath.getTargetName(), {8}, std::vector<std::string>(8, "true")) != nullptr);
  }
  else
  {
    REQUIRE(NeighborList<int32>::Create(dataStructure, maskPath.getTargetName(), {8}) != nullptr);
  }
  args.insertOrAssign(PartitionGeometryFilter::k_UseVertexMask_Key, true);
  args.insertOrAssign(PartitionGeometryFilter::k_VertexMaskPath_Key, maskPath);
  const auto initialPaths = dataStructure.getAllDataPaths();
  IFilter::PreflightResult preflightResult;
  REQUIRE_NOTHROW(preflightResult = PartitionGeometryFilter().preflight(dataStructure, args));
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors().size() == 1);
  constexpr std::array<int32, 3> k_TupleErrorCodes = {-3043, -3009, -3010};
  int32 expectedCode = -3019;
  if(tupleMismatch)
  {
    expectedCode = k_TupleErrorCodes.at(geometryKind);
  }
  else if(geometryKind == 0)
  {
    expectedCode = -3044;
  }
  CHECK(preflightResult.output_actions.errors().front().code == expectedCode);
  CHECK(dataStructure.getAllDataPaths() == initialPaths);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Vertex tuple and partition Z count errors are distinct", "[Plugins][PartitionGeometryFilter]")
{
  unit_test::LoadPlugins();
  DataStructure vertexDataStructure;
  CreateVertexTupleValidationInput(vertexDataStructure, 7);
  const auto vertexPreflight = PartitionGeometryFilter().preflight(vertexDataStructure, CreateVertexTupleValidationArguments(0));
  SIMPLNX_RESULT_REQUIRE_INVALID(vertexPreflight.output_actions);
  REQUIRE(vertexPreflight.output_actions.errors().size() == 1);
  CHECK(vertexPreflight.output_actions.errors()[0].code == -3043);

  DataStructure imageDataStructure;
  CreateCellTupleValidationInput(imageDataStructure, false, 8);
  Arguments imageArgs = CreateCellTupleValidationArguments(0);
  imageArgs.insertOrAssign(PartitionGeometryFilter::k_NumberOfCellsPerAxis_Key, std::vector<int32>{2, 2, 0});
  const auto imagePreflight = PartitionGeometryFilter().preflight(imageDataStructure, imageArgs);
  SIMPLNX_RESULT_REQUIRE_INVALID(imagePreflight.output_actions);
  for(const auto& error : imagePreflight.output_actions.errors())
  {
    CHECK(error.code == k_NumberBelowLowerBound);
    CHECK(error.message == "Number Of Cells Per Axis (Z) must be greater than or equal to 1. The value is 0.");
  }
  CHECK(vertexPreflight.output_actions.errors()[0].code != imagePreflight.output_actions.errors()[0].code);
  unit_test::CheckArraysInheritTupleDims(vertexDataStructure);
  unit_test::CheckArraysInheritTupleDims(imageDataStructure);
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Mode errors precede image tuple validation", "[Plugins][PartitionGeometryFilter]")
{
  unit_test::LoadPlugins();
  const auto mode = GENERATE(ChoicesParameter::ValueType{1}, ChoicesParameter::ValueType{2});
  const usize axis = GENERATE(usize{0}, usize{1}, usize{2});
  CAPTURE(mode, axis);
  DataStructure dataStructure;
  CreateCellTupleValidationInput(dataStructure, false, 7);
  Arguments args = CreateCellTupleValidationArguments(mode);
  std::vector<float32> invalidValues = {1.0F, 1.0F, 1.0F};
  if(mode == static_cast<ChoicesParameter::ValueType>(PartitionGeometryFilter::PartitioningMode::Advanced))
  {
    invalidValues[axis] = -1.0F;
    args.insertOrAssign(PartitionGeometryFilter::k_CellLength_Key, invalidValues);
  }
  else
  {
    invalidValues[axis] = 3.0F;
    args.insertOrAssign(PartitionGeometryFilter::k_MinGridCoord_Key, invalidValues);
  }
  const auto preflightResult = PartitionGeometryFilter().preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors().size() == 1);
  const int32 expectedError = mode == static_cast<ChoicesParameter::ValueType>(PartitionGeometryFilter::PartitioningMode::Advanced) ? k_NumberBelowLowerBound : -3006 - static_cast<int32>(axis);
  CHECK(preflightResult.output_actions.errors()[0].code == expectedError);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Basic", "[Plugins][PartitionGeometryFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  unit_test::LoadPlugins();

  const std::string partitionIdsArrayName = "PartitioningSchemeIds";
  const DataPath existingPSGeometryPath = {{"ExemplaryPSDataContainer"}};

  std::vector<std::filesystem::path> filePaths = {k_ImageGeomTestFilePath,       k_RectGridGeomTestFilePath,    k_TriangleGeomTestFilePath,   k_TriangleGeomTestFilePath,  k_EdgeGeomTestFilePath,
                                                  k_EdgeGeomTestFilePath,        k_VertexGeomTestFilePath,      k_VertexGeomTestFilePath,     k_QuadGeomTestFilePath,      k_QuadGeomTestFilePath,
                                                  k_TetrahedralGeomTestFilePath, k_TetrahedralGeomTestFilePath, k_HexahedralGeomTestFilePath, k_HexahedralGeomTestFilePath};
  std::vector<IntVec3Type> partitionDimensions = {{5, 5, 5},   {5, 5, 5},  {5, 4, 4},  {5, 4, 4},    {4, 4, 4},    {4, 4, 4}, {20, 10, 5},
                                                  {20, 10, 5}, {10, 5, 3}, {10, 5, 3}, {100, 45, 8}, {100, 45, 8}, {6, 7, 8}, {6, 7, 8}};
  std::vector<std::string> amNames = {"CellData",   "CellData",   "VertexData", "VertexData", "VertexData", "VertexData", "VertexData",
                                      "VertexData", "VertexData", "VertexData", "VertexData", "VertexData", "VertexData", "VertexData"};
  std::vector<std::string> maskArrayNames = {"", "", "", "Mask", "", "Mask", "", "Mask", "", "Mask", "", "Mask", "", "Mask"};
  std::vector<std::string> exemplaryArrayNames = {"ExemplaryPartitioningSchemeIds", "ExemplaryPartitioningSchemeIds",       "ExemplaryPartitioningSchemeIds", "MaskedExemplaryPartitioningSchemeIds",
                                                  "ExemplaryPartitioningSchemeIds", "MaskedExemplaryPartitioningSchemeIds", "ExemplaryPartitioningSchemeIds", "MaskedExemplaryPartitioningSchemeIds",
                                                  "ExemplaryPartitioningSchemeIds", "MaskedExemplaryPartitioningSchemeIds", "ExemplaryPartitioningSchemeIds", "MaskedExemplaryPartitioningSchemeIds",
                                                  "ExemplaryPartitioningSchemeIds", "MaskedExemplaryPartitioningSchemeIds"};
  size_t lastIndex = 13;
  size_t index = GENERATE(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13);

  SECTION("BasicPartitionArguments")
  {
    // Parallel parameter vectors must describe the same number of geometry scenarios.
    REQUIRE(filePaths.size() > index);
    REQUIRE(partitionDimensions.size() > index);
    REQUIRE(amNames.size() > index);
    REQUIRE(maskArrayNames.size() > index);
    REQUIRE(exemplaryArrayNames.size() > index);

    // The first geometry acquires the shared extracted fixture directory.
    if(index == 0)
    {
      SFileSentinel = std::make_shared<FileSentinelType>(nx::core::unit_test::k_TestFilesDir, "PartitionGeometryTest.tar.gz", "PartitionGeometryTest");
    }

    std::cout << "Basic Partition Arguments: " << filePaths[index] << '\n';
    const IntVec3Type& numOfPartitionsPerAxis = partitionDimensions[index];
    const DataPath inputGeometryPath = {{"DataContainer"}};
    DataPath attrMatrixPath = {{"DataContainer", amNames[index]}};

    DataStructure dataStructure;
    {
      const ReadDREAM3DFilter importD3DFilter;
      Arguments importD3DArgs;
      importD3DArgs.insert(ReadDREAM3DFilter::k_ImportFileData, Dream3dImportParameter::ImportData(filePaths[index]));
      // Preflight must accept the selected geometry and partition mode.
      auto executeResult = importD3DFilter.execute(dataStructure, importD3DArgs);
      SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
    }

    {
      DataPath maskPath;
      std::optional<DataPath> optMaskPath = std::nullopt;
      if(!maskArrayNames[index].empty())
      {
        maskPath = DataPath({"DataContainer", amNames[index], "Mask"});
        optMaskPath = {maskPath};
      }
      Arguments partitionGeometryArgs = CreateBasicPartitionGeometryArguments(inputGeometryPath, attrMatrixPath, partitionIdsArrayName, numOfPartitionsPerAxis, optMaskPath);

      const PartitionGeometryFilter filter;
      // Execution must create partition identifiers for the selected geometry.
      auto executeResult = scope.executeFilter(filter, dataStructure, partitionGeometryArgs);
      SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

      attrMatrixPath = partitionGeometryArgs.value<DataPath>(PartitionGeometryFilter::k_InputGeometryCellAttributeMatrixPath_Key);
    }

    const Int32ArrayType& partitionIds = dataStructure.getDataRefAs<Int32ArrayType>(attrMatrixPath.createChildPath(partitionIdsArrayName));
    const Int32ArrayType& exemplaryPartitionIds = dataStructure.getDataRefAs<Int32ArrayType>(attrMatrixPath.createChildPath(exemplaryArrayNames[index]));

    REQUIRE(partitionIds.getSize() == exemplaryPartitionIds.getSize());

    const AbstractDataStore<int32>& partitionIdsStore = partitionIds.getDataStoreRef();
    const AbstractDataStore<int32>& exemplaryPartitionIdsStore = exemplaryPartitionIds.getDataStoreRef();
    for(size_t i = 0; i < partitionIds.getSize(); i++)
    {
      const int32_t partitionId = partitionIdsStore[i];
      const int32_t exemplaryId = exemplaryPartitionIdsStore[i];
      REQUIRE(partitionId == exemplaryId);
    }

    // The final geometry releases and removes the shared extracted fixtures.
    if(index == lastIndex)
    {
      SFileSentinel = nullptr;
    }

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Advanced", "[Plugins][PartitionGeometryFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  unit_test::LoadPlugins();

  const std::string partitionIdsArrayName = "PartitioningSchemeIds";
  const DataPath existingPSGeometryPath = {{"ExemplaryPSDataContainer"}};

  std::vector<std::filesystem::path> filePaths = {k_ImageGeomTestFilePath,  k_RectGridGeomTestFilePath, k_TriangleGeomTestFilePath,    k_EdgeGeomTestFilePath,
                                                  k_VertexGeomTestFilePath, k_QuadGeomTestFilePath,     k_TetrahedralGeomTestFilePath, k_HexahedralGeomTestFilePath};
  std::vector<IntVec3Type> partitionDimensions = {{5, 5, 5}, {5, 5, 5}, {5, 4, 4}, {4, 4, 4}, {20, 10, 5}, {10, 5, 3}, {100, 45, 8}, {6, 7, 8}};
  std::vector<FloatVec3Type> partitionOrigins = {{-10, 5, 2},
                                                 {0, 0, 0},
                                                 {-0.997462, -0.997462, -0.00001},
                                                 {-0.997462, -0.997462, -0.00001},
                                                 {-0.997462, -0.997462, -0.00001},
                                                 {-0.997462, -0.997462, -0.00001},
                                                 {-0.997462, -0.997462, -0.00001},
                                                 {0.9999989867210388, 0.9999989867210388, 1.5499989986419678}};
  std::vector<FloatVec3Type> partitionSpacing = {{5, 5, 5},
                                                 {6, 6, 6},
                                                 {0.398984, 0.49873, 0.247939},
                                                 {0.49873, 0.49873, 0.247939},
                                                 {0.099746, 0.199492, 0.198351},
                                                 {0.199492, 0.398984, 0.330585333333333},
                                                 {0.0199492, 0.044331555555556, 0.12397},
                                                 {1.105000376701355, 0.2857145667076111, 0.2500002384185791}};
  std::vector<std::string> amNames = {"CellData", "CellData", "VertexData", "VertexData", "VertexData", "VertexData", "VertexData", "VertexData"};
  // std::vector<std::string> maskArrayNames = {"", "", "", "Mask", "", "Mask", "", "Mask", "", "Mask", "", "Mask", "", "Mask"};
  std::vector<std::string> exemplaryArrayNames = {"ExemplaryPartitioningSchemeIds", "ExemplaryPartitioningSchemeIds", "ExemplaryPartitioningSchemeIds", "ExemplaryPartitioningSchemeIds",
                                                  "ExemplaryPartitioningSchemeIds", "ExemplaryPartitioningSchemeIds", "ExemplaryPartitioningSchemeIds", "ExemplaryPartitioningSchemeIds"};
  size_t lastIndex = 7;
  size_t index = GENERATE(0, 1, 2, 3, 4, 5, 6, 7);

  SECTION("BasicPartitionArguments")
  {
    // Parallel parameter vectors must describe the same number of geometry scenarios.
    REQUIRE(filePaths.size() == lastIndex + 1);
    REQUIRE(partitionDimensions.size() == lastIndex + 1);
    REQUIRE(amNames.size() == lastIndex + 1);
    //  REQUIRE(maskArrayNames.size() == lastIndex + 1);
    REQUIRE(exemplaryArrayNames.size() == lastIndex + 1);
    REQUIRE(partitionOrigins.size() == lastIndex + 1);
    REQUIRE(partitionSpacing.size() == lastIndex + 1);

    // The first geometry acquires the shared extracted fixture directory.
    if(index == 0)
    {
      SFileSentinel = std::make_shared<FileSentinelType>(nx::core::unit_test::k_TestFilesDir, "PartitionGeometryTest.tar.gz", "PartitionGeometryTest");
    }

    std::cout << "Basic Partition Arguments: " << filePaths[index] << '\n';
    const IntVec3Type& numOfPartitionsPerAxis = partitionDimensions[index];
    const DataPath inputGeometryPath = {{"DataContainer"}};
    DataPath attrMatrixPath = {{"DataContainer", amNames[index]}};

    DataStructure dataStructure;
    {
      const ReadDREAM3DFilter importD3DFilter;
      Arguments importD3DArgs;
      importD3DArgs.insert(ReadDREAM3DFilter::k_ImportFileData, Dream3dImportParameter::ImportData(filePaths[index]));
      // Execute the filter and check result
      auto executeResult = importD3DFilter.execute(dataStructure, importD3DArgs);
      SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
    }

    {
      Arguments partitionGeometryArgs =
          CreateAdvancedPartitionGeometryArguments(inputGeometryPath, attrMatrixPath, partitionIdsArrayName, numOfPartitionsPerAxis, partitionOrigins[index], partitionSpacing[index]);

      const PartitionGeometryFilter filter;
      // Execution must create partition identifiers for the selected geometry.
      auto executeResult = scope.executeFilter(filter, dataStructure, partitionGeometryArgs);
      SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

      attrMatrixPath = partitionGeometryArgs.value<DataPath>(PartitionGeometryFilter::k_InputGeometryCellAttributeMatrixPath_Key);
    }

    const Int32ArrayType& partitionIds = dataStructure.getDataRefAs<Int32ArrayType>(attrMatrixPath.createChildPath(partitionIdsArrayName));
    const Int32ArrayType& exemplaryPartitionIds = dataStructure.getDataRefAs<Int32ArrayType>(attrMatrixPath.createChildPath(exemplaryArrayNames[index]));

    REQUIRE(partitionIds.getSize() == exemplaryPartitionIds.getSize());

    const AbstractDataStore<int32>& partitionIdsStore = partitionIds.getDataStoreRef();
    const AbstractDataStore<int32>& exemplaryPartitionIdsStore = exemplaryPartitionIds.getDataStoreRef();
    for(size_t i = 0; i < partitionIds.getSize(); i++)
    {
      const int32_t partitionId = partitionIdsStore[i];
      const int32_t exemplaryId = exemplaryPartitionIdsStore[i];
      REQUIRE(partitionId == exemplaryId);
    }

    // The final geometry releases and removes the shared extracted fixtures.
    if(index == lastIndex)
    {
      SFileSentinel = nullptr;
    }

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Bounding Box", "[Plugins][PartitionGeometryFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  unit_test::LoadPlugins();

  const std::string partitionIdsArrayName = "PartitioningSchemeIds";
  const DataPath existingPSGeometryPath = {{"ExemplaryPSDataContainer"}};

  std::vector<std::filesystem::path> filePaths = {k_ImageGeomTestFilePath,  k_RectGridGeomTestFilePath, k_TriangleGeomTestFilePath,    k_EdgeGeomTestFilePath,
                                                  k_VertexGeomTestFilePath, k_QuadGeomTestFilePath,     k_TetrahedralGeomTestFilePath, k_HexahedralGeomTestFilePath};
  std::vector<IntVec3Type> partitionDimensions = {{5, 5, 5}, {5, 5, 5}, {5, 4, 4}, {4, 4, 4}, {20, 10, 5}, {10, 5, 3}, {100, 45, 8}, {6, 7, 8}};
  std::vector<FloatVec3Type> lowerLeftCoords = {{-10, 5, 2},
                                                {0, 0, 0},
                                                {-0.997462, -0.997462, -0.00001},
                                                {-0.997462, -0.997462, -0.00001},
                                                {-0.997462, -0.997462, -0.00001},
                                                {-0.997462, -0.997462, -0.00001},
                                                {-0.997462, -0.997462, -0.00001},
                                                {0.9999989867210388, 0.9999989867210388, 1.5499989986419678}};
  std::vector<FloatVec3Type> upperRightCoords = {{15, 30, 27},
                                                 {30, 30, 30},
                                                 {0.997463, 0.997462, 0.991746},
                                                 {0.997462, 0.997462, 0.991746},
                                                 {0.997462, 0.997458, 0.991745},
                                                 {0.997462, 0.997462, 0.991746},
                                                 {0.997458, 0.99746, 0.99175},
                                                 {7.630001068115234, 3.0000009536743164, 3.5500009059906006}};
  std::vector<std::string> amNames = {"CellData", "CellData", "VertexData", "VertexData", "VertexData", "VertexData", "VertexData", "VertexData"};
  std::vector<std::string> exemplaryArrayNames = {"ExemplaryPartitioningSchemeIds", "ExemplaryPartitioningSchemeIds", "ExemplaryPartitioningSchemeIds", "ExemplaryPartitioningSchemeIds",
                                                  "ExemplaryPartitioningSchemeIds", "ExemplaryPartitioningSchemeIds", "ExemplaryPartitioningSchemeIds", "ExemplaryPartitioningSchemeIds"};
  size_t lastIndex = 7;
  size_t index = GENERATE(0, 1, 2, 3, 4, 5, 6, 7);

  SECTION("BasicPartitionArguments")
  {
    // Parallel parameter vectors must describe the same number of geometry scenarios.
    REQUIRE(filePaths.size() == lastIndex + 1);
    REQUIRE(partitionDimensions.size() == lastIndex + 1);
    REQUIRE(amNames.size() == lastIndex + 1);
    REQUIRE(exemplaryArrayNames.size() == lastIndex + 1);
    REQUIRE(lowerLeftCoords.size() == lastIndex + 1);
    REQUIRE(upperRightCoords.size() == lastIndex + 1);

    // The first geometry acquires the shared extracted fixture directory.
    if(index == 0)
    {
      SFileSentinel = std::make_shared<FileSentinelType>(nx::core::unit_test::k_TestFilesDir, "PartitionGeometryTest.tar.gz", "PartitionGeometryTest");
    }

    std::cout << "Basic Partition Arguments: " << filePaths[index] << '\n';
    const IntVec3Type& numOfPartitionsPerAxis = partitionDimensions[index];
    const DataPath inputGeometryPath = {{"DataContainer"}};
    DataPath attrMatrixPath = {{"DataContainer", amNames[index]}};

    DataStructure dataStructure;
    {
      const ReadDREAM3DFilter importD3DFilter;
      Arguments importD3DArgs;
      importD3DArgs.insert(ReadDREAM3DFilter::k_ImportFileData, Dream3dImportParameter::ImportData(filePaths[index]));
      // Execute the filter and check result
      auto executeResult = importD3DFilter.execute(dataStructure, importD3DArgs);
      SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
    }

    {
      Arguments partitionGeometryArgs =
          CreateBoundingBoxPartitionGeometryArguments(inputGeometryPath, attrMatrixPath, partitionIdsArrayName, numOfPartitionsPerAxis, lowerLeftCoords[index], upperRightCoords[index]);

      const PartitionGeometryFilter filter;
      // Execution must create partition identifiers for the selected geometry.
      auto executeResult = scope.executeFilter(filter, dataStructure, partitionGeometryArgs);
      SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

      attrMatrixPath = partitionGeometryArgs.value<DataPath>(PartitionGeometryFilter::k_InputGeometryCellAttributeMatrixPath_Key);
    }

    const Int32ArrayType& partitionIds = dataStructure.getDataRefAs<Int32ArrayType>(attrMatrixPath.createChildPath(partitionIdsArrayName));
    const Int32ArrayType& exemplaryPartitionIds = dataStructure.getDataRefAs<Int32ArrayType>(attrMatrixPath.createChildPath(exemplaryArrayNames[index]));

    REQUIRE(partitionIds.getSize() == exemplaryPartitionIds.getSize());

    const AbstractDataStore<int32>& partitionIdsStore = partitionIds.getDataStoreRef();
    const AbstractDataStore<int32>& exemplaryPartitionIdsStore = exemplaryPartitionIds.getDataStoreRef();
    for(size_t i = 0; i < partitionIds.getSize(); i++)
    {
      const int32_t partitionId = partitionIdsStore[i];
      const int32_t exemplaryId = exemplaryPartitionIdsStore[i];
      REQUIRE(partitionId == exemplaryId);
    }

    // The final geometry releases and removes the shared extracted fixtures.
    if(index == lastIndex)
    {
      SFileSentinel = nullptr;
    }

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Valid filter execution", "[Plugins][PartitionGeometryFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "PartitionGeometryTest.tar.gz", "PartitionGeometryTest");

  Arguments partitionGeometryArgs;
  Arguments importD3DArgs;

  const std::string partitionIdsArrayName = "PartitioningSchemeIds";
  const DataPath existingPSGeometryPath = {{"ExemplaryPSDataContainer"}};
  std::string exemplaryArrayName;

  SECTION("Test Existing Partitioning Scheme Image Geometry")
  {
    const DataPath inputGeometryPath = {{"DataContainer"}};
    const DataPath attrMatrixPath = {{"DataContainer", "CellData"}};
    exemplaryArrayName = "ExemplaryPartitioningSchemeIds";

    partitionGeometryArgs = CreateExistingPartitioningSchemeGeometryArguments(inputGeometryPath, attrMatrixPath, partitionIdsArrayName, existingPSGeometryPath);
    importD3DArgs.insert(ReadDREAM3DFilter::k_ImportFileData, Dream3dImportParameter::ImportData(k_ImageGeomTestFilePath));
  }

  SECTION("Test Existing Partitioning Scheme Rect Grid Geometry")
  {
    const DataPath inputGeometryPath = {{"DataContainer"}};
    const DataPath attrMatrixPath = {{"DataContainer", "CellData"}};
    exemplaryArrayName = "ExemplaryPartitioningSchemeIds";

    partitionGeometryArgs = CreateExistingPartitioningSchemeGeometryArguments(inputGeometryPath, attrMatrixPath, partitionIdsArrayName, existingPSGeometryPath);
    importD3DArgs.insert(ReadDREAM3DFilter::k_ImportFileData, Dream3dImportParameter::ImportData(k_RectGridGeomTestFilePath));
  }

  SECTION("Test Existing Partitioning Scheme Triangle Geometry")
  {
    const DataPath inputGeometryPath = {{"DataContainer"}};
    const DataPath attrMatrixPath = {{"DataContainer", "VertexData"}};
    exemplaryArrayName = "ExemplaryPartitioningSchemeIds";

    partitionGeometryArgs = CreateExistingPartitioningSchemeGeometryArguments(inputGeometryPath, attrMatrixPath, partitionIdsArrayName, existingPSGeometryPath);
    importD3DArgs.insert(ReadDREAM3DFilter::k_ImportFileData, Dream3dImportParameter::ImportData(k_TriangleGeomTestFilePath));
  }

  SECTION("Test Existing Partitioning Scheme Edge Geometry")
  {
    const DataPath inputGeometryPath = {{"DataContainer"}};
    const DataPath attrMatrixPath = {{"DataContainer", "VertexData"}};
    exemplaryArrayName = "ExemplaryPartitioningSchemeIds";

    partitionGeometryArgs = CreateExistingPartitioningSchemeGeometryArguments(inputGeometryPath, attrMatrixPath, partitionIdsArrayName, existingPSGeometryPath);
    importD3DArgs.insert(ReadDREAM3DFilter::k_ImportFileData, Dream3dImportParameter::ImportData(k_EdgeGeomTestFilePath));
  }

  SECTION("Test Existing Partitioning Scheme Vertex Geometry")
  {
    const DataPath inputGeometryPath = {{"DataContainer"}};
    const DataPath attrMatrixPath = {{"DataContainer", "VertexData"}};
    exemplaryArrayName = "ExemplaryPartitioningSchemeIds";

    partitionGeometryArgs = CreateExistingPartitioningSchemeGeometryArguments(inputGeometryPath, attrMatrixPath, partitionIdsArrayName, existingPSGeometryPath);
    importD3DArgs.insert(ReadDREAM3DFilter::k_ImportFileData, Dream3dImportParameter::ImportData(k_VertexGeomTestFilePath));
  }

  SECTION("Test Existing Partitioning Scheme Quad Geometry")
  {
    const DataPath inputGeometryPath = {{"DataContainer"}};
    const DataPath attrMatrixPath = {{"DataContainer", "VertexData"}};
    exemplaryArrayName = "ExemplaryPartitioningSchemeIds";

    partitionGeometryArgs = CreateExistingPartitioningSchemeGeometryArguments(inputGeometryPath, attrMatrixPath, partitionIdsArrayName, existingPSGeometryPath);
    importD3DArgs.insert(ReadDREAM3DFilter::k_ImportFileData, Dream3dImportParameter::ImportData(k_QuadGeomTestFilePath));
  }

  SECTION("Test Existing Partitioning Scheme Tetrahedral Geometry")
  {
    const DataPath inputGeometryPath = {{"DataContainer"}};
    const DataPath attrMatrixPath = {{"DataContainer", "VertexData"}};
    exemplaryArrayName = "ExemplaryPartitioningSchemeIds";

    partitionGeometryArgs = CreateExistingPartitioningSchemeGeometryArguments(inputGeometryPath, attrMatrixPath, partitionIdsArrayName, existingPSGeometryPath);
    importD3DArgs.insert(ReadDREAM3DFilter::k_ImportFileData, Dream3dImportParameter::ImportData(k_TetrahedralGeomTestFilePath));
  }

  SECTION("Test Existing Partitioning Scheme Hexahedral Geometry")
  {
    const DataPath inputGeometryPath = {{"DataContainer"}};
    const DataPath attrMatrixPath = {{"DataContainer", "VertexData"}};
    exemplaryArrayName = "ExemplaryPartitioningSchemeIds";

    partitionGeometryArgs = CreateExistingPartitioningSchemeGeometryArguments(inputGeometryPath, attrMatrixPath, partitionIdsArrayName, existingPSGeometryPath);
    importD3DArgs.insert(ReadDREAM3DFilter::k_ImportFileData, Dream3dImportParameter::ImportData(k_HexahedralGeomTestFilePath));
  }

  const ReadDREAM3DFilter importD3DFilter;
  DataStructure dataStructure;
  const PartitionGeometryFilter filter;

  // Preflight must accept the selected geometry and partition mode.
  auto executeResult = importD3DFilter.execute(dataStructure, importD3DArgs);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  // Execution must create partition identifiers for the selected geometry.
  executeResult = scope.executeFilter(filter, dataStructure, partitionGeometryArgs);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  const auto attrMatrixPath = partitionGeometryArgs.value<DataPath>(PartitionGeometryFilter::k_InputGeometryCellAttributeMatrixPath_Key);

  const Int32ArrayType& partitionIds = dataStructure.getDataRefAs<Int32ArrayType>(attrMatrixPath.createChildPath(partitionIdsArrayName));
  const Int32ArrayType& exemplaryPartitionIds = dataStructure.getDataRefAs<Int32ArrayType>(attrMatrixPath.createChildPath(exemplaryArrayName));

  REQUIRE(partitionIds.getSize() == exemplaryPartitionIds.getSize());

  const AbstractDataStore<int32>& partitionIdsStore = partitionIds.getDataStoreRef();
  const AbstractDataStore<int32>& exemplaryPartitionIdsStore = exemplaryPartitionIds.getDataStoreRef();
  for(size_t i = 0; i < partitionIds.getSize(); i++)
  {
    const int32_t partitionId = partitionIdsStore[i];
    const int32_t exemplaryId = exemplaryPartitionIdsStore[i];
    REQUIRE(partitionId == exemplaryId);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Invalid filter execution")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "PartitionGeometryTest.tar.gz", "PartitionGeometryTest");

  Arguments partitionGeometryArgs;
  Arguments importD3DArgs;

  const std::string partitionIdsArrayName = "PartitioningSchemeIds";
  const DataPath existingPSGeometryPath = {{"ExemplaryPSDataContainer"}};
  int expectedErrorCode = -1;

  SECTION("Test Planal XY Node Geometry")
  {
    const IntVec3Type numOfPartitionsPerAxis = {3, 3, 3};
    const DataPath inputGeometryPath = {{"VertexDataContainer"}};
    const DataPath attrMatrixPath = {{"VertexDataContainer", "AttributeMatrix"}};
    expectedErrorCode = -3042;

    partitionGeometryArgs = CreateBasicPartitionGeometryArguments(inputGeometryPath, attrMatrixPath, partitionIdsArrayName, numOfPartitionsPerAxis, {});
    importD3DArgs.insert(ReadDREAM3DFilter::k_ImportFileData, Dream3dImportParameter::ImportData(k_PlanalXYNodeGeomTestFilePath));
  }
  SECTION("Test Planal XZ Node Geometry")
  {
    const IntVec3Type numOfPartitionsPerAxis = {3, 3, 3};
    const DataPath inputGeometryPath = {{"VertexDataContainer"}};
    const DataPath attrMatrixPath = {{"VertexDataContainer", "AttributeMatrix"}};
    expectedErrorCode = -3041;

    partitionGeometryArgs = CreateBasicPartitionGeometryArguments(inputGeometryPath, attrMatrixPath, partitionIdsArrayName, numOfPartitionsPerAxis, {});
    importD3DArgs.insert(ReadDREAM3DFilter::k_ImportFileData, Dream3dImportParameter::ImportData(k_PlanalXZNodeGeomTestFilePath));
  }
  SECTION("Test Planal YZ Node Geometry")
  {
    const IntVec3Type numOfPartitionsPerAxis = {3, 3, 3};
    const DataPath inputGeometryPath = {{"VertexDataContainer"}};
    const DataPath attrMatrixPath = {{"VertexDataContainer", "AttributeMatrix"}};
    expectedErrorCode = -3040;

    partitionGeometryArgs = CreateBasicPartitionGeometryArguments(inputGeometryPath, attrMatrixPath, partitionIdsArrayName, numOfPartitionsPerAxis, {});
    importD3DArgs.insert(ReadDREAM3DFilter::k_ImportFileData, Dream3dImportParameter::ImportData(k_PlanalYZNodeGeomTestFilePath));
  }

  const ReadDREAM3DFilter importD3DFilter;
  DataStructure dataStructure;
  const PartitionGeometryFilter filter;

  auto executeResult = importD3DFilter.execute(dataStructure, importD3DArgs);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  executeResult = filter.execute(dataStructure, partitionGeometryArgs);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result)
  REQUIRE(executeResult.result.errors().size() == 1);
  REQUIRE(executeResult.result.errors()[0].code == expectedErrorCode);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Geometry cell tuple count", "[Plugins][PartitionGeometryFilter][TupleCount]")
{
  using FilterType = PartitionGeometryFilter;
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({2, 3, 2});
  REQUIRE(imageGeomPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());
  auto* cellAMPtr = AttributeMatrix::Create(dataStructure, "Cell Data", ShapeType{12}, imageGeomPtr->getId());
  REQUIRE(cellAMPtr != nullptr);
  imageGeomPtr->setCellData(*cellAMPtr);
  auto* partitionGridPtr = ImageGeom::Create(dataStructure, "Existing Grid");
  REQUIRE(partitionGridPtr != nullptr);
  partitionGridPtr->setDimensions({1, 1, 1});
  REQUIRE(partitionGridPtr->setSpacing({2.0F, 3.0F, 2.0F}).valid());

  const usize tuples = GENERATE(usize{0}, usize{11}, usize{12}, usize{13});
  CAPTURE(tuples);
  // The selected matrix is intentionally empty and outside the geometry's Cell Data.
  REQUIRE(AttributeMatrix::Create(dataStructure, "Other Data", ShapeType{tuples}) != nullptr);
  FilterType filter;
  Arguments args;
  args.insertOrAssign(FilterType::k_InputGeometryToPartition_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FilterType::k_InputGeometryCellAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Other Data"})));
  args.insertOrAssign(FilterType::k_PartitioningMode_Key, std::make_any<ChoicesParameter::ValueType>(3));
  args.insertOrAssign(FilterType::k_ExistingPartitionGridPath_Key, std::make_any<DataPath>(DataPath({"Existing Grid"})));
  const auto result = filter.preflight(dataStructure, args);
  if(tuples == 12)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    const auto& errorRef = result.output_actions.errors()[0];
    REQUIRE(errorRef.code == -3045);
    REQUIRE(errorRef.message.find("The selected data 'Other Data'") != std::string::npos);
    REQUIRE(errorRef.message.find(fmt::format("has {} tuples", tuples)) != std::string::npos);
    REQUIRE(errorRef.message.find("selected grid geometry 'Image' has 12 cells") != std::string::npos);
    REQUIRE(errorRef.message.find("Select data with one tuple per geometry cell.") != std::string::npos);
  }
}

TEST_CASE("SimplnxCore::PartitionGeometry: Advanced numeric domain regression", "[SimplnxCore][PartitionGeometry][NumericDomainRed]")
{
  const auto row = GENERATE(0, 1, 2, 3, 4, 5, 6, 7);
  CAPTURE(row);
  DataStructure dataStructure;
  if(row == 3 || row == 4)
  {
    CreateVertexTupleValidationInput(dataStructure, 4);
    auto* geomPtr = dataStructure.getDataAs<VertexGeom>(k_SelectedTupleGeometryPath);
    REQUIRE(geomPtr != nullptr);
    auto resized = geomPtr->getVerticesRef().resizeTuples({4});
    SIMPLNX_RESULT_REQUIRE_VALID(resized);
    auto* matrixPtr = geomPtr->getVertexAttributeMatrix();
    REQUIRE(matrixPtr != nullptr);
    auto matrixResult = matrixPtr->resizeTuples({4});
    SIMPLNX_RESULT_REQUIRE_VALID(matrixResult);
    geomPtr->getVerticesRef()[11] = 1;
  }
  else
  {
    CreateCellTupleValidationInput(dataStructure, row == 5 || row == 7, 8);
  }
  auto args = CreateCellTupleValidationArguments(1);
  if(row == 3 || row == 4)
  {
    args.insertOrAssign(PartitionGeometryFilter::k_InputGeometryCellAttributeMatrixPath_Key, k_SelectedVertexTupleMatrixPath);
  }
  const float32 nan = std::numeric_limits<float32>::quiet_NaN();
  const float32 inf = std::numeric_limits<float32>::infinity();
  const std::vector<VectorFloat32ParameterType::ValueType> values = {{0, 1, 1}, {1, nan, 1}, {1, 1, inf}, {0, 1, 1}, {-1, 1, 1}, {1, 0, 1}, {1, 1, 1}, {1, 1, 1}};
  args.insertOrAssign(PartitionGeometryFilter::k_CellLength_Key, values[row]);
  args.insertOrAssign(PartitionGeometryFilter::k_PartitionGridOrigin_Key, VectorFloat32ParameterType::ValueType{row >= 6 ? nan : 0, 0, 0});
  PartitionGeometryFilter filter;
  auto result = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  CHECK(result.output_actions.errors()[0].code == (row == 0 || row == 3 || row == 4 || row == 5 ? k_NumberBelowLowerBound : k_NumberNotFinite));
  CHECK(result.output_actions.errors()[0].message.find(row >= 6 ? "Partition Grid Origin" : "Cell Length") != std::string::npos);
  CHECK(result.output_actions.errors()[0].message.find(row == 1 || row == 5 ? "Y" : row == 2 ? "Z" : "X") != std::string::npos);
}

TEST_CASE("SimplnxCore::PartitionGeometry: Inactive advanced parameters and existing errors", "[SimplnxCore][PartitionGeometryFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const auto row = GENERATE(0, 1, 2);
  CAPTURE(scenario, row);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure;
  CreateCellTupleValidationInput(dataStructure, false, 8);
  auto args = CreateCellTupleValidationArguments(row == 0 ? 0 : 1);
  args.insertOrAssign(PartitionGeometryFilter::k_CellLength_Key, row == 0 ? VectorFloat32ParameterType::ValueType{0, 0, 0} :
                                                                 row == 1 ? VectorFloat32ParameterType::ValueType{-1, 1, 1} :
                                                                            VectorFloat32ParameterType::ValueType{1, 1});
  args.insertOrAssign(PartitionGeometryFilter::k_PartitionGridOrigin_Key, VectorFloat32ParameterType::ValueType{row == 0 ? std::numeric_limits<float32>::quiet_NaN() : 0, 0, 0});
  args.insertOrAssign(PartitionGeometryFilter::k_PartitionGridGeometry_Key, DataPath({"ValidationPartitionGrid"}));
  args.insertOrAssign(PartitionGeometryFilter::k_PartitionGridCellAMName_Key, std::string("Cells"));
  args.insertOrAssign(PartitionGeometryFilter::k_PartitionGridFeatureIDsName_Key, std::string("Ids"));
  args.insertOrAssign(PartitionGeometryFilter::k_StartingFeatureID_Key, int32{1});
  PartitionGeometryFilter filter;
  auto pre = filter.preflight(dataStructure, args);
  if(row == 0)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(pre.output_actions);
    auto result = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    // Each unit cube is one partition. IDs start at 1 and X varies fastest.
    const std::array<int32, 8> expectedIds = {1, 2, 3, 4, 5, 6, 7, 8};
    const auto* idsPtr = dataStructure.getDataAs<Int32ArrayType>(k_SelectedTupleMatrixPath.createChildPath("PartitionIds"));
    const auto* gridPtr = dataStructure.getDataAs<ImageGeom>(DataPath({"ValidationPartitionGrid"}));
    const auto* gridIdsPtr = dataStructure.getDataAs<Int32ArrayType>(DataPath({"ValidationPartitionGrid", "Cells", "Ids"}));
    REQUIRE(idsPtr != nullptr);
    REQUIRE(gridPtr != nullptr);
    REQUIRE(gridIdsPtr != nullptr);
    CHECK(gridPtr->getDimensions() == SizeVec3Type{2, 2, 2});
    CHECK(gridPtr->getOrigin() == FloatVec3Type{0, 0, 0});
    CHECK(gridPtr->getSpacing() == FloatVec3Type{1, 1, 1});
    CHECK(idsPtr->getTupleShape() == ShapeType{4, 2});
    CHECK(gridPtr->getCellDataRef().getShape() == ShapeType{2, 2, 2});
    CHECK(gridIdsPtr->getTupleShape() == ShapeType{2, 2, 2});
    REQUIRE(idsPtr->getNumberOfTuples() == expectedIds.size());
    REQUIRE(gridIdsPtr->getNumberOfTuples() == expectedIds.size());
    for(usize index = 0; index < expectedIds.size(); ++index)
    {
      CHECK((*idsPtr)[index] == expectedIds[index]);
      CHECK((*gridIdsPtr)[index] == expectedIds[index]);
    }
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(pre.output_actions);
    CHECK(pre.output_actions.errors()[0].code == (row == 1 ? k_NumberBelowLowerBound : -1));
  }
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Basic preflight accepts Extract Triple Lines placeholder geometry", "[SimplnxCore][PartitionGeometryFilter]")
{
  DataStructure dataStructure;
  const DataPath meshPath({"Triangle Mesh"});
  const CreateTriangleGeometryActionType createMesh(meshPath, 1, 3, "Vertex Data", "Face Data", "Vertices", "Faces");
  const auto meshResult = createMesh.apply(dataStructure, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(meshResult);
  const auto faceLabelsPath = meshPath.createChildPath("Face Data").createChildPath("Labels");
  const auto& faceData = dataStructure.getDataRefAs<AttributeMatrix>(faceLabelsPath.getParent());
  REQUIRE(Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, "Labels", ShapeType{1}, ShapeType{2}, faceData.getId()) != nullptr);

  const DataPath tripleLinePath({"Triple Lines"});
  const ExtractTripleLinesFilter extract;
  Arguments extractArgs = extract.getDefaultArguments();
  extractArgs.insertOrAssign(ExtractTripleLinesFilter::k_TriangleGeometryPath_Key, meshPath);
  extractArgs.insertOrAssign(ExtractTripleLinesFilter::k_FaceLabelsArrayPath_Key, faceLabelsPath);
  extractArgs.insertOrAssign(ExtractTripleLinesFilter::k_CopyNodeTypes_Key, false);
  extractArgs.insertOrAssign(ExtractTripleLinesFilter::k_CreatedTripleLineGeometryPath_Key, tripleLinePath);
  const auto extractPreflight = extract.preflight(dataStructure, extractArgs);
  SIMPLNX_RESULT_REQUIRE_VALID(extractPreflight.output_actions);
  const auto extractResult = extractPreflight.output_actions.value().applyAll(dataStructure, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(extractResult);
  CHECK(dataStructure.getDataRefAs<EdgeGeom>(tripleLinePath).getNumberOfVertices() == 0);

  const auto vertexMatrix = tripleLinePath.createChildPath(extractArgs.value<std::string>(ExtractTripleLinesFilter::k_VertexDataGroupName_Key));
  auto partitionArgs = CreateBasicPartitionGeometryArguments(tripleLinePath, vertexMatrix, "Partition Ids", {2, 3, 4}, std::nullopt);
  const DataPath gridPath({"Partition Grid"});
  partitionArgs.insertOrAssign(PartitionGeometryFilter::k_PartitionGridGeometry_Key, gridPath);
  const PartitionGeometryFilter partition;
  const auto partitionPreflight = partition.preflight(dataStructure, partitionArgs);
  SIMPLNX_RESULT_REQUIRE_VALID(partitionPreflight.output_actions);
  const auto partitionResult = partitionPreflight.output_actions.value().applyAll(dataStructure, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(partitionResult);
  const auto& partitionGrid = dataStructure.getDataRefAs<ImageGeom>(gridPath);
  CHECK(partitionGrid.getDimensions() == SizeVec3Type{2, 3, 4});
  CHECK(partitionGrid.getSpacing() == FloatVec3Type{1.0F, 1.0F, 1.0F});
}

namespace
{
void CreateCountImage(DataStructure& ds)
{
  auto result = CreateImageGeometryAction(DataPath({"Image"}), {2, 1, 1}, {0, 0, 0}, {1, 1, 1}, "Cell Data").apply(ds, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  result = CreateArrayAction(DataType::int32, {1, 1, 2}, {1}, DataPath({"Image", "Cell Data", "Marker"})).apply(ds, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE_NOTHROW(ds.getDataRefAs<Int32ArrayType>(DataPath({"Image", "Cell Data", "Marker"})));
  auto& values = ds.getDataRefAs<Int32ArrayType>(DataPath({"Image", "Cell Data", "Marker"}));
  values[0] = 7;
  values[1] = 9;
}
Arguments CountPartitionArguments()
{
  PartitionGeometryFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(PartitionGeometryFilter::k_InputGeometryToPartition_Key, DataPath({"Image"}));
  args.insertOrAssign(PartitionGeometryFilter::k_InputGeometryCellAttributeMatrixPath_Key, DataPath({"Image", "Cell Data"}));
  args.insertOrAssign(PartitionGeometryFilter::k_PartitionGridGeometry_Key, DataPath({"Grid"}));
  args.insertOrAssign(PartitionGeometryFilter::k_PartitioningMode_Key, uint64{1});
  args.insertOrAssign(PartitionGeometryFilter::k_NumberOfCellsPerAxis_Key, std::vector<int32>{1, 1, 1});
  args.insertOrAssign(PartitionGeometryFilter::k_PartitionGridOrigin_Key, std::vector<float32>{0, 0, 0});
  args.insertOrAssign(PartitionGeometryFilter::k_CellLength_Key, std::vector<float32>{1, 1, 1});
  args.insertOrAssign(PartitionGeometryFilter::k_MinGridCoord_Key, std::vector<float32>{0, 0, 0});
  args.insertOrAssign(PartitionGeometryFilter::k_MaxGridCoord_Key, std::vector<float32>{2, 1, 1});
  args.insertOrAssign(PartitionGeometryFilter::k_StartingFeatureID_Key, int32{1});
  args.insertOrAssign(PartitionGeometryFilter::k_OutOfBoundsFeatureID_Key, int32{0});
  args.insertOrAssign(PartitionGeometryFilter::k_UseVertexMask_Key, false);
  return args;
}
} // namespace

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Signed count and identifier domains", "[SimplnxCore][PartitionGeometryFilter][CountParameterDomains]")
{

  DataStructure ds;
  CreateCountImage(ds);
  PartitionGeometryFilter filter;
  auto args = CountPartitionArguments();
  int32 expectedCode = 0;
  std::string component;
  SECTION("Negative count")
  {
    const auto mode = GENERATE(0, 1, 2);
    const auto axis = GENERATE(0, 1, 2);
    CAPTURE(mode, axis);
    component = std::string(1, "XYZ"[axis]);
    args.insertOrAssign(PartitionGeometryFilter::k_PartitioningMode_Key, static_cast<uint64>(mode));
    std::vector<int32> counts = {1, 1, 1};
    counts[axis] = -1;
    args.insertOrAssign(PartitionGeometryFilter::k_NumberOfCellsPerAxis_Key, counts);
    expectedCode = k_NumberBelowLowerBound;
  }
  SECTION("Product overflow")
  {
    args.insertOrAssign(PartitionGeometryFilter::k_PartitioningMode_Key, uint64{0});
    args.insertOrAssign(PartitionGeometryFilter::k_NumberOfCellsPerAxis_Key, std::vector<int32>(3, std::numeric_limits<int32>::max()));
    expectedCode = -86152;
  }
  SECTION("Parameter identifier range")
  {
    const auto mode = GENERATE(0, 1, 2);
    CAPTURE(mode);
    args.insertOrAssign(PartitionGeometryFilter::k_PartitioningMode_Key, static_cast<uint64>(mode));
    args.insertOrAssign(PartitionGeometryFilter::k_NumberOfCellsPerAxis_Key, std::vector<int32>{2, 1, 1});
    args.insertOrAssign(PartitionGeometryFilter::k_StartingFeatureID_Key, std::numeric_limits<int32>::max());
    expectedCode = -86173;
  }

  auto result = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  for(const auto& error : result.output_actions.errors())
  {
    CHECK(error.code == expectedCode);
  }
  const auto& diagnostic = result.output_actions.errors()[0].message;
  CHECK(diagnostic.find(expectedCode == -86173 ? "Starting Feature ID" : "Number Of Cells Per Axis") != std::string::npos);
  if(expectedCode == k_NumberBelowLowerBound)
  {
    CHECK(diagnostic.find(component) != std::string::npos);
    CHECK(diagnostic.find("The value is -1.") != std::string::npos);
  }
  else if(expectedCode == -86152)
  {
    CHECK(diagnostic.find("would create too many cells") != std::string::npos);
    CHECK(diagnostic.find(std::to_string(std::numeric_limits<int32>::max())) != std::string::npos);
  }
  else
  {
    CHECK(diagnostic.find("partition count 2") != std::string::npos);
    CHECK(diagnostic.find(std::to_string(std::numeric_limits<int32>::max())) != std::string::npos);
  }
}

namespace
{
void CreateExistingCountGrid(DataStructure& ds, const SizeVec3Type& dimensions = {2, 1, 1}, const FloatVec3Type& spacing = {1, 1, 1})
{
  auto* grid = ImageGeom::Create(ds, "Existing");
  REQUIRE(grid != nullptr);
  grid->setDimensions(dimensions);
  REQUIRE(grid->setOrigin({0, 0, 0}).valid());
  REQUIRE(grid->setSpacing(spacing).valid());
}
Arguments ExistingCountPartitionArguments()
{
  auto args = CountPartitionArguments();
  args.insertOrAssign(PartitionGeometryFilter::k_PartitioningMode_Key, uint64{3});
  args.insertOrAssign(PartitionGeometryFilter::k_ExistingPartitionGridPath_Key, DataPath({"Existing"}));
  args.insertOrAssign(PartitionGeometryFilter::k_NumberOfCellsPerAxis_Key, std::vector<int32>{});
  return args;
}
} // namespace

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Partition count boundaries", "[SimplnxCore][GeometryCountControls]")
{
  DataStructure ds;
  CreateCountImage(ds);
  PartitionGeometryFilter filter;
  auto args = CountPartitionArguments();
  SECTION("Zero components")
  {
    const auto axis = GENERATE(0, 1, 2);
    CAPTURE(axis);
    std::vector<int32> counts = {1, 1, 1};
    counts[axis] = 0;
    args.insertOrAssign(PartitionGeometryFilter::k_NumberOfCellsPerAxis_Key, counts);
    auto result = filter.preflight(ds, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    CHECK(result.output_actions.errors()[0].code == k_NumberBelowLowerBound);
  }
  SECTION("Active vector length")
  {
    args.insertOrAssign(PartitionGeometryFilter::k_NumberOfCellsPerAxis_Key, std::vector<int32>{1, 1});
    auto result = filter.preflight(ds, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    CHECK(filter.parameters().at(PartitionGeometryFilter::k_NumberOfCellsPerAxis_Key)->humanName() == "Number Of Cells Per Axis");
    // The key is linked to three partitioning modes, so the framework reports the same length error once per link.
    for(const auto& error : result.output_actions.errors())
    {
      CHECK(error.code == -1);
      CHECK(error.message == "VectorParameter requires size 3. Received size 2.");
    }
  }
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Existing and ordinary partition counts", "[SimplnxCore][GeometryCountControls]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  const auto mode = GENERATE(ChoicesParameter::ValueType{0}, ChoicesParameter::ValueType{1}, ChoicesParameter::ValueType{2}, ChoicesParameter::ValueType{3});
  const bool existing = mode == 3;
  CAPTURE(scenario, mode);
  DataStructure ds;
  CreateCountImage(ds);
  PartitionGeometryFilter filter;
  auto args = CountPartitionArguments();
  args.insertOrAssign(PartitionGeometryFilter::k_PartitioningMode_Key, mode);
  if(existing)
  {
    CreateExistingCountGrid(ds);
    args = ExistingCountPartitionArguments();
  }
  else
  {
    args.insertOrAssign(PartitionGeometryFilter::k_CellLength_Key, std::vector<float32>{2, 1, 1});
  }
  DataStructure preflightDs = ds;
  auto preflight = filter.preflight(preflightDs, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  auto result = scope.executeFilter(filter, ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto name = args.value<std::string>(PartitionGeometryFilter::k_PartitionIdsArrayName_Key);
  const DataPath path({"Image", "Cell Data", name});
  REQUIRE_NOTHROW(ds.getDataRefAs<Int32ArrayType>(path));
  const auto& ids = ds.getDataRefAs<Int32ArrayType>(path);
  CHECK(ids[0] == 1);
  CHECK(ids[1] == (existing ? 2 : 1));
  unit_test::CheckArraysInheritTupleDims(ds);
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Final prepared grid representation", "[SimplnxCore][GeometryCountControls]")
{
  DataStructure ds;
  CreateCountImage(ds);
  const auto row = GENERATE(0, 1, 2, 3);
  CAPTURE(row);
  constexpr auto k_MaxFeatureId = std::numeric_limits<int32>::max();
  const auto dimensions = row == 0 ? SizeVec3Type{usize{1} << 32, usize{1} << 32, 1} : row == 3 ? SizeVec3Type{static_cast<usize>(k_MaxFeatureId) + 2, 1, 1} : SizeVec3Type{2, 1, 1};
  const auto spacing = row == 2 ? FloatVec3Type{0, 1, 1} : FloatVec3Type{1, 1, 1};
  CreateExistingCountGrid(ds, dimensions, spacing);
  auto args = ExistingCountPartitionArguments();
  if(row == 1)
  {
    args.insertOrAssign(PartitionGeometryFilter::k_StartingFeatureID_Key, k_MaxFeatureId);
  }
  PartitionGeometryFilter filter;
  auto preflight = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().size() == 1);
  const std::array<int32, 4> expectedCodes = {-86213, -86173, -86212, -86214};
  const std::array<std::string_view, 4> expectedMessages = {"total number of cells", "Starting Feature ID", "spacing", "partition count"};
  CHECK(result.result.errors()[0].code == expectedCodes[row]);
  const auto& message = result.result.errors()[0].message;
  CHECK(message.find(expectedMessages[row]) != std::string::npos);
  CHECK(message.find("'Existing'") != std::string::npos);
}

namespace
{
void CheckEmptyPartitionGrid(bool requireDiskStore)
{
  DataStructure ds;
  CreateCountImage(ds);
  CreateExistingCountGrid(ds, {0, 1, 1}, {0, 1, 1});
  auto args = ExistingCountPartitionArguments();
  constexpr int32 k_OutsideId = 37;
  args.insertOrAssign(PartitionGeometryFilter::k_OutOfBoundsFeatureID_Key, k_OutsideId);

  PartitionGeometryFilter filter;
  const auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto name = args.value<std::string>(PartitionGeometryFilter::k_PartitionIdsArrayName_Key);
  const DataPath idsPath({"Image", "Cell Data", name});
  REQUIRE_NOTHROW(ds.getDataRefAs<Int32ArrayType>(idsPath));
  const auto& ids = ds.getDataRefAs<Int32ArrayType>(idsPath);
  if(requireDiskStore)
  {
    unit_test::RequireDiskBackedStore(ids);
  }
  else
  {
    REQUIRE(ids.getIDataStoreRef().getStoreType() == IDataStore::StoreType::InMemory);
  }
  REQUIRE(ids.getNumberOfTuples() == 2);
  CHECK(ids[0] == k_OutsideId);
  CHECK(ids[1] == k_OutsideId);
}
} // namespace

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Empty existing grid uses the outside ID", "[SimplnxCore][PartitionGeometryFilter]")
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  CheckEmptyPartitionGrid(false);
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Empty existing grid uses the outside ID with disk-backed output", "[SimplnxCore][PartitionGeometryFilter][.OocStoreContract]")
{
  REQUIRE(data_store_utilities::GetIOCollection().hasDataStoreCreationFunction("HDF5-OOC"));
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceOutOfCore, 1);
  CheckEmptyPartitionGrid(true);
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Final coordinate conversion", "[SimplnxCore][GeometryCountControls]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  CAPTURE(scenario);
  DataStructure ds;
  CreateCountImage(ds);
  CreateExistingCountGrid(ds);
  REQUIRE_NOTHROW(ds.getDataRefAs<ImageGeom>(DataPath({"Image"})));
  REQUIRE(ds.getDataRefAs<ImageGeom>(DataPath({"Image"})).setOrigin({std::numeric_limits<float32>::quiet_NaN(), 0, 0}).invalid());
  PartitionGeometryFilter filter;
  auto args = ExistingCountPartitionArguments();
  auto result = scope.executeFilter(filter, ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  CHECK(result.result.errors()[0].code == -86215);
  CHECK(result.result.errors()[0].message.find("input geometry 'Image'") != std::string::npos);
  CHECK(result.result.errors()[0].message.find("X coordinate at element index 0") != std::string::npos);
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Rectilinear coordinate precision", "[SimplnxCore][GeometryCountControls]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  CAPTURE(scenario);
  DataStructure ds;
  CreateExistingCountGrid(ds);
  auto rect = CreateRectGridGeometryAction(DataPath({"Rect"}), 2, 2, 2, "Cell Data", "X", "Y", "Z").apply(ds, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(rect);
  REQUIRE_NOTHROW(ds.getDataRefAs<RectGridGeom>(DataPath({"Rect"})));
  auto& geom = ds.getDataRefAs<RectGridGeom>(DataPath({"Rect"}));
  geom.getXBounds()->setValue(0, 1.0F - std::ldexp(1.0F, -24));
  geom.getXBounds()->setValue(1, 1);
  geom.getYBounds()->setValue(0, 0);
  geom.getYBounds()->setValue(1, 1);
  geom.getZBounds()->setValue(0, 0);
  geom.getZBounds()->setValue(1, 1);
  auto args = ExistingCountPartitionArguments();
  args.insertOrAssign(PartitionGeometryFilter::k_InputGeometryToPartition_Key, DataPath({"Rect"}));
  args.insertOrAssign(PartitionGeometryFilter::k_InputGeometryCellAttributeMatrixPath_Key, DataPath({"Rect", "Cell Data"}));
  PartitionGeometryFilter filter;
  auto result = scope.executeFilter(filter, ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const DataPath path({"Rect", "Cell Data", args.value<std::string>(PartitionGeometryFilter::k_PartitionIdsArrayName_Key)});
  REQUIRE_NOTHROW(ds.getDataRefAs<Int32ArrayType>(path));
  CHECK(ds.getDataRefAs<Int32ArrayType>(path)[0] == 1);
  unit_test::CheckArraysInheritTupleDims(ds);
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Rectilinear coordinate block boundaries", "[SimplnxCore][PartitionGeometryFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  CAPTURE(scenario);
  DataStructure ds;
  CreateExistingCountGrid(ds, {4096, 2, 1}, {2, 3, 5});
  const DataPath gridPath({"Existing"});
  REQUIRE_NOTHROW(ds.getDataRefAs<ImageGeom>(gridPath));
  REQUIRE(ds.getDataRefAs<ImageGeom>(gridPath).setOrigin({-7, -3, 10}).valid());

  const DataPath rectPath({"Rect"});
  const auto created = CreateRectGridGeometryAction(rectPath, 4097, 3, 2, "Cell Data", "X", "Y", "Z").apply(ds, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  REQUIRE_NOTHROW(ds.getDataRefAs<RectGridGeom>(rectPath));
  auto& rect = ds.getDataRefAs<RectGridGeom>(rectPath);
  REQUIRE(rect.getDimensions() == SizeVec3Type{4096, 2, 1});

  std::vector<float32> xBounds(4097);
  for(usize index = 0; index < xBounds.size(); ++index)
  {
    xBounds[index] = 2.0F * static_cast<float32>(index) - 7.0F;
  }
  const std::array<float32, 3> yBounds = {-3, 0, 3};
  const std::array<float32, 2> zBounds = {10, 15};
  const auto xWrite = rect.getXBoundsRef().getDataStoreRef().copyFromBuffer(0, nonstd::span<const float32>(xBounds));
  SIMPLNX_RESULT_REQUIRE_VALID(xWrite);
  const auto yWrite = rect.getYBoundsRef().getDataStoreRef().copyFromBuffer(0, nonstd::span<const float32>(yBounds));
  SIMPLNX_RESULT_REQUIRE_VALID(yWrite);
  const auto zWrite = rect.getZBoundsRef().getDataStoreRef().copyFromBuffer(0, nonstd::span<const float32>(zBounds));
  SIMPLNX_RESULT_REQUIRE_VALID(zWrite);

  auto args = ExistingCountPartitionArguments();
  args.insertOrAssign(PartitionGeometryFilter::k_InputGeometryToPartition_Key, rectPath);
  args.insertOrAssign(PartitionGeometryFilter::k_InputGeometryCellAttributeMatrixPath_Key, rectPath.createChildPath("Cell Data"));
  const PartitionGeometryFilter filter;
  const auto result = scope.executeFilter(filter, ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto idsPath = rectPath.createChildPath("Cell Data").createChildPath(args.value<std::string>(PartitionGeometryFilter::k_PartitionIdsArrayName_Key));
  REQUIRE_NOTHROW(ds.getDataRefAs<Int32ArrayType>(idsPath));
  const auto& ids = ds.getDataRefAs<Int32ArrayType>(idsPath);
  REQUIRE(ids.getTupleShape() == ShapeType{1, 2, 4096});
  REQUIRE(ids.getNumberOfTuples() == 8192);
  scope.requireExpectedStore(ids);
  // Each input cell lies in the matching partition cell. IDs follow X-fastest order, starting at 1.
  for(usize index = 0; index < ids.getNumberOfTuples(); ++index)
  {
    CAPTURE(index);
    CHECK(ids[index] == static_cast<int32>(index + 1));
  }
  unit_test::CheckArraysInheritTupleDims(ds);
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Masked coordinates bypass conversion", "[SimplnxCore][GeometryCountControls]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  CAPTURE(scenario);
  DataStructure ds;
  CreateExistingCountGrid(ds);
  auto created = CreateVertexGeometryAction(DataPath({"Points"}), 3, "Vertex Data", "Vertices").apply(ds, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  REQUIRE_NOTHROW(ds.getDataRefAs<VertexGeom>(DataPath({"Points"})));
  auto& vertices = ds.getDataRefAs<VertexGeom>(DataPath({"Points"})).getVerticesRef();
  const std::array<float32, 9> coordinates = {0.25F, 0.25F, 0.25F, 0.75F, 0.75F, 0.75F, std::numeric_limits<float32>::quiet_NaN(), 0, 0};
  auto write = vertices.getDataStoreRef().copyFromBuffer(0, nonstd::span<const float32>(coordinates));
  SIMPLNX_RESULT_REQUIRE_VALID(write);
  created = CreateArrayAction(DataType::boolean, {3}, {1}, DataPath({"Points", "Vertex Data", "Mask"})).apply(ds, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  REQUIRE_NOTHROW(ds.getDataRefAs<BoolArrayType>(DataPath({"Points", "Vertex Data", "Mask"})));
  auto& mask = ds.getDataRefAs<BoolArrayType>(DataPath({"Points", "Vertex Data", "Mask"}));
  mask[0] = true;
  mask[1] = true;
  mask[2] = false;
  auto args = ExistingCountPartitionArguments();
  args.insertOrAssign(PartitionGeometryFilter::k_InputGeometryToPartition_Key, DataPath({"Points"}));
  args.insertOrAssign(PartitionGeometryFilter::k_InputGeometryCellAttributeMatrixPath_Key, DataPath({"Points", "Vertex Data"}));
  args.insertOrAssign(PartitionGeometryFilter::k_UseVertexMask_Key, true);
  args.insertOrAssign(PartitionGeometryFilter::k_VertexMaskPath_Key, DataPath({"Points", "Vertex Data", "Mask"}));
  PartitionGeometryFilter filter;
  auto preflight = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  auto result = scope.executeFilter(filter, ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const DataPath path({"Points", "Vertex Data", args.value<std::string>(PartitionGeometryFilter::k_PartitionIdsArrayName_Key)});
  REQUIRE_NOTHROW(ds.getDataRefAs<Int32ArrayType>(path));
  const auto& ids = ds.getDataRefAs<Int32ArrayType>(path);
  CHECK(ids[0] == 1);
  CHECK(ids[1] == 1);
  CHECK(ids[2] == 0);
  unit_test::CheckArraysInheritTupleDims(ds);
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Invalid input coordinates", "[SimplnxCore][PartitionGeometryFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure ds;
  CreateExistingCountGrid(ds);
  auto args = ExistingCountPartitionArguments();
  std::string_view expectedLocation;
  int32 expectedCode = 0;
  std::vector<int32> expectedIds;
  bool inside = false;
  Float32ArrayType* coordinatesToInvalidate = nullptr;

  SECTION("NaN rectilinear bound")
  {
    const DataPath rectPath({"Rect"});
    auto created = CreateRectGridGeometryAction(rectPath, 2, 3, 2, "Cell Data", "X", "Y", "Z").apply(ds, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(created);
    REQUIRE_NOTHROW(ds.getDataRefAs<RectGridGeom>(rectPath));
    auto& geom = ds.getDataRefAs<RectGridGeom>(rectPath);
    inside = GENERATE(false, true);
    CAPTURE(inside);
    geom.getXBoundsRef()[0] = inside ? 0.0F : 3.0F;
    geom.getXBoundsRef()[1] = inside ? 1.0F : 4.0F;
    geom.getYBoundsRef()[0] = 0.0F;
    geom.getYBoundsRef()[1] = 0.5F;
    geom.getYBoundsRef()[2] = std::numeric_limits<float32>::quiet_NaN();
    geom.getZBoundsRef()[0] = 0.0F;
    geom.getZBoundsRef()[1] = 1.0F;
    args.insertOrAssign(PartitionGeometryFilter::k_InputGeometryToPartition_Key, rectPath);
    args.insertOrAssign(PartitionGeometryFilter::k_InputGeometryCellAttributeMatrixPath_Key, rectPath.createChildPath("Cell Data"));
    expectedIds = {0, 0};
    if(inside)
    {
      expectedCode = -86215;
      expectedLocation = "Y coordinate at element index 1 of input geometry 'Rect'";
    }
  }

  SECTION("Unmasked NaN vertex")
  {
    const DataPath pointsPath({"Points"});
    auto created = CreateVertexGeometryAction(pointsPath, 3, "Vertex Data", "Vertices").apply(ds, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(created);
    REQUIRE_NOTHROW(ds.getDataRefAs<VertexGeom>(pointsPath));
    auto& vertices = ds.getDataRefAs<VertexGeom>(pointsPath).getVerticesRef();
    inside = GENERATE(false, true);
    CAPTURE(inside);
    const std::array<float32, 9> coordinates = {0.25F, 0.25F, 0.25F, 0.75F, 0.75F, 0.75F, inside ? 0.5F : 4.0F, 0.5F, 0.5F};
    auto write = vertices.getDataStoreRef().copyFromBuffer(0, nonstd::span<const float32>(coordinates));
    SIMPLNX_RESULT_REQUIRE_VALID(write);
    coordinatesToInvalidate = &vertices;
    args.insertOrAssign(PartitionGeometryFilter::k_InputGeometryToPartition_Key, pointsPath);
    args.insertOrAssign(PartitionGeometryFilter::k_InputGeometryCellAttributeMatrixPath_Key, pointsPath.createChildPath("Vertex Data"));
    expectedIds = {1, 1, 0};
    if(inside)
    {
      expectedCode = -86215;
      expectedLocation = "Y coordinate at element index 2 of input geometry 'Points'";
    }
  }

  SECTION("Finite vertex with offset too large")
  {
    const auto max = std::numeric_limits<float32>::max();
    REQUIRE_NOTHROW(ds.getDataRefAs<ImageGeom>(DataPath({"Existing"})));
    auto& grid = ds.getDataRefAs<ImageGeom>(DataPath({"Existing"}));
    REQUIRE(grid.setOrigin({-max, 0, 0}).valid());
    REQUIRE(grid.setSpacing({max, 1, 1}).valid());
    const DataPath pointsPath({"Points"});
    auto created = CreateVertexGeometryAction(pointsPath, 2, "Vertex Data", "Vertices").apply(ds, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(created);
    REQUIRE_NOTHROW(ds.getDataRefAs<VertexGeom>(pointsPath));
    auto& vertices = ds.getDataRefAs<VertexGeom>(pointsPath).getVerticesRef();
    const std::array<float32, 6> coordinates = {-max, 0.25F, 0.25F, max, 0.75F, 0.75F};
    auto write = vertices.getDataStoreRef().copyFromBuffer(0, nonstd::span<const float32>(coordinates));
    SIMPLNX_RESULT_REQUIRE_VALID(write);
    args.insertOrAssign(PartitionGeometryFilter::k_InputGeometryToPartition_Key, pointsPath);
    args.insertOrAssign(PartitionGeometryFilter::k_InputGeometryCellAttributeMatrixPath_Key, pointsPath.createChildPath("Vertex Data"));
    expectedCode = -86215;
    expectedLocation = "X coordinate at element index 1 of input geometry 'Points'";
  }

  PartitionGeometryFilter filter;
  auto preflight = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto result = [&]() -> Result<> {
    if(coordinatesToInvalidate == nullptr)
    {
      return scope.executeFilter(filter, ds, args).result;
    }

    // Prepare outputs from finite coordinates so this case tests the algorithm's execute-time check.
    auto applied = preflight.output_actions.value().applyRegular(ds, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(applied);
    coordinatesToInvalidate->setValue(7, std::numeric_limits<float32>::quiet_NaN());

    PartitionGeometryInputValues input{};
    input.partitioning_mode = args.value<ChoicesParameter::ValueType>(PartitionGeometryFilter::k_PartitioningMode_Key);
    input.starting_feature_id = args.value<int32>(PartitionGeometryFilter::k_StartingFeatureID_Key);
    input.out_of_bounds_feature_id = args.value<int32>(PartitionGeometryFilter::k_OutOfBoundsFeatureID_Key);
    input.input_geometry_to_partition = args.value<DataPath>(PartitionGeometryFilter::k_InputGeometryToPartition_Key);
    input.input_geom_cell_am_path = args.value<DataPath>(PartitionGeometryFilter::k_InputGeometryCellAttributeMatrixPath_Key);
    input.partition_ids_array_name = args.value<std::string>(PartitionGeometryFilter::k_PartitionIdsArrayName_Key);
    input.existing_partition_grid_path = args.value<DataPath>(PartitionGeometryFilter::k_ExistingPartitionGridPath_Key);
    const std::atomic_bool shouldCancel = false;
    const IFilter::MessageHandler messageHandler;
    return scope.execute([&] { return PartitionGeometry(ds, messageHandler, shouldCancel, &input)(); });
  }();
  if(expectedCode == 0)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    const auto idsPath =
        args.value<DataPath>(PartitionGeometryFilter::k_InputGeometryCellAttributeMatrixPath_Key).createChildPath(args.value<std::string>(PartitionGeometryFilter::k_PartitionIdsArrayName_Key));
    REQUIRE_NOTHROW(ds.getDataRefAs<Int32ArrayType>(idsPath));
    const auto& ids = ds.getDataRefAs<Int32ArrayType>(idsPath);
    REQUIRE(ids.getNumberOfTuples() == expectedIds.size());
    for(usize i = 0; i < expectedIds.size(); ++i)
    {
      CHECK(ids[i] == expectedIds[i]);
    }
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors()[0].code == expectedCode);
    CHECK(result.errors()[0].message.find(expectedLocation) != std::string::npos);
  }
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Derived partition metadata validation", "[SimplnxCore][PartitionGeometryFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  CAPTURE(scenario);
  const auto mode = GENERATE(ChoicesParameter::ValueType{0}, ChoicesParameter::ValueType{2});
  CAPTURE(mode);
  DataStructure ds;
  CreateCountImage(ds);
  auto args = CountPartitionArguments();
  args.insertOrAssign(PartitionGeometryFilter::k_PartitioningMode_Key, mode);
  if(mode == 0)
  {
    REQUIRE_NOTHROW(ds.getDataRefAs<ImageGeom>(DataPath({"Image"})));
    REQUIRE(ds.getDataRefAs<ImageGeom>(DataPath({"Image"})).setOrigin({std::numeric_limits<float32>::quiet_NaN(), 0, 0}).invalid());
  }
  else
  {
    const auto max = std::numeric_limits<float32>::max();
    args.insertOrAssign(PartitionGeometryFilter::k_MinGridCoord_Key, std::vector<float32>{-max, 0, 0});
    args.insertOrAssign(PartitionGeometryFilter::k_MaxGridCoord_Key, std::vector<float32>{max, 1, 1});
  }
  PartitionGeometryFilter filter;
  auto preflight = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  auto result = scope.executeFilter(filter, ds, args);
  if(mode == 0)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
    REQUIRE(result.result.errors().size() == 1);
    CHECK(result.result.errors()[0].code == -86215);
    CHECK(result.result.errors()[0].message.find("partition grid 'Grid'") != std::string::npos);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    const DataPath idsPath({"Image", "Cell Data", args.value<std::string>(PartitionGeometryFilter::k_PartitionIdsArrayName_Key)});
    REQUIRE_NOTHROW(ds.getDataRefAs<Int32ArrayType>(idsPath));
    const auto& ids = ds.getDataRefAs<Int32ArrayType>(idsPath);
    REQUIRE(ids.getNumberOfTuples() == 2);
    CHECK(ids[0] == 1);
    CHECK(ids[1] == 1);
  }
}

TEST_CASE("SimplnxCore::PartitionGeometryFilter: Infinite prepared grid metadata", "[SimplnxCore][PartitionGeometryFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  CAPTURE(scenario);
  DataStructure ds;
  CreateCountImage(ds);
  CreateExistingCountGrid(ds);
  const DataPath gridPath({"Existing"});
  REQUIRE_NOTHROW(ds.getDataRefAs<ImageGeom>(gridPath));
  auto& grid = ds.getDataRefAs<ImageGeom>(gridPath);
  constexpr auto k_Inf = std::numeric_limits<float32>::infinity();
  const auto executeAndCheck = [&](int32 expectedId) {
    const PartitionGeometryFilter filter;
    const auto args = ExistingCountPartitionArguments();
    const auto result = scope.executeFilter(filter, ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    const DataPath idsPath({"Image", "Cell Data", args.value<std::string>(PartitionGeometryFilter::k_PartitionIdsArrayName_Key)});
    REQUIRE_NOTHROW(ds.getDataRefAs<Int32ArrayType>(idsPath));
    const auto& ids = ds.getDataRefAs<Int32ArrayType>(idsPath);
    REQUIRE(ids.getNumberOfTuples() == 2);
    CHECK(ids[0] == expectedId);
    CHECK(ids[1] == expectedId);
  };
  SECTION("Positive infinite spacing")
  {
    REQUIRE(grid.setSpacing({k_Inf, 1, 1}).invalid());
    executeAndCheck(1);
  }
  SECTION("Negative infinite spacing")
  {
    REQUIRE(grid.setSpacing({-k_Inf, 1, 1}).invalid());
    executeAndCheck(0);
  }
  SECTION("Infinite origin")
  {
    const usize axis = GENERATE(usize{0}, usize{1}, usize{2});
    const float32 coordinate = GENERATE_COPY(k_Inf, -k_Inf);
    CAPTURE(axis, coordinate);
    FloatVec3Type origin = {0, 0, 0};
    origin[axis] = coordinate;
    REQUIRE(grid.setOrigin(origin).valid());
    executeAndCheck(0);
  }

  SECTION("Exterior Y bypasses an unsafe X conversion")
  {
    REQUIRE(grid.setOrigin({0, k_Inf, 0}).invalid());
    const DataPath imagePath({"Image"});
    REQUIRE_NOTHROW(ds.getDataRefAs<ImageGeom>(imagePath));
    REQUIRE(ds.getDataRefAs<ImageGeom>(imagePath).setOrigin({std::numeric_limits<float32>::quiet_NaN(), 0, 0}).invalid());
    executeAndCheck(0);
  }
}
