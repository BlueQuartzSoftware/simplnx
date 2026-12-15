#include "QuadGeomIO.hpp"

#include "DataStructureReader.hpp"
#include "simplnx/DataStructure/Geometry/QuadGeom.hpp"

#include "simplnx/Utilities/Parsing/HDF5/IO/H5GroupIO.hpp"

namespace nx::core::hdf5
{
QuadGeomIO::QuadGeomIO() = default;
QuadGeomIO::~QuadGeomIO() noexcept = default;

DataObject::Type QuadGeomIO::getDataType() const
{
  return DataObject::Type::QuadGeom;
}

std::string QuadGeomIO::getTypeName() const
{
  return DataObjectType::k_TypeName;
}

Result<> QuadGeomIO::readData(DataStructureReader& dataStructureReader, const GroupReaderType& parentGroup, const std::string& objectName, DataObject::IdType importId,
                              const std::optional<DataObject::IdType>& parentId, bool useEmptyDataStore) const
{
  auto* geometryPtr = QuadGeom::Import(dataStructureReader.getDataStructure(), objectName, importId, parentId);
  return INodeGeom2dIO::ReadNodeGeom2dData(dataStructureReader, *geometryPtr, parentGroup, objectName, importId, parentId, useEmptyDataStore);
}

Result<> QuadGeomIO::finishImportingData(DataStructure& dataStructure, const DataPath& dataPath, const GroupReaderType& dataStructureGroup) const
{
  auto* geomPtr = dataStructure.getDataAs<QuadGeom>(dataPath);
  if(geomPtr == nullptr)
  {
    return MakeErrorResult(-50590, fmt::format("Failed to finish importing QuadGeom at path '{}'. Data not found or of incorrect type.", dataPath.toString()));
  }

  return INodeGeom2dIO::FinishImportingNodeGeom2dData(dataStructure, dataPath, dataStructureGroup);
}

Result<> QuadGeomIO::WriteData(DataStructureWriter& dataStructureWriter, const QuadGeom& geom, GroupWriterType& parentGroup, bool importable)
{
  return INodeGeom2dIO::WriteNodeGeom2dData(dataStructureWriter, geom, parentGroup, importable);
}

Result<> QuadGeomIO::writeDataObject(DataStructureWriter& dataStructureWriter, const DataObject* dataObject, GroupWriterType& parentWriter) const
{
  return WriteDataObjectImpl(this, dataStructureWriter, dataObject, parentWriter);
}
} // namespace nx::core::hdf5
