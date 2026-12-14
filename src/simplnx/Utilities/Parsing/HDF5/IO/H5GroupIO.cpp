#include "H5GroupIO.hpp"
#include "H5ObjectIO.hpp"

#include "simplnx/Utilities/Parsing/HDF5/H5ErrorPrintingGuard.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5DatasetIO.hpp"

#include <H5Apublic.h>
#include <H5Dpublic.h>
#include <H5Gpublic.h>
#include <H5Opublic.h>
#include <H5public.h>

#include <fmt/format.h>

#include <iostream>
#include <mutex>
#include <string>

#if SIMPLNX_BUILD_TESTS
#include <new>
#include <optional>

namespace
{
thread_local std::optional<std::string> SGroupConstructionFailureName;

/**
 * @brief Injects an allocation failure immediately before the base wrapper copies its name.
 * @param groupName Supplies the constructor's borrowed child name.
 * @return The unchanged name for the base constructor.
 * @throws std::bad_alloc When the calling thread selects this group name.
 */
std::string CheckGroupConstructionForTesting(const std::string& groupName)
{
  if(SGroupConstructionFailureName.has_value() && SGroupConstructionFailureName.value() == groupName)
  {
    SGroupConstructionFailureName.reset();
    throw std::bad_alloc{};
  }
  return groupName;
}
} // namespace
#endif

namespace nx::core::hdf5
{
#if SIMPLNX_BUILD_TESTS
void FailNextGroupConstructionForTesting(const std::string& groupName)
{
  SGroupConstructionFailureName = groupName;
}

void ResetGroupConstructionFailureForTesting() noexcept
{
  SGroupConstructionFailureName.reset();
}
#endif

/**
 * @brief Opens an existing group or creates a missing group.
 * @param parentId Identifies the parent object. It must remain valid.
 * @param groupName Identifies the child group.
 * @return Open group identifier, or a negative HDF5 identifier on failure.
 * @pre The caller does not hold support::ApiLock().
 */
static IdType GetGroupId(IdType parentId, const std::string& groupName)
{
  // Keep the probe and its dependent open or create operation atomic to HDF5 callers.
  std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());

  herr_t status = -1;
  {
    const H5ErrorPrintingGuard printingGuard;
    status = H5Gget_objinfo(parentId, groupName.c_str(), false, nullptr);
  }

  if(status == 0)
  {
    return H5Gopen(parentId, groupName.c_str(), H5P_DEFAULT);
  }

  return H5Gcreate(parentId, groupName.c_str(), H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT);
}

H5GroupIO::H5GroupIO() = default;

H5GroupIO::H5GroupIO(hid_t parentId, const std::string& groupName, hid_t groupId)
#if SIMPLNX_BUILD_TESTS
: H5ContainerIO(parentId, CheckGroupConstructionForTesting(groupName))
#else
: H5ContainerIO(parentId, groupName)
#endif
, m_GroupId(groupId)
{
}

H5GroupIO& H5GroupIO::operator=(H5GroupIO&& other) noexcept
{
  if(this != &other)
  {
    closeUnchecked();
    m_GroupId = std::move(other.m_GroupId);
    H5ContainerIO::operator=(std::move(other));
  }
  return *this;
}

H5GroupIO::~H5GroupIO() noexcept
{
  closeUnchecked();
}

hid_t H5GroupIO::open() const
{
  if(isOpen())
  {
    return getId();
  }
  // Resolve wrapper state before the non-recursive HDF5 lock.
  const hid_t parentId = getParentId();
  const std::string namePath = getNamePath();
  hid_t id = H5I_INVALID_HID;
  {
    std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    id = H5Gopen(parentId, namePath.c_str(), H5P_DEFAULT);
  }
  storeId(id);
  return id;
}

hid_t H5GroupIO::storedId() const
{
  return m_GroupId.get();
}

void H5GroupIO::storeId(hid_t id) const
{
  static_cast<void>(m_GroupId.release());
  m_GroupId = GroupIdHandle{id};
}

void H5GroupIO::closeUnchecked() noexcept
{
  if(m_GroupId.isValid())
  {
    const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    m_GroupId.closeAndRelease();
  }
}

Result<> H5GroupIO::close()
{
  if(m_GroupId.isValid())
  {
    herr_t status = 0;
    {
      std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
      status = m_GroupId.close();
    }
    if(status < 0)
    {
      return MakeErrorResult(-20621, fmt::format("Cannot close HDF5 group '{}'.", getNamePath()));
    }
  }
  return {};
}

} // namespace nx::core::hdf5
