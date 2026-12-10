#include "FileIO.hpp"

#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"

#include <fmt/format.h>

#include <H5Ppublic.h>

#include <atomic>
#include <functional>
#include <mutex>
#include <string>

namespace
{
// Tests use this process-wide count to verify cached preflight paths without
// timing assertions. ReadFile() can run on preflight worker threads.
std::atomic<nx::core::uint64> SReadOpenCount{0};

// Tests can configure a file-access property list to simulate I/O latency.
// Production leaves this hook empty and uses H5P_DEFAULT.
std::function<void(hid_t)> SFaplConfigurator;

/**
 * @brief Creates and configures a file-access property list when tests install a hook.
 * @return The configured property list. The handle is empty when no hook is installed (the caller then passes H5P_DEFAULT) or when creation fails.
 * @pre The caller holds support::ApiLock(). The hook must not acquire the HDF5 lock.
 */
nx::core::hdf5::PropertyListIdHandle MakeFaplLocked()
{
  if(!SFaplConfigurator)
  {
    return {};
  }
  nx::core::hdf5::PropertyListIdHandle fapl{H5Pcreate(H5P_FILE_ACCESS)};
  SFaplConfigurator(fapl.get());
  return fapl;
}

/**
 * @brief Describes what besides this file id keeps the file open.
 * @param fileId The file id that is about to close.
 * @return An empty string when this id is the only holder of the file, otherwise a description of the other holders.
 * @pre The caller holds support::ApiLock().
 */
std::string DescribeOtherFileHoldersLocked(hid_t fileId)
{
  const int referenceCount = H5Iget_ref(fileId);
  const ssize_t fileIdCount = H5Fget_obj_count(fileId, H5F_OBJ_FILE);
  const ssize_t childCount = H5Fget_obj_count(fileId, H5F_OBJ_DATASET | H5F_OBJ_GROUP | H5F_OBJ_DATATYPE | H5F_OBJ_ATTR);
  if(referenceCount < 0 || fileIdCount < 0 || childCount < 0)
  {
    return "its open HDF5 objects could not be counted";
  }
  if(referenceCount != 1)
  {
    return fmt::format("its file identifier holds {} references instead of 1", referenceCount);
  }
  if(fileIdCount != 1)
  {
    return "another identifier of this file is open";
  }
  if(childCount != 0)
  {
    return fmt::format("{} HDF5 objects in it are still open", childCount);
  }
  return {};
}
} // namespace
namespace nx::core::hdf5
{
FileIO FileIO::ReadFile(const std::filesystem::path& filepath)
{
  SReadOpenCount++;
  // Keep the property-list lifecycle and file open in one HDF5 critical section.
  hid_t fileId = H5I_INVALID_HID;
  {
    const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    const auto fapl = MakeFaplLocked();
    fileId = H5Fopen(filepath.string().c_str(), H5F_ACC_RDONLY, SFaplConfigurator ? fapl.get() : H5P_DEFAULT);
  }
  return {filepath, fileId};
}

uint64 FileIO::GetReadOpenCount()
{
  return SReadOpenCount.load();
}

void FileIO::ResetReadOpenCount()
{
  SReadOpenCount.store(0);
}

void FileIO::SetFaplConfigurator(std::function<void(hid_t)> configurator)
{
  std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  SFaplConfigurator = std::move(configurator);
}

FileIO FileIO::WriteFile(const std::filesystem::path& filepath)
{
  // Filesystem calls do not use HDF5. Keep them outside the HDF5 critical section.
  if(std::filesystem::exists(filepath))
  {
    try
    {
      std::filesystem::remove(filepath);
    } catch(const std::exception& e)
    {
      std::string msg = fmt::format("Failed to remove file at path '{}'. Error: '{}'", filepath.string(), e.what());
      std::cout << msg << '\n';
    }
  }

  hid_t fileId = H5I_INVALID_HID;
  {
    const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    const auto fapl = MakeFaplLocked();
    fileId = H5Fcreate(filepath.string().c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, SFaplConfigurator ? fapl.get() : H5P_DEFAULT);
  }
  if(fileId > 0)
  {
    return {filepath, fileId};
  }
  return {};
}

FileIO FileIO::AppendFile(const std::filesystem::path& filepath)
{
  // The constructor does not call HDF5. Lock only the property list and the H5Fopen call.
  hid_t fileId = H5I_INVALID_HID;
  {
    std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    const auto fapl = MakeFaplLocked();
    fileId = H5Fopen(filepath.string().c_str(), H5F_ACC_RDWR, SFaplConfigurator ? fapl.get() : H5P_DEFAULT);
  }
  return {filepath, fileId};
}

FileIO::FileIO(const std::filesystem::path& filepath, hid_t fileId)
{
  setFilePath(filepath);
  m_FileId = FileIdHandle{fileId};
}

FileIO& FileIO::operator=(FileIO&& rhs) noexcept
{
  if(this != &rhs)
  {
    closeUnchecked();
    m_FileId = std::move(rhs.m_FileId);
    GroupIO::operator=(std::move(rhs));
  }
  return *this;
}

FileIO::~FileIO() noexcept
{
  closeUnchecked();
}

void FileIO::closeUnchecked() noexcept
{
  // An empty wrapper returns without locking, so it can be destroyed inside a block that already holds support::ApiLock().
  if(m_FileId.isValid())
  {
    const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    static_cast<void>(m_FileId.close());
  }
}

hid_t FileIO::open() const
{
  if(isOpen())
  {
    return getId();
  }
  // Resolve the path before the non-recursive HDF5 lock.
  const std::string pathStr = getFilePath().string();
  hid_t id = H5I_INVALID_HID;
  {
    std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    id = H5Fopen(pathStr.c_str(), H5F_ACC_RDWR, H5P_DEFAULT);
  }
  storeId(id);
  return id;
}

hid_t FileIO::storedId() const
{
  return m_FileId.get();
}

void FileIO::storeId(hid_t id) const
{
  static_cast<void>(m_FileId.release());
  m_FileId = FileIdHandle{id};
}

Result<> FileIO::close()
{
  if(!m_FileId.isValid())
  {
    return {};
  }
  // The holder check and the close form one critical section, so no other thread can open an object in the file in between.
  std::string holderCause;
  herr_t status = 0;
  {
    const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    holderCause = DescribeOtherFileHoldersLocked(m_FileId.get());
    if(holderCause.empty())
    {
      status = m_FileId.close();
    }
  }
  if(!holderCause.empty())
  {
    return MakeErrorResult(-20623, fmt::format("The HDF5 file '{}' was not closed because {}. Close every group, dataset and attribute in the file first.", getFilePath().string(), holderCause));
  }
  if(status < 0)
  {
    return MakeErrorResult(-20620, fmt::format("Cannot close HDF5 file '{}'. Its contents on disk may be incomplete. Check the free disk space and write the file again.", getFilePath().string()));
  }
  return {};
}

std::string FileIO::getName() const
{
  if(!isValid())
  {
    return "";
  }
  return getFilePath().filename().string();
}

std::string FileIO::getNamePath() const
{
  return "";
}

std::string FileIO::getObjectPath() const
{
  return "";
}

#if 0
usize FileIO::getNumAttributes() const
{
  auto file = HighFive::File(getFilePath().string(), HighFive::File::ReadOnly);
  return file.getNumberAttributes();
}

std::vector<std::string> FileIO::getAttributeNames() const
{
  auto file = HighFive::File(getFilePath().string(), HighFive::File::ReadOnly);
  return file.listAttributeNames();
}

void FileIO::deleteAttribute(const std::string& name)
{
  auto file = HighFive::File(getFilePath().string(), HighFive::File::ReadWrite);
  file.deleteAttribute(name);
}
#endif

#if 0
bool FileIO::isGroup(const std::string& childName) const
{
  if(!isValid())
  {
    return false;
  }

  if(!m_File->exist(childName))
  {
    return false;
  }
  return m_File->getObjectType(childName) == ObjectType::Group;
}

bool FileIO::isDataset(const std::string& childName) const
{
  if(!isValid())
  {
    return false;
  }

  if(!m_File->exist(childName))
  {
    return false;
  }
  return m_File->getObjectType(childName) == ObjectType::Dataset;
}
#endif

#if 0
Result<GroupIO> FileIO::createGroup(const std::string& childName)
{
  if(!isValid())
  {
    std::string ss = fmt::format("Cannot create Group '{}' as the current HDF5 FileIO is not valid.", childName);
    return MakeErrorResult<GroupIO>(-704, ss);
  }
  hid_t groupId = -1;
  if(isGroup(childName))
  {
    groupId = H5Gopen(getId(), childName.c_str(), H5P_DEFAULT);
  }
  else if (!exists(childName))
  {
    groupId = H5Gcreate(getId(), childName.c_str(), H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
  }
  if(groupId > 0)
  {
    return {GroupIO(*this, childName, groupId)};
  }

  std::string ss = fmt::format("Failed to create HDF5 group '{}' at path: ", childName, getObjectPath());
  return MakeErrorResult<GroupIO>(-722, ss);
}

std::shared_ptr<GroupIO> FileIO::createGroupPtr(const std::string& childName)
{
  if(!isValid())
  {
    return nullptr;
  }
  auto childGroup = m_File->createGroup(childName);
  return std::make_shared<GroupIO>(*this, std::move(childGroup), childName);
}
#endif

#if 0
Result<GroupIO> FileIO::openGroup(const std::string& name) const
{
  if(!isValid())
  {
    std::string ss = fmt::format("Cannot create Group '{}' as the current HDF5 FileIO is not valid.", name);
    return MakeErrorResult<GroupIO>(-804, ss);
  }
  if(!m_File->exist(name))
  {
    std::string ss = fmt::format("Cannot create Group '{}' as a child of that name does not exist.", name);
    return MakeErrorResult<GroupIO>(-805, ss);
  }
  if(m_File->exist(name) && !isGroup(name))
  {
    std::string ss = fmt::format("Cannot create Group '{}' as a child of that name already exists but is not the correct type.", name);
    return MakeErrorResult<GroupIO>(-806, ss);
  }

  auto childGroup = m_File->getGroup(name);
  return {GroupIO(const_cast<FileIO&>(*this), std::move(childGroup), name)};
}
#endif

#if 0
std::shared_ptr<GroupIO> FileIO::openGroupPtr(const std::string& name) const
{
  auto childGroup = m_File->getGroup(name);
  return std::make_shared<GroupIO>(const_cast<FileIO&>(*this), std::move(childGroup), name);
}
#endif
} // namespace nx::core::hdf5
