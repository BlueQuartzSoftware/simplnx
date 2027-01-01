#include "INodeGeometry1D.hpp"

#include "simplnx/Utilities/DataObjectUtilities.hpp"

namespace nx::core
{
INodeGeometry1D::INodeGeometry1D(DataStructure& dataStructure, std::string name)
: INodeGeometry0D(dataStructure, std::move(name))
{
}

INodeGeometry1D::INodeGeometry1D(DataStructure& dataStructure, std::string name, IdType importId)
: INodeGeometry0D(dataStructure, std::move(name), importId)
{
}

const std::optional<INodeGeometry1D::IdType>& INodeGeometry1D::getEdgeListDataArrayId() const
{
  return m_EdgeDataArrayId;
}

INodeGeometry1D::SharedEdgeListType* INodeGeometry1D::getEdges()
{
  if(!m_EdgeDataArrayId.has_value())
  {
    return nullptr;
  }
  DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    return nullptr;
  }
  return dataStructurePtr->getDataAs<SharedEdgeListType>(m_EdgeDataArrayId);
}

const INodeGeometry1D::SharedEdgeListType* INodeGeometry1D::getEdges() const
{
  if(!m_EdgeDataArrayId.has_value())
  {
    return nullptr;
  }
  const DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    return nullptr;
  }
  return dataStructurePtr->getDataAs<SharedEdgeListType>(m_EdgeDataArrayId);
}

INodeGeometry1D::SharedEdgeListType& INodeGeometry1D::getEdgesRef()
{
  if(!m_EdgeDataArrayId.has_value())
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry1D::{} threw runtime exception. The geometry with name '{}' does not have a shared edge list assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry1D::{} threw runtime exception. The geometry with name '{}' does not have a Data Structure assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  return dataStructurePtr->getDataRefAs<SharedEdgeListType>(m_EdgeDataArrayId.value());
}

const INodeGeometry1D::SharedEdgeListType& INodeGeometry1D::getEdgesRef() const
{
  if(!m_EdgeDataArrayId.has_value())
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry1D::{} threw runtime exception. The geometry with name '{}' does not have a shared edge list assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  const DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry1D::{} threw runtime exception. The geometry with name '{}' does not have a Data Structure assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  return dataStructurePtr->getDataRefAs<SharedEdgeListType>(m_EdgeDataArrayId.value());
}

void INodeGeometry1D::setEdgeList(const SharedEdgeListType& edges)
{
  m_EdgeDataArrayId = edges.getId();
}

std::optional<DataObject::IdType> INodeGeometry1D::getEdgeListId() const
{
  return m_EdgeDataArrayId;
}

void INodeGeometry1D::setEdgeListId(const std::optional<IdType>& edgeList)
{
  m_EdgeDataArrayId = edgeList;
}

Result<> INodeGeometry1D::resizeEdgeList(usize size)
{
  Result<> resizeResult = getEdgesRef().resizeTuples({size});
  if(resizeResult.invalid())
  {
    resizeResult.errors()[0].message = fmt::format("Geometry '{}' failed to resize its edge list to {} tuples: {}", getName(), size, resizeResult.errors()[0].message);
  }
  return resizeResult;
}

usize INodeGeometry1D::getNumberOfCells() const
{
  return getNumberOfEdges();
}

usize INodeGeometry1D::getNumberOfEdges() const
{
  const auto* edgesPtr = getEdges();
  return edgesPtr == nullptr ? 0 : RequireTupleCount(edgesPtr->getNumberOfTuples());
}

void INodeGeometry1D::setEdgePointIds(usize edgeId, nonstd::span<usize> vertexIds)
{
  auto& edges = getEdgesRef();
  const usize offset = edgeId * k_NumEdgeVerts;
  if(offset + k_NumEdgeVerts > edges.getSize())
  {
    return;
  }
  for(usize i = 0; i < k_NumEdgeVerts; i++)
  {
    edges[offset + i] = vertexIds[i];
  }
}

void INodeGeometry1D::getEdgePointIds(usize edgeId, nonstd::span<usize> vertexIds) const
{
  const auto& cells = getEdgesRef();
  const usize offset = edgeId * k_NumEdgeVerts;
  if(offset + k_NumEdgeVerts > cells.getSize())
  {
    return;
  }
  for(usize i = 0; i < k_NumEdgeVerts; i++)
  {
    vertexIds[i] = cells.at(offset + i);
  }
}

void INodeGeometry1D::getEdgeCoordinates(usize edgeId, nonstd::span<FloatVec3Type> coords) const
{
  std::array<usize, k_NumEdgeVerts> verts = {0, 0};
  getEdgePointIds(edgeId, verts);
  coords[0] = getVertexCoordinate(verts[0]);
  coords[1] = getVertexCoordinate(verts[1]);
}

const INodeGeometry1D::ElementDynamicListType* INodeGeometry1D::getElementsContainingVert() const
{
  const DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    return nullptr;
  }
  return dataStructurePtr->getDataAs<ElementDynamicListType>(m_CellContainingVertDataArrayId);
}

void INodeGeometry1D::deleteElementsContainingVert()
{
  getDataStructureRef().removeData(m_CellContainingVertDataArrayId);
  m_CellContainingVertDataArrayId.reset();
}

const INodeGeometry1D::ElementDynamicListType* INodeGeometry1D::getElementNeighbors() const
{
  const DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    return nullptr;
  }
  return dataStructurePtr->getDataAs<ElementDynamicListType>(m_CellNeighborsDataArrayId);
}

void INodeGeometry1D::deleteElementNeighbors()
{
  if(!getDataStructureRef().removeData(m_CellNeighborsDataArrayId))
  {
    throw std::runtime_error(fmt::format("{}({}): Function {}: Unable to remove Element Neighbors", "deleteElementNeighbors()", __FILE__, __LINE__));
  }
  m_CellNeighborsDataArrayId.reset();
}

const Float32ArrayType* INodeGeometry1D::getElementCentroids() const
{
  const DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    return nullptr;
  }
  return dataStructurePtr->getDataAs<Float32ArrayType>(m_CellCentroidsDataArrayId);
}

void INodeGeometry1D::deleteElementCentroids()
{
  getDataStructureRef().removeData(m_CellCentroidsDataArrayId);
  m_CellCentroidsDataArrayId.reset();
}

const std::optional<INodeGeometry1D::IdType>& INodeGeometry1D::getEdgeAttributeMatrixId() const
{
  return m_EdgeAttributeMatrixId;
}

AttributeMatrix* INodeGeometry1D::getEdgeAttributeMatrix()
{
  if(!m_EdgeAttributeMatrixId.has_value())
  {
    return nullptr;
  }
  DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    return nullptr;
  }
  return dataStructurePtr->getDataAs<AttributeMatrix>(m_EdgeAttributeMatrixId);
}

const AttributeMatrix* INodeGeometry1D::getEdgeAttributeMatrix() const
{
  if(!m_EdgeAttributeMatrixId.has_value())
  {
    return nullptr;
  }
  const DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    return nullptr;
  }
  return dataStructurePtr->getDataAs<AttributeMatrix>(m_EdgeAttributeMatrixId);
}

AttributeMatrix& INodeGeometry1D::getEdgeAttributeMatrixRef()
{
  if(!m_EdgeAttributeMatrixId.has_value())
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry1D::{} threw runtime exception. The geometry with name '{}' does not have an edge attribute matrix assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry1D::{} threw runtime exception. The geometry with name '{}' does not have a Data Structure assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  return dataStructurePtr->getDataRefAs<AttributeMatrix>(m_EdgeAttributeMatrixId.value());
}

const AttributeMatrix& INodeGeometry1D::getEdgeAttributeMatrixRef() const
{
  if(!m_EdgeAttributeMatrixId.has_value())
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry1D::{} threw runtime exception. The geometry with name '{}' does not have an edge attribute matrix assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  const DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry1D::{} threw runtime exception. The geometry with name '{}' does not have a Data Structure assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  return dataStructurePtr->getDataRefAs<AttributeMatrix>(m_EdgeAttributeMatrixId.value());
}

DataPath INodeGeometry1D::getEdgeAttributeMatrixDataPath() const
{
  return getEdgeAttributeMatrixRef().getDataPaths().at(0);
}

void INodeGeometry1D::setEdgeAttributeMatrix(const AttributeMatrix& attributeMatrix)
{
  m_EdgeAttributeMatrixId = attributeMatrix.getId();
}

void INodeGeometry1D::setEdgeDataId(const std::optional<IdType>& edgeDataId)
{
  m_EdgeAttributeMatrixId = edgeDataId;
}

std::optional<DataObject::IdType> INodeGeometry1D::getElementContainingVertId() const
{
  return m_CellContainingVertDataArrayId;
}

std::optional<DataObject::IdType> INodeGeometry1D::getElementNeighborsId() const
{
  return m_CellNeighborsDataArrayId;
}

std::optional<DataObject::IdType> INodeGeometry1D::getElementCentroidsId() const
{
  return m_CellCentroidsDataArrayId;
}

void INodeGeometry1D::setElementContainingVertId(const std::optional<IdType>& elementsContainingVertId)
{
  m_CellContainingVertDataArrayId = elementsContainingVertId;
}

void INodeGeometry1D::setElementNeighborsId(const std::optional<IdType>& elementNeighborsId)
{
  m_CellNeighborsDataArrayId = elementNeighborsId;
}

void INodeGeometry1D::setElementCentroidsId(const std::optional<IdType>& centroidsId)
{
  m_CellCentroidsDataArrayId = centroidsId;
}

void INodeGeometry1D::copyMembersInto(INodeGeometry1D& copy, const DataPath& copyPath, CopyMode mode)
{
  INodeGeometry0D::copyMembersInto(copy, copyPath, mode);

  copy.m_EdgeAttributeMatrixId = deepCopyOwnedChild(copyPath, getEdgeAttributeMatrix(), mode);
}

void INodeGeometry1D::checkUpdatedIdsImpl(const std::unordered_map<DataObject::IdType, DataObject::IdType>& updatedIdsMap)
{
  INodeGeometry0D::checkUpdatedIdsImpl(updatedIdsMap);

  std::vector<bool> visited(5, false);

  for(const auto& updatedId : updatedIdsMap)
  {
    m_EdgeAttributeMatrixId = nx::core::VisitDataStructureId(m_EdgeAttributeMatrixId, updatedId, visited, 0);
    m_EdgeDataArrayId = nx::core::VisitDataStructureId(m_EdgeDataArrayId, updatedId, visited, 1);
    m_CellContainingVertDataArrayId = nx::core::VisitDataStructureId(m_CellContainingVertDataArrayId, updatedId, visited, 2);
    m_CellNeighborsDataArrayId = nx::core::VisitDataStructureId(m_CellNeighborsDataArrayId, updatedId, visited, 3);
    m_CellCentroidsDataArrayId = nx::core::VisitDataStructureId(m_CellCentroidsDataArrayId, updatedId, visited, 4);
  }
}

uint32 INodeGeometry1D::getUnitDimensionality() const
{
  return 1;
}

Result<> INodeGeometry1D::validateConnectivity(const MeshIndexArrayType* listPtr, const AttributeMatrix* matrixPtr, usize width, std::string_view element) const
{
  constexpr int32 k_MissingConnectivity = -4512;
  constexpr int32 k_ConnectivityComponents = -4513;
  constexpr int32 k_ElementsWithoutVertices = -4514;
  if(listPtr == nullptr)
  {
    return MakeErrorResult(k_MissingConnectivity, fmt::format("Geometry '{}' needs a {} connectivity list with {} vertex indices per element.", getName(), element, width));
  }
  if(listPtr->getNumberOfComponents() != width)
  {
    return MakeErrorResult(k_ConnectivityComponents, fmt::format("The {} list '{}' of geometry '{}' has {} components. Each {} needs {} vertex indices.", element, listPtr->getName(), getName(),
                                                                 listPtr->getNumberOfComponents(), element, width));
  }

  const auto elements = listPtr->getNumberOfTuples();
  if(!elements.has_value())
  {
    return {};
  }
  const auto* verticesPtr = getVertices();
  if(elements->value != 0 && verticesPtr != nullptr)
  {
    const auto vertices = verticesPtr->getNumberOfTuples();
    if(vertices.has_value() && vertices->value == 0)
    {
      return MakeErrorResult(k_ElementsWithoutVertices,
                             fmt::format("Geometry '{}' has {} entries in its {} list but no vertices. Supply the referenced vertices.", getName(), elements->value, element));
    }
  }
  if(matrixPtr != nullptr)
  {
    const auto rows = matrixPtr->getNumberOfTuples();
    if(rows.has_value() && rows->value != elements->value)
    {
      return MakeErrorResult(
          -4501, fmt::format("Geometry '{}' has {} entries in its {} list but the Attribute Matrix '{}' has {} tuples.", getName(), elements->value, element, matrixPtr->getName(), rows->value));
    }
  }
  return {};
}

Result<> INodeGeometry1D::validate() const
{
  auto result = INodeGeometry0D::validate();
  // Surface and volume meshes need not have a derived edge list.
  const auto* edgesPtr = getEdges();
  if(getGeomType() != Type::Edge && edgesPtr == nullptr)
  {
    return result;
  }
  return MergeResults(std::move(result), validateConnectivity(edgesPtr, getEdgeAttributeMatrix(), getNumberOfVerticesPerEdge(), "edge"));
}

} // namespace nx::core
