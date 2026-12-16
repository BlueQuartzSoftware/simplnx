#include "INodeGeom2dIO.hpp"
#include "simplnx/DataStructure/IO/HDF5/IOUtilities.hpp"

#include "DataStructureReader.hpp"
#include "DataStructureWriter.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry2D.hpp"
#include "simplnx/DataStructure/IO/Generic/IOConstants.hpp"

namespace nx::core::hdf5
{
INodeGeom2dIO::INodeGeom2dIO() = default;
INodeGeom2dIO::~INodeGeom2dIO() noexcept = default;

Result<> INodeGeom2dIO::ReadNodeGeom2dData(DataStructureReader& dataStructureReader, INodeGeometry2D& geometry, const GroupReaderType& parentGroup, const std::string& geometryName,
                                           DataObject::IdType importId, const std::optional<DataObject::IdType>& parentId, bool useEmptyDataStore)
{
  Result<> result = INodeGeom1dIO::ReadNodeGeom1dData(dataStructureReader, geometry, parentGroup, geometryName, importId, parentId, useEmptyDataStore);
  if(result.invalid())
  {
    return result;
  }

  auto groupReader = parentGroup.openGroup(geometryName);

  geometry.setFaceListId(ReadDataId(groupReader, io_constants::k_FaceListTag));
  geometry.setFaceDataId(ReadDataId(groupReader, io_constants::k_FaceDataTag));
  geometry.setUnsharedEdgesId(ReadDataId(groupReader, io_constants::k_UnsharedEdgeListTag));

  return {};
}

Result<> INodeGeom2dIO::FinishImportingNodeGeom2dData(DataStructure& dataStructure, const DataPath& dataPath, const GroupReaderType& dataStructureGroup)
{
  auto* geomPtr = dataStructure.getDataAs<INodeGeometry2D>(dataPath);
  if(geomPtr == nullptr)
  {
    return MakeErrorResult(-50591, fmt::format("Failed to finish importing INodeGeometry2D at path '{}'. Data not found or of incorrect type.", dataPath.toString()));
  }

  return INodeGeom1dIO::FinishImportingNodeGeom1dData(dataStructure, dataPath, dataStructureGroup);
}

Result<> INodeGeom2dIO::WriteNodeGeom2dData(DataStructureWriter& dataStructureWriter, const INodeGeometry2D& geometry, GroupWriterType& parentGroupWriter, bool importable)
{
  Result<> result = INodeGeom1dIO::WriteNodeGeom1dData(dataStructureWriter, geometry, parentGroupWriter, importable);
  if(result.invalid())
  {
    return result;
  }

  auto groupWriter = parentGroupWriter.createGroup(geometry.getName());

  AppendWriteResult(result, WriteDataId(groupWriter, geometry.getFaceListId(), io_constants::k_FaceListTag));
  if(result.invalid())
  {
    return result;
  }

  AppendWriteResult(result, WriteDataId(groupWriter, geometry.getFaceAttributeMatrixId(), io_constants::k_FaceDataTag));
  if(result.invalid())
  {
    return result;
  }

  AppendWriteResult(result, WriteDataId(groupWriter, geometry.getUnsharedEdgesId(), io_constants::k_UnsharedEdgeListTag));
  if(result.invalid())
  {
    return result;
  }

  return result;
}
} // namespace nx::core::hdf5
