#pragma once

#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/IO/HDF5/IDataIO.hpp"

namespace nx::core
{
class BaseGroup;

namespace hdf5
{
/**
 * @brief The BaseGroupIO class serves as the base IO class for reading and writing BaseGroups to HDF5
 */
class SIMPLNX_EXPORT BaseGroupIO : public IDataIO
{
public:
  /**
   * @brief Default constructor.
   */
  BaseGroupIO();
  ~BaseGroupIO() noexcept override;

  BaseGroupIO(const BaseGroupIO& other) = delete;
  BaseGroupIO(BaseGroupIO&& other) = delete;
  BaseGroupIO& operator=(const BaseGroupIO& rhs) = delete;
  BaseGroupIO& operator=(BaseGroupIO&& rhs) = delete;

protected:
  /**
   * @brief Attempts to read the BaseGroup data from HDF5.
   * Returns a Result<> with any errors or warnings encountered during the process.
   * @param dataStructureReader
   * @param baseGroup
   * @param parentGroup
   * @param objectName
   * @param importId
   * @param parentId
   * @param useEmptyDataStore
   * @return Result<>
   */
  static Result<> ReadBaseGroupData(DataStructureReader& dataStructureReader, BaseGroup& baseGroup, const GroupReaderType& parentGroup, const std::string& objectName, DataObject::IdType importId,
                                    const std::optional<DataObject::IdType>& parentId, bool useEmptyDataStore = false);

  /**
   * @brief Writes common attributes and children into the group opened by the concrete writer.
   * @param dataStructureWriter Writer that tracks object paths and children.
   * @param baseGroup Source group.
   * @param groupWriter Open group containing any type-specific metadata.
   * @param importable Whether the reader should import the group.
   * @return Attribute and child write diagnostics.
   */
  [[nodiscard]] static Result<> WriteBaseGroupData(DataStructureWriter& dataStructureWriter, const BaseGroup& baseGroup, H5GroupIO& groupWriter, bool importable);
};
} // namespace hdf5
} // namespace nx::core
