#pragma once

#include "simplnx/Utilities/Parsing/HDF5/IO/H5ObjectIO.hpp"

namespace nx::core::hdf5
{
class H5DatasetIO;
class H5GroupIO;

/**
 * @brief Navigates the children of an HDF5 file or group using the id owned by the derived wrapper.
 * Do not use one wrapper from two threads at once.
 */
class SIMPLNX_EXPORT H5ContainerIO : public H5ObjectIO
{
public:
  H5ContainerIO(const H5ContainerIO&) = delete;
  H5ContainerIO& operator=(const H5ContainerIO&) = delete;
  /** @brief Runs after the derived wrapper has closed its id. H5ContainerIO owns no id. */
  ~H5ContainerIO() noexcept override = default;

  /**
   * @brief Opens an existing child group.
   * @param name Identifies the child group.
   * @return Owning child wrapper, or an invalid wrapper on failure.
   *
   * The method prepares wrapper metadata before opening the child group.
   */
  H5GroupIO openGroup(const std::string& name) const;

  /**
   * @brief Gets a lazy wrapper for an existing child dataset.
   * @param name Identifies the child dataset.
   * @return Dataset wrapper, or an invalid wrapper when the child is not a dataset.
   */
  H5DatasetIO openDataset(const std::string& name) const;

  /**
   * @brief Opens an existing child group or creates a missing child group.
   * @param childName Identifies the child group.
   * @return Owning child wrapper, or an invalid wrapper on failure.
   *
   * An existing child of another HDF5 object type causes failure.
   * The method prepares wrapper metadata before opening or creating the child group.
   */
  H5GroupIO createGroup(const std::string& childName);

  /**
   * @brief Gets a lazy writer for an existing or missing child dataset.
   * @param childName Identifies the child dataset.
   * @return Dataset wrapper, or an invalid wrapper when an existing child has another type.
   *
   * This method does not create the physical dataset. A later dataset write
   * opens an existing dataset or creates a missing dataset with its type and shape.
   */
  H5DatasetIO openDataset(const std::string& childName);

  /**
   * @brief Gets a lazy wrapper for an existing child dataset.
   * @param childName Identifies the child dataset.
   * @return Dataset wrapper, or null when the child is not a dataset.
   */
  std::shared_ptr<H5DatasetIO> openDatasetPtr(const std::string& childName) const;

  /**
   * @brief Opens an existing child group.
   * @param childName Identifies the child group.
   * @return Owning child wrapper, or null on failure.
   */
  std::shared_ptr<H5GroupIO> openGroupPtr(const std::string& childName) const;

  /**
   * @brief Gets a lazy writer for a child dataset.
   * @param childName Identifies the child dataset.
   * @return Dataset wrapper, or an invalid wrapper when this container is invalid.
   *
   * The writer keeps the container path for diagnostics. A write opens the existing dataset or creates it if missing.
   */
  H5DatasetIO createDataset(const std::string& childName);

  /**
   * @brief Gets a shared lazy writer for a child dataset.
   * @param childName Identifies the child dataset.
   * @return Dataset wrapper, or null when this container is invalid.
   *
   * The writer keeps the container path for diagnostics. A write opens the existing dataset or creates it if missing.
   */
  std::shared_ptr<H5DatasetIO> createDatasetPtr(const std::string& childName);

  /**
   * @brief Creates a hard link in this container to an object under the parent id.
   * @param objectPath Identifies the source object. Its final path component becomes the link name.
   * @return Valid result on success. Returns an error for an empty path or an HDF5 failure.
   */
  Result<> createLink(const std::string& objectPath);

  /**
   * @brief Removes one attribute from this container when it exists.
   * @param name Identifies the attribute.
   * @return Valid when the attribute was absent or was removed. Returns -18801 when HDF5 cannot report whether the
   * attribute exists, for example on an invalid wrapper. Returns -18802 when HDF5 cannot remove it, for example in a
   * file opened read-only. Both messages name the attribute and this container's HDF5 path.
   *
   * Unlike H5ObjectIO::deleteAttribute(), this method reports every HDF5 failure. After a valid result, the attribute
   * is absent.
   */
  Result<> removeAttribute(const std::string& name);

  /**
   * @brief Gets the number of child objects.
   * @return Child count, or zero when this wrapper is invalid.
   */
  virtual usize getNumChildren() const;

  /**
   * @brief Gets the names of all child objects.
   * @return Child names, or an empty vector when this wrapper is invalid.
   */
  virtual std::vector<std::string> getChildNames() const;

  /**
   * @brief Gets one child name by its HDF5 index.
   * @param idx Selects a child in the range [0, getNumChildren()).
   * @return Child name.
   * @pre This wrapper is valid, the index is in range, and the name has at most 1023 bytes.
   *
   * The current API does not report HDF5 query failures or truncated names.
   */
  virtual std::string getChildNameByIdx(hsize_t idx) const;

  /**
   * @brief Tests whether a child is an HDF5 group.
   * @param childName Identifies the child.
   * @return True when the child is a group. Returns false for invalid wrappers and query failures.
   */
  virtual bool isGroup(const std::string& childName) const;

  /**
   * @brief Tests whether a child is an HDF5 dataset.
   * @param childName Identifies the child.
   * @return True when the child is a dataset. Returns false for invalid wrappers and query failures.
   */
  virtual bool isDataset(const std::string& childName) const;

  /**
   * @brief Tests whether a supported child object exists.
   * @param childName Identifies the child.
   * @return True for groups and datasets. Returns false for named datatypes and query failures.
   */
  bool exists(const std::string& childName) const;

  /**
   * @brief Gets the supported HDF5 object type of a child.
   * @param childName Identifies the child.
   * @return Group or Dataset when detected. Returns Unknown for other types and query failures.
   */
  ObjectType getObjectType(const std::string& childName) const;

protected:
  /** @brief Creates empty metadata for an unopened container. */
  H5ContainerIO() = default;
  /**
   * @brief Records the parent and child name.
   * @param parentId The borrowed id of the parent file or group.
   * @param name The child's name relative to its parent.
   */
  H5ContainerIO(hid_t parentId, std::string name);
  /** @brief Transfers metadata as part of a derived wrapper's move construction. */
  H5ContainerIO(H5ContainerIO&&) noexcept = default;
  /** @brief Transfers metadata as part of a derived wrapper's move assignment. */
  H5ContainerIO& operator=(H5ContainerIO&&) noexcept = default;
};
} // namespace nx::core::hdf5
