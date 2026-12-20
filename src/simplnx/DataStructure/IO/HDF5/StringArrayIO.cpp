#include "StringArrayIO.hpp"

#include "DataStructureReader.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/DataStructure/EmptyStringStore.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureWriter.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/DataStructure/StringStore.hpp"

#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5DatasetIO.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5GroupIO.hpp"

#include <fmt/format.h>
#include <hdf5.h>

#include <memory>
#include <mutex>
#include <stdexcept>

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
  if(datasetReader.hasAttribute(k_TupleDimsAttrName))
  {
    // A TupleDimensions attribute that cannot be read is an error. The dataspace count must not replace it.
    auto tupleShapeResult = datasetReader.readVectorAttribute<usize>(k_TupleDimsAttrName);
    if(tupleShapeResult.invalid())
    {
      return ConvertResult(std::move(tupleShapeResult));
    }
    tupleShape = std::move(tupleShapeResult.value());
  }
  else
  {
    // Older files omit TupleDimensions; their dataspace gives the string count.
    // getDimensions() returns the string type size for string datasets, so use the dataspace.
    const hid_t datasetId = datasetReader.getId();
    hssize_t npoints = -1;
    {
      const std::lock_guard<std::mutex> hdf5Lock(nx::core::hdf5::support::ApiLock());
      const DataspaceIdHandle dataspace{H5Dget_space(datasetId)};
      if(dataspace.isValid())
      {
        npoints = H5Sget_simple_extent_npoints(dataspace.get());
      }
    }
    if(npoints < 0)
    {
      return MakeErrorResult(-151203, fmt::format("Cannot read the string count of dataset '{}' because it has no TupleDimensions attribute and its dataspace cannot be read.", dataArrayName));
    }
    tupleShape = ShapeType{static_cast<usize>(npoints)};
  }

  StringArray* dataPtr = nullptr;
  if(useEmptyDataStore)
  {
    auto count = ComputeDimensionProduct(tupleShape, dataArrayName, dimension_conversion::k_StringTupleOverflow);
    if(count.invalid())
    {
      return ConvertResult(std::move(count));
    }
    dataPtr = StringArray::CreateWithStore(dataStructureReader.getDataStructure(), dataArrayName, std::make_shared<EmptyStringStore>(tupleShape), importId, parentId);
  }
  else
  {
    std::vector<std::string> strings = datasetReader.readAsVectorOfStrings();
    dataPtr = StringArray::Import(dataStructureReader.getDataStructure(), dataArrayName, tupleShape, importId, strings, parentId);
  }

  if(dataPtr == nullptr)
  {
    return MakeErrorResult(-404, fmt::format("Error importing StringArray '{}' in group '{}'. Check that TupleDimensions matches the string count and the parent accepts the array", dataArrayName,
                                             parentGroup.getName()));
  }

  return {};
}

Result<> StringArrayIO::WriteData(DataStructureWriter& dataStructureWriter, const DataObjectType& stringArray, GroupWriterType& parentGroup, bool importable)
{
  auto datasetWriter = parentGroup.createDataset(stringArray.getName());

  auto result = datasetWriter.writeVectorOfStrings(stringArray.values());
  if(result.valid())
  {
    AppendWriteResult(result, datasetWriter.writeVectorAttribute<usize>(k_TupleDimsAttrName, stringArray.getTupleShape().copyDimensions()));
  }
  if(result.valid())
  {
    AppendWriteResult(result, dataStructureWriter.writeObjectAttributes(stringArray, datasetWriter, importable));
  }
  AppendWriteResult(result, datasetWriter.close());
  return result;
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
  try
  {
    auto stringStore = std::make_shared<StringStore>(std::move(strings), stringArrayPtr->getTupleShape().copyDimensions());
    stringArrayPtr->setStore(stringStore);
  } catch(const std::invalid_argument& error)
  {
    return MakeErrorResult(-151202, fmt::format("Cannot import strings at '{}': {}. Check the dataset values and TupleDimensions attribute.", dataPath.toString(), error.what()));
  }
  return {};
}

Result<> StringArrayIO::writeDataObject(DataStructureWriter& dataStructureWriter, const DataObject* dataObject, GroupWriterType& parentWriter) const
{
  return WriteDataObjectImpl(this, dataStructureWriter, dataObject, parentWriter);
}
} // namespace nx::core::hdf5
