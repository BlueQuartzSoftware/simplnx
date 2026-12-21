#include "TetrahedralGeomIO.hpp"

#include "DataStructureReader.hpp"
#include "simplnx/DataStructure/Geometry/TetrahedralGeom.hpp"
#include "simplnx/DataStructure/IO/Generic/IOConstants.hpp"

#include "simplnx/Utilities/Parsing/HDF5/IO/H5GroupIO.hpp"

namespace nx::core::hdf5
{
TetrahedralGeomIO::TetrahedralGeomIO() = default;
TetrahedralGeomIO::~TetrahedralGeomIO() noexcept = default;

DataObject::Type TetrahedralGeomIO::getDataType() const
{
  return DataObject::Type::TetrahedralGeom;
}

std::string TetrahedralGeomIO::getTypeName() const
{
  return DataObjectType::k_TypeName;
}

Result<> TetrahedralGeomIO::readData(DataStructureReader& dataStructureReader, const GroupReaderType& parentGroup, const std::string& objectName, DataObject::IdType importId,
                                     const std::optional<DataObject::IdType>& parentId, bool useEmptyDataStore) const
{
  auto* geometryPtr = TetrahedralGeom::Import(dataStructureReader.getDataStructure(), objectName, importId, parentId);
  return INodeGeom3dIO::ReadNodeGeom3dData(dataStructureReader, *geometryPtr, parentGroup, objectName, importId, parentId, useEmptyDataStore);
}

Result<> TetrahedralGeomIO::finishImportingData(DataStructure& dataStructure, const DataPath& dataPath, const GroupReaderType& dataStructureGroup) const
{
  auto* geomPtr = dataStructure.getDataAs<TetrahedralGeom>(dataPath);
  if(geomPtr == nullptr)
  {
    return MakeErrorResult(-50595, fmt::format("Failed to finish importing TetrahedraldGeom at path '{}'. Data not found or of incorrect type.", dataPath.toString()));
  }
  return INodeGeom3dIO::FinishImportingNodeGeom3dData(dataStructure, dataPath, dataStructureGroup);
}

Result<> TetrahedralGeomIO::WriteData(DataStructureWriter& dataStructureWriter, const TetrahedralGeom& geometry, GroupWriterType& parentGroup, bool importable)
{
  return INodeGeom3dIO::WriteNodeGeom3dData(dataStructureWriter, geometry, parentGroup, importable);
}

Result<> TetrahedralGeomIO::writeDataObject(DataStructureWriter& dataStructureWriter, const DataObject* dataObject, GroupWriterType& parentWriter) const
{
  return WriteDataObjectImpl(this, dataStructureWriter, dataObject, parentWriter);
}
} // namespace nx::core::hdf5
