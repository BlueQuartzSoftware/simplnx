#include "FileIO.hpp"

#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"

#include <fmt/format.h>

#include <H5Ppublic.h>

#include <atomic>
#include <functional>
#include <mutex>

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
 * @return H5P_DEFAULT when no hook exists. Otherwise, returns an identifier that the caller must close.
 * @pre The caller holds support::ApiLock(). The hook can call raw HDF5 functions, but it must not call a wrapper that acquires this non-recursive lock.
 */
hid_t MakeFaplId()
{
  if(!SFaplConfigurator)
  {
    return H5P_DEFAULT;
  }
  hid_t faplId = H5Pcreate(H5P_FILE_ACCESS);
  SFaplConfigurator(faplId);
  return faplId;
}

/**
 * @brief Closes a file-access property list that MakeFaplId() created.
 * @param faplId Identifies the property list. H5P_DEFAULT does not require a close operation.
 * @pre The caller holds support::ApiLock().
 */
void CloseFaplId(hid_t faplId)
{
  if(faplId != H5P_DEFAULT)
  {
    H5Pclose(faplId);
  }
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
    std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    hid_t faplId = MakeFaplId();
    fileId = H5Fopen(filepath.string().c_str(), H5F_ACC_RDONLY, faplId);
    CloseFaplId(faplId);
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
    std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    hid_t faplId = MakeFaplId();
    fileId = H5Fcreate(filepath.string().c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, faplId);
    CloseFaplId(faplId);
  }
  if(fileId > 0)
  {
    return {filepath, fileId};
  }
  return {};
}

FileIO FileIO::AppendFile(const std::filesystem::path& filepath)
{
  // The constructor does not call HDF5. Lock only the H5Fopen call.
  hid_t fileId = H5I_INVALID_HID;
  {
    std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    fileId = H5Fopen(filepath.string().c_str(), H5F_ACC_RDWR, H5P_DEFAULT);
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
    static_cast<void>(FileIO::close());
    m_FileId = std::move(rhs.m_FileId);
    GroupIO::operator=(std::move(rhs));
  }
  return *this;
}

FileIO::~FileIO() noexcept
{
  static_cast<void>(FileIO::close());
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
  // Check the stored id before the non-recursive lock. This also serializes
  // destruction with other HDF5 calls.
  if(m_FileId.isValid())
  {
    herr_t status = 0;
    {
      std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
      status = m_FileId.close();
    }
    if(status < 0)
    {
      return MakeErrorResult(-20620, fmt::format("Cannot close HDF5 file '{}'.", getFilePath().string()));
    }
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
