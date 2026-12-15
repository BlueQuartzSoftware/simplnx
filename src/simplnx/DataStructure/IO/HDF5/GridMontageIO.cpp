#include "GridMontageIO.hpp"

#include "DataStructureReader.hpp"
#include "simplnx/DataStructure/Montage/GridMontage.hpp"

#include "simplnx/Utilities/Parsing/HDF5/IO/H5GroupIO.hpp"

namespace nx::core::hdf5
{
GridMontageIO::GridMontageIO() = default;
GridMontageIO::~GridMontageIO() noexcept = default;

DataObject::Type GridMontageIO::getDataType() const
{
  return DataObject::Type::AbstractMontage;
}

std::string GridMontageIO::getTypeName() const
{
  return DataObjectType::k_TypeName;
}

Result<> GridMontageIO::readData(DataStructureReader& dataStructureReader, const GroupReaderType& parentGroup, const std::string& objectName, DataObject::IdType importId,
                                 const std::optional<DataObject::IdType>& parentId, bool useEmptyDataStore) const
{
  auto* montagePtr = GridMontage::Import(dataStructureReader.getDataStructure(), objectName, importId, parentId);
  return BaseGroupIO::ReadBaseGroupData(dataStructureReader, *montagePtr, parentGroup, objectName, importId, parentId, useEmptyDataStore);
}
Result<> GridMontageIO::WriteData(DataStructureWriter& dataStructureWriter, const GridMontage& montage, GroupWriterType& parentGroup, bool importable)
{
  auto groupWriter = parentGroup.createGroup(montage.getName());
  return BaseGroupIO::WriteBaseGroupData(dataStructureWriter, montage, parentGroup, importable);
}

Result<> GridMontageIO::writeDataObject(DataStructureWriter& dataStructureWriter, const DataObject* dataObject, GroupWriterType& parentWriter) const
{
  return WriteDataObjectImpl(this, dataStructureWriter, dataObject, parentWriter);
}
} // namespace nx::core::hdf5
