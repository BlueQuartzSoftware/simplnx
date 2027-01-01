#include "AttributeMatrixIO.hpp"

#include "DataStructureReader.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/IO/Generic/IOConstants.hpp"
#include "simplnx/DataStructure/IO/HDF5/IOUtilities.hpp"

#include "simplnx/Utilities/Parsing/HDF5/IO/H5GroupIO.hpp"

namespace nx::core::hdf5
{
AttributeMatrixIO::AttributeMatrixIO() = default;
AttributeMatrixIO::~AttributeMatrixIO() noexcept = default;

DataObject::Type AttributeMatrixIO::getDataType() const
{
  return DataObject::Type::AttributeMatrix;
}

std::string AttributeMatrixIO::getTypeName() const
{
  return DataObjectType::k_TypeName;
}

Result<> AttributeMatrixIO::readData(DataStructureReader& dataStructureReader, const GroupReaderType& parentGroup, const std::string& objectName, DataObject::IdType importId,
                                     const std::optional<DataObject::IdType>& parentId, bool useEmptyDataStore) const
{

  auto groupReader = parentGroup.openGroup(objectName);

  ShapeType tupleShape;
  auto tupleShapeResult = groupReader.readVectorAttribute<usize>(io_constants::k_TupleDims);
  if(tupleShapeResult.invalid())
  {
    return ConvertResult(std::move(tupleShapeResult));
  }
  tupleShape = std::move(tupleShapeResult.value());

  if(tupleShape.empty())
  {
    return MakeErrorResult(-1550, fmt::format("Failed to read AttributeMatrix tuple shape for '{}'", objectName));
  }
  auto shape = TupleShapeType::Create(tupleShape, objectName);
  if(shape.invalid())
  {
    return ConvertResult(std::move(shape));
  }
  auto* dataObjectPtr = DataObjectType::Import(dataStructureReader.getDataStructure(), objectName, std::move(shape.value()), importId, parentId);

  Result<> result = BaseGroupIO::ReadBaseGroupData(dataStructureReader, *dataObjectPtr, parentGroup, objectName, importId, parentId, useEmptyDataStore);
  if(result.invalid())
  {
    return result;
  }

  return result;
}

Result<> AttributeMatrixIO::WriteData(DataStructureWriter& dataStructureWriter, const DataObjectType& attributeMatrix, GroupWriterType& parentGroup, bool importable)
{
  if(!attributeMatrix.getNumberOfTuples().has_value())
  {
    return MakeErrorResult(TupleShapeType::k_UnresolvedCount, fmt::format("Resolve the tuple shape of '{}' before writing the attribute matrix.", attributeMatrix.getName()));
  }
  auto groupWriter = parentGroup.createGroup(attributeMatrix.getName());
  auto result = groupWriter.writeVectorAttribute(io_constants::k_TupleDims, attributeMatrix.getShape().requireDimensions());
  if(result.valid())
  {
    AppendWriteResult(result, WriteBaseGroupData(dataStructureWriter, attributeMatrix, groupWriter, importable));
  }
  return result;
}

Result<> AttributeMatrixIO::writeDataObject(DataStructureWriter& dataStructureWriter, const DataObject* dataObject, GroupWriterType& parentWriter) const
{
  return WriteDataObjectImpl(this, dataStructureWriter, dataObject, parentWriter);
}
} // namespace nx::core::hdf5
