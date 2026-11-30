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
  read_calls++;
  if(shouldCancel)
  {
    return MakeErrorResult<uint64>(-1, "Scratch read cancelled.");
  }
  if(CancelOnTransferPtr != nullptr)
  {
    CancelOnTransferPtr->store(true);
  }
  if(fail_read || read_calls == FailReadAt)
  {
    auto result = MakeErrorResult<uint64>(k_ScratchProviderReadFailure, "Injected Gaussian scratch read failure");
    if(EmitWarnings)
    {
      result.warnings().push_back({.code = k_ScratchReadWarning, .message = fmt::format("read {}", recordOffset)});
    }
    return result;
  }
  const uint64 returnedRecords = short_read && requestedRecordCount > 0 ? requestedRecordCount - 1 : requestedRecordCount;
  std::memcpy(records.data(), m_Bytes.data() + static_cast<usize>(recordOffset * m_RecordSize), static_cast<usize>(returnedRecords * m_RecordSize));
  Result<uint64> result{{returnedRecords}};
  if(EmitWarnings)
  {
    result.warnings().push_back({.code = k_ScratchReadWarning, .message = fmt::format("read {}", recordOffset)});
  }
  return result;
}

Result<> TestTemporaryRecordStore::write(uint64 recordOffset, uint64 recordCount, nonstd::span<const std::byte> records, const std::atomic_bool& shouldCancel)
{
  write_calls++;
  if(observed_write_calls != nullptr)
  {
    ++(*observed_write_calls);
  }
  if(shouldCancel)
  {
    return MakeErrorResult(-1, "Scratch write cancelled.");
  }
  if(CancelOnTransferPtr != nullptr)
  {
    CancelOnTransferPtr->store(true);
  }
  if(fail_write || write_calls == FailWriteAt)
  {
    auto result = MakeErrorResult(k_ScratchProviderWriteFailure, "Injected Gaussian scratch write failure");
    if(EmitWarnings)
    {
      result.warnings().push_back({.code = k_ScratchWriteWarning, .message = fmt::format("write {}", recordOffset)});
    }
    return result;
  }
  std::memcpy(m_Bytes.data() + static_cast<usize>(recordOffset * m_RecordSize), records.data(), static_cast<usize>(recordCount * m_RecordSize));
  if(EmitWarnings)
  {
    return MakeWarningVoidResult(k_ScratchWriteWarning, fmt::format("write {}", recordOffset));
  }
  return {};
}

Result<std::unique_ptr<ITemporaryRecordStore>> GaussianTestRecordManager::createTemporaryRecordStore(const TemporaryRecordStoreConfig& config) const
{
  auto storePtr = std::make_unique<TestTemporaryRecordStore>(config.record_size, config.initial_record_count, config.max_records_per_batch);
  ++m_CreatedStores;
  storePtr->EmitWarnings = contribution_cancel == nullptr;
  storePtr->FailReadAt = FailReadAt;
  storePtr->FailWriteAt = FailWriteAt;
  // The 2D derivative opens checkpoints, work, and then its contribution store.
  if(contribution_cancel != nullptr && m_CreatedStores == 3)
  {
    storePtr->EmitWarnings = true;
    storePtr->CancelOnTransferPtr = contribution_cancel;
    storePtr->observed_write_calls = &contribution_writes;
    storePtr->FailWriteAt = fail_contribution ? 1 : 0;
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
