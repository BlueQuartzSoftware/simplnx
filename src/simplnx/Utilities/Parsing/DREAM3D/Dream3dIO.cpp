#include "Dream3dIO.hpp"
#include "Dream3dIOInternal.hpp"
#include "Dream3dPreflightCache.hpp"
#include "ImageMetadataImport.hpp"

#include "simplnx/Common/Aliases.hpp"
#include "simplnx/Common/AtomicFile.hpp"
#include "simplnx/Common/FileIdentity.hpp"
#include "simplnx/Common/FileReplacement.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/BaseGroup.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/EmptyDataStore.hpp"
#include "simplnx/DataStructure/EmptyListStore.hpp"
#include "simplnx/DataStructure/EmptyStringStore.hpp"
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
#include "simplnx/DataStructure/INeighborList.hpp"
#include "simplnx/DataStructure/IO/Generic/DataIOCollection.hpp"
#include "simplnx/DataStructure/IO/Generic/IDataStoreFormatResolver.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureReader.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureWriter.hpp"
#include "simplnx/DataStructure/IO/HDF5/IDataStoreIO.hpp"
#include "simplnx/DataStructure/IO/HDF5/NeighborListIO.hpp"
#include "simplnx/DataStructure/IO/HDF5/RectGridGeomIO.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/DataStructure/StringStore.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5ErrorPrintingGuard.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5FileIO.hpp"

#include <fmt/format.h>
#include <fmt/std.h> // IWYU pragma: keep (filesystem path formatter)
#include <nlohmann/json.hpp>

#include <algorithm>

#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>

using namespace nx::core;
namespace fs = std::filesystem;

namespace
{
#if SIMPLNX_BUILD_TESTS
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables) Per-thread switch injects one XDMF write or close failure.
thread_local dream3d::XdmfFailure SXdmfFailure = dream3d::XdmfFailure::None;
#endif
constexpr StringLiteralType k_DataStructureGroupTag = "DataStructure";
constexpr StringLiteralType k_LegacyDataStructureGroupTag = "DataContainers";
constexpr StringLiteralType k_FileVersionTag = "FileVersion";
constexpr StringLiteralType k_UserDataFilePathTag = "UserDataFilePath";
constexpr StringLiteralType k_PipelineJsonTag = "Pipeline";
constexpr StringLiteralType k_PipelineNameTag = "Current Pipeline";
constexpr StringLiteralType k_PipelineVersionTag = "Pipeline Version";

constexpr int32_t k_CurrentPipelineVersion = 3;

template <class T>
void PrependWarnings(Result<T>& result, std::vector<Warning>& warnings)
{
  result.warnings().insert(result.warnings().begin(), std::make_move_iterator(warnings.begin()), std::make_move_iterator(warnings.end()));
}

template <class T>
void AppendWarnings(Result<T>& result, std::vector<Warning>& warnings)
{
  result.warnings().insert(result.warnings().end(), std::make_move_iterator(warnings.begin()), std::make_move_iterator(warnings.end()));
}

namespace legacy
{
constexpr StringLiteralType k_DcaTag = "DataContainers";
constexpr StringLiteralType k_GeometryTag = "_SIMPL_GEOMETRY";
constexpr StringLiteralType k_GeometryNameTag = "GeometryName";
constexpr StringLiteralType k_GeometryTypeNameTag = "GeometryTypeName";
constexpr StringLiteralType k_PipelineName = "Pipeline";
constexpr StringLiteralType k_CompDims = "ComponentDimensions";
constexpr StringLiteralType k_TupleDims = "TupleDimensions";

constexpr StringLiteralType k_VertexListName = "SharedVertexList";
constexpr StringLiteralType k_EdgeListName = "SharedEdgeList";
constexpr StringLiteralType k_TriListName = "SharedTriList";
constexpr StringLiteralType k_QuadListName = "SharedQuadList";
constexpr StringLiteralType k_TetraListName = "SharedTetList";
constexpr StringLiteralType k_HexListName = "SharedHexList";
constexpr StringLiteralType k_VerticesName = "Verts";
constexpr StringLiteralType k_XBoundsName = "xBounds";
constexpr StringLiteralType k_YBoundsName = "yBounds";
constexpr StringLiteralType k_ZBoundsName = "zBounds";

constexpr int32 k_LegacyDataArrayH5Code = -7890;
constexpr int32 k_FailedReadingCompDimsCode = -7891;
constexpr int32 k_FailedReadingTupleDimsCode = -7892;
constexpr int32 k_FailedReadingDataArrayDataCode = -7893;
constexpr int32 k_FailedCreatingArrayCode = -7894;
constexpr int32 k_FailedCreatingNeighborListCode = -7895;

namespace geometry_type
{
constexpr StringLiteralType k_ImageGeom = "ImageGeometry";
constexpr StringLiteralType k_EdgeGeom = "EdgeGeometry";
constexpr StringLiteralType k_HexGeom = "HexahedralGeometry";
constexpr StringLiteralType k_QuadGeom = "QuadrilateralGeometry";
constexpr StringLiteralType k_RectGridGeom = "RectGridGeometry";
constexpr StringLiteralType k_TetrahedralGeom = "TetrahedralGeometry";
constexpr StringLiteralType k_TriangleGeom = "TriangleGeometry";
constexpr StringLiteralType k_VertexGeom = "VertexGeometry";
} // namespace geometry_type
} // namespace legacy

std::pair<std::string, usize> GetXdmfTypeAndSize(DataType type)
{
  switch(type)
  {
  case DataType::int8: {
    return {"Char", 1};
  }
  case DataType::int16: {
    return {"Int", 2};
  }
  case DataType::int32: {
    return {"Int", 4};
  }
  case DataType::int64: {
    return {"Int", 8};
  }
  case DataType::uint8: {
    return {"UChar", 1};
  }
  case DataType::uint16: {
    return {"UInt", 2};
  }
  case DataType::uint32: {
    return {"UInt", 4};
  }
  case DataType::uint64: {
    return {"UInt", 8};
  }
  case DataType::float32: {
    return {"Float", 4};
  }
  case DataType::float64: {
    return {"Float", 8};
  }
  case DataType::boolean: {
    return {"UChar", 1};
  }
  }
  throw std::runtime_error("GetXdmfTypeAndSize: invalid DataType");
}

void WriteGeomXdmf(std::ostream& out, const ImageGeom& imageGeom, std::string_view /*hdf5FilePath*/)
{
  std::string name = imageGeom.getName();

  SizeVec3Type dims = imageGeom.getDimensions();
  FloatVec3Type spacing = imageGeom.getSpacing();
  FloatVec3Type origin = imageGeom.getOrigin();

  std::array<int64, 3> volDims = {static_cast<int64>(dims.getX()), static_cast<int64>(dims.getY()), static_cast<int64>(dims.getZ())};

  out << "  <!-- *************** START OF " << name << " *************** -->"
      << "\n";
  out << "  <Grid Name=\"" << name << R"(" GridType="Uniform">)"
      << "\n";
  out << R"(    <Topology TopologyType="3DCoRectMesh" Dimensions=")" << volDims[2] + 1 << " " << volDims[1] + 1 << " " << volDims[0] + 1 << " \"></Topology>"
      << "\n";
  out << "    <Geometry Type=\"ORIGIN_DXDYDZ\">"
      << "\n";
  out << "      <!-- Origin  Z, Y, X -->"
      << "\n";
  out << R"(      <DataItem Format="XML" Dimensions="3">)" << origin[2] << " " << origin[1] << " " << origin[0] << "</DataItem>"
      << "\n";
  out << "      <!-- DxDyDz (Spacing/Spacing) Z, Y, X -->"
      << "\n";
  out << R"(      <DataItem Format="XML" Dimensions="3">)" << spacing[2] << " " << spacing[1] << " " << spacing[0] << "</DataItem>"
      << "\n";
  out << "    </Geometry>"
      << "\n";
}

void WriteGeomXdmf(std::ostream& out, const RectGridGeom& rectGridGeom, std::string_view hdf5FilePath)
{
  std::string name = rectGridGeom.getName();

  SizeVec3Type dims = rectGridGeom.getDimensions();
  const Float32ArrayType* xBoundsPtr = rectGridGeom.getXBounds();
  const Float32ArrayType* yBoundsPtr = rectGridGeom.getYBounds();
  const Float32ArrayType* zBoundsPtr = rectGridGeom.getZBounds();
  if(xBoundsPtr == nullptr || yBoundsPtr == nullptr || zBoundsPtr == nullptr)
  {
    return;
  }
  DataPath xBoundsPath = xBoundsPtr->getDataPaths().at(0);
  DataPath yBoundsPath = yBoundsPtr->getDataPaths().at(0);
  DataPath zBoundsPath = zBoundsPtr->getDataPaths().at(0);

  std::array<int64, 3> volDims = {static_cast<int64>(dims.getX()), static_cast<int64>(dims.getY()), static_cast<int64>(dims.getZ())};

  out << "  <!-- *************** START OF " << name << " *************** -->"
      << "\n";
  out << "  <Grid Name=\"" << name << R"(" GridType="Uniform">)"
      << "\n";
  out << R"(    <Topology TopologyType="3DRectMesh" Dimensions=")" << volDims[2] + 1 << " " << volDims[1] + 1 << " " << volDims[0] + 1 << " \"></Topology>"
      << "\n";
  out << "    <Geometry Type=\"VxVyVz\">"
      << "\n";
  out << R"(    <DataItem Format="HDF" Dimensions=")" << xBoundsPtr->getNumberOfTuples() << R"(" NumberType="Float" Precision="4">)"
      << "\n";
  out << "      " << hdf5FilePath << ":/DataStructure/" << xBoundsPath.toString() << "\n";
  out << "    </DataItem>"
      << "\n";
  out << R"(    <DataItem Format="HDF" Dimensions=")" << yBoundsPtr->getNumberOfTuples() << R"(" NumberType="Float" Precision="4">)"
      << "\n";
  out << "      " << hdf5FilePath << ":/DataStructure/" << yBoundsPath.toString() << "\n";
  out << "    </DataItem>"
      << "\n";
  out << R"(    <DataItem Format="HDF" Dimensions=")" << zBoundsPtr->getNumberOfTuples() << R"(" NumberType="Float" Precision="4">)"
      << "\n";
  out << "      " << hdf5FilePath << ":/DataStructure/" << zBoundsPath.toString() << "\n";
  out << "    </DataItem>"
      << "\n";
  out << "    </Geometry>"
      << "\n";
}

void WriteGeomXdmf(std::ostream& out, const VertexGeom& vertexGeom, std::string_view hdf5FilePath)
{
  std::string name = vertexGeom.getName();
  usize numVerts = vertexGeom.getNumberOfVertices();
  if(numVerts == 0)
  {
    return;
  }
  DataPath verticesPath = vertexGeom.getVerticesRef().getDataPaths().at(0);

  DataPath geomPath = vertexGeom.getDataPaths().at(0);

  out << "  <!-- *************** START OF " << name << " *************** -->"
      << "\n";
  out << "  <Grid Name=\"" << name << R"(" GridType="Uniform">)"
      << "\n";

  out << R"(    <Topology TopologyType="Polyvertex" NumberOfElements=")" << numVerts << "\">"
      << "\n";
  out << R"(      <DataItem Format="HDF" NumberType="Int" Dimensions=")" << numVerts << "\">"
      << "\n";
  out << "        " << hdf5FilePath << ":/DataStructure/" << geomPath.toString() << "/_VertexIndices"
      << "\n";
  out << "      </DataItem>"
      << "\n";
  out << "    </Topology>"
      << "\n";

  out << "    <Geometry Type=\"XYZ\">"
      << "\n";
  out << R"(      <DataItem Format="HDF"  Dimensions=")" << numVerts << R"( 3" NumberType="Float" Precision="4">)"
      << "\n";
  out << "        " << hdf5FilePath << ":/DataStructure/" << verticesPath.toString() << "\n";
  out << "      </DataItem>"
      << "\n";
  out << "    </Geometry>"
      << "\n";
  out << ""
      << "\n";
}

void WriteGeomXdmf(std::ostream& out, const EdgeGeom& edgeGeom, std::string_view hdf5FilePath)
{
  std::string name = edgeGeom.getName();
  usize numEdges = edgeGeom.getNumberOfCells();
  usize numVerts = edgeGeom.getNumberOfVertices();
  if(numEdges == 0 || numVerts == 0)
  {
    return;
  }

  DataPath edgesPath = edgeGeom.getEdgesRef().getDataPaths().at(0);
  DataPath verticesPath = edgeGeom.getVerticesRef().getDataPaths().at(0);

  out << "  <!-- *************** START OF " << name << " *************** -->"
      << "\n";
  out << "  <Grid Name=\"" << name << R"(" GridType="Uniform">)"
      << "\n";
  out << R"(    <Topology TopologyType="Polyline" NodesPerElement="2" NumberOfElements=")" << numEdges << "\">"
      << "\n";
  out << R"(      <DataItem Format="HDF" NumberType="Int" Dimensions=")" << numEdges << " 2\">"
      << "\n";
  out << "        " << hdf5FilePath << ":/DataStructure/" << edgesPath.toString() << "\n";
  out << "      </DataItem>"
      << "\n";
  out << "    </Topology>"
      << "\n";
  out << "    <Geometry Type=\"XYZ\">"
      << "\n";
  out << R"(      <DataItem Format="HDF"  Dimensions=")" << numVerts << R"( 3" NumberType="Float" Precision="4">)"
      << "\n";
  out << "        " << hdf5FilePath << ":/DataStructure/" << verticesPath.toString() << "\n";
  out << "      </DataItem>"
      << "\n";
  out << "    </Geometry>"
      << "\n";
  out << ""
      << "\n";
}

void WriteGeomXdmf(std::ostream& out, const TriangleGeom& triangleGeom, std::string_view hdf5FilePath)
{
  std::string name = triangleGeom.getName();
  usize numFaces = triangleGeom.getNumberOfFaces();
  usize numVerts = triangleGeom.getNumberOfVertices();
  if(numFaces == 0 || numVerts == 0)
  {
    return;
  }

  DataPath facesPath = triangleGeom.getFacesRef().getDataPaths().at(0);
  DataPath verticesPath = triangleGeom.getVerticesRef().getDataPaths().at(0);

  out << "  <!-- *************** START OF " << name << " *************** -->"
      << "\n";
  out << "  <Grid Name=\"" << name << R"(" GridType="Uniform">)"
      << "\n";
  out << R"(    <Topology TopologyType="Triangle" NumberOfElements=")" << numFaces << "\">"
      << "\n";
  out << R"(      <DataItem Format="HDF" NumberType="Int" Dimensions=")" << numFaces << " 3\">"
      << "\n";
  out << "        " << hdf5FilePath << ":/DataStructure/" << facesPath.toString() << "\n";
  out << "      </DataItem>"
      << "\n";
  out << "    </Topology>"
      << "\n";
  out << "    <Geometry Type=\"XYZ\">"
      << "\n";
  out << R"(      <DataItem Format="HDF"  Dimensions=")" << numVerts << R"( 3" NumberType="Float" Precision="4">)"
      << "\n";
  out << "        " << hdf5FilePath << ":/DataStructure/" << verticesPath.toString() << "\n";
  out << "      </DataItem>"
      << "\n";
  out << "    </Geometry>"
      << "\n";
  out << ""
      << "\n";
}

void WriteGeomXdmf(std::ostream& out, const QuadGeom& quadGeom, std::string_view hdf5FilePath)
{
  std::string name = quadGeom.getName();
  usize numFaces = quadGeom.getNumberOfFaces();
  usize numVerts = quadGeom.getNumberOfVertices();
  if(numFaces == 0 || numVerts == 0)
  {
    return;
  }
  DataPath facesPath = quadGeom.getFacesRef().getDataPaths().at(0);
  DataPath verticesPath = quadGeom.getVerticesRef().getDataPaths().at(0);

  out << "  <!-- *************** START OF " << name << " *************** -->"
      << "\n";
  out << "  <Grid Name=\"" << name << R"(" GridType="Uniform">)"
      << "\n";
  out << R"(    <Topology TopologyType="Quadrilateral" NumberOfElements=")" << numFaces << "\">"
      << "\n";
  out << R"(      <DataItem Format="HDF" NumberType="Int" Dimensions=")" << numFaces << " 4\">"
      << "\n";
  out << "        " << hdf5FilePath << ":/DataStructure/" << facesPath.toString() << "\n";
  out << "      </DataItem>"
      << "\n";
  out << "    </Topology>"
      << "\n";
  out << "    <Geometry Type=\"XYZ\">"
      << "\n";
  out << R"(      <DataItem Format="HDF"  Dimensions=")" << numVerts << R"( 3" NumberType="Float" Precision="4">)"
      << "\n";
  out << "        " << hdf5FilePath << ":/DataStructure/" << verticesPath.toString() << "\n";
  out << "      </DataItem>"
      << "\n";
  out << "    </Geometry>"
      << "\n";
  out << ""
      << "\n";
}

void WriteGeomXdmf(std::ostream& out, const TetrahedralGeom& tetrahedralGeom, std::string_view hdf5FilePath)
{
  std::string name = tetrahedralGeom.getName();
  usize numPolyhedra = tetrahedralGeom.getNumberOfPolyhedra();
  usize numVerts = tetrahedralGeom.getNumberOfVertices();
  if(numPolyhedra == 0 || numVerts == 0)
  {
    return;
  }
  DataPath polyhedraPath = tetrahedralGeom.getPolyhedraRef().getDataPaths().at(0);
  DataPath verticesPath = tetrahedralGeom.getVerticesRef().getDataPaths().at(0);

  out << "  <!-- *************** START OF " << name << " *************** -->"
      << "\n";
  out << "  <Grid Name=\"" << name << R"(" GridType="Uniform">)"
      << "\n";
  out << R"(    <Topology TopologyType="Tetrahedron" NumberOfElements=")" << numPolyhedra << "\">"
      << "\n";
  out << R"(      <DataItem Format="HDF" NumberType="Int" Dimensions=")" << numPolyhedra << " 4\">"
      << "\n";
  out << "        " << hdf5FilePath << ":/DataStructure/" << polyhedraPath.toString() << "\n";
  out << "      </DataItem>"
      << "\n";
  out << "    </Topology>"
      << "\n";
  out << "    <Geometry Type=\"XYZ\">"
      << "\n";
  out << R"(      <DataItem Format="HDF"  Dimensions=")" << numVerts << R"( 3" NumberType="Float" Precision="4">)"
      << "\n";
  out << "        " << hdf5FilePath << ":/DataStructure/" << verticesPath.toString() << "\n";
  out << "      </DataItem>"
      << "\n";
  out << "    </Geometry>"
      << "\n";
  out << ""
      << "\n";
}

void WriteGeomXdmf(std::ostream& out, const HexahedralGeom& hexhedralGeom, std::string_view hdf5FilePath)
{
  std::string name = hexhedralGeom.getName();
  usize numPolyhedra = hexhedralGeom.getNumberOfPolyhedra();
  usize numVerts = hexhedralGeom.getNumberOfVertices();
  if(numPolyhedra == 0 || numVerts == 0)
  {
    return;
  }
  DataPath polyhedraPath = hexhedralGeom.getPolyhedraRef().getDataPaths().at(0);
  DataPath verticesPath = hexhedralGeom.getVerticesRef().getDataPaths().at(0);

  out << "  <!-- *************** START OF " << name << " *************** -->"
      << "\n";
  out << "  <Grid Name=\"" << name << R"(" GridType="Uniform">)"
      << "\n";
  out << R"(    <Topology TopologyType="Hexahedron" NumberOfElements=")" << numPolyhedra << "\">"
      << "\n";
  out << R"(      <DataItem Format="HDF" NumberType="Int" Dimensions=")" << numPolyhedra << " 8\">"
      << "\n";
  out << "        " << hdf5FilePath << ":/DataStructure/" << polyhedraPath.toString() << "\n";
  out << "      </DataItem>"
      << "\n";
  out << "    </Topology>"
      << "\n";
  out << "    <Geometry Type=\"XYZ\">"
      << "\n";
  out << R"(      <DataItem Format="HDF"  Dimensions=")" << numVerts << R"( 3" NumberType="Float" Precision="4">)"
      << "\n";
  out << "        " << hdf5FilePath << ":/DataStructure/" << verticesPath.toString() << "\n";
  out << "      </DataItem>"
      << "\n";
  out << "    </Geometry>"
      << "\n";
  out << ""
      << "\n";
}

void WriteXdmfHeader(std::ostream& out)
{
  out << "<?xml version=\"1.0\"?>"
      << "\n";
  out << "<!DOCTYPE Xdmf SYSTEM \"Xdmf.dtd\"[]>"
      << "\n";
  out << R"(<Xdmf xmlns:xi="http://www.w3.org/2003/XInclude" Version="2.2">)"
      << "\n";
  out << " <Domain>"
      << "\n";
}

void WriteXdmfFooter(std::ostream& xdmf)
{
  xdmf << " </Domain>"
       << "\n";
  xdmf << "</Xdmf>"
       << "\n";
}

std::string GetXdmfArrayType(usize numComp)
{
  switch(numComp)
  {
  case 1:
  // we are assuming a component of 2 is for scalars on either side of a single object (ie faceIds)
  case 2: {
    return "Scalar";
  }
  case 3:
  case 6: {
    return "Vector";
  }
  case 9: {
    return "Tensor";
  }
  default: {
    return "";
  }
  }
}

void WriteXdmfAttributeDataHelper(std::ostream& out, usize numComp, std::string_view attrType, std::string_view /*dataContainerName*/, const IDataArray& array, std::string_view centering,
                                  usize precision, std::string_view xdmfTypeName, std::string_view hdf5FilePath)
{
  std::string arrayName = array.getName();

  DataPath arrayPath = array.getDataPaths().at(0);

  std::string hdf5DatasetPath = fmt::format("{}:/DataStructure/{}", hdf5FilePath, arrayPath.toString());

  if(numComp == 1 || numComp == 3 || numComp == 9)
  {
    const auto tupleDims = array.getTupleShape();
    const auto dimStr = fmt::format("{} {}", fmt::join(tupleDims.crbegin(), tupleDims.crend(), " "), numComp);
    out << "    <Attribute Name=\"" << arrayName << "\" ";
    out << "AttributeType=\"" << attrType << "\" ";
    out << "Center=\"" << centering << "\">"
        << "\n";
    // Open the <DataItem> Tag
    out << R"(      <DataItem Format="HDF" Dimensions=")" << dimStr << "\" ";
    out << "NumberType=\"" << xdmfTypeName << "\" "
        << "Precision=\"" << precision << "\" >"
        << "\n";
    out << "        " << hdf5DatasetPath << "\n";
    out << "      </DataItem>"
        << "\n";
    out << "    </Attribute>"
        << "\n";
  }
  else if(numComp == 2 || numComp == 6)
  {
    // HDF5 stores all tuple axes first, followed by all component axes.
    auto dimensions = array.getTupleShape();
    const usize tupleRank = dimensions.size();
    const auto components = array.getComponentShape();
    dimensions.insert(dimensions.end(), components.begin(), components.end());

    // A product of two or six has exactly one even factor. Split that component axis.
    auto count = dimensions;
    auto split = std::find_if(count.begin() + tupleRank, count.end(), [](usize extent) { return extent % 2 == 0; });
    *split /= 2;
    const usize componentAxis = std::distance(count.begin(), split);
    ShapeType start(dimensions.size(), 0);
    const ShapeType stride(dimensions.size(), 1);
    const auto slabShape = fmt::format("{}", fmt::join(count, " "));
    for(usize feature = 0; feature < 2; ++feature)
    {
      start[componentAxis] = feature * count[componentAxis];
      const auto name = fmt::format("{} (Feature {})", arrayName, feature);
      out << fmt::format("    <Attribute Name=\"{}\" AttributeType=\"{}\" Center=\"{}\">\n", name, attrType, centering);
      out << fmt::format("      <DataItem ItemType=\"HyperSlab\" Dimensions=\"{}\" Type=\"HyperSlab\" Name=\"{}\" >\n", slabShape, name);
      out << fmt::format("        <DataItem Dimensions=\"3 {}\" Format=\"XML\" >\n", dimensions.size());
      out << fmt::format("          {}\n          {}\n", fmt::join(start, " "), fmt::join(stride, " "));
      out << "          " << slabShape << " </DataItem>\n";
      out << fmt::format("        <DataItem Format=\"HDF\" Dimensions=\"{}\" NumberType=\"{}\" Precision=\"{}\" >\n", fmt::join(dimensions, " "), xdmfTypeName, precision);
      out << "          " << hdf5DatasetPath << "\n";
      out << "        </DataItem>\n      </DataItem>\n    </Attribute>\n";
    }
  }
}

void WriteXdmfGeomFooter(std::ostream& xdmf, std::string_view geomName)
{
  xdmf << "  </Grid>"
       << "\n";
  xdmf << "  <!-- *************** END OF " << geomName << " *************** -->"
       << "\n";
}

void WriteXdmfAttributeMatrix(std::ostream& out, const AttributeMatrix& attributeMatrix, std::string_view geomName, std::string_view hdf5FilePath, std::string_view centering)
{
  for(const auto& [arrayId, arrayObject] : attributeMatrix)
  {
    const auto* dataArrayPtr = dynamic_cast<const IDataArray*>(arrayObject.get());
    if(dataArrayPtr == nullptr)
    {
      continue;
    }
    usize numComp = dataArrayPtr->getNumberOfComponents();
    DataType dataType = dataArrayPtr->getDataType();
    auto [xdmfTypeName, precision] = GetXdmfTypeAndSize(dataType);
    std::string attrType = GetXdmfArrayType(numComp);
    WriteXdmfAttributeDataHelper(out, numComp, attrType, geomName, *dataArrayPtr, centering, precision, xdmfTypeName, hdf5FilePath);
  }
}

void WriteXdmfGridGeometry(std::ostream& out, const IGridGeometry& gridGeometry, std::string_view geomName, std::string_view hdf5FilePath)
{
  const AttributeMatrix* cellDataPtr = gridGeometry.getCellData();
  if(cellDataPtr == nullptr)
  {
    return;
  }
  WriteXdmfAttributeMatrix(out, *cellDataPtr, geomName, hdf5FilePath, "Cell");
}

void WriteXdmfNodeGeometry0D(std::ostream& out, const INodeGeometry0D& nodeGeom0D, std::string_view geomName, std::string_view hdf5FilePath)
{
  const AttributeMatrix* vertexDataPtr = nodeGeom0D.getVertexAttributeMatrix();
  if(vertexDataPtr == nullptr)
  {
    return;
  }
  WriteXdmfAttributeMatrix(out, *vertexDataPtr, geomName, hdf5FilePath, "Node");
}

void WriteXdmfNodeGeometry1D(std::ostream& out, const INodeGeometry1D& nodeGeom1D, std::string_view geomName, std::string_view hdf5FilePath)
{
  WriteXdmfNodeGeometry0D(out, nodeGeom1D, geomName, hdf5FilePath);

  const AttributeMatrix* edgeDataPtr = nodeGeom1D.getEdgeAttributeMatrix();
  if(edgeDataPtr == nullptr)
  {
    return;
  }
  WriteXdmfAttributeMatrix(out, *edgeDataPtr, geomName, hdf5FilePath, "Cell");
}

void WriteXdmfNodeGeometry2D(std::ostream& out, const INodeGeometry2D& nodeGeom2D, std::string_view geomName, std::string_view hdf5FilePath)
{
  WriteXdmfNodeGeometry1D(out, nodeGeom2D, geomName, hdf5FilePath);

  const AttributeMatrix* faceDataPtr = nodeGeom2D.getFaceAttributeMatrix();
  if(faceDataPtr == nullptr)
  {
    return;
  }
  WriteXdmfAttributeMatrix(out, *faceDataPtr, geomName, hdf5FilePath, "Cell");
}

void WriteXdmfNodeGeometry3D(std::ostream& out, const INodeGeometry3D& nodeGeom3D, std::string_view geomName, std::string_view hdf5FilePath)
{
  WriteXdmfNodeGeometry2D(out, nodeGeom3D, geomName, hdf5FilePath);

  const AttributeMatrix* polyhedraDataPtr = nodeGeom3D.getPolyhedraAttributeMatrix();
  if(polyhedraDataPtr == nullptr)
  {
    return;
  }
  WriteXdmfAttributeMatrix(out, *polyhedraDataPtr, geomName, hdf5FilePath, "Cell");
}

void WriteXdmf(std::ostream& out, const DataStructure& dataStructure, std::string_view hdf5FilePath)
{
  WriteXdmfHeader(out);

  for(const auto& [identifier, object] : dataStructure)
  {
    const auto* geometryPtr = dynamic_cast<const IGeometry*>(object.get());
    if(geometryPtr == nullptr)
    {
      continue;
    }

    std::string geomName = geometryPtr->getName();

    IGeometry::Type geomType = geometryPtr->getGeomType();

    switch(geomType)
    {
    case IGeometry::Type::Image: {
      const auto& imageGeom = dynamic_cast<const ImageGeom&>(*object);
      WriteGeomXdmf(out, imageGeom, hdf5FilePath);
      WriteXdmfGridGeometry(out, imageGeom, geomName, hdf5FilePath);
      break;
    }
    case IGeometry::Type::RectGrid: {
      const auto& rectGridGeom = dynamic_cast<const RectGridGeom&>(*object);
      WriteGeomXdmf(out, rectGridGeom, hdf5FilePath);
      WriteXdmfGridGeometry(out, rectGridGeom, geomName, hdf5FilePath);
      break;
    }
    case IGeometry::Type::Vertex: {
      const auto& vertexGeom = dynamic_cast<const VertexGeom&>(*object);
      WriteGeomXdmf(out, vertexGeom, hdf5FilePath);
      WriteXdmfNodeGeometry0D(out, vertexGeom, geomName, hdf5FilePath);
      break;
    }
    case IGeometry::Type::Edge: {
      const auto& edgeGeom = dynamic_cast<const EdgeGeom&>(*object);
      WriteGeomXdmf(out, edgeGeom, hdf5FilePath);
      WriteXdmfNodeGeometry1D(out, edgeGeom, geomName, hdf5FilePath);
      break;
    }
    case IGeometry::Type::Triangle: {
      const auto& triangleGeom = dynamic_cast<const TriangleGeom&>(*object);
      WriteGeomXdmf(out, triangleGeom, hdf5FilePath);
      WriteXdmfNodeGeometry2D(out, triangleGeom, geomName, hdf5FilePath);
      break;
    }
    case IGeometry::Type::Quad: {
      const auto& quadGeom = dynamic_cast<const QuadGeom&>(*object);
      WriteGeomXdmf(out, quadGeom, hdf5FilePath);
      WriteXdmfNodeGeometry2D(out, quadGeom, geomName, hdf5FilePath);
      break;
    }
    case IGeometry::Type::Tetrahedral: {
      const auto& tetrahedralGeom = dynamic_cast<const TetrahedralGeom&>(*object);
      WriteGeomXdmf(out, tetrahedralGeom, hdf5FilePath);
      WriteXdmfNodeGeometry3D(out, tetrahedralGeom, geomName, hdf5FilePath);
      break;
    }
    case IGeometry::Type::Hexahedral: {
      const auto& hexahedralGeom = dynamic_cast<const HexahedralGeom&>(*object);
      WriteGeomXdmf(out, hexahedralGeom, hdf5FilePath);
      WriteXdmfNodeGeometry3D(out, hexahedralGeom, geomName, hdf5FilePath);
      break;
    }
    }

    WriteXdmfGeomFooter(out, geomName);
  }

  WriteXdmfFooter(out);
}
} // namespace

#if SIMPLNX_BUILD_TESTS
void dream3d::SetXdmfFailureForTesting(XdmfFailure failure)
{
  SXdmfFailure = failure;
}
#endif

Result<> dream3d::WriteXdmf(const fs::path& filePath, const DataStructure& dataStructure, std::string_view hdf5FilePath)
{
  constexpr int32 k_XdmfOpenError = -6062;
  constexpr int32 k_XdmfWriteError = -6063;
  constexpr int32 k_XdmfCloseError = -6064;
#if SIMPLNX_BUILD_TESTS
  const auto failure = std::exchange(SXdmfFailure, XdmfFailure::None);
#endif
  std::ofstream file(filePath);
  if(!file.is_open())
  {
    return MakeErrorResult(k_XdmfOpenError, fmt::format("Cannot open the XDMF file '{}' for writing. Check that the folder exists and that you have write permission.", filePath));
  }

  ::WriteXdmf(file, dataStructure, hdf5FilePath);
  file.flush();
#if SIMPLNX_BUILD_TESTS
  if(failure == XdmfFailure::Write)
  {
    file.setstate(std::ios_base::badbit);
  }
#endif
  if(file.fail())
  {
    return MakeErrorResult(k_XdmfWriteError, fmt::format("Cannot write the XDMF file '{}'. Check the free disk space.", filePath));
  }

  file.close();
#if SIMPLNX_BUILD_TESTS
  if(failure == XdmfFailure::Close)
  {
    file.setstate(std::ios_base::failbit);
  }
#endif
  if(file.fail())
  {
    return MakeErrorResult(k_XdmfCloseError, fmt::format("Cannot close the XDMF file '{}'. The file may be incomplete. Check the free disk space.", filePath));
  }
  return {};
}

dream3d::FileVersionType dream3d::GetFileVersion(const fs::path& path)
{
  auto fileReader = hdf5::H5FileIO::ReadFile(path);
  return GetFileVersion(fileReader);
}

dream3d::FileVersionType dream3d::GetFileVersion(const nx::core::hdf5::H5FileIO& fileReader)
{
  auto versionResult = fileReader.readStringAttribute(k_FileVersionTag.str());
  if(versionResult.invalid())
  {
    return versionResult.errors()[0].message;
  }
  return std::move(versionResult.value());
}

dream3d::PipelineVersionType dream3d::GetPipelineVersion(const nx::core::hdf5::H5FileIO& fileReader)
{
  auto pipelineGroup = fileReader.openGroup(k_PipelineJsonTag);
  auto valueResult = pipelineGroup.readScalarAttribute<int32>(k_PipelineVersionTag);
  if(valueResult.invalid())
  {
    return k_InvalidPipelineVersion;
  }
  return valueResult.value();
}

namespace
{
Result<DataStructure> ImportDataStructureV8(const nx::core::hdf5::H5FileIO& fileReader, bool preflight)
{
  return hdf5::DataStructureReader::ReadFile(fileReader, preflight);
}

/**
 * @brief Creates one typed legacy DataArray.
 * @tparam T Specifies the array scalar type.
 * @param dataStructure Receives the array.
 * @param parentId Specifies the parent object.
 * @param dataArrayReader Provides dataset metadata and values.
 * @param tDims Specifies tuple dimensions.
 * @param cDims Specifies component dimensions.
 * @param preflight Creates an EmptyDataStore when true.
 * @return Created array pointer or read/creation error.
 */
template <typename T>
Result<IDataArray*> CreateLegacyDataArray(DataStructure& dataStructure, DataObject::IdType parentId, const hdf5::H5DatasetIO& dataArrayReader, const std::vector<usize>& tDims,
                                          const std::vector<usize>& cDims, bool preflight = false)
{
  using DataArrayType = DataArray<T>;
  const std::string daName = dataArrayReader.getName();
  DataArrayType* dataArrayPtr = nullptr;

  if(preflight)
  {
    auto plannedResult = DataArrayType::CreatePlanned(dataStructure, daName, tDims, cDims, "", parentId);
    if(plannedResult.invalid())
    {
      return ConvertInvalidResult<IDataArray*>(std::move(plannedResult));
    }
    dataArrayPtr = plannedResult.value();
  }
  else
  {
    auto dataStore = std::make_unique<DataStore<T>>(tDims, cDims, static_cast<T>(0));
    auto dataSpan = dataStore->createSpan();
    Result<> result = dataArrayReader.readIntoSpan(dataSpan);
    if(result.invalid())
    {
      std::string ss = fmt::format("Error reading HDF5 Data set: {}", dataArrayReader.getName());
      return nx::core::MakeErrorResult<IDataArray*>(legacy::k_FailedReadingDataArrayDataCode, ss);
    }
    dataArrayPtr = DataArray<T>::Create(dataStructure, daName, std::move(dataStore), parentId);
  }

  if(nullptr == dataArrayPtr)
  {
    std::string ss = fmt::format("Failed to create DataArray: '{}'", daName);
    return nx::core::MakeErrorResult<IDataArray*>(legacy::k_FailedCreatingArrayCode, ss);
  }

  return {dataArrayPtr};
}

/**
 * @brief Reads legacy tuple and component dimensions.
 * @param dataArrayReader Provides legacy attributes.
 * @param tDims Receives tuple dimensions in NX order.
 * @param cDims Receives component dimensions.
 * @return Attribute read error or success.
 */
Result<> ReadLegacyDataArrayDims(const nx::core::hdf5::H5DatasetIO& dataArrayReader, std::vector<usize>& tDims, std::vector<usize>& cDims)
{
  Result<std::vector<usize>> cDimsResult = dataArrayReader.readVectorAttribute<usize>(legacy::k_CompDims);
  if(cDimsResult.invalid())
  {
    return ConvertResult<std::vector<usize>>(std::move(cDimsResult));
  }
  cDims = std::move(cDimsResult.value());

  auto tDimsResult = dataArrayReader.readVectorAttribute<usize>(legacy::k_TupleDims);
  if(tDimsResult.invalid())
  {
    return ConvertResult<std::vector<usize>>(std::move(tDimsResult));
  }
  tDims = std::move(tDimsResult.value());

  // SIMPL stores tuple dimensions in the reverse of NX order.
  std::ranges::reverse(tDims);

  return {};
}

/**
 * @brief Checks the string count against the parent Attribute Matrix.
 * @param attributeMatrix Parent Attribute Matrix, or nullptr for other parent types.
 * @param arrayName Identifies the legacy string array.
 * @param stringCount Number of strings read from the file.
 * @return Error -4210430 if the counts differ. Otherwise, a valid result.
 */
Result<> ValidateLegacyStringCount(const AttributeMatrix* attributeMatrix, const std::string& arrayName, usize stringCount)
{
  if(attributeMatrix != nullptr && stringCount != attributeMatrix->getNumberOfTuples())
  {
    return MakeErrorResult(-4210430, fmt::format("Cannot import legacy string array '{}'. The file has {} strings, but the Attribute Matrix has {} tuples. "
                                                 "Correct the file so the string count equals the Attribute Matrix tuple count.",
                                                 arrayName, stringCount, attributeMatrix->getNumberOfTuples()));
  }
  return {};
}

Result<> ReadLegacyStringArray(DataStructure& dataStructure, const nx::core::hdf5::H5DatasetIO& dataArrayReader, DataObject::IdType parentId, bool preflight = false)
{
  const std::string daName = dataArrayReader.getName();

  if(preflight)
  {
    ShapeType tDims;
    ShapeType cDims;
    auto result = ReadLegacyDataArrayDims(dataArrayReader, tDims, cDims);
    if(result.invalid())
    {
      return result;
    }

    auto* stringArrayPtr = StringArray::CreateWithStore(dataStructure, daName, std::make_shared<EmptyStringStore>(tDims), std::nullopt, parentId);
    if(stringArrayPtr == nullptr)
    {
      return MakeErrorResult(-4210429, fmt::format("Failed to create legacy StringArray '{}' during metadata import.", daName));
    }
  }
  else
  {
    const std::vector<std::string> strings = dataArrayReader.readAsVectorOfStrings();
    auto countResult = ValidateLegacyStringCount(dataStructure.getDataAs<AttributeMatrix>(parentId), daName, strings.size());
    if(countResult.invalid())
    {
      return countResult;
    }
    if(StringArray::CreateWithValues(dataStructure, daName, ShapeType{strings.size()}, strings, parentId) == nullptr)
    {
      return MakeErrorResult(-4210431,
                             fmt::format("Cannot import legacy string array '{}' with {} strings. Check that its name is unique and its parent allows string arrays.", daName, strings.size()));
    }
  }
  return {};
}

Result<> FinishImportingLegacyStringArray(DataStructure& dataStructure, const nx::core::hdf5::H5DatasetIO& dataArrayReader, const DataPath& dataPath)
{
  auto* existingArrayPtr = dataStructure.getDataAs<StringArray>(dataPath);
  if(existingArrayPtr == nullptr)
  {
    return MakeErrorResult(-4210428, fmt::format("Failed to finish importing legacy StringArray at path '{}'. Imported StringArray not found.", dataPath.toString()));
  }

  const std::vector<std::string> strings = dataArrayReader.readAsVectorOfStrings();
  auto countResult = ValidateLegacyStringCount(dataStructure.getDataAs<AttributeMatrix>(dataPath.getParent()), existingArrayPtr->getName(), strings.size());
  if(countResult.invalid())
  {
    return countResult;
  }
  ShapeType tupShape = existingArrayPtr->getTupleShape();
  // Outside an Attribute Matrix, legacy string counts can differ from TupleDimensions.
  // These arrays retain the string count when their metadata differs.
  if(existingArrayPtr->getNumberOfTuples() != strings.size())
  {
    tupShape = ShapeType{strings.size()};
  }

  existingArrayPtr->setStore(std::make_shared<StringStore>(strings, tupShape));

  return {};
}

Result<IDataArray*> ReadLegacyDataArray(DataStructure& dataStructure, const nx::core::hdf5::H5DatasetIO& dataArrayReader, DataObject::IdType parentId, bool preflight = false)
{
  auto dataTypeResult = dataArrayReader.getDataType();
  if(dataTypeResult.invalid())
  {
    return ConvertInvalidResult<IDataArray*>(std::move(dataTypeResult));
  }
  auto dataType = dataTypeResult.value();

  ShapeType tDims;
  ShapeType cDims;
  Result<> dimsResult = ReadLegacyDataArrayDims(dataArrayReader, tDims, cDims);
  if(dimsResult.invalid())
  {
    return ConvertInvalidResult<IDataArray*>(std::move(dimsResult));
  }

  Result<IDataArray*> daResult;
  switch(dataType)
  {
  case DataType::float32:
    daResult = CreateLegacyDataArray<float32>(dataStructure, parentId, dataArrayReader, tDims, cDims, preflight);
    break;
  case DataType::float64:
    daResult = CreateLegacyDataArray<float64>(dataStructure, parentId, dataArrayReader, tDims, cDims, preflight);
    break;
  case DataType::int8:
    daResult = CreateLegacyDataArray<int8>(dataStructure, parentId, dataArrayReader, tDims, cDims, preflight);
    break;
  case DataType::int16:
    daResult = CreateLegacyDataArray<int16>(dataStructure, parentId, dataArrayReader, tDims, cDims, preflight);
    break;
  case DataType::int32:
    daResult = CreateLegacyDataArray<int32>(dataStructure, parentId, dataArrayReader, tDims, cDims, preflight);
    break;
  case DataType::int64:
    daResult = CreateLegacyDataArray<int64>(dataStructure, parentId, dataArrayReader, tDims, cDims, preflight);
    break;
  case DataType::boolean:
    [[fallthrough]];
  case DataType::uint8: {
    std::string typeTag;
    auto typeTagResult = dataArrayReader.readStringAttribute(constants::k_ObjectTypeTag);
    if(typeTagResult.invalid())
    {
      return ConvertInvalidResult<IDataArray*, std::string>(std::move(typeTagResult));
    }
    typeTag = std::move(typeTagResult.value());
    if(typeTag == "DataArray<bool>")
    {
      daResult = CreateLegacyDataArray<bool>(dataStructure, parentId, dataArrayReader, tDims, cDims, preflight);
    }
    else
    {
      daResult = CreateLegacyDataArray<uint8>(dataStructure, parentId, dataArrayReader, tDims, cDims, preflight);
    }
    break;
  }
  case DataType::uint16:
    daResult = CreateLegacyDataArray<uint16>(dataStructure, parentId, dataArrayReader, tDims, cDims, preflight);
    break;
  case DataType::uint32:
    daResult = CreateLegacyDataArray<uint32>(dataStructure, parentId, dataArrayReader, tDims, cDims, preflight);
    break;
  case DataType::uint64:
    daResult = CreateLegacyDataArray<uint64>(dataStructure, parentId, dataArrayReader, tDims, cDims, preflight);
    break;
  }

  return daResult;
}

template <typename T>
Result<> FinishImportingLegacyDataArrayImpl(DataStructure& dataStructure, const hdf5::H5DatasetIO& dataSetIO, const DataPath& dataPath)
{
  auto* existingArrayPtr = dataStructure.getDataAs<DataArray<T>>(dataPath);
  if(existingArrayPtr == nullptr)
  {
    return MakeErrorResult(-4210423, fmt::format("Failed to finish importing legacy DataArray at path '{}'. Imported DataArray not found.", dataPath.toString()));
  }

  auto tupleShapeResult = nx::core::hdf5::i_data_store_io::ReadTupleShape(dataSetIO);
  if(tupleShapeResult.invalid())
  {
    return ConvertResult(std::move(tupleShapeResult));
  }
  auto warnings = std::move(tupleShapeResult.warnings());
  auto componentShapeResult = nx::core::hdf5::i_data_store_io::ReadComponentShape(dataSetIO);
  if(componentShapeResult.invalid())
  {
    auto result = ConvertResult(std::move(componentShapeResult));
    result.warnings().insert(result.warnings().begin(), std::make_move_iterator(warnings.begin()), std::make_move_iterator(warnings.end()));
    return result;
  }
  for(auto&& warning : componentShapeResult.warnings())
  {
    warnings.push_back(std::move(warning));
  }
  ShapeType tupleShape = std::move(tupleShapeResult.value());
  ShapeType componentShape = std::move(componentShapeResult.value());

  // Reverse the tuple shape because the attribute tuple dimensions was written in reverse for these legacy data arrays
  tupleShape = {tupleShape.rbegin(), tupleShape.rend()};

  auto dataStorePtr = dataSetIO.readAsDataStore<T>(tupleShape, componentShape);
  if(dataStorePtr == nullptr)
  {
    return MakeErrorResult(-4210424, fmt::format("Failed to finish importing legacy DataArray at path '{}'. Could not import data from HDF5.", dataPath.toString()));
  }

  auto replaceResult = existingArrayPtr->setDataStore(dataStorePtr);
  replaceResult.warnings().insert(replaceResult.warnings().begin(), std::make_move_iterator(warnings.begin()), std::make_move_iterator(warnings.end()));
  if(replaceResult.invalid())
  {
    for(auto& error : replaceResult.errors())
    {
      error.message = fmt::format("Failed to finish importing legacy DataArray at path '{}': {}", dataPath.toString(), error.message);
    }
  }
  return replaceResult;
}

Result<> FinishImportingLegacyDataArray(DataStructure& dataStructure, const hdf5::H5DatasetIO& dataSetIO, const DataPath& dataPath)
{
  auto dataTypeResult = dataSetIO.getDataType();
  if(dataTypeResult.invalid())
  {
    const auto& errors = dataTypeResult.errors();
    return MakeErrorResult(errors[0].code, errors[0].message);
  }
  auto dataType = dataTypeResult.value();
  switch(dataType)
  {
  case DataType::float32:
    return FinishImportingLegacyDataArrayImpl<float32>(dataStructure, dataSetIO, dataPath);
  case DataType::float64:
    return FinishImportingLegacyDataArrayImpl<float64>(dataStructure, dataSetIO, dataPath);
    break;
  case DataType::int8:
    return FinishImportingLegacyDataArrayImpl<int8>(dataStructure, dataSetIO, dataPath);
    break;
  case DataType::int16:
    return FinishImportingLegacyDataArrayImpl<int16>(dataStructure, dataSetIO, dataPath);
    break;
  case DataType::int32:
    return FinishImportingLegacyDataArrayImpl<int32>(dataStructure, dataSetIO, dataPath);
    break;
  case DataType::int64:
    return FinishImportingLegacyDataArrayImpl<int64>(dataStructure, dataSetIO, dataPath);
    break;
  case DataType::boolean:
    [[fallthrough]];
  case DataType::uint8: {
    std::string typeTag;
    auto typeTagResult = dataSetIO.readStringAttribute(constants::k_ObjectTypeTag);
    if(typeTagResult.invalid())
    {
      return ConvertInvalidResult<void, std::string>(std::move(typeTagResult));
    }
    typeTag = std::move(typeTagResult.value());
    if(typeTag == "DataArray<bool>")
    {
      return FinishImportingLegacyDataArrayImpl<bool>(dataStructure, dataSetIO, dataPath);
    }

    return FinishImportingLegacyDataArrayImpl<uint8>(dataStructure, dataSetIO, dataPath);

    break;
  }
  case DataType::uint16:
    return FinishImportingLegacyDataArrayImpl<uint16>(dataStructure, dataSetIO, dataPath);
    break;
  case DataType::uint32:
    return FinishImportingLegacyDataArrayImpl<uint32>(dataStructure, dataSetIO, dataPath);
    break;
  case DataType::uint64:
    return FinishImportingLegacyDataArrayImpl<uint64>(dataStructure, dataSetIO, dataPath);
    break;
  }

  return {};
}

Result<UInt64ArrayType*> ReadLegacyNodeConnectivityList(DataStructure& dataStructure, IGeometry* geometry, const hdf5::H5GroupIO& geomGroup, const std::string& arrayName, bool preflight = false)
{
  hdf5::H5DatasetIO dataArrayReader = geomGroup.openDataset(arrayName);
  DataObject::IdType parentId = geometry->getId();

  ShapeType tDims;
  ShapeType cDims;
  Result<> result = ReadLegacyDataArrayDims(dataArrayReader, tDims, cDims);
  if(result.invalid())
  {
    auto& error = result.errors()[0];
    return MakeErrorResult<UInt64ArrayType*>(error.code, error.message);
  }

  auto daResult = CreateLegacyDataArray<uint64>(dataStructure, parentId, dataArrayReader, tDims, cDims, preflight);
  if(daResult.invalid())
  {
    auto& error = daResult.errors()[0];
    return MakeErrorResult<UInt64ArrayType*>(error.code, error.message);
  }
  auto* valuePtr = dynamic_cast<UInt64ArrayType*>(daResult.value());
  auto voidResult = ConvertResult(std::move(daResult));
  // NOLINTNEXTLINE(performance-move-const-arg) ConvertResultTo takes its value as an rvalue reference.
  return ConvertResultTo<UInt64ArrayType*>(std::move(voidResult), std::move(valuePtr));
}

/**
 * @brief Creates a NeighborList from a legacy SIMPL dataset.
 *
 * Preflight creates only shape metadata in an EmptyListStore. Execution reads
 * variable-length list data.
 *
 * @tparam T Specifies the list scalar type.
 * @param dataStructure Receives the NeighborList.
 * @param parentId Specifies the parent object.
 * @param parentReader Provides the parent AttributeMatrix group.
 * @param datasetReader Provides list metadata and values.
 * @param tupleDims Specifies tuple dimensions.
 * @param preflight Creates an empty placeholder when true.
 * @return Creation/read error, propagated warnings, or success.
 */
template <typename T>
Result<> CreateLegacyNeighborList(DataStructure& dataStructure, DataObject ::IdType parentId, const nx::core::hdf5::H5GroupIO& parentReader, const nx::core::hdf5::H5DatasetIO& datasetReader,
                                  const ShapeType& /*tupleDims*/, bool preflight = false)
{
  // Preflight reads shape metadata but no list values.
  std::vector<Warning> warnings;
  auto listStore = hdf5::NeighborListIO<T>::ReadHdf5Data(parentReader, datasetReader, preflight, warnings);

  Result<> result;
  result.m_warnings = std::move(warnings);

  if(listStore == nullptr && !result.m_warnings.empty())
  {
    // Propagate placeholder warnings without creating an unusable list.
    return result;
  }

  auto* neighborListPtr = NeighborList<T>::Create(dataStructure, datasetReader.getName(), listStore, parentId);
  if(neighborListPtr == nullptr)
  {
    std::string ss = fmt::format("Failed to create NeighborList: '{}'", datasetReader.getName());
    return MakeErrorResult(legacy::k_FailedCreatingNeighborListCode, ss);
  }
  return result;
}

Result<> ReadLegacyNeighborList(DataStructure& dataStructure, const nx::core::hdf5::H5GroupIO& parentReader, const nx::core::hdf5::H5DatasetIO& datasetReader, DataObject::IdType parentId,
                                bool preflight = false)
{
  auto dataTypeResult = datasetReader.getDataType();
  if(dataTypeResult.invalid())
  {
    return ConvertResult(std::move(dataTypeResult));
  }
  auto dataType = dataTypeResult.value();

  ShapeType tDims;
  auto tDimsResult = datasetReader.readVectorAttribute<usize>(legacy::k_TupleDims);
  tDims = std::move(tDimsResult.value());

  Result<> result;

  switch(dataType)
  {
  case DataType::float32:
    result = CreateLegacyNeighborList<float32>(dataStructure, parentId, parentReader, datasetReader, tDims, preflight);
    break;
  case DataType::float64:
    result = CreateLegacyNeighborList<float64>(dataStructure, parentId, parentReader, datasetReader, tDims, preflight);
    break;
  case DataType::boolean:
    [[fallthrough]];
  case DataType::int8:
    result = CreateLegacyNeighborList<int8>(dataStructure, parentId, parentReader, datasetReader, tDims, preflight);
    break;
  case DataType::int16:
    result = CreateLegacyNeighborList<int16>(dataStructure, parentId, parentReader, datasetReader, tDims, preflight);
    break;
  case DataType::int32:
    result = CreateLegacyNeighborList<int32>(dataStructure, parentId, parentReader, datasetReader, tDims, preflight);
    break;
  case DataType::int64:
    result = CreateLegacyNeighborList<int64>(dataStructure, parentId, parentReader, datasetReader, tDims, preflight);
    break;
  case DataType::uint8:
    result = CreateLegacyNeighborList<uint8>(dataStructure, parentId, parentReader, datasetReader, tDims, preflight);
    break;
  case DataType::uint16:
    result = CreateLegacyNeighborList<uint16>(dataStructure, parentId, parentReader, datasetReader, tDims, preflight);
    break;
  case DataType::uint32:
    result = CreateLegacyNeighborList<uint32>(dataStructure, parentId, parentReader, datasetReader, tDims, preflight);
    break;
  case DataType::uint64:
    result = CreateLegacyNeighborList<uint64>(dataStructure, parentId, parentReader, datasetReader, tDims, preflight);
    break;
  }

  return result;
}

template <typename T>
Result<> FinishImportingLegacyNeighborListImpl(DataStructure& dataStructure, const nx::core::hdf5::H5GroupIO& parentReader, const hdf5::H5DatasetIO& datasetReader, const DataPath& dataPath)
{
  auto* existingListPtr = dataStructure.getDataAs<NeighborList<T>>(dataPath);
  if(existingListPtr == nullptr)
  {
    return MakeErrorResult(-4210426, fmt::format("Failed to finish importing legacy NeighborList at path '{}'. Imported NeighborList not found.", dataPath.toString()));
  }

  std::vector<Warning> warnings;
  auto listStore = hdf5::NeighborListIO<T>::ReadHdf5Data(parentReader, datasetReader, false, warnings);

  Result<> result;
  result.m_warnings = std::move(warnings);

  if(listStore == nullptr)
  {
    if(!result.m_warnings.empty())
    {
      // Propagate placeholder warnings without creating an unusable list.
      return result;
    }
    return MakeErrorResult(-4210427, fmt::format("Failed to finish importing legacy NeighborList at path '{}'. Failed to import HDF5 data.", dataPath.toString()));
  }
  existingListPtr->setStore(listStore);
  return result;
}

Result<> FinishImportingLegacyNeighborList(DataStructure& dataStructure, const nx::core::hdf5::H5GroupIO& parentReader, const hdf5::H5DatasetIO& datasetReader, const DataPath& dataPath)
{
  auto dataTypeResult = datasetReader.getDataType();
  if(dataTypeResult.invalid())
  {
    return ConvertResult(std::move(dataTypeResult));
  }
  auto dataType = dataTypeResult.value();
  switch(dataType)
  {
  case DataType::float32:
    return FinishImportingLegacyNeighborListImpl<float32>(dataStructure, parentReader, datasetReader, dataPath);
    break;
  case DataType::float64:
    return FinishImportingLegacyNeighborListImpl<float64>(dataStructure, parentReader, datasetReader, dataPath);
    break;
  case DataType::boolean:
    [[fallthrough]];
  case DataType::int8:
    return FinishImportingLegacyNeighborListImpl<int8>(dataStructure, parentReader, datasetReader, dataPath);
    break;
  case DataType::int16:
    return FinishImportingLegacyNeighborListImpl<int16>(dataStructure, parentReader, datasetReader, dataPath);
    break;
  case DataType::int32:
    return FinishImportingLegacyNeighborListImpl<int32>(dataStructure, parentReader, datasetReader, dataPath);
    break;
  case DataType::int64:
    return FinishImportingLegacyNeighborListImpl<int64>(dataStructure, parentReader, datasetReader, dataPath);
    break;
  case DataType::uint8:
    return FinishImportingLegacyNeighborListImpl<uint8>(dataStructure, parentReader, datasetReader, dataPath);
    break;
  case DataType::uint16:
    return FinishImportingLegacyNeighborListImpl<uint16>(dataStructure, parentReader, datasetReader, dataPath);
    break;
  case DataType::uint32:
    return FinishImportingLegacyNeighborListImpl<uint32>(dataStructure, parentReader, datasetReader, dataPath);
    break;
  case DataType::uint64:
    return FinishImportingLegacyNeighborListImpl<uint64>(dataStructure, parentReader, datasetReader, dataPath);
    break;
  }

  return MakeErrorResult(-4210429, fmt::format("Failed to finish importing legacy NeighborList at path '{}'. Type could not be determined", dataPath.toString()));
}

bool IsLegacyNeighborList(const nx::core::hdf5::H5DatasetIO& arrayReader)
{
  auto objectTypeResult = arrayReader.readStringAttribute("ObjectType");
  if(objectTypeResult.invalid())
  {
    return false;
  }
  return objectTypeResult.value() == "NeighborList<T>";
}

bool IsLegacyStringArray(const nx::core::hdf5::H5DatasetIO& arrayReader)
{
  auto objectTypeResult = arrayReader.readStringAttribute("ObjectType");
  if(objectTypeResult.invalid())
  {
    return false;
  }
  return objectTypeResult.value() == "StringDataArray";
}

Result<> ReadLegacyArray(DataStructure& dataStructure, const nx::core::hdf5::H5GroupIO& amGroupReader, const std::string& arrayName, bool preflight)
{
  auto dataArraySet = amGroupReader.openDataset(arrayName);
  if(IsLegacyNeighborList(dataArraySet))
  {
    return ReadLegacyNeighborList(dataStructure, amGroupReader, dataArraySet, 0, preflight);
  }
  if(IsLegacyStringArray(dataArraySet))
  {
    return ReadLegacyStringArray(dataStructure, dataArraySet, 0, preflight);
  }

  return ConvertResult<>(std::move(ReadLegacyDataArray(dataStructure, dataArraySet, 0, preflight)));
}

Result<> FinishImportingLegacyArray(DataStructure& dataStructure, const nx::core::hdf5::H5ContainerIO& parentReader, const DataPath& dataPath)
{
  auto dcGroup = parentReader.openGroup(dataPath[0]);
  auto amGroup = dcGroup.openGroup(dataPath[1]);
  auto dataArraySet = amGroup.openDataset(dataPath.getTargetName());
  if(IsLegacyNeighborList(dataArraySet))
  {
    return FinishImportingLegacyNeighborList(dataStructure, amGroup, dataArraySet, dataPath);
  }
  if(IsLegacyStringArray(dataArraySet))
  {
    return FinishImportingLegacyStringArray(dataStructure, dataArraySet, dataPath);
  }

  return FinishImportingLegacyDataArray(dataStructure, dataArraySet, dataPath);
}

Result<> ReadDatasetAsDataArray(DataStructure& dataStructure, const hdf5::H5DatasetIO& datasetIO, DataObject::IdType parentId, bool preflight)
{
  ShapeType tDims = datasetIO.getDimensions();
  if(tDims.empty())
  {
    return MakeErrorResult(-13345, "Unable to read dataset dimensions");
  }
  ShapeType cDims = {1};
  Result<DataType> dataTypeResult = datasetIO.getDataType();
  if(dataTypeResult.invalid())
  {
    // datasetIO.getId() self-locks. Resolve it first, then keep the bare datatype
    // inspection and its complete handle lifecycle inside one leaf lock.
    const hid_t datasetId = datasetIO.getId();
    H5T_class_t classType = H5T_NO_CLASS;
    {
      const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
      const hdf5::DatatypeIdHandle datatype{H5Dget_type(datasetId)};
      classType = H5Tget_class(datatype.get());
    }
    if(classType == H5T_STRING)
    {
      usize size = std::accumulate(tDims.cbegin(), tDims.cend(), static_cast<usize>(1), std::multiplies<>());
      StringArray::CreateWithValues(dataStructure, datasetIO.getName(), tDims, std::vector<std::string>(size), parentId);
      return {};
    }
  }

  DataType dataType = dataTypeResult.value();
  switch(dataType)
  {
  case DataType::float32: {
    return ConvertResult(CreateLegacyDataArray<float32>(dataStructure, parentId, datasetIO, tDims, cDims, preflight));
  }
  case DataType::float64: {
    return ConvertResult(CreateLegacyDataArray<float64>(dataStructure, parentId, datasetIO, tDims, cDims, preflight));
  }
  case DataType::int8: {
    return ConvertResult(CreateLegacyDataArray<int8>(dataStructure, parentId, datasetIO, tDims, cDims, preflight));
  }
  case DataType::int16: {
    return ConvertResult(CreateLegacyDataArray<int16>(dataStructure, parentId, datasetIO, tDims, cDims, preflight));
  }
  case DataType::int32: {
    return ConvertResult(CreateLegacyDataArray<int32>(dataStructure, parentId, datasetIO, tDims, cDims, preflight));
  }
  case DataType::int64: {
    return ConvertResult(CreateLegacyDataArray<int64>(dataStructure, parentId, datasetIO, tDims, cDims, preflight));
  }
  case DataType::boolean: {
    return ConvertResult(CreateLegacyDataArray<bool>(dataStructure, parentId, datasetIO, tDims, cDims, preflight));
  }
  case DataType::uint8: {
    return ConvertResult(CreateLegacyDataArray<uint8>(dataStructure, parentId, datasetIO, tDims, cDims, preflight));
  }
  case DataType::uint16: {
    return ConvertResult(CreateLegacyDataArray<uint16>(dataStructure, parentId, datasetIO, tDims, cDims, preflight));
  }
  case DataType::uint32: {
    return ConvertResult(CreateLegacyDataArray<uint32>(dataStructure, parentId, datasetIO, tDims, cDims, preflight));
  }
  case DataType::uint64: {
    return ConvertResult(CreateLegacyDataArray<uint64>(dataStructure, parentId, datasetIO, tDims, cDims, preflight));
  }
  }
  return MakeErrorResult(-456345, fmt::format("StatsReader: Unsupported array type: {}", to_underlying(dataType)));
}

Result<> ReadLegacyStatsDataArrayDatasetChild(DataStructure& dataStructure, const nx::core::hdf5::H5DatasetIO& datasetIO, DataObject::IdType parentId, bool preflight)
{
  Result<std::string> objectTypeResult = datasetIO.readStringAttribute(constants::k_ObjectTypeTag);
  if(objectTypeResult.invalid())
  {
    auto warnings = std::move(objectTypeResult.warnings());
    auto result = ReadDatasetAsDataArray(dataStructure, datasetIO, parentId, preflight);
    PrependWarnings(result, warnings);
    return result;
  }
  auto warnings = std::move(objectTypeResult.warnings());
  std::string objectType = std::move(objectTypeResult.value());
  if(objectType.starts_with("DataArray<"))
  {
    auto result = ConvertResult(ReadLegacyDataArray(dataStructure, datasetIO, parentId, preflight));
    PrependWarnings(result, warnings);
    return result;
  }
  auto result = MakeErrorResult(-343254, fmt::format("Unable to read legacy dataset '{}'.", datasetIO.getObjectPath()));
  result.warnings() = std::move(warnings);
  return result;
}

template <typename T>
Result<IDataArray*> CreateDataArrayFromAttribute(DataStructure& dataStructure, DataObject::IdType parentId, const hdf5::H5ObjectIO& objectIO, const std::string& attributeName,
                                                 const std::string& dataArrayName)
{
  Result<std::vector<T>> result = objectIO.readVectorAttribute<T>(attributeName);
  if(result.invalid())
  {
    for(auto& error : result.errors())
    {
      error.message = fmt::format("Cannot create legacy numeric array '{}' because HDF5 attribute '{}' on object '{}' could not be read: {}", dataArrayName, attributeName, objectIO.getObjectPath(),
                                  error.message);
    }
    return ConvertInvalidResult<IDataArray*>(std::move(result));
  }
  auto warnings = std::move(result.warnings());
  std::vector<T> data = std::move(result.value());

  std::vector<usize> tDims = {data.size()};
  std::vector<usize> cDims = {1};

  auto dataStore = std::make_unique<DataStore<T>>(tDims, cDims, static_cast<T>(0));
  std::copy(data.begin(), data.end(), dataStore->begin());
  DataArray<T>* dataArrayPtr = DataArray<T>::Create(dataStructure, dataArrayName, std::move(dataStore), parentId);

  if(nullptr == dataArrayPtr)
  {
    auto errorResult = nx::core::MakeErrorResult<IDataArray*>(legacy::k_FailedCreatingArrayCode, fmt::format("Failed to create legacy DataArray '{}'.", dataArrayName));
    errorResult.warnings() = std::move(warnings);
    return errorResult;
  }

  Result<IDataArray*> dataArrayResult{dataArrayPtr};
  dataArrayResult.warnings() = std::move(warnings);
  return dataArrayResult;
}

Result<> ReadAttributeAsDataArray(hdf5::H5ObjectIO& objectIO, const std::string& attributeName, DataStructure& dataStructure, DataObject::IdType parentId, std::string_view prefix)
{
  const hid_t objectId = objectIO.getId();
  bool isStringAttribute = false;
  hdf5::Type type = hdf5::Type::unknown;
  {
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    hdf5::AttributeIdHandle attribute;
    {
      const hdf5::H5ErrorPrintingGuard printingGuard;
      attribute = hdf5::AttributeIdHandle{H5Aopen(objectId, attributeName.c_str(), H5P_DEFAULT)};
    }
    if(!attribute.isValid())
    {
      return MakeErrorResult(-16565, fmt::format("Unable to open attribute '{}'", attributeName));
    }
    const hdf5::DatatypeIdHandle datatype{H5Aget_type(attribute.get())};
    isStringAttribute = H5Tget_class(datatype.get()) == H5T_STRING;
    type = hdf5::support::GetTypeFromIdLocked(datatype.get());
  }

  const std::string daName = fmt::format("{}{}", prefix, attributeName);

  Result<> result;

  if(isStringAttribute)
  {
    Result<std::string> stringResult = objectIO.readStringAttribute(attributeName);
    if(stringResult.valid())
    {
      result.warnings() = std::move(stringResult.warnings());
      auto* stringArrayPtr = StringArray::CreateWithValues(dataStructure, daName, {1}, std::vector<std::string>{std::move(stringResult.value())}, parentId);
      if(stringArrayPtr == nullptr)
      {
        auto warnings = std::move(result.warnings());
        result = MakeErrorResult(-16566, "Unable to create StringArray");
        result.warnings() = std::move(warnings);
      }
    }
    else
    {
      result = ConvertResult(std::move(stringResult));
    }
  }
  else
  {
    switch(type)
    {
    case hdf5::Type::int8: {
      result = ConvertResult(CreateDataArrayFromAttribute<int8>(dataStructure, parentId, objectIO, attributeName, daName));
      break;
    }
    case hdf5::Type::int16: {
      result = ConvertResult(CreateDataArrayFromAttribute<int16>(dataStructure, parentId, objectIO, attributeName, daName));
      break;
    }
    case hdf5::Type::int32: {
      result = ConvertResult(CreateDataArrayFromAttribute<int32>(dataStructure, parentId, objectIO, attributeName, daName));
      break;
    }
    case hdf5::Type::int64: {
      result = ConvertResult(CreateDataArrayFromAttribute<int64>(dataStructure, parentId, objectIO, attributeName, daName));
      break;
    }
    case hdf5::Type::uint8: {
      result = ConvertResult(CreateDataArrayFromAttribute<uint8>(dataStructure, parentId, objectIO, attributeName, daName));
      break;
    }
    case hdf5::Type::uint16: {
      result = ConvertResult(CreateDataArrayFromAttribute<uint16>(dataStructure, parentId, objectIO, attributeName, daName));
      break;
    }
    case hdf5::Type::uint32: {
      result = ConvertResult(CreateDataArrayFromAttribute<uint32>(dataStructure, parentId, objectIO, attributeName, daName));
      break;
    }
    case hdf5::Type::uint64: {
      result = ConvertResult(CreateDataArrayFromAttribute<uint64>(dataStructure, parentId, objectIO, attributeName, daName));
      break;
    }
    case hdf5::Type::float32: {
      result = ConvertResult(CreateDataArrayFromAttribute<float32>(dataStructure, parentId, objectIO, attributeName, daName));
      break;
    }
    case hdf5::Type::float64: {
      result = ConvertResult(CreateDataArrayFromAttribute<float64>(dataStructure, parentId, objectIO, attributeName, daName));
      break;
    }
    default: {
      result = MakeErrorResult(-16567, "Invalid HDF5 for DataArray");
      break;
    }
    }
  }

  return ConvertResult(std::move(result));
}

Result<> ReadAllAttributesAsDataArrays(DataStructure& dataStructure, nx::core::hdf5::H5ObjectIO& objectIO, DataObject::IdType parentId, std::string_view prefix,
                                       const std::set<std::string>& exclusions)
{
  Result<> combinedResult;
  auto attributeNames = objectIO.getAttributeNames();
  for(const auto& name : attributeNames)
  {
    if(exclusions.contains(name))
    {
      continue;
    }
    auto result = ReadAttributeAsDataArray(objectIO, name, dataStructure, parentId, prefix);
    if(result.invalid())
    {
      PrependWarnings(result, combinedResult.warnings());
      return result;
    }
    AppendWarnings(combinedResult, result.warnings());
  }
  return combinedResult;
}

Result<> ReadLegacyStatsDataArrayChild(DataStructure& dataStructure, const nx::core::hdf5::H5GroupIO& parentReader, const std::string& name, DataObject::IdType parentId, bool preflight)
{
  if(parentReader.isDataset(name))
  {
    hdf5::H5DatasetIO datasetIO = parentReader.openDataset(name);
    std::string prefix = fmt::format("{}_", datasetIO.getName());
    static const std::set<std::string> exclusions = {legacy::k_CompDims, legacy::k_TupleDims, "ObjectType", "Tuple Axis Dimensions", "DataArrayVersion"};
    Result<> attributeResult = ReadAllAttributesAsDataArrays(dataStructure, datasetIO, parentId, prefix, exclusions);
    if(attributeResult.invalid())
    {
      return attributeResult;
    }
    auto datasetResult = ReadLegacyStatsDataArrayDatasetChild(dataStructure, datasetIO, parentId, preflight);
    PrependWarnings(datasetResult, attributeResult.warnings());
    return datasetResult;
  }
  if(parentReader.isGroup(name))
  {
    hdf5::H5GroupIO groupIO = parentReader.openGroup(name);
    DataGroup* dataGroupPtr = DataGroup::Create(dataStructure, name, parentId);
    if(dataGroupPtr == nullptr)
    {
      return MakeErrorResult(-1434535, fmt::format("Unable to create group \"{}\"", name));
    }
    DataObject::IdType groupId = dataGroupPtr->getId();
    Result<> attributeResult = ReadAllAttributesAsDataArrays(dataStructure, groupIO, groupId, "", {});
    if(attributeResult.invalid())
    {
      return attributeResult;
    }
    Result<> combinedResult;
    combinedResult.warnings() = std::move(attributeResult.warnings());
    std::vector<std::string> groupChildren = groupIO.getChildNames();
    for(const auto& childName : groupChildren)
    {
      Result<> result = ReadLegacyStatsDataArrayChild(dataStructure, groupIO, childName, groupId, preflight);
      if(result.invalid())
      {
        PrependWarnings(result, combinedResult.warnings());
        return result;
      }
      AppendWarnings(combinedResult, result.warnings());
    }
    return combinedResult;
  }
  return MakeErrorResult(-769634, fmt::format("StatsReader: Unsupported object type for \"{}\"", name));
}

Result<DataObject::IdType> ReadLegacyStatsDataArray(DataStructure& dataStructure, const nx::core::hdf5::H5GroupIO& statsReader, DataObject::IdType parentId)
{
  // Legacy statistics paths can reach depth six, beyond the deferred legacy
  // materializer. Import this relatively small hierarchy during the metadata pass.
  std::string statsGroupName = "Statistics";
  DataGroup* dataGroupPtr = DataGroup::Create(dataStructure, statsGroupName, parentId);
  if(dataGroupPtr == nullptr)
  {
    return MakeErrorResult<DataObject::IdType>(-1434547, fmt::format("Unable to create group \"{}\"", statsGroupName));
  }
  std::vector<std::string> childNames = statsReader.getChildNames();
  Result<> combinedResult;
  for(const auto& name : childNames)
  {
    Result<> result = ReadLegacyStatsDataArrayChild(dataStructure, statsReader, name, dataGroupPtr->getId(), false);
    if(result.invalid())
    {
      PrependWarnings(result, combinedResult.warnings());
      return ConvertInvalidResult<DataObject::IdType>(std::move(result));
    }
    AppendWarnings(combinedResult, result.warnings());
  }
  return ConvertResultTo<DataObject::IdType>(std::move(combinedResult), dataGroupPtr->getId());
}

Result<> ReadLegacyAttributeMatrix(DataStructure& dataStructure, const nx::core::hdf5::H5GroupIO& amGroupReader, DataObject& parent, bool preflight = false, bool importChildren = true,
                                   dream3d::NeutralMetadataHandout* metadata = nullptr)
{
  DataObject::IdType parentId = parent.getId();
  const std::string amName = amGroupReader.getName();

  auto tDimsResult = amGroupReader.readVectorAttribute<usize>("TupleDimensions");
  if(tDimsResult.invalid())
  {
    return ConvertResult(std::move(tDimsResult));
  }
  auto leadingWarnings = std::move(tDimsResult.warnings());
  ShapeType tDims = std::move(tDimsResult.value());
  auto reversedTDims = ShapeType(tDims.crbegin(), tDims.crend());

  auto* attributeMatrixPtr = AttributeMatrix::Create(dataStructure, amName, reversedTDims, parentId);

  std::vector<Result<>> daResults;
  if(importChildren)
  {
    auto childNames = amGroupReader.getChildNames();
    for(const auto& childName : childNames)
    {
      if(!amGroupReader.isDataset(childName))
      {
        auto groupReader = amGroupReader.openGroup(childName);
        auto objectTypeResult = groupReader.readStringAttribute(constants::k_ObjectTypeTag);
        if(objectTypeResult.valid() && objectTypeResult.value() == "Statistics")
        {
          auto warnings = std::move(objectTypeResult.warnings());
          auto result = ReadLegacyStatsDataArray(dataStructure, groupReader, parentId);
          if(metadata != nullptr && result.valid())
          {
            metadata->legacy_statistics_ids.emplace(DataPath({parent.getName(), amName, childName}), result.value());
          }
          PrependWarnings(result, warnings);
          daResults.push_back(ConvertResult(std::move(result)));
        }
        else
        {
          Result<> unsupportedDataResult = MakeWarningVoidResult(-298012, fmt::format("DataObject '{}' is not a supported simplnx data type", childName));
          auto warnings = std::move(objectTypeResult.warnings());
          PrependWarnings(unsupportedDataResult, warnings);
          daResults.push_back(unsupportedDataResult);
        }
      }
      else
      {
        auto dataArraySet = amGroupReader.openDataset(childName);

        if(IsLegacyNeighborList(dataArraySet))
        {
          daResults.push_back(ReadLegacyNeighborList(dataStructure, amGroupReader, dataArraySet, attributeMatrixPtr->getId(), preflight));
        }
        else if(IsLegacyStringArray(dataArraySet))
        {
          daResults.push_back(ReadLegacyStringArray(dataStructure, dataArraySet, attributeMatrixPtr->getId(), preflight));
        }
        else
        {
          Result<> result = ConvertResult(ReadLegacyDataArray(dataStructure, dataArraySet, attributeMatrixPtr->getId(), preflight));
          daResults.push_back(result);
        }
      }
    }
  }

  auto childrenResult = MergeResults(daResults);
  uint32 amType = 0;
  auto amTypeResult = amGroupReader.readScalarAttribute<uint32>("AttributeMatrixType");
  if(amTypeResult.invalid())
  {
    auto result = MergeResults(std::move(childrenResult), ConvertResult(std::move(amTypeResult)));
    PrependWarnings(result, leadingWarnings);
    return result;
  }
  AppendWarnings(childrenResult, amTypeResult.warnings());
  amType = amTypeResult.value();
  switch(amType)
  {
  case 0: {
    auto* nodeGeom0DPtr = dynamic_cast<INodeGeometry0D*>(&parent);
    if(nodeGeom0DPtr != nullptr)
    {
      nodeGeom0DPtr->setVertexAttributeMatrix(*attributeMatrixPtr);
    }
    break;
  }
  case 1: {
    auto* nodeGeom1DPtr = dynamic_cast<INodeGeometry1D*>(&parent);
    if(nodeGeom1DPtr != nullptr)
    {
      nodeGeom1DPtr->setEdgeAttributeMatrix(*attributeMatrixPtr);
    }
    break;
  }
  case 2: {
    auto* nodeGeom2DPtr = dynamic_cast<INodeGeometry2D*>(&parent);
    if(nodeGeom2DPtr != nullptr)
    {
      nodeGeom2DPtr->setFaceAttributeMatrix(*attributeMatrixPtr);
    }
    break;
  }
  case 3: {
    auto* gridGeomPtr = dynamic_cast<IGridGeometry*>(&parent);
    if(gridGeomPtr != nullptr)
    {
      gridGeomPtr->setCellData(*attributeMatrixPtr);
    }
    break;
  }
  default: // Feature, ensemble and other legacy matrix types hold no geometry element data.
    break;
  }
  PrependWarnings(childrenResult, leadingWarnings);
  return childrenResult;
}

// Begin legacy geometry import methods
void ReadGenericGeomDims(IGeometry* geom, const nx::core::hdf5::H5GroupIO& geomGroup)
{
  int32 sDims = 0;
  if(auto sDimsResult = geomGroup.readScalarAttribute<int32>("SpatialDimensionality"); sDimsResult.valid())
  {
    sDims = sDimsResult.value();
  }

  int32 uDims = 0;
  if(auto uDimsResult = geomGroup.readScalarAttribute<int32>("UnitDimensionality"); uDimsResult.valid())
  {
    uDims = uDimsResult.value();
  }

  geom->setSpatialDimensionality(sDims);
  geom->setUnitDimensionality(uDims);
}

Result<IDataArray*> ReadLegacyGeomArray(DataStructure& dataStructure, IGeometry* geometry, const nx::core::hdf5::H5GroupIO& geomGroup, const std::string& arrayName, bool preflight)
{
  auto dataArraySet = geomGroup.openDataset(arrayName);
  return ReadLegacyDataArray(dataStructure, dataArraySet, geometry->getId(), preflight);
}

template <typename T>
Result<T*> ReadLegacyGeomArrayAs(DataStructure& dataStructure, IGeometry* geometry, const nx::core::hdf5::H5GroupIO& geomGroup, const std::string& arrayName, bool preflight)
{
  Result<IDataArray*> result = ReadLegacyGeomArray(dataStructure, geometry, geomGroup, arrayName, preflight);
  if(result.invalid())
  {
    return ConvertInvalidResult<T*>(std::move(result));
  }

  IDataArray* iArrayPtr = result.value();
  T* dataArrayPtr = dynamic_cast<T*>(iArrayPtr);
  Result<> voidResult = ConvertResult(std::move(result));
  return ConvertResultTo<T*>(std::move(voidResult), std::move(dataArrayPtr));
}

Result<DataObject*> ReadLegacyVertexGeom(DataStructure& dataStructure, const nx::core::hdf5::H5GroupIO& geomGroup, const std::string& name, bool preflight)
{
  auto* geomPtr = VertexGeom::Create(dataStructure, name);
  if(geomPtr == nullptr)
  {
    return MakeErrorResult<DataObject*>(-502680, fmt::format("Failed to create legacy Vertex Geometry '{}'.", name));
  }
  ReadGenericGeomDims(geomPtr, geomGroup);
  Result<Float32ArrayType*> sharedVertexList = ReadLegacyGeomArrayAs<Float32ArrayType>(dataStructure, geomPtr, geomGroup, legacy::k_VertexListName, preflight);
  if(sharedVertexList.invalid())
  {
    return ConvertInvalidResult<DataObject*>(std::move(sharedVertexList));
  }

  auto warnings = std::move(sharedVertexList.warnings());
  geomPtr->setVertices(*sharedVertexList.value());
  Result<DataObject*> result{geomPtr};
  result.warnings() = std::move(warnings);
  return result;
}

Result<DataObject*> ReadLegacyTriangleGeom(DataStructure& dataStructure, const nx::core::hdf5::H5GroupIO& geomGroup, const std::string& name, bool preflight)
{
  auto* geomPtr = TriangleGeom::Create(dataStructure, name);
  if(geomPtr == nullptr)
  {
    return MakeErrorResult<DataObject*>(-502681, fmt::format("Failed to create legacy Triangle Geometry '{}'.", name));
  }
  ReadGenericGeomDims(geomPtr, geomGroup);
  auto sharedVertexList = ReadLegacyGeomArrayAs<Float32ArrayType>(dataStructure, geomPtr, geomGroup, legacy::k_VertexListName, preflight);
  if(sharedVertexList.invalid())
  {
    return ConvertInvalidResult<DataObject*>(std::move(sharedVertexList));
  }
  auto warnings = std::move(sharedVertexList.warnings());
  auto sharedTriList = ReadLegacyNodeConnectivityList(dataStructure, geomPtr, geomGroup, legacy::k_TriListName, preflight);
  if(sharedTriList.invalid())
  {
    auto result = ConvertInvalidResult<DataObject*>(std::move(sharedTriList));
    PrependWarnings(result, warnings);
    return result;
  }
  PrependWarnings(sharedTriList, warnings);

  geomPtr->setVertices(*sharedVertexList.value());
  geomPtr->setFaceList(*sharedTriList.value());

  Result<DataObject*> result{geomPtr};
  result.warnings() = std::move(sharedTriList.warnings());
  return result;
}

Result<DataObject*> ReadLegacyTetrahedralGeom(DataStructure& dataStructure, const nx::core::hdf5::H5GroupIO& geomGroup, const std::string& name, bool preflight)
{
  auto* geomPtr = TetrahedralGeom::Create(dataStructure, name);
  if(geomPtr == nullptr)
  {
    return MakeErrorResult<DataObject*>(-502682, fmt::format("Failed to create legacy Tetrahedral Geometry '{}'.", name));
  }
  ReadGenericGeomDims(geomPtr, geomGroup);
  auto sharedVertexList = ReadLegacyGeomArrayAs<Float32ArrayType>(dataStructure, geomPtr, geomGroup, legacy::k_VertexListName, preflight);
  if(sharedVertexList.invalid())
  {
    return ConvertInvalidResult<DataObject*>(std::move(sharedVertexList));
  }
  auto warnings = std::move(sharedVertexList.warnings());
  auto sharedTetList = ReadLegacyNodeConnectivityList(dataStructure, geomPtr, geomGroup, legacy::k_TetraListName, preflight);
  if(sharedTetList.invalid())
  {
    auto result = ConvertInvalidResult<DataObject*>(std::move(sharedTetList));
    PrependWarnings(result, warnings);
    return result;
  }
  PrependWarnings(sharedTetList, warnings);

  geomPtr->setVertices(*sharedVertexList.value());
  geomPtr->setPolyhedraList(*sharedTetList.value());

  Result<DataObject*> result{geomPtr};
  result.warnings() = std::move(sharedTetList.warnings());
  return result;
}

Result<DataObject*> ReadLegacyRectGridGeom(DataStructure& dataStructure, const nx::core::hdf5::H5GroupIO& geomGroup, const std::string& name, bool preflight, bool deferBoundsValidation)
{
  auto* geomPtr = RectGridGeom::Create(dataStructure, name);
  if(geomPtr == nullptr)
  {
    return MakeErrorResult<DataObject*>(-502683, fmt::format("Failed to create legacy RectGrid Geometry '{}'.", name));
  }
  ReadGenericGeomDims(geomPtr, geomGroup);

  // DIMENSIONS array
  {
    auto dimsDataset = geomGroup.openDataset("DIMENSIONS");
    auto dims = dimsDataset.readAsVector<int64>();
    geomPtr->setDimensions(SizeVec3Type(dims[0], dims[1], dims[2]));
  }

  auto xBoundsArray = ReadLegacyGeomArrayAs<Float32ArrayType>(dataStructure, geomPtr, geomGroup, legacy::k_XBoundsName, preflight);
  if(xBoundsArray.invalid())
  {
    return ConvertInvalidResult<DataObject*>(std::move(xBoundsArray));
  }
  auto warnings = std::move(xBoundsArray.warnings());
  auto yBoundsArray = ReadLegacyGeomArrayAs<Float32ArrayType>(dataStructure, geomPtr, geomGroup, legacy::k_YBoundsName, preflight);
  if(yBoundsArray.invalid())
  {
    auto result = ConvertInvalidResult<DataObject*>(std::move(yBoundsArray));
    PrependWarnings(result, warnings);
    return result;
  }
  PrependWarnings(yBoundsArray, warnings);
  warnings = std::move(yBoundsArray.warnings());
  auto zBoundsArray = ReadLegacyGeomArrayAs<Float32ArrayType>(dataStructure, geomPtr, geomGroup, legacy::k_ZBoundsName, preflight);
  if(zBoundsArray.invalid())
  {
    auto result = ConvertInvalidResult<DataObject*>(std::move(zBoundsArray));
    PrependWarnings(result, warnings);
    return result;
  }
  PrependWarnings(zBoundsArray, warnings);

  if(deferBoundsValidation)
  {
    // Discovery keeps the references so the selected geometry can be checked before publication.
    const auto boundsId = [](const Float32ArrayType* boundsPtr) -> DataObject::OptionalIdType { return boundsPtr == nullptr ? DataObject::OptionalIdType{} : boundsPtr->getId(); };
    geomPtr->setXBoundsId(boundsId(xBoundsArray.value()));
    geomPtr->setYBoundsId(boundsId(yBoundsArray.value()));
    geomPtr->setZBoundsId(boundsId(zBoundsArray.value()));
  }
  else if(auto boundsResult = geomPtr->setBounds(xBoundsArray.value(), yBoundsArray.value(), zBoundsArray.value()); boundsResult.invalid())
  {
    for(auto& error : boundsResult.errors())
    {
      error.message = fmt::format("Cannot read legacy rectilinear grid geometry '{}' from '{}': {}", name, geomGroup.getFilePath().string(), error.message);
    }
    PrependWarnings(boundsResult, zBoundsArray.warnings());
    return ConvertInvalidResult<DataObject*>(std::move(boundsResult));
  }

  Result<DataObject*> result{geomPtr};
  result.warnings() = std::move(zBoundsArray.warnings());
  return result;
}

Result<DataObject*> ReadLegacyQuadGeom(DataStructure& dataStructure, const nx::core::hdf5::H5GroupIO& geomGroup, const std::string& name, bool preflight)
{
  auto* geomPtr = QuadGeom::Create(dataStructure, name);
  if(geomPtr == nullptr)
  {
    return MakeErrorResult<DataObject*>(-502684, fmt::format("Failed to create legacy Quad Geometry '{}'.", name));
  }
  ReadGenericGeomDims(geomPtr, geomGroup);
  auto sharedVertexList = ReadLegacyGeomArrayAs<Float32ArrayType>(dataStructure, geomPtr, geomGroup, legacy::k_VertexListName, preflight);
  if(sharedVertexList.invalid())
  {
    return ConvertInvalidResult<DataObject*>(std::move(sharedVertexList));
  }
  auto warnings = std::move(sharedVertexList.warnings());
  auto sharedQuadList = ReadLegacyNodeConnectivityList(dataStructure, geomPtr, geomGroup, legacy::k_QuadListName, preflight);
  if(sharedQuadList.invalid())
  {
    auto result = ConvertInvalidResult<DataObject*>(std::move(sharedQuadList));
    PrependWarnings(result, warnings);
    return result;
  }
  PrependWarnings(sharedQuadList, warnings);

  geomPtr->setVertices(*sharedVertexList.value());
  geomPtr->setFaceList(*sharedQuadList.value());

  Result<DataObject*> result{geomPtr};
  result.warnings() = std::move(sharedQuadList.warnings());
  return result;
}

Result<DataObject*> ReadLegacyHexGeom(DataStructure& dataStructure, const nx::core::hdf5::H5GroupIO& geomGroup, const std::string& name, bool preflight)
{
  auto* geomPtr = HexahedralGeom::Create(dataStructure, name);
  if(geomPtr == nullptr)
  {
    return MakeErrorResult<DataObject*>(-502685, fmt::format("Failed to create legacy Hexahedral Geometry '{}'.", name));
  }
  ReadGenericGeomDims(geomPtr, geomGroup);
  auto sharedVertexList = ReadLegacyGeomArrayAs<Float32ArrayType>(dataStructure, geomPtr, geomGroup, legacy::k_VertexListName, preflight);
  if(sharedVertexList.invalid())
  {
    return ConvertInvalidResult<DataObject*>(std::move(sharedVertexList));
  }
  auto warnings = std::move(sharedVertexList.warnings());
  auto sharedHexList = ReadLegacyNodeConnectivityList(dataStructure, geomPtr, geomGroup, legacy::k_HexListName, preflight);
  if(sharedHexList.invalid())
  {
    auto result = ConvertInvalidResult<DataObject*>(std::move(sharedHexList));
    PrependWarnings(result, warnings);
    return result;
  }
  PrependWarnings(sharedHexList, warnings);

  geomPtr->setVertices(*sharedVertexList.value());
  geomPtr->setPolyhedraList(*sharedHexList.value());

  Result<DataObject*> result{geomPtr};
  result.warnings() = std::move(sharedHexList.warnings());
  return result;
}

Result<DataObject*> ReadLegacyEdgeGeom(DataStructure& dataStructure, const nx::core::hdf5::H5GroupIO& geomGroup, const std::string& name, bool preflight)
{
  auto* geomPtr = EdgeGeom::Create(dataStructure, name);
  if(geomPtr == nullptr)
  {
    return MakeErrorResult<DataObject*>(-502686, fmt::format("Failed to create legacy Edge Geometry '{}'.", name));
  }
  ReadGenericGeomDims(geomPtr, geomGroup);
  auto sharedVertexList = ReadLegacyGeomArrayAs<Float32ArrayType>(dataStructure, geomPtr, geomGroup, legacy::k_VertexListName, preflight);
  if(sharedVertexList.invalid())
  {
    return ConvertInvalidResult<DataObject*>(std::move(sharedVertexList));
  }
  auto warnings = std::move(sharedVertexList.warnings());
  auto sharedEdgeList = ReadLegacyNodeConnectivityList(dataStructure, geomPtr, geomGroup, legacy::k_EdgeListName, preflight);
  if(sharedEdgeList.invalid())
  {
    auto result = ConvertInvalidResult<DataObject*>(std::move(sharedEdgeList));
    PrependWarnings(result, warnings);
    return result;
  }
  PrependWarnings(sharedEdgeList, warnings);

  geomPtr->setVertices(*sharedVertexList.value());
  geomPtr->setEdgeList(*sharedEdgeList.value());

  Result<DataObject*> result{geomPtr};
  result.warnings() = std::move(sharedEdgeList.warnings());
  return result;
}

Result<DataObject*> ReadLegacyImageGeom(DataStructure& dataStructure, const nx::core::hdf5::H5GroupIO& geomGroup, const std::string& name, dream3d::DeferredImageMetadataType* deferredImageMetadata)
{
  auto* geomPtr = ImageGeom::Create(dataStructure, name);
  if(geomPtr == nullptr)
  {
    return MakeErrorResult<DataObject*>(-502687, fmt::format("Failed to create legacy Image Geometry '{}'.", name));
  }

  ReadGenericGeomDims(geomPtr, geomGroup);

  // DIMENSIONS array
  {
    auto dimsDataset = geomGroup.openDataset("DIMENSIONS");
    auto dims = dimsDataset.readAsVector<int64>();
    if(dims.size() != 3)
    {
      constexpr int32 k_InvalidDimensionsCount = -502690;
      return MakeErrorResult<DataObject*>(k_InvalidDimensionsCount,
                                          fmt::format("Legacy image geometry '{}' in '{}' requires three dimensions values. Found {}.", name, geomGroup.getFilePath().string(), dims.size()));
    }
    geomPtr->setDimensions(SizeVec3Type(dims[0], dims[1], dims[2]));
  }

  const auto readMetadata = [&]() -> Result<dream3d::ImageGeometryMetadata> {
    const auto origin = geomGroup.openDataset("ORIGIN").readAsVector<float32>();
    if(origin.size() != 3)
    {
      constexpr int32 k_InvalidOriginCount = -502691;
      return MakeErrorResult<dream3d::ImageGeometryMetadata>(
          k_InvalidOriginCount, fmt::format("Legacy image geometry '{}' in '{}' requires three origin values. Found {}.", name, geomGroup.getFilePath().string(), origin.size()));
    }

    const auto spacing = geomGroup.openDataset("SPACING").readAsVector<float32>();
    if(spacing.size() != 3)
    {
      constexpr int32 k_InvalidSpacingCount = -502692;
      return MakeErrorResult<dream3d::ImageGeometryMetadata>(
          k_InvalidSpacingCount, fmt::format("Legacy image geometry '{}' in '{}' requires three spacing values. Found {}.", name, geomGroup.getFilePath().string(), spacing.size()));
    }

    return {dream3d::ImageGeometryMetadata{.origin = FloatVec3Type(origin), .spacing = FloatVec3Type(spacing)}};
  };
  auto metadata = dream3d::detail::ImportImageMetadata(*geomPtr, geomGroup.getFilePath(), readMetadata(), deferredImageMetadata);
  return ConvertResultTo<DataObject*>(std::move(metadata), geomPtr);
}
// End legacy Geometry importing

Result<> ReadLegacyDataContainer(DataStructure& dataStructure, const nx::core::hdf5::H5GroupIO& dcGroup, bool preflight = false, bool importChildren = true,
                                 dream3d::NeutralMetadataHandout* metadata = nullptr)
{
  DataObject* containerPtr = nullptr;
  Result<DataObject*> containerResult;
  std::vector<Warning> leadingWarnings;
  const std::string dcName = dcGroup.getName();

  // Check for geometry
  auto geomGroup = dcGroup.openGroup(legacy::k_GeometryTag.c_str());
  if(geomGroup.isValid())
  {
    std::string geomName;
    auto geomNameResult = geomGroup.readStringAttribute(legacy::k_GeometryTypeNameTag);
    if(geomNameResult.invalid())
    {
      return ConvertResult(std::move(geomNameResult));
    }
    leadingWarnings = std::move(geomNameResult.warnings());
    geomName = std::move(geomNameResult.value());
    if(geomName == legacy::geometry_type::k_ImageGeom)
    {
      containerResult = ReadLegacyImageGeom(dataStructure, geomGroup, dcName, metadata != nullptr ? &metadata->deferred_image_metadata : nullptr);
    }
    else if(geomName == legacy::geometry_type::k_EdgeGeom)
    {
      containerResult = ReadLegacyEdgeGeom(dataStructure, geomGroup, dcName, preflight);
    }
    else if(geomName == legacy::geometry_type::k_HexGeom)
    {
      containerResult = ReadLegacyHexGeom(dataStructure, geomGroup, dcName, preflight);
    }
    else if(geomName == legacy::geometry_type::k_QuadGeom)
    {
      containerResult = ReadLegacyQuadGeom(dataStructure, geomGroup, dcName, preflight);
    }
    else if(geomName == legacy::geometry_type::k_RectGridGeom)
    {
      containerResult = ReadLegacyRectGridGeom(dataStructure, geomGroup, dcName, preflight, metadata != nullptr);
    }
    else if(geomName == legacy::geometry_type::k_TetrahedralGeom)
    {
      containerResult = ReadLegacyTetrahedralGeom(dataStructure, geomGroup, dcName, preflight);
    }
    else if(geomName == legacy::geometry_type::k_TriangleGeom)
    {
      containerResult = ReadLegacyTriangleGeom(dataStructure, geomGroup, dcName, preflight);
    }
    else if(geomName == legacy::geometry_type::k_VertexGeom)
    {
      containerResult = ReadLegacyVertexGeom(dataStructure, geomGroup, dcName, preflight);
    }
    if(containerResult.invalid())
    {
      auto result = ConvertResult(std::move(containerResult));
      PrependWarnings(result, leadingWarnings);
      return result;
    }
    if(containerResult.value() != nullptr)
    {
      containerPtr = containerResult.value();
    }
  }

  // No geometry found. Create a DataGroup instead
  if(containerPtr == nullptr)
  {
    containerPtr = DataGroup::Create(dataStructure, dcName);
  }

  PrependWarnings(containerResult, leadingWarnings);
  auto containerWarnings = std::move(containerResult.warnings());

  if(!importChildren)
  {
    Result<> result;
    result.warnings() = std::move(containerWarnings);
    return result;
  }

  std::vector<Result<>> amResults;
  auto attribMatrixNames = dcGroup.getChildNames();
  for(const auto& amName : attribMatrixNames)
  {
    if(amName == legacy::k_GeometryTag)
    {
      continue;
    }

    auto attributeMatrixGroup = dcGroup.openGroup(amName);

    amResults.push_back(ReadLegacyAttributeMatrix(dataStructure, attributeMatrixGroup, *containerPtr, preflight, true, metadata));
  }
  auto result = nx::core::MergeResults(amResults);
  PrependWarnings(result, containerWarnings);
  return result;
}

Result<> FinishImportingLegacyImageGeom(DataStructure& /*dataStructure*/, IGeometry* geometry, const hdf5::H5GroupIO& /*geometryReader*/)
{
  auto* imageGeomPtr = dynamic_cast<ImageGeom*>(geometry);
  if(imageGeomPtr == nullptr)
  {
    return MakeErrorResult(-502678, "Failed to finish importing legacy Image Geometry. Existing geometry is not of the correct type");
  }

  return {};
}

Result<> FinishImportingLegacyEdgeGeom(DataStructure& /*dataStructure*/, IGeometry* geometryPtr, const hdf5::H5GroupIO& geomGroup)
{
  auto* edgeGeomPtr = dynamic_cast<EdgeGeom*>(geometryPtr);
  if(edgeGeomPtr == nullptr)
  {
    return MakeErrorResult(-502677, "Failed to finish importing legacy Edge Geometry. Existing geometry is not of the correct type");
  }

  ReadGenericGeomDims(edgeGeomPtr, geomGroup);
  return {};
}

Result<> FinishImportingLegacyHexGeom(DataStructure& /*dataStructure*/, IGeometry* geometryPtr, const hdf5::H5GroupIO& geomGroup)
{
  auto* hexGeomPtr = dynamic_cast<HexahedralGeom*>(geometryPtr);
  if(hexGeomPtr == nullptr)
  {
    return MakeErrorResult(-502676, "Failed to finish importing legacy Hex Geometry. Existing geometry is not of the correct type");
  }

  ReadGenericGeomDims(hexGeomPtr, geomGroup);
  return {};
}

Result<> FinishImportingLegacyQuadGeom(DataStructure& /*dataStructure*/, IGeometry* geometryPtr, const hdf5::H5GroupIO& geomGroup)
{
  auto* quadGeomPtr = dynamic_cast<QuadGeom*>(geometryPtr);
  if(quadGeomPtr == nullptr)
  {
    return MakeErrorResult(-502675, "Failed to finish importing legacy Quad Geometry. Existing geometry is not of the correct type");
  }

  ReadGenericGeomDims(quadGeomPtr, geomGroup);
  return {};
}

Result<> FinishImportingLegacyRectGridGeom(DataStructure& /*dataStructure*/, IGeometry* geometryPtr, const hdf5::H5GroupIO& geomGroup)
{
  auto* rectGridGeomPtr = dynamic_cast<RectGridGeom*>(geometryPtr);
  if(rectGridGeomPtr == nullptr)
  {
    return MakeErrorResult(-502674, "Failed to finish importing legacy RectGrid Geometry. Existing geometry is not of the correct type");
  }

  ReadGenericGeomDims(rectGridGeomPtr, geomGroup);

  // DIMENSIONS array
  {
    auto dimsDataset = geomGroup.openDataset("DIMENSIONS");
    auto dims = dimsDataset.readAsVector<int64>();
    rectGridGeomPtr->setDimensions(SizeVec3Type(dims[0], dims[1], dims[2]));
  }

  return {};
}

Result<> FinishImportingLegacyTetrahedralGeom(DataStructure& /*dataStructure*/, IGeometry* geometryPtr, const hdf5::H5GroupIO& geomGroup)
{
  auto* tetrahedralGeomPtr = dynamic_cast<TetrahedralGeom*>(geometryPtr);
  if(tetrahedralGeomPtr == nullptr)
  {
    return MakeErrorResult(-502673, "Failed to finish importing legacy Tetrahedral Geometry. Existing geometry is not of the correct type");
  }

  ReadGenericGeomDims(tetrahedralGeomPtr, geomGroup);
  return {};
}

Result<> FinishImportingLegacyTriangleGeom(DataStructure& /*dataStructure*/, IGeometry* geometryPtr, const hdf5::H5GroupIO& geomGroup)
{
  auto* triangleGeomPtr = dynamic_cast<TriangleGeom*>(geometryPtr);
  if(triangleGeomPtr == nullptr)
  {
    return MakeErrorResult(-502672, "Failed to finish importing legacy Triangle Geometry. Existing geometry is not of the correct type");
  }

  ReadGenericGeomDims(triangleGeomPtr, geomGroup);
  return {};
}

Result<> FinishImportingLegacyVertexGeom(DataStructure& /*dataStructure*/, IGeometry* geometryPtr, const hdf5::H5GroupIO& geomGroup)
{
  auto* vertexGeomPtr = dynamic_cast<VertexGeom*>(geometryPtr);
  if(vertexGeomPtr == nullptr)
  {
    return MakeErrorResult(-502671, "Failed to finish importing legacy Vertex Geometry. Existing geometry is not of the correct type");
  }

  ReadGenericGeomDims(vertexGeomPtr, geomGroup);
  return {};
}

Result<> FinishImportingLegacyDataContainer(DataStructure& dataStructure, const hdf5::H5ContainerIO& parentReader, const DataPath& dataPath)
{
  const std::string& dcName = dataPath[0];
  auto dcGroup = parentReader.openGroup(dcName);

  // Check for geometry
  auto geomGroup = dcGroup.openGroup(legacy::k_GeometryTag.c_str());
  if(geomGroup.isValid())
  {
    auto* geometryPtr = dataStructure.getDataAs<IGeometry>(dataPath);
    if(geometryPtr == nullptr)
    {
      return MakeErrorResult(-502679, fmt::format("Failed to finish importing of geometry at path '{}'. Existing geometry not found.", dataPath.toString()));
    }

    std::string geomName;
    auto geomNameResult = geomGroup.readStringAttribute(legacy::k_GeometryTypeNameTag);
    if(geomNameResult.invalid())
    {
      return ConvertResult(std::move(geomNameResult));
    }
    geomName = std::move(geomNameResult.value());
    if(geomName == legacy::geometry_type::k_ImageGeom)
    {
      return FinishImportingLegacyImageGeom(dataStructure, geometryPtr, geomGroup);
    }
    if(geomName == legacy::geometry_type::k_EdgeGeom)
    {
      return FinishImportingLegacyEdgeGeom(dataStructure, geometryPtr, geomGroup);
    }
    if(geomName == legacy::geometry_type::k_HexGeom)
    {
      return FinishImportingLegacyHexGeom(dataStructure, geometryPtr, geomGroup);
    }
    if(geomName == legacy::geometry_type::k_QuadGeom)
    {
      return FinishImportingLegacyQuadGeom(dataStructure, geometryPtr, geomGroup);
    }
    if(geomName == legacy::geometry_type::k_RectGridGeom)
    {
      return FinishImportingLegacyRectGridGeom(dataStructure, geometryPtr, geomGroup);
    }
    if(geomName == legacy::geometry_type::k_TetrahedralGeom)
    {
      return FinishImportingLegacyTetrahedralGeom(dataStructure, geometryPtr, geomGroup);
    }
    if(geomName == legacy::geometry_type::k_TriangleGeom)
    {
      return FinishImportingLegacyTriangleGeom(dataStructure, geometryPtr, geomGroup);
    }
    if(geomName == legacy::geometry_type::k_VertexGeom)
    {
      return FinishImportingLegacyVertexGeom(dataStructure, geometryPtr, geomGroup);
    }
  }

  return {};
}

Result<std::vector<std::shared_ptr<DataObject>>> ImportLegacyDataObjectFromFile(const nx::core::hdf5::H5FileIO& fileReader, const DataPath& dataPath)
{
  DataStructure dataStructure;
  auto dcaGroup = fileReader.openGroup(k_LegacyDataStructureGroupTag);

  Result<> result;
  switch(dataPath.getLength())
  {
  case 1: {
    auto dcGroup = dcaGroup.openGroup(dataPath.toString());
    result = ReadLegacyDataContainer(dataStructure, dcGroup, false, false);
    break;
  }
  case 2: {
    auto attributeMatrixGroup = dcaGroup.openGroup(dataPath.toString());
    DataPath dcPath({dataPath[0]});
    dataStructure.makePath(dcPath);
    auto& container = dataStructure.getDataRef(dcPath);
    result = ReadLegacyAttributeMatrix(dataStructure, attributeMatrixGroup, container, false, false);
    break;
  }
  case 3: {
    auto dcGroup = dcaGroup.openGroup(dataPath[0]);
    auto attributeMatrixGroup = dcGroup.openGroup(dataPath[1]);
    result = ReadLegacyArray(dataStructure, attributeMatrixGroup, dataPath[2], false);
    break;
  }
  default:
    return MakeErrorResult<std::vector<std::shared_ptr<DataObject>>>(-59040,
                                                                     fmt::format("Failed to import DataObject at path '{}'. DataPath not supported by legacy DataStructure.", dataPath.toString()));
  }

  if(result.invalid())
  {
    return ConvertInvalidResult<std::vector<std::shared_ptr<DataObject>>>(std::move(result));
  }

  const DataMap& dataMap = dataStructure.getDataMap();
  if(dataMap.getSize() == 0)
  {
    return MakeErrorResult<std::vector<std::shared_ptr<DataObject>>>(-69040, fmt::format("Failed to import DataObject at path '{}'", dataPath.toString()));
  }

  auto item = dataMap.begin();
  return {std::vector<std::shared_ptr<DataObject>>{(*item).second}};
}

Result<> FinishImportingLegacyDataObject(DataStructure& dataStructure, const nx::core::hdf5::H5ContainerIO& parentReader, const DataPath& dataPath)
{
  // Statistics is a DataContainer child and is already materialized during metadata import.
  if(dataPath.getLength() >= 2 && dataPath[1] == "Statistics")
  {
    return {};
  }

  switch(dataPath.getLength())
  {
  case 1:
    return FinishImportingLegacyDataContainer(dataStructure, parentReader, dataPath);
  case 2: {
    auto* geometryPtr = dataStructure.getDataAs<IGeometry>(dataPath.getParent());
    if(geometryPtr != nullptr)
    {
      auto geometryGroup = parentReader.openGroup(dataPath[0]).openGroup(legacy::k_GeometryTag.c_str());
      auto dataset = geometryGroup.openDataset(dataPath.getTargetName());
      if(dataStructure.getDataAs<IDataArray>(dataPath) != nullptr)
      {
        if(dataPath.getTargetName() == legacy::k_VertexListName || dataPath.getTargetName() == legacy::k_XBoundsName || dataPath.getTargetName() == legacy::k_YBoundsName ||
           dataPath.getTargetName() == legacy::k_ZBoundsName)
        {
          return FinishImportingLegacyDataArrayImpl<float32>(dataStructure, dataset, dataPath);
        }
        if(dataPath.getTargetName() == legacy::k_EdgeListName || dataPath.getTargetName() == legacy::k_TriListName || dataPath.getTargetName() == legacy::k_QuadListName ||
           dataPath.getTargetName() == legacy::k_TetraListName || dataPath.getTargetName() == legacy::k_HexListName)
        {
          return FinishImportingLegacyDataArrayImpl<uint64>(dataStructure, dataset, dataPath);
        }
        return FinishImportingLegacyDataArray(dataStructure, dataset, dataPath);
      }
    }
    return {};
  }
  case 3:
    return FinishImportingLegacyArray(dataStructure, parentReader, dataPath);
  default:
    return MakeErrorResult(-520156, fmt::format("Could not read legacy DREAM3D data at path '{}'", dataPath.toString()));
  }
}

Result<DataStructure> ImportLegacyDataStructure(const nx::core::hdf5::H5FileIO& fileReader, bool preflight, std::shared_ptr<const IDataStoreFormatResolver> resolver,
                                                dream3d::NeutralMetadataHandout* metadata = nullptr)
{
  DataStructure dataStructure;
  dataStructure.setFormatResolver(std::move(resolver));

  auto dcaGroup = fileReader.openGroup(k_LegacyDataStructureGroupTag);

  // Iterate over DataContainers
  std::vector<Result<>> importResults;
  const auto dcNames = dcaGroup.getChildNames();
  for(const auto& dcName : dcNames)
  {
    auto dcGroup = dcaGroup.openGroup(dcName);
    importResults.push_back(ReadLegacyDataContainer(dataStructure, dcGroup, preflight, true, metadata));
  }

  auto result = nx::core::MergeResults(importResults);
  return nx::core::ConvertResultTo<DataStructure>(std::move(result), std::move(dataStructure));
}

Result<DataStructure> ImportLegacyDataStructure(const nx::core::hdf5::H5FileIO& fileReader, bool preflight)
{
  return ImportLegacyDataStructure(fileReader, preflight, {});
}
} // namespace

Result<DataStructure> dream3d::detail::ImportMetadata(const nx::core::hdf5::H5FileIO& fileReader, std::shared_ptr<const IDataStoreFormatResolver> resolver, NeutralMetadataHandout& metadata)
{
  const auto version = GetFileVersion(fileReader);
  if(version == k_CurrentFileVersion)
  {
    return hdf5::DataStructureReader::ReadFile(fileReader, true, std::move(resolver), &metadata.deferred_image_metadata);
  }
  if(version == k_LegacyFileVersion)
  {
    return ImportLegacyDataStructure(fileReader, true, std::move(resolver), &metadata);
  }
  return MakeErrorResult<DataStructure>(k_InvalidDataStructureVersion, fmt::format("Cannot import metadata from '{}': file version '{}' is not supported. Expected '{}' or '{}'.",
                                                                                   fileReader.getFilePath().string(), version, k_CurrentFileVersion, k_LegacyFileVersion));
}

Result<DataStructure> dream3d::ImportDataStructureFromFile(const nx::core::hdf5::H5FileIO& fileReader, bool preflight)
{
  const auto fileVersion = GetFileVersion(fileReader);
  if(fileVersion == k_CurrentFileVersion)
  {
    return ImportDataStructureV8(fileReader, preflight);
  }
  if(fileVersion == k_LegacyFileVersion)
  {
    return ImportLegacyDataStructure(fileReader, preflight);
  }
  return MakeErrorResult<DataStructure>(k_InvalidDataStructureVersion, fmt::format("Could not parse DataStructure version {}. Expected versions: {} or {}. Actual value: {}", fileVersion,
                                                                                   k_CurrentFileVersion, k_LegacyFileVersion, fileVersion));
}

Result<DataStructure> dream3d::ImportDataStructureFromFile(const std::filesystem::path& filePath, bool preflight)
{
  auto fileReader = nx::core::hdf5::H5FileIO::ReadFile(filePath);
  if(!fileReader.isValid())
  {
    return MakeErrorResult<DataStructure>(-1, fmt::format("DREAM3D::ImportDataStructureFromFile: Unable to open '{}' for reading", filePath.string()));
  }

  return ImportDataStructureFromFile(fileReader, preflight);
}

Result<Pipeline> dream3d::ImportPipelineFromFile(const nx::core::hdf5::H5FileIO& fileReader)
{
  Result<nlohmann::json> pipelineJson = ImportPipelineJsonFromFile(fileReader);
  if(pipelineJson.invalid())
  {
    return ConvertInvalidResult<Pipeline, nlohmann::json>(std::move(pipelineJson));
  }
  const auto fileVersion = GetFileVersion(fileReader);
  if(fileVersion == k_CurrentFileVersion)
  {
    if(GetPipelineVersion(fileReader) != k_CurrentPipelineVersion)
    {
      return MakeErrorResult<Pipeline>(k_InvalidPipelineVersion, fmt::format("Could not parse Pipeline version '{}'. Expected version: '{}'", GetPipelineVersion(fileReader), k_CurrentFileVersion));
    }
    return Pipeline::FromJson(pipelineJson.value());
  }
  if(fileVersion == k_LegacyFileVersion)
  {
    return Pipeline::FromSIMPLJson(pipelineJson.value());
  }
  return MakeErrorResult<Pipeline>(k_InvalidPipelineVersion, fmt::format("Could not parse file version '{}'", k_CurrentFileVersion));
}

Result<nlohmann::json> dream3d::ImportPipelineJsonFromFile(const nx::core::hdf5::H5FileIO& fileReader)
{
  auto pipelineGroupReader = fileReader.openGroup(k_PipelineJsonTag);

  auto pipelineDatasetReader = pipelineGroupReader.openDataset(k_PipelineJsonTag);
  auto pipelineJsonString = pipelineDatasetReader.readAsString();
  if(pipelineJsonString.empty())
  {
    return {nlohmann::json()};
  }
  return {nlohmann::json::parse(pipelineJsonString)};
}

Result<Pipeline> dream3d::ImportPipelineFromFile(const fs::path& filePath)
{
  if(!fs::exists(filePath))
  {
    return MakeErrorResult<Pipeline>(-1, fmt::format("DREAM3D::ImportPipelineFromFile: File does not exist. '{}'", filePath.string()));
  }
  auto fileReader = nx::core::hdf5::H5FileIO::ReadFile(filePath);
  if(!fileReader.isValid())
  {
    return MakeErrorResult<Pipeline>(-1, fmt::format("DREAM3D::ImportPipelineFromFile: Unable to open '{}' for reading", filePath.string()));
  }

  return ImportPipelineFromFile(fileReader);
}

Result<nlohmann::json> dream3d::ImportPipelineJsonFromFile(const fs::path& filePath)
{
  if(!fs::exists(filePath))
  {
    return MakeErrorResult<nlohmann::json>(-1, fmt::format("DREAM3D::ImportPipelineFromFile: File does not exist. '{}'", filePath.string()));
  }
  auto fileReader = nx::core::hdf5::H5FileIO::ReadFile(filePath);
  if(!fileReader.isValid())
  {
    return MakeErrorResult<nlohmann::json>(-1, fmt::format("DREAM3D::ImportPipelineFromFile: Unable to open '{}' for reading", filePath.string()));
  }

  return ImportPipelineJsonFromFile(fileReader);
}

Result<std::shared_ptr<DataObject>> dream3d::ImportDataObjectFromFile(const nx::core::hdf5::H5FileIO& fileReader, const DataPath& dataPath)
{
  const auto fileVersion = GetFileVersion(fileReader);
  if(fileVersion == k_CurrentFileVersion)
  {
    return hdf5::DataStructureReader::ReadObject(fileReader, dataPath);
  }
  if(fileVersion == k_LegacyFileVersion)
  {
    auto result = ImportLegacyDataObjectFromFile(fileReader, dataPath);
    if(result.invalid())
    {
      return ConvertInvalidResult<std::shared_ptr<DataObject>>(std::move(result));
    }
    std::vector<std::shared_ptr<DataObject>> value = result.value();
    if(!value.empty())
    {
      return MakeErrorResult<std::shared_ptr<DataObject>>(-48264, fmt::format("Error extracting a single DataObject from legacy DREAM3D file at path '{}'", dataPath.toString()));
    }
    return {result.value().front()};
  }
  return MakeErrorResult<std::shared_ptr<DataObject>>(-523242, fmt::format("Error extracting a single DataObject from legacy DREAM3D file at path '{}'", dataPath.toString()));
}

Result<std::vector<std::shared_ptr<DataObject>>> dream3d::ImportSelectDataObjectsFromFile(const nx::core::hdf5::H5FileIO& fileReader, const std::vector<DataPath>& dataPaths)
{
  std::vector<std::shared_ptr<DataObject>> dataObjects;
  for(const DataPath& dataPath : dataPaths)
  {
    auto importResult = ImportDataObjectFromFile(fileReader, dataPath);
    if(importResult.invalid())
    {
      return ConvertInvalidResult<std::vector<std::shared_ptr<DataObject>>>(std::move(importResult));
    }
    dataObjects.push_back(std::move(importResult.value()));
  }

  return {dataObjects};
}

namespace
{
struct PrepareImportedNumericStoreFunctor
{
  template <typename T>
  Result<> operator()(DataStructure& destination, const DataPath& destinationPath, IDataArray* array) const
  {
    auto* typedArrayPtr = dynamic_cast<DataArray<T>*>(array);
    if(typedArrayPtr == nullptr)
    {
      return MakeErrorResult(-6204, fmt::format("Cannot prepare imported numeric array '{}': the dispatched type does not match the array object.", destinationPath.toString()));
    }
    const auto* sourceStorePtr = typedArrayPtr->getIDataStore();
    if(sourceStorePtr == nullptr)
    {
      return MakeErrorResult(-6207, fmt::format("Cannot prepare imported numeric array '{}': the source store is unavailable.", destinationPath.toString()));
    }

    if(sourceStorePtr->getStoreType() == IDataStore::StoreType::Empty)
    {
      auto storeResult = data_store_utilities::CreatePlannedDataStore<T>(destination, destinationPath, typedArrayPtr->getTupleShape(), typedArrayPtr->getComponentShape(), "");
      if(storeResult.invalid())
      {
        return ConvertResult(std::move(storeResult));
      }
      auto warnings = std::move(storeResult.warnings());
      auto replaceResult = typedArrayPtr->setDataStore(std::move(storeResult.value()));
      PrependWarnings(replaceResult, warnings);
      return replaceResult;
    }

    Result<std::string> formatResult;
    try
    {
      const uint64 logicalBytes = CalculateStoreCopyBytes(typedArrayPtr->getTupleShape(), typedArrayPtr->getComponentShape(), sizeof(T));
      formatResult = ResolveNumericStorageFormat(destination, destinationPath, GetDataType<T>(), logicalBytes, "");
    } catch(const std::bad_alloc&)
    {
      throw;
    } catch(const std::exception& error)
    {
      return MakeErrorResult(-6207, fmt::format("Cannot size populated imported numeric array '{}': {}", destinationPath.toString(), error.what()));
    }
    if(formatResult.invalid())
    {
      return ConvertResult(std::move(formatResult));
    }

    const std::string selectedFormat = formatResult.value();
    auto warnings = std::move(formatResult.warnings());
    std::shared_ptr<AbstractDataStore<T>> copiedStore;
    try
    {
      std::shared_ptr<IDataStore> copiedBase(sourceStorePtr->deepCopy(selectedFormat));
      copiedStore = std::dynamic_pointer_cast<AbstractDataStore<T>>(copiedBase);
      if(copiedStore == nullptr)
      {
        throw std::runtime_error("the selected factory returned an incompatible numeric store");
      }
    } catch(const std::bad_alloc&)
    {
      throw;
    } catch(const std::exception& error)
    {
      auto result = MakeErrorResult(-6207, fmt::format("Cannot copy populated imported numeric array '{}' into selected format '{}': {}", destinationPath.toString(),
                                                       selectedFormat.empty() ? "in-memory" : selectedFormat, error.what()));
      result.warnings() = std::move(warnings);
      return result;
    }

    auto replaceResult = typedArrayPtr->setDataStore(std::move(copiedStore));
    PrependWarnings(replaceResult, warnings);
    if(replaceResult.invalid())
    {
      for(auto& error : replaceResult.errors())
      {
        error.message = fmt::format("Cannot install the copied store for imported numeric array '{}': {}", destinationPath.toString(), error.message);
      }
    }
    return replaceResult;
  }
};
} // namespace

Result<> dream3d::FinishImportingObjectPreflight(DataStructure& importStructure, DataStructure& dataStructure, const DataPath& dataPath)
{
  if(!importStructure.containsData(dataPath))
  {
    return MakeErrorResult(-6200, fmt::format("DataStructure Object Path '{}' does not exist for importing.", dataPath.toString()));
  }
  const auto importObject = importStructure.getSharedData(dataPath);
  const auto importData = std::shared_ptr<DataObject>(importObject->shallowCopy());
  // Clear all children before inserting into the DataStructure
  if(const auto importGroup = std::dynamic_pointer_cast<BaseGroup>(importData); importGroup != nullptr)
  {
    importGroup->clear();
  }

  Result<> preparationResult;
  if(auto* dataArrayPtr = dynamic_cast<IDataArray*>(importData.get()); dataArrayPtr != nullptr)
  {
    preparationResult = ExecuteDataFunction(PrepareImportedNumericStoreFunctor{}, dataArrayPtr->getDataType(), dataStructure, dataPath, dataArrayPtr);
    if(preparationResult.invalid())
    {
      return preparationResult;
    }
  }

  if(!dataStructure.insert(importData, dataPath.getParent()))
  {
    auto result = MakeErrorResult(-6202, fmt::format("Unable to insert DataObject at DataPath '{}' into the DataStructure", dataPath.toString()));
    result.warnings() = std::move(preparationResult.warnings());
    return result;
  }
  return preparationResult;
}

Result<> dream3d::FinishImportingObject(DataStructure& importStructure, DataStructure& dataStructure, const DataPath& dataPath, const nx::core::hdf5::H5FileIO& fileReader, bool preflight)
{
  // Insert the (metadata-only) object first; in preflight mode this is all the
  // work there is. The bulk-array read below is skipped for preflight because
  // preflight never populates array contents.
  Result<> insertResult = FinishImportingObjectPreflight(importStructure, dataStructure, dataPath);
  if(insertResult.invalid() || preflight)
  {
    return insertResult;
  }

  const auto* insertedObjectPtr = dataStructure.getData(dataPath);
  if(dynamic_cast<const IDataArray*>(insertedObjectPtr) == nullptr && dynamic_cast<const INeighborList*>(insertedObjectPtr) == nullptr &&
     dynamic_cast<const StringArray*>(insertedObjectPtr) == nullptr)
  {
    return insertResult;
  }

  auto materializeResult = detail::MaterializeImportedPaths(dataStructure, fileReader, {dataPath});
  materializeResult.warnings().insert(materializeResult.warnings().begin(), std::make_move_iterator(insertResult.warnings().begin()), std::make_move_iterator(insertResult.warnings().end()));
  return materializeResult;
}

Result<dream3d::FileDataType> dream3d::ReadFile(const nx::core::hdf5::H5FileIO& fileReader, bool preflight)
{
  // Pipeline pipeline;
  auto pipeline = ImportPipelineFromFile(fileReader);
  if(pipeline.invalid())
  {
    return {{nonstd::make_unexpected(std::move(pipeline.errors()))}, std::move(pipeline.warnings())};
  }

  auto dataStructure = ImportDataStructureFromFile(fileReader, preflight);
  if(dataStructure.invalid())
  {
    return {{nonstd::make_unexpected(std::move(dataStructure.errors()))}, std::move(dataStructure.warnings())};
  }

  return {dream3d::FileDataType{std::move(pipeline.value()), std::move(dataStructure.value())}};
}

Result<dream3d::FileDataType> dream3d::ReadFile(const std::filesystem::path& path)
{
  auto reader = nx::core::hdf5::H5FileIO::ReadFile(path);
  nx::core::hdf5::ErrorType error = 0;

  Result<FileDataType> fileData = ReadFile(reader, error != 0);
  if(error < 0)
  {
    return MakeErrorResult<FileDataType>(-1, fmt::format("DREAM3D::ReadFile: Unable to read '{}'", path.string()));
  }
  return fileData;
}

namespace
{
Result<> WritePipeline(nx::core::hdf5::H5FileIO& fileWriter, const Pipeline& pipeline)
{
  if(!fileWriter.isValid())
  {
    return MakeErrorResult(-100, "Cannot Write to Invalid FileWriter");
  }

  auto pipelineGroupWriter = fileWriter.createGroup(k_PipelineJsonTag);
  if(Result<> result = pipelineGroupWriter.writeScalarAttribute(k_PipelineVersionTag, static_cast<dream3d::PipelineVersionType>(k_CurrentPipelineVersion)); result.invalid())
  {
    return result;
  }
  if(Result<> result = pipelineGroupWriter.writeStringAttribute(k_PipelineNameTag, pipeline.getName()); result.invalid())
  {
    return result;
  }

  auto pipelineDatasetWriter = pipelineGroupWriter.createDataset(k_PipelineJsonTag);
  std::string pipelineString = pipeline.toJson().dump();
  // writeString() closes the dataset it creates and reports a failed close (-20606).
  return pipelineDatasetWriter.writeString(pipelineString);
}

Result<> WriteFileVersion(nx::core::hdf5::H5FileIO& fileWriter)
{
  return fileWriter.writeStringAttribute(k_FileVersionTag, dream3d::k_CurrentFileVersion.str());
}

/**
 * @brief Writes the file version, the pipeline and the DataStructure group with the caller's writer.
 *
 * The caller keeps the writer, so it can read the written object paths after the file is closed.
 */
Result<> WriteContents(hdf5::H5FileIO& fileWriter, const Pipeline& pipeline, const DataStructure& dataStructure, hdf5::DataStructureWriter& writer)
{
  auto result = WriteFileVersion(fileWriter);
  if(result.invalid())
  {
    return result;
  }

  result = WritePipeline(fileWriter, pipeline);
  if(result.invalid())
  {
    return result;
  }
  // The group closes when this function returns, before the caller closes the file.
  auto group = fileWriter.createGroup(k_DataStructureGroupTag);
  return writer.writeDataStructure(dataStructure, group);
}
} // namespace

Result<> dream3d::WriteFile(nx::core::hdf5::H5FileIO& fileWriter, const FileDataType& fileData)
{
  return WriteFile(fileWriter, fileData.first, fileData.second);
}

Result<> dream3d::WriteFile(nx::core::hdf5::H5FileIO& fileWriter, const Pipeline& pipeline, const DataStructure& dataStructure)
{
  return WriteFile(fileWriter, pipeline, dataStructure, nx::core::hdf5::DataStructureWriter::WriteOptions{});
}

Result<> dream3d::WriteFile(nx::core::hdf5::H5FileIO& fileWriter, const Pipeline& pipeline, const DataStructure& dataStructure, const nx::core::hdf5::DataStructureWriter::WriteOptions& options)
{
  hdf5::DataStructureWriter writer;
  writer.setWriteOptions(options);
  return WriteContents(fileWriter, pipeline, dataStructure, writer);
}

namespace
{
constexpr int32 k_WriteCancelledError = -1;
constexpr int32 k_XdmfReplacementError = -78500;

/**
 * @brief Creates an HDF5 file at path, writes the DREAM3D content into it and closes it.
 *
 * HDF5 truncates an existing file at path when it creates the new one. A caller that must keep the existing file
 * until the write succeeds passes a staged path. The file is closed when this returns; writer keeps the written
 * object paths.
 */
Result<> WriteDream3dFileInPlace(const fs::path& path, const DataStructure& dataStructure, const Pipeline& pipeline, hdf5::DataStructureWriter& writer)
{
  auto fileWriter = hdf5::H5FileIO::WriteFile(path);
  if(!fileWriter.isValid())
  {
    return MakeErrorResult(-9045, fmt::format("Failed to create DREAM3D file at path '{}'", path));
  }

  auto result = WriteContents(fileWriter, pipeline, dataStructure, writer);
  return MergeResults(std::move(result), fileWriter.close());
}
} // namespace

Result<> dream3d::WriteFile(const fs::path& path, const DataStructure& dataStructure, const Pipeline& pipeline, bool writeXdmf)
{
  return WriteFile(path, dataStructure, pipeline, writeXdmf, nx::core::hdf5::DataStructureWriter::WriteOptions{});
}

Result<> dream3d::WriteFile(const std::filesystem::path& path, const DataStructure& dataStructure, const Pipeline& pipeline, bool writeXdmf,
                            const nx::core::hdf5::DataStructureWriter::WriteOptions& options, const std::atomic_bool* shouldCancel)
{
  // Write both files beside the destination first. The existing files change only after every write succeeded.
  auto atomicFileResult = AtomicFile::Create(path);
  if(atomicFileResult.invalid())
  {
    return ConvertResult(std::move(atomicFileResult));
  }
  AtomicFile atomicFile = std::move(atomicFileResult.value());
  const fs::path stagedPath = atomicFile.tempFilePath();

  hdf5::DataStructureWriter writer;
  writer.setWriteOptions(options);
  auto result = WriteDream3dFileInPlace(stagedPath, dataStructure, pipeline, writer);
  if(result.invalid())
  {
    return result;
  }

  // The staged file has the destination's file name, so the XDMF references stay valid after the commit.
  const fs::path stagedSidecar = fs::path(stagedPath).replace_extension(".xdmf");
  if(writeXdmf)
  {
    result = MergeResults(std::move(result), WriteXdmf(stagedSidecar, dataStructure, fmt::format("{}", path.filename())));
    if(result.invalid())
    {
      return result;
    }
  }

  if(shouldCancel != nullptr && *shouldCancel)
  {
    return MakeErrorResult(k_WriteCancelledError, "Filter cancelled");
  }

  // After a verified replacement of an existing file, the registered managers update the arrays that read it. Their
  // warnings come back with a valid result.
  const auto app = Application::Instance();
  auto commitResult = atomicFile.commit([&](const fs::path& destination, const FileIdentity* target, const FileIdentity& installed) {
    Result<> reattached;
    if(target != nullptr && app != nullptr)
    {
      reattached.warnings() = app->getIOCollection().reattach(dataStructure, writer.getWrittenObjectPaths(), destination, *target, installed);
    }
    return reattached;
  });
  result = MergeResults(std::move(result), std::move(commitResult));
  if(result.invalid())
  {
    return result;
  }

  if(writeXdmf)
  {
    const fs::path sidecar = fs::path(path).replace_extension(".xdmf");
    const auto outcome = InstallReplacementFile(stagedSidecar, sidecar);
    if(outcome.error)
    {
      const std::string_view recoveryAdvice = outcome.retries_exhausted ? "The .xdmf file may be open in another program, or you may not have permission to replace it. "
                                                                          "Close programs that use the .xdmf file and save again." :
                                                                          "The .xdmf file or the output folder may be read-only, or you may not have permission to replace the file. "
                                                                          "Fix any read-only settings or permissions and save again.";
      const auto message = fmt::format("The .dream3d file '{}' was saved. Its .xdmf file '{}' could not be saved. "
                                       "An existing .xdmf file at that path may not match the new .dream3d file. {} {}",
                                       path, sidecar, recoveryAdvice, DescribeFileReplacementSystemError(outcome));
      return MergeResults(std::move(result), MakeErrorResult(k_XdmfReplacementError, message));
    }
  }

  return result;
}

Result<> dream3d::WriteRecoveryFile(const fs::path& path, const DataStructure& dataStructure, const Pipeline& pipeline, std::optional<fs::path> userDataFilePath)
{
  // Redirect mode records only file version and the authoritative user-data path.
  // The user file or its paired pipeline already owns all serialized content.
  if(userDataFilePath.has_value())
  {
    auto fileWriter = nx::core::hdf5::H5FileIO::WriteFile(path);
    if(!fileWriter.isValid())
    {
      return MakeErrorResult(-9046, fmt::format("Failed to create recovery file at path '{}'", path));
    }
    auto versionResult = WriteFileVersion(fileWriter);
    if(versionResult.invalid())
    {
      return versionResult;
    }
    // An absolute path keeps the redirect valid after a working-directory change.
    const fs::path absUserPath = fs::absolute(*userDataFilePath);
    auto result = fileWriter.writeStringAttribute(k_UserDataFilePathTag.str(), absUserPath.string());
    return MergeResults(std::move(result), fileWriter.close());
  }

  // Full recovery delegates OOC placeholder metadata to registered recovery writers.
  // Without one, the writer serializes in-core arrays normally. The caller stages the recovery file.
  hdf5::DataStructureWriter writer;
  return WriteDream3dFileInPlace(path, dataStructure, pipeline, writer);
}

Result<std::optional<fs::path>> dream3d::ReadUserDataFilePathAttribute(const fs::path& recoveryFilePath)
{
  auto fileReader = nx::core::hdf5::H5FileIO::ReadFile(recoveryFilePath);
  if(!fileReader.isValid())
  {
    return MakeErrorResult<std::optional<fs::path>>(-9047, fmt::format("Failed to open recovery file at path {}", recoveryFilePath.string()));
  }

  // Attribute absence identifies a data-carrying recovery file. Probe before
  // reading because readStringAttribute reports absence as an error.
  if(!fileReader.hasAttribute(k_UserDataFilePathTag.str()))
  {
    return {std::optional<fs::path>{}};
  }

  auto attrResult = fileReader.readStringAttribute(k_UserDataFilePathTag.str());
  if(attrResult.invalid())
  {
    return ConvertInvalidResult<std::optional<fs::path>>(std::move(attrResult));
  }
  return {std::optional<fs::path>{fs::path(attrResult.value())}};
}

Result<> dream3d::AppendFile(const fs::path& path, const DataStructure& dataStructure, const DataPath& dataPath)
{
  auto file = nx::core::hdf5::H5FileIO::AppendFile(path);
  if(!file.isValid())
  {
    return MakeErrorResult(-1, fmt::format("Unable to open '{}' for appending", path));
  }

  const auto fileVersion = GetFileVersion(file);
  if(fileVersion != k_CurrentFileVersion)
  {
    return MakeErrorResult(-2, fmt::format("DREAM3D::AppendFile: Incompatible file version '{}'. Expected '{}'", fileVersion, k_CurrentFileVersion));
  }
  auto result = hdf5::DataStructureWriter::AppendFile(file, dataStructure, dataPath);
  return MergeResults(std::move(result), file.close());
}

std::vector<nx::core::DataPath> dream3d::ExpandSelectedPathsToAncestors(const std::vector<nx::core::DataPath>& selectedPaths)
{
  std::vector<nx::core::DataPath> finalDataPaths;
  for(const auto& dataPath : selectedPaths)
  {
    auto pathVector = dataPath.getPathVector();
    for(size_t i = 1; i <= dataPath.getLength(); ++i)
    {
      auto dataPathPart = nx::core::DataPath(std::vector<std::string>(pathVector.begin(), pathVector.begin() + i));
      if(std::ranges::find(finalDataPaths, dataPathPart) == finalDataPaths.end())
      {
        finalDataPaths.push_back(dataPathPart);
      }
    }
  }

  return finalDataPaths;
}

std::vector<nx::core::DataPath> dream3d::ExpandSelectedPathsToDescendants(const std::vector<nx::core::DataPath>& selectedPaths, const std::vector<nx::core::DataPath>& allPaths)
{
  std::vector<nx::core::DataPath> expandedDataPaths = selectedPaths;
  for(const auto& dataPath : selectedPaths)
  {
    for(const auto& candidateDataPath : allPaths)
    {
      if(candidateDataPath.getLength() <= dataPath.getLength())
      {
        continue;
      }

      bool isEqual = true;
      for(size_t i = 0; i < dataPath.getPathVector().size(); ++i)
      {
        if(dataPath.getPathVector()[i] != candidateDataPath.getPathVector()[i])
        {
          isEqual = false;
        }
      }
      if(isEqual)
      {
        expandedDataPaths.push_back(candidateDataPath);
      }
    }
  }

  return expandedDataPaths;
}

namespace
{
/**
 * @brief Builds a metadata-only DataStructure from an open file.
 * @param fileReader Provides a current or legacy DREAM3D file.
 * @return Metadata structure or unsupported-version/import error.
 */
Result<DataStructure> LoadDataStructureMetadataInternal(const nx::core::hdf5::H5FileIO& fileReader)
{
  const auto fileVersion = dream3d::GetFileVersion(fileReader);
  if(fileVersion == dream3d::k_CurrentFileVersion)
  {
    return ImportDataStructureV8(fileReader, true);
  }
  if(fileVersion == dream3d::k_LegacyFileVersion)
  {
    return ImportLegacyDataStructure(fileReader, true);
  }
  return MakeErrorResult<DataStructure>(dream3d::k_InvalidDataStructureVersion, fmt::format("Could not parse DataStructure version {}. Expected versions: {} or {}. Actual value: {}", fileVersion,
                                                                                            dream3d::k_CurrentFileVersion, dream3d::k_LegacyFileVersion, fileVersion));
}

/**
 * @brief Inserts and optionally materializes one DataObject.
 * @param importStructure Provides imported metadata.
 * @param dataStructure Receives a shallow object copy.
 * @param dataPath Identifies the object.
 * @param fileReader Provides stored data during eager loading.
 * @param preflight Inserts only metadata when true.
 * @return Lookup, insertion, version, or HDF5 read error, or success.
 */
Result<> LoadDataObjectFromHDF5(DataStructure& importStructure, DataStructure& dataStructure, const DataPath& dataPath, const nx::core::hdf5::H5FileIO& fileReader, bool preflight)
{
  return dream3d::FinishImportingObject(importStructure, dataStructure, dataPath, fileReader, preflight);
}

/**
 * @brief Materializes one already-inserted DataObject.
 * @param dataStructure Provides the destination object.
 * @param dataPath Identifies the object.
 * @param fileReader Provides stored data.
 * @return Lookup, version, or HDF5 read error, or success.
 *
 * Empty-placeholder cleanup and import finalizers share this eager-load path.
 */
Result<> EagerLoadDataFromHDF5(DataStructure& dataStructure, const DataPath& dataPath, const nx::core::hdf5::H5FileIO& fileReader)
{
  const auto dataPtr = dataStructure.getSharedData(dataPath);
  if(dataPtr == nullptr)
  {
    return MakeErrorResult(-6203, fmt::format("Cannot eager-load HDF5 data at DataPath '{}'. DataObject does not exist in the DataStructure.", dataPath.toString()));
  }

  const auto fileVersion = dream3d::GetFileVersion(fileReader);
  if(fileVersion == dream3d::k_CurrentFileVersion)
  {
    return hdf5::DataStructureReader::FinishImportingObject(dataStructure, fileReader, dataPath);
  }
  if(fileVersion == dream3d::k_LegacyFileVersion)
  {
    const auto dataStructureReader = fileReader.openGroup(k_LegacyDataStructureGroupTag);
    return FinishImportingLegacyDataObject(dataStructure, dataStructureReader, dataPath);
  }
  return {};
}

/**
 * @brief Removes objects that are not retained paths or their ancestors.
 * @param ds Provides and receives the hierarchy.
 * @param keepPaths Specifies retained paths.
 */
void PruneDataStructure(DataStructure& dataStructure, const std::vector<DataPath>& keepPaths)
{
  auto allPaths = dataStructure.getAllDataPaths();
  // Remove children before their parent groups.
  std::ranges::sort(allPaths, [](const DataPath& a, const DataPath& b) { return a.getLength() > b.getLength(); });

  for(const auto& existingPath : allPaths)
  {
    bool isNeeded = false;
    for(const auto& requestedPath : keepPaths)
    {
      if(existingPath == requestedPath)
      {
        isNeeded = true;
        break;
      }
      const auto& existingVec = existingPath.getPathVector();
      const auto& requestedVec = requestedPath.getPathVector();
      if(existingVec.size() < requestedVec.size())
      {
        bool isPrefix = true;
        for(usize i = 0; i < existingVec.size(); ++i)
        {
          if(existingVec[i] != requestedVec[i])
          {
            isPrefix = false;
            break;
          }
        }
        if(isPrefix)
        {
          isNeeded = true;
          break;
        }
      }
    }
    if(!isNeeded)
    {
      dataStructure.removeData(existingPath);
    }
  }
}

/**
 * @struct IsEmptyListStoreFunctor
 * @brief Detects a typed EmptyListStore placeholder.
 *
 * Runtime dispatch resolves the NeighborList scalar type. Finalizers and core
 * cleanup use the same placeholder test.
 */
struct IsEmptyListStoreFunctor
{
  /**
   * @brief Tests one typed NeighborList store.
   * @tparam T Specifies the list scalar type.
   * @param neighborList Provides the runtime list.
   * @return True when the list uses EmptyListStore<T>.
   */
  template <typename T>
  bool operator()(INeighborList* neighborList) const
  {
    auto* typedListPtr = dynamic_cast<NeighborList<T>*>(neighborList);
    if(typedListPtr == nullptr)
    {
      return false;
    }
    return dynamic_cast<EmptyListStore<T>*>(typedListPtr->getIListStore()) != nullptr;
  }
};

Result<> MaterializeImportedPathsImpl(DataStructure& dataStructure, const nx::core::hdf5::H5FileIO& dataFileReader, const std::vector<DataPath>& importedLeafPaths)
{
  Result<> result;
  auto handlerResult = Application::GetOrCreateInstance()->getIOCollection().onImportFinalize(dataStructure, importedLeafPaths, dataFileReader);
  if(handlerResult.has_value())
  {
    if(handlerResult->invalid())
    {
      return std::move(*handlerResult);
    }
    result.warnings() = std::move(handlerResult->warnings());
  }

  for(const auto& dataPath : importedLeafPaths)
  {
    auto* dataObjectPtr = dataStructure.getData(dataPath);
    if(dataObjectPtr == nullptr)
    {
      continue;
    }

    bool eagerLoad = false;
    if(const auto* dataArrayPtr = dynamic_cast<const IDataArray*>(dataObjectPtr); dataArrayPtr != nullptr)
    {
      const auto* storePtr = dataArrayPtr->getIDataStore();
      if(storePtr != nullptr && storePtr->getStoreType() == IDataStore::StoreType::Empty)
      {
        const std::string recordedFormat = storePtr->getDataFormat();
        auto formatResult = ValidateNumericStorageFormat(recordedFormat);
        if(formatResult.invalid())
        {
          for(auto& error : formatResult.errors())
          {
            error.message = fmt::format("Cannot validate the recorded storage plan '{}' for imported numeric array '{}' from file '{}': {}", recordedFormat, dataPath.toString(),
                                        dataFileReader.getFilePath().string(), error.message);
          }
          auto errorResult = ConvertResult(std::move(formatResult));
          errorResult.warnings().insert(errorResult.warnings().begin(), std::make_move_iterator(result.warnings().begin()), std::make_move_iterator(result.warnings().end()));
          return errorResult;
        }
        for(auto&& warning : formatResult.warnings())
        {
          result.warnings().push_back(std::move(warning));
        }
        // An unresolved plan is only a failure when some manager was supposed to resolve it. With no
        // registered finalizer there is nothing to honor the plan, so core falls back to an in-memory
        // store instead of refusing the import.
        if(!formatResult.value().empty() && Application::GetOrCreateInstance()->getIOCollection().anyManagerFinalizesImport())
        {
          auto errorResult =
              MakeErrorResult(-6205, fmt::format("Cannot materialize imported numeric array '{}' from file '{}' because its recorded storage plan '{}' was not handled by a registered finalizer.",
                                                 dataPath.toString(), dataFileReader.getFilePath().string(), formatResult.value()));
          errorResult.warnings() = std::move(result.warnings());
          return errorResult;
        }
        eagerLoad = true;
      }
    }
    else if(auto* neighborListPtr = dynamic_cast<INeighborList*>(dataObjectPtr); neighborListPtr != nullptr)
    {
      eagerLoad = ExecuteNeighborFunction(IsEmptyListStoreFunctor{}, neighborListPtr->getDataType(), neighborListPtr);
    }
    else if(const auto* stringArrayPtr = dynamic_cast<const StringArray*>(dataObjectPtr); stringArrayPtr != nullptr)
    {
      eagerLoad = stringArrayPtr->isPlaceholder();
    }

    if(eagerLoad)
    {
      auto eagerResult = EagerLoadDataFromHDF5(dataStructure, dataPath, dataFileReader);
      if(eagerResult.invalid())
      {
        eagerResult.warnings().insert(eagerResult.warnings().begin(), std::make_move_iterator(result.warnings().begin()), std::make_move_iterator(result.warnings().end()));
        return eagerResult;
      }
      for(auto&& warning : eagerResult.warnings())
      {
        result.warnings().push_back(std::move(warning));
      }
    }
  }
  return result;
}

/**
 * @brief Loads selected paths with optional deferred finalization.
 * @param filePath Identifies the file.
 * @param paths Specifies objects to insert and arrays to finalize.
 * @param resolver Specifies per-DataStructure storage policy, or null for default.
 * @return Materialized DataStructure, propagated warnings, or import error.
 *
 * The method builds metadata, inserts ancestors before children, and stamps the
 * resolver before finalization. Core then materializes placeholders that remain.
 */
Result<> EagerLoadEmptyPlaceholders(DataStructure& dataStructure, const nx::core::hdf5::H5FileIO& dataFileReader)
{
  Result<> result;
  for(const auto& dataPath : dataStructure.getAllDataPaths())
  {
    auto* dataObjPtr = dataStructure.getData(dataPath);
    if(dataObjPtr == nullptr)
    {
      continue;
    }

    bool isPlaceholder = false;
    if(const auto* dataArrayPtr = dynamic_cast<const IDataArray*>(dataObjPtr); dataArrayPtr != nullptr)
    {
      const auto* storePtr = dataArrayPtr->getIDataStore();
      isPlaceholder = (storePtr != nullptr && storePtr->getStoreType() == IDataStore::StoreType::Empty);
      if(isPlaceholder)
      {
        // The placeholder records the storage plan the file asked for. Honor it here: a plan that no
        // registered factory recognizes cannot be satisfied, and a plan that survives a finalizer pass
        // means the manager that owns it declined the array.
        const std::string recordedFormat = storePtr->getDataFormat();
        auto formatResult = ValidateNumericStorageFormat(recordedFormat);
        if(formatResult.invalid())
        {
          for(auto& error : formatResult.errors())
          {
            error.message = fmt::format("Cannot validate the recorded storage plan '{}' for imported numeric array '{}' from file '{}': {}", recordedFormat, dataPath.toString(),
                                        dataFileReader.getFilePath().string(), error.message);
          }
          return MergeResults(std::move(result), ConvertResult(std::move(formatResult)));
        }
        // With no finalizer registered nothing can honor an out-of-core plan, so core falls back to an
        // in-memory store rather than refusing a file it can still read.
        if(!formatResult.value().empty() && Application::GetOrCreateInstance()->getIOCollection().anyManagerFinalizesImport())
        {
          return MergeResults(std::move(result),
                              MakeErrorResult(-6205, fmt::format("Cannot materialize imported numeric array '{}' from file '{}' because its recorded storage plan '{}' was not handled by a "
                                                                 "registered finalizer.",
                                                                 dataPath.toString(), dataFileReader.getFilePath().string(), formatResult.value())));
        }
      }
    }
    else if(auto* neighborListPtr = dynamic_cast<INeighborList*>(dataObjPtr); neighborListPtr != nullptr)
    {
      isPlaceholder = ExecuteNeighborFunction(IsEmptyListStoreFunctor{}, neighborListPtr->getDataType(), neighborListPtr);
    }
    else if(const auto* stringArrayPtr = dynamic_cast<const StringArray*>(dataObjPtr); stringArrayPtr != nullptr)
    {
      // Tuple count does not identify an EmptyStringStore. Use its explicit placeholder state.
      isPlaceholder = stringArrayPtr->isPlaceholder();
    }

    if(isPlaceholder)
    {
      auto eagerLoadResult = EagerLoadDataFromHDF5(dataStructure, dataPath, dataFileReader);
      result = MergeResults(std::move(result), std::move(eagerLoadResult));
      if(result.invalid())
      {
        return result;
      }
    }
  }
  return result;
}

Result<DataStructure> LoadDataStructureWithHandler(const fs::path& filePath, const std::vector<DataPath>& paths, std::shared_ptr<const IDataStoreFormatResolver> resolver = nullptr)
{
  auto fileReader = nx::core::hdf5::H5FileIO::ReadFile(filePath);
  if(!fileReader.isValid())
  {
    return MakeErrorResult<DataStructure>(-1, fmt::format("Failed to open .dream3d file '{}'. Check that the file exists and is a valid HDF5 file.", filePath.string()));
  }

  // Build the placeholder hierarchy before selecting objects.
  auto metadataResult = LoadDataStructureMetadataInternal(fileReader);
  if(metadataResult.invalid())
  {
    return metadataResult;
  }
  DataStructure importStructure = std::move(metadataResult.value());
  Result<> result;
  result.warnings() = std::move(metadataResult.warnings());

  // Use a separate handle for the materialization phase.
  auto dataFileReader = nx::core::hdf5::H5FileIO::ReadFile(filePath);

  // Always defer. Every imported numeric array must have its storage plan resolved through the
  // format resolver, which only happens on the placeholder path, so that path runs even when no
  // finalizer will claim the array.
  DataIOCollection& ioCollection = Application::GetOrCreateInstance()->getIOCollection();
  constexpr bool k_UseDeferredLoad = true;

  // Insert ancestors before their requested descendants.
  auto allPaths = dream3d::ExpandSelectedPathsToAncestors(paths);
  std::ranges::sort(allPaths, [](const DataPath& a, const DataPath& b) { return a.getLength() < b.getLength(); });

  DataStructure dataStructure;
  // Install storage policy before any finalizer selects array stores.
  dataStructure.setFormatResolver(std::move(resolver));
  for(const auto& objectPath : allPaths)
  {
    auto objectResult = LoadDataObjectFromHDF5(importStructure, dataStructure, objectPath, dataFileReader, k_UseDeferredLoad);
    result = MergeResults(std::move(result), std::move(objectResult));
    if(result.invalid())
    {
      return ConvertInvalidResult<DataStructure>(std::move(result));
    }
  }

  {
    // Let registered managers attach or materialize their selected stores.
    auto handlerResult = ioCollection.onImportFinalize(dataStructure, paths, dataFileReader);
    if(handlerResult.has_value())
    {
      result = MergeResults(std::move(result), std::move(*handlerResult));
      if(result.invalid())
      {
        return ConvertInvalidResult<DataStructure>(std::move(result));
      }
    }

    // Core materializes every placeholder left by the finalizer.
    auto sweepResult = EagerLoadEmptyPlaceholders(dataStructure, dataFileReader);
    result = MergeResults(std::move(result), std::move(sweepResult));
    if(result.invalid())
    {
      return ConvertInvalidResult<DataStructure>(std::move(result));
    }
  }

  result = MergeResults(std::move(result), hdf5::RectGridGeomIO::ValidateImportedBounds(dataStructure, filePath));
  if(result.invalid())
  {
    return ConvertInvalidResult<DataStructure>(std::move(result));
  }
  return ConvertResultTo<DataStructure>(std::move(result), std::move(dataStructure));
}
} // namespace

Result<> dream3d::detail::MaterializeImportedPaths(DataStructure& preparedStructure, const hdf5::H5FileIO& fileReader, const std::vector<DataPath>& importedLeafPaths)
{
  return MaterializeImportedPathsImpl(preparedStructure, fileReader, importedLeafPaths);
}

Result<DataStructure> dream3d::LoadDataStructureMetadata(const fs::path& path)
{
  auto fileReader = nx::core::hdf5::H5FileIO::ReadFile(path);
  if(!fileReader.isValid())
  {
    return MakeErrorResult<DataStructure>(-1, fmt::format("Failed to open .dream3d file '{}'. Check that the file exists and is a valid HDF5 file.", path.string()));
  }
  return LoadDataStructureMetadataInternal(fileReader);
}

Result<DataStructure> dream3d::LoadDataStructure(const fs::path& path)
{
  // Delegate to the resolver-aware overload with no resolver, which uses the process default.
  return dream3d::LoadDataStructure(path, nullptr);
}

Result<DataStructure> dream3d::LoadDataStructure(const fs::path& path, std::shared_ptr<const IDataStoreFormatResolver> resolver)
{
  auto metadataResult = dream3d::LoadDataStructureMetadata(path);
  if(metadataResult.invalid())
  {
    return metadataResult;
  }
  std::vector<DataPath> allPaths = metadataResult.value().getAllDataPaths();
  return LoadDataStructureWithHandler(path, allPaths, std::move(resolver));
}

Result<DataStructure> dream3d::LoadDataStructureArrays(const fs::path& path, const std::vector<DataPath>& dataPaths)
{
  // Delegate to the resolver-aware overload with no resolver, which uses the process default.
  return dream3d::LoadDataStructureArrays(path, dataPaths, nullptr);
}

Result<DataStructure> dream3d::LoadDataStructureArrays(const fs::path& path, const std::vector<DataPath>& dataPaths, std::shared_ptr<const IDataStoreFormatResolver> resolver)
{
  auto result = LoadDataStructureWithHandler(path, dataPaths, std::move(resolver));
  if(result.invalid())
  {
    return result;
  }
  PruneDataStructure(result.value(), dataPaths);
  return result;
}

Result<DataStructure> dream3d::LoadDataStructureArraysMetadata(const fs::path& path, const std::vector<DataPath>& dataPaths)
{
  auto result = dream3d::LoadDataStructureMetadata(path);
  if(result.invalid())
  {
    return result;
  }
  PruneDataStructure(result.value(), dataPaths);
  return result;
}
