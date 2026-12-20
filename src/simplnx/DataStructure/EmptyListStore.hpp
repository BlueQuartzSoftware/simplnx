#pragma once

#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/Utilities/StoreCopyUtilities.hpp"

#include "AbstractListStore.hpp"

#include "simplnx/Utilities/Parsing/HDF5/IO/H5DatasetIO.hpp"

namespace nx::core
{
template <class T>
class EmptyListStore : public AbstractListStore<T>
{
public:
  using value_type = T;
  using ParentType = AbstractListStore<T>;
  using VectorType = typename ParentType::VectorType;
  using SharedVectorType = typename ParentType::SharedVectorType;

  /**
   * @brief Default constructor.
   */
  EmptyListStore() = default;

  /** @brief Creates metadata with no dimensions until the producer resolves them. */
  static std::shared_ptr<EmptyListStore> CreateDeferred()
  {
    auto store = std::make_shared<EmptyListStore>();
    store->m_TupleShape = TupleShapeType::ExecutionDependent();
    return store;
  }

  /**
   * @brief Constructs an EmptyListStore using the specified tuple shape.
   * @param tupleShape The shape of the tuple dimensions
   * @param outOfCore Whether the represented list data uses nonresident storage.
   */
  EmptyListStore(const ShapeType& tupleShape, bool outOfCore = false)
  : AbstractListStore<T>()
  , m_TupleShape(TupleShapeType::FromStorage(tupleShape))
  , m_OutOfCore(outOfCore)
  {
  }

  /**
   * @brief Copy constructor.
   * @param rhs The EmptyListStore to copy from
   */
  EmptyListStore(const EmptyListStore& rhs) = default;

  /**
   * @brief Move constructor.
   * @param rhs The EmptyListStore to move from
   */
  EmptyListStore(EmptyListStore&& rhs) = default;
  EmptyListStore& operator=(const EmptyListStore&) = delete;
  EmptyListStore& operator=(EmptyListStore&&) = delete;
  ~EmptyListStore() noexcept override = default;

  /** @brief Reports the residency of the represented lists without allocating list values. */
  bool isOutOfCore() const noexcept override
  {
    return m_OutOfCore;
  }

  /**
   * @brief Returns the dimensions of the Tuples
   * @return
   */
  const TupleShapeType& getTupleShape() const override
  {
    return m_TupleShape;
  }

  /**
   * @brief Copies list shape metadata without allocating values.
   * @param destinationFormat Resolved destination format; empty and the canonical in-memory name select memory.
   * @return Independent metadata placeholder with the same shape and no values.
   * @throws std::runtime_error If metadata validation fails or an OOC build rejects an unavailable format.
   * @throws std::bad_alloc If a metadata allocation fails.
   *
   * In-core builds use the in-memory selection for unavailable formats. OOC builds reject unavailable formats.
   * Format validation does not allocate a value store.
   * This store validates destinationFormat and does not resolve storage policy itself.
   * Resolve destination policy before this call. Use NeighborList::deepCopy for automatic policy selection.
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
   * @brief addEntry
   * @param grainId
   * @param value
   */
  void addEntry(int32 /*grainId*/, value_type /*value*/) override
  {
    throw std::runtime_error("EmptyListStore cannot add values to list");
  }

  /**
   * @brief Changes the placeholder tuple shape without accessing lists.
   * @param tupleShape New tuple dimensions in slowest-to-fastest order.
   * @return Valid unless the new dimensions cannot be represented.
   *
   * Preflight must resize metadata before execution materializes the list store.
   */
  [[nodiscard]] Result<> resizeTuples(const ShapeType& tupleShape) override
  {
    if(!m_TupleShape.getNumberOfTuples().has_value())
    {
      return MakeErrorResult(TupleShapeType::k_UnresolvedCount, "Resize the owning array or matrix to resolve execution-dependent storage.");
    }
    try
    {
      m_TupleShape = TupleShapeType::FromStorage(tupleShape);
      return {};
    } catch(const std::exception& error)
    {
      return MakeErrorResult(-6035, error.what());
    }
  }

  /**
   * @brief Retains the tuple shape. A placeholder has no list values to clear.
   */
  void clear() override
  {
    // No values are allocated.
  }

  /**
   * @brief Clear All Lists
   */
  void clearAllLists() override
  {
    clear();
  }

  /**
   * @brief Returns the total number of lists in the EmptyListStore.
   * @return uint64 The number of lists (equal to the number of tuples)
   */
  usize getNumberOfLists() const override
  {
    return RequireTupleCount(this->getNumberOfTuples());
  }

  /**
   * @brief Returns the total number of lists in the list store.
   * Alias for getNumberOfLists().
   * @return usize The number of lists
   */
  usize size() const override
  {
    return RequireTupleCount(this->getNumberOfTuples());
  }

  /**
   * @brief getList
   * @param grainId
   * @return shared_vector_type
   */
  VectorType getList(int32 /*grainId*/) const override
  {
    if(!m_TupleShape.getNumberOfTuples().has_value())
    {
      throw std::logic_error("Cannot read lists before the tuple count is known");
    }
    return {};
  }

  /**
   * @brief copyOfList
   * @param grainId
   * @return vector_type
   */
  VectorType copyOfList(int32 /*grainId*/) const override
  {
    if(!m_TupleShape.getNumberOfTuples().has_value())
    {
      throw std::logic_error("Cannot read lists before the tuple count is known");
    }
    return {};
  }

  /**
   * @brief setList
   * @param grainId
   * @param neighborList
   */
  void setList(int32 /*grainId*/, const SharedVectorType& /*neighborList*/) override
  {
    throw std::runtime_error("EmptyListStore cannot set list values");
  }

  /**
   * @brief setList
   * @param grainId
   * @param neighborList
   */
  void setList(int32 /*grainId*/, const VectorType& /*neighborList*/) override
  {
    throw std::runtime_error("EmptyListStore cannot set list values");
  }

  /**
   * @brief Returns the size of the list at the specified grain/tuple index.
   * @param grainId The grain/tuple index to query
   * @return usize Always returns 0 because EmptyListStore has no data
   */
  usize getListSize(usize /*grainId*/) const override
  {
    if(!m_TupleShape.getNumberOfTuples().has_value())
    {
      throw std::logic_error("Cannot read lists before the tuple count is known");
    }
    return 0;
  }

  /**
   * @brief getValue
   * @param grainId
   * @param index
   * @param ok
   * @return T
   */
  T getValue(int32 /*grainId*/, int32 /*index*/, bool& /*ok*/) const override
  {
    throw std::runtime_error("EmptyListStore cannot get list value");
  }

  /**
   * @brief Throws an error because EmptyListStore cannot set values.
   * @param grainId The grain/tuple index (unused)
   * @param index The element index within the list (unused)
   * @param value The value to set (unused)
   * @throw std::runtime_error Always throws because EmptyListStore has no data
   */
  void setValue(int32 /*grainId*/, usize /*index*/, T /*value*/) override
  {
    throw std::runtime_error("EmptyListStore cannot set list value");
  }

  /**
   * @brief operator []
   * @param grainId
   * @return vector_type&
   */
  VectorType operator[](int32 /*grainId*/) const override
  {
    throw std::runtime_error("EmptyListStore cannot get list");
  }

  /**
   * @brief operator []
   * @param grainId
   * @return vector_type&
   */
  VectorType operator[](usize /*grainId*/) const override
  {
    throw std::runtime_error("EmptyListStore cannot get list");
  }

  /**
   * @brief Rejects indexed list access because the placeholder has no values.
   * @param grainId
   * @return vector_type
   */
  VectorType at(int32 /*grainId*/) const override
  {
    throw std::runtime_error("EmptyListStore cannot get list");
  }

  /**
   * @brief Rejects indexed list access because the placeholder has no values.
   * @param grainId
   * @return vector_type
   */
  VectorType at(usize /*grainId*/) const override
  {
    throw std::runtime_error("EmptyListStore cannot get list");
  }

  /**
   * @brief Throws an error because EmptyListStore cannot set data from shared vector pointers.
   * @param lists Vector of shared pointers to vectors (unused)
   * @throw std::runtime_error Always throws because EmptyListStore has no data
   */
  void setData(const std::vector<SharedVectorType>& /*lists*/) override
  {
    throw std::runtime_error("EmptyListStore cannot set lists");
  }

  /**
   * @brief Throws an error because EmptyListStore cannot set data from vectors.
   * @param lists Vector of vectors (unused)
   * @throw std::runtime_error Always throws because EmptyListStore has no data
   */
  void setData(const std::vector<VectorType>& /*lists*/) override
  {
    throw std::runtime_error("EmptyListStore cannot set lists");
  }

  /**
   * @brief Reads tuple dimensions from an HDF5 dataset and resizes the list store accordingly.
   * @param datasetReader The HDF5 dataset to read from
   */
  void readHdf5(const hdf5::H5DatasetIO& datasetReader) override
  {
    auto tupleDimsResult = datasetReader.readVectorAttribute<usize>("TupleDimensions");
    if(tupleDimsResult.invalid())
    {
      m_TupleShape = TupleShapeType({0});
    }
    else
    {
      m_TupleShape = TupleShapeType::FromStorage(tupleDimsResult.value());
    }
  }

  /**
   * @brief Throws an error because EmptyListStore cannot write data to HDF5.
   * @param datasetReader The HDF5 dataset (unused)
   * @throw std::runtime_error Always throws because EmptyListStore has no data to write
   */
  void writeHdf5(hdf5::H5DatasetIO& /*datasetReader*/) override
  {
    throw std::runtime_error("EmptyListStore cannot write to HDF5");
  }

private:
  TupleShapeType m_TupleShape{{0}};
  bool m_OutOfCore = false;
};
} // namespace nx::core
