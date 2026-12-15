#include "HexahedralGeomIO.hpp"

#include "DataStructureReader.hpp"
#include "simplnx/DataStructure/Geometry/HexahedralGeom.hpp"

#include "simplnx/Utilities/Parsing/HDF5/IO/H5GroupIO.hpp"

namespace nx::core::hdf5
{
HexahedralGeomIO::HexahedralGeomIO() = default;
HexahedralGeomIO::~HexahedralGeomIO() noexcept = default;

DataObject::Type HexahedralGeomIO::getDataType() const
{
  return DataObject::Type::HexahedralGeom;
}

std::string HexahedralGeomIO::getTypeName() const
{
  return DataObjectType::k_TypeName;
}

Result<> HexahedralGeomIO::readData(DataStructureReader& dataStructureReader, const GroupReaderType& parentGroup, const std::string& objectName, DataObject::IdType importId,
                                    const std::optional<DataObject::IdType>& parentId, bool useEmptyDataStore) const
{
  auto* geomPtr = HexahedralGeom::Import(dataStructureReader.getDataStructure(), objectName, importId, parentId);
  return INodeGeom3dIO::ReadNodeGeom3dData(dataStructureReader, *geomPtr, parentGroup, objectName, importId, parentId, useEmptyDataStore);
}

Result<> HexahedralGeomIO::finishImportingData(DataStructure& dataStructure, const DataPath& dataPath, const GroupReaderType& dataStructureGroup) const
{
  auto* geometryPtr = dataStructure.getDataAs<HexahedralGeom>(dataPath);
  if(geometryPtr == nullptr)
  {
    return MakeErrorResult(-25070, fmt::format("Failed to finish importing geometry at path '{}'. Geometry does not exist or is of wrong type.", dataPath.toString()));
  }

  return INodeGeom3dIO::FinishImportingNodeGeom3dData(dataStructure, dataPath, dataStructureGroup);
}

Result<> HexahedralGeomIO::WriteData(DataStructureWriter& dataStructureWriter, const HexahedralGeom& geom, GroupWriterType& parentGroup, bool importable)
{
  auto groupWriter = parentGroup.createGroup(geom.getName());
  return INodeGeom3dIO::WriteNodeGeom3dData(dataStructureWriter, geom, parentGroup, importable);
}

Result<> HexahedralGeomIO::writeDataObject(DataStructureWriter& dataStructureWriter, const DataObject* dataObject, GroupWriterType& parentWriter) const
{
  return WriteDataObjectImpl(this, dataStructureWriter, dataObject, parentWriter);
}
} // namespace nx::core::hdf5
