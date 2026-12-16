#include "INodeGeom3dIO.hpp"
#include "simplnx/DataStructure/IO/HDF5/IOUtilities.hpp"

#include "DataStructureReader.hpp"
#include "DataStructureWriter.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry3D.hpp"
#include "simplnx/DataStructure/IO/Generic/IOConstants.hpp"

namespace nx::core::hdf5
{
INodeGeom3dIO::INodeGeom3dIO() = default;
INodeGeom3dIO::~INodeGeom3dIO() noexcept = default;

Result<> INodeGeom3dIO::ReadNodeGeom3dData(DataStructureReader& dataStructureReader, INodeGeometry3D& geom, const GroupReaderType& parentGroup, const std::string& geometryName,
                                           DataObject::IdType importId, const std::optional<DataObject::IdType>& parentId, bool useEmptyDataStore)
{
  Result<> result = INodeGeom2dIO::ReadNodeGeom2dData(dataStructureReader, geom, parentGroup, geometryName, importId, parentId, useEmptyDataStore);
  if(result.invalid())
  {
    return result;
  }

  auto groupReader = parentGroup.openGroup(geometryName);

  geom.setPolyhedronListId(ReadDataId(groupReader, io_constants::k_PolyhedronListTag));
  geom.setPolyhedraDataId(ReadDataId(groupReader, io_constants::k_PolyhedronDataTag));
  geom.setUnsharedFacedId(ReadDataId(groupReader, io_constants::k_UnsharedFaceListTag));

  return {};
}

Result<> INodeGeom3dIO::FinishImportingNodeGeom3dData(DataStructure& dataStructure, const DataPath& dataPath, const GroupReaderType& dataStructureGroup)
{
  auto* geomPtr = dataStructure.getDataAs<INodeGeometry3D>(dataPath);
  if(geomPtr == nullptr)
  {
    return MakeErrorResult(-50592, fmt::format("Failed to finish importing INodeGeometry3D at path '{}'. Data not found or of incorrect type.", dataPath.toString()));
  }

  return INodeGeom2dIO::FinishImportingNodeGeom2dData(dataStructure, dataPath, dataStructureGroup);
}

Result<> INodeGeom3dIO::WriteNodeGeom3dData(DataStructureWriter& dataStructureWriter, const INodeGeometry3D& geom, GroupWriterType& parentGroup, bool importable)
{
  Result<> result = INodeGeom2dIO::WriteNodeGeom2dData(dataStructureWriter, geom, parentGroup, importable);
  if(result.invalid())
  {
    return result;
  }

  auto groupWriter = parentGroup.createGroup(geom.getName());

  AppendWriteResult(result, WriteDataId(groupWriter, geom.getPolyhedronListId(), io_constants::k_PolyhedronListTag));
  if(result.invalid())
  {
    return result;
  }

  AppendWriteResult(result, WriteDataId(groupWriter, geom.getPolyhedraDataId(), io_constants::k_PolyhedronDataTag));
  if(result.invalid())
  {
    return result;
  }

  AppendWriteResult(result, WriteDataId(groupWriter, geom.getUnsharedFacesId(), io_constants::k_UnsharedFaceListTag));
  if(result.invalid())
  {
    return result;
  }

  return result;
}
} // namespace nx::core::hdf5
