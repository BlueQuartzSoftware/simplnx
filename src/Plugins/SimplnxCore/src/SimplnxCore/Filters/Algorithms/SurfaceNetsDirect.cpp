/**
 * @file SurfaceNetsDirect.cpp
 * @brief Implements resident Surface Nets mesh generation.
 */

#include "SurfaceNetsDirect.hpp"

#include "SurfaceNets.hpp"
#include "TupleTransfer.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/Meshing/TriangleUtilities.hpp"

#include "SimplnxCore/SurfaceNets/MMCellFlag.h"
#include "SimplnxCore/SurfaceNets/MMCellMap.h"
#include "SimplnxCore/SurfaceNets/MMGeometryOBJ.h"
#include "SimplnxCore/SurfaceNets/MMSurfaceNet.h"

#include <fmt/format.h>

#include <algorithm>
#include <limits>

using namespace nx::core;

namespace
{
using LabelType = int32;

/** @brief Returns true when the selected mode omits a padding-to-background quad. */
bool SkipPaddingQuad(ChoicesParameter::ValueType mode, const std::array<LabelType, 2>& quadLabels)
{
  if(mode != bounding_box_skin_mode::k_BackgroundBackedWallsOnly)
  {
    return false;
  }
  return (quadLabels[0] == MMSurfaceNet::Padding && quadLabels[1] == 0) || (quadLabels[1] == MMSurfaceNet::Padding && quadLabels[0] == 0);
}

/**
 * @struct VertexData
 * @brief Stores a mesh vertex ID and position for quad triangulation.
 */
struct VertexData
{
  usize vertex_id = 0;
  std::array<float32, 3> position;
};

/**
 * @brief Computes a three-dimensional cross product.
 * @param vert0 First vector.
 * @param vert1 Second vector.
 * @param result Local output copy. The caller's array is unchanged.
 */
void CrossProduct(const std::array<float32, 3>& vert0, const std::array<float32, 3> vert1, std::array<float32, 3> result)
{
  result[0] = vert0[1] * vert1[2] - vert0[2] * vert1[1];
  result[1] = vert0[2] * vert1[0] - vert0[0] * vert1[2];
  result[2] = vert0[0] * vert1[1] - vert0[1] * vert1[0];
}
/**
 * @brief Computes a triangle area from three positions.
 * @param vert0 First position.
 * @param vert1 Second position.
 * @param vert2 Third position.
 * @return Zero because crossProduct() receives its result by value.
 */
float32 TriangleArea(std::array<float32, 3>& vert0, std::array<float32, 3>& vert1, std::array<float32, 3>& vert2)
{
  const std::array<float32, 3> v01 = {vert1[0] - vert0[0], vert1[1] - vert0[1], vert1[2] - vert0[2]};
  const std::array<float32, 3> v02 = {vert2[0] - vert0[0], vert2[1] - vert0[1], vert2[2] - vert0[2]};
  std::array<float32, 3> cross = {0.0f, 0.0f, 0.0f};
  CrossProduct(v01, v02, cross);
  float32 const magCP = std::sqrt(cross[0] * cross[0] + cross[1] * cross[1] + cross[2] * cross[2]);
  return 0.5f * magCP;
}

/**
 * @brief Orients a quad and selects its lower-area triangulation.
 * @param vData Quad vertices, reordered in place.
 * @param isQuadFrontFacing True when the initial order faces forward.
 * @param triangleVtxIDs Receives two three-vertex triangles.
 *
 * Both area results are zero because crossProduct() cannot update its caller.
 * Current call sites also supply zero positions. The first diagonal remains.
 */
void GetQuadTriangleIDs(std::array<VertexData, 4>& vData, bool isQuadFrontFacing, std::array<usize, 6>& triangleVtxIDs)
{
  // Swap the side vertices when label order indicates back-facing winding.
  if(!isQuadFrontFacing)
  {
    VertexData const temp = vData[3];
    vData[3] = vData[1];
    vData[1] = temp;
  }

  // Prefer the lower-area diagonal when positions distinguish the alternatives.
  float32 const thisArea = TriangleArea(vData[0].position, vData[1].position, vData[2].position) + TriangleArea(vData[0].position, vData[2].position, vData[3].position);
  float32 const alternateArea = TriangleArea(vData[1].position, vData[2].position, vData[3].position) + TriangleArea(vData[1].position, vData[3].position, vData[0].position);
  if(alternateArea < thisArea)
  {
    VertexData const temp = vData[0];
    vData[0] = vData[1];
    vData[1] = vData[2];
    vData[2] = vData[3];
    vData[3] = temp;
  }

  // Emit two triangles as a fan from vertex zero.
  triangleVtxIDs[0] = vData[0].vertex_id;
  triangleVtxIDs[1] = vData[1].vertex_id;
  triangleVtxIDs[2] = vData[2].vertex_id;
  triangleVtxIDs[3] = vData[0].vertex_id;
  triangleVtxIDs[4] = vData[2].vertex_id;
  triangleVtxIDs[5] = vData[3].vertex_id;
}
} // namespace

SurfaceNetsDirect::SurfaceNetsDirect(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, const SurfaceNetsInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

Result<> SurfaceNetsDirect::operator()()
{
  const auto& featureIdsStore = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_ids_array_path).getDataStoreRef();
  Result<> sentinelCheck = meshing_utilities::ValidateFeatureIdsAgainstSentinels(featureIdsStore, m_InputValues->feature_ids_array_path, true, m_ShouldCancel, m_MessageHandler);
  if(sentinelCheck.invalid())
  {
    return sentinelCheck;
  }

  if(!m_InputValues->selected_feature_data_array_paths.empty())
  {
    // Feature Ids are tuple indices in each selected feature DataArray.
    int32 largestFeatureId = 0;
    auto featureIdsStoreTuplesResult = ResolveTupleCount(featureIdsStore.getNumberOfTuples(), "feature IDs");
    if(featureIdsStoreTuplesResult.invalid())
    {
      return ConvertResult(std::move(featureIdsStoreTuplesResult));
    }
    const usize featureIdsStoreTuples = featureIdsStoreTuplesResult.value();
    for(usize tupleIdx = 0; tupleIdx < featureIdsStoreTuples; ++tupleIdx)
    {
      largestFeatureId = std::max(largestFeatureId, featureIdsStore[tupleIdx]);
    }
    for(const auto& featureArrayPath : m_InputValues->selected_feature_data_array_paths)
    {
      const auto& featureArray = m_DataStructure.getDataRefAs<IDataArray>(featureArrayPath);
      auto arrayCount = ResolveTupleCount(featureArray.getNumberOfTuples(), featureArray.getName());
      if(arrayCount.invalid())
      {
        return ConvertResult(std::move(arrayCount));
      }
      if(static_cast<usize>(largestFeatureId) >= arrayCount.value())
      {
        return MakeErrorResult(
            -62073,
            fmt::format(
                "Feature Id {} in Cell Feature Ids DataArray '{}' is outside the selected feature DataArray '{}' with {} tuples. The number of tuples must be greater than the largest Feature Id.",
                largestFeatureId, m_InputValues->feature_ids_array_path.toString(), featureArrayPath.toString(), arrayCount.value()));
      }
    }
  }

  auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->grid_geom_data_path);

  auto& triangleGeom = m_DataStructure.getDataRefAs<TriangleGeom>(m_InputValues->triangle_geometry_path);
  auto* triangleGeomPtr = m_DataStructure.getDataAs<TriangleGeom>(m_InputValues->triangle_geometry_path);

  auto gridDimensions = imageGeom.getDimensions();
  auto voxelSize = imageGeom.getSpacing();
  auto origin = imageGeom.getOrigin();

  // MMSurfaceNet classifies the complete padded grid through direct Feature ID reads.
  MMSurfaceNet surfaceNet(triangleGeomPtr->getVerticesRef().getDataStoreRef(), m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->feature_ids_array_path), gridDimensions.data(),
                          voxelSize.data());
  Result<> initializationResult = surfaceNet.takeInitializationResult();
  if(initializationResult.invalid())
  {
    return initializationResult;
  }
  if(!surfaceNet.getCellMap()->valid())
  {
    return MakeErrorResult(-843870, fmt::format("Could not allocate SurfaceNets internal data structures for grid geometry at path '{}'.", m_InputValues->grid_geom_data_path.toString()));
  }

  if(m_ShouldCancel)
  {
    return {};
  }

  // Optional relaxation uses face neighbors and clamps local cell coordinates.
  if(m_InputValues->apply_smoothing)
  {
    MMSurfaceNet::RelaxAttrs relaxAttrs{};
    relaxAttrs.max_dist_from_cell_center = m_InputValues->max_distance_from_voxel;
    relaxAttrs.num_relax_iterations = m_InputValues->smoothing_iterations;
    relaxAttrs.relax_factor = m_InputValues->relaxation_factor;

    surfaceNet.relax(relaxAttrs);
  }

  auto cellMapPtr = surfaceNet.getCellMap();
  const usize nodeCount = cellMapPtr->numVertices();

  std::array<int, 3> arraySize2 = {0, 0, 0};
  cellMapPtr->getArraySize(arraySize2.data());

  Result<> resizeResult = triangleGeom.getVertexAttributeMatrix()->resizeTuples({static_cast<usize>(nodeCount)});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }

  auto& nodeTypes = m_DataStructure.getDataAs<Int8ArrayType>(m_InputValues->node_types_data_path)->getDataStoreRef();
  resizeResult = nodeTypes.resizeTuples({static_cast<usize>(nodeCount)});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }

  // Transform local cell positions and assign junction-count node types.
  FloatVec3Type position = {0.0f, 0.0f, 0.0f};

  std::array<int, 3> vertCellIndex = {0, 0, 0};
  for(usize vertIndex = 0; vertIndex < nodeCount; vertIndex++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    cellMapPtr->getVertexPosition(vertIndex, position.data());
    // Relocate the vertex correctly based on the origin of the ImageGeometry
    position = position + origin - FloatVec3Type(0.5f * voxelSize[0], 0.5f * voxelSize[1], 0.5f * voxelSize[2]);

    triangleGeom.setVertexCoordinate(vertIndex, position);
    cellMapPtr->getVertexCellIndex(vertIndex, vertCellIndex.data());
    nodeTypes[vertIndex] = cellMapPtr->nodeType(vertCellIndex.data());
  }

  // Three owned edges per surface vertex count each crossing once.
  usize triangleCount = 0;
  usize suppressedFaceCount = 0;
  std::array<usize, 2> quadNxArrayIndices = {0, 0};
  // Count before allocation because each crossing produces two faces.
  for(int idxVtx = 0; idxVtx < nodeCount; idxVtx++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    std::array<usize, 4> vertexIndices = {0, 0, 0, 0};
    std::array<::LabelType, 2> quadLabels = {0, 0};

    if(cellMapPtr->getEdgeQuad(idxVtx, MMCellFlag::Edge::BackBottomEdge, vertexIndices.data(), quadLabels.data(), quadNxArrayIndices.data()))
    {
      if(SkipPaddingQuad(m_InputValues->bounding_box_skin_mode, quadLabels))
      {
        suppressedFaceCount++;
      }
      else
      {
        triangleCount += 2;
      }
    }
    if(cellMapPtr->getEdgeQuad(idxVtx, MMCellFlag::Edge::LeftBottomEdge, vertexIndices.data(), quadLabels.data(), quadNxArrayIndices.data()))
    {
      if(SkipPaddingQuad(m_InputValues->bounding_box_skin_mode, quadLabels))
      {
        suppressedFaceCount++;
      }
      else
      {
        triangleCount += 2;
      }
    }
    if(cellMapPtr->getEdgeQuad(idxVtx, MMCellFlag::Edge::LeftBackEdge, vertexIndices.data(), quadLabels.data(), quadNxArrayIndices.data()))
    {
      if(SkipPaddingQuad(m_InputValues->bounding_box_skin_mode, quadLabels))
      {
        suppressedFaceCount++;
      }
      else
      {
        triangleCount += 2;
      }
    }
  }

  resizeResult = triangleGeom.resizeFaceList(triangleCount);
  if(resizeResult.invalid())
  {
    return resizeResult;
  }
  resizeResult = triangleGeom.getFaceAttributeMatrix()->resizeTuples({triangleCount});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }

  auto& faceLabels = m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->face_labels_data_path)->getDataStoreRef();
  resizeResult = faceLabels.resizeTuples({triangleCount});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }

  // Match each selected cell array with its created two-sided face array.
  std::vector<std::shared_ptr<AbstractTupleTransfer>> tupleTransferFunctions;
  for(usize i = 0; i < m_InputValues->selected_cell_data_array_paths.size(); i++)
  {
    ::AddTupleTransferInstance(m_DataStructure, m_InputValues->selected_cell_data_array_paths[i], m_InputValues->created_data_array_paths[i], tupleTransferFunctions);
  }

  auto numSelectedCellArrayPaths = m_InputValues->selected_cell_data_array_paths.size();

  for(usize i = 0; i < m_InputValues->selected_feature_data_array_paths.size(); i++)
  {
    auto selectedPath = m_InputValues->selected_feature_data_array_paths[i];
    auto createdPath = m_InputValues->created_data_array_paths[i + numSelectedCellArrayPaths];
    ::AddFeatureTupleTransferInstance(m_DataStructure, selectedPath, createdPath, m_InputValues->feature_ids_array_path, tupleTransferFunctions);
  }

  // Generate connectivity, labels, and tuple transfers in the count-pass order.
  usize faceIndex = 0;
  // Other cell edges belong to neighboring surface vertices.
  std::array<usize, 3> t1 = {0, 0, 0};
  std::array<usize, 3> t2 = {0, 0, 0};
  std::array<usize, 6> triangleVtxIDs = {0, 0, 0, 0, 0, 0};
  std::array<usize, 4> vertexIndices = {0, 0, 0, 0};
  std::array<LabelType, 2> quadLabels = {0, 0};
  std::array<VertexData, 4> vData{};
  std::array<int32, 3> cellIndex = {0, 0, 0};

  for(int idxVtx = 0; idxVtx < nodeCount; idxVtx++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    cellMapPtr->getVertexCellIndex(idxVtx, cellIndex.data());
    // Back-bottom edge
    if(cellMapPtr->getEdgeQuad(idxVtx, MMCellFlag::Edge::BackBottomEdge, vertexIndices.data(), quadLabels.data(), quadNxArrayIndices.data()) &&
       !SkipPaddingQuad(m_InputValues->bounding_box_skin_mode, quadLabels))
    {
      vData[0] = {.vertex_id = vertexIndices[0], .position = {0.0f, 0.0f, 0.0f}};
      vData[1] = {.vertex_id = vertexIndices[1], .position = {0.0f, 0.0f, 0.0f}};
      vData[2] = {.vertex_id = vertexIndices[2], .position = {0.0f, 0.0f, 0.0f}};
      vData[3] = {.vertex_id = vertexIndices[3], .position = {0.0f, 0.0f, 0.0f}};

      const bool isQuadFrontFacing = (quadLabels[0] < quadLabels[1]);
      if(quadLabels[0] == MMSurfaceNet::Padding)
      {
        quadLabels[0] = -1;
      }
      if(quadLabels[1] == MMSurfaceNet::Padding)
      {
        quadLabels[1] = -1;
      }

      GetQuadTriangleIDs(vData, isQuadFrontFacing, triangleVtxIDs);
      t1 = {static_cast<usize>(triangleVtxIDs[0]), static_cast<usize>(triangleVtxIDs[1]), static_cast<usize>(triangleVtxIDs[2])};
      t2 = {static_cast<usize>(triangleVtxIDs[3]), static_cast<usize>(triangleVtxIDs[4]), static_cast<usize>(triangleVtxIDs[5])};

      triangleGeom.setFacePointIds(faceIndex, t1);
      if(quadLabels[0] < quadLabels[1])
      {
        faceLabels[faceIndex * 2] = quadLabels[0];
        faceLabels[faceIndex * 2 + 1] = quadLabels[1];
      }
      else
      {
        faceLabels[faceIndex * 2] = quadLabels[1];
        faceLabels[faceIndex * 2 + 1] = quadLabels[0];
      }
      // Direct tuple transfer uses per-value source and destination access.
      for(const auto& tupleTransferFunction : tupleTransferFunctions)
      {
        tupleTransferFunction->surfaceNetsTransfer(faceIndex, quadNxArrayIndices);
      }

      faceIndex++;

      triangleGeom.setFacePointIds(faceIndex, t2);
      if(quadLabels[0] < quadLabels[1])
      {
        faceLabels[faceIndex * 2] = quadLabels[0];
        faceLabels[faceIndex * 2 + 1] = quadLabels[1];
      }
      else
      {
        faceLabels[faceIndex * 2] = quadLabels[1];
        faceLabels[faceIndex * 2 + 1] = quadLabels[0];
      }
      for(const auto& tupleTransferFunction : tupleTransferFunctions)
      {
        tupleTransferFunction->surfaceNetsTransfer(faceIndex, quadNxArrayIndices);
      }
      faceIndex++;
    }

    // Left-bottom edge
    if(cellMapPtr->getEdgeQuad(idxVtx, MMCellFlag::Edge::LeftBottomEdge, vertexIndices.data(), quadLabels.data(), quadNxArrayIndices.data()) &&
       !SkipPaddingQuad(m_InputValues->bounding_box_skin_mode, quadLabels))
    {
      vData[0] = {.vertex_id = vertexIndices[0], .position = {0.0f, 0.0f, 0.0f}};
      vData[1] = {.vertex_id = vertexIndices[1], .position = {0.0f, 0.0f, 0.0f}};
      vData[2] = {.vertex_id = vertexIndices[2], .position = {0.0f, 0.0f, 0.0f}};
      vData[3] = {.vertex_id = vertexIndices[3], .position = {0.0f, 0.0f, 0.0f}};

      const bool isQuadFrontFacing = (quadLabels[0] < quadLabels[1]);
      if(quadLabels[0] == MMSurfaceNet::Padding)
      {
        quadLabels[0] = -1;
      }
      if(quadLabels[1] == MMSurfaceNet::Padding)
      {
        quadLabels[1] = -1;
      }
      GetQuadTriangleIDs(vData, isQuadFrontFacing, triangleVtxIDs);
      t1 = {static_cast<usize>(triangleVtxIDs[0]), static_cast<usize>(triangleVtxIDs[1]), static_cast<usize>(triangleVtxIDs[2])};
      t2 = {static_cast<usize>(triangleVtxIDs[3]), static_cast<usize>(triangleVtxIDs[4]), static_cast<usize>(triangleVtxIDs[5])};

      triangleGeom.setFacePointIds(faceIndex, t1);
      if(quadLabels[0] < quadLabels[1])
      {
        faceLabels[faceIndex * 2] = quadLabels[0];
        faceLabels[faceIndex * 2 + 1] = quadLabels[1];
      }
      else
      {
        faceLabels[faceIndex * 2] = quadLabels[1];
        faceLabels[faceIndex * 2 + 1] = quadLabels[0];
      }
      for(const auto& tupleTransferFunction : tupleTransferFunctions)
      {
        tupleTransferFunction->surfaceNetsTransfer(faceIndex, quadNxArrayIndices);
      }
      faceIndex++;

      triangleGeom.setFacePointIds(faceIndex, t2);
      if(quadLabels[0] < quadLabels[1])
      {
        faceLabels[faceIndex * 2] = quadLabels[0];
        faceLabels[faceIndex * 2 + 1] = quadLabels[1];
      }
      else
      {
        faceLabels[faceIndex * 2] = quadLabels[1];
        faceLabels[faceIndex * 2 + 1] = quadLabels[0];
      }
      for(const auto& tupleTransferFunction : tupleTransferFunctions)
      {
        tupleTransferFunction->surfaceNetsTransfer(faceIndex, quadNxArrayIndices);
      }
      faceIndex++;
    }

    // Left-back edge
    if(cellMapPtr->getEdgeQuad(idxVtx, MMCellFlag::Edge::LeftBackEdge, vertexIndices.data(), quadLabels.data(), quadNxArrayIndices.data()) &&
       !SkipPaddingQuad(m_InputValues->bounding_box_skin_mode, quadLabels))
    {
      vData[0] = {.vertex_id = vertexIndices[0], .position = {0.0f, 0.0f, 0.0f}};
      vData[1] = {.vertex_id = vertexIndices[1], .position = {0.0f, 0.0f, 0.0f}};
      vData[2] = {.vertex_id = vertexIndices[2], .position = {0.0f, 0.0f, 0.0f}};
      vData[3] = {.vertex_id = vertexIndices[3], .position = {0.0f, 0.0f, 0.0f}};

      const bool isQuadFrontFacing = (quadLabels[0] < quadLabels[1]);
      if(quadLabels[0] == MMSurfaceNet::Padding)
      {
        quadLabels[0] = -1;
      }
      if(quadLabels[1] == MMSurfaceNet::Padding)
      {
        quadLabels[1] = -1;
      }
      GetQuadTriangleIDs(vData, isQuadFrontFacing, triangleVtxIDs);
      t1 = {static_cast<usize>(triangleVtxIDs[0]), static_cast<usize>(triangleVtxIDs[1]), static_cast<usize>(triangleVtxIDs[2])};
      t2 = {static_cast<usize>(triangleVtxIDs[3]), static_cast<usize>(triangleVtxIDs[4]), static_cast<usize>(triangleVtxIDs[5])};

      triangleGeom.setFacePointIds(faceIndex, t1);
      if(quadLabels[0] < quadLabels[1])
      {
        faceLabels[faceIndex * 2] = quadLabels[0];
        faceLabels[faceIndex * 2 + 1] = quadLabels[1];
      }
      else
      {
        faceLabels[faceIndex * 2] = quadLabels[1];
        faceLabels[faceIndex * 2 + 1] = quadLabels[0];
      }
      for(const auto& tupleTransferFunction : tupleTransferFunctions)
      {
        tupleTransferFunction->surfaceNetsTransfer(faceIndex, quadNxArrayIndices);
      }
      faceIndex++;

      triangleGeom.setFacePointIds(faceIndex, t2);
      if(quadLabels[0] < quadLabels[1])
      {
        faceLabels[faceIndex * 2] = quadLabels[0];
        faceLabels[faceIndex * 2 + 1] = quadLabels[1];
      }
      else
      {
        faceLabels[faceIndex * 2] = quadLabels[1];
        faceLabels[faceIndex * 2 + 1] = quadLabels[0];
      }
      for(const auto& tupleTransferFunction : tupleTransferFunctions)
      {
        tupleTransferFunction->surfaceNetsTransfer(faceIndex, quadNxArrayIndices);
      }
      faceIndex++;
    }
  }

  if(m_InputValues->bounding_box_skin_mode == bounding_box_skin_mode::k_BackgroundBackedWallsOnly)
  {
    auto& facesRef = triangleGeom.getFaces()->getDataStoreRef();
    const usize numFaceIndices = triangleCount * 3;
    std::vector<bool> isReferenced(nodeCount, false);
    for(usize i = 0; i < numFaceIndices; i++)
    {
      isReferenced[static_cast<usize>(facesRef[i])] = true;
    }

    constexpr usize k_NotUsed = std::numeric_limits<usize>::max();
    std::vector<usize> newVertexIndex(nodeCount, k_NotUsed);
    usize survivingVertexCount = 0;
    auto& verticesRef = triangleGeom.getVertices()->getDataStoreRef();
    for(usize oldIndex = 0; oldIndex < nodeCount; oldIndex++)
    {
      if(!isReferenced[oldIndex])
      {
        continue;
      }
      const usize destIndex = survivingVertexCount;
      newVertexIndex[oldIndex] = destIndex;
      for(usize comp = 0; comp < 3; comp++)
      {
        verticesRef[destIndex * 3 + comp] = verticesRef[oldIndex * 3 + comp];
      }
      nodeTypes[destIndex] = nodeTypes[oldIndex];
      survivingVertexCount++;
    }

    if(survivingVertexCount < nodeCount)
    {
      for(usize i = 0; i < numFaceIndices; i++)
      {
        facesRef[i] = static_cast<IGeometry::MeshIndexType>(newVertexIndex[static_cast<usize>(facesRef[i])]);
      }
      resizeResult = triangleGeom.resizeVertexList(survivingVertexCount);
      if(resizeResult.invalid())
      {
        return resizeResult;
      }
      resizeResult = triangleGeom.getVertexAttributeMatrix()->resizeTuples({survivingVertexCount});
      if(resizeResult.invalid())
      {
        return resizeResult;
      }
      resizeResult = nodeTypes.resizeTuples({survivingVertexCount});
      if(resizeResult.invalid())
      {
        return resizeResult;
      }
    }
  }

  // Temporary connectivity exists only for optional resident winding repair.
  Result<> windingResult = {};
  if(m_InputValues->repair_triangle_winding)
  {
    m_MessageHandler.sendInfoMessage("Generating Connectivity and Triangle Neighbors...");
    triangleGeom.findElementNeighbors(true);
    const auto optionalId = triangleGeom.getElementNeighborsId();
    if(!optionalId.has_value())
    {
      return MakeErrorResult(-56331, fmt::format("Unable to generate the connectivity list for {} geometry.", triangleGeom.getName()));
    }
    const auto& connectivity = m_DataStructure.getDataRefAs<IGeometry::ElementDynamicListType>(optionalId.value());

    m_MessageHandler.sendInfoMessage("Repairing Windings...");

    windingResult = meshing_utilities::RepairTriangleWinding(triangleGeom.getFaces()->getDataStoreRef(), connectivity,
                                                             m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->face_labels_data_path)->getDataStoreRef(), m_ShouldCancel, m_MessageHandler);

    // Remove temporary connectivity after winding repair.
    m_DataStructure.removeData(triangleGeom.getElementContainingVertId().value());
    m_DataStructure.removeData(triangleGeom.getElementNeighborsId().value());
  }

  if(m_InputValues->bounding_box_skin_mode == bounding_box_skin_mode::k_BackgroundBackedWallsOnly && windingResult.valid())
  {
    if(triangleGeom.getNumberOfFaces() == 0)
    {
      return meshing_utilities::MakeEmptyMeshWarning(m_InputValues->triangle_geometry_path,
                                                     RequireTupleCount(m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_ids_array_path).getNumberOfTuples()),
                                                     triangleGeom.getNumberOfVertices());
    }
    if(suppressedFaceCount == 0)
    {
      return meshing_utilities::MakeNoFacesPrunedWarning(m_InputValues->triangle_geometry_path);
    }
  }

  return windingResult;
}
