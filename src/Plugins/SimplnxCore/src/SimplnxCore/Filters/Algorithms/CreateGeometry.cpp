#include "CreateGeometry.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"

#include <fmt/format.h>

using namespace nx::core;

namespace
{
constexpr uint64 k_ImageGeometry = 0;
constexpr uint64 k_RectGridGeometry = 1;
constexpr uint64 k_VertexGeometry = 2;
constexpr uint64 k_EdgeGeometry = 3;
constexpr uint64 k_TriangleGeometry = 4;
constexpr uint64 k_QuadGeometry = 5;
constexpr uint64 k_TetGeometry = 6;
constexpr uint64 k_HexGeometry = 7;

Result<> CheckGeometryArraysCompatible(const Float32AbstractDataStoreType& vertices, const UInt64AbstractDataStoreType& cells, bool treatWarningsAsErrors, const std::string& cellType)
{
  Result<> warningResults;
  auto numVerticesResult = ResolveTupleCount(vertices.getNumberOfTuples(), "vertices");
  if(numVerticesResult.invalid())
  {
    return ConvertResult(std::move(numVerticesResult));
  }
  const usize numVertices = numVerticesResult.value();
  uint64 idx = 0;
  for(usize i = 0; i < cells.getSize(); i++)
  {
    idx = std::max(cells[i], idx);
  }
  if((idx + 1) > numVertices)
  {
    std::string msg =
        fmt::format("Supplied {} list contains a vertex index larger than the total length of the supplied shared vertex list\nIndex Value: {}\nNumber of Vertices: {}", cellType, idx, numVertices);
    if(treatWarningsAsErrors)
    {
      return MakeErrorResult(-8340, msg);
    }
    warningResults.warnings().push_back(Warning{.code = -9841, .message = msg});
  }
  return warningResults;
}

Result<> CheckGridBoundsResolution(const Float32AbstractDataStoreType& bounds, bool treatWarningsAsErrors, const std::string& boundType)
{
  Result<> warningResults;
  float32 val = bounds[0];
  auto boundsTuplesResult = ResolveTupleCount(bounds.getNumberOfTuples(), "bounds");
  if(boundsTuplesResult.invalid())
  {
    return ConvertResult(std::move(boundsTuplesResult));
  }
  const usize boundsTuples = boundsTuplesResult.value();
  for(usize i = 1; i < boundsTuples; i++)
  {
    if(val > bounds[i])
    {
      std::string msg =
          fmt::format("Supplied {} Bounds array is not strictly increasing; this results in negative resolutions\nIndex {} Value: {}\nIndex {} Value: {}", boundType, (i - 1), val, i, bounds[i]);
      if(treatWarningsAsErrors)
      {
        return MakeErrorResult(-8342, msg);
      }
      warningResults.warnings().push_back(Warning{.code = -8343, .message = msg});
    }
    val = bounds[i];
  }
  return warningResults;
}
} // namespace

// -----------------------------------------------------------------------------
CreateGeometry::CreateGeometry(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, CreateGeometryInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
Result<> CreateGeometry::operator()()
{
  auto geometryPath = m_InputValues->output_geometry_path;
  auto geometryType = m_InputValues->geometry_type_index;
  auto treatWarningsAsErrors = m_InputValues->warnings_as_errors;

  auto* iGeometryPtr = m_DataStructure.getDataAs<IGeometry>(geometryPath);
  const auto lengthUnit = IGeometry::GetLengthUnitFromChoiceIndex(m_InputValues->length_unit_index);
  iGeometryPtr->setUnits(lengthUnit);

  DataPath sharedVertexListArrayPath;
  DataPath sharedFaceListArrayPath;
  DataPath sharedCellListArrayPath;

  if(geometryType == k_VertexGeometry || geometryType == k_EdgeGeometry || geometryType == k_TriangleGeometry || geometryType == k_QuadGeometry || geometryType == k_TetGeometry || geometryType == 7)
  {
    sharedVertexListArrayPath = m_InputValues->vertex_list_path;
  }
  if(geometryType == k_TriangleGeometry)
  {
    sharedFaceListArrayPath = m_InputValues->triangle_list_path;
  }
  if(geometryType == k_QuadGeometry)
  {
    sharedFaceListArrayPath = m_InputValues->quadrilateral_list_path;
  }
  if(geometryType == k_TetGeometry)
  {
    sharedCellListArrayPath = m_InputValues->tetrahedral_list_path;
  }
  if(geometryType == k_HexGeometry)
  {
    sharedCellListArrayPath = m_InputValues->hexahedral_list_path;
  }

  Result<> warningResults;

  // These checks must be done in execute since we are accessing the array values!
  if(geometryType == k_EdgeGeometry)
  {
    auto sharedEdgeListArrayPath = m_InputValues->edge_list_path;
    const DataPath destEdgeListPath = geometryPath.createChildPath(sharedEdgeListArrayPath.getTargetName());
    const auto& edgesList = m_DataStructure.getDataAs<UInt64ArrayType>(destEdgeListPath)->getDataStoreRef();
    const auto& vertexList = m_DataStructure.getDataAs<Float32ArrayType>(geometryPath.createChildPath(sharedVertexListArrayPath.getTargetName()))->getDataStoreRef();
    auto results = CheckGeometryArraysCompatible(vertexList, edgesList, treatWarningsAsErrors, "edge");
    if(results.invalid())
    {
      return results;
    }
    warningResults.warnings().insert(warningResults.warnings().end(), results.warnings().begin(), results.warnings().end());
  }
  if(geometryType == k_TriangleGeometry || geometryType == k_QuadGeometry)
  {
    const DataPath destFaceListPath = geometryPath.createChildPath(sharedFaceListArrayPath.getTargetName());
    const auto& faceList = m_DataStructure.getDataAs<UInt64ArrayType>(destFaceListPath)->getDataStoreRef();
    const auto& vertexList = m_DataStructure.getDataAs<Float32ArrayType>(geometryPath.createChildPath(sharedVertexListArrayPath.getTargetName()))->getDataStoreRef();
    auto results = CheckGeometryArraysCompatible(vertexList, faceList, treatWarningsAsErrors, (geometryType == 4 ? "triangle" : "quadrilateral"));
    if(results.invalid())
    {
      return results;
    }
    warningResults.warnings().insert(warningResults.warnings().end(), results.warnings().begin(), results.warnings().end());
  }
  if(geometryType == k_TetGeometry || geometryType == k_HexGeometry)
  {
    const DataPath destCellListPath = geometryPath.createChildPath(sharedCellListArrayPath.getTargetName());
    const auto& cellList = m_DataStructure.getDataAs<UInt64ArrayType>(destCellListPath)->getDataStoreRef();
    const auto& vertexList = m_DataStructure.getDataAs<Float32ArrayType>(geometryPath.createChildPath(sharedVertexListArrayPath.getTargetName()))->getDataStoreRef();
    auto results = CheckGeometryArraysCompatible(vertexList, cellList, treatWarningsAsErrors, (geometryType == 6 ? "tetrahedral" : "hexahedral"));
    if(results.invalid())
    {
      return results;
    }
    warningResults.warnings().insert(warningResults.warnings().end(), results.warnings().begin(), results.warnings().end());
  }
  if(geometryType == k_RectGridGeometry)
  {
    auto xBoundsArrayPath = m_InputValues->x_bounds_path;
    auto yBoundsArrayPath = m_InputValues->y_bounds_path;
    auto zBoundsArrayPath = m_InputValues->z_bounds_path;
    const auto& srcXBounds = m_DataStructure.getDataAs<Float32ArrayType>(geometryPath.createChildPath(xBoundsArrayPath.getTargetName()))->getDataStoreRef();
    const auto& srcYBounds = m_DataStructure.getDataAs<Float32ArrayType>(geometryPath.createChildPath(yBoundsArrayPath.getTargetName()))->getDataStoreRef();
    const auto& srcZBounds = m_DataStructure.getDataAs<Float32ArrayType>(geometryPath.createChildPath(zBoundsArrayPath.getTargetName()))->getDataStoreRef();
    auto xResults = CheckGridBoundsResolution(srcXBounds, treatWarningsAsErrors, "X");
    auto yResults = CheckGridBoundsResolution(srcYBounds, treatWarningsAsErrors, "Y");
    auto zResults = CheckGridBoundsResolution(srcZBounds, treatWarningsAsErrors, "Z");
    auto results = MergeResults(MergeResults(xResults, yResults), zResults);
    if(results.invalid())
    {
      return results;
    }
    warningResults.warnings().insert(warningResults.warnings().end(), results.warnings().begin(), results.warnings().end());
  }
  return warningResults;
}
