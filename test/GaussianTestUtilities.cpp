#include "GaussianTestUtilities.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <utility>

namespace nx::core::gaussian_test
{
namespace
{
constexpr int32 k_ScratchCreateWarning = -23696;
constexpr int32 k_ScratchProviderReadFailure = -7650;
constexpr int32 k_ScratchProviderWriteFailure = -7651;
} // namespace

TestTemporaryRecordStore::TestTemporaryRecordStore(uint64 recordSize, uint64 recordCount, uint64 maxRecordsPerBatch)
: m_RecordSize(recordSize)
, m_RecordCount(recordCount)
, m_MaxRecordsPerBatch(maxRecordsPerBatch)
, m_Bytes(static_cast<usize>(recordSize * recordCount))
{
}

Result<uint64> TestTemporaryRecordStore::read(uint64 recordOffset, uint64 requestedRecordCount, nonstd::span<std::byte> records, const std::atomic_bool& shouldCancel) const
{
  m_Counters.read_calls++;
  if(shouldCancel)
  {
    return MakeErrorResult<uint64>(-1, "Scratch read cancelled.");
  }
  if(m_Counters.cancel_on_transfer_ptr != nullptr)
  {
    m_Counters.cancel_on_transfer_ptr->store(true);
  }
  if(m_Counters.fail_read || m_Counters.read_calls == m_Counters.fail_read_at)
  {
    auto result = MakeErrorResult<uint64>(k_ScratchProviderReadFailure, "Injected Gaussian scratch read failure");
    if(m_Counters.emit_warnings)
    {
      result.warnings().push_back({.code = k_ScratchReadWarning, .message = fmt::format("read {}", recordOffset)});
    }
    return result;
  }
  const uint64 returnedRecords = m_Counters.short_read && requestedRecordCount > 0 ? requestedRecordCount - 1 : requestedRecordCount;
  std::memcpy(records.data(), m_Bytes.data() + static_cast<usize>(recordOffset * m_RecordSize), static_cast<usize>(returnedRecords * m_RecordSize));
  Result<uint64> result{{returnedRecords}};
  if(m_Counters.emit_warnings)
  {
    result.warnings().push_back({.code = k_ScratchReadWarning, .message = fmt::format("read {}", recordOffset)});
  }
  return result;
}

Result<> TestTemporaryRecordStore::write(uint64 recordOffset, uint64 recordCount, nonstd::span<const std::byte> records, const std::atomic_bool& shouldCancel)
{
  m_Counters.write_calls++;
  if(m_Counters.observed_write_calls != nullptr)
  {
    ++(*m_Counters.observed_write_calls);
  }
  if(shouldCancel)
  {
    return MakeErrorResult(-1, "Scratch write cancelled.");
  }
  if(m_Counters.cancel_on_transfer_ptr != nullptr)
  {
    m_Counters.cancel_on_transfer_ptr->store(true);
  }
  if(m_Counters.fail_write || m_Counters.write_calls == m_Counters.fail_write_at)
  {
    auto result = MakeErrorResult(k_ScratchProviderWriteFailure, "Injected Gaussian scratch write failure");
    if(m_Counters.emit_warnings)
    {
      result.warnings().push_back({.code = k_ScratchWriteWarning, .message = fmt::format("write {}", recordOffset)});
    }
    return result;
  }
  std::memcpy(m_Bytes.data() + static_cast<usize>(recordOffset * m_RecordSize), records.data(), static_cast<usize>(recordCount * m_RecordSize));
  if(m_Counters.emit_warnings)
  {
    return MakeWarningVoidResult(k_ScratchWriteWarning, fmt::format("write {}", recordOffset));
  }
  return {};
}

Result<std::unique_ptr<ITemporaryRecordStore>> GaussianTestRecordManager::createTemporaryRecordStore(const TemporaryRecordStoreConfig& config) const
{
  auto storePtr = std::make_unique<TestTemporaryRecordStore>(config.record_size, config.initial_record_count, config.max_records_per_batch);
  ++m_CreatedStores;
  storePtr->counters().emit_warnings = m_Counters.contribution_cancel == nullptr;
  storePtr->counters().fail_read_at = m_Counters.fail_read_at;
  storePtr->counters().fail_write_at = m_Counters.fail_write_at;
  // The 2D derivative opens checkpoints, work, and then its contribution store.
  if(m_Counters.contribution_cancel != nullptr && m_CreatedStores == 3)
  {
    storePtr->counters().emit_warnings = true;
    storePtr->counters().cancel_on_transfer_ptr = m_Counters.contribution_cancel;
    storePtr->counters().observed_write_calls = &m_Counters.contribution_writes;
    storePtr->counters().fail_write_at = m_Counters.fail_contribution ? 1 : 0;
  }
  Result<std::unique_ptr<ITemporaryRecordStore>> result{{std::move(storePtr)}};
  result.warnings().push_back({.code = k_ScratchCreateWarning, .message = "created Gaussian test records"});
  return result;
}

usize CountSmoothingWarning(const Result<>& result, int32 code)
{
  return static_cast<usize>(std::count_if(result.warnings().begin(), result.warnings().end(), [code](const auto& warning) { return warning.code == code; }));
}
} // namespace nx::core::gaussian_test
