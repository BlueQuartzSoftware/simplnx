/**
 * @file IdentifySampleCCL.cpp
 * @brief Implements bounded scanline connected-component labeling (CCL) for sample identification.
 *
 * Breadth-first search (BFS) has random neighbor access that can repeatedly load and evict disk-backed
 * chunks. CCL scans Z-Y-X slices sequentially. A replay repeats deterministic
 * label assignment instead of retaining one label for every voxel. The replay
 * costs an extra sequential read but keeps label memory proportional to two slices.
 */

#include "IdentifySampleCCL.hpp"

#include "IdentifySample.hpp"
#include "IdentifySampleCommon.hpp"

#include "simplnx/Common/Array.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/IO/Generic/ITemporaryRecordStore.hpp"
#include "simplnx/Utilities/BoundedRecordPageCache.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/ExternalEquivalence.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/InMemoryTemporaryRecordStore.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <fmt/format.h>
#include <limits>
#include <memory>
#include <new>
#include <nonstd/span.hpp>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

using namespace nx::core;

#if SIMPLNX_BUILD_TESTS
namespace
{
// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables) Per-thread controls observe slices and inject allocation or diagnostic failures.
thread_local IdentifySampleSliceObserverForTesting IdentifySampleSliceObserver;
thread_local IdentifySampleExtraAllocationControlForTesting IdentifySampleExtraAllocationControl;
thread_local IdentifySampleDiagnosticControlForTesting IdentifySampleDiagnosticControl;
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

void ObserveIdentifySampleSlice(const IDataArray* mask, IdentifySampleSliceEventForTesting event, usize values, usize elementBytes, bool success) noexcept
{
  if(IdentifySampleSliceObserver.callback != nullptr)
  {
    IdentifySampleSliceObserver.callback(IdentifySampleSliceObserver.context, mask, event, values, elementBytes, success);
  }
}

/**
 * @class IdentifySampleCarrierObservation
 * @brief Records the lifetime of one original slice carrier.
 * @note Declare this owner before the carrier so its release event follows destruction of the value buffer.
 */
class IdentifySampleCarrierObservation
{
public:
  /**
   * @brief Creates an inactive owner before its carrier allocates.
   * @param mask Borrows the selected array identity.
   * @param isXy True for the XY carrier, false for the original plane carrier.
   * @param elementBytes Bytes in each allocated value.
   */
  IdentifySampleCarrierObservation(const IDataArray* mask, bool isXy, usize elementBytes) noexcept
  : m_Mask(mask)
  , m_IsXy(isXy)
  , m_ElementBytes(elementBytes)
  {
  }

  /** @brief Reports release after the corresponding value buffer has been destroyed. */
  ~IdentifySampleCarrierObservation() noexcept
  {
    if(m_Allocated)
    {
      ObserveIdentifySampleSlice(m_Mask, m_IsXy ? IdentifySampleSliceEventForTesting::XyReleased : IdentifySampleSliceEventForTesting::PlaneReleased, m_Values, m_ElementBytes, true);
    }
  }

  /**
   * @brief Reports successful allocation from the actual allocation site.
   * @param values Number of values that the carrier allocated.
   */
  void acquired(usize values) noexcept
  {
    m_Values = values;
    m_Allocated = true;
    ObserveIdentifySampleSlice(m_Mask, m_IsXy ? IdentifySampleSliceEventForTesting::XyAllocated : IdentifySampleSliceEventForTesting::PlaneAllocated, values, m_ElementBytes, true);
  }

  IdentifySampleCarrierObservation(const IdentifySampleCarrierObservation&) = delete;
  IdentifySampleCarrierObservation& operator=(const IdentifySampleCarrierObservation&) = delete;
  IdentifySampleCarrierObservation(IdentifySampleCarrierObservation&&) = delete;
  IdentifySampleCarrierObservation& operator=(IdentifySampleCarrierObservation&&) = delete;

private:
  const IDataArray* m_Mask;
  bool m_IsXy;
  usize m_ElementBytes;
  usize m_Values = 0;
  bool m_Allocated = false;
};

/**
 * @brief Observes the original read exactly once and reports returned failures or exception exit.
 * @tparam T Mask element type.
 * @param mask Borrows the selected array identity.
 * @param store Original mask store.
 * @param start First flat value index.
 * @param output Receives mask values.
 * @return The original read Result.
 */
template <class T>
Result<> ObserveIdentifySampleRead(const IDataArray* mask, AbstractDataStore<T>& store, usize start, nonstd::span<T> output)
{
  bool success = false;
  ObserveIdentifySampleSlice(mask, IdentifySampleSliceEventForTesting::ReadBegin, output.size(), sizeof(T), false);
  const auto complete = MakeScopeGuard([&]() noexcept { ObserveIdentifySampleSlice(mask, IdentifySampleSliceEventForTesting::ReadEnd, output.size(), sizeof(T), success); });
  auto result = store.copyIntoBuffer(start, output);
  success = result.valid();
  return result;
}

/**
 * @brief Observes the original write exactly once and reports returned failures or exception exit.
 * @tparam T Mask element type.
 * @param mask Borrows the selected array identity.
 * @param store Original mask store.
 * @param start First flat value index.
 * @param input Supplies mask values.
 * @return The original write Result.
 */
template <class T>
Result<> ObserveIdentifySampleWrite(const IDataArray* mask, AbstractDataStore<T>& store, usize start, nonstd::span<const T> input)
{
  bool success = false;
  ObserveIdentifySampleSlice(mask, IdentifySampleSliceEventForTesting::WriteBegin, input.size(), sizeof(T), false);
  const auto complete = MakeScopeGuard([&]() noexcept { ObserveIdentifySampleSlice(mask, IdentifySampleSliceEventForTesting::WriteEnd, input.size(), sizeof(T), success); });
  auto result = store.copyFromBuffer(start, input);
  success = result.valid();
  return result;
}
} // namespace

IdentifySampleSliceObserverForTesting nx::core::SetIdentifySampleSliceObserverForTesting(IdentifySampleSliceObserverForTesting observer) noexcept
{
  return std::exchange(IdentifySampleSliceObserver, observer);
}

IdentifySampleExtraAllocationControlForTesting nx::core::SetIdentifySampleExtraAllocationControlForTesting(IdentifySampleExtraAllocationControlForTesting control) noexcept
{
  return std::exchange(IdentifySampleExtraAllocationControl, control);
}

IdentifySampleDiagnosticControlForTesting nx::core::SetIdentifySampleDiagnosticControlForTesting(IdentifySampleDiagnosticControlForTesting control) noexcept
{
  return std::exchange(IdentifySampleDiagnosticControl, control);
}

#define NX_IDENTIFY_SAMPLE_SLICE_READ(mask, store, start, output) ObserveIdentifySampleRead(mask, store, start, output)
#define NX_IDENTIFY_SAMPLE_SLICE_WRITE(mask, store, start, input) ObserveIdentifySampleWrite(mask, store, start, input)
#else
#define NX_IDENTIFY_SAMPLE_SLICE_READ(mask, store, start, output) (store).copyIntoBuffer(start, output)
#define NX_IDENTIFY_SAMPLE_SLICE_WRITE(mask, store, start, input) (store).copyFromBuffer(start, input)
#endif

namespace
{
/**
 * @struct CCLResult
 * @brief Owns one forward CCL pass's equivalence state and summary.
 *
 * Replay re-derives provisional labels instead of storing one label per voxel.
 */
struct CCLResult
{
  std::unique_ptr<ExternalEquivalence> equivalences; // Owns bounded external label relationships.
  uint64 next_label = 1;                             // First unused provisional label.
  uint64 largest_root = 0;                           // Root label of the largest component.
  uint64 largest_size = 0;                           // Voxel count of the largest component.
};

constexpr uint64 k_RecordsPerPage = 4096; // Bounds records read or written in one cache page.
constexpr usize k_MaxCachedPages = 16;    // Bounds resident temporary-record cache pages.

/**
 * @brief Creates fixed-record scratch through the registered provider, with an explicitly permitted resident fallback.
 * @param recordSize Bytes in one record.
 * @param recordCount Initial record count.
 * @param allowInMemoryFallback True to permit resident scratch.
 * @return Temporary record store or a provider error.
 *
 * Disk-backed callers set allowInMemoryFallback false. This prevents a missing
 * provider from silently allocating cell-count scratch in RAM.
 */
Result<std::unique_ptr<ITemporaryRecordStore>> CreateTemporaryRecordStore(uint64 recordSize, uint64 recordCount, bool allowInMemoryFallback)
{
  TemporaryRecordStoreConfig config;
  config.record_size = recordSize;
  config.max_records_per_batch = k_RecordsPerPage;
  config.initial_record_count = recordCount;
  auto result = data_store_utilities::GetIOCollection().createTemporaryRecordStore(config);
  if(result.invalid() && allowInMemoryFallback)
  {
    auto fallbackResult = InMemoryTemporaryRecordStore::Create(config);
    if(fallbackResult.invalid())
    {
      return ConvertInvalidResult<std::unique_ptr<ITemporaryRecordStore>>(std::move(fallbackResult));
    }
    result = {std::move(fallbackResult.value())};
  }
  if(result.valid() && result.value() == nullptr)
  {
    return MakeErrorResult<std::unique_ptr<ITemporaryRecordStore>>(-45460, "IdentifySample temporary-record provider returned a null store.");
  }
  return result;
}

/**
 * @brief Creates external equivalence nodes for provisional labels.
 * @param maximumLabel Largest possible provisional label.
 * @param allowInMemoryFallback True to permit resident scratch.
 * @return External equivalence table or a record-store error.
 */
Result<std::unique_ptr<ExternalEquivalence>> CreateEquivalences(uint64 maximumLabel, bool allowInMemoryFallback)
{
  if(maximumLabel == std::numeric_limits<uint64>::max())
  {
    return MakeErrorResult<std::unique_ptr<ExternalEquivalence>>(-45461, "IdentifySample cannot create external equivalences for this image size.");
  }
  auto storeResult = CreateTemporaryRecordStore(sizeof(ExternalEquivalence::Node), maximumLabel + 1, allowInMemoryFallback);
  if(storeResult.invalid())
  {
    return ConvertInvalidResult<std::unique_ptr<ExternalEquivalence>>(std::move(storeResult));
  }
  return ExternalEquivalence::Create(std::move(storeResult.value()), k_RecordsPerPage, k_MaxCachedPages, 0);
}

/**
 * @class ExternalRootFlags
 * @brief Stores boundary-touch flags for component roots.
 *
 * Hole filling reads these flags during replay. The cache avoids a root-count
 * resident vector when a volume has many components.
 */
class ExternalRootFlags
{
public:
  /**
   * @brief Creates zero-initialized root flags and a bounded cache.
   * @param maximumLabel Largest possible root label.
   * @param allowInMemoryFallback True to permit resident scratch.
   * @return Root flags or a record-store or allocation error.
   */
  static Result<std::unique_ptr<ExternalRootFlags>> Create(uint64 maximumLabel, bool allowInMemoryFallback)
  {
    auto storeResult = CreateTemporaryRecordStore(sizeof(uint8), maximumLabel + 1, allowInMemoryFallback);
    if(storeResult.invalid())
    {
      return ConvertInvalidResult<std::unique_ptr<ExternalRootFlags>>(std::move(storeResult));
    }
    try
    {
      return {std::unique_ptr<ExternalRootFlags>(new ExternalRootFlags(std::move(storeResult.value())))};
    } catch(const std::bad_alloc&)
    {
      return MakeErrorResult<std::unique_ptr<ExternalRootFlags>>(-45462, "IdentifySample could not allocate bounded boundary-root cache.");
    }
  }

  /**
   * @brief Marks one root as boundary connected.
   * @param label Resolved root label.
   * @param shouldCancel Cancellation flag.
   * @return Cache write or cancellation result.
   */
  Result<> mark(uint64 label, const std::atomic_bool& shouldCancel)
  {
    return m_Cache.write(label, uint8{1}, shouldCancel);
  }

  /**
   * @brief Tests one root through the bounded page cache.
   * @param label Resolved root label.
   * @param shouldCancel Cancellation flag.
   * @return True when label is boundary connected, or a cache result.
   */
  Result<bool> isMarked(uint64 label, const std::atomic_bool& shouldCancel)
  {
    auto result = m_Cache.read(label, shouldCancel);
    if(result.invalid())
    {
      return ConvertInvalidResult<bool>(std::move(result));
    }
    return {result.value() != 0};
  }

  /**
   * @brief Flushes dirty root-flag pages before replay reads them.
   * @param shouldCancel Cancellation flag.
   * @return Cache flush or cancellation result.
   */
  Result<> flush(const std::atomic_bool& shouldCancel)
  {
    return m_Cache.flush(shouldCancel);
  }

private:
  /**
   * @brief Takes ownership of a validated root-flag store.
   * @param store Root-flag record store.
   */
  explicit ExternalRootFlags(std::unique_ptr<ITemporaryRecordStore> store)
  : m_Store(std::move(store))
  , m_Cache(*m_Store, k_RecordsPerPage, k_MaxCachedPages)
  {
  }

  std::unique_ptr<ITemporaryRecordStore> m_Store;
  BoundedRecordPageCache<uint8> m_Cache;
};

/**
 * @brief Labels a 3D volume in Z/Y/X order with two resident label slices and external equivalences.
 * @tparam T Mask value type.
 * @tparam ConditionFn Callable that selects a voxel in the current slice.
 * @param store Mask store.
 * @param dimX Image X dimension.
 * @param dimY Image Y dimension.
 * @param dimZ Image Z dimension.
 * @param condition Selects voxels to label.
 * @param shouldCancel Cancellation flag.
 * @return CCL state, partial state on cancellation, or bulk-I/O or equivalence error.
 *
 * Each voxel compares only x-1, y-1, and z-1. Two rolling label slices are
 * enough for this traversal and avoid a volume-sized label array.
 * The pass flushes equivalence pages before a replay resolves labels.
 */
template <typename T, typename ConditionFn>
Result<CCLResult> RunForwardCcl(AbstractDataStore<T>& store, int64 dimX, int64 dimY, int64 dimZ, ConditionFn condition, const std::atomic_bool& shouldCancel)
{
  CCLResult result;
  if(shouldCancel)
  {
    return {std::move(result)};
  }
  const usize sliceSize = static_cast<usize>(dimX * dimY);
  const uint64 totalPoints = static_cast<uint64>(dimX) * static_cast<uint64>(dimY) * static_cast<uint64>(dimZ);
  const bool allowInMemoryFallback = store.getStoreType() != IDataStore::StoreType::OutOfCore;
  auto equivalencesResult = CreateEquivalences(totalPoints, allowInMemoryFallback);
  if(equivalencesResult.invalid())
  {
    return ConvertInvalidResult<CCLResult>(std::move(equivalencesResult));
  }
  result.equivalences = std::move(equivalencesResult.value());

  // Two rolling slices cover the only backward neighbors needed by Z-Y-X traversal.
  std::vector<int64> labelBuffer(2 * sliceSize, 0);
  auto sliceData = std::make_unique<T[]>(sliceSize);

  for(int64 z = 0; z < dimZ; z++)
  {
    if(shouldCancel)
    {
      return {std::move(result)};
    }
    auto readResult = store.copyIntoBuffer(static_cast<usize>(z) * sliceSize, nonstd::span<T>(sliceData.get(), sliceSize));
    if(readResult.invalid())
    {
      return ConvertInvalidResult<CCLResult>(std::move(readResult));
    }

    const usize curOff = (static_cast<usize>(z) % 2) * sliceSize;
    std::fill(labelBuffer.begin() + static_cast<std::ptrdiff_t>(curOff), labelBuffer.begin() + static_cast<std::ptrdiff_t>(curOff) + static_cast<std::ptrdiff_t>(sliceSize), 0);
    const usize prevOff = ((static_cast<usize>(z) + 1) % 2) * sliceSize;

    for(int64 y = 0; y < dimY; y++)
    {
      for(int64 x = 0; x < dimX; x++)
      {
        const usize inSlice = static_cast<usize>(y) * static_cast<usize>(dimX) + static_cast<usize>(x);

        if(!condition(sliceData.get(), inSlice))
        {
          continue;
        }

        int64 nbrA = 0;
        int64 nbrB = 0;
        int64 nbrC = 0;

        if(x > 0)
        {
          nbrA = labelBuffer[curOff + inSlice - 1];
        }
        if(y > 0)
        {
          nbrB = labelBuffer[curOff + inSlice - static_cast<usize>(dimX)];
        }
        if(z > 0)
        {
          nbrC = labelBuffer[prevOff + inSlice];
        }

        int64 minLabel = 0;
        if(nbrA > 0)
        {
          minLabel = nbrA;
        }
        if(nbrB > 0 && (minLabel == 0 || nbrB < minLabel))
        {
          minLabel = nbrB;
        }
        if(nbrC > 0 && (minLabel == 0 || nbrC < minLabel))
        {
          minLabel = nbrC;
        }

        int64 assignedLabel = 0;
        if(minLabel == 0)
        {
          assignedLabel = static_cast<int64>(result.next_label++);
        }
        else
        {
          assignedLabel = minLabel;
          if(nbrA > 0 && nbrA != assignedLabel)
          {
            auto uniteResult = result.equivalences->unite(static_cast<uint64>(assignedLabel), static_cast<uint64>(nbrA), shouldCancel);
            if(uniteResult.invalid())
            {
              return ConvertInvalidResult<CCLResult>(std::move(uniteResult));
            }
          }
          if(nbrB > 0 && nbrB != assignedLabel)
          {
            auto uniteResult = result.equivalences->unite(static_cast<uint64>(assignedLabel), static_cast<uint64>(nbrB), shouldCancel);
            if(uniteResult.invalid())
            {
              return ConvertInvalidResult<CCLResult>(std::move(uniteResult));
            }
          }
          if(nbrC > 0 && nbrC != assignedLabel)
          {
            auto uniteResult = result.equivalences->unite(static_cast<uint64>(assignedLabel), static_cast<uint64>(nbrC), shouldCancel);
            if(uniteResult.invalid())
            {
              return ConvertInvalidResult<CCLResult>(std::move(uniteResult));
            }
          }
        }

        labelBuffer[curOff + inSlice] = assignedLabel;
        auto sizeResult = result.equivalences->addSize(static_cast<uint64>(assignedLabel), 1, shouldCancel);
        if(sizeResult.invalid())
        {
          return ConvertInvalidResult<CCLResult>(std::move(sizeResult));
        }
      }
    }
  }

  // Ascending root scans make an equal-size tie select the largest label.
  for(uint64 label = 1; label < result.next_label; label++)
  {
    auto rootResult = result.equivalences->find(label, shouldCancel);
    if(rootResult.invalid())
    {
      return ConvertInvalidResult<CCLResult>(std::move(rootResult));
    }
    if(rootResult.value() == label)
    {
      auto sizeResult = result.equivalences->componentSize(label, shouldCancel);
      if(sizeResult.invalid())
      {
        return ConvertInvalidResult<CCLResult>(std::move(sizeResult));
      }
      if(sizeResult.value() >= result.largest_size)
      {
        result.largest_size = sizeResult.value();
        result.largest_root = label;
      }
    }
  }

  auto flushResult = result.equivalences->flush(shouldCancel);
  if(flushResult.invalid())
  {
    return ConvertInvalidResult<CCLResult>(std::move(flushResult));
  }
  return {std::move(result)};
}

/**
 * @brief Re-derives the first pass's provisional labels and applies an action using resolved roots.
 * @tparam T Mask value type.
 * @tparam ConditionFn Callable that selects a voxel in the current slice.
 * @tparam ActionFn Callable that processes one resolved voxel label.
 * @param store Mask store.
 * @param dimX Image X dimension.
 * @param dimY Image Y dimension.
 * @param dimZ Image Z dimension.
 * @param equivalences Provisional-label equivalences from the forward scan.
 * @param condition Selects voxels to label.
 * @param action Processes a resolved root and reports slice modification.
 * @param shouldCancel Cancellation flag.
 * @return Bulk-I/O, equivalence, action, or cancellation result.
 *
 * The identical traversal re-derives the same labels without another unite pass.
 * A modified slice writes back once after all its voxel actions complete.
 */
template <typename T, typename ConditionFn, typename ActionFn>
Result<> ReplayForwardCcl(AbstractDataStore<T>& store, int64 dimX, int64 dimY, int64 dimZ, ExternalEquivalence& equivalences, ConditionFn condition, ActionFn action,
                          const std::atomic_bool& shouldCancel)
{
  const usize sliceSize = static_cast<usize>(dimX * dimY);
  auto sliceData = std::make_unique<T[]>(sliceSize);
  std::vector<int64> labelBuffer(2 * sliceSize, 0);
  int64 nextLabel = 1;

  for(int64 z = 0; z < dimZ; z++)
  {
    if(shouldCancel)
    {
      return {};
    }
    auto readResult = store.copyIntoBuffer(static_cast<usize>(z) * sliceSize, nonstd::span<T>(sliceData.get(), sliceSize));
    if(readResult.invalid())
    {
      return readResult;
    }
    bool modified = false;

    const usize curOff = (static_cast<usize>(z) % 2) * sliceSize;
    std::fill(labelBuffer.begin() + static_cast<std::ptrdiff_t>(curOff), labelBuffer.begin() + static_cast<std::ptrdiff_t>(curOff) + static_cast<std::ptrdiff_t>(sliceSize), 0);
    const usize prevOff = ((static_cast<usize>(z) + 1) % 2) * sliceSize;

    for(int64 y = 0; y < dimY; y++)
    {
      for(int64 x = 0; x < dimX; x++)
      {
        const usize inSlice = static_cast<usize>(y) * static_cast<usize>(dimX) + static_cast<usize>(x);

        if(!condition(sliceData.get(), inSlice))
        {
          continue;
        }

        int64 nbrA = 0;
        int64 nbrB = 0;
        int64 nbrC = 0;

        if(x > 0)
        {
          nbrA = labelBuffer[curOff + inSlice - 1];
        }
        if(y > 0)
        {
          nbrB = labelBuffer[curOff + inSlice - static_cast<usize>(dimX)];
        }
        if(z > 0)
        {
          nbrC = labelBuffer[prevOff + inSlice];
        }

        int64 minLabel = 0;
        if(nbrA > 0)
        {
          minLabel = nbrA;
        }
        if(nbrB > 0 && (minLabel == 0 || nbrB < minLabel))
        {
          minLabel = nbrB;
        }
        if(nbrC > 0 && (minLabel == 0 || nbrC < minLabel))
        {
          minLabel = nbrC;
        }

        int64 assignedLabel = 0;
        if(minLabel == 0)
        {
          assignedLabel = nextLabel++;
        }
        else
        {
          assignedLabel = minLabel;
        }

        labelBuffer[curOff + inSlice] = assignedLabel;

        auto rootResult = equivalences.find(static_cast<uint64>(assignedLabel), shouldCancel);
        if(rootResult.invalid())
        {
          return ConvertResult(std::move(rootResult));
        }
        auto actionResult = action(sliceData.get(), inSlice, rootResult.value(), static_cast<usize>(x), static_cast<usize>(y), static_cast<usize>(z));
        if(actionResult.invalid())
        {
          return ConvertResult(std::move(actionResult));
        }
        if(actionResult.value())
        {
          modified = true;
        }
      }
    }

    if(modified)
    {
      auto writeResult = store.copyFromBuffer(static_cast<usize>(z) * sliceSize, nonstd::span<const T>(sliceData.get(), sliceSize));
      if(writeResult.invalid())
      {
        return writeResult;
      }
    }
  }
  return {};
}

/**
 * @brief Labels one buffered 2D plane with rolling row labels.
 * @tparam T Mask value type.
 * @tparam ConditionFn Callable that selects a plane value.
 * @param data Plane data.
 * @param dim1 Plane fast dimension.
 * @param dim2 Plane slow dimension.
 * @param condition Selects values to label.
 * @param allowInMemoryFallback True to permit resident temporary records.
 * @param shouldCancel Cancellation flag.
 * @return CCL state, partial state on cancellation, or an equivalence error.
 *
 * Two label rows cover left and above neighbors. This keeps per-plane CCL
 * memory proportional to its row width.
 */
template <typename T, typename ConditionFn>
Result<CCLResult> RunPlaneCcl(T* data, int64 dim1, int64 dim2, ConditionFn condition, bool allowInMemoryFallback, const std::atomic_bool& shouldCancel)
{
  CCLResult result;
  if(shouldCancel)
  {
    return {std::move(result)};
  }
  const uint64 pointCount = static_cast<uint64>(dim1) * static_cast<uint64>(dim2);
  auto equivalencesResult = CreateEquivalences(pointCount, allowInMemoryFallback);
  if(equivalencesResult.invalid())
  {
    return ConvertInvalidResult<CCLResult>(std::move(equivalencesResult));
  }
  result.equivalences = std::move(equivalencesResult.value());
  std::vector<int64> labels(static_cast<usize>(2 * dim1), 0);

  for(int64 row = 0; row < dim2; row++)
  {
    if(shouldCancel)
    {
      return {std::move(result)};
    }
    const usize currentOffset = static_cast<usize>(row % 2) * static_cast<usize>(dim1);
    const usize previousOffset = static_cast<usize>((row + 1) % 2) * static_cast<usize>(dim1);
    std::fill(labels.begin() + static_cast<std::ptrdiff_t>(currentOffset), labels.begin() + static_cast<std::ptrdiff_t>(currentOffset) + static_cast<std::ptrdiff_t>(static_cast<usize>(dim1)), 0);
    for(int64 column = 0; column < dim1; column++)
    {
      const usize index = static_cast<usize>(row * dim1 + column);
      if(!condition(data[index]))
      {
        continue;
      }
      const int64 left = column > 0 ? labels[currentOffset + static_cast<usize>(column - 1)] : 0;
      const int64 above = row > 0 ? labels[previousOffset + static_cast<usize>(column)] : 0;
      const int64 assigned = left > 0 && above > 0 ? std::min(left, above) : std::max(left, above);
      const int64 label = assigned > 0 ? assigned : static_cast<int64>(result.next_label++);
      labels[currentOffset + static_cast<usize>(column)] = label;
      if(left > 0 && left != label)
      {
        auto uniteResult = result.equivalences->unite(static_cast<uint64>(label), static_cast<uint64>(left), shouldCancel);
        if(uniteResult.invalid())
        {
          return ConvertInvalidResult<CCLResult>(std::move(uniteResult));
        }
      }
      if(above > 0 && above != label)
      {
        auto uniteResult = result.equivalences->unite(static_cast<uint64>(label), static_cast<uint64>(above), shouldCancel);
        if(uniteResult.invalid())
        {
          return ConvertInvalidResult<CCLResult>(std::move(uniteResult));
        }
      }
      auto sizeResult = result.equivalences->addSize(static_cast<uint64>(label), 1, shouldCancel);
      if(sizeResult.invalid())
      {
        return ConvertInvalidResult<CCLResult>(std::move(sizeResult));
      }
    }
  }
  for(uint64 label = 1; label < result.next_label; label++)
  {
    auto rootResult = result.equivalences->find(label, shouldCancel);
    if(rootResult.invalid())
    {
      return ConvertInvalidResult<CCLResult>(std::move(rootResult));
    }
    if(rootResult.value() == label)
    {
      auto sizeResult = result.equivalences->componentSize(label, shouldCancel);
      if(sizeResult.invalid())
      {
        return ConvertInvalidResult<CCLResult>(std::move(sizeResult));
      }
      if(sizeResult.value() >= result.largest_size)
      {
        result.largest_root = label;
        result.largest_size = sizeResult.value();
      }
    }
  }
  auto flushResult = result.equivalences->flush(shouldCancel);
  if(flushResult.invalid())
  {
    return ConvertInvalidResult<CCLResult>(std::move(flushResult));
  }
  return {std::move(result)};
}

/**
 * @brief Replays buffered 2D labels and invokes an action for each selected value.
 * @tparam T Mask value type.
 * @tparam ConditionFn Callable that selects a plane value.
 * @tparam ActionFn Callable that processes a resolved plane root.
 * @param data Plane data.
 * @param dim1 Plane fast dimension.
 * @param dim2 Plane slow dimension.
 * @param equivalences Provisional-label equivalences from the plane scan.
 * @param condition Selects values to label.
 * @param action Processes each resolved root.
 * @param shouldCancel Cancellation flag.
 * @return Equivalence, action, or cancellation result.
 */
template <typename T, typename ConditionFn, typename ActionFn>
Result<> ReplayPlaneCcl(T* data, int64 dim1, int64 dim2, ExternalEquivalence& equivalences, ConditionFn condition, ActionFn action, const std::atomic_bool& shouldCancel)
{
  std::vector<int64> labels(static_cast<usize>(2 * dim1), 0);
  uint64 nextLabel = 1;
  for(int64 row = 0; row < dim2; row++)
  {
    if(shouldCancel)
    {
      return {};
    }
    const usize currentOffset = static_cast<usize>(row % 2) * static_cast<usize>(dim1);
    const usize previousOffset = static_cast<usize>((row + 1) % 2) * static_cast<usize>(dim1);
    std::fill(labels.begin() + static_cast<std::ptrdiff_t>(currentOffset), labels.begin() + static_cast<std::ptrdiff_t>(currentOffset) + static_cast<std::ptrdiff_t>(static_cast<usize>(dim1)), 0);
    for(int64 column = 0; column < dim1; column++)
    {
      const usize index = static_cast<usize>(row * dim1 + column);
      if(!condition(data[index]))
      {
        continue;
      }
      const int64 left = column > 0 ? labels[currentOffset + static_cast<usize>(column - 1)] : 0;
      const int64 above = row > 0 ? labels[previousOffset + static_cast<usize>(column)] : 0;
      const int64 label = left > 0 && above > 0 ? std::min(left, above) : std::max(left, above);
      const uint64 assigned = label > 0 ? static_cast<uint64>(label) : nextLabel++;
      labels[currentOffset + static_cast<usize>(column)] = static_cast<int64>(assigned);
      auto rootResult = equivalences.find(assigned, shouldCancel);
      if(rootResult.invalid())
      {
        return ConvertResult(std::move(rootResult));
      }
      auto actionResult = action(data[index], rootResult.value(), column, row);
      if(actionResult.invalid())
      {
        return ConvertResult(std::move(actionResult));
      }
    }
  }
  return {};
}

/**
 * @brief Retains the largest good plane component and optionally fills holes.
 * @tparam T Mask value type.
 * @param data Plane data modified in place.
 * @param dim1 Plane fast dimension.
 * @param dim2 Plane slow dimension.
 * @param fillHoles True to fill non-boundary bad components.
 * @param allowInMemoryFallback True to permit resident temporary records.
 * @param shouldCancel Cancellation flag.
 * @return CCL, root-flag, replay, or cancellation result.
 */
template <typename T>
Result<> IdentifyPlane(T* data, int64 dim1, int64 dim2, bool fillHoles, bool allowInMemoryFallback, const std::atomic_bool& shouldCancel)
{
  const auto good = [](T value) { return static_cast<bool>(value); };
  auto goodResult = RunPlaneCcl(data, dim1, dim2, good, allowInMemoryFallback, shouldCancel);
  if(goodResult.invalid())
  {
    return ConvertResult(std::move(goodResult));
  }
  if(shouldCancel || goodResult.value().largest_root == 0)
  {
    return {};
  }
  const uint64 largestRoot = goodResult.value().largest_root;
  auto removeResult = ReplayPlaneCcl(
      data, dim1, dim2, *goodResult.value().equivalences, good,
      [largestRoot](T& value, uint64 root, int64, int64) -> Result<> {
        if(root != largestRoot)
        {
          value = static_cast<T>(false);
        }
        return {};
      },
      shouldCancel);
  if(removeResult.invalid() || shouldCancel || !fillHoles)
  {
    return removeResult;
  }
  const auto bad = [](T value) { return !static_cast<bool>(value); };
  auto holesResult = RunPlaneCcl(data, dim1, dim2, bad, allowInMemoryFallback, shouldCancel);
  if(holesResult.invalid())
  {
    return ConvertResult(std::move(holesResult));
  }
  auto flagsResult = ExternalRootFlags::Create(holesResult.value().next_label, allowInMemoryFallback);
  if(flagsResult.invalid())
  {
    return ConvertResult(std::move(flagsResult));
  }
  auto flags = std::move(flagsResult.value());
  auto boundaryResult = ReplayPlaneCcl(
      data, dim1, dim2, *holesResult.value().equivalences, bad,
      [&flags, dim1, dim2, &shouldCancel](T&, uint64 root, int64 column, int64 row) -> Result<> {
        if(column == 0 || column == dim1 - 1 || row == 0 || row == dim2 - 1)
        {
          return flags->mark(root, shouldCancel);
        }
        return {};
      },
      shouldCancel);
  if(boundaryResult.invalid())
  {
    return boundaryResult;
  }
  auto flushResult = flags->flush(shouldCancel);
  if(flushResult.invalid())
  {
    return flushResult;
  }
  return ReplayPlaneCcl(
      data, dim1, dim2, *holesResult.value().equivalences, bad,
      [&flags, &shouldCancel](T& value, uint64 root, int64, int64) -> Result<> {
        auto markedResult = flags->isMarked(root, shouldCancel);
        if(markedResult.invalid())
        {
          return ConvertResult(std::move(markedResult));
        }
        if(!markedResult.value())
        {
          value = static_cast<T>(true);
        }
        return {};
      },
      shouldCancel);
}

/**
 * @brief Multiplies slice counts without unsigned overflow.
 * @param left First count.
 * @param right Second count.
 * @param maskName Identifies the selected mask.
 * @return Product, or an error with the operands and supported bound.
 */
Result<usize> CheckedSliceProduct(usize left, usize right, const std::string& maskName)
{
  if(right != 0 && left > std::numeric_limits<usize>::max() / right)
  {
    return MakeErrorResult<usize>(-45463, fmt::format("Identify Sample mask '{}': product {} * {} exceeds the supported value {}.", maskName, left, right, std::numeric_limits<usize>::max()));
  }
  return {left * right};
}

/**
 * @struct IdentifySampleSliceLayout
 * @brief Holds checked unsigned transfer sizes and signed CCL dimensions.
 */
struct IdentifySampleSliceLayout
{
  usize x = 0;
  usize y = 0;
  usize z = 0;
  usize xy_values = 0;
  usize plane_values = 0;
  usize plane_bytes = 0;
  usize fixed_count = 0;
  int64 plane_dim1 = 0;
  int64 plane_dim2 = 0;
};

/**
 * @brief Checks slice offsets, value buffers, and the unchanged CCL label rows.
 * @param dimensions Image dimensions in X, Y, Z order.
 * @param plane Selected plane orientation.
 * @param elementBytes Bytes in one mask value.
 * @param maskName Identifies the selected mask.
 * @return Safe layout, or an error before allocation and transfer.
 */
Result<IdentifySampleSliceLayout> MakeIdentifySampleSliceLayout(const SizeVec3Type& dimensions, IdentifySampleSliceBySliceFunctor::Plane plane, usize elementBytes, const std::string& maskName)
{
  for(usize axis = 0; axis < 3; ++axis)
  {
    if(dimensions[axis] > static_cast<usize>(std::numeric_limits<int64>::max()))
    {
      return MakeErrorResult<IdentifySampleSliceLayout>(
          -45464, fmt::format("Identify Sample mask '{}': axis {} size {} exceeds the signed CCL bound {}.", maskName, axis, dimensions[axis], std::numeric_limits<int64>::max()));
    }
  }
  IdentifySampleSliceLayout layout;
  layout.x = dimensions[0];
  layout.y = dimensions[1];
  layout.z = dimensions[2];
  if(plane == IdentifySampleSliceBySliceFunctor::Plane::XY)
  {
    layout.plane_dim1 = static_cast<int64>(layout.x);
    layout.plane_dim2 = static_cast<int64>(layout.y);
    layout.fixed_count = layout.z;
  }
  else if(plane == IdentifySampleSliceBySliceFunctor::Plane::XZ)
  {
    layout.plane_dim1 = static_cast<int64>(layout.x);
    layout.plane_dim2 = static_cast<int64>(layout.z);
    layout.fixed_count = layout.y;
  }
  else
  {
    layout.plane_dim1 = static_cast<int64>(layout.y);
    layout.plane_dim2 = static_cast<int64>(layout.z);
    layout.fixed_count = layout.x;
  }
  auto xyResult = CheckedSliceProduct(layout.x, layout.y, maskName);
  if(xyResult.invalid())
  {
    return ConvertInvalidResult<IdentifySampleSliceLayout>(std::move(xyResult));
  }
  layout.xy_values = xyResult.value();
  auto volumeResult = CheckedSliceProduct(layout.xy_values, layout.z, maskName);
  if(volumeResult.invalid())
  {
    return ConvertInvalidResult<IdentifySampleSliceLayout>(std::move(volumeResult));
  }
  auto volumeBytesResult = CheckedSliceProduct(volumeResult.value(), elementBytes, maskName);
  if(volumeBytesResult.invalid())
  {
    return ConvertInvalidResult<IdentifySampleSliceLayout>(std::move(volumeBytesResult));
  }
  auto planeResult = CheckedSliceProduct(static_cast<usize>(layout.plane_dim1), static_cast<usize>(layout.plane_dim2), maskName);
  if(planeResult.invalid())
  {
    return ConvertInvalidResult<IdentifySampleSliceLayout>(std::move(planeResult));
  }
  layout.plane_values = planeResult.value();
  if(layout.plane_values > static_cast<usize>(std::numeric_limits<int64>::max()) || layout.plane_dim1 > std::numeric_limits<int64>::max() / 2)
  {
    return MakeErrorResult<IdentifySampleSliceLayout>(-45464, fmt::format("Identify Sample mask '{}': plane {} * {} must fit {} values, and its first dimension must not exceed {} for two label rows.",
                                                                          maskName, layout.plane_dim1, layout.plane_dim2, std::numeric_limits<int64>::max(), std::numeric_limits<int64>::max() / 2));
  }
  auto planeBytesResult = CheckedSliceProduct(layout.plane_values, elementBytes, maskName);
  if(planeBytesResult.invalid())
  {
    return ConvertInvalidResult<IdentifySampleSliceLayout>(std::move(planeBytesResult));
  }
  layout.plane_bytes = planeBytesResult.value();
  auto xyBytesResult = CheckedSliceProduct(layout.xy_values, elementBytes, maskName);
  if(xyBytesResult.invalid())
  {
    return ConvertInvalidResult<IdentifySampleSliceLayout>(std::move(xyBytesResult));
  }
  const usize allocationBound = static_cast<usize>(std::numeric_limits<std::ptrdiff_t>::max());
  if(layout.plane_bytes > allocationBound ||
     (plane != IdentifySampleSliceBySliceFunctor::Plane::XY && plane != IdentifySampleSliceBySliceFunctor::Plane::XZ && xyBytesResult.value() > allocationBound))
  {
    return MakeErrorResult<IdentifySampleSliceLayout>(-45465, fmt::format("Identify Sample mask '{}': plane buffer {} bytes or XY buffer {} bytes exceeds the allocation bound {} bytes.", maskName,
                                                                          layout.plane_bytes, xyBytesResult.value(), allocationBound));
  }
  auto labelCountResult = CheckedSliceProduct(usize{2}, static_cast<usize>(layout.plane_dim1), maskName);
  if(labelCountResult.invalid())
  {
    return ConvertInvalidResult<IdentifySampleSliceLayout>(std::move(labelCountResult));
  }
  auto labelBytesResult = CheckedSliceProduct(labelCountResult.value(), sizeof(int64), maskName);
  if(labelBytesResult.invalid())
  {
    return ConvertInvalidResult<IdentifySampleSliceLayout>(std::move(labelBytesResult));
  }
  const usize labelBound = std::vector<int64>().max_size();
  if(labelCountResult.value() > labelBound)
  {
    return MakeErrorResult<IdentifySampleSliceLayout>(-45465, fmt::format("Identify Sample mask '{}': two label rows of {} values ({} bytes) exceed the allocation bound {} values.", maskName,
                                                                          labelCountResult.value(), labelBytesResult.value(), labelBound));
  }
  return {layout};
}

/**
 * @enum DeferredSlicePhase
 * @brief Identifies an operation whose failure follows completed planes.
 */
enum class DeferredSlicePhase
{
  ReportPlane,   ///< Formats or sends the current Slice message.
  ClassifyPlane, ///< Runs the unchanged per-plane CCL.
  ReadPrefix,    ///< Reads an XY slice for completed-plane publication.
  WritePrefix    ///< Writes an XY slice with completed planes.
};

/**
 * @struct DeferredSliceFailureLocation
 * @brief Stores failure context without formatting while an exception is captured.
 */
struct DeferredSliceFailureLocation
{
  DeferredSlicePhase phase = DeferredSlicePhase::ClassifyPlane;
  usize plane_index = 0;
  usize first_completed_plane = 0;
  usize completed_plane_count = 0;
  std::optional<usize> commit_z;
};

/**
 * @brief Converts an exception only when a plane step and its prefix publication both fail.
 * @param failure Captured non-null exception.
 * @param maskName Identifies the selected mask.
 * @param location Records the failed operation and its actual indices.
 * @return Owned diagnostic with the existing filter exception classification.
 * @note Diagnostic allocation can throw; the caller retains both original failures.
 */
Result<> MakeDeferredSliceExceptionResult(const std::exception_ptr& failure, std::string_view maskName, const DeferredSliceFailureLocation& location)
{
  std::string context;
  if(location.phase == DeferredSlicePhase::ReportPlane || location.phase == DeferredSlicePhase::ClassifyPlane)
  {
    context = fmt::format("{} {}", location.phase == DeferredSlicePhase::ReportPlane ? "reporting plane" : "classifying plane", location.plane_index);
  }
  else
  {
    const char* phasePtr = location.phase == DeferredSlicePhase::ReadPrefix ? "reading completed prefix" : "writing completed prefix";
    context = fmt::format("{} starting at plane {} with {} planes at Z {}", phasePtr, location.first_completed_plane, location.completed_plane_count, location.commit_z.value());
  }
  try
  {
    std::rethrow_exception(failure);
  } catch(const std::bad_alloc&)
  {
    return MakeErrorResult(-272, fmt::format("Identify Sample mask '{}': allocation failure while {}.", maskName, context));
  } catch(const std::exception& exception)
  {
    return MakeErrorResult(-2, fmt::format("Identify Sample mask '{}': exception while {}: {}", maskName, context, exception.what()));
  } catch(...)
  {
    return MakeErrorResult(-2, fmt::format("Identify Sample mask '{}': nonstandard exception while {}.", maskName, context));
  }
}

/**
 * @struct IdentifySampleSliceCCLFunctor
 * @brief Dispatches bounded slice-by-slice CCL by mask value type.
 */
struct IdentifySampleSliceCCLFunctor
{
  /**
   * @brief Classifies planes serially and groups YZ transfers within admitted extra memory.
   * @tparam T Mask value type.
   * @param imageGeom Image geometry that supplies dimensions.
   * @param maskArray Mask array modified in place.
   * @param fillHoles True to fill non-boundary bad components.
   * @param plane Selected plane orientation.
   * @param messageHandler Receives slice progress messages.
   * @param shouldCancel Cancellation flag.
   * @return Bulk-I/O, CCL, or cancellation result; combined failures retain primary-first order.
   * @note A lone exception propagates unchanged. Diagnostic assembly failure preserves the original primary and can lose secondary detail.
   *
   * XY transfers whole planes; XZ transfers rows. YZ groups at most eight planes
   * and publishes only completed planes through fresh XY reads. The reservation
   * covers extra YZ values, not the original carriers, CCL records, or backend memory.
   * For an out-of-core mask the first YZ batch holds one plane and no extra-plane
   * reservation, so the first mask write never competes with the extra planes.
   */
  template <typename T>
  Result<> operator()(const ImageGeom* imageGeom, IDataArray* maskArray, bool fillHoles, IdentifySampleSliceBySliceFunctor::Plane plane, const IFilter::MessageHandler& messageHandler,
                      const std::atomic_bool& shouldCancel) const
  {
    if(shouldCancel)
    {
      return {};
    }
    auto& store = maskArray->template getIDataStoreRefAs<AbstractDataStore<T>>();
    const bool allowInMemoryFallback = store.getStoreType() != IDataStore::StoreType::OutOfCore;
    const auto maskName = maskArray->getName();
    auto layoutResult = MakeIdentifySampleSliceLayout(imageGeom->getDimensions(), plane, sizeof(T), maskName);
    if(layoutResult.invalid())
    {
      return ConvertResult(std::move(layoutResult));
    }
    const auto& layout = layoutResult.value();
    if(layout.fixed_count == 0)
    {
      return {};
    }
    constexpr usize k_MaxYzBatchPlanes = 8;
    const bool isYz = plane != IdentifySampleSliceBySliceFunctor::Plane::XY && plane != IdentifySampleSliceBySliceFunctor::Plane::XZ;
    if(isYz && layout.plane_bytes != 0)
    {
      const usize maximumExtras = std::min(k_MaxYzBatchPlanes - 1, layout.fixed_count - 1);
      auto extraValuesResult = CheckedSliceProduct(maximumExtras, layout.plane_values, maskName);
      if(extraValuesResult.invalid())
      {
        return ConvertResult(std::move(extraValuesResult));
      }
      auto extraBytesResult = CheckedSliceProduct(extraValuesResult.value(), sizeof(T), maskName);
      if(extraBytesResult.invalid())
      {
        return ConvertResult(std::move(extraBytesResult));
      }
      if(extraBytesResult.value() > static_cast<usize>(std::numeric_limits<std::ptrdiff_t>::max()))
      {
        return MakeErrorResult(-45465, fmt::format("Identify Sample mask '{}': {} extra planes * {} bytes exceeds the allocation bound {} bytes.", maskName, maximumExtras, layout.plane_bytes,
                                                   std::numeric_limits<std::ptrdiff_t>::max()));
      }
    }
#if SIMPLNX_BUILD_TESTS
    IdentifySampleCarrierObservation planeObservation(maskArray, false, sizeof(T));
#endif
    auto planeBuffer = std::make_unique<T[]>(layout.plane_values);
#if SIMPLNX_BUILD_TESTS
    planeObservation.acquired(layout.plane_values);
#endif

    if(plane == IdentifySampleSliceBySliceFunctor::Plane::XY || plane == IdentifySampleSliceBySliceFunctor::Plane::XZ)
    {
      ThrottledMessageHandler progressThrottle(messageHandler);
      progressThrottle.reset(layout.fixed_count, "Identifying Sample Slices");
      for(usize fixed = 0; fixed < layout.fixed_count; ++fixed)
      {
        if(shouldCancel)
        {
          return {};
        }
        if(plane == IdentifySampleSliceBySliceFunctor::Plane::XY)
        {
          auto readResult = NX_IDENTIFY_SAMPLE_SLICE_READ(maskArray, store, fixed * layout.plane_values, nonstd::span<T>(planeBuffer.get(), layout.plane_values));
          if(readResult.invalid())
          {
            return readResult;
          }
        }
        else
        {
          for(usize z = 0; z < layout.z; ++z)
          {
            auto readResult = NX_IDENTIFY_SAMPLE_SLICE_READ(maskArray, store, (z * layout.xy_values) + (fixed * layout.x), nonstd::span<T>(planeBuffer.get() + (z * layout.x), layout.x));
            if(readResult.invalid())
            {
              return readResult;
            }
          }
        }
        auto identifyResult = IdentifyPlane(planeBuffer.get(), layout.plane_dim1, layout.plane_dim2, fillHoles, allowInMemoryFallback, shouldCancel);
        if(identifyResult.invalid())
        {
          return identifyResult;
        }
        if(shouldCancel)
        {
          return {};
        }
        if(plane == IdentifySampleSliceBySliceFunctor::Plane::XY)
        {
          auto writeResult = NX_IDENTIFY_SAMPLE_SLICE_WRITE(maskArray, store, fixed * layout.plane_values, nonstd::span<const T>(planeBuffer.get(), layout.plane_values));
          if(writeResult.invalid())
          {
            return writeResult;
          }
        }
        else
        {
          for(usize z = 0; z < layout.z; ++z)
          {
            auto writeResult = NX_IDENTIFY_SAMPLE_SLICE_WRITE(maskArray, store, (z * layout.xy_values) + (fixed * layout.x), nonstd::span<const T>(planeBuffer.get() + (z * layout.x), layout.x));
            if(writeResult.invalid())
            {
              return writeResult;
            }
          }
        }
        progressThrottle.updateCount(fixed + 1);
      }
      return {};
    }

#if SIMPLNX_BUILD_TESTS
    IdentifySampleCarrierObservation xyObservation(maskArray, true, sizeof(T));
#endif
    auto zBuffer = std::make_unique<T[]>(layout.xy_values);
#if SIMPLNX_BUILD_TESTS
    xyObservation.acquired(layout.xy_values);
#endif
    auto& budget = CacheMemoryBudgetManager::Instance();
    // The first write to an out-of-core mask can need its own working reservation, for example to create a
    // writable copy of a read-only imported source. Publish the first batch without extra planes so that this
    // reservation never competes with them, then group later batches.
    bool extraPlanesAllowed = store.getStoreType() != IDataStore::StoreType::OutOfCore;
    for(usize batchStart = 0; batchStart < layout.fixed_count;)
    {
      if(shouldCancel)
      {
        return {};
      }
      const usize remaining = layout.fixed_count - batchStart;
      const usize maxExtra = layout.plane_bytes == 0 || !extraPlanesAllowed ? 0 : std::min(k_MaxYzBatchPlanes - 1, remaining - 1);
      // The maximum request was checked before any carrier allocation.
      const usize requestedBytes = maxExtra * layout.plane_bytes;
#if SIMPLNX_BUILD_TESTS
      usize retainedBytes = 0;
      bool reservationConstructed = false;
      ObserveIdentifySampleSlice(maskArray, IdentifySampleSliceEventForTesting::ExtraBytesRequested, requestedBytes, 1, true);
      // Admission can throw before a token exists. Report only an actual token's destruction.
      const auto reservationObservation = MakeScopeGuard([&]() noexcept {
        if(reservationConstructed)
        {
          ObserveIdentifySampleSlice(maskArray, IdentifySampleSliceEventForTesting::ExtraReservationReleased, retainedBytes, 1, true);
        }
      });
#endif
      auto reservation = budget.reserveWorkingMemory(static_cast<uint64>(requestedBytes));
#if SIMPLNX_BUILD_TESTS
      reservationConstructed = true;
#endif
      const uint64 grantedBytes = reservation.sizeBytes();
#if SIMPLNX_BUILD_TESTS
      ObserveIdentifySampleSlice(maskArray, IdentifySampleSliceEventForTesting::ExtraBytesGranted, static_cast<usize>(grantedBytes), 1, true);
#endif
      const usize extras = layout.plane_bytes == 0 ? 0 : static_cast<usize>(std::min<uint64>(maxExtra, grantedBytes / layout.plane_bytes));
      // The checked request bounds both products because extras cannot exceed maxExtra.
      const usize allocatedBytes = extras * layout.plane_bytes;
      const usize extraValues = extras * layout.plane_values;
      reservation.shrinkTo(static_cast<uint64>(allocatedBytes));
#if SIMPLNX_BUILD_TESTS
      retainedBytes = allocatedBytes;
      ObserveIdentifySampleSlice(maskArray, IdentifySampleSliceEventForTesting::ExtraBytesRetained, allocatedBytes, 1, true);
      usize ownedExtraValues = 0;
      // Values die before their release event, and the token outlives both.
      const auto extraObservation = MakeScopeGuard([&]() noexcept {
        if(ownedExtraValues != 0)
        {
          ObserveIdentifySampleSlice(maskArray, IdentifySampleSliceEventForTesting::ExtraPlanesReleased, ownedExtraValues, sizeof(T), true);
        }
      });
#endif
      std::unique_ptr<T[]> extraPlanes;
      if(extras != 0)
      {
#if SIMPLNX_BUILD_TESTS
        if(IdentifySampleExtraAllocationControl.before_allocate != nullptr)
        {
          IdentifySampleExtraAllocationControl.before_allocate(IdentifySampleExtraAllocationControl.context, maskArray, extraValues);
        }
#endif
        extraPlanes = std::make_unique<T[]>(extraValues);
#if SIMPLNX_BUILD_TESTS
        ownedExtraValues = extraValues;
        ObserveIdentifySampleSlice(maskArray, IdentifySampleSliceEventForTesting::ExtraPlanesAllocated, extraValues, sizeof(T), true);
#endif
      }
      std::array<T*, k_MaxYzBatchPlanes> planePointers{};
      planePointers[0] = planeBuffer.get();
      for(usize p = 1; p <= extras; ++p)
      {
        planePointers[p] = extraPlanes.get() + (p - 1) * layout.plane_values;
      }
      const usize width = 1 + extras;
#if SIMPLNX_BUILD_TESTS
      ObserveIdentifySampleSlice(maskArray, IdentifySampleSliceEventForTesting::BatchWidth, width, 1, true);
#endif
      for(usize z = 0; z < layout.z; ++z)
      {
        if(shouldCancel)
        {
          return {};
        }
        auto readResult = NX_IDENTIFY_SAMPLE_SLICE_READ(maskArray, store, z * layout.xy_values, nonstd::span<T>(zBuffer.get(), layout.xy_values));
        if(readResult.invalid())
        {
          return readResult;
        }
        for(usize y = 0; y < layout.y; ++y)
        {
          for(usize p = 0; p < width; ++p)
          {
            planePointers[p][(z * layout.y) + y] = zBuffer[(y * layout.x) + batchStart + p];
          }
        }
      }

      usize completedPlaneCount = 0;
      Result<> primaryResult;
      std::exception_ptr primaryException;
      DeferredSliceFailureLocation primaryLocation;
      bool terminal = false;
      for(usize p = 0; p < width; ++p)
      {
        if(shouldCancel)
        {
          terminal = true;
          break;
        }
        primaryLocation = {
            .phase = DeferredSlicePhase::ReportPlane, .plane_index = batchStart + p, .first_completed_plane = batchStart, .completed_plane_count = completedPlaneCount, .commit_z = std::nullopt};
        try
        {
          // Keep this callback inside the guard so a failure still publishes the completed prefix.
          messageHandler.sendProgressCount("Identifying Sample Slices", batchStart + p, layout.fixed_count);
          primaryLocation.phase = DeferredSlicePhase::ClassifyPlane;
          auto planeResult = IdentifyPlane(planePointers[p], layout.plane_dim1, layout.plane_dim2, fillHoles, allowInMemoryFallback, shouldCancel);
          if(planeResult.invalid())
          {
            primaryResult = std::move(planeResult);
            terminal = true;
            break;
          }
          if(shouldCancel)
          {
            terminal = true;
            break;
          }
          ++completedPlaneCount;
        } catch(...)
        {
          primaryException = std::current_exception();
          terminal = true;
          break;
        }
      }

      Result<> commitResult;
      std::exception_ptr commitException;
      DeferredSliceFailureLocation commitLocation;
      // A completed prefix must finish its publication attempt even after cancellation.
      for(usize z = 0; completedPlaneCount != 0 && z < layout.z; ++z)
      {
        commitLocation = {.phase = DeferredSlicePhase::ReadPrefix, .plane_index = 0, .first_completed_plane = batchStart, .completed_plane_count = completedPlaneCount, .commit_z = z};
        try
        {
          auto readResult = NX_IDENTIFY_SAMPLE_SLICE_READ(maskArray, store, z * layout.xy_values, nonstd::span<T>(zBuffer.get(), layout.xy_values));
          if(readResult.invalid())
          {
            commitResult = std::move(readResult);
            break;
          }
          for(usize y = 0; y < layout.y; ++y)
          {
            for(usize p = 0; p < completedPlaneCount; ++p)
            {
              zBuffer[(y * layout.x) + batchStart + p] = planePointers[p][(z * layout.y) + y];
            }
          }
          commitLocation.phase = DeferredSlicePhase::WritePrefix;
          auto writeResult = NX_IDENTIFY_SAMPLE_SLICE_WRITE(maskArray, store, z * layout.xy_values, nonstd::span<const T>(zBuffer.get(), layout.xy_values));
          if(writeResult.invalid())
          {
            commitResult = std::move(writeResult);
            break;
          }
        } catch(...)
        {
          commitException = std::current_exception();
          break;
        }
      }

      const bool primaryFailed = primaryException != nullptr || primaryResult.invalid();
      const bool commitFailed = commitException != nullptr || commitResult.invalid();
      if(primaryFailed && commitFailed)
      {
        try
        {
#if SIMPLNX_BUILD_TESTS
          if(IdentifySampleDiagnosticControl.before_aggregate != nullptr)
          {
            IdentifySampleDiagnosticControl.before_aggregate(IdentifySampleDiagnosticControl.context, maskArray);
          }
#endif
          // Preserve both original carriers until all diagnostic allocation succeeds.
          Result<> first = primaryException ? MakeDeferredSliceExceptionResult(primaryException, maskName, primaryLocation) : primaryResult;
          Result<> second = commitException ? MakeDeferredSliceExceptionResult(commitException, maskName, commitLocation) : commitResult;
          return MergeResults(std::move(first), std::move(second));
        } catch(...)
        {
          if(primaryException)
          {
            std::rethrow_exception(primaryException);
          }
          return primaryResult;
        }
      }
      if(primaryException)
      {
        std::rethrow_exception(primaryException);
      }
      if(primaryResult.invalid())
      {
        return primaryResult;
      }
      if(commitException)
      {
        std::rethrow_exception(commitException);
      }
      if(commitResult.invalid())
      {
        return commitResult;
      }
      if(terminal || shouldCancel)
      {
        return {};
      }
      // A completed batch published its planes, so the first mask write has finished.
      extraPlanesAllowed = true;
      batchStart += width;
    }
    messageHandler.sendProgressCount("Identifying Sample Slices", layout.fixed_count, layout.fixed_count);
    return {};
  }
};

/**
 * @struct IdentifySampleCCLFunctor
 * @brief Runs full-volume bounded CCL and replay by mask value type.
 */
struct IdentifySampleCCLFunctor
{
  /**
   * @brief Retains the largest sample and optionally fills interior holes.
   * @tparam T Mask value type.
   * @param imageGeom Image geometry that supplies dimensions.
   * @param goodVoxelsPtr Mask array modified in place.
   * @param fillHoles True to fill non-boundary bad components.
   * @param messageHandler Receives progress messages.
   * @param shouldCancel Cancellation flag.
   * @return CCL, replay, root-flag, bulk-I/O, or cancellation result.
   *
   * The function discovers good components, replays to remove non-sample roots,
   * then optionally identifies boundary-connected bad roots before filling holes.
   */
  template <typename T>
  Result<> operator()(const ImageGeom* imageGeom, IDataArray* goodVoxelsPtr, bool fillHoles, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel)
  {
    auto& goodVoxels = goodVoxelsPtr->template getIDataStoreRefAs<AbstractDataStore<T>>();

    SizeVec3Type udims = imageGeom->getDimensions();
    const int64 dimX = static_cast<int64>(udims[0]);
    const int64 dimY = static_cast<int64>(udims[1]);
    const int64 dimZ = static_cast<int64>(udims[2]);

    messageHandler.sendInfoMessage("Identifying the largest connected sample");
    auto goodCondition = [](const T* data, usize inSlice) -> bool { return static_cast<bool>(data[inSlice]); };
    auto cclResult = RunForwardCcl<T>(goodVoxels, dimX, dimY, dimZ, goodCondition, shouldCancel);
    if(cclResult.invalid())
    {
      return ConvertResult(std::move(cclResult));
    }

    if(shouldCancel || cclResult.value().largest_root == 0)
    {
      return {};
    }

    messageHandler.sendInfoMessage("Removing voxels outside the largest sample");
    const uint64 largestRoot = cclResult.value().largest_root;
    auto replayGoodResult = ReplayForwardCcl<T>(
        goodVoxels, dimX, dimY, dimZ, *cclResult.value().equivalences, goodCondition,
        [&largestRoot](T* data, usize inSlice, uint64 root, usize /*x*/, usize /*y*/, usize /*z*/) -> Result<bool> {
          if(root != largestRoot)
          {
            data[inSlice] = static_cast<T>(false);
            return {true};
          }
          return {false};
        },
        shouldCancel);
    if(replayGoodResult.invalid())
    {
      return replayGoodResult;
    }

    if(shouldCancel)
    {
      return {};
    }

    if(fillHoles)
    {
      messageHandler.sendInfoMessage("Identifying holes in the sample");
      auto holeCondition = [](const T* data, usize inSlice) -> bool { return !static_cast<bool>(data[inSlice]); };
      auto holeCCL = RunForwardCcl<T>(goodVoxels, dimX, dimY, dimZ, holeCondition, shouldCancel);
      if(holeCCL.invalid())
      {
        return ConvertResult(std::move(holeCCL));
      }

      if(shouldCancel)
      {
        return {};
      }

      messageHandler.sendInfoMessage("Identifying background connected to the image boundary");
      const bool allowInMemoryFallback = goodVoxels.getStoreType() != IDataStore::StoreType::OutOfCore;
      auto boundaryRootsResult = ExternalRootFlags::Create(holeCCL.value().next_label, allowInMemoryFallback);
      if(boundaryRootsResult.invalid())
      {
        return ConvertResult(std::move(boundaryRootsResult));
      }
      auto boundaryRoots = std::move(boundaryRootsResult.value());
      auto boundaryResult = ReplayForwardCcl<T>(
          goodVoxels, dimX, dimY, dimZ, *holeCCL.value().equivalences, holeCondition,
          [&boundaryRoots, dimX, dimY, dimZ, &shouldCancel](T* /*data*/, usize /*inSlice*/, uint64 root, usize x, usize y, usize z) -> Result<bool> {
            // Ignore collapsed axes, as BFS does, but keep a lone bad voxel outside hole filling.
            if((dimX == 1 && dimY == 1 && dimZ == 1) || (dimX > 1 && (x == 0 || x == static_cast<usize>(dimX - 1))) || (dimY > 1 && (y == 0 || y == static_cast<usize>(dimY - 1))) ||
               (dimZ > 1 && (z == 0 || z == static_cast<usize>(dimZ - 1))))
            {
              auto markResult = boundaryRoots->mark(root, shouldCancel);
              if(markResult.invalid())
              {
                return ConvertInvalidResult<bool>(std::move(markResult));
              }
            }
            return {false};
          },
          shouldCancel);
      if(boundaryResult.invalid())
      {
        return boundaryResult;
      }
      auto flushResult = boundaryRoots->flush(shouldCancel);
      if(flushResult.invalid())
      {
        return flushResult;
      }

      if(shouldCancel)
      {
        return {};
      }

      messageHandler.sendInfoMessage("Filling enclosed holes");
      auto fillResult = ReplayForwardCcl<T>(
          goodVoxels, dimX, dimY, dimZ, *holeCCL.value().equivalences, holeCondition,
          [&boundaryRoots, &shouldCancel](T* data, usize inSlice, uint64 root, usize /*x*/, usize /*y*/, usize /*z*/) -> Result<bool> {
            auto markedResult = boundaryRoots->isMarked(root, shouldCancel);
            if(markedResult.invalid())
            {
              return ConvertInvalidResult<bool>(std::move(markedResult));
            }
            if(!markedResult.value())
            {
              data[inSlice] = static_cast<T>(true);
              return {true};
            }
            return {false};
          },
          shouldCancel);
      if(fillResult.invalid())
      {
        return fillResult;
      }
    }
    return {};
  }
};
} // namespace

IdentifySampleCCL::IdentifySampleCCL(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, const IdentifySampleInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

Result<> IdentifySampleCCL::operator()()
{
  auto* inputDataPtr = m_DataStructure.getDataAs<IDataArray>(m_InputValues->mask_array_path);
  const auto* imageGeomPtr = m_DataStructure.getDataAs<ImageGeom>(m_InputValues->input_image_geometry_path);

  if(m_InputValues->slice_by_slice)
  {
    return ExecuteDataFunction(IdentifySampleSliceCCLFunctor{}, inputDataPtr->getDataType(), imageGeomPtr, inputDataPtr, m_InputValues->fill_holes,
                               static_cast<IdentifySampleSliceBySliceFunctor::Plane>(m_InputValues->slice_by_slice_plane_index), m_MessageHandler, m_ShouldCancel);
  }

  return ExecuteDataFunction(IdentifySampleCCLFunctor{}, inputDataPtr->getDataType(), imageGeomPtr, inputDataPtr, m_InputValues->fill_holes, m_MessageHandler, m_ShouldCancel);

  return {};
}

#undef NX_IDENTIFY_SAMPLE_SLICE_READ
#undef NX_IDENTIFY_SAMPLE_SLICE_WRITE
