#include "DataStructure.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/BaseGroup.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataObject.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"
#include "simplnx/DataStructure/IArray.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/DataStructure/IO/Generic/IDataStoreFormatResolver.hpp"
#include "simplnx/DataStructure/IO/Generic/InMemoryFormatResolver.hpp"
#include "simplnx/DataStructure/LinkedPath.hpp"
#include "simplnx/DataStructure/Messaging/DataAddedMessage.hpp"
#include "simplnx/DataStructure/Messaging/DataRemovedMessage.hpp"
#include "simplnx/DataStructure/Messaging/DataReparentedMessage.hpp"
#include "simplnx/DataStructure/Observers/AbstractDataStructureObserver.hpp"
#include "simplnx/Utilities/ArrayCreationUtilities.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"

#include <fmt/format.h>
#include <nonstd/expected.hpp>

#include <algorithm>
#include <exception>
#include <filesystem>
#include <limits>
#include <memory>
#include <new>
#include <numeric>
#include <optional>
#include <ranges>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace
{
/**
 * @brief Returns the lazy process-wide storage-format resolver.
 * @return Mutable reference to the default resolver pointer.
 *
 * In-memory storage keeps DataStructure usable before application startup sets
 * the resolver.
 */
std::shared_ptr<const nx::core::IDataStoreFormatResolver>& DefaultFormatResolverRef()
{
  static std::shared_ptr<const nx::core::IDataStoreFormatResolver> sDefault = std::make_shared<nx::core::InMemoryFormatResolver>();
  return sDefault;
}
} // namespace
namespace nx::core
{
/**
 * @struct ImportPublicationTestState
 * @brief Keeps action-local faults and failed-transaction owners in DataStructure.
 */
struct DataStructure::ImportPublicationTestState
{
  ImportPublicationTestState() = default;
  ~ImportPublicationTestState() noexcept = default;
  ImportPublicationTestState(const ImportPublicationTestState&) = delete;
  ImportPublicationTestState(ImportPublicationTestState&&) = delete;
  ImportPublicationTestState& operator=(const ImportPublicationTestState&) = delete;
  ImportPublicationTestState& operator=(ImportPublicationTestState&&) = delete;

#if defined(SIMPLNX_BUILD_TESTS) && SIMPLNX_BUILD_TESTS
  ImportPublicationTestControl::Fault fault = ImportPublicationTestControl::Fault::None;
  bool consumed = false;
  bool refuse_cleanup = false;
  bool cleanup_consumed = false;
  std::shared_ptr<DataObject> retained_owner;
  std::vector<ImportPublicationRecord> retained_records;
  DataStructure* destination = nullptr;
  DataObject::IdType saved_next_id = 0;
  DataObject::IdType reserved_next_id = 0;
#endif
};

DataStructure::DataStructure()
: m_IsValid(true)
{
}

DataStructure::DataStructure(const DataStructure& other)
: m_DataObjects(other.m_DataObjects)
, m_RootGroup(other.m_RootGroup)
, m_IsValid(other.m_IsValid)
, m_NextId(other.m_NextId)
, m_FormatResolver(other.m_FormatResolver)
{
  // Keep copied objects alive while the root map rebinds their DataStructure.
  std::map<DataObject::IdType, std::shared_ptr<DataObject>> sharedData;
  for(const auto& [identifier, dataWkPtr] : other.m_DataObjects)
  {
    auto dataPtr = dataWkPtr.lock();
    if(dataPtr != nullptr)
    {
      auto copy = std::shared_ptr<DataObject>(dataPtr->shallowCopy());
      sharedData[identifier] = copy;
      m_DataObjects[identifier] = copy;
    }
  }
  m_RootGroup.setDataStructure(this);
}

DataStructure::DataStructure(DataStructure&& other) noexcept
: m_DataObjects(std::move(other.m_DataObjects))
, m_RootGroup(std::move(other.m_RootGroup))
, m_IsValid(other.m_IsValid)
, m_NextId(other.m_NextId)
, m_FormatResolver(std::move(other.m_FormatResolver))
{
  m_RootGroup.setDataStructure(this);
}

DataStructure::~DataStructure()
{
  m_IsValid = false;
  for(auto& [identifier, weakDataPtr] : m_DataObjects)
  {
    if(auto sharedDataPtr = weakDataPtr.lock())
    {
      if(sharedDataPtr->getDataStructure() == this)
      {
        sharedDataPtr->setDataStructure(nullptr);
      }
    }
  }
}

void DataStructure::setFormatResolver(std::shared_ptr<const IDataStoreFormatResolver> resolver)
{
  m_FormatResolver = std::move(resolver);
}

const IDataStoreFormatResolver& DataStructure::formatResolver() const
{
  if(m_FormatResolver != nullptr)
  {
    return *m_FormatResolver;
  }
  return *DefaultFormatResolverRef();
}

std::shared_ptr<const IDataStoreFormatResolver> DataStructure::GetDefaultFormatResolver()
{
  return DefaultFormatResolverRef();
}

void DataStructure::SetDefaultFormatResolver(std::shared_ptr<const IDataStoreFormatResolver> resolver)
{
  if(resolver != nullptr)
  {
    DefaultFormatResolverRef() = std::move(resolver);
  }
}

DataObject::IdType DataStructure::generateId()
{
  return m_NextId++;
}

void DataStructure::setNextId(DataObject::IdType nextDataId)
{
  m_NextId = nextDataId;
}

size_t DataStructure::getSize() const
{
  return m_DataObjects.size();
}

void DataStructure::clear()
{
  auto topDataIds = m_RootGroup.getKeys();
  for(auto dataId : topDataIds)
  {
    removeData(dataId);
  }
  m_DataObjects.clear();
}

std::optional<DataObject::IdType> DataStructure::getId(const DataPath& path) const
{
  if(path.empty())
  {
    return {0};
  }
  const DataObject* dataObjectPtr = getData(path);
  if(nullptr == dataObjectPtr)
  {
    return std::nullopt;
  }
  return dataObjectPtr->getId();
}

LinkedPath DataStructure::getLinkedPath(const DataPath& path) const
{
  try
  {
    std::vector<DataObject::IdType> pathIds;
    const DataObject* dataPtr = m_RootGroup[path[0]];
    const BaseGroup* parentPtr = dynamic_cast<const BaseGroup*>(dataPtr);
    pathIds.push_back(dataPtr->getId());

    for(usize i = 1; i < path.getLength(); i++)
    {
      const std::string& name = path[i];
      dataPtr = (*parentPtr)[name];
      pathIds.push_back(dataPtr->getId());

      parentPtr = dynamic_cast<const BaseGroup*>(dataPtr);
    }

    return {this, pathIds};
  } catch(const std::exception& e)
  {
    return {};
  }
}

bool DataStructure::containsData(DataObject::IdType identifier) const
{
  return getData(identifier) != nullptr;
}

bool DataStructure::containsData(const DataPath& path) const
{
  return getData(path) != nullptr;
}

Result<LinkedPath> DataStructure::makePath(const DataPath& path)
{
  std::vector<DataObject::IdType> createdIds;

  try
  {
    std::vector<DataObject::IdType> pathIds;
    std::string name = path[0];
    const DataObject* dataPtr = m_RootGroup[name];
    if(dataPtr == nullptr)
    {
      dataPtr = nx::core::DataGroup::Create(*this, name);
      createdIds.push_back(dataPtr->getId());
    }
    const BaseGroup* parentPtr = dynamic_cast<const BaseGroup*>(dataPtr);
    pathIds.push_back(dataPtr->getId());

    for(usize i = 1; i < path.getLength(); i++)
    {
      if(parentPtr == nullptr)
      {
        return nx::core::MakeErrorResult<LinkedPath>(-3, fmt::format("Target parent object '{}' in path '{}' is not derived from BaseGroup.", name, path.toString()));
      }

      name = path[i];
      dataPtr = (*parentPtr)[name];
      if(dataPtr == nullptr)
      {
        dataPtr = DataGroup::Create(*this, name, pathIds.back());
        if(dataPtr == nullptr)
        {
          return nx::core::MakeErrorResult<LinkedPath>(-10004,
                                                       fmt::format("Cannot create DataGroup '{}' in path '{}': parent '{}' does not accept a DataGroup.", name, path.toString(), parentPtr->getName()));
        }
        createdIds.push_back(dataPtr->getId());
      }
      pathIds.push_back(dataPtr->getId());

      parentPtr = dynamic_cast<const BaseGroup*>(dataPtr);
    }

    return {LinkedPath(this, pathIds)};
  } catch(const std::exception& e)
  {
    for(const auto& id : createdIds)
    {
      removeData(id);
    }

    return nx::core::MakeErrorResult<LinkedPath>(-2, fmt::format("Exception thrown when attempting to create a path '{}' in the DataStructure: '{}'", path.toString(), e.what()));
  }
}

std::vector<DataPath> DataStructure::getDataPathsForId(DataObject::IdType identifier) const
{
  const auto* dataObjectPtr = getData(identifier);
  if(dataObjectPtr == nullptr)
  {
    return {};
  }
  return dataObjectPtr->getDataPaths();
}

std::vector<DataPath> DataStructure::getAllDataPaths() const
{
  std::vector<DataPath> dataPaths;
  for(const auto& [identifier, weakPtr] : m_DataObjects)
  {
    auto sharedPtr = weakPtr.lock();
    if(sharedPtr == nullptr)
    {
      continue;
    }

    auto localPaths = sharedPtr->getDataPaths();
    dataPaths.insert(dataPaths.end(), localPaths.begin(), localPaths.end());
  }
  return dataPaths;
}

std::vector<DataObject::IdType> DataStructure::getAllDataObjectIds() const
{
  std::vector<DataObject::IdType> dataIds;
  dataIds.reserve(m_DataObjects.size());
  for(const auto& [identifier, weakPtr] : m_DataObjects)
  {
    dataIds.push_back(identifier);
  }
  return dataIds;
}

DataObject* DataStructure::getData(DataObject::IdType identifier)
{
  auto iter = m_DataObjects.find(identifier);
  if(m_DataObjects.end() == iter)
  {
    return nullptr;
  }
  return iter->second.lock().get();
}

DataObject* DataStructure::getData(const std::optional<DataObject::IdType>& identifier)
{
  if(!identifier)
  {
    return nullptr;
  }

  auto iter = m_DataObjects.find(identifier.value());
  if(m_DataObjects.end() == iter)
  {
    return nullptr;
  }
  return iter->second.lock().get();
}

DataObject* DataStructure::getData(const DataPath& path)
{
  if(path.empty())
  {
    return nullptr;
  }
  DataObject* targetObjectPtr = m_RootGroup[path[0]];
  for(usize index = 1; index < path.getLength(); index++)
  {
    if(targetObjectPtr == nullptr)
    {
      return nullptr;
    }
    if(!targetObjectPtr->isGroup())
    {
      return nullptr;
    }
    auto* groupObjectPtr = dynamic_cast<BaseGroup*>(targetObjectPtr);
    DataObject* childObjectPtr = (*groupObjectPtr)[path[index]];
    if(childObjectPtr == nullptr)
    {
      return nullptr;
    }
    targetObjectPtr = childObjectPtr;
  }

  return targetObjectPtr;
}

DataObject& DataStructure::getDataRef(const DataPath& path)
{
  DataObject* objectPtr = getData(path);
  if(objectPtr == nullptr)
  {
    throw std::out_of_range(fmt::format("DataStructure::getDataRef(): Input Path '{}' does not exist", path.toString()));
  }
  return *objectPtr;
}

DataObject& DataStructure::getDataRef(DataObject::IdType identifier)
{
  DataObject* objectPtr = getData(identifier);
  if(objectPtr == nullptr)
  {
    throw std::out_of_range(fmt::format("DataStructure::getDataRef(): Id '{}' does not exist", identifier));
  }
  return *objectPtr;
}

DataObject* DataStructure::getData(const LinkedPath& path)
{
  return getData(path.getId());
}

const DataObject* DataStructure::getData(DataObject::IdType identifier) const
{
  auto iter = m_DataObjects.find(identifier);
  if(m_DataObjects.end() == iter)
  {
    return nullptr;
  }
  return iter->second.lock().get();
}

const DataObject* DataStructure::getData(const std::optional<DataObject::IdType>& identifier) const
{
  if(!identifier)
  {
    return nullptr;
  }

  auto iter = m_DataObjects.find(identifier.value());
  if(m_DataObjects.end() == iter)
  {
    return nullptr;
  }
  return iter->second.lock().get();
}

const DataObject* DataStructure::getData(const DataPath& path) const
{
  if(path.empty())
  {
    return nullptr;
  }
  const DataObject* targetObjectPtr = m_RootGroup[path[0]];
  for(usize index = 1; index < path.getLength(); index++)
  {
    if(targetObjectPtr == nullptr)
    {
      return nullptr;
    }
    if(!targetObjectPtr->isGroup())
    {
      return nullptr;
    }
    const auto* groupObjectPtr = dynamic_cast<const BaseGroup*>(targetObjectPtr);
    const DataObject* childObjectPtr = (*groupObjectPtr)[path[index]];
    if(childObjectPtr == nullptr)
    {
      return nullptr;
    }
    targetObjectPtr = childObjectPtr;
  }

  return targetObjectPtr;
}

const DataObject& DataStructure::getDataRef(const DataPath& path) const
{
  const DataObject* objectPtr = getData(path);
  if(objectPtr == nullptr)
  {
    throw std::out_of_range(fmt::format("DataStructure::getDataRef(): Input Path '{}' does not exist", path.toString()));
  }
  return *objectPtr;
}

const DataObject& DataStructure::getDataRef(DataObject::IdType identifier) const
{
  const DataObject* objectPtr = getData(identifier);
  if(objectPtr == nullptr)
  {
    throw std::out_of_range(fmt::format("DataStructure::getDataRef(): Id '{}' does not exist", identifier));
  }
  return *objectPtr;
}

// NOLINTNEXTLINE(readability-convert-member-functions-to-static) Kept a member so that every getData overload is called on a DataStructure.
const DataObject* DataStructure::getData(const LinkedPath& path) const
{
  return path.getData();
}

std::shared_ptr<DataObject> DataStructure::getSharedData(DataObject::IdType id)
{
  if(m_DataObjects.find(id) == m_DataObjects.end())
  {
    return nullptr;
  }
  return m_DataObjects.at(id).lock();
}

std::shared_ptr<const DataObject> DataStructure::getSharedData(DataObject::IdType id) const
{
  if(m_DataObjects.find(id) == m_DataObjects.end())
  {
    return nullptr;
  }
  return m_DataObjects.at(id).lock();
}

std::shared_ptr<DataObject> DataStructure::getSharedData(const DataPath& path)
{
  auto* dataObjectPtr = getData(path);
  if(dataObjectPtr == nullptr)
  {
    return nullptr;
  }
  return m_DataObjects.at(dataObjectPtr->getId()).lock();
}

std::shared_ptr<const DataObject> DataStructure::getSharedData(const DataPath& path) const
{
  const auto* dataObjectPtr = getData(path);
  if(dataObjectPtr == nullptr)
  {
    return nullptr;
  }
  return m_DataObjects.at(dataObjectPtr->getId()).lock();
}

bool DataStructure::removeData(DataObject::IdType identifier)
{
  DataObject* dataPtr = getData(identifier);
  return removeData(dataPtr);
}

void DataStructure::setData(DataObject::IdType identifier, const std::shared_ptr<DataObject>& dataObject)
{
  if(dataObject == nullptr)
  {
    removeData(identifier);
    return;
  }

  m_DataObjects[identifier] = dataObject;
}

bool DataStructure::removeData(const std::optional<DataObject::IdType>& identifier)
{
  if(!identifier)
  {
    return false;
  }

  return removeData(identifier.value());
}

bool DataStructure::removeData(const DataPath& path)
{
  DataObject* dataPtr = getData(path);
  return removeData(dataPtr);
}

bool DataStructure::removeData(DataObject* data)
{
  if(data == nullptr)
  {
    return false;
  }

  auto pathsToData = data->getDataPaths();
  auto parentIds = data->getParentIds();
  if(parentIds.empty())
  {
    return removeTopLevel(data);
  }
  for(DataObject::IdType parentId : parentIds)
  {
    auto* parentPtr = getDataAs<BaseGroup>(parentId);
    if(!parentPtr->remove(data))
    {
      return false;
    }
  }

  return true;
}

void DataStructure::dataDeleted(DataObject::IdType identifier, const std::string& name)
{
  if(!m_IsValid)
  {
    return;
  }

  auto msg = std::make_shared<DataRemovedMessage>(this, identifier, name);
  notify(msg);
}

std::vector<DataObject*> DataStructure::getTopLevelData() const
{
  std::vector<DataObject*> topLevel(m_RootGroup.getSize(), nullptr);
  usize index = 0;
  for(const auto& iter : m_RootGroup)
  {
    auto obj = iter.second;
    topLevel[index++] = (obj.get());
  }
  return topLevel;
}

const DataMap& DataStructure::getDataMap() const
{
  return m_RootGroup;
}

DataMap& DataStructure::getRootGroup()
{
  return m_RootGroup;
}

bool DataStructure::insertTopLevel(const std::shared_ptr<DataObject>& obj)
{
  if(obj == nullptr)
  {
    return false;
  }

  if(m_RootGroup.contains(obj.get()) || m_RootGroup.contains(obj->getName()))
  {
    return false;
  }

  return m_RootGroup.insert(obj);
}

bool DataStructure::removeTopLevel(DataObject* data)
{
  std::string name = data->getName();
  if(!m_RootGroup.remove(data))
  {
    return false;
  }

  DataPath path({name});
  std::vector<DataPath> paths({path});
  return true;
}

bool DataStructure::finishAddingObject(const std::shared_ptr<DataObject>& dataObject, const std::optional<DataObject::IdType>& parent)
{
  if(parent.has_value() && containsData(*parent))
  {
    auto* parentContainerPtr = dynamic_cast<BaseGroup*>(getData(*parent));
    if(parentContainerPtr == nullptr)
    {
      return false;
    }
    if(!parentContainerPtr->insert(dataObject))
    {
      return false;
    }
  }
  else if(!insertTopLevel(dataObject))
  {
    return false;
  }

  trackDataObject(dataObject);
  auto msg = std::make_shared<DataAddedMessage>(this, dataObject->getId());
  notify(msg);
  return true;
}

DataStructure::iterator DataStructure::begin()
{
  return m_RootGroup.begin();
}

DataStructure::iterator DataStructure::end()
{
  return m_RootGroup.end();
}

DataStructure::const_iterator DataStructure::begin() const
{
  return m_RootGroup.begin();
}

DataStructure::const_iterator DataStructure::end() const
{
  return m_RootGroup.end();
}

bool DataStructure::insert(const std::shared_ptr<DataObject>& dataObject, const DataPath& dataPath)
{
  if(dataObject == nullptr)
  {
    return false;
  }

  if(dataObject.get() == getData(dataObject->getId()))
  {
    return false;
  }

  if(getData(dataObject->getId()) != nullptr)
  {
    dataObject->setId(generateId());
  }

  // A new insertion starts with one requested placement and no inherited parents.
  dataObject->clearParents();

  if(dataPath.empty())
  {
    return insertIntoRoot(dataObject);
  }

  auto* parentGroupPtr = getDataAs<BaseGroup>(dataPath);
  return insertIntoParent(dataObject, parentGroupPtr);
}

DataStructure::ImportPublicationCheckpoint::ImportPublicationCheckpoint(const DataStructure& destination) noexcept
: m_Destination(&destination)
, m_NextId(destination.m_NextId)
{
}

bool DataStructure::ImportPublicationCheckpoint::belongsTo(const DataStructure& destination) const noexcept
{
  return m_Destination == &destination;
}

DataObject::IdType DataStructure::ImportPublicationCheckpoint::nextId() const noexcept
{
  return m_NextId;
}

DataObject::IdType DataStructure::getLiveObjectCount() const
{
  DataObject::IdType count = 0;
  for(const auto& entry : m_DataObjects)
  {
    if(!entry.second.expired())
    {
      ++count;
    }
  }
  return count;
}

std::set<DataObject::IdType> DataStructure::getOccupiedObjectIds() const
{
  std::set<DataObject::IdType> occupiedIds;
  for(const auto& entry : m_DataObjects)
  {
    occupiedIds.insert(entry.first);
  }
  // Registry enumeration omits hierarchy-only placements. Inspect actual maps before copying the destination.
  std::vector<const DataMap*> pendingMaps{&getDataMap()};
  std::unordered_set<const DataObject*> visitedObjects;
  while(!pendingMaps.empty())
  {
    const auto* mapPtr = pendingMaps.back();
    pendingMaps.pop_back();
    for(const auto& [id, owner] : *mapPtr)
    {
      occupiedIds.insert(id);
      if(owner == nullptr)
      {
        continue;
      }
      occupiedIds.insert(owner->getId());
      if(visitedObjects.insert(owner.get()).second)
      {
        if(const auto* groupPtr = dynamic_cast<const BaseGroup*>(owner.get()); groupPtr != nullptr)
        {
          pendingMaps.push_back(&groupPtr->getDataMap());
        }
      }
    }
  }

  return occupiedIds;
}

Result<> DataStructure::prepareImportPublicationRecords(DataStructure& prepared, const std::vector<DataPath>& paths, const fs::path& sourceFile, std::vector<ImportPublicationRecord>& records,
                                                        DataObject::IdType& reservedNextId)
{
  constexpr auto k_MaximumId = std::numeric_limits<DataObject::IdType>::max();
  records.reserve(paths.size());
  std::map<DataPath, std::shared_ptr<BaseGroup>> publicationGroups;
  std::set<DataPath> selectedPaths;
  std::unordered_map<const BaseGroup*, std::set<std::string>> selectedPlacements;
  std::optional<std::set<DataObject::IdType>> occupiedIds;
  for(const auto& path : paths)
  {
    const auto object = prepared.getSharedData(path);
    if(object == nullptr)
    {
      // Recovery may remove an invalid leaf with a warning. Preserve that partial-recovery contract.
      continue;
    }
    if(containsData(path))
    {
      return MakeErrorResult(-6203, fmt::format("Cannot publish '{}' from '{}': the destination path already exists. Rename it or exclude this path.", path.toString(), sourceFile.string()));
    }
    if(!selectedPaths.insert(path).second)
    {
      return MakeErrorResult(-6203, fmt::format("Cannot publish '{}' from '{}': the same path is selected more than once.", path.toString(), sourceFile.string()));
    }
    if(!occupiedIds.has_value())
    {
      occupiedIds = getOccupiedObjectIds();
    }
    ImportPublicationRecord record;
    record.owner = MakeImportPublicationCopy(*object);
    record.id = object->getId();
    record.path = path;
    if(record.owner == nullptr || record.id == 0 || record.id == k_MaximumId || !occupiedIds->insert(record.id).second)
    {
      return MakeErrorResult(-6213, fmt::format("Cannot publish '{}' from '{}': identifier {} or its prepared owner is invalid.", path.toString(), sourceFile.string(), record.id));
    }
    const auto parentPath = path.getParent();
    if(!parentPath.empty())
    {
      auto parent = publicationGroups.find(parentPath);
      record.parent = parent == publicationGroups.end() ? std::dynamic_pointer_cast<BaseGroup>(getSharedData(parentPath)) : parent->second;
      if(record.parent == nullptr)
      {
        return MakeErrorResult(-6202, fmt::format("Cannot publish '{}': destination parent '{}' is unavailable.", path.toString(), parentPath.toString()));
      }
      record.parent_id = record.parent->getId();
    }
    // Distinct paths through parent aliases can refer to the same destination child name.
    if(!selectedPlacements[record.parent.get()].insert(record.owner->getName()).second)
    {
      return MakeErrorResult(-6203, fmt::format("Cannot publish '{}' from '{}': its destination placement is selected more than once. Select only one object named '{}' in that parent.",
                                                path.toString(), sourceFile.string(), record.owner->getName()));
    }
    record.removal_message = std::make_shared<DataRemovedMessage>(this, record.id, record.owner->getName());
    reservedNextId = std::max(reservedNextId, record.id + 1);
    if(auto group = std::dynamic_pointer_cast<BaseGroup>(record.owner); group != nullptr)
    {
      publicationGroups.emplace(path, std::move(group));
    }
    records.push_back(std::move(record));
  }
  return {};
}

bool DataStructure::rollbackImportPublication(std::vector<ImportPublicationRecord>& records, DataObject::IdType savedNextId, DataObject::IdType reservedNextId,
                                              [[maybe_unused]] ImportPublicationTestState* testState, [[maybe_unused]] bool allowRefusal)
{
  bool complete = true;
  // Finish all independent structural cleanup before any observer can change the destination.
  for(usize index = records.size(); index > 0; --index)
  {
    auto& record = records[index - 1];
    if(record.owner == nullptr)
    {
      continue;
    }
#if defined(SIMPLNX_BUILD_TESTS) && SIMPLNX_BUILD_TESTS
    if(allowRefusal && testState != nullptr && testState->refuse_cleanup && index == 2 && record.stage != ImportInsertionStage::None)
    {
      testState->cleanup_consumed = true;
      record.cleanup = ImportCleanupStatus::Refused;
      complete = false;
      continue;
    }
#endif
    record.cleanup = rollbackImportedObject(record);
    complete = complete && record.cleanup == ImportCleanupStatus::Complete;
  }
  for(auto& record : std::views::reverse(records))
  {
    if(record.cleanup == ImportCleanupStatus::Complete && record.notify_removal && !record.notification_attempted)
    {
      record.notification_attempted = true;
      try
      {
        notify(record.removal_message);
      } catch(...)
      {
        record.notification_failed = true;
      }
    }
  }
  for(auto& record : records)
  {
    if(record.cleanup == ImportCleanupStatus::Complete)
    {
      record.owner.reset();
      record.parent.reset();
    }
  }
  // A removal observer can create unrelated objects. Preserve its advanced counter.
  if(complete && m_NextId == reservedNextId)
  {
    m_NextId = savedNextId;
  }
  return complete;
}

void DataStructure::AppendImportCleanupDiagnostics(Result<>& result, const std::vector<ImportPublicationRecord>& records, const fs::path& sourceFile)
{
  for(const auto& record : records)
  {
    if(record.cleanup != ImportCleanupStatus::Complete)
    {
      result.errors().push_back(
          {.code = -6215,
           .message = fmt::format("Import rollback retained '{}' (identifier {}) from '{}': {}. The destination ID counter remains advanced.", record.path.toString(), record.id, sourceFile.string(),
                                  record.cleanup == ImportCleanupStatus::Children ? "selected children remain attached" : "exact placement cleanup did not complete")});
    }
    if(record.notification_failed)
    {
      result.errors().push_back({.code = -6216, .message = fmt::format("Import rollback removed '{}' (identifier {}), but a removal notification failed.", record.path.toString(), record.id)});
    }
  }
}

void DataStructure::retainImportFailure([[maybe_unused]] ImportPublicationTestState* testState, [[maybe_unused]] std::vector<ImportPublicationRecord>& records,
                                        [[maybe_unused]] DataObject::IdType savedNextId, [[maybe_unused]] DataObject::IdType reservedNextId)
{
#if defined(SIMPLNX_BUILD_TESTS) && SIMPLNX_BUILD_TESTS
  if(testState != nullptr)
  {
    testState->destination = this;
    testState->saved_next_id = savedNextId;
    testState->reserved_next_id = reservedNextId;
    testState->retained_records = std::move(records);
  }
#endif
}

Result<> DataStructure::publishImportedObjects(DataStructure& prepared, const std::vector<DataPath>& paths, const fs::path& sourceFile, const ImportPublicationCheckpoint& checkpoint)
{
  return publishImportedObjectsImpl(prepared, paths, sourceFile, checkpoint, nullptr);
}

Result<> DataStructure::publishImportedObjectsImpl(DataStructure& prepared, const std::vector<DataPath>& paths, const fs::path& sourceFile, const ImportPublicationCheckpoint& checkpoint,
                                                   ImportPublicationTestState* testState)
{
  if(!checkpoint.belongsTo(*this))
  {
    return MakeErrorResult(
        -6217,
        fmt::format("Cannot publish selected objects from '{}': the publication checkpoint belongs to another destination. Capture a checkpoint from this destination before preparing the import.",
                    sourceFile.string()));
  }
  if(m_NextId != checkpoint.nextId())
  {
    return MakeErrorResult(
        -6218,
        fmt::format(
            "Cannot publish selected objects from '{}': the destination next identifier is {}, but the publication checkpoint recorded {}. Capture a new checkpoint and prepare the import again.",
            sourceFile.string(), m_NextId, checkpoint.nextId()));
  }
#if defined(SIMPLNX_BUILD_TESTS) && SIMPLNX_BUILD_TESTS
  using PublicationFaultType = ImportPublicationTestControl::Fault;
#endif
  const auto savedNextId = checkpoint.nextId();
  auto reservedNextId = savedNextId;
  std::vector<ImportPublicationRecord> records;
  auto importResult = prepareImportPublicationRecords(prepared, paths, sourceFile, records, reservedNextId);
  if(importResult.invalid() || records.empty())
  {
    return importResult;
  }

  // Publication owners, records, and removal messages are ready before the first destination mutation.
  m_NextId = reservedNextId;
  usize insertionIndex = 0;
  try
  {
#if defined(SIMPLNX_BUILD_TESTS) && SIMPLNX_BUILD_TESTS
    if(testState != nullptr && testState->fault == PublicationFaultType::BeforePublication)
    {
      testState->consumed = true;
      testState->fault = PublicationFaultType::None;
      throw std::runtime_error("injected import failure before publication");
    }
#endif
    for(; insertionIndex < records.size(); ++insertionIndex)
    {
      auto failAfter = ImportInsertionStage::None;
      bool rejectBeforeInsert = false;
#if defined(SIMPLNX_BUILD_TESTS) && SIMPLNX_BUILD_TESTS
      if(testState != nullptr && insertionIndex == 1)
      {
        testState->retained_owner = records[insertionIndex].owner;
        if(testState->fault == PublicationFaultType::AfterHierarchy)
        {
          failAfter = ImportInsertionStage::Hierarchy;
        }
        else if(testState->fault == PublicationFaultType::BeforeTracking)
        {
          failAfter = ImportInsertionStage::Parent;
        }
        else if(testState->fault == PublicationFaultType::ReturnFalse)
        {
          testState->consumed = true;
          testState->fault = PublicationFaultType::None;
          rejectBeforeInsert = true;
        }
      }
#endif
      if(!insertImportedObject(records[insertionIndex], failAfter, rejectBeforeInsert))
      {
        throw std::runtime_error("destination insertion rejected the prepared object");
      }
#if defined(SIMPLNX_BUILD_TESTS) && SIMPLNX_BUILD_TESTS
      if(testState != nullptr && insertionIndex == 1 && (testState->fault == PublicationFaultType::AfterSecondInsert || testState->fault == PublicationFaultType::AllocationAfterSecond))
      {
        const bool allocation = testState->fault == PublicationFaultType::AllocationAfterSecond;
        testState->fault = PublicationFaultType::None;
        testState->consumed = true;
        if(allocation)
        {
          throw std::bad_alloc();
        }
        throw std::runtime_error("injected import failure after second insertion");
      }
#endif
    }
  } catch(const std::bad_alloc&)
  {
    rollbackImportPublication(records, savedNextId, reservedNextId, testState, true);
    retainImportFailure(testState, records, savedNextId, reservedNextId);
    throw;
  } catch(const std::exception& error)
  {
#if defined(SIMPLNX_BUILD_TESTS) && SIMPLNX_BUILD_TESTS
    if(testState != nullptr && insertionIndex < records.size() &&
       ((testState->fault == PublicationFaultType::AfterHierarchy && records[insertionIndex].stage == ImportInsertionStage::Hierarchy) ||
        (testState->fault == PublicationFaultType::BeforeTracking && records[insertionIndex].stage == ImportInsertionStage::Parent)))
    {
      testState->consumed = true;
      testState->fault = PublicationFaultType::None;
    }
#endif
    rollbackImportPublication(records, savedNextId, reservedNextId, testState, true);
    const auto& failed = records[std::min(insertionIndex, records.size() - 1)];
    importResult = MergeResults(std::move(importResult),
                                MakeErrorResult(-6214, fmt::format("Cannot publish '{}' (identifier {}) from '{}': {}", failed.path.toString(), failed.id, sourceFile.string(), error.what())));
    AppendImportCleanupDiagnostics(importResult, records, sourceFile);
    retainImportFailure(testState, records, savedNextId, reservedNextId);
    return importResult;
  } catch(...)
  {
    rollbackImportPublication(records, savedNextId, reservedNextId, testState, true);
    importResult = MergeResults(std::move(importResult), MakeErrorResult(-6214, fmt::format("Cannot publish selected objects from '{}': an unknown insertion failure occurred.", sourceFile.string())));
    AppendImportCleanupDiagnostics(importResult, records, sourceFile);
    retainImportFailure(testState, records, savedNextId, reservedNextId);
    return importResult;
  }
  return importResult;
}

#if defined(SIMPLNX_BUILD_TESTS) && SIMPLNX_BUILD_TESTS
DataStructure::ImportPublicationTestControl::ImportPublicationTestControl() = default;
DataStructure::ImportPublicationTestControl::~ImportPublicationTestControl() noexcept = default;

void DataStructure::ImportPublicationTestControl::setFault(Fault fault, bool refuseCleanup)
{
  m_State = std::make_unique<ImportPublicationTestState>();
  m_State->fault = fault;
  m_State->refuse_cleanup = refuseCleanup;
}

bool DataStructure::ImportPublicationTestControl::publicationFaultConsumed() const
{
  return m_State != nullptr && m_State->consumed;
}

bool DataStructure::ImportPublicationTestControl::cleanupFaultConsumed() const
{
  return m_State != nullptr && m_State->cleanup_consumed;
}

std::shared_ptr<DataObject> DataStructure::ImportPublicationTestControl::retainedOwner() const
{
  return m_State == nullptr ? nullptr : m_State->retained_owner;
}

Result<> DataStructure::ImportPublicationTestControl::publish(DataStructure& destination, DataStructure& prepared, const std::vector<DataPath>& paths, const fs::path& sourceFile,
                                                              const ImportPublicationCheckpoint& checkpoint)
{
  return destination.publishImportedObjectsImpl(prepared, paths, sourceFile, checkpoint, m_State.get());
}

Result<> DataStructure::ImportPublicationTestControl::cleanup(DataStructure& destination)
{
  if(m_State == nullptr || m_State->destination != &destination)
  {
    return MakeErrorResult(-6215, "The selected import has no retained rollback records for this destination.");
  }
  if(!destination.rollbackImportPublication(m_State->retained_records, m_State->saved_next_id, m_State->reserved_next_id, m_State.get(), false))
  {
    return MakeErrorResult(-6215, "The selected import still has an exact-object cleanup conflict.");
  }
  return {};
}
#endif

std::shared_ptr<DataObject> DataStructure::MakeImportPublicationCopy(DataObject& source)
{
  auto* associationPtr = source.m_DataStructure;
  source.DataObject::setDataStructure(nullptr);
  const auto restore = MakeScopeGuard([&source, associationPtr]() noexcept { source.DataObject::setDataStructure(associationPtr); });
  std::unique_ptr<DataObject> copy(source.shallowCopy());
  if(copy == nullptr)
  {
    return {};
  }
  if(auto* groupPtr = dynamic_cast<BaseGroup*>(copy.get()); groupPtr != nullptr)
  {
    groupPtr->clear();
  }
  copy->DataObject::setDataStructure(nullptr);
  copy->m_ParentList.clear();
  return {std::move(copy)};
}

bool DataStructure::insertImportedObject(ImportPublicationRecord& record, ImportInsertionStage failAfter, bool rejectBeforeInsert)
{
  if(rejectBeforeInsert || record.owner == nullptr || record.owner->getId() != record.id || m_DataObjects.contains(record.id))
  {
    return false;
  }
  if(record.parent != nullptr && (record.parent->getId() != record.parent_id || !record.parent->acceptsChild(record.owner.get())))
  {
    return false;
  }
  auto& map = record.parent == nullptr ? m_RootGroup : record.parent->getDataMap();
  if(map.find(record.id) != map.end() || !map.insert(record.owner))
  {
    return false;
  }
  record.stage = ImportInsertionStage::Hierarchy;
  if(failAfter == record.stage)
  {
    throw std::runtime_error("injected import failure after hierarchy placement");
  }
  if(record.parent != nullptr)
  {
    record.owner->addParent(record.parent.get());
  }
  record.stage = ImportInsertionStage::Parent;
  if(failAfter == record.stage)
  {
    throw std::runtime_error("injected import failure before weak-index registration");
  }
  trackDataObject(record.owner);
  record.stage = ImportInsertionStage::Registered;
  return true;
}

DataStructure::ImportCleanupStatus DataStructure::rollbackImportedObject(ImportPublicationRecord& record) noexcept
{
  auto& object = *record.owner;
  if(object.getId() != record.id || (record.parent != nullptr && record.parent->getId() != record.parent_id))
  {
    return ImportCleanupStatus::Conflict;
  }
  auto& map = record.parent == nullptr ? m_RootGroup : record.parent->getDataMap();
  const auto placement = map.find(record.id);
  if(placement != map.end() && placement->second.get() != &object)
  {
    return ImportCleanupStatus::Conflict;
  }
  for(const auto parentId : object.m_ParentList)
  {
    if(record.parent == nullptr || parentId != record.parent_id)
    {
      return ImportCleanupStatus::Conflict;
    }
  }
  if(record.parent != nullptr && m_RootGroup.find(record.id) != m_RootGroup.end())
  {
    return ImportCleanupStatus::Conflict;
  }
  if(const auto* groupPtr = dynamic_cast<const BaseGroup*>(&object); groupPtr != nullptr && !groupPtr->empty())
  {
    return ImportCleanupStatus::Children;
  }
  const auto indexed = m_DataObjects.find(record.id);
  if(indexed != m_DataObjects.end() && indexed->second.lock().get() != &object)
  {
    // A foreign weak entry must survive. A locally unowned shell must still leave scope without a stale callback.
    if(placement == map.end() && object.m_ParentList.empty())
    {
      object.DataObject::setDataStructure(nullptr);
    }
    return ImportCleanupStatus::Conflict;
  }
  if(placement != map.end())
  {
    map.erase(placement);
  }
  if(record.parent != nullptr)
  {
    object.m_ParentList.remove(record.parent_id);
  }
  if(indexed != m_DataObjects.end())
  {
    m_DataObjects.erase(indexed);
  }
  record.notify_removal = object.m_DataStructure == this;
  object.DataObject::setDataStructure(nullptr);
  return ImportCleanupStatus::Complete;
}

DataObject::IdType DataStructure::getNextId() const
{
  return m_NextId;
}

bool DataStructure::insertIntoRoot(const std::shared_ptr<DataObject>& dataObject)
{
  if(dataObject == nullptr)
  {
    return false;
  }

  if(!m_RootGroup.insert(dataObject))
  {
    return false;
  }
  trackDataObject(dataObject);
  return true;
}
bool DataStructure::insertIntoParent(const std::shared_ptr<DataObject>& dataObject, BaseGroup* parentGroup)
{
  if(parentGroup == nullptr)
  {
    return false;
  }

  if(!parentGroup->insert(dataObject))
  {
    return false;
  }
  trackDataObject(dataObject);
  return true;
}

void DataStructure::trackDataObject(const std::shared_ptr<DataObject>& dataObject)
{
  if(dataObject == nullptr)
  {
    return;
  }
  if(m_DataObjects.find(dataObject->getId()) == m_DataObjects.end())
  {
    m_DataObjects[dataObject->getId()] = dataObject;
    if(m_NextId <= dataObject->getId())
    {
      m_NextId = dataObject->getId() + 1;
    }
  }
  dataObject->setDataStructure(this);
}

std::optional<bool> DataStructure::insertArrayPreview(const DataPath& source, const DataPath& destination, PreviewPlacement placement)
{
  auto* matrixPtr = getDataAs<AttributeMatrix>(destination.getParent());
  auto array = std::dynamic_pointer_cast<IArray>(getSharedData(source));
  if(matrixPtr == nullptr || array == nullptr || matrixPtr->getShape().compareTupleCount(array->getTupleShape()) != ShapeComparison::Undetermined)
  {
    return std::nullopt;
  }

  // The only check deferred here is the tuple count. General graph insertion stays strict.
  if(!DataObject::IsValidName(destination.getTargetName()) || matrixPtr->contains(destination.getTargetName()))
  {
    return false;
  }
  // Known siblings still constrain the next array even if the parent is pending.
  if(array->getNumberOfTuples().has_value())
  {
    const auto shape = array->getTupleShape();
    for(const auto& [id, child] : *matrixPtr)
    {
      const auto* siblingPtr = dynamic_cast<const IArray*>(child.get());
      if(siblingPtr != nullptr && shape.compareTupleCount(siblingPtr->getTupleShape()) == ShapeComparison::Different)
      {
        return false;
      }
    }
  }
  if(placement == PreviewPlacement::Copy)
  {
    // Copy the metadata with an independent identity. A preview must never copy the backing values.
    std::shared_ptr<DataObject> copy(array->shallowCopy());
    copy->setId(generateId());
    copy->clearParents();
    copy->m_Name = destination.getTargetName();
    array = std::dynamic_pointer_cast<IArray>(copy);
    if(array == nullptr)
    {
      return false;
    }
    uint64 reservedBytes = 0;
    auto prepared = array->prepareStore(array->getTupleShape(), reservedBytes);
    if(prepared.invalid())
    {
      return false;
    }
    // Publishing an empty store resets its creation plan. Retain a metadata-only plan for later resolution.
    auto plan = array->m_DeferredStore;
    prepared.value()();
    if(plan != nullptr)
    {
      auto previewPlan = std::make_shared<IArray::DeferredStore>(*plan);
      previewPlan->path = destination;
      previewPlan->allocate = false;
      array->m_DeferredStore = std::move(previewPlan);
    }
  }
  if(!matrixPtr->BaseGroup::canInsert(array.get()) || !matrixPtr->insertValidated(array))
  {
    return false;
  }
  if(placement == PreviewPlacement::Copy)
  {
    trackDataObject(array);
    notify(std::make_shared<DataAddedMessage>(this, array->getId()));
  }
  else
  {
    notify(std::make_shared<DataReparentedMessage>(this, array->getId(), matrixPtr->getId(), true));
  }
  return true;
}

bool DataStructure::setAdditionalParent(DataObject::IdType targetId, DataObject::IdType newParentId)
{
  auto& target = m_DataObjects[targetId];
  auto* newParentPtr = dynamic_cast<BaseGroup*>(getData(newParentId));
  if(newParentPtr == nullptr)
  {
    return false;
  }

  if(!newParentPtr->insert(target))
  {
    return false;
  }

  notify(std::make_shared<DataReparentedMessage>(this, targetId, newParentId, true));
  return true;
}

bool DataStructure::removeParent(DataObject::IdType targetId, DataObject::IdType parentId)
{
  const auto& target = m_DataObjects[targetId];
  auto* const parentPtr = dynamic_cast<BaseGroup*>(getData(parentId));
  const auto targetPtr = target.lock();
  if(targetPtr == nullptr)
  {
    return false;
  }
  if(parentId == 0)
  {
    return removeTopLevel(targetPtr.get());
  }
  return parentPtr->remove(targetPtr.get());
}

DataStructure::SignalType& DataStructure::getSignal()
{
  return m_Signal;
}

void DataStructure::notify(const std::shared_ptr<AbstractDataStructureMessage>& msg)
{
  if(!m_IsValid || msg == nullptr)
  {
    return;
  }
  m_Signal(this, msg);
}

DataStructure& DataStructure::operator=(const DataStructure& rhs)
{
  if(this == &rhs)
  {
    return *this;
  }
  m_DataObjects = rhs.m_DataObjects;
  m_RootGroup = rhs.m_RootGroup;
  m_IsValid = rhs.m_IsValid;
  m_NextId = rhs.m_NextId;
  m_FormatResolver = rhs.m_FormatResolver;

  // Keep copied objects alive while the root map rebinds their DataStructure.
  std::map<DataObject::IdType, std::shared_ptr<DataObject>> sharedData;
  for(const auto& [identifier, dataWkPtr] : rhs.m_DataObjects)
  {
    auto dataPtr = dataWkPtr.lock();
    if(dataPtr != nullptr)
    {
      auto copy = std::shared_ptr<DataObject>(dataPtr->shallowCopy());
      sharedData[identifier] = copy;
      m_DataObjects[identifier] = copy;
    }
  }
  applyAllDataStructure();
  return *this;
}

DataStructure& DataStructure::operator=(DataStructure&& rhs) noexcept
{
  m_DataObjects = std::move(rhs.m_DataObjects);
  m_RootGroup = std::move(rhs.m_RootGroup);
  m_IsValid = rhs.m_IsValid;
  m_NextId = rhs.m_NextId;
  m_FormatResolver = std::move(rhs.m_FormatResolver);

  applyAllDataStructure();
  return *this;
}

void DataStructure::applyAllDataStructure()
{
  m_RootGroup.setDataStructure(this);
}

void DataStructure::resetIds(DataObject::IdType startingId)
{
  // Zero is the root identifier and cannot identify an inserted object.
  if(startingId == 0)
  {
    startingId = 1;
  }

  m_NextId = startingId;

  // Build an old-to-new map before updating hierarchy references.
  WeakCollectionType newCollection;
  std::unordered_map<DataObject::IdType, DataObject::IdType> updatedIdsMap;
  for(auto& dataObjectIter : m_DataObjects)
  {
    auto dataObjectPtr = dataObjectIter.second.lock();
    if(dataObjectPtr == nullptr)
    {
      continue;
    }

    auto oldId = dataObjectIter.first;
    auto newId = generateId();

    dataObjectPtr->setId(newId);
    updatedIdsMap[oldId] = newId;

    newCollection.insert({newId, dataObjectPtr});
  }

  m_DataObjects = newCollection;

  for(auto& dataObjectIter : m_DataObjects)
  {
    auto dataObjectPtr = dataObjectIter.second.lock();
    if(dataObjectPtr != nullptr)
    {
      dataObjectPtr->checkUpdatedIds(updatedIdsMap);
    }
  }
  m_RootGroup.updateIds(updatedIdsMap);
}

void DataStructure::flush() const
{
  for(const auto& weakPtr : m_DataObjects)
  {
    std::shared_ptr<DataObject> sharedObj = weakPtr.second.lock();
    if(sharedObj == nullptr)
    {
      continue;
    }
    sharedObj->flush();
  }
}

Result<> DataStructure::flushChecked() const
{
  ErrorCollectionType errors;
  WarningCollectionType warnings;
  for(const auto& [id, weakObject] : m_DataObjects)
  {
    const auto object = weakObject.lock();
    if(object == nullptr)
    {
      continue;
    }

    Result<> objectResult;
    try
    {
      objectResult = object->flushChecked();
    } catch(const std::bad_alloc& error)
    {
      objectResult = MakeErrorResult(-272, fmt::format("Memory allocation failed during checked flush: {}", error.what()));
    } catch(const std::exception& error)
    {
      objectResult = MakeErrorResult(-6070, fmt::format("Checked flush failed: {}", error.what()));
    } catch(...)
    {
      objectResult = MakeErrorResult(-6070, "Checked flush failed: unknown storage failure.");
    }
    if(objectResult.invalid() && objectResult.errors().empty())
    {
      objectResult.errors().push_back({.code = -6070, .message = "Checked flush failed without an error diagnostic."});
    }
    if(objectResult.valid() && objectResult.warnings().empty())
    {
      continue;
    }

    // Clean objects avoid path construction. The ID index visits linked objects only once.
    std::string context = fmt::format("Checked flush for object '{}' (ID {})", object->getName(), id);
    const auto paths = object->getDataPaths();
    if(!paths.empty())
    {
      context += " at paths [";
      for(usize pathIdx = 0; pathIdx < paths.size(); ++pathIdx)
      {
        if(pathIdx != 0)
        {
          context += ", ";
        }
        context += fmt::format("'{}'", paths[pathIdx].toString());
      }
      context += "]";
    }

    // Normal vector growth avoids repeatedly reallocating all earlier diagnostics.
    if(objectResult.invalid())
    {
      for(auto& error : objectResult.errors())
      {
        error.message = fmt::format("{}: {}", context, error.message);
        errors.push_back(std::move(error));
      }
    }
    for(auto& warning : objectResult.warnings())
    {
      warning.message = fmt::format("{}: {}", context, warning.message);
      warnings.push_back(std::move(warning));
    }
    if(objectResult.invalid())
    {
      // Stop at the first failed object. Later objects keep their unflushed state for a later flush.
      break;
    }
  }

  Result<> result;
  if(!errors.empty())
  {
    result.expected = nonstd::make_unexpected(std::move(errors));
  }
  result.warnings() = std::move(warnings);
  return result;
}

uint64 DataStructure::memoryUsage() const
{
  const auto bytes = getMemoryUsageEstimate();
  if(!bytes.has_value())
  {
    throw std::logic_error("DataStructure memory usage is execution-dependent");
  }
  return *bytes;
}

uint64 DataStructure::allocatedMemoryUsage() const
{
  uint64 memory = 0;
  for(const auto& [id, weakObject] : m_DataObjects)
  {
    const auto object = weakObject.lock();
    const auto* arrayPtr = dynamic_cast<const IArray*>(object.get());
    if(object == nullptr || (arrayPtr != nullptr && !arrayPtr->getNumberOfTuples().has_value()))
    {
      continue;
    }
    const auto bytes = object->memoryUsage();
    if(bytes > std::numeric_limits<uint64>::max() - memory)
    {
      return std::numeric_limits<uint64>::max();
    }
    memory += bytes;
  }
  return memory;
}

std::optional<uint64> DataStructure::getMemoryUsageEstimate() const
{
  for(const auto& [id, weakObject] : m_DataObjects)
  {
    const auto object = weakObject.lock();
    if(const auto* arrayPtr = dynamic_cast<const IArray*>(object.get()); arrayPtr != nullptr && !arrayPtr->getNumberOfTuples().has_value())
    {
      return std::nullopt;
    }
    if(const auto* matrixPtr = dynamic_cast<const AttributeMatrix*>(object.get()); matrixPtr != nullptr && !matrixPtr->getNumberOfTuples().has_value())
    {
      return std::nullopt;
    }
  }
  return allocatedMemoryUsage();
}

Result<> DataStructure::markTupleShapesExecutionDependent(const std::vector<DataPath>& paths)
{
  std::map<DataObject::IdType, IArray*> arrays;
  std::set<DataObject::IdType> matrices;
  for(const auto& path : paths)
  {
    if(auto* matrixPtr = getDataAs<AttributeMatrix>(path); matrixPtr != nullptr)
    {
      matrices.insert(matrixPtr->getId());
      for(const auto& [id, child] : *matrixPtr)
      {
        arrays.emplace(id, &dynamic_cast<IArray&>(*child));
      }
    }
    else if(auto* arrayPtr = getDataAs<IArray>(path); arrayPtr != nullptr)
    {
      arrays.emplace(arrayPtr->getId(), arrayPtr);
    }
    else
    {
      return MakeErrorResult(TupleShapeType::k_InvalidArray, fmt::format("Expected an array or attribute matrix at '{}' for the output preview.", path.toString()));
    }
  }

  const auto pending = TupleShapeType::ExecutionDependent();
  std::vector<IArray::PublishStoreType> replacements;
  replacements.reserve(arrays.size());
  uint64 reservedBytes = 0;
  for(const auto& [id, arrayPtr] : arrays)
  {
    for(const auto parentId : arrayPtr->getParentIds())
    {
      if(!matrices.contains(parentId) && getDataAs<AttributeMatrix>(parentId) != nullptr)
      {
        return MakeErrorResult(TupleShapeType::k_CountMismatch, fmt::format("Declare the parent matrix of '{}' when changing the number of rows.", arrayPtr->getName()));
      }
    }
    auto prepared = arrayPtr->prepareStore(pending, reservedBytes);
    if(prepared.invalid())
    {
      return ConvertResult(std::move(prepared));
    }
    replacements.push_back(std::move(prepared.value()));
  }
  const auto preview = std::make_shared<const IArray::DeferredStore>();
  for(auto& publish : replacements)
  {
    publish();
  }
  for(const auto& [id, arrayPtr] : arrays)
  {
    arrayPtr->m_DeferredStore = preview;
  }
  for(const auto id : matrices)
  {
    getDataRefAs<AttributeMatrix>(id).m_TupleShape = pending;
  }
  return {};
}

Result<> DataStructure::transferDataArraysOoc()
{
  Result<> result;

  // Resolve each array with the creation-time format resolver.
  // The resolver keeps core independent of concrete out-of-core formats.
  for(const auto& dataIter : m_DataObjects)
  {
    auto dataPtr = dataIter.second.lock();
    auto dataArrayPtr = std::dynamic_pointer_cast<IDataArray>(dataPtr);
    if(dataArrayPtr == nullptr || !dataArrayPtr->getNumberOfTuples().has_value())
    {
      continue;
    }

    // The first path supplies the geometry context. Multiple geometry links are
    // not a supported conversion configuration.
    const std::vector<DataPath> paths = getDataPathsForId(dataIter.first);
    if(paths.empty())
    {
      continue;
    }

    const std::string resolvedFormat = array_creation_utilities::ResolveStorageFormat(*this, paths.front(), dataArrayPtr->getDataType(), dataArrayPtr->memoryUsage(), "");

    // An empty format selects in-core storage, so conversion is not required.
    if(resolvedFormat.empty())
    {
      continue;
    }

    if(!ConvertIDataArray(dataArrayPtr, resolvedFormat))
    {
      result.warnings().emplace_back(Warning{.code = -3570, .message = fmt::format("Cannot convert DataArray: '{}' to out-of-core", dataArrayPtr->getName())});
    }
  }

  return result;
}

Result<> DataStructure::validateGeometries() const
{
  // Geometry DataObject::Type values form a contiguous range. Unit tests assert
  // this range so a changed enumeration cannot silently skip validation.
  Result<> result;
  for(const auto& dataObject : m_RootGroup)
  {
    auto dataObjectType = dataObject.second->getDataObjectType();
    if(dataObjectType >= DataObject::Type::IGeometry && dataObjectType <= DataObject::Type::TetrahedralGeom)
    {
      auto* geomPtr = dynamic_cast<IGeometry*>(dataObject.second.get());
      result = MergeResults(geomPtr->validate(), result);
    }
  }
  return result;
}

Result<> DataStructure::validateResolvedTupleShapes(nonstd::span<const DataObject::IdType> ids) const
{
  std::unordered_set<DataObject::IdType> unresolved;
  for(const auto id : ids)
  {
    const auto* objectPtr = getData(id);
    const auto* arrayPtr = dynamic_cast<const IArray*>(objectPtr);
    const auto* matrixPtr = dynamic_cast<const AttributeMatrix*>(objectPtr);
    if((arrayPtr != nullptr && !arrayPtr->getNumberOfTuples().has_value()) || (matrixPtr != nullptr && !matrixPtr->getNumberOfTuples().has_value()))
    {
      unresolved.insert(id);
    }
  }
  if(unresolved.empty())
  {
    return {};
  }

  // Follow live links from the root. A weak-index entry may be detached, and a
  // surviving root alias can be missing from the object's parent list.
  std::vector<std::pair<const DataMap*, DataPath>> pending;
  pending.emplace_back(&m_RootGroup, DataPath{});
  std::unordered_set<DataObject::IdType> visited;
  while(!pending.empty())
  {
    const auto [childrenPtr, parentPath] = std::move(pending.back());
    pending.pop_back();
    for(const auto& [id, child] : *childrenPtr)
    {
      if(unresolved.contains(id))
      {
        return MakeErrorResult(TupleShapeType::k_UnresolvedCount,
                               fmt::format("The tuple shape of '{}' is still execution-dependent. Resize it to its final dimensions.", parentPath.createChildPath(child->getName()).toString()));
      }
      if(const auto* groupPtr = dynamic_cast<const BaseGroup*>(child.get()); groupPtr != nullptr && visited.insert(id).second)
      {
        pending.emplace_back(&groupPtr->getDataMap(), parentPath.createChildPath(child->getName()));
      }
    }
  }
  return {};
}

Result<> DataStructure::validateAttributeMatrices() const
{
  Result<> result;
  for(const auto& dataObject : m_DataObjects)
  {
    auto dataObjectSharedPtr = dataObject.second.lock();
    if(dataObjectSharedPtr != nullptr)
    {
      auto dataObjectType = dataObjectSharedPtr->getDataObjectType();
      if(dataObjectType == DataObject::Type::AttributeMatrix)
      {
        auto* attrMatPtr = dynamic_cast<AttributeMatrix*>(dataObject.second.lock().get());
        if(nullptr != attrMatPtr)
        {
          result = MergeResults(attrMatPtr->validate(), result);
        }
      }
    }
  }
  return result;
}

} // namespace nx::core
