#pragma once

#include "simplnx/Common/BoundedRead.hpp"
#include "simplnx/Common/ScopeGuard.hpp"

#include "simplnx/Utilities/StoreCopyUtilities.hpp"

#include "simplnx/Common/Bit.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5DatasetIO.hpp"

#include <algorithm>
#include <fmt/core.h>
#include <fmt/ranges.h>
#include <nonstd/span.hpp>

#include <cstring>
#include <exception>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

/**
 * @namespace nx::core
 * @brief Contains simplnx core types and functions.
 */
namespace nx::core
{

/**
 * @class DataStore
 * @brief Stores typed values in contiguous in-memory storage.
 * @tparam T Stored value type.
 */
template <typename T>
class DataStore : public AbstractDataStore<T>
{
public:
  /**
   * @brief Names the abstract data-store base type.
   */
  using ParentType = AbstractDataStore<T>;

  /**
   * @brief Names the stored value type.
   */
  using value_type = typename AbstractDataStore<T>::value_type;

  /**
   * @brief Names the mutable value-proxy type.
   */
  using reference = typename AbstractDataStore<T>::reference;

  /**
   * @brief Names the DataStore record type.
   */
  static constexpr const char k_DataStore[] = "DataStore";

  /**
   * @brief Names the data-object identifier record.
   */
  static constexpr const char k_DataObjectId[] = "DataObjectId";

  /**
   * @brief Names the data-array type record.
   */
  static constexpr const char k_DataArrayTypeName[] = "DataArray";

  /**
   * @brief Creates a one-component data store.
   * @param numTuples Number of tuples.
   * @param initValue Initial value retained for future growth; nullopt leaves initial elements unwritten.
   */
  DataStore(usize numTuples, std::optional<T> initValue)
  : DataStore({numTuples}, {1}, initValue)
  {
  }

  /**
   * @brief Creates a data store with a tuple and component shape.
   * @param tupleShape Tuple dimensions in slowest-to-fastest order.
   * @param componentShape Component dimensions in slowest-to-fastest order.
   * @param initValue Initial value retained for future growth; nullopt leaves initial elements unwritten.
   */
  DataStore(ShapeType tupleShape, ShapeType componentShape, std::optional<T> initValue)
  : ParentType(initValue)
  , m_ComponentShape(std::move(componentShape))
  , m_TupleShape(std::move(tupleShape))
  , m_NumComponents(std::accumulate(m_ComponentShape.cbegin(), m_ComponentShape.cend(), static_cast<usize>(1), std::multiplies<>()))
  , m_NumTuples(std::accumulate(m_TupleShape.cbegin(), m_TupleShape.cend(), static_cast<usize>(1), std::multiplies<>()))
  {
    // new value_type[n] leaves the buffer uninitialized. Value initialization would add a full pass before the caller overwrites these values.
    // It would also hide reads of unwritten elements behind plausible zeros.
    // NOLINTNEXTLINE(cppcoreguidelines-prefer-member-initializer) getSize() reads m_NumComponents and m_NumTuples, which are declared after m_Data and so are initialized after it.
    m_Data = std::unique_ptr<value_type[]>(new value_type[this->getSize()]);
    if(initValue.has_value())
    {
      std::fill_n(data(), this->getSize(), *initValue);
    }
  }

  /**
   * @brief Takes ownership of an existing value buffer.
   *
   * The buffer must hold getSize() values for the supplied shapes. Future growth
   * uses a mudflap value because the constructor has no initialization value.
   * @param buffer Owning contiguous value buffer.
   * @param tupleShape Tuple dimensions in slowest-to-fastest order.
   * @param componentShape Component dimensions in slowest-to-fastest order.
   */
  DataStore(std::unique_ptr<value_type[]> buffer, ShapeType tupleShape, ShapeType componentShape)
  : ParentType(GetMudflap<T>())
  , m_ComponentShape(std::move(componentShape))
  , m_TupleShape(std::move(tupleShape))
  , m_Data(std::move(buffer))
  , m_NumComponents(std::accumulate(m_ComponentShape.cbegin(), m_ComponentShape.cend(), static_cast<usize>(1), std::multiplies<>()))
  , m_NumTuples(std::accumulate(m_TupleShape.cbegin(), m_TupleShape.cend(), static_cast<usize>(1), std::multiplies<>()))
  {
  }

  /**
   * @brief Copies a data store and its values.
   * @param other Source data store.
   */
  DataStore(const DataStore& other)
  : ParentType(other)
  , m_ComponentShape(other.m_ComponentShape)
  , m_TupleShape(other.m_TupleShape)
  , m_NumComponents(other.m_NumComponents)
  , m_NumTuples(other.m_NumTuples)
  {
    const usize count = other.getSize();
    auto* dataPtr = new value_type[count];
    std::memcpy(dataPtr, other.m_Data.get(), count * sizeof(T));
    m_Data.reset(dataPtr);
  }

  /**
   * @brief Moves a data store and its values.
   * @param other Source data store.
   */
  DataStore(DataStore&& other) noexcept = default;

  DataStore& operator=(const DataStore& rhs) = delete;

  /**
   * @brief Moves data-store state into this store.
   * @param rhs Source data store.
   * @return This data store.
   */
  DataStore& operator=(DataStore&& rhs) noexcept
  {
    m_ComponentShape = std::move(rhs.m_ComponentShape);
    m_TupleShape = std::move(rhs.m_TupleShape);
    m_Data = std::move(rhs.m_Data);
    m_NumComponents = rhs.m_NumComponents;
    m_NumTuples = rhs.m_NumTuples;
    this->setInitValue(rhs.getInitValue());
    return *this;
  }

  /**
   * @brief Destroys the data store.
   */
  ~DataStore() override = default;

  usize getNumberOfTuples() const override
  {
    return m_NumTuples;
  }

  /**
   * @brief Returns the contiguous value buffer.
   * @return Pointer valid until this store is resized, moved, or destroyed.
   */
  const T* data() const
  {
    return m_Data.get();
  }

  /**
   * @brief Returns the contiguous mutable value buffer.
   * @return Pointer valid until this store is resized, moved, or destroyed.
   */
  T* data()
  {
    return m_Data.get();
  }

  usize getNumberOfComponents() const override
  {
    return m_NumComponents;
  }

  const ShapeType& getTupleShape() const override
  {
    return m_TupleShape;
  }

  const ShapeType& getComponentShape() const override
  {
    return m_ComponentShape;
  }

  IDataStore::StoreType getStoreType() const override
  {
    return IDataStore::StoreType::InMemory;
  }

  /**
   * @brief Returns no recovery metadata.
   * @return Empty metadata map because recovery stores in-memory values.
   */
  std::map<std::string, std::string> getRecoveryMetadata() const override
  {
    return {};
  }

  /**
   * @brief Changes the tuple shape.
   *
   * A size change retains values in the shared prefix. When existing storage
   * grows, added values use the initialization or mudflap value. A size change can invalidate pointers and spans.
   * @param tupleShape New tuple dimensions in slowest-to-fastest order.
   * @return Valid on success. A tuple, element or byte count that overflows usize, or an allocation failure, returns error -6035 and preserves the prior store.
   *
   * The Result contract prevents an allocation failure from escaping across the store boundary.
   */
  [[nodiscard]] Result<> resizeTuples(const ShapeType& tupleShape) override
  {
    try
    {
      const auto multiplyOverflows = [](usize a, usize b) { return a != 0 && b > (std::numeric_limits<usize>::max)() / a; };
      // Any zero dimension makes the tuple count zero, so a partial product of the other dimensions cannot overflow it.
      const bool hasZeroDimension = std::ranges::find(tupleShape, 0) != tupleShape.cend();
      usize totalTuples = hasZeroDimension ? 0 : 1;
      if(!hasZeroDimension)
      {
        for(const usize dimension : tupleShape)
        {
          if(multiplyOverflows(totalTuples, dimension))
          {
            return MakeErrorResult(-6035, fmt::format("DataStore resize to shape [{}] failed: the tuple count exceeds the maximum addressable size", fmt::join(tupleShape, ", ")));
          }
          totalTuples *= dimension;
        }
      }
      if(multiplyOverflows(getNumberOfComponents(), totalTuples))
      {
        return MakeErrorResult(-6035, fmt::format("DataStore resize to shape [{}] failed: the element count exceeds the maximum addressable size", fmt::join(tupleShape, ", ")));
      }
      const usize newSize = getNumberOfComponents() * totalTuples;
      if(multiplyOverflows(newSize, sizeof(value_type)))
      {
        return MakeErrorResult(-6035, fmt::format("DataStore resize to shape [{}] failed: the byte count exceeds the maximum addressable size", fmt::join(tupleShape, ", ")));
      }
      ShapeType newTupleShape = tupleShape;
      const usize oldSize = this->getSize();

      if(newSize == oldSize && m_Data != nullptr)
      {
        m_TupleShape = std::move(newTupleShape);
        m_NumTuples = totalTuples;
        return {};
      }

      // new value_type[n] leaves the buffer uninitialized. The following loops copy the retained prefix and initialize the new tail.
      // Value initialization would repeat that work.
      std::unique_ptr<value_type[]> data(new value_type[newSize]);
      if(m_Data != nullptr)
      {
        for(usize valueIndex = 0; valueIndex < newSize && valueIndex < oldSize; ++valueIndex)
        {
          data[valueIndex] = m_Data[valueIndex];
        }

        const T initValue = this->getGrowthInitValue();
        for(usize valueIndex = oldSize; valueIndex < newSize; ++valueIndex)
        {
          data[valueIndex] = initValue;
        }
      }

      m_Data = std::move(data);
      m_TupleShape = std::move(newTupleShape);
      m_NumTuples = totalTuples;
    } catch(const std::exception& exception)
    {
      return MakeErrorResult(-6035, fmt::format("DataStore resize to shape [{}] failed: {}", fmt::join(tupleShape, ", "), exception.what()));
    }

    return {};
  }

  value_type getValue(usize index) const override
  {
    return m_Data.get()[index];
  }

  /**
   * @brief Stores a value at a flat index.
   * @param index Flat value index.
   * @param value Value to store.
   */
  void setValue(usize index, value_type value) override
  {
    m_Data.get()[index] = value;
  }

  /**
   * @brief Copies contiguous values into caller-owned storage.
   *
   * This is the in-memory fast path for storage-neutral bulk I/O.
   * @param startIndex First flat value index to read.
   * @param buffer Receives copied values.
   * @return Valid on success. Error -6030 reports an invalid range. Error -6032 reports a missing value buffer.
   */
  [[nodiscard]] Result<> copyIntoBuffer(usize startIndex, nonstd::span<T> buffer) const override
  {
    const usize count = buffer.size();

    if(startIndex > this->getSize() || count > this->getSize() - startIndex)
    {
      return MakeErrorResult(-6030, fmt::format("DataStore bulk read [{}..{}) failed: requested range exceeds store size {}.", startIndex, startIndex + count, this->getSize()));
    }
    if(count > 0 && m_Data == nullptr)
    {
      return MakeErrorResult(-6032, fmt::format("DataStore bulk read [{}..{}) failed: the store has no allocated value buffer.", startIndex, startIndex + count));
    }

    std::copy(m_Data.get() + startIndex, m_Data.get() + startIndex + count, buffer.data());
    return {};
  }

  /**
   * @brief Copies caller-owned values into contiguous storage.
   *
   * This is the in-memory fast path for storage-neutral bulk I/O.
   * @param startIndex First flat value index to write.
   * @param buffer Values to copy.
   * @return Valid on success. Error -6031 reports an invalid range. Error -6033 reports a missing value buffer.
   */
  [[nodiscard]] Result<> copyFromBuffer(usize startIndex, nonstd::span<const T> buffer) override
  {
    const usize count = buffer.size();

    if(startIndex > this->getSize() || count > this->getSize() - startIndex)
    {
      return MakeErrorResult(-6031, fmt::format("DataStore bulk write [{}..{}) failed: requested range exceeds store size {}.", startIndex, startIndex + count, this->getSize()));
    }
    if(count > 0 && m_Data == nullptr)
    {
      return MakeErrorResult(-6033, fmt::format("DataStore bulk write [{}..{}) failed: the store has no allocated value buffer.", startIndex, startIndex + count));
    }

    std::copy(buffer.begin(), buffer.end(), m_Data.get() + startIndex);
    return {};
  }

  /**
   * @brief Reads a tuple-space extent into a new value vector.
   *
   * The 3D path copies contiguous X rows. Strided and other dimensions use
   * index mapping. Boolean output writes packed vector values without a temporary.
   * @param extent Tuple-space extent with minimum, maximum, and stride values.
   * @return Extent values on success. Error -6034 reports an invalid extent. Error -6032 reports a read or allocation failure.
   */
  [[nodiscard]] Result<std::vector<T>> readExtent(const Extent& extent) const override
  {
    const ShapeType& tupleShape = getTupleShape();
    const usize tupleDimensions = tupleShape.size();

    if(extent.dimensions() != tupleDimensions)
    {
      return MakeErrorResult<std::vector<T>>(-6034, fmt::format("DataStore extent read failed: extent rank {} does not match tuple-shape rank {}.", extent.dimensions(), tupleDimensions));
    }
    for(usize dimension = 0; dimension < tupleDimensions; ++dimension)
    {
      if(extent.stride[dimension] == 0 || extent.min[dimension] > extent.max[dimension] || extent.max[dimension] >= tupleShape[dimension])
      {
        return MakeErrorResult<std::vector<T>>(-6034, fmt::format("DataStore extent read failed: dimension {} has range [{}..{}], stride {}, and tuple bound {}.", dimension, extent.min[dimension],
                                                                  extent.max[dimension], extent.stride[dimension], tupleShape[dimension]));
      }
    }

    usize totalValues = 0;
    try
    {
      const uint64 extentTuples = extent.totalElements();
      const usize numComponents = getNumberOfComponents();
      if(numComponents > 0 && extentTuples > std::numeric_limits<usize>::max() / numComponents)
      {
        return MakeErrorResult<std::vector<T>>(-6034, fmt::format("DataStore extent read failed: {} tuples with {} components exceed the addressable value count.", extentTuples, numComponents));
      }
      totalValues = static_cast<usize>(extentTuples) * numComponents;
    } catch(const std::exception& exception)
    {
      return MakeErrorResult<std::vector<T>>(-6034, fmt::format("DataStore extent read failed: the extent element count is invalid: {}", exception.what()));
    }
    if(totalValues > 0 && m_Data == nullptr)
    {
      return MakeErrorResult<std::vector<T>>(-6032, "DataStore extent read failed: the store has no allocated value buffer.");
    }
    std::vector<T> result;
    try
    {
      result.resize(totalValues);
    } catch(const std::exception& exception)
    {
      return MakeErrorResult<std::vector<T>>(-6032, fmt::format("DataStore extent read failed: result allocation for {} values failed: {}", totalValues, exception.what()));
    }
    if constexpr(std::is_same_v<T, bool>)
    {
      // Packed vector<bool> storage requires direct proxy writes.
      const usize numComponents = getNumberOfComponents();
      const usize outputTupleCount = static_cast<usize>(extent.totalElements());
      for(usize outputTupleIndex = 0; outputTupleIndex < outputTupleCount; ++outputTupleIndex)
      {
        uint64 remainingOutputIndex = static_cast<uint64>(outputTupleIndex);
        uint64 sourceTupleIndex = 0;
        uint64 sourceDimensionStride = 1;
        for(usize dimension = tupleDimensions; dimension-- > 0;)
        {
          const uint64 extentDimensionSize = extent.size(dimension);
          const uint64 extentCoordinate = remainingOutputIndex % extentDimensionSize;
          remainingOutputIndex /= extentDimensionSize;
          const uint64 sourceCoordinate = extent.min[dimension] + extentCoordinate * extent.stride[dimension];
          sourceTupleIndex += sourceCoordinate * sourceDimensionStride;
          sourceDimensionStride *= static_cast<uint64>(tupleShape[dimension]);
        }

        const usize sourceValueIndex = static_cast<usize>(sourceTupleIndex) * numComponents;
        const usize destinationValueIndex = outputTupleIndex * numComponents;
        for(usize componentIndex = 0; componentIndex < numComponents; ++componentIndex)
        {
          result[destinationValueIndex + componentIndex] = m_Data[sourceValueIndex + componentIndex];
        }
      }
      return {std::move(result)};
    }
    else
    {
      Result<> readResult = readExtentIntoBuffer(extent, nonstd::span<T>(result.data(), result.size()));
      if(readResult.invalid())
      {
        return ConvertInvalidResult<std::vector<T>>(std::move(readResult));
      }
      return {std::move(result)};
    }
  }

  /**
   * @brief Reads a validated resident extent without data scratch allocation.
   * @param extent Supplies tuple-space coordinates.
   * @param destination Receives every component of each selected tuple.
   * @param scratchBudgetBytes Limits data scratch; supported resident reads need zero bytes.
   * @return True on completion, false for bool, or an error before destination transfer.
   */
  [[nodiscard]] Result<bool> readExtentIntoBufferBounded(const Extent& extent, nonstd::span<T> destination, uint64 scratchBudgetBytes) const override
  {
    static_cast<void>(scratchBudgetBytes);
    Result<> diagnostic;
    if constexpr(std::is_same_v<T, bool>)
    {
      diagnostic = MakeWarningVoidResult(bounded_read::Unsupported, "Bounded numeric reads do not support bool stores.");
      return ConvertResultTo(std::move(diagnostic), false);
    }
    uint64 components = 1;
    for(const auto size : getComponentShape())
    {
      if(size == 0 || !bounded_read::Multiply(components, static_cast<uint64>(size), components))
      {
        return MakeErrorResult<bool>(bounded_read::InvalidExtent, "Bounded read component shape is empty or overflows uint64.");
      }
    }
    uint64 selectedTuples = 0;
    const auto status = bounded_read::ValidateExtent(extent, getTupleShape(), components, destination.size(), selectedTuples, diagnostic, sizeof(T));
    if(status != bounded_read::Status::Complete)
    {
      return ConvertResultTo(std::move(diagnostic), false);
    }
    if(m_Data == nullptr)
    {
      return MakeErrorResult<bool>(bounded_read::ReadFailure, "Bounded resident read has no allocated source buffer.");
    }
    const int exceptions = std::uncaught_exceptions();
    auto publish = MakeScopeGuard([&]() noexcept {
      if(std::uncaught_exceptions() != exceptions)
      {
        return;
      }
      // All products are checked above. Map each selected tuple without coordinate allocation.
      const auto& shape = getTupleShape();
      for(uint64 outputTuple = 0; outputTuple < selectedTuples; ++outputTuple)
      {
        uint64 remaining = outputTuple;
        uint64 sourceTuple = 0;
        uint64 sourceStride = 1;
        for(usize reverse = shape.size(); reverse != 0; --reverse)
        {
          const usize dimension = reverse - 1;
          const uint64 count = (extent.max[dimension] - extent.min[dimension]) / extent.stride[dimension] + 1;
          const uint64 coordinate = extent.min[dimension] + (remaining % count) * extent.stride[dimension];
          remaining /= count;
          sourceTuple += coordinate * sourceStride;
          sourceStride *= static_cast<uint64>(shape[dimension]);
        }
        const usize sourceOffset = static_cast<usize>(sourceTuple * components);
        const usize outputOffset = static_cast<usize>(outputTuple * components);
        for(usize component = 0; component < static_cast<usize>(components); ++component)
        {
          destination[outputOffset + component] = m_Data[sourceOffset + component];
        }
      }
    });
    // A prvalue constructs the actual return object before the publication guard runs.
#if SIMPLNX_BUILD_TESTS
    return Result<bool>{true, bounded_read::MakeSuccessWarningsForTesting()};
#else
    return Result<bool>{true};
#endif
  }

  /**
   * @brief Reads a tuple-space extent into caller-owned storage.
   *
   * The 3D path copies contiguous X rows. Other layouts use index mapping.
   * @param extent Tuple-space extent with minimum, maximum, and stride values.
   * @param destination Receives exactly `extent.totalElements() * getNumberOfComponents()` values.
   * @return Valid on success. Error -6034 reports an invalid extent or destination size. Error -6032 reports a missing value buffer.
   */
  [[nodiscard]] Result<> readExtentIntoBuffer(const Extent& extent, nonstd::span<T> destination) const override
  {
    const ShapeType& tupleShape = getTupleShape();
    const usize tupleDimensions = tupleShape.size();
    const usize numComponents = getNumberOfComponents();

    if(extent.dimensions() != tupleDimensions)
    {
      return MakeErrorResult(-6034, fmt::format("DataStore extent read failed: extent rank {} does not match tuple-shape rank {}.", extent.dimensions(), tupleDimensions));
    }
    for(usize dimension = 0; dimension < tupleDimensions; ++dimension)
    {
      if(extent.stride[dimension] == 0 || extent.min[dimension] > extent.max[dimension] || extent.max[dimension] >= tupleShape[dimension])
      {
        return MakeErrorResult(-6034, fmt::format("DataStore extent read failed: dimension {} has range [{}..{}], stride {}, and tuple bound {}.", dimension, extent.min[dimension],
                                                  extent.max[dimension], extent.stride[dimension], tupleShape[dimension]));
      }
    }

    usize requiredValues = 0;
    try
    {
      const uint64 extentTuples = extent.totalElements();
      if(numComponents > 0 && extentTuples > std::numeric_limits<usize>::max() / numComponents)
      {
        return MakeErrorResult(-6034, fmt::format("DataStore extent read failed: {} tuples with {} components exceed the addressable value count.", extentTuples, numComponents));
      }
      requiredValues = static_cast<usize>(extentTuples) * numComponents;
    } catch(const std::exception& exception)
    {
      return MakeErrorResult(-6034, fmt::format("DataStore extent read failed: the extent element count is invalid: {}", exception.what()));
    }
    if(destination.size() != requiredValues)
    {
      return MakeErrorResult(-6034, fmt::format("DataStore extent read failed: destination has {} values; expected {}.", destination.size(), requiredValues));
    }
    if(requiredValues == 0)
    {
      return {};
    }
    if(m_Data == nullptr)
    {
      return MakeErrorResult(-6032, "DataStore extent read failed: the store has no allocated value buffer.");
    }

    const T* sourcePtr = m_Data.get();
    if(tupleDimensions == 3)
    {
      const uint64 dimY = tupleShape[1];
      const uint64 dimX = tupleShape[2];
      const uint64 xMin = extent.min[2];
      const uint64 xStride = extent.stride[2];
      const uint64 xCount = extent.size(2);

      usize outputIndex = 0;
      for(uint64 z = extent.min[0]; z <= extent.max[0]; z += extent.stride[0])
      {
        for(uint64 y = extent.min[1]; y <= extent.max[1]; y += extent.stride[1])
        {
          const usize sourceRowStart = static_cast<usize>((z * dimY + y) * dimX + xMin) * numComponents;
          if constexpr(!std::is_same_v<T, bool>)
          {
            if(xStride == 1)
            {
              const usize rowValues = static_cast<usize>(xCount) * numComponents;
              std::memcpy(destination.data() + outputIndex, sourcePtr + sourceRowStart, rowValues * sizeof(T));
              outputIndex += rowValues;
              continue;
            }
          }

          for(uint64 xIndex = 0; xIndex < xCount; ++xIndex)
          {
            const usize sourceOffset = sourceRowStart + static_cast<usize>(xIndex * xStride) * numComponents;
            for(usize componentIndex = 0; componentIndex < numComponents; ++componentIndex)
            {
              destination[outputIndex + componentIndex] = sourcePtr[sourceOffset + componentIndex];
            }
            outputIndex += numComponents;
          }
        }
      }
      return {};
    }

    if(tupleDimensions == 1)
    {
      const uint64 startTuple = extent.min[0];
      const uint64 tupleCount = extent.size(0);
      const uint64 tupleStride = extent.stride[0];
      usize outputIndex = 0;
      for(uint64 tupleOffset = 0; tupleOffset < tupleCount; ++tupleOffset)
      {
        const usize sourceIndex = static_cast<usize>(startTuple + tupleOffset * tupleStride) * numComponents;
        for(usize componentIndex = 0; componentIndex < numComponents; ++componentIndex)
        {
          destination[outputIndex + componentIndex] = sourcePtr[sourceIndex + componentIndex];
        }
        outputIndex += numComponents;
      }
      return {};
    }

    const usize outputTupleCount = static_cast<usize>(extent.totalElements());
    for(usize outputTupleIndex = 0; outputTupleIndex < outputTupleCount; ++outputTupleIndex)
    {
      uint64 remainingOutputIndex = static_cast<uint64>(outputTupleIndex);
      uint64 sourceTupleIndex = 0;
      uint64 sourceDimensionStride = 1;
      for(usize dimension = tupleDimensions; dimension-- > 0;)
      {
        const uint64 extentDimensionSize = extent.size(dimension);
        const uint64 extentCoordinate = remainingOutputIndex % extentDimensionSize;
        remainingOutputIndex /= extentDimensionSize;
        const uint64 sourceCoordinate = extent.min[dimension] + extentCoordinate * extent.stride[dimension];
        sourceTupleIndex += sourceCoordinate * sourceDimensionStride;
        sourceDimensionStride *= static_cast<uint64>(tupleShape[dimension]);
      }

      const usize sourceValueIndex = static_cast<usize>(sourceTupleIndex) * numComponents;
      const usize destinationValueIndex = outputTupleIndex * numComponents;
      for(usize componentIndex = 0; componentIndex < numComponents; ++componentIndex)
      {
        destination[destinationValueIndex + componentIndex] = sourcePtr[sourceValueIndex + componentIndex];
      }
    }
    return {};
  }

  /**
   * @brief Writes values into a tuple-space extent.
   *
   * The 3D path copies contiguous X rows. The 1D path writes strided tuples.
   * Other ranks return an error. The span must contain exactly
   * `extent.totalElements() * getNumberOfComponents()` values.
   * @param extent Tuple-space extent with minimum, maximum, and stride values.
   * @param data Values in row-major, component-fastest order.
   * @return Valid on success. Error -6034 reports invalid arguments. Error -6033 reports a missing value buffer. Error -6037 reports an unsupported rank.
   */
  [[nodiscard]] Result<> writeExtent(const Extent& extent, nonstd::span<const T> data) override
  {
    const ShapeType& tupleShape = getTupleShape();
    const usize tupleDims = tupleShape.size();
    const usize numComp = getNumberOfComponents();

    if(extent.dimensions() != tupleDims)
    {
      return MakeErrorResult(-6034, fmt::format("DataStore extent write failed: extent rank {} does not match tuple-shape rank {}.", extent.dimensions(), tupleDims));
    }
    if(tupleDims != 1 && tupleDims != 3)
    {
      return MakeErrorResult(-6037, fmt::format("DataStore extent write failed: tuple-shape rank {} is unsupported. Supported ranks are 1 and 3.", tupleDims));
    }
    for(usize d = 0; d < tupleDims; ++d)
    {
      if(extent.stride[d] == 0 || extent.min[d] > extent.max[d] || extent.max[d] >= tupleShape[d])
      {
        return MakeErrorResult(
            -6034, fmt::format("DataStore extent write failed: dimension {} has range [{}..{}], stride {}, and tuple bound {}.", d, extent.min[d], extent.max[d], extent.stride[d], tupleShape[d]));
      }
    }

    usize totalIn = 0;
    try
    {
      const uint64 extentTuples = extent.totalElements();
      if(numComp > 0 && extentTuples > std::numeric_limits<usize>::max() / numComp)
      {
        return MakeErrorResult(-6034, fmt::format("DataStore extent write failed: {} tuples with {} components exceed the addressable value count.", extentTuples, numComp));
      }
      totalIn = static_cast<usize>(extentTuples) * numComp;
    } catch(const std::exception& exception)
    {
      return MakeErrorResult(-6034, fmt::format("DataStore extent write failed: the extent element count is invalid: {}", exception.what()));
    }
    if(data.size() != totalIn)
    {
      return MakeErrorResult(-6034, fmt::format("DataStore extent write failed: source has {} values; expected {}.", data.size(), totalIn));
    }
    if(totalIn == 0)
    {
      return {};
    }
    if(m_Data == nullptr)
    {
      return MakeErrorResult(-6033, "DataStore extent write failed: the store has no allocated value buffer.");
    }

    T* destBasePtr = m_Data.get();

    if(tupleDims == 3)
    {
      const uint64 dimY = tupleShape[1];
      const uint64 dimX = tupleShape[2];
      const uint64 xMin = extent.min[2];
      const uint64 xStride = extent.stride[2];
      const uint64 xCountStrided = extent.size(2);

      usize srcIdx = 0;
      for(uint64 z = extent.min[0]; z <= extent.max[0]; z += extent.stride[0])
      {
        for(uint64 y = extent.min[1]; y <= extent.max[1]; y += extent.stride[1])
        {
          const usize destRowStart = static_cast<usize>((z * dimY + y) * dimX + xMin) * numComp;
          if constexpr(!std::is_same_v<T, bool>)
          {
            if(xStride == 1)
            {
              const usize elements = static_cast<usize>(xCountStrided) * numComp;
              std::memcpy(destBasePtr + destRowStart, data.data() + srcIdx, elements * sizeof(T));
              srcIdx += elements;
              continue;
            }
          }
          // Strided and boolean values require tuple-by-tuple writes.
          for(uint64 xi = 0; xi < xCountStrided; ++xi)
          {
            const usize destOff = destRowStart + static_cast<usize>(xi * xStride) * numComp;
            for(usize c = 0; c < numComp; ++c)
            {
              destBasePtr[destOff + c] = data[srcIdx + c];
            }
            srcIdx += numComp;
          }
        }
      }
      return {};
    }

    if(tupleDims == 1)
    {
      const uint64 startTuple = extent.min[0];
      const uint64 count = extent.size(0);
      const uint64 stride = extent.stride[0];
      usize srcIdx = 0;
      for(uint64 i = 0; i < count; ++i)
      {
        const usize destIdx = static_cast<usize>(startTuple + i * stride) * numComp;
        for(usize c = 0; c < numComp; ++c)
        {
          destBasePtr[destIdx + c] = data[srcIdx + c];
        }
        srcIdx += numComp;
      }
    }
    return {};
  }

  /**
   * @brief Returns a value at a flat index.
   * @param index Flat value index.
   * @return Stored value.
   * @throws std::out_of_range If index is not valid.
   */
  value_type at(usize index) const override
  {
    if(index >= this->getSize())
    {
      throw std::out_of_range(fmt::format("DataStore::at({}) is out of bounds. Size={}", index, this->getSize()));
    }
    return m_Data.get()[index];
  }

  /**
   * @brief Adds a value at a flat index.
   * @param index Flat value index.
   * @param value Value to add.
   * @throws std::runtime_error If T is bool.
   */
  void add(usize index, value_type value) override
  {
    if constexpr(!std::is_same_v<T, bool>)
    {
      m_Data.get()[index] += value;
    }
    else
    {
      throw std::runtime_error("DataStore<bool>::add() invalid operator");
    }
  }

  /**
   * @brief Subtracts a value at a flat index.
   * @param index Flat value index.
   * @param value Value to subtract.
   * @throws std::runtime_error If T is bool.
   */
  void sub(usize index, value_type value) override
  {
    if constexpr(!std::is_same_v<T, bool>)
    {
      m_Data.get()[index] -= value;
    }
    else
    {
      throw std::runtime_error("DataStore<bool>::sub() invalid operator");
    }
  }

  /**
   * @brief Multiplies a value at a flat index.
   * @param index Flat value index.
   * @param value Multiplier.
   * @throws std::runtime_error If T is bool.
   */
  void mul(usize index, value_type value) override
  {
    if constexpr(!std::is_same_v<T, bool>)
    {
      m_Data.get()[index] *= value;
    }
    else
    {
      throw std::runtime_error("DataStore<bool>::mul() invalid operator");
    }
  }

  /**
   * @brief Divides a value at a flat index.
   * @param index Flat value index.
   * @param value Divisor.
   * @throws std::runtime_error If T is bool.
   */
  void div(usize index, value_type value) override
  {
    if constexpr(!std::is_same_v<T, bool>)
    {
      m_Data.get()[index] /= value;
    }
    else
    {
      throw std::runtime_error("DataStore<bool>::div() invalid operator");
    }
  }

  /**
   * @brief Replaces a value with its remainder.
   * @param index Flat value index.
   * @param value Divisor.
   * @throws std::runtime_error If T is bool or floating point.
   */
  void rem(usize index, value_type value) override
  {
    if constexpr(!std::is_same_v<T, bool> && !std::is_floating_point_v<T>)
    {
      m_Data.get()[index] %= value;
    }
    else
    {
      throw std::runtime_error("DataStore::rem() invalid operator for bool or floating point");
    }
  }

  /**
   * @brief Applies a bitwise AND at a flat index.
   * @param index Flat value index.
   * @param value Operand.
   * @throws std::runtime_error If T is bool or floating point.
   */
  void bitwiseAND(usize index, value_type value) override
  {
    if constexpr(!std::is_same_v<T, bool> && !std::is_floating_point_v<T>)
    {
      m_Data.get()[index] &= value;
    }
    else
    {
      throw std::runtime_error("DataStore::bitwiseAND() invalid operator for bool or floating point");
    }
  }

  /**
   * @brief Applies a bitwise OR at a flat index.
   * @param index Flat value index.
   * @param value Operand.
   * @throws std::runtime_error If T is bool or floating point.
   */
  void bitwiseOR(usize index, value_type value) override
  {
    if constexpr(!std::is_same_v<T, bool> && !std::is_floating_point_v<T>)
    {
      m_Data.get()[index] |= value;
    }
    else
    {
      throw std::runtime_error("DataStore::bitwiseOR() invalid operator for bool or floating point");
    }
  }

  /**
   * @brief Applies a bitwise XOR at a flat index.
   * @param index Flat value index.
   * @param value Operand.
   * @throws std::runtime_error If T is bool or floating point.
   */
  void bitwiseXOR(usize index, value_type value) override
  {
    if constexpr(!std::is_same_v<T, bool> && !std::is_floating_point_v<T>)
    {
      m_Data.get()[index] ^= value;
    }
    else
    {
      throw std::runtime_error("DataStore::bitwiseXOR() invalid operator for bool or floating point");
    }
  }

  /**
   * @brief Shifts a value left at a flat index.
   * @param index Flat value index.
   * @param value Shift count.
   * @throws std::runtime_error If T is bool or floating point.
   */
  void bitwiseLShift(usize index, value_type value) override
  {
    if constexpr(!std::is_same_v<T, bool> && !std::is_floating_point_v<T>)
    {
      m_Data.get()[index] <<= value;
    }
    else
    {
      throw std::runtime_error("DataStore::bitwiseLShift() invalid operator for bool or floating point");
    }
  }

  /**
   * @brief Shifts a value right at a flat index.
   * @param index Flat value index.
   * @param value Shift count.
   * @throws std::runtime_error If T is bool or floating point.
   */
  void bitwiseRShift(usize index, value_type value) override
  {
    if constexpr(!std::is_same_v<T, bool> && !std::is_floating_point_v<T>)
    {
      m_Data.get()[index] >>= value;
    }
    else
    {
      throw std::runtime_error("DataStore::bitwiseRShift() invalid operator for bool or floating point");
    }
  }

  /**
   * @brief Swaps the byte order of a value.
   * @param index Flat value index.
   */
  void byteSwap(usize index) override
  {
    T& element = m_Data.get()[index];
    element = nx::core::Byteswap(element);
  }

  /**
   * @brief Swaps two values.
   * @param index1 First flat value index.
   * @param index2 Second flat value index.
   */
  void swap(usize index1, usize index2) override
  {
    std::swap(m_Data.get()[index1], m_Data.get()[index2]);
  }

  /**
   * @brief Copies numeric storage into the required destination format.
   * @param destinationFormat Resolved destination format; empty and the canonical in-memory name select memory.
   * @return Independent values with the same shape, or an independent placeholder without values.
   * @throws std::runtime_error If the selected factory or copy fails, or an OOC build rejects an unavailable format.
   * @throws std::bad_alloc If an allocation fails.
   *
   * In-core builds use memory for unavailable formats. OOC builds reject unavailable formats. Factory failures never fall back.
   * The numeric transfer buffer uses at most 1 MiB. Backend buffers can hold a complete tuple.
   * @warning Explicit in-memory selection requires a complete resident destination and can exhaust available RAM.
   * This store obeys destinationFormat and does not resolve storage policy itself.
   * Resolve the destination policy before this call. Use DataArray::deepCopy for automatic policy selection.
   * @see DataArray::deepCopy
   */
  std::unique_ptr<IDataStore> deepCopy(const std::string& destinationFormat) const override
  {
    return CopyDataStore(*this, destinationFormat);
  }

  /**
   * @brief Creates an in-memory store with the same shapes.
   * @return Owning store initialized with zero values.
   */
  std::unique_ptr<IDataStore> createNewInstance() const override
  {
    return std::make_unique<DataStore<T>>(this->getTupleShape(), this->getComponentShape(), static_cast<T>(0));
  }

  /**
   * @brief Creates a mutable span over contiguous values.
   * @return Span valid until this store is resized, moved, or destroyed.
   */
  nonstd::span<T> createSpan()
  {
    return {data(), this->getSize()};
  }

  /**
   * @brief Creates a read-only span over contiguous values.
   * @return Span valid until this store is resized, moved, or destroyed.
   */
  nonstd::span<const T> createSpan() const
  {
    return {data(), this->getSize()};
  }

  /**
   * @brief Writes contiguous values to a binary file.
   * @param absoluteFilePath Destination file path.
   * @return Error code and message.
   */
  std::pair<int32, std::string> writeBinaryFile(const std::string& absoluteFilePath) const override
  {
    std::ofstream outStrm(absoluteFilePath, std::ios_base::out | std::ios_base::binary);
    if(!outStrm.is_open())
    {
      return {-10170, fmt::format("File could not be opened for writing:\n  '{}'", absoluteFilePath)};
    }

    return writeBinaryFile(outStrm);
  }

  /**
   * @brief Writes contiguous values to a binary stream.
   * @param outputStream Destination stream.
   * @return Error code and message.
   */
  std::pair<int32, std::string> writeBinaryFile(std::ostream& outputStream) const override
  {
    usize totalElements = getNumberOfComponents() * getNumberOfTuples();

    outputStream.write(reinterpret_cast<char*>(m_Data.get()), sizeof(T) * totalElements);

    if(outputStream.bad())
    {
      return {-10175, fmt::format("Error writing binary file:\n  Total Elements:'{}'\n", totalElements)};
    }

    return {0, ""};
  }

  /**
   * @brief Reads HDF5 values into contiguous storage.
   * @param dataset HDF5 dataset to read.
   * @return Error from the HDF5 read.
   */
  Result<> readHdf5(const hdf5::H5DatasetIO& dataset) override
  {
    return dataset.readIntoSpan(createSpan());
  }

  /**
   * @brief Writes contiguous values to an HDF5 dataset.
   * @param dataset HDF5 dataset to write.
   * @return Error from the HDF5 write.
   */
  Result<> writeHdf5(hdf5::H5DatasetIO& dataset) const override
  {
    hdf5::H5DatasetIO::DimsType dims(m_TupleShape.begin(), m_TupleShape.end());
    dims.insert(dims.end(), m_ComponentShape.begin(), m_ComponentShape.end());
    nonstd::span<const T> span = createSpan();
    return dataset.writeSpan(dims, span);
  }

private:
  ShapeType m_ComponentShape;
  ShapeType m_TupleShape;
  std::unique_ptr<value_type[]> m_Data = nullptr;
  usize m_NumComponents = {0};
  usize m_NumTuples = {0};
};

/**
 * @brief Names an in-memory uint8 data store.
 */
using UInt8DataStoreType = DataStore<uint8>;

/**
 * @brief Names an in-memory uint16 data store.
 */
using UInt16DataStoreType = DataStore<uint16>;

/**
 * @brief Names an in-memory uint32 data store.
 */
using UInt32DataStoreType = DataStore<uint32>;

/**
 * @brief Names an in-memory uint64 data store.
 */
using UInt64DataStoreType = DataStore<uint64>;

/**
 * @brief Names an in-memory int8 data store.
 */
using Int8DataStoreType = DataStore<int8>;

/**
 * @brief Names an in-memory int16 data store.
 */
using Int16DataStoreType = DataStore<int16>;

/**
 * @brief Names an in-memory int32 data store.
 */
using Int32DataStoreType = DataStore<int32>;

/**
 * @brief Names an in-memory int64 data store.
 */
using Int64DataStoreType = DataStore<int64>;

/**
 * @brief Names an in-memory bool data store.
 */
using BoolDataStoreType = DataStore<bool>;

/**
 * @brief Names an in-memory float32 data store.
 */
using Float32DataStoreType = DataStore<float32>;

/**
 * @brief Names an in-memory float64 data store.
 */
using Float64DataStoreType = DataStore<float64>;

// These 11 specializations are compiled once, in DataStore.cpp. Keep this list and the list in DataStore.cpp the same:
// a type missing there fails to link only on GCC and Clang, and a type missing here is compiled again in every
// consumer. Explicit instantiation compiles every non-template member, so each one must compile for all 11 types,
// including bool; guard type-specific code with `if constexpr`. MSVC is excluded on purpose: it compiles the in-class
// members in every consumer anyway, and importing them would need dllimport on these declarations.
#if !defined(_MSC_VER)
extern template class DataStore<int8>;
extern template class DataStore<uint8>;
extern template class DataStore<int16>;
extern template class DataStore<uint16>;
extern template class DataStore<int32>;
extern template class DataStore<uint32>;
extern template class DataStore<int64>;
extern template class DataStore<uint64>;
extern template class DataStore<float32>;
extern template class DataStore<float64>;
extern template class DataStore<bool>;
#endif

} // namespace nx::core
