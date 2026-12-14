#include "simplnx/DataStructure/IO/HDF5/DataStructureReader.hpp"
#include "simplnx/DataStructure/IO/Generic/IDataStoreFormatResolver.hpp"
#include <memory>
#include <utility>

#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/DataMap.hpp"
#include "simplnx/DataStructure/IO/HDF5/BaseGroupIO.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataIOManager.hpp"
#include "simplnx/DataStructure/IO/HDF5/IDataIO.hpp"
#include "simplnx/DataStructure/IO/HDF5/IOUtilities.hpp"
#include "simplnx/DataStructure/IO/HDF5/RectGridGeomIO.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5DatasetIO.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5GroupIO.hpp"

#include <fmt/format.h>

namespace nx::core::hdf5
{
DataStructureReader::DataStructureReader(DataIOManager* factoryManager, dream3d::DeferredImageMetadataType* deferredImageMetadata)
: m_IOManager(factoryManager)
, m_DeferredImageMetadata(deferredImageMetadata)
{
}
DataStructureReader::~DataStructureReader() noexcept = default;

Result<DataStructure> DataStructureReader::ReadFile(const std::filesystem::path& path, bool useEmptyDataStores)
{
  const nx::core::hdf5::H5FileIO fileReader = hdf5::H5FileIO::ReadFile(path);
  return ReadFile(fileReader, useEmptyDataStores);
}
Result<DataStructure> DataStructureReader::ReadFile(const nx::core::hdf5::H5FileIO& fileReader, bool useEmptyDataStores)
{
  return ReadFile(fileReader, useEmptyDataStores, {});
}

Result<DataStructure> DataStructureReader::ReadFile(const nx::core::hdf5::H5FileIO& fileReader, bool useEmptyDataStores, std::shared_ptr<const IDataStoreFormatResolver> resolver,
                                                    dream3d::DeferredImageMetadataType* deferredImageMetadata)
{
  DataStructureReader dataStructureReader(nullptr, deferredImageMetadata);
  auto groupReader = fileReader.openGroup(constants::k_DataStructureTag);
  // readGroup imports every array -- including geometry connectivity such as vertex/face/edge lists,
  // derived connectivity, and rectilinear-grid bounds -- as an EmptyDataStore carrying only shape and
  // type when useEmptyDataStores is set, keeping preflight metadata-only with no eager bulk reads from
  // disk. A full read (useEmptyDataStores == false) imports the real stores directly in readGroup.
  return dataStructureReader.readGroup(groupReader, useEmptyDataStores, std::move(resolver));
}

Result<std::shared_ptr<DataObject>> DataStructureReader::ReadObject(const nx::core::hdf5::H5FileIO& fileReader, const DataPath& dataPath)
{
  std::string parentPathString = constants::k_DataStructureTag;
  parentPathString += dataPath.getParent().toString();

  DataStructureReader dataStructureReader;
  auto parentGroupReader = fileReader.openGroup(parentPathString);

  if(Result<> importResult = dataStructureReader.readObjectFromGroup(parentGroupReader, dataPath.getTargetName()); importResult.invalid())
  {
    return ConvertInvalidResult<std::shared_ptr<DataObject>>(std::move(importResult));
  }

  const DataStructure& dataStructure = dataStructureReader.getDataStructure();
  if(auto result = RectGridGeomIO::ValidateImportedBounds(dataStructure, fileReader.getFilePath()); result.invalid())
  {
    return ConvertInvalidResult<std::shared_ptr<DataObject>>(std::move(result));
  }
  const DataMap& dataMap = dataStructure.getDataMap();
  if(dataMap.getSize() == 0)
  {
    return MakeErrorResult<std::shared_ptr<DataObject>>(-69040, fmt::format("Failed to import DataObject at path '{}'", dataPath.toString()));
  }

  auto item = dataMap.begin();
  return {(*item).second};
}

Result<> DataStructureReader::FinishImportingObject(DataStructure& dataStructure, const nx::core::hdf5::H5FileIO& fileReader, const DataPath& dataPath)
{
  std::shared_ptr<IDataIO> factory = nullptr;

  std::string parentPathString = constants::k_DataStructureTag;
  parentPathString += "/" + dataPath.getParent().toString();

  DataStructureReader dataStructureReader;
  auto parentGroupReader = fileReader.openGroup(parentPathString);
  bool isGroup = parentGroupReader.isGroup(dataPath.getTargetName());
  if(isGroup)
  {
    auto childObj = parentGroupReader.openGroup(dataPath.getTargetName());
    auto attrResult = childObj.readStringAttribute(constants::k_ObjectTypeTag);
    if(attrResult.invalid())
    {
      return ConvertResult(std::move(attrResult));
    }
    std::string typeName = std::move(attrResult.value());

    factory = dataStructureReader.getDataFactory(typeName);
  }
  else
  {
    auto childObj = parentGroupReader.openDataset(dataPath.getTargetName());
    auto typeNameResult = childObj.readStringAttribute(constants::k_ObjectTypeTag);
    if(typeNameResult.invalid())
    {
      return ConvertResult(std::move(typeNameResult));
    }
    std::string typeName = std::move(typeNameResult.value());

    factory = dataStructureReader.getDataFactory(typeName);
  }

  if(factory == nullptr)
  {
    return MakeErrorResult(-23405, fmt::format("Failed to determine import factory type for path '{}'", dataPath.toString()));
  }
  return factory->finishImportingData(dataStructure, dataPath, parentGroupReader);
}

Result<DataStructure> DataStructureReader::readGroup(const nx::core::hdf5::H5ContainerIO& groupReader, bool useEmptyDataStores)
{
  return readGroup(groupReader, useEmptyDataStores, {});
}

Result<DataStructure> DataStructureReader::readGroup(const nx::core::hdf5::H5ContainerIO& groupReader, bool useEmptyDataStores, std::shared_ptr<const IDataStoreFormatResolver> resolver)
{
  clearDataStructure();

  if(!groupReader.isValid())
  {
    std::string ss = fmt::format("Failed to open top-level DataStructure group");
    return MakeErrorResult<DataStructure>(-1, ss);
  }

  auto idResult = groupReader.readScalarAttribute<DataObject::IdType>(constants::k_NextIdTag);
  if(idResult.invalid())
  {
    return ConvertInvalidResult<DataStructure>(std::move(idResult));
  }
  DataObject::IdType objectId = idResult.value();

  m_CurrentStructure = DataStructure();
  m_CurrentStructure.setFormatResolver(std::move(resolver));
  m_CurrentStructure.setNextId(objectId);
  Result<> result = hdf5::ReadDataMap(*this, m_CurrentStructure.getRootGroup(), groupReader, {}, useEmptyDataStores);
  if(result.invalid())
  {
    return ConvertInvalidResult<DataStructure>(std::move(result));
  }
  if(m_DeferredImageMetadata == nullptr)
  {
    result = MergeResults(std::move(result), RectGridGeomIO::ValidateImportedBounds(m_CurrentStructure, groupReader.getFilePath()));
  }
  if(result.invalid())
  {
    return ConvertInvalidResult<DataStructure>(std::move(result));
  }
  return ConvertResultTo<DataStructure>(std::move(result), DataStructure(m_CurrentStructure));
}

Result<> DataStructureReader::readObjectFromGroup(const nx::core::hdf5::H5ContainerIO& parentGroup, const std::string& objectName, const std::optional<DataObject::IdType>& parentId,
                                                  bool useEmptyDataStores)
{
  std::shared_ptr<IDataIO> factory = nullptr;
  DataObject::IdType objectId = 0;

  // Get nx::core::HDF5::IDataFactory and check DataObject ID
  {
    bool isGroup = parentGroup.isGroup(objectName);

    if(isGroup)
    {
      auto childObj = parentGroup.openGroup(objectName);

      // Return 0 if object is marked as not importable.
      int32 importable = 0;
      auto importableResult = childObj.readScalarAttribute<int32>(constants::k_ImportableTag);
      if(importableResult.invalid())
      {
        return ConvertResult(std::move(importableResult));
      }
      importable = importableResult.value();

      if(importable == 0)
      {
        return {};
      }

      // Check if data has already been read
      auto idResult = childObj.readScalarAttribute<DataObject::IdType>(constants::k_ObjectIdTag);
      if(idResult.invalid())
      {
        return ConvertResult(std::move(idResult));
      }
      objectId = idResult.value();

      if(getDataStructure().containsData(objectId) && parentId.has_value())
      {
        getDataStructure().setAdditionalParent(objectId, parentId.value());
        return {};
      }

      // Get DataObject type for factory
      auto attrResult = childObj.readStringAttribute(constants::k_ObjectTypeTag);
      if(attrResult.invalid())
      {
        return ConvertResult(std::move(attrResult));
      }
      std::string typeName = std::move(attrResult.value());

      factory = getDataFactory(typeName);
    }
    else
    {
      auto childObj = parentGroup.openDataset(objectName);

      // Return 0 if object is marked as not importable.
      auto importableResult = childObj.readScalarAttribute<int32>(constants::k_ImportableTag);
      int32 importable = 0;
      if(importableResult.valid())
      {
        importable = importableResult.value();
      }

      if(importable == 0)
      {
        return {};
      }

      // Check if data has already been read
      auto objectIdResult = childObj.readScalarAttribute<DataObject::IdType>(constants::k_ObjectIdTag);
      if(objectIdResult.valid())
      {
        objectId = objectIdResult.value();
      }

      if(getDataStructure().containsData(objectId) && parentId.has_value())
      {
        getDataStructure().setAdditionalParent(objectId, parentId.value());
        return {};
      }

      // Get DataObject type for factory
      auto typeNameResult = childObj.readStringAttribute(constants::k_ObjectTypeTag);
      if(typeNameResult.invalid())
      {
        return ConvertResult(std::move(typeNameResult));
      }
      std::string typeName = std::move(typeNameResult.value());

      factory = getDataFactory(typeName);
    }
  }

  // Return an error if the factory could not be found.
  if(factory == nullptr)
  {
    std::string ss = fmt::format("Could not find the corresponding data factory for '{}' under parent path '{}'", objectName, parentGroup.getObjectPath());
    return MakeErrorResult<>(-3, ss);
  }

  // Read DataObject from Factory
  {
    return factory->readData(*this, parentGroup, objectName, objectId, parentId, useEmptyDataStores);
  }
}

dream3d::DeferredImageMetadataType* DataStructureReader::deferredImageMetadata() const
{
  return m_DeferredImageMetadata;
}

DataStructure& DataStructureReader::getDataStructure()
{
  return m_CurrentStructure;
}

void DataStructureReader::clearDataStructure()
{
  m_CurrentStructure = DataStructure();
}

std::shared_ptr<DataIOManager> DataStructureReader::getDataReader() const
{
  if(m_IOManager != nullptr)
  {
    return m_IOManager;
  }

  return Application::GetOrCreateInstance()->getIOManagerAs<DataIOManager>("HDF5");
}

std::shared_ptr<IDataIO> DataStructureReader::getDataFactory(const IDataIOManager::FactoryIdType& typeName) const
{
  return getDataReader()->getFactoryAs<IDataIO>(typeName);
}
} // namespace nx::core::hdf5
