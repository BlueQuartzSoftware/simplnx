#include "simplnx/Utilities/Parsing/HDF5/ParallelChunkCodec.hpp"
#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/Common/Types.hpp"
#include <H5Tpublic.h>
#include <H5public.h>
#include <cstddef>
#include <filesystem>
#include <vector>

#include "simplnx/Utilities/Parsing/HDF5/ChunkIndex.hpp"
#include "simplnx/Utilities/Parsing/HDF5/DeflateEligibility.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"
#include "simplnx/Utilities/Parsing/HDF5/ParallelChunkLoop.hpp"
#ifndef _WIN32
#include "simplnx/Utilities/Parsing/HDF5/H5IdHandle.hpp"
#include "simplnx/Utilities/PositionalFileIO.hpp"
#include <H5FDsec2.h>
#include <fcntl.h>
#endif

#include <H5Dpublic.h>
#include <H5Fpublic.h>
#include <H5Ppublic.h>
#include <H5Spublic.h>

#include <fmt/core.h>
#include <zlib.h>

#ifdef SIMPLNX_ENABLE_MULTICORE
#include <tbb/task_arena.h>
#include <tbb/task_group.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <exception>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace nx::core::hdf5
{
#if SIMPLNX_BUILD_TESTS
namespace
{
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables) Codec workers share the observer installed while they are quiescent.
CodecIoObserverForTesting CodecIoObserver;
} // namespace

namespace
{
// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables) Atomic totals and per-thread receipts track legacy payload accounting.
std::atomic<uint64> LegacyOutstanding{0};
std::atomic<uint64> LegacyTasks{0};
std::atomic<uint64> LegacyErrorAggregations{0};
std::atomic<uint64> LegacyIntegrityFailures{0};
std::atomic<uint64> LegacyUnobservedReturns{0};
thread_local testing_detail::LegacyPayloadRecordForTesting PendingLegacyPayload;
thread_local LegacyPayloadTicketForTesting* LegacyAdmissionTicket = nullptr;
thread_local uint64 LegacyThreadOutstanding = 0;
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

/**
 * @brief Discharges a recorded receipt without touching its former byte storage.
 * @param record Supplies the unique charged observation.
 * @param event Selects destruction or cache transfer.
 */
void ReleaseLegacyRecord(testing_detail::LegacyPayloadRecordForTesting& record, CodecIoEventForTesting event) noexcept
{
  if(record.charged)
  {
    ObserveCodecIoForTesting(*record.file, record.dataset, event, record.capacity, static_cast<uint64>(record.kind));
    LegacyOutstanding.fetch_sub(1, std::memory_order_relaxed);
    --LegacyThreadOutstanding;
    record = {};
  }
}

/**
 * @brief Invalidates the observation when one worker leaves a pending return.
 */
void SettleStrandedLegacyReceipt() noexcept
{
  if(PendingLegacyPayload.charged)
  {
    LegacyIntegrityFailures.fetch_add(1, std::memory_order_relaxed);
    ReleaseLegacyRecord(PendingLegacyPayload, CodecIoEventForTesting::LegacyReleased);
  }
}
} // namespace

CodecOwnershipStateForTesting GetCodecOwnershipStateForTesting() noexcept
{
  return {.outstanding_buffers = LegacyOutstanding.load(std::memory_order_relaxed),
          .active_tasks = LegacyTasks.load(std::memory_order_relaxed),
          .integrity_failures = LegacyIntegrityFailures.load(std::memory_order_relaxed),
          .unobserved_returns = LegacyUnobservedReturns.load(std::memory_order_relaxed),
          .error_aggregations = LegacyErrorAggregations.load(std::memory_order_relaxed)};
}

BoundedReadTaskScopeForTesting::BoundedReadTaskScopeForTesting() noexcept
: m_Active(CodecIoObserver.callback != nullptr || CodecIoObserver.bounded_fault != nullptr)
{
  if(m_Active)
  {
    LegacyTasks.fetch_add(1, std::memory_order_relaxed);
  }
}

BoundedReadTaskScopeForTesting::~BoundedReadTaskScopeForTesting() noexcept
{
  if(m_Active)
  {
    LegacyTasks.fetch_sub(1, std::memory_order_relaxed);
  }
}

bool InjectCodecFaultForTesting(const std::filesystem::path& file, std::string_view dataset, BoundedFaultPointForTesting point) noexcept
{
  return CodecIoObserver.bounded_fault != nullptr && CodecIoObserver.bounded_fault(CodecIoObserver.context, file, dataset, point);
}

LegacyPayloadTicketForTesting::~LegacyPayloadTicketForTesting() noexcept
{
  releaseDestroyed();
}

LegacyPayloadTicketForTesting::LegacyPayloadTicketForTesting(LegacyPayloadTicketForTesting&& other) noexcept
: m_Record(std::exchange(other.m_Record, {}))
{
}

void LegacyPayloadTicketForTesting::acquire(const std::filesystem::path& file, std::string_view dataset, const std::vector<std::byte>& bytes, LegacyPayloadKindForTesting kind) noexcept
{
  if(CodecIoObserver.callback == nullptr || bytes.capacity() == 0)
  {
    return;
  }
  if(m_Record.charged)
  {
    LegacyIntegrityFailures.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  m_Record = {.file = &file, .dataset = dataset, .data = bytes.data(), .capacity = bytes.capacity(), .kind = kind, .charged = true};
  LegacyOutstanding.fetch_add(1, std::memory_order_relaxed);
  ++LegacyThreadOutstanding;
  ObserveCodecIoForTesting(file, dataset, CodecIoEventForTesting::LegacyAcquired, bytes.capacity(), static_cast<uint64>(kind));
}

void LegacyPayloadTicketForTesting::consumeReturn(const std::vector<std::byte>& bytes, bool allowUnobserved) noexcept
{
  if(m_Record.charged)
  {
    LegacyIntegrityFailures.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  if(!PendingLegacyPayload.charged)
  {
    if(CodecIoObserver.callback != nullptr && !bytes.empty())
    {
      (allowUnobserved ? LegacyUnobservedReturns : LegacyIntegrityFailures).fetch_add(1, std::memory_order_relaxed);
    }
    return;
  }
  if(PendingLegacyPayload.data != bytes.data() || PendingLegacyPayload.capacity != bytes.capacity())
  {
    SettleStrandedLegacyReceipt();
    return;
  }
  m_Record = std::exchange(PendingLegacyPayload, {});
}

void LegacyPayloadTicketForTesting::replaceDestroyedFromReturn(const std::vector<std::byte>& bytes, bool allowUnobserved) noexcept
{
  auto old = std::exchange(m_Record, {});
  consumeReturn(bytes, allowUnobserved);
  ReleaseLegacyRecord(old, CodecIoEventForTesting::LegacyReleased);
}

void LegacyPayloadTicketForTesting::forwardReturn() noexcept
{
  if(!m_Record.charged)
  {
    return;
  }
  if(PendingLegacyPayload.charged)
  {
    LegacyIntegrityFailures.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  if(m_Record.kind != LegacyPayloadKindForTesting::Returned)
  {
    ObserveCodecIoForTesting(*m_Record.file, m_Record.dataset, CodecIoEventForTesting::LegacyToReturned, m_Record.capacity, static_cast<uint64>(m_Record.kind));
    m_Record.kind = LegacyPayloadKindForTesting::Returned;
  }
  PendingLegacyPayload = std::exchange(m_Record, {});
}

void LegacyPayloadTicketForTesting::releaseDestroyed() noexcept
{
  ReleaseLegacyRecord(m_Record, CodecIoEventForTesting::LegacyReleased);
}

void LegacyPayloadTicketForTesting::transferToCache() noexcept
{
  ReleaseLegacyRecord(m_Record, CodecIoEventForTesting::LegacyTransferred);
}

bool LegacyPayloadTicketForTesting::matches(const std::vector<std::byte>& bytes) const noexcept
{
  return m_Record.charged && !bytes.empty() && m_Record.data == bytes.data() && m_Record.capacity == bytes.capacity();
}

bool LegacyPayloadTicketForTesting::charged() const noexcept
{
  return m_Record.charged;
}

LegacyPayloadTaskScopeForTesting::LegacyPayloadTaskScopeForTesting() noexcept
: m_Active(CodecIoObserver.callback != nullptr)
, m_ThreadOutstandingAtEntry(LegacyThreadOutstanding)
, m_AdmissionAtEntry(LegacyAdmissionTicket)
{
  if(m_Active)
  {
    SettleStrandedLegacyReceipt();
    m_ThreadOutstandingAtEntry = LegacyThreadOutstanding;
    LegacyTasks.fetch_add(1, std::memory_order_relaxed);
  }
}

LegacyPayloadTaskScopeForTesting::~LegacyPayloadTaskScopeForTesting() noexcept
{
  if(m_Active)
  {
    SettleStrandedLegacyReceipt();
    if(LegacyThreadOutstanding != m_ThreadOutstandingAtEntry || LegacyAdmissionTicket != m_AdmissionAtEntry)
    {
      LegacyIntegrityFailures.fetch_add(1, std::memory_order_relaxed);
      LegacyAdmissionTicket = m_AdmissionAtEntry;
    }
    LegacyTasks.fetch_sub(1, std::memory_order_relaxed);
  }
}

void LegacyPayloadTaskScopeForTesting::observeExceptionAggregation() const noexcept
{
  if(m_Active)
  {
    LegacyErrorAggregations.fetch_add(1, std::memory_order_relaxed);
    if(LegacyThreadOutstanding != m_ThreadOutstandingAtEntry)
    {
      LegacyIntegrityFailures.fetch_add(1, std::memory_order_relaxed);
    }
  }
}

namespace
{
// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables) Per-thread context identifies the metadata operation observed by the test hook.
thread_local const std::filesystem::path* MetadataFile = nullptr;
thread_local std::string_view MetadataDataset;
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)
} // namespace

MetadataIdentityForTesting::MetadataIdentityForTesting(const std::filesystem::path& file, std::string_view dataset) noexcept
: m_PreviousFile(std::exchange(MetadataFile, &file))
, m_PreviousDataset(std::exchange(MetadataDataset, dataset))
{
}

MetadataIdentityForTesting::~MetadataIdentityForTesting() noexcept
{
  MetadataFile = m_PreviousFile;
  MetadataDataset = m_PreviousDataset;
}

void ObserveMetadataCallForTesting(CodecIoEventForTesting event) noexcept
{
  if(MetadataFile != nullptr)
  {
    ObserveCodecIoForTesting(*MetadataFile, MetadataDataset, event, 1, 0);
  }
}

LegacyPayloadAdmissionScopeForTesting::LegacyPayloadAdmissionScopeForTesting(LegacyPayloadTicketForTesting& ticket) noexcept
: m_Previous(std::exchange(LegacyAdmissionTicket, &ticket))
{
}

LegacyPayloadAdmissionScopeForTesting::~LegacyPayloadAdmissionScopeForTesting() noexcept
{
  LegacyAdmissionTicket = m_Previous;
}

LegacyPayloadTicketForTesting* MatchLegacyAdmissionForTesting(const std::vector<std::byte>& bytes) noexcept
{
  return LegacyAdmissionTicket != nullptr && LegacyAdmissionTicket->matches(bytes) ? LegacyAdmissionTicket : nullptr;
}

CodecIoObserverForTesting SetCodecIoObserverForTesting(CodecIoObserverForTesting observer) noexcept
{
  const CodecIoObserverForTesting previous = CodecIoObserver;
  if(LegacyOutstanding.load(std::memory_order_relaxed) != 0 || LegacyTasks.load(std::memory_order_relaxed) != 0)
  {
    LegacyIntegrityFailures.fetch_add(1, std::memory_order_relaxed);
    return previous;
  }
  CodecIoObserver = observer;
  return previous;
}

void ObserveCodecIoForTesting(const std::filesystem::path& filePath, std::string_view datasetPath, CodecIoEventForTesting event, uint64 inputBytes, uint64 outputBytes) noexcept
{
  if(CodecIoObserver.callback != nullptr)
  {
    CodecIoObserver.callback(CodecIoObserver.context, filePath, datasetPath, event, inputBytes, outputBytes);
  }
}
#endif

namespace
{
constexpr usize k_IncompressibilityProbeBytes = 4ULL * 1024;
constexpr usize k_IncompressibilityProbeSegments = 4;
constexpr usize k_MaxPreparedBatchBytes = 64ULL * 1024 * 1024;
constexpr usize k_MaxPreparedBatchChunks = 64;

/**
 * @brief Reads raw metadata for one chunk while the HDF5 API lock is held.
 * @param datasetId Open HDF5 dataset identifier.
 * @param offset Full-rank chunk-origin offset.
 * @return Allocation and raw-storage metadata for offset.
 * @pre support::ApiLock() is held by the caller.
 *
 * allocated is false when HDF5 has no stored chunk address or the query fails.
 */
ParallelChunkCodec::ChunkInfo PeekChunkInfoAtOffsetUnlocked(hid_t datasetId, const hsize_t* offset)
{
  ParallelChunkCodec::ChunkInfo info;
  haddr_t address = HADDR_UNDEF;
  hsize_t storedSize = 0;
  const herr_t status = H5Dget_chunk_info_by_coord(datasetId, offset, &info.filter_mask, &address, &storedSize);
  info.allocated = (status >= 0 && address != HADDR_UNDEF && storedSize != 0);
  info.stored_address = static_cast<uint64>(address);
  info.stored_size = static_cast<uint64>(storedSize);
  return info;
}

/**
 * @brief Builds one full-rank chunk-origin offset and reads its metadata.
 * @param datasetId Open HDF5 dataset identifier.
 * @param bounds Tuple-space chunk extent.
 * @param componentRank Number of trailing component dimensions.
 * @return Allocation and raw-storage metadata for bounds.
 * @pre support::ApiLock() is held by the caller.
 */
ParallelChunkCodec::ChunkInfo PeekChunkInfoUnlocked(hid_t datasetId, const Extent& bounds, usize componentRank)
{
  const usize tupleDims = bounds.min.size();
  const usize fullRank = tupleDims + componentRank;
  std::vector<hsize_t> offset(fullRank, 0);
  for(usize d = 0; d < tupleDims; ++d)
  {
    offset[d] = static_cast<hsize_t>(bounds.min[d]);
  }

  return PeekChunkInfoAtOffsetUnlocked(datasetId, offset.data());
}

/**
 * @brief Reads one chunk's metadata under support::ApiLock().
 * @param datasetId Open HDF5 dataset identifier.
 * @param bounds Tuple-space chunk extent.
 * @param componentRank Number of trailing component dimensions.
 * @return Allocation and raw-storage metadata for bounds.
 */
ParallelChunkCodec::ChunkInfo PeekChunkInfo(hid_t datasetId, const Extent& bounds, usize componentRank)
{
  const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  return PeekChunkInfoUnlocked(datasetId, bounds, componentRank);
}

usize Product(const std::vector<uint64>& shape)
{
  return std::accumulate(shape.begin(), shape.end(), usize{1}, std::multiplies<>());
}

/**
 * @brief Records the first worker failure.
 * @param firstErrorOut Optional shared diagnostic destination.
 * @param errorMutex Mutex that guards firstErrorOut.
 * @param message Failure diagnostic to record.
 *
 * Concurrent workers retain only the first message. A null destination ignores
 * diagnostics.
 */
void RecordFirstError(std::string* firstErrorOut, std::mutex& errorMutex, std::string message)
{
  if(firstErrorOut == nullptr)
  {
    return;
  }
  std::lock_guard<std::mutex> lock(errorMutex);
  if(firstErrorOut->empty())
  {
    *firstErrorOut = std::move(message);
  }
}

/**
 * @brief Tests a distributed sample for likely incompressibility.
 * @param nominalBytes Full padded chunk bytes.
 * @param deflateLevel Dataset deflate level.
 * @return True when the sampled deflate result does not shrink.
 *
 * The probe avoids full-chunk compression for clearly incompressible data.
 */
bool IsLikelyIncompressible(nonstd::span<const std::byte> nominalBytes, int32 deflateLevel)
{
  if(nominalBytes.size() <= k_IncompressibilityProbeBytes)
  {
    return false;
  }

  constexpr usize k_SegmentBytes = k_IncompressibilityProbeBytes / k_IncompressibilityProbeSegments;
  std::array<std::byte, k_IncompressibilityProbeBytes> sample{};
  const usize maxSourceOffset = nominalBytes.size() - k_SegmentBytes;
  const usize sourceStride = maxSourceOffset / (k_IncompressibilityProbeSegments - 1);
  for(usize segment = 0; segment < k_IncompressibilityProbeSegments; ++segment)
  {
    const usize sourceOffset = segment + 1 == k_IncompressibilityProbeSegments ? maxSourceOffset : segment * sourceStride;
    std::memcpy(sample.data() + segment * k_SegmentBytes, nominalBytes.data() + sourceOffset, k_SegmentBytes);
  }

  const uLong sourceLength = static_cast<uLong>(sample.size());
  uLongf compressedLength = compressBound(sourceLength);
  std::vector<std::byte> compressed(static_cast<usize>(compressedLength));
  const int result = compress2(reinterpret_cast<Bytef*>(compressed.data()), &compressedLength, reinterpret_cast<const Bytef*>(sample.data()), sourceLength, deflateLevel);
  return result == Z_OK && compressedLength >= sourceLength;
}
} // namespace

ParallelChunkCodec::ParallelChunkCodec(std::filesystem::path filePath, std::string datasetPath, std::vector<uint64> tupleShape, std::vector<uint64> chunkShape, std::vector<uint64> componentShape,
                                       usize elementSize, hid_t datasetId, hid_t memoryTypeId)
: m_FilePath(std::move(filePath))
, m_DatasetPath(std::move(datasetPath))
, m_TupleShape(std::move(tupleShape))
, m_ChunkShape(std::move(chunkShape))
, m_ComponentShape(std::move(componentShape))
, m_ElementSize(elementSize)
, m_DatasetId(datasetId)
, m_NumComponents(Product(m_ComponentShape))
, m_NominalChunkElements(Product(m_ChunkShape) * m_NumComponents)
, m_NumChunks(GetNumberOfChunks(m_TupleShape, m_ChunkShape))
{
#if SIMPLNX_BUILD_TESTS
  const MetadataIdentityForTesting metadataIdentity(m_FilePath, m_DatasetPath);
#endif
  // Probe once for single-deflate eligibility and capture the write deflate level.
  // NOLINTNEXTLINE(cppcoreguidelines-prefer-member-initializer) The probe calls HDF5 and writes m_DeflateLevel, so it runs in the body after the members are set.
  m_Eligible = ProbeSingleDeflateEligibility(m_DatasetId, m_ElementSize, memoryTypeId, &m_DeflateLevel);
  // This independent tag does not change ordinary eligibility or decoder policy.
  {
    const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    const std::array<hid_t, 10> nativeTypes = {H5T_NATIVE_INT8,   H5T_NATIVE_UINT8, H5T_NATIVE_INT16,  H5T_NATIVE_UINT16, H5T_NATIVE_INT32,
                                               H5T_NATIVE_UINT32, H5T_NATIVE_INT64, H5T_NATIVE_UINT64, H5T_NATIVE_FLOAT,  H5T_NATIVE_DOUBLE};
    for(const hid_t nativeType : nativeTypes)
    {
      const htri_t equal = H5Tequal(memoryTypeId, nativeType);
      if(equal < 0)
      {
        m_BoundedTypeQueryFailed = true;
        break;
      }
      if(equal > 0)
      {
        m_BoundedNativeType = nativeType;
        break;
      }
    }
  }
}

ParallelChunkCodec::~ParallelChunkCodec()
{
#ifndef _WIN32
  if(detail::IsValidFileHandle(m_ReadFileHandle))
  {
    detail::CloseFileHandle(m_ReadFileHandle);
  }
#endif
}

#ifndef _WIN32
Result<detail::FileHandleType> ParallelChunkCodec::duplicateDatasetDescriptor() const
{
  // The chunk offsets belong to the dataset's file, even when the link or its parent lives elsewhere.
  const std::lock_guard lock(support::ApiLock());
  FileIdHandle file{H5Iget_file_id(m_DatasetId)};
  if(!file.isValid())
  {
    return {detail::InvalidFileHandle()};
  }
  PropertyListIdHandle access{H5Fget_access_plist(file.get())};
  auto descriptor = detail::InvalidFileHandle();
  void* handlePtr = nullptr;
  if(access.isValid() && H5Pget_driver(access.get()) == H5FD_SEC2 && H5Fget_vfd_handle(file.get(), H5P_DEFAULT, &handlePtr) >= 0 && handlePtr != nullptr)
  {
    // pread leaves HDF5's shared file position unchanged. Never close the borrowed descriptor.
    descriptor = ::fcntl(*static_cast<int*>(handlePtr), F_DUPFD_CLOEXEC, 0);
  }
  const auto accessStatus = access.close();
  const auto fileStatus = file.close();
  if(accessStatus < 0 || fileStatus < 0)
  {
    if(detail::IsValidFileHandle(descriptor))
    {
      detail::CloseFileHandle(descriptor);
    }
    return MakeErrorResult<detail::FileHandleType>(bounded_read::MetadataFailure, "Chunk descriptor metadata cleanup failed.");
  }
  return {descriptor};
}

detail::FileHandleType ParallelChunkCodec::getPositionalReadHandle() const
{
  std::call_once(m_ReadHandleOpenOnce, [this]() {
    const auto descriptor = duplicateDatasetDescriptor();
    if(descriptor.invalid())
    {
      throw std::runtime_error(descriptor.errors().front().message);
    }
    m_ReadFileHandle = descriptor.value();
  });
  return m_ReadFileHandle;
}
#endif

bool ParallelChunkCodec::isEligible() const
{
  return m_Eligible;
}

std::vector<std::byte> ParallelChunkCodec::inflateChunk(uint64 flatChunkIndex) const
{
  const Extent bounds = GetChunkBounds(flatChunkIndex, m_TupleShape, m_ChunkShape);

  // Reuse one metadata snapshot so this read performs one HDF5 chunk query.
  const ChunkInfo info = PeekChunkInfo(m_DatasetId, bounds, m_ComponentShape.size());
#if SIMPLNX_BUILD_TESTS
  ObserveCodecIoForTesting(m_FilePath, m_DatasetPath, CodecIoEventForTesting::ChunkRecordQuery, 1, 0);
#endif
  if(!info.allocated)
  {
    // A sparse chunk has no raw bytes. Best-effort prewarm can skip this distinct error.
    throw UnallocatedChunkError(fmt::format("ParallelChunkCodec: chunk {} not allocated (sparse / fill-value region) in '{}:{}'", flatChunkIndex, m_FilePath.string(), m_DatasetPath));
  }
  return inflateChunk(flatChunkIndex, info);
}

std::vector<ParallelChunkCodec::ChunkInfo> ParallelChunkCodec::getChunkInfos(nonstd::span<const uint64> flatChunkIndices) const
{
  std::vector<ChunkInfo> chunkInfos;
  chunkInfos.reserve(flatChunkIndices.size());
  const std::vector<uint64> chunksPerDimension = GetChunksPerDimension(m_TupleShape, m_ChunkShape);
  std::vector<hsize_t> offset(m_TupleShape.size() + m_ComponentShape.size(), 0);
  const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  for(uint64 flatChunkIndex : flatChunkIndices)
  {
    uint64 remaining = flatChunkIndex;
    for(usize reverseDimension = m_TupleShape.size(); reverseDimension > 0; --reverseDimension)
    {
      const usize dimension = reverseDimension - 1;
      const uint64 chunkCoordinate = remaining % chunksPerDimension[dimension];
      remaining /= chunksPerDimension[dimension];
      offset[dimension] = static_cast<hsize_t>(chunkCoordinate * m_ChunkShape[dimension]);
    }
    chunkInfos.push_back(PeekChunkInfoAtOffsetUnlocked(m_DatasetId, offset.data()));
#if SIMPLNX_BUILD_TESTS
    ObserveCodecIoForTesting(m_FilePath, m_DatasetPath, CodecIoEventForTesting::ChunkRecordQuery, 1, 0);
#endif
  }
  return chunkInfos;
}

std::vector<std::byte> ParallelChunkCodec::inflateChunk(uint64 flatChunkIndex, const ChunkInfo& chunkInfo) const
{
  if(!chunkInfo.allocated)
  {
    throw UnallocatedChunkError(fmt::format("ParallelChunkCodec: chunk {} not allocated (sparse / fill-value region) in '{}:{}'", flatChunkIndex, m_FilePath.string(), m_DatasetPath));
  }
  const Extent bounds = GetChunkBounds(flatChunkIndex, m_TupleShape, m_ChunkShape);
  return inflateChunkFromInfo(flatChunkIndex, bounds, chunkInfo.stored_address, chunkInfo.stored_size, chunkInfo.filter_mask);
}

std::vector<std::byte> ParallelChunkCodec::inflateChunkFromInfo(uint64 flatChunkIndex, const Extent& bounds, uint64 storedAddress, uint64 storedSize, uint32 filterMask) const
{
  const usize tupleDims = m_TupleShape.size();

#if SIMPLNX_BUILD_TESTS
  usize observedRawCapacity = 0;
  bool rawWasObserved = false;
  // Declare the guard first so release is observed after the vector is destroyed.
  auto rawObservation = MakeScopeGuard([this, &observedRawCapacity, &rawWasObserved]() noexcept {
    if(rawWasObserved)
    {
      ObserveCodecIoForTesting(m_FilePath, m_DatasetPath, CodecIoEventForTesting::RawReleased, observedRawCapacity, 0);
    }
  });
#endif
  std::vector<std::byte> stored(static_cast<usize>(storedSize));
#if SIMPLNX_BUILD_TESTS
  observedRawCapacity = stored.capacity();
  rawWasObserved = true;
  ObserveCodecIoForTesting(m_FilePath, m_DatasetPath, CodecIoEventForTesting::RawAcquired, observedRawCapacity, 0);
#endif
#ifndef _WIN32
  if(const auto rawHandle = getPositionalReadHandle(); detail::IsValidFileHandle(rawHandle))
  {
    // POSIX workers reuse one positional descriptor. Recovery flushes only after
    // a short read from a recently extended file.
    auto readStoredBytes = [&]() -> std::ptrdiff_t {
#if SIMPLNX_BUILD_TESTS
      ObserveCodecIoForTesting(m_FilePath, m_DatasetPath, CodecIoEventForTesting::StoredReadAttempt, storedSize, 0);
#endif
      const auto result = nx::core::detail::PositionalRead(rawHandle, stored.data(), static_cast<std::size_t>(storedSize), static_cast<uint64_t>(storedAddress));
#if SIMPLNX_BUILD_TESTS
      if(result == static_cast<std::ptrdiff_t>(storedSize))
      {
        ObserveCodecIoForTesting(m_FilePath, m_DatasetPath, CodecIoEventForTesting::StoredRead, storedSize, 0);
      }
      else if(result >= 0)
      {
        ObserveCodecIoForTesting(m_FilePath, m_DatasetPath, CodecIoEventForTesting::StoredReadShort, static_cast<uint64>(result), storedSize);
      }
      else
      {
        ObserveCodecIoForTesting(m_FilePath, m_DatasetPath, CodecIoEventForTesting::StoredReadFailed, storedSize, 0);
      }
#endif
      return result;
    };

    std::ptrdiff_t got = readStoredBytes();
    if(got != static_cast<std::ptrdiff_t>(storedSize))
    {
      // Keep normal reads lock and flush free. A second read under this mutex can
      // observe another worker's recovery before H5Fflush().
      std::lock_guard<std::mutex> recoveryLock(m_PositionalReadRecoveryMutex);
      got = readStoredBytes();
      if(got != static_cast<std::ptrdiff_t>(storedSize))
      {
        {
          const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
          if(H5Fflush(m_DatasetId, H5F_SCOPE_LOCAL) < 0)
          {
            throw std::runtime_error(
                fmt::format("ParallelChunkCodec: H5Fflush failed while recovering a short positional read on chunk {} of '{}:{}'", flatChunkIndex, m_FilePath.string(), m_DatasetPath));
          }
        }
        got = readStoredBytes();
      }
    }
    if(got != static_cast<std::ptrdiff_t>(storedSize))
    {
      throw std::runtime_error(fmt::format("ParallelChunkCodec: short positional read on chunk {} of '{}' ({} of {} bytes)", flatChunkIndex, m_FilePath.string(), got, storedSize));
    }
  }
  else
#else
  static_cast<void>(storedAddress);
#endif
  {
    // Decode using the metadata snapshot because a driver can report a stale mask on read.
    const usize fullRank = tupleDims + m_ComponentShape.size();
    std::vector<hsize_t> offset(fullRank, 0);
    for(usize dimension = 0; dimension < tupleDims; ++dimension)
    {
      offset[dimension] = static_cast<hsize_t>(bounds.min[dimension]);
    }
    uint32 ignoredReadFilterMask = 0;
    {
      const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
#if SIMPLNX_BUILD_TESTS
      ObserveCodecIoForTesting(m_FilePath, m_DatasetPath, CodecIoEventForTesting::StoredReadAttempt, storedSize, 0);
#endif
      if(H5Dread_chunk(m_DatasetId, H5P_DEFAULT, offset.data(), &ignoredReadFilterMask, stored.data()) < 0)
      {
#if SIMPLNX_BUILD_TESTS
        ObserveCodecIoForTesting(m_FilePath, m_DatasetPath, CodecIoEventForTesting::StoredReadFailed, storedSize, 0);
#endif
        throw std::runtime_error(fmt::format("ParallelChunkCodec: H5Dread_chunk failed on chunk {} of '{}:{}'", flatChunkIndex, m_FilePath.string(), m_DatasetPath));
      }
#if SIMPLNX_BUILD_TESTS
      ObserveCodecIoForTesting(m_FilePath, m_DatasetPath, CodecIoEventForTesting::StoredRead, storedSize, 0);
#endif
    }
  }

  // Inflate or copy into the full padded chunk buffer.
  const usize nominalBytes = m_NominalChunkElements * m_ElementSize;
#if SIMPLNX_BUILD_TESTS
  LegacyPayloadTicketForTesting nominalObservation;
#endif
  std::vector<std::byte> nominal(nominalBytes);
#if SIMPLNX_BUILD_TESTS
  nominalObservation.acquire(m_FilePath, m_DatasetPath, nominal, LegacyPayloadKindForTesting::Nominal);
#endif

  // Bit zero marks skipped deflate. Such a chunk stores raw nominal bytes.
  const bool deflateSkipped = (filterMask & 0x1u) != 0u;
  if(deflateSkipped)
  {
    if(static_cast<usize>(storedSize) != nominalBytes)
    {
      throw std::runtime_error(fmt::format("ParallelChunkCodec: uncompressed chunk {} size {} != nominal {} in '{}'", flatChunkIndex, storedSize, nominalBytes, m_FilePath.string()));
    }
    std::memcpy(nominal.data(), stored.data(), nominalBytes);
#if SIMPLNX_BUILD_TESTS
    ObserveCodecIoForTesting(m_FilePath, m_DatasetPath, CodecIoEventForTesting::SkippedDeflate, storedSize, nominalBytes);
#endif
  }
  else
  {
    // LLP64 zlib lengths can be 32-bit. Reject nominal chunks that would truncate.
    if(nominalBytes > static_cast<usize>(std::numeric_limits<uLongf>::max()))
    {
      throw std::runtime_error(
          fmt::format("ParallelChunkCodec: nominal chunk {} size {} exceeds zlib's {}-byte limit in '{}'", flatChunkIndex, nominalBytes, std::numeric_limits<uLongf>::max(), m_FilePath.string()));
    }
    uLongf destLen = static_cast<uLongf>(nominalBytes);
#if SIMPLNX_BUILD_TESTS
    ObserveCodecIoForTesting(m_FilePath, m_DatasetPath, CodecIoEventForTesting::InflateAttempt, storedSize, nominalBytes);
#endif
    const int zret = uncompress(reinterpret_cast<Bytef*>(nominal.data()), &destLen, reinterpret_cast<const Bytef*>(stored.data()), static_cast<uLong>(storedSize));
    if(zret != Z_OK || destLen != static_cast<uLongf>(nominalBytes))
    {
#if SIMPLNX_BUILD_TESTS
      ObserveCodecIoForTesting(m_FilePath, m_DatasetPath, CodecIoEventForTesting::InflateFailed, storedSize, nominalBytes);
#endif
      throw std::runtime_error(
          fmt::format("ParallelChunkCodec: zlib uncompress failed (ret={}, got {} of {} bytes) on chunk {} of '{}'", zret, destLen, nominalBytes, flatChunkIndex, m_FilePath.string()));
    }
#if SIMPLNX_BUILD_TESTS
    ObserveCodecIoForTesting(m_FilePath, m_DatasetPath, CodecIoEventForTesting::Inflated, storedSize, static_cast<uint64>(destLen));
#endif
  }
  // Interior chunks already match the clamped layout. Edge chunks extract the
  // in-bounds region for serial H5Dread parity.
  bool isInterior = true;
  std::vector<uint64> clampedTupleDims(tupleDims);
  for(usize d = 0; d < tupleDims; ++d)
  {
    clampedTupleDims[d] = bounds.max[d] - bounds.min[d] + 1;
    if(clampedTupleDims[d] != m_ChunkShape[d])
    {
      isInterior = false;
    }
  }
  if(isInterior)
  {
#if SIMPLNX_BUILD_TESTS
    nominalObservation.forwardReturn();
#endif
    return nominal;
  }

  const usize clampedTuples = Product(clampedTupleDims);
  const usize compBytes = m_NumComponents * m_ElementSize;
#if SIMPLNX_BUILD_TESTS
  LegacyPayloadTicketForTesting clampedObservation;
#endif
  std::vector<std::byte> clamped(clampedTuples * compBytes);
#if SIMPLNX_BUILD_TESTS
  clampedObservation.acquire(m_FilePath, m_DatasetPath, clamped, LegacyPayloadKindForTesting::Edge);
#endif
  for(usize flatClamped = 0; flatClamped < clampedTuples; ++flatClamped)
  {
    const std::vector<uint64> nd = FlatToNd(static_cast<uint64>(flatClamped), clampedTupleDims);
    const usize nominalTupleFlat = static_cast<usize>(NdToFlat(nd, m_ChunkShape));
    std::memcpy(clamped.data() + flatClamped * compBytes, nominal.data() + nominalTupleFlat * compBytes, compBytes);
  }
#if SIMPLNX_BUILD_TESTS
  clampedObservation.forwardReturn();
#endif
  return clamped;
}

void ParallelChunkCodec::inflateChunksIntoSpan(nonstd::span<std::byte> out, nonstd::span<const uint64> flatChunkIndices) const
{
  const usize chunkCount = flatChunkIndices.size();
  if(chunkCount == 0)
  {
    return;
  }

  const usize tupleDims = m_TupleShape.size();
  const usize compBytes = m_NumComponents * m_ElementSize;

  // Validate once before workers scatter without per-write bounds checks.
  const usize requiredBytes = Product(m_TupleShape) * compBytes;
  if(out.size() < requiredBytes)
  {
    throw std::runtime_error(fmt::format("ParallelChunkCodec: output span too small for '{}:{}' ({} < {} bytes)", m_FilePath.string(), m_DatasetPath, out.size(), requiredBytes));
  }

  // Scatter clamped bytes into their natural full-dataset offsets. Merge contiguous
  // rows so full-slab chunks use bulk memcpy instead of per-tuple copies.
  auto scatter = [&](const Extent& bounds, const std::vector<std::byte>& clamped) {
    std::vector<uint64> clampedTupleDims(tupleDims);
    for(usize d = 0; d < tupleDims; ++d)
    {
      clampedTupleDims[d] = bounds.max[d] - bounds.min[d] + 1;
    }

    // Merge outer dimensions only when the next inner dimension spans the full
    // dataset. A partial inner dimension leaves an output gap.
    usize runTuples = clampedTupleDims[tupleDims - 1];
    usize firstRunDim = tupleDims - 1;
    for(usize d = tupleDims - 1; d-- > 0;)
    {
      if(clampedTupleDims[d + 1] != m_TupleShape[d + 1])
      {
        break;
      }
      runTuples *= clampedTupleDims[d];
      firstRunDim = d;
    }

    const usize runBytes = runTuples * compBytes;
    usize numRuns = 1;
    for(usize d = 0; d < firstRunDim; ++d)
    {
      numRuns *= clampedTupleDims[d];
    }

    std::vector<uint64> globalCoords(tupleDims);
    for(usize d = 0; d < tupleDims; ++d)
    {
      globalCoords[d] = bounds.min[d];
    }
    for(usize runIdx = 0; runIdx < numRuns; ++runIdx)
    {
      const usize globalFlat = static_cast<usize>(NdToFlat(globalCoords, m_TupleShape));
      std::memcpy(out.data() + globalFlat * compBytes, clamped.data() + runIdx * runBytes, runBytes);

      // Advance the outer coordinates in row-major order, last dimension fastest.
      for(usize d = firstRunDim; d > 0; --d)
      {
        const usize i = d - 1;
        const uint64 localCoord = globalCoords[i] - bounds.min[i] + 1;
        if(localCoord < clampedTupleDims[i])
        {
          globalCoords[i] = bounds.min[i] + localCoord;
          break;
        }
        globalCoords[i] = bounds.min[i];
      }
    }
  };

  // Chunks without raw metadata need a fill-aware serial read. Throwing
  // UnallocatedChunkError would skip the sink and leave the output region unwritten.
  auto serialFillRead = [&](uint64 flatChunkIndex, const Extent& bounds) -> std::vector<std::byte> {
    std::vector<uint64> clampedTupleDims(tupleDims);
    for(usize d = 0; d < tupleDims; ++d)
    {
      clampedTupleDims[d] = bounds.max[d] - bounds.min[d] + 1;
    }
    const usize clampedTuples = Product(clampedTupleDims);
    std::vector<std::byte> clamped(clampedTuples * compBytes);

    const usize fullRank = tupleDims + m_ComponentShape.size();
    std::vector<hsize_t> fileStart(fullRank, 0);
    std::vector<hsize_t> count(fullRank, 0);
    std::vector<hsize_t> memDims(fullRank, 0);
    for(usize d = 0; d < tupleDims; ++d)
    {
      fileStart[d] = static_cast<hsize_t>(bounds.min[d]);
      count[d] = static_cast<hsize_t>(clampedTupleDims[d]);
      memDims[d] = static_cast<hsize_t>(clampedTupleDims[d]);
    }
    for(usize d = 0; d < m_ComponentShape.size(); ++d)
    {
      fileStart[tupleDims + d] = 0;
      count[tupleDims + d] = static_cast<hsize_t>(m_ComponentShape[d]);
      memDims[tupleDims + d] = static_cast<hsize_t>(m_ComponentShape[d]);
    }

    {
#if SIMPLNX_BUILD_TESTS
      const MetadataIdentityForTesting metadataIdentity(m_FilePath, m_DatasetPath);
#endif
      const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
      const DataspaceIdHandle fileSpace{SIMPLNX_OBSERVE_METADATA_CALL(MetadataSpaceCall, H5Dget_space(m_DatasetId))};
      const DataspaceIdHandle memSpace{SIMPLNX_OBSERVE_METADATA_CALL(MetadataSpaceCall, H5Screate_simple(static_cast<int>(fullRank), memDims.data(), nullptr))};
      const DatatypeIdHandle dtype{SIMPLNX_OBSERVE_METADATA_CALL(MetadataTypeCall, H5Dget_type(m_DatasetId))};
      const herr_t selStatus = (!fileSpace.isValid()) ?
                                   static_cast<herr_t>(-1) :
                                   SIMPLNX_OBSERVE_METADATA_CALL(MetadataSpaceCall, H5Sselect_hyperslab(fileSpace.get(), H5S_SELECT_SET, fileStart.data(), nullptr, count.data(), nullptr));
      const herr_t readStatus =
          (!fileSpace.isValid() || !memSpace.isValid() || !dtype.isValid() || selStatus < 0) ?
              static_cast<herr_t>(-1) :
              SIMPLNX_OBSERVE_TYPED_READ(m_FilePath, m_DatasetPath, clamped.size(), H5Dread(m_DatasetId, dtype.get(), memSpace.get(), fileSpace.get(), H5P_DEFAULT, clamped.data()));
      // Report the first failed HDF5 call for a useful fallback-read diagnostic.
      const char* failedCallPtr = nullptr;
      if(!fileSpace.isValid())
      {
        failedCallPtr = "H5Dget_space";
      }
      else if(!memSpace.isValid())
      {
        failedCallPtr = "H5Screate_simple";
      }
      else if(!dtype.isValid())
      {
        failedCallPtr = "H5Dget_type";
      }
      else if(selStatus < 0)
      {
        failedCallPtr = "H5Sselect_hyperslab";
      }
      else if(readStatus < 0)
      {
        failedCallPtr = "H5Dread";
      }
      if(failedCallPtr != nullptr)
      {
        throw std::runtime_error(fmt::format("ParallelChunkCodec: serial fill-value read failed at {} on chunk {} of '{}:{}'", failedCallPtr, flatChunkIndex, m_FilePath.string(), m_DatasetPath));
      }
    }
    return clamped;
  };

  // One metadata probe selects raw inflation or the fill-aware H5Dread fallback.
  // A false allocation state can represent sparse data or a metadata-query failure.
  auto loader = [&](uint64 idx) -> std::vector<std::byte> {
    const Extent bounds = GetChunkBounds(idx, m_TupleShape, m_ChunkShape);
    const ChunkInfo info = PeekChunkInfo(m_DatasetId, bounds, m_ComponentShape.size());
#if SIMPLNX_BUILD_TESTS
    ObserveCodecIoForTesting(m_FilePath, m_DatasetPath, CodecIoEventForTesting::ChunkRecordQuery, 1, 0);
#endif
    if(info.allocated)
    {
      return inflateChunkFromInfo(idx, bounds, info.stored_address, info.stored_size, info.filter_mask);
    }
    return serialFillRead(idx, bounds);
  };

  // Distinct chunk indices give tasks disjoint scatter regions without an output lock.
  auto sink = [&](usize localIndex, const std::vector<std::byte>& bytes) {
    const Extent bounds = GetChunkBounds(flatChunkIndices[localIndex], m_TupleShape, m_ChunkShape);
    scatter(bounds, bytes);
  };

  // The shared engine records the first worker failure and rethrows after tasks finish.
  ParallelLoadChunks<std::vector<std::byte>>(flatChunkIndices, loader, sink);
}

std::vector<std::byte> ParallelChunkCodec::gatherChunkBytes(uint64 flatChunkIndex, nonstd::span<const std::byte> source, uint64 sourceStartTuple) const
{
  const usize tupleDims = m_TupleShape.size();
  const Extent bounds = GetChunkBounds(flatChunkIndex, m_TupleShape, m_ChunkShape);

  std::vector<uint64> clampedTupleDims(tupleDims);
  for(usize d = 0; d < tupleDims; ++d)
  {
    clampedTupleDims[d] = bounds.max[d] - bounds.min[d] + 1;
  }

  // Zero initialization provides edge-chunk padding for serial-read parity.
  const usize compBytes = m_NumComponents * m_ElementSize;
  std::vector<std::byte> nominal(m_NominalChunkElements * m_ElementSize);

  // Merge rows contiguous in both layouts. A partial inner dimension prevents
  // an outer merge and would otherwise degrade to per-tuple copies.
  usize runTuples = clampedTupleDims[tupleDims - 1];
  usize firstRunDim = tupleDims - 1;
  for(usize d = tupleDims - 1; d-- > 0;)
  {
    if(clampedTupleDims[d + 1] != m_TupleShape[d + 1] || clampedTupleDims[d + 1] != m_ChunkShape[d + 1])
    {
      break;
    }
    runTuples *= clampedTupleDims[d];
    firstRunDim = d;
  }

  const usize runBytes = runTuples * compBytes;
  uint64 numRuns = 1;
  for(usize d = 0; d < firstRunDim; ++d)
  {
    numRuns *= clampedTupleDims[d];
  }

  std::vector<uint64> localNd(tupleDims, 0);
  std::vector<uint64> globalNd(tupleDims, 0);
  for(usize d = 0; d < tupleDims; ++d)
  {
    globalNd[d] = bounds.min[d];
  }
  for(uint64 runIdx = 0; runIdx < numRuns; ++runIdx)
  {
    const usize srcOffset = static_cast<usize>(NdToFlat(globalNd, m_TupleShape) - sourceStartTuple) * compBytes;
    const usize dstOffset = static_cast<usize>(NdToFlat(localNd, m_ChunkShape)) * compBytes;
    std::memcpy(nominal.data() + dstOffset, source.data() + srcOffset, runBytes);

    // Advance the outer coordinates in row-major order, last dimension fastest.
    for(usize d = firstRunDim; d > 0; --d)
    {
      const usize i = d - 1;
      ++localNd[i];
      if(localNd[i] < clampedTupleDims[i])
      {
        globalNd[i] = bounds.min[i] + localNd[i];
        break;
      }
      localNd[i] = 0;
      globalNd[i] = bounds.min[i];
    }
  }
  return nominal;
}

std::vector<std::byte> ParallelChunkCodec::compressChunkBytesImpl(uint64 flatChunkIndex, nonstd::span<const std::byte> nominalBytes, std::string* firstErrorOut, std::mutex& errorMutex) const
{
  // Compression stays off the HDF5 lock. Reject chunks that exceed zlib lengths.
  if(nominalBytes.size() > static_cast<usize>(std::numeric_limits<uLong>::max()))
  {
    RecordFirstError(firstErrorOut, errorMutex,
                     fmt::format("ParallelChunkCodec: nominal chunk {} size {} exceeds zlib's {}-byte limit in '{}:{}'", flatChunkIndex, nominalBytes.size(), std::numeric_limits<uLong>::max(),
                                 m_FilePath.string(), m_DatasetPath));
    return {};
  }
  const uLong srcLen = static_cast<uLong>(nominalBytes.size());
  uLongf destLen = compressBound(srcLen);
  // Allocate the zlib bound without initialization, then retain only the used prefix.
  std::unique_ptr<std::byte[]> compressed = std::unique_ptr<std::byte[]>(new std::byte[static_cast<usize>(destLen)]);
  const int zret = compress2(reinterpret_cast<Bytef*>(compressed.get()), &destLen, reinterpret_cast<const Bytef*>(nominalBytes.data()), srcLen, m_DeflateLevel);
  if(zret != Z_OK)
  {
    RecordFirstError(firstErrorOut, errorMutex,
                     fmt::format("ParallelChunkCodec: zlib compress2 failed (ret={}, level={}) on chunk {} of '{}:{}'", zret, m_DeflateLevel, flatChunkIndex, m_FilePath.string(), m_DatasetPath));
    return {};
  }
  return {compressed.get(), compressed.get() + static_cast<usize>(destLen)};
}

ParallelChunkCodec::PreparedChunkBytes ParallelChunkCodec::prepareChunkBytesImpl(uint64 flatChunkIndex, nonstd::span<const std::byte> nominalBytes, std::string* firstErrorOut,
                                                                                 std::mutex& errorMutex) const
{
  if(IsLikelyIncompressible(nominalBytes, m_DeflateLevel))
  {
    return {.filtered_bytes = {}, .filter_mask = 0x1U};
  }

  std::vector<std::byte> compressed = compressChunkBytesImpl(flatChunkIndex, nominalBytes, firstErrorOut, errorMutex);
  if(compressed.empty())
  {
    return {};
  }
  if(compressed.size() >= nominalBytes.size())
  {
    return {.filtered_bytes = {}, .filter_mask = 0x1U};
  }
  return {.filtered_bytes = std::move(compressed), .filter_mask = 0};
}

bool ParallelChunkCodec::writeCompressedChunkImpl(uint64 flatChunkIndex, nonstd::span<const std::byte> storedBytes, uint32 filterMask, std::string* firstErrorOut, std::mutex& errorMutex) const
{
  // Full-rank chunk origin appends component zeros because components remain whole.
  const usize tupleDims = m_TupleShape.size();
  const usize fullRank = tupleDims + m_ComponentShape.size();
  const Extent bounds = GetChunkBounds(flatChunkIndex, m_TupleShape, m_ChunkShape);
  std::vector<hsize_t> offset(fullRank, 0);
  for(usize d = 0; d < tupleDims; ++d)
  {
    offset[d] = static_cast<hsize_t>(bounds.min[d]);
  }

  // Bit zero marks raw storage. support::ApiLock() guards only the leaf write.
  {
    const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    if(H5Dwrite_chunk(m_DatasetId, H5P_DEFAULT, filterMask, offset.data(), storedBytes.size(), storedBytes.data()) >= 0)
    {
#if SIMPLNX_BUILD_TESTS
      ObserveCodecIoForTesting(m_FilePath, m_DatasetPath, CodecIoEventForTesting::StoredWrite, storedBytes.size(), 0);
#endif
      return true;
    }
  }
  RecordFirstError(firstErrorOut, errorMutex,
                   fmt::format("ParallelChunkCodec: H5Dwrite_chunk failed ({} stored bytes, filter mask {}) on chunk {} of '{}:{}'", storedBytes.size(), filterMask, flatChunkIndex,
                               m_FilePath.string(), m_DatasetPath));
  return false;
}

bool ParallelChunkCodec::writeNominalChunkImpl(uint64 flatChunkIndex, nonstd::span<const std::byte> nominalBytes, std::string* firstErrorOut, std::mutex& errorMutex) const
{
  const PreparedChunkBytes prepared = prepareChunkBytesImpl(flatChunkIndex, nominalBytes, firstErrorOut, errorMutex);
  if(prepared.filter_mask == 0 && prepared.filtered_bytes.empty())
  {
    return false;
  }
  const nonstd::span<const std::byte> storedBytes = prepared.filter_mask == 0 ? nonstd::span<const std::byte>(prepared.filtered_bytes.data(), prepared.filtered_bytes.size()) : nominalBytes;
  return writeCompressedChunkImpl(flatChunkIndex, storedBytes, prepared.filter_mask, firstErrorOut, errorMutex);
}

std::vector<std::byte> ParallelChunkCodec::compressNominalChunk(uint64 flatChunkIndex, nonstd::span<const std::byte> nominalBytes, std::string* errorOut) const
{
  // A private mutex keeps the shared first-error implementation uniform.
  if(errorOut != nullptr)
  {
    errorOut->clear();
  }
  std::mutex errorMutex;
  return compressChunkBytesImpl(flatChunkIndex, nominalBytes, errorOut, errorMutex);
}

bool ParallelChunkCodec::writeCompressedChunk(uint64 flatChunkIndex, nonstd::span<const std::byte> compressedBytes, std::string* errorOut) const
{
  // A private mutex keeps the shared first-error implementation uniform.
  if(errorOut != nullptr)
  {
    errorOut->clear();
  }
  std::mutex errorMutex;
  return writeCompressedChunkImpl(flatChunkIndex, compressedBytes, 0, errorOut, errorMutex);
}

bool ParallelChunkCodec::writeNominalChunk(uint64 flatChunkIndex, nonstd::span<const std::byte> nominalBytes, std::string* errorOut) const
{
  if(errorOut != nullptr)
  {
    errorOut->clear();
  }
  std::mutex errorMutex;
  if(!m_Eligible || flatChunkIndex >= m_NumChunks || nominalBytes.size() != m_NominalChunkElements * m_ElementSize)
  {
    RecordFirstError(errorOut, errorMutex,
                     fmt::format("ParallelChunkCodec: invalid nominal-chunk write for chunk {} of '{}:{}' (eligible={}, bytes={}, expected={}, chunks={})", flatChunkIndex, m_FilePath.string(),
                                 m_DatasetPath, m_Eligible, nominalBytes.size(), m_NominalChunkElements * m_ElementSize, m_NumChunks));
    return false;
  }
  return writeNominalChunkImpl(flatChunkIndex, nominalBytes, errorOut, errorMutex);
}

bool ParallelChunkCodec::writeRepeatedNominalChunk(nonstd::span<const std::byte> nominalBytes, nonstd::span<const uint64> flatChunkIndices, std::string* errorOut) const
{
  if(errorOut != nullptr)
  {
    errorOut->clear();
  }
  std::mutex errorMutex;
  if(!m_Eligible || nominalBytes.size() != m_NominalChunkElements * m_ElementSize)
  {
    RecordFirstError(errorOut, errorMutex,
                     fmt::format("ParallelChunkCodec: invalid repeated nominal-chunk write for '{}:{}' (eligible={}, bytes={}, expected={})", m_FilePath.string(), m_DatasetPath, m_Eligible,
                                 nominalBytes.size(), m_NominalChunkElements * m_ElementSize));
    return false;
  }
  if(flatChunkIndices.empty())
  {
    return true;
  }
  for(uint64 flatChunkIndex : flatChunkIndices)
  {
    if(flatChunkIndex >= m_NumChunks)
    {
      RecordFirstError(errorOut, errorMutex,
                       fmt::format("ParallelChunkCodec: repeated nominal-chunk index {} is out of range ({} chunks) for '{}:{}'", flatChunkIndex, m_NumChunks, m_FilePath.string(), m_DatasetPath));
      return false;
    }
    const Extent bounds = GetChunkBounds(flatChunkIndex, m_TupleShape, m_ChunkShape);
    for(usize dimension = 0; dimension < m_ChunkShape.size(); ++dimension)
    {
      if(bounds.max[dimension] - bounds.min[dimension] + 1 != m_ChunkShape[dimension])
      {
        RecordFirstError(errorOut, errorMutex,
                         fmt::format("ParallelChunkCodec: repeated nominal-chunk index {} is clamped in dimension {} for '{}:{}'", flatChunkIndex, dimension, m_FilePath.string(), m_DatasetPath));
        return false;
      }
    }
  }

  const PreparedChunkBytes prepared = prepareChunkBytesImpl(flatChunkIndices.front(), nominalBytes, errorOut, errorMutex);
  if(prepared.filter_mask == 0 && prepared.filtered_bytes.empty())
  {
    return false;
  }
  const nonstd::span<const std::byte> storedBytes = prepared.filter_mask == 0 ? nonstd::span<const std::byte>(prepared.filtered_bytes.data(), prepared.filtered_bytes.size()) : nominalBytes;
  for(uint64 flatChunkIndex : flatChunkIndices)
  {
    if(!writeCompressedChunkImpl(flatChunkIndex, storedBytes, prepared.filter_mask, errorOut, errorMutex))
    {
      return false;
    }
  }
  return true;
}

bool ParallelChunkCodec::deflateSpanIntoChunks(nonstd::span<const std::byte> source, nonstd::span<const uint64> flatChunkIndices, uint64 sourceStartTuple, std::string* firstErrorOut) const
{
  std::mutex errorMutex;
  if(firstErrorOut != nullptr)
  {
    firstErrorOut->clear();
  }
  if(!m_Eligible)
  {
    RecordFirstError(firstErrorOut, errorMutex, fmt::format("ParallelChunkCodec: dataset '{}:{}' is not eligible for the parallel deflate write path", m_FilePath.string(), m_DatasetPath));
    return false;
  }
  const usize chunkCount = flatChunkIndices.size();
  if(chunkCount == 0)
  {
    return true;
  }

  // Source must contain whole tuples within the dataset range.
  const uint64 totalTuples = static_cast<uint64>(Product(m_TupleShape));
  const usize compBytes = m_NumComponents * m_ElementSize;
  if(source.size() % compBytes != 0)
  {
    RecordFirstError(firstErrorOut, errorMutex,
                     fmt::format("ParallelChunkCodec: source is {} bytes, not a whole number of {}-byte tuples, for '{}:{}'", source.size(), compBytes, m_FilePath.string(), m_DatasetPath));
    return false;
  }
  const uint64 sourceTupleCount = static_cast<uint64>(source.size() / compBytes);
  if(sourceStartTuple + sourceTupleCount > totalTuples)
  {
    RecordFirstError(firstErrorOut, errorMutex,
                     fmt::format("ParallelChunkCodec: source tuple range [{}, {}) exceeds the {} tuples of '{}:{}'", sourceStartTuple, sourceStartTuple + sourceTupleCount, totalTuples,
                                 m_FilePath.string(), m_DatasetPath));
    return false;
  }

  // Validate indices and source containment before any batch commits.
  for(uint64 idx : flatChunkIndices)
  {
    if(idx >= m_NumChunks)
    {
      RecordFirstError(firstErrorOut, errorMutex, fmt::format("ParallelChunkCodec: flat chunk index {} is out of range ({} chunks) for '{}:{}'", idx, m_NumChunks, m_FilePath.string(), m_DatasetPath));
      return false;
    }
    const Extent bounds = GetChunkBounds(idx, m_TupleShape, m_ChunkShape);
    const uint64 firstTuple = NdToFlat(bounds.min, m_TupleShape);
    const uint64 lastTuple = NdToFlat(bounds.max, m_TupleShape);
    if(firstTuple < sourceStartTuple || lastTuple >= sourceStartTuple + sourceTupleCount)
    {
      RecordFirstError(firstErrorOut, errorMutex,
                       fmt::format("ParallelChunkCodec: chunk {} of '{}:{}' covers flat tuples [{}, {}] but the source spans only [{}, {})", idx, m_FilePath.string(), m_DatasetPath, firstTuple,
                                   lastTuple, sourceStartTuple, sourceStartTuple + sourceTupleCount));
      return false;
    }
  }

  struct PendingChunkWrite
  {
    std::vector<std::byte> owned_bytes;
    const std::byte* borrowed_data = nullptr;
    usize borrowed_size = 0;
    uint32 filter_mask = 0;

    nonstd::span<const std::byte> storedBytes() const
    {
      if(!owned_bytes.empty())
      {
        return {owned_bytes.data(), owned_bytes.size()};
      }
      return {borrowed_data, borrowed_size};
    }
  };

  // Limit preparation to 64 chunks. The 64 MiB target applies when one nominal
  // chunk is no larger than 64 MiB. A larger nominal chunk forms a one-chunk
  // batch. Commits stay serial because alternating H5Dwrite_chunk workers can corrupt adjacent chunks.
  const usize nominalChunkBytes = m_NominalChunkElements * m_ElementSize;
  const usize baseBatchChunksByBytes = nominalChunkBytes == 0 ? 1 : std::max<usize>(1, k_MaxPreparedBatchBytes / nominalChunkBytes);
  const usize baseMaxBatchChunks = std::min(k_MaxPreparedBatchChunks, baseBatchChunksByBytes);

#ifdef SIMPLNX_ENABLE_MULTICORE
  // More than one base-sized batch lets the pipeline below overlap one batch's
  // serial commit with the next batch's parallel preparation, so two batches'
  // prepared bytes (the one committing and the one preparing) are resident at
  // once instead of one. Halving both per-batch caps in that case holds the
  // pipelined peak at today's single-batch peak. A call whose chunks fit in one
  // base-sized batch has no second batch to overlap with, so it keeps today's
  // exact sizing and its single-batch prepare-then-commit flow.
  const bool pipelineActive = chunkCount > baseMaxBatchChunks;
#else
  // Without SIMPLNX_ENABLE_MULTICORE, ParallelForChunkPositions already runs
  // every position on this thread, so there is no worker to run preparation
  // ahead of a commit; pipelining could not overlap anything here.
  constexpr bool pipelineActive = false;
#endif
  const usize maxChunksCap = pipelineActive ? std::max<usize>(1, k_MaxPreparedBatchChunks / 2) : k_MaxPreparedBatchChunks;
  const usize batchChunksByBytes = pipelineActive ? std::max<usize>(1, baseBatchChunksByBytes / 2) : baseBatchChunksByBytes;
  const usize maxBatchChunks = std::min(maxChunksCap, batchChunksByBytes);

  // Set once by the first prepare or commit failure. Every prepare task and the
  // committing loop poll this before doing more work, so one failure anywhere
  // stops all further preparation and commits without a second lock.
  std::atomic<bool> failed{false};

  // Prepares one batch's chunks in parallel. gatherChunkBytes and
  // prepareChunkBytesImpl touch only memory and zlib, never an HDF5 handle, so
  // this is safe to run concurrently with the serial H5Dwrite_chunk commits below.
  auto prepareBatch = [&](usize batchStart, usize batchChunkCount, std::vector<PendingChunkWrite>& pendingWrites) {
    pendingWrites.assign(batchChunkCount, PendingChunkWrite{});

    const auto prepareOne = [&](usize batchIndex) {
      if(failed.load(std::memory_order_relaxed))
      {
        return;
      }
      const usize sourceIndex = batchStart + batchIndex;
      const uint64 idx = flatChunkIndices[sourceIndex];
      try
      {
        const Extent bounds = GetChunkBounds(idx, m_TupleShape, m_ChunkShape);
        usize chunkTuples = 1;
        bool isFullNominalChunk = true;
        for(usize dimension = 0; dimension < m_TupleShape.size(); ++dimension)
        {
          const usize clampedDimension = static_cast<usize>(bounds.max[dimension] - bounds.min[dimension] + 1);
          chunkTuples *= clampedDimension;
          isFullNominalChunk = isFullNominalChunk && clampedDimension == m_ChunkShape[dimension];
        }
        const uint64 firstTuple = NdToFlat(bounds.min, m_TupleShape);
        const uint64 lastTuple = NdToFlat(bounds.max, m_TupleShape);
        const bool isContiguousSourceRun = lastTuple - firstTuple + 1 == chunkTuples;

        std::vector<std::byte> gathered;
        nonstd::span<const std::byte> nominal;
        if(isFullNominalChunk && isContiguousSourceRun)
        {
          const usize sourceByteOffset = static_cast<usize>(firstTuple - sourceStartTuple) * compBytes;
          const usize nominalBytes = chunkTuples * compBytes;
          nominal = source.subspan(sourceByteOffset, nominalBytes);
        }
        else
        {
          gathered = gatherChunkBytes(idx, source, sourceStartTuple);
          nominal = nonstd::span<const std::byte>(gathered.data(), gathered.size());
        }

        PreparedChunkBytes prepared = prepareChunkBytesImpl(idx, nominal, firstErrorOut, errorMutex);
        if(prepared.filter_mask == 0 && prepared.filtered_bytes.empty())
        {
          failed.store(true, std::memory_order_relaxed);
          return;
        }

        PendingChunkWrite& pending = pendingWrites[batchIndex];
        pending.filter_mask = prepared.filter_mask;
        if(prepared.filter_mask == 0)
        {
          pending.owned_bytes = std::move(prepared.filtered_bytes);
        }
        else if(!gathered.empty())
        {
          pending.owned_bytes = std::move(gathered);
        }
        else
        {
          pending.borrowed_data = nominal.data();
          pending.borrowed_size = nominal.size();
        }
      } catch(...)
      {
        // Worker failures become a false result with the first diagnostic retained.
        RecordFirstError(firstErrorOut, errorMutex, fmt::format("ParallelChunkCodec: exception while gathering/compressing chunk {} of '{}:{}'", idx, m_FilePath.string(), m_DatasetPath));
        failed.store(true, std::memory_order_relaxed);
      }
    };

    ParallelForChunkPositions(batchChunkCount, prepareOne);
  };

  // Commits one already-prepared batch serially in flatChunkIndices order.
  // Stops at the first observed failure, including one raised by a concurrently
  // preparing batch, so no chunk after the failure point is written.
  auto commitBatch = [&](usize batchStart, usize batchChunkCount, const std::vector<PendingChunkWrite>& pendingWrites) {
    for(usize batchIndex = 0; batchIndex < batchChunkCount; ++batchIndex)
    {
      if(failed.load(std::memory_order_relaxed))
      {
        return false;
      }
      const PendingChunkWrite& pending = pendingWrites[batchIndex];
      if(!writeCompressedChunkImpl(flatChunkIndices[batchStart + batchIndex], pending.storedBytes(), pending.filter_mask, firstErrorOut, errorMutex))
      {
        failed.store(true, std::memory_order_relaxed);
        return false;
      }
    }
    return true;
  };

#ifdef SIMPLNX_ENABLE_MULTICORE
  if(pipelineActive)
  {
    // Two-stage pipeline: while `current` commits serially on this thread, the
    // batch after it prepares in parallel on a tbb::task_group worker into
    // `next`. `current` and `next` are two disjoint buffers pointed to by
    // swappable pointers; this thread is the only reader/writer of `current`,
    // and the task started this iteration is the only writer of `next`.
    // group.wait() joins that task before `next` is read (via the swap) or the
    // function returns, so every prepared buffer's writes are visible before its
    // reader touches it and no buffer is reassigned while a task still holds it.
    // No lock beyond `failed` and the existing error mutex guards this by
    // construction: the two threads never touch the same buffer at the same time.
    std::vector<PendingChunkWrite> bufferA;
    std::vector<PendingChunkWrite> bufferB;
    std::vector<PendingChunkWrite>* currentPtr = &bufferA;
    std::vector<PendingChunkWrite>* nextPtr = &bufferB;

    prepareBatch(0, std::min(maxBatchChunks, chunkCount), *currentPtr);

    // A caller can hold a reader lock. Do not run unrelated work that may need another reader lock while waiting.
    return tbb::this_task_arena::isolate([&] {
      tbb::task_group group;
      for(usize batchStart = 0; batchStart < chunkCount; batchStart += maxBatchChunks)
      {
        const usize batchChunkCount = std::min(maxBatchChunks, chunkCount - batchStart);
        const usize nextStart = batchStart + maxBatchChunks;

        // Stop issuing new preparation once a failure is known. A task already
        // running when a failure appears finishes on its own; group.wait() below
        // still joins it before this function touches its buffer again.
        if(nextStart < chunkCount && !failed.load(std::memory_order_relaxed))
        {
          const usize nextCount = std::min(maxBatchChunks, chunkCount - nextStart);
          group.run([&prepareBatch, nextStart, nextCount, nextPtr]() { prepareBatch(nextStart, nextCount, *nextPtr); });
        }

        const bool committed = !failed.load(std::memory_order_relaxed) && commitBatch(batchStart, batchChunkCount, *currentPtr);

        // Drain the sibling prepare task before swapping buffers or returning.
        group.wait();

        if(!committed)
        {
          return false;
        }

        std::swap(currentPtr, nextPtr);
      }

      return true;
    });
  }
#endif

  // Today's non-pipelined flow: one batch prepares in parallel and then commits
  // serially before the next batch starts.
  for(usize batchStart = 0; batchStart < chunkCount; batchStart += maxBatchChunks)
  {
    const usize batchChunkCount = std::min(maxBatchChunks, chunkCount - batchStart);
    std::vector<PendingChunkWrite> pendingWrites;
    prepareBatch(batchStart, batchChunkCount, pendingWrites);
    if(failed.load(std::memory_order_relaxed))
    {
      return false;
    }
    if(!commitBatch(batchStart, batchChunkCount, pendingWrites))
    {
      return false;
    }
  }

  return true;
}

} // namespace nx::core::hdf5

#if SIMPLNX_BUILD_TESTS
namespace nx::core::bounded_read
{
WarningCollectionType MakeSuccessWarningsForTesting(const std::filesystem::path* file, std::string_view dataset)
{
  const std::filesystem::path residentIdentity;
  if(hdf5::InjectCodecFaultForTesting(file != nullptr ? *file : residentIdentity, dataset, hdf5::BoundedFaultPointForTesting::SuccessResultConstruction))
  {
    throw std::bad_alloc{};
  }
  return WarningCollectionType{};
}
} // namespace nx::core::bounded_read
#endif
