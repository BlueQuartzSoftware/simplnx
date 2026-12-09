#include "ObjectIO.hpp"

#include "simplnx/Utilities/Parsing/HDF5/H5.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/GroupIO.hpp"

#include <algorithm>
#include <mutex>
#include <utility>

namespace nx::core::hdf5
{
ObjectIO::ObjectIO() = default;

ObjectIO::ObjectIO(hid_t parentId, std::string objectName)
: m_ParentId(parentId)
, m_ObjectName(std::move(objectName))
{
}

ObjectIO::ObjectIO(std::filesystem::path filepath, std::string objectName)
: m_FilePath(std::move(filepath))
, m_ObjectName(std::move(objectName))
{
}

ObjectIO::ObjectIO(ObjectIO&& other) noexcept = default;

ObjectIO& ObjectIO::operator=(ObjectIO&& other) noexcept = default;

ObjectIO::~ObjectIO() noexcept = default;

bool ObjectIO::isValid() const
{
  return storedId() > 0;
}

std::string ObjectIO::getName() const
{
  if(m_ObjectName.empty())
  {
    return {};
  }
  open();
  return nx::core::hdf5::GetNameFromBuffer(m_ObjectName);
}

std::string ObjectIO::getNamePath() const
{
  return m_ObjectName;
}

std::string ObjectIO::getObjectPath() const
{
  if(!isValid())
  {
    return getName();
  }
  std::string path = "/";
  path += support::GetObjectPath(getId());
  return path;
}

std::string ObjectIO::GetParentName()
{
  return "";
}

void ObjectIO::setFilePath(const std::filesystem::path& filepath)
{
  m_FilePath = filepath;
}

void ObjectIO::setName(const std::string& name)
{
  m_ObjectName = name;
}

bool ObjectIO::isOpen() const
{
  return storedId() > 0;
}

hid_t ObjectIO::getId() const
{
  const hid_t id = storedId();
  if(id <= 0)
  {
    return open();
  }
  return id;
}

hid_t ObjectIO::releaseId()
{
  const hid_t id = storedId();
  storeId(H5I_INVALID_HID);
  return id;
}

void ObjectIO::setId(hid_t id) const
{
  storeId(id);
}

void ObjectIO::setParentId(hid_t parentId)
{
  m_ParentId = parentId;
}

hid_t ObjectIO::getParentId() const
{
  return m_ParentId;
}

ObjectIO::ObjectType ObjectIO::getObjectType() const
{
  if(!isValid())
  {
    return ObjectType::Unknown;
  }

  // getName() self-locks (it calls open()); resolve the parent id and name before the
  // leaf-locked bare H5Oget_info_by_name3.
  const hid_t parentId = getParentId();
  const std::string name = getName();
  herr_t error = 1;
  H5O_info2_t objectInfo{};
  {
    std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    error = H5Oget_info_by_name3(parentId, name.c_str(), &objectInfo, H5O_INFO_BASIC, H5P_DEFAULT);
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

usize ObjectIO::getNumAttributes() const
{
  if(!isValid())
  {
    return 0;
  }

  // getId() self-locks; resolve it before the leaf-locked bare H5Aget_num_attrs.
  const hid_t selfId = getId();
  std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  return H5Aget_num_attrs(selfId);
}

std::vector<std::string> ObjectIO::getAttributeNames() const
{
  auto numAttrib = getNumAttributes();
  std::vector<std::string> names(numAttrib);
  for(usize i = 0; i < numAttrib; i++)
  {
    names[i] = getAttributeNameByIndex(i);
  }
  return names;
}

std::string ObjectIO::getAttributeNameByIndex(int64 idx) const
{
  const hid_t selfId = getId();
  const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  const AttributeIdHandle attribute{H5Aopen_idx(selfId, idx)};
  char buffer[1024]{};
  if(!attribute.isValid() || H5Aget_name(attribute.get(), sizeof(buffer), buffer) < 0)
  {
    return {};
  }
  return GetNameFromBuffer(buffer);
}

void ObjectIO::deleteAttribute(const std::string& name) const
{
  // Open the object so storedId() is valid under the lock.
  static_cast<void>(getId());
  const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  deleteAttributeLocked(name);
}

void ObjectIO::deleteAttributeLocked(const std::string& name) const
{
  const hid_t selfId = storedId();
  if(H5Aexists(selfId, name.c_str()) != 0)
  {
    H5Adelete(selfId, name.c_str());
  }
}

void ObjectIO::deleteAttributes() const
{
  auto attributeNames = getAttributeNames();
  for(const auto& attributeName : attributeNames)
  {
    deleteAttribute(attributeName);
  }
}

Result<std::string> ObjectIO::readStringAttribute(const std::string& attributeName) const
{
  const hid_t selfId = getId();
  const std::string objectName = getName();
  const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  if(H5Aexists(selfId, attributeName.c_str()) <= 0)
  {
    return MakeErrorResult<std::string>(-445, fmt::format("Attribute '{}' does not exist in Object '{}'", attributeName, objectName));
  }

  const AttributeIdHandle attribute{H5Aopen(selfId, attributeName.c_str(), H5P_DEFAULT)};
  if(!attribute.isValid())
  {
    return {std::string{}};
  }
  const DatatypeIdHandle type{H5Aget_type(attribute.get())};
  if(!type.isValid())
  {
    return {std::string{}};
  }
  if(H5Tis_variable_str(type.get()) == 1)
  {
    return MakeErrorResult<std::string>(-440, fmt::format("Cannot read attribute '{}'. Invalid string type.", attributeName));
  }
  std::string data(H5Aget_storage_size(attribute.get()), '\0');
  if(H5Aread(attribute.get(), type.get(), data.data()) < 0)
  {
    std::cout << "Error Reading Attribute." << '\n';
    return MakeErrorResult<std::string>(-450, fmt::format("Error reading attribute: '{}'", attributeName));
  }
  if(!data.empty() && data.back() == '\0')
  {
    data.pop_back();
  }
  return {std::move(data)};
}

std::string ObjectIO::getAttributeOwnerName() const
{
  auto path = getNamePath();
  if(path.empty())
  {
    return getFilePath().string();
  }
  return path;
}

Result<> ObjectIO::writeStringAttribute(const std::string& attributeName, const std::string& text) const
{
  const hid_t selfId = getId();
  const std::string objectName = getAttributeOwnerName();
  const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  deleteAttributeLocked(attributeName);
  const DatatypeIdHandle type{H5Tcopy(H5T_C_S1)};
  H5Tset_size(type.get(), text.size());
  H5Tset_strpad(type.get(), H5T_STR_NULLTERM);
  const DataspaceIdHandle space{H5Screate(H5S_SCALAR)};
  AttributeIdHandle attribute{H5Acreate(selfId, attributeName.c_str(), type.get(), space.get(), H5P_DEFAULT, H5P_DEFAULT)};
  Result<> returnError;
  if(!attribute.isValid())
  {
    returnError = MakeErrorResult(attribute.get(), "Error Creating String Attribute");
  }
  const herr_t error = H5Awrite(attribute.get(), type.get(), text.c_str());
  if(error < 0)
  {
    returnError = MakeErrorResult(error, "Error Writing String Attribute");
  }
  if(attribute.close() < 0)
  {
    return MakeErrorResult(-20632, fmt::format("Cannot close HDF5 attribute '{}' on '{}'.", attributeName, objectName));
  }
  return returnError;
}

std::filesystem::path ObjectIO::getFilePath() const
{
  return m_FilePath;
}

FileIO* ObjectIO::parentFile() const
{
  return nullptr;
}

bool ObjectIO::hasAttribute(const std::string& attributeName) const
{
  // getId() self-locks; resolve it before the leaf-locked bare H5Aexists.
  const hid_t selfId = getId();
  std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  return H5Aexists(selfId, attributeName.c_str()) > 0;
}

usize ObjectIO::GetNumElementsInAttribute(hid_t attribId)
{
  const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  return GetNumElementsInAttributeLocked(attribId);
}

usize ObjectIO::GetNumElementsInAttributeLocked(hid_t attribId)
{
  const DatatypeIdHandle attrType{H5Aget_type(attribId)};
  const DataspaceIdHandle space{H5Aget_space(attribId)};
  if(!space.isValid())
  {
    return 1;
  }
  if(support::GetTypeFromIdLocked(attrType.get()) == Type::string)
  {
    return H5Tget_size(attrType.get());
  }
  const int rank = H5Sget_simple_extent_ndims(space.get());
  if(rank < 0)
  {
    return 0;
  }
  std::vector<hsize_t> dims(rank);
  if(H5Sget_simple_extent_dims(space.get(), dims.data(), nullptr) < 0)
  {
    std::cout << "Error Getting Attribute dims" << '\n';
    return 0;
  }
  return std::accumulate(dims.cbegin(), dims.cend(), hsize_t{1}, std::multiplies<>());
}
} // namespace nx::core::hdf5
