#pragma once

#include "simplnx/Common/TupleShapeType.hpp"

#include "simplnx/Common/Aliases.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/DataStructure/DataObject.hpp"
#include "simplnx/DataStructure/DataPath.hpp"

#include <functional>
#include <set>

namespace nx::core
{
enum class DataStoreInitializationMode : uint8;

class SIMPLNX_EXPORT IArray : public DataObject
{
public:
  static constexpr StringLiteralType k_TypeName = "IArray";

  enum class ArrayType : EnumType
  {
    StringArray,
    DataArray,
    NeighborListArray,
    Any
  };

  ~IArray() override = default;

  IArray() = delete;
  IArray(const IArray&) = default;
  IArray(IArray&&) noexcept = default;

  IArray& operator=(const IArray&) = delete;
  IArray& operator=(IArray&&) noexcept = delete;

  /**
   * @brief Returns an enumeration of the class or subclass. Used for quick comparison or type deduction
   * @return ArrayType The array type enum value
   */
  virtual ArrayType getArrayType() const = 0;

  /**
   * @brief Returns the concrete number of values. For a neighbor list this sums the lengths of all rows.
   * @throws std::logic_error If the implementation requires an unresolved count.
   * @throws std::overflow_error If a numeric array's element count exceeds the range of usize.
   */
  virtual usize getSize() const = 0;

  /**
   * @brief Returns the concrete number of values. For a neighbor list this sums the lengths of all rows.
   * @throws std::logic_error If the implementation requires an unresolved count.
   * @throws std::overflow_error If a numeric array's element count exceeds the range of usize.
   */
  virtual usize size() const = 0;

  /**
   * @brief Tests whether the array is empty.
   * @throws std::logic_error If the implementation requires an unresolved count.
   */
  virtual bool empty() const = 0;

  /**
   * @brief Returns the tuple shape.
   * @return The complete tuple shape, including its resolution state.
   */
  virtual TupleShapeType getTupleShape() const = 0;

  /**
   * @brief Returns the component shape.
   * @return ShapeType The shape of the components
   */
  virtual ShapeType getComponentShape() const = 0;

  /**
   * @brief Returns the number of tuples, or nullopt while the count depends on execution.
   */
  virtual TupleCountType getNumberOfTuples() const = 0;

  /**
   * @brief Returns the number of components per tuple.
   * @return usize
   */
  virtual usize getNumberOfComponents() const = 0;

  /**
   * @brief Returns the tuple count times the component count, or nullopt when the tuple count depends on execution.
   * Each NeighborList tuple represents one list. Use getSize() to count the individual values stored in all lists.
   * @throws std::overflow_error If the product exceeds the range of usize.
   */
  [[nodiscard]] std::optional<usize> getElementCount() const
  {
    return ComputeElementCount(getNumberOfTuples(), getNumberOfComponents());
  }

  /**
   * @brief Swaps the tuple values between the 2 indices
   * @param index0 The first index to swap
   * @param index1 The second index to swap
   */
  virtual void swapTuples(usize index0, usize index1) = 0;

  /**
   * @brief Changes the tuple shape while retaining values in the shared prefix.
   *
   * For an execution-dependent declaration, resize the owning matrix or the standalone array once the
   * dimensions are known. This replaces the store. Reacquire any store reference or view afterward.
   * A preflight object remains metadata-only.
   *
   * Shrinking discards trailing values. Equal tuple counts change shape metadata. Growing initializes added values with the store default.
   *
   * @param tupleShape New tuple dimensions in slowest-to-fastest order.
   * @return Valid on success. A child-store resize failure returns error -6035.
   *
   * Callers must inspect the result because a failed resize can leave the prior array shape and values unchanged.
   */
  [[nodiscard]] virtual Result<> resizeTuples(const ShapeType& tupleShape) = 0;

  /**
   * @brief Returns the value at the tuple and component index as a std::string.
   *        NOTE: This function is slow and should be used sparingly and avoided inside of a tight loop!
   * @param tupleIndex The index of the tuple
   * @param compIndex The index of the component
   * @param format Optional fmt formatting, this will be ignored for integer types and a simple {} will always be used
   * @return std::string String representation of the value at the specified indices
   */
  virtual std::string toString(usize tupleIndex, usize compIndex, const std::string& format = "{}") const = 0;

  /**
   * @brief Sets the value at the tuple and component index to the value parsed as the appropriate type.
   *        If the value cannot be properly parsed as the appropriate type, nothing is changed.
   * @param tupleIndex The index of the tuple
   * @param compIndex The index of the component
   * @param value The string value to parse and set
   * @return bool True if the value was successfully parsed and set, false otherwise
   */
  virtual bool setValueFromString(usize tupleIndex, usize compIndex, const std::string& value) = 0;

  /**
   * @brief Converts a set of ArrayType enums to a set of string representations.
   * @param arrayTypes Set of ArrayType enums to convert
   * @return std::set<std::string> Set of string representations of the array types
   */
  static std::set<std::string> StringListFromArrayType(const std::set<ArrayType>& arrayTypes)
  {
    static const std::map<ArrayType, std::string> kTypeToStringMap = {
        {ArrayType::StringArray, "StringArray"}, {ArrayType::DataArray, "DataArray"}, {ArrayType::NeighborListArray, "NeighborListArray"}, {ArrayType::Any, "Any"}};

    std::set<std::string> stringValues;
    for(auto arrayType : arrayTypes)
    {
      stringValues.insert(kTypeToStringMap.at(arrayType));
    }
    return stringValues;
  }

protected:
  /** @brief A new backing store supersedes the original creation settings. */
  void resetDeferredStore() noexcept
  {
    m_DeferredStore.reset();
  }

  /** @brief Store assignment retains its initialization policy until first allocation. */
  void inheritDeferredStore(const IArray& source) noexcept
  {
    m_DeferredStore = source.m_DeferredStore;
  }

  /** @brief Resolves a pending store through the owning array, leaving earlier copies intact. */
  [[nodiscard]] Result<> resolveStore(const ShapeType& tupleShape);

  /** @brief Copies an unresolved declaration to an independent destination. */
  [[nodiscard]] std::shared_ptr<DataObject> copyDeferred(const DataPath& destination);

  [[nodiscard]] bool hasDeferredStore() const noexcept
  {
    return m_DeferredStore != nullptr;
  }

  /**
   * @brief Constructs an IArray with the given DataStructure and name.
   * @param dataStructure The DataStructure that will contain this IArray
   * @param name The name of the IArray
   */
  IArray(DataStructure& dataStructure, std::string name)
  : DataObject(dataStructure, std::move(name))
  {
  }

  /**
   * @brief Constructs an IArray with the given DataStructure, name, and import ID.
   * @param dataStructure The DataStructure that will contain this IArray
   * @param name The name of the IArray
   * @param importId The ID to use when importing this IArray
   */
  IArray(DataStructure& dataStructure, std::string name, IdType importId)
  : DataObject(dataStructure, std::move(name), importId)
  {
  }

private:
  friend class AttributeMatrix;
  friend class CopyDataObjectAction;
  friend class DataStructure;
  friend class CreateArrayAction;
  friend class CreateStringArrayAction;
  friend class CreateNeighborListAction;

  // Only unresolved declarations retain creation settings. The store owns the shape.
  struct DeferredStore
  {
    DataPath path;
    bool allocate = false;
    std::string format;
    std::string fill;
    std::optional<ShapeType> chunk_shape;
    DataStoreInitializationMode initialization{};
  };
  std::shared_ptr<const DeferredStore> m_DeferredStore;

  using PublishStoreType = std::function<void()>;
  static Result<> Declare(DataStructure& data, DeferredStore plan, ArrayType kind, std::optional<DataType> type, const ShapeType& components);
  [[nodiscard]] Result<PublishStoreType> prepareStore(const TupleShapeType& shape, uint64& reservedBytes);
};

/**
 * @brief Returns every concrete array kind.
 * @return The set containing DataArray, NeighborListArray, and StringArray.
 */
inline const std::set<IArray::ArrayType>& GetAllArrayTypes()
{
  static const std::set<IArray::ArrayType> arrayTypes = {IArray::ArrayType::DataArray, IArray::ArrayType::NeighborListArray, IArray::ArrayType::StringArray};
  return arrayTypes;
}

/**
 * @brief Returns the array kinds with numeric element types.
 * @return The set containing DataArray and NeighborListArray.
 */
inline const std::set<IArray::ArrayType>& GetNumericArrayTypes()
{
  static const std::set<IArray::ArrayType> arrayTypes = {IArray::ArrayType::DataArray, IArray::ArrayType::NeighborListArray};
  return arrayTypes;
}

/**
 * @brief Returns the array kind for data arrays only.
 * @return The set containing DataArray.
 */
inline const std::set<IArray::ArrayType>& GetDataArrayOnlyTypes()
{
  static const std::set<IArray::ArrayType> arrayTypes = {IArray::ArrayType::DataArray};
  return arrayTypes;
}
} // namespace nx::core
