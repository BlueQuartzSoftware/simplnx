#include "RemoveFlaggedTriangles.hpp"

#include <algorithm>

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/DataGroupUtilities.hpp"
#include "simplnx/Utilities/MaskCompareUtilities.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"

using namespace nx::core;

namespace
{
/**
 * @brief The PopulateReducedGeometryTrianglesImpl pulls the vertices associated with a triangle then locates the indices in
 * the new VertexList then assigns that "new" triangle to Reduced Geometry
 */
class PopulateReducedGeometryTrianglesImpl
{
public:
  PopulateReducedGeometryTrianglesImpl(const TriangleGeom& originalTriangle, TriangleGeom& reducedTriangle, const std::vector<usize>& newTrianglesIndex, const std::vector<usize>& newVerticesIndex)
  : m_OriginalTriangle(originalTriangle)
  , m_ReducedTriangle(reducedTriangle)
  , m_NewTrianglesIndex(newTrianglesIndex)
  , m_NewVerticesIndex(newVerticesIndex)
  {
  }
  ~PopulateReducedGeometryTrianglesImpl() = default;

  PopulateReducedGeometryTrianglesImpl(const PopulateReducedGeometryTrianglesImpl&) = default;
  PopulateReducedGeometryTrianglesImpl(PopulateReducedGeometryTrianglesImpl&&) noexcept = default;
  PopulateReducedGeometryTrianglesImpl& operator=(const PopulateReducedGeometryTrianglesImpl&) = delete;
  PopulateReducedGeometryTrianglesImpl& operator=(PopulateReducedGeometryTrianglesImpl&&) noexcept = delete;

  void generate(usize start, usize end) const
  {
    for(usize index = start; index < end; index++)
    {
      // pull old vertices
      usize oldVertexIndices[3] = {0, 0, 0};
      m_OriginalTriangle.getFacePointIds(m_NewTrianglesIndex[index], oldVertexIndices);

      // locate new vertex index for each vertex index
      usize newVertexIndices[3] = {0, 0, 0};
      for(usize vertIndex = 0; vertIndex < 3; vertIndex++)
      {
        const auto& itr = std::ranges::lower_bound(m_NewVerticesIndex, oldVertexIndices[vertIndex]); // find first instance of value as iterator
        usize indexOfTarget = std::distance(m_NewVerticesIndex.cbegin(), itr);
        newVertexIndices[vertIndex] = indexOfTarget;
      }

      // set the triangle in reduced
      m_ReducedTriangle.setFacePointIds(index, newVertexIndices);
    }
  }

  void operator()(const Range& range) const
  {
    generate(range.min(), range.max());
  }

private:
  const TriangleGeom& m_OriginalTriangle;
  TriangleGeom& m_ReducedTriangle;
  const std::vector<usize>& m_NewTrianglesIndex;
  const std::vector<usize>& m_NewVerticesIndex;
};
} // namespace

// -----------------------------------------------------------------------------
RemoveFlaggedTriangles::RemoveFlaggedTriangles(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                               RemoveFlaggedTrianglesInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------
const std::atomic_bool& RemoveFlaggedTriangles::getCancel()
{
  return m_ShouldCancel;
}

// -----------------------------------------------------------------------------
Result<> RemoveFlaggedTriangles::operator()()
{
  // Remove Triangles from reduced according to removeTrianglesIndex
  const auto& originalTriangle = m_DataStructure.getDataRefAs<TriangleGeom>(m_InputValues->triangle_geometry);
  const auto elementArrays = m_InputValues->triangle_data_handling == detail::k_CopyAllTriangleArraysIdx ?
                                 GetAllChildArrayDataPaths(m_DataStructure, m_InputValues->triangle_attribute_matrix_path).value_or(std::vector<DataPath>{}) :
                                 m_InputValues->selected_triangle_data;
  const auto vertexArrays = m_InputValues->vertex_data_handling == detail::k_CopyAllVertexArraysIdx ?
                                GetAllChildArrayDataPaths(m_DataStructure, m_InputValues->vertex_attribute_matrix_path).value_or(std::vector<DataPath>{}) :
                                m_InputValues->selected_vertex_data;
  std::vector<DataObject::IdType> requiredIds = {originalTriangle.getVerticesRef().getId(), originalTriangle.getFacesRef().getId(),
                                                 m_DataStructure.getDataRefAs<IDataArray>(m_InputValues->mask_array_path).getId()};
  for(const auto* pathsPtr : {&elementArrays, &vertexArrays})
  {
    for(const auto& path : *pathsPtr)
    {
      requiredIds.push_back(m_DataStructure.getDataRefAs<IDataArray>(path).getId());
    }
  }
  auto resolved = m_DataStructure.validateResolvedTupleShapes(requiredIds);
  if(resolved.invalid())
  {
    return resolved;
  }

  std::unique_ptr<mask_compare_utilities::MaskCompare> maskCompare;
  try
  {
    maskCompare = mask_compare_utilities::InstantiateMaskCompare(m_DataStructure, m_InputValues->mask_array_path);
  } catch(const std::out_of_range& exception)
  {
    // This really should NOT be happening as the path was verified during preflight BUT we may be calling this from
    // somewhere else that is NOT going through the normal nx::core::IFilter API of Preflight and Execute
    std::string message = fmt::format("Mask Array DataPath does not exist or is not of the correct type (Bool | UInt8) {}", m_InputValues->mask_array_path.toString());
    return MakeErrorResult(-54070, message);
  }
  auto& reducedTriangleGeom = m_DataStructure.getDataRefAs<TriangleGeom>(m_InputValues->reduced_triangle_geometry);

  // Set up allocated masks
  usize size = originalTriangle.getNumberOfFaces();
  std::vector<usize> newTrianglesIndexList;
  newTrianglesIndexList.reserve(size);

  // parse mask Triangles list and load a list of indices for triangles to keep
  for(usize index = 0; index < size; index++)
  {
    if(!maskCompare->isTrue(index))
    {
      newTrianglesIndexList.push_back(index);
    }
  }
  newTrianglesIndexList.shrink_to_fit();

  if(getCancel())
  {
    return {};
  }
  if(newTrianglesIndexList.empty())
  {
    return MakeErrorResult(-67880, "Re-evaluate mask conditions - with current configuration all triangles will be stripped!");
  }

  // flatten a list of the indices of vertices used by the triangles
  std::vector<usize> vertexListIndices; // also used as a pseudo look up table in PopulateReducedGeometryTrianglesImpl
  for(usize& index : newTrianglesIndexList)
  {
    usize vertIDs[3] = {0, 0, 0};
    originalTriangle.getFacePointIds(index, vertIDs);
    vertexListIndices.push_back(vertIDs[0]);
    vertexListIndices.push_back(vertIDs[1]);
    vertexListIndices.push_back(vertIDs[2]);
  }
  if(getCancel())
  {
    return {};
  }

  if(vertexListIndices.empty())
  {
    return MakeErrorResult(-67881, "Re-evaluate mask conditions - with current configuration all vertices will be dumped!");
  }

  // clear duplicate values out of vector
  std::ranges::sort(vertexListIndices); // orders ascending !!!!! Basis for later search !!!!!
  auto dupes = std::ranges::unique(vertexListIndices);
  vertexListIndices.erase(dupes.begin(), dupes.end());

  // define new sizing
  size = vertexListIndices.size();
  Result<> resizeResult = reducedTriangleGeom.resizeVertexList(size);
  if(resizeResult.invalid())
  {
    return resizeResult;
  }
  resizeResult = reducedTriangleGeom.getVertexAttributeMatrix()->resizeTuples({size});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }

  // load reduced Geometry Vertex list according to used vertices
  FloatVec3Type coords = {0.0f, 0.0f, 0.0f};
  for(usize i = 0; i < size; i++)
  {
    coords = originalTriangle.getVertexCoordinate(vertexListIndices[i]);
    reducedTriangleGeom.setVertexCoordinate(i, coords);
  }

  if(getCancel())
  {
    return {};
  }

  // Set up preprocessing conditions (allocation for parallelization)
  size = newTrianglesIndexList.size();
  resizeResult = reducedTriangleGeom.resizeFaceList(size);
  if(resizeResult.invalid())
  {
    return resizeResult;
  }
  resizeResult = reducedTriangleGeom.getFaceAttributeMatrix()->resizeTuples({size});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }

  // parse triangles and reassign indexes to match new vertex list
  ParallelDataAlgorithm dataAlg;
  dataAlg.setRange(0, size);
  dataAlg.execute(PopulateReducedGeometryTrianglesImpl(originalTriangle, reducedTriangleGeom, newTrianglesIndexList, vertexListIndices));

  transfer_geometry_element_data::TransferElementData(m_DataStructure, reducedTriangleGeom.getFaceAttributeMatrixRef(), elementArrays, newTrianglesIndexList, m_ShouldCancel, m_MessageHandler);
  transfer_geometry_element_data::TransferElementData(m_DataStructure, reducedTriangleGeom.getVertexAttributeMatrixRef(), vertexArrays, vertexListIndices, m_ShouldCancel, m_MessageHandler);

  return {};
}
