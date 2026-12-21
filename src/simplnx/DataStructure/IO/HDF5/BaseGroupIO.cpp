#include "BaseGroupIO.hpp"

#include "simplnx/DataStructure/BaseGroup.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureWriter.hpp"
#include "simplnx/DataStructure/IO/HDF5/IOUtilities.hpp"

namespace nx::core::hdf5
{
BaseGroupIO::BaseGroupIO() = default;
BaseGroupIO::~BaseGroupIO() noexcept = default;

Result<> BaseGroupIO::ReadBaseGroupData(DataStructureReader& dataStructureReader, BaseGroup& baseGroup, const GroupReaderType& parentGroupReader, const std::string& objectName,
                                        DataObject::IdType /*importId*/, const std::optional<DataObject::IdType>& /*parentId*/, bool useEmptyDataStore)
{
  auto groupReader = parentGroupReader.openGroup(objectName);
  return ReadDataMap(dataStructureReader, baseGroup.getDataMap(), groupReader, baseGroup.getId(), useEmptyDataStore);
}

Result<> BaseGroupIO::WriteBaseGroupData(DataStructureWriter& dataStructureWriter, const BaseGroup& baseGroup, H5GroupIO& groupWriter, bool importable)
{
  auto result = dataStructureWriter.writeObjectAttributes(baseGroup, groupWriter, importable);
  if(result.valid())
  {
    AppendWriteResult(result, dataStructureWriter.writeDataMap(baseGroup.getDataMap(), groupWriter));
  }
  return result;
}
} // namespace nx::core::hdf5
