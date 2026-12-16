#pragma once

#include "simplnx/DataStructure/IO/HDF5/DataStructureWriter.hpp"
#include "simplnx/DataStructure/IO/HDF5/IDataIO.hpp"
#include "simplnx/DataStructure/ScalarData.hpp"

namespace nx::core::hdf5
{
template <typename T>
class ScalarDataIO : public IDataIO
{
public:
  using DataObjectType = ScalarData<T>;

  ScalarDataIO() = default;
  ~ScalarDataIO() noexcept override = default;

  /**
   * @brief Attempts to read the ScalarData from HDF5.
   * Returns a Result<> with any errors or warnings encountered during the process.
   * @param dataStructureReader
   * @param parentGroup
   * @param objectName
   * @param importId
   * @param parentId
   * @param useEmptyDataStore = false
   * @return Result<>
   */
  Result<> readData(DataStructureReader& dataStructureReader, const GroupReaderType& parentGroup, const std::string& objectName, DataObject::IdType importId,
                    const std::optional<DataObject::IdType>& parentId, bool /*useEmptyDataStore*/ = false) const override
  {
    auto datasetReader = parentGroup.openDataset(objectName);

    std::array<T, 1> buffer{};
    auto bufferSpan = nonstd::span<T>{buffer};
    Result<> result = datasetReader.readIntoSpan<T>(bufferSpan);
    if(result.invalid())
    {
      return MakeErrorResult(-458, fmt::format("Failed to read ScalarData: {}", objectName));
    }

    ScalarData<T>* scalarPtr = ScalarData<T>::Import(dataStructureReader.getDataStructure(), objectName, importId, buffer[0], parentId);
    if(scalarPtr == nullptr)
    {
      return MakeErrorResult(-459, fmt::format("Failed to read ScalarData '{}'. No data imported", objectName));
    }

    return {};
  }

  /**
   * @brief Attempts to write a ScalarData to HDF5.
   * @param dataStructureWriter
   * @param scalarData
   * @param parentGroup
   * @param importable
   * @return Write warnings or errors, including -20622 if the written dataset fails to close.
   */
  static Result<> WriteData(DataStructureWriter& dataStructureWriter, const ScalarData<T>& scalarData, GroupWriterType& parentGroup, bool importable)
  {
    auto datasetWriter = parentGroup.createDataset(scalarData.getName());

    nx::core::hdf5::H5DatasetIO::DimsType dims = {1};
    std::array<T, 1> dataVector = {scalarData.getValue()};
    Result<> h5Result = datasetWriter.writeSpan(dims, nonstd::span<const T>{dataVector});
    if(h5Result.invalid())
    {
      return MakeErrorResult(-460, fmt::format("Failed to write ScalarData '{}'", scalarData.getName()));
    }
    AppendWriteResult(h5Result, dataStructureWriter.writeObjectAttributes(scalarData, datasetWriter, importable));
    AppendWriteResult(h5Result, datasetWriter.close());
    return h5Result;
  }

  /**
   * @brief Attempts to write the DataObject to HDF5.
   * Returns an error if the DataObject cannot be cast to a ScalarData.
   * Otherwise, this method returns WriteData(...)
   * @param dataStructureWriter
   * @param dataObject
   * @param parentWriter
   * @return Result<>
   */
  Result<> writeDataObject(DataStructureWriter& dataStructureWriter, const DataObject* dataObject, GroupWriterType& parentWriter) const override
  {
    return WriteDataObjectImpl(this, dataStructureWriter, dataObject, parentWriter);
  }

  DataObject::Type getDataType() const override
  {
    return DataObject::Type::ScalarData;
  }

  std::string getTypeName() const override
  {
    return DataObjectType::GetTypeName();
  }

  ScalarDataIO(const ScalarDataIO& other) = delete;
  ScalarDataIO(ScalarDataIO&& other) = delete;
  ScalarDataIO& operator=(const ScalarDataIO& rhs) = delete;
  ScalarDataIO& operator=(ScalarDataIO&& rhs) = delete;
};
} // namespace nx::core::hdf5
