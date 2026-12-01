#include "StringArrayIO.hpp"

#include "DataStructureReader.hpp"
#include "simplnx/DataStructure/EmptyStringStore.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/DataStructure/StringStore.hpp"

#include "simplnx/Utilities/Parsing/HDF5/IO/DatasetIO.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/GroupIO.hpp"

namespace
{
constexpr nx::core::StringLiteralType k_TupleDimsAttrName = "TupleDimensions";
}

namespace nx::core::hdf5
{
StringArrayIO::StringArrayIO() = default;
StringArrayIO::~StringArrayIO() noexcept = default;

DataObject::Type StringArrayIO::getDataType() const
{
  return DataObject::Type::AttributeMatrix;
}

std::string StringArrayIO::getTypeName() const
{
  return DataObjectType::k_TypeName;
}

Result<> StringArrayIO::readData(DataStructureReader& dataStructureReader, const GroupReaderType& parentGroup, const std::string& objectName, DataObject::IdType importId,
                                 const std::optional<DataObject::IdType>& parentId, bool useEmptyDataStore) const
{
  auto datasetReader = parentGroup.openDataset(objectName);
  std::string dataArrayName = datasetReader.getName();

  // The importable attribute excludes values unavailable in this file.
  auto importableResult = datasetReader.readScalarAttribute<int32>(constants::k_ImportableTag);
  if(importableResult.invalid())
  {
    return ConvertResult(std::move(importableResult));
  }
  int32 importable = importableResult.value();
  if(importable == 0)
  {
    return {};
  }

  ShapeType tupleShape;
  auto tupleShapeResult = datasetReader.readVectorAttribute<usize>(k_TupleDimsAttrName);
  if(tupleShapeResult.valid())
  {
    tupleShape = std::move(tupleShapeResult.value());
  }

  StringArray* dataPtr = nullptr;
  if(useEmptyDataStore)
  {
    // Metadata-only import replaces its temporary empty store before access.
    // This avoids allocating strings that finalization loads later.
    dataPtr = StringArray::Import(dataStructureReader.getDataStructure(), dataArrayName, tupleShape, importId, std::vector<std::string>{}, parentId);
    if(dataPtr != nullptr)
    {
      auto emptyStore = std::make_shared<EmptyStringStore>(tupleShape);
      dataPtr->setStore(emptyStore);
    }
  }
  else
  {
    std::vector<std::string> strings = datasetReader.readAsVectorOfStrings();
    dataPtr = StringArray::Import(dataStructureReader.getDataStructure(), dataArrayName, tupleShape, importId, strings, parentId);
  }

  if(dataPtr == nullptr)
  {
    return MakeErrorResult(-404, fmt::format("Error importing DataArray with name '{}' that is a child of group '{}'", dataArrayName, parentGroup.getName()));
  }

  return {};
}

Result<> StringArrayIO::WriteData(DataStructureWriter& dataStructureWriter, const DataObjectType& stringArray, GroupWriterType& parentGroup, bool importable)
{
  auto datasetWriter = parentGroup.createDataset(stringArray.getName());

  // writeVectorOfStrings can modify its argument, so write a copy of the values.
  DataObjectType::CollectionType strings = stringArray.values();
  auto result = datasetWriter.writeVectorOfStrings(strings);
  if(result.invalid())
  {
    return result;
  }

  // Tuple dimensions let metadata-only import create a placeholder without values.
  {
    result = datasetWriter.writeVectorAttribute<usize>(k_TupleDimsAttrName, stringArray.getTupleShape());
    if(result.invalid())
    {
      return result;
    }
  }

  return WriteObjectAttributes(dataStructureWriter, stringArray, datasetWriter, importable);
}

Result<> StringArrayIO::finishImportingData(DataStructure& dataStructure, const DataPath& dataPath, const GroupReaderType& parentGroupReader) const
{
  if(!dataStructure.containsData(dataPath))
  {
    return MakeErrorResult(-151200, fmt::format("Imported DataStructure Object at path '{}' does not exist.", dataPath.toString()));
  }

  auto* stringArrayPtr = dataStructure.getDataAs<DataObjectType>(dataPath);
  if(stringArrayPtr == nullptr)
  {
    return MakeErrorResult(-151201, fmt::format("Imported DataStructure Object at path '{}' is not of the expected type.", dataPath.toString()));
  }

  auto datasetReader = parentGroupReader.openDataset(dataPath.getTargetName());
  std::vector<std::string> strings = datasetReader.readAsVectorOfStrings();
  auto stringStore = std::make_shared<StringStore>(std::move(strings), stringArrayPtr->getTupleShape());
  stringArrayPtr->setStore(stringStore);
  return {};
}

Result<> StringArrayIO::writeDataObject(DataStructureWriter& dataStructureWriter, const DataObject* dataObject, GroupWriterType& parentWriter) const
{
  return WriteDataObjectImpl(this, dataStructureWriter, dataObject, parentWriter);
}
} // namespace nx::core::hdf5
