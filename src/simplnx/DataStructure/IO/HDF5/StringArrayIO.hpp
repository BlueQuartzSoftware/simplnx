#pragma once

#include "simplnx/DataStructure/IO/HDF5/IDataIO.hpp"

namespace nx::core
{
class StringArray;

namespace hdf5
{
/**
 * @brief The StringArrayIO class serves as a reader and writer between StringArrays and HDF5
 */
class SIMPLNX_EXPORT StringArrayIO : public IDataIO
{
public:
  using DataObjectType = StringArray;

  /**
   * @brief Default constructor.
   */
  StringArrayIO();
  ~StringArrayIO() noexcept override;

  StringArrayIO(const StringArrayIO& other) = delete;
  StringArrayIO(StringArrayIO&& other) = delete;
  StringArrayIO& operator=(const StringArrayIO& rhs) = delete;
  StringArrayIO& operator=(StringArrayIO&& rhs) = delete;

  /**
   * @brief Attempts to read the StringArray from HDF5.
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
                    const std::optional<DataObject::IdType>& parentId, bool useEmptyDataStore) const override;

  /**
   * @brief Attempts to write an StringArray to HDF5.
   * @param dataStructureWriter
   * @param stringArray
   * @param parentGroup
   * @param importable
   * @return Write warnings or errors, including -20622 if the written dataset fails to close.
   */
  static Result<> WriteData(DataStructureWriter& dataStructureWriter, const DataObjectType& stringArray, GroupWriterType& parentGroup, bool importable);

  /**
   * @brief Replaces the AbstractDataStore using data from the HDF5 dataset.
   * @param dataStructure
   * @param dataPath
   * @param dataStructureReader
   * @return Result<>
   */
  Result<> finishImportingData(DataStructure& dataStructure, const DataPath& dataPath, const GroupReaderType& parentGroupReader) const override;

  /**
   * @brief Attempts to write the DataObject to HDF5.
   * Returns an error if the DataObject cannot be cast to a StringArray.
   * Otherwise, this method returns WriteData(...)
   * @param dataStructureWriter
   * @param dataObject
   * @param parentWriter
   * @return Result<>
   */
  Result<> writeDataObject(DataStructureWriter& dataStructureWriter, const DataObject* dataObject, GroupWriterType& parentWriter) const override;

  /**
   * @brief Returns the DataObject::Type for this IO class.
   * @return DataObject::Type The type identifier
   */
  DataObject::Type getDataType() const override;

  /**
   * @brief Returns the DataObject type name as a string for this IO class.
   * @return std::string The type name
   */
  std::string getTypeName() const override;
};
} // namespace hdf5
} // namespace nx::core
