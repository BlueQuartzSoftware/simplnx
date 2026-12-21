#pragma once

#include "DataStructureReader.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/EmptyListStore.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataArrayIO.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStoreIO.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureWriter.hpp"
#include "simplnx/DataStructure/IO/HDF5/IDataIO.hpp"
#include "simplnx/DataStructure/ListStore.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"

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

  NeighborListIO() = default;

  ~NeighborListIO() noexcept override = default;

  /**
   * @brief Reads packed neighbor values and their companion counts.
   * @param parentGroup HDF5 group that owns both datasets.
   * @param dataReader Packed neighbor-value dataset.
   * @param useEmptyDataStore True for metadata-only import.
   * @param warnings Receives recovery-placeholder warnings.
   * @return List store, or nullptr for a failure or recovery placeholder.
   *
   * The NumNeighbors companion array maps flat values to ragged tuple vectors.
   * Metadata import returns EmptyListStore until finishImportingData().
   */
  static std::shared_ptr<StoreType> ReadHdf5Data(const nx::core::hdf5::H5ContainerIO& parentGroup, const nx::core::hdf5::H5DatasetIO& dataReader, bool useEmptyDataStore,
                                                 std::vector<Warning>& warnings)
  {
    try
    {
      std::string numNeighborsName;
      auto numNeighborsNameResult = dataReader.readStringAttribute("Linked NumNeighbors Dataset");
      if(numNeighborsNameResult.invalid())
      {
        return {};
      }
      numNeighborsName = std::move(numNeighborsNameResult.value());
      auto numNeighborsReader = parentGroup.openDataset(numNeighborsName);

      if(useEmptyDataStore)
      {
        auto tupleDimsResult = numNeighborsReader.readVectorAttribute<usize>("TupleDimensions");
        if(tupleDimsResult.invalid())
        {
          return nullptr;
        }

        return std::make_shared<EmptyListStore<T>>(tupleDimsResult.value());
      }

      auto numNeighborsResult = data_store_io::ReadDataStoreIntoMemory<int32>(numNeighborsReader);
      for(auto&& warning : numNeighborsResult.warnings())
      {
        warnings.push_back(std::move(warning));
      }
      if(numNeighborsResult.value() == nullptr)
      {
        // A placeholder count array cannot define ragged-list boundaries.
        return nullptr;
      }
      auto& numNeighborsStore = *numNeighborsResult.value();

      auto flatDataStorePtr = dataReader.template readAsDataStore<T>();
      if(flatDataStorePtr == nullptr)
      {
        throw std::runtime_error(fmt::format("Error reading neighbor list from DataStore from HDF5 at '{}' called '{}'", dataReader.getFilePath().string(), dataReader.getName()));
      }

      const AbstractDataStore<T>& flatDataStore = *flatDataStorePtr.get();
      if(flatDataStore.empty())
      {
        throw std::runtime_error(fmt::format("Error reading neighbor list from DataStore from HDF5 at '{}' called '{}'", dataReader.getFilePath().string(), dataReader.getName()));
      }

      usize offset = 0;
      const auto numTuples = numNeighborsStore.getNumberOfTuples();
      // The higher import layer selects out-of-core stores. This branch
      // materializes an in-memory ListStore.
      auto listStorePtr = std::make_shared<ListStore<T>>(numNeighborsStore.getTupleShape());
      AbstractListStore<T>& listStore = *listStorePtr.get();
      for(usize i = 0; i < numTuples; i++)
      {
        const auto numNeighbors = numNeighborsStore[i];
        std::vector<T> vector(numNeighbors);

        size_t neighborListStart = offset;
        size_t neighborListEnd = offset + numNeighbors;
        vector.assign(flatDataStore.begin() + neighborListStart, flatDataStore.begin() + neighborListEnd);
        offset += numNeighbors;
        listStore.setList(i, vector);
      }

      return listStorePtr;
    } catch(const std::exception& e)
    {
      std::cout << "Cannot Read Neighborlist Dataset at path '" << dataReader.getObjectPath() << "' with error '" << e.what() << "'" << '\n';
      return nullptr;
    }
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
    std::vector<Warning> warnings;
    auto listStorePtr = ReadHdf5Data(parentGroup, datasetReader, useEmptyDataStore, warnings);

    Result<> result;
    result.m_warnings = std::move(warnings);

    if(listStorePtr == nullptr && !result.m_warnings.empty())
    {
      // A recovery placeholder cannot materialize a NeighborList.
      return result;
    }

    auto* dataObjectPtr = DataObjectType::Import(dataStructureReader.getDataStructure(), objectName, importId, listStorePtr, parentId);
    if(dataObjectPtr == nullptr)
    {
      std::string ss = "Failed to import NeighborList from HDF5";
      return MakeErrorResult(-505, ss);
    }
    return result;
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

    std::string numNeighborsName;
    auto numNeighborsNameResult = dataReader.readStringAttribute("Linked NumNeighbors Dataset");
    if(numNeighborsNameResult.invalid())
    {
      return {};
    }
    numNeighborsName = std::move(numNeighborsNameResult.value());

    // The companion count array maps flat values to per-tuple list boundaries.
    auto numNeighborsReader = parentGroup.openDataset(numNeighborsName);
    auto numNeighborsResult = data_store_io::ReadDataStoreIntoMemory<int32>(numNeighborsReader);

    Result<> result;
    for(auto&& warning : numNeighborsResult.warnings())
    {
      result.m_warnings.push_back(std::move(warning));
    }
    if(numNeighborsResult.value() == nullptr)
    {
      // A placeholder count array cannot define ragged-list boundaries.
      return result;
    }
    auto& numNeighborsStore = *numNeighborsResult.value();

    const auto numTuples = numNeighborsStore.getNumberOfTuples();
    const auto tupleShape = numNeighborsStore.getTupleShape();

    // The higher import layer selects out-of-core stores. This branch reads the
    // packed values and reconstructs an in-memory ListStore.
    auto flatDataStorePtr = dataReader.template readAsDataStore<T>();
    if(flatDataStorePtr == nullptr)
    {
      return MakeErrorResult(-150201, fmt::format("Imported DataStructure Object at path '{}' is not of the expected type.", dataPath.toString()));
    }
    AbstractDataStore<T>& flatDataStore = *(flatDataStorePtr.get());
    if(flatDataStore.empty())
    {
      throw std::runtime_error(fmt::format("Error reading neighbor list from DataStore from HDF5 at '{}' called '{}'", dataReader.getFilePath().string(), dataReader.getName()));
    }

    usize offset = 0;
    // This eager HDF5 path materializes an in-memory ListStore.
    auto listStorePtr = std::make_shared<ListStore<T>>(tupleShape);
    AbstractListStore<T>& listStore = *listStorePtr.get();
    for(usize i = 0; i < numTuples; i++)
    {
      const auto numNeighbors = numNeighborsStore[i];
      std::vector<T> vector(numNeighbors);

      size_t neighborListStart = offset;
      size_t neighborListEnd = offset + numNeighbors;
      vector.assign(flatDataStore.begin() + neighborListStart, flatDataStore.begin() + neighborListEnd);
      offset += numNeighbors;
      listStore.setList(i, vector);
    }

    neighborList.setStore(listStorePtr);
    return result;
  }

  /**
   * @brief Writes packed neighbor values and their companion counts.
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
