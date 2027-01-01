#pragma once

#include "simplnx/Common/TypeTraits.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/AbstractListStore.hpp"
#include "simplnx/DataStructure/INeighborList.hpp"

namespace nx::core
{
/**
 * @class NeighborList
 * @brief A templated neighbor list class that stores variable-length lists of neighbors for each tuple.
 * Each tuple can have a different number of neighbors stored in a dynamically sized list.
 * @tparam T The data type of the neighbor values (e.g., int32, float32)
 */
template <class T>
class NeighborList : public INeighborList
{
public:
  using value_type = T;
  using VectorType = std::vector<T>;
  using SharedVectorType = std::shared_ptr<VectorType>;
  using StoreType = AbstractListStore<T>;
  using iterator = typename StoreType::iterator;
  using const_iterator = typename StoreType::const_iterator;

  /**
   * @brief Identifies a partial erase without an available destination path.
   *
   * eraseTuples returns this code before copying or resizing the store.
   */
  static constexpr int32 k_MissingCopyDestinationError = -101;

  NeighborList() = default;

  ~NeighborList() override = default;
  NeighborList(const NeighborList& other);

  /**
   * @brief Copies another NeighborList instead of moving it. The source can still be registered in a DataStructure, so
   * it keeps its store, and both lists share that store.
   * @param other NeighborList to copy.
   */
  NeighborList(NeighborList&& other) noexcept(false);

  /**
   * @brief Replaces this destination's values with an independent copy.
   * @param rhs Source list whose values and tuple shape to copy.
   * @return This destination list.
   * @throws std::runtime_error If this destination has no DataStructure path or copy selection fails.
   * @throws std::bad_alloc If allocation fails.
   *
   * The first available path in parent order supplies policy context. Tuple count times sizeof(T) is the lower-bound size estimate.
   * A failure leaves the original store unchanged.
   */
  NeighborList& operator=(const NeighborList& rhs);

  /**
   * @brief Move assignment operator.
   * @param rhs The NeighborList to move from
   * @return NeighborList& Reference to this NeighborList
   */
  NeighborList& operator=(NeighborList&& rhs) noexcept;

  /**
   * @brief Creates a new NeighborList in the specified DataStructure with the given tuple shape.
   * @param dataStructure The DataStructure to create the NeighborList in
   * @param name The name for the new NeighborList
   * @param tupleShape The shape of the tuple dimensions
   * @param parentId Optional parent object ID to insert the NeighborList under
   * @return NeighborList<T>* Pointer to the created NeighborList, or nullptr if creation failed
   */
  static NeighborList* Create(DataStructure& dataStructure, const std::string& name, const ShapeType& tupleShape, const std::optional<IdType>& parentId = {});

  /**
   * @brief Creates a new NeighborList in the specified DataStructure using an existing list store.
   * @param dataStructure The DataStructure to create the NeighborList in
   * @param name The name for the new NeighborList
   * @param listStore Shared pointer to the AbstractListStore to use for data storage
   * @param parentId Optional parent object ID to insert the NeighborList under
   * @return NeighborList<T>* Pointer to the created NeighborList, or nullptr if creation failed
   */
  static NeighborList* Create(DataStructure& dataStructure, const std::string& name, const std::shared_ptr<StoreType>& listStore, const std::optional<IdType>& parentId = {});

  /**
   * @brief Imports a NeighborList into the specified DataStructure from a vector of shared vector pointers.
   * @param dataStructure The DataStructure to import the NeighborList into
   * @param name The name for the imported NeighborList
   * @param importId The ID to use for the imported object
   * @param data Vector of shared pointers to vectors containing the neighbor list data
   * @param parentId Optional parent object ID to insert the NeighborList under
   * @return NeighborList<T>* Pointer to the imported NeighborList, or nullptr if import failed
   */
  static NeighborList* Import(DataStructure& dataStructure, const std::string& name, IdType importId, const std::vector<SharedVectorType>& data, const std::optional<IdType>& parentId = {});

  /**
   * @brief Imports a NeighborList into the specified DataStructure from an existing list store.
   * @param dataStructure The DataStructure to import the NeighborList into
   * @param name The name for the imported NeighborList
   * @param importId The ID to use for the imported object
   * @param dataStore Shared pointer to the AbstractListStore containing the data to import
   * @param parentId Optional parent object ID to insert the NeighborList under
   * @return NeighborList<T>* Pointer to the imported NeighborList, or nullptr if import failed
   */
  static NeighborList* Import(DataStructure& dataStructure, const std::string& name, IdType importId, const std::shared_ptr<StoreType>& dataStore, const std::optional<IdType>& parentId = {});

  /**
   * @brief Returns a shallow copy of the NeighborList without copying data.
   * THE CALLING CODE MUST DISPOSE OF THE RETURNED OBJECT.
   * @return DataObject*
   */
  DataObject* shallowCopy() override;

  /**
   * @brief Inserts a copy of the neighbor lists or a placeholder.
   * @param copyPath Destination path for policy selection and insertion.
   * @param mode CopyMode::MetadataOnly preserves the tuple shape and whether the source uses out-of-core storage.
   * CopyMode::Full copies available values using the destination storage policy.
   * @return Inserted independent copy, or nullptr if the path exists or insertion fails.
   * @throws std::runtime_error If destination selection or store copying fails.
   * @throws std::bad_alloc If allocation fails.
   *
   * The policy estimate uses tuple count times sizeof(T), a lower bound that requires no list reads.
   * Metadata placeholders remain empty. Explicit in-memory selection requires all destination lists in RAM.
   */
  std::shared_ptr<DataObject> deepCopy(const DataPath& copyPath, CopyMode mode) override;

  /**
   * @brief Sets the initialization value used for new neighbor list entries.
   * @param initValue The value to use when initializing new entries
   */
  virtual void setInitValue(value_type initValue);

  /**
   * @brief Removes selected tuples through an independent store copy.
   * @param idxs Sorted tuple indices to remove.
   * @return Zero on success, -100 for an invalid index, -101 without a copy destination path, or a resize error.
   * @throws std::runtime_error If policy selection or copying fails.
   * @throws std::bad_alloc If allocation fails.
   *
   * An empty selection is a no-op. A selection that covers all tuples resizes directly to zero.
   * Partial erasure resolves policy through the first available path in parent order before copying or resizing.
   * The size estimate is tuple count times sizeof(T), a lower bound without list reads.
   */
  int32 eraseTuples(const std::vector<usize>& idxs);

  /**
   * @brief Copies the neighbor list from one tuple position to another.
   * @param currentPos The source tuple index to copy from
   * @param newPos The destination tuple index to copy to
   */
  void copyTuple(usize currentPos, usize newPos) override;

  /**
   * @brief Swaps the tuple values between the 2 indices
   * @param index0 The first index to swap
   * @param index1 The second index to swap
   */
  void swapTuples(usize index0, usize index1) override;

  /**
   * @brief getSize Returns the total number of data items that are being stored. This is the sum of all the sizes
   * of the internal storage arrays for this class.
   * @return usize
   */
  usize getSize() const override;

  /**
   * @brief getSize Returns the total number of data items that are being stored. This is the sum of all the sizes
   * of the internal storage arrays for this class.
   * @return usize
   */
  usize size() const override;

  /**
   * @brief Returns if there are any elements in the array object
   * @return bool, true if the DataArray has a size() == 0
   */
  bool empty() const override;

  /**
   * @brief Set number of components.
   * @param nc
   */
  void setNumberOfComponents(int32 nc);

  /**
   * @brief getTypeSize
   * @return usize
   */
  usize getTypeSize() const;

  /**
   * @brief This will remove all neighbor lists and set the isAllocated flag to false.
   *
   * This is the same as calling ```clearAllLists()```
   */
  void initializeWithZeros();

  /**
   * @brief Adds a new entry to the neighbor list at the specified grain/tuple index.
   * @param grainId The grain/tuple index to add the entry to
   * @param value The neighbor value to add to the list
   */
  void addEntry(int32 grainId, value_type value);

  /**
   * @brief updateListEntry changes the value in supplied element position in the supplied grain to the supplied value,
   * This is a bounds checked function
   * @param grainId the list to access
   * @param elementPosition the position in the grain to be updated
   * @param value the new value
   */
  void updateListEntry(int32 grainId, usize elementPosition, value_type value);

  /**
   * @brief Clear All Lists
   */
  void clearAllLists();

  /**
   * @brief Sets the complete neighbor list for the specified grain/tuple index using a shared pointer to a vector.
   * @param grainId The grain/tuple index to set the list for
   * @param neighborList Shared pointer to the vector containing the neighbor values
   */
  void setList(int32 grainId, const SharedVectorType& neighborList);

  /**
   * @brief Sets the complete neighbor list for the specified grain/tuple index using a vector.
   * @param grainId The grain/tuple index to set the list for
   * @param neighborList Vector containing the neighbor values
   */
  void setList(int32 grainId, const VectorType& neighborList);

  /**
   * @brief Updates the tuple count, internal list size, and sets the list values.
   * @param neighborLists
   */
  void setLists(const std::vector<std::vector<T>>& neighborLists);

  /**
   * @brief Returns the value at the tuple and component index (i.e. list number and element number within that list) as a std::string.
   *        NOTE: This function is slow and should be used sparingly and avoided inside of a tight loop!
   * @param tupleIndex This is the index to indicate which list
   * @param compIndex This is the index to indicate which element in the list
   * @param format Optional fmt formatting, this will be ignored for integer types and a simple {} will always be used
   * @return std::string
   */
  std::string toString(usize tupleIndex, usize compIndex, const std::string& format = "{}") const override;

  /**
   * @brief Sets the value at the tuple and component index (i.e. list number and element number within that list) to the value parsed
   *        as the appropriate type. If the value cannot be properly parsed as the appropriate type, nothing is changed.
   * @param tupleIndex
   * @param compIndex
   * @param value
   * @return bool
   */
  bool setValueFromString(usize tupleIndex, usize compIndex, const std::string& value) override;

  /**
   * @brief Retrieves a specific neighbor value from a grain's neighbor list.
   * @param grainId The grain/tuple index to retrieve from
   * @param index The element index within the grain's neighbor list
   * @param ok Output parameter set to true if the value was successfully retrieved, false otherwise
   * @return T The neighbor value at the specified position
   */
  T getValue(int32 grainId, int32 index, bool& ok) const;

  /**
   * @brief Sets the value at the given index using mutex locks.
   * @param index
   * @param value
   */
  void setValue(usize index, const VectorType& value);

  /**
   * @brief Returns the total number of neighbor lists (tuples) in this NeighborList.
   * @return int32 The number of neighbor lists
   */
  int32 getNumberOfLists() const;

  /**
   * @brief Returns the number of neighbors in the list for the specified grain/tuple.
   * @param grainId The grain/tuple index to query
   * @return int32 The number of neighbors in the specified list
   */
  int32 getListSize(int32 grainId) const;

  /**
   * @brief Returns a copy of the neighbor list for the specified grain/tuple.
   * @param grainId The grain/tuple index to retrieve
   * @return VectorType A copy of the neighbor list vector
   */
  VectorType getList(int32 grainId) const;

  /**
   * @brief Static function to get the typename
   * @return
   */
  static std::string GetTypeName()
  {
    if constexpr(std::is_same_v<T, int8>)
    {
      return "NeighborList<int8>";
    }
    else if constexpr(std::is_same_v<T, uint8>)
    {
      return "NeighborList<uint8>";
    }
    else if constexpr(std::is_same_v<T, int16>)
    {
      return "NeighborList<int16>";
    }
    else if constexpr(std::is_same_v<T, uint16>)
    {
      return "NeighborList<uint16>";
    }
    else if constexpr(std::is_same_v<T, int32>)
    {
      return "NeighborList<int32>";
    }
    else if constexpr(std::is_same_v<T, uint32>)
    {
      return "NeighborList<uint32>";
    }
    else if constexpr(std::is_same_v<T, int64>)
    {
      return "NeighborList<int64>";
    }
    else if constexpr(std::is_same_v<T, uint64>)
    {
      return "NeighborList<uint64>";
    }
    else if constexpr(std::is_same_v<T, float32>)
    {
      return "NeighborList<float32>";
    }
    else if constexpr(std::is_same_v<T, float64>)
    {
      return "NeighborList<float64>";
    }
    else
    {
      static_assert(k_DependentFalse<T>, "Unsupported type T in NeighborList");
    }
  }

  /**
   * @brief getTypeName
   * @return
   */
  std::string getTypeName() const override
  {
    return GetTypeName();
  }

  /**
   * @brief Returns an enumeration of the class or subclass. Used for quick comparison or type deduction
   * @return
   */
  ArrayType getArrayType() const override
  {
    return ArrayType::NeighborListArray;
  }

  /**
   * @brief Returns a deep copy of the neighbor list for the specified grain/tuple.
   * @param grainId The grain/tuple index to copy
   * @return VectorType A deep copy of the neighbor list vector
   */
  VectorType copyOfList(int32 grainId) const;

  /**
   * @brief Array subscript operator to access the neighbor list at the specified grain/tuple index.
   * @param grainId The grain/tuple index to access
   * @return VectorType A copy of the neighbor list at the specified index
   */
  VectorType operator[](int32 grainId);

  /**
   * @brief Array subscript operator to access the neighbor list at the specified grain/tuple index.
   * @param grainId The grain/tuple index to access
   * @return VectorType A copy of the neighbor list at the specified index
   */
  VectorType operator[](usize grainId);

  /**
   * @brief Returns a const reference to the VectorType value found at the specified index. This cannot be used to edit the VectorType value found at the specified index.
   * @param grainId
   * @return VectorType
   */
  VectorType at(int32 grainId) const;

  /**
   * @brief Returns a const reference to the VectorType value found at the specified index. This cannot be used to edit the VectorType value found at the specified index.
   * @param grainId
   * @return VectorType
   */
  VectorType at(usize grainId) const;

  /**
   * @brief Returns the DataArray's value type as an enum
   * @return DataType
   */
  DataType getDataType() const override;

  /**
   * @brief Returns an enumeration of the class or subclass. Used for quick comparison or type deduction
   * @return
   */
  DataObject::Type getDataObjectType() const override;

  /**
   * @brief Returns a pointer to the underlying IListStore.
   * @return const IListStore*
   */
  IListStore* getIListStore() override;

  /**
   * @brief Returns a pointer to the underlying IListStore.
   * @return const IListStore*
   */
  const IListStore* getIListStore() const override;

  /**
   * @brief Flushes the list store and preserves its diagnostics.
   * @return Store diagnostics, or error -6070 for missing storage or a failure without an error diagnostic.
   */
  [[nodiscard]] Result<> flushChecked() const override;

  /**
   * @brief Returns a shared_ptr to the underlying list store.
   * @return std::shared_ptr<store_type>
   */
  std::shared_ptr<StoreType> getStore() const;

  /**
   * @brief Replaces the AbstractListStore used to store values.
   * @param store
   */
  void setStore(const std::shared_ptr<StoreType>& store);

  /**
   * @brief Returns a vector of vectors containing the current values.
   * @return std::vector<VectorType> Vector of all neighbor lists
   */
  std::vector<VectorType> getVectors() const;

  /**
   * @brief Returns an iterator to the beginning of the neighbor lists.
   * @return iterator Iterator to the first neighbor list
   */
  iterator begin();

  /**
   * @brief Returns an iterator to the end of the neighbor lists.
   * @return iterator Iterator past the last neighbor list
   */
  iterator end();

  /**
   * @brief Returns a const iterator to the beginning of the neighbor lists.
   * @return const_iterator Const iterator to the first neighbor list
   */
  const_iterator begin() const;

  /**
   * @brief Returns a const iterator to the end of the neighbor lists.
   * @return const_iterator Const iterator past the last neighbor list
   */
  const_iterator end() const;

  /**
   * @brief Returns a const iterator to the beginning of the neighbor lists.
   * @return const_iterator Const iterator to the first neighbor list
   */
  const_iterator cbegin() const;

  /**
   * @brief Returns a const iterator to the end of the neighbor lists.
   * @return const_iterator Const iterator past the last neighbor list
   */
  const_iterator cend() const;

protected:
  friend class IArray;
  /**
   * @brief Constructs a NeighborList with the specified tuple shape.
   * @param dataStructure The DataStructure this NeighborList belongs to
   * @param name The name for this NeighborList
   * @param tupleShape The shape of the tuple dimensions
   */
  NeighborList(DataStructure& dataStructure, const std::string& name, const ShapeType& tupleShape);

  /**
   * @brief Constructs a NeighborList with an existing data store.
   * @param dataStructure The DataStructure this NeighborList belongs to
   * @param name The name for this NeighborList
   * @param dataStore Shared pointer to the AbstractListStore to use for storage
   */
  NeighborList(DataStructure& dataStructure, const std::string& name, const std::shared_ptr<StoreType>& dataStore);

  /**
   * @brief Constructs a NeighborList from a vector of shared vector pointers with an import ID.
   * @param dataStructure The DataStructure this NeighborList belongs to
   * @param name The name for this NeighborList
   * @param dataVector Vector of shared pointers to vectors containing the neighbor list data
   * @param importId The ID to use for this imported object
   */
  NeighborList(DataStructure& dataStructure, const std::string& name, const std::vector<SharedVectorType>& dataVector, IdType importId);

  /**
   * @brief Constructs a NeighborList from an existing list store with an import ID.
   * @param dataStructure The DataStructure this NeighborList belongs to
   * @param name The name for this NeighborList
   * @param listStore Shared pointer to the AbstractListStore to use for storage
   * @param importId The ID to use for this imported object
   */
  NeighborList(DataStructure& dataStructure, const std::string& name, const std::shared_ptr<StoreType>& listStore, IdType importId);

private:
  std::shared_ptr<StoreType> m_Store;
  bool m_IsAllocated{};
  value_type m_InitValue;
};

template <>
DataType SIMPLNX_EXPORT NeighborList<int8>::getDataType() const;

template <>
DataType SIMPLNX_EXPORT NeighborList<int16>::getDataType() const;

template <>
DataType SIMPLNX_EXPORT NeighborList<int32>::getDataType() const;

template <>
DataType SIMPLNX_EXPORT NeighborList<int64>::getDataType() const;

template <>
DataType SIMPLNX_EXPORT NeighborList<uint8>::getDataType() const;

template <>
DataType SIMPLNX_EXPORT NeighborList<uint16>::getDataType() const;

template <>
DataType SIMPLNX_EXPORT NeighborList<uint32>::getDataType() const;

template <>
DataType SIMPLNX_EXPORT NeighborList<uint64>::getDataType() const;

template <>
DataType SIMPLNX_EXPORT NeighborList<float32>::getDataType() const;

template <>
DataType SIMPLNX_EXPORT NeighborList<float64>::getDataType() const;

/**
 * Boolean NeighborLists are uncompilable
 */

// -----------------------------------------------------------------------------
// Declare our extern templates
extern template class NeighborList<int8>;
extern template class NeighborList<uint8>;
extern template class NeighborList<int16>;
extern template class NeighborList<uint16>;
extern template class NeighborList<int32>;
extern template class NeighborList<uint32>;
extern template class NeighborList<int64>;
extern template class NeighborList<uint64>;

extern template class NeighborList<float32>;
extern template class NeighborList<float64>;

extern template class NeighborList<usize>;

// Declare Aliases
using UInt8NeighborListType = NeighborList<uint8>;
using UInt16NeighborListType = NeighborList<uint16>;
using UInt32NeighborListType = NeighborList<uint32>;
using UInt64NeighborListType = NeighborList<uint64>;

using Int8NeighborListType = NeighborList<int8>;
using Int16NeighborListType = NeighborList<int16>;
using Int32NeighborListType = NeighborList<int32>;
using Int64NeighborListType = NeighborList<int64>;

using Float32NeighborListType = NeighborList<float32>;
using Float64NeighborListType = NeighborList<float64>;

using VectorOfFloat32NeighborListType = std::vector<std::shared_ptr<Float32NeighborListType>>;
} // namespace nx::core
