#pragma once

#include "simplnx/simplnx_export.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/EmptyDataStore.hpp"
#include "simplnx/DataStructure/IO/Generic/DataIOCollection.hpp"
#include "simplnx/Filter/Output.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/MemoryUtilities.hpp"
#include "simplnx/Utilities/StringInterpretationUtilities.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <iterator>
#include <numeric>
#include <optional>

/**
 * @namespace nx::core::ArrayCreationUtilities
 * @brief Contains storage-aware array creation utilities.
 */
namespace nx::core::array_creation_utilities
{
/**
 * @brief Checks the parent before allocating an array for ordinary matrix insertion.
 * @return An error when the matrix cannot yet establish the required number of rows.
 */
[[nodiscard]] SIMPLNX_EXPORT Result<> ValidateTupleParent(const DataObject* parentPtr, const DataPath& parentPath);

/**
 * @brief Tests projected in-memory use against cached total physical memory.
 * @param dataStructure Supplies current in-memory usage.
 * @param requiredMemory Specifies bytes for the new allocation.
 * @return True only when projected use is less than total physical memory.
 * An execution-dependent total cannot establish that an allocation fits.
 */
SIMPLNX_EXPORT bool CheckMemoryRequirement(const DataStructure& dataStructure, uint64 requiredMemory);

/**
 * @brief Tests whether projected in-memory use exceeds available bytes without addition overflow.
 * @param currentUsageBytes Current in-memory use in bytes.
 * @param requiredMemory Bytes for the new allocation.
 * @param availableBytes Currently available physical-memory bytes.
 * @return True only when projected use is greater than availableBytes.
 */
[[nodiscard]] SIMPLNX_EXPORT bool WouldExceedAvailableMemory(uint64 currentUsageBytes, uint64 requiredMemory, uint64 availableBytes);

/**
 * @brief Prepares a numeric store without inserting an array or modifying the caller's existing store.
 * @param reservedBytes Tracks resident bytes already staged by this matrix resize.
 * @param store Receives the checked store on success.
 */
template <class T>
Result<> PrepareNumericStore(DataStructure& dataStructure, const ShapeType& tupleShape, const ShapeType& compShape, const DataPath& path, IDataAction::Mode mode, const std::string& dataFormat,
                             const std::string& fillValue, const std::optional<ShapeType>& chunkShapeHint, DataStoreInitializationMode initializationMode, uint64& reservedBytes,
                             std::shared_ptr<AbstractDataStore<T>>& store)
{
  if(tupleShape.empty())
  {
    return MakeErrorResult(-261, fmt::format("CreateArray: Tuple Shape was empty. Please set the number of tuples."));
  }

  if(compShape.empty())
  {
    return MakeErrorResult(-262, fmt::format("CreateArray: Component Shape was empty. Please set the number of components."));
  }
  const usize numComponents = std::accumulate(compShape.cbegin(), compShape.cend(), static_cast<usize>(1), std::multiplies<>());
  if(numComponents == 0 && mode == IDataAction::Mode::Execute)
  {
    return MakeErrorResult(-263, fmt::format("CreateArray: Number of components is ZERO. Please set the number of components."));
  }

  uint64 requiredMemory = 0;
  try
  {
    requiredMemory = CalculateStoreCopyBytes(tupleShape, compShape, sizeof(T));
  } catch(const std::bad_alloc&)
  {
    throw;
  } catch(const std::exception& error)
  {
    return MakeErrorResult(-270, fmt::format("CreateArray: Cannot calculate logical bytes for array '{}': {}", path.toString(), error.what()));
  }

  // Resolve once so preflight memory reporting and execution select the same format.
  auto formatResult = ResolveNumericStorageFormat(dataStructure, path, GetDataType<T>(), requiredMemory, dataFormat);
  if(formatResult.invalid())
  {
    return ConvertResult(std::move(formatResult));
  }
  const std::string resolvedFormat = formatResult.value();
  const bool isInCore = resolvedFormat.empty() || resolvedFormat == Preferences::k_InMemoryFormat.str();

  // Accumulates any non-blocking warnings to return on the success path.
  Result<> result;
  result.warnings() = std::move(formatResult.warnings());
  auto returnFailure = [&result](Result<> failure) {
    failure.warnings().insert(failure.warnings().begin(), std::make_move_iterator(result.warnings().begin()), std::make_move_iterator(result.warnings().end()));
    return failure;
  };

  if(mode == IDataAction::Mode::Execute)
  {
    // Execute rejects an in-memory array whose projected use reaches total physical memory.
    if(isInCore)
    {
      const uint64 memory = dataStructure.allocatedMemoryUsage();
      if(requiredMemory > std::numeric_limits<uint64>::max() - reservedBytes || memory > std::numeric_limits<uint64>::max() - reservedBytes - requiredMemory)
      {
        return returnFailure(MakeErrorResult(-264, fmt::format("The projected memory for '{}' exceeds the addressable size. Use disk-backed storage.", path.toString())));
      }
      const uint64 totalMemory = requiredMemory + memory + reservedBytes;
      uint64 availableMemory = memory_utilities::GetTotalMemory();
      if(totalMemory >= availableMemory)
      {
        return returnFailure(MakeErrorResult(-264, fmt::format("Cannot create array '{}': the DataStructure would require {} bytes total, "
                                                               "but only {} bytes of RAM are available. Consider enabling out-of-core "
                                                               "storage or lowering the size thresholds in Preferences so that large "
                                                               "arrays are stored on disk instead of in memory.",
                                                               path.toString(), totalMemory, availableMemory)));
      }
      reservedBytes += requiredMemory;
    }
  }
  else
  {
    // Preflight warns about projected in-memory use but does not block the pipeline.
    // Out-of-core arrays do not contribute resident bytes to this warning.
    constexpr double k_BytesPerGiB = 1024.0 * 1024.0 * 1024.0;
    // One memory snapshot drives both the condition and its diagnostic values.
    // Clamp availability because operating-system reporting can briefly show used memory above total memory.
    const memory_utilities::SystemMemoryInfo info = memory_utilities::GetSystemMemoryInfo();
    const double availableGiB = std::max(0.0, info.total_gb - info.used_gb);
    const uint64 availableBytes = static_cast<uint64>(availableGiB * k_BytesPerGiB);
    if(const auto estimate = dataStructure.getMemoryUsageEstimate(); isInCore && estimate.has_value() && WouldExceedAvailableMemory(*estimate, requiredMemory, availableBytes))
    {
      const double requiredGiB = static_cast<double>(requiredMemory) / k_BytesPerGiB;
      const double projectedGiB = (static_cast<double>(*estimate) + static_cast<double>(requiredMemory)) / k_BytesPerGiB;
      result.warnings().emplace_back(Warning{.code = -271,
                                             .message = fmt::format("Creating array '{}' (~{:.1f} GB) would bring in-core memory to ~{:.1f} GB, "
                                                                    "above this machine's currently-available ~{:.1f} GB. It may swap badly or "
                                                                    "fail. Consider out-of-core storage for this data.",
                                                                    path.toString(), requiredGiB, projectedGiB, availableGiB)});
    }
  }

  // Preflight creates metadata only. Execute passes the resolved format to its registered manager.
  const DataStoreInitializationMode effectiveInitializationMode = fillValue.empty() ? initializationMode : DataStoreInitializationMode::Default;
  switch(mode)
  {
  case IDataAction::Mode::Preflight: {
    auto placeholderResult = EmptyDataStore<T>::Create(tupleShape, compShape, resolvedFormat);
    if(placeholderResult.invalid())
    {
      return returnFailure(ConvertResult(std::move(placeholderResult)));
    }
    for(auto&& warning : placeholderResult.warnings())
    {
      result.warnings().push_back(std::move(warning));
    }
    store = std::shared_ptr<AbstractDataStore<T>>(std::move(placeholderResult.value()));
    break;
  }
  case IDataAction::Mode::Execute: {
    // Route through the registered IO managers. The built-in core manager serves the
    // in-memory default ("" / k_InMemoryFormat); any other registered format (e.g. the
    // OOC manager's disk-backed format) is served by its manager when that plugin is loaded.
    try
    {
      store = data_store_utilities::GetIOCollection().createDataStoreWithType<T>(resolvedFormat, tupleShape, compShape, chunkShapeHint, effectiveInitializationMode);
    } catch(const std::bad_alloc&)
    {
      throw;
    } catch(const std::exception& error)
    {
      return returnFailure(MakeErrorResult(-265, fmt::format("CreateArray: Factory failed for array '{}' with selected format '{}': {}", path.toString(), resolvedFormat, error.what())));
    }
    break;
  }
  default: {
    throw std::runtime_error("Invalid mode");
  }
  }
  const std::string selectedDisplay = resolvedFormat.empty() ? Preferences::k_InMemoryFormat.str() : resolvedFormat;
  if(nullptr == store || store->getDataType() != GetDataType<T>() || !store->getNumberOfTuples().has_value() || store->getTupleShape().requireDimensions() != tupleShape ||
     store->getComponentShape() != compShape || store->getNumberOfComponents() != numComponents)
  {
    return returnFailure(MakeErrorResult(-265, fmt::format("CreateArray: Factory returned an incompatible numeric store for array '{}' with selected format '{}'.", path.toString(), selectedDisplay)));
  }
  if(mode == IDataAction::Mode::Execute)
  {
    const std::string actualFormat = store->getDataFormat();
    const bool actualMemoryFormat = actualFormat.empty() || actualFormat == Preferences::k_InMemoryFormat.str();
    const bool backendMatches =
        store->getStoreType() != IDataStore::StoreType::Empty && (resolvedFormat.empty() ? (store->getStoreType() == IDataStore::StoreType::InMemory && actualMemoryFormat) :
                                                                                           (store->getStoreType() == IDataStore::StoreType::OutOfCore && actualFormat == resolvedFormat));
    if(!backendMatches)
    {
      return returnFailure(MakeErrorResult(-265, fmt::format("CreateArray: Factory returned the wrong backend for array '{}' with selected format '{}'.", path.toString(), selectedDisplay)));
    }
  }
  if(!fillValue.empty())
  {
    Result<T> conversionResult = string_interpretation_utilities::Convert<T>(fillValue);

    if(conversionResult.invalid())
    {
      return returnFailure(ConvertResult(std::move(conversionResult)));
    }
    if(mode == IDataAction::Mode::Execute)
    {
      store->fill(conversionResult.value());
      store->setInitValue(conversionResult.value());
    }
  }

  return result;
}

/**
 * @brief Creates a DataArray with resolved backing storage.
 * @tparam T Element type.
 * @param dataStructure Receives the DataArray.
 * @param tupleShape Tuple dimensions.
 * @param compShape Component dimensions.
 * @param path New DataArray path.
 * @param mode Metadata-only preflight or backing-store execution.
 * @param dataFormat Explicit format, or an empty name for automatic selection.
 * @param fillValue Optional value text validated for `T`.
 * @param chunkShapeHint Optional tuple-space chunk dimensions for the selected store factory.
 * @param initializationMode Initial physical-storage policy for the selected store factory.
 * @return Valid result with warnings, or a validation, memory, format, conversion, or insertion error.
 * @throws std::runtime_error If `mode` is not valid.
 * @pre Shape products and the byte count fit in `usize` and `uint64`.
 */
template <class T>
Result<> CreateArray(DataStructure& dataStructure, const ShapeType& tupleShape, const ShapeType& compShape, const DataPath& path, IDataAction::Mode mode, const std::string& dataFormat = "",
                     const std::string& fillValue = "", const std::optional<ShapeType>& chunkShapeHint = {}, DataStoreInitializationMode initializationMode = DataStoreInitializationMode::Default)
{
  auto parentPath = path.getParent();

  std::optional<DataObject::IdType> dataObjectId;

  DataObject* parentObjectPtr = nullptr;
  if(parentPath.getLength() != 0)
  {
    parentObjectPtr = dataStructure.getData(parentPath);
    if(parentObjectPtr == nullptr)
    {
      return MakeErrorResult(-260, fmt::format("CreateArray: Parent object '{}' does not exist", parentPath.toString()));
    }

    if(auto result = array_creation_utilities::ValidateTupleParent(parentObjectPtr, parentPath); result.invalid())
    {
      return result;
    }
    dataObjectId = parentObjectPtr->getId();
  }

  const auto name = path.getTargetName();
  uint64 reservedBytes = 0;
  std::shared_ptr<AbstractDataStore<T>> store;
  auto result = PrepareNumericStore<T>(dataStructure, tupleShape, compShape, path, mode, dataFormat, fillValue, chunkShapeHint, initializationMode, reservedBytes, store);
  if(result.invalid())
  {
    return result;
  }
  auto returnFailure = [&result](Result<> failure) { return MergeResults(std::move(result), std::move(failure)); };

  auto dataArrayPtr = DataArray<T>::Create(dataStructure, name, store, dataObjectId);
  if(dataArrayPtr == nullptr)
  {
    if(dataStructure.getId(path).has_value())
    {
      return returnFailure(MakeErrorResult(-266, fmt::format("CreateArray: Cannot create Data Array at path '{}' because it already exists. Choose a different name.", path.toString())));
    }

    if(parentObjectPtr == nullptr)
    {
      return returnFailure(MakeErrorResult(-267, fmt::format("CreateArray: Parent object '{}' does not exist", parentPath.toString())));
    }
    if(parentObjectPtr->getDataObjectType() == DataObject::Type::AttributeMatrix)
    {
      auto* attrMatrixPtr = dynamic_cast<AttributeMatrix*>(parentObjectPtr);
      std::string amShape = fmt::format("Attribute Matrix Tuple Dims: {}", string_utilities::FormatDimensions(attrMatrixPtr->getShape().requireDimensions()));
      std::string arrayShape = fmt::format("Data Array Tuple Shape: {}", string_utilities::FormatDimensions(store->getTupleShape().requireDimensions()));
      return returnFailure(
          MakeErrorResult(-268, fmt::format("CreateArray: Unable to create Data Array '{}' inside Attribute matrix '{}'. Mismatch of tuple dimensions. The created Data Array must have the same tuple "
                                            "dimensions or the same total number of tuples.\n{}\n{}",
                                            name, dataStructure.getDataPathsForId(parentObjectPtr->getId()).front().toString(), amShape, arrayShape)));
    }

    return returnFailure(MakeErrorResult(-269, fmt::format("CreateArray: Unable to create DataArray at '{}'", path.toString())));
  }

  return result;
}
} // namespace nx::core::array_creation_utilities
