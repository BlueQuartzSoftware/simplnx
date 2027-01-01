#include "BaseGroup.hpp"

#include <algorithm>

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

using namespace nx::core;

BaseGroup::BaseGroup(DataStructure& dataStructure, std::string name)
: DataObject(dataStructure, std::move(name))
{
}

BaseGroup::BaseGroup(DataStructure& dataStructure, std::string name, IdType importId)
: DataObject(dataStructure, std::move(name), importId)
{
}

BaseGroup::BaseGroup(const BaseGroup& other) = default;

// The DataObject move moves only the base subobject, so other.m_DataMap is still valid, and the body uses only the address of other.
BaseGroup::BaseGroup(BaseGroup&& other) noexcept
: DataObject(std::move(other))
, m_DataMap(std::move(other.m_DataMap)) // NOLINT(bugprone-use-after-move)
{
  auto keys = m_DataMap.getKeys();
  for(auto& key : keys)
  {
    m_DataMap[key]->replaceParent(&other, this);
  }
}

BaseGroup::~BaseGroup() = default;

DataObject::Type BaseGroup::getDataObjectType() const
{
  return Type::BaseGroup;
}

bool BaseGroup::isGroup() const
{
  return true;
}

BaseGroup::GroupType BaseGroup::getGroupType() const
{
  return GroupType::BaseGroup;
}

const DataMap& BaseGroup::getDataMap() const
{
  return m_DataMap;
}

usize BaseGroup::getSize() const
{
  return m_DataMap.getSize();
}

bool BaseGroup::empty() const
{
  return m_DataMap.empty();
}

DataMap& BaseGroup::getDataMap()
{
  return m_DataMap;
}

bool BaseGroup::contains(const std::string& name) const
{
  return m_DataMap.contains(name);
}

bool BaseGroup::contains(const DataObject* obj) const
{
  return m_DataMap.contains(obj);
}

DataObject* BaseGroup::operator[](const std::string& name)
{
  return m_DataMap[name];
}

const DataObject* BaseGroup::operator[](const std::string& name) const
{
  return m_DataMap[name];
}

DataObject& BaseGroup::at(const std::string& name)
{
  return m_DataMap.at(name);
}

const DataObject& BaseGroup::at(const std::string& name) const
{
  return m_DataMap.at(name);
}

bool BaseGroup::canInsert(const DataObject* obj) const
{
  if(obj == nullptr)
  {
    return false;
  }
  if(contains(obj) || contains(obj->getName()))
  {
    return false;
  }
  if(const auto* objGroupPtr = dynamic_cast<const BaseGroup*>(obj); objGroupPtr != nullptr && objGroupPtr->isParentOf(this))
  {
    return false;
  }
  return true;
}

void BaseGroup::setDataStructure(DataStructure* dataStructure)
{
  DataObject::setDataStructure(dataStructure);
  m_DataMap.setDataStructure(dataStructure);
}

BaseGroup::iterator BaseGroup::find(const std::string& name)
{
  return m_DataMap.find(name);
}

BaseGroup::const_iterator BaseGroup::find(const std::string& name) const
{
  return m_DataMap.find(name);
}

bool BaseGroup::isParentOf(const DataObject* dataObj) const
{
  const std::vector<DataPath> origDataPaths = getDataPaths();
  return std::ranges::find_if(origDataPaths, [dataObj](const DataPath& path) { return dataObj->hasParent(path); }) != origDataPaths.end();
}

bool BaseGroup::insert(const std::weak_ptr<DataObject>& obj)
{
  auto ptr = obj.lock();
  if(!canInsert(ptr.get()))
  {
    return false;
  }
  return insertValidated(ptr);
}

bool BaseGroup::insertValidated(const std::shared_ptr<DataObject>& child)
{
  if(m_DataMap.insert(child))
  {
    child->addParent(this);
    return true;
  }
  return false;
}

bool BaseGroup::acceptsChild(const DataObject* object) const
{
  return canInsert(object);
}

bool BaseGroup::remove(DataObject* obj)
{
  if(obj == nullptr)
  {
    return false;
  }
  obj->removeParent(this);
  return m_DataMap.remove(obj->getId());
}

bool BaseGroup::remove(const std::string& name)
{
  for(auto iter = m_DataMap.begin(); iter != m_DataMap.end(); iter++)
  {
    if((*iter).second->getName() == name)
    {
      (*iter).second->removeParent(this);
      m_DataMap.erase(iter);
      return true;
    }
  }
  return false;
}

void BaseGroup::clear()
{
  m_DataMap.clear();
}

BaseGroup::iterator BaseGroup::begin()
{
  return m_DataMap.begin();
}
BaseGroup::iterator BaseGroup::end()
{
  return m_DataMap.end();
}
BaseGroup::const_iterator BaseGroup::begin() const
{
  return m_DataMap.begin();
}
BaseGroup::const_iterator BaseGroup::end() const
{
  return m_DataMap.end();
}

const std::set<BaseGroup::GroupType>& BaseGroup::GetAllGroupTypes()
{
  static const std::set<GroupType> types = {GroupType::DataGroup, GroupType::AttributeMatrix, GroupType::ImageGeom, GroupType::RectGridGeom,    GroupType::VertexGeom,
                                            GroupType::EdgeGeom,  GroupType::TriangleGeom,    GroupType::QuadGeom,  GroupType::TetrahedralGeom, GroupType::HexahedralGeom};
  return types;
}

const std::set<BaseGroup::GroupType>& BaseGroup::GetAllGeometryGroupTypes()
{
  static const std::set<GroupType> types = {GroupType::ImageGeom,    GroupType::RectGridGeom, GroupType::VertexGeom,      GroupType::EdgeGeom,
                                            GroupType::TriangleGeom, GroupType::QuadGeom,     GroupType::TetrahedralGeom, GroupType::HexahedralGeom};
  return types;
}

std::set<std::string> BaseGroup::StringListFromGroupType(const std::set<GroupType>& groupTypes)
{
  static const std::map<GroupType, std::string> kTypeToStringMap = {{GroupType::BaseGroup, "BaseGroup"},
                                                                    {GroupType::DataGroup, "DataGroup"},
                                                                    {GroupType::AttributeMatrix, "AttributeMatrix"},
                                                                    {GroupType::IGeometry, "IGeometry"},
                                                                    {GroupType::IGridGeometry, "IGridGeometry"},
                                                                    {GroupType::RectGridGeom, "RectGridGeom"},
                                                                    {GroupType::ImageGeom, "ImageGeom"},
                                                                    {GroupType::INodeGeometry0D, "INodeGeometry0D"},
                                                                    {GroupType::VertexGeom, "VertexGeom"},
                                                                    {GroupType::INodeGeometry1D, "INodeGeometry1D"},
                                                                    {GroupType::EdgeGeom, "EdgeGeom"},
                                                                    {GroupType::INodeGeometry2D, "INodeGeometry2D"},
                                                                    {GroupType::QuadGeom, "QuadGeom"},
                                                                    {GroupType::TriangleGeom, "TriangleGeom"},
                                                                    {GroupType::INodeGeometry3D, "INodeGeometry3D"},
                                                                    {GroupType::HexahedralGeom, "HexahedralGeom"},
                                                                    {GroupType::TetrahedralGeom, "TetrahedralGeom"},
                                                                    {GroupType::Unknown, "Unknown"}};

  std::set<std::string> stringValues;
  for(auto groupType : groupTypes)
  {
    stringValues.insert(kTypeToStringMap.at(groupType));
  }
  return stringValues;
}

std::vector<std::string> BaseGroup::getChildrenNames()
{
  return m_DataMap.getNames();
}

void BaseGroup::checkUpdatedIdsImpl(const std::unordered_map<DataObject::IdType, DataObject::IdType>& updatedIdsMap)
{
  m_DataMap.updateIds(updatedIdsMap);
}

std::vector<DataObject::IdType> BaseGroup::getChildrenIds()
{
  return m_DataMap.getKeys();
}