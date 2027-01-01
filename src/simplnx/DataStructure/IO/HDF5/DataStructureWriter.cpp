#include "DataStructureWriter.hpp"
#include <utility>

#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry1D.hpp"
#include "simplnx/DataStructure/IArray.hpp"
#include "simplnx/DataStructure/INeighborList.hpp"
#include "simplnx/DataStructure/IO/Generic/DataIOCollection.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataIOManager.hpp"
#include "simplnx/DataStructure/IO/HDF5/IDataIO.hpp"
#include "simplnx/DataStructure/IO/HDF5/IOUtilities.hpp"

#include "simplnx/Utilities/Parsing/HDF5/IO/H5FileIO.hpp"

#include <fmt/format.h>

#include <array>
#include <optional>
#include <set>

namespace nx::core::hdf5
{
namespace
{
constexpr int32 k_ConnectivityRemovalError = -18803;

/**
 * @brief Finds the connectivity caches of a DataStructure.
 * @param dataStructure DataStructure to search.
 * @return IDs of the DynamicListArray objects that some INodeGeometry1D references as its vertex incidence or element
 * neighbors.
 *
 * Identification uses the geometry associations, never the object name or type alone: a DynamicListArray that no
 * geometry references this way is not a cache.
 */
std::set<DataObject::IdType> FindConnectivityCaches(const DataStructure& dataStructure)
{
  std::set<DataObject::IdType> cacheIds;
  for(const DataObject::IdType id : dataStructure.getAllDataObjectIds())
  {
    const auto* geometryPtr = dynamic_cast<const INodeGeometry1D*>(dataStructure.getData(id));
    if(geometryPtr == nullptr)
    {
      continue;
    }
    for(const auto& associatedId : std::array{geometryPtr->getElementContainingVertId(), geometryPtr->getElementNeighborsId()})
    {
      if(!associatedId.has_value())
      {
        continue;
      }
      const DataObject* targetPtr = dataStructure.getData(associatedId.value());
      if(targetPtr != nullptr && targetPtr->getDataObjectType() == DataObject::Type::DynamicListArray)
      {
        cacheIds.insert(associatedId.value());
      }
    }
  }
  return cacheIds;
}
} // namespace

DataStructureWriter::DataStructureWriter()
{
  auto instance = Application::GetOrCreateInstance();
  m_IOManager = std::dynamic_pointer_cast<DataIOManager>(instance->getIOManager("HDF5"));
}

DataStructureWriter::~DataStructureWriter() noexcept = default;

const DataStructureWriter::WriteOptions& DataStructureWriter::getWriteOptions() const noexcept
{
  return m_WriteOptions;
}

void DataStructureWriter::setWriteOptions(const WriteOptions& options) noexcept
{
  m_WriteOptions = options;
}

Result<> DataStructureWriter::WriteFile(const DataStructure& dataStructure, const std::filesystem::path& filepath)
{
  return WriteFile(dataStructure, filepath, WriteOptions{});
}

Result<> DataStructureWriter::WriteFile(const DataStructure& dataStructure, const std::filesystem::path& filepath, const WriteOptions& options)
{
  if(auto result = dataStructure.validateResolvedTupleShapes(dataStructure.getAllDataObjectIds()); result.invalid())
  {
    return result;
  }
  auto fileWriter = nx::core::hdf5::H5FileIO::WriteFile(filepath);
  if(!fileWriter.isValid())
  {
    return MakeErrorResult(-8054, fmt::format("Failed to create file at path {}", filepath.string()));
  }
  auto result = writer_detail::WriteResolvedDataStructure(dataStructure, fileWriter, options);
  AppendWriteResult(result, fileWriter.close());
  return result;
}

Result<> DataStructureWriter::WriteFile(const DataStructure& dataStructure, nx::core::hdf5::H5FileIO& fileWriter)
{
  return WriteFile(dataStructure, fileWriter, WriteOptions{});
}

Result<> DataStructureWriter::WriteFile(const DataStructure& dataStructure, nx::core::hdf5::H5FileIO& fileWriter, const WriteOptions& options)
{
  if(auto result = dataStructure.validateResolvedTupleShapes(dataStructure.getAllDataObjectIds()); result.invalid())
  {
    return result;
  }
  return writer_detail::WriteResolvedDataStructure(dataStructure, fileWriter, options);
}

Result<> writer_detail::WriteResolvedDataStructure(const DataStructure& dataStructure, H5FileIO& fileWriter, const DataStructureWriter::WriteOptions& options)
{
  hdf5::DataStructureWriter dataStructureWriter;
  dataStructureWriter.setWriteOptions(options);
  auto groupIO = fileWriter.createGroup(constants::k_DataStructureTag);
  return dataStructureWriter.writeDataStructure(dataStructure, groupIO);
}

Result<> DataStructureWriter::AppendFile(H5FileIO& file, const DataStructure& dataStructure, const DataPath& dataPath)
{
  return AppendFile(file, dataStructure, dataPath, WriteOptions{});
}

Result<> DataStructureWriter::AppendFile(H5FileIO& file, const DataStructure& dataStructure, const DataPath& dataPath, const WriteOptions& options)
{
  if(dataPath.empty())
  {
    return MakeErrorResult(-1, "DataPath must be non empty");
  }

  if(dataPath.getLength() != 1)
  {
    return MakeErrorResult(-2, "Object to append must be at the top level of the DataStructure");
  }

  const std::optional<DataObject::IdType> objectId = dataStructure.getId(dataPath);
  if(!objectId.has_value())
  {
    return MakeErrorResult(-3, fmt::format("Object doesn't exist at path '{}'", dataPath.toString()));
  }

  // Classify caches before pruning and renumbering. Otherwise, an external cache ID can identify an unrelated
  // retained object.
  const std::set<DataObject::IdType> cacheIds = FindConnectivityCaches(dataStructure);
  if(cacheIds.contains(*objectId))
  {
    // A connectivity cache is never written, so appending one leaves the file unchanged.
    return {};
  }

  H5GroupIO dataStructureGroup = file.openGroup(constants::k_DataStructureTag);
  if(!dataStructureGroup.isValid())
  {
    return MakeErrorResult(-5, fmt::format("Failed to open top-level DataStructure group in file '{}'", file.getFilePath().string()));
  }

  const std::string& targetName = dataPath[0];

  if(dataStructureGroup.exists(targetName))
  {
    return MakeErrorResult(-6, fmt::format("Cannot append because object '{}' already exists", targetName));
  }

  auto idResult = dataStructureGroup.readScalarAttribute<DataObject::IdType>(constants::k_NextIdTag);
  if(idResult.invalid())
  {
    return ConvertResult(std::move(idResult));
  }
  DataObject::IdType nextObjectId = idResult.value();

  DataStructure dataStructureShallowCopy = dataStructure;

  // The copy holds its own object instances. Removing caches here leaves the caller's DataStructure unchanged.
  for(const DataObject::IdType id : dataStructureShallowCopy.getAllDataObjectIds())
  {
    auto* geometryPtr = dynamic_cast<INodeGeometry1D*>(dataStructureShallowCopy.getData(id));
    if(geometryPtr == nullptr)
    {
      continue;
    }
    if(const auto incidenceId = geometryPtr->getElementContainingVertId(); incidenceId.has_value() && cacheIds.contains(incidenceId.value()))
    {
      geometryPtr->setElementContainingVertId(std::nullopt);
    }
    if(const auto neighborsId = geometryPtr->getElementNeighborsId(); neighborsId.has_value() && cacheIds.contains(neighborsId.value()))
    {
      geometryPtr->setElementNeighborsId(std::nullopt);
    }
  }
  for(const DataObject::IdType cacheId : cacheIds)
  {
    if(!dataStructureShallowCopy.removeData(cacheId))
    {
      return MakeErrorResult(k_ConnectivityRemovalError,
                             fmt::format("Cannot drop geometry connectivity object {} before appending '{}' to file '{}'.", cacheId, dataPath.toString(), file.getFilePath().string()));
    }
  }

  for(DataObject* topLevelObjectPtr : dataStructureShallowCopy.getTopLevelData())
  {
    if(topLevelObjectPtr->getName() != targetName)
    {
      dataStructureShallowCopy.removeData(topLevelObjectPtr->getId());
    }
  }

  if(auto result = dataStructureShallowCopy.validateResolvedTupleShapes(dataStructureShallowCopy.getAllDataObjectIds()); result.invalid())
  {
    return result;
  }
  dataStructureShallowCopy.resetIds(nextObjectId);

  auto writeNextIdResult = dataStructureGroup.writeScalarAttribute(constants::k_NextIdTag, dataStructureShallowCopy.getNextId());
  if(writeNextIdResult.invalid())
  {
    return writeNextIdResult;
  }

  const DataObject& dataObject = dataStructureShallowCopy.getDataRef(dataPath);
  hdf5::DataStructureWriter dataStructureWriter;
  dataStructureWriter.setWriteOptions(options);
  AppendWriteResult(writeNextIdResult, dataStructureWriter.writeDataObject(&dataObject, dataStructureGroup));
  return writeNextIdResult;
}

Result<> DataStructureWriter::AppendFile(const std::filesystem::path& filepath, const DataStructure& dataStructure, const DataPath& dataPath)
{
  return AppendFile(filepath, dataStructure, dataPath, WriteOptions{});
}

Result<> DataStructureWriter::AppendFile(const std::filesystem::path& filepath, const DataStructure& dataStructure, const DataPath& dataPath, const WriteOptions& options)
{
  auto file = H5FileIO::AppendFile(filepath);
  if(!file.isValid())
  {
    return MakeErrorResult(-4, fmt::format("Unable to open file '{}'", filepath.string()));
  }

  auto result = AppendFile(file, dataStructure, dataPath, options);
  AppendWriteResult(result, file.close());
  return result;
}

Result<> DataStructureWriter::writeDataObject(const DataObject* dataObject, nx::core::hdf5::H5ContainerIO& parentGroup)
{
  // Direct group writes can bypass the file-level checks.
  if(const auto* arrayPtr = dynamic_cast<const IArray*>(dataObject); arrayPtr != nullptr && !arrayPtr->getNumberOfTuples().has_value())
  {
    return MakeErrorResult(TupleShapeType::k_UnresolvedCount, fmt::format("Resolve the tuple shape of '{}' before writing the array.", arrayPtr->getName()));
  }

  // Connectivity caches are rebuilt from the geometry on demand and have no file representation.
  if(isOmittedConnectivity(dataObject->getId()))
  {
    return {};
  }

  if(hasDataBeenWritten(dataObject))
  {
    // Reuse the existing object through an HDF5 hard link.
    return writeDataObjectLink(dataObject, parentGroup);
  }

  // Recovery writers let registered managers replace disk-backed arrays with
  // placeholder datasets and backing metadata. This preserves recovery links
  // without copying data. An empty override uses the normal type factory.
  auto result = Application::GetOrCreateInstance()->getIOCollection().onRecoveryWrite(*this, dataObject, parentGroup);
  if(!result.has_value())
  {
    auto factory = m_IOManager->getFactoryAs<IDataIO>(dataObject->getTypeName());
    if(factory == nullptr)
    {
      return MakeErrorResult(-5, fmt::format("Could not find IO factory for datatype: {}", dataObject->getTypeName()));
    }
    result = factory->writeDataObject(*this, dataObject, parentGroup);
  }

  // A geometry attribute, child write or dataset close can fail after the common attributes succeeded.
  if(result->invalid())
  {
    m_IdMap.erase(dataObject->getId());
  }
  return std::move(result.value());
}

Result<> DataStructureWriter::writeObjectAttributes(const DataObject& dataObject, H5ObjectIO& objectWriter, bool importable)
{
  auto result = objectWriter.writeStringAttribute(constants::k_ObjectTypeTag, dataObject.getTypeName());
  if(result.invalid())
  {
    return result;
  }
  AppendWriteResult(result, objectWriter.writeScalarAttribute(constants::k_ObjectIdTag, dataObject.getId()));
  if(result.invalid())
  {
    return result;
  }
  AppendWriteResult(result, objectWriter.writeScalarAttribute<int32>(constants::k_ImportableTag, importable ? 1 : 0));
  if(result.valid() && importable)
  {
    m_IdMap[dataObject.getId()] = objectWriter.getObjectPath();
  }
  return result;
}

Result<> DataStructureWriter::writeDataMap(const DataMap& dataMap, nx::core::hdf5::H5ContainerIO& parentGroup)
{
  Result<> result;
  for(const auto& [key, object] : dataMap)
  {
    AppendWriteResult(result, writeDataObject(object.get(), parentGroup));
    if(result.invalid())
    {
      return result;
    }
  }

  return result;
}

Result<> DataStructureWriter::writeDataStructure(const DataStructure& dataStructure, nx::core::hdf5::H5ContainerIO& parentGroup)
{
  if(!parentGroup.isValid())
  {
    std::string ss = "Failed to write DataStructure to HDF5 group";
    return MakeErrorResult(-700, ss);
  }
  auto result = parentGroup.writeScalarAttribute(constants::k_NextIdTag, dataStructure.getNextId());
  if(result.invalid())
  {
    return result;
  }
  m_OmittedConnectivityIds = FindConnectivityCaches(dataStructure);
  AppendWriteResult(result, writeDataMap(dataStructure.getDataMap(), parentGroup));
  return result;
}

bool DataStructureWriter::isOmittedConnectivity(DataObject::IdType objectId) const
{
  return m_OmittedConnectivityIds.contains(objectId);
}

Result<> DataStructureWriter::writeDataObjectLink(const DataObject* dataObject, nx::core::hdf5::H5ContainerIO& parentGroup)
{
  auto objectPath = getPathForObjectId(dataObject->getId());
  auto result = parentGroup.createLink(objectPath);
  if(result.invalid())
  {
    return result;
  }

  // NeighborList links require the NumNeighbors companion array for reconstruction.
  if(const auto* neighborListPtr = dynamic_cast<const INeighborList*>(dataObject))
  {
    auto numNeighborsName = neighborListPtr->getNumNeighborsArrayName();
    auto dataPath = getPathForObjectSibling(dataObject->getId(), numNeighborsName);
    result = parentGroup.createLink(dataPath);
    if(result.invalid())
    {
      return result;
    }
  }
  return {};
}

bool DataStructureWriter::hasDataBeenWritten(const DataObject* targetObject) const
{
  if(targetObject == nullptr)
  {
    return false;
  }
  return hasDataBeenWritten(targetObject->getId());
}

bool DataStructureWriter::hasDataBeenWritten(DataObject::IdType targetId) const
{
  return m_IdMap.find(targetId) != m_IdMap.end();
}

std::string DataStructureWriter::getPathForObjectId(DataObject::IdType objectId) const
{
  if(!hasDataBeenWritten(objectId))
  {
    return "";
  }
  return m_IdMap.at(objectId);
}

std::string DataStructureWriter::getParentPathForObjectId(DataObject::IdType objectId) const
{
  auto objectPath = getPathForObjectId(objectId);
  if(objectPath.empty())
  {
    return objectPath;
  }
  auto lastIndex = objectPath.find_last_of('/');
  if(lastIndex < 0)
  {
    return objectPath;
  }
  return objectPath.substr(0, lastIndex);
}

std::string DataStructureWriter::getPathForObjectSibling(DataObject::IdType objectId, const std::string& siblingName) const
{
  auto objectPath = getParentPathForObjectId(objectId);
  if(!objectPath.empty())
  {
    objectPath += "/";
  }
  objectPath += siblingName;
  return objectPath;
}

void DataStructureWriter::clearIdMap()
{
  m_IdMap.clear();
}

} // namespace nx::core::hdf5
