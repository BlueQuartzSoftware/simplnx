#pragma once

#include <hdf5.h>

#include <utility>

namespace nx::core::hdf5
{
/**
 * @brief Owns an HDF5 id and closes it with CloserT. The caller manages any required HDF5 locking.
 */
template <class CloserT>
class H5IdHandle
{
public:
  /** @brief Creates an empty handle. */
  H5IdHandle() noexcept = default;

  /** @brief Takes ownership of an id that the caller must close. A nonpositive id creates an empty handle. */
  explicit H5IdHandle(hid_t id) noexcept
  : m_Id(id > 0 ? id : H5I_INVALID_HID)
  {
  }

  /** @brief Closes the owned id, if any, and discards the close result. */
  ~H5IdHandle() noexcept
  {
    close();
  }

  /** @brief Copy construction is disabled because only one handle can own the id. */
  H5IdHandle(const H5IdHandle&) = delete;

  /** @brief Copy assignment is disabled because only one handle can own the id. */
  H5IdHandle& operator=(const H5IdHandle&) = delete;

  /** @brief Takes ownership of the other handle's id and leaves that handle empty. */
  H5IdHandle(H5IdHandle&& other) noexcept
  : m_Id(other.release())
  {
  }

  /** @brief Closes the current id and takes ownership of the other handle's id. Self assignment keeps the id. */
  H5IdHandle& operator=(H5IdHandle&& other) noexcept
  {
    if(this != &other)
    {
      close();
      m_Id = other.release();
    }
    return *this;
  }

  /** @brief Returns true if the handle owns an id. */
  bool isValid() const noexcept
  {
    return m_Id > 0;
  }

  /** @brief Returns the owned id, or H5I_INVALID_HID if the handle is empty. */
  hid_t get() const noexcept
  {
    return m_Id;
  }

  /** @brief Returns the id to the caller and leaves the handle empty without closing the id. */
  hid_t release() noexcept
  {
    return std::exchange(m_Id, H5I_INVALID_HID);
  }

  /** @brief Empties the handle and returns the result of closing its id, or zero if it was already empty. */
  herr_t close() noexcept
  {
    return isValid() ? CloserT{}(release()) : 0;
  }

private:
  hid_t m_Id = H5I_INVALID_HID;
};

/** @brief Closes HDF5 dataset ids. */
struct DatasetCloser
{
  /** @brief Closes the dataset and returns the HDF5 status. */
  herr_t operator()(hid_t id) const noexcept
  {
    return H5Dclose(id);
  }
};

/** @brief Closes HDF5 dataspace ids. */
struct DataspaceCloser
{
  /** @brief Closes the dataspace and returns the HDF5 status. */
  herr_t operator()(hid_t id) const noexcept
  {
    return H5Sclose(id);
  }
};

/** @brief Closes HDF5 datatype ids. */
struct DatatypeCloser
{
  /** @brief Closes the datatype and returns the HDF5 status. */
  herr_t operator()(hid_t id) const noexcept
  {
    return H5Tclose(id);
  }
};

/** @brief Closes HDF5 attribute ids. */
struct AttributeCloser
{
  /** @brief Closes the attribute and returns the HDF5 status. */
  herr_t operator()(hid_t id) const noexcept
  {
    return H5Aclose(id);
  }
};

/** @brief Closes HDF5 group ids. */
struct GroupCloser
{
  /** @brief Closes the group and returns the HDF5 status. */
  herr_t operator()(hid_t id) const noexcept
  {
    return H5Gclose(id);
  }
};

/** @brief Closes HDF5 file ids. */
struct FileCloser
{
  /** @brief Closes the file and returns the HDF5 status. */
  herr_t operator()(hid_t id) const noexcept
  {
    return H5Fclose(id);
  }
};

/** @brief Closes HDF5 property list ids. */
struct PropertyListCloser
{
  /** @brief Closes the property list and returns the HDF5 status. */
  herr_t operator()(hid_t id) const noexcept
  {
    return H5Pclose(id);
  }
};

/** @brief Owns an HDF5 dataset id. */
class DatasetIdHandle final : public H5IdHandle<DatasetCloser>
{
public:
  using H5IdHandle<DatasetCloser>::H5IdHandle;
};
/** @brief Owns an HDF5 dataspace id. */
class DataspaceIdHandle final : public H5IdHandle<DataspaceCloser>
{
public:
  using H5IdHandle<DataspaceCloser>::H5IdHandle;
};
/** @brief Owns an HDF5 datatype id. */
class DatatypeIdHandle final : public H5IdHandle<DatatypeCloser>
{
public:
  using H5IdHandle<DatatypeCloser>::H5IdHandle;
};
/** @brief Owns an HDF5 attribute id. */
class AttributeIdHandle final : public H5IdHandle<AttributeCloser>
{
public:
  using H5IdHandle<AttributeCloser>::H5IdHandle;
};
/** @brief Owns an HDF5 group id. */
class GroupIdHandle final : public H5IdHandle<GroupCloser>
{
public:
  using H5IdHandle<GroupCloser>::H5IdHandle;
};
/** @brief Owns an HDF5 file id. */
class FileIdHandle final : public H5IdHandle<FileCloser>
{
public:
  using H5IdHandle<FileCloser>::H5IdHandle;
};
/** @brief Owns an HDF5 property list id. */
class PropertyListIdHandle final : public H5IdHandle<PropertyListCloser>
{
public:
  using H5IdHandle<PropertyListCloser>::H5IdHandle;
};
} // namespace nx::core::hdf5
