#include "CreateAMScanPaths.hpp"

#include "simplnx/Common/Constants.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/EdgeGeom.hpp"
#include "simplnx/Utilities/ImageRotationUtilities.hpp"

#include <Eigen/Dense>

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <utility>
#include <vector>

using namespace nx::core;

namespace
{
constexpr int32 k_HatchSpacingTooSmall = -86227;
constexpr int32 k_HatchLineLimitExceeded = -86210;
constexpr int32 k_HatchStartOutOfRange = -86249;
constexpr int32 k_HatchPositionOutOfRange = -86250;
constexpr int32 k_NegativeSliceId = -86252;
constexpr int32 k_NegativeRegionId = -86253;
// Each line scans every edge in the region and can add segments to the in-memory slice.
constexpr usize k_MaxHatchLinesPerRegionSlice = 1'000'000;

/**
 * @brief Finds the X intersection of a hatch line and CAD edge.
 * @param p1 Specifies the first hatch endpoint.
 * @param q1 Specifies the second hatch endpoint.
 * @param p2 Specifies the first CAD-edge endpoint.
 * @param q2 Specifies the second CAD-edge endpoint.
 * @param coordX Receives the intersection X coordinate.
 * @return 'c' or 'd' for a CAD endpoint, 'i' for an interior crossing, or 'n' when absent.
 * @pre The hatch segment is horizontal in the XY plane.
 */
char DetermineIntersectCoord(const std::array<float32, 2>& p1, const std::array<float32, 2>& q1, const std::array<float32, 2>& p2, const std::array<float32, 2>& q2, float32& coordX)
{
  float32 x1 = p1[0];
  float32 x2 = q1[0];
  float32 x3 = p2[0];
  float32 x4 = q2[0];
  float32 y1 = p1[1];
  //  float32 y2 = q1[1];
  float32 y3 = p2[1];
  float32 y4 = q2[1];

  if(y3 > y1 && y4 > y1)
  {
    return 'n';
  }
  if(y3 < y1 && y4 < y1)
  {
    return 'n';
  }
  if(y3 == y1 && y4 == y1)
  {
    return 'n';
  }
  if(y3 == y1)
  {
    coordX = x3;
    if(x3 >= x1 && x3 <= x2)
    {
      return 'c';
    }
    return 'n';
  }
  if(y4 == y1)
  {
    coordX = x4;
    if(x4 >= x1 && x4 <= x2)
    {
      return 'd';
    }
    return 'n';
  }
  float32 frac = (y1 - y3) / (y4 - y3);
  coordX = x3 + (frac * (x4 - x3));
  if(coordX >= x1 && coordX <= x2)
  {
    return 'i';
  }
  return 'n';
}

/**
 * @struct LineSegment
 * @brief Stores one generated hatch segment.
 */
struct LineSegment
{
  Eigen::Vector3f start;
  Eigen::Vector3f end;
};

/**
 * @brief Intersects a rotated CAD edge with one horizontal hatch line.
 * @param p1 Specifies the first rotated edge endpoint.
 * @param p2 Specifies the second rotated edge endpoint.
 * @param lineYprime Specifies the rotated hatch-line Y coordinate.
 * @param intersection Receives one intersection point.
 * @return True when the hatch line is in the edge's half-open Y range [minY, maxY).
 */
bool LineSegmentHorizontalIntersect(const Eigen::Vector3f& p1, const Eigen::Vector3f& p2, float lineYprime, Eigen::Vector3f& intersection)
{
  float y1 = p1.y();
  float y2 = p2.y();

  // Count crossings in [minY, maxY): through-vertices count once,
  // tangent minima count twice, tangent maxima and parallel edges count zero.
  if((y1 <= lineYprime && lineYprime < y2) || (y2 <= lineYprime && lineYprime < y1))
  {
    // The segment crosses y' = lineYprime
    float dy = y2 - y1;
    if(lineYprime == y1)
    {
      intersection = p1;
      return true;
    }
    if(lineYprime == y2)
    {
      intersection = p2;
      return true;
    }

    float t = (lineYprime - y1) / dy;
    float x = p1.x() + t * (p2.x() - p1.x());
    intersection = Eigen::Vector3f(x, lineYprime, p1.z());
    return true;
  }
  return false;
}

/**
 * @brief Generates rotated parallel hatch segments for one CAD polygon.
 * @param vertices Provides XYZ vertex values.
 * @param edges Provides paired vertex indexes.
 * @param lineSpacing Specifies spacing between rotated hatch lines.
 * @param angleRadians Specifies hatch rotation in radians.
 * @param inputPath Identifies the input edge geometry for diagnostics.
 * @param shouldCancel Stops the count or hatch generation.
 * @return Hatch segments in the input coordinate system or a hatch position or count error.
 * @pre lineSpacing is positive.
 *
 * The loop pairs sorted crossings by the even-odd rule. Contours must be closed,
 * and adjacent edges must share identical vertex coordinates. Open or unwelded
 * contours can produce incorrect hatches.
 */
Result<std::vector<LineSegment>> FillPolygonWithParallelLines(const std::vector<float>& vertices, const std::vector<usize>& edges, float32 lineSpacing, float32 angleRadians, const DataPath& inputPath,
                                                              const std::atomic_bool& shouldCancel)
{
  float rotAngle = -angleRadians;
  Eigen::Matrix3f kRotationMatrix;
  kRotationMatrix << std::cos(rotAngle), -std::sin(rotAngle), 0.0f, std::sin(rotAngle), std::cos(rotAngle), 0.0f, 0.0f, 0.0f, 1.0f;

  Eigen::Matrix3f kInvRotationMatrix;
  kInvRotationMatrix << std::cos(angleRadians), -std::sin(angleRadians), 0.0f, std::sin(angleRadians), std::cos(angleRadians), 0.0f, 0.0f, 0.0f, 1.0f;

  usize numVerts = vertices.size() / 3;
  usize numEdges = edges.size() / 2;

  // Rotation makes every hatch line horizontal in the temporary frame.
  std::vector<Eigen::Vector3f> rotatedVertices(numVerts);
  for(size_t i = 0; i < numVerts; ++i)
  {
    Eigen::Vector3f pt(vertices[i * 3], vertices[i * 3 + 1], vertices[i * 3 + 2]);
    rotatedVertices[i] = kRotationMatrix * pt; // rotatePoint(vertices[i], rotAngle);
  }

  float minX = std::numeric_limits<float>::infinity();
  float maxX = -std::numeric_limits<float>::infinity();
  float minY = std::numeric_limits<float>::infinity();
  float maxY = -std::numeric_limits<float>::infinity();
  for(auto& v : rotatedVertices)
  {
    minX = std::min(v.x(), minX);
    maxX = std::max(v.x(), maxX);

    minY = std::min(v.y(), minY);
    maxY = std::max(v.y(), maxY);
  }

  // Use float32 grid alignment when it gives a finite start position.
  float32 firstLine = std::floor(minY / lineSpacing) * lineSpacing;
  if(firstLine < minY)
  {
    firstLine += lineSpacing;
  }
  float64 runStartY = std::isfinite(firstLine) ? static_cast<float64>(firstLine) : std::ceil(static_cast<float64>(minY) / lineSpacing) * lineSpacing;
  if(!(runStartY <= static_cast<float64>(maxY)))
  {
    return {std::vector<LineSegment>{}};
  }

  const auto lineLimitError = [&] {
    return MakeErrorResult<std::vector<LineSegment>>(k_HatchLineLimitExceeded, fmt::format("Hatch Spacing {} makes more than {} hatch lines in one region and slice of '{}'. Increase Hatch Spacing.",
                                                                                           lineSpacing, k_MaxHatchLinesPerRegionSlice, inputPath.toString()));
  };
  const float64 estimatedLineCount = std::floor((static_cast<float64>(maxY) - runStartY) / lineSpacing) + 1.0;

  // Count the rounded positions before finding intersections. Rounding can move
  // the actual count to either side of the limit.
  usize numLines = 0;
  auto start = create_am_scan_paths_detail::CheckedHatchY(runStartY, true, inputPath);
  if(start.invalid())
  {
    return ConvertInvalidResult<std::vector<LineSegment>>(std::move(start));
  }
  float32 countY = start.value();
  for(; numLines < k_MaxHatchLinesPerRegionSlice && countY <= maxY; ++numLines)
  {
    if(shouldCancel)
    {
      return {std::vector<LineSegment>{}};
    }
    const float32 next = countY + lineSpacing;
    if(next == countY)
    {
      if(estimatedLineCount > static_cast<float64>(k_MaxHatchLinesPerRegionSlice))
      {
        return lineLimitError();
      }
      return MakeErrorResult<std::vector<LineSegment>>(k_HatchSpacingTooSmall,
                                                       fmt::format("Hatch Spacing {} cannot separate hatch lines at Y={} in '{}'. Increase Hatch Spacing.", lineSpacing, countY, inputPath.toString()));
    }
    countY = next;
  }
  if(countY <= maxY)
  {
    return lineLimitError();
  }

  std::vector<LineSegment> filledSegments;
  usize runStartIndex = 0;
  float64 spacing = 0.0;
  for(usize lineIndex = 0; lineIndex < numLines; ++lineIndex)
  {
    if(shouldCancel)
    {
      return {std::vector<LineSegment>{}};
    }
    // Start a new indexed run when float32 rounding changes the increment.
    // Each run uses the positions of the rounded recurrence.
    auto position = create_am_scan_paths_detail::CheckedHatchY(runStartY + static_cast<float64>(lineIndex - runStartIndex) * spacing, false, inputPath);
    if(position.invalid())
    {
      return ConvertInvalidResult<std::vector<LineSegment>>(std::move(position));
    }
    const float32 lineY = position.value();
    if(lineIndex + 1 < numLines)
    {
      const float64 nextSpacing = static_cast<float64>(lineY + lineSpacing) - lineY;
      if(nextSpacing != spacing)
      {
        runStartIndex = lineIndex;
        runStartY = lineY;
        spacing = nextSpacing;
      }
    }
    std::vector<Eigen::Vector3f> intersections;

    for(size_t edgeIdx = 0; edgeIdx < numEdges; edgeIdx++)
    {
      const Eigen::Vector3f& p1 = rotatedVertices[edges[edgeIdx * 2]];
      const Eigen::Vector3f& p2 = rotatedVertices[edges[edgeIdx * 2 + 1]];
      Eigen::Vector3f inter;
      if(LineSegmentHorizontalIntersect(p1, p2, lineY, inter))
      {
        intersections.push_back({inter});
      }
    }

    std::ranges::sort(intersections, [](const Eigen::Vector3f& a, const Eigen::Vector3f& b) { return create_am_scan_paths_detail::IntersectionXLess(a.x(), b.x()); });

    for(size_t i = 0; i + 1 < intersections.size(); i++)
    {
      const Eigen::Vector3f& startPt = intersections[i];
      const Eigen::Vector3f& endPt = intersections[i + 1];

      if(startPt == endPt)
      {
        if(intersections.size() % 2 == 0)
        {
          i++;
        }
        continue;
      }

      Eigen::Vector3f origStart = kInvRotationMatrix * startPt;
      Eigen::Vector3f origEnd = kInvRotationMatrix * endPt;

      LineSegment seg;
      seg.start = origStart;
      seg.end = origEnd;
      filledSegments.push_back(seg);
      i++;
    }
  }

  return {std::move(filledSegments)};
}

/**
 * @brief Extracts one region-slice submesh with contiguous vertex indexes.
 * @param vertices Provides source XYZ vertex values.
 * @param edges Provides source paired vertex indexes.
 * @param regionSliceEdgeIndices Provides ascending edge indexes for one region and slice.
 * @param outVertices Receives remapped XYZ vertex values.
 * @param outEdges Receives paired remapped vertex indexes.
 *
 * Pre-bucketed indexes avoid scanning the complete CAD edge list for each
 * region-slice pair.
 */
void ExtractRegion(const INodeGeometry0D::SharedVertexListType& vertices, const INodeGeometry1D::SharedEdgeListType& edges, nonstd::span<const usize> regionSliceEdgeIndices,
                   std::vector<float>& outVertices, std::vector<usize>& outEdges)
{
  outVertices.clear();
  outVertices.reserve(750);
  outEdges.clear();
  outEdges.reserve(500);

  std::unordered_map<usize, usize> vertexMap;
  vertexMap.reserve(750);

  for(usize i : regionSliceEdgeIndices)
  {
    usize oldV0 = edges[2 * i];
    usize oldV1 = edges[2 * i + 1];

    usize newV0 = 0;
    auto itV0 = vertexMap.find(oldV0);
    if(itV0 == vertexMap.end())
    {
      newV0 = outVertices.size() / 3;
      outVertices.push_back(vertices[oldV0 * 3]);
      outVertices.push_back(vertices[oldV0 * 3 + 1]);
      outVertices.push_back(vertices[oldV0 * 3 + 2]);
      vertexMap[oldV0] = newV0;
    }
    else
    {
      newV0 = itV0->second;
    }

    usize newV1 = 0;
    auto itV1 = vertexMap.find(oldV1);
    if(itV1 == vertexMap.end())
    {
      newV1 = outVertices.size() / 3;
      outVertices.push_back(vertices[oldV1 * 3]);
      outVertices.push_back(vertices[oldV1 * 3 + 1]);
      outVertices.push_back(vertices[oldV1 * 3 + 2]);

      vertexMap[oldV1] = newV1;
    }
    else
    {
      newV1 = itV1->second;
    }

    outEdges.push_back(newV0);
    outEdges.push_back(newV1);
  }
}

/**
 * @brief Writes one region-slice hatch debug file pair under /tmp.
 * @param regionId Identifies the CAD region.
 * @param sliceId Identifies the CAD slice.
 * @param lineSegments Provides hatch segments to write.
 */
void PrintRegionSliceFiles(int32 regionId, int32 sliceId, const std::vector<LineSegment>& lineSegments)
{
  if(lineSegments.empty())
  {
    fmt::print("NO LINES: Region {}  Slice {}\n", regionId, sliceId);
    return;
  }
  std::string outputVertsFilePath = fmt::format("/tmp/{}_{}_verts.csv", regionId, sliceId);
  std::ofstream vertsFile(outputVertsFilePath, std::ios_base::binary);
  vertsFile << "X,Y,Z\n";

  std::string outputEdgeFilePath = fmt::format("/tmp/{}_{}_edges.csv", regionId, sliceId);
  std::ofstream edgesFile(outputEdgeFilePath, std::ios_base::binary);
  edgesFile << "V0,V1\n";
  usize vertIndex = 0;

  for(const auto& segment : lineSegments)
  {
    vertsFile << fmt::format("{}\n", fmt::join(segment.start, ","));
    vertsFile << fmt::format("{}\n", fmt::join(segment.end, ","));

    edgesFile << vertIndex++ << "," << vertIndex++ << "\n";
  }
}

} // namespace

Result<float32> create_am_scan_paths_detail::CheckedHatchY(float64 position, bool isStart, const DataPath& inputPath)
{
  constexpr float64 k_MaxCoordinate = std::numeric_limits<float32>::max();
  if(!std::isfinite(position) || position < -k_MaxCoordinate || position > k_MaxCoordinate)
  {
    return MakeErrorResult<float32>(
        isStart ? k_HatchStartOutOfRange : k_HatchPositionOutOfRange,
        fmt::format("The {} at Y={} in Slice Data Container '{}' is outside the supported coordinate range. Check the edge coordinates, Hatch Spacing, and Hatch Rotation Angle (Degrees).",
                    isStart ? "first hatch line" : "hatch line position", position, inputPath.toString()));
  }
  return {static_cast<float32>(position)};
}

bool create_am_scan_paths_detail::IntersectionXLess(float32 left, float32 right)
{
  return left < right || (!std::isnan(left) && std::isnan(right));
}

CreateAMScanPaths::CreateAMScanPaths(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, CreateAMScanPathsInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

const std::atomic_bool& CreateAMScanPaths::getCancel()
{
  return m_ShouldCancel;
}

Result<> CreateAMScanPaths::operator()()
{
  auto& cadLayers = m_DataStructure.getDataRefAs<EdgeGeom>(m_InputValues->cad_slice_data_container_name);
  INodeGeometry1D::SharedEdgeListType& outlineEdges = cadLayers.getEdgesRef();
  INodeGeometry0D::SharedVertexListType& outlineVertices = cadLayers.getVerticesRef();
  auto& cadSliceIds = m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->cad_slice_ids_array_path)->getDataStoreRef();
  auto& cadRegionIds = m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->cad_region_ids_array_path)->getDataStoreRef();
  usize numCADLayerEdges = cadLayers.getNumberOfEdges();

  // Slice Ids and Region Ids index the edge buckets below, so a negative value has no bucket.
  int32 maxSliceId = 0;
  int32 maxRegionId = 0;
  for(usize i = 0; i < numCADLayerEdges; i++)
  {
    if(i % 10'000 == 0 && m_ShouldCancel)
    {
      return {};
    }
    const int32 layer = cadSliceIds[i];
    const int32 region = cadRegionIds[i];
    if(layer < 0)
    {
      return MakeErrorResult(k_NegativeSliceId, fmt::format("Slice Ids array '{}' has the negative value {} at edge {}. Every Slice Id must be zero or greater.",
                                                            m_InputValues->cad_slice_ids_array_path.toString(), layer, i));
    }
    if(region < 0)
    {
      return MakeErrorResult(k_NegativeRegionId, fmt::format("Region Ids array '{}' has the negative value {} at edge {}. Every Region Id must be zero or greater.",
                                                             m_InputValues->cad_region_ids_array_path.toString(), region, i));
    }
    maxSliceId = std::max(maxSliceId, layer);
    maxRegionId = std::max(maxRegionId, region);
  }
  // Count in usize: adding 1 to the largest int32 identifier must not overflow.
  const usize numCADLayers = static_cast<usize>(maxSliceId) + 1;
  const usize numCADRegions = static_cast<usize>(maxRegionId) + 1;

  auto& hatchesEdgeGeom = m_DataStructure.getDataRefAs<EdgeGeom>(m_InputValues->hatch_data_container_name);
  Result<> resizeResult = hatchesEdgeGeom.resizeEdgeList(0ULL);
  if(resizeResult.invalid())
  {
    return resizeResult;
  }
  resizeResult = hatchesEdgeGeom.resizeVertexList(0ULL);
  if(resizeResult.invalid())
  {
    return resizeResult;
  }

  AbstractDataStore<INodeGeometry0D::SharedVertexListType::value_type>& hatchVertsDataStore = hatchesEdgeGeom.getVertices()->getDataStoreRef();
  AbstractDataStore<INodeGeometry1D::SharedEdgeListType::value_type>& hatchesDataStore = hatchesEdgeGeom.getEdges()->getDataStoreRef();

  const DataPath hatchAttributeMatrixPath = m_InputValues->hatch_data_container_name.createChildPath(m_InputValues->hatch_attribute_matrix_name);
  auto& hatchSliceIdsDataStore = m_DataStructure.getDataAs<Int32ArrayType>(hatchAttributeMatrixPath.createChildPath(m_InputValues->cad_slice_ids_array_path.getTargetName()))->getDataStoreRef();
  auto& hatchRegionIdsDataStore = m_DataStructure.getDataAs<Int32ArrayType>(hatchAttributeMatrixPath.createChildPath(m_InputValues->region_ids_array_name))->getDataStoreRef();

  // Bucket each CAD edge once by region and slice. Ascending insertion preserves
  // its edge order and prevents each region-slice pair from rescanning all edges.
  std::vector<std::vector<std::vector<usize>>> edgeBucketsByRegionThenSlice(numCADRegions, std::vector<std::vector<usize>>(numCADLayers));
  for(usize i = 0; i < numCADLayerEdges; i++)
  {
    edgeBucketsByRegionThenSlice[cadRegionIds[i]][cadSliceIds[i]].push_back(i);
  }

  using LineSegmentsType = std::vector<LineSegment>;

  // StripeWidth is currently not read by hatch generation.
  for(usize regionId = 0; regionId < numCADRegions; regionId++)
  {
    float angle = 0;

    std::vector<LineSegmentsType> regionHatches(numCADLayers);
    const std::vector<std::vector<usize>>& sliceBucketsForRegion = edgeBucketsByRegionThenSlice[regionId];

    for(usize sliceId = 0; sliceId < numCADLayers; sliceId++)
    {
      std::vector<float> outVertices;
      std::vector<usize> outEdges;

      ExtractRegion(outlineVertices, outlineEdges, sliceBucketsForRegion[sliceId], outVertices, outEdges);

      auto hatches = FillPolygonWithParallelLines(outVertices, outEdges, m_InputValues->hatch_spacing, angle, m_InputValues->cad_slice_data_container_name, m_ShouldCancel);
      if(hatches.invalid())
      {
        return ConvertInvalidResult<void>(std::move(hatches));
      }
      if(m_ShouldCancel)
      {
        return {};
      }
      regionHatches[sliceId] = std::move(hatches.value());

      // printRegionSliceFiles(regionId, sliceId, regionHatches[sliceId]);
      angle = angle + m_InputValues->slice_hatch_rotation_angle;
    }

    auto currentNumVertsResult = ResolveTupleCount(hatchVertsDataStore.getNumberOfTuples(), "hatch vertices");
    if(currentNumVertsResult.invalid())
    {
      return ConvertResult(std::move(currentNumVertsResult));
    }
    usize currentNumVerts = currentNumVertsResult.value();
    auto currentNumEdgesResult = ResolveTupleCount(hatchesDataStore.getNumberOfTuples(), "hatches");
    if(currentNumEdgesResult.invalid())
    {
      return ConvertResult(std::move(currentNumEdgesResult));
    }
    usize currentNumEdges = currentNumEdgesResult.value();
    usize vertStartOffset = currentNumVerts;
    usize edgeStartOffset = currentNumEdges;

    for(const auto& lineSegmentVector : regionHatches)
    {
      currentNumVerts = currentNumVerts + lineSegmentVector.size() * 2;
      currentNumEdges = currentNumEdges + lineSegmentVector.size();
    }
    resizeResult = hatchesEdgeGeom.resizeVertexList(currentNumVerts);
    if(resizeResult.invalid())
    {
      return resizeResult;
    }
    resizeResult = hatchesEdgeGeom.resizeEdgeList(currentNumEdges);
    if(resizeResult.invalid())
    {
      return resizeResult;
    }
    resizeResult = hatchesEdgeGeom.getVertexAttributeMatrix()->resizeTuples({currentNumVerts});
    if(resizeResult.invalid())
    {
      return resizeResult;
    }
    resizeResult = hatchesEdgeGeom.getEdgeAttributeMatrix()->resizeTuples({currentNumEdges});
    if(resizeResult.invalid())
    {
      return resizeResult;
    }

    // Current output writes use per-value store access and can be slow for
    // disk-backed hatch arrays.
    for(usize sliceId = 0; sliceId < regionHatches.size(); ++sliceId)
    {
      for(const auto& lineSegment : regionHatches[sliceId])
      {
        hatchRegionIdsDataStore[edgeStartOffset] = static_cast<int32>(regionId);
        hatchSliceIdsDataStore[edgeStartOffset] = static_cast<int32>(sliceId);

        hatchVertsDataStore[vertStartOffset * 3] = lineSegment.start[0];
        hatchVertsDataStore[vertStartOffset * 3 + 1] = lineSegment.start[1];
        hatchVertsDataStore[vertStartOffset * 3 + 2] = lineSegment.start[2];
        hatchesDataStore[edgeStartOffset * 2] = vertStartOffset;
        vertStartOffset++;

        hatchVertsDataStore[vertStartOffset * 3] = lineSegment.end[0];
        hatchVertsDataStore[vertStartOffset * 3 + 1] = lineSegment.end[1];
        hatchVertsDataStore[vertStartOffset * 3 + 2] = lineSegment.end[2];
        hatchesDataStore[edgeStartOffset * 2 + 1] = vertStartOffset;
        vertStartOffset++;
        edgeStartOffset++;
      }
    }
  }
  return {};
}
