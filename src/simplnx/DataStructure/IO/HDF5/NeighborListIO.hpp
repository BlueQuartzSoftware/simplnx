#pragma once

#include "DataStructureReader.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/TupleShapeType.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/EmptyListStore.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataArrayIO.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStoreIO.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureWriter.hpp"
#include "simplnx/DataStructure/IO/HDF5/IDataIO.hpp"
#include "simplnx/DataStructure/ListStore.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"

#include <algorithm>
#include <utility>
#include <vector>

namespace nx::core::hdf5
{

/**
 * @class NeighborListIO
 * @brief Reads and writes one NeighborList value type.
 * @tparam T Neighbor value type registered with this I/O factory.
 */
template <typename T>
class NeighborListIO : public IDataIO
{
public:
  using DataObjectType = NeighborList<T>;

  using StoreType = typename DataObjectType::StoreType;

  using SharedVectorType = typename DataObjectType::SharedVectorType;
  using StorePtrType = std::shared_ptr<StoreType>;

  NeighborListIO() = default;

  ~NeighborListIO() noexcept override = default;

  /**
   * @brief Reads packed neighbor values and their companion counts.
   * @param parentGroup HDF5 group that owns both datasets.
   * @param dataReader Packed neighbor-value dataset.
   * @param useEmptyDataStore True for metadata-only import.
   * @return The store, a null store with a recovery warning, or an error.
   *
   * Multidimensional lists record their axes on the values dataset. A linked
   * counts array can have its own axes but must have one count per row.
   * Older files use the counts array's shape. Metadata import reads no row values.
   */
  static Result<StorePtrType> ReadHdf5Data(const H5ContainerIO& parentGroup, const H5DatasetIO& dataReader, bool useEmptyDataStore)
  {
    auto countsName = dataReader.readStringAttribute("Linked NumNeighbors Dataset");
    if(countsName.invalid())
    {
      return ConvertInvalidResult<StorePtrType>(std::move(countsName));
    }
    auto countsReader = parentGroup.openDataset(countsName.value());
    const bool hasListShape = dataReader.hasAttribute(k_ListTupleShapeTag);
    if(hasListShape && dataReader.getAttributeClass(k_ListTupleShapeTag) != H5T_INTEGER)
    {
      return MakeErrorResult<StorePtrType>(k_InvalidShapeType, fmt::format("NeighborList '{}' requires integer tuple dimensions.", dataReader.getObjectPath()));
    }
    auto tupleShape = hasListShape ? dataReader.readVectorAttribute<usize>(k_ListTupleShapeTag) : i_data_store_io::ReadTupleShape(countsReader);
    if(tupleShape.invalid())
    {
      return ConvertInvalidResult<StorePtrType>(std::move(tupleShape));
    }
    if(tupleShape.value().empty())
    {
      return MakeErrorResult<StorePtrType>(k_EmptyShape, fmt::format("NeighborList '{}' requires at least one tuple dimension.", dataReader.getObjectPath()));
    }
    auto listShape = TupleShapeType::Create(tupleShape.value(), fmt::format("NeighborList '{}'", dataReader.getObjectPath()));
    if(listShape.invalid())
    {
      return ConvertInvalidResult<StorePtrType>(std::move(listShape));
    }

    const usize rows = RequireTupleCount(listShape.value().getNumberOfTuples());
    // Recovery files can omit the component shape of the counts array.
    if(countsReader.hasAttribute(io_constants::k_ComponentShapeTag))
    {
      auto componentShape = i_data_store_io::ReadComponentShape(countsReader);
      if(componentShape.invalid())
      {
        return ConvertInvalidResult<StorePtrType>(std::move(componentShape));
      }
      if(!std::ranges::all_of(componentShape.value(), [](usize extent) { return extent == 1; }))
      {
        return MakeErrorResult<StorePtrType>(k_InvalidCountsComponents,
                                             fmt::format("Store exactly one component per row in counts array '{}' for NeighborList '{}'.", countsReader.getObjectPath(), dataReader.getObjectPath()));
      }
    }
    if(hasListShape)
    {
      auto countsShape = i_data_store_io::ReadTupleShape(countsReader);
      if(countsShape.invalid())
      {
        return ConvertInvalidResult<StorePtrType>(std::move(countsShape));
      }
      auto countTuples = ComputeDimensionProduct(countsShape.value(), fmt::format("Counts array '{}'", countsReader.getObjectPath()));
      if(countTuples.invalid())
      {
        return ConvertInvalidResult<StorePtrType>(std::move(countTuples));
      }
      const usize countSize = countsReader.getNumElements();
      if(countsShape.value().empty() || countTuples.value() != rows || countSize != rows)
      {
        return MakeErrorResult<StorePtrType>(
            k_InconsistentRowCount, fmt::format("NeighborList '{}' declares {} rows. Check the shape of '{}' and its {} counts.", dataReader.getObjectPath(), rows, countsName.value(), countSize));
      }
    }

    if(useEmptyDataStore)
    {
      return {std::make_shared<EmptyListStore<T>>(listShape.value().requireDimensions())};
    }

    auto countsResult = data_store_io::ReadDataStoreIntoMemory<int32>(countsReader);
    if(countsResult.invalid())
    {
      return ConvertInvalidResult<StorePtrType>(std::move(countsResult));
    }
    auto counts = std::move(countsResult.value());
    auto result = ConvertResult(std::move(countsResult));
    if(counts == nullptr)
    {
      // A recovery placeholder cannot supply row boundaries.
      return ConvertResultTo<StorePtrType>(std::move(result), nullptr);
    }

    const usize packedSize = dataReader.getNumElements();
    usize remaining = packedSize;
    for(usize row = 0; row < rows; ++row)
    {
      const int32 length = (*counts)[row];
      if(packedSize == 0 && length != 0)
      {
        return ConvertInvalidResult<StorePtrType>(
            MergeResults(std::move(result), MakeErrorResult(k_EmptyPackedValues, fmt::format("NeighborList '{}' has no packed values. Set the count for row {} to zero or restore the missing values.",
                                                                                             dataReader.getObjectPath(), row))));
      }
      if(length < 0 || static_cast<usize>(length) > remaining || (length != 0 && !std::in_range<int32>(row)))
      {
        return ConvertInvalidResult<StorePtrType>(
            MergeResults(std::move(result),
                         MakeErrorResult(k_InvalidRow, fmt::format("Cannot read row {} of NeighborList '{}'. Check the count ({}) and packed values.", row, dataReader.getObjectPath(), length))));
      }
      remaining -= static_cast<usize>(length);
    }
    if(remaining != 0)
    {
      return ConvertInvalidResult<StorePtrType>(
          MergeResults(std::move(result), MakeErrorResult(k_UnusedPackedValues, fmt::format("NeighborList '{}' has {} unclaimed packed values. Correct the linked counts or remove the extra values.",
                                                                                            dataReader.getObjectPath(), remaining))));
    }

    auto store = std::make_shared<ListStore<T>>(listShape.value().requireDimensions());
    if(packedSize != 0)
    {
      DataStore<T> values(packedSize, std::nullopt);
      result = MergeResults(std::move(result), values.readHdf5(dataReader));
      if(result.invalid())
      {
        return ConvertInvalidResult<StorePtrType>(std::move(result));
      }
      usize offset = 0;
      for(usize row = 0; row < rows; ++row)
      {
        const auto length = static_cast<usize>((*counts)[row]);
        if(length != 0)
        {
          store->setList(static_cast<int32>(row), std::vector<T>(values.data() + offset, values.data() + offset + length));
          offset += length;
        }
      }
    }
    return ConvertResultTo<StorePtrType>(std::move(result), std::move(store));
  }

  /**
   * @brief Imports a NeighborList from HDF5.
   * @param dataStructureReader Destination reader context.
   * @param parentGroup HDF5 group that owns the datasets.
   * @param objectName NeighborList name.
   * @param importId Imported object identifier.
   * @param parentId Optional parent object identifier.
   * @param useEmptyDataStore True for metadata-only import.
   * @return Import warnings or errors.
   */
  Result<> readData(DataStructureReader& dataStructureReader, const GroupReaderType& parentGroup, const std::string& objectName, DataObject::IdType importId,
                    const std::optional<DataObject::IdType>& parentId, bool useEmptyDataStore = false) const override
  {
    auto datasetReader = parentGroup.openDataset(objectName);
    auto store = ReadHdf5Data(parentGroup, datasetReader, useEmptyDataStore);
    if(store.invalid() || store.value() == nullptr)
    {
      return ConvertResult(std::move(store));
    }

    if(DataObjectType::Import(dataStructureReader.getDataStructure(), objectName, importId, store.value(), parentId) == nullptr)
    {
      return MergeResults(ConvertResult(std::move(store)), MakeErrorResult(-505, fmt::format("Failed to import NeighborList '{}' from HDF5.", objectName)));
    }
    return ConvertResult(std::move(store));
  }

  /**
   * @brief Materializes a deferred NeighborList import.
   * @param dataStructure Destination data structure.
   * @param dataPath Imported NeighborList path.
   * @param parentGroup HDF5 group that owns the datasets.
   * @return Read warnings or errors.
   *
   * The method reconstructs tuple vectors from packed values and companion
   * counts. A higher import layer selects an out-of-core store when applicable.
   */
  Result<> finishImportingData(DataStructure& dataStructure, const DataPath& dataPath, const GroupReaderType& parentGroup) const override
  {
    if(!dataStructure.containsData(dataPath))
    {
      return MakeErrorResult(-150200, fmt::format("Imported DataStructure Object at path '{}' does not exist.", dataPath.toString()));
    }

    NeighborList<T>& neighborList = dataStructure.getDataRefAs<NeighborList<T>>(dataPath);
    auto dataReader = parentGroup.openDataset(dataPath.getTargetName());

    auto store = ReadHdf5Data(parentGroup, dataReader, false);
    if(store.valid() && store.value() != nullptr)
    {
      neighborList.setStore(store.value());
    }
    return ConvertResult(std::move(store));
  }

  /**
   * @brief Writes packed neighbor values and their companion counts.
   * @details Counts stay flat for row-range reads. Only multidimensional lists
   * need an additional NeighborListTupleDimensions attribute to recover their axes.
   * @param dataStructureWriter Writer that supplies options.
   * @param neighborList Source NeighborList.
   * @param parentGroupWriter Destination HDF5 group.
   * @param importable Stored importable state.
   * @return Write warnings or errors, including -20622 if the written dataset fails to close.
   * @pre Each list size fits int32 and the packed value count fits usize.
   */
  static Result<> WriteData(DataStructureWriter& dataStructureWriter, const NeighborList<T>& neighborList, GroupWriterType& parentGroupWriter, bool importable)
  {
    DataStructure tmp;

    // Store list lengths separately so the reader can rebuild ragged vectors.
    const auto neighborData = neighborList.getVectors();
    const usize arraySize = neighborData.size();
    auto* numNeighborsArrayPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(tmp, neighborList.getNumNeighborsArrayName(), std::vector<usize>{arraySize}, std::vector<usize>{1});
    auto& numNeighborsStore = numNeighborsArrayPtr->getDataStoreRef();
    usize totalItems = 0;
    for(usize i = 0; i < arraySize; i++)
    {
      const auto numNeighbors = neighborData[i].size();
      numNeighborsStore[i] = static_cast<int32>(numNeighbors);
      totalItems += numNeighbors;
    }

    Result<> result = DataArrayIO<int32>::WriteData(dataStructureWriter, *numNeighborsArrayPtr, parentGroupWriter, false);
    if(result.invalid())
    {
      return result;
    }

    DataStore<T> flattenedData(totalItems, static_cast<T>(0));
    usize offset = 0;
    for(const auto& segment : neighborData)
    {
      usize numElements = segment.size();
      if(numElements == 0)
      {
        continue;
      }
      const T* startPtr = segment.data();
      for(usize i = 0; i < numElements; i++)
      {
        flattenedData[offset + i] = startPtr[i];
      }
      offset += numElements;
    }

    // Neighbor values can be large. Apply the configured compression level to
    // the packed array as well as the companion counts.
    auto datasetWriter = parentGroupWriter.createDataset(neighborList.getName());
    datasetWriter.setCompressionLevel(dataStructureWriter.getWriteOptions().compression_level);
    AppendWriteResult(result, data_store_io::WriteDataStore<T>(datasetWriter, flattenedData));
    if(result.valid())
    {
      AppendWriteResult(result, datasetWriter.writeStringAttribute("Linked NumNeighbors Dataset", neighborList.getNumNeighborsArrayName()));
    }
    const auto tupleShape = neighborList.getTupleShape();
    if(result.valid() && tupleShape.requireDimensions().size() > 1)
    {
      AppendWriteResult(result, datasetWriter.writeVectorAttribute(k_ListTupleShapeTag, tupleShape.requireDimensions()));
    }
    if(result.valid())
    {
      AppendWriteResult(result, dataStructureWriter.writeObjectAttributes(neighborList, datasetWriter, importable));
    }
    AppendWriteResult(result, datasetWriter.close());
    return result;
  }

  /**
   * @brief Writes a DataObject after verifying the handled NeighborList type.
   * @param dataStructureWriter Writer that supplies options.
   * @param dataObject Object to write.
   * @param parentWriter Destination HDF5 group.
   * @return Type-validation or write errors.
   */
  Result<> writeDataObject(DataStructureWriter& dataStructureWriter, const DataObject* dataObject, GroupWriterType& parentWriter) const override
  {
    return WriteDataObjectImpl(this, dataStructureWriter, dataObject, parentWriter);
  }

  DataObject::Type getDataType() const override
  {
    return DataObject::Type::NeighborList;
  }

  std::string getTypeName() const override
  {
    return DataObjectType::GetTypeName();
  }

  NeighborListIO(const NeighborListIO& other) = delete;
  NeighborListIO(NeighborListIO&& other) = delete;
  NeighborListIO& operator=(const NeighborListIO& rhs) = delete;
  NeighborListIO& operator=(NeighborListIO&& rhs) = delete;

private:
  static constexpr StringLiteralType k_ListTupleShapeTag = "NeighborListTupleDimensions";
  static constexpr int32 k_InvalidShapeType = -150203;
  static constexpr int32 k_InconsistentRowCount = -150204;
  static constexpr int32 k_InvalidRow = -150205;
  static constexpr int32 k_EmptyShape = -150206;
  static constexpr int32 k_EmptyPackedValues = -150207;
  static constexpr int32 k_UnusedPackedValues = -150208;
  static constexpr int32 k_InvalidCountsComponents = -150210;
};

using Int8NeighborIoType = NeighborListIO<int8>;
using Int16NeighborIoType = NeighborListIO<int16>;
using Int32NeighborIoType = NeighborListIO<int32>;
using Int64NeighborIoType = NeighborListIO<int64>;

using UInt8NeighborIoType = NeighborListIO<uint8>;
using UInt16NeighborIoType = NeighborListIO<uint16>;
using UInt32NeighborIoType = NeighborListIO<uint32>;
using UInt64NeighborIoType = NeighborListIO<uint64>;

// using BoolNeighborIO = NeighborListIO<bool>;
using Float32NeighborIoType = NeighborListIO<float32>;
using Float64NeighborIoType = NeighborListIO<float64>;
} // namespace nx::core::hdf5
