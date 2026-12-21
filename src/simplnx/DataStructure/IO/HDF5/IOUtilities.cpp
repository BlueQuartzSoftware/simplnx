#include "IOUtilities.hpp"

#include "simplnx/DataStructure/BaseGroup.hpp"
#include "simplnx/DataStructure/DataMap.hpp"
#include "simplnx/DataStructure/DataObject.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureReader.hpp"

#include "simplnx/Utilities/Parsing/HDF5/IO/H5GroupIO.hpp"

#include <fmt/format.h>

#include <iterator>

namespace nx::core
{
#if SIMPLNX_BUILD_TESTS
namespace
{
// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables) Per-thread state injects and records write diagnostic allocation failures.
thread_local bool SFailWriteDiagnosticAllocation = false;
thread_local bool SWriteDiagnosticAllocationFailureConsumed = false;
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)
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

Result<> hdf5::ReadBaseGroup(DataStructureReader& dataStructureReader, const nx::core::hdf5::H5ContainerIO& groupReader, BaseGroup* baseGroup, bool useEmptyDataStores)
{
  return ReadDataMap(dataStructureReader, baseGroup->getDataMap(), groupReader, baseGroup->getId(), useEmptyDataStores);
}

Result<> hdf5::ReadDataMap(DataStructureReader& dataStructureReader, DataMap& /*dataMap*/, const nx::core::hdf5::H5ContainerIO& parentGroup, std::optional<DataObject::IdType> parentId,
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
} // namespace nx::core
