#include "simplnx/Common/FileIdentity.hpp"
#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/Common/Uuid.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataObject.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/DynamicListArray.hpp"
#include "simplnx/DataStructure/Geometry/EdgeGeom.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry1D.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/QuadGeom.hpp"
#include "simplnx/DataStructure/Geometry/RectGridGeom.hpp"
#include "simplnx/DataStructure/Geometry/TetrahedralGeom.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/DataStructure/IO/Generic/DataIOCollection.hpp"
#include "simplnx/DataStructure/IO/Generic/IOConstants.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataArrayIO.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureReader.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureWriter.hpp"
#include "simplnx/DataStructure/IO/HDF5/StringArrayIO.hpp"
#include "simplnx/DataStructure/Montage/GridMontage.hpp"
#include "simplnx/DataStructure/ScalarData.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Filter/Actions/ImportH5ObjectPathsAction.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/ArrayCreationUtilities.hpp"
#include "simplnx/Utilities/Parsing/DREAM3D/Dream3dIO.hpp"
#include "simplnx/Utilities/Parsing/DREAM3D/Dream3dIOInternal.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5IdHandle.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5DatasetIO.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5FileIO.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5GroupIO.hpp"
#include "simplnx/Utilities/Parsing/Text/CsvParser.hpp"

#include "simplnx/UnitTest/DataObjectComparison.hpp"
#include "simplnx/UnitTest/HDF5DatasetProbe.hpp"
#include "simplnx/UnitTest/RequireValue.hpp"

#include "DelayVfd.hpp"
#include "GeometryTestUtilities.hpp"

#include <algorithm>
#include <thread>
#include <vector>

#include "simplnx/unit_test/simplnx_test_dirs.hpp"

#include <catch2/catch.hpp>

#include <hdf5.h>

#include <atomic>
#include <fstream>
#include <iterator>
#include <mutex>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

// This file is generated into the binary directory

#define TEST_LEGACY 1

namespace fs = std::filesystem;
using namespace nx::core;

static_assert(std::is_same_v<hid_t, nx::core::hdf5::IdType>, "H5::IdType must be the same type as hid_t");
static_assert(std::is_same_v<herr_t, nx::core::hdf5::ErrorType>, "H5::ErrorType must be the same type as herr_t");
static_assert(std::is_same_v<hsize_t, nx::core::hdf5::SizeType>, "H5::SizeType must be the same type as hsize_t");

namespace
{
/**
 * @struct DatatypeFixtureFile
 * @brief Removes the datatype test file after its HDF5 wrappers have closed.
 */
struct DatatypeFixtureFile
{
  fs::path path;

  /** @brief Owns cleanup of the fixture path. */
  explicit DatatypeFixtureFile(fs::path filePath)
  : path(std::move(filePath))
  {
  }

  DatatypeFixtureFile(const DatatypeFixtureFile&) = delete;
  DatatypeFixtureFile& operator=(const DatatypeFixtureFile&) = delete;
  DatatypeFixtureFile(DatatypeFixtureFile&&) = delete;
  DatatypeFixtureFile& operator=(DatatypeFixtureFile&&) = delete;

  ~DatatypeFixtureFile() noexcept
  {
    std::error_code error;
    fs::remove(path, error);
  }
};

/**
 * @brief Counts datatype identifiers, including transient types without an associated file.
 * @return Open datatype count, or a negative HDF5 error status.
 */
int64 CountHdf5DatatypeIds()
{
  std::lock_guard<std::mutex> lock(hdf5::support::ApiLock());
  return static_cast<int64>(H5Fget_obj_count(H5F_OBJ_ALL, H5F_OBJ_DATATYPE));
}

/**
 * @brief Returns the number of open HDF5 dataset identifiers.
 * @return Open dataset count, or a negative HDF5 error status.
 */
int64 CountHdf5DatasetIds()
{
  std::lock_guard<std::mutex> lock(hdf5::support::ApiLock());
  return static_cast<int64>(H5Fget_obj_count(H5F_OBJ_ALL, H5F_OBJ_DATASET));
}

/**
 * @brief Tests whether an HDF5 identifier is valid.
 * @param id Identifies the HDF5 object to test.
 * @return True if HDF5 reports a valid identifier.
 */
bool IsHdf5IdValid(hid_t id)
{
  std::lock_guard<std::mutex> lock(hdf5::support::ApiLock());
  return H5Iis_valid(id) > 0;
}

namespace constants
{
const fs::path k_DataDir = "test/data";
const StringLiteralType k_LegacyFilepath = "LegacyData.dream3d";
const fs::path k_ComplexH5File = "new.h5";
} // namespace constants

fs::path GetDataDir()
{
  return {unit_test::k_BinaryTestOutputDir.view()};
}

fs::path GetLegacyFilepath()
{
  std::string path = fmt::format("{}/test/Data/{}", unit_test::k_SourceDir.view(), constants::k_LegacyFilepath);
  return {path};
}

fs::path GetComplexH5File()
{
  return GetDataDir() / constants::k_ComplexH5File;
}

bool Equalsf(const FloatVec3Type& lhs, const FloatVec3Type& rhs)
{
  for(usize i = 0; i < 3; i++)
  {
    float32 diff = std::abs(lhs[i] - rhs[i]);
    if(diff >= 0.0001f)
    {
      return false;
    }
  }
  return true;
}

DataStructure GetTestDataStructure()
{
  DataStructure dataStructure;
  auto* groupPtr = DataGroup::Create(dataStructure, "Group");
  REQUIRE(groupPtr != nullptr);

  auto* geomPtr = ImageGeom::Create(dataStructure, "Geometry");
  REQUIRE(geomPtr != nullptr);

  auto* scalarPtr = ScalarData<int32>::Create(dataStructure, "Scalar", 7, geomPtr->getId());
  REQUIRE(scalarPtr != nullptr);

  auto dataStore = std::make_unique<DataStore<uint8>>(std::vector<usize>{2}, std::vector<usize>{3}, 0);
  auto* dataArrayPtr = DataArray<uint8>::Create(dataStructure, "DataArray", std::move(dataStore), geomPtr->getId());
  REQUIRE(dataArrayPtr != nullptr);

  return dataStructure;
}

template <typename T>
DataArray<T>* CreateTestDataArray(const std::string& name, DataStructure& dataStructure, const ShapeType& tupleShape, const ShapeType& componentShape, DataObject::IdType parentId)
{
  using DataStoreType = DataStore<T>;
  using ArrayType = DataArray<T>;

  auto dataStore = std::make_unique<DataStoreType>(tupleShape, componentShape, static_cast<T>(0));
  ArrayType* dataArrayPtr = ArrayType::Create(dataStructure, name, std::move(dataStore), parentId);

  return dataArrayPtr;
}

DataStructure CreateDataStructure()
{
  DataStructure dataStructure;
  DataGroup* groupPtr = DataGroup::Create(dataStructure, "Small IN100");
  DataGroup* scanDataPtr = DataGroup::Create(dataStructure, "EBSD Scan Data", groupPtr->getId());

  // Create an Image Geometry grid for the Scan Data
  ImageGeom* imageGeomPtr = ImageGeom::Create(dataStructure, "Small IN100 Grid", scanDataPtr->getId());
  REQUIRE(imageGeomPtr->setSpacing({0.25f, 0.25f, 0.25f}).valid());
  REQUIRE(imageGeomPtr->setOrigin({0.0f, 0.0f, 0.0f}).valid());
  SizeVec3Type imageGeomDims = {100, 100, 100};
  imageGeomPtr->setDimensions(imageGeomDims); // Listed from slowest to fastest (Z, Y, X)

  // Create some DataArrays; The DataStructure keeps a shared_ptr<> to the DataArray so DO NOT put
  // it into another shared_ptr<>
  usize numComponents = 1;
  ShapeType tupleShape = {imageGeomDims[0], imageGeomDims[1], imageGeomDims[2]};

  CreateTestDataArray<float>("Confidence Index", dataStructure, tupleShape, {numComponents}, scanDataPtr->getId());
  CreateTestDataArray<int32>("FeatureIds", dataStructure, tupleShape, {numComponents}, scanDataPtr->getId());
  CreateTestDataArray<float>("Image Quality", dataStructure, tupleShape, {numComponents}, scanDataPtr->getId());
  CreateTestDataArray<int32>("Phases", dataStructure, tupleShape, {numComponents}, scanDataPtr->getId());

  numComponents = 3;
  UInt8ArrayType* ipfColorDataPtr = CreateTestDataArray<uint8_t>("IPF Colors", dataStructure, tupleShape, {numComponents}, scanDataPtr->getId());

  dataStructure.setAdditionalParent(ipfColorDataPtr->getId(), groupPtr->getId());

  // Add in another group that holds the phase data such as Laue Class, Lattice Constants, etc.
  DataGroup* phaseGroupPtr = DataGroup::Create(dataStructure, "Phase Data", groupPtr->getId());
  numComponents = 1;
  usize numTuples = 2;
  CreateTestDataArray<int32>("Laue Class", dataStructure, {numTuples}, {numComponents}, phaseGroupPtr->getId());

  return dataStructure;
}

const std::string k_TriangleGroupName = "TRIANGLE_GEOMETRY";
const std::string k_TriangleFaceName = "SharedTriList";
const std::string k_VertexListName = "SharedVertexList";
const std::string k_VertexGroupName = "VERTEX_GEOMETRY";
const std::string k_QuadGroupName = "QUAD_GEOMETRY";
const std::string k_QuadFaceName = "SharedQuadList";
const std::string k_EdgeFaceName = "SharedEdgeList";
const std::string k_EdgeGroupName = "EDGE_GEOMETRY";
const std::string k_TetraGroupName = "TETRA_GEOMETRY";
const std::string k_TetraFaceName = "SharedCellList";
const std::string k_HexaGroupName = "HEXA_GEOMETRY";
const std::string k_HexaFaceName = "SharedCellList";
const std::string k_NeighborGroupName = "NEIGHBORLIST_GROUP";

void CreateVertexGeometry(DataStructure& dataStructure)
{
  DataGroup* geometryGroupPtr = DataGroup::Create(dataStructure, k_VertexGroupName);
  auto* vertexGeometryPtr = VertexGeom::Create(dataStructure, "[Geometry] Vertex", geometryGroupPtr->getId());

  // DataGroup* scanData = DataGroup::Create(dataStructure, "AttributeMatrix", group->getId());
  uint64 skipLines = 1;
  char delimiter = ',';

  // Create the Vertex Array with a component size of 3
  DataPath path = DataPath({k_VertexGroupName, k_VertexListName});
  std::string inputFile = fmt::format("{}/test/Data/VertexCoordinates.csv", unit_test::k_SourceDir.view());
  uint64 vertexCount = csv_parser::LineCount(inputFile) - skipLines;
  REQUIRE(vertexCount == 144);
  nx::core::Result result = array_creation_utilities::CreateArray<float>(dataStructure, {vertexCount}, {3}, path, IDataAction::Mode::Execute);
  REQUIRE(result.valid());
  auto* vertexArrayPtr = dataStructure.getDataAs<Float32ArrayType>(path);
  if(vertexArrayPtr == nullptr)
  {
    throw std::runtime_error(fmt::format("DataPath does not point to a DataArray. DataPath: '{}'", path.toString()));
  }
  csv_parser::ReadFile<float, float>(inputFile, vertexArrayPtr->getDataStoreRef(), skipLines, delimiter);
  vertexGeometryPtr->setVertices(*vertexArrayPtr);
  REQUIRE(vertexGeometryPtr->getNumberOfVertices() == 144);

  // Create cell-level arrays for the Vertex Geometry.
  ShapeType tupleShape = {vertexGeometryPtr->getNumberOfVertices()};
  usize numComponents = 1;
  Int16ArrayType* ciDataPtr = CreateTestDataArray<int16_t>("Area", dataStructure, tupleShape, {numComponents}, geometryGroupPtr->getId());
  Float32ArrayType* powerDataPtr = CreateTestDataArray<float>("Power", dataStructure, tupleShape, {numComponents}, geometryGroupPtr->getId());
  UInt32ArrayType* laserTtlDataPtr = CreateTestDataArray<uint32>("LaserTTL", dataStructure, tupleShape, {numComponents}, geometryGroupPtr->getId());
  for(usize i = 0; i < vertexGeometryPtr->getNumberOfVertices(); i++)
  {
    ciDataPtr->getDataStore()->setValue(i, static_cast<int16_t>(i * 10));
    powerDataPtr->getDataStore()->setValue(i, static_cast<float>(static_cast<float32>(i) * 2.345f));
    laserTtlDataPtr->getDataStore()->setValue(i, static_cast<uint32>(i * 3421));
  }
}

void CreateTriangleGeometry(DataStructure& dataStructure)
{
  // Create a Triangle Geometry
  DataGroup* geometryGroupPtr = DataGroup::Create(dataStructure, k_TriangleGroupName);
  using MeshIndexType = IGeometry::MeshIndexType;
  auto* triangleGeomPtr = TriangleGeom::Create(dataStructure, "[Geometry] Triangle", geometryGroupPtr->getId());

  // Create a Path in the DataStructure to place the geometry
  DataPath path = DataPath({k_TriangleGroupName, k_TriangleFaceName});
  std::string inputFile = fmt::format("{}/test/Data/TriangleConnectivity.csv", unit_test::k_SourceDir.view());
  uint64 skipLines = 1;
  char delimiter = ',';
  uint64 faceCount = csv_parser::LineCount(inputFile) - skipLines;
  REQUIRE(faceCount == 242);
  // Create the default DataArray that will hold the FaceList and Vertices. We
  // size these to 1 because the Csv parser will resize them to the appropriate number of typles
  nx::core::Result result = array_creation_utilities::CreateArray<MeshIndexType>(dataStructure, {faceCount}, {3}, path, IDataAction::Mode::Execute);
  REQUIRE(result.valid());
  auto* dataArrayPtr = dataStructure.getDataAs<IGeometry::SharedFaceListType>(path);
  if(dataArrayPtr == nullptr)
  {
    throw std::runtime_error(fmt::format("DataPath does not point to a DataArray. DataPath: '{}'", path.toString()));
  }
  csv_parser::ReadFile<MeshIndexType, MeshIndexType>(inputFile, dataArrayPtr->getDataStoreRef(), skipLines, delimiter);
  triangleGeomPtr->setFaceList(*dataArrayPtr);

  // Create the Vertex Array with a component size of 3
  path = DataPath({k_TriangleGroupName, k_VertexListName});
  inputFile = fmt::format("{}/test/Data/VertexCoordinates.csv", unit_test::k_SourceDir.view());
  uint64 vertexCount = csv_parser::LineCount(inputFile) - skipLines;
  REQUIRE(vertexCount == 144);
  result = array_creation_utilities::CreateArray<float>(dataStructure, {vertexCount}, {3}, path, IDataAction::Mode::Execute);
  REQUIRE(result.valid());
  auto* vertexArrayPtr = dataStructure.getDataAs<Float32ArrayType>(path);
  if(vertexArrayPtr == nullptr)
  {
    throw std::runtime_error(fmt::format("DataPath does not point to a DataArray. DataPath: '{}'", path.toString()));
  }
  csv_parser::ReadFile<float, float>(inputFile, vertexArrayPtr->getDataStoreRef(), skipLines, delimiter);
  triangleGeomPtr->setVertices(*vertexArrayPtr);
}

void CreateQuadGeometry(DataStructure& dataStructure)
{
  // Create a Triangle Geometry
  DataGroup* geometryGroupPtr = DataGroup::Create(dataStructure, k_QuadGroupName);
  using MeshIndexType = IGeometry::MeshIndexType;
  auto* geometryPtr = QuadGeom::Create(dataStructure, "[Geometry] Quad", geometryGroupPtr->getId());

  // Create a Path in the DataStructure to place the geometry
  DataPath path = DataPath({k_QuadGroupName, k_QuadFaceName});
  std::string inputFile = fmt::format("{}/test/Data/QuadConnectivity.csv", unit_test::k_SourceDir.view());
  uint64 skipLines = 1;
  char delimiter = ',';
  uint64 faceCount = csv_parser::LineCount(inputFile) - skipLines;
  REQUIRE(faceCount == 121);
  // Create the default DataArray that will hold the FaceList and Vertices. We
  // size these to 1 because the Csv parser will resize them to the appropriate number of typles
  nx::core::Result result = array_creation_utilities::CreateArray<MeshIndexType>(dataStructure, {faceCount}, {4}, path, IDataAction::Mode::Execute);
  REQUIRE(result.valid());
  auto* dataArrayPtr = dataStructure.getDataAs<IGeometry::SharedFaceListType>(path);
  if(dataArrayPtr == nullptr)
  {
    throw std::runtime_error(fmt::format("DataPath does not point to a DataArray. DataPath: '{}'", path.toString()));
  }
  csv_parser::ReadFile<MeshIndexType, MeshIndexType>(inputFile, dataArrayPtr->getDataStoreRef(), skipLines, delimiter);
  geometryPtr->setFaceList(*dataArrayPtr);

  // Create the Vertex Array with a component size of 3
  path = DataPath({k_QuadGroupName, k_VertexListName});
  inputFile = fmt::format("{}/test/Data/VertexCoordinates.csv", unit_test::k_SourceDir.view());
  uint64 vertexCount = csv_parser::LineCount(inputFile) - skipLines;
  REQUIRE(vertexCount == 144);
  result = array_creation_utilities::CreateArray<float32>(dataStructure, {vertexCount}, {3}, path, IDataAction::Mode::Execute);
  REQUIRE(result.valid());
  auto* vertexArrayPtr = dataStructure.getDataAs<Float32ArrayType>(path);
  if(vertexArrayPtr == nullptr)
  {
    throw std::runtime_error(fmt::format("DataPath does not point to a DataArray. DataPath: '{}'", path.toString()));
  }
  csv_parser::ReadFile<float, float>(inputFile, vertexArrayPtr->getDataStoreRef(), skipLines, delimiter);
  geometryPtr->setVertices(*vertexArrayPtr);
}

void CreateEdgeGeometry(DataStructure& dataStructure)
{
  // Create a Triangle Geometry
  DataGroup* geometryGroupPtr = DataGroup::Create(dataStructure, k_EdgeGroupName);
  using MeshIndexType = IGeometry::MeshIndexType;
  auto* geometryPtr = EdgeGeom::Create(dataStructure, "[Geometry] Edge", geometryGroupPtr->getId());

  // Create a Path in the DataStructure to place the geometry
  DataPath path = DataPath({k_EdgeGroupName, k_EdgeFaceName});
  std::string inputFile = fmt::format("{}/test/Data/EdgeConnectivity.csv", unit_test::k_SourceDir.view());
  uint64 skipLines = 1;
  char delimiter = ',';
  uint64 faceCount = csv_parser::LineCount(inputFile) - skipLines;
  REQUIRE(faceCount == 264);
  // Create the default DataArray that will hold the FaceList and Vertices. We
  // size these to 1 because the Csv parser will resize them to the appropriate number of typles
  nx::core::Result result = array_creation_utilities::CreateArray<MeshIndexType>(dataStructure, {faceCount}, {2}, path, IDataAction::Mode::Execute);
  REQUIRE(result.valid());
  auto* dataArrayPtr = dataStructure.getDataAs<IGeometry::SharedEdgeListType>(path);
  if(dataArrayPtr == nullptr)
  {
    throw std::runtime_error(fmt::format("DataPath does not point to a DataArray. DataPath: '{}'", path.toString()));
  }
  csv_parser::ReadFile<MeshIndexType, MeshIndexType>(inputFile, dataArrayPtr->getDataStoreRef(), skipLines, delimiter);
  geometryPtr->setEdgeList(*dataArrayPtr);

  // Create the Vertex Array with a component size of 3
  path = DataPath({k_EdgeGroupName, k_VertexListName});
  inputFile = fmt::format("{}/test/Data/VertexCoordinates.csv", unit_test::k_SourceDir.view());
  uint64 vertexCount = csv_parser::LineCount(inputFile) - skipLines;
  REQUIRE(vertexCount == 144);
  result = array_creation_utilities::CreateArray<float32>(dataStructure, {vertexCount}, {3}, path, IDataAction::Mode::Execute);
  REQUIRE(result.valid());
  auto* vertexArrayPtr = dataStructure.getDataAs<Float32ArrayType>(path);
  if(vertexArrayPtr == nullptr)
  {
    throw std::runtime_error(fmt::format("DataPath does not point to a DataArray. DataPath: '{}'", path.toString()));
  }
  csv_parser::ReadFile<float, float>(inputFile, vertexArrayPtr->getDataStoreRef(), skipLines, delimiter);
  geometryPtr->setVertices(*vertexArrayPtr);
}

void CreateTetrahedralGeometry(DataStructure& dataStructure)
{
  // Create a Tetrahedral Geometry
  DataGroup* geometryGroupPtr = DataGroup::Create(dataStructure, k_TetraGroupName);
  using MeshIndexType = IGeometry::MeshIndexType;
  auto* geometryPtr = TetrahedralGeom::Create(dataStructure, "[Geometry] Tetrahedral", geometryGroupPtr->getId());

  // Create a Path in the DataStructure to place the geometry
  DataPath path = DataPath({k_TetraGroupName, k_TetraFaceName});
  std::string inputFile = fmt::format("{}/test/Data/TetraConnectivity.csv", unit_test::k_SourceDir.view());
  uint64 skipLines = 1;
  char delimiter = ',';
  uint64 faceCount = csv_parser::LineCount(inputFile) - skipLines;
  REQUIRE(faceCount == 3);
  // Create the default DataArray that will hold the FaceList and Vertices. We
  // size these to 1 because the Csv parser will resize them to the appropriate number of typles
  nx::core::Result result = array_creation_utilities::CreateArray<MeshIndexType>(dataStructure, {faceCount}, {4}, path, IDataAction::Mode::Execute);
  REQUIRE(result.valid());
  auto* dataArrayPtr = dataStructure.getDataAs<IGeometry::SharedTetListType>(path);
  if(dataArrayPtr == nullptr)
  {
    throw std::runtime_error(fmt::format("DataPath does not point to a DataArray. DataPath: '{}'", path.toString()));
  }
  csv_parser::ReadFile<MeshIndexType, MeshIndexType>(inputFile, dataArrayPtr->getDataStoreRef(), skipLines, delimiter);
  geometryPtr->setPolyhedraList(*dataArrayPtr);

  // Create the Vertex Array with a component size of 3
  path = DataPath({k_TetraGroupName, k_VertexListName});
  inputFile = fmt::format("{}/test/Data/TetraVertexCoordinates.csv", unit_test::k_SourceDir.view());
  uint64 vertexCount = csv_parser::LineCount(inputFile) - skipLines;
  REQUIRE(vertexCount == 9);
  result = array_creation_utilities::CreateArray<float32>(dataStructure, {vertexCount}, {3}, path, IDataAction::Mode::Execute);
  REQUIRE(result.valid());
  auto* vertexArrayPtr = dataStructure.getDataAs<Float32ArrayType>(path);
  if(vertexArrayPtr == nullptr)
  {
    throw std::runtime_error(fmt::format("DataPath does not point to a DataArray. DataPath: '{}'", path.toString()));
  }
  csv_parser::ReadFile<float, float>(inputFile, vertexArrayPtr->getDataStoreRef(), skipLines, delimiter);
  geometryPtr->setVertices(*vertexArrayPtr);
}

void CreateHexahedralGeometry(DataStructure& dataStructure)
{
  // Create a Hexahedral Geometry
  DataGroup* geometryGroupPtr = DataGroup::Create(dataStructure, k_HexaGroupName);
  using MeshIndexType = IGeometry::MeshIndexType;
  auto* geometryPtr = TetrahedralGeom::Create(dataStructure, "[Geometry] Hexahedral", geometryGroupPtr->getId());

  // Create a Path in the DataStructure to place the geometry
  DataPath path = DataPath({k_HexaGroupName, k_HexaFaceName});
  std::string inputFile = fmt::format("{}/test/Data/HexaConnectivity.csv", unit_test::k_SourceDir.view());
  uint64 skipLines = 1;
  char delimiter = ',';
  uint64 faceCount = csv_parser::LineCount(inputFile) - skipLines;
  REQUIRE(faceCount == 3);
  // Create the default DataArray that will hold the FaceList and Vertices. We
  // size these to 1 because the Csv parser will resize them to the appropriate number of typles
  nx::core::Result result = array_creation_utilities::CreateArray<MeshIndexType>(dataStructure, {faceCount}, {8}, path, IDataAction::Mode::Execute);
  REQUIRE(result.valid());
  auto* dataArrayPtr = dataStructure.getDataAs<IGeometry::SharedHexListType>(path);
  if(dataArrayPtr == nullptr)
  {
    throw std::runtime_error(fmt::format("DataPath does not point to a DataArray. DataPath: '{}'", path.toString()));
  }
  csv_parser::ReadFile<MeshIndexType, MeshIndexType>(inputFile, dataArrayPtr->getDataStoreRef(), skipLines, delimiter);
  geometryPtr->setPolyhedraList(*dataArrayPtr);

  // Create the Vertex Array with a component size of 3
  path = DataPath({k_HexaGroupName, k_VertexListName});
  inputFile = fmt::format("{}/test/Data/HexaVertexCoordinates.csv", unit_test::k_SourceDir.view());
  uint64 vertexCount = csv_parser::LineCount(inputFile) - skipLines;
  REQUIRE(vertexCount == 20);
  result = array_creation_utilities::CreateArray<float32>(dataStructure, {vertexCount}, {3}, path, IDataAction::Mode::Execute);
  REQUIRE(result.valid());
  auto* vertexArrayPtr = dataStructure.getDataAs<Float32ArrayType>(path);
  if(vertexArrayPtr == nullptr)
  {
    throw std::runtime_error(fmt::format("DataPath does not point to a DataArray. DataPath: '{}'", path.toString()));
  }
  csv_parser::ReadFile<float, float>(inputFile, vertexArrayPtr->getDataStoreRef(), skipLines, delimiter);
  geometryPtr->setVertices(*vertexArrayPtr);
}

void CreateNeighborList(DataStructure& dataStructure)
{
  const usize numItems = 50;
  const ShapeType tupleShape = {numItems};

  auto* neighborGroupPtr = DataGroup::Create(dataStructure, k_NeighborGroupName);
  auto* neighborGroup2Ptr = DataGroup::Create(dataStructure, k_NeighborGroupName + "2");
  auto* neighborListPtr = NeighborList<int64>::Create(dataStructure, "NeighborList", tupleShape, neighborGroupPtr->getId());
  for(usize i = 0; i < numItems; i++)
  {
    for(usize j = 0; j < i + 1; j++)
    {
      neighborListPtr->addEntry(static_cast<int32>(j), static_cast<int64>(j));
    }
  }
  dataStructure.setAdditionalParent(neighborListPtr->getId(), neighborGroup2Ptr->getId());
}

void CreateArrayTypes(DataStructure& dataStructure)
{
  const ShapeType tupleShape = {2};
  const ShapeType componentShape = {1};

  auto* boolArrayPtr = DataArray<bool>::CreateWithStore<DataStore<bool>>(dataStructure, "BoolArray", tupleShape, componentShape);
  AbstractDataStore<bool>& boolStore = boolArrayPtr->getDataStoreRef();
  boolStore[0] = false;
  boolStore[1] = true;

  DataArray<int8>::CreateWithStore<DataStore<int8>>(dataStructure, "Int8Array", tupleShape, componentShape);
  DataArray<int16>::CreateWithStore<DataStore<int16>>(dataStructure, "Int16Array", tupleShape, componentShape);
  DataArray<int32>::CreateWithStore<DataStore<int32>>(dataStructure, "Int32Array", tupleShape, componentShape);
  DataArray<int64>::CreateWithStore<DataStore<int64>>(dataStructure, "Int64Array", tupleShape, componentShape);

  DataArray<uint8>::CreateWithStore<DataStore<uint8>>(dataStructure, "UInt8Array", tupleShape, componentShape);
  DataArray<uint16>::CreateWithStore<DataStore<uint16>>(dataStructure, "UInt16Array", tupleShape, componentShape);
  DataArray<uint32>::CreateWithStore<DataStore<uint32>>(dataStructure, "UInt32Array", tupleShape, componentShape);
  DataArray<uint64>::CreateWithStore<DataStore<uint64>>(dataStructure, "UInt64Array", tupleShape, componentShape);

  DataArray<float32>::CreateWithStore<DataStore<float32>>(dataStructure, "Float32Array", tupleShape, componentShape);
  DataArray<float64>::CreateWithStore<DataStore<float64>>(dataStructure, "Float64Array", tupleShape, componentShape);

  StringArray::CreateWithValues(dataStructure, "StringArray", ShapeType{3}, {"Foo", "Bar", "Bazz"});
}

//------------------------------------------------------------------------------
DataStructure CreateNodeBasedGeometries()
{
  DataStructure dataStructure;

  CreateVertexGeometry(dataStructure);
  CreateTriangleGeometry(dataStructure);
  CreateQuadGeometry(dataStructure);
  CreateEdgeGeometry(dataStructure);
  CreateTetrahedralGeometry(dataStructure);
  CreateHexahedralGeometry(dataStructure);

  return dataStructure;
}

struct VertexGeomData
{
  std::optional<DataObject::IdType> vertices_id;

  bool operator==(const VertexGeomData& rhs) const
  {
    return vertices_id == rhs.vertices_id;
  }
};

struct EdgeGeomData
{
  std::optional<DataObject::IdType> vertices_id;
  std::optional<DataObject::IdType> edges_id;

  bool operator==(const EdgeGeomData& rhs) const
  {
    return (vertices_id == rhs.vertices_id) && (edges_id == rhs.edges_id);
  }
};

struct TriangleGeomData
{
  std::optional<DataObject::IdType> vertices_id;
  std::optional<DataObject::IdType> edges_id;
  std::optional<DataObject::IdType> triangles_id;

  bool operator==(const TriangleGeomData& rhs) const
  {
    return (vertices_id == rhs.vertices_id) && (edges_id == rhs.edges_id) && (triangles_id == rhs.triangles_id);
  }
};

struct QuadGeomData
{
  std::optional<DataObject::IdType> vertices_id;
  std::optional<DataObject::IdType> edges_id;
  std::optional<DataObject::IdType> quads_id;

  bool operator==(const QuadGeomData& rhs) const
  {
    return (vertices_id == rhs.vertices_id) && (edges_id == rhs.edges_id) && (quads_id == rhs.quads_id);
  }
};

struct NodeBasedGeomData
{
  VertexGeomData vertex_data;
  EdgeGeomData edge_data;
  TriangleGeomData triangle_data;
  QuadGeomData quad_data;

  bool operator==(const NodeBasedGeomData& rhs) const
  {
    bool vertexCheck = (vertex_data == rhs.vertex_data);
    bool edgeCheck = (edge_data == rhs.edge_data);
    bool triangleCheck = (triangle_data == rhs.triangle_data);
    bool quadCheck = (quad_data == rhs.quad_data);
    return vertexCheck && edgeCheck && triangleCheck && quadCheck;
  }
};

NodeBasedGeomData GetNodeGeomData(const DataStructure& dataStructure)
{
  NodeBasedGeomData nodeData;

  DataPath vertexPath({k_VertexGroupName, "[Geometry] Vertex"});
  const auto* vertexGeomPtr = dataStructure.getDataAs<VertexGeom>(vertexPath);
  REQUIRE(vertexGeomPtr != nullptr);
  nodeData.vertex_data.vertices_id = vertexGeomPtr->getSharedVertexDataArrayId();

  DataPath edgePath({k_EdgeGroupName, "[Geometry] Edge"});
  const auto* edgeGeomPtr = dataStructure.getDataAs<EdgeGeom>(edgePath);
  REQUIRE(edgeGeomPtr != nullptr);
  nodeData.edge_data.vertices_id = edgeGeomPtr->getSharedVertexDataArrayId();
  nodeData.edge_data.edges_id = edgeGeomPtr->getEdgeListDataArrayId();

  DataPath trianglePath({k_TriangleGroupName, "[Geometry] Triangle"});
  const auto* triangleGeomPtr = dataStructure.getDataAs<TriangleGeom>(trianglePath);
  REQUIRE(triangleGeomPtr != nullptr);
  nodeData.triangle_data.vertices_id = triangleGeomPtr->getSharedVertexDataArrayId();
  nodeData.triangle_data.edges_id = triangleGeomPtr->getEdgeListDataArrayId();
  nodeData.triangle_data.triangles_id = triangleGeomPtr->getFaceListDataArrayId();

  DataPath quadPath({k_QuadGroupName, "[Geometry] Quad"});
  const auto* quadGeomPtr = dataStructure.getDataAs<QuadGeom>(quadPath);
  REQUIRE(quadGeomPtr != nullptr);
  nodeData.quad_data.vertices_id = quadGeomPtr->getSharedVertexDataArrayId();
  nodeData.quad_data.edges_id = quadGeomPtr->getEdgeListDataArrayId();
  nodeData.quad_data.quads_id = quadGeomPtr->getFaceListDataArrayId();

  return nodeData;
}

void CheckNodeGeomData(const DataStructure& dataStructure, const NodeBasedGeomData& nodeData)
{
  NodeBasedGeomData newNodeData = GetNodeGeomData(dataStructure);
  REQUIRE(newNodeData == nodeData);
}

// template <class T>
// HDF5::IdType GetId(const T& object)
//{
//   return object.getId();
// }

template <class H5ClassT>
H5ClassT CreateTempObject()
{
  if constexpr(std::is_same_v<H5ClassT, hdf5::H5FileIO>)
  {
    return hdf5::H5FileIO();
  }
  else
  {
    return H5ClassT();
  }
}

template <class H5ClassT>
H5ClassT TestH5ImplicitCopy(H5ClassT&& originalObject, std::string_view testedClassName)
{
  INFO(testedClassName)

  REQUIRE(originalObject.isValid());

  /*HDF5::IdType originalId = GetId(originalObject);*/

  H5ClassT moveConstructorObject(std::forward<H5ClassT>(originalObject));

  // REQUIRE_FALSE(originalObject.isValid());
  // REQUIRE(GetId(originalObject) != originalId);
  // REQUIRE(moveConstructorObject.isValid());
  // REQUIRE(GetId(moveConstructorObject) == originalId);

  H5ClassT moveOperatorObject = CreateTempObject<H5ClassT>();
  moveOperatorObject = std::move(moveConstructorObject);

  // REQUIRE_FALSE(moveConstructorObject.isValid());
  // REQUIRE(GetId(moveConstructorObject) != originalId);
  // REQUIRE(moveOperatorObject.isValid());
  // REQUIRE(GetId(moveOperatorObject) == originalId);

  return moveOperatorObject;
}
} // namespace

#if TEST_LEGACY
TEST_CASE("Read Legacy DREAM3D-NX Data")
{
  auto app = Application::GetOrCreateInstance();
  fs::path filepath = GetLegacyFilepath();
  REQUIRE(exists(filepath));
  {
    Result<DataStructure> result = dream3d::LoadDataStructureMetadata(filepath);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    DataStructure dataStructure = result.value();

    const std::string geomName = "Small IN100";
    const auto* imagePtr = dataStructure.getDataAs<ImageGeom>(DataPath({geomName}));
    REQUIRE(imagePtr != nullptr);
    REQUIRE(Equalsf(imagePtr->getOrigin(), FloatVec3Type(-47.0f, 0.0f, -29.0f)));
    REQUIRE(imagePtr->getDimensions() == SizeVec3Type(189, 201, 117));
    REQUIRE(Equalsf(imagePtr->getSpacing(), FloatVec3Type(0.25f, 0.25f, 0.25f)));

    {
      const std::string testDCName = "DataContainer";
      DataPath testDCPath({testDCName});
      auto* testDcPtr = dataStructure.getDataAs<DataGroup>(testDCPath);
      REQUIRE(testDcPtr != nullptr);

      DataPath testAMPath = testDCPath.createChildPath("AttributeMatrix");
      REQUIRE(dataStructure.getDataAs<AttributeMatrix>(DataPath({testAMPath})) != nullptr);

      REQUIRE(dataStructure.getDataAs<Int8ArrayType>(testAMPath.createChildPath("Int8")) != nullptr);
      REQUIRE(dataStructure.getDataAs<UInt8ArrayType>(testAMPath.createChildPath("UInt8")) != nullptr);
      REQUIRE(dataStructure.getDataAs<Float32ArrayType>(testAMPath.createChildPath("Float32")) != nullptr);
      REQUIRE(dataStructure.getDataAs<Float64ArrayType>(testAMPath.createChildPath("Float64")) != nullptr);
      REQUIRE(dataStructure.getDataAs<BoolArrayType>(testAMPath.createChildPath("Bool")) != nullptr);
    }

    {
      DataPath grainDataPath({geomName, "Grain Data"});
      REQUIRE(dataStructure.getData(grainDataPath) != nullptr);
      REQUIRE(dataStructure.getDataAs<NeighborList<int32_t>>(grainDataPath.createChildPath("NeighborList")) != nullptr);
      REQUIRE(dataStructure.getDataAs<Int32ArrayType>(grainDataPath.createChildPath("NumElements")) != nullptr);
      REQUIRE(dataStructure.getDataAs<Int32ArrayType>(grainDataPath.createChildPath("NumNeighbors")) != nullptr);
    }

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}
#endif

TEST_CASE("ImageGeometryIO")
{
  fs::path dataDir = GetDataDir();

  if(!fs::exists(dataDir))
  {
    REQUIRE(fs::create_directories(dataDir));
  }

  const DataPath imageGeomPath({"ImageGeom"});
  const std::string cellDataName = "CellData";
  const DataPath cellDataPath = imageGeomPath.createChildPath(cellDataName);
  const CreateImageGeometryAction::DimensionType dims = {10, 10, 10};
  const CreateImageGeometryAction::OriginType origin = {0.0f, 0.0f, 0.0f};
  const CreateImageGeometryAction::SpacingType spacing = {1.0f, 1.0f, 1.0f};

  DataStructure originalDataStructure;
  auto action = CreateImageGeometryAction(imageGeomPath, dims, origin, spacing, cellDataName, IGeometry::LengthUnit::Micrometer);
  Result<> actionResult = action.apply(originalDataStructure, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(actionResult);

  fs::path filePath = dataDir / "ImageGeometryIO.dream3d";

  {
    auto fileWriter = nx::core::hdf5::H5FileIO::WriteFile(filePath);
    REQUIRE(fileWriter.isValid());

    Result<> writeResult = hdf5::DataStructureWriter::WriteFile(originalDataStructure, fileWriter);
    SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  }

  {
    auto fileReader = nx::core::hdf5::H5FileIO::ReadFile(filePath);
    auto readResult = hdf5::DataStructureReader::ReadFile(fileReader);
    SIMPLNX_RESULT_REQUIRE_VALID(readResult);
    DataStructure newDataStructure = std::move(readResult.value());

    auto* imageGeomPtr = newDataStructure.getDataAs<ImageGeom>(imageGeomPath);
    REQUIRE(imageGeomPtr != nullptr);

    REQUIRE(imageGeomPtr->getDimensions() == SizeVec3Type(dims));
    REQUIRE(imageGeomPtr->getOrigin() == FloatVec3Type(origin));
    REQUIRE(imageGeomPtr->getSpacing() == FloatVec3Type(spacing));

    auto* cellDataPtr = imageGeomPtr->getCellData();
    REQUIRE(cellDataPtr != nullptr);

    REQUIRE(cellDataPtr->getName() == cellDataName);
    REQUIRE(imageGeomPtr->getCellDataPath() == cellDataPath);

    auto cellDataShape = std::vector<usize>(dims.crbegin(), dims.crend());

    REQUIRE(cellDataPtr->getShape() == cellDataShape);

    unit_test::CheckArraysInheritTupleDims(newDataStructure);
  }
}

// Invalid HDF5 objects must return recoverable attribute errors instead of throwing.
// This test exercises the empty-name formatting path.
TEST_CASE("H5ObjectIO: invalid object reads recover gracefully", "[simplnx][HDF5][H5ObjectIO]")
{
  auto app = Application::GetOrCreateInstance();

  nx::core::hdf5::H5GroupIO invalidGroup;
  REQUIRE_FALSE(invalidGroup.isValid());

  // getName() must not throw on an empty/invalid object.
  REQUIRE_NOTHROW(invalidGroup.getName());
  REQUIRE(invalidGroup.getName().empty());

  // Reading an attribute returns an invalid Result instead of throwing.
  Result<uint32> scalarResult;
  REQUIRE_NOTHROW(scalarResult = invalidGroup.readScalarAttribute<uint32>("SomeAttribute"));
  REQUIRE(scalarResult.invalid());

  Result<std::vector<uint32>> vectorResult;
  REQUIRE_NOTHROW(vectorResult = invalidGroup.readVectorAttribute<uint32>("SomeAttribute"));
  REQUIRE(vectorResult.invalid());
}

TEST_CASE("Node Based Geometry IO")
{
  unit_test::LoadPlugins();

  auto app = Application::GetOrCreateInstance();

  fs::path dataDir = GetDataDir();

  if(!fs::exists(dataDir))
  {
    REQUIRE(fs::create_directories(dataDir));
  }

  fs::path filePath = GetDataDir() / "NodeGeometryTest.dream3d";

  NodeBasedGeomData nodeData;

  // Write HDF5 file
  {
    DataStructure dataStructure = CreateNodeBasedGeometries();
    nodeData = GetNodeGeomData(dataStructure);
    nx::core::hdf5::H5FileIO fileWriter = nx::core::hdf5::H5FileIO::WriteFile(filePath);
    REQUIRE(fileWriter.isValid());

    auto resultH5 = hdf5::DataStructureWriter::WriteFile(dataStructure, fileWriter);
    SIMPLNX_RESULT_REQUIRE_VALID(resultH5);
  }

  // Read HDF5 file
  {
    auto fileReader = nx::core::hdf5::H5FileIO::ReadFile(filePath);
    REQUIRE(fileReader.isValid());

    auto readResult = hdf5::DataStructureReader::ReadFile(fileReader);
    SIMPLNX_RESULT_REQUIRE_VALID(readResult);
    DataStructure dataStructure = std::move(readResult.value());

    CheckNodeGeomData(dataStructure, nodeData);

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("NeighborList IO")
{
  auto app = Application::GetOrCreateInstance();

  fs::path dataDir = GetDataDir();

  if(!fs::exists(dataDir))
  {
    REQUIRE(fs::create_directories(dataDir));
  }

  fs::path filePath = GetDataDir() / "NeighborListTest.dream3d";

  // Write HDF5 file
  {
    DataStructure dataStructure;
    CreateNeighborList(dataStructure);
    auto fileWriter = nx::core::hdf5::H5FileIO::WriteFile(filePath);
    REQUIRE(fileWriter.isValid());

    Result<> writeResult = hdf5::DataStructureWriter::WriteFile(dataStructure, fileWriter);
    SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  }

  // Read HDF5 file
  {
    auto fileReader = nx::core::hdf5::H5FileIO::ReadFile(filePath);
    REQUIRE(fileReader.isValid());

    herr_t err = 0;
    auto readResult = hdf5::DataStructureReader::ReadFile(fileReader);
    SIMPLNX_RESULT_REQUIRE_VALID(readResult);
    DataStructure dataStructure = std::move(readResult.value());

    // auto neighborList = dataStructure.getDataAs<NeighborList<int64>>(DataPath({k_NeighborGroupName, "NeighborList"}));
    auto* neighborListPtr = dataStructure.getData(DataPath({k_NeighborGroupName, "NeighborList"}));
    REQUIRE(neighborListPtr != nullptr);

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("DataArray<bool> IO")
{
  auto app = Application::GetOrCreateInstance();

  fs::path dataDir = GetDataDir();

  if(!fs::exists(dataDir))
  {
    REQUIRE(fs::create_directories(dataDir));
  }

  fs::path filePath = GetDataDir() / "BoolArrayTest.dream3d";

  // Write HDF5 file
  {
    DataStructure dataStructure;
    CreateArrayTypes(dataStructure);
    nx::core::hdf5::H5FileIO fileWriter = nx::core::hdf5::H5FileIO::WriteFile(filePath);
    REQUIRE(fileWriter.isValid());

    Result<> writeResult = hdf5::DataStructureWriter::WriteFile(dataStructure, fileWriter);
    SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  }

  // Read HDF5 file
  {
    auto fileReader = nx::core::hdf5::H5FileIO::ReadFile(filePath);
    REQUIRE(fileReader.isValid());

    auto readResult = hdf5::DataStructureReader::ReadFile(fileReader);
    SIMPLNX_RESULT_REQUIRE_VALID(readResult);
    DataStructure dataStructure = std::move(readResult.value());

    REQUIRE(dataStructure.getDataAs<DataArray<int8>>(DataPath({"Int8Array"})) != nullptr);
    REQUIRE(dataStructure.getDataAs<DataArray<int16>>(DataPath({"Int16Array"})) != nullptr);
    REQUIRE(dataStructure.getDataAs<DataArray<int32>>(DataPath({"Int32Array"})) != nullptr);
    REQUIRE(dataStructure.getDataAs<DataArray<int64>>(DataPath({"Int64Array"})) != nullptr);
    REQUIRE(dataStructure.getDataAs<DataArray<uint8>>(DataPath({"UInt8Array"})) != nullptr);
    REQUIRE(dataStructure.getDataAs<DataArray<uint16>>(DataPath({"UInt16Array"})) != nullptr);
    REQUIRE(dataStructure.getDataAs<DataArray<uint32>>(DataPath({"UInt32Array"})) != nullptr);
    REQUIRE(dataStructure.getDataAs<DataArray<uint64>>(DataPath({"UInt64Array"})) != nullptr);
    REQUIRE(dataStructure.getDataAs<DataArray<float32>>(DataPath({"Float32Array"})) != nullptr);
    REQUIRE(dataStructure.getDataAs<DataArray<float64>>(DataPath({"Float64Array"})) != nullptr);
    REQUIRE(dataStructure.getDataAs<StringArray>(DataPath({"StringArray"})) != nullptr);

    BoolArrayType* boolArrayPtr = dataStructure.getDataAs<BoolArrayType>(DataPath({"BoolArray"}));
    REQUIRE(boolArrayPtr != nullptr);
    AbstractDataStore<bool>& boolStore = boolArrayPtr->getDataStoreRef();
    REQUIRE(boolStore[0] == false);
    REQUIRE(boolStore[1] == true);

    StringArray* stringArrayPtr = dataStructure.getDataAs<StringArray>(DataPath({"StringArray"}));
    REQUIRE(stringArrayPtr != nullptr);
    REQUIRE(stringArrayPtr->values() == std::vector<std::string>{"Foo", "Bar", "Bazz"});
  }

  // Read HDF5 file in preflight mode to make sure StringArrays import correctly
  {
    auto fileReader = nx::core::hdf5::H5FileIO::ReadFile(filePath);
    REQUIRE(fileReader.isValid());

    auto readResult = hdf5::DataStructureReader::ReadFile(fileReader, true);
    SIMPLNX_RESULT_REQUIRE_VALID(readResult);
    DataStructure dataStructure = std::move(readResult.value());

    StringArray* stringArrayPtr = dataStructure.getDataAs<StringArray>(DataPath({"StringArray"}));
    REQUIRE(stringArrayPtr != nullptr);
    REQUIRE(stringArrayPtr->size() == 3);

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("xdmf")
{
  DataStructure dataStructure;
  auto* vertexGeomPtr = VertexGeom::Create(dataStructure, "VertexGeom");
  DataObject::IdType geomId = vertexGeomPtr->getId();
  constexpr usize k_NumVerts = 100;
  std::random_device randomDevice;
  std::mt19937 generator(randomDevice());
  std::uniform_int_distribution<> intDistribution(0, 100);
  std::uniform_real_distribution<> realDistribution(-10.0f, 10.0f);
  auto vertsDataStore = std::make_unique<DataStore<float32>>(ShapeType{k_NumVerts}, ShapeType{3}, 0.0f);
  for(auto& item : vertsDataStore->createSpan())
  {
    item = static_cast<float32>(realDistribution(generator));
  }
  auto* vertsPtr = DataArray<float32>::Create(dataStructure, "Verts", std::move(vertsDataStore), geomId);
  auto* vertexDataPtr = AttributeMatrix::Create(dataStructure, "VertexData", {k_NumVerts}, geomId);
  vertexGeomPtr->setVertexAttributeMatrix(*vertexDataPtr);
  vertexGeomPtr->setVertices(*vertsPtr);
  auto vertexAssociatedData = std::make_unique<DataStore<int32>>(k_NumVerts, 0);
  for(auto& item : vertexAssociatedData->createSpan())
  {
    item = intDistribution(generator);
  }
  DataArray<int32>::Create(dataStructure, "Data", std::move(vertexAssociatedData), vertexDataPtr->getId());
  Result<> result = dream3d::WriteFile(GetDataDir() / "xdmfTest.dream3d", dataStructure, {}, true);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("H5 Utilities")
{
  REQUIRE_THROWS(nx::core::hdf5::GetNameFromBuffer(""));
  REQUIRE_THROWS(nx::core::hdf5::GetNameFromBuffer("/Group/"));
  std::string objectName = nx::core::hdf5::GetNameFromBuffer("/");
  REQUIRE(objectName == "/");
  objectName = nx::core::hdf5::GetNameFromBuffer("/Group/Geometry/Data");
  REQUIRE(objectName == "Data");
  objectName = nx::core::hdf5::GetNameFromBuffer("Data");
  REQUIRE(objectName == "Data");
  objectName = nx::core::hdf5::GetNameFromBuffer("/Data");
  REQUIRE(objectName == "Data");
}

TEST_CASE("HDF5ImplicitCopyReaderTest")
{
  STATIC_REQUIRE_FALSE(std::is_copy_constructible_v<hdf5::H5FileIO>);
  STATIC_REQUIRE_FALSE(std::is_copy_constructible_v<hdf5::H5GroupIO>);
  STATIC_REQUIRE_FALSE(std::is_copy_constructible_v<hdf5::H5DatasetIO>);
  fs::path filePath = GetDataDir() / "HDF5ImplicitCopyReaderTest.dream3d";
  {
    DataStructure dataStructure = GetTestDataStructure();

    Result<> writeFileResult = dream3d::WriteFile(filePath, dataStructure);
    SIMPLNX_RESULT_REQUIRE_VALID(writeFileResult);

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
  auto fileReader = hdf5::H5FileIO::ReadFile(filePath);
  hdf5::H5FileIO movedFile = TestH5ImplicitCopy(std::move(fileReader), "HDF5::H5FileIO");

  hdf5::H5GroupIO groupReader = movedFile.openGroup("DataStructure");
  hdf5::H5GroupIO movedGroup = TestH5ImplicitCopy(std::move(groupReader), "HDF5::H5GroupIO");

  hdf5::H5GroupIO groupReaderIntermediate = movedGroup.openGroup("Geometry");
  REQUIRE(groupReaderIntermediate.isValid());

  hdf5::H5DatasetIO datasetReader = groupReaderIntermediate.openDataset("DataArray");
  REQUIRE(datasetReader.getId() > 0);
  TestH5ImplicitCopy(std::move(datasetReader), "HDF5::H5DatasetIO");
}

TEST_CASE("HDF5ImplicitCopyWriterTest")
{
  STATIC_REQUIRE_FALSE(std::is_copy_constructible_v<hdf5::H5FileIO>);
  STATIC_REQUIRE_FALSE(std::is_copy_constructible_v<hdf5::H5GroupIO>);
  STATIC_REQUIRE_FALSE(std::is_copy_constructible_v<hdf5::H5DatasetIO>);

  fs::path outputPath = GetDataDir() / "HDF5ImplicitCopyWriterTest.h5";
  fs::remove(outputPath);

  auto fileWriter = hdf5::H5FileIO::WriteFile(outputPath);
  hdf5::H5FileIO movedFile = TestH5ImplicitCopy(std::move(fileWriter), "HDF5::H5FileIO");

  hdf5::H5GroupIO groupWriter = movedFile.createGroup("foo");
  TestH5ImplicitCopy(std::move(groupWriter), "HDF5::H5GroupIO");

  hdf5::H5DatasetIO datasetWriter = movedFile.createDataset("bar");
  std::array<int32, 5> data = {1, 2, 3, 4, 5};
  hdf5::H5DatasetIO::DimsType dims = {data.size()};
  Result<> datasetResult = datasetWriter.writeSpan<int32>(dims, nonstd::span<int32>(data));
  SIMPLNX_RESULT_REQUIRE_VALID(datasetResult);
  TestH5ImplicitCopy(std::move(datasetWriter), "HDF5::H5DatasetIO");
}

TEST_CASE("HDF5ImplicitCopyIOTest")
{
  STATIC_REQUIRE_FALSE(std::is_copy_constructible_v<hdf5::H5FileIO>);
  STATIC_REQUIRE_FALSE(std::is_copy_constructible_v<hdf5::H5GroupIO>);
  STATIC_REQUIRE_FALSE(std::is_copy_constructible_v<hdf5::H5DatasetIO>);
  STATIC_REQUIRE_FALSE(std::is_copy_assignable_v<hdf5::H5FileIO>);
  STATIC_REQUIRE_FALSE(std::is_copy_assignable_v<hdf5::H5GroupIO>);
  STATIC_REQUIRE_FALSE(std::is_copy_assignable_v<hdf5::H5DatasetIO>);

  fs::path filePath = GetDataDir() / "HDF5ImplicitCopyIOTest.dream3d";
  {
    DataStructure dataStructure = GetTestDataStructure();

    Result<> writeFileResult = dream3d::WriteFile(filePath, dataStructure);
    SIMPLNX_RESULT_REQUIRE_VALID(writeFileResult);

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }

  auto file1 = hdf5::H5FileIO::ReadFile(filePath);
  hdf5::H5FileIO fileIO = std::move(file1);
  hdf5::H5FileIO movedFile = TestH5ImplicitCopy(std::move(fileIO), "HDF5::H5FileIO");

  hdf5::H5GroupIO groupIO = movedFile.openGroup("DataStructure");
  hdf5::H5GroupIO movedGroup = TestH5ImplicitCopy(std::move(groupIO), "HDF5::H5GroupIO");

  hdf5::H5GroupIO groupIOIntermediate = movedGroup.openGroup("Geometry");
  REQUIRE(groupIOIntermediate.isValid());

  hdf5::H5DatasetIO datasetIO = groupIOIntermediate.openDataset("DataArray");
  REQUIRE(datasetIO.getId() > 0);
  TestH5ImplicitCopy(std::move(datasetIO), "HDF5::H5DatasetIO");
}

TEST_CASE("DataStructureWriter: WriteOptions round-trip", "[DataStructureWriter][WriteOptions]")
{
  nx::core::hdf5::DataStructureWriter writer;
  // Default compression level is 0 (off).
  REQUIRE(writer.getWriteOptions().compression_level == 0);

  nx::core::hdf5::DataStructureWriter::WriteOptions options;
  options.compression_level = 7;
  writer.setWriteOptions(options);
  REQUIRE(writer.getWriteOptions().compression_level == 7);
}

TEST_CASE("DataStructureAppend")
{
  const fs::path inputFilePath = fs::path(unit_test::k_SourceDir.view()) / "test/Data/geoms.dream3d";
  const fs::path outputFilePath = GetDataDir() / "DataStructureAppend.dream3d";
  const DataPath originalArrayPath({"foo"});

  DataStructure baseDataStructure;

  auto createArrayResult = array_creation_utilities::CreateArray<int32>(baseDataStructure, {10, 10, 10}, {3}, originalArrayPath, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(createArrayResult);

  const auto& originalArray = baseDataStructure.getDataRefAs<Int32ArrayType>(originalArrayPath);

  Result<> writeResult = dream3d::WriteFile(outputFilePath, baseDataStructure);
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);

  DataStructure exemplarDataStructure = unit_test::LoadDataStructure(inputFilePath);

  usize currentTopLevelSize = baseDataStructure.getTopLevelData().size();
  for(const DataObject* objectPtr : exemplarDataStructure.getTopLevelData())
  {
    REQUIRE(objectPtr != nullptr);
    DataPath path({objectPtr->getName()});
    auto appendResult = dream3d::AppendFile(outputFilePath, exemplarDataStructure, path);
    SIMPLNX_RESULT_REQUIRE_VALID(appendResult);

    DataStructure appendedDataStructure = unit_test::LoadDataStructure(outputFilePath);

    currentTopLevelSize++;

    REQUIRE(currentTopLevelSize == appendedDataStructure.getTopLevelData().size());

    REQUIRE(appendedDataStructure.containsData(originalArrayPath));
    REQUIRE(appendedDataStructure.containsData(path));

    const DataObject& appendedOriginalArray = appendedDataStructure.getDataRef(originalArrayPath);
    REQUIRE(unit_test::comparison::CompareDataObject(originalArray, appendedOriginalArray));

    const DataObject& appendedObject = appendedDataStructure.getDataRef(path);
    const DataObject& exemplarObject = exemplarDataStructure.getDataRef(path);

    REQUIRE(unit_test::comparison::CompareDataObject(exemplarObject, appendedObject));

    unit_test::CheckArraysInheritTupleDims(appendedDataStructure);
  }

  // Failure states

  // empty path
  auto appendFailureResult1 = dream3d::AppendFile(outputFilePath, baseDataStructure, DataPath());
  SIMPLNX_RESULT_REQUIRE_INVALID(appendFailureResult1);

  // not top level
  auto appendFailureResult2 = dream3d::AppendFile(outputFilePath, baseDataStructure, DataPath({"foo", "bar"}));
  SIMPLNX_RESULT_REQUIRE_INVALID(appendFailureResult2);

  // target already exists
  auto appendFailureResult3 = dream3d::AppendFile(outputFilePath, baseDataStructure, originalArrayPath);
  SIMPLNX_RESULT_REQUIRE_INVALID(appendFailureResult3);
}

TEST_CASE("H5DatasetIO: writeSpan uses chunked+deflate when compression level > 0", "[H5DatasetIO][Compression]")
{
  const fs::path outPath = fs::path(nx::core::unit_test::k_BinaryTestOutputDir.view()) / "dataset_compression.h5";
  fs::remove(outPath);

  const std::string datasetName = "compressed_data";
  std::vector<float> payload(1'000'000);
  std::iota(payload.begin(), payload.end(), 0.0f);

  {
    auto fileWriter = nx::core::hdf5::H5FileIO::WriteFile(outPath);
    REQUIRE(fileWriter.isValid());
    auto group = fileWriter.createGroup("g");
    auto dataset = group.createDataset(datasetName);
    dataset.setCompressionLevel(5);
    auto wr = dataset.writeSpan<float>({payload.size()}, nonstd::span<const float>(payload.data(), payload.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(wr);
  }

  const auto info = nx::core::unit_test::RequireValue(nx::core::unit_test::ProbeHdf5Dataset(outPath, "g/" + datasetName));
  REQUIRE(info.layout == nx::core::unit_test::DatasetLayout::Chunked);
  REQUIRE(info.has_deflate);
  REQUIRE(info.deflate_level == 5);
}

TEST_CASE("H5DatasetIO: writeSpan stays contiguous when compression level is 0", "[H5DatasetIO][Compression]")
{
  const fs::path outPath = fs::path(nx::core::unit_test::k_BinaryTestOutputDir.view()) / "dataset_no_compression.h5";
  fs::remove(outPath);

  std::vector<float> payload(1'000'000, 3.14f);

  {
    auto fileWriter = nx::core::hdf5::H5FileIO::WriteFile(outPath);
    REQUIRE(fileWriter.isValid());
    auto group = fileWriter.createGroup("g");
    auto dataset = group.createDataset("d");
    // Leave m_CompressionLevel at its 0 default — the opt-in path is not triggered.
    auto wr = dataset.writeSpan<float>({payload.size()}, nonstd::span<const float>(payload.data(), payload.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(wr);
  }

  const auto info = nx::core::unit_test::RequireValue(nx::core::unit_test::ProbeHdf5Dataset(outPath, "g/d"));
  REQUIRE(info.layout == nx::core::unit_test::DatasetLayout::Contiguous);
  REQUIRE(info.has_deflate == false);
}

TEST_CASE("H5DatasetIO: writeSpan bypasses chunking for small arrays even with compression on", "[H5DatasetIO][Compression]")
{
  const fs::path outPath = fs::path(nx::core::unit_test::k_BinaryTestOutputDir.view()) / "dataset_small_bypass.h5";
  fs::remove(outPath);

  // 100 floats = 400 bytes, below the 16 KiB bypass — DCPL helper returns H5P_DEFAULT.
  std::vector<float> payload(100, 1.0f);

  {
    auto fileWriter = nx::core::hdf5::H5FileIO::WriteFile(outPath);
    REQUIRE(fileWriter.isValid());
    auto group = fileWriter.createGroup("g");
    auto dataset = group.createDataset("d");
    dataset.setCompressionLevel(9);
    auto wr = dataset.writeSpan<float>({payload.size()}, nonstd::span<const float>(payload.data(), payload.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(wr);
  }

  const auto info = nx::core::unit_test::RequireValue(nx::core::unit_test::ProbeHdf5Dataset(outPath, "g/d"));
  REQUIRE(info.layout == nx::core::unit_test::DatasetLayout::Contiguous);
  REQUIRE(info.has_deflate == false);
}

TEST_CASE("H5ContainerIO: lazy dataset writers retain the destination file path", "[simplnx][HDF5][H5ContainerIO]")
{
  const fs::path path = GetDataDir() / "dataset_writer_path.h5";
  DatatypeFixtureFile cleanup{path};
  auto file = hdf5::H5FileIO::WriteFile(path);
  REQUIRE(file.isValid());
  auto group = file.createGroup("Target");
  REQUIRE(group.isValid());

  const auto rootDataset = file.createDataset("RootValues");
  const auto nestedPtr = group.createDatasetPtr("NestedValues");
  REQUIRE(nestedPtr != nullptr);
  CHECK(rootDataset.getFilePath() == path);
  CHECK(nestedPtr->getFilePath() == path);
  CHECK_FALSE(file.exists("RootValues"));
  CHECK_FALSE(group.exists("NestedValues"));

  const auto groupClosed = group.close();
  SIMPLNX_RESULT_REQUIRE_VALID(groupClosed);
  const auto fileClosed = file.close();
  SIMPLNX_RESULT_REQUIRE_VALID(fileClosed);
}

TEST_CASE("H5DatasetIO: writeString rejects an existing dataset and preserves its value", "[simplnx][HDF5][H5DatasetIO]")
{
  const fs::path path = GetDataDir() / "dataset_write_string.h5";
  DatatypeFixtureFile cleanup{path};
  auto file = hdf5::H5FileIO::WriteFile(path);
  REQUIRE(file.isValid());
  auto dataset = file.createDataset("Pipeline");
  const auto original = dataset.writeString("original");
  SIMPLNX_RESULT_REQUIRE_VALID(original);
  const auto replacement = dataset.writeString("replacement");
  SIMPLNX_RESULT_REQUIRE_INVALID(replacement);
  REQUIRE(replacement.errors().size() == 1);
  CHECK(replacement.errors()[0].code == -20604);
  CHECK(replacement.errors()[0].message.find("Pipeline") != std::string::npos);
  CHECK(file.openDataset("Pipeline").readAsString() == "original");
}

TEST_CASE("H5DatasetIO: a failed string vector write preserves the open dataset", "[simplnx][HDF5][H5DatasetIO]")
{
  const fs::path path = GetDataDir() / "dataset_write_string_vector.h5";
  DatatypeFixtureFile cleanup{path};
  auto file = hdf5::H5FileIO::WriteFile(path);
  REQUIRE(file.isValid());
  auto dataset = file.createDataset("Labels");
  const std::vector<std::string> labels{"first", "", "third"};
  const auto written = dataset.writeVectorOfStrings(labels);
  SIMPLNX_RESULT_REQUIRE_VALID(written);
  const auto originalId = dataset.getId();
  const auto replacement = dataset.writeVectorOfStrings({"replacement"});
  SIMPLNX_RESULT_REQUIRE_INVALID(replacement);
  REQUIRE(replacement.errors().size() == 1);
  CHECK(replacement.errors()[0].code == -20614);
  CHECK(replacement.errors()[0].message.find("Labels") != std::string::npos);
  REQUIRE(dataset.isValid());
  CHECK(dataset.getId() == originalId);
  CHECK(dataset.readAsVectorOfStrings() == labels);
}

TEST_CASE("H5DatasetIO: value getters release temporary datatype handles", "[simplnx][HDF5][H5DatasetIO][Lifetime]")
{
  const fs::path path = GetDataDir() / "dataset_type_getter_lifetime.h5";
  fs::create_directories(path.parent_path());
  DatatypeFixtureFile cleanup{path};
  auto file = hdf5::H5FileIO::WriteFile(path);
  REQUIRE(file.isValid());
  auto dataset = file.createDataset("values");
  const std::vector<int32> values{7, 11, 19, 23};
  const auto written = dataset.writeSpan<int32>({values.size()}, nonstd::span<const int32>(values.data(), values.size()));
  REQUIRE(written.valid());
  REQUIRE(dataset.getId() >= 0);
  const int64 baseline = CountHdf5DatatypeIds();
  REQUIRE(baseline >= 0);
  constexpr usize k_Repetitions = 32;

  SECTION("getClassType returns the class without retaining temporary identifiers")
  {
    for(usize repetition = 0; repetition < k_Repetitions; ++repetition)
    {
      CHECK(dataset.getClassType() == H5T_INTEGER);
    }
    CHECK(CountHdf5DatatypeIds() == baseline);
  }
  SECTION("getTypeSize returns the scalar size without retaining temporary identifiers")
  {
    for(usize repetition = 0; repetition < k_Repetitions; ++repetition)
    {
      CHECK(dataset.getTypeSize() == sizeof(int32));
    }
    CHECK(CountHdf5DatatypeIds() == baseline);
  }
  SECTION("getTypeId preserves caller ownership until explicit close")
  {
    auto returnedType = dataset.getTypeId();
    {
      const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
      auto type = std::move(returnedType);
      REQUIRE(type.isValid());
      CHECK(H5Iis_valid(type.get()) > 0);
      CHECK(H5Tget_class(type.get()) == H5T_INTEGER);
      CHECK(H5Tget_size(type.get()) == sizeof(int32));
      CHECK(H5Fget_obj_count(H5F_OBJ_ALL, H5F_OBJ_DATATYPE) == baseline + 1);
      REQUIRE(type.close() >= 0);
    }
    CHECK(CountHdf5DatatypeIds() == baseline);
  }
}

TEST_CASE("H5DatasetIO: move assignment preserves single dataset ownership", "[simplnx][HDF5][H5DatasetIO][Lifetime]")
{
  const fs::path path = GetDataDir() / "dataset_move_assignment_lifetime.h5";
  fs::create_directories(path.parent_path());
  DatatypeFixtureFile cleanup{path};
  const std::vector<int32> firstValues{11};
  const std::vector<int32> secondValues{22};
  const int64 initialDatasetCount = CountHdf5DatasetIds();
  REQUIRE(initialDatasetCount >= 0);

  {
    auto file = hdf5::H5FileIO::WriteFile(path);
    REQUIRE(file.isValid());
    {
      auto first = file.createDataset("first");
      REQUIRE(first.writeSpan<int32>({firstValues.size()}, nonstd::span<const int32>(firstValues.data(), firstValues.size())).valid());
      auto second = file.createDataset("second");
      REQUIRE(second.writeSpan<int32>({secondValues.size()}, nonstd::span<const int32>(secondValues.data(), secondValues.size())).valid());
    }
    REQUIRE(CountHdf5DatasetIds() == initialDatasetCount);

    {
      auto destination = file.openDataset("first");
      auto source = file.openDataset("second");
      const hid_t displacedId = destination.getId();
      const hid_t transferredId = source.getId();
      REQUIRE(displacedId > 0);
      REQUIRE(transferredId > 0);
      REQUIRE(CountHdf5DatasetIds() == initialDatasetCount + 2);
      source.setCompressionLevel(6);

      destination = std::move(source);

      // The test checks the moved-from dataset on purpose.
      CHECK_FALSE(source.isValid()); // NOLINT(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
      CHECK(destination.getId() == transferredId);
      CHECK(destination.getCompressionLevel() == 6);
      CHECK_FALSE(IsHdf5IdValid(displacedId));
      CHECK(IsHdf5IdValid(transferredId));
      CHECK(CountHdf5DatasetIds() == initialDatasetCount + 1);
    }
    REQUIRE(CountHdf5DatasetIds() == initialDatasetCount);

    {
      hdf5::H5DatasetIO destination;
      auto source = file.openDataset("first");
      const hid_t transferredId = source.getId();
      REQUIRE(transferredId > 0);
      REQUIRE(CountHdf5DatasetIds() == initialDatasetCount + 1);

      destination = std::move(source);

      // The test checks the moved-from dataset on purpose.
      CHECK_FALSE(source.isValid()); // NOLINT(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
      CHECK(destination.getId() == transferredId);
      CHECK(IsHdf5IdValid(transferredId));
      CHECK(CountHdf5DatasetIds() == initialDatasetCount + 1);
    }
    REQUIRE(CountHdf5DatasetIds() == initialDatasetCount);

    {
      auto destination = file.openDataset("first");
      auto source = file.openDataset("second");
      const hid_t displacedId = destination.getId();
      REQUIRE(displacedId > 0);
      REQUIRE(CountHdf5DatasetIds() == initialDatasetCount + 1);

      destination = std::move(source);

      // The test checks the moved-from dataset on purpose.
      CHECK_FALSE(source.isValid()); // NOLINT(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
      CHECK_FALSE(destination.isValid());
      CHECK(destination.getNamePath() == "second");
      CHECK_FALSE(IsHdf5IdValid(displacedId));
      CHECK(CountHdf5DatasetIds() == initialDatasetCount);
      CHECK(destination.getId() > 0);
      CHECK(CountHdf5DatasetIds() == initialDatasetCount + 1);
    }
    REQUIRE(CountHdf5DatasetIds() == initialDatasetCount);

    {
      hdf5::H5DatasetIO destination;
      hdf5::H5DatasetIO source;

      destination = std::move(source);

      // The test checks the moved-from dataset on purpose.
      CHECK_FALSE(source.isValid()); // NOLINT(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
      CHECK_FALSE(destination.isValid());
      CHECK(CountHdf5DatasetIds() == initialDatasetCount);
    }

    {
      auto dataset = file.openDataset("first");
      const hid_t originalId = dataset.getId();
      REQUIRE(originalId > 0);
      dataset.setCompressionLevel(4);
      auto* aliasPtr = &dataset;

      dataset = std::move(*aliasPtr);

      CHECK(dataset.getId() == originalId);
      CHECK(dataset.getCompressionLevel() == 4);
      CHECK(IsHdf5IdValid(originalId));
      CHECK(CountHdf5DatasetIds() == initialDatasetCount + 1);
    }
    REQUIRE(CountHdf5DatasetIds() == initialDatasetCount);

    {
      auto dataset = file.openDataset("second");
      auto* aliasPtr = &dataset;

      dataset = std::move(*aliasPtr);

      CHECK_FALSE(dataset.isValid());
      CHECK(dataset.getNamePath() == "second");
      CHECK(CountHdf5DatasetIds() == initialDatasetCount);
    }
  }

  REQUIRE(CountHdf5DatasetIds() == initialDatasetCount);
  auto replacement = hdf5::H5FileIO::WriteFile(path);
  REQUIRE(replacement.isValid());
}

TEST_CASE("HDF5 ApiLock serializes access via SIMPLNX_H5SUPPORT_MUTEX_LOCK", "[simplnx][HDF5]")
{
#ifdef SIMPLNX_H5Support_USE_MUTEX
  // Each thread increments one shared counter under SIMPLNX_H5SUPPORT_MUTEX_LOCK().
  // The exact total proves that one shared ApiLock protects every update.
  constexpr int k_Threads = 8;
  constexpr int k_Iters = 20000;
  int counter = 0;
  std::vector<std::thread> workers;
  workers.reserve(k_Threads);
  for(int t = 0; t < k_Threads; ++t)
  {
    workers.emplace_back([&counter]() {
      for(int i = 0; i < k_Iters; ++i)
      {
        SIMPLNX_H5SUPPORT_MUTEX_LOCK();
        ++counter;
      }
    });
  }
  for(auto& worker : workers)
  {
    worker.join();
  }
  REQUIRE(counter == k_Threads * k_Iters);
#else
  SUCCEED("SIMPLNX_H5Support_USE_MUTEX disabled; SIMPLNX_H5SUPPORT_MUTEX_LOCK is intentionally a no-op");
#endif
}

namespace
{
using ConnectivityListsType = std::vector<std::vector<IGeometry::MeshIndexType>>;

const std::string k_ConnectivityTriangleName = "ConnectivityTriangles";
const std::string k_ConnectivityEdgeName = "ConnectivityEdges";
// Two triangles sharing the diagonal 0-2 of a unit square, and a two-edge path 0-1-2.
const ConnectivityListsType k_TriangleIncidence = {{0, 1}, {0}, {0, 1}, {1}};
const ConnectivityListsType k_TriangleNeighbors = {{1}, {0}};
const ConnectivityListsType k_EdgeIncidence = {{0}, {0, 1}, {1}};
const ConnectivityListsType k_EdgeNeighbors = {{1}, {0}};

template <typename T>
DataArray<T>& CreateConnectivityFixtureArray(DataStructure& dataStructure, const DataPath& path, usize tuples, usize components, const std::vector<T>& values)
{
  const auto created = array_creation_utilities::CreateArray<T>(dataStructure, {tuples}, {components}, path, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  auto* arrayPtr = dataStructure.getDataAs<DataArray<T>>(path);
  REQUIRE(arrayPtr != nullptr);
  REQUIRE(arrayPtr->getSize() == values.size());
  for(usize index = 0; index < values.size(); ++index)
  {
    (*arrayPtr)[index] = values[index];
  }
  return *arrayPtr;
}

TriangleGeom& CreateConnectivityTriangles(DataStructure& dataStructure)
{
  auto* geometryPtr = TriangleGeom::Create(dataStructure, k_ConnectivityTriangleName);
  REQUIRE(geometryPtr != nullptr);
  const DataPath geometryPath({k_ConnectivityTriangleName});
  geometryPtr->setVertices(CreateConnectivityFixtureArray<float32>(dataStructure, geometryPath.createChildPath("Vertices"), 4, 3, {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0}));
  geometryPtr->setFaceList(CreateConnectivityFixtureArray<IGeometry::MeshIndexType>(dataStructure, geometryPath.createChildPath("Faces"), 2, 3, {0, 1, 2, 0, 2, 3}));
  return *geometryPtr;
}

EdgeGeom& CreateConnectivityEdges(DataStructure& dataStructure)
{
  auto* geometryPtr = EdgeGeom::Create(dataStructure, k_ConnectivityEdgeName);
  REQUIRE(geometryPtr != nullptr);
  const DataPath geometryPath({k_ConnectivityEdgeName});
  geometryPtr->setVertices(CreateConnectivityFixtureArray<float32>(dataStructure, geometryPath.createChildPath("Vertices"), 3, 3, {0, 0, 0, 1, 0, 0, 2, 0, 0}));
  geometryPtr->setEdgeList(CreateConnectivityFixtureArray<IGeometry::MeshIndexType>(dataStructure, geometryPath.createChildPath("Edges"), 2, 2, {0, 1, 1, 2}));
  return *geometryPtr;
}

ConnectivityListsType ReadConnectivity(const DataStructure& dataStructure, const std::optional<DataObject::IdType>& id)
{
  const auto* listPtr = dataStructure.getDataAs<IGeometry::ElementDynamicListType>(nx::core::unit_test::RequireValue(id));
  REQUIRE(listPtr != nullptr);
  ConnectivityListsType lists(listPtr->size());
  for(usize index = 0; index < listPtr->size(); ++index)
  {
    const auto* membersPtr = listPtr->getElementListPointer(index);
    lists[index].assign(membersPtr, membersPtr + listPtr->getNumberOfElements(index));
    std::sort(lists[index].begin(), lists[index].end());
  }
  return lists;
}

/**
 * @brief Requires that a DataStructure read from a file holds no connectivity cache anywhere.
 * @param dataStructure Reloaded structure to inspect.
 * @param geometryPath Geometry whose connectivity associations must be unset.
 */
void RequireNoConnectivity(const DataStructure& dataStructure, const DataPath& geometryPath)
{
  const auto* geometryPtr = dataStructure.getDataAs<INodeGeometry1D>(geometryPath);
  REQUIRE(geometryPtr != nullptr);
  CHECK_FALSE(geometryPtr->getElementContainingVertId().has_value());
  CHECK_FALSE(geometryPtr->getElementNeighborsId().has_value());
  for(const DataObject::IdType id : dataStructure.getAllDataObjectIds())
  {
    const DataObject* objectPtr = dataStructure.getData(id);
    REQUIRE(objectPtr != nullptr);
    CAPTURE(objectPtr->getName());
    CHECK(objectPtr->getDataObjectType() != DataObject::Type::DynamicListArray);
  }
}

/**
 * @struct LiveConnectivity
 * @brief Captures the identity and contents of a geometry's live connectivity.
 */
struct LiveConnectivity
{
  LiveConnectivity() = default;
  /**
   * @brief Captures both connectivity lists of a geometry.
   * @param dataStructure Structure that owns the geometry and its lists.
   * @param geometry Geometry to capture.
   * @pre Both of the geometry's connectivity associations name existing ElementDynamicList objects.
   */
  LiveConnectivity(const DataStructure& dataStructure, const INodeGeometry1D& geometry)
  : incidence_id(geometry.getElementContainingVertId())
  , neighbors_id(geometry.getElementNeighborsId())
  , incidence_object(dataStructure.getData(nx::core::unit_test::RequireValue(incidence_id)))
  , neighbors_object(dataStructure.getData(nx::core::unit_test::RequireValue(neighbors_id)))
  , incidence(ReadConnectivity(dataStructure, incidence_id))
  , neighbors(ReadConnectivity(dataStructure, neighbors_id))
  {
  }
  ~LiveConnectivity() noexcept = default;
  LiveConnectivity(const LiveConnectivity&) = default;
  LiveConnectivity(LiveConnectivity&&) noexcept = default;
  LiveConnectivity& operator=(const LiveConnectivity&) = default;
  LiveConnectivity& operator=(LiveConnectivity&&) noexcept = default;

  std::optional<DataObject::IdType> incidence_id;
  std::optional<DataObject::IdType> neighbors_id;
  const DataObject* incidence_object = nullptr;
  const DataObject* neighbors_object = nullptr;
  ConnectivityListsType incidence;
  ConnectivityListsType neighbors;
};

void RequireLiveConnectivity(const DataStructure& dataStructure, const INodeGeometry1D& geometry, const LiveConnectivity& expected)
{
  REQUIRE(geometry.getElementContainingVertId() == expected.incidence_id);
  REQUIRE(geometry.getElementNeighborsId() == expected.neighbors_id);
  CHECK(dataStructure.getData(nx::core::unit_test::RequireValue(expected.incidence_id)) == expected.incidence_object);
  CHECK(dataStructure.getData(nx::core::unit_test::RequireValue(expected.neighbors_id)) == expected.neighbors_object);
  CHECK(ReadConnectivity(dataStructure, expected.incidence_id) == expected.incidence);
  CHECK(ReadConnectivity(dataStructure, expected.neighbors_id) == expected.neighbors);
}

std::vector<std::string> TopLevelNamesInFile(const fs::path& filePath, DataObject::IdType& nextId)
{
  auto file = hdf5::H5FileIO::ReadFile(filePath);
  REQUIRE(file.isValid());
  auto group = file.openGroup(nx::core::constants::k_DataStructureTag);
  REQUIRE(group.isValid());
  auto nextIdResult = group.readScalarAttribute<DataObject::IdType>(nx::core::constants::k_NextIdTag);
  SIMPLNX_RESULT_REQUIRE_VALID(nextIdResult);
  nextId = nextIdResult.value();
  auto names = group.getChildNames();
  std::ranges::sort(names);
  return names;
}
} // namespace

TEST_CASE("DataStructureWriter: geometry connectivity is omitted and rebuilt after reload", "[simplnx][HDF5][Connectivity]")
{
  const fs::path filePath = GetDataDir() / "ConnectivityRoundTrip.dream3d";
  DataStructure dataStructure;
  auto& triangles = CreateConnectivityTriangles(dataStructure);
  auto& edges = CreateConnectivityEdges(dataStructure);
  const auto triangleSupport = triangles.findElementNeighbors(false);
  SIMPLNX_RESULT_REQUIRE_VALID(triangleSupport);
  const auto edgeSupport = edges.findElementNeighbors(false);
  SIMPLNX_RESULT_REQUIRE_VALID(edgeSupport);
  const LiveConnectivity triangleBefore(dataStructure, triangles);
  const LiveConnectivity edgeBefore(dataStructure, edges);
  REQUIRE(triangleBefore.incidence == k_TriangleIncidence);
  REQUIRE(triangleBefore.neighbors == k_TriangleNeighbors);
  REQUIRE(edgeBefore.incidence == k_EdgeIncidence);
  REQUIRE(edgeBefore.neighbors == k_EdgeNeighbors);

  const auto saveResult = hdf5::DataStructureWriter::WriteFile(dataStructure, filePath);
  SIMPLNX_RESULT_REQUIRE_VALID(saveResult);
  RequireLiveConnectivity(dataStructure, triangles, triangleBefore);
  RequireLiveConnectivity(dataStructure, edges, edgeBefore);

  auto readResult = hdf5::DataStructureReader::ReadFile(filePath);
  SIMPLNX_RESULT_REQUIRE_VALID(readResult);
  DataStructure& reloaded = readResult.value();
  RequireNoConnectivity(reloaded, DataPath({k_ConnectivityTriangleName}));
  RequireNoConnectivity(reloaded, DataPath({k_ConnectivityEdgeName}));
  for(const auto& path : {DataPath({k_ConnectivityTriangleName, "Vertices"}), DataPath({k_ConnectivityTriangleName, "Faces"}), DataPath({k_ConnectivityEdgeName, "Vertices"}),
                          DataPath({k_ConnectivityEdgeName, "Edges"})})
  {
    CAPTURE(path.toString());
    REQUIRE(unit_test::comparison::CompareDataObject(dataStructure.getDataRef(path), reloaded.getDataRef(path)));
  }

  auto& reloadedTriangles = reloaded.getDataRefAs<TriangleGeom>(DataPath({k_ConnectivityTriangleName}));
  auto& reloadedEdges = reloaded.getDataRefAs<EdgeGeom>(DataPath({k_ConnectivityEdgeName}));
  const auto reloadedTriangleSupport = reloadedTriangles.findElementNeighbors(false);
  SIMPLNX_RESULT_REQUIRE_VALID(reloadedTriangleSupport);
  const auto reloadedEdgeSupport = reloadedEdges.findElementNeighbors(false);
  SIMPLNX_RESULT_REQUIRE_VALID(reloadedEdgeSupport);
  CHECK(ReadConnectivity(reloaded, reloadedTriangles.getElementContainingVertId()) == k_TriangleIncidence);
  CHECK(ReadConnectivity(reloaded, reloadedTriangles.getElementNeighborsId()) == k_TriangleNeighbors);
  CHECK(ReadConnectivity(reloaded, reloadedEdges.getElementContainingVertId()) == k_EdgeIncidence);
  CHECK(ReadConnectivity(reloaded, reloadedEdges.getElementNeighborsId()) == k_EdgeNeighbors);
  unit_test::CheckArraysInheritTupleDims(reloaded);
}

TEST_CASE("DataStructureWriter: shared connectivity is omitted at every parent", "[simplnx][HDF5][Connectivity]")
{
  const fs::path filePath = GetDataDir() / "ConnectivityShared.dream3d";
  DataStructure dataStructure;
  auto& triangles = CreateConnectivityTriangles(dataStructure);
  const auto triangleSupport = triangles.findElementNeighbors(false);
  SIMPLNX_RESULT_REQUIRE_VALID(triangleSupport);
  auto* groupPtr = DataGroup::Create(dataStructure, "SharedGroup");
  REQUIRE(groupPtr != nullptr);
  REQUIRE(dataStructure.setAdditionalParent(nx::core::unit_test::RequireValue(triangles.getElementNeighborsId()), groupPtr->getId()));
  const LiveConnectivity before(dataStructure, triangles);

  const auto saveResult = hdf5::DataStructureWriter::WriteFile(dataStructure, filePath);
  SIMPLNX_RESULT_REQUIRE_VALID(saveResult);
  RequireLiveConnectivity(dataStructure, triangles, before);

  auto readResult = hdf5::DataStructureReader::ReadFile(filePath);
  SIMPLNX_RESULT_REQUIRE_VALID(readResult);
  RequireNoConnectivity(readResult.value(), DataPath({k_ConnectivityTriangleName}));
  const auto* reloadedGroupPtr = readResult.value().getDataAs<DataGroup>(DataPath({"SharedGroup"}));
  REQUIRE(reloadedGroupPtr != nullptr);
  CHECK(reloadedGroupPtr->getSize() == 0);
}

TEST_CASE("DataStructureWriter: appended geometry drops its connectivity", "[simplnx][HDF5][Connectivity]")
{
  const fs::path filePath = GetDataDir() / "ConnectivityAppend.dream3d";
  DataStructure baseDataStructure;
  CreateConnectivityFixtureArray<int32>(baseDataStructure, DataPath({"foo"}), 2, 1, {7, 8});
  const auto baseSaveResult = hdf5::DataStructureWriter::WriteFile(baseDataStructure, filePath);
  SIMPLNX_RESULT_REQUIRE_VALID(baseSaveResult);

  DataStructure dataStructure;
  auto& triangles = CreateConnectivityTriangles(dataStructure);
  const auto triangleSupport = triangles.findElementNeighbors(false);
  SIMPLNX_RESULT_REQUIRE_VALID(triangleSupport);
  const LiveConnectivity before(dataStructure, triangles);

  const auto appendResult = hdf5::DataStructureWriter::AppendFile(filePath, dataStructure, DataPath({k_ConnectivityTriangleName}));
  SIMPLNX_RESULT_REQUIRE_VALID(appendResult);
  RequireLiveConnectivity(dataStructure, triangles, before);

  auto readResult = hdf5::DataStructureReader::ReadFile(filePath);
  SIMPLNX_RESULT_REQUIRE_VALID(readResult);
  const DataStructure& reloaded = readResult.value();
  RequireNoConnectivity(reloaded, DataPath({k_ConnectivityTriangleName}));
  const auto& reloadedTriangles = reloaded.getDataRefAs<TriangleGeom>(DataPath({k_ConnectivityTriangleName}));
  CHECK(reloadedTriangles.getVertices() == reloaded.getDataAs<Float32ArrayType>(DataPath({k_ConnectivityTriangleName, "Vertices"})));
  CHECK(reloadedTriangles.getFaces() == reloaded.getDataAs<IGeometry::SharedFaceListType>(DataPath({k_ConnectivityTriangleName, "Faces"})));
  REQUIRE(unit_test::comparison::CompareDataObject(dataStructure.getDataRef(DataPath({k_ConnectivityTriangleName, "Faces"})), reloaded.getDataRef(DataPath({k_ConnectivityTriangleName, "Faces"}))));
  REQUIRE(reloaded.containsData(DataPath({"foo"})));
}

TEST_CASE("DataStructureWriter: appended geometry drops an external connectivity cache", "[simplnx][HDF5][Connectivity]")
{
  const fs::path filePath = GetDataDir() / "ConnectivityAppendExternal.dream3d";
  DataStructure baseDataStructure;
  CreateConnectivityFixtureArray<int32>(baseDataStructure, DataPath({"foo"}), 2, 1, {7, 8});
  const auto baseSaveResult = hdf5::DataStructureWriter::WriteFile(baseDataStructure, filePath);
  SIMPLNX_RESULT_REQUIRE_VALID(baseSaveResult);

  // The geometry, its two arrays and then the external cache take consecutive IDs. Renumbering the appended
  // geometry from the file's next ID then assigns the cache's old ID to a retained array.
  DataStructure dataStructure;
  auto& triangles = CreateConnectivityTriangles(dataStructure);
  auto* externalCachePtr = IGeometry::ElementDynamicListType::Create(dataStructure, "ExternalIncidence", std::nullopt);
  REQUIRE(externalCachePtr != nullptr);
  triangles.setElementContainingVertId(externalCachePtr->getId());
  const auto incidenceResult = triangles.findElementsContainingVert(false);
  SIMPLNX_RESULT_REQUIRE_VALID(incidenceResult);
  REQUIRE(triangles.getElementContainingVertId() == externalCachePtr->getId());
  const DataObject::IdType cacheId = externalCachePtr->getId();
  DataObject::IdType nextIdBefore = 0;
  const auto namesBefore = TopLevelNamesInFile(filePath, nextIdBefore);
  REQUIRE(nextIdBefore <= cacheId);
  REQUIRE(cacheId < nextIdBefore + 3);

  SECTION("Appending the geometry")
  {
    const auto appendResult = hdf5::DataStructureWriter::AppendFile(filePath, dataStructure, DataPath({k_ConnectivityTriangleName}));
    SIMPLNX_RESULT_REQUIRE_VALID(appendResult);
    CHECK(triangles.getElementContainingVertId() == cacheId);
    CHECK(dataStructure.getData(cacheId) == externalCachePtr);

    auto readResult = hdf5::DataStructureReader::ReadFile(filePath);
    SIMPLNX_RESULT_REQUIRE_VALID(readResult);
    RequireNoConnectivity(readResult.value(), DataPath({k_ConnectivityTriangleName}));
  }
  SECTION("Appending the cache itself")
  {
    const auto appendResult = hdf5::DataStructureWriter::AppendFile(filePath, dataStructure, DataPath({"ExternalIncidence"}));
    SIMPLNX_RESULT_REQUIRE_VALID(appendResult);
    DataObject::IdType nextIdAfter = 0;
    CHECK(TopLevelNamesInFile(filePath, nextIdAfter) == namesBefore);
    CHECK(nextIdAfter == nextIdBefore);
  }
}

TEST_CASE("DataStructureWriter: stale connectivity attributes are removed", "[simplnx][HDF5][Connectivity]")
{
  const bool incidence = GENERATE(false, true);
  const bool neighbors = GENERATE(false, true);
  const bool plainArray = GENERATE(false, true);
  if(plainArray && (incidence || neighbors))
  {
    return;
  }
  CAPTURE(incidence, neighbors, plainArray);
  const fs::path filePath = GetDataDir() / "ConnectivityStaleAttributes.dream3d";
  constexpr DataObject::IdType k_StaleId = 9999;

  DataStructure dataStructure;
  auto& triangles = CreateConnectivityTriangles(dataStructure);
  if(neighbors)
  {
    const auto neighborsResult = triangles.findElementNeighbors(false);
    SIMPLNX_RESULT_REQUIRE_VALID(neighborsResult);
    if(!incidence)
    {
      REQUIRE(dataStructure.removeData(nx::core::unit_test::RequireValue(triangles.getElementContainingVertId())));
      triangles.setElementContainingVertId(std::nullopt);
    }
  }
  else if(incidence)
  {
    const auto incidenceResult = triangles.findElementsContainingVert(false);
    SIMPLNX_RESULT_REQUIRE_VALID(incidenceResult);
  }
  std::optional<DataObject::IdType> plainId;
  if(plainArray)
  {
    // An ordinary array in the neighbors field is not a cache, so its ID is still written.
    plainId = CreateConnectivityFixtureArray<uint64>(dataStructure, DataPath({k_ConnectivityTriangleName, "PlainNeighbors"}), 2, 1, {1, 0}).getId();
    triangles.setElementNeighborsId(plainId);
  }

  {
    auto file = hdf5::H5FileIO::WriteFile(filePath);
    REQUIRE(file.isValid());
    {
      auto dataStructureGroup = file.createGroup(nx::core::constants::k_DataStructureTag);
      auto geometryGroup = dataStructureGroup.createGroup(k_ConnectivityTriangleName);
      const auto staleIncidenceResult = geometryGroup.writeScalarAttribute(io_constants::k_ElementContainingVertTag, k_StaleId);
      SIMPLNX_RESULT_REQUIRE_VALID(staleIncidenceResult);
      const auto staleNeighborsResult = geometryGroup.writeScalarAttribute(io_constants::k_ElementNeighborsTag, k_StaleId);
      SIMPLNX_RESULT_REQUIRE_VALID(staleNeighborsResult);
    }
    const auto saveResult = hdf5::DataStructureWriter::WriteFile(dataStructure, file);
    SIMPLNX_RESULT_REQUIRE_VALID(saveResult);
  }

  {
    auto file = hdf5::H5FileIO::ReadFile(filePath);
    REQUIRE(file.isValid());
    auto geometryGroup = file.openGroup(nx::core::constants::k_DataStructureTag).openGroup(k_ConnectivityTriangleName);
    REQUIRE(geometryGroup.isValid());
    CHECK_FALSE(geometryGroup.hasAttribute(io_constants::k_ElementContainingVertTag));
    CHECK(geometryGroup.hasAttribute(io_constants::k_ElementNeighborsTag) == plainArray);
  }

  auto readResult = hdf5::DataStructureReader::ReadFile(filePath);
  SIMPLNX_RESULT_REQUIRE_VALID(readResult);
  const DataStructure& reloaded = readResult.value();
  const auto& reloadedTriangles = reloaded.getDataRefAs<TriangleGeom>(DataPath({k_ConnectivityTriangleName}));
  CHECK_FALSE(reloadedTriangles.getElementContainingVertId().has_value());
  if(plainArray)
  {
    const auto* plainPtr = reloaded.getData(DataPath({k_ConnectivityTriangleName, "PlainNeighbors"}));
    REQUIRE(plainPtr != nullptr);
    CHECK(reloadedTriangles.getElementNeighborsId() == plainPtr->getId());
  }
  else
  {
    RequireNoConnectivity(reloaded, DataPath({k_ConnectivityTriangleName}));
  }
}

TEST_CASE("H5GroupIO: removeAttribute reports every HDF5 failure", "[simplnx][HDF5][Connectivity]")
{
  const fs::path filePath = GetDataDir() / "H5GroupIORemoveAttribute.dream3d";
  {
    auto file = hdf5::H5FileIO::WriteFile(filePath);
    REQUIRE(file.isValid());
    auto group = file.createGroup("Group");
    const auto removedWrite = group.writeScalarAttribute("Removed", int32{1});
    SIMPLNX_RESULT_REQUIRE_VALID(removedWrite);
    const auto keptWrite = group.writeScalarAttribute("Kept", int32{2});
    SIMPLNX_RESULT_REQUIRE_VALID(keptWrite);
    const auto missingRemoval = group.removeAttribute("Missing");
    SIMPLNX_RESULT_REQUIRE_VALID(missingRemoval);
    const auto removal = group.removeAttribute("Removed");
    SIMPLNX_RESULT_REQUIRE_VALID(removal);
    CHECK_FALSE(group.hasAttribute("Removed"));
    CHECK(group.hasAttribute("Kept"));
  }
  {
    auto file = hdf5::H5FileIO::ReadFile(filePath);
    REQUIRE(file.isValid());
    auto group = file.openGroup("Group");
    REQUIRE(group.isValid());
    const auto result = group.removeAttribute("Kept");
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors()[0].code == -18802);
    CHECK(result.errors()[0].message == "Cannot remove attribute 'Kept' from HDF5 object '/Group'.");
    CHECK(group.hasAttribute("Kept"));
  }
  {
    hdf5::H5GroupIO invalidGroup;
    const auto result = invalidGroup.removeAttribute("Kept");
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors()[0].code == -18801);
    CHECK(result.errors()[0].message.starts_with("Cannot check whether attribute 'Kept' exists on HDF5 object '"));
  }
}

TEST_CASE("DataStructureWriter: a dynamic list that is not geometry connectivity still fails", "[simplnx][HDF5][Connectivity]")
{
  const fs::path filePath = GetDataDir() / "ConnectivityStandalone.dream3d";
  DataStructure dataStructure;
  REQUIRE(IGeometry::ElementDynamicListType::Create(dataStructure, "Standalone", std::nullopt) != nullptr);
  const auto result = hdf5::DataStructureWriter::WriteFile(dataStructure, filePath);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == 1);
  CHECK(result.errors()[0].code == -5);
  CHECK(result.errors()[0].message == "Could not find IO factory for datatype: DynamicListArray");
}

TEST_CASE("DataStructureWriter: an edge geometry reports a failed base write", "[simplnx][HDF5][Connectivity]")
{
  const fs::path filePath = GetDataDir() / "ConnectivityEdgeBaseFailure.dream3d";
  DataStructure dataStructure;
  auto& edges = CreateConnectivityEdges(dataStructure);
  // A child that no geometry association names is not a cache, so writing the geometry's children fails.
  REQUIRE(IGeometry::ElementDynamicListType::Create(dataStructure, "Unassociated", edges.getId()) != nullptr);
  const auto result = hdf5::DataStructureWriter::WriteFile(dataStructure, filePath);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == 1);
  CHECK(result.errors()[0].code == -5);
  CHECK(result.errors()[0].message == "Could not find IO factory for datatype: DynamicListArray");
}

TEST_CASE("ImageGeomIO rejects stored invalid spacing", "[simplnx][HDF5][ImageGeom]")
{
  const fs::path filePath = GetDataDir() / "ImageGeomInvalidSpacing.dream3d";
  {
    DataStructure dataStructure;
    const CreateImageGeometryAction action(DataPath({"Stored Image"}), {2, 3, 1}, {0.0f, 0.0f, 0.0f}, {0.5f, 2.0f, 1.0f}, "Cell Data", IGeometry::LengthUnit::Micrometer);
    const auto createResult = action.apply(dataStructure, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(createResult);
    auto file = hdf5::H5FileIO::WriteFile(filePath);
    REQUIRE(file.isValid());
    const auto writeResult = hdf5::DataStructureWriter::WriteFile(dataStructure, file);
    SIMPLNX_RESULT_REQUIRE_VALID(writeResult);

    auto group = file.openGroup(nx::core::constants::k_DataStructureTag).openGroup("Stored Image");
    REQUIRE(group.isValid());
    const auto removeResult = group.removeAttribute(io_constants::k_H5Spacing);
    SIMPLNX_RESULT_REQUIRE_VALID(removeResult);
    const auto spacingResult = group.writeVectorAttribute(io_constants::k_H5Spacing, std::vector<float32>{0.5f, 2.0f, 0.0f});
    SIMPLNX_RESULT_REQUIRE_VALID(spacingResult);
  }

  const bool metadataOnly = GENERATE(false, true);
  const auto result = hdf5::DataStructureReader::ReadFile(filePath, metadataOnly);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  CHECK(result.errors().front().code == ImageGeom::k_InvalidSpacing);
  CHECK(result.errors().front().message.find("Stored Image") != std::string::npos);
  CHECK(result.errors().front().message.find(filePath.filename().string()) != std::string::npos);
  CHECK(result.errors().front().message.find('Z') != std::string::npos);
}

TEST_CASE("RectGridGeomIO rejects invalid external bounds on full and selective reads", "[simplnx][HDF5][RectGridGeom]")
{
  const fs::path filePath = GetDataDir() / "RectGridInvalidBounds.dream3d";
  const DataPath geometryPath({"Stored Grid"});
  const DataPath boundsPath({"Z Bound Coordinates"});
  {
    DataStructure dataStructure;
    auto* geomPtr = RectGridGeom::Create(dataStructure, geometryPath.getTargetName());
    REQUIRE(geomPtr != nullptr);
    geomPtr->setDimensions({1, 1, 1});
    // This array lives outside the geometry's HDF5 group and is visited after it.
    auto* boundsPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, boundsPath.getTargetName(), ShapeType{2}, ShapeType{1});
    REQUIRE(boundsPtr != nullptr);
    boundsPtr->setValue(0, 0.0f);
    boundsPtr->setValue(1, 1.0f);
    const auto boundResult = geomPtr->setBounds(nullptr, nullptr, boundsPtr);
    SIMPLNX_RESULT_REQUIRE_VALID(boundResult);
    const auto writeResult = dream3d::WriteFile(filePath, dataStructure);
    SIMPLNX_RESULT_REQUIRE_VALID(writeResult);

    // Modify the stored dataset directly to model an invalid file from an older producer.
    auto file = hdf5::H5FileIO::AppendFile(filePath);
    auto dataGroup = file.openGroup(nx::core::constants::k_DataStructureTag);
    auto dataset = dataGroup.openDataset(boundsPath.getTargetName());
    REQUIRE(dataset.getId() > 0);
    const std::array<float32, 2> duplicateBounds{0.0F, 0.0F};
    const auto editResult = dataset.writeSpan<float32>(dataset.getDimensions(), duplicateBounds);
    SIMPLNX_RESULT_REQUIRE_VALID(editResult);
  }

  const auto metadata = hdf5::DataStructureReader::ReadFile(filePath, true);
  SIMPLNX_RESULT_REQUIRE_VALID(metadata);
  const auto fullResult = hdf5::DataStructureReader::ReadFile(filePath);
  SIMPLNX_RESULT_REQUIRE_INVALID(fullResult);
  CHECK(fullResult.errors().front().code == -4007);
  CHECK(fullResult.errors().front().message.find("Stored Grid") != std::string::npos);
  CHECK(fullResult.errors().front().message.find(filePath.filename().string()) != std::string::npos);

  DataStructure selected;
  const ImportH5ObjectPathsAction action(filePath, {geometryPath, boundsPath});
  const auto selectiveResult = action.apply(selected, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_INVALID(selectiveResult);
  CHECK(selectiveResult.errors().front().code == -4007);
  CHECK(selectiveResult.errors().front().message.find("Stored Grid") != std::string::npos);
  CHECK_FALSE(selected.containsData(geometryPath));
}

TEST_CASE("RectGridGeomIO rejects invalid bounds on write across a validation block boundary", "[simplnx][HDF5][RectGridGeom]")
{
  DataStructure dataStructure;
  auto* gridPtr = RectGridGeom::Create(dataStructure, "Grid");
  REQUIRE(gridPtr != nullptr);
  constexpr usize k_Count = 4097;
  auto* boundsPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Y Bounds", ShapeType{k_Count}, ShapeType{1});
  REQUIRE(boundsPtr != nullptr);
  for(usize i = 0; i < k_Count; ++i)
  {
    boundsPtr->setValue(i, static_cast<float32>(i));
  }
  gridPtr->setDimensions({1, k_Count - 1, 1});
  const auto setResult = gridPtr->setBounds(nullptr, boundsPtr, nullptr);
  SIMPLNX_RESULT_REQUIRE_VALID(setResult);
  boundsPtr->setValue(k_Count - 1, static_cast<float32>(k_Count - 2));

  const fs::path filePath = GetDataDir() / "RectGridInvalidWrite.dream3d";
  const auto writeResult = dream3d::WriteFile(filePath, dataStructure);
  SIMPLNX_RESULT_REQUIRE_INVALID(writeResult);
  CHECK(writeResult.errors().front().code == -4007);
  CHECK(writeResult.errors().front().message.find("Y bounds array is not strictly monotonically increasing at index 4096") != std::string::npos);
  CHECK(writeResult.errors().front().message.find(filePath.filename().string()) != std::string::npos);
}

TEST_CASE("StringStore HDF5 finalization rejects mismatched values", "[simplnx][StringStore]")
{
  unit_test::LoadPlugins();
  const auto filePath = GetDataDir() / "StringStoreMismatch.h5";
  const DatatypeFixtureFile cleanup{filePath};
  auto file = hdf5::H5FileIO::WriteFile(filePath);
  REQUIRE(file.isValid());
  auto group = file.createGroup("Arrays");
  auto dataset = group.createDataset("Strings");
  std::vector<std::string> values{"one"};
  auto writeResult = dataset.writeVectorOfStrings(values);
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  DataStructure dataStructure;
  REQUIRE(StringArray::CreateWithValues(dataStructure, "Strings", {2}, {"", ""}) != nullptr);
  hdf5::StringArrayIO io;
  auto result = io.finishImportingData(dataStructure, DataPath({"Strings"}), group);
  REQUIRE(result.invalid());
  REQUIRE(result.errors().front().code == -151202);
  REQUIRE(result.errors().front().message.find("tuple shape [2] holds 2 tuples, but the string count is 1") != std::string::npos);
  REQUIRE(dataStructure.getDataRefAs<StringArray>(DataPath({"Strings"})).size() == 2);
}

TEST_CASE("H5 StringArray import without TupleDimensions uses the dataset size", "[simplnx][H5][StringStore]")
{
  unit_test::LoadPlugins();
  const auto filePath = GetDataDir() / "StringArrayMissingTupleDimensions.dream3d";
  const DatatypeFixtureFile cleanup{filePath};
  DataStructure source;
  REQUIRE(StringArray::CreateWithValues(source, "Strings", ShapeType{3}, {"a", "b", "c"}) != nullptr);
  auto writeResult = dream3d::WriteFile(filePath, source);
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  {
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    hdf5::FileIdHandle fileId{H5Fopen(filePath.string().c_str(), H5F_ACC_RDWR, H5P_DEFAULT)};
    REQUIRE(fileId.get() >= 0);
    hdf5::DatasetIdHandle datasetId{H5Dopen2(fileId.get(), "DataStructure/Strings", H5P_DEFAULT)};
    REQUIRE(datasetId.get() >= 0);
    REQUIRE(H5Adelete(datasetId.get(), "TupleDimensions") >= 0);
    REQUIRE(datasetId.close() >= 0);
    REQUIRE(fileId.close() >= 0);
  }

  auto loaded = dream3d::LoadDataStructure(filePath);
  SIMPLNX_RESULT_REQUIRE_VALID(loaded);
  auto* arrayPtr = loaded.value().getDataAs<StringArray>(DataPath({"Strings"}));
  REQUIRE(arrayPtr != nullptr);
  REQUIRE(arrayPtr->getTupleShape() == ShapeType{3});
  REQUIRE(arrayPtr->values() == std::vector<std::string>{"a", "b", "c"});

  auto metadata = dream3d::LoadDataStructureMetadata(filePath);
  SIMPLNX_RESULT_REQUIRE_VALID(metadata);
  auto* placeholderPtr = metadata.value().getDataAs<StringArray>(DataPath({"Strings"}));
  REQUIRE(placeholderPtr != nullptr);
  REQUIRE(placeholderPtr->getTupleShape() == ShapeType{3});
}

TEST_CASE("H5 StringArray import rejects an unreadable TupleDimensions attribute", "[simplnx][H5][StringStore]")
{
  unit_test::LoadPlugins();
  const auto filePath = GetDataDir() / "StringArrayBadTupleDimensions.dream3d";
  const DatatypeFixtureFile cleanup{filePath};
  DataStructure source;
  REQUIRE(StringArray::CreateWithValues(source, "Strings", ShapeType{2, 1}, {"a", "b"}) != nullptr);
  auto writeResult = dream3d::WriteFile(filePath, source);
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);

  // Replace the numeric TupleDimensions attribute with text, so it exists but cannot be read as a shape.
  {
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    hdf5::FileIdHandle fileId{H5Fopen(filePath.string().c_str(), H5F_ACC_RDWR, H5P_DEFAULT)};
    REQUIRE(fileId.get() >= 0);
    hdf5::DatasetIdHandle datasetId{H5Dopen2(fileId.get(), "DataStructure/Strings", H5P_DEFAULT)};
    REQUIRE(datasetId.get() >= 0);
    REQUIRE(H5Adelete(datasetId.get(), "TupleDimensions") >= 0);
    const std::string text = "bad";
    hdf5::DatatypeIdHandle typeId{H5Tcopy(H5T_C_S1)};
    REQUIRE(typeId.isValid());
    REQUIRE(H5Tset_size(typeId.get(), text.size()) >= 0);
    hdf5::DataspaceIdHandle spaceId{H5Screate(H5S_SCALAR)};
    REQUIRE(spaceId.isValid());
    hdf5::AttributeIdHandle attribute{H5Acreate2(datasetId.get(), "TupleDimensions", typeId.get(), spaceId.get(), H5P_DEFAULT, H5P_DEFAULT)};
    REQUIRE(attribute.isValid());
    REQUIRE(H5Awrite(attribute.get(), typeId.get(), text.c_str()) >= 0);
    REQUIRE(attribute.close() >= 0);
    REQUIRE(datasetId.close() >= 0);
    REQUIRE(fileId.close() >= 0);
  }

  // The read error is reported. The dataspace count must not replace a TupleDimensions attribute that is present.
  const auto reportsAttribute = [](const auto& result) {
    return std::ranges::any_of(result.errors(), [](const Error& error) { return error.code == -102 && error.message.find("Attribute 'TupleDimensions' within 'Strings'") != std::string::npos; });
  };
  auto loaded = dream3d::LoadDataStructure(filePath);
  REQUIRE(loaded.invalid());
  REQUIRE(reportsAttribute(loaded));
  auto metadata = dream3d::LoadDataStructureMetadata(filePath);
  REQUIRE(metadata.invalid());
  REQUIRE(reportsAttribute(metadata));
}

namespace
{
/**
 * @brief Reports whether two paths in an open HDF5 file name the same object, as hard links to one object do.
 * @param fileId Open HDF5 file identifier.
 * @param firstPath Absolute path of the first link.
 * @param secondPath Absolute path of the second link.
 * @return True when both links resolve to the same object token; false when they differ or either lookup fails.
 */
bool LinksNameSameObject(hid_t fileId, const std::string& firstPath, const std::string& secondPath)
{
  std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
  H5O_info2_t firstInfo{};
  H5O_info2_t secondInfo{};
  if(H5Oget_info_by_name3(fileId, firstPath.c_str(), &firstInfo, H5O_INFO_BASIC, H5P_DEFAULT) < 0)
  {
    return false;
  }
  if(H5Oget_info_by_name3(fileId, secondPath.c_str(), &secondInfo, H5O_INFO_BASIC, H5P_DEFAULT) < 0)
  {
    return false;
  }
  int tokenOrder = 1;
  if(H5Otoken_cmp(fileId, &firstInfo.token, &secondInfo.token, &tokenOrder) < 0)
  {
    return false;
  }
  return tokenOrder == 0;
}
} // namespace

TEST_CASE("DataStructureWriter: an object written after a NeighborList keeps its own dataset", "[simplnx][DataStructureWriter][NeighborList]")
{
  Application::GetOrCreateInstance();
  constexpr usize k_TupleCount = 5;
  const std::vector<int32> sharedValues = {1001, 1002, 1003, 1004, 1005};

  DataStructure dataStructure;
  // Created first, so it has object id 1: the same id that NeighborListIO gives its temporary counts array.
  auto* sharedArrayPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, "Shared", ShapeType{k_TupleCount}, ShapeType{1});
  REQUIRE(sharedArrayPtr != nullptr);
  REQUIRE(sharedArrayPtr->getId() == 1);
  for(usize index = 0; index < k_TupleCount; ++index)
  {
    sharedArrayPtr->getDataStoreRef()[index] = sharedValues[index];
  }

  auto* listGroupPtr = DataGroup::Create(dataStructure, "A_Lists");
  REQUIRE(listGroupPtr != nullptr);
  auto* neighborListPtr = NeighborList<int32>::Create(dataStructure, "NeighborList", ShapeType{k_TupleCount}, listGroupPtr->getId());
  REQUIRE(neighborListPtr != nullptr);
  neighborListPtr->setLists({{1}, {2, 2}, {3}, {4, 4, 4}, {5}});

  // The writer reaches "Shared" a second time after the NeighborList and writes it as a hard link.
  auto* copyGroupPtr = DataGroup::Create(dataStructure, "Z_Copy");
  REQUIRE(copyGroupPtr != nullptr);
  REQUIRE(dataStructure.setAdditionalParent(sharedArrayPtr->getId(), copyGroupPtr->getId()));

  REQUIRE(dataStructure.setAdditionalParent(neighborListPtr->getId(), copyGroupPtr->getId()));

  const fs::path filePath = GetDataDir() / "WriterIdMapNeighborList.dream3d";
  fs::create_directories(filePath.parent_path());
  {
    auto writeResult = dream3d::WriteFile(filePath, dataStructure);
    SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  }

  // Read the dataset at the second path directly, as any HDF5 reader of the file does.
  auto fileReader = hdf5::H5FileIO::ReadFile(filePath);
  REQUIRE(fileReader.isValid());
  auto dataStructureGroup = fileReader.openGroup("DataStructure");
  REQUIRE(dataStructureGroup.isValid());
  auto copyGroupReader = dataStructureGroup.openGroup("Z_Copy");
  REQUIRE(copyGroupReader.isValid());
  auto linkedDataset = copyGroupReader.openDataset("Shared");
  // Opening a dataset is lazy until getId() resolves it.
  REQUIRE(linkedDataset.getId() >= 0);
  const std::vector<int32> linkedValues = linkedDataset.readAsVector<int32>();
  CHECK(linkedValues == sharedValues);

  // Both parents must link to the same list and the same counts dataset.
  CHECK(LinksNameSameObject(fileReader.getId(), "/DataStructure/Shared", "/DataStructure/Z_Copy/Shared"));
  CHECK(LinksNameSameObject(fileReader.getId(), "/DataStructure/A_Lists/NeighborList", "/DataStructure/Z_Copy/NeighborList"));
  const auto counts = neighborListPtr->getNumNeighborsArrayName();
  CHECK(LinksNameSameObject(fileReader.getId(), "/DataStructure/A_Lists/" + counts, "/DataStructure/Z_Copy/" + counts));
}

TEST_CASE("DREAM3D::WriteXdmf reports open, write and close failures", "[simplnx][DREAM3D][Xdmf]")
{
  Application::GetOrCreateInstance();
  const auto directory = GetDataDir() / Uuid::GenerateV4().str();
  REQUIRE(fs::create_directories(directory));
  const auto cleanup = MakeScopeGuard([&directory]() noexcept {
    std::error_code error;
    fs::remove_all(directory, error);
  });
  const auto sidecar = directory / "output.xdmf";
  int32 expected = 0;
  SECTION("open")
  {
    REQUIRE(fs::create_directory(sidecar));
    expected = -6062;
  }
  SECTION("write")
  {
    dream3d::SetXdmfFailureForTesting(dream3d::XdmfFailure::Write);
    expected = -6063;
  }
  SECTION("close")
  {
    dream3d::SetXdmfFailureForTesting(dream3d::XdmfFailure::Close);
    expected = -6064;
  }

  const auto result = dream3d::WriteXdmf(sidecar, DataStructure{}, "output.dream3d");
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == 1);
  CHECK(result.errors().front().code == expected);
  CHECK_THAT(result.errors().front().message, Catch::Matchers::Contains("output.xdmf"));
}

namespace
{
std::string ReadFileText(const fs::path& path)
{
  std::ifstream input(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

void WriteFileText(const fs::path& path, std::string_view text)
{
  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  REQUIRE(output.is_open());
  output << text;
}

usize CountDirectoryEntries(const fs::path& directory)
{
  return static_cast<usize>(std::distance(fs::directory_iterator(directory), fs::directory_iterator()));
}
} // namespace

TEST_CASE("DREAM3D::WriteFile keeps the existing files when a save fails or is cancelled", "[simplnx][DREAM3D][Xdmf]")
{
  Application::GetOrCreateInstance();
  const auto directory = GetDataDir() / Uuid::GenerateV4().str();
  REQUIRE(fs::create_directories(directory));
  const auto cleanup = MakeScopeGuard([&directory]() noexcept {
    std::error_code error;
    fs::remove_all(directory, error);
  });
  const auto path = directory / "output.dream3d";
  const auto sidecar = directory / "output.xdmf";
  constexpr std::string_view k_OldFile = "existing .dream3d content";
  constexpr std::string_view k_OldSidecar = "existing .xdmf content";
  WriteFileText(path, k_OldFile);
  WriteFileText(sidecar, k_OldSidecar);

  DataStructure data;
  std::atomic_bool shouldCancel = false;
  int32 expected = 0;
  SECTION("the .dream3d write fails")
  {
    // The HDF5 writer has no factory for GridMontage, so writing it fails with -5.
    REQUIRE(GridMontage::Create(data, "Montage") != nullptr);
    expected = -5;
  }
  SECTION("the .xdmf write fails")
  {
    dream3d::SetXdmfFailureForTesting(dream3d::XdmfFailure::Write);
    expected = -6063;
  }
  SECTION("the .xdmf close fails")
  {
    dream3d::SetXdmfFailureForTesting(dream3d::XdmfFailure::Close);
    expected = -6064;
  }
  SECTION("the save is cancelled")
  {
    shouldCancel = true;
    expected = -1;
  }

  const auto result = dream3d::WriteFile(path, data, Pipeline{}, true, {}, &shouldCancel);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == 1);
  CHECK(result.errors().front().code == expected);
  CHECK(ReadFileText(path) == k_OldFile);
  CHECK(ReadFileText(sidecar) == k_OldSidecar);
  // The temporary folder is gone.
  CHECK(CountDirectoryEntries(directory) == 2);
}

TEST_CASE("DREAM3D::WriteFile replaces existing files and creates missing folders", "[simplnx][DREAM3D][Xdmf]")
{
  Application::GetOrCreateInstance();
  const auto directory = GetDataDir() / Uuid::GenerateV4().str();
  REQUIRE(fs::create_directories(directory));
  const auto cleanup = MakeScopeGuard([&directory]() noexcept {
    std::error_code error;
    fs::remove_all(directory, error);
  });
  DataStructure data;
  REQUIRE(DataGroup::Create(data, "Group") != nullptr);

  fs::path outputDirectory = directory;
  SECTION("over existing files")
  {
    WriteFileText(directory / "output.dream3d", "existing .dream3d content");
    WriteFileText(directory / "output.xdmf", "existing .xdmf content");
  }
  SECTION("in a folder that does not exist")
  {
    outputDirectory = directory / "new" / "folder";
  }

  const auto path = outputDirectory / "output.dream3d";
  const auto result = dream3d::WriteFile(path, data, Pipeline{}, true);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  auto file = hdf5::H5FileIO::ReadFile(path);
  REQUIRE(file.isValid());
  CHECK(file.openGroup("DataStructure").isGroup("Group"));
  CHECK_THAT(ReadFileText(outputDirectory / "output.xdmf"), Catch::Matchers::Contains("<Xdmf"));
  CHECK(CountDirectoryEntries(outputDirectory) == 2);
}

TEST_CASE("HDF5 H5FileIO::WriteFile keeps the existing file when HDF5 creation fails", "[simplnx][HDF5][FileIO]")
{
  const auto path = GetDataDir() / fmt::format("write_file_create_failure_{}.dream3d", Uuid::GenerateV4().str());
  const auto cleanup = MakeScopeGuard([&path]() noexcept {
    hdf5::H5FileIO::SetFaplConfigurator({});
    std::error_code error;
    fs::remove(path, error);
  });
  constexpr std::string_view k_OldFile = "existing file content";
  WriteFileText(path, k_OldFile);

  // The test driver opens files read-only, so creating a file through it fails.
  const hid_t driverId = delay_vfd::Register();
  REQUIRE(driverId != H5I_INVALID_HID);
  hdf5::H5FileIO::SetFaplConfigurator([driverId](hid_t faplId) { H5Pset_driver(faplId, driverId, nullptr); });
  bool writerValid = true;
  {
    auto fileWriter = hdf5::H5FileIO::WriteFile(path);
    writerValid = fileWriter.isValid();
  }
  hdf5::H5FileIO::SetFaplConfigurator({});
  REQUIRE_FALSE(writerValid);
  CHECK(ReadFileText(path) == k_OldFile);
}

TEST_CASE("DREAM3D::WriteFile refers to the HDF5 file by its UTF-8 name in XDMF", "[simplnx][DREAM3D][Xdmf]")
{
  Application::GetOrCreateInstance();
  DataStructure data;
  auto* geometryPtr = VertexGeom::Create(data, "Mesh");
  REQUIRE(geometryPtr != nullptr);
  auto* verticesPtr = CreateTestDataArray<float32>("Vertices", data, {1}, {3}, geometryPtr->getId());
  REQUIRE(verticesPtr != nullptr);
  geometryPtr->setVertices(*verticesPtr);
  // U+00E9 is one byte in Windows-1252 and two in UTF-8, so the reference shows
  // which encoding the writer used.
  const auto path = GetDataDir() / fs::path(u8"mesh_caf\u00e9.dream3d");
  const auto result = dream3d::WriteFile(path, data, Pipeline{}, true);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE(fs::is_regular_file(path));
  std::ifstream input(fs::path(path).replace_extension(".xdmf"));
  REQUIRE(input.is_open());
  const std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
  CHECK_THAT(text, Catch::Matchers::Contains("mesh_caf\xc3\xa9.dream3d:/DataStructure/Mesh/Vertices"));
}

TEST_CASE("DREAM3D::WriteFile matches XDMF hyperslabs to the stored cell dimensions", "[simplnx][DREAM3D][Xdmf]")
{
  Application::GetOrCreateInstance();
  DataStructure data;
  auto* gridPtr = ImageGeom::Create(data, "Grid");
  REQUIRE(gridPtr != nullptr);
  gridPtr->setDimensions({4, 3, 2});
  gridPtr->setUnits(IGeometry::LengthUnit::Unspecified);
  const auto spacing = gridPtr->setSpacing({1.0F, 2.0F, 3.0F});
  SIMPLNX_RESULT_REQUIRE_VALID(spacing);
  const auto origin = gridPtr->setOrigin({0.0F, 0.0F, 0.0F});
  SIMPLNX_RESULT_REQUIRE_VALID(origin);
  const ShapeType shape{2, 3, 4};
  auto* cellsPtr = AttributeMatrix::Create(data, "Cells", shape, gridPtr->getId());
  REQUIRE(cellsPtr != nullptr);
  gridPtr->setCellData(*cellsPtr);
  REQUIRE(CreateTestDataArray<float32>("Pairs", data, shape, {2}, cellsPtr->getId()) != nullptr);
  REQUIRE(CreateTestDataArray<float32>("Vectors", data, shape, {6}, cellsPtr->getId()) != nullptr);
  REQUIRE(CreateTestDataArray<float32>("Matrix", data, shape, {2, 3}, cellsPtr->getId()) != nullptr);
  const auto path = GetDataDir() / "CellSlabs.dream3d";
  unit_test::WriteTestDataStructure(data, path);

  auto file = hdf5::H5FileIO::ReadFile(path);
  REQUIRE(file.isValid());
  auto cells = file.openGroup("DataStructure/Grid/Cells");
  REQUIRE(cells.isValid());
  CHECK(cells.openDataset("Pairs").getDimensions() == ShapeType{2, 3, 4, 2});
  CHECK(cells.openDataset("Vectors").getDimensions() == ShapeType{2, 3, 4, 6});
  CHECK(cells.openDataset("Matrix").getDimensions() == ShapeType{2, 3, 4, 2, 3});

  std::ifstream input(fs::path(path).replace_extension(".xdmf"));
  REQUIRE(input.is_open());
  const std::string xml{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
  const auto checkSlab = [&xml](const std::string& name, const std::string& dimensions, const std::string& selector, const std::string& source) {
    CAPTURE(name);
    const auto begin = xml.find("<Attribute Name=\"" + name + "\"");
    REQUIRE(begin != std::string::npos);
    const auto end = xml.find("</Attribute>", begin);
    REQUIRE(end != std::string::npos);
    const auto attribute = xml.substr(begin, end - begin);
    CHECK_THAT(attribute, Catch::Matchers::Contains("ItemType=\"HyperSlab\" Dimensions=\"" + dimensions + "\""));
    CHECK_THAT(attribute, Catch::Matchers::Contains(selector));
    CHECK_THAT(attribute, Catch::Matchers::Contains("Format=\"HDF\" Dimensions=\"" + source + "\""));
  };
  checkSlab("Pairs (Feature 0)", "2 3 4 1", "Dimensions=\"3 4\" Format=\"XML\" >\n          0 0 0 0\n          1 1 1 1\n          2 3 4 1 </DataItem>", "2 3 4 2");
  checkSlab("Pairs (Feature 1)", "2 3 4 1", "Dimensions=\"3 4\" Format=\"XML\" >\n          0 0 0 1\n          1 1 1 1\n          2 3 4 1 </DataItem>", "2 3 4 2");
  checkSlab("Vectors (Feature 0)", "2 3 4 3", "Dimensions=\"3 4\" Format=\"XML\" >\n          0 0 0 0\n          1 1 1 1\n          2 3 4 3 </DataItem>", "2 3 4 6");
  checkSlab("Vectors (Feature 1)", "2 3 4 3", "Dimensions=\"3 4\" Format=\"XML\" >\n          0 0 0 3\n          1 1 1 1\n          2 3 4 3 </DataItem>", "2 3 4 6");
  checkSlab("Matrix (Feature 1)", "2 3 4 1 3", "Dimensions=\"3 5\" Format=\"XML\" >\n          0 0 0 1 0\n          1 1 1 1 1\n          2 3 4 1 3 </DataItem>", "2 3 4 2 3");
}

TEST_CASE("DataStructureWriter: a NeighborList saves beside an array that has its counts name", "[simplnx][DataStructureWriter][NeighborList]")
{
  Application::GetOrCreateInstance();
  // DREAM3D 6 files store the counts of each list as an ordinary array named "<list>_NumNeighbors" beside the list, and
  // the legacy reader imports both. The list is created first here, so the writer reaches it before the array.
  const std::vector<std::vector<int32>> lists = {{1}, {2, 2}, {3}, {4, 4, 4}, {5}};
  const std::vector<int32> counts = {1, 2, 1, 3, 1};
  DataStructure dataStructure;
  auto* groupPtr = DataGroup::Create(dataStructure, "Features");
  REQUIRE(groupPtr != nullptr);
  auto* listPtr = NeighborList<int32>::Create(dataStructure, "List", ShapeType{lists.size()}, groupPtr->getId());
  REQUIRE(listPtr != nullptr);
  listPtr->setLists(lists);
  REQUIRE(listPtr->getNumNeighborsArrayName() == "List_NumNeighbors");
  const DataPath listPath({"Features", "List"});
  const DataPath countsPath({"Features", "List_NumNeighbors"});
  CreateConnectivityFixtureArray<int32>(dataStructure, countsPath, counts.size(), 1, counts);

  const fs::path filePath = GetDataDir() / "NeighborListBesideCountsArray.dream3d";
  fs::create_directories(filePath.parent_path());
  const auto writeResult = dream3d::WriteFile(filePath, dataStructure);
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);

  auto readResult = hdf5::DataStructureReader::ReadFile(filePath);
  SIMPLNX_RESULT_REQUIRE_VALID(readResult);
  const DataStructure savedDataStructure = std::move(readResult.value());
  const auto* savedListPtr = savedDataStructure.getDataAs<NeighborList<int32>>(listPath);
  REQUIRE(savedListPtr != nullptr);
  CHECK(savedListPtr->getVectors() == lists);
  const auto* savedCountsPtr = savedDataStructure.getDataAs<DataArray<int32>>(countsPath);
  REQUIRE(savedCountsPtr != nullptr);
  REQUIRE(savedCountsPtr->getSize() == counts.size());
  for(usize index = 0; index < counts.size(); ++index)
  {
    CHECK((*savedCountsPtr)[index] == counts[index]);
  }
}

TEST_CASE("DataStructureWriter: standalone writes of one structure keep their hard links", "[simplnx][DataStructureWriter]")
{
  Application::GetOrCreateInstance();
  DataStructure dataStructure;
  auto& other = CreateConnectivityFixtureArray<int32>(dataStructure, DataPath({"A"}), 1, 1, {11});
  auto& shared = CreateConnectivityFixtureArray<int32>(dataStructure, DataPath({"B"}), 1, 1, {22});
  auto file = hdf5::H5FileIO::WriteFile(GetDataDir() / "StandaloneHardLinks.h5");
  REQUIRE(file.isValid());
  auto first = file.createGroup("First");
  auto second = file.createGroup("Second");
  hdf5::DataStructureWriter writer;

  SECTION("after the first written object is removed")
  {
    const auto otherWrite = writer.writeDataObject(&other, first);
    SIMPLNX_RESULT_REQUIRE_VALID(otherWrite);
    const auto sharedWrite = writer.writeDataObject(&shared, first);
    SIMPLNX_RESULT_REQUIRE_VALID(sharedWrite);
    REQUIRE(dataStructure.removeData(other.getId()));
  }
  SECTION("after a direct DataArrayIO write")
  {
    const auto sharedWrite = hdf5::DataArrayIO<int32>::WriteData(writer, shared, first, true);
    SIMPLNX_RESULT_REQUIRE_VALID(sharedWrite);
  }

  const auto linkWrite = writer.writeDataObject(&shared, second);
  SIMPLNX_RESULT_REQUIRE_VALID(linkWrite);
  CHECK(second.openDataset("B").readAsVector<int32>() == std::vector<int32>{22});
  CHECK(LinksNameSameObject(file.getId(), "/First/B", "/Second/B"));
}

TEST_CASE("DataStructureWriter: retrying a failed hard link keeps the first written object", "[simplnx][HDF5][DataStructureWriter]")
{
  DataStructure dataStructure;
  auto& shared = CreateConnectivityFixtureArray<int32>(dataStructure, DataPath({"A"}), 1, 1, {22});
  auto file = hdf5::H5FileIO::WriteFile(GetDataDir() / "RetriedHardLink.h5");
  REQUIRE(file.isValid());
  auto first = file.createGroup("First");
  auto second = file.createGroup("Second");
  REQUIRE(first.isValid());
  REQUIRE(second.isValid());
  hdf5::DataStructureWriter writer;

  const auto firstWrite = writer.writeDataObject(&shared, first);
  SIMPLNX_RESULT_REQUIRE_VALID(firstWrite);
  const auto firstPaths = writer.getWrittenObjectPaths();
  REQUIRE(firstPaths.at(shared.getId()) == "/First/A");
  const auto duplicate = writer.writeDataObject(&shared, first);
  SIMPLNX_RESULT_REQUIRE_INVALID(duplicate);
  CHECK(writer.getWrittenObjectPaths() == firstPaths);

  const auto retry = writer.writeDataObject(&shared, second);
  SIMPLNX_RESULT_REQUIRE_VALID(retry);
  CHECK(writer.getWrittenObjectPaths() == firstPaths);
  CHECK(LinksNameSameObject(file.getId(), "/First/A", "/Second/A"));
}

TEST_CASE("DREAM3D::WriteFile passes every written path to the registered managers", "[simplnx][DataStructureWriter][DataIOCollection]")
{
  class PathRecorder : public IDataIOManager
  {
  public:
    std::string formatName() const override
    {
      return "PathRecorder";
    }

    WarningCollectionType onReattach(const DataStructure& data, const WrittenObjectPathsType& paths, const fs::path& file, const FileIdentity& target, const FileIdentity& installed) override
    {
      if(!active)
      {
        return {};
      }
      source = &data;
      written = paths;
      destination = file;
      old_size = target.size;
      new_size = installed.size;
      constexpr int32 k_TestWarning = -93822;
      return {{.code = k_TestWarning, .message = "Could not update 'Values'."}};
    }

    bool active = true;
    const DataStructure* source = nullptr;
    WrittenObjectPathsType written;
    fs::path destination;
    uint64 old_size = 0;
    uint64 new_size = 0;
  };

  // The collection keeps its managers for the life of the application, so the recorder stops answering at the end.
  const auto recorder = std::make_shared<PathRecorder>();
  const auto deactivate = MakeScopeGuard([&recorder]() noexcept { recorder->active = false; });
  auto& collection = Application::GetOrCreateInstance()->getIOCollection();
  const auto registered = collection.addIOManager(recorder);
  SIMPLNX_RESULT_REQUIRE_VALID(registered);
  const auto path = GetDataDir() / "Reattach.dream3d";
  fs::create_directories(path.parent_path());
  std::ofstream(path) << "old";
  DataStructure data;
  auto* groupPtr = DataGroup::Create(data, "Sample");
  REQUIRE(groupPtr != nullptr);
  auto* valuesPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(data, "Values", {2}, {1}, groupPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  auto* listPtr = NeighborList<int32>::Create(data, "Links", ShapeType{2}, groupPtr->getId());
  REQUIRE(listPtr != nullptr);
  listPtr->setNumNeighborsArrayName("Lengths");
  listPtr->setLists({{5, 7}, {9}});
  // A DREAM3D 6 file holds a list's counts as an ordinary array beside it, and one dataset then serves both.
  auto* sharedListPtr = NeighborList<int32>::Create(data, "Pairs", ShapeType{2}, groupPtr->getId());
  REQUIRE(sharedListPtr != nullptr);
  sharedListPtr->setNumNeighborsArrayName("PairCounts");
  sharedListPtr->setLists({{1}, {2, 3}});
  const auto& sharedCounts = CreateConnectivityFixtureArray<int32>(data, DataPath({"Sample", "PairCounts"}), 2, 1, {1, 2});

  const auto result = dream3d::WriteFile(path, data);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE(result.warnings().size() == 1);
  CHECK(result.warnings().front().code == -93822);
  CHECK(recorder->source == &data);
  CHECK(recorder->destination == fs::absolute(path));
  CHECK(recorder->old_size == 3);
  CHECK(recorder->new_size == fs::file_size(path));
  // Counts datasets are not listed. A manager finds them through the list's "Linked NumNeighbors Dataset" attribute.
  REQUIRE(recorder->written.size() == 5);
  CHECK(recorder->written.at(groupPtr->getId()) == "/DataStructure/Sample");
  CHECK(recorder->written.at(valuesPtr->getId()) == "/DataStructure/Sample/Values");
  CHECK(recorder->written.at(listPtr->getId()) == "/DataStructure/Sample/Links");
  CHECK(recorder->written.at(sharedListPtr->getId()) == "/DataStructure/Sample/Pairs");
  CHECK(recorder->written.at(sharedCounts.getId()) == "/DataStructure/Sample/PairCounts");
  const auto saved = hdf5::H5FileIO::ReadFile(path);
  REQUIRE(saved.isValid());
  const auto sample = saved.openGroup("DataStructure").openGroup("Sample");
  const auto linksCounts = sample.openDataset("Links").readStringAttribute("Linked NumNeighbors Dataset");
  SIMPLNX_RESULT_REQUIRE_VALID(linksCounts);
  CHECK(linksCounts.value() == "Lengths");
  CHECK(sample.openDataset("Lengths").readAsVector<int32>() == std::vector<int32>{2, 1});
  const auto pairsCounts = sample.openDataset("Pairs").readStringAttribute("Linked NumNeighbors Dataset");
  SIMPLNX_RESULT_REQUIRE_VALID(pairsCounts);
  CHECK(pairsCounts.value() == "PairCounts");
}

TEST_CASE("DREAM3D::WriteFile reports a manager's reattach exception as a warning", "[simplnx][DataStructureWriter][DataIOCollection]")
{
  // The collection calls managers in name order, so the throwing manager runs first.
  class ThrowingManager : public IDataIOManager
  {
  public:
    std::string formatName() const override
    {
      return "ReattachTestA";
    }

    WarningCollectionType onReattach(const DataStructure& /*data*/, const WrittenObjectPathsType& /*paths*/, const fs::path& /*file*/, const FileIdentity& /*target*/,
                                     const FileIdentity& /*finalIdentity*/) override
    {
      if(active)
      {
        throw std::runtime_error("injected failure");
      }
      return {};
    }

    bool active = true;
  };

  class CallCounter : public IDataIOManager
  {
  public:
    std::string formatName() const override
    {
      return "ReattachTestB";
    }

    WarningCollectionType onReattach(const DataStructure& /*data*/, const WrittenObjectPathsType& /*paths*/, const fs::path& /*file*/, const FileIdentity& /*target*/,
                                     const FileIdentity& /*finalIdentity*/) override
    {
      ++calls;
      return {};
    }

    int32 calls = 0;
  };

  const auto throwing = std::make_shared<ThrowingManager>();
  const auto counter = std::make_shared<CallCounter>();
  const auto deactivate = MakeScopeGuard([&throwing]() noexcept { throwing->active = false; });
  auto& collection = Application::GetOrCreateInstance()->getIOCollection();
  const auto throwingAdded = collection.addIOManager(throwing);
  SIMPLNX_RESULT_REQUIRE_VALID(throwingAdded);
  const auto counterAdded = collection.addIOManager(counter);
  SIMPLNX_RESULT_REQUIRE_VALID(counterAdded);
  const auto directory = GetDataDir() / "ReattachException";
  const auto cleanup = MakeScopeGuard([&directory]() noexcept {
    std::error_code error;
    fs::remove_all(directory, error);
  });
  fs::create_directories(directory);
  const auto path = directory / "output.dream3d";
  const auto sidecar = directory / "output.xdmf";
  std::ofstream(path) << "old";
  std::ofstream(sidecar) << "old";
  DataStructure data;
  auto* arrayPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(data, "Values", {1}, {1});
  REQUIRE(arrayPtr != nullptr);

  const auto result = dream3d::WriteFile(path, data, {}, true);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE(result.warnings().size() == 1);
  CHECK(result.warnings().front().code == -93815);
  CHECK_THAT(result.warnings().front().message, Catch::Matchers::Contains("injected failure"));
  CHECK(counter->calls == 1);
  CHECK(hdf5::H5FileIO::ReadFile(path).isValid());
  std::string sidecarText;
  std::ifstream(sidecar) >> sidecarText;
  CHECK(sidecarText != "old");
}

#ifndef _WIN32
TEST_CASE("DREAM3D::WriteFile keeps an open HDF5 reader on the old file", "[simplnx][HDF5][DataStructureWriter]")
{
  const auto path = GetDataDir() / "OpenReader.dream3d";
  fs::create_directories(path.parent_path());
  DataStructure data;
  auto* arrayPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(data, "Values", {1}, {1});
  REQUIRE(arrayPtr != nullptr);
  arrayPtr->getDataStoreRef()[0] = 17;
  const auto initial = dream3d::WriteFile(path, data);
  SIMPLNX_RESULT_REQUIRE_VALID(initial);
  const auto old = hdf5::H5FileIO::ReadFile(path);
  REQUIRE(old.isValid());
  arrayPtr->getDataStoreRef()[0] = 42;
  const auto saved = dream3d::WriteFile(path, data);
  SIMPLNX_RESULT_REQUIRE_VALID(saved);
  const auto current = hdf5::H5FileIO::ReadFile(path);
  REQUIRE(current.isValid());
  CHECK(old.openGroup("DataStructure").openDataset("Values").readAsVector<int32>() == std::vector<int32>{17});
  CHECK(current.openGroup("DataStructure").openDataset("Values").readAsVector<int32>() == std::vector<int32>{42});
}
#endif
