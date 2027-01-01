#pragma once

#include "simplnx/Common/Result.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/IO/HDF5/IOUtilities.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5FileIO.hpp"

#include <filesystem>
#include <map>
#include <set>
#include <string>

namespace nx::core
{
class DataStructure;
class DataFactoryManager;

namespace hdf5
{
class DataIOManager;
class H5ObjectIO;

/**
 * @class DataStructureWriter
 * @brief Serializes a DataStructure to HDF5 files and groups.
 *
 * The writer maps object identifiers to HDF5 paths. It uses hard links for
 * repeated objects and lets registered I/O managers override recovery writes.
 * Only importable objects become hard-link targets. A helper dataset such as
 * NeighborList counts is never recorded, so it cannot take the place of a
 * source object with the same identifier.
 * WriteFile rejects unresolved tuple shapes before replacing a file or creating
 * any groups. AppendFile checks only the selected subtree before updating the file.
 *
 * Geometry connectivity caches are not written. A cache is a DynamicListArray that an INodeGeometry1D references
 * as its vertex incidence (getElementContainingVertId()) or element neighbors (getElementNeighborsId()). Edge,
 * Triangle, Quad, Tetrahedral and Hexahedral geometries are INodeGeometry1D. findElementsContainingVert() and
 * findElementNeighbors() rebuild both caches from the geometry's vertex and element lists. Those index arrays are
 * written as usual.
 *
 * The file holds no cache and no hard link to one. It also holds no ID attribute for an omitted or unset
 * association. Each omitted or unset association reloads as std::nullopt. Associations to other object types remain
 * serialized. The caller's DataStructure is not changed. A DynamicListArray that no geometry references this way
 * still fails with error -5, because it has no IO factory.
 * The writer belongs to one write operation, so it is neither copied nor moved.
 */
class SIMPLNX_EXPORT DataStructureWriter
{
  using DataMapType = std::map<DataObject::IdType, std::string>;

public:
  DataStructureWriter();

  DataStructureWriter(const DataStructureWriter&) = delete;
  DataStructureWriter& operator=(const DataStructureWriter&) = delete;
  DataStructureWriter(DataStructureWriter&&) = delete;
  DataStructureWriter& operator=(DataStructureWriter&&) = delete;

  ~DataStructureWriter() noexcept;

  /**
   * @struct WriteOptions
   * @brief Defines HDF5 dataset encoding options.
   */
  struct WriteOptions
  {
    /**
     * @brief Requests an HDF5 deflate level.
     *
     * Zero does not request deflate. Levels one through nine request deflate.
     * Small arrays can still use the default contiguous layout.
     */
    int32 compression_level = 0;
  };

  /**
   * @brief Returns the configured write options.
   * @return Options reference owned by this writer.
   *
   * The reference remains valid until setWriteOptions() or writer destruction.
   */
  const WriteOptions& getWriteOptions() const noexcept;

  void setWriteOptions(const WriteOptions& options) noexcept;

  /**
   * @brief Writes a DataStructure to a new HDF5 file.
   * @param dataStructure Source data structure.
   * @param filepath Destination file path.
   * @return File-creation, write or close errors. -20620 or -20623 means the file did not close.
   * @post An existing file at filepath is truncated when the new file is created. dream3d::WriteFile() with a path
   * keeps the existing file until the write succeeded.
   */
  static Result<> WriteFile(const DataStructure& dataStructure, const std::filesystem::path& filepath);

  /**
   * @brief Writes a DataStructure to a new HDF5 file with options.
   * @param dataStructure Source data structure.
   * @param filepath Destination file path.
   * @param options Dataset encoding options.
   * @return File-creation, write or close errors. -20620 or -20623 means the file did not close.
   * @post An existing file at filepath is truncated when the new file is created. dream3d::WriteFile() with a path
   * keeps the existing file until the write succeeded.
   */
  static Result<> WriteFile(const DataStructure& dataStructure, const std::filesystem::path& filepath, const WriteOptions& options);

  static Result<> WriteFile(const DataStructure& dataStructure, H5FileIO& fileWriter);

  static Result<> WriteFile(const DataStructure& dataStructure, H5FileIO& fileWriter, const WriteOptions& options);

  /**
   * @brief Appends one top-level object to an HDF5 file.
   * @param filepath Destination file path.
   * @param dataStructure Source data structure.
   * @param dataPath Top-level object path.
   * @return File-open, write or close errors. -20620 or -20623 means the file did not close.
   */
  static Result<> AppendFile(const std::filesystem::path& filepath, const DataStructure& dataStructure, const DataPath& dataPath);

  /**
   * @brief Appends one top-level object to an HDF5 file.
   * @param filepath Destination file path.
   * @param dataStructure Source data structure.
   * @param dataPath Top-level object path.
   * @param options Dataset encoding options.
   * @return File-open, write or close errors. -20620 or -20623 means the file did not close.
   */
  static Result<> AppendFile(const std::filesystem::path& filepath, const DataStructure& dataStructure, const DataPath& dataPath, const WriteOptions& options);

  static Result<> AppendFile(H5FileIO& file, const DataStructure& dataStructure, const DataPath& dataPath);

  /**
   * @brief Appends one top-level object to an open HDF5 file with options.
   * @param file Open destination file.
   * @param dataStructure Source data structure.
   * @param dataPath Top-level object path.
   * @param options Dataset encoding options.
   * @return Validation or write errors.
   * @pre dataPath has exactly one component.
   *
   * The method copies the DataStructure and removes its connectivity caches
   * (see the class description) and the geometry associations that reference
   * them. It then retains only dataPath and renumbers it from the file's next
   * object identifier. It advances the file attribute before writing.
   * Appending a top-level cache returns a valid result and leaves the file
   * unchanged. Returns -18803 if a cache cannot be removed from the copy.
   */
  static Result<> AppendFile(H5FileIO& file, const DataStructure& dataStructure, const DataPath& dataPath, const WriteOptions& options);

  /**
   * @brief Writes an object under an HDF5 file or group.
   * @param dataObject Object to write.
   * @param parentGroup Destination HDF5 file or group.
   * @return Write or recovery-override errors.
   * @pre dataObject is non-null.
   *
   * The method first skips a connectivity cache that the last
   * writeDataStructure() call identified (see the class description). It
   * returns a valid result, and neither a hard link nor a recovery override
   * sees the cache. A repeated object becomes an HDF5 hard link.
   * Recovery writers can replace
   * disk-backed arrays with placeholder datasets and backing metadata. The
   * normal type factory writes objects that no override handles.
   *
   * Use one writer for one structure and one output file, and pass objects
   * that the structure owns. Some other write sequences can save wrong data
   * (simplnx#2123).
   */
  Result<> writeDataObject(const DataObject* dataObject, H5ContainerIO& parentGroup);

  /**
   * @brief Writes ObjectType, ObjectId and Importable before registering an object for hard links.
   * @param dataObject Source of the type and identifier.
   * @param objectWriter Open group or dataset that receives the attributes.
   * @param importable Whether the reader should import this object into the data structure.
   * @return The first failed attribute write or close and any accumulated warnings.
   *
   * A failed write leaves the identifier map unchanged. Auxiliary datasets such as
   * neighbor counts have their own identifier space and are never link targets in this map.
   */
  [[nodiscard]] Result<> writeObjectAttributes(const DataObject& dataObject, H5ObjectIO& objectWriter, bool importable);

  [[nodiscard]] Result<> writeDataMap(const DataMap& dataMap, H5ContainerIO& parentGroup);

  /**
   * @brief Writes a data structure under an HDF5 file or group.
   * @param dataStructure Source data structure.
   * @param parentGroup Destination HDF5 file or group.
   * @return Group validation or write errors.
   *
   * The writer stores the next object identifier and identifies the
   * connectivity caches of dataStructure before writing the root map.
   */
  Result<> writeDataStructure(const DataStructure& dataStructure, H5ContainerIO& parentGroup);

  /**
   * @brief Tests whether an object is a connectivity cache that this writer omits.
   * @param objectId Object identifier in the DataStructure being written.
   * @return True for a cache identified by the last writeDataStructure() call.
   *
   * Geometry writers use this to leave out the ID attribute of an omitted cache.
   */
  bool isOmittedConnectivity(DataObject::IdType objectId) const;

protected:
  /**
   * @brief Writes a hard link to an existing object path.
   * @param dataObject Object with a mapped HDF5 path.
   * @param parentGroup Destination HDF5 file or group.
   * @return Link-creation errors.
   * @pre dataObject has a path in this writer's identifier map.
   *
   * NeighborList links also require their NumNeighbors companion link.
   */
  Result<> writeDataObjectLink(const DataObject* dataObject, H5ContainerIO& parentGroup);

  bool hasDataBeenWritten(const DataObject* targetObject) const;

  bool hasDataBeenWritten(DataObject::IdType targetId) const;

  std::string getPathForObjectId(DataObject::IdType objectId) const;

  /**
   * @brief Returns the parent path for a written object identifier.
   * @param objectId Object identifier.
   * @return Parent HDF5 path, an empty string when absent, or the full stored
   * path when that path has no slash.
   * @pre The stored path contains a slash when a parent path is required.
   */
  std::string getParentPathForObjectId(DataObject::IdType objectId) const;

  std::string getPathForObjectSibling(DataObject::IdType objectId, const std::string& siblingName) const;

  void clearIdMap();

private:
  WriteOptions m_WriteOptions;
  DataMapType m_IdMap;
  std::set<DataObject::IdType> m_OmittedConnectivityIds;
  std::shared_ptr<DataIOManager> m_IOManager;
};

namespace writer_detail
{
/** @brief Writes the HDF5 data group after the file writer has validated all tuple shapes. */
Result<> WriteResolvedDataStructure(const DataStructure& dataStructure, H5FileIO& fileWriter, const DataStructureWriter::WriteOptions& options);
} // namespace writer_detail

} // namespace hdf5
} // namespace nx::core
