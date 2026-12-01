#pragma once

#include "simplnx/Common/Result.hpp"
#include "simplnx/simplnx_export.hpp"

namespace nx::core
{
class IDataStore;

/**
 * @class IDataStoreWritePreparation
 * @brief Optional store capability for completing first-write setup before an algorithm reserves its working memory.
 * @details Resolve any preflight placeholder to the execution destination before preparing it. A store without this capability uses its normal write contract.
 * Always check subsequent write results.
 */
class SIMPLNX_EXPORT IDataStoreWritePreparation
{
public:
  /** @brief Anchors the interface vtable and runtime type information in the core library. */
  virtual ~IDataStoreWritePreparation() noexcept;

  /**
   * @brief Completes first-write setup and releases temporary setup memory before returning.
   * @details Success preserves the logical values and tuple and component shapes. The physical backing can change.
   * An already writable store succeeds without repeating setup. A caller can retry after it resolves a transient failure.
   * Call this method during serial write setup, before starting output transfers. Implementations report expected setup failures in the result and can throw exceptions.
   * @return Preparation warnings and errors. If preparation fails, stop the current write phase before reserving buffers or writing values.
   */
  [[nodiscard]] virtual Result<> prepareForWrite() = 0;

  IDataStoreWritePreparation(const IDataStoreWritePreparation&) = delete;
  IDataStoreWritePreparation(IDataStoreWritePreparation&&) = delete;
  IDataStoreWritePreparation& operator=(const IDataStoreWritePreparation&) = delete;
  IDataStoreWritePreparation& operator=(IDataStoreWritePreparation&&) = delete;

protected:
  /** @brief Constructs the capability for a store that implements first-write setup. */
  IDataStoreWritePreparation() = default;
};

/**
 * @brief Prepares the execution destination when it supports write preparation.
 * @param destination Actual store to be used for output.
 * @return The store's preparation result unchanged, or a valid result if the store does not provide this capability.
 */
[[nodiscard]] SIMPLNX_EXPORT Result<> PrepareStoreForWrite(IDataStore& destination);
} // namespace nx::core
