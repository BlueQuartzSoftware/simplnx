#include "H5ContainerIO.hpp"

#include "H5DatasetIO.hpp"
#include "H5GroupIO.hpp"

#include "simplnx/Utilities/Parsing/HDF5/H5ErrorPrintingGuard.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"

#include <H5Opublic.h>

#include <iostream>
#include <utility>

namespace nx::core::hdf5
{
namespace
{
constexpr int32 k_AttributeExistenceError = -18801;
constexpr int32 k_AttributeRemovalError = -18802;
} // namespace

H5ContainerIO::H5ContainerIO(hid_t parentId, std::string name)
: H5ObjectIO(parentId, std::move(name))
{
}

H5GroupIO H5ContainerIO::openGroup(const std::string& name) const
{
  // Type checks and lazy opens acquire the lock. Complete them before the leaf call.
  if(!isGroup(name))
  {
    std::string ss = fmt::format("Could not open Group '{}'. Child object does not exist or object is not a Group", name);
    std::cout << ss << '\n';
    return {};
  }
  const hid_t selfId = getId();
  // Prepare metadata before acquisition so allocation failure cannot leave an unowned group identifier.
  H5GroupIO group(selfId, name, H5I_INVALID_HID);
  group.setFilePath(getFilePath());
  {
    std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    group.storeId(H5Gopen(selfId, name.c_str(), H5P_DEFAULT));
  }
  if(!group.isValid())
  {
    std::string ss = fmt::format("Failed to open Group '{}'.", name);
    std::cout << ss << '\n';
    return {};
  }
  return group;
}

H5DatasetIO H5ContainerIO::openDataset(const std::string& name) const
{
  // The type check can acquire the lock. The returned H5DatasetIO opens lazily.
  if(!isDataset(name))
  {
    std::string ss = fmt::format("Could not open Dataset '{}'. Child object does not exist or object is not a Dataset", name);
    std::cout << ss << '\n';
    return {};
  }
  return {getId(), name};
}

usize H5ContainerIO::getNumChildren() const
{
  if(!isValid())
  {
    return 0;
  }

  // A lazy open can acquire the lock. Resolve it before the leaf call.
  const hid_t selfId = getId();
  hsize_t numChildren = 0;
  {
    std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    H5Gget_num_objs(selfId, &numChildren);
  }
  return numChildren;
}

std::string H5ContainerIO::getChildNameByIdx(hsize_t idx) const
{
  // A lazy open can acquire the lock. Resolve it before the leaf call.
  const hid_t selfId = getId();
  const size_t size = 1024;
  char buffer[size];
  {
    std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    if(H5Gget_objname_by_idx(selfId, idx, buffer, size) < 0)
    {
      return {};
    }
  }
  return GetNameFromBuffer(buffer);
}

std::vector<std::string> H5ContainerIO::getChildNames() const
{
  if(!isValid())
  {
    return {};
  }

  usize numChildren = getNumChildren();
  std::vector<std::string> names(numChildren);
  for(usize i = 0; i < numChildren; i++)
  {
    names[i] = getChildNameByIdx(i);
  }
  return names;
}

bool H5ContainerIO::isGroup(const std::string& childName) const
{
  return getObjectType(childName) == ObjectType::Group;
}

bool H5ContainerIO::isDataset(const std::string& childName) const
{
  return getObjectType(childName) == ObjectType::Dataset;
}

bool H5ContainerIO::exists(const std::string& childName) const
{
  return getObjectType(childName) != ObjectType::Unknown;
}

H5ObjectIO::ObjectType H5ContainerIO::getObjectType(const std::string& childName) const
{
  // A lazy open acquires the non-recursive lock. Complete it before the query.
  open();
  if(!isValid())
  {
    return ObjectType::Unknown;
  }

  const hid_t selfId = getId();
  herr_t error = 1;
  H5O_info2_t objectInfo{};
  {
    std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    const H5ErrorPrintingGuard printingGuard;
    error = H5Oget_info_by_name3(selfId, childName.c_str(), &objectInfo, H5O_INFO_BASIC, H5P_DEFAULT);
  }
  if(error < 0)
  {
    return ObjectType::Unknown;
  }

  int32 objectType = objectInfo.type;
  switch(objectType)
  {
  case H5O_TYPE_GROUP:
    return ObjectType::Group;
    break;
  case H5O_TYPE_DATASET:
    return ObjectType::Dataset;
    break;
  default: // Named datatypes and other object types are Unknown.
    break;
  }

  return ObjectType::Unknown;
}

H5GroupIO H5ContainerIO::createGroup(const std::string& childName)
{
  if(!isValid())
  {
    std::string ss = fmt::format("Cannot create Group '{}' as the current group is not valid", childName);
    std::cout << ss << '\n';
    return {};
  }
  // Type checks and lazy opens acquire the lock. Complete them before the leaf calls.
  const bool childIsGroup = isGroup(childName);
  const bool childExists = childIsGroup || exists(childName);
  const hid_t selfId = getId();
  // Prepare metadata before acquisition so construction cannot fail after HDF5 creates the link.
  H5GroupIO group(selfId, childName, H5I_INVALID_HID);
  group.setFilePath(getFilePath());
  {
    std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    if(childIsGroup)
    {
      group.storeId(H5Gopen(selfId, childName.c_str(), H5P_DEFAULT));
    }
    else if(!childExists)
    {
      group.storeId(H5Gcreate(selfId, childName.c_str(), H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT));
    }
  }
  if(group.isValid())
  {
    return group;
  }

  std::string ss = fmt::format("Failed to create HDF5 group '{}' at path: ", childName, getObjectPath());
  std::cout << ss << '\n';
  return {};
}

H5DatasetIO H5ContainerIO::openDataset(const std::string& childName)
{
  if(!isValid())
  {
    std::string ss = fmt::format("Cannot open Dataset '{}'. Current object is not valid.", childName);
    std::cout << ss << '\n';
    return {};
  }

  if(isDataset(childName) || !exists(childName))
  {
    return {getId(), childName};
  }

  std::string ss = fmt::format("Failed to open Dataset '{}' at path: ", childName, getObjectPath());
  std::cout << ss << '\n';
  return {};
}

std::shared_ptr<H5DatasetIO> H5ContainerIO::openDatasetPtr(const std::string& childName) const
{
  if(!isValid())
  {
    return nullptr;
  }
  if(!isDataset(childName))
  {
    return nullptr;
  }

  return std::make_shared<H5DatasetIO>(getId(), childName);
}

std::shared_ptr<H5GroupIO> H5ContainerIO::openGroupPtr(const std::string& name) const
{
  // The type check and lazy open can acquire the lock. Complete them first.
  if(!isGroup(name))
  {
    std::string ss = fmt::format("Could not open Group '{}'. Child object does not exist or object is not a Group", name);
    std::cout << ss << '\n';
    return nullptr;
  }
  const hid_t selfId = getId();
  hid_t groupId = H5I_INVALID_HID;
  {
    std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    groupId = H5Gopen(selfId, name.c_str(), H5P_DEFAULT);
  }
  if(groupId <= 0)
  {
    std::string ss = fmt::format("Failed to open Group '{}'.", name);
    std::cout << ss << '\n';
    return nullptr;
  }
  return std::shared_ptr<H5GroupIO>(new H5GroupIO(selfId, name, groupId));
}

H5DatasetIO H5ContainerIO::createDataset(const std::string& childName)
{
  if(!isValid())
  {
    std::string ss = fmt::format("Cannot create Dataset '{}' as the current Group is not valid.", childName);
    std::cout << ss << '\n';
    return {};
  }

  return {getId(), childName};
}

std::shared_ptr<H5DatasetIO> H5ContainerIO::createDatasetPtr(const std::string& childName)
{
  if(!isValid())
  {
    return nullptr;
  }

  return std::make_shared<H5DatasetIO>(getId(), childName);
}

Result<> H5ContainerIO::createLink(const std::string& objectPath)
{
  if(objectPath.empty())
  {
    return MakeErrorResult(-105, "Cannot create link with empty path");
  }

  size_t index = objectPath.find_last_of('/');
  if(index > 0)
  {
    index++;
  }
  std::string objectName = objectPath.substr(index);

  // A lazy open can acquire the lock. Resolve both identifiers before the leaf call.
  const hid_t parentId = getParentId();
  const hid_t selfId = getId();
  herr_t errorCode = 0;
  {
    std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    errorCode = H5Lcreate_hard(parentId, objectPath.c_str(), selfId, objectName.c_str(), H5P_DEFAULT, H5P_DEFAULT);
  }
  if(errorCode < 0)
  {
    return MakeErrorResult(errorCode, fmt::format("Error creating link to path: {}", objectPath));
  }
  return {};
}

Result<> H5ContainerIO::removeAttribute(const std::string& name)
{
  // getId() and getObjectPath() can lock lazily. Resolve them before the leaf calls.
  const hid_t selfId = getId();
  const std::string objectPath = getObjectPath();
  htri_t exists = 0;
  herr_t deleteStatus = 0;
  {
    const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    exists = H5Aexists(selfId, name.c_str());
    if(exists > 0)
    {
      deleteStatus = H5Adelete(selfId, name.c_str());
    }
  }
  if(exists < 0)
  {
    return MakeErrorResult(k_AttributeExistenceError, fmt::format("Cannot check whether attribute '{}' exists on HDF5 object '{}'.", name, objectPath));
  }
  if(deleteStatus < 0)
  {
    return MakeErrorResult(k_AttributeRemovalError, fmt::format("Cannot remove attribute '{}' from HDF5 object '{}'.", name, objectPath));
  }
  return {};
}
} // namespace nx::core::hdf5
