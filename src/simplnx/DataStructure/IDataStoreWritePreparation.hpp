#pragma once

#include "simplnx/Common/Result.hpp"
#include "simplnx/simplnx_export.hpp"

namespace nx::core
{
/**
 * @class IDataStoreWritePreparation
 * @brief Optional store capability for completing first-write setup before an algorithm reserves its working memory.
 * @details For a store that omits this capability, follow its normal write contract. An empty preflight placeholder still requires a concrete execution store.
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
} // namespace nx::core
