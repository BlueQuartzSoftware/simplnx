#include "simplnx/UnitTest/ReaderGeometryTest.hpp"

#include "SimplnxCore/Filters/CreateDataArrayFilter.hpp"
#include "SimplnxCore/Filters/CreateImageGeometryFilter.hpp"
#include "SimplnxCore/Filters/ReadDREAM3DFilter.hpp"
#include "SimplnxCore/Filters/WriteDREAM3DFilter.hpp"

#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Common/Uuid.hpp"

#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/EmptyListStore.hpp"
#include "simplnx/DataStructure/Geometry/EdgeGeom.hpp"
#include "simplnx/DataStructure/Geometry/HexahedralGeom.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/QuadGeom.hpp"
#include "simplnx/DataStructure/Geometry/RectGridGeom.hpp"
#include "simplnx/DataStructure/Geometry/TetrahedralGeom.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/DataStructure/IDataStore.hpp"
#include "simplnx/DataStructure/IO/Generic/IDataStoreFormatResolver.hpp"
#include "simplnx/DataStructure/IO/Generic/IOConstants.hpp"
#include "simplnx/DataStructure/IO/Generic/InMemoryFormatResolver.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureReader.hpp"
#include "simplnx/DataStructure/ListStore.hpp"
#include "simplnx/DataStructure/Montage/GridMontage.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/DataStructure/ScalarData.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/Actions/ImportH5ObjectPathsAction.hpp"
#include "simplnx/Filter/Arguments.hpp"
#include "simplnx/Filter/FilterHandle.hpp"
#include "simplnx/Parameters/Dream3dImportParameter.hpp"
#include "simplnx/Parameters/DynamicTableParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/UnitTest/HDF5DatasetProbe.hpp"
#include "simplnx/UnitTest/RequireValue.hpp"
#include "simplnx/UnitTest/ScopedDefaultFormatResolver.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/ArrayCreationUtilities.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/Parsing/DREAM3D/Dream3dIO.hpp"
#include "simplnx/Utilities/Parsing/DREAM3D/Dream3dPreflightCache.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5DatasetIO.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5FileIO.hpp"

#include <algorithm>
#include <catch2/catch.hpp>
#include <fmt/format.h>
#include <fmt/std.h> // IWYU pragma: keep (filesystem path formatter)
#include <nlohmann/json.hpp>

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

using namespace nx::core;
namespace fs = std::filesystem;

namespace
{
/**
 * @namespace Constants
 * @brief Provides temporary DREAM3D file names for this test translation unit.
 */
namespace constants
{
const fs::path k_DataDir = "test/data";
const fs::path k_Dream3dFilename = "newFile.dream3d";
const fs::path k_ExportFilename1 = "export.dream3d";
const fs::path k_ExportFilename2 = "export2.dream3d";
const fs::path k_MultiExportFilename1 = "multi_export1.dream3d";
const fs::path k_MultiExportFilename2 = "multi_export2.dream3d";
const fs::path k_MultiExportFilename3 = "multi_export3.dream3d";
// Each TEST_CASE runs as a separate ctest process. Giving every file-writing case its own
// output filename keeps them independent, so one case can never observe or clobber a file
// another one wrote, and each can assert on its own output in isolation.
const fs::path k_ValidParamsFilename = "write_dream3d_valid_params.dream3d";
const fs::path k_PipelineComboFilename = "write_dream3d_pipeline_combos.dream3d";
const fs::path k_FileDataFilename = "write_dream3d_file_data.dream3d";
const fs::path k_UnwritableTypeFilename = "write_dream3d_unwritable_type.dream3d";

constexpr StringLiteralType k_CellData = "Cell Data";
constexpr StringLiteralType k_DataContainer = "Data Container";
constexpr StringLiteralType k_EdgeGeom = "EdgeGeom";
constexpr StringLiteralType k_ImageGeom = "ImageGeom";
constexpr StringLiteralType k_RectGridGeom = "RectGrid";
constexpr StringLiteralType k_HexGeom = "HexahedralGeom";
constexpr StringLiteralType k_QuadGeom = "QuadGeom";
constexpr StringLiteralType k_TetrahedralGeom = "TetrahedralGeom";
constexpr StringLiteralType k_TriangleGeom = "TriangleGeom";
constexpr StringLiteralType k_VertexGeom = "VertexGeom";
constexpr StringLiteralType k_XBounds = "X Bounds";
constexpr StringLiteralType k_YBounds = "Y Bounds";
constexpr StringLiteralType k_ZBounds = "Z Bounds";

constexpr StringLiteralType k_DynamicListArray = "DynamicList";
constexpr StringLiteralType k_NeighborList = "NeighborList";
constexpr StringLiteralType k_StringArray = "String Array";
constexpr StringLiteralType k_VertexData = "Vertex Data";
constexpr StringLiteralType k_VertexValues = "Vertex Values";
constexpr StringLiteralType k_VertexList = "Vertices";
constexpr StringLiteralType k_Edges = "Edges";
constexpr StringLiteralType k_Faces = "Faces";
constexpr StringLiteralType k_Polyhedra = "Polyhedra";
constexpr StringLiteralType k_HexaArray = "Hexahedra Array";
constexpr StringLiteralType k_TetraArray = "Tetrahedra Array";
constexpr StringLiteralType k_QuadArray = "Quad Array";
constexpr StringLiteralType k_Int8 = "Int 8";
constexpr StringLiteralType k_Int16 = "Int 16";
constexpr StringLiteralType k_Int32 = "Int 32";
constexpr StringLiteralType k_Int64 = "Int 64";
constexpr StringLiteralType k_UInt8 = "UInt 8";
constexpr StringLiteralType k_UInt16 = "UInt 16";
constexpr StringLiteralType k_UInt32 = "UInt 32";
constexpr StringLiteralType k_UInt64 = "UInt 64";
constexpr StringLiteralType k_Float32 = "Float 32";
constexpr StringLiteralType k_Float64 = "Float 64";
constexpr int64 k_ScalarValue = 3;
const ShapeType k_TupleShape{3, 2, 1};
const SizeVec3Type k_ImageShape{1, 2, 3};
constexpr int16 k_ListCount = 6;
} // namespace constants

/**
 * @var m_DataMutex
 * @brief Serializes tests that use the same temporary DREAM3D file paths.
 */
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables) Test cases lock the same mutex while accessing shared fixture files.
std::mutex MDataMutex;

/**
 * @namespace DataNames
 * @brief Provides DataStructure and pipeline names for DREAM3D I/O tests.
 */
namespace data_names
{
constexpr StringLiteralType k_Group1Name = "Top-Level";
constexpr StringLiteralType k_Group2Name = "Second-Level";
constexpr StringLiteralType k_Group3Name = "Third-Level";
constexpr StringLiteralType k_AttributeMatrixName = "AttributeMatrix";
constexpr StringLiteralType k_ArrayName = "Test-Array";
constexpr StringLiteralType k_Array2Name = "Test-Array2";
constexpr StringLiteralType k_GridMontageName = "GridMontage";

constexpr StringLiteralType k_CreateDataFilterName = "Create Data Group";
constexpr StringLiteralType k_ExportD3DFilterName = "Write DREAM3D-NX File";
} // namespace data_names

const FilterHandle k_CreateDataGroupHandle(Uuid::FromString("e7d2f9b8-4131-4b28-a843-ea3c6950f101").value(), Uuid::FromString("05cc618b-781f-4ac0-b9ac-43f26ce1854f").value());
const FilterHandle k_CreateDataArrayHandle(Uuid::FromString("67041f9b-bdc6-4122-acc6-c9fe9280e90d").value(), Uuid::FromString("05cc618b-781f-4ac0-b9ac-43f26ce1854f").value());
const FilterHandle k_ExportD3DHandle(Uuid::FromString("b3a95784-2ced-41ec-8d3d-0242ac130003").value(), Uuid::FromString("05cc618b-781f-4ac0-b9ac-43f26ce1854f").value());
const FilterHandle k_ImportD3DHandle(Uuid::FromString("0dbd31c7-19e0-4077-83ef-f4a6459a0e2d").value(), Uuid::FromString("05cc618b-781f-4ac0-b9ac-43f26ce1854f").value());

/**
 * @brief Returns the binary test-output directory.
 * @return Binary test-output directory.
 */
fs::path GetDataDir()
{
  return {unit_test::k_BinaryTestOutputDir.view()};
}

fs::path GetTestFilePath(const fs::path& filename)
{
  auto app = Application::Instance();
  if(app == nullptr)
  {
    throw std::runtime_error("nx::core::Application instance not found");
  }

  return GetDataDir() / filename;
}

fs::path GetIODataPath()
{
  return GetTestFilePath(constants::k_Dream3dFilename);
}

fs::path GetValidParamsFilePath()
{
  return GetTestFilePath(constants::k_ValidParamsFilename);
}

fs::path GetPipelineComboFilePath()
{
  return GetTestFilePath(constants::k_PipelineComboFilename);
}

fs::path GetFileDataFilePath()
{
  return GetTestFilePath(constants::k_FileDataFilename);
}

fs::path GetUnwritableTypeFilePath()
{
  return GetTestFilePath(constants::k_UnwritableTypeFilename);
}

fs::path GetXdmfPath(const fs::path& dream3dPath)
{
  fs::path filePath = dream3dPath;
  filePath.replace_extension(".xdmf");
  return filePath;
}

/**
 * @brief Returns the first single-export file path.
 * @return Path in the binary test-output directory.
 * @throws std::runtime_error If no Application instance exists.
 */
fs::path GetExportDataPath()
{
  auto app = Application::Instance();
  if(app == nullptr)
  {
    throw std::runtime_error("nx::core::Application instance not found");
  }

  return GetDataDir() / constants::k_ExportFilename1;
}

/**
 * @brief Returns the re-exported single-file path.
 * @return Path in the binary test-output directory.
 * @throws std::runtime_error If no Application instance exists.
 */
fs::path GetReExportDataPath()
{
  auto app = Application::Instance();
  if(app == nullptr)
  {
    throw std::runtime_error("nx::core::Application instance not found");
  }

  return GetDataDir() / constants::k_ExportFilename2;
}

/**
 * @brief Returns the first multi-import source file path.
 * @return Path in the binary test-output directory.
 * @throws std::runtime_error If no Application instance exists.
 */
fs::path GetMultiExportDataPath1()
{
  auto app = Application::Instance();
  if(app == nullptr)
  {
    throw std::runtime_error("nx::core::Application instance not found");
  }

  return GetDataDir() / constants::k_MultiExportFilename1;
}

/**
 * @brief Returns the second multi-import source file path.
 * @return Path in the binary test-output directory.
 * @throws std::runtime_error If no Application instance exists.
 */
fs::path GetMultiExportDataPath2()
{
  auto app = Application::Instance();
  if(app == nullptr)
  {
    throw std::runtime_error("nx::core::Application instance not found");
  }

  return GetDataDir() / constants::k_MultiExportFilename2;
}

/**
 * @brief Returns the combined multi-import re-export path.
 * @return Path in the binary test-output directory.
 * @throws std::runtime_error If no Application instance exists.
 */
fs::path GetReMultiExportDataPath()
{
  auto app = Application::Instance();
  if(app == nullptr)
  {
    throw std::runtime_error("nx::core::Application instance not found");
  }

  return GetDataDir() / constants::k_MultiExportFilename3;
}

/**
 * @brief Creates and sets arrays for a 2D geometry of type T.
 * @param dataStructure
 * @param name
 * @param vertexArray
 * @param edgeList
 * @param faceList
 * @return T*
 */
template <typename T>
T* Create2DGeom(DataStructure& dataStructure, const std::string& name, const IGeometry::SharedVertexListType& vertexArray, const IGeometry::SharedEdgeListType& edgeList,
                const IGeometry::SharedFaceListType& faceList)
{
  auto* geomPtr = T::Create(dataStructure, name);
  geomPtr->setVertices(vertexArray);
  geomPtr->setEdgeList(edgeList);
  geomPtr->setFaceList(faceList);
  return geomPtr;
}

/**
 * @brief Creates and sets arrays for a 3D geometry of type T.
 * @param dataStructure
 * @param name
 * @param vertexArray
 * @param edgeList
 * @param faceList
 * @param polyArray
 * @return T*
 */
template <typename T>
T* Create3DGeom(DataStructure& dataStructure, const std::string& name, const IGeometry::SharedVertexListType& vertexArray, const IGeometry::SharedEdgeListType& edgeList,
                const IGeometry::SharedFaceListType& faceList, const IGeometry::SharedHexListType& polyArray)
{
  auto* geomPtr = T::Create(dataStructure, name);
  geomPtr->setVertices(vertexArray);
  geomPtr->setEdgeList(edgeList);
  geomPtr->setFaceList(faceList);
  geomPtr->setPolyhedraList(polyArray);
  return geomPtr;
}

/**
 * @brief Fill the data store with values, but do not use values greater than the number of tuples.
 * @param dataStore
 */
template <typename T>
void FillDataStore(AbstractDataStore<T>& dataStore)
{
  const auto numTuples = dataStore.getNumberOfTuples();
  const auto numComponents = dataStore.getNumberOfComponents();

  for(usize i = 0; i < numTuples; i++)
  {
    const usize offset = i * numComponents;
    for(usize j = 0; j < numComponents; j++)
    {
      usize value = (i + j) % numTuples;
      dataStore[offset + j] = static_cast<T>(value);
    }
  }
}

template <typename T>
void CheckDataStore(const AbstractDataStore<T>& dataStore, usize requiredComponents)
{
  const auto numTuples = dataStore.getNumberOfTuples();
  const auto numComponents = dataStore.getNumberOfComponents();
  REQUIRE(numComponents == requiredComponents);

  for(usize i = 0; i < numTuples; i++)
  {
    const usize offset = i * numComponents;
    for(usize j = 0; j < numComponents; j++)
    {
      usize value = (i + j) % numTuples;
      REQUIRE(dataStore[offset + j] == static_cast<T>(value));
    }
  }
}

void CheckGeom0D(const INodeGeometry0D* geom, DataObject::IdType vertexId)
{
  REQUIRE(geom != nullptr);
  REQUIRE(geom->getVertexListId() == vertexId);
}

void CheckGeom1D(const INodeGeometry1D* geom, DataObject::IdType vertexId, DataObject::IdType edgeId)
{
  REQUIRE(geom != nullptr);
  REQUIRE(geom->getEdgeListId() == edgeId);
  CheckGeom0D(geom, vertexId);
}

void CheckGeom2D(const INodeGeometry2D* geom, DataObject::IdType vertexId, DataObject::IdType edgeId, DataObject::IdType faceId)
{
  REQUIRE(geom != nullptr);
  REQUIRE(geom->getFaceListId() == faceId);
  CheckGeom1D(geom, vertexId, edgeId);
}

void CheckGeom3D(const INodeGeometry3D* geom, DataObject::IdType vertexId, DataObject::IdType edgeId, DataObject::IdType faceId, DataObject::IdType polyhedraId)
{
  REQUIRE(geom != nullptr);
  REQUIRE(unit_test::RequireValue(geom->getPolyhedronListId()) == polyhedraId);
  CheckGeom2D(geom, vertexId, edgeId, faceId);
}

template <typename T>
void CheckScalarData(const DataStructure& dataStructure, const DataPath& path)
{
  auto* scalarDataPtr = dataStructure.getDataAs<ScalarData<T>>(path);
  REQUIRE(scalarDataPtr != nullptr);
  REQUIRE(scalarDataPtr->getValue() == Approx(static_cast<T>(constants::k_ScalarValue)));
}

void CheckNeighborListStore(const AbstractListStore<int16>& store)
{
  REQUIRE(store.getNumberOfTuples() == constants::k_ListCount);
  for(usize i = 0; i < constants::k_ListCount; i++)
  {
    auto list = store.getList(static_cast<int32>(i));
    REQUIRE(list.size() == 2);
    REQUIRE(list[0] == 1);
    REQUIRE(list[1] == 2);
  }
}

void CheckTestDataStructure(const DataStructure& dataStructure)
{
  DataPath dataGroupPath({constants::k_DataContainer});
  REQUIRE(dataStructure.getDataAs<DataGroup>(dataGroupPath) != nullptr);

  const auto* neighborListPtr = dataStructure.getDataAs<Int16NeighborListType>(dataGroupPath.createChildPath(constants::k_NeighborList));
  REQUIRE(neighborListPtr != nullptr);
  const auto storePtr = neighborListPtr->getStore();
  REQUIRE(storePtr != nullptr);
  CheckNeighborListStore(*storePtr);

  const auto* vertexArrayPtr = dataStructure.getDataAs<Float32ArrayType>(dataGroupPath.createChildPath(constants::k_VertexList));
  REQUIRE(vertexArrayPtr != nullptr);
  const auto& vertices = vertexArrayPtr->getDataStoreRef();
  CheckDataStore<float32>(vertices, 3);

  const auto* edgeArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(dataGroupPath.createChildPath(constants::k_Edges));
  REQUIRE(edgeArrayPtr != nullptr);
  const auto& edges = edgeArrayPtr->getDataStoreRef();
  CheckDataStore<uint64>(edges, 2);

  const auto* faceArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(dataGroupPath.createChildPath(constants::k_Faces));
  REQUIRE(faceArrayPtr != nullptr);
  const auto& faces = faceArrayPtr->getDataStoreRef();
  CheckDataStore<uint64>(faces, 3);

  const auto* quadArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(dataGroupPath.createChildPath(constants::k_QuadArray));
  REQUIRE(quadArrayPtr != nullptr);
  const auto& quads = quadArrayPtr->getDataStoreRef();
  CheckDataStore<uint64>(quads, 4);

  const auto* hexaArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(dataGroupPath.createChildPath(constants::k_HexaArray));
  REQUIRE(hexaArrayPtr != nullptr);
  const auto& hexa = hexaArrayPtr->getDataStoreRef();
  CheckDataStore<uint64>(hexa, 8);

  const auto* tetraArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(dataGroupPath.createChildPath(constants::k_TetraArray));
  REQUIRE(tetraArrayPtr != nullptr);
  const auto& tetra = tetraArrayPtr->getDataStoreRef();
  CheckDataStore<uint64>(tetra, 4);

  const auto* polyArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(dataGroupPath.createChildPath(constants::k_Polyhedra));
  REQUIRE(polyArrayPtr != nullptr);
  const auto& polyhedra = polyArrayPtr->getDataStoreRef();
  CheckDataStore<uint64>(polyhedra, 4);

  const auto* stringArrayPtr = dataStructure.getDataAs<StringArray>(dataGroupPath.createChildPath(constants::k_StringArray));
  REQUIRE(stringArrayPtr != nullptr);
  auto stringCount = stringArrayPtr->getNumberOfTuples();
  REQUIRE(stringCount == 6);
  REQUIRE(stringArrayPtr->at(0) == "1");
  REQUIRE(stringArrayPtr->at(1) == "2");
  REQUIRE(stringArrayPtr->at(2) == "3");
  REQUIRE(stringArrayPtr->at(3) == "4");
  REQUIRE(stringArrayPtr->at(4) == "5");
  REQUIRE(stringArrayPtr->at(5) == "6");

  CheckScalarData<int8>(dataStructure, dataGroupPath.createChildPath(constants::k_Int8));
  CheckScalarData<int16>(dataStructure, dataGroupPath.createChildPath(constants::k_Int16));
  CheckScalarData<int32>(dataStructure, dataGroupPath.createChildPath(constants::k_Int32));
  CheckScalarData<int64>(dataStructure, dataGroupPath.createChildPath(constants::k_Int64));
  CheckScalarData<uint8>(dataStructure, dataGroupPath.createChildPath(constants::k_UInt8));
  CheckScalarData<uint16>(dataStructure, dataGroupPath.createChildPath(constants::k_UInt16));
  CheckScalarData<uint32>(dataStructure, dataGroupPath.createChildPath(constants::k_UInt32));
  CheckScalarData<uint64>(dataStructure, dataGroupPath.createChildPath(constants::k_UInt64));
  CheckScalarData<float32>(dataStructure, dataGroupPath.createChildPath(constants::k_Float32));
  CheckScalarData<float64>(dataStructure, dataGroupPath.createChildPath(constants::k_Float64));

  const auto* vertexGeomPtr = dataStructure.getDataAs<VertexGeom>(DataPath({constants::k_VertexGeom}));
  CheckGeom0D(vertexGeomPtr, vertexArrayPtr->getId());

  const auto* edgeGeomPtr = dataStructure.getDataAs<EdgeGeom>(DataPath({constants::k_EdgeGeom}));
  CheckGeom1D(edgeGeomPtr, vertexArrayPtr->getId(), edgeArrayPtr->getId());

  const auto* quadGeomPtr = dataStructure.getDataAs<QuadGeom>(DataPath({constants::k_QuadGeom}));
  CheckGeom2D(quadGeomPtr, vertexArrayPtr->getId(), edgeArrayPtr->getId(), quadArrayPtr->getId());

  const auto* triGeomPtr = dataStructure.getDataAs<TriangleGeom>(DataPath({constants::k_TriangleGeom}));
  CheckGeom2D(triGeomPtr, vertexArrayPtr->getId(), edgeArrayPtr->getId(), faceArrayPtr->getId());

  DataPath vertexDataPath = DataPath({constants::k_TriangleGeom}).createChildPath(constants::k_VertexData);
  const auto* triVertexMatrixPtr = dataStructure.getDataAs<AttributeMatrix>(vertexDataPath);
  REQUIRE(triVertexMatrixPtr != nullptr);
  REQUIRE(triGeomPtr->getVertexAttributeMatrixId() == triVertexMatrixPtr->getId());
  const auto* vertexValuesArrayPtr = dataStructure.getDataAs<Float32ArrayType>(vertexDataPath.createChildPath(constants::k_VertexValues));
  REQUIRE(vertexValuesArrayPtr != nullptr);
  CheckDataStore<float32>(vertexValuesArrayPtr->getDataStoreRef(), 1);

  const auto* hexGeomPtr = dataStructure.getDataAs<HexahedralGeom>(DataPath({constants::k_HexGeom}));
  CheckGeom3D(hexGeomPtr, vertexArrayPtr->getId(), edgeArrayPtr->getId(), quadArrayPtr->getId(), hexaArrayPtr->getId());

  const auto* tetraGeomPtr = dataStructure.getDataAs<TetrahedralGeom>(DataPath({constants::k_TetrahedralGeom}));
  CheckGeom3D(tetraGeomPtr, vertexArrayPtr->getId(), edgeArrayPtr->getId(), faceArrayPtr->getId(), tetraArrayPtr->getId());

  // Image Geom
  DataPath imageGeomPath({constants::k_ImageGeom});
  const auto* imageGeomPtr = dataStructure.getDataAs<ImageGeom>(imageGeomPath);
  REQUIRE(imageGeomPtr != nullptr);
  REQUIRE(imageGeomPtr->getDimensions() == constants::k_ImageShape);
  const auto* cellDataPtr = dataStructure.getDataAs<AttributeMatrix>(imageGeomPath.createChildPath(constants::k_CellData));
  REQUIRE(cellDataPtr != nullptr);
  REQUIRE(imageGeomPtr->getCellDataId() == cellDataPtr->getId());
  REQUIRE(cellDataPtr->getShape() == constants::k_TupleShape);

  // RectGrid Geom
  DataPath rectGridGeomPath({constants::k_RectGridGeom});
  const auto* rectGridPtr = dataStructure.getDataAs<RectGridGeom>(rectGridGeomPath);
  REQUIRE(rectGridPtr != nullptr);
  REQUIRE(rectGridPtr->getCellDataId() == cellDataPtr->getId());
  auto rectDims = rectGridPtr->getDimensions();
  REQUIRE(rectDims[0] == constants::k_TupleShape[0]);
  REQUIRE(rectDims[1] == constants::k_TupleShape[1]);
  REQUIRE(rectDims[2] == constants::k_TupleShape[2]);
  DataPath xPath = rectGridGeomPath.createChildPath(constants::k_XBounds);
  const auto* xBoundsArrayPtr = dataStructure.getDataAs<Float32ArrayType>(xPath);
  REQUIRE(xBoundsArrayPtr != nullptr);
  REQUIRE(xBoundsArrayPtr->getNumberOfTuples() == constants::k_TupleShape[0] + 1);
  DataPath yPath = rectGridGeomPath.createChildPath(constants::k_YBounds);
  const auto* yBoundsArrayPtr = dataStructure.getDataAs<Float32ArrayType>(yPath);
  REQUIRE(yBoundsArrayPtr != nullptr);
  REQUIRE(yBoundsArrayPtr->getNumberOfTuples() == constants::k_TupleShape[1] + 1);
  DataPath zPath = rectGridGeomPath.createChildPath(constants::k_ZBounds);
  const auto* zBoundsArrayPtr = dataStructure.getDataAs<Float32ArrayType>(zPath);
  REQUIRE(zBoundsArrayPtr != nullptr);
  REQUIRE(zBoundsArrayPtr->getNumberOfTuples() == constants::k_TupleShape[2] + 1);
  REQUIRE(rectGridPtr->getXBoundsId() == xBoundsArrayPtr->getId());
  REQUIRE(rectGridPtr->getYBoundsId() == yBoundsArrayPtr->getId());
  REQUIRE(rectGridPtr->getZBoundsId() == zBoundsArrayPtr->getId());
}

template <typename T>
void CreateScalarData(DataStructure& dataStructure, const std::string& name, DataObject::IdType parentId)
{
  auto* scalarDataPtr = ScalarData<T>::Create(dataStructure, name, static_cast<T>(constants::k_ScalarValue), parentId);
  REQUIRE(scalarDataPtr != nullptr);
}

DataStructure CreateTestDataStructure()
{
  DataStructure dataStructure;
  auto* group1Ptr = DataGroup::Create(dataStructure, data_names::k_Group1Name);
  auto* group2Ptr = DataGroup::Create(dataStructure, data_names::k_Group2Name, group1Ptr->getId());
  DataGroup::Create(dataStructure, data_names::k_Group3Name, group2Ptr->getId());

  ShapeType tupleShape = {10};
  AttributeMatrix::Create(dataStructure, data_names::k_AttributeMatrixName, tupleShape, group1Ptr->getId());

  Result<> arrayCreationResults = array_creation_utilities::CreateArray<int8>(
      dataStructure, tupleShape, std::vector<usize>{1}, DataPath({data_names::k_Group1Name, data_names::k_AttributeMatrixName, data_names::k_Array2Name}), IDataAction::Mode::Execute, "");
  SIMPLNX_RESULT_REQUIRE_VALID(arrayCreationResults);

  // Create Arrays and DataGroup
  auto* dataGroupPtr = DataGroup::Create(dataStructure, constants::k_DataContainer);

  auto listStorePtr = std::make_shared<ListStore<int16>>(constants::k_TupleShape);
  listStorePtr->setList(0, std::vector<int16>{1, 2});
  listStorePtr->setList(1, std::vector<int16>{1, 2});
  listStorePtr->setList(2, std::vector<int16>{1, 2});
  listStorePtr->setList(3, std::vector<int16>{1, 2});
  listStorePtr->setList(4, std::vector<int16>{1, 2});
  listStorePtr->setList(5, std::vector<int16>{1, 2});
  auto* neighborListPtr = Int16NeighborListType::Create(dataStructure, constants::k_NeighborList, listStorePtr, dataGroupPtr->getId());
  REQUIRE(neighborListPtr != nullptr);

  auto vertices = std::make_shared<Float32DataStoreType>(constants::k_TupleShape, ShapeType{3}, 0.0f);
  auto* vertexArrayPtr = Float32ArrayType::Create(dataStructure, constants::k_VertexList, vertices, dataGroupPtr->getId());
  FillDataStore<float32>(*vertices);

  auto edges = std::make_shared<UInt64DataStoreType>(constants::k_TupleShape, ShapeType{2}, 0);
  auto* edgesArrayPtr = IGeometry::SharedEdgeListType::Create(dataStructure, constants::k_Edges, edges, dataGroupPtr->getId());
  FillDataStore<uint64>(*edges);

  auto triangles = std::make_shared<UInt64DataStoreType>(constants::k_TupleShape, ShapeType{3}, 0);
  auto* trianglesArrayPtr = IGeometry::SharedTriListType::Create(dataStructure, constants::k_Faces, triangles, dataGroupPtr->getId());
  FillDataStore<uint64>(*triangles);

  auto polyhedra = std::make_shared<UInt64DataStoreType>(constants::k_TupleShape, ShapeType{4}, 0);
  auto* polyhedraArrayPtr = IGeometry::SharedFaceListType::Create(dataStructure, constants::k_Polyhedra, polyhedra, dataGroupPtr->getId());
  REQUIRE(polyhedraArrayPtr != nullptr);
  FillDataStore<uint64>(*polyhedra);

  auto quadStore = std::make_shared<UInt64DataStoreType>(constants::k_TupleShape, ShapeType{4}, 0);
  auto* quadArrayPtr = IGeometry::SharedFaceListType::Create(dataStructure, constants::k_QuadArray, quadStore, dataGroupPtr->getId());
  FillDataStore<uint64>(*quadStore);

  auto hexStore = std::make_shared<UInt64DataStoreType>(constants::k_TupleShape, ShapeType{8}, 0);
  auto* hexArrayPtr = IGeometry::SharedHexListType::Create(dataStructure, constants::k_HexaArray, hexStore, dataGroupPtr->getId());
  FillDataStore<uint64>(*hexStore);

  auto tetraStore = std::make_shared<UInt64DataStoreType>(constants::k_TupleShape, ShapeType{4}, 0);
  auto* tetraArrayPtr = IGeometry::SharedTetListType::Create(dataStructure, constants::k_TetraArray, tetraStore, dataGroupPtr->getId());
  FillDataStore<uint64>(*tetraStore);

  StringArray::CollectionType strings = {"1", "2", "3", "4", "5", "6"};
  auto* stringArrayPtr = StringArray::CreateWithValues(dataStructure, constants::k_StringArray, constants::k_TupleShape, strings, dataGroupPtr->getId());
  REQUIRE(stringArrayPtr != nullptr);

  CreateScalarData<int8>(dataStructure, constants::k_Int8, dataGroupPtr->getId());
  CreateScalarData<int16>(dataStructure, constants::k_Int16, dataGroupPtr->getId());
  CreateScalarData<int32>(dataStructure, constants::k_Int32, dataGroupPtr->getId());
  CreateScalarData<int64>(dataStructure, constants::k_Int64, dataGroupPtr->getId());
  CreateScalarData<uint8>(dataStructure, constants::k_UInt8, dataGroupPtr->getId());
  CreateScalarData<uint16>(dataStructure, constants::k_UInt16, dataGroupPtr->getId());
  CreateScalarData<uint32>(dataStructure, constants::k_UInt32, dataGroupPtr->getId());
  CreateScalarData<uint64>(dataStructure, constants::k_UInt64, dataGroupPtr->getId());
  CreateScalarData<float32>(dataStructure, constants::k_Float32, dataGroupPtr->getId());
  CreateScalarData<float64>(dataStructure, constants::k_Float64, dataGroupPtr->getId());

  // Create Geometries and make sure special arrays are set.
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, constants::k_ImageGeom);
  REQUIRE(imageGeomPtr != nullptr);
  auto* cellMatrixPtr = AttributeMatrix::Create(dataStructure, constants::k_CellData, constants::k_TupleShape, imageGeomPtr->getId());
  REQUIRE(cellMatrixPtr != nullptr);
  imageGeomPtr->setCellData(cellMatrixPtr->getId());
  imageGeomPtr->setDimensions(constants::k_ImageShape);

  // RectGrid Data
  auto* rectGridGeomPtr = RectGridGeom::Create(dataStructure, constants::k_RectGridGeom);
  REQUIRE(rectGridGeomPtr != nullptr);
  // N cells along a dimension require N+1 bounds values
  ShapeType xShape{constants::k_TupleShape[0] + 1};
  ShapeType componentBounds{1};
  auto xBounds = std::make_shared<Float32DataStoreType>(xShape, componentBounds, 0.0f);
  auto* xBoundsArrayPtr = Float32ArrayType::Create(dataStructure, constants::k_XBounds, xBounds, rectGridGeomPtr->getId());
  FillDataStore<float32>(*xBounds);
  ShapeType yShape{constants::k_TupleShape[1] + 1};
  auto yBounds = std::make_shared<Float32DataStoreType>(yShape, componentBounds, 0.0f);
  auto* yBoundsArrayPtr = Float32ArrayType::Create(dataStructure, constants::k_YBounds, yBounds, rectGridGeomPtr->getId());
  FillDataStore<float32>(*yBounds);
  ShapeType zShape{constants::k_TupleShape[2] + 1};
  auto zBounds = std::make_shared<Float32DataStoreType>(zShape, componentBounds, 0.0f);
  auto* zBoundsArrayPtr = Float32ArrayType::Create(dataStructure, constants::k_ZBounds, zBounds, rectGridGeomPtr->getId());
  FillDataStore<float32>(*zBounds);

  rectGridGeomPtr->setDimensions(constants::k_TupleShape);
  rectGridGeomPtr->setCellData(cellMatrixPtr->getId());
  {
    auto boundsResult = rectGridGeomPtr->setBounds(xBoundsArrayPtr, yBoundsArrayPtr, zBoundsArrayPtr);
    REQUIRE(boundsResult.valid());
  }

  // 0D Geometry
  auto* vertexGeomPtr = VertexGeom::Create(dataStructure, constants::k_VertexGeom);
  REQUIRE(vertexGeomPtr != nullptr);
  vertexGeomPtr->setVertices(*vertexArrayPtr);

  // 1D Geometry
  auto* edgeGeomPtr = EdgeGeom::Create(dataStructure, constants::k_EdgeGeom);
  REQUIRE(edgeGeomPtr != nullptr);
  edgeGeomPtr->setVertices(*vertexArrayPtr);
  edgeGeomPtr->setEdgeList(*edgesArrayPtr);

  // 2D Geometries
  auto* quadGeomPtr = Create2DGeom<QuadGeom>(dataStructure, constants::k_QuadGeom, *vertexArrayPtr, *edgesArrayPtr, *quadArrayPtr);
  REQUIRE(quadGeomPtr != nullptr);
  auto* triangleGeomPtr = Create2DGeom<TriangleGeom>(dataStructure, constants::k_TriangleGeom, *vertexArrayPtr, *edgesArrayPtr, *trianglesArrayPtr);
  REQUIRE(triangleGeomPtr != nullptr);

  // Vertex data on a node geometry so the xdmf writer emits node-centered attribute references
  auto* vertexMatrixPtr = AttributeMatrix::Create(dataStructure, constants::k_VertexData, constants::k_TupleShape, triangleGeomPtr->getId());
  REQUIRE(vertexMatrixPtr != nullptr);
  triangleGeomPtr->setVertexAttributeMatrix(*vertexMatrixPtr);
  auto vertexValues = std::make_shared<Float32DataStoreType>(constants::k_TupleShape, ShapeType{1}, 0.0f);
  auto* vertexValuesArrayPtr = Float32ArrayType::Create(dataStructure, constants::k_VertexValues, vertexValues, vertexMatrixPtr->getId());
  REQUIRE(vertexValuesArrayPtr != nullptr);
  FillDataStore<float32>(*vertexValues);

  // 3D Geometries. Hexahedra have quad faces (4 vertices) and 8-vertex cells; tetrahedra have
  // triangle faces (3 vertices) and 4-vertex cells.
  auto* hexGeomPtr = Create3DGeom<HexahedralGeom>(dataStructure, constants::k_HexGeom, *vertexArrayPtr, *edgesArrayPtr, *quadArrayPtr, *hexArrayPtr);
  REQUIRE(hexGeomPtr != nullptr);
  auto* tetrahedralGeomPtr = Create3DGeom<TetrahedralGeom>(dataStructure, constants::k_TetrahedralGeom, *vertexArrayPtr, *edgesArrayPtr, *trianglesArrayPtr, *tetraArrayPtr);
  REQUIRE(tetrahedralGeomPtr != nullptr);

  return dataStructure;
}

/**
 * @brief Creates a pipeline that builds test data and exports one DREAM3D file.
 * @return The configured export pipeline.
 */
Pipeline CreateExportPipeline()
{
  Pipeline pipeline("Export DREAM3D Pipeline 1");
  {
    Arguments args;
    args.insert("data_object_path", DataPath({data_names::k_Group1Name}));
    pipeline.push_back(k_CreateDataGroupHandle, args);
  }
  {
    Arguments args;
    args.insert("set_tuple_dimensions", std::make_any<bool>(true));
    args.insert("numeric_type_index", std::make_any<NumericType>(NumericType::int8));
    args.insert("component_count", std::make_any<uint64>(3));

    args.insert("tuple_dimensions", DynamicTableInfo::TableDataType{{1.0}});
    args.insert("initialization_value_str", std::make_any<std::string>("7"));
    args.insert("output_array_path", DataPath({data_names::k_ArrayName}));
    args.insert("data_format", std::string(""));
    pipeline.push_back(k_CreateDataArrayHandle, args);
  }
  {
    Arguments args;
    args.insert("export_file_path", GetExportDataPath());
    args.insert("write_xdmf_file", true);
    pipeline.push_back(k_ExportD3DHandle, args);
  }
  return pipeline;
}

/**
 * @brief Creates a pipeline that imports selected paths and re-exports them.
 * @return The configured import and re-export pipeline.
 */
Pipeline CreateImportPipeline()
{
  Pipeline pipeline("Import DREAM3D Pipeline");
  {
    Arguments args;
    auto filePath = GetExportDataPath();
    std::vector<DataPath> dataPaths = std::vector<DataPath>{DataPath({data_names::k_Group1Name}), DataPath({data_names::k_ArrayName})};
    Dream3dImportParameter::ImportData importData(filePath, Dream3dImportParameter::PathImportPolicy::IncludeList, dataPaths);
    args.insert("import_data_object", importData);
    pipeline.push_back(k_ImportD3DHandle, args);
  }
  {
    Arguments args;
    args.insert("export_file_path", GetReExportDataPath());
    args.insert("write_xdmf_file", true);
    pipeline.push_back(k_ExportD3DHandle, args);
  }
  return pipeline;
}

/**
 * @brief Creates two DREAM3D files whose top-level groups have different names.
 */
void CreateMultiExportFiles()
{
  // The first file contains Top-Level.
  {
    Pipeline pipeline("Export Multi DREAM3D Pipeline 1");
    {
      Arguments args;
      args.insert("data_object_path", DataPath({data_names::k_Group1Name}));
      pipeline.push_back(k_CreateDataGroupHandle, args);
    }
    {
      Arguments args;
      args.insert("export_file_path", GetMultiExportDataPath1());
      args.insert("write_xdmf_file", true);
      pipeline.push_back(k_ExportD3DHandle, args);
    }
    REQUIRE(pipeline.execute());
  }
  // The second file contains Second-Level.
  {
    Pipeline pipeline("Export Multi DREAM3D Pipeline 2");
    {
      Arguments args;
      args.insert("data_object_path", DataPath({data_names::k_Group2Name}));
      pipeline.push_back(k_CreateDataGroupHandle, args);
    }
    {
      Arguments args;
      args.insert("export_file_path", GetMultiExportDataPath2());
      args.insert("write_xdmf_file", true);
      pipeline.push_back(k_ExportD3DHandle, args);
    }
    REQUIRE(pipeline.execute());
  }
}

/**
 * @brief Creates a pipeline that combines selected groups from two DREAM3D files.
 * @return The configured multi-import and re-export pipeline.
 */
Pipeline CreateMultiImportPipeline()
{
  Pipeline pipeline("Import DREAM3D Pipeline");
  {
    Arguments args;
    Dream3dImportParameter::ImportData importData(GetMultiExportDataPath1(), Dream3dImportParameter::PathImportPolicy::IncludeList, std::vector<DataPath>{DataPath({data_names::k_Group1Name})});
    args.insert("import_data_object", importData);
    pipeline.push_back(k_ImportD3DHandle, args);
  }
  {
    Arguments args;
    Dream3dImportParameter::ImportData importData(GetMultiExportDataPath2(), Dream3dImportParameter::PathImportPolicy::IncludeList, std::vector<DataPath>{DataPath({data_names::k_Group2Name})});
    args.insert("import_data_object", importData);
    pipeline.push_back(k_ImportD3DHandle, args);
  }
  {
    Arguments args;
    args.insert("export_file_path", GetReMultiExportDataPath());
    args.insert("write_xdmf_file", true);
    pipeline.push_back(k_ExportD3DHandle, args);
  }
  return pipeline;
}

/**
 * @brief Creates matching pipeline and DataStructure content for direct writer tests.
 * @return File data with the standard export pipeline and test DataStructure.
 */
dream3d::FileDataType CreateFileData()
{
  return {CreateExportPipeline(), CreateTestDataStructure()};
}

// Each geometry builder accepts an optional parent identifier.
// This contract lets round-trip tests compare top-level and nested ownership paths.

using MeshIndexType = IGeometry::MeshIndexType;

/**
 * @brief Creates a four-vertex array and attaches it to a node geometry.
 * @param dataStructure Receives the array and AttributeMatrix.
 * @param geometry Geometry that owns the new objects.
 * @return The created vertex array.
 */
Float32ArrayType* CreateVertexList(DataStructure& dataStructure, INodeGeometry0D& geometry)
{
  auto* verticesPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "SharedVertexList", {4}, {3}, geometry.getId());
  for(usize i = 0; i < verticesPtr->getSize(); i++)
  {
    (*verticesPtr)[i] = static_cast<float32>(i);
  }
  geometry.setVertices(*verticesPtr);
  AttributeMatrix* vertexMatrixPtr = AttributeMatrix::Create(dataStructure, "Vertex Data", ShapeType{4}, geometry.getId());
  geometry.setVertexAttributeMatrix(*vertexMatrixPtr);
  return verticesPtr;
}

/**
 * @brief Creates a valid VertexGeom for round-trip tests.
 * @param dataStructure Receives the geometry.
 * @param geomName Geometry name.
 * @param parentId Optional parent DataObject identifier.
 * @return The created geometry.
 */
VertexGeom* CreateVertexGeometry(DataStructure& dataStructure, const std::string& geomName, const std::optional<DataObject::IdType>& parentId)
{
  auto* vertexGeomPtr = VertexGeom::Create(dataStructure, geomName, parentId);
  CreateVertexList(dataStructure, *vertexGeomPtr);
  return vertexGeomPtr;
}

/**
 * @brief Creates a valid EdgeGeom for round-trip tests.
 * @param dataStructure Receives the geometry.
 * @param geomName Geometry name.
 * @param parentId Optional parent DataObject identifier.
 * @return The created geometry.
 */
EdgeGeom* CreateEdgeGeometry(DataStructure& dataStructure, const std::string& geomName, const std::optional<DataObject::IdType>& parentId)
{
  auto* edgeGeomPtr = EdgeGeom::Create(dataStructure, geomName, parentId);
  CreateVertexList(dataStructure, *edgeGeomPtr);

  auto* edgesPtr = unit_test::CreateTestDataArray<MeshIndexType>(dataStructure, "SharedEdgeList", {2}, {2}, edgeGeomPtr->getId());
  (*edgesPtr)[0] = 0;
  (*edgesPtr)[1] = 1;
  (*edgesPtr)[2] = 2;
  (*edgesPtr)[3] = 3;
  edgeGeomPtr->setEdgeList(*edgesPtr);
  AttributeMatrix* edgeMatrixPtr = AttributeMatrix::Create(dataStructure, "Edge Data", ShapeType{2}, edgeGeomPtr->getId());
  edgeGeomPtr->setEdgeAttributeMatrix(*edgeMatrixPtr);
  return edgeGeomPtr;
}

/**
 * @brief Creates a valid TriangleGeom for round-trip tests.
 * @param dataStructure Receives the geometry.
 * @param geomName Geometry name.
 * @param parentId Optional parent DataObject identifier.
 * @return The created geometry.
 */
TriangleGeom* CreateTriangleGeometry(DataStructure& dataStructure, const std::string& geomName, const std::optional<DataObject::IdType>& parentId)
{
  auto* triangleGeomPtr = TriangleGeom::Create(dataStructure, geomName, parentId);
  CreateVertexList(dataStructure, *triangleGeomPtr);

  auto* trianglesPtr = unit_test::CreateTestDataArray<MeshIndexType>(dataStructure, "SharedTriList", {1}, {3}, triangleGeomPtr->getId());
  (*trianglesPtr)[0] = 0;
  (*trianglesPtr)[1] = 1;
  (*trianglesPtr)[2] = 2;
  triangleGeomPtr->setFaceList(*trianglesPtr);
  AttributeMatrix* faceMatrixPtr = AttributeMatrix::Create(dataStructure, "Face Data", ShapeType{1}, triangleGeomPtr->getId());
  triangleGeomPtr->setFaceAttributeMatrix(*faceMatrixPtr);
  return triangleGeomPtr;
}

/**
 * @brief Creates a valid QuadGeom for round-trip tests.
 * @param dataStructure Receives the geometry.
 * @param geomName Geometry name.
 * @param parentId Optional parent DataObject identifier.
 * @return The created geometry.
 */
QuadGeom* CreateQuadGeometry(DataStructure& dataStructure, const std::string& geomName, const std::optional<DataObject::IdType>& parentId)
{
  auto* quadGeomPtr = QuadGeom::Create(dataStructure, geomName, parentId);
  CreateVertexList(dataStructure, *quadGeomPtr);

  auto* quadsPtr = unit_test::CreateTestDataArray<MeshIndexType>(dataStructure, "SharedQuadList", {1}, {4}, quadGeomPtr->getId());
  (*quadsPtr)[0] = 0;
  (*quadsPtr)[1] = 1;
  (*quadsPtr)[2] = 2;
  (*quadsPtr)[3] = 3;
  quadGeomPtr->setFaceList(*quadsPtr);
  AttributeMatrix* faceMatrixPtr = AttributeMatrix::Create(dataStructure, "Face Data", ShapeType{1}, quadGeomPtr->getId());
  quadGeomPtr->setFaceAttributeMatrix(*faceMatrixPtr);
  return quadGeomPtr;
}

/**
 * @brief Creates a valid TetrahedralGeom for round-trip tests.
 * @param dataStructure Receives the geometry.
 * @param geomName Geometry name.
 * @param parentId Optional parent DataObject identifier.
 * @return The created geometry.
 */
TetrahedralGeom* CreateTetrahedralGeometry(DataStructure& dataStructure, const std::string& geomName, const std::optional<DataObject::IdType>& parentId)
{
  auto* tetGeomPtr = TetrahedralGeom::Create(dataStructure, geomName, parentId);
  CreateVertexList(dataStructure, *tetGeomPtr);

  auto* tetsPtr = unit_test::CreateTestDataArray<MeshIndexType>(dataStructure, "SharedTetList", {1}, {4}, tetGeomPtr->getId());
  (*tetsPtr)[0] = 0;
  (*tetsPtr)[1] = 1;
  (*tetsPtr)[2] = 2;
  (*tetsPtr)[3] = 3;
  tetGeomPtr->setPolyhedraList(*tetsPtr);
  AttributeMatrix* cellMatrixPtr = AttributeMatrix::Create(dataStructure, "Polyhedron Data", ShapeType{1}, tetGeomPtr->getId());
  tetGeomPtr->setPolyhedraAttributeMatrix(*cellMatrixPtr);
  return tetGeomPtr;
}

/**
 * @brief Creates a valid HexahedralGeom for round-trip tests.
 * @param dataStructure Receives the geometry.
 * @param geomName Geometry name.
 * @param parentId Optional parent DataObject identifier.
 * @return The created geometry.
 */
HexahedralGeom* CreateHexahedralGeometry(DataStructure& dataStructure, const std::string& geomName, const std::optional<DataObject::IdType>& parentId)
{
  auto* hexGeomPtr = HexahedralGeom::Create(dataStructure, geomName, parentId);
  // One hexahedron requires eight vertices instead of the four-vertex helper fixture.
  auto* verticesPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "SharedVertexList", {8}, {3}, hexGeomPtr->getId());
  for(usize i = 0; i < verticesPtr->getSize(); i++)
  {
    (*verticesPtr)[i] = static_cast<float32>(i);
  }
  hexGeomPtr->setVertices(*verticesPtr);
  AttributeMatrix* vertexMatrixPtr = AttributeMatrix::Create(dataStructure, "Vertex Data", ShapeType{8}, hexGeomPtr->getId());
  hexGeomPtr->setVertexAttributeMatrix(*vertexMatrixPtr);

  auto* hexesPtr = unit_test::CreateTestDataArray<MeshIndexType>(dataStructure, "SharedHexList", {1}, {8}, hexGeomPtr->getId());
  for(usize i = 0; i < 8; i++)
  {
    (*hexesPtr)[i] = i;
  }
  hexGeomPtr->setPolyhedraList(*hexesPtr);
  AttributeMatrix* cellMatrixPtr = AttributeMatrix::Create(dataStructure, "Polyhedron Data", ShapeType{1}, hexGeomPtr->getId());
  hexGeomPtr->setPolyhedraAttributeMatrix(*cellMatrixPtr);
  return hexGeomPtr;
}

/**
 * @brief Creates a valid ImageGeom for round-trip tests.
 * @param dataStructure Receives the geometry.
 * @param geomName Geometry name.
 * @param parentId Optional parent DataObject identifier.
 * @return The created geometry.
 */
ImageGeom* CreateImageGeometry(DataStructure& dataStructure, const std::string& geomName, const std::optional<DataObject::IdType>& parentId)
{
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, geomName, parentId);
  imageGeomPtr->setDimensions(SizeVec3Type{2, 2, 2});
  REQUIRE(imageGeomPtr->setOrigin(FloatVec3Type{0.0F, 0.0F, 0.0F}).valid());
  REQUIRE(imageGeomPtr->setSpacing(FloatVec3Type{1.0F, 1.0F, 1.0F}).valid());
  AttributeMatrix* cellMatrixPtr = AttributeMatrix::Create(dataStructure, "Cell Data", ShapeType{2, 2, 2}, imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellMatrixPtr);
  return imageGeomPtr;
}

/**
 * @brief Creates a valid RectGridGeom for round-trip tests.
 * @param dataStructure Receives the geometry.
 * @param geomName Geometry name.
 * @param parentId Optional parent DataObject identifier.
 * @return The created geometry.
 */
RectGridGeom* CreateRectGridGeometry(DataStructure& dataStructure, const std::string& geomName, const std::optional<DataObject::IdType>& parentId)
{
  auto* rectGridGeomPtr = RectGridGeom::Create(dataStructure, geomName, parentId);
  rectGridGeomPtr->setDimensions(SizeVec3Type{2, 2, 2});

  auto* xBoundsPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "X Bounds", {3}, {1}, rectGridGeomPtr->getId());
  auto* yBoundsPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "Y Bounds", {3}, {1}, rectGridGeomPtr->getId());
  auto* zBoundsPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "Z Bounds", {3}, {1}, rectGridGeomPtr->getId());
  for(usize i = 0; i < 3; i++)
  {
    (*xBoundsPtr)[i] = static_cast<float32>(i);
    (*yBoundsPtr)[i] = static_cast<float32>(i);
    (*zBoundsPtr)[i] = static_cast<float32>(i);
  }
  {
    auto boundsResult = rectGridGeomPtr->setBounds(xBoundsPtr, yBoundsPtr, zBoundsPtr);
    REQUIRE(boundsResult.valid());
  }
  AttributeMatrix* cellMatrixPtr = AttributeMatrix::Create(dataStructure, "Cell Data", ShapeType{2, 2, 2}, rectGridGeomPtr->getId());
  rectGridGeomPtr->setCellData(*cellMatrixPtr);
  return rectGridGeomPtr;
}

/**
 * @struct GeometryTestCase
 * @brief Couples one named geometry builder with its concrete-type verifier.
 */
struct GeometryTestCase
{
  std::string type_name;
  std::function<void(DataStructure&, const std::string&, const std::optional<DataObject::IdType>&)> build;
  std::function<void(const DataStructure&, const DataPath&)> require_type;
};

/**
 * @brief Creates a type-erased geometry round-trip test case.
 * @tparam GeomType Specifies the expected concrete geometry type.
 * @param typeName Geometry type label and generated object name.
 * @param builder Creates the geometry at a selected parent.
 * @return A test case with build and concrete-type verification callables.
 */
template <typename GeomType>
GeometryTestCase MakeGeometryTestCase(std::string typeName, const std::function<GeomType*(DataStructure&, const std::string&, const std::optional<DataObject::IdType>&)>& builder)
{
  GeometryTestCase testCase;
  testCase.type_name = std::move(typeName);
  testCase.build = [builder](DataStructure& dataStructure, const std::string& name, const std::optional<DataObject::IdType>& parentId) { builder(dataStructure, name, parentId); };
  testCase.require_type = [](const DataStructure& dataStructure, const DataPath& path) { REQUIRE_NOTHROW(dataStructure.getDataRefAs<GeomType>(path)); };
  return testCase;
}

} // End Namespace

TEST_CASE("WriteDREAM3DFilter:Invalid Parameters", "[ReadDREAM3DFilter][WriteDREAM3DFilter]")
{
  unit_test::LoadPlugins();
  std::lock_guard<std::mutex> lock(MDataMutex);

  // Both sections only exercise preflight parameter guards, so no data is required.
  DataStructure dataStructure;
  Arguments args;
  WriteDREAM3DFilter filter;

  args.insertOrAssign(WriteDREAM3DFilter::k_ExportFilePath, std::make_any<FileSystemPathParameter::ValueType>(GetIODataPath()));
  args.insertOrAssign(WriteDREAM3DFilter::k_WriteXdmf, std::make_any<bool>(false));
  args.insertOrAssign(WriteDREAM3DFilter::k_UseCompression, std::make_any<bool>(false));
  args.insertOrAssign(WriteDREAM3DFilter::k_CompressionLevel, std::make_any<int32>(1));

  SECTION("Empty FilePath")
  {
    args.insertOrAssign(WriteDREAM3DFilter::k_ExportFilePath, std::make_any<FileSystemPathParameter::ValueType>(std::filesystem::path()));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  }

  SECTION("Bad Compression Level")
  {
    args.insertOrAssign(WriteDREAM3DFilter::k_UseCompression, std::make_any<bool>(true));
    args.insertOrAssign(WriteDREAM3DFilter::k_CompressionLevel, std::make_any<int32>(0));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteDREAM3DFilter: real HDF5 chunk-tail raw-read oracle", "[SimplnxCore][WriteDREAM3DFilter][.OocStoreContract]")
{
  unit_test::LoadPlugins();
  REQUIRE(Application::Instance()->getIOManager("HDF5-OOC") != nullptr);
  const bool compress = GENERATE(false, true);
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);
  constexpr usize k_ChunkTuples = 65536;
  DataStructure dataStructure;
  const DataPath valuesPath({"Values"});
  auto store = data_store_utilities::CreateDataStore<uint32>(dataStructure, valuesPath, {k_ChunkTuples + 1}, {4});
  auto* valuesPtr = UInt32ArrayType::Create(dataStructure, "Values", store);
  REQUIRE(valuesPtr != nullptr);
  std::vector<uint32> expected((k_ChunkTuples + 1) * 4);
  for(usize valueIdx = 0; valueIdx < expected.size(); valueIdx++)
  {
    expected[valueIdx] = static_cast<uint32>(valueIdx);
  }
  auto writeResult = store->copyFromBuffer(0, nonstd::span<const uint32>(expected.data(), expected.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  REQUIRE(store->getDataFormat() == "HDF5-OOC");
  REQUIRE(store->getRecoveryMetadata().at("OocChunkShape") == "65536");
  const auto outputFile = fs::path(unit_test::k_BinaryTestOutputDir.view()) / (compress ? "write_dream3d_ooc_tail_compressed.dream3d" : "write_dream3d_ooc_tail.dream3d");
  WriteDREAM3DFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(WriteDREAM3DFilter::k_ExportFilePath, std::make_any<fs::path>(outputFile));
  args.insertOrAssign(WriteDREAM3DFilter::k_WriteXdmf, std::make_any<bool>(false));
  args.insertOrAssign(WriteDREAM3DFilter::k_UseCompression, std::make_any<bool>(compress));
  args.insertOrAssign(WriteDREAM3DFilter::k_CompressionLevel, std::make_any<int32>(1));
  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(fs::exists(outputFile));
  auto file = hdf5::H5FileIO::ReadFile(outputFile);
  REQUIRE(file.isValid());
  auto group = file.openGroup("DataStructure");
  REQUIRE(group.isValid());
  auto dataset = group.openDataset("Values");
  REQUIRE(group.isDataset("Values"));
  const auto actual = dataset.readAsVector<uint32>();
  REQUIRE(actual == expected);
  const auto probe = unit_test::RequireValue(unit_test::ProbeHdf5Dataset(outputFile, "/DataStructure/Values"));
  REQUIRE(probe.has_deflate == compress);
}

TEST_CASE("WriteDREAM3DFilter:Valid Parameters", "[ReadDREAM3DFilter][WriteDREAM3DFilter]")
{
  unit_test::LoadPlugins();
  std::lock_guard<std::mutex> lock(MDataMutex);

  const fs::path exportFilePath = GetValidParamsFilePath();

  {
    DataStructure dataStructure = CreateTestDataStructure();
    Arguments args;
    WriteDREAM3DFilter filter;

    args.insertOrAssign(WriteDREAM3DFilter::k_ExportFilePath, std::make_any<FileSystemPathParameter::ValueType>(exportFilePath));
    args.insertOrAssign(WriteDREAM3DFilter::k_WriteXdmf, std::make_any<bool>(false));
    args.insertOrAssign(WriteDREAM3DFilter::k_UseCompression, std::make_any<bool>(false));
    args.insertOrAssign(WriteDREAM3DFilter::k_CompressionLevel, std::make_any<int32>(1));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  }

  // Check that the output file exists
  REQUIRE(fs::exists(exportFilePath));

  // Check that the file can be read back in and that the imported DataStructure matches expected values.
  {
    auto fileReader = hdf5::H5FileIO::ReadFile(exportFilePath);
    auto fileResult = dream3d::ReadFile(fileReader);
    SIMPLNX_RESULT_REQUIRE_VALID(fileResult);

    auto [pipeline, dataStructureRead] = fileResult.value();

    CheckTestDataStructure(dataStructureRead);
    unit_test::CheckArraysInheritTupleDims(dataStructureRead);
  }
}

namespace
{
void CheckXdmfFile(const fs::path& dream3dPath)
{
  auto filepath = GetXdmfPath(dream3dPath);
  REQUIRE(fs::exists(filepath));

  // Every heavy-data reference in the sidecar must point into the .dream3d file that was
  // written; a reference built from any other token (e.g. a geometry name) cannot be
  // resolved by ParaView/VisIt.
  const std::string expectedPrefix = dream3dPath.filename().string() + ":/DataStructure/";
  std::ifstream xdmfFile(filepath);
  REQUIRE(xdmfFile.good());
  usize referenceCount = 0;
  std::string line;
  while(std::getline(xdmfFile, line))
  {
    const usize refPos = line.find(":/DataStructure/");
    if(refPos == std::string::npos)
    {
      continue;
    }
    referenceCount++;
    const usize start = line.find_first_not_of(" \t");
    REQUIRE(line.compare(start, expectedPrefix.size(), expectedPrefix) == 0);
  }
  REQUIRE(referenceCount > 0);
}
} // namespace

TEST_CASE("SimplnxCore::WriteDREAM3DFilter: failed TupleDims write preserves the destination", "[SimplnxCore][WriteDREAM3DFilter][HDF5]")
{
  Application::GetOrCreateInstance();
  const auto path = fs::path(unit_test::k_BinaryTestOutputDir.view()) / ("tuple_dims_" + Uuid::GenerateV4().str() + ".dream3d");
  const auto cleanup = MakeScopeGuard([&path]() noexcept {
    std::error_code error;
    fs::remove(path, error);
  });
  const auto readBytes = [&path] {
    std::ifstream input(path, std::ios::binary);
    REQUIRE(input.good());
    return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
  };

  Arguments args;
  args.insertOrAssign(WriteDREAM3DFilter::k_ExportFilePath, path);
  args.insertOrAssign(WriteDREAM3DFilter::k_WriteXdmf, false);
  const WriteDREAM3DFilter filter;
  DataStructure original;
  REQUIRE(AttributeMatrix::Create(original, "AM", {1, 1, 1}) != nullptr);
  const auto saved = filter.execute(original, args).result;
  SIMPLNX_RESULT_REQUIRE_VALID(saved);
  const auto before = readBytes();
  const auto initial = dream3d::ReadFile(path);
  SIMPLNX_RESULT_REQUIRE_VALID(initial);

  // One tuple, but the shape alone exceeds the compact HDF5 attribute size limit.
  DataStructure replacement;
  REQUIRE(AttributeMatrix::Create(replacement, "AM", ShapeType(16384, 1)) != nullptr);
  const auto failed = filter.execute(replacement, args).result;
  SIMPLNX_RESULT_REQUIRE_INVALID(failed);
  REQUIRE_FALSE(failed.errors().empty());
  CHECK(failed.errors().front().code == -20634);
  CHECK_THAT(failed.errors().front().message, Catch::Matchers::Contains("TupleDims"));
  CHECK((readBytes() == before));
  const auto reopened = dream3d::ReadFile(path);
  SIMPLNX_RESULT_REQUIRE_VALID(reopened);
  const auto* matrixPtr = reopened.value().second.getDataAs<AttributeMatrix>(DataPath({"AM"}));
  REQUIRE(matrixPtr != nullptr);
  CHECK(matrixPtr->getShape() == ShapeType{1, 1, 1});
}

TEST_CASE("SimplnxCore::WriteDREAM3DFilter: Reports a blocked XDMF replacement", "[SimplnxCore][WriteDREAM3DFilter]")
{
  const auto directory = fs::path(unit_test::k_BinaryTestOutputDir.view()) / ("write_dream3d_" + Uuid::GenerateV4().str());
  const auto destination = directory / "output.dream3d";
  const auto blockedSidecar = GetXdmfPath(destination);
  const auto cleanup = MakeScopeGuard([&directory]() noexcept {
    std::error_code error;
    fs::remove_all(directory, error);
  });
  REQUIRE(fs::create_directories(blockedSidecar));

  DataStructure dataStructure = CreateTestDataStructure();
  Arguments args;
  args.insertOrAssign(WriteDREAM3DFilter::k_ExportFilePath, destination);
  args.insertOrAssign(WriteDREAM3DFilter::k_WriteXdmf, true);
  const WriteDREAM3DFilter filter;
  const auto result = filter.execute(dataStructure, args).result;
  SIMPLNX_RESULT_REQUIRE_INVALID(result); // NOLINT(cppcoreguidelines-avoid-do-while) Project Result assertion macro.
  REQUIRE((result.errors().size() == 1));
  CHECK((result.errors().front().code == -78500));
  CHECK_THAT(result.errors().front().message, Catch::Matchers::StartsWith(fmt::format("The .dream3d file '{}' was saved. Its .xdmf file '{}' could not be saved. "
                                                                                      "An existing .xdmf file at that path may not match the new .dream3d file. "
                                                                                      "The .xdmf file or the output folder may be read-only, or you may not have permission to replace the file. "
                                                                                      "Fix any read-only settings or permissions and save again. Operating system error: ",
                                                                                      destination, blockedSidecar)));
  CHECK(fs::is_regular_file(destination));
  CHECK(fs::is_directory(blockedSidecar));
}

TEST_CASE("WriteDREAM3D:Pipeline / WriteXdmf combinations", "[ReadDREAM3DFilter][WriteDREAM3DFilter]")
{
  unit_test::LoadPlugins();
  std::lock_guard<std::mutex> lock(MDataMutex);

  bool writeXdmf = GENERATE(true, false);
  Pipeline exportPipeline = GENERATE(CreateExportPipeline(), Pipeline());

  const fs::path exportFilePath = GetPipelineComboFilePath();
  DataStructure dataStructure = CreateTestDataStructure();
  auto writeResult = dream3d::WriteFile(exportFilePath, dataStructure, exportPipeline, writeXdmf);
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);

  if(writeXdmf)
  {
    CheckXdmfFile(exportFilePath);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("WriteDREAM3D:FileData Overload", "[ReadDREAM3DFilter][WriteDREAM3DFilter]")
{
  unit_test::LoadPlugins();
  std::lock_guard<std::mutex> lock(MDataMutex);

  const fs::path exportFilePath = GetFileDataFilePath();

  // Write through the exported FileData overload so its pipeline/DataStructure ordering stays covered.
  {
    auto fileWriter = hdf5::H5FileIO::WriteFile(exportFilePath);
    REQUIRE(fileWriter.isValid());
    auto writeResult = dream3d::WriteFile(fileWriter, CreateFileData());
    SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  }

  auto fileReader = hdf5::H5FileIO::ReadFile(exportFilePath);
  auto fileResult = dream3d::ReadFile(fileReader);
  SIMPLNX_RESULT_REQUIRE_VALID(fileResult);

  auto [pipeline, dataStructure] = fileResult.value();
  REQUIRE(pipeline.size() == CreateExportPipeline().size());
  CheckTestDataStructure(dataStructure);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("WriteDREAM3D:Invalid File", "[ReadDREAM3DFilter][WriteDREAM3DFilter]")
{
  unit_test::LoadPlugins();
  std::lock_guard<std::mutex> lock(MDataMutex);

  bool writeXdmf = GENERATE(true, false);
  Pipeline exportPipeline = GENERATE(CreateExportPipeline(), Pipeline());

  // The write fails before any file (or .xdmf sidecar) can be produced; there is no
  // target path whose sidecar could be checked.
  DataStructure dataStructure = CreateTestDataStructure();
  auto writeResult = dream3d::WriteFile(fs::path(), dataStructure, exportPipeline, writeXdmf);
  SIMPLNX_RESULT_REQUIRE_INVALID(writeResult);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("WriteDREAM3DFilter:Unwritable DataObject Type", "[ReadDREAM3DFilter][WriteDREAM3DFilter]")
{
  unit_test::LoadPlugins();
  std::lock_guard<std::mutex> lock(MDataMutex);

  // The subject of this test is the write-failure contract, not GridMontage: when
  // DREAM3D::WriteFile returns invalid, the AtomicFile must never be committed, so the write
  // fails *and* leaves no file behind at the destination path.
  //
  // GridMontage is merely a convenient way to reach that path. Its GridMontageIO class is never
  // registered by HDF5::DataIOManager::addCoreFactories(), so DataStructureWriter cannot resolve
  // a factory for it and fails with error -5. That is current behavior only: montage support in
  // SIMPLNX is an open design question, and this test deliberately makes no claim about how
  // montages ought to behave. If montages later become writable, re-point this test at another
  // unwritable type rather than deleting it -- the write-failure contract still needs coverage.
  const fs::path exportFilePath = GetUnwritableTypeFilePath();
  std::error_code removeError;
  fs::remove(exportFilePath, removeError);
  REQUIRE_FALSE(fs::exists(exportFilePath));

  DataStructure dataStructure;
  REQUIRE(GridMontage::Create(dataStructure, data_names::k_GridMontageName) != nullptr);

  Arguments args;
  WriteDREAM3DFilter filter;
  args.insertOrAssign(WriteDREAM3DFilter::k_ExportFilePath, std::make_any<FileSystemPathParameter::ValueType>(exportFilePath));
  args.insertOrAssign(WriteDREAM3DFilter::k_WriteXdmf, std::make_any<bool>(false));
  args.insertOrAssign(WriteDREAM3DFilter::k_UseCompression, std::make_any<bool>(false));
  args.insertOrAssign(WriteDREAM3DFilter::k_CompressionLevel, std::make_any<int32>(1));

  // Preflight does not inspect DataObject types, so it must still succeed.
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE(executeResult.result.errors().size() == 1);
  REQUIRE(executeResult.result.errors()[0].code == -5);

  // The AtomicFile must not have been committed.
  REQUIRE_FALSE(fs::exists(exportFilePath));

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("DREAM3DFileTest:DREAM3D File IO Test", "[WriteDREAM3DFilter]")
{
  unit_test::LoadPlugins();

  std::lock_guard<std::mutex> lock(MDataMutex);

  bool writeXdmf = GENERATE(true, false);
  // Write .dream3d file
  {
    auto writeResult = dream3d::WriteFile(GetIODataPath(), CreateTestDataStructure(), CreateExportPipeline(), writeXdmf);
    SIMPLNX_RESULT_REQUIRE_VALID(writeResult);

    if(writeXdmf)
    {
      CheckXdmfFile(GetIODataPath());
    }
  }

  // Read the same file and validate both stored sections.
  {
    auto fileReader = hdf5::H5FileIO::ReadFile(GetIODataPath());
    auto pipelineResult = dream3d::ImportPipelineFromFile(fileReader);
    SIMPLNX_RESULT_REQUIRE_VALID(pipelineResult);
    auto pipeline = std::move(pipelineResult.value());

    auto dsResult = dream3d::LoadDataStructure(GetIODataPath());
    SIMPLNX_RESULT_REQUIRE_VALID(dsResult);
    DataStructure dataStructure = std::move(dsResult.value());

    CheckTestDataStructure(dataStructure);

    // Test reading the DataStructure
    REQUIRE(dataStructure.getData(DataPath({data_names::k_Group1Name})) != nullptr);
    REQUIRE(dataStructure.getData(DataPath({data_names::k_Group1Name, data_names::k_Group2Name})) != nullptr);
    REQUIRE(dataStructure.getData(DataPath({data_names::k_Group1Name, data_names::k_Group2Name, data_names::k_Group3Name})) != nullptr);
    auto* attMatrixPtr = dataStructure.getDataAs<AttributeMatrix>(DataPath({data_names::k_Group1Name, data_names::k_AttributeMatrixName}));
    REQUIRE(attMatrixPtr != nullptr);
    REQUIRE(attMatrixPtr->getShape() == ShapeType{10});
    REQUIRE(dataStructure.getData(DataPath({data_names::k_Group1Name, data_names::k_AttributeMatrixName, data_names::k_Array2Name})) != nullptr);

    // The pipeline must retain its filters and arguments.
    REQUIRE(pipeline.size() == 3);
    REQUIRE(pipeline[0]->getName() == data_names::k_CreateDataFilterName.str());
    REQUIRE(pipeline[2]->getName() == data_names::k_ExportD3DFilterName.str());

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("DREAM3DFileTest::StringArray", "[ReadDREAM3DFilter][WriteDREAM3DFilter]")
{
  Application::GetOrCreateInstance();

  fs::path path = GetDataDir() / "StringArray.dream3d";

  DataStructure exportDataStructure;

  DataPath stringArrayPath({"StringArray"});

  std::vector<std::string> values = {"foo", "bar", "baz"};

  REQUIRE(StringArray::CreateWithValues(exportDataStructure, stringArrayPath.getTargetName(), ShapeType{3}, values) != nullptr);

  WriteDREAM3DFilter writeDream3dFilter;
  Arguments writeArgs;
  writeArgs.insertOrAssign(WriteDREAM3DFilter::k_ExportFilePath, path);
  writeArgs.insertOrAssign(WriteDREAM3DFilter::k_WriteXdmf, false);
  Result<> writeResult = writeDream3dFilter.execute(exportDataStructure, writeArgs).result;
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);

  DataStructure importDataStructure;

  ReadDREAM3DFilter readDream3dFilter;
  Arguments readArgs;
  Dream3dImportParameter::ImportData importData(path);
  readArgs.insertOrAssign(ReadDREAM3DFilter::k_ImportFileData, importData);
  Result<> readResult = readDream3dFilter.execute(importDataStructure, readArgs).result;
  SIMPLNX_RESULT_REQUIRE_VALID(readResult);

  const StringArray* stringArrayPtr = importDataStructure.getDataAs<StringArray>(stringArrayPath);
  REQUIRE(stringArrayPtr != nullptr);
  REQUIRE(std::ranges::equal(*stringArrayPtr, values));
}

TEST_CASE("DREAM3DFileTest:Import/Export DREAM3D Filter Test", "[ReadDREAM3DFilter][WriteDREAM3DFilter]")
{
  unit_test::LoadPlugins();

  std::lock_guard<std::mutex> lock(MDataMutex);

  auto exportPipeline = CreateExportPipeline();
  REQUIRE(exportPipeline.execute());

  {
    auto importPipeline = CreateImportPipeline();
    REQUIRE(importPipeline.execute());
    auto importDataStructure = importPipeline[0]->getDataStructure();
    REQUIRE(importDataStructure.getData(DataPath({data_names::k_Group1Name})) != nullptr);
    auto* dataArrayPtr = importDataStructure.getDataAs<DataArray<int8>>(DataPath({data_names::k_ArrayName}));
    REQUIRE(dataArrayPtr != nullptr);
    REQUIRE(dataArrayPtr->getIDataStoreAs<AbstractDataStore<int8>>() != nullptr);

    unit_test::CheckArraysInheritTupleDims(importDataStructure);
  }
  {
    auto importPipeline = CreateImportPipeline();
    REQUIRE(importPipeline.preflight());
    auto importDataStructure = importPipeline[0]->getPreflightStructure();
    REQUIRE(importDataStructure.getData(DataPath({data_names::k_Group1Name})) != nullptr);
    auto* dataArrayPtr = importDataStructure.getDataAs<DataArray<int8>>(DataPath({data_names::k_ArrayName}));
    REQUIRE(dataArrayPtr != nullptr);
    REQUIRE(dataArrayPtr->template getIDataStoreAs<EmptyDataStore<int8>>() != nullptr);

    unit_test::CheckArraysInheritTupleDims(importDataStructure);
  }
}

TEST_CASE("DREAM3DFileTest: Preflight imports geometry connectivity as metadata-only stores", "[ReadDREAM3DFilter][WriteDREAM3DFilter]")
{
  unit_test::LoadPlugins();

  // geoms.dream3d contains each node-connectivity type and RectGrid bounds.
  // Metadata-only preflight must import these arrays without reading their values.
  // Each empty store must still provide its array shape and value type.
  const fs::path inputFilePath = fs::path(unit_test::k_SimplnxTestDataSourceDir.view()) / "geoms.dream3d";

  // Each case contains a connectivity-array path and its expected tuple count.
  const std::vector<std::pair<DataPath, usize>> connectivityPaths = {
      {DataPath({"EdgeGeometry", "Verts"}), 10},       {DataPath({"EdgeGeometry", "Edges"}), 5},       {DataPath({"TriangleGeometry", "Verts"}), 10}, {DataPath({"TriangleGeometry", "Triangles"}), 4},
      {DataPath({"QuadGeometry", "Quads"}), 2},        {DataPath({"TetrahedralGeometry", "Tets"}), 1}, {DataPath({"HexahedralGeometry", "Hexs"}), 3}, {DataPath({"RectGridGeometry", "XBounds"}), 10},
      {DataPath({"RectGridGeometry", "YBounds"}), 10}, {DataPath({"RectGridGeometry", "ZBounds"}), 10}};

  const auto isEmptyStore = [](const IDataStore* store) { return store != nullptr && store->getStoreType() == IDataStore::StoreType::Empty; };

  // With useEmptyDataStores enabled, connectivity must remain metadata-only.
  {
    auto readResult = dream3d::ImportDataStructureFromFile(inputFilePath, /*preflight=*/true);
    SIMPLNX_RESULT_REQUIRE_VALID(readResult);
    const DataStructure preflightStructure = std::move(readResult.value());

    for(const auto& [dataPath, numTuples] : connectivityPaths)
    {
      DYNAMIC_SECTION("Preflight: " << dataPath.toString())
      {
        const auto* dataArrayPtr = preflightStructure.getDataAs<IDataArray>(dataPath);
        REQUIRE(dataArrayPtr != nullptr);
        REQUIRE(isEmptyStore(dataArrayPtr->getIDataStore()));

        // Preflight requires shape metadata but does not require stored values.
        REQUIRE(dataArrayPtr->getNumberOfTuples() == numTuples);
      }
    }
  }

  // With useEmptyDataStores disabled, each connectivity array must load its values.
  {
    auto readResult = dream3d::ImportDataStructureFromFile(inputFilePath, /*preflight=*/false);
    SIMPLNX_RESULT_REQUIRE_VALID(readResult);
    const DataStructure executedStructure = std::move(readResult.value());

    for(const auto& [dataPath, numTuples] : connectivityPaths)
    {
      DYNAMIC_SECTION("Execute: " << dataPath.toString())
      {
        const auto* dataArrayPtr = executedStructure.getDataAs<IDataArray>(dataPath);
        REQUIRE(dataArrayPtr != nullptr);
        REQUIRE_FALSE(isEmptyStore(dataArrayPtr->getIDataStore()));
        REQUIRE(dataArrayPtr->getNumberOfTuples() == numTuples);
      }
    }
  }

  // The path overload must preserve useEmptyDataStores when it delegates to H5FileIO.
  // Thus, connectivity from this overload must also remain metadata-only.
  {
    auto readResult = hdf5::DataStructureReader::ReadFile(inputFilePath, /*useEmptyDataStores=*/true);
    SIMPLNX_RESULT_REQUIRE_VALID(readResult);
    const DataStructure preflightStructure = std::move(readResult.value());

    for(const auto& [dataPath, numTuples] : connectivityPaths)
    {
      DYNAMIC_SECTION("DataStructureReader::ReadFile: " << dataPath.toString())
      {
        const auto* dataArrayPtr = preflightStructure.getDataAs<IDataArray>(dataPath);
        REQUIRE(dataArrayPtr != nullptr);
        REQUIRE(isEmptyStore(dataArrayPtr->getIDataStore()));
      }
    }
  }
}

TEST_CASE("DREAM3DFileTest:Import/Export Multi-DREAM3D Filter Test", "[ReadDREAM3DFilter][WriteDREAM3DFilter]")
{
  unit_test::LoadPlugins();

  std::lock_guard<std::mutex> lock(MDataMutex);

  CreateMultiExportFiles();

  auto importPipeline = CreateMultiImportPipeline();
  REQUIRE(importPipeline.execute());
  auto importDataStructure = importPipeline[1]->getDataStructure();
  auto size = importDataStructure.getSize();
  REQUIRE(size == 2);
  REQUIRE(importDataStructure.getData(DataPath({data_names::k_Group1Name})) != nullptr);
  REQUIRE(importDataStructure.getData(DataPath({data_names::k_Group2Name})) != nullptr);

  unit_test::CheckArraysInheritTupleDims(importDataStructure);
}

TEST_CASE("DREAM3DFileTest: Existing Data Objects Test", "[ReadDREAM3DFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure;
  {
    CreateImageGeometryFilter filter;
    Arguments args;
    args.insert(CreateImageGeometryFilter::k_GeometryDataPath_Key, std::make_any<DataPath>(DataPath({"New Geometry"})));
    args.insert(CreateImageGeometryFilter::k_CellDataName_Key, std::make_any<std::string>("Cell Data"));
    args.insert(CreateImageGeometryFilter::k_Dimensions_Key, std::make_any<std::vector<uint64_t>>(std::vector<uint64_t>{480, 640, 1}));
    args.insert(CreateImageGeometryFilter::k_Origin_Key, std::make_any<std::vector<float32>>(std::vector<float32>{0, 0, 0}));
    args.insert(CreateImageGeometryFilter::k_Spacing_Key, std::make_any<std::vector<float32>>(std::vector<float32>{0.5, 0.5, 0.12}));
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  {
    CreateDataArrayFilter filter;
    Arguments args;
    args.insert(CreateDataArrayFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::float32));
    args.insert(CreateDataArrayFilter::k_NumComps_Key, std::make_any<uint64>(1));
    args.insert(CreateDataArrayFilter::k_DataPath_Key, std::make_any<DataPath>(DataPath({"New Geometry", "Cell Data", "Array 1"})));
    args.insert(CreateDataArrayFilter::k_InitializationValue_Key, std::make_any<std::string>("0"));
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  {
    CreateDataArrayFilter filter;
    Arguments args;
    args.insert(CreateDataArrayFilter::k_NumericType_Key, std::make_any<NumericType>(NumericType::float32));
    args.insert(CreateDataArrayFilter::k_NumComps_Key, std::make_any<uint64>(1));
    args.insert(CreateDataArrayFilter::k_DataPath_Key, std::make_any<DataPath>(DataPath({"New Geometry", "Cell Data", "Array 2"})));
    args.insert(CreateDataArrayFilter::k_InitializationValue_Key, std::make_any<std::string>("0"));
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  {
    const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "Small_IN100_dream3d_v3.tar.gz", "Small_IN100.dream3d");

    ReadDREAM3DFilter filter;
    Arguments args;
    Dream3dImportParameter::ImportData importData(fs::path(fmt::format("{}/Small_IN100.dream3d", unit_test::k_TestFilesDir)));
    args.insert(ReadDREAM3DFilter::k_ImportFileData, importData);
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure, small_in100::k_TupleCheckIgnoredPaths);
}

TEST_CASE("DREAM3DFileTest: Path Import Policy Tests", "[ReadDREAM3DFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "Small_IN100_dream3d_v3.tar.gz", "Small_IN100.dream3d");
  auto filePath = fs::path(fmt::format("{}/Small_IN100.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure;
  ReadDREAM3DFilter filter;
  Arguments args;

  SECTION("All")
  {
    Dream3dImportParameter::ImportData importData(filePath);
    args.insert(ReadDREAM3DFilter::k_ImportFileData, importData);
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    std::vector<std::string> baseDCNames = {"DataContainer", "SmallerDataContainer"};
    std::vector<std::string> nlAndStringArrayDCs = {"MirroredXDataContainer",      "MirroredYDataContainer", "MirroredZDataContainer", "MirroredXInconsistentArrays", "MirroredYInconsistentArrays",
                                                    "MirroredZInconsistentArrays", "XInconsistentArrays",    "YInconsistentArrays",    "ZInconsistentArrays"};
    std::vector<std::string> fooArrayDCs = {"MirroredXInconsistentArrays", "MirroredYInconsistentArrays", "MirroredZInconsistentArrays",
                                            "XInconsistentArrays",         "YInconsistentArrays",         "ZInconsistentArrays"};
    std::vector<std::string> dcNames;
    dcNames.reserve(baseDCNames.size() + nlAndStringArrayDCs.size() + fooArrayDCs.size());
    dcNames.insert(dcNames.end(), baseDCNames.begin(), baseDCNames.end());
    dcNames.insert(dcNames.end(), nlAndStringArrayDCs.begin(), nlAndStringArrayDCs.end());
    dcNames.insert(dcNames.end(), fooArrayDCs.begin(), fooArrayDCs.end());

    for(const auto& dcName : dcNames)
    {
      REQUIRE(dataStructure.containsData(DataPath({dcName})));
      REQUIRE(dataStructure.containsData(DataPath({dcName, "CellData"})));
      REQUIRE(dataStructure.containsData(DataPath({dcName, "CellData", "Confidence Index"})));
      REQUIRE(dataStructure.containsData(DataPath({dcName, "CellData", "EulerAngles"})));
      REQUIRE(dataStructure.containsData(DataPath({dcName, "CellData", "Fit"})));
      REQUIRE(dataStructure.containsData(DataPath({dcName, "CellData", "Image Quality"})));
      REQUIRE(dataStructure.containsData(DataPath({dcName, "CellData", "Phases"})));
      REQUIRE(dataStructure.containsData(DataPath({dcName, "CellData", "SEM Signal"})));
    }

    for(const auto& dcName : baseDCNames)
    {
      REQUIRE(dataStructure.containsData(DataPath({dcName, "CellEnsembleData"})));
      REQUIRE(dataStructure.containsData(DataPath({dcName, "CellEnsembleData", "CrystalStructures"})));
      REQUIRE(dataStructure.containsData(DataPath({dcName, "CellEnsembleData", "LatticeConstants"})));
      REQUIRE(dataStructure.containsData(DataPath({dcName, "CellEnsembleData", "MaterialName"})));
    }

    for(const auto& dcName : nlAndStringArrayDCs)
    {
      REQUIRE(dataStructure.containsData(DataPath({dcName, "CellData", "NeighborList"})));
      REQUIRE(dataStructure.containsData(DataPath({dcName, "CellData", "StringArray"})));
    }

    for(const auto& dcName : fooArrayDCs)
    {
      REQUIRE(dataStructure.containsData(DataPath({dcName, "CellData", "Foo"})));
    }
  }
  SECTION("Include List - Leaf Node")
  {
    Dream3dImportParameter::ImportData importData(filePath, Dream3dImportParameter::PathImportPolicy::IncludeList, {DataPath({"DataContainer", "CellData", "Confidence Index"})});
    args.insert(ReadDREAM3DFilter::k_ImportFileData, importData);
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    REQUIRE(dataStructure.containsData(DataPath({"DataContainer"})));
    REQUIRE(dataStructure.containsData(DataPath({"DataContainer", "CellData"})));
    REQUIRE(dataStructure.containsData(DataPath({"DataContainer", "CellData", "Confidence Index"})));
    REQUIRE(!dataStructure.containsData(DataPath({"DataContainer", "CellEnsembleData"})));
  }
  SECTION("Include List - Parent Node")
  {
    Dream3dImportParameter::ImportData importData(filePath, Dream3dImportParameter::PathImportPolicy::IncludeList, {DataPath({"DataContainer", "CellData"})});
    args.insert(ReadDREAM3DFilter::k_ImportFileData, importData);
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    REQUIRE(dataStructure.containsData(DataPath({"DataContainer"})));
    REQUIRE(dataStructure.containsData(DataPath({"DataContainer", "CellData"})));
    REQUIRE(dataStructure.containsData(DataPath({"DataContainer", "CellData", "Confidence Index"})));
    REQUIRE(!dataStructure.containsData(DataPath({"DataContainer", "CellEnsembleData"})));
  }
  SECTION("Exclude List - Parent Node")
  {
    Dream3dImportParameter::ImportData importData(filePath, Dream3dImportParameter::PathImportPolicy::ExcludeList, {DataPath({"DataContainer", "CellData"})});
    args.insert(ReadDREAM3DFilter::k_ImportFileData, importData);
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    REQUIRE(!dataStructure.containsData(DataPath({"DataContainer", "CellData"})));
    REQUIRE(dataStructure.containsData(DataPath({"DataContainer", "CellEnsembleData"})));
    REQUIRE(dataStructure.containsData(DataPath({"DataContainer", "CellEnsembleData", "CrystalStructures"})));
  }

  SECTION("Exclude List - Leaf Node")
  {
    Dream3dImportParameter::ImportData importData(filePath, Dream3dImportParameter::PathImportPolicy::ExcludeList, {DataPath({"DataContainer", "CellData", "Confidence Index"})});
    args.insert(ReadDREAM3DFilter::k_ImportFileData, importData);
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    REQUIRE(dataStructure.containsData(DataPath({"DataContainer", "CellData"})));
    REQUIRE(!dataStructure.containsData(DataPath({"DataContainer", "CellData", "Confidence Index"})));
    REQUIRE(dataStructure.containsData(DataPath({"DataContainer", "CellData", "Fit"})));
    REQUIRE(dataStructure.containsData(DataPath({"DataContainer", "CellEnsembleData"})));
    REQUIRE(dataStructure.containsData(DataPath({"DataContainer", "CellEnsembleData", "CrystalStructures"})));
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure, small_in100::k_TupleCheckIgnoredPaths);
}

TEST_CASE("SimplnxCore::ReadDREAM3DFilter: Include List warns for missing paths", "[SimplnxCore][ReadDREAM3DFilter]")
{
  Application::GetOrCreateInstance()->loadPlugins(unit_test::k_BuildDir.view(), true);

  DataStructure writtenData;
  auto* groupPtr = DataGroup::Create(writtenData, "Group");
  REQUIRE(groupPtr != nullptr);
  auto store = std::make_shared<DataStore<int32>>(ShapeType{1}, ShapeType{1}, 42);
  REQUIRE(Int32ArrayType::Create(writtenData, "Values", store, groupPtr->getId()) != nullptr);
  const fs::path filePath = GetTestFilePath("read_dream3d_missing_include_paths.dream3d");
  fs::remove(filePath);
  auto writeResult = dream3d::WriteFile(filePath, writtenData, Pipeline{}, false);
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);

  const DataPath validPath({"Group", "Values"});
  std::vector<DataPath> selectedPaths;
  std::vector<DataPath> missingPaths;
  SECTION("Missing leaf with existing ancestor")
  {
    missingPaths = {DataPath({"Group", "Missing"})};
    selectedPaths = missingPaths;
  }
  SECTION("Mixed valid and missing paths")
  {
    missingPaths = {DataPath({"Group", "Missing"}), DataPath({"Absent"})};
    selectedPaths = {validPath, missingPaths[0], missingPaths[1]};
  }
  SECTION("Existing path")
  {
    selectedPaths = {validPath};
  }

  // Oracle: the file contains exactly Group and Group/Values (one scalar, 42).
  // Group/Missing and Absent do not exist: each must produce a warning naming that path.
  // Selecting Group/Values alone must produce no warning and must import the scalar unchanged.
  DataStructure dataStructure;
  ReadDREAM3DFilter filter;
  Arguments args;
  Dream3dImportParameter::ImportData importData(filePath, Dream3dImportParameter::PathImportPolicy::IncludeList, selectedPaths);
  args.insert(ReadDREAM3DFilter::k_ImportFileData, importData);
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  CHECK(preflightResult.output_actions.warnings().size() == missingPaths.size());
  for(const auto& missingPath : missingPaths)
  {
    bool foundWarning = false;
    for(const auto& warning : preflightResult.output_actions.warnings())
    {
      foundWarning = foundWarning || warning.message.find(missingPath.toString()) != std::string::npos;
    }
    CHECK(foundWarning);
  }

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  REQUIRE(dataStructure.containsData(DataPath({"Group"})));
  for(const auto& missingPath : missingPaths)
  {
    REQUIRE_FALSE(dataStructure.containsData(missingPath));
  }
  if(selectedPaths.front() == validPath)
  {
    const auto* valuesPtr = dataStructure.getDataAs<Int32ArrayType>(validPath);
    REQUIRE(valuesPtr != nullptr);
    REQUIRE((*valuesPtr)[0] == 42);
  }
  else
  {
    REQUIRE(dataStructure.getAllDataPaths().size() == 1);
  }
  fs::remove(filePath);
}

TEST_CASE("SimplnxCore::ReadDREAM3DFilter: SIMPL Backwards Compatibility", "[SimplnxCore][ReadDREAM3DFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ReadDREAM3DFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ReadDREAM3DFilter>::uuid);
  const auto importData = args.value<Dream3dImportParameter::ValueType>(ReadDREAM3DFilter::k_ImportFileData);
  CHECK(importData.file_path == fs::path("/test/path/file.dream3d"));
  CHECK(importData.import_policy == Dream3dImportParameter::PathImportPolicy::LegacySelection);
  CHECK(importData.data_paths == std::vector<DataPath>{DataPath({"Scan"}), DataPath({"Scan", "Faces"}), DataPath({"Scan", "Faces", "Confidence"}), DataPath({"Scan", "Faces", "RetiredArray"}),
                                                       DataPath({"Scan", "EmptySelection"}), DataPath({"GeometryOnly"})});
  CHECK(importData.legacy_excluded_containers == std::vector<std::string>{"IgnoredContainer"});
}

TEST_CASE("SimplnxCore::ReadDREAM3DFilter: empty SIMPL proxy reads all containers", "[SimplnxCore][ReadDREAM3DFilter][BackwardsCompatibility]")
{
  const nlohmann::json proxy = {{"Data Containers", nlohmann::json::array()}};
  const auto converted = ReadDREAM3DFilter::FromSIMPLJson({{"InputFile", "scan.dream3d"}, {"InputFileDataContainerArrayProxy", proxy}});
  SIMPLNX_RESULT_REQUIRE_VALID(converted);
  const auto& import = converted.value().valueRef<Dream3dImportParameter::ImportData>(ReadDREAM3DFilter::k_ImportFileData);
  CHECK(import.import_policy == Dream3dImportParameter::PathImportPolicy::All);
  CHECK(import.data_paths.empty());
  CHECK(import.legacy_excluded_containers.empty());
}

TEST_CASE("SimplnxCore::ReadDREAM3DFilter: reads native import parameter versions 1 and 2", "[SimplnxCore][ReadDREAM3DFilter][BackwardsCompatibility]")
{
  using PolicyType = Dream3dImportParameter::PathImportPolicy;
  uint64 version = 1;
  PolicyType expected = PolicyType::All;
  std::vector<DataPath> expectedPaths;
  nlohmann::json value = {{"file_path", "scan.dream3d"}, {"data_paths", nlohmann::json::array()}};

  SECTION("Version 1 with no selected paths reads all data")
  {
    value["data_paths"] = nullptr;
  }
  SECTION("Version 1 with selected paths includes each subtree")
  {
    value["data_paths"] = {"Scan/Faces"};
    expected = PolicyType::IncludeList;
    expectedPaths = {DataPath({"Scan", "Faces"})};
  }
  SECTION("Version 2 preserves the explicit policy")
  {
    version = 2;
    expected = GENERATE(PolicyType::All, PolicyType::IncludeList, PolicyType::ExcludeList);
    value["path_import_policy"] = static_cast<uint8>(expected);
    value["data_paths"] = {"Scan/Faces"};
    expectedPaths = {DataPath({"Scan", "Faces"})};
  }

  const nlohmann::json encoded = {{"import_data_object", {{"version", version}, {"value", value}}}};
  const auto decoded = ReadDREAM3DFilter{}.fromJson(encoded);
  SIMPLNX_RESULT_REQUIRE_VALID(decoded);
  const auto& import = decoded.value().valueRef<Dream3dImportParameter::ImportData>(ReadDREAM3DFilter::k_ImportFileData);
  CHECK(import.file_path == fs::path("scan.dream3d"));
  CHECK(import.import_policy == expected);
  CHECK(import.data_paths == expectedPaths);
  CHECK(import.legacy_excluded_containers.empty());
}

namespace
{
template <typename T>
void WriteSelectionArray(hdf5::H5GroupIO& parent, const std::string& name, usize tuples, usize components, const std::vector<T>& values)
{
  auto dataset = parent.createDataset(name);
  const auto payload = dataset.writeSpan<T>({tuples, components}, nonstd::span<const T>(values.data(), values.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(payload);
  const auto version = dataset.writeScalarAttribute<int32>("DataArrayVersion", 2);
  SIMPLNX_RESULT_REQUIRE_VALID(version);
  const auto type = dataset.writeStringAttribute(nx::core::constants::k_ObjectTypeTag, DataArray<T>::GetTypeName());
  SIMPLNX_RESULT_REQUIRE_VALID(type);
  const auto tupleShape = dataset.writeVectorAttribute("TupleDimensions", ShapeType{tuples});
  SIMPLNX_RESULT_REQUIRE_VALID(tupleShape);
  const auto componentShape = dataset.writeVectorAttribute("ComponentDimensions", ShapeType{components});
  SIMPLNX_RESULT_REQUIRE_VALID(componentShape);
}

hdf5::H5GroupIO CreateSelectionMatrix(hdf5::H5GroupIO& container, const std::string& name, uint32 matrixType = 13)
{
  auto matrix = container.createGroup(name);
  const auto type = matrix.writeScalarAttribute<uint32>("AttributeMatrixType", matrixType);
  SIMPLNX_RESULT_REQUIRE_VALID(type);
  const auto shape = matrix.writeVectorAttribute("TupleDimensions", ShapeType{1});
  SIMPLNX_RESULT_REQUIRE_VALID(shape);
  return matrix;
}

hdf5::H5GroupIO CreateSelectionGeometry(hdf5::H5GroupIO& container, const std::string& geometryName, uint32 geometryType, std::optional<uint32> unitDimension = {})
{
  auto geometry = container.createGroup("_SIMPL_GEOMETRY");
  const auto name = geometry.writeStringAttribute("GeometryTypeName", geometryName);
  SIMPLNX_RESULT_REQUIRE_VALID(name);
  const auto type = geometry.writeScalarAttribute<uint32>("GeometryType", geometryType);
  SIMPLNX_RESULT_REQUIRE_VALID(type);
  if(unitDimension.has_value())
  {
    const auto meshName = geometry.writeStringAttribute("GeometryName", container.getName());
    SIMPLNX_RESULT_REQUIRE_VALID(meshName);
    const auto spatial = geometry.writeScalarAttribute<uint32>("SpatialDimensionality", 3);
    SIMPLNX_RESULT_REQUIRE_VALID(spatial);
    const auto unit = geometry.writeScalarAttribute<uint32>("UnitDimensionality", *unitDimension);
    SIMPLNX_RESULT_REQUIRE_VALID(unit);
  }
  return geometry;
}

void WriteLegacySelectionFile(const fs::path& path)
{
  auto file = hdf5::H5FileIO::WriteFile(path);
  REQUIRE(file.isValid());
  const auto version = file.writeStringAttribute("FileVersion", dream3d::k_LegacyFileVersion.str());
  SIMPLNX_RESULT_REQUIRE_VALID(version);
  auto containers = file.createGroup("DataContainers");
  auto scan = containers.createGroup("Scan");
  auto geometry = CreateSelectionGeometry(scan, "TriangleGeometry", 4, 2);
  WriteSelectionArray<float32>(geometry, "SharedVertexList", 3, 3, {0.0F, 0.0F, 0.0F, 4.0F, 0.0F, 0.0F, 0.0F, 2.0F, 0.0F});
  WriteSelectionArray<uint64>(geometry, "SharedTriList", 1, 3, {2, 0, 1});

  auto faces = CreateSelectionMatrix(scan, "Faces", 2);
  WriteSelectionArray<int32>(faces, "Confidence", 1, 1, {17});
  WriteSelectionArray<int32>(faces, "Phases", 1, 1, {23});
  WriteSelectionArray<int32>(faces, "AddedArray", 1, 1, {31});
  auto emptySelection = CreateSelectionMatrix(scan, "EmptySelection");
  WriteSelectionArray<int32>(emptySelection, "AddedArray", 1, 1, {37});
  auto ignoredMatrix = CreateSelectionMatrix(scan, "IgnoredMatrix");
  WriteSelectionArray<int32>(ignoredMatrix, "PreviouslyChecked", 1, 1, {41});
  CreateSelectionMatrix(scan, "AddedMatrix");

  auto geometryOnly = containers.createGroup("GeometryOnly");
  auto points = CreateSelectionGeometry(geometryOnly, "VertexGeometry", 2, 0);
  WriteSelectionArray<float32>(points, "SharedVertexList", 1, 3, {8.0F, 9.0F, 10.0F});
  CreateSelectionMatrix(geometryOnly, "AddedMatrix");
  auto ignored = containers.createGroup("IgnoredContainer");
  CreateSelectionGeometry(ignored, "UnknownGeometry", 999);
  auto ignoredData = CreateSelectionMatrix(ignored, "IgnoredData");
  WriteSelectionArray<int32>(ignoredData, "PreviouslyChecked", 1, 1, {43});
  auto added = containers.createGroup("AddedContainer");
  auto addedPoints = CreateSelectionGeometry(added, "VertexGeometry", 2, 0);
  WriteSelectionArray<float32>(addedPoints, "SharedVertexList", 1, 3, {11.0F, 12.0F, 13.0F});
  auto measurements = CreateSelectionMatrix(added, "Measurements");
  WriteSelectionArray<int32>(measurements, "Counts", 1, 1, {47});
}
} // namespace

TEST_CASE("SimplnxCore::ReadDREAM3DFilter: replay SIMPL selections after the input file changes", "[SimplnxCore][ReadDREAM3DFilter][BackwardsCompatibility]")
{
  const bool legacyFile = GENERATE(true, false);
  CAPTURE(legacyFile);
  const fs::path fixture = fs::path(unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / "6_5" / "ReadDREAM3DFilter.json";
  auto args = unit_test::LoadSIMPLConversionArguments(fixture, FilterTraits<ReadDREAM3DFilter>::uuid);
  const fs::path legacyPath = GetTestFilePath("reader_selection_v7.dream3d");
  const fs::path currentPath = GetTestFilePath("reader_selection_v8.dream3d");
  const fs::path pipelinePath = GetTestFilePath("reader_selection.d3dpipeline");
  const auto cleanup = MakeScopeGuard([&]() noexcept {
    std::error_code ec;
    fs::remove(legacyPath, ec);
    fs::remove(currentPath, ec);
    fs::remove(pipelinePath, ec);
  });

  auto import = args.value<Dream3dImportParameter::ImportData>(ReadDREAM3DFilter::k_ImportFileData);
  import.file_path = legacyFile ? legacyPath : currentPath;
  args.insertOrAssign(ReadDREAM3DFilter::k_ImportFileData, std::move(import));
  Pipeline converted;
  REQUIRE(converted.push_back(std::make_unique<ReadDREAM3DFilter>(), args));
  {
    std::ofstream saved(pipelinePath);
    saved << converted.toJson();
    saved.close();
    REQUIRE(saved.good());
  }

  // The replacement source contains new arrays, matrices and a new container.
  WriteLegacySelectionFile(legacyPath);
  if(!legacyFile)
  {
    auto data = dream3d::ImportDataStructureFromFile(legacyPath, false);
    SIMPLNX_RESULT_REQUIRE_VALID(data);
    const auto write = dream3d::WriteFile(currentPath, data.value());
    SIMPLNX_RESULT_REQUIRE_VALID(write);
  }
  auto reloaded = Pipeline::FromFile(pipelinePath);
  SIMPLNX_RESULT_REQUIRE_VALID(reloaded);
  DataStructure imported;
  REQUIRE(reloaded.value().execute(imported, false));

  const auto* meshPtr = imported.getDataAs<TriangleGeom>(DataPath({"Scan"}));
  REQUIRE(meshPtr != nullptr);
  const auto* verticesPtr = imported.getDataAs<Float32ArrayType>(DataPath({"Scan", "SharedVertexList"}));
  REQUIRE(verticesPtr != nullptr);
  REQUIRE(meshPtr->getVertices() == verticesPtr);
  REQUIRE(verticesPtr->getSize() == 9);
  CHECK((*verticesPtr)[3] == 4.0F);
  CHECK((*verticesPtr)[7] == 2.0F);
  const auto* trianglesPtr = imported.getDataAs<UInt64ArrayType>(DataPath({"Scan", "SharedTriList"}));
  REQUIRE(trianglesPtr != nullptr);
  REQUIRE(meshPtr->getFaces() == trianglesPtr);
  REQUIRE(trianglesPtr->getSize() == 3);
  CHECK((*trianglesPtr)[0] == 2);
  CHECK((*trianglesPtr)[1] == 0);
  CHECK((*trianglesPtr)[2] == 1);
  const auto* confidencePtr = imported.getDataAs<Int32ArrayType>(DataPath({"Scan", "Faces", "Confidence"}));
  REQUIRE(confidencePtr != nullptr);
  CHECK((*confidencePtr)[0] == 17);
  CHECK_FALSE(imported.containsData(DataPath({"Scan", "Faces", "Phases"})));
  CHECK_FALSE(imported.containsData(DataPath({"Scan", "Faces", "AddedArray"})));
  CHECK_FALSE(imported.containsData(DataPath({"Scan", "Faces", "RetiredArray"})));
  CHECK_FALSE(imported.containsData(DataPath({"Scan", "IgnoredMatrix"})));
  CHECK_FALSE(imported.containsData(DataPath({"Scan", "AddedMatrix"})));
  CHECK(imported.containsData(DataPath({"Scan", "EmptySelection"})));
  CHECK_FALSE(imported.containsData(DataPath({"Scan", "EmptySelection", "AddedArray"})));
  const auto* geometryOnlyPtr = imported.getDataAs<VertexGeom>(DataPath({"GeometryOnly"}));
  REQUIRE(geometryOnlyPtr != nullptr);
  REQUIRE(geometryOnlyPtr->getVertices() != nullptr);
  CHECK((*geometryOnlyPtr->getVertices())[0] == 8.0F);
  CHECK_FALSE(imported.containsData(DataPath({"GeometryOnly", "AddedMatrix"})));
  CHECK_FALSE(imported.containsData(DataPath({"IgnoredContainer"})));
  const auto* addedPtr = imported.getDataAs<Int32ArrayType>(DataPath({"AddedContainer", "Measurements", "Counts"}));
  REQUIRE(addedPtr != nullptr);
  CHECK((*addedPtr)[0] == 47);
}

TEST_CASE("SimplnxCore::ReadDREAM3DFilter: SIMPL legacy Statistics proxy preflights", "[SimplnxCore][ReadDREAM3DFilter][BackwardsCompatibility]")
{
  const fs::path legacyStatsFile = fs::path(nx::core::unit_test::k_SimplnxSourceDIr.view()).parent_path() / "DREAM3D_Plugins" / "Synthetic" / "data" / "4_primary_precipitates.dream3d";
  REQUIRE(fs::exists(legacyStatsFile));

  const DataPath dataContainerPath({"StatsGeneratorDataContainer"});
  const DataPath statisticsPath = dataContainerPath.createChildPath("Statistics");
  const DataPath legacyStatisticsPath = dataContainerPath.createChildPath("CellEnsembleData").createChildPath("Statistics");

  nlohmann::json filterJson;
  filterJson["InputFile"] = legacyStatsFile.string();
  filterJson["InputFileDataContainerArrayProxy"] = {
      {"Data Containers",
       nlohmann::json::array({{{"Name", dataContainerPath.getTargetName()},
                               {"Attribute Matricies", nlohmann::json::array({{{"Name", "CellEnsembleData"}, {"Data Arrays", nlohmann::json::array({{{"Name", "Statistics"}}})}}})}}})}};

  Result<Arguments> conversionResult = ReadDREAM3DFilter::FromSIMPLJson(filterJson);
  SIMPLNX_RESULT_REQUIRE_VALID(conversionResult);

  Arguments args = std::move(conversionResult.value());
  const auto importData = args.value<Dream3dImportParameter::ImportData>(ReadDREAM3DFilter::k_ImportFileData);
  // The converter keeps the SIMPL proxy path; ReadDREAM3DFilter maps it to the container-level Statistics group the legacy reader creates.
  CHECK(importData.import_policy == Dream3dImportParameter::PathImportPolicy::LegacySelection);
  CHECK(std::ranges::find(importData.data_paths, legacyStatisticsPath) != importData.data_paths.cend());
  CHECK(std::ranges::find(importData.data_paths, dataContainerPath) != importData.data_paths.cend());

  Pipeline pipeline;
  REQUIRE(pipeline.push_back(std::make_unique<PipelineFilter>(std::make_unique<ReadDREAM3DFilter>(), args)));
  DataStructure dataStructure;
  REQUIRE(pipeline.preflight(dataStructure, false));
  REQUIRE(dataStructure.containsData(statisticsPath));
  REQUIRE_FALSE(dataStructure.containsData(legacyStatisticsPath));
}

TEST_CASE("SimplnxCore::WriteDREAM3DFilter: SIMPL Backwards Compatibility", "[SimplnxCore][WriteDREAM3DFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "WriteDREAM3DFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<WriteDREAM3DFilter>::uuid);
  CHECK(args.value<FileSystemPathParameter::ValueType>(WriteDREAM3DFilter::k_ExportFilePath) == fs::path("/test/path/output.dream3d"));
  CHECK(args.value<bool>(WriteDREAM3DFilter::k_WriteXdmf) == true);
  CHECK(args.value<bool>(WriteDREAM3DFilter::k_UseCompression) == false);
}

TEST_CASE("DREAM3DFileTest: DataArray datasets are chunked+deflated when WriteOptions requests it", "[WriteDREAM3DFilter][Compression]")
{
  unit_test::LoadPlugins();

  const fs::path outPath = fs::path(nx::core::unit_test::k_BinaryTestOutputDir.view()) / "dream3d_compressed.dream3d";
  fs::remove(outPath);

  DataStructure dataStructure;
  const DataPath arrayPath({"LargeArray"});
  constexpr usize k_Tuples = 500'000; // 2 MB, above the 16 KiB small-array bypass
  auto createRes = array_creation_utilities::CreateArray<float32>(dataStructure, std::vector<usize>{k_Tuples}, std::vector<usize>{1}, arrayPath, IDataAction::Mode::Execute, "", "0");
  SIMPLNX_RESULT_REQUIRE_VALID(createRes);
  {
    auto& arr = dataStructure.getDataRefAs<DataArray<float32>>(arrayPath);
    auto& store = arr.getDataStoreRef();
    for(usize i = 0; i < k_Tuples; ++i)
    {
      store[i] = static_cast<float32>(i);
    }
  }

  hdf5::DataStructureWriter::WriteOptions options;
  options.compression_level = 5;
  auto writeResult = dream3d::WriteFile(outPath, dataStructure, Pipeline{}, false, options);
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);

  const std::string hdfPath = std::string("/") + nx::core::constants::k_DataStructureTag + "/LargeArray";
  const auto info = nx::core::unit_test::RequireValue(nx::core::unit_test::ProbeHdf5Dataset(outPath, hdfPath));
  REQUIRE(info.layout == nx::core::unit_test::DatasetLayout::Chunked);
  REQUIRE(info.has_deflate);
  REQUIRE(info.deflate_level == 5);

  DataStructure importedDs = unit_test::LoadDataStructure(outPath);
  REQUIRE_NOTHROW(importedDs.getDataRefAs<DataArray<float32>>(arrayPath));
  const auto& imported = importedDs.getDataRefAs<DataArray<float32>>(arrayPath);
  const auto& original = dataStructure.getDataRefAs<DataArray<float32>>(arrayPath);
  REQUIRE(imported.getSize() == original.getSize());
  unit_test::CompareDataArrays<float32>(original, imported);
  unit_test::CheckArraysInheritTupleDims(importedDs);
}

TEST_CASE("WriteDREAM3DFilter: Compression_Off_IsContiguous", "[WriteDREAM3DFilter][Compression]")
{
  unit_test::LoadPlugins();
  const fs::path outPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "compression_off.dream3d";
  fs::remove(outPath);

  DataStructure dataStructure;
  const DataPath arrayPath({"A"});
  auto cr = array_creation_utilities::CreateArray<float32>(dataStructure, std::vector<usize>{200'000}, std::vector<usize>{1}, arrayPath, IDataAction::Mode::Execute, "", "1.5");
  SIMPLNX_RESULT_REQUIRE_VALID(cr);

  WriteDREAM3DFilter filter;
  Arguments args;
  args.insertOrAssign(WriteDREAM3DFilter::k_ExportFilePath, outPath);
  args.insertOrAssign(WriteDREAM3DFilter::k_WriteXdmf, false);
  args.insertOrAssign(WriteDREAM3DFilter::k_UseCompression, false);
  args.insertOrAssign(WriteDREAM3DFilter::k_CompressionLevel, static_cast<int32>(5));
  auto r = filter.execute(dataStructure, args).result;
  SIMPLNX_RESULT_REQUIRE_VALID(r);

  const std::string hdfPath = std::string("/") + nx::core::constants::k_DataStructureTag + "/A";
  const auto info = nx::core::unit_test::RequireValue(nx::core::unit_test::ProbeHdf5Dataset(outPath, hdfPath));
  REQUIRE(info.layout == nx::core::unit_test::DatasetLayout::Contiguous);
  REQUIRE(info.has_deflate == false);
}

TEST_CASE("WriteDREAM3DFilter: Compression_On_IsChunkedAndDeflated", "[WriteDREAM3DFilter][Compression]")
{
  unit_test::LoadPlugins();
  const fs::path outPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "compression_on.dream3d";
  fs::remove(outPath);

  DataStructure dataStructure;
  const DataPath arrayPath({"A"});
  auto cr = array_creation_utilities::CreateArray<float32>(dataStructure, std::vector<usize>{500'000}, std::vector<usize>{1}, arrayPath, IDataAction::Mode::Execute, "", "0");
  SIMPLNX_RESULT_REQUIRE_VALID(cr);
  {
    auto& arr = dataStructure.getDataRefAs<DataArray<float32>>(arrayPath);
    auto& store = arr.getDataStoreRef();
    for(usize i = 0; i < 500'000; ++i)
    {
      store[i] = static_cast<float32>(i);
    }
  }

  WriteDREAM3DFilter filter;
  Arguments args;
  args.insertOrAssign(WriteDREAM3DFilter::k_ExportFilePath, outPath);
  args.insertOrAssign(WriteDREAM3DFilter::k_WriteXdmf, false);
  args.insertOrAssign(WriteDREAM3DFilter::k_UseCompression, true);
  args.insertOrAssign(WriteDREAM3DFilter::k_CompressionLevel, static_cast<int32>(5));
  auto r = filter.execute(dataStructure, args).result;
  SIMPLNX_RESULT_REQUIRE_VALID(r);

  const std::string hdfPath = std::string("/") + nx::core::constants::k_DataStructureTag + "/A";
  const auto info = nx::core::unit_test::RequireValue(nx::core::unit_test::ProbeHdf5Dataset(outPath, hdfPath));
  REQUIRE(info.layout == nx::core::unit_test::DatasetLayout::Chunked);
  REQUIRE(info.has_deflate);
  REQUIRE(info.deflate_level == 5);

  DataStructure imported = unit_test::LoadDataStructure(outPath);
  REQUIRE_NOTHROW(imported.getDataRefAs<DataArray<float32>>(arrayPath));
  const auto& importedArr = imported.getDataRefAs<DataArray<float32>>(arrayPath);
  const auto& originalArr = dataStructure.getDataRefAs<DataArray<float32>>(arrayPath);
  unit_test::CompareDataArrays<float32>(originalArr, importedArr);
  unit_test::CheckArraysInheritTupleDims(imported);
}

TEST_CASE("WriteDREAM3DFilter: Compression_SmallArray_Bypasses", "[WriteDREAM3DFilter][Compression]")
{
  unit_test::LoadPlugins();
  const fs::path outPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "compression_small_bypass.dream3d";
  fs::remove(outPath);

  DataStructure dataStructure;
  auto crSmall = array_creation_utilities::CreateArray<float32>(dataStructure, std::vector<usize>{100}, std::vector<usize>{1}, DataPath({"Small"}), IDataAction::Mode::Execute, "", "2");
  SIMPLNX_RESULT_REQUIRE_VALID(crSmall);
  auto crBig = array_creation_utilities::CreateArray<float32>(dataStructure, std::vector<usize>{500'000}, std::vector<usize>{1}, DataPath({"Big"}), IDataAction::Mode::Execute, "", "3");
  SIMPLNX_RESULT_REQUIRE_VALID(crBig);

  WriteDREAM3DFilter filter;
  Arguments args;
  args.insertOrAssign(WriteDREAM3DFilter::k_ExportFilePath, outPath);
  args.insertOrAssign(WriteDREAM3DFilter::k_WriteXdmf, false);
  args.insertOrAssign(WriteDREAM3DFilter::k_UseCompression, true);
  args.insertOrAssign(WriteDREAM3DFilter::k_CompressionLevel, static_cast<int32>(5));
  auto r = filter.execute(dataStructure, args).result;
  SIMPLNX_RESULT_REQUIRE_VALID(r);

  const std::string dsRoot = std::string("/") + nx::core::constants::k_DataStructureTag;
  const auto smallInfo = nx::core::unit_test::RequireValue(nx::core::unit_test::ProbeHdf5Dataset(outPath, dsRoot + "/Small"));
  const auto bigInfo = nx::core::unit_test::RequireValue(nx::core::unit_test::ProbeHdf5Dataset(outPath, dsRoot + "/Big"));
  REQUIRE(smallInfo.layout == nx::core::unit_test::DatasetLayout::Contiguous);
  REQUIRE(smallInfo.has_deflate == false);
  REQUIRE(bigInfo.layout == nx::core::unit_test::DatasetLayout::Chunked);
  REQUIRE(bigInfo.has_deflate);
}

TEST_CASE("WriteDREAM3DFilter: Compression_LevelsRoundTrip", "[WriteDREAM3DFilter][Compression]")
{
  unit_test::LoadPlugins();

  // One TEST_CASE invocation retains all file sizes for the final monotonicity check.
  // DYNAMIC_SECTION would restart the body and discard that accumulated state.
  std::vector<std::uintmax_t> sizesByLevel;
  const std::vector<int32> levels = {1, 5, 9};

  for(int32 level : levels)
  {
    const fs::path outPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / fmt::format("compression_rt_level_{}.dream3d", level);
    fs::remove(outPath);

    DataStructure dataStructure;
    const DataPath arrayPath({"A"});
    auto cr = array_creation_utilities::CreateArray<float32>(dataStructure, std::vector<usize>{1'000'000}, std::vector<usize>{1}, arrayPath, IDataAction::Mode::Execute, "", "0");
    SIMPLNX_RESULT_REQUIRE_VALID(cr);
    {
      auto& arr = dataStructure.getDataRefAs<DataArray<float32>>(arrayPath);
      auto& store = arr.getDataStoreRef();
      for(usize i = 0; i < 1'000'000; ++i)
      {
        store[i] = static_cast<float32>(i % 1024);
      }
    }

    WriteDREAM3DFilter filter;
    Arguments args;
    args.insertOrAssign(WriteDREAM3DFilter::k_ExportFilePath, outPath);
    args.insertOrAssign(WriteDREAM3DFilter::k_WriteXdmf, false);
    args.insertOrAssign(WriteDREAM3DFilter::k_UseCompression, true);
    args.insertOrAssign(WriteDREAM3DFilter::k_CompressionLevel, level);
    auto r = filter.execute(dataStructure, args).result;
    SIMPLNX_RESULT_REQUIRE_VALID(r);

    DataStructure imported = unit_test::LoadDataStructure(outPath);
    REQUIRE_NOTHROW(imported.getDataRefAs<DataArray<float32>>(arrayPath));
    unit_test::CompareDataArrays<float32>(dataStructure.getDataRefAs<DataArray<float32>>(arrayPath), imported.getDataRefAs<DataArray<float32>>(arrayPath));

    // Add a size only after its file passes round-trip validation.
    sizesByLevel.push_back(fs::file_size(outPath));
  }

  // Higher compression levels must not increase size for this repeating 1,024-value pattern.
  // Its small symbol set and long runs make the deflate result deterministic for this check.
  REQUIRE(sizesByLevel.size() == levels.size());
  REQUIRE(sizesByLevel[0] >= sizesByLevel[1]);
  REQUIRE(sizesByLevel[1] >= sizesByLevel[2]);
}

TEST_CASE("DREAM3DFileTest: Geometry Nested In DataGroup Round Trip", "[ReadDREAM3DFilter][WriteDREAM3DFilter]")
{
  Application::GetOrCreateInstance();

  const std::vector<GeometryTestCase> testCases = {
      MakeGeometryTestCase<VertexGeom>("VertexGeom", CreateVertexGeometry),
      MakeGeometryTestCase<EdgeGeom>("EdgeGeom", CreateEdgeGeometry),
      MakeGeometryTestCase<TriangleGeom>("TriangleGeom", CreateTriangleGeometry),
      MakeGeometryTestCase<QuadGeom>("QuadGeom", CreateQuadGeometry),
      MakeGeometryTestCase<TetrahedralGeom>("TetrahedralGeom", CreateTetrahedralGeometry),
      MakeGeometryTestCase<HexahedralGeom>("HexahedralGeom", CreateHexahedralGeometry),
      MakeGeometryTestCase<ImageGeom>("ImageGeom", CreateImageGeometry),
      MakeGeometryTestCase<RectGridGeom>("RectGridGeom", CreateRectGridGeometry),
  };

  for(const auto& testCase : testCases)
  {
    DYNAMIC_SECTION(testCase.type_name)
    {
      const fs::path outPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / fmt::format("nested_geometry_{}.dream3d", testCase.type_name);
      fs::remove(outPath);

      // Build one top-level geometry as a control and one equal geometry in a DataGroup.
      // The nested object verifies that ownership depth does not change round-trip behavior.
      DataStructure dataStructure;
      const std::string topName = "Top";
      const std::string nestName = "Nested";
      testCase.build(dataStructure, topName, {});
      auto* groupPtr = DataGroup::Create(dataStructure, "Grp");
      testCase.build(dataStructure, nestName, groupPtr->getId());

      // Write both ownership layouts to one file.
      {
        WriteDREAM3DFilter writeFilter;
        Arguments writeArgs;
        writeArgs.insertOrAssign(WriteDREAM3DFilter::k_ExportFilePath, outPath);
        writeArgs.insertOrAssign(WriteDREAM3DFilter::k_WriteXdmf, false);
        Result<> writeResult = writeFilter.execute(dataStructure, writeArgs).result;
        SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
      }

      // Read both layouts through the normal DREAM3D reader.
      DataStructure importDataStructure;
      {
        ReadDREAM3DFilter readFilter;
        Arguments readArgs;
        Dream3dImportParameter::ImportData importData(outPath);
        readArgs.insertOrAssign(ReadDREAM3DFilter::k_ImportFileData, importData);
        Result<> readResult = readFilter.execute(importDataStructure, readArgs).result;
        SIMPLNX_RESULT_REQUIRE_VALID(readResult);
      }

      // Both layouts must retain the selected concrete geometry type.
      const DataPath nestedPath({"Grp", nestName});
      testCase.require_type(importDataStructure, nestedPath);
      testCase.require_type(importDataStructure, DataPath({topName}));

      unit_test::CheckArraysInheritTupleDims(importDataStructure);
    }
  }
}

TEST_CASE("WriteDREAM3DFilter: Compression_Preflight_RejectsOutOfRangeLevel", "[WriteDREAM3DFilter][Compression]")
{
  unit_test::LoadPlugins();
  const fs::path outPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "compression_preflight.dream3d";
  DataStructure dataStructure;

  WriteDREAM3DFilter filter;

  // Enabled compression rejects a level below the valid range [1, 9].
  {
    Arguments args;
    args.insertOrAssign(WriteDREAM3DFilter::k_ExportFilePath, outPath);
    args.insertOrAssign(WriteDREAM3DFilter::k_WriteXdmf, false);
    args.insertOrAssign(WriteDREAM3DFilter::k_UseCompression, true);
    args.insertOrAssign(WriteDREAM3DFilter::k_CompressionLevel, static_cast<int32>(0));
    REQUIRE(filter.preflight(dataStructure, args).output_actions.invalid());
  }

  // Enabled compression rejects a level above the valid range [1, 9].
  {
    Arguments args;
    args.insertOrAssign(WriteDREAM3DFilter::k_ExportFilePath, outPath);
    args.insertOrAssign(WriteDREAM3DFilter::k_WriteXdmf, false);
    args.insertOrAssign(WriteDREAM3DFilter::k_UseCompression, true);
    args.insertOrAssign(WriteDREAM3DFilter::k_CompressionLevel, static_cast<int32>(10));
    REQUIRE(filter.preflight(dataStructure, args).output_actions.invalid());
  }

  // Disabled compression ignores the level value, including an out-of-range value.
  {
    Arguments args;
    args.insertOrAssign(WriteDREAM3DFilter::k_ExportFilePath, outPath);
    args.insertOrAssign(WriteDREAM3DFilter::k_WriteXdmf, false);
    args.insertOrAssign(WriteDREAM3DFilter::k_UseCompression, false);
    args.insertOrAssign(WriteDREAM3DFilter::k_CompressionLevel, static_cast<int32>(0));
    REQUIRE(filter.preflight(dataStructure, args).output_actions.valid());
  }
}

TEST_CASE("DREAM3DFileTest: PreflightCache avoids re-reading unchanged files", "[ReadDREAM3DFilter][PreflightCache]")
{
  Application::GetOrCreateInstance()->loadPlugins(unit_test::k_BuildDir.view(), true);

  // Backdate the small input past the cache trust window for deterministic hit and miss counts.
  DataStructure writtenData;
  auto* groupPtr = DataGroup::Create(writtenData, "CacheGroup");
  auto floatStore = std::make_shared<DataStore<float32>>(ShapeType{16}, ShapeType{1}, 2.5f);
  Float32ArrayType::Create(writtenData, "CacheFloats", floatStore, groupPtr->getId());
  fs::path filePath = GetDataDir() / "preflight_cache_integration.dream3d";
  fs::remove(filePath);
  REQUIRE(dream3d::WriteFile(filePath, writtenData, Pipeline{}, false).valid());
  fs::last_write_time(filePath, fs::last_write_time(filePath) - std::chrono::seconds(10));

  auto& cache = dream3d::Dream3dPreflightCache::Instance();
  cache.clear();
  cache.resetStats();
  hdf5::H5FileIO::ResetReadOpenCount();

  // A one-filter pipeline matches the GUI and nxrunner preflight path.
  Pipeline pipeline;
  Arguments args;
  Dream3dImportParameter::ImportData importData(filePath);
  args.insertOrAssign(ReadDREAM3DFilter::k_ImportFileData, importData);
  auto filterNode = PipelineFilter::Create(k_ImportD3DHandle);
  filterNode->setArguments(args);
  pipeline.push_back(std::move(filterNode));

  // The first preflight has one miss when the filter reads file metadata.
  // The import action then hits the same cache entry and avoids a second traversal.
  REQUIRE(pipeline.preflight());
  REQUIRE(cache.missCount() == 1);

  // The second preflight represents an edit-triggered repeat.
  // The cache serves its metadata without another miss or traversal.
  hdf5::H5FileIO::ResetReadOpenCount();
  REQUIRE(pipeline.preflight());
  REQUIRE(cache.missCount() == 1);
  // A fully cached preflight does not open the HDF5 file.
  // Parameter validation only reads file status, and the filter gets metadata from memory.
  REQUIRE(hdf5::H5FileIO::GetReadOpenCount() == 0);

  // Execution must still read the complete array values from disk.
  REQUIRE(pipeline.execute());
  const DataStructure executed = pipeline[0]->getDataStructure();
  const auto* readFloatsPtr = executed.getDataAs<Float32ArrayType>(DataPath({"CacheGroup", "CacheFloats"}));
  REQUIRE(readFloatsPtr != nullptr);
  REQUIRE((*readFloatsPtr)[0] == 2.5f);

  // Rewriting the file must invalidate the cache so preflight sees its new content.
  DataStructure newData;
  auto* group2Ptr = DataGroup::Create(newData, "CacheGroup");
  auto intStore = std::make_shared<DataStore<int32>>(ShapeType{4}, ShapeType{1}, 9);
  Int32ArrayType::Create(newData, "CacheInts", intStore, group2Ptr->getId());
  fs::remove(filePath);
  REQUIRE(dream3d::WriteFile(filePath, newData, Pipeline{}, false).valid());
  fs::last_write_time(filePath, fs::last_write_time(filePath) - std::chrono::seconds(10));

  const uint64 missesBeforeRewritePreflight = cache.missCount();
  REQUIRE(pipeline.preflight());
  REQUIRE(cache.missCount() == missesBeforeRewritePreflight + 1);
}

namespace
{
class C8FilterResolver : public IDataStoreFormatResolver
{
public:
  C8FilterResolver() = default;
  ~C8FilterResolver() override = default;
  C8FilterResolver(const C8FilterResolver&) = default;
  C8FilterResolver(C8FilterResolver&&) = default;
  C8FilterResolver& operator=(const C8FilterResolver&) = default;
  C8FilterResolver& operator=(C8FilterResolver&&) = default;

  bool reject = false;
  bool require_context = false;
  mutable std::vector<DataPath> paths;

  std::string resolveFormat(const DataStructure& dataStructure, const DataPath& path, DataType /*numericType*/, uint64 /*dataSizeBytes*/) const override
  {
    paths.push_back(path);
    if(reject)
    {
      throw std::runtime_error("injected C8 filter policy rejection at '" + path.toString() + "'");
    }
    if(require_context)
    {
      REQUIRE(dataStructure.containsData(DataPath({"DestinationMarker"})));
      REQUIRE(dataStructure.containsData(DataPath({"Image", "Cells", "Selected"})));
      REQUIRE(dataStructure.containsData(DataPath({"Image", "Lists"})));
      REQUIRE(dataStructure.containsData(DataPath({"Image", "Labels"})));
      REQUIRE_FALSE(dataStructure.containsData(DataPath({"Image", "Cells", "Excluded"})));
    }
    return "";
  }
};

void WriteC8FilterSelectionFile(const fs::path& path)
{
  DataStructure source;
  source.setFormatResolver(std::make_shared<InMemoryFormatResolver>());
  auto* imageGeomPtr = ImageGeom::Create(source, "Image");
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({2, 2, 1});
  REQUIRE(imageGeomPtr->setSpacing({1.0F, 2.0F, 3.0F}).valid());
  REQUIRE(imageGeomPtr->setOrigin({-2.0F, -1.0F, 0.0F}).valid());
  auto* cellsPtr = AttributeMatrix::Create(source, "Cells", ShapeType{1, 2, 2}, imageGeomPtr->getId());
  REQUIRE(cellsPtr != nullptr);
  imageGeomPtr->setCellData(*cellsPtr);
  auto selectedStore = data_store_utilities::CreateDataStore<int32>(source, DataPath({"Image", "Cells", "Selected"}), {1, 2, 2}, {1});
  REQUIRE(selectedStore != nullptr);
  const std::vector<int32> values{4, -7, 12, 29};
  REQUIRE(selectedStore->copyFromBuffer(0, nonstd::span<const int32>(values.data(), values.size())).valid());
  REQUIRE(Int32ArrayType::Create(source, "Selected", selectedStore, cellsPtr->getId()) != nullptr);
  auto excludedStore = data_store_utilities::CreateDataStore<int32>(source, DataPath({"Image", "Cells", "Excluded"}), {1, 2, 2}, {1});
  REQUIRE(excludedStore != nullptr);
  excludedStore->fill(90);
  REQUIRE(Int32ArrayType::Create(source, "Excluded", excludedStore, cellsPtr->getId()) != nullptr);
  auto* listsPtr = NeighborList<int32>::Create(source, "Lists", ShapeType{4}, imageGeomPtr->getId());
  REQUIRE(listsPtr != nullptr);
  const std::vector<std::vector<int32>> listValues{{1, 2}, {}, {-3}, {4, 5, 6}};
  for(int32 tupleIdx = 0; tupleIdx < 4; ++tupleIdx)
  {
    listsPtr->setList(tupleIdx, listValues[static_cast<usize>(tupleIdx)]);
  }
  REQUIRE(StringArray::CreateWithValues(source, "Labels", ShapeType{2}, {"first", "second"}, imageGeomPtr->getId()) != nullptr);
  auto write = dream3d::WriteFile(path, source);
  SIMPLNX_RESULT_REQUIRE_VALID(write);
  fs::last_write_time(path, fs::last_write_time(path) - std::chrono::seconds(10));
}

void WriteC8FilterLegacyWarningFile(const fs::path& path)
{
  {
    auto file = hdf5::H5FileIO::WriteFile(path);
    REQUIRE(file.isValid());
    REQUIRE(file.writeStringAttribute("FileVersion", dream3d::k_LegacyFileVersion.str()).valid());
    auto containers = file.createGroup("DataContainers");
    auto container = containers.createGroup("StatsContainer");
    CreateSelectionGeometry(container, "UnknownGeometry", 999);
    auto attributeMatrix = container.createGroup("StatsAM");
    REQUIRE(attributeMatrix.writeVectorAttribute("TupleDimensions", ShapeType{1}).valid());
    REQUIRE(attributeMatrix.writeScalarAttribute<uint32>("AttributeMatrixType", 13).valid());
    auto statistics = attributeMatrix.createGroup("StatisticsSource");
    REQUIRE(statistics.writeStringAttribute(nx::core::constants::k_ObjectTypeTag, "Statistics").valid());
    auto values = statistics.createDataset("Values");
    const std::vector<float32> payload{1.0F};
    REQUIRE(values.writeSpan<float32>({1, 1}, nonstd::span<const float32>(payload.data(), payload.size())).valid());
    REQUIRE(values.writeStringAttribute(nx::core::constants::k_ObjectTypeTag, DataArray<float32>::GetTypeName()).valid());
    REQUIRE(values.writeVectorAttribute("TupleDimensions", ShapeType{1}).valid());
    REQUIRE(values.writeVectorAttribute("ComponentDimensions", ShapeType{1}).valid());
    REQUIRE(values.writeVectorAttribute<float32>("Mean", {4.0F, 5.0F, 6.0F}).valid());
    auto unsupported = attributeMatrix.createGroup("Unsupported");
    REQUIRE(unsupported.writeStringAttribute(nx::core::constants::k_ObjectTypeTag, "UnsupportedLegacyObject").valid());
  }
  fs::last_write_time(path, fs::last_write_time(path) - std::chrono::seconds(10));
}
} // namespace

TEST_CASE("SimplnxCore::ReadDREAM3DFilter: SIMPL selection controls relocated v7 Statistics", "[SimplnxCore][ReadDREAM3DFilter][BackwardsCompatibility]")
{
  const bool checked = GENERATE(false, true);
  CAPTURE(checked);
  const auto path = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "reader_selection_statistics.dream3d";
  const auto cleanup = MakeScopeGuard([&path]() noexcept {
    std::error_code ec;
    fs::remove(path, ec);
  });
  WriteC8FilterLegacyWarningFile(path);

  const nlohmann::json stats = {{"Name", "StatisticsSource"}, {"Flag", checked ? 2 : 0}};
  const nlohmann::json matrix = {{"Name", "StatsAM"}, {"Flag", 2}, {"Data Arrays", {stats}}};
  const nlohmann::json container = {{"Name", "StatsContainer"}, {"Flag", 2}, {"Attribute Matricies", {matrix}}};
  const nlohmann::json proxy = {{"Data Containers", {container}}};
  const auto converted = ReadDREAM3DFilter::FromSIMPLJson({{"InputFile", path.string()}, {"InputFileDataContainerArrayProxy", proxy}});
  SIMPLNX_RESULT_REQUIRE_VALID(converted);
  DataStructure imported;
  const auto executed = ReadDREAM3DFilter{}.execute(imported, converted.value());
  SIMPLNX_RESULT_REQUIRE_VALID(executed.result);
  CHECK(imported.containsData(DataPath({"StatsContainer", "StatsAM"})));
  CHECK(imported.containsData(DataPath({"StatsContainer", "Statistics"})) == checked);
  const auto* valuesPtr = imported.getDataAs<Float32ArrayType>(DataPath({"StatsContainer", "Statistics", "Values_Mean"}));
  if(checked)
  {
    REQUIRE(valuesPtr != nullptr);
    REQUIRE(valuesPtr->getSize() == 3);
    CHECK((*valuesPtr)[0] == 4.0F);
    CHECK((*valuesPtr)[1] == 5.0F);
    CHECK((*valuesPtr)[2] == 6.0F);
  }
  else
  {
    CHECK(valuesPtr == nullptr);
  }
}

TEST_CASE("Scoped default format resolver preserves ownership and nested restoration", "[Core][FormatResolver]")
{
  unit_test::LoadPlugins();
  const auto incomingResolver = DataStructure::GetDefaultFormatResolver();
  const bool throwFromNestedScope = GENERATE(false, true);
  CAPTURE(throwFromNestedScope);
  auto outerResolver = std::make_shared<InMemoryFormatResolver>();
  const auto* outerResolverPtr = outerResolver.get();
  const std::weak_ptr<const IDataStoreFormatResolver> outerLifetime = outerResolver;
  {
    const auto restoreIncoming = unit_test::SetDefaultFormatResolverForScope(std::move(outerResolver));
    REQUIRE(outerResolver == nullptr);
    CHECK(&DataStructure{}.formatResolver() == outerResolverPtr);
    bool caughtException = false;
    try
    {
      auto innerResolver = std::make_shared<InMemoryFormatResolver>();
      const auto* innerResolverPtr = innerResolver.get();
      const auto restoreOuter = unit_test::SetDefaultFormatResolverForScope(std::move(innerResolver));
      REQUIRE(innerResolver == nullptr);
      REQUIRE_FALSE(outerLifetime.expired());
      CHECK(&DataStructure{}.formatResolver() == innerResolverPtr);
      if(throwFromNestedScope)
      {
        throw std::runtime_error("resolver scope unwind");
      }
    } catch(const std::runtime_error&)
    {
      caughtException = true;
    }
    CHECK(caughtException == throwFromNestedScope);
    REQUIRE_FALSE(outerLifetime.expired());
    CHECK(&DataStructure{}.formatResolver() == outerResolverPtr);
  }
  CHECK(outerLifetime.expired());
  CHECK(&DataStructure{}.formatResolver() == incomingResolver.get());
  const auto restoredResolver = DataStructure::GetDefaultFormatResolver();
  CHECK_FALSE(restoredResolver.owner_before(incomingResolver));
  CHECK_FALSE(incomingResolver.owner_before(restoredResolver));
}

TEST_CASE("Scoped null default format resolver preserves the active policy", "[Core][FormatResolver]")
{
  unit_test::LoadPlugins();
  const auto incomingResolver = DataStructure::GetDefaultFormatResolver();
  {
    const auto restoreResolver = unit_test::SetDefaultFormatResolverForScope(nullptr);
    CHECK(&DataStructure{}.formatResolver() == incomingResolver.get());
  }
  CHECK(&DataStructure{}.formatResolver() == incomingResolver.get());
}

TEST_CASE("C8 ReadDREAM3DFilter plans selected data in the destination context", "[C8][ReadDREAM3DFilter]")
{
  unit_test::LoadPlugins();
  const auto policy = GENERATE(Dream3dImportParameter::PathImportPolicy::IncludeList, Dream3dImportParameter::PathImportPolicy::ExcludeList);
  const bool warmCache = GENERATE(false, true);
  const bool execute = GENERATE(false, true);
  const bool rejectDestination = GENERATE(false, true);
  CAPTURE(policy, warmCache, execute, rejectDestination);
  const auto path = GetTestFilePath("c8_filter_destination_context.dream3d");
  auto& cache = dream3d::Dream3dPreflightCache::Instance();
  cache.clear();
  cache.resetStats();
  const auto cleanup = MakeScopeGuard([&cache, &path]() noexcept {
    cache.clear();
    std::error_code error;
    fs::remove(path, error);
  });
  WriteC8FilterSelectionFile(path);
  if(warmCache)
  {
    auto warm = cache.fetchNeutralMetadata(path);
    SIMPLNX_RESULT_REQUIRE_VALID(warm);
  }
  auto processResolver = std::make_shared<C8FilterResolver>();
  processResolver->reject = true;
  const auto restoreResolver = unit_test::SetDefaultFormatResolverForScope(processResolver);
  auto destinationResolver = std::make_shared<C8FilterResolver>();
  destinationResolver->require_context = true;
  destinationResolver->reject = rejectDestination;
  DataStructure destination;
  destination.setFormatResolver(destinationResolver);
  // The marker uses an explicit resident store because the process policy deliberately rejects every request.
  auto* markerPtr = Int32ArrayType::Create(destination, "DestinationMarker", std::make_shared<DataStore<int32>>(ShapeType{1}, ShapeType{1}, 73));
  REQUIRE(markerPtr != nullptr);
  const auto markerId = markerPtr->getId();
  const auto* originalStorePtr = markerPtr->getIDataStore();
  const auto originalPaths = destination.getAllDataPaths();
  const DataPath selectedPath({"Image", "Cells", "Selected"});
  const DataPath listsPath({"Image", "Lists"});
  const DataPath labelsPath({"Image", "Labels"});
  const std::vector<DataPath> paths =
      policy == Dream3dImportParameter::PathImportPolicy::IncludeList ? std::vector<DataPath>{selectedPath, listsPath, labelsPath} : std::vector<DataPath>{DataPath({"Image", "Cells", "Excluded"})};
  ReadDREAM3DFilter filter;
  Arguments args;
  args.insertOrAssign(ReadDREAM3DFilter::k_ImportFileData, Dream3dImportParameter::ImportData(path, policy, paths));
  cache.resetStats();
  Result<> result;
  if(execute)
  {
    result = filter.execute(destination, args).result;
  }
  else
  {
    auto preflight = filter.preflight(destination, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
    CHECK(destination.getAllDataPaths() == originalPaths);
    CHECK(destinationResolver->paths.empty());
    CHECK(processResolver->paths.empty());
    result = preflight.output_actions.value().applyRegular(destination, IDataAction::Mode::Preflight);
  }
  CHECK(cache.missCount() == (warmCache ? 0 : 1));
  CHECK(cache.hitCount() == (warmCache ? 2 : 1));
  CHECK(processResolver->paths.empty());
  CHECK(destination.getData(markerId) == markerPtr);
  CHECK(markerPtr->getIDataStore() == originalStorePtr);
  CHECK((*markerPtr)[0] == 73);
  CHECK(std::count(destinationResolver->paths.begin(), destinationResolver->paths.end(), selectedPath) == 1);
  CHECK(std::count(destinationResolver->paths.begin(), destinationResolver->paths.end(), DataPath({"Image", "Cells", "Excluded"})) == 0);
  if(rejectDestination)
  {
    REQUIRE(result.invalid());
    REQUIRE_FALSE(result.errors().empty());
    CHECK(result.errors().front().message.find("injected C8 filter policy rejection") != std::string::npos);
    CHECK(result.errors().front().message.find(selectedPath.toString()) != std::string::npos);
    CHECK(destination.getAllDataPaths() == originalPaths);
    return;
  }
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  const Int32ArrayType* selectedPtr = nullptr;
  REQUIRE_NOTHROW(selectedPtr = &destination.getDataRefAs<Int32ArrayType>(selectedPath));
  const NeighborList<int32>* listsPtr = nullptr;
  REQUIRE_NOTHROW(listsPtr = &destination.getDataRefAs<NeighborList<int32>>(listsPath));
  const StringArray* labelsPtr = nullptr;
  REQUIRE_NOTHROW(labelsPtr = &destination.getDataRefAs<StringArray>(labelsPath));
  const ImageGeom* imageGeomPtr = nullptr;
  REQUIRE_NOTHROW(imageGeomPtr = &destination.getDataRefAs<ImageGeom>(DataPath({"Image"})));
  const AttributeMatrix* cellsPtr = nullptr;
  REQUIRE_NOTHROW(cellsPtr = &destination.getDataRefAs<AttributeMatrix>(DataPath({"Image", "Cells"})));
  CHECK(imageGeomPtr->getCellData() == cellsPtr);
  CHECK(imageGeomPtr->getCellDataId() == cellsPtr->getId());
  CHECK(imageGeomPtr->getDimensions() == SizeVec3Type{2, 2, 1});
  CHECK(imageGeomPtr->getOrigin() == FloatVec3Type{-2.0F, -1.0F, 0.0F});
  CHECK(imageGeomPtr->getSpacing() == FloatVec3Type{1.0F, 2.0F, 3.0F});
  CHECK_FALSE(destination.containsData(DataPath({"Image", "Cells", "Excluded"})));
  if(execute)
  {
    CHECK(selectedPtr->getStoreType() == IDataStore::StoreType::InMemory);
    REQUIRE(selectedPtr->size() == 4);
    CHECK((*selectedPtr)[0] == 4);
    CHECK((*selectedPtr)[1] == -7);
    CHECK((*selectedPtr)[2] == 12);
    CHECK((*selectedPtr)[3] == 29);
    CHECK(listsPtr->getList(0) == std::vector<int32>{1, 2});
    CHECK(listsPtr->getList(1).empty());
    CHECK(listsPtr->getList(2) == std::vector<int32>{-3});
    CHECK(listsPtr->getList(3) == std::vector<int32>{4, 5, 6});
    REQUIRE_FALSE(labelsPtr->isPlaceholder());
    REQUIRE(labelsPtr->getNumberOfTuples() == 2);
    CHECK((*labelsPtr)[0] == "first");
    CHECK((*labelsPtr)[1] == "second");
  }
  else
  {
    REQUIRE(selectedPtr->getStoreType() == IDataStore::StoreType::Empty);
    REQUIRE(dynamic_cast<const EmptyListStore<int32>*>(listsPtr->getStore().get()) != nullptr);
    CHECK(labelsPtr->isPlaceholder());
  }
  unit_test::CheckArraysInheritTupleDims(destination);
}

TEST_CASE("C8 ReadDREAM3DFilter retains metadata warnings on unsupported policy", "[C8][ReadDREAM3DFilter]")
{
  unit_test::LoadPlugins();
  const bool warmCache = GENERATE(false, true);
  const bool execute = GENERATE(false, true);
  CAPTURE(warmCache, execute);
  const auto path = GetTestFilePath("c8_filter_unsupported_policy.dream3d");
  auto& cache = dream3d::Dream3dPreflightCache::Instance();
  cache.clear();
  const auto cleanup = MakeScopeGuard([&cache, &path]() noexcept {
    cache.clear();
    std::error_code error;
    fs::remove(path, error);
  });
  WriteC8FilterLegacyWarningFile(path);
  if(warmCache)
  {
    auto warm = cache.fetchNeutralMetadata(path);
    SIMPLNX_RESULT_REQUIRE_VALID(warm);
    REQUIRE(warm.warnings().size() == 1);
  }
  DataStructure destination;
  auto* markerPtr = DataGroup::Create(destination, "DestinationMarker");
  REQUIRE(markerPtr != nullptr);
  const auto markerId = markerPtr->getId();
  const auto originalPaths = destination.getAllDataPaths();
  ReadDREAM3DFilter filter;
  Arguments args;
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange) Exercise rejection of an unrecognized path import policy.
  args.insertOrAssign(ReadDREAM3DFilter::k_ImportFileData, Dream3dImportParameter::ImportData(path, static_cast<Dream3dImportParameter::PathImportPolicy>(99), {}));
  cache.resetStats();
  Result<> result;
  if(execute)
  {
    result = filter.execute(destination, args).result;
  }
  else
  {
    auto preflight = filter.preflight(destination, args);
    result = ConvertResult(std::move(preflight.output_actions));
  }
  REQUIRE(result.invalid());
  REQUIRE(result.errors().size() == 1);
  CHECK(result.errors().front().code == -51);
  REQUIRE(result.warnings().size() == 1);
  CHECK(result.warnings().front().code == -298012);
  CHECK(result.warnings().front().message == "DataObject 'Unsupported' is not a supported simplnx data type");
  CHECK(cache.missCount() == (warmCache ? 0 : 1));
  CHECK(cache.hitCount() == (warmCache ? 1 : 0));
  CHECK(destination.getData(markerId) == markerPtr);
  CHECK(destination.getAllDataPaths() == originalPaths);
}

TEST_CASE("ReadDREAM3DFilter: uses default origin and spacing values for invalid legacy metadata", "[ReadDREAM3DFilter]")
{
  const unit_test::TestFileSentinel archive(unit_test::k_TestFilesDir, "6_6_ImportH5Data.tar.gz", "6_6_ImportH5Data");
  const fs::path file = fs::path(unit_test::k_TestFilesDir.view()) / "6_6_ImportH5Data" / "6_6_import_h5_esprit_data.dream3d";
  const DataPath geometry({"Exemplar Data"});
  const ReadDREAM3DFilter filter;
  Arguments args;
  Dream3dImportParameter::ImportData input(file);
  input.import_policy = Dream3dImportParameter::PathImportPolicy::All;
  args.insertOrAssign(ReadDREAM3DFilter::k_ImportFileData, input);

  DataStructure dataStructure;
  const auto strict = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(strict.output_actions);
  CHECK(strict.output_actions.errors().front().code == ImageGeom::k_InvalidSpacing);
  CHECK(strict.output_actions.errors().front().message == fmt::format("Cannot read image geometry 'Exemplar Data' from '{}'. Spacing on the X axis must be finite and greater than zero. Received 0. "
                                                                      "Enable 'Use Default Origin/Spacing for Invalid Values' to use defaults for invalid components in the loaded geometry.",
                                                                      file.string()));

  args.insertOrAssign(ReadDREAM3DFilter::k_UseDefaultGeometryValues_Key, true);
  const auto execution = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(execution.result);
  const auto* imagePtr = dataStructure.getDataAs<ImageGeom>(geometry);
  REQUIRE(imagePtr != nullptr);
  CHECK(imagePtr->getSpacing() == FloatVec3Type{1.0F, 1.0F, 1.0F});
  const auto& warnings = execution.result.warnings();
  REQUIRE(std::count_if(warnings.begin(), warnings.end(), [](const Warning& warning) { return warning.code == 502693; }) == 1);
  const auto& defaultValuesWarning = *std::ranges::find_if(warnings, [](const Warning& entry) { return entry.code == 502693; });
  CHECK(defaultValuesWarning.message == fmt::format("File '{}' has invalid values for image geometry 'Exemplar Data'. Using default values instead: "
                                                    "Spacing X stored 0, using 1. Spacing Y stored 0, using 1. The file is not changed.",
                                                    file.string()));

  args.insertOrAssign(ReadDREAM3DFilter::k_UseDefaultGeometryValues_Key, false);
  DataStructure strictAgain;
  const auto afterUsingDefaults = filter.preflight(strictAgain, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(afterUsingDefaults.output_actions);
  CHECK(afterUsingDefaults.output_actions.errors().front().code == ImageGeom::k_InvalidSpacing);
}

TEST_CASE("ReadDREAM3DFilter: uses default values for invalid current-format components", "[ReadDREAM3DFilter]")
{
  const fs::path file = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "DefaultImageMetadata.dream3d";
  const DataPath geometry({"Image Group", "Image"});
  {
    DataStructure original;
    auto* groupPtr = DataGroup::Create(original, "Image Group");
    REQUIRE(groupPtr != nullptr);
    REQUIRE(ImageGeom::Create(original, "Image", groupPtr->getId()) != nullptr);
    const auto writeResult = dream3d::WriteFile(file, original);
    SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
    auto hdf = hdf5::H5FileIO::AppendFile(file);
    auto image = hdf.openGroup("DataStructure").openGroup("Image Group").openGroup("Image");
    REQUIRE(image.isValid());
    const auto removeSpacing = image.removeAttribute(io_constants::k_H5Spacing);
    SIMPLNX_RESULT_REQUIRE_VALID(removeSpacing);
    const auto removeOrigin = image.removeAttribute(io_constants::k_H5Origin);
    SIMPLNX_RESULT_REQUIRE_VALID(removeOrigin);
    const auto writeSpacing = image.writeVectorAttribute(io_constants::k_H5Spacing, std::vector<float32>{2.0F, -3.0F, 4.0F});
    SIMPLNX_RESULT_REQUIRE_VALID(writeSpacing);
    const auto writeOrigin = image.writeVectorAttribute(io_constants::k_H5Origin, std::vector<float32>{1.0F, 2.0F, std::numeric_limits<float32>::quiet_NaN()});
    SIMPLNX_RESULT_REQUIRE_VALID(writeOrigin);
  }

  const ReadDREAM3DFilter filter;
  Arguments args;
  args.insertOrAssign(ReadDREAM3DFilter::k_ImportFileData, Dream3dImportParameter::ImportData(file));
  args.insertOrAssign(ReadDREAM3DFilter::k_UseDefaultGeometryValues_Key, true);
  DataStructure dataStructure;
  const auto execution = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(execution.result);
  unit_test::RequireReaderGeometry(dataStructure, geometry, {1.0F, 2.0F, 0.0F}, {2.0F, 1.0F, 4.0F});
  const auto& warnings = execution.result.warnings();
  REQUIRE(warnings.size() == 1);
  CHECK(warnings.front().code == 502693);
  CHECK(warnings.front().message == fmt::format("File '{}' has invalid values for image geometry '{}'. Using default values instead: "
                                                "Spacing Y stored -3, using 1. Origin Z stored nan, using 0. The file is not changed.",
                                                file.string(), geometry.toString()));
}

TEST_CASE("ReadDREAM3DFilter: only validates selected image geometries and shares cached metadata", "[SimplnxCore][ReadDREAM3DFilter]")
{
  const fs::path file = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "SelectedImageMetadata.dream3d";
  const DataPath badGeometry({"Invalid Image"});
  const DataPath goodGeometry({"Valid Image"});
  const DataPath goodCellData = goodGeometry.createChildPath(ImageGeom::k_CellAttributeMatrixName);
  {
    DataStructure original;
    REQUIRE(ImageGeom::Create(original, badGeometry.getTargetName()) != nullptr);
    auto* goodImagePtr = ImageGeom::Create(original, goodGeometry.getTargetName());
    REQUIRE(goodImagePtr != nullptr);
    goodImagePtr->setDimensions({1, 1, 1});
    auto* const cellDataPtr = AttributeMatrix::Create(original, goodCellData.getTargetName(), ShapeType{1, 1, 1}, goodImagePtr->getId());
    REQUIRE(cellDataPtr != nullptr);
    goodImagePtr->setCellData(*cellDataPtr);
    const auto writeResult = dream3d::WriteFile(file, original);
    SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
    auto hdf = hdf5::H5FileIO::AppendFile(file);
    auto image = hdf.openGroup("DataStructure").openGroup(badGeometry.getTargetName());
    const auto removeSpacing = image.removeAttribute(io_constants::k_H5Spacing);
    SIMPLNX_RESULT_REQUIRE_VALID(removeSpacing);
    const auto writeSpacing = image.writeVectorAttribute(io_constants::k_H5Spacing, std::vector<float32>{2.0F, 0.0F, 4.0F});
    SIMPLNX_RESULT_REQUIRE_VALID(writeSpacing);
  }

  auto& cache = dream3d::Dream3dPreflightCache::Instance();
  cache.invalidate(file);
  cache.resetStats();
  fs::last_write_time(file, fs::file_time_type::clock::now() - 2 * dream3d::Dream3dPreflightCache::k_MtimeTrustWindow);
  const ReadDREAM3DFilter filter;
  Arguments args;
  Dream3dImportParameter::ImportData input(file);
  input.import_policy = Dream3dImportParameter::PathImportPolicy::IncludeList;
  input.data_paths = {goodCellData};
  args.insertOrAssign(ReadDREAM3DFilter::k_ImportFileData, input);

  for(const bool useDefaults : {false, true})
  {
    args.insertOrAssign(ReadDREAM3DFilter::k_UseDefaultGeometryValues_Key, useDefaults);
    DataStructure selected;
    const auto result = filter.execute(selected, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    CHECK(result.result.warnings().empty());
    CHECK(selected.containsData(goodCellData));
    CHECK_FALSE(selected.containsData(badGeometry));
  }
  CHECK(cache.missCount() == 1);
  CHECK(cache.hitCount() == 3);

  // Direct tools still validate every image geometry, even when requesting one array.
  auto strict = dream3d::LoadDataStructureArrays(file, {goodCellData});
  SIMPLNX_RESULT_REQUIRE_INVALID(strict);
  CHECK(strict.errors().front().code == ImageGeom::k_InvalidSpacing);
  CHECK(strict.errors().front().message == fmt::format("Cannot read image geometry 'Invalid Image' from '{}'. Spacing on the Y axis must be finite and greater than zero. Received 0.", file.string()));
  Dream3dImportParameter::AddImageGeometryImportHint(strict.errors());
  CHECK(strict.errors().front().message.find("You can import it with the Read DREAM3D-NX File filter with 'Use Default Origin/Spacing for Invalid Values' enabled.") != std::string::npos);

  // Standalone actions report the use of default values on cold and warm paths, regardless of action mode.
  cache.invalidate(file);
  cache.resetStats();
  const ImportH5ObjectPathsAction action(file, {badGeometry}, true);
  for(const auto mode : {IDataAction::Mode::Preflight, IDataAction::Mode::Execute})
  {
    DataStructure withDefaultValues;
    const auto result = action.apply(withDefaultValues, mode);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(result.warnings().size() == 1);
    CHECK(result.warnings().front().code == 502693);
    unit_test::RequireReaderGeometry(withDefaultValues, badGeometry, {0.0F, 0.0F, 0.0F}, {2.0F, 1.0F, 4.0F});
  }
  CHECK(cache.missCount() == 1);
  CHECK(cache.hitCount() == 1);

  input.data_paths = {badGeometry};
  args.insertOrAssign(ReadDREAM3DFilter::k_ImportFileData, input);
  args.insertOrAssign(ReadDREAM3DFilter::k_UseDefaultGeometryValues_Key, false);
  DataStructure destination;
  const auto preflight = filter.preflight(destination, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflight.output_actions);
  CHECK(preflight.output_actions.errors().front().code == ImageGeom::k_InvalidSpacing);
  CHECK(cache.missCount() == 1);
}

namespace
{
void WriteMalformedRectGridFile(const fs::path& file, bool legacy, int32 errorCode, bool nested = false)
{
  const usize boundsTupleCount = errorCode == RectGridGeom::k_NonscalarBounds ? 2 : 4;
  const usize tupleCount = errorCode == -4006 ? 1 : boundsTupleCount;
  const ShapeType tupleShape{tupleCount};
  const ShapeType componentShape{4 / tupleShape.front()};
  const std::array<float32, 4> validBounds{0.0F, 1.0F, 2.0F, 3.0F};
  auto bounds = validBounds;
  if(errorCode == -4007)
  {
    bounds[2] = 1.0F;
  }
  if(errorCode == -4008)
  {
    bounds[2] = std::numeric_limits<float32>::infinity();
  }
  if(legacy)
  {
    auto hdf = hdf5::H5FileIO::WriteFile(file);
    REQUIRE(hdf.writeStringAttribute("FileVersion", dream3d::k_LegacyFileVersion.str()).valid());
    auto containers = hdf.createGroup("DataContainers");
    REQUIRE(containers.createGroup("Selected").isValid());
    auto container = containers.createGroup("Malformed Grid");
    auto geometry = container.createGroup("_SIMPL_GEOMETRY");
    REQUIRE(geometry.writeStringAttribute("GeometryTypeName", "RectGridGeometry").valid());
    auto dimensions = geometry.createDataset("DIMENSIONS");
    const std::array<int64, 3> dims{3, 3, 3};
    REQUIRE(dimensions.writeSpan<int64>({3}, dims).valid());
    for(const std::string axis : {"xBounds", "yBounds", "zBounds"})
    {
      const bool malformed = axis == "xBounds";
      const auto tuples = malformed ? tupleShape : ShapeType{4};
      const auto components = malformed ? componentShape : ShapeType{1};
      auto dataset = geometry.createDataset(axis);
      REQUIRE(dataset.writeSpan<float32>({tuples.front(), components.front()}, malformed ? bounds : validBounds).valid());
      REQUIRE(dataset.writeVectorAttribute(io_constants::k_TupleShapeTag, tuples).valid());
      REQUIRE(dataset.writeVectorAttribute(io_constants::k_ComponentShapeTag, components).valid());
    }
    return;
  }

  DataStructure source;
  REQUIRE(DataGroup::Create(source, "Selected") != nullptr);
  const auto parentId = nested ? DataObject::OptionalIdType{DataGroup::Create(source, "Parent")->getId()} : DataObject::OptionalIdType{};
  auto* gridPtr = CreateRectGridGeometry(source, "Malformed Grid", parentId);
  auto* xBoundsPtr = unit_test::CreateTestDataArray<float32>(source, "Stored X Bounds", {4}, {1}, gridPtr->getId());
  REQUIRE(xBoundsPtr != nullptr);
  for(usize i = 0; i < 4; ++i)
  {
    (*xBoundsPtr)[i] = static_cast<float32>(i);
  }
  const auto setBounds = gridPtr->setBounds(xBoundsPtr, gridPtr->getYBounds(), gridPtr->getZBounds());
  SIMPLNX_RESULT_REQUIRE_VALID(setBounds);
  const auto write = dream3d::WriteFile(file, source);
  SIMPLNX_RESULT_REQUIRE_VALID(write);

  auto hdf = hdf5::H5FileIO::AppendFile(file);
  auto rootGroup = hdf.openGroup("DataStructure");
  auto gridGroup = nested ? rootGroup.openGroup("Parent").openGroup("Malformed Grid") : rootGroup.openGroup("Malformed Grid");
  auto dataset = gridGroup.openDataset("Stored X Bounds");
  const auto datasetId = dataset.getId();
  REQUIRE(datasetId >= 0);
  REQUIRE(H5Dwrite(datasetId, H5T_NATIVE_FLOAT, H5S_ALL, H5S_ALL, H5P_DEFAULT, bounds.data()) >= 0);
  REQUIRE(H5Adelete(datasetId, io_constants::k_TupleShapeTag.c_str()) >= 0);
  REQUIRE(H5Adelete(datasetId, io_constants::k_ComponentShapeTag.c_str()) >= 0);
  REQUIRE(dataset.writeVectorAttribute(io_constants::k_TupleShapeTag, tupleShape).valid());
  REQUIRE(dataset.writeVectorAttribute(io_constants::k_ComponentShapeTag, componentShape).valid());
}
} // namespace

TEST_CASE("SimplnxCore::ReadDREAM3DFilter: only validates selected rectilinear grids in current and legacy files", "[SimplnxCore][ReadDREAM3DFilter][RectGridGeom]")
{
  const auto file = fs::temp_directory_path() / "SelectedRectGridMetadata.dream3d";
  const bool legacy = GENERATE(false, true);
  const int32 errorCode = GENERATE(-4006, RectGridGeom::k_NonscalarBounds, -4007, -4008);
  CAPTURE(legacy, errorCode);
  WriteMalformedRectGridFile(file, legacy, errorCode);
  auto& cache = dream3d::Dream3dPreflightCache::Instance();
  cache.invalidate(file);

  const DataPath goodPath({"Selected"});
  const DataPath badPath({"Malformed Grid"});
  const auto metadata = cache.fetchSelectableMetadata(file);
  SIMPLNX_RESULT_REQUIRE_VALID(metadata);
  CHECK(metadata.value().data_structure.containsData(goodPath));
  CHECK(metadata.value().data_structure.containsData(badPath));

  auto strict = dream3d::LoadDataStructure(file);
  SIMPLNX_RESULT_REQUIRE_INVALID(strict);
  CHECK(strict.errors().front().code == errorCode);
  CHECK(strict.errors().front().message.find(badPath.toString()) != std::string::npos);
  CHECK(strict.errors().front().message.find(file.string()) != std::string::npos);

  const ReadDREAM3DFilter filter;
  Arguments args;
  args.insertOrAssign(ReadDREAM3DFilter::k_ImportFileData, Dream3dImportParameter::ImportData(file, Dream3dImportParameter::PathImportPolicy::IncludeList, {goodPath}));
  DataStructure selected;
  const auto preflight = filter.preflight(selected, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto execute = filter.execute(selected, args);
  SIMPLNX_RESULT_REQUIRE_VALID(execute.result);
  CHECK(selected.containsData(goodPath));
  CHECK_FALSE(selected.containsData(badPath));

  args.insertOrAssign(ReadDREAM3DFilter::k_ImportFileData, Dream3dImportParameter::ImportData(file, Dream3dImportParameter::PathImportPolicy::IncludeList, {badPath}));
  DataStructure rejected;
  const auto badPreflight = filter.preflight(rejected, args);
  if(errorCode == -4007 || errorCode == -4008)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(badPreflight.output_actions);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(badPreflight.output_actions);
    CHECK(badPreflight.output_actions.errors().front().code == errorCode);
  }
  const auto badExecute = filter.execute(rejected, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(badExecute.result);
  CHECK(badExecute.result.errors().front().code == errorCode);
  CHECK_FALSE(rejected.containsData(badPath));
}

TEST_CASE("SimplnxCore::ImportH5ObjectPathsAction: validates imported grids without inspecting destination grids", "[SimplnxCore][ReadDREAM3DFilter][RectGridGeom]")
{
  const auto file = fs::temp_directory_path() / "ImportIntoExistingRectGrid.dream3d";
  const DataPath importedPath({"Imported Grid"});
  DataStructure source;
  REQUIRE(CreateRectGridGeometry(source, importedPath.getTargetName(), {}) != nullptr);
  const auto write = dream3d::WriteFile(file, source);
  SIMPLNX_RESULT_REQUIRE_VALID(write);

  DataStructure destination;
  auto* existingPtr = CreateRectGridGeometry(destination, "Existing Grid", {});
  REQUIRE(existingPtr != nullptr);
  existingPtr->getXBoundsRef()[1] = 0.0F;
  const ImportH5ObjectPathsAction action(file, source.getAllDataPaths());
  const auto result = action.apply(destination, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  const auto* importedPtr = destination.getDataAs<RectGridGeom>(importedPath);
  REQUIRE(importedPtr != nullptr);
  REQUIRE(importedPtr->getXBounds() != nullptr);
  CHECK(importedPtr->getXBoundsRef()[1] == 1.0F);
  CHECK(existingPtr->getXBoundsRef()[1] == 0.0F);
}

TEST_CASE("SimplnxCore::ReadDREAM3DFilter: strict full reads reject duplicate bounds under HDF5 groups", "[SimplnxCore][ReadDREAM3DFilter][RectGridGeom]")
{
  const bool legacy = GENERATE(false, true);
  CAPTURE(legacy);
  const auto file = fs::temp_directory_path() / "StrictGroupedRectGridMetadata.dream3d";
  WriteMalformedRectGridFile(file, legacy, -4007, !legacy);
  auto& cache = dream3d::Dream3dPreflightCache::Instance();
  cache.invalidate(file);

  // The legacy reader maps each DataContainers entry to a root DataObject.
  const auto gridPath = legacy ? DataPath({"Malformed Grid"}) : DataPath({"Parent", "Malformed Grid"});
  const auto metadata = cache.fetchSelectableMetadata(file);
  SIMPLNX_RESULT_REQUIRE_VALID(metadata);
  CHECK(metadata.value().data_structure.getDataAs<RectGridGeom>(gridPath) != nullptr);

  const auto strict = dream3d::LoadDataStructure(file);
  SIMPLNX_RESULT_REQUIRE_INVALID(strict);
  CHECK(strict.errors().front().code == -4007);
  CHECK(strict.errors().front().message.find("Malformed Grid") != std::string::npos);
  CHECK(strict.errors().front().message.find(file.string()) != std::string::npos);
}
