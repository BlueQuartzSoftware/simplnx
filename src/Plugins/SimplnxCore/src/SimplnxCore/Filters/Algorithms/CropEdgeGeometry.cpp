#include "CropEdgeGeometry.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/Geometry/EdgeGeom.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"
#include "simplnx/Utilities/ParallelTaskAlgorithm.hpp"
#include "simplnx/Utilities/SamplingUtils.hpp"

#include <map>

using namespace nx::core;

namespace
{
/**
 * @class CropEdgeGeomArray
 * @brief Copies retained geometry-element tuples and records the first copy error.
 * @tparam T Specifies the array value type.
 */
template <typename T>
class CropEdgeGeomArray
{
public:
  /**
   * @brief Creates one retained-tuple copy task.
   * @param oldCellArray Supplies source tuples.
   * @param newCellArray Receives retained tuples.
   * @param sourceIndices Maps each output tuple to its source tuple, including duplicates.
   * @param shouldCancel Stops later tuple copies.
   * @param taskResult Stores the first copy error from all array tasks.
   */
  CropEdgeGeomArray(const IDataArray& oldCellArray, IDataArray& newCellArray, const std::vector<usize>& sourceIndices, const std::atomic_bool& shouldCancel,
                    copy_from_array::ParallelTaskResult& taskResult)
  : m_OldCellStore(oldCellArray.template getIDataStoreRefAs<AbstractDataStore<T>>())
  , m_NewCellStore(newCellArray.template getIDataStoreRefAs<AbstractDataStore<T>>())
  , m_SourceIndices(sourceIndices)
  , m_ShouldCancel(shouldCancel)
  , m_TaskResult(taskResult)
  {
  }

  ~CropEdgeGeomArray() = default;

  CropEdgeGeomArray(const CropEdgeGeomArray&) = default;
  CropEdgeGeomArray(CropEdgeGeomArray&&) noexcept = default;
  CropEdgeGeomArray& operator=(const CropEdgeGeomArray&) = delete;
  CropEdgeGeomArray& operator=(CropEdgeGeomArray&&) noexcept = delete;

  void operator()() const
  {
    for(usize i = 0; i < m_SourceIndices.size(); ++i)
    {
      if(m_ShouldCancel || m_TaskResult.shouldAbort())
      {
        return;
      }
      Result<> copyResult = copy_from_array::CopyData(m_OldCellStore, m_NewCellStore, i, m_SourceIndices[i], 1);
      if(copyResult.invalid())
      {
        m_TaskResult.store(std::move(copyResult));
        return;
      }
    }
  }

private:
  const AbstractDataStore<T>& m_OldCellStore;
  AbstractDataStore<T>& m_NewCellStore;
  const std::vector<usize>& m_SourceIndices;
  const std::atomic_bool& m_ShouldCancel;
  copy_from_array::ParallelTaskResult& m_TaskResult;
};

struct CopyGatheredNeighborLists
{
  template <typename T>
  void operator()(const INeighborList& input, INeighborList& output, const std::vector<usize>& sourceIndices, const std::atomic_bool& shouldCancel) const
  {
    const auto& source = dynamic_cast<const NeighborList<T>&>(input);
    auto& destination = dynamic_cast<NeighborList<T>&>(output);
    const auto sourceStore = source.getStore();
    for(usize i = 0; i < sourceIndices.size(); ++i)
    {
      if(shouldCancel)
      {
        return;
      }
      destination.setValue(i, sourceStore->at(sourceIndices[i]));
    }
  }
};

/**
 * @brief Copies retained and duplicated tuples for each supported array type.
 * @param source Supplies the input arrays.
 * @param destination Receives the output arrays, resized before this call.
 * @param sourceIndices Maps each output tuple to its source tuple.
 * @param shouldCancel Stops later tuple copies.
 * @param messageHandler Receives array progress messages.
 * @return The first numeric tuple copy error, or success.
 */
Result<> CopyAttributeArrays(const AttributeMatrix& source, AttributeMatrix& destination, const std::vector<usize>& sourceIndices, const std::atomic_bool& shouldCancel,
                             const IFilter::MessageHandler& messageHandler)
{
  // The runner joins workers before the result holder or the borrowed gather list can be destroyed.
  copy_from_array::ParallelTaskResult taskResult;
  ParallelTaskAlgorithm taskRunner;
  for(const auto& [dataId, object] : source)
  {
    if(shouldCancel || taskResult.shouldAbort())
    {
      break;
    }
    auto& output = destination.at(object->getName());
    messageHandler.sendInfoMessage(fmt::format("Cropping Edge Geometry || Copying Array {}", object->getName()));
    if(const auto* arrayPtr = dynamic_cast<const IDataArray*>(object.get()); arrayPtr != nullptr)
    {
      ExecuteParallelFunction<CropEdgeGeomArray>(arrayPtr->getDataType(), taskRunner, *arrayPtr, dynamic_cast<IDataArray&>(output), sourceIndices, shouldCancel, taskResult);
    }
    else if(const auto* stringsPtr = dynamic_cast<const StringArray*>(object.get()); stringsPtr != nullptr)
    {
      auto& outputStrings = dynamic_cast<StringArray&>(output);
      for(usize i = 0; i < sourceIndices.size(); ++i)
      {
        if(shouldCancel)
        {
          break;
        }
        outputStrings[i] = (*stringsPtr)[sourceIndices[i]];
      }
    }
    else if(const auto* neighborsPtr = dynamic_cast<const INeighborList*>(object.get()); neighborsPtr != nullptr)
    {
      ExecuteNeighborFunction(CopyGatheredNeighborLists{}, neighborsPtr->getDataType(), *neighborsPtr, dynamic_cast<INeighborList&>(output), sourceIndices, shouldCancel);
    }
  }
  taskRunner.wait();
  return taskResult.takeResult();
}

/**
 * @brief Clips the parameter t_min and t_max based on the provided coordinates and bounds.
 *
 * This function adjusts the t_min and t_max parameters to ensure that the interpolated
 * point lies within the specified minimum and maximum bounds for a single axis.
 *
 * @param t_min Current minimum value of the interpolation parameter t.
 * @param t_max Current maximum value of the interpolation parameter t.
 * @param v1    Coordinate of the inside vertex along a specific axis.
 * @param v2    Coordinate of the outside vertex along the same axis.
 * @param vmin  Minimum allowable value along the axis.
 * @param vmax  Maximum allowable value along the axis.
 * @return std::pair<float32, float32> Updated (t_min, t_max) after clipping.
 */
std::pair<float32, float32> Clip(float32 t_min, float32 t_max, float32 v1, float32 v2, float32 vmin, float32 vmax)
{
  if(v1 < v2)
  { // Moving towards increasing coordinate
    if(v2 > vmax)
    {
      t_max = std::min(t_max, (vmax - v1) / (v2 - v1));
    }
    if(v2 < vmin)
    {
      t_min = std::max(t_min, (vmin - v1) / (v2 - v1));
    }
  }
  else
  { // Moving towards decreasing coordinate
    if(v2 < vmin)
    {
      t_max = std::min(t_max, (vmin - v1) / (v2 - v1));
    }
    if(v2 > vmax)
    {
      t_min = std::max(t_min, (vmax - v1) / (v2 - v1));
    }
  }
  return {t_min, t_max};
}

/**
 * @brief Interpolates the position of an outside vertex to lie within the bounding box.
 *
 * This function adjusts the coordinates of an outside vertex so that it lies on the boundary
 * of the specified bounding box along the line connecting it to an inside vertex.
 *
 * @param insideVertex 3D coordinates of the inside vertex as a tuple (x, y, z).
 * @param outsideVertex 3D coordinates of the outside vertex as a tuple (x, y, z).
 * @param boundingBox The bounding box to interpolate the outside vertex to lie within.
 * MUST be in the format (x_min, y_min, z_min, x_max, y_max, z_max).
 * @return std::tuple<float32, float32, float32> Adjusted 3D coordinates of the outside vertex.
 */
std::tuple<float32, float32, float32> InterpolateOutsideVertex(const std::tuple<float32, float32, float32>& insideVertex, const std::tuple<float32, float32, float32>& outsideVertex,
                                                               std::array<float32, 6> boundingBox)
{
  float32 x1 = std::get<0>(insideVertex);
  float32 y1 = std::get<1>(insideVertex);
  float32 z1 = std::get<2>(insideVertex);
  float32 x2 = std::get<0>(outsideVertex);
  float32 y2 = std::get<1>(outsideVertex);
  float32 z2 = std::get<2>(outsideVertex);

  float32 tMin = 0.0f;
  float32 tMax = 1.0f;

  float32 xMin = boundingBox[0];
  float32 yMin = boundingBox[1];
  float32 zMin = boundingBox[2];
  float32 xMax = boundingBox[3];
  float32 yMax = boundingBox[4];
  float32 zMax = boundingBox[5];

  // Apply clipping for each axis: X, Y, Z
  std::tie(tMin, tMax) = Clip(tMin, tMax, x1, x2, xMin, xMax);
  std::tie(tMin, tMax) = Clip(tMin, tMax, y1, y2, yMin, yMax);
  std::tie(tMin, tMax) = Clip(tMin, tMax, z1, z2, zMin, zMax);

  if(tMin > tMax)
  {
    // No intersection with the bounding box; return the original outside vertex
    return {x2, y2, z2};
  }

  // Use t_max to find the intersection point on the bounding box
  float32 t = tMax;

  // Calculate the new coordinates by interpolating with parameter t
  float32 newX = x1 + t * (x2 - x1);
  float32 newY = y1 + t * (y2 - y1);
  float32 newZ = z1 + t * (z2 - z1);

  return {newX, newY, newZ};
}

bool IsInside(float32 x, float32 y, float32 z, const std::array<float32, 6>& boundingBox)
{
  return (x >= boundingBox[0] && x <= boundingBox[3]) && (y >= boundingBox[1] && y <= boundingBox[4]) && (z >= boundingBox[2] && z <= boundingBox[5]);
}
} // namespace

// -----------------------------------------------------------------------------
CropEdgeGeometry::CropEdgeGeometry(DataStructure& dataStructure, const IFilter::MessageHandler& msgHandler, const std::atomic_bool& shouldCancel, CropEdgeGeometryInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(msgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
const std::atomic_bool& CropEdgeGeometry::getCancel()
{
  return m_ShouldCancel;
}

// -----------------------------------------------------------------------------
Result<> CropEdgeGeometry::operator()()
{
  DataPath destEdgeGeomPath = m_InputValues->dest_edge_geom_path;
  if(m_InputValues->remove_original_geometry)
  {
    auto tempPathVector = m_InputValues->src_edge_geom_path.getPathVector();
    auto tempName = k_TempGeometryName;
    tempPathVector.back() = tempName;
    destEdgeGeomPath = DataPath({tempPathVector});
  }

  float32 xMin = m_InputValues->crop_x_dim ? m_InputValues->min_coords[0] : std::numeric_limits<float32>::lowest();
  float32 xMax = m_InputValues->crop_x_dim ? m_InputValues->max_coords[0] : std::numeric_limits<float32>::max();
  float32 yMin = m_InputValues->crop_y_dim ? m_InputValues->min_coords[1] : std::numeric_limits<float32>::lowest();
  float32 yMax = m_InputValues->crop_y_dim ? m_InputValues->max_coords[1] : std::numeric_limits<float32>::max();
  float32 zMin = m_InputValues->crop_z_dim ? m_InputValues->min_coords[2] : std::numeric_limits<float32>::lowest();
  float32 zMax = m_InputValues->crop_z_dim ? m_InputValues->max_coords[2] : std::numeric_limits<float32>::max();
  std::array<float32, 6> boundingBox = {xMin, yMin, zMin, xMax, yMax, zMax};

  auto& srcEdgeGeom = m_DataStructure.getDataRefAs<EdgeGeom>(m_InputValues->src_edge_geom_path);
  auto& srcVertices = srcEdgeGeom.getVerticesRef();
  auto& srcEdges = srcEdgeGeom.getEdgesRef();
  auto& srcVertexAttrMatrix = srcEdgeGeom.getVertexAttributeMatrixRef();
  auto& srcEdgesAttrMatrix = srcEdgeGeom.getEdgeAttributeMatrixRef();

  auto& destEdgeGeom = m_DataStructure.getDataRefAs<EdgeGeom>(destEdgeGeomPath);
  auto& destVertexAttrMatrix = destEdgeGeom.getVertexAttributeMatrixRef();
  auto& destEdgesAttrMatrix = destEdgeGeom.getEdgeAttributeMatrixRef();
  auto& destVertices = destEdgeGeom.getVerticesRef();
  auto& destEdges = destEdgeGeom.getEdgesRef();

  auto numVerticesResult = ResolveTupleCount(srcVertices.getNumberOfTuples(), srcVertices.getName());
  if(numVerticesResult.invalid())
  {
    return ConvertResult(std::move(numVerticesResult));
  }
  const usize numVertices = numVerticesResult.value();
  auto numEdgesResult = ResolveTupleCount(srcEdges.getNumberOfTuples(), srcEdges.getName());
  if(numEdgesResult.invalid())
  {
    return ConvertResult(std::move(numEdgesResult));
  }
  const usize numEdges = numEdgesResult.value();

  // Every vertex and edge attribute is indexed when copying the retained elements.
  std::vector<DataObject::IdType> requiredIds;
  for(const auto* matrixPtr : {&srcVertexAttrMatrix, &srcEdgesAttrMatrix})
  {
    requiredIds.push_back(matrixPtr->getId());
    for(const auto& [id, child] : *matrixPtr)
    {
      requiredIds.push_back(id);
    }
  }
  if(m_InputValues->clear_feature_attribute_matrix && m_InputValues->renumber_features)
  {
    requiredIds.push_back(m_DataStructure.getDataRefAs<AttributeMatrix>(m_InputValues->feature_attribute_matrix_path).getId());
  }
  auto resolved = m_DataStructure.validateResolvedTupleShapes(requiredIds);
  if(resolved.invalid())
  {
    return resolved;
  }

  auto behavior = static_cast<BoundaryIntersectionBehavior>(m_InputValues->boundary_intersection_behavior);

  std::vector<usize> edgeSources;
  std::vector<std::array<uint64, 2>> keptEdges;
  std::vector<bool> vertexReferenced(numVertices, false);
  using ClipPointType = std::tuple<float32, float32, float32>;
  std::map<std::pair<uint64, ClipPointType>, uint64> clipVertexMapping;
  std::unordered_map<uint64, ClipPointType> interpolatedValuesMap;
  std::vector<usize> duplicateSources;

  for(usize i = 0; i < numEdges; ++i)
  {
    uint64 v0 = srcEdges[2 * i + 0];
    uint64 v1 = srcEdges[2 * i + 1];

    // Validate vertex indices
    if(v0 >= numVertices)
    {
      return MakeErrorResult(to_underlying(ErrorCodes::InvalidVertexIndex), fmt::format("Edge at index {} with value {} references an invalid vertex index.", 2 * i, v0));
    }

    if(v1 >= numVertices)
    {
      return MakeErrorResult(to_underlying(ErrorCodes::InvalidVertexIndex), fmt::format("Edge at index {} with value {} references an invalid vertex index.", 2 * i + 1, v1));
    }

    // Determine if each vertex is inside or outside
    float32 x1 = srcVertices[3 * v0 + 0];
    float32 y1 = srcVertices[3 * v0 + 1];
    float32 z1 = srcVertices[3 * v0 + 2];
    bool v0Inside = IsInside(x1, y1, z1, boundingBox);

    float32 x2 = srcVertices[3 * v1 + 0];
    float32 y2 = srcVertices[3 * v1 + 1];
    float32 z2 = srcVertices[3 * v1 + 2];
    bool v1Inside = IsInside(x2, y2, z2, boundingBox);

    bool edgeOutsideBoundary = !v0Inside && !v1Inside;
    bool edgeInsideBoundary = v0Inside && v1Inside;
    bool edgeIntersectingBoundary = (v0Inside && !v1Inside) || (!v0Inside && v1Inside);

    if(edgeOutsideBoundary)
    {
      continue;
    }

    if(edgeIntersectingBoundary)
    {
      // Found an edge intersecting the boundary
      uint64 insideVertexIdx = v0;
      uint64 outsideVertexIdx = v1;
      if(v1Inside)
      {
        insideVertexIdx = v1;
        outsideVertexIdx = v0;
      }

      float32 insideX = srcVertices[3 * insideVertexIdx + 0];
      float32 insideY = srcVertices[3 * insideVertexIdx + 1];
      float32 insideZ = srcVertices[3 * insideVertexIdx + 2];
      float32 outsideX = srcVertices[3 * outsideVertexIdx + 0];
      float32 outsideY = srcVertices[3 * outsideVertexIdx + 1];
      float32 outsideZ = srcVertices[3 * outsideVertexIdx + 2];

      if(behavior == BoundaryIntersectionBehavior::FilterError)
      {
        // Throw a filter error
        std::string message = fmt::format("Edge {} connects inside vertex ({}, {}, {}) with outside vertex ({}, {}, {}).  This intersects the bounds of ({}, {}, {}) and ({}, {}, {})",
                                          std::to_string(i), std::to_string(insideX), std::to_string(insideY), std::to_string(insideZ), std::to_string(outsideX), std::to_string(outsideY),
                                          std::to_string(outsideZ), boundingBox[0], boundingBox[1], boundingBox[2], boundingBox[3], boundingBox[4], boundingBox[5]);
        return MakeErrorResult(to_underlying(ErrorCodes::OutsideVertexError), message);
      }
      if(behavior == BoundaryIntersectionBehavior::InterpolateOutsideVertex)
      {
        const auto clipPoint = InterpolateOutsideVertex(std::make_tuple(insideX, insideY, insideZ), std::make_tuple(outsideX, outsideY, outsideZ), boundingBox);
        const auto key = std::make_pair(outsideVertexIdx, clipPoint);
        auto iter = clipVertexMapping.find(key);
        if(iter == clipVertexMapping.end())
        {
          uint64 clippedVertexIdx = outsideVertexIdx;
          if(interpolatedValuesMap.contains(outsideVertexIdx))
          {
            // Additional crossings follow all original vertices, so retained vertices keep their order.
            clippedVertexIdx = numVertices + duplicateSources.size();
            duplicateSources.push_back(outsideVertexIdx);
            vertexReferenced.push_back(false);
          }
          interpolatedValuesMap.emplace(clippedVertexIdx, clipPoint);
          iter = clipVertexMapping.emplace(key, clippedVertexIdx).first;
        }
        if(v0Inside)
        {
          v1 = iter->second;
        }
        else
        {
          v0 = iter->second;
        }
      }
    }

    if(edgeInsideBoundary || (edgeIntersectingBoundary && behavior != BoundaryIntersectionBehavior::IgnoreEdge))
    {
      vertexReferenced[v0] = true;
      vertexReferenced[v1] = true;
      edgeSources.push_back(i);
      keptEdges.push_back({v0, v1});
    }
  }

  // Tally up the number of vertices referenced and edges kept
  usize totalVerticesReferenced = std::count(vertexReferenced.begin(), vertexReferenced.end(), true);
  usize totalEdgesKept = edgeSources.size();

  // Resize to proper sizes
  Result<> resizeResult = destVertices.resizeTuples({totalVerticesReferenced});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }
  resizeResult = destVertexAttrMatrix.resizeTuples({totalVerticesReferenced});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }
  resizeResult = destEdges.resizeTuples({totalEdgesKept});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }
  resizeResult = destEdgesAttrMatrix.resizeTuples({totalEdgesKept});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }

  // Create a mapping from old vertex indices to new indices
  std::vector<int64> vertexMapping(vertexReferenced.size(), -1);
  std::vector<usize> vertexSources;
  vertexSources.reserve(totalVerticesReferenced);

  int64 newIndex = 0;
  for(usize i = 0; i < vertexReferenced.size(); ++i)
  {
    if(vertexReferenced[i])
    {
      vertexMapping[i] = newIndex;
      vertexSources.push_back(i < numVertices ? i : duplicateSources[i - numVertices]);
      if(behavior == BoundaryIntersectionBehavior::InterpolateOutsideVertex && interpolatedValuesMap.contains(i))
      {
        destVertices[3 * newIndex + 0] = std::get<0>(interpolatedValuesMap[i]);
        destVertices[3 * newIndex + 1] = std::get<1>(interpolatedValuesMap[i]);
        destVertices[3 * newIndex + 2] = std::get<2>(interpolatedValuesMap[i]);
      }
      else
      {
        destVertices[3 * newIndex + 0] = srcVertices[3 * i + 0];
        destVertices[3 * newIndex + 1] = srcVertices[3 * i + 1];
        destVertices[3 * newIndex + 2] = srcVertices[3 * i + 2];
      }
      newIndex++;
    }
  }

  Result<> copyResult = CopyAttributeArrays(srcVertexAttrMatrix, destVertexAttrMatrix, vertexSources, m_ShouldCancel, m_MessageHandler);
  if(copyResult.invalid())
  {
    return copyResult;
  }

  // The stored endpoints include distinct clip vertices before compaction.
  newIndex = 0;
  for(const auto& edge : keptEdges)
  {
    const int64 newV0 = vertexMapping[edge[0]];
    const int64 newV1 = vertexMapping[edge[1]];
    if(newV0 == -1 || newV1 == -1)
    {
      return MakeErrorResult(to_underlying(ErrorCodes::InvalidVertexMapping), "Invalid vertex mapping during edge remapping.");
    }
    destEdges[newIndex++] = static_cast<uint64>(newV0);
    destEdges[newIndex++] = static_cast<uint64>(newV1);
  }

  copyResult = CopyAttributeArrays(srcEdgesAttrMatrix, destEdgesAttrMatrix, edgeSources, m_ShouldCancel, m_MessageHandler);
  if(copyResult.invalid() || m_ShouldCancel)
  {
    return copyResult;
  }

  if(m_InputValues->clear_feature_attribute_matrix && m_InputValues->renumber_features)
  {
    // Validate all source IDs, including edges removed by the crop, as Crop Image does.
    const auto& featureIds = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->edge_feature_ids_path);
    auto validateResult = ValidateFeatureIdsToFeatureAttributeMatrixIndexing(m_DataStructure, m_InputValues->feature_attribute_matrix_path, featureIds, false, m_MessageHandler, &m_ShouldCancel);
    if(validateResult.invalid() || m_ShouldCancel)
    {
      return validateResult;
    }
    const auto destFeatureAmPath = destEdgeGeomPath.createChildPath(m_InputValues->feature_attribute_matrix_path.getTargetName());
    const auto destFeatureIdsPath = destEdgeGeomPath.createChildPath(srcEdgesAttrMatrix.getName()).createChildPath(m_InputValues->edge_feature_ids_path.getTargetName());
    return sampling::RenumberFeatures(m_DataStructure, destFeatureAmPath, m_InputValues->edge_feature_ids_path, destFeatureIdsPath, m_MessageHandler, m_ShouldCancel);
  }
  return {};
}
