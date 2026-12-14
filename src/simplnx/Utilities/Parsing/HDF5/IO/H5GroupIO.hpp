#pragma once

#include "simplnx/Utilities/Parsing/HDF5/H5IdHandle.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5ContainerIO.hpp"

#include <H5Gpublic.h>
#include <H5Ppublic.h>

#include <fmt/format.h>

#include <string>

namespace nx::core::hdf5
{
#if SIMPLNX_BUILD_TESTS
/**
 * @brief Fails the next matching group construction on the calling thread before identifier adoption.
 * @param groupName Selects the exact child name whose construction throws std::bad_alloc.
 */
SIMPLNX_EXPORT void FailNextGroupConstructionForTesting(const std::string& groupName);

/**
 * @brief Clears the calling thread's pending group-construction failure.
 */
SIMPLNX_EXPORT void ResetGroupConstructionFailureForTesting() noexcept;
#endif

/**
 * @class H5GroupIO
 * @brief Owns or lazily opens one move-only HDF5 group identifier.
 *
 * Methods serialize HDF5 calls with the process-wide support::ApiLock(). The
 * lock is non-recursive, so methods resolve operations that can acquire the
 * lock before they enter a leaf HDF5 critical section. Concurrent access to
 * the same H5GroupIO object is not supported.
 */
class SIMPLNX_EXPORT H5GroupIO : public H5ContainerIO
{
public:
  /**
   * @brief Opens a group from an HDF5 file.
   * @param filepath Identifies the HDF5 file.
   * @param objectPath Identifies the group in the file.
   * @return Owning group wrapper, or null when the group cannot be opened.
   */
  static std::shared_ptr<H5GroupIO> Open(const std::filesystem::path& filepath, const std::string& objectPath);

  /**
   * @brief Constructs an invalid H5GroupIO.
   */
  H5GroupIO();

  H5GroupIO(const H5GroupIO& other) = delete;
  /** @brief Transfers the group metadata and identifier, leaving the source without ownership. */
  /** @brief Transfers the parent, path and group identifier. The source no longer owns the identifier. */
  H5GroupIO(H5GroupIO&& other) noexcept = default;

  H5GroupIO& operator=(const H5GroupIO& other) = delete;
  /**
   * @brief Closes the group this wrapper owns, then takes ownership of the other wrapper's group.
   * The terminal close gives up an id HDF5 refuses to close. Call close() first when the result matters.
   * Takes support::ApiLock() when a group is open, so do not call it while holding the HDF5 lock.
   * @param other The wrapper to move from. It is left empty unless assigned to itself.
   * @return This wrapper.
   */
  H5GroupIO& operator=(H5GroupIO&& other) noexcept;

  /**
   * @brief Attempts one locked group close and gives up any id HDF5 leaves open.
   */
  ~H5GroupIO() noexcept override;

  /**
   * @brief Closes the group and reports whether HDF5 closed it.
   * Takes support::ApiLock() when the group is open, so do not call it while holding the HDF5 lock.
   * @return Success, also when the group is already closed, or -20621 if HDF5 cannot close the group.
   */
  Result<> close() override;

protected:
  /**
   * @brief Prepares wrapper metadata and adopts the supplied group identifier.
   * @param parentId Identifies the parent object. It must outlive this wrapper.
   * @param groupName Stores the child name relative to the parent.
   * @param groupId Supplies the identifier to close, or H5I_INVALID_HID to prepare an unopened wrapper.
   */
  H5GroupIO(hid_t parentId, const std::string& groupName, hid_t groupId);

  /**
   * @brief Opens this group when it is not open.
   * @return Open group identifier, or a negative HDF5 identifier on failure.
   */
  hid_t open() const override;

  /** @copydoc H5ObjectIO::storedId() */
  hid_t storedId() const override;

  /** @copydoc H5ObjectIO::storeId() */
  void storeId(hid_t id) const override;

private:
  friend class H5ContainerIO;

  /** @brief Takes support::ApiLock() only for an owned group and gives up the id after one close attempt. */
  void closeUnchecked() noexcept;

  mutable GroupIdHandle m_GroupId;
};
} // namespace nx::core::hdf5
