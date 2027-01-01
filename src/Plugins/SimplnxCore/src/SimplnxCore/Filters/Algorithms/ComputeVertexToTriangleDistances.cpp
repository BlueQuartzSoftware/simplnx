#include "ComputeVertexToTriangleDistances.hpp"

#include "RTree/RTree.hpp"
#include "simplnx/Common/Array.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <mutex>
#include <numeric>

using namespace nx::core;

namespace
{
using RTreeType = RTree<size_t, float, 3, float>;
using SharedTriListTType = AbstractDataStore<IGeometry::SharedTriListType::value_type>;
using SharedVertexListTType = AbstractDataStore<IGeometry::SharedVertexListType::value_type>;

/**
 * @brief Caps candidate-box expansion attempts.
 *
 * Exhaustion indicates degenerate geometry, such as nonfinite coordinates,
 * because 64 doublings exceed any practical finite triangle bound.
 */
constexpr int32 k_MaxBoxExpansions = 64;

/**
 * @brief Returns the closest point on a triangle.
 * @param p Specifies the query point.
 * @param a Specifies the first triangle vertex.
 * @param b Specifies the second triangle vertex.
 * @param c Specifies the third triangle vertex.
 * @return Point on the triangle nearest to p.
 *
 * This implementation derives from
 * https://github.com/embree/embree/blob/master/tutorials/common/math/closest_point.h,
 * which has an Apache license.
 */
Matrix3X1fType ClosestPointTriangle(const Matrix3X1fType& p, const Matrix3X1fType& a, const Matrix3X1fType& b, const Matrix3X1fType& c)
{
  const Matrix3X1fType ab = b - a;
  const Matrix3X1fType ac = c - a;
  const Matrix3X1fType ap = p - a;

  const float d1 = ab.dot(ap); // dot(ab, ap);
  const float d2 = ac.dot(ap); // dot(ac, ap);
  if(d1 <= 0.f && d2 <= 0.f)
  {
    return a;
  }

  const Matrix3X1fType bp = p - b;
  const float d3 = ab.dot(bp); // dot(ab, bp);
  const float d4 = ac.dot(bp); // dot(ac, bp);
  if(d3 >= 0.f && d4 <= d3)
  {
    return b;
  }

  const Matrix3X1fType cp = p - c;
  const float d5 = ab.dot(cp); // dot(ab, cp);
  const float d6 = ac.dot(cp); // dot(ac, cp);
  if(d6 >= 0.f && d5 <= d6)
  {
    return c;
  }

  const float vc = d1 * d4 - d3 * d2;
  if(vc <= 0.f && d1 >= 0.f && d3 <= 0.f)
  {
    const float v = d1 / (d1 - d3);
    return a + v * ab;
  }

  const float vb = d5 * d2 - d1 * d6;
  if(vb <= 0.f && d2 >= 0.f && d6 <= 0.f)
  {
    const float v = d2 / (d2 - d6);
    return a + v * ac;
  }

  const float va = d3 * d6 - d5 * d4;
  if(va <= 0.f && (d4 - d3) >= 0.f && (d5 - d6) >= 0.f)
  {
    const float v = (d4 - d3) / ((d4 - d3) + (d5 - d6));
    return b + v * (c - b);
  }

  const float denominator = 1.f / (va + vb + vc);
  const float v = vb * denominator;
  const float w = vc * denominator;
  const Matrix3X1fType pointInTriangle = a + v * ab + w * ac;

  return pointInTriangle;
}

/**
 * @brief Computes the signed squared distance from a point to a triangle.
 * @param point Specifies the query point.
 * @param vert0 Specifies the first triangle vertex.
 * @param vert1 Specifies the second triangle vertex.
 * @param vert2 Specifies the third triangle vertex.
 * @param triangle Identifies the triangle normal.
 * @param normals Provides three normal components per triangle.
 * @return Squared distance, negative on the normal's back side.
 *
 * The caller takes the square root after it chooses the closest triangle.
 */
float32 PointTriangleDistance(const Matrix3X1fType& point, const Matrix3X1fType& vert0, const Matrix3X1fType& vert1, const Matrix3X1fType& vert2, const int64 triangle,
                              const Float64AbstractDataStoreType& normals)
{
  Matrix3X1fType closestPointInTriangle = ClosestPointTriangle(point, vert0, vert1, vert2);

  auto diffPoint = point - closestPointInTriangle;
  // The squared form avoids square roots for nonwinning candidates.
  float dist = diffPoint.dot(diffPoint);

  Matrix3X1fType normal = {static_cast<float32>(normals[3 * triangle + 0]), static_cast<float32>(normals[3 * triangle + 1]), static_cast<float32>(normals[3 * triangle + 2])};

  float32 cosTheta = normal.cosTheta(diffPoint);

  if(cosTheta < 0.0f)
  {
    dist *= -1.0f;
  }

  return dist;
}

/**
 * @brief Finds triangle bounds that overlap a cubic query box.
 * @param rtree Provides triangle bounds.
 * @param center Specifies the box center.
 * @param halfExtent Specifies the box half extent.
 * @return Overlapping triangle indexes in RTree traversal order.
 */
std::vector<size_t> FindTrianglesWithinBox(const RTreeType& rtree, const Matrix3X1fType& center, float32 halfExtent)
{
  std::vector<size_t> candidateIds;
  std::function<bool(size_t)> collect = [&candidateIds](size_t triangleIndex) {
    candidateIds.push_back(triangleIndex);
    return true;
  };

  const std::array<float32, 3> minCorner = {center.getX() - halfExtent, center.getY() - halfExtent, center.getZ() - halfExtent};
  const std::array<float32, 3> maxCorner = {center.getX() + halfExtent, center.getY() + halfExtent, center.getZ() + halfExtent};
  rtree.Search(minCorner.data(), maxCorner.data(), collect);
  return candidateIds;
}

/**
 * @brief Finds an initial triangle candidate set with an expanding query box.
 * @param rtree Provides triangle bounds.
 * @param center Specifies the source point.
 * @param initialHalfExtent Specifies the initial box half extent.
 * @return Candidate indexes in RTree traversal order, or empty for degenerate geometry.
 *
 * A real box finds triangles near a point because a zero-volume query rarely
 * overlaps a tight triangle bound. A later radius query provides the exact result.
 */
std::vector<size_t> FindCandidateTrianglesByExpandingBox(const RTreeType& rtree, const Matrix3X1fType& center, float32 initialHalfExtent)
{
  float32 halfExtent = initialHalfExtent;
  for(int32 attempt = 0; attempt < k_MaxBoxExpansions; attempt++)
  {
    std::vector<size_t> candidateIds = FindTrianglesWithinBox(rtree, center, halfExtent);
    if(!candidateIds.empty())
    {
      return candidateIds;
    }
    halfExtent *= 2.0f;
  }
  return {};
}

/**
 * @brief Retains the closest triangle from sorted candidates.
 * @param candidateIds Specifies ascending triangle indexes to test.
 * @param point Specifies the source vertex position.
 * @param triangleList Provides three vertex indexes per triangle.
 * @param triangleVertices Provides triangle vertex positions.
 * @param normals Provides normals that sign distances.
 * @param bestSignedSquaredDistance Receives the best signed squared distance.
 * @param bestTriangleId Receives the triangle index, or -1 when none exists.
 *
 * Ascending indexes and strict comparison retain the lowest index for an exact
 * distance tie. This matches an ascending brute-force scan.
 */
void EvaluateClosestCandidate(nonstd::span<const size_t> candidateIds, const Matrix3X1fType& point, const SharedTriListTType& triangleList, const SharedVertexListTType& triangleVertices,
                              const Float64AbstractDataStoreType& normals, float32& bestSignedSquaredDistance, int64& bestTriangleId)
{
  for(const size_t t : candidateIds)
  {
    const auto p = static_cast<int64>(triangleList[t * 3 + 0]);
    const auto q = static_cast<int64>(triangleList[t * 3 + 1]);
    const auto r = static_cast<int64>(triangleList[t * 3 + 2]);
    const Matrix3X1fType v0(triangleVertices[p * 3 + 0], triangleVertices[p * 3 + 1], triangleVertices[p * 3 + 2]);
    const Matrix3X1fType v1(triangleVertices[q * 3 + 0], triangleVertices[q * 3 + 1], triangleVertices[q * 3 + 2]);
    const Matrix3X1fType v2(triangleVertices[r * 3 + 0], triangleVertices[r * 3 + 1], triangleVertices[r * 3 + 2]);

    const float32 d = PointTriangleDistance(point, v0, v1, v2, static_cast<int64>(t), normals);
    if(std::abs(d) < std::abs(bestSignedSquaredDistance))
    {
      bestSignedSquaredDistance = d;
      bestTriangleId = static_cast<int64>(t);
    }
  }
}

/**
 * @class ComputeVertexToTriangleDistancesImpl
 * @brief Calculates distances for a parallel vertex range.
 *
 * The current worker concurrently accesses shared DataStore instances. DataStore
 * does not generally guarantee concurrent access. This is an existing limitation.
 */
class ComputeVertexToTriangleDistancesImpl
{
public:
  /**
   * @brief Creates a parallel distance worker.
   * @param filter Provides cancellation state.
   * @param triangles Provides triangle vertex indexes.
   * @param vertices Provides triangle vertex positions.
   * @param sourcePoints Provides source vertex positions.
   * @param distances Receives signed distances.
   * @param closestTri Receives closest triangle indexes.
   * @param normals Provides triangle normals.
   * @param triangleCount Resolved number of target faces.
   * @param rtree Provides triangle bounds.
   * @param initialSearchHalfExtent Seeds candidate-box expansion.
   * @param reportProgress Reports completed items through the synchronized callback.
   */
  ComputeVertexToTriangleDistancesImpl(ComputeVertexToTriangleDistances* filter, const SharedTriListTType& triangles, const SharedVertexListTType& vertices, const SharedVertexListTType& sourcePoints,
                                       Float32AbstractDataStoreType& distances, Int64AbstractDataStoreType& closestTri, const Float64AbstractDataStoreType& normals, usize triangleCount,
                                       const RTreeType& rtree, float32 initialSearchHalfExtent, const std::function<void(usize)>& reportProgress)
  : m_Filter(filter)
  , m_SharedTriangleList(triangles)
  , m_TriangleVertices(vertices)
  , m_SourcePoints(sourcePoints)
  , m_Distances(distances)
  , m_ClosestTri(closestTri)
  , m_Normals(normals)
  , m_TriangleCount(triangleCount)
  , m_RTree(rtree)
  , m_InitialSearchHalfExtent(initialSearchHalfExtent)
  , m_ReportProgress(reportProgress)
  {
  }
  /**
   * @brief Destroys the non-owning parallel worker.
   */
  virtual ~ComputeVertexToTriangleDistancesImpl() = default;

  ComputeVertexToTriangleDistancesImpl(const ComputeVertexToTriangleDistancesImpl&) = default;
  ComputeVertexToTriangleDistancesImpl(ComputeVertexToTriangleDistancesImpl&&) = default;
  ComputeVertexToTriangleDistancesImpl& operator=(const ComputeVertexToTriangleDistancesImpl&) = delete;
  ComputeVertexToTriangleDistancesImpl& operator=(ComputeVertexToTriangleDistancesImpl&&) noexcept = delete;

  /**
   * @brief Processes one parallel vertex range.
   * @param range Specifies the half-open vertex-index range.
   */
  void operator()(const Range& range) const
  {
    compute(range.min(), range.max());
  }

  /**
   * @brief Calculates nearest-triangle distances for a vertex range.
   * @param start Specifies the first vertex index.
   * @param end Specifies the exclusive vertex index.
   */
  void compute(usize start, usize end) const
  {

    int64 counter = 0;
    auto progIncrement = static_cast<int64>((end - start) / 100);

    for(usize v = start; v < end; v++)
    {
      if(m_Filter->getCancel())
      {
        return;
      }

      const Matrix3X1fType sourcePoint(m_SourcePoints[3 * v], m_SourcePoints[3 * v + 1], m_SourcePoints[3 * v + 2]);

      float32 bestSignedSquaredDistance = std::numeric_limits<float32>::max();
      int64 bestTriangleId = -1;

      if(m_TriangleCount > 0)
      {
        // An expanding box cheaply finds a first candidate set.
        std::vector<size_t> candidateIds = FindCandidateTrianglesByExpandingBox(m_RTree, sourcePoint, m_InitialSearchHalfExtent);
        if(candidateIds.empty())
        {
          // Degenerate geometry has no finite bound hit. The exhaustive fallback
          // still produces a result for this vertex.
          candidateIds.resize(m_TriangleCount);
          std::iota(candidateIds.begin(), candidateIds.end(), size_t{0});
        }
        else
        {
          std::ranges::sort(candidateIds);
        }
        EvaluateClosestCandidate(candidateIds, sourcePoint, m_SharedTriangleList, m_TriangleVertices, m_Normals, bestSignedSquaredDistance, bestTriangleId);

        // The first candidate distance bounds the exact radius-refine query.
        // Every closer triangle bound must overlap that query box.
        const float32 bestAbsSquaredDistance = std::abs(bestSignedSquaredDistance);
        if(bestTriangleId >= 0 && bestAbsSquaredDistance > 0.0f)
        {
          // The pad prevents square-root rounding from excluding a bound that
          // touches the exact query boundary.
          const float32 radius = std::sqrt(bestAbsSquaredDistance) * (1.0f + 1.0e-4f);
          std::vector<size_t> refinedCandidateIds = FindTrianglesWithinBox(m_RTree, sourcePoint, radius);
          std::ranges::sort(refinedCandidateIds);

          bestSignedSquaredDistance = std::numeric_limits<float32>::max();
          bestTriangleId = -1;
          EvaluateClosestCandidate(refinedCandidateIds, sourcePoint, m_SharedTriangleList, m_TriangleVertices, m_Normals, bestSignedSquaredDistance, bestTriangleId);
        }
      }

      if(bestTriangleId >= 0)
      {
        m_Distances[v] = bestSignedSquaredDistance;
        m_ClosestTri[v] = bestTriangleId;
      }

      if(m_Distances[v] >= 0.0f)
      {
        m_Distances[v] = std::sqrt(m_Distances[v]);
      }
      else
      {
        m_Distances[v] *= -1.0f;
        m_Distances[v] = std::sqrt(m_Distances[v]);
        m_Distances[v] *= -1.0f;
      }

      if(counter > progIncrement)
      {
        m_ReportProgress(counter);
        counter = 0;
      }
      counter++;
    }
    m_ReportProgress(counter);
  }

private:
  ComputeVertexToTriangleDistances* m_Filter;
  const SharedTriListTType& m_SharedTriangleList;
  const SharedVertexListTType& m_TriangleVertices;
  const SharedVertexListTType& m_SourcePoints;
  Float32AbstractDataStoreType& m_Distances;
  Int64AbstractDataStoreType& m_ClosestTri;
  const Float64AbstractDataStoreType& m_Normals;
  const usize m_TriangleCount;
  const RTreeType m_RTree;
  const float32 m_InitialSearchHalfExtent;
  const std::function<void(usize)>& m_ReportProgress;
};

/**
 * @brief Stores one triangle's axis-aligned bounds.
 * @param triList Provides triangle vertex indexes.
 * @param vertList Provides vertex positions.
 * @param triId Identifies the triangle.
 * @param bounds Receives [xmin, ymin, zmin, xmax, ymax, zmax].
 */
void GetBoundingBoxAtTri(const SharedTriListTType& triList, const SharedVertexListTType& vertList, size_t triId, nonstd::span<float> bounds)
{
  size_t v0Index = triList[triId * 3 + 0] * 3;
  size_t v1Index = triList[triId * 3 + 1] * 3;
  size_t v2Index = triList[triId * 3 + 2] * 3;

  auto xMinMax = std::minmax({vertList[v0Index + 0], vertList[v1Index + 0], vertList[v2Index + 0]});
  auto yMinMax = std::minmax({vertList[v0Index + 1], vertList[v1Index + 1], vertList[v2Index + 1]});
  auto zMinMax = std::minmax({vertList[v0Index + 2], vertList[v1Index + 2], vertList[v2Index + 2]});
  bounds[0] = xMinMax.first;
  bounds[1] = yMinMax.first;
  bounds[2] = zMinMax.first;
  bounds[3] = xMinMax.second;
  bounds[4] = yMinMax.second;
  bounds[5] = zMinMax.second;
}
} // namespace

ComputeVertexToTriangleDistances::ComputeVertexToTriangleDistances(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                                   ComputeVertexToTriangleDistancesInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
, m_Throttle(m_MessageHandler)
{
}

ComputeVertexToTriangleDistances::~ComputeVertexToTriangleDistances() noexcept = default;

const std::atomic_bool& ComputeVertexToTriangleDistances::getCancel()
{
  return m_ShouldCancel;
}

Result<> ComputeVertexToTriangleDistances::operator()()
{
  const auto& vertexGeom = m_DataStructure.getDataRefAs<VertexGeom>(m_InputValues->vertex_data_container);
  const auto& triangleGeom = m_DataStructure.getDataRefAs<TriangleGeom>(m_InputValues->triangle_data_container);
  const auto& queryPoints = vertexGeom.getVerticesRef();
  const auto& targetPoints = triangleGeom.getVerticesRef();
  const auto& faces = triangleGeom.getFacesRef();
  const auto& normals = m_DataStructure.getDataRefAs<Float64ArrayType>(m_InputValues->triangle_normals_array_path);

  // The query matrix owns both outputs. All inputs must be resolved before building the tree or dispatching workers.
  const std::array requiredIds = {queryPoints.getId(), vertexGeom.getVertexAttributeMatrixRef().getId(), targetPoints.getId(), faces.getId(), normals.getId()};
  auto resolved = m_DataStructure.validateResolvedTupleShapes(requiredIds);
  if(resolved.invalid())
  {
    return resolved;
  }
  const usize totalElements = RequireTupleCount(queryPoints.getNumberOfTuples());
  const usize numTris = RequireTupleCount(faces.getNumberOfTuples());
  const auto& sourceVertices = queryPoints.getDataStoreRef();
  const auto& triangles = faces.getDataStoreRef();
  const auto& vertices = targetPoints.getDataStoreRef();

  RTreeType mRTree;
  // The largest bound extent seeds the first candidate box and reduces later
  // expansion attempts.
  std::vector<float> triBoundsArray(numTris * 6, 0.0F);
  float32 initialSearchHalfExtent = 0.0f;
  for(size_t triIndex = 0; triIndex < numTris; triIndex++)
  {
    GetBoundingBoxAtTri(triangles, vertices, triIndex, {triBoundsArray.data() + (6 * triIndex), 6});
    mRTree.Insert(triBoundsArray.data() + (6 * triIndex), triBoundsArray.data() + (6 * triIndex) + 3, triIndex);

    const float32 extentX = triBoundsArray[6 * triIndex + 3] - triBoundsArray[6 * triIndex + 0];
    const float32 extentY = triBoundsArray[6 * triIndex + 4] - triBoundsArray[6 * triIndex + 1];
    const float32 extentZ = triBoundsArray[6 * triIndex + 5] - triBoundsArray[6 * triIndex + 2];
    initialSearchHalfExtent = std::max({initialSearchHalfExtent, extentX, extentY, extentZ});
  }
  if(initialSearchHalfExtent <= 0.0f)
  {
    // A nonzero seed lets the search start for zero-area triangles.
    initialSearchHalfExtent = 1.0f;
  }

  const auto& normalsArray = normals.getDataStoreRef();
  auto& distancesArray = m_DataStructure.getDataAs<Float32ArrayType>(m_InputValues->distances_array_path)->getDataStoreRef();
  distancesArray.fill(std::numeric_limits<float32>::max());
  auto& closestTriangleIdsArray = m_DataStructure.getDataAs<Int64ArrayType>(m_InputValues->closest_triangle_id_array_path)->getDataStoreRef();
  closestTriangleIdsArray.fill(-1); // No closest triangle found.

  const std::function<void(usize)> reportProgress = [this](usize count) { sendThreadSafeProgressMessage(count); };
  m_Throttle.reset(totalElements, "Finding Distances");

  // This remains direct parallel DataStore access. See the worker limitation.
  ParallelDataAlgorithm dataAlg;
  dataAlg.setParallelizationEnabled(true);
  dataAlg.setRange(0, totalElements);
  dataAlg.execute(
      ComputeVertexToTriangleDistancesImpl(this, triangles, vertices, sourceVertices, distancesArray, closestTriangleIdsArray, normalsArray, numTris, mRTree, initialSearchHalfExtent, reportProgress));

  return {};
}

void ComputeVertexToTriangleDistances::sendThreadSafeProgressMessage(usize counter)
{
  std::lock_guard<std::mutex> guard(m_ProgressMessageMutex);
  m_Throttle.incrementPercent(counter);
}
