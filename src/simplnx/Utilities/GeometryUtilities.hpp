#pragma once

#include <array>
#include <string_view>

#include "simplnx/Common/Range.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry2D.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry3D.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/RectGridGeom.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"

namespace nx::core::geometry_utilities
{
/**
 * @brief Identifies overflow in one padded extent.
 */
inline constexpr int32 k_PaddedExtentOverflowError = -86025;
/**
 * @brief Identifies overflow in the padded tuple product.
 */
inline constexpr int32 k_PaddedTupleOverflowError = -86026;

/**
 * @brief Checks positive Image Geometry dimensions and their tuple product during preflight.
 * @param dimensions Gives requested XYZ counts.
 * @param name Identifies the active parameter in diagnostics.
 * @param code Identifies dimension or product errors for the caller.
 * @pre dimensions has three components.
 * @return Representable XYZ dimensions, or an error with the rejected axis or tuple product.
 */
SIMPLNX_EXPORT Result<SizeVec3Type> ValidateImageDimensions(nonstd::span<const uint64> dimensions, std::string_view name, int32 code);

/**
 * @brief Rejects nonfinite vector components.
 * @param values Supplies components in XYZ order.
 * @param parameterName Identifies the parameter in diagnostics.
 * @param errorCode Identifies the rejected domain.
 * @return Error naming the first nonfinite component.
 */
SIMPLNX_EXPORT Result<> ValidateFiniteVector(nonstd::span<const float32> values, std::string_view parameterName, int32 errorCode);

/**
 * @brief Requires finite, strictly positive vector components.
 * @param values Supplies components in XYZ order.
 * @param parameterName Identifies the parameter in diagnostics.
 * @param errorCode Identifies the rejected domain.
 * @return Error naming the first invalid component.
 */
SIMPLNX_EXPORT Result<> ValidatePositiveFiniteVector(nonstd::span<const float32> values, std::string_view parameterName, int32 errorCode);

/**
 * @brief Computes padded extents and checks their tuple product without allocation.
 * @param dims Supplies source extents in XYZ order.
 * @param padding Supplies minimum and maximum padding per axis.
 * @param active Selects the axes to pad.
 * @pre Active padding values are nonnegative.
 * @return Padded dimensions, or an extent or tuple-product overflow error.
 */
SIMPLNX_EXPORT Result<SizeVec3Type> ComputePaddedDimensions(const SizeVec3Type& dims, const std::array<std::array<int32, 2>, 3>& padding, const std::array<bool, 3>& active);

/**
 * @brief The FindUniqueIdsImpl class implements a threaded algorithm that determines the set of
 * unique vertices in a given geometry
 */
class SIMPLNX_EXPORT FindUniqueIdsImpl
{
public:
  using VertexStoreType = nx::core::AbstractDataStore<nx::core::IGeometry::SharedVertexListType::value_type>;
  FindUniqueIdsImpl(VertexStoreType& vertexStore, const std::vector<std::vector<size_t>>& nodesInBin, nx::core::Int64AbstractDataStoreType& uniqueIds);

  void convert(size_t start, size_t end) const;
  void operator()(const Range& range) const;

private:
  const VertexStoreType& m_VertexStore;
  const std::vector<std::vector<size_t>>& m_NodesInBin;
  nx::core::Int64AbstractDataStoreType& m_UniqueIds;
};

/**
 * @brief Computes the bounding box used for basic partitioning of a node geometry.
 * @param geometry Supplies the input vertices.
 * @return Padded bounds, or an invalid box when the input space is unknown.
 */
SIMPLNX_EXPORT BoundingBox3DfType GetPaddedNodePartitionBounds(const INodeGeometry0D& geometry);

/**
 * @brief Calculates the X,Y,Z partition length for a given geometry if the geometry were partitioned into equal numberOfPartitionsPerAxis partitions.
 * @param geometry The geometry to be partitioned
 * @param numberOfPartitionsPerAxis The number of partitions in each axis
 * @return Partition lengths or a geometry validation error.
 */
SIMPLNX_EXPORT Result<FloatVec3Type> CalculatePartitionLengthsByPartitionCount(const INodeGeometry0D& geometry, const SizeVec3Type& numberOfPartitionsPerAxis);

/**
 * @brief Calculates the X,Y,Z partition length for a given Image geometry if the geometry were partitioned into equal numberOfPartitionsPerAxis partitions.
 * @param geometry The geometry to be partitioned
 * @param numberOfPartitionsPerAxis The number of partitions in each axis
 * @return Partition lengths or a geometry validation error.
 */
SIMPLNX_EXPORT Result<FloatVec3Type> CalculatePartitionLengthsByPartitionCount(const ImageGeom& geometry, const SizeVec3Type& numberOfPartitionsPerAxis);

/**
 * @brief Calculates the X,Y,Z partition length for a given RectGrid geometry if the geometry were partitioned into equal numberOfPartitionsPerAxis partitions.
 * @param geometry The geometry to be partitioned
 * @param numberOfPartitionsPerAxis The number of partitions in each axis
 * @return Partition lengths or a geometry validation error.
 */
SIMPLNX_EXPORT Result<FloatVec3Type> CalculatePartitionLengthsByPartitionCount(const RectGridGeom& geometry, const SizeVec3Type& numberOfPartitionsPerAxis);

/**
 * @brief Calculates the X,Y,Z partition scheme origin for a given node-based geometry using the geometry's bounding box.
 * @param geometry The geometry whose bounding box origin will be calculated
 * @return Partition origin or a geometry validation error.
 */
SIMPLNX_EXPORT Result<FloatVec3Type> CalculateNodeBasedPartitionSchemeOrigin(const INodeGeometry0D& geometry);

/**
 * @brief Calculates the X,Y,Z partition length if the given bounding box were partitioned into equal numberOfPartitionsPerAxis partitions.
 * @param boundingBox The bounding box
 * @param numberOfPartitionsPerAxis The number of partitions in each axis
 * @return Partition lengths or a bounding-box validation error.
 */
SIMPLNX_EXPORT Result<FloatVec3Type> CalculatePartitionLengthsOfBoundingBox(const BoundingBox3DfType& boundingBox, const SizeVec3Type& numberOfPartitionsPerAxis);

/**
 * @brief This function will find the volume of a tetrahedron
 * @tparam T
 * @param verts
 * @param v4
 * @return
 */
template <typename T>
T ComputeTetrahedronVolume(const std::array<nx::core::FloatVec3Type, 3>& verts, const std::array<T, 3>& v4)
{
  // Create the 4 Vertices of the tetrahedron
  const Vec3<T>& a = verts[0];
  const Vec3<T>& b = verts[1];
  const Vec3<T>& c = verts[2];
  const Vec3<T>& d = v4;

  // The volume of the tetrahedron can be calculated through V= 1/6 |M| (where M is the volume matrix)
  // v1 = b-a, v2 = c-a, v3 = d-a
  //      | v1x     v2x    v3x  |
  //  M = | v1y     v2y    v3y  |
  //      | v1z     v2z    v3z  |
  /* clang-format off */
    std::array<T, 9> volumeMatrix = {b[0] - a[0], c[0] - a[0], d[0] - a[0],
                                     b[1] - a[1], c[1] - a[1], d[1] - a[1],
                                     b[2] - a[2], c[2] - a[2], d[2] - a[2]};

    // det(M) = v1x(v2y*v3z - v2z*v3y) - v1y(v2x*v3z - v3x*v2z)  +  v1z(v2x*v3y - v3x*v2y)
    T determinant = (volumeMatrix[0] * (volumeMatrix[4] * volumeMatrix[8] - volumeMatrix[5] * volumeMatrix[7])) -
                    (volumeMatrix[3] * (volumeMatrix[1] * volumeMatrix[8] - volumeMatrix[2] * volumeMatrix[7])) +
                    (volumeMatrix[6] * (volumeMatrix[1] * volumeMatrix[5] - volumeMatrix[2] * volumeMatrix[4]));
  /* clang-format on */

  return std::abs((determinant / 6.0f)); // The final volume of the tetrahedron
}

/**
 * @brief Removes duplicate nodes from a node-based geometry.
 * @tparam GeometryType Specifies the node-based geometry type.
 * @param geom Geometry whose duplicate nodes are removed.
 * @param scaleFactor Optional factor applied to retained vertex coordinates.
 * @return Error from geometry validation or the first failed output resize.
 *
 * The function updates connectivity before it resizes associated AttributeMatrix objects.
 */
template <class GeometryType = INodeGeometry1D>
Result<> EliminateDuplicateNodes(GeometryType& geom, std::optional<float32> scaleFactor = std::nullopt)
requires std::is_base_of_v<INodeGeometry1D, GeometryType>
{
  usize numXBins = 100;
  usize numYBins = 100;
  usize numZBins = 100;

  using SharedVertListType = AbstractDataStore<IGeometry::SharedVertexListType::value_type>;

  SharedVertListType& vertices = geom.getVertices()->getDataStoreRef();

  INodeGeometry1D::MeshIndexArrayType* cellsPtr = nullptr;
  if constexpr(std::is_base_of_v<INodeGeometry3D, GeometryType>)
  {
    cellsPtr = geom.getPolyhedra();
  }
  else if constexpr(std::is_base_of_v<INodeGeometry2D, GeometryType>)
  {
    cellsPtr = geom.getFaces();
  }
  else if constexpr(std::is_base_of_v<INodeGeometry1D, GeometryType>)
  {
    cellsPtr = geom.getEdges();
  }

  if(nullptr == cellsPtr)
  {
    return MakeErrorResult(-56800, "EliminateDuplicateNodes Error: Geometry Type was not 1D, 2D or 3D? Did you pass in a vertex geometry?");
  }
  AbstractDataStore<INodeGeometry1D::MeshIndexArrayType::value_type>& cellsRef = cellsPtr->getDataStoreRef();

  IGeometry::MeshIndexType nNodesAll = geom.getNumberOfVertices();
  size_t nNodes = 0;
  if(nNodesAll > 0)
  {
    nNodes = static_cast<size_t>(nNodesAll);
  }

  auto boundingBox = geom.getBoundingBox();
  const auto& minPoint = boundingBox.getMinPoint();
  const auto& maxPoint = boundingBox.getMaxPoint();
  float32 stepX = (maxPoint.getX() - minPoint.getX()) / numXBins;
  float32 stepY = (maxPoint.getY() - minPoint.getY()) / numYBins;
  float32 stepZ = (maxPoint.getZ() - minPoint.getZ()) / numZBins;

  std::vector<std::vector<usize>> nodesInBin(numXBins * numYBins * numZBins);

  // The spatial bins reduce the number of node comparisons.
  usize xBin = 0;
  usize yBin = 0;
  usize zBin = 0;
  for(size_t i = 0; i < nNodes; i++)
  {
    if(stepX != 0.0)
    {
      xBin = static_cast<usize>((vertices[i * 3] - minPoint.getX()) / stepX);
    }
    if(stepY != 0.0)
    {
      yBin = static_cast<usize>((vertices[i * 3 + 1] - minPoint.getY()) / stepY);
    }
    if(stepZ != 0)
    {
      zBin = static_cast<usize>((vertices[i * 3 + 2] - minPoint.getZ()) / stepZ);
    }
    if(xBin == numXBins)
    {
      xBin = numXBins - 1;
    }
    if(yBin == numYBins)
    {
      yBin = numYBins - 1;
    }
    if(zBin == numZBins)
    {
      zBin = numZBins - 1;
    }
    usize bin = (zBin * numYBins * numXBins) + (yBin * numXBins) + xBin;
    nodesInBin[bin].push_back(i);
  }

  // Create array to hold unique node numbers
  Int64DataStoreType uniqueIds(ShapeType{nNodes}, ShapeType{1}, {});
  for(IGeometry::MeshIndexType i = 0; i < nNodesAll; i++)
  {
    uniqueIds[i] = static_cast<int64>(i);
  }

  // Parallel algorithm to find duplicate nodes
  ParallelDataAlgorithm dataAlg;
  dataAlg.setParallelizationEnabled(true);
  dataAlg.setRange(0ULL, (numXBins * numYBins * numZBins));
  dataAlg.execute(geometry_utilities::FindUniqueIdsImpl(vertices, nodesInBin, uniqueIds));

  // renumber the unique nodes
  int64 uniqueCount = 0;
  for(usize i = 0; i < nNodes; i++)
  {
    if(uniqueIds[i] == static_cast<int64>(i))
    {
      uniqueIds[i] = uniqueCount;
      uniqueCount++;
    }
    else
    {
      uniqueIds[i] = uniqueIds[uniqueIds[i]];
    }
  }

  float32 scaleFactorValue = 1.0F;
  if(scaleFactor.has_value())
  {
    scaleFactorValue = scaleFactor.value();
  }

  // Move nodes to uniqueIds and then resize nodes array and apply optional scaling
  for(size_t i = 0; i < nNodes; i++)
  {
    vertices[uniqueIds[i] * 3] = vertices[i * 3] * scaleFactorValue;
    vertices[uniqueIds[i] * 3 + 1] = vertices[i * 3 + 1] * scaleFactorValue;
    vertices[uniqueIds[i] * 3 + 2] = vertices[i * 3 + 2] * scaleFactorValue;
  }
  auto vertexListResizeResult = geom.resizeVertexList(uniqueCount);
  if(vertexListResizeResult.invalid())
  {
    return vertexListResizeResult;
  }

  // Update the triangle nodes to reflect the unique ids
  IGeometry::MeshIndexType nCells = 0;
  usize nVerticesPerCell = 0;
  if constexpr(std::is_base_of_v<INodeGeometry3D, GeometryType>)
  {
    nCells = geom.getNumberOfPolyhedra();
    nVerticesPerCell = geom.getNumberOfVerticesPerCell();
  }
  else if constexpr(std::is_base_of_v<INodeGeometry2D, GeometryType>)
  {
    nCells = geom.getNumberOfFaces();
    nVerticesPerCell = geom.getNumberOfVerticesPerFace();
  }
  else if constexpr(std::is_base_of_v<INodeGeometry1D, GeometryType>)
  {
    nCells = geom.getNumberOfEdges();
    nVerticesPerCell = geom.getNumberOfVerticesPerEdge();
  }

  if(nVerticesPerCell == 0)
  {
    return MakeErrorResult(-56801, "EliminateDuplicateNodes Error: nVerticesPerCell = 0? Did you pass in a vertex geometry?");
  }

  for(size_t i = 0; i < static_cast<size_t>(nCells); i++)
  {
    for(usize j = 0; j < nVerticesPerCell; j++)
    {
      auto node = static_cast<int64>(cellsRef[i * nVerticesPerCell + j]);
      cellsRef[i * nVerticesPerCell + j] = uniqueIds[node];
    }
  }

  if constexpr(std::is_base_of_v<INodeGeometry3D, GeometryType>)
  {
    auto resizeResult = geom.getPolyhedraAttributeMatrix()->resizeTuples({geom.getNumberOfPolyhedra()});
    if(resizeResult.invalid())
    {
      return resizeResult;
    }
  }
  else if constexpr(std::is_base_of_v<INodeGeometry2D, GeometryType>)
  {
    auto resizeResult = geom.getFaceAttributeMatrix()->resizeTuples({geom.getNumberOfFaces()});
    if(resizeResult.invalid())
    {
      return resizeResult;
    }
  }
  else if constexpr(std::is_base_of_v<INodeGeometry1D, GeometryType>)
  {
    auto resizeResult = geom.getEdgeAttributeMatrix()->resizeTuples({geom.getNumberOfEdges()});
    if(resizeResult.invalid())
    {
      return resizeResult;
    }
  }

  auto vertexMatrixResizeResult = geom.getVertexAttributeMatrix()->resizeTuples({geom.getNumberOfVertices()});
  if(vertexMatrixResizeResult.invalid())
  {
    return vertexMatrixResizeResult;
  }

  return {};
}

/**
 * @brief This will compute, in parallel, the area of each triangle in a triangle geometry
 * @param triangleGeom
 * @param faceAreas
 * @param shouldCancel
 * @return
 */
SIMPLNX_EXPORT Result<> ComputeTriangleAreas(const nx::core::TriangleGeom* triangleGeom, Float64AbstractDataStoreType& faceAreas, const std::atomic_bool& shouldCancel);

/**
 * @brief This will compute, in parallel, the normal of each triangle in a triangle geometry
 * @param triangleGeom
 * @param normals
 * @param shouldCancel
 * @return
 */
SIMPLNX_EXPORT Result<> ComputeTriangleNormals(const nx::core::TriangleGeom* triangleGeom, Float64AbstractDataStoreType& normals, const std::atomic_bool& shouldCancel);

/**
 * @brief Determines the Z bounds and slice count for a triangle mesh.
 *
 * Full Range uses only vertices referenced by triangles. Unused vertices do not affect the bounds.
 * User Defined Range replaces the bounds with zStart and zEnd without restricting them to the mesh bounds.
 * The count uses float64 arithmetic and a relative tolerance to include the end plane for whole multiples of the spacing.
 *
 * @param minDim Receives the minimum Z bound. For Full Range, initialize to the largest finite float32 value.
 * @param maxDim Receives the maximum Z bound. For Full Range, initialize to the negative of the largest finite float32 value.
 * @param numTris Number of triangles to read from tris.
 * @param tris Triangle connectivity with three vertex indices per triangle.
 * @param triVerts Vertex coordinates in XYZ order.
 * @param sliceRange One selects User Defined Range. Other values select Full Range.
 * @param zStart User-range start in the geometry's coordinate units.
 * @param zEnd User-range end in the geometry's coordinate units.
 * @param sliceResolution Slice spacing in the geometry's coordinate units.
 * @pre Connectivity indices must refer to valid vertices. Referenced coordinates and user bounds must be finite.
 * @pre sliceResolution must be finite and greater than zero. The computed slice count must fit in usize.
 * @return Zero if numTris is zero or maxDim is not greater than or equal to minDim; otherwise, the slice count.
 */
SIMPLNX_EXPORT usize DetermineBoundsAndNumSlices(float32& minDim, float32& maxDim, usize numTris, AbstractDataStore<INodeGeometry2D::SharedFaceListType::value_type>& tris,
                                                 AbstractDataStore<INodeGeometry0D::SharedVertexListType::value_type>& triVerts, uint64 sliceRange, float32 zStart, float32 zEnd,
                                                 float32 sliceResolution);

/**
 * @brief This is the information that is generated by the function and needs to be returned.
 */
struct SliceTriangleReturnType
{
  std::vector<float32> slice_verts;
  std::vector<int32> slice_ids;
  std::vector<int32> region_ids;
  usize number_of_slices;
};

/**
 * @brief Generates edge vertices and optional region IDs by slicing a triangle geometry.
 *
 * Each vertex pair defines one EdgeGeom edge. Slice IDs identify the Z slice for each edge.
 * The function packs vertex XYZ coordinates in SliceVerts. Thus, SliceVerts contains three values for each vertex.
 * Full Range uses only vertices referenced by triangles and ignores unused vertices.
 * Plane heights use float64 arithmetic, are clamped to the range end, and are converted to float32.
 * Each output vertex has its Z coordinate set to the slice plane height.
 *
 * @param triangleGeom Triangle geometry to slice.
 * @param shouldCancel Cancellation flag checked before each slice plane.
 * @param sliceRange One selects User Defined Range. Other values select Full Range.
 * @param zStart User-range start on the Z axis in the geometry's coordinate units.
 * @param zEnd User-range end on the Z axis in the geometry's coordinate units.
 * @param sliceSpacing Physical distance between slices in the geometry's coordinate units.
 * @param triRegionIdPtr Optional region ID store with one value per triangle, or nullptr to omit region IDs.
 * @pre The geometry must have face and vertex arrays with valid connectivity and finite referenced coordinates.
 * @pre User bounds must be finite. Positive sliceSpacing must be finite; positive infinity is not rejected by this utility.
 * @pre The slice count must fit in usize, and each slice ID must fit in int32.
 * @return Packed edge vertices, slice IDs, optional region IDs, and the planned slice count, even if cancellation stops slicing.
 * Returns empty vectors and zero slices for nonpositive spacing, NaN spacing, an empty mesh, or reversed bounds.
 */
SIMPLNX_EXPORT SliceTriangleReturnType SliceTriangleGeometry(nx::core::TriangleGeom& triangleGeom, const std::atomic_bool& shouldCancel, uint64 sliceRange, float32 zStart, float32 zEnd,
                                                             float32 sliceSpacing, AbstractDataStore<int32>* triRegionIdPtr);

} // namespace nx::core::geometry_utilities
