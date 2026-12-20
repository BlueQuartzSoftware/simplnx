#include "INodeGeometry3D.hpp"

#include "simplnx/Utilities/DataObjectUtilities.hpp"

namespace nx::core
{
INodeGeometry3D::INodeGeometry3D(DataStructure& dataStructure, std::string name)
: INodeGeometry2D(dataStructure, std::move(name))
{
}

INodeGeometry3D::INodeGeometry3D(DataStructure& dataStructure, std::string name, IdType importId)
: INodeGeometry2D(dataStructure, std::move(name), importId)
{
}

const std::optional<INodeGeometry3D::IdType>& INodeGeometry3D::getPolyhedronListId() const
{
  return m_PolyhedronListId;
}

void INodeGeometry3D::setPolyhedronListId(const OptionalIdType& polyListId)
{
  m_PolyhedronListId = polyListId;
}

INodeGeometry3D::SharedFaceListType* INodeGeometry3D::getPolyhedra()
{
  if(!m_PolyhedronListId.has_value())
  {
    return nullptr;
  }
  DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    return nullptr;
  }
  return dataStructurePtr->getDataAs<SharedFaceListType>(m_PolyhedronListId);
}

const INodeGeometry3D::SharedFaceListType* INodeGeometry3D::getPolyhedra() const
{
  if(!m_PolyhedronListId.has_value())
  {
    return nullptr;
  }
  const DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    return nullptr;
  }
  return dataStructurePtr->getDataAs<SharedFaceListType>(m_PolyhedronListId);
}

INodeGeometry3D::SharedFaceListType& INodeGeometry3D::getPolyhedraRef()
{
  if(!m_PolyhedronListId.has_value())
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry1D::{} threw runtime exception. The geometry with name '{}' does not have a shared polyhedra list assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry3D::{} threw runtime exception. The geometry with name '{}' does not have a Data Structure assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  return dataStructurePtr->getDataRefAs<SharedFaceListType>(m_PolyhedronListId.value());
}

const INodeGeometry3D::SharedFaceListType& INodeGeometry3D::getPolyhedraRef() const
{
  if(!m_PolyhedronListId.has_value())
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry1D::{} threw runtime exception. The geometry with name '{}' does not have a shared polyhedra list assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  const DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry3D::{} threw runtime exception. The geometry with name '{}' does not have a Data Structure assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  return dataStructurePtr->getDataRefAs<SharedFaceListType>(m_PolyhedronListId.value());
}

INodeGeometry3D::OptionalIdType INodeGeometry3D::getPolyhedraDataId() const
{
  return m_PolyhedronAttributeMatrixId;
}

void INodeGeometry3D::setPolyhedraList(const SharedFaceListType& polyhedra)
{
  m_PolyhedronListId = polyhedra.getId();
}

Result<> INodeGeometry3D::resizePolyhedraList(usize size)
{
  Result<> resizeResult = getPolyhedraRef().resizeTuples({size});
  if(resizeResult.invalid())
  {
    resizeResult.errors()[0].message = fmt::format("Geometry '{}' failed to resize its polyhedra list to {} tuples: {}", getName(), size, resizeResult.errors()[0].message);
  }
  return resizeResult;
}

usize INodeGeometry3D::getNumberOfPolyhedra() const
{
  const auto* polyhedraPtr = getPolyhedra();
  return polyhedraPtr == nullptr ? 0 : RequireTupleCount(polyhedraPtr->getNumberOfTuples());
}

void INodeGeometry3D::setCellPointIds(usize cellId, nonstd::span<usize> vertexIds)
{
  auto& polyhedra = getPolyhedraRef();
  usize numVerts = getNumberOfVerticesPerCell();
  const usize offset = cellId * numVerts;
  if(offset + numVerts > polyhedra.getSize())
  {
    return;
  }
  for(usize i = 0; i < numVerts; i++)
  {
    polyhedra[cellId * numVerts + i] = vertexIds[i];
  }
}

void INodeGeometry3D::getCellPointIds(usize cellId, nonstd::span<usize> vertexIds) const
{
  const auto& polyhedra = getPolyhedraRef();
  usize numVerts = getNumberOfVerticesPerCell();
  const usize offset = cellId * numVerts;
  if(offset + numVerts > polyhedra.getSize())
  {
    return;
  }
  for(usize i = 0; i < numVerts; i++)
  {
    vertexIds[i] = polyhedra[offset + i];
  }
}

void INodeGeometry3D::getCellCoordinates(usize cellId, nonstd::span<FloatVec3Type> coords) const
{
  usize numVerts = getNumberOfVerticesPerCell();
  std::vector<usize> vertIds(numVerts, 0);
  getCellPointIds(cellId, vertIds);
  for(usize index = 0; index < numVerts; index++)
  {
    coords[index] = getVertexCoordinate(vertIds[index]);
  }
}

void INodeGeometry3D::deleteFaces()
{
  getDataStructureRef().removeData(getFaceListDataArrayId());
  setFaceListId({});
}

const std::optional<INodeGeometry3D::IdType>& INodeGeometry3D::getUnsharedFacesId() const
{
  return m_UnsharedFaceListId;
}

void INodeGeometry3D::setUnsharedFacedId(const OptionalIdType& id)
{
  m_UnsharedFaceListId = id;
}

const INodeGeometry3D::SharedFaceListType* INodeGeometry3D::getUnsharedFaces() const
{
  const DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    return nullptr;
  }
  return dataStructurePtr->getDataAs<SharedFaceListType>(m_UnsharedFaceListId);
}

void INodeGeometry3D::deleteUnsharedFaces()
{
  getDataStructureRef().removeData(m_UnsharedFaceListId);
  m_UnsharedFaceListId.reset();
}

const std::optional<INodeGeometry3D::IdType>& INodeGeometry3D::getPolyhedraAttributeMatrixId() const
{
  return m_PolyhedronAttributeMatrixId;
}

void INodeGeometry3D::setPolyhedraDataId(const OptionalIdType& polyDataId)
{
  m_PolyhedronAttributeMatrixId = polyDataId;
}

AttributeMatrix* INodeGeometry3D::getPolyhedraAttributeMatrix()
{
  if(!m_PolyhedronAttributeMatrixId.has_value())
  {
    return nullptr;
  }
  DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    return nullptr;
  }
  return dataStructurePtr->getDataAs<AttributeMatrix>(m_PolyhedronAttributeMatrixId);
}

const AttributeMatrix* INodeGeometry3D::getPolyhedraAttributeMatrix() const
{
  if(!m_PolyhedronAttributeMatrixId.has_value())
  {
    return nullptr;
  }
  const DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    return nullptr;
  }
  return dataStructurePtr->getDataAs<AttributeMatrix>(m_PolyhedronAttributeMatrixId);
}

AttributeMatrix& INodeGeometry3D::getPolyhedraAttributeMatrixRef()
{
  if(!m_PolyhedronAttributeMatrixId.has_value())
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry1D::{} threw runtime exception. The geometry with name '{}' does not have a polyhedra attribute matrix assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry3D::{} threw runtime exception. The geometry with name '{}' does not have a Data Structure assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  return dataStructurePtr->getDataRefAs<AttributeMatrix>(m_PolyhedronAttributeMatrixId.value());
}

const AttributeMatrix& INodeGeometry3D::getPolyhedraAttributeMatrixRef() const
{
  if(!m_PolyhedronAttributeMatrixId.has_value())
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry1D::{} threw runtime exception. The geometry with name '{}' does not have a polyhedra attribute matrix assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  const DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry3D::{} threw runtime exception. The geometry with name '{}' does not have a Data Structure assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  return dataStructurePtr->getDataRefAs<AttributeMatrix>(m_PolyhedronAttributeMatrixId.value());
}

DataPath INodeGeometry3D::getPolyhedronAttributeMatrixDataPath() const
{
  return getPolyhedraAttributeMatrixRef().getDataPaths().at(0);
}

void INodeGeometry3D::setPolyhedraAttributeMatrix(const AttributeMatrix& attributeMatrix)
{
  m_PolyhedronAttributeMatrixId = attributeMatrix.getId();
}
INodeGeometry3D::SharedQuadListType* INodeGeometry3D::createSharedQuadList(usize numQuads)
{
  auto dataStore = std::make_unique<DataStore<MeshIndexType>>(std::vector<usize>{numQuads}, std::vector<usize>{4}, 0);
  SharedQuadListType* quadsPtr = DataArray<MeshIndexType>::Create(*getDataStructure(), k_SharedFacesListName, std::move(dataStore), getId());
  return quadsPtr;
}

INodeGeometry3D::SharedTriListType* INodeGeometry3D::createSharedTriList(usize numTris)
{
  auto dataStore = std::make_unique<DataStore<MeshIndexType>>(std::vector<usize>{numTris}, std::vector<usize>{3}, 0);
  SharedTriListType* trianglesPtr = DataArray<MeshIndexType>::Create(*getDataStructure(), k_SharedFacesListName, std::move(dataStore), getId());
  return trianglesPtr;
}

void INodeGeometry3D::copyMembersInto(INodeGeometry3D& copy, const DataPath& copyPath, CopyMode mode)
{
  INodeGeometry2D::copyMembersInto(copy, copyPath, mode);

  copy.m_PolyhedronAttributeMatrixId = deepCopyOwnedChild(copyPath, getPolyhedraAttributeMatrix(), mode);
  copy.m_UnsharedFaceListId = adoptCopiedChild<MeshIndexArrayType>(copyPath, k_UnsharedFacesListName);
  // A 3D geometry owns its polyhedra; its faces are derived by findFaces() and adopted under the shared name.
  copy.setFaceListId(adoptCopiedChild<MeshIndexArrayType>(copyPath, INodeGeometry3D::k_SharedFacesListName));
}

void INodeGeometry3D::checkUpdatedIdsImpl(const std::unordered_map<DataObject::IdType, DataObject::IdType>& updatedIdsMap)
{
  INodeGeometry2D::checkUpdatedIdsImpl(updatedIdsMap);
  std::vector<bool> visited(3, false);

  for(const auto& updatedId : updatedIdsMap)
  {
    m_PolyhedronListId = nx::core::VisitDataStructureId(m_PolyhedronListId, updatedId, visited, 0);
    m_PolyhedronAttributeMatrixId = nx::core::VisitDataStructureId(m_PolyhedronAttributeMatrixId, updatedId, visited, 1);
    m_UnsharedFaceListId = nx::core::VisitDataStructureId(m_UnsharedFaceListId, updatedId, visited, 2);
  }
}

uint32 INodeGeometry3D::getUnitDimensionality() const
{
  return 3;
}

Result<> INodeGeometry3D::validate() const
{
  // Validate the next lower dimension geometry
  Result<> result = INodeGeometry2D::validate();

  const AttributeMatrix* amPtr = getPolyhedraAttributeMatrix();
  if(nullptr == amPtr)
  {
    return result;
  }
  const auto matrixCount = amPtr->getNumberOfTuples();
  const auto* listPtr = getPolyhedra();
  if(!matrixCount.has_value() || (listPtr != nullptr && !listPtr->getNumberOfTuples().has_value()))
  {
    return result;
  }
  const usize numTuples = getNumberOfPolyhedra();
  const usize amNumTuples = matrixCount->value;

  if(numTuples != amNumTuples)
  {
    return MergeResults(
        result, MakeErrorResult(-4501, fmt::format("Hex/Tet Geometry '{}' has {} cells but the cell Attribute Matrix '{}' has {} total tuples.", getName(), numTuples, amPtr->getName(), amNumTuples)));
  }
  return result;
}
} // namespace nx::core
