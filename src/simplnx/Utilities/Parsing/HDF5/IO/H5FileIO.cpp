#include "H5FileIO.hpp"

#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"

#include <fmt/format.h>
#include <fmt/std.h> // IWYU pragma: keep (filesystem path formatter)

#include <H5Ppublic.h>

#include <atomic>
#include <functional>
#include <mutex>
#include <string>

namespace
{
// Tests use this process-wide count to verify cached preflight paths without
// timing assertions. ReadFile() can run on preflight worker threads.
// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables) The atomic counter tracks opens and the API mutex protects the shared file-access hook.
std::atomic<nx::core::uint64> SReadOpenCount{0};

// Tests can configure a file-access property list to simulate I/O latency.
// Production leaves this hook empty and uses H5P_DEFAULT.
std::function<void(hid_t)> SFaplConfigurator;
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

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
H5FileIO H5FileIO::ReadFile(const std::filesystem::path& filepath)
{
  SReadOpenCount++;
  // Convert before allocating a property list. Name conversion can throw on Windows.
  const std::string pathText = filepath.string();
  // Keep the property-list lifecycle and file open in one HDF5 critical section.
  H5FileIO file;
  file.setFilePath(filepath);
  {
    const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    const auto fapl = MakeFaplLocked();
    file.m_FileId = FileIdHandle{H5Fopen(pathText.c_str(), H5F_ACC_RDONLY, SFaplConfigurator ? fapl.get() : H5P_DEFAULT)};
  }
  return file;
}

uint64 H5FileIO::GetReadOpenCount()
{
  return SReadOpenCount.load();
}

void H5FileIO::ResetReadOpenCount()
{
  SReadOpenCount.store(0);
}

void H5FileIO::SetFaplConfigurator(std::function<void(hid_t)> configurator)
{
  std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  SFaplConfigurator = std::move(configurator);
}

H5FileIO H5FileIO::WriteFile(const std::filesystem::path& filepath)
{
  const std::string pathText = filepath.string();
  // Filesystem calls do not use HDF5. Keep them outside the HDF5 critical section.
  if(std::filesystem::exists(filepath))
  {
    try
    {
      std::filesystem::remove(filepath);
    } catch(const std::exception& e)
    {
      std::string msg = fmt::format("Failed to remove file at path '{}'. Error: '{}'", filepath, e.what());
      std::cout << msg << '\n';
    }
  }

  H5FileIO file;
  file.setFilePath(filepath);
  {
    const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    const auto fapl = MakeFaplLocked();
    file.m_FileId = FileIdHandle{H5Fcreate(pathText.c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, SFaplConfigurator ? fapl.get() : H5P_DEFAULT)};
  }
  return file;
}

H5FileIO H5FileIO::AppendFile(const std::filesystem::path& filepath)
{
  // Prepare the path before HDF5 acquires the file id.
  const std::string pathText = filepath.string();
  H5FileIO file;
  file.setFilePath(filepath);
  {
    std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    const auto fapl = MakeFaplLocked();
    file.m_FileId = FileIdHandle{H5Fopen(pathText.c_str(), H5F_ACC_RDWR, SFaplConfigurator ? fapl.get() : H5P_DEFAULT)};
  }
  return file;
}

H5FileIO::H5FileIO(const std::filesystem::path& filepath, hid_t fileId)
{
  setFilePath(filepath);
  m_FileId = FileIdHandle{fileId};
}

H5FileIO& H5FileIO::operator=(H5FileIO&& rhs) noexcept
{
  if(this != &rhs)
  {
    closeUnchecked();
    m_FileId = std::move(rhs.m_FileId);
    H5ContainerIO::operator=(std::move(rhs));
  }
  return *this;
}

H5FileIO::~H5FileIO() noexcept
{
  closeUnchecked();
}

void H5FileIO::closeUnchecked() noexcept
{
  // An empty wrapper returns without locking, so it can be destroyed inside a block that already holds support::ApiLock().
  if(m_FileId.isValid())
  {
    const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    m_FileId.closeAndRelease();
  }
}

hid_t H5FileIO::open() const
{
  // Only the factories can acquire a file. A closed or released file stays empty.
  return storedId();
}

hid_t H5FileIO::storedId() const
{
  return m_FileId.get();
}

hid_t H5FileIO::releaseId() noexcept
{
  return m_FileId.release();
}

Result<> H5FileIO::close()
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
    return MakeErrorResult(-20623, fmt::format("The HDF5 file '{}' was not closed because {}. Close every group, dataset and attribute in the file first.", getFilePath(), holderCause));
  }
  if(status < 0)
  {
    return MakeErrorResult(-20620, fmt::format("Cannot close HDF5 file '{}'. Its contents on disk may be incomplete. Check the free disk space and write the file again.", getFilePath()));
  }
  return {};
}

std::string H5FileIO::getName() const
{
  if(!isValid())
  {
    return "";
  }
  return getFilePath().filename().string();
}

std::string H5FileIO::getNamePath() const
{
  return "";
}

std::string H5FileIO::getObjectPath() const
{
  return "";
}

} // namespace nx::core::hdf5
