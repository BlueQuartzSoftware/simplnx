#pragma once

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/IDataStore.hpp"

#include <nonstd/span.hpp>

#include <algorithm>
#include <atomic>

namespace nx::core::unit_test
{
/**
 * @class OtsuTransferStore
 * @brief Counts transfers and injects failures or cancellation in Otsu tests.
 * @tparam T Scalar value type.
 *
 * The store holds all values in memory. Its reported store type selects the engine path under test.
 */
template <class T>
class OtsuTransferStore : public DataStore<T>
{
public:
  /**
   * @brief Creates a scalar store with zero-initialized values.
   * @param size Number of tuples.
   * @param storeType Store type reported to the caller.
   */
  explicit OtsuTransferStore(usize size, IDataStore::StoreType storeType = IDataStore::StoreType::Empty)
  : DataStore<T>({size}, {1}, T{})
  , m_StoreType(storeType)
  {
  }
  ~OtsuTransferStore() noexcept override = default;
  OtsuTransferStore(const OtsuTransferStore&) = delete;
  OtsuTransferStore(OtsuTransferStore&&) = delete;
  OtsuTransferStore& operator=(const OtsuTransferStore&) = delete;
  OtsuTransferStore& operator=(OtsuTransferStore&&) = delete;

  IDataStore::StoreType getStoreType() const override
  {
    return m_StoreType;
  }
  /**
   * @brief Counts the read and applies the configured failure, warning or cancellation.
   * @param start First source value.
   * @param buffer Destination for the values.
   * @return Transfer status and any injected diagnostic.
   */
  Result<> copyIntoBuffer(usize start, nonstd::span<T> buffer) const override
  {
    ++m_Reads;
    m_MaximumRead = std::max(m_MaximumRead, buffer.size());
    if(m_FailRead || (m_FailReadAt != 0 && m_Reads == m_FailReadAt))
    {
      return MakeErrorResult(-28620, "Injected Otsu bulk-read failure");
    }
    auto result = DataStore<T>::copyIntoBuffer(start, buffer);
    if(m_WarnOnFirstRead && m_Reads == 1)
    {
      result.warnings().push_back(Warning{.code = -28622, .message = "Injected Otsu bulk-read warning"});
    }
    if(m_CancelPtr != nullptr && m_Reads == m_CancelRead)
    {
      m_CancelPtr->store(true);
    }
    return result;
  }
  /**
   * @brief Counts the write and applies any configured failure before changing the store.
   * @param start First destination value.
   * @param buffer Values to write.
   * @return Transfer status and any injected error.
   */
  Result<> copyFromBuffer(usize start, nonstd::span<const T> buffer) override
  {
    ++m_Writes;
    if(m_FailWrite)
    {
      return MakeErrorResult(-28621, "Injected Otsu bulk-write failure");
    }
    return DataStore<T>::copyFromBuffer(start, buffer);
  }
  void failRead() noexcept
  {
    m_FailRead = true;
  }
  void failWrite() noexcept
  {
    m_FailWrite = true;
  }
  /**
   * @brief Fails one bulk read.
   * @param read One-based read number. Zero disables this failure.
   */
  void failReadAt(usize read) noexcept
  {
    m_FailReadAt = read;
  }
  void warnOnFirstRead() noexcept
  {
    m_WarnOnFirstRead = true;
  }
  /**
   * @brief Sets the cancellation flag after the specified bulk read.
   * @param shouldCancel Flag that stays alive until the read completes.
   * @param read One-based read number.
   */
  void cancelOnRead(std::atomic_bool& shouldCancel, usize read = 1) noexcept
  {
    m_CancelRead = read;
    m_CancelPtr = &shouldCancel;
  }
  usize reads() const noexcept
  {
    return m_Reads;
  }
  usize writes() const noexcept
  {
    return m_Writes;
  }
  usize maximumRead() const noexcept
  {
    return m_MaximumRead;
  }

private:
  const IDataStore::StoreType m_StoreType;
  bool m_FailRead = false;
  bool m_WarnOnFirstRead = false;
  usize m_FailReadAt = 0;
  bool m_FailWrite = false;
  usize m_CancelRead = 1;
  std::atomic_bool* m_CancelPtr = nullptr;
  mutable usize m_Reads = 0;
  mutable usize m_Writes = 0;
  mutable usize m_MaximumRead = 0;
};
} // namespace nx::core::unit_test
