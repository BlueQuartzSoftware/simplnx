#pragma once

#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/IO/Generic/IDataIOManager.hpp"

#include <atomic>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace nx::core::gaussian_test
{
inline constexpr int32 k_ScratchReadWarning = -23697;
inline constexpr int32 k_ScratchWriteWarning = -23698;

/**
 * @class TestTemporaryRecordStore
 * @brief Stores records in memory and injects read or write failures, short reads, warnings, or a cancellation request.
 */
class TestTemporaryRecordStore : public ITemporaryRecordStore
{
public:
  TestTemporaryRecordStore(uint64 recordSize, uint64 recordCount, uint64 maxRecordsPerBatch);

  uint64 recordSize() const override
  {
    return m_RecordSize;
  }
  uint64 recordCount() const override
  {
    return m_RecordCount;
  }
  uint64 maxRecordsPerBatch() const override
  {
    return m_MaxRecordsPerBatch;
  }
  bool isReadOnly() const override
  {
    return false;
  }
  Result<uint64> read(uint64 recordOffset, uint64 requestedRecordCount, nonstd::span<std::byte> records, const std::atomic_bool& shouldCancel) const override;

  Result<> write(uint64 recordOffset, uint64 recordCount, nonstd::span<const std::byte> records, const std::atomic_bool& shouldCancel) override;

  Result<> fill(uint64 /*recordOffset*/, uint64 /*recordCount*/, nonstd::span<const std::byte> /*record*/, const std::atomic_bool& /*shouldCancel*/) override
  {
    return MakeErrorResult(-7652, "Unexpected Gaussian scratch fill");
  }
  Result<> resize(uint64 /*recordCount*/, const std::atomic_bool& /*shouldCancel*/) override
  {
    return MakeErrorResult(-7653, "Unexpected Gaussian scratch resize");
  }

  /**
   * @brief Switches and counters that the test sets and reads.
   */
  struct Counters
  {
    std::atomic_bool* cancel_on_transfer_ptr = nullptr;
    mutable usize read_calls = 0;
    usize write_calls = 0;
    usize fail_read_at = 0;
    usize fail_write_at = 0;
    bool emit_warnings = false;
    bool fail_read = false;
    bool fail_write = false;
    usize* observed_write_calls = nullptr;
    bool short_read = false;
  };

  Counters& counters()
  {
    return m_Counters;
  }

  const Counters& counters() const
  {
    return m_Counters;
  }

private:
  uint64 m_RecordSize = 0;
  uint64 m_RecordCount = 0;
  uint64 m_MaxRecordsPerBatch = 0;
  std::vector<std::byte> m_Bytes;
  Counters m_Counters;
};

/**
 * @class GaussianTestRecordManager
 * @brief Supplies the warning and fault injection store when selected as the first capable scratch provider.
 */
class GaussianTestRecordManager : public IDataIOManager
{
public:
  std::string formatName() const override
  {
    return "Gaussian test records";
  }
  bool supportsTemporaryRecordStore() const override
  {
    return true;
  }
  Result<std::unique_ptr<ITemporaryRecordStore>> createTemporaryRecordStore(const TemporaryRecordStoreConfig& config) const override;

  /**
   * @brief Faults to inject into the created stores and the counters that the test reads.
   */
  struct Counters
  {
    usize fail_read_at = 0;
    usize fail_write_at = 0;
    std::atomic_bool* contribution_cancel = nullptr;
    mutable usize contribution_writes = 0;
    bool fail_contribution = false;
  };

  Counters& counters()
  {
    return m_Counters;
  }

  const Counters& counters() const
  {
    return m_Counters;
  }

private:
  mutable usize m_CreatedStores = 0;
  Counters m_Counters;
};

inline constexpr int32 k_ReadFailure = -23690;
inline constexpr int32 k_WriteFailure = -23691;
inline constexpr int32 k_ReadWarning = -23692;
inline constexpr int32 k_WriteWarning = -23693;

/**
 * @struct SmoothingTransferFaults
 * @brief Selects the one-based read or write call that fails and the cancellation flags to set on transfer.
 */
struct SmoothingTransferFaults
{
  usize read_at = 0;
  usize write_at = 0;
  std::atomic_bool* cancel_on_write_ptr = nullptr;
  std::atomic_bool* cancel_on_read_ptr = nullptr;
};

/**
 * @class SmoothingTransferStore
 * @brief Records bulk transfer ranges and forwards successful calls to a resident store with a warning.
 * @tparam T Stored pixel type.
 */
template <class T>
class SmoothingTransferStore : public DataStore<T>
{
public:
  SmoothingTransferStore(ShapeType shape, T value, SmoothingTransferFaults faults = {})
  : DataStore<T>(std::move(shape), ShapeType{1}, value)
  , m_Faults(faults)
  {
  }

  SmoothingTransferStore(usize size, T value, SmoothingTransferFaults faults = {})
  : SmoothingTransferStore(ShapeType{size}, value, faults)
  {
  }

  Result<> copyIntoBuffer(usize offset, nonstd::span<T> values) const override
  {
    m_ReadRanges.emplace_back(offset, values.size());
    if(m_Faults.cancel_on_read_ptr != nullptr)
    {
      m_Faults.cancel_on_read_ptr->store(true);
    }
    if(m_ReadRanges.size() == m_Faults.read_at)
    {
      Result<> result = MakeErrorResult(k_ReadFailure, "Injected smoothing read failure.");
      if(m_Faults.cancel_on_read_ptr != nullptr)
      {
        result.warnings().push_back({.code = k_ReadWarning, .message = "Injected smoothing read warning."});
      }
      return result;
    }
    Result<> result = DataStore<T>::copyIntoBuffer(offset, values);
    result.warnings().push_back({.code = k_ReadWarning, .message = "Injected smoothing read warning."});
    return result;
  }

  Result<> copyFromBuffer(usize offset, nonstd::span<const T> values) override
  {
    m_WriteRanges.emplace_back(offset, values.size());
    if(m_WriteRanges.size() == m_Faults.write_at)
    {
      return MakeErrorResult(k_WriteFailure, "Injected smoothing write failure.");
    }
    Result<> result = DataStore<T>::copyFromBuffer(offset, values);
    result.warnings().push_back({.code = k_WriteWarning, .message = "Injected smoothing write warning."});
    if(m_Faults.cancel_on_write_ptr != nullptr)
    {
      m_Faults.cancel_on_write_ptr->store(true);
    }
    return result;
  }

  const std::vector<std::pair<usize, usize>>& readRanges() const
  {
    return m_ReadRanges;
  }

  const std::vector<std::pair<usize, usize>>& writeRanges() const
  {
    return m_WriteRanges;
  }

private:
  mutable std::vector<std::pair<usize, usize>> m_ReadRanges;
  std::vector<std::pair<usize, usize>> m_WriteRanges;
  SmoothingTransferFaults m_Faults;
};

usize CountSmoothingWarning(const Result<>& result, int32 code);
} // namespace nx::core::gaussian_test
