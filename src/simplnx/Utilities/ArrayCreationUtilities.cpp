#include "ArrayCreationUtilities.hpp"

#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/IO/Generic/IDataStoreFormatResolver.hpp"
#include "simplnx/Utilities/MemoryUtilities.hpp"

using namespace nx::core;

std::string array_creation_utilities::ResolveStorageFormat(const DataStructure& dataStructure, const DataPath& path, DataType numericType, uint64 dataSizeBytes, const std::string& requestedFormat)
{
  // An explicit format overrides automatic policy.
  if(!requestedFormat.empty())
  {
    return requestedFormat;
  }
  // The DataStructure resolver handles the remaining automatic request.
  return dataStructure.formatResolver().resolveFormat(dataStructure, path, numericType, dataSizeBytes);
}

Result<> array_creation_utilities::ValidateTupleParent(const DataObject* parentPtr, const DataPath& parentPath)
{
  const auto* matrixPtr = dynamic_cast<const AttributeMatrix*>(parentPtr);
  if(matrixPtr != nullptr && !matrixPtr->getNumberOfTuples().has_value())
  {
    return MakeErrorResult(TupleShapeType::k_UnresolvedCount, fmt::format("Resolve the tuple shape of '{}' before inserting an array.", parentPath.toString()));
  }
  return {};
}

bool array_creation_utilities::CheckMemoryRequirement(const DataStructure& dataStructure, uint64 requiredMemory)
{
  static const uint64 kAvailableMemory = memory_utilities::GetTotalMemory();
  const auto memoryUsage = dataStructure.getMemoryUsageEstimate();
  return memoryUsage.has_value() && requiredMemory < kAvailableMemory && *memoryUsage < kAvailableMemory - requiredMemory;
}

bool array_creation_utilities::WouldExceedAvailableMemory(uint64 currentUsageBytes, uint64 requiredMemory, uint64 availableBytes)
{
  // Overflow-safe form of (currentUsageBytes + requiredMemory) > availableBytes.
  if(requiredMemory > availableBytes)
  {
    return true;
  }
  return currentUsageBytes > (availableBytes - requiredMemory);
}
