#pragma once

#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/Utilities/StoreCopyUtilities.hpp"

#include "simplnx/DataStructure/AbstractListStore.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5DatasetIO.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>

#include <exception>
#include <memory>
#include <vector>

namespace nx::core
{
template <typename T>
class ListStore : public AbstractListStore<T>
{
public:
  using ParentType = AbstractListStore<T>;
  using value_type = T;
  using VectorType = typename ParentType::VectorType;
  using SharedVectorType = typename ParentType::SharedVectorType;
  using reference = typename ParentType::reference;
  using const_reference = typename ParentType::const_reference;
  using iterator = typename ParentType::iterator;
  using const_iterator = typename ParentType::const_iterator;

  /**
   * @brief Constructs a ListStore with empty lists for the tuple shape.
   * @param tupleShape Initial tuple dimensions.
   */
  explicit ListStore(const ShapeType& tupleShape)
  : ParentType()
  , m_TupleShape(tupleShape.cbegin(), tupleShape.cend())
  , m_NumTuples(std::accumulate(m_TupleShape.cbegin(), m_TupleShape.cend(), static_cast<size_t>(1), std::multiplies<>()))
  , m_Array(m_NumTuples)
  {
  }

  /**
   * @brief Creates a ListStore from a vector of vectors.
   * @param vectors
   */
  explicit ListStore(const typename std::vector<SharedVectorType>& vectors)
  : ParentType()
  {
    setData(vectors);
  }

  /**
   * @brief Copies the list store.
   * @param other Source store.
   */
  ListStore(const ListStore& other)
  : ParentType(other)
  , m_Array(other.m_Array)
  , m_TupleShape(other.m_TupleShape)
  , m_NumTuples(other.m_NumTuples)
  {
  }

  /**
   * @brief Moves the list store.
   * @param copy Source store.
   */
  ListStore(ListStore&& copy) noexcept
  : ParentType(std::move(copy))
  , m_Array(std::move(copy.m_Array))
  , m_TupleShape(std::move(copy.m_TupleShape))
  , m_NumTuples(copy.m_NumTuples)
  {
  }

  /** @brief Copy assignment of stores is disabled. */
  ListStore& operator=(const ListStore&) = delete;

  /** @brief Move assignment of stores is disabled. */
  ListStore& operator=(ListStore&&) = delete;

  ~ListStore() noexcept override = default;

  /**
   * @brief Copies list storage into the required destination format.
   * @param destinationFormat Resolved destination format; empty and the canonical in-memory name select memory.
   * @return Independent values with the same shape, or an independent placeholder without values.
   * @throws std::runtime_error If the selected factory or copy fails, or an OOC build rejects an unavailable format.
   * @throws std::bad_alloc If an allocation fails.
   *
   * In-core builds use memory for unavailable formats. OOC builds reject unavailable formats. Factory failures never fall back.
   * Generic transfer holds one list plus backend buffers.
   * @warning Explicit in-memory selection requires a complete resident destination and can exhaust available RAM.
   * This store obeys destinationFormat and does not resolve storage policy itself.
   * Resolve the destination policy before this call. Use NeighborList::deepCopy for automatic policy selection.
   */
  std::unique_ptr<ParentType> deepCopy(const std::string& destinationFormat) const override
  {
    auto copy = CopyListStore(*this, GetDataType<T>(), destinationFormat);
    auto* typedCopyPtr = dynamic_cast<ParentType*>(copy.get());
    if(typedCopyPtr == nullptr)
    {
      throw std::runtime_error("List store copy returned an incompatible type for format '" + destinationFormat + "'");
    }
    copy.release();
    return std::unique_ptr<ParentType>(typedCopyPtr);
  }

  /**
   * @brief Returns the number of tuples in the ListStore.
   * @return usize
   */
  usize getNumberOfTuples() const override
  {
    return m_NumTuples;
  }

  /**
   * @brief Returns the dimensions of the Tuples
   * @return
   */
  const ShapeType& getTupleShape() const override
  {
    return m_TupleShape;
  }

  /**
   * @brief Changes the tuple shape and retains lists in the shared prefix.
   * @param tupleShape New tuple dimensions in slowest-to-fastest order.
   * @return Valid on success. Allocation failure returns error -6035 and preserves the prior store.
   *
   * The Result contract prevents an allocation failure from escaping across the store boundary.
   */
  [[nodiscard]] Result<> resizeTuples(const ShapeType& tupleShape) override
  {
    try
    {
      ShapeType newTupleShape = tupleShape;
      const usize numTuples = std::accumulate(newTupleShape.cbegin(), newTupleShape.cend(), static_cast<usize>(1), std::multiplies<>());
      m_Array.resize(numTuples);
      m_TupleShape = std::move(newTupleShape);
      m_NumTuples = numTuples;
    } catch(const std::exception& exception)
    {
      return MakeErrorResult(-6035, fmt::format("ListStore resize to shape [{}] failed: {}", fmt::join(tupleShape, ", "), exception.what()));
    }

    return {};
  }

  /**
   * @brief Adds a new entry to the list at the specified grain/tuple index.
   * @param grainId The grain/tuple index to add the entry to
   * @param value The value to add to the list
   */
  void addEntry(int32 grainId, value_type value) override
  {
    m_Array[grainId].push_back(value);
  }

  /**
   * @brief Clear All Lists
   */
  void clearAllLists() override
  {
    m_Array.clear();
  }

  /**
   * @brief Sets the complete list for the specified grain/tuple index using a shared pointer to a vector.
   * @param grainId The grain/tuple index to set the list for
   * @param neighborList Shared pointer to the vector containing the list values
   */
  void setList(int32 grainId, const SharedVectorType& neighborList) override
  {
    setList(grainId, *neighborList);
  }

  /**
   * @brief Sets the complete list for the specified grain/tuple index using a vector.
   * @param grainId The grain/tuple index to set the list for
   * @param neighborList Vector containing the list values
   */
  void setList(int32 grainId, const VectorType& neighborList) override
  {
    m_Array[grainId] = neighborList;
  }

  /**
   * @brief Returns a copy of the list for the specified grain/tuple.
   * @param grainId The grain/tuple index to retrieve
   * @return vector_type A copy of the list vector
   */
  VectorType getList(int32 grainId) const override
  {
    return copyOfList(grainId);
  }

  /**
   * @brief Returns the total number of lists in the list store.
   * Alias for getNumberOfLists().
   * @return usize The number of lists
   */
  usize size() const override
  {
    return m_NumTuples;
  }

  /**
   * @brief Returns the number of elements in the list at the specified grain/tuple index.
   * @param grainId The grain/tuple index to query
   * @return usize The number of elements in the specified list
   */
  usize getListSize(usize grainId) const override
  {
    return m_Array[grainId].size();
  }

  /**
   * @brief Returns a deep copy of the list for the specified grain/tuple.
   * @param grainId The grain/tuple index to copy
   * @return vector_type A deep copy of the list vector
   */
  VectorType copyOfList(int32 grainId) const override
  {
    return at(grainId);
  }

  /**
   * @brief Retrieves a specific value from a grain's list with bounds checking.
   * @param grainId The grain/tuple index to retrieve from
   * @param index The element index within the grain's list
   * @param ok Output parameter set to true if the value was successfully retrieved, false otherwise
   * @return T The value at the specified position, or default value if out of bounds
   */
  T getValue(int32 grainId, int32 index, bool& ok) const override
  {
    if(grainId < this->getNumberOfLists() && grainId >= 0 && index >= 0 && index < m_Array[grainId].size())
    {
      ok = true;
      return m_Array[grainId][index];
    }

    ok = false;
    return {};
  }

  /**
   * @brief Sets the value at a specific position within a grain's list with bounds checking.
   * @param grainId The grain/tuple index
   * @param index The element index within the grain's list
   * @param value The value to set
   */
  void setValue(int32 grainId, usize index, T value) override
  {
    if(grainId < this->getNumberOfLists() && grainId >= 0 && index < m_Array[grainId].size())
    {
      m_Array[grainId][index] = value;
    }
  }

  /**
   * @brief Returns the total number of lists in the ListStore.
   * @return usize The number of lists (equal to the number of tuples)
   */
  usize getNumberOfLists() const override
  {
    return m_NumTuples;
  }

  /**
   * @brief Array subscript operator to access the list at the specified grain/tuple index.
   * @param grainId The grain/tuple index to access
   * @return vector_type A copy of the list at the specified index
   */
  VectorType operator[](int32 grainId) const override
  {
    return m_Array[grainId];
  }

  /**
   * @brief Array subscript operator to access the list at the specified grain/tuple index.
   * @param grainId The grain/tuple index to access
   * @return vector_type A copy of the list at the specified index
   */
  VectorType operator[](usize grainId) const override
  {
    return m_Array[grainId];
  }

  /**
   * @brief Returns a copy of the list at the specified index.
   * @param grainId
   * @return vector_type
   */
  VectorType at(int32 grainId) const override
  {
    return this->operator[](grainId);
  }

  /**
   * @brief Returns a copy of the list at the specified index.
   * @param grainId
   * @return vector_type
   */
  VectorType at(usize grainId) const override
  {
    return this->operator[](grainId);
  }

  /**
   * @brief Clears all lists from the list store.
   */
  void clear() override
  {
    m_Array.clear();
  }

  /**
   * @brief Sets all lists from a vector of shared pointers to vectors.
   * @param lists Vector of shared pointers to vectors containing the list data
   */
  void setData(const std::vector<SharedVectorType>& lists) override
  {
    m_NumTuples = lists.size();
    m_TupleShape = ShapeType{m_NumTuples};
    m_Array.resize(m_NumTuples);
    for(usize i = 0; i < m_Array.size(); i++)
    {
      m_Array[i] = *lists[i];
    }
  }

  /**
   * @brief Sets all lists from a vector of vectors.
   * @param lists Vector of vectors containing the list data
   */
  void setData(const std::vector<VectorType>& lists) override
  {
    m_Array = lists;
    m_NumTuples = m_Array.size();
    m_TupleShape = ShapeType{m_NumTuples};
  }

  /**
   * @brief Throws an error because ListStore cannot read from HDF5.
   * @param datasetReader The HDF5 H5DatasetIO (unused)
   * @throw std::runtime_error Always throws because HDF5 read is not implemented
   */
  void readHdf5(const hdf5::H5DatasetIO& /*datasetReader*/) override
  {
    throw std::runtime_error("ListStore cannot read from HDF5");
  }

  /**
   * @brief Throws an error because ListStore cannot write to HDF5.
   * @param datasetReader The HDF5 H5DatasetIO (unused)
   * @throw std::runtime_error Always throws because HDF5 write is not implemented
   */
  void writeHdf5(hdf5::H5DatasetIO& /*datasetReader*/) override
  {
    throw std::runtime_error("ListStore cannot write to HDF5");
  }

private:
  ShapeType m_TupleShape;
  ShapeType::value_type m_NumTuples{};
  std::vector<std::vector<T>> m_Array;
};

using UInt8ListStoreType = ListStore<uint8>;
using UInt16ListStoreType = ListStore<uint16>;
using UInt32ListStoreType = ListStore<uint32>;
using UInt64ListStoreType = ListStore<uint64>;

using Int8ListStoreType = ListStore<int8>;
using Int16ListStoreType = ListStore<int16>;
using Int32ListStoreType = ListStore<int32>;
using Int64ListStoreType = ListStore<int64>;

using Float32ListStoreType = ListStore<float32>;
using Float64ListStoreType = ListStore<float64>;
} // namespace nx::core
