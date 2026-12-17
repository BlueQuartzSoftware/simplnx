#pragma once

#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/DataObject.hpp"
#include "simplnx/simplnx_export.hpp"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace nx::core
{
class DataStructure;
class DataPath;

/**
 * @class DataMap
 * @brief The DataMap class is used to handle lookup and storage of DataObjects
 * using the objects' ID values or names. The DataMap class is primarily used
 * within the BaseGroup and DataStructure classes as a consistent.
 */
class SIMPLNX_EXPORT DataMap
{
public:
  using IdType = uint64;
  using MapType = std::map<IdType, std::shared_ptr<DataObject>>;
  using iterator = typename MapType::iterator;
  using const_iterator = typename MapType::const_iterator;

  /**
   * @brief Constructs an empty DataMap.
   */
  DataMap();

  /**
   * @brief Creates a copy of the specified DataMap.
   * @param other The DataMap to copy from
   */
  DataMap(const DataMap& other);

  /**
   * @brief Constructs a new DataMap and moves the data from the target DataMap.
   * @param other The DataMap to move from
   */
  DataMap(DataMap&& other) noexcept;

  /**
   * @brief Destroys the DataMap, deleting the std::shared_ptrs that make up
   * the map. If the map had the last reference to a DataObject, that object
   * is destroyed.
   */
  ~DataMap();

  /**
   * @brief Copies each child under the destination parent in the data structure.
   * @param parentCopyPath Path to the destination parent.
   * @param mode Copy mode to pass to every descendant.
   * @return A map from each source identifier to its copy, or nullptr for a failed copy.
   */
  DataMap deepCopy(const DataPath& parentCopyPath, DataObject::CopyMode mode) const;

  /**
   * @brief Returns the number of items in the DataMap.
   * @return usize
   */
  usize getSize() const;

  /**
   * @brief Returns if the DataMap is empty (true) or has elements (false)
   * @return bool True if the DataMap is empty, false otherwise
   */
  bool empty() const;

  /**
   * @brief Attempts to insert the target DataObject into the map.
   * Returns true if it succeeded. Returns false otherwise.
   * @param obj
   * @return bool
   */
  bool insert(const std::shared_ptr<DataObject>& obj);

  /**
   * @brief Attempts to remove the target DataObject from the map.
   * Returns true if it succeeded. Returns false otherwise.
   * @param obj
   * @return bool
   */
  bool remove(DataObject* obj);

  /**
   * @brief Attempts to remove a DataObject with the target IdType from the map.
   * Returns true if it succeeded. Returns false otherwise.
   * @param identifier
   * @return bool
   */
  bool remove(IdType identifier);

  /**
   * @brief Attempts to remove a DataObject from the map using the target
   * iterator. Returns true if it succeeded. Returns false otherwise.
   * @param iter
   * @return bool
   */
  bool erase(const iterator& iter);

  /**
   * @brief Removes all DataObjects from the map.
   */
  void clear();

  /**
   * @brief Returns a vector of the IdTypes contained in the map.
   * @return std::vector<IdType>
   */
  std::vector<IdType> getKeys() const;

  /**
   * @brief Returns a vector of all the IdTypes contained in the map and its
   * contained groups.
   * @return std::vector<IdType>
   */
  std::vector<IdType> getAllKeys() const;

  /**
   * @brief Returns a map of Id and DataObjects in the map and its contained
   * groups.
   * @return std::map<IdType, std::weak_ptr<DataObject>>
   */
  std::map<IdType, std::weak_ptr<DataObject>> getAllItems() const;

  /**
   * @brief Returns a vector of the contained DataObject names.
   * @return std::vector<std::string>
   */
  std::vector<std::string> getNames() const;

  /**
   * @brief Returns a pointer to the DataObject with the specified IdType.
   * Returns nullptr if no DataObject is found.
   * @param key
   * @return DataObject*
   */
  DataObject* operator[](IdType key);

  /**
   * @brief Returns a const pointer to the DataObject with the specified IdType.
   * Returns nullptr if no DataObject is found.
   * @param key
   * @return const DataObject*
   */
  const DataObject* operator[](IdType key) const;

  /**
   * @brief Returns a pointer to the DataObject with the specified name.
   * Returns nullptr if no DataObject is found.
   * @param name
   * @return DataObject*
   */
  DataObject* operator[](const std::string& name);

  /**
   * @brief Returns a const pointer to the DataObject with the specified name.
   * Returns nullptr if no DataObject is found.
   * @param name
   * @return const DataObject*
   */
  const DataObject* operator[](const std::string& name) const;

  /**
   * @brief Returns a reference to the DataObject with the specified name.
   * Throws if no DataObject is found.
   * @param name
   * @return DataObject&
   */
  DataObject& at(const std::string& name);

  /**
   * @brief Returns a const reference to the DataObject with the specified name.
   * Throws if no DataObject is found.
   * @param name
   * @return const DataObject&
   */
  const DataObject& at(const std::string& name) const;

  /**
   * @brief Checks if the DataMap contains the specified IdType.
   * @param identifier
   * @return bool
   */
  bool contains(IdType identifier) const;

  /**
   * @brief Checks if the DataMap contains the specified DataObject.
   * @param obj
   * @return bool
   */
  bool contains(const DataObject* obj) const;

  /**
   * @brief Checks if the DataMap contains a DataObject with the specified name.
   * @param name
   * @return bool
   */
  bool contains(const std::string& name) const;

  /**
   * @brief Searches the DataMap for the target IdType.
   * @param identifier The ID to search for
   * @return Iterator An iterator to the found DataObject, or end() if not found
   */
  iterator find(IdType identifier);

  /**
   * @brief Searches the DataMap for the target IdType.
   *
   * Children are not expanded in this calculation.
   * @param identifier The ID to search for
   * @return ConstIterator A const iterator to the found DataObject, or end() if not found
   */
  const_iterator find(IdType identifier) const;

  /**
   * @brief Searches the DataMap for the target name.
   *
   * Children are not expanded in this calculation.
   * @param name The name to search for
   * @return Iterator An iterator to the found DataObject, or end() if not found
   */
  iterator find(const std::string& name);

  /**
   * @brief Searches the DataMap for the target name.
   *
   * Children are not expanded in this calculation.
   * @param name The name to search for
   * @return ConstIterator A const iterator to the found DataObject, or end() if not found
   */
  const_iterator find(const std::string& name) const;

  /**
   * @brief Sets a new DataStructure for all items in the DataMap.
   * @param dataStr Pointer to the DataStructure to assign to all items
   */
  void setDataStructure(DataStructure* dataStr);

  /**
   * @brief Returns an iterator to the beginning of the DataMap.
   *
   * Children are not expanded in this calculation.
   * @return Iterator
   */
  iterator begin();

  /**
   * @brief Returns an iterator to the end of the DataMap.
   * @return Iterator An iterator to the element following the last element
   */
  iterator end();

  /**
   * @brief Returns a const iterator to the beginning of the DataMap.
   *
   * Children are not expanded in this calculation.
   * @return ConstIterator
   */
  const_iterator begin() const;

  /**
   * @brief Returns a const iterator to the end of the DataMap.
   * @return ConstIterator A const iterator to the element following the last element
   */
  const_iterator end() const;

  /**
   * @brief Copies values from the specified DataMap.
   * @param rhs
   * @return DataMap&
   */
  DataMap& operator=(const DataMap& rhs);

  /**
   * @brief Moves values from the specified DataMap.
   * @param rhs
   * @return DataMap&
   */
  DataMap& operator=(DataMap&& rhs) noexcept;

  /**
   * @brief Updates the map IDs using an unordered map of IDs and their new values.
   * @param updatedIdsMap Map of old IDs to new IDs for updating
   */
  void updateIds(const std::unordered_map<IdType, IdType>& updatedIdsMap);

private:
  MapType m_Map;
};
} // namespace nx::core
