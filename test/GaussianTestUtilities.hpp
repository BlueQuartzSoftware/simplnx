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

  std::atomic_bool* CancelOnTransferPtr = nullptr;
  mutable usize read_calls = 0;
  usize write_calls = 0;
  usize FailReadAt = 0;
  usize FailWriteAt = 0;
  bool EmitWarnings = false;
  bool fail_read = false;
  bool fail_write = false;
  usize* observed_write_calls = nullptr;
  bool short_read = false;

private:
  uint64 m_RecordSize = 0;
  uint64 m_RecordCount = 0;
  uint64 m_MaxRecordsPerBatch = 0;
  std::vector<std::byte> m_Bytes;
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

  usize FailReadAt = 0;
  usize FailWriteAt = 0;
  std::atomic_bool* contribution_cancel = nullptr;
  mutable usize contribution_writes = 0;
  bool fail_contribution = false;

private:
  mutable usize m_CreatedStores = 0;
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
  usize ReadAt = 0;
  usize WriteAt = 0;
  std::atomic_bool* CancelOnWritePtr = nullptr;
  std::atomic_bool* CancelOnReadPtr = nullptr;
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
    ReadRanges.emplace_back(offset, values.size());
    if(m_Faults.CancelOnReadPtr != nullptr)
    {
      m_Faults.CancelOnReadPtr->store(true);
    }
    if(ReadRanges.size() == m_Faults.ReadAt)
    {
      Result<> result = MakeErrorResult(k_ReadFailure, "Injected smoothing read failure.");
      if(m_Faults.CancelOnReadPtr != nullptr)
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
    WriteRanges.emplace_back(offset, values.size());
    if(WriteRanges.size() == m_Faults.WriteAt)
    {
      return MakeErrorResult(k_WriteFailure, "Injected smoothing write failure.");
    }
    Result<> result = DataStore<T>::copyFromBuffer(offset, values);
    result.warnings().push_back({.code = k_WriteWarning, .message = "Injected smoothing write warning."});
    if(m_Faults.CancelOnWritePtr != nullptr)
    {
      m_Faults.CancelOnWritePtr->store(true);
    }
    return result;
  }

  mutable std::vector<std::pair<usize, usize>> ReadRanges;
  std::vector<std::pair<usize, usize>> WriteRanges;

private:
  SmoothingTransferFaults m_Faults;
};

usize CountSmoothingWarning(const Result<>& result, int32 code);
} // namespace nx::core::gaussian_test
