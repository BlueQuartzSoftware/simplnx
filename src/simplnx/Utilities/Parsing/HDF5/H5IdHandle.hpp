#pragma once

#include "simplnx/simplnx_export.hpp"

#include <hdf5.h>

#include <utility>

namespace nx::core::hdf5
{
#if SIMPLNX_BUILD_TESTS
/** @brief Fail the next checked close of this kind on the current thread. Pass H5I_BADID to disarm. */
SIMPLNX_EXPORT void FailNextIdCloseForTesting(H5I_type_t type) noexcept;

/** @brief Consume a matching fault before calling HDF5 so the handle retains a live id for retry. */
SIMPLNX_EXPORT bool ConsumeIdCloseFailureForTesting(hid_t id) noexcept;
#endif

/**
 * @brief Owns one HDF5 id and closes it with CloserT when the handle goes out of scope.
 *
 * The handle never takes support::ApiLock(). Hold the HDF5 lock whenever the handle closes its id in close(),
 * in closeAndRelease(), in move assignment or when the handle is destroyed.
 * @tparam CloserT Function object that closes the id and returns the HDF5 status.
 */
template <class CloserT>
class H5IdHandle
{
public:
  /** @brief Creates an empty handle. */
  H5IdHandle() noexcept = default;

  /**
   * @brief Takes ownership of an id.
   * @param id The id to own. A value of zero or less, such as the result of a failed HDF5 call, creates an empty handle.
   */
  explicit H5IdHandle(hid_t id) noexcept
  : m_Id(id > 0 ? id : H5I_INVALID_HID)
  {
  }

  /**
   * @brief Attempts one close of the owned id, if any, and discards the result. Call close() first when the result matters, for example after a write.
   * If this close fails and HDF5 keeps the id open, the id is given up without being closed.
   */
  ~H5IdHandle() noexcept
  {
    closeAndRelease();
  }

  /** @brief Copy construction is disabled because only one handle can own the id. */
  H5IdHandle(const H5IdHandle&) = delete;

  /** @brief Copy assignment is disabled because only one handle can own the id. */
  H5IdHandle& operator=(const H5IdHandle&) = delete;

  /**
   * @brief Takes ownership of the other handle's id.
   * @param other The handle to move from. It is left empty.
   */
  H5IdHandle(H5IdHandle&& other) noexcept
  : m_Id(other.release())
  {
  }

  /**
   * @brief Attempts one close of the current id, then takes ownership of the other handle's id.
   *
   * Move assignment cannot report a failed close. If HDF5 keeps the current id open after a failed close, that id
   * is given up without being closed. Call close() first and check its status when the result matters.
   * @param other The handle to move from. It is left empty. Assigning a handle to itself keeps its id.
   * @return This handle.
   */
  H5IdHandle& operator=(H5IdHandle&& other) noexcept
  {
    if(this != &other)
    {
      closeAndRelease();
      m_Id = other.release();
    }
    return *this;
  }

  /**
   * @brief Checks whether the handle owns an id.
   * @return True if it owns an id.
   */
  bool isValid() const noexcept
  {
    return m_Id > 0;
  }

  /**
   * @brief Returns the owned id and keeps ownership.
   * @return The id, or H5I_INVALID_HID if the handle is empty.
   */
  hid_t get() const noexcept
  {
    return m_Id;
  }

  /**
   * @brief Gives up ownership without closing the id. The caller then owns the id and must close it.
   * @return The id, or H5I_INVALID_HID if the handle is empty.
   */
  hid_t release() noexcept
  {
    return std::exchange(m_Id, H5I_INVALID_HID);
  }

  /**
   * @brief Closes the owned id now.
   *
   * The handle is left empty when the close succeeds, and also when it fails but HDF5 has released the id anyway.
   * When the close fails and the id is still valid (for example H5Fclose() with H5F_CLOSE_SEMI while an object in
   * the file is open), the handle keeps the id, so a later close() or the destructor can still release it.
   * After a write, check the close status before publishing the data. If a failed close leaves this handle
   * empty, calling close() again cannot recover the write.
   * @pre The caller holds support::ApiLock() when the handle owns an id.
   * @return The HDF5 close status, which is negative on failure, or zero if the handle was already empty.
   */
  herr_t close() noexcept
  {
    if(!isValid())
    {
      return 0;
    }
#if SIMPLNX_BUILD_TESTS
    if(ConsumeIdCloseFailureForTesting(m_Id))
    {
      return -1;
    }
#endif
    const herr_t status = CloserT{}(m_Id);
    if(status < 0 && H5Iis_valid(m_Id) > 0)
    {
      return status;
    }
    m_Id = H5I_INVALID_HID;
    return status;
  }

  /**
   * @brief Attempts one close and gives up ownership even if HDF5 leaves the id open.
   * @pre The caller holds support::ApiLock() when the handle owns an id.
   */
  void closeAndRelease() noexcept
  {
    if(isValid())
    {
      static_cast<void>(CloserT{}(release()));
    }
  }

private:
  hid_t m_Id = H5I_INVALID_HID;
};

/** @brief Closes HDF5 dataset ids. */
struct DatasetCloser
{
  /**
   * @brief Closes a dataset id.
   * @param id The id to close.
   * @return The H5Dclose() status.
   */
  herr_t operator()(hid_t id) const noexcept
  {
    return H5Dclose(id);
  }
};

/** @brief Closes HDF5 dataspace ids. */
struct DataspaceCloser
{
  /**
   * @brief Closes a dataspace id.
   * @param id The id to close.
   * @return The H5Sclose() status.
   */
  herr_t operator()(hid_t id) const noexcept
  {
    return H5Sclose(id);
  }
};

/** @brief Closes HDF5 datatype ids. */
struct DatatypeCloser
{
  /**
   * @brief Closes a datatype id.
   * @param id The id to close.
   * @return The H5Tclose() status.
   */
  herr_t operator()(hid_t id) const noexcept
  {
    return H5Tclose(id);
  }
};

/** @brief Closes HDF5 attribute ids. */
struct AttributeCloser
{
  /**
   * @brief Closes an attribute id.
   * @param id The id to close.
   * @return The H5Aclose() status.
   */
  herr_t operator()(hid_t id) const noexcept
  {
    return H5Aclose(id);
  }
};

/** @brief Closes HDF5 group ids. */
struct GroupCloser
{
  /**
   * @brief Closes a group id.
   * @param id The id to close.
   * @return The H5Gclose() status.
   */
  herr_t operator()(hid_t id) const noexcept
  {
    return H5Gclose(id);
  }
};

/** @brief Closes HDF5 file ids. */
struct FileCloser
{
  /**
   * @brief Closes a file id.
   * @param id The id to close.
   * @return The H5Fclose() status.
   */
  herr_t operator()(hid_t id) const noexcept
  {
    return H5Fclose(id);
  }
};

/** @brief Closes HDF5 property list ids. */
struct PropertyListCloser
{
  /**
   * @brief Closes a property list id.
   * @param id The id to close.
   * @return The H5Pclose() status.
   */
  herr_t operator()(hid_t id) const noexcept
  {
    return H5Pclose(id);
  }
};

/** @brief Owns an HDF5 dataset id and closes it with H5Dclose(). */
class DatasetIdHandle final : public H5IdHandle<DatasetCloser>
{
public:
  using H5IdHandle<DatasetCloser>::H5IdHandle;
};

/** @brief Owns an HDF5 dataspace id and closes it with H5Sclose(). */
class DataspaceIdHandle final : public H5IdHandle<DataspaceCloser>
{
public:
  using H5IdHandle<DataspaceCloser>::H5IdHandle;
};

/** @brief Owns an HDF5 datatype id and closes it with H5Tclose(). */
class DatatypeIdHandle final : public H5IdHandle<DatatypeCloser>
{
public:
  using H5IdHandle<DatatypeCloser>::H5IdHandle;
};

/** @brief Owns an HDF5 attribute id and closes it with H5Aclose(). */
class AttributeIdHandle final : public H5IdHandle<AttributeCloser>
{
public:
  using H5IdHandle<AttributeCloser>::H5IdHandle;
};

/** @brief Owns an HDF5 group id and closes it with H5Gclose(). */
class GroupIdHandle final : public H5IdHandle<GroupCloser>
{
public:
  using H5IdHandle<GroupCloser>::H5IdHandle;
};

/** @brief Owns an HDF5 file id and closes it with H5Fclose(). */
class FileIdHandle final : public H5IdHandle<FileCloser>
{
public:
  using H5IdHandle<FileCloser>::H5IdHandle;
};

/** @brief Owns an HDF5 property list id and closes it with H5Pclose(). */
class PropertyListIdHandle final : public H5IdHandle<PropertyListCloser>
{
public:
  using H5IdHandle<PropertyListCloser>::H5IdHandle;
};
} // namespace nx::core::hdf5
