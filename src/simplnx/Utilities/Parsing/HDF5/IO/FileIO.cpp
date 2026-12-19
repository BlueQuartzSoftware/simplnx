#include "FileIO.hpp"

#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"

#include <fmt/format.h>
#include <fmt/std.h> // IWYU pragma: keep (filesystem path formatter)

#include <H5Ppublic.h>

#include <atomic>
#include <functional>
#include <iostream>
#include <mutex>

namespace fs = std::filesystem;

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
FileIO FileIO::ReadFile(const fs::path& filepath)
{
  SReadOpenCount++;
  // Convert before allocating a property list. Name conversion can throw on Windows.
  const std::string pathText = filepath.string();
  hid_t fileId = H5I_INVALID_HID;
  {
    std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    hid_t faplId = MakeFaplId();
    fileId = H5Fopen(pathText.c_str(), H5F_ACC_RDONLY, faplId);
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

FileIO FileIO::WriteFile(const fs::path& filepath)
{
  const std::string pathText = filepath.string();
  // Filesystem calls do not use HDF5. Keep them outside the HDF5 critical section.
  if(fs::exists(filepath))
  {
    try
    {
      fs::remove(filepath);
    } catch(const std::exception& e)
    {
      std::string msg = fmt::format("Failed to remove file at path '{}'. Error: '{}'", filepath, e.what());
      std::cout << msg << '\n';
    }
  }

  hid_t fileId = H5I_INVALID_HID;
  {
    std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    hid_t faplId = MakeFaplId();
    fileId = H5Fcreate(pathText.c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, faplId);
    CloseFaplId(faplId);
  }
  if(fileId > 0)
  {
    return {filepath, fileId};
  }
  return {};
}

FileIO FileIO::AppendFile(const fs::path& filepath)
{
  const std::string pathText = filepath.string();
  hid_t fileId = H5I_INVALID_HID;
  {
    std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    fileId = H5Fopen(pathText.c_str(), H5F_ACC_RDWR, H5P_DEFAULT);
  }
  return {filepath, fileId};
}

FileIO::FileIO(const fs::path& filepath, hid_t fileId)

{
  setFilePath(filepath);
  setId(fileId);
}

FileIO::~FileIO() noexcept
{
  FileIO::close();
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
  setId(id);
  return id;
}

void FileIO::close()
{
  // Resolve the identifier before the non-recursive lock. This also serializes
  // destruction with other HDF5 calls.
  if(isOpen())
  {
    const hid_t selfId = getId();
    {
      std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
      H5Fclose(selfId);
    }
    setId(0);
  }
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

} // namespace nx::core::hdf5
