#include "H5ObjectIO.hpp"

#include "simplnx/Utilities/Parsing/HDF5/H5.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5GroupIO.hpp"
#include "simplnx/Utilities/PathUtilities.hpp"

#include <algorithm>
#include <iterator>
#include <mutex>
#include <utility>

namespace nx::core::hdf5
{
H5ObjectIO::H5ObjectIO() = default;

H5ObjectIO::H5ObjectIO(hid_t parentId, std::string objectName)
: m_ParentId(parentId)
, m_ObjectName(std::move(objectName))
{
}

H5ObjectIO::H5ObjectIO(std::filesystem::path filepath, std::string objectPath)
: m_FilePath(std::move(filepath))
, m_ObjectName(std::move(objectPath))
{
}

H5ObjectIO::H5ObjectIO(H5ObjectIO&& other) noexcept = default;

H5ObjectIO& H5ObjectIO::operator=(H5ObjectIO&& other) noexcept = default;

H5ObjectIO::~H5ObjectIO() noexcept = default;

bool H5ObjectIO::isValid() const
{
  return storedId() > 0;
}

std::string H5ObjectIO::getName() const
{
  if(m_ObjectName.empty())
  {
    return {};
  }
  open();
  return nx::core::hdf5::GetNameFromBuffer(m_ObjectName);
}

std::string H5ObjectIO::getNamePath() const
{
  return m_ObjectName;
}

std::string H5ObjectIO::getObjectPath() const
{
  if(!isValid())
  {
    return getName();
  }
  std::string path = "/";
  path += support::GetObjectPath(getId());
  return path;
}

std::string H5ObjectIO::GetParentName()
{
  return "";
}

void H5ObjectIO::setFilePath(const std::filesystem::path& filepath)
{
  m_FilePath = filepath;
}

void H5ObjectIO::setName(const std::string& name)
{
  m_ObjectName = name;
}

bool H5ObjectIO::isOpen() const
{
  return storedId() > 0;
}

hid_t H5ObjectIO::getId() const
{
  const hid_t id = storedId();
  if(id <= 0)
  {
    return open();
  }
  return id;
}

void H5ObjectIO::setParentId(hid_t parentId)
{
  m_ParentId = parentId;
}

hid_t H5ObjectIO::getParentId() const
{
  return m_ParentId;
}

H5ObjectIO::ObjectType H5ObjectIO::getObjectType() const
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

usize H5ObjectIO::getNumAttributes() const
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

std::vector<std::string> H5ObjectIO::getAttributeNames() const
{
  auto numAttrib = getNumAttributes();
  std::vector<std::string> names(numAttrib);
  for(usize i = 0; i < numAttrib; i++)
  {
    names[i] = getAttributeNameByIndex(static_cast<int64>(i));
  }
  return names;
}

H5T_class_t H5ObjectIO::getAttributeClass(const std::string& name) const
{
  const hid_t selfId = getId();
  const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  const H5ErrorPrintingGuard printingGuard;
  const AttributeIdHandle attribute{H5Aopen(selfId, name.c_str(), H5P_DEFAULT)};
  if(!attribute.isValid())
  {
    return H5T_NO_CLASS;
  }
  const DatatypeIdHandle datatype{H5Aget_type(attribute.get())};
  return datatype.isValid() ? H5Tget_class(datatype.get()) : H5T_NO_CLASS;
}

std::string H5ObjectIO::getAttributeNameByIndex(int64 idx) const
{
  const hid_t selfId = getId();
  const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  const AttributeIdHandle attribute{H5Aopen_idx(selfId, idx)};
  char buffer[1024]{};
  if(!attribute.isValid() || H5Aget_name(attribute.get(), sizeof(buffer), std::data(buffer)) < 0)
  {
    return {};
  }
  return GetNameFromBuffer(std::data(buffer));
}

void H5ObjectIO::deleteAttribute(const std::string& name) const
{
  // getId() can take support::ApiLock(), so open the object before locking. deleteAttributeLocked() then reads storedId().
  static_cast<void>(getId());
  const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  deleteAttributeLocked(name);
}

void H5ObjectIO::deleteAttributeLocked(const std::string& name) const
{
  const hid_t selfId = storedId();
  if(selfId > 0 && H5Aexists(selfId, name.c_str()) > 0)
  {
    H5Adelete(selfId, name.c_str());
  }
}

void H5ObjectIO::deleteAttributes() const
{
  auto attributeNames = getAttributeNames();
  for(const auto& attributeName : attributeNames)
  {
    deleteAttribute(attributeName);
  }
}

Result<std::string> H5ObjectIO::readStringAttribute(const std::string& attributeName) const
{
  const hid_t selfId = getId();
  const std::string objectName = getAttributeOwnerName();
  const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  if(selfId <= 0 || H5Aexists(selfId, attributeName.c_str()) <= 0)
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

std::string H5ObjectIO::getAttributeOwnerName() const
{
  auto path = getNamePath();
  if(path.empty())
  {
    return file_utilities::PathToUtf8(getFilePath());
  }
  return path;
}

Result<> H5ObjectIO::writeStringAttribute(const std::string& attributeName, const std::string& value) const
{
  const hid_t selfId = getId();
  const std::string objectName = getAttributeOwnerName();
  if(selfId <= 0)
  {
    return MakeErrorResult(-20635, fmt::format("Cannot create HDF5 attribute '{}' on '{}'. Open the object for writing first.", attributeName, objectName));
  }
  const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  deleteAttributeLocked(attributeName);
  const DatatypeIdHandle type{H5Tcopy(H5T_C_S1)};
  H5Tset_size(type.get(), value.size());
  H5Tset_strpad(type.get(), H5T_STR_NULLTERM);
  const DataspaceIdHandle space{H5Screate(H5S_SCALAR)};
  AttributeIdHandle attribute{H5Acreate(selfId, attributeName.c_str(), type.get(), space.get(), H5P_DEFAULT, H5P_DEFAULT)};
  if(!attribute.isValid())
  {
    return MakeErrorResult(-20635, fmt::format("Cannot create HDF5 attribute '{}' on '{}'.", attributeName, objectName));
  }
  const herr_t error = H5Awrite(attribute.get(), type.get(), value.c_str());
  if(attribute.close() < 0)
  {
    return MakeErrorResult(-20632, fmt::format("Cannot close HDF5 attribute '{}' on '{}'.", attributeName, objectName));
  }
  if(error < 0)
  {
    return MakeErrorResult(error, "Error Writing String Attribute");
  }
  return {};
}

std::filesystem::path H5ObjectIO::getFilePath() const
{
  return m_FilePath;
}

H5FileIO* H5ObjectIO::parentFile() const
{
  return nullptr;
}

bool H5ObjectIO::hasAttribute(const std::string& attributeName) const
{
  // getId() self-locks; resolve it before the leaf-locked bare H5Aexists.
  const hid_t selfId = getId();
  std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  return selfId > 0 && H5Aexists(selfId, attributeName.c_str()) > 0;
}
} // namespace nx::core::hdf5
