#include "IGridGeometry.hpp"

#include "simplnx/Utilities/DataObjectUtilities.hpp"

namespace nx::core
{
IGridGeometry::IGridGeometry(DataStructure& dataStructure, std::string name)
: IGeometry(dataStructure, std::move(name))
{
}

IGridGeometry::IGridGeometry(DataStructure& dataStructure, std::string name, IdType importId)
: IGeometry(dataStructure, std::move(name), importId)
{
}

std::array<bool, 3> IGridGeometry::getActiveAxes() const
{
  const SizeVec3Type dims = getDimensions();
  return {dims[0] > 1, dims[1] > 1, dims[2] > 1};
}

const std::optional<IGridGeometry::IdType>& IGridGeometry::getCellDataId() const
{
  return m_CellDataId;
}

AttributeMatrix* IGridGeometry::getCellData()
{
  if(!m_CellDataId.has_value())
  {
    return nullptr;
  }
  DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    return nullptr;
  }
  return dataStructurePtr->getDataAs<AttributeMatrix>(m_CellDataId);
}

const AttributeMatrix* IGridGeometry::getCellData() const
{
  if(!m_CellDataId.has_value())
  {
    return nullptr;
  }
  const DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    return nullptr;
  }
  return dataStructurePtr->getDataAs<AttributeMatrix>(m_CellDataId);
}

AttributeMatrix& IGridGeometry::getCellDataRef()
{
  if(!m_CellDataId.has_value())
  {
    throw std::runtime_error(
        fmt::format("AttributeMatrix& IGridGeometry::getCellDataRef()::{} threw runtime exception. The geometry with name '{}' does not have a cell attribute matrix assigned.\n  {}:{}", __func__,
                    getName(), __FILE__, __LINE__));
  }
  DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    throw std::runtime_error(fmt::format("AttributeMatrix& IGridGeometry::getCellDataRef()::{} threw runtime exception. The geometry with name '{}' does not have a Data Structure assigned.\n  {}:{}",
                                         __func__, getName(), __FILE__, __LINE__));
  }
  return dataStructurePtr->getDataRefAs<AttributeMatrix>(m_CellDataId.value());
}

const AttributeMatrix& IGridGeometry::getCellDataRef() const
{
  if(!m_CellDataId.has_value())
  {
    throw std::runtime_error(
        fmt::format("AttributeMatrix& IGridGeometry::getCellDataRef()::{} threw runtime exception. The geometry with name '{}' does not have a cell attribute matrix assigned.\n  {}:{}", __func__,
                    getName(), __FILE__, __LINE__));
  }
  const DataStructure* dataStructurePtr = getDataStructure();
  if(nullptr == dataStructurePtr)
  {
    throw std::runtime_error(fmt::format("AttributeMatrix& IGridGeometry::getCellDataRef()::{} threw runtime exception. The geometry with name '{}' does not have a Data Structure assigned.\n  {}:{}",
                                         __func__, getName(), __FILE__, __LINE__));
  }
  return dataStructurePtr->getDataRefAs<AttributeMatrix>(m_CellDataId.value());
}

DataPath IGridGeometry::getCellDataPath() const
{
  return getCellDataRef().getDataPaths().at(0);
}

void IGridGeometry::setCellData(const AttributeMatrix& attributeMatrix)
{
  m_CellDataId = attributeMatrix.getId();
}

void IGridGeometry::setCellData(OptionalIdType id)
{
  m_CellDataId = id;
}

void IGridGeometry::checkUpdatedIdsImpl(const std::unordered_map<DataObject::IdType, DataObject::IdType>& updatedIdsMap)
{
  IGeometry::checkUpdatedIdsImpl(updatedIdsMap);

  std::vector<bool> visited(1, false);

  for(const auto& updatedId : updatedIdsMap)
  {
    m_CellDataId = nx::core::VisitDataStructureId(m_CellDataId, updatedId, visited, 0);
    if(visited[0])
    {
      break;
    }
  }
}

uint32 IGridGeometry::getUnitDimensionality() const
{
  return 3;
}

Result<> IGridGeometry::validate() const
{
  // Validate the next lower dimension geometry
  Result<> result;

  usize numTuples = getNumberOfCells();
  const AttributeMatrix* amPtr = getCellData();
  if(nullptr == amPtr)
  {
    return result;
  }
  usize amNumTuples = amPtr->getNumberOfTuples();

  if(numTuples != amNumTuples)
  {
    return MergeResults(
        result, MakeErrorResult(-4501, fmt::format("Grid Geometry '{}' has {} cells but the cell Attribute Matrix '{}' has {} total tuples.", getName(), numTuples, amPtr->getName(), amNumTuples)));
  }
  return result;
}

void IGridGeometry::copyMembersInto(IGridGeometry& copy, const DataPath& copyPath, CopyMode mode)
{
  IGeometry::copyMembersInto(copy, copyPath);

  copy.m_CellDataId = deepCopyOwnedChild(copyPath, getCellData(), mode);
}

} // namespace nx::core
