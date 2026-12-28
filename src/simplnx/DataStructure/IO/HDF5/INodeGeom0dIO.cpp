#include "INodeGeom0dIO.hpp"
#include "simplnx/Common/TypeTraits.hpp"
#include "simplnx/DataStructure/IO/HDF5/IOUtilities.hpp"
#include <utility>

#include "DataStructureReader.hpp"
#include "DataStructureWriter.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry0D.hpp"
#include "simplnx/DataStructure/IO/Generic/IOConstants.hpp"

namespace nx::core::hdf5
{
INodeGeom0dIO::INodeGeom0dIO() = default;
INodeGeom0dIO::~INodeGeom0dIO() noexcept = default;

Result<> INodeGeom0dIO::ReadNodeGeom0dData(DataStructureReader& dataStructureReader, INodeGeometry0D& geometry, const GroupReaderType& parentGroup, const std::string& geometryName,
                                           DataObject::IdType importId, const std::optional<DataObject::IdType>& parentId, bool useEmptyDataStore)
{
  Result<> result = IGeometryIO::ReadGeometryData(dataStructureReader, geometry, parentGroup, geometryName, importId, parentId, useEmptyDataStore);
  if(result.invalid())
  {
    return result;
  }

  auto groupReader = parentGroup.openGroup(geometryName);

  if(const auto unitsAttr = groupReader.readScalarAttribute<uint32>(io_constants::k_H5Units); unitsAttr.valid())
  {
    auto value = unitsAttr.value();
    geometry.setUnits(static_cast<IGeometry::LengthUnit>(value));
  }

  geometry.setVertexListId(ReadDataId(groupReader, io_constants::k_VertexListTag));
  geometry.setVertexDataId(ReadDataId(groupReader, io_constants::k_VertexDataTag));

  return {};
}

Result<> INodeGeom0dIO::FinishImportingNodeGeom0dData(DataStructure& dataStructure, const DataPath& dataPath, const GroupReaderType& dataStructureGroup)
{
  auto* geomPtr = dataStructure.getDataAs<INodeGeometry0D>(dataPath);
  if(geomPtr == nullptr)
  {
    return MakeErrorResult(-50590, fmt::format("Failed to finish importing INodeGeometry0D at path '{}'. Data not found or of incorrect type.", dataPath.toString()));
  }

  {
    auto groupReader = dataStructureGroup.openGroup(dataPath.getTargetName());
    if(!groupReader.isValid())
    {
      return MakeErrorResult(-50596, fmt::format("Failed to finish importing geometry at path '{}': could not open its HDF5 group '{}' inside parent group '{}'. The file may be corrupt or "
                                                 "was written by an incompatible version of DREAM3D-NX.",
                                                 dataPath.toString(), dataPath.getTargetName(), dataStructureGroup.getObjectPath()));
    }
    if(const auto unitsAttr = groupReader.readScalarAttribute<uint32>(io_constants::k_H5Units); unitsAttr.valid())
    {
      auto value = unitsAttr.value();
      geomPtr->setUnits(static_cast<IGeometry::LengthUnit>(value));
    }
  }

  return IGeometryIO::FinishImportingGeomData(dataStructure, dataPath, dataStructureGroup);
}

Result<> INodeGeom0dIO::WriteNodeGeom0dData(DataStructureWriter& dataStructureWriter, const INodeGeometry0D& geometry, GroupWriterType& parentGroupWriter, bool importable)
{
  Result<> result = IGeometryIO::WriteGeometryData(dataStructureWriter, geometry, parentGroupWriter, importable);
  if(result.invalid())
  {
    return result;
  }

  auto groupWriter = parentGroupWriter.createGroup(geometry.getName());

  DataObject::OptionalIdType vertexListId = geometry.getVertexListId();

  AppendWriteResult(result, WriteDataId(groupWriter, vertexListId, io_constants::k_VertexListTag));
  if(result.invalid())
  {
    return result;
  }

  if(vertexListId.has_value())
  {
    usize numVerts = geometry.getNumberOfVertices();
    auto datasetWriter = groupWriter.createDataset("_VertexIndices");

    std::vector<int64> indices(numVerts);
    for(usize i = 0; i < numVerts; i++)
    {
      indices[i] = static_cast<int64>(i);
    }
    AppendWriteResult(result, datasetWriter.writeSpan(nx::core::hdf5::H5DatasetIO::DimsType{numVerts, 1}, nonstd::span<const int64>{indices}));
    if(result.invalid())
    {
      auto errorResult = MakeErrorResult(result.errors()[0].code, fmt::format("Failed to write vertex indices for geometry '{}'", geometry.getName()));
      errorResult.warnings() = std::move(result.warnings());
      return errorResult;
    }
    AppendWriteResult(result, datasetWriter.close());
    if(result.invalid())
    {
      return result;
    }
  }

  AppendWriteResult(result, groupWriter.writeScalarAttribute(io_constants::k_H5Units, nx::core::to_underlying(geometry.getUnits())));
  if(result.invalid())
  {
    auto errorResult = MakeErrorResult(result.errors()[0].code, fmt::format("Failed to write geometry units for '{}'", geometry.getName()));
    errorResult.warnings() = std::move(result.warnings());
    return errorResult;
  }

  AppendWriteResult(result, WriteDataId(groupWriter, geometry.getVertexAttributeMatrixId(), io_constants::k_VertexDataTag));
  if(result.invalid())
  {
    auto errorResult = MakeErrorResult(result.errors()[0].code, fmt::format("Failed to write vertex attribute matrix for geometry '{}'", geometry.getName()));
    errorResult.warnings() = std::move(result.warnings());
    return errorResult;
  }

  return result;
}
} // namespace nx::core::hdf5
