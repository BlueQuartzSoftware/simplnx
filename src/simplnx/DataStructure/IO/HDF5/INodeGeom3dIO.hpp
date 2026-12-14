#pragma once

#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/IO/HDF5/INodeGeom2dIO.hpp"

namespace nx::core
{
class INodeGeometry3D;

namespace hdf5
{
class SIMPLNX_EXPORT INodeGeom3dIO : public INodeGeom2dIO
{
public:
  /**
   * @brief Protected constructor.
   */
  INodeGeom3dIO();
  ~INodeGeom3dIO() noexcept override;

  INodeGeom3dIO(const INodeGeom3dIO& other) = delete;
  INodeGeom3dIO(INodeGeom3dIO&& other) = delete;
  INodeGeom3dIO& operator=(const INodeGeom3dIO& rhs) = delete;
  INodeGeom3dIO& operator=(INodeGeom3dIO&& rhs) = delete;

protected:
  /**
   * @brief Attempts to read the INodeGeometry3D data from HDF5.
   * Returns a Result<> with any errors or warnings encountered during the process.
   * @param dataStructureReader
   * @param geometry
   * @param parentGroup
   * @param geometryName
   * @param importId
   * @param parentId
   * @param useEmptyDataStore = false
   * @return Result<>
   */
  static Result<> ReadNodeGeom3dData(DataStructureReader& dataStructureReader, INodeGeometry3D& geometry, const GroupReaderType& parentGroup, const std::string& geometryName,
                                     DataObject::IdType importId, const std::optional<DataObject::IdType>& parentId, bool useEmptyDataStore = false);

  /**
   * @brief Attempts to write the INodeGeometry3D data to HDF5.
   * @param dataStructureWriter
   * @param geometry
   * @param parentGroup
   * @param importable
   * @return Result<>
   */
  static Result<> WriteNodeGeom3dData(DataStructureWriter& dataStructureWriter, const INodeGeometry3D& geometry, GroupWriterType& parentGroup, bool importable);

  /**
   * @brief Finishes importing 3D node geometry data after the geometry has been created.
   * @param dataStructure The DataStructure containing the imported geometry
   * @param dataPath The path to the imported geometry
   * @param dataStructureGroup The HDF5 group containing the geometry data
   * @return Result<> Result with any errors or warnings
   */
  static Result<> FinishImportingNodeGeom3dData(DataStructure& dataStructure, const DataPath& dataPath, const GroupReaderType& dataStructureGroup);
};
} // namespace hdf5
} // namespace nx::core
