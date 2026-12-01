#include "RegularGridSampleSurfaceMesh.hpp"

#include <cmath>

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/ParallelTaskAlgorithm.hpp"

#include <nonstd/span.hpp>

#include <algorithm>
#include <limits>
#include <memory>
#include <type_traits>
#include <utility>

using namespace nx::core;

namespace
{
/**
 * @struct SliceEdge
 * @brief Stores an XY edge produced by a triangle-plane intersection.
 */
struct SliceEdge
{
  float32 x1, y1;
  float32 x2, y2;
  usize face_index;
};

/**
 * @struct ScanlineIntersection
 * @brief Stores one X crossing and its source triangle.
 */
struct ScanlineIntersection
{
  float32 x;
  usize face_index;
};

/**
 * @struct TriangleZRange
 * @brief Stores one triangle's inclusive Z bounds.
 */
struct TriangleZRange
{
  float32 z_min = 0.0f;
  float32 z_max = 0.0f;
};

/**
 * @brief Intersects one triangle with a horizontal Z plane.
 * @param verts Provides triangle coordinates.
 * @param zPlane Specifies the plane coordinate.
 * @param outX1 Receives first edge X coordinate.
 * @param outY1 Receives first edge Y coordinate.
 * @param outX2 Receives second edge X coordinate.
 * @param outY2 Receives second edge Y coordinate.
 * @return True when the intersection produces a nondegenerate edge.
 *
 * The half-open vertex classification prevents duplicate crossings at shared vertices.
 */
bool SliceTriangleAtZ(const std::array<FloatVec3Type, 3>& verts, float32 zPlane, float32& outX1, float32& outY1, float32& outX2, float32& outY2)
{
  // Vertices on the plane belong to the upper half-space.
  std::array<bool, 3> above = {verts[0][2] >= zPlane, verts[1][2] >= zPlane, verts[2][2] >= zPlane};

  if(above[0] == above[1] && above[1] == above[2])
  {
    return false;
  }

  float32 pts[2][2];
  int32 numPts = 0;

  for(int32 i = 0; i < 3 && numPts < 2; i++)
  {
    int32 j = (i + 1) % 3;
    if(above[i] != above[j])
    {
      float32 dz = verts[j][2] - verts[i][2];
      float32 t = (zPlane - verts[i][2]) / dz;
      pts[numPts][0] = verts[i][0] + t * (verts[j][0] - verts[i][0]);
      pts[numPts][1] = verts[i][1] + t * (verts[j][1] - verts[i][1]);
      numPts++;
    }
  }

  if(numPts != 2)
  {
    return false;
  }

  // Reject a crossing that collapses to one point.
  float32 dx = pts[1][0] - pts[0][0];
  float32 dy = pts[1][1] - pts[0][1];
  if(dx * dx + dy * dy < 1e-12f)
  {
    return false;
  }

  outX1 = pts[0][0];
  outY1 = pts[0][1];
  outX2 = pts[1][0];
  outY2 = pts[1][1];
  return true;
}

/**
 * @class ZSliceWorker
 * @brief Rasterizes one Z slice from resident mesh buffers.
 * @tparam T Specifies the Feature-ID scalar type.
 *
 * The worker owns its output slice and edge lists. It borrows immutable mesh
 * buffers until the task group finishes.
 */
template <typename T>
class ZSliceWorker
{
public:
  /**
   * @brief Creates one borrowed Z-slice worker.
   * @param algorithm Owns the mutex-protected output method.
   * @param zSlice Specifies the output Z index.
   * @param xDim Specifies output X cells.
   * @param yDim Specifies output Y cells.
   * @param numTriangles Specifies source triangle count.
   * @param numFaceLabelComps Specifies face-label components per triangle.
   * @param origin Specifies output grid origin.
   * @param spacing Specifies output grid spacing.
   * @param facesBuffer Provides flat triangle connectivity.
   * @param verticesBuffer Provides flat XYZ vertex coordinates.
   * @param faceLabelsBuffer Provides flat face labels.
   * @param triZRanges Provides triangle Z bounds.
   * @param taskResult Stores the first output-store error.
   */
  ZSliceWorker(RegularGridSampleSurfaceMesh* algorithm, usize zSlice, usize xDim, usize yDim, usize numTriangles, usize numFaceLabelComps, FloatVec3Type origin, FloatVec3Type spacing,
               const IGeometry::MeshIndexType* facesBuffer, const float32* verticesBuffer, const T* faceLabelsBuffer, const std::vector<TriangleZRange>& triZRanges,
               copy_from_array::ParallelTaskResult& taskResult)
  : m_Algorithm(algorithm)
  , m_ZSlice(zSlice)
  , m_XDim(xDim)
  , m_YDim(yDim)
  , m_NumTriangles(numTriangles)
  , m_NumFaceLabelComps(numFaceLabelComps)
  , m_Origin(std::move(origin))
  , m_Spacing(std::move(spacing))
  , m_FacesBuffer(facesBuffer)
  , m_VerticesBuffer(verticesBuffer)
  , m_FaceLabelsBuffer(faceLabelsBuffer)
  , m_TriZRanges(triZRanges)
  , m_TaskResult(taskResult)
  {
  }

  /**
   * @brief Rasterizes and writes the assigned Z slice.
   */
  void operator()() const
  {
    if(m_TaskResult.shouldAbort())
    {
      return;
    }
    usize cellsPerSlice = m_XDim * m_YDim;
    auto sliceBuffer = std::make_unique<T[]>(cellsPerSlice);
    std::fill(sliceBuffer.get(), sliceBuffer.get() + cellsPerSlice, T{0});

    float32 zCoord = m_Origin[2] + (static_cast<float32>(m_ZSlice) + 0.5f) * m_Spacing[2];

    // Intersect triangles whose Z bounds include this slice center.
    std::vector<SliceEdge> edges;
    for(usize t = 0; t < m_NumTriangles; t++)
    {
      const auto& zRange = m_TriZRanges[t];
      if(zRange.z_max < zCoord || zRange.z_min > zCoord)
      {
        continue;
      }

      usize v0Idx = m_FacesBuffer[t * 3];
      usize v1Idx = m_FacesBuffer[t * 3 + 1];
      usize v2Idx = m_FacesBuffer[t * 3 + 2];
      std::array<FloatVec3Type, 3> verts = {FloatVec3Type{m_VerticesBuffer[v0Idx * 3], m_VerticesBuffer[v0Idx * 3 + 1], m_VerticesBuffer[v0Idx * 3 + 2]},
                                            FloatVec3Type{m_VerticesBuffer[v1Idx * 3], m_VerticesBuffer[v1Idx * 3 + 1], m_VerticesBuffer[v1Idx * 3 + 2]},
                                            FloatVec3Type{m_VerticesBuffer[v2Idx * 3], m_VerticesBuffer[v2Idx * 3 + 1], m_VerticesBuffer[v2Idx * 3 + 2]}};

      float32 ex1 = NAN;
      float32 ey1 = NAN;
      float32 ex2 = NAN;
      float32 ey2 = NAN;
      if(SliceTriangleAtZ(verts, zCoord, ex1, ey1, ex2, ey2))
      {
        edges.push_back({ex1, ey1, ex2, ey2, t});
      }
    }

    // Fill each Y row from sorted triangle crossings.
    std::vector<ScanlineIntersection> intersections;
    // Reuse capacity across rows; storage follows the maximum open-part depth.
    std::vector<T> openParts;
    for(usize y = 0; y < m_YDim; y++)
    {
      float32 yCoord = m_Origin[1] + (static_cast<float32>(y) + 0.5f) * m_Spacing[1];

      intersections.clear();
      for(const auto& edge : edges)
      {
        float32 eYMin = NAN;
        float32 eYMax = NAN;
        if(edge.y1 < edge.y2)
        {
          eYMin = edge.y1;
          eYMax = edge.y2;
        }
        else
        {
          eYMin = edge.y2;
          eYMax = edge.y1;
        }

        // A half-open Y interval prevents duplicate crossings at shared endpoints.
        if(yCoord < eYMin || yCoord >= eYMax)
        {
          continue;
        }

        float32 dy = edge.y2 - edge.y1;
        if(std::abs(dy) < 1e-10f)
        {
          continue;
        }

        float32 t = (yCoord - edge.y1) / dy;
        float32 xIntersect = edge.x1 + t * (edge.x2 - edge.x1);
        intersections.push_back({xIntersect, edge.face_index});
      }

      std::sort(intersections.begin(), intersections.end(), [](const ScanlineIntersection& a, const ScanlineIntersection& b) { return a.x < b.x; });

      // Walk left to right and toggle the active Feature ID at each crossing.
      T currentFeature = 0;
      openParts.clear();
      usize nextIsect = 0;
      usize rowOffset = y * m_XDim;

      for(usize x = 0; x < m_XDim; x++)
      {
        float32 xCoord = m_Origin[0] + (static_cast<float32>(x) + 0.5f) * m_Spacing[0];

        while(nextIsect < intersections.size() && intersections[nextIsect].x <= xCoord)
        {
          usize faceIdx = intersections[nextIsect].face_index;
          T label0;
          T label1;
          if(m_NumFaceLabelComps == 2)
          {
            label0 = m_FaceLabelsBuffer[faceIdx * 2];
            label1 = m_FaceLabelsBuffer[faceIdx * 2 + 1];
          }
          else
          {
            const T label = m_FaceLabelsBuffer[faceIdx];
            if(label > 0)
            {
              // Single labels identify closed parts, not both sides of a face.
              // Close an already-open label even below the top (touching or overlapping parts).
              // Otherwise open it; the most recently opened remaining part labels the cell.
              const auto openPart = std::find(openParts.begin(), openParts.end(), label);
              if(openPart != openParts.end())
              {
                openParts.erase(openPart);
              }
              else
              {
                openParts.push_back(label);
              }
            }
            else
            {
              openParts.clear();
            }
            currentFeature = openParts.empty() ? T{0} : openParts.back();
            ++nextIsect;
            continue;
          }

          // Surface meshers use negative labels for the exterior region.
          if constexpr(std::is_signed_v<T>)
          {
            label0 = std::max(label0, T{0});
            label1 = std::max(label1, T{0});
          }

          // Matching labels toggle entry, exit, and adjacent-feature transitions.
          if(currentFeature == label0)
          {
            currentFeature = label1;
          }
          else if(currentFeature == label1)
          {
            currentFeature = label0;
          }
          else
          {
            // For an unmatched crossing, prefer the only positive label.
            currentFeature = 0;
            if(label0 > 0 && label1 <= 0)
            {
              currentFeature = label0;
            }
            else if(label1 > 0 && label0 <= 0)
            {
              currentFeature = label1;
            }
            else
            {
              // Two unmatched positive labels use the larger deterministic fallback.
              currentFeature = std::max(label0, label1);
            }
          }

          nextIsect++;
        }

        sliceBuffer[rowOffset + x] = currentFeature;
      }
    }

    // Generic DataStore writes stay behind the parent mutex.
    Result<> writeResult = m_Algorithm->sendThreadSafeSliceUpdate(m_ZSlice, sliceBuffer.get(), cellsPerSlice);
    if(writeResult.invalid())
    {
      m_TaskResult.store(std::move(writeResult));
    }
  }

private:
  RegularGridSampleSurfaceMesh* m_Algorithm;
  usize m_ZSlice;
  usize m_XDim;
  usize m_YDim;
  usize m_NumTriangles;
  usize m_NumFaceLabelComps;
  FloatVec3Type m_Origin;
  FloatVec3Type m_Spacing;
  const IGeometry::MeshIndexType* m_FacesBuffer;
  const float32* m_VerticesBuffer;
  const T* m_FaceLabelsBuffer;
  const std::vector<TriangleZRange>& m_TriZRanges;
  copy_from_array::ParallelTaskResult& m_TaskResult;
};

/**
 * @struct ZSliceFunctor
 * @brief Materializes mesh inputs and schedules typed Z-slice workers.
 */
struct ZSliceFunctor
{
  /**
   * @brief Runs typed scanline rasterization.
   * @tparam T Specifies the source Face Label scalar type.
   * @param algorithm Owns the mutex-protected output method.
   * @param dataStructure Provides source and output arrays.
   * @param shouldCancel Stops later preprocessing or worker scheduling when true.
   * @param messageHandler Receives phase messages.
   * @param imageGeom Defines the output grid.
   * @param triangleGeom Provides mesh connectivity and vertices.
   * @param faceLabelsArrayPath Identifies source face labels.
   * @param outputType Specifies the Feature Ids DataType.
   *
   * @return The first bulk-I/O error or an error if a Face Label exceeds the output type range.
   */
  template <typename T>
  Result<> operator()(RegularGridSampleSurfaceMesh* algorithm, DataStructure& dataStructure, const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler,
                      const ImageGeom& imageGeom, const TriangleGeom& triangleGeom, const DataPath& faceLabelsArrayPath, DataType outputType)
  {
    SizeVec3Type dims = imageGeom.getDimensions();
    FloatVec3Type origin = imageGeom.getOrigin();
    FloatVec3Type spacing = imageGeom.getSpacing();

    usize xDim = dims[0];
    usize yDim = dims[1];
    usize zDim = dims[2];
    usize numTriangles = triangleGeom.getNumberOfFaces();
    usize numVertices = triangleGeom.getNumberOfVertices();
    const auto& verticesStore = triangleGeom.getVertices()->getDataStoreRef();
    const auto& facesStore = triangleGeom.getFaces()->getDataStoreRef();

    using DataArrayType = DataArray<T>;
    const auto& faceLabelsArray = dataStructure.getDataRefAs<DataArrayType>(faceLabelsArrayPath);
    usize numFaceLabelComps = faceLabelsArray.getNumberOfComponents();
    const auto& faceLabelsStore = faceLabelsArray.getDataStoreRef();

    // Materialize mesh inputs once to remove DataStore access from worker threads.
    usize facesCount = numTriangles * 3;
    auto facesBuffer = std::make_unique<IGeometry::MeshIndexType[]>(facesCount);
    Result<> readResult = facesStore.copyIntoBuffer(0, nonstd::span<IGeometry::MeshIndexType>(facesBuffer.get(), facesCount));
    if(readResult.invalid())
    {
      return readResult;
    }

    usize verticesCount = numVertices * 3;
    auto verticesBuffer = std::make_unique<float32[]>(verticesCount);
    readResult = verticesStore.copyIntoBuffer(0, nonstd::span<float32>(verticesBuffer.get(), verticesCount));
    if(readResult.invalid())
    {
      return readResult;
    }

    usize faceLabelsCount = numTriangles * numFaceLabelComps;
    auto faceLabelsBuffer = std::make_unique<T[]>(faceLabelsCount);
    readResult = faceLabelsStore.copyIntoBuffer(0, nonstd::span<T>(faceLabelsBuffer.get(), faceLabelsCount));
    if(readResult.invalid())
    {
      return readResult;
    }

    if(shouldCancel)
    {
      return {};
    }

    // Validate before scheduling workers so no slice contains a truncated Feature Id.
    uint64 minLabel = std::numeric_limits<uint64>::max();
    uint64 maxLabel = 0;
    bool hasNonnegativeLabel = false;
    for(usize valueIdx = 0; valueIdx < faceLabelsCount; ++valueIdx)
    {
      const T label = faceLabelsBuffer[valueIdx];
      if constexpr(std::is_signed_v<T>)
      {
        if(label < 0)
        {
          continue;
        }
      }
      // NOLINTNEXTLINE(bugprone-signed-char-misuse): int8 is numeric data here, so sign extension is intended.
      const auto value = static_cast<uint64>(label);
      minLabel = std::min(minLabel, value);
      maxLabel = std::max(maxLabel, value);
      hasNonnegativeLabel = true;
    }
    auto rangeResult = ExecuteDataFunctionIntType(
        [&]<typename OutputT>() -> Result<> {
          const auto outputMax = static_cast<uint64>(std::numeric_limits<OutputT>::max());
          if(hasNonnegativeLabel && maxLabel > outputMax)
          {
            return MakeErrorResult(-11801, fmt::format("Face Labels/Part Numbers DataArray '{}' has nonnegative values from {} to {}, which do not fit in Output Type for Feature Ids '{}'. "
                                                       "Select an output type that supports this range.",
                                                       faceLabelsArrayPath.toString(), minLabel, maxLabel, DataTypeToString(outputType)));
          }
          return {};
        },
        outputType);
    if(rangeResult.invalid())
    {
      return rangeResult;
    }

    // Precompute Z bounds so each worker rejects nonintersecting triangles quickly.
    messageHandler.sendMessage({.type = IFilter::Message::Type::Info, .message = "Preprocessing triangle data..."});

    std::vector<TriangleZRange> triZRanges(numTriangles);
    for(usize t = 0; t < numTriangles; t++)
    {
      usize v0Idx = facesBuffer[t * 3];
      usize v1Idx = facesBuffer[t * 3 + 1];
      usize v2Idx = facesBuffer[t * 3 + 2];

      float32 z0 = verticesBuffer[v0Idx * 3 + 2];
      float32 z1 = verticesBuffer[v1Idx * 3 + 2];
      float32 z2 = verticesBuffer[v2Idx * 3 + 2];

      triZRanges[t].z_min = std::min({z0, z1, z2});
      triZRanges[t].z_max = std::max({z0, z1, z2});
    }

    if(shouldCancel)
    {
      return {};
    }

    // Schedule Z slices while the borrowed mesh buffers remain alive.
    messageHandler.sendMessage({.type = IFilter::Message::Type::Info, .message = fmt::format("Sampling surface mesh using scanline rasterization ({} Z-slices)...", zDim)});

    // Declared before the task runner so the runner's destructor joins every worker while this holder is still alive.
    copy_from_array::ParallelTaskResult taskResult;
    ParallelTaskAlgorithm taskAlgorithm;
    for(usize z = 0; z < zDim; z++)
    {
      if(shouldCancel || taskResult.shouldAbort())
      {
        break;
      }

      taskAlgorithm.execute(
          ZSliceWorker<T>(algorithm, z, xDim, yDim, numTriangles, numFaceLabelComps, origin, spacing, facesBuffer.get(), verticesBuffer.get(), faceLabelsBuffer.get(), triZRanges, taskResult));
    }
    taskAlgorithm.wait();
    return taskResult.takeResult();
  }
};

} // namespace

RegularGridSampleSurfaceMesh::RegularGridSampleSurfaceMesh(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                           RegularGridSampleSurfaceMeshInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

Result<> RegularGridSampleSurfaceMesh::operator()()
{
  const auto& triangleGeom = m_DataStructure.getDataRefAs<TriangleGeom>(m_InputValues->triangle_geometry_path);
  auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->image_geometry_output_path);

  SizeVec3Type dims = imageGeom.getDimensions();
  m_CellsPerSlice = dims[0] * dims[1];

  return ExecuteDataFunctionIntType(ZSliceFunctor{}, m_DataStructure.getDataAsUnsafe<IDataArray>(m_InputValues->surface_mesh_face_labels_array_path)->getDataType(), this, m_DataStructure,
                                    m_ShouldCancel, m_MessageHandler, imageGeom, triangleGeom, m_InputValues->surface_mesh_face_labels_array_path,
                                    m_DataStructure.getDataRefAs<IDataArray>(m_InputValues->feature_ids_array_path).getDataType());
}
