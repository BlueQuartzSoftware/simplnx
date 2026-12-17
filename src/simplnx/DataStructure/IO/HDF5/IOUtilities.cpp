#include "IOUtilities.hpp"

#include "simplnx/DataStructure/BaseGroup.hpp"
#include "simplnx/DataStructure/DataMap.hpp"
#include "simplnx/DataStructure/DataObject.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureReader.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureWriter.hpp"

#include "simplnx/Utilities/Parsing/HDF5/IO/GroupIO.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/ObjectIO.hpp"

#include <fmt/format.h>

#include <iterator>

namespace nx::core
{
#if SIMPLNX_BUILD_TESTS
namespace
{
thread_local bool SFailWriteDiagnosticAllocation = false;
thread_local bool SWriteDiagnosticAllocationFailureConsumed = false;
} // namespace

void hdf5::SetWriteDiagnosticAllocationFailure(bool enabled)
{
  SFailWriteDiagnosticAllocation = enabled;
  SWriteDiagnosticAllocationFailureConsumed = false;
}

bool hdf5::WriteDiagnosticAllocationFailureConsumed()
{
  return SWriteDiagnosticAllocationFailureConsumed;
}

void hdf5::FailWriteDiagnosticAllocation()
{
  if(SFailWriteDiagnosticAllocation)
  {
    SFailWriteDiagnosticAllocation = false;
    SWriteDiagnosticAllocationFailureConsumed = true;
    throw std::bad_alloc{};
  }
}
#endif
Result<> hdf5::WriteObjectAttributes(DataStructureWriter& dataStructureWriter, nx::core::hdf5::ObjectIO& objectWriter, const DataObject* dataObject, bool importable)
{
  // Record the object's path so later parents of the object receive hard links to it. A helper dataset that is not
  // importable (the NeighborList counts) comes from a temporary DataStructure, so its identifier can equal that of an
  // object being written. Recording it would link that object's other parents to the helper.
  if(importable)
  {
    dataStructureWriter.addWriter(objectWriter, dataObject->getId());
  }

  int32 importablei32 = (importable ? 1 : 0);
  Result<> result = objectWriter.writeStringAttribute(constants::k_ObjectTypeTag, dataObject->getTypeName());
  if(result.invalid())
  {
    return result;
  }
  result = objectWriter.writeScalarAttribute(constants::k_ObjectIdTag, dataObject->getId());
  if(result.invalid())
  {
    return result;
  }
  result = objectWriter.writeScalarAttribute(constants::k_ImportableTag, importablei32);
  if(result.invalid())
  {
    return result;
  }

  return {};
}

Result<> hdf5::ReadBaseGroup(DataStructureReader& dataStructureReader, const nx::core::hdf5::GroupIO& groupReader, BaseGroup* baseGroup, bool useEmptyDataStores)
{
  return ReadDataMap(dataStructureReader, baseGroup->getDataMap(), groupReader, baseGroup->getId(), useEmptyDataStores);
}

Result<> hdf5::ReadDataMap(DataStructureReader& dataStructureReader, DataMap& /*dataMap*/, const nx::core::hdf5::GroupIO& parentGroup, std::optional<DataObject::IdType> parentId,
                           bool useEmptyDataStore)
{
  auto childrenNames = parentGroup.getChildNames();
  Result<> result;
  if(childrenNames.empty())
  {
    return result;
  }

  for(const auto& childName : childrenNames)
  {
    auto childResult = dataStructureReader.readObjectFromGroup(parentGroup, childName, parentId, useEmptyDataStore);
    result = MergeResults(std::move(result), std::move(childResult));
    if(result.invalid())
    {
      return result;
    }
  }
  return result;
}

Result<> hdf5::WriteBaseGroup(DataStructureWriter& dataStructureWriter, nx::core::hdf5::GroupIO& parentGroupIO, const BaseGroup* baseGroup, bool importable)
{
  auto groupWriter = parentGroupIO.createGroup(baseGroup->getName());

  Result<> error = WriteObjectAttributes(dataStructureWriter, groupWriter, baseGroup, importable);
  if(error.invalid())
  {
    return error;
  }

  return WriteDataMap(dataStructureWriter, groupWriter, baseGroup->getDataMap());
}

Result<> hdf5::WriteDataMap(DataStructureWriter& dataStructureWriter, nx::core::hdf5::GroupIO& groupWriter, const DataMap& dataMap)
{
  for(const auto& [id, dataObject] : dataMap)
  {
    Result<> error = dataStructureWriter.writeDataObject(dataObject.get(), groupWriter);
    if(error.invalid())
    {
      return error;
    }
  }
  return {};
}
} // namespace nx::core
