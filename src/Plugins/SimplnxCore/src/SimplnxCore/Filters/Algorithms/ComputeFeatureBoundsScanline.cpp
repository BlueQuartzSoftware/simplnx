#include "ComputeFeatureBoundsScanline.hpp"

#include "ComputeFeatureBounds.hpp"

#include "simplnx/Common/Array.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/EdgeGeom.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry0D.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry1D.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry2D.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/QuadGeom.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"

#include <nonstd/span.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

using namespace nx::core;

namespace
{
// Each bulk read contains 65,536 Feature IDs. This caps cell-level storage at 256 KiB.
constexpr usize k_ChunkTuples = 65536;

/**
 * @concept GeometryType
 * @brief Restricts feature-bound helpers to geometry types.
 * @tparam T Specifies the candidate geometry type.
 */
template <typename T>
concept GeometryType = std::is_base_of_v<IGeometry, T>;

/**
 * @brief Expands one feature's six bounds with one cell or geometry element.
 * @param bounds Stores six values for each feature.
 * @param featureId Identifies the feature to update.
 * @param xMin Supplies the x lower bound.
 * @param yMin Supplies the y lower bound.
 * @param zMin Supplies the z lower bound.
 * @param xMax Supplies the x upper bound.
 * @param yMax Supplies the y upper bound.
 * @param zMax Supplies the z upper bound.
 * @pre bounds has six values for featureId.
 *
 * NaN values identify a feature with no earlier geometry element.
 */
void UpdateBounds(std::vector<float32>& bounds, int32 featureId, float32 xMin, float32 yMin, float32 zMin, float32 xMax, float32 yMax, float32 zMax)
{
  const usize activeIndex = static_cast<usize>(featureId) * 6;
  bounds[activeIndex + 0] = std::isnan(bounds[activeIndex + 0]) ? xMin : std::min(bounds[activeIndex + 0], xMin);
  bounds[activeIndex + 1] = std::isnan(bounds[activeIndex + 1]) ? yMin : std::min(bounds[activeIndex + 1], yMin);
  bounds[activeIndex + 2] = std::isnan(bounds[activeIndex + 2]) ? zMin : std::min(bounds[activeIndex + 2], zMin);

  bounds[activeIndex + 3] = std::isnan(bounds[activeIndex + 3]) ? xMax : std::max(bounds[activeIndex + 3], xMax);
  bounds[activeIndex + 4] = std::isnan(bounds[activeIndex + 4]) ? yMax : std::max(bounds[activeIndex + 4], yMax);
  bounds[activeIndex + 5] = std::isnan(bounds[activeIndex + 5]) ? zMax : std::max(bounds[activeIndex + 5], zMax);
}

/**
 * @brief Computes bounds with bounded Feature ID reads.
 * @tparam GeomT Specifies the geometry type.
 * @param geom Supplies geometry cells and coordinates.
 * @param featureIds Supplies cell Feature IDs.
 * @param bounds Receives six values per feature.
 * @param featureIdBuffer Supplies the fixed Feature ID staging buffer.
 * @param shouldCancel Signals cancellation between read batches.
 * @return Success, or a Feature ID bulk-I/O error.
 *
 * Cancellation returns success before bounds are published to output arrays. Vertex and
 * connectivity reads remain direct element access.
 */
template <GeometryType GeomT>
Result<> ComputeBounds(const GeomT& geom, const Int32AbstractDataStoreType& featureIds, std::vector<float32>& bounds, int32* featureIdBuffer, const std::atomic_bool& shouldCancel)
{
  static_assert(std::is_same_v<ImageGeom, GeomT> || std::is_base_of_v<INodeGeometry0D, GeomT> || std::is_base_of_v<INodeGeometry1D, GeomT> || std::is_base_of_v<INodeGeometry2D, GeomT>);

  auto numElementsResult = ResolveTupleCount(featureIds.getNumberOfTuples(), "feature IDs");
  if(numElementsResult.invalid())
  {
    return ConvertResult(std::move(numElementsResult));
  }
  const usize numElements = numElementsResult.value();
  if constexpr(std::is_same_v<ImageGeom, GeomT>)
  {
    const usize xPoints = geom.getNumXCells();
    const usize yPoints = geom.getNumYCells();
    const usize sliceSize = xPoints * yPoints;
    const FloatVec3Type spacing = geom.getSpacing();
    const FloatVec3Type origin = geom.getOrigin();

    for(usize offset = 0; offset < numElements; offset += k_ChunkTuples)
    {
      if(shouldCancel)
      {
        return {};
      }

      const usize count = std::min(k_ChunkTuples, numElements - offset);
      Result<> readResult = featureIds.copyIntoBuffer(offset, nonstd::span<int32>(featureIdBuffer, count));
      if(readResult.invalid())
      {
        return readResult;
      }

      for(usize chunkIndex = 0; chunkIndex < count; chunkIndex++)
      {
        const int32 currentFeatureId = featureIdBuffer[chunkIndex];
        if(currentFeatureId < 0)
        {
          continue;
        }

        const usize cellIndex = offset + chunkIndex;
        const usize i = cellIndex / sliceSize;
        const usize j = (cellIndex / xPoints) % yPoints;
        const usize k = cellIndex % xPoints;

        const float32 xValMin = k * spacing[0] + origin[0];
        const float32 yValMin = j * spacing[1] + origin[1];
        const float32 zValMin = i * spacing[2] + origin[2];

        const float32 xValMax = k * spacing[0] + origin[0] + spacing[0];
        const float32 yValMax = j * spacing[1] + origin[1] + spacing[1];
        const float32 zValMax = i * spacing[2] + origin[2] + spacing[2];
        UpdateBounds(bounds, currentFeatureId, xValMin, yValMin, zValMin, xValMax, yValMax, zValMax);
      }
    }
  }
  if constexpr(std::is_same_v<VertexGeom, GeomT>)
  {
    const IGeometry::SharedVertexListType::StoreType& verts = geom.getVerticesRef().getDataStoreRef();

    for(usize offset = 0; offset < numElements; offset += k_ChunkTuples)
    {
      if(shouldCancel)
      {
        return {};
      }

      const usize count = std::min(k_ChunkTuples, numElements - offset);
      Result<> readResult = featureIds.copyIntoBuffer(offset, nonstd::span<int32>(featureIdBuffer, count));
      if(readResult.invalid())
      {
        return readResult;
      }

      for(usize chunkIndex = 0; chunkIndex < count; chunkIndex++)
      {
        const int32 currentFeatureId = featureIdBuffer[chunkIndex];
        if(currentFeatureId < 0)
        {
          continue;
        }

        const usize i = offset + chunkIndex;
        const float32 xVal = verts[(i * 3) + 0];
        const float32 yVal = verts[(i * 3) + 1];
        const float32 zVal = verts[(i * 3) + 2];
        UpdateBounds(bounds, currentFeatureId, xVal, yVal, zVal, xVal, yVal, zVal);
      }
    }
  }
  if constexpr(std::is_same_v<EdgeGeom, GeomT>)
  {
    const IGeometry::SharedVertexListType::StoreType& verts = geom.getVerticesRef().getDataStoreRef();
    const IGeometry::SharedEdgeListType::StoreType& edges = geom.getEdgesRef().getDataStoreRef();

    const usize numComp = edges.getNumberOfComponents();
    for(usize offset = 0; offset < numElements; offset += k_ChunkTuples)
    {
      if(shouldCancel)
      {
        return {};
      }

      const usize count = std::min(k_ChunkTuples, numElements - offset);
      Result<> readResult = featureIds.copyIntoBuffer(offset, nonstd::span<int32>(featureIdBuffer, count));
      if(readResult.invalid())
      {
        return readResult;
      }

      for(usize chunkIndex = 0; chunkIndex < count; chunkIndex++)
      {
        const int32 currentFeatureId = featureIdBuffer[chunkIndex];
        if(currentFeatureId < 0)
        {
          continue;
        }

        const usize i = offset + chunkIndex;
        for(usize comp = 0; comp < numComp; comp++)
        {
          const IGeometry::SharedFaceListType::value_type activeVertIndex = edges[(i * numComp) + comp];
          const float32 xVal = verts[(activeVertIndex * 3) + 0];
          const float32 yVal = verts[(activeVertIndex * 3) + 1];
          const float32 zVal = verts[(activeVertIndex * 3) + 2];
          UpdateBounds(bounds, currentFeatureId, xVal, yVal, zVal, xVal, yVal, zVal);
        }
      }
    }
  }
  if constexpr(std::is_same_v<TriangleGeom, GeomT> || std::is_same_v<QuadGeom, GeomT>)
  {
    const IGeometry::SharedVertexListType::StoreType& verts = geom.getVerticesRef().getDataStoreRef();
    const IGeometry::SharedFaceListType::StoreType& faces = geom.getFacesRef().getDataStoreRef();

    const usize numComp = faces.getNumberOfComponents();
    for(usize offset = 0; offset < numElements; offset += k_ChunkTuples)
    {
      if(shouldCancel)
      {
        return {};
      }

      const usize count = std::min(k_ChunkTuples, numElements - offset);
      Result<> readResult = featureIds.copyIntoBuffer(offset, nonstd::span<int32>(featureIdBuffer, count));
      if(readResult.invalid())
      {
        return readResult;
      }

      for(usize chunkIndex = 0; chunkIndex < count; chunkIndex++)
      {
        const int32 currentFeatureId = featureIdBuffer[chunkIndex];
        if(currentFeatureId < 0)
        {
          continue;
        }

        const usize i = offset + chunkIndex;
        for(usize comp = 0; comp < numComp; comp++)
        {
          const IGeometry::SharedFaceListType::value_type activeVertIndex = faces[(i * numComp) + comp];
          const float32 xVal = verts[(activeVertIndex * 3) + 0];
          const float32 yVal = verts[(activeVertIndex * 3) + 1];
          const float32 zVal = verts[(activeVertIndex * 3) + 2];
          UpdateBounds(bounds, currentFeatureId, xVal, yVal, zVal, xVal, yVal, zVal);
        }
      }
    }
  }

  return {};
}

/**
 * @brief Selects a bounded Feature ID reader for a geometry type.
 * @tparam ArgsT Specifies forwarded helper argument types.
 * @param geom Supplies the input geometry.
 * @param args Forwards arguments to the selected helper.
 * @return Success, or a Feature ID bulk-I/O or unsupported-geometry error.
 */
template <class... ArgsT>
Result<> ExecuteComputeBounds(const IGeometry& geom, ArgsT&&... args)
{
  switch(geom.getGeomType())
  {
  case IGeometry::Type::Image: {
    return ComputeBounds(dynamic_cast<const ImageGeom&>(geom), std::forward<ArgsT>(args)...);
  }
  case IGeometry::Type::Triangle: {
    return ComputeBounds(dynamic_cast<const TriangleGeom&>(geom), std::forward<ArgsT>(args)...);
  }
  case IGeometry::Type::Vertex: {
    return ComputeBounds(dynamic_cast<const VertexGeom&>(geom), std::forward<ArgsT>(args)...);
  }
  case IGeometry::Type::Edge: {
    return ComputeBounds(dynamic_cast<const EdgeGeom&>(geom), std::forward<ArgsT>(args)...);
  }
  case IGeometry::Type::Quad: {
    return ComputeBounds(dynamic_cast<const QuadGeom&>(geom), std::forward<ArgsT>(args)...);
  }
  default: {
    return MakeErrorResult(-89472, fmt::format("Input geometry must be of type(s) [ Image, Triangle, Vertex, Edge, Quad ]. Supplied geometry name {}", geom.getName()));
  }
  }
}
} // namespace

ComputeFeatureBoundsScanline::ComputeFeatureBoundsScanline(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                           const ComputeFeatureBoundsInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

Result<> ComputeFeatureBoundsScanline::operator()()
{
  const auto& featureIds = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_ids_array_path).getDataStoreRef();
  const auto& featureAM = m_DataStructure.getDataRefAs<AttributeMatrix>(m_InputValues->feature_am_path);

  const usize numFeatureIdValues = featureIds.getSize();
  auto featureIdBuffer = std::make_unique<int32[]>(k_ChunkTuples);
  int32 maxFeatureId = std::numeric_limits<int32>::lowest();
  for(usize offset = 0; offset < numFeatureIdValues; offset += k_ChunkTuples)
  {
    if(m_ShouldCancel)
    {
      return {};
    }

    const usize count = std::min(k_ChunkTuples, numFeatureIdValues - offset);
    Result<> readResult = featureIds.copyIntoBuffer(offset, nonstd::span<int32>(featureIdBuffer.get(), count));
    if(readResult.invalid())
    {
      return readResult;
    }
    maxFeatureId = std::max(maxFeatureId, *std::max_element(featureIdBuffer.get(), featureIdBuffer.get() + count));
  }

  const int32 numFeatures = maxFeatureId + 1;
  auto featureAMTuplesResult = ResolveTupleCount(featureAM.getNumberOfTuples(), featureAM.getName());
  if(featureAMTuplesResult.invalid())
  {
    return ConvertResult(std::move(featureAMTuplesResult));
  }
  const usize featureAMTuples = featureAMTuplesResult.value();
  if(numFeatures > featureAMTuples)
  {
    return MakeErrorResult(-89471, fmt::format("{} Attribute Matrix size ({}) doesn't align with number of features ({}) in {} array", m_InputValues->feature_am_path.getTargetName(), featureAMTuples,
                                               numFeatures, m_InputValues->feature_ids_array_path.getTargetName()));
  }

  const auto& geom = m_DataStructure.getDataRefAs<IGeometry>(m_InputValues->geometry_path);

  if(m_ShouldCancel)
  {
    return {};
  }

  std::vector<float32> bounds(featureAMTuples * 6, std::numeric_limits<float32>::quiet_NaN());
  Result<> computeResult = ExecuteComputeBounds(geom, featureIds, bounds, featureIdBuffer.get(), m_ShouldCancel);
  if(computeResult.invalid())
  {
    return computeResult;
  }
  if(bounds.empty())
  {
    return MakeErrorResult(-89472, fmt::format("Input geometry must be of type(s) [ Image, Triangle, Vertex, Edge, Quad ]. Supplied geometry name {}", geom.getName()));
  }
  if(m_ShouldCancel)
  {
    return {};
  }

  switch(static_cast<ComputeFeatureBounds::OutputDataType>(m_InputValues->output_type))
  {
  case ComputeFeatureBounds::OutputDataType::Split: {
    auto& minBounds = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->min_array_path).getDataStoreRef();
    auto& maxBounds = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->max_array_path).getDataStoreRef();
    auto minBoundsTuplesResult = ResolveTupleCount(minBounds.getNumberOfTuples(), "min bounds");
    if(minBoundsTuplesResult.invalid())
    {
      return ConvertResult(std::move(minBoundsTuplesResult));
    }
    const usize minBoundsTuples = minBoundsTuplesResult.value();
    for(usize i = 0; i < minBoundsTuples; i++)
    {
      usize activeIndex = i * 6;
      minBounds.setValue((i * 3) + 0, bounds[activeIndex + 0]);
      minBounds.setValue((i * 3) + 1, bounds[activeIndex + 1]);
      minBounds.setValue((i * 3) + 2, bounds[activeIndex + 2]);

      maxBounds.setValue((i * 3) + 0, bounds[activeIndex + 3]);
      maxBounds.setValue((i * 3) + 1, bounds[activeIndex + 4]);
      maxBounds.setValue((i * 3) + 2, bounds[activeIndex + 5]);
    }
    break;
  }
  case ComputeFeatureBounds::OutputDataType::Unified: {
    auto& unifiedBounds = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->unified_array_path).getDataStoreRef();
    auto unifiedBoundsTuplesResult = ResolveTupleCount(unifiedBounds.getNumberOfTuples(), "unified bounds");
    if(unifiedBoundsTuplesResult.invalid())
    {
      return ConvertResult(std::move(unifiedBoundsTuplesResult));
    }
    const usize unifiedBoundsTuples = unifiedBoundsTuplesResult.value();
    for(usize i = 0; i < unifiedBoundsTuples; i++)
    {
      usize activeIndex = i * 6;
      unifiedBounds.setValue(activeIndex + 0, bounds[activeIndex + 0]);
      unifiedBounds.setValue(activeIndex + 1, bounds[activeIndex + 1]);
      unifiedBounds.setValue(activeIndex + 2, bounds[activeIndex + 2]);

      unifiedBounds.setValue(activeIndex + 3, bounds[activeIndex + 3]);
      unifiedBounds.setValue(activeIndex + 4, bounds[activeIndex + 4]);
      unifiedBounds.setValue(activeIndex + 5, bounds[activeIndex + 5]);
    }
    break;
  }
  }

  if(m_InputValues->create_edge_geometry)
  {
    /**
     * @brief Connects the eight bounding-box vertices into twelve edges.
     */
    static constexpr std::array<std::pair<int, int>, 12> k_CubeEdges = {{{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6}, {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}}};
    std::array<usize, 2> vertPair = {0, 0};

    // Allocate maximum edge storage before omitting features without valid bounds.
    usize numVerts = static_cast<usize>(numFeatures) * 8;
    usize numEdges = static_cast<usize>(numFeatures) * 12;

    auto& edgeGeom = m_DataStructure.getDataRefAs<EdgeGeom>(m_InputValues->edge_geometry_data_path);
    Result<> resizeResult = edgeGeom.resizeVertexList(numVerts);
    if(resizeResult.invalid())
    {
      return resizeResult;
    }
    resizeResult = edgeGeom.resizeEdgeList(numEdges);
    if(resizeResult.invalid())
    {
      return resizeResult;
    }
    resizeResult = edgeGeom.getEdgeAttributeMatrix()->resizeTuples({numEdges});
    if(resizeResult.invalid())
    {
      return resizeResult;
    }
    resizeResult = edgeGeom.getVertexAttributeMatrix()->resizeTuples({numVerts});
    if(resizeResult.invalid())
    {
      return resizeResult;
    }

    DataPath edgeAmPath = m_InputValues->edge_geometry_data_path.createChildPath(m_InputValues->edge_attribute_matrix_name);
    auto& edgeFeatureIds = m_DataStructure.getDataRefAs<Int32ArrayType>(edgeAmPath.createChildPath(m_InputValues->feature_ids_array_name)).getDataStoreRef();
    edgeFeatureIds.fill(-1);
    usize currentOffset = 0;
    for(usize idx = 0; idx < numFeatures; ++idx)
    {
      usize activeIndex = idx * 6;
      // NaN bounds identify a feature with no supported geometry element.
      bool foundNAN = false;
      for(usize i = 0; i < 6; i++)
      {
        if(std::isnan(bounds[activeIndex + i]))
        {
          foundNAN = true;
          break;
        }
      }
      if(foundNAN)
      {
        continue;
      }

      edgeGeom.setVertexCoordinate(currentOffset * 8 + 0, {bounds[activeIndex + 0], bounds[activeIndex + 1], bounds[activeIndex + 2]});
      edgeGeom.setVertexCoordinate(currentOffset * 8 + 1, {bounds[activeIndex + 3], bounds[activeIndex + 1], bounds[activeIndex + 2]});
      edgeGeom.setVertexCoordinate(currentOffset * 8 + 2, {bounds[activeIndex + 3], bounds[activeIndex + 4], bounds[activeIndex + 2]});
      edgeGeom.setVertexCoordinate(currentOffset * 8 + 3, {bounds[activeIndex + 0], bounds[activeIndex + 4], bounds[activeIndex + 2]});
      edgeGeom.setVertexCoordinate(currentOffset * 8 + 4, {bounds[activeIndex + 0], bounds[activeIndex + 1], bounds[activeIndex + 5]});
      edgeGeom.setVertexCoordinate(currentOffset * 8 + 5, {bounds[activeIndex + 3], bounds[activeIndex + 1], bounds[activeIndex + 5]});
      edgeGeom.setVertexCoordinate(currentOffset * 8 + 6, {bounds[activeIndex + 3], bounds[activeIndex + 4], bounds[activeIndex + 5]});
      edgeGeom.setVertexCoordinate(currentOffset * 8 + 7, {bounds[activeIndex + 0], bounds[activeIndex + 4], bounds[activeIndex + 5]});

      for(usize edgeIdx = 0; edgeIdx < k_CubeEdges.size(); ++edgeIdx)
      {
        vertPair[0] = currentOffset * 8 + (k_CubeEdges[edgeIdx].first);
        vertPair[1] = currentOffset * 8 + (k_CubeEdges[edgeIdx].second);

        edgeGeom.setEdgePointIds(currentOffset * 12 + edgeIdx, vertPair);
        edgeFeatureIds[currentOffset * 12 + edgeIdx] = static_cast<int32>(idx);
      }
      currentOffset++;
    }

    resizeResult = edgeGeom.resizeVertexList(currentOffset * 8);
    if(resizeResult.invalid())
    {
      return resizeResult;
    }
    resizeResult = edgeGeom.getVertexAttributeMatrix()->resizeTuples({currentOffset * 8});
    if(resizeResult.invalid())
    {
      return resizeResult;
    }
    resizeResult = edgeGeom.resizeEdgeList(currentOffset * 12);
    if(resizeResult.invalid())
    {
      return resizeResult;
    }
    resizeResult = edgeGeom.getEdgeAttributeMatrix()->resizeTuples({currentOffset * 12});
    if(resizeResult.invalid())
    {
      return resizeResult;
    }
  }

  return {};
}
