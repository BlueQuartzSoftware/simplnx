#include "INodeGeometry0D.hpp"

#include "simplnx/Utilities/DataObjectUtilities.hpp"

#include <cmath>

namespace nx::core
{
INodeGeometry0D::INodeGeometry0D(DataStructure& dataStructure, std::string name)
: IGeometry(dataStructure, std::move(name))
{
}

INodeGeometry0D::INodeGeometry0D(DataStructure& dataStructure, std::string name, IdType importId)
: IGeometry(dataStructure, std::move(name), importId)
{
}

const std::optional<INodeGeometry0D::IdType>& INodeGeometry0D::getSharedVertexDataArrayId() const
{
  return m_VertexDataArrayId;
}

INodeGeometry0D::SharedVertexListType* INodeGeometry0D::getVertices()
{
  if(!m_VertexDataArrayId.has_value())
  {
    return nullptr;
  }
  DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    return nullptr;
  }
  return dataStructurePtr->getDataAs<SharedVertexListType>(m_VertexDataArrayId);
}

const INodeGeometry0D::SharedVertexListType* INodeGeometry0D::getVertices() const
{
  if(!m_VertexDataArrayId.has_value())
  {
    return nullptr;
  }
  const DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    return nullptr;
  }
  return dataStructurePtr->getDataAs<SharedVertexListType>(m_VertexDataArrayId);
}

INodeGeometry0D::SharedVertexListType& INodeGeometry0D::getVerticesRef()
{
  if(!m_VertexDataArrayId.has_value())
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry0D::{} threw runtime exception. The geometry with name '{}' does not have a shared vertex list assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry0D::{} threw runtime exception. The geometry with name '{}' does not have a Data Structure assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  return dataStructurePtr->getDataRefAs<SharedVertexListType>(m_VertexDataArrayId.value());
}

const INodeGeometry0D::SharedVertexListType& INodeGeometry0D::getVerticesRef() const
{
  if(!m_VertexDataArrayId.has_value())
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry0D::{} threw runtime exception. The geometry with name '{}' does not have a shared vertex list assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  const DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry0D::{} threw runtime exception. The geometry with name '{}' does not have a Data Structure assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  return dataStructurePtr->getDataRefAs<SharedVertexListType>(m_VertexDataArrayId.value());
}

void INodeGeometry0D::setVertices(const INodeGeometry0D::SharedVertexListType& vertices)
{
  m_VertexDataArrayId = vertices.getId();
}

std::optional<DataObject::IdType> INodeGeometry0D::getVertexListId() const
{
  return m_VertexDataArrayId;
}

void INodeGeometry0D::setVertexListId(const std::optional<IdType>& vertices)
{
  m_VertexDataArrayId = vertices;
}

Result<> INodeGeometry0D::resizeVertexList(usize size)
{
  Result<> resizeResult = getVerticesRef().resizeTuples({size});
  if(resizeResult.invalid())
  {
    resizeResult.errors()[0].message = fmt::format("Geometry '{}' failed to resize its vertex list to {} tuples: {}", getName(), size, resizeResult.errors()[0].message);
  }
  return resizeResult;
}

usize INodeGeometry0D::getNumberOfVertices() const
{
  const auto* verticesPtr = getVertices();
  return verticesPtr == nullptr ? 0 : RequireTupleCount(verticesPtr->getNumberOfTuples());
}

usize INodeGeometry0D::getNumberOfCells() const
{
  return getNumberOfVertices();
}

BoundingBox3DfType INodeGeometry0D::getBoundingBox() const
{
  FloatVec3Type ll = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
  // Upper corner must start at the most-negative float (lowest()), NOT min()
  // (which is the smallest POSITIVE normal ~1.18e-38). Using min() left the max
  // corner wrong for any geometry whose coordinates are <= ~0 on an axis.
  FloatVec3Type ur = {std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};

  const IGeometry::SharedVertexListType& vertexList = getVerticesRef();
  if(vertexList.getDataType() != DataType::float32)
  {
    return {ll, ur}; // will be invalid
  }

  try
  {
    const auto& vertexListStore = vertexList.getDataStoreRef();

    const usize tupleCount = RequireTupleCount(vertexListStore.getNumberOfTuples());
    for(size_t tuple = 0; tuple < tupleCount; tuple++)
    {
      float x = vertexListStore.getComponentValue(tuple, 0);
      ll[0] = (x < ll[0]) ? x : ll[0];
      ur[0] = (x > ur[0]) ? x : ur[0];

      float y = vertexListStore.getComponentValue(tuple, 1);
      ll[1] = (y < ll[1]) ? y : ll[1];
      ur[1] = (y > ur[1]) ? y : ur[1];

      float z = vertexListStore.getComponentValue(tuple, 2);
      ll[2] = (z < ll[2]) ? z : ll[2];
      ur[2] = (z > ur[2]) ? z : ur[2];
    }
  } catch(const std::bad_cast& ex)
  {
    return {ll, ur}; // will be invalid
  }

  return {ll, ur}; // should be valid
}

Result<bool> INodeGeometry0D::isPlane(usize dimensionIndex) const
{
  try
  {
    const IGeometry::SharedVertexListType& vertexList = getVerticesRef();
    const auto& vertexListStore = vertexList.getDataStoreRef();

    const usize count = RequireTupleCount(vertexListStore.getNumberOfTuples());
    if(count == 0)
    {
      return {false};
    }

    const float32 first = vertexListStore.getComponentValue(0, dimensionIndex);
    bool allEqual = true;
    for(usize tuple = 1; tuple < count; ++tuple)
    {
      const float32 value = vertexListStore.getComponentValue(tuple, dimensionIndex);
      allEqual &= value == first || (std::isnan(value) && std::isnan(first));
    }
    return {allEqual};
  } catch(const std::bad_cast& exception)
  {
    return MakeErrorResult<bool>(-3000, fmt::format("Could not determine whether the geometry is a plane because an exception was thrown: {}", exception.what()));
  }
}

Result<bool> INodeGeometry0D::isYZPlane() const
{
  return isPlane(0);
}

Result<bool> INodeGeometry0D::isXYPlane() const
{
  return isPlane(2);
}

Result<bool> INodeGeometry0D::isXZPlane() const
{
  return isPlane(1);
}

void INodeGeometry0D::setVertexCoordinate(usize vertId, const Vec3<float32>& coordinate)
{
  auto& vertices = getVerticesRef();
  const usize offset = vertId * 3;
  for(usize i = 0; i < 3; i++)
  {
    vertices[offset + i] = coordinate[i];
  }
}

Vec3<float32> INodeGeometry0D::getVertexCoordinate(usize vertId) const
{
  const auto& vertices = getVerticesRef();
  const usize offset = vertId * 3;
  Vec3<float32> coordinate;
  for(usize i = 0; i < 3; i++)
  {
    coordinate[i] = vertices.at(offset + i);
  }
  return coordinate;
}

const std::optional<INodeGeometry0D::IdType>& INodeGeometry0D::getVertexAttributeMatrixId() const
{
  return m_VertexAttributeMatrixId;
}

void INodeGeometry0D::setVertexDataId(const OptionalIdType& vertexDataId)
{
  m_VertexAttributeMatrixId = vertexDataId;
}

AttributeMatrix* INodeGeometry0D::getVertexAttributeMatrix()
{
  if(!m_VertexAttributeMatrixId.has_value())
  {
    return nullptr;
  }
  DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    return nullptr;
  }
  return dataStructurePtr->getDataAs<AttributeMatrix>(m_VertexAttributeMatrixId);
}

const AttributeMatrix* INodeGeometry0D::getVertexAttributeMatrix() const
{
  if(!m_VertexAttributeMatrixId.has_value())
  {
    return nullptr;
  }
  const DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    return nullptr;
  }
  return dataStructurePtr->getDataAs<AttributeMatrix>(m_VertexAttributeMatrixId);
}

AttributeMatrix& INodeGeometry0D::getVertexAttributeMatrixRef()
{
  if(!m_VertexAttributeMatrixId.has_value())
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry0D::{} threw runtime exception. The geometry with name '{}' does not have a vertex attribute matrix assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry0D::{} threw runtime exception. The geometry with name '{}' does not have a Data Structure assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  return dataStructurePtr->getDataRefAs<AttributeMatrix>(m_VertexAttributeMatrixId.value());
}

const AttributeMatrix& INodeGeometry0D::getVertexAttributeMatrixRef() const
{
  if(!m_VertexAttributeMatrixId.has_value())
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry0D::{} threw runtime exception. The geometry with name '{}' does not have a vertex attribute matrix assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  const DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    throw std::runtime_error(
        fmt::format("INodeGeometry0D::{} threw runtime exception. The geometry with name '{}' does not have a Data Structure assigned.\n  {}:{}", __func__, getName(), __FILE__, __LINE__));
  }
  return dataStructurePtr->getDataRefAs<AttributeMatrix>(m_VertexAttributeMatrixId.value());
}

DataPath INodeGeometry0D::getVertexAttributeMatrixDataPath() const
{
  return getVertexAttributeMatrixRef().getDataPaths().at(0);
}

void INodeGeometry0D::setVertexAttributeMatrix(const AttributeMatrix& attributeMatrix)
{
  m_VertexAttributeMatrixId = attributeMatrix.getId();
}

void INodeGeometry0D::copyMembersInto(INodeGeometry0D& copy, const DataPath& copyPath, CopyMode mode)
{
  IGeometry::copyMembersInto(copy, copyPath);

  copy.m_VertexAttributeMatrixId = deepCopyOwnedChild(copyPath, getVertexAttributeMatrix(), mode);
  copy.m_VertexDataArrayId = deepCopyOwnedChild(copyPath, getVertices(), mode);
}

void INodeGeometry0D::checkUpdatedIdsImpl(const std::unordered_map<DataObject::IdType, DataObject::IdType>& updatedIdsMap)
{
  IGeometry::checkUpdatedIdsImpl(updatedIdsMap);

  std::vector<bool> visited(2, false);

  for(const auto& updatedId : updatedIdsMap)
  {
    m_VertexDataArrayId = nx::core::VisitDataStructureId(m_VertexDataArrayId, updatedId, visited, 0);
    m_VertexAttributeMatrixId = nx::core::VisitDataStructureId(m_VertexAttributeMatrixId, updatedId, visited, 1);
  }
}

uint32 INodeGeometry0D::getUnitDimensionality() const
{
  return 0;
}

Result<> INodeGeometry0D::validate() const
{
  constexpr int32 k_MissingVertices = -4510;
  constexpr int32 k_VertexComponents = -4511;
  const auto* verticesPtr = getVertices();
  if(verticesPtr == nullptr)
  {
    return MakeErrorResult(k_MissingVertices, fmt::format("Geometry '{}' needs a float32 vertex list. Select a geometry with XYZ coordinates.", getName()));
  }
  if(verticesPtr->getNumberOfComponents() != 3)
  {
    return MakeErrorResult(k_VertexComponents, fmt::format("Vertex list '{}' of geometry '{}' has {} components. Each vertex needs three XYZ coordinates.", verticesPtr->getName(), getName(),
                                                           verticesPtr->getNumberOfComponents()));
  }

  const auto* amPtr = getVertexAttributeMatrix();
  if(amPtr != nullptr)
  {
    const auto vertices = verticesPtr->getNumberOfTuples();
    const auto rows = amPtr->getNumberOfTuples();
    if(vertices.has_value() && rows.has_value() && vertices->value != rows->value)
    {
      return MakeErrorResult(-4500,
                             fmt::format("Vertex Geometry '{}' has {} vertices but the vertex Attribute Matrix '{}' has {} total tuples.", getName(), vertices->value, amPtr->getName(), rows->value));
    }
  }
  return {};
}

} // namespace nx::core
