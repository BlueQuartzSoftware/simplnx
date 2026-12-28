#include "ComputeArrayHistogramByFeature.hpp"

#include "simplnx/Common/Uuid.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/IDataStoreWritePreparation.hpp"
#include "simplnx/DataStructure/IO/Generic/IExternalSort.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/Histogram/HistogramBins.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageTransferResult.hpp"
#include "simplnx/Utilities/MemoryUtilities.hpp"

#include <fmt/format.h>
#include <nonstd/span.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <vector>

using namespace nx::core;
namespace fs = std::filesystem;
namespace
{
constexpr usize k_Page = 65536;
constexpr uint64 k_Fixed = 64ULL * 1024;
constexpr int32 k_RowLimit = -23815;
constexpr int32 k_ShortRead = -23811;
constexpr int32 k_WorkingMemory = -23821;
constexpr int32 k_OutputOverflow = -23822;
constexpr int32 k_ResidentLimit = -23823;
constexpr int32 k_FileLimit = -23824;
constexpr int32 k_InvalidId = -23825;
constexpr int32 k_ListLimit = -23826;
constexpr int32 k_Allocation = -23827;
constexpr int32 k_TempLocation = -23828;
constexpr int32 k_TempRead = -23829;
constexpr int32 k_TempWrite = -23830;
constexpr int32 k_SortCount = -23831;
constexpr int32 k_NullProvider = -23832;
constexpr int32 k_StoreException = -23833;
constexpr int32 k_ModeOverflow = -23834;

using ReservationType = CacheMemoryBudgetManager::WorkingMemoryReservation;

uint64 AvailableMemory()
{
  const auto memory = memory_utilities::GetSystemMemoryInfo();
  return static_cast<uint64>(std::max(0.0, memory.total_gb - memory.used_gb) * 0x1p30);
}

struct Execution
{
  const std::atomic_bool& cancel;
  ThrottledMessageHandler& progress;
  Result<> status;
  // Created arrays and list buffers can outlive the pass over a single input.
  // Account for those results across the whole invocation.
  uint64 resident_remaining = AvailableMemory();
  std::vector<ReservationType> retained;

  bool admitResident(uint64 count, uint64 bytesEach)
  {
    if(bytesEach != 0 && count > resident_remaining / bytesEach)
    {
      return check(
          MakeErrorResult(k_ResidentLimit, fmt::format("The resident outputs need {} entries of {} bytes but only {} bytes remain. Reduce Number of Bins, renumber feature IDs or use disk storage.",
                                                       count, bytesEach, resident_remaining)));
    }
    resident_remaining -= count * bytesEach;
    return running();
  }

  bool retain(uint64 bytes)
  {
    auto grant = CacheMemoryBudgetManager::Instance().reserveWorkingMemory(bytes);
    if(!fits(bytes, grant.sizeBytes()))
    {
      return false;
    }
    retained.push_back(std::move(grant));
    return true;
  }
  bool running() const
  {
    return status.valid() && !cancel;
  }

  bool check(Result<>&& transfer)
  {
    image_processing::AccumulateTransferResult(status, std::move(transfer));
    return running();
  }

  bool fits(uint64 required, uint64 grant)
  {
    if(required > grant)
    {
      return check(MakeErrorResult(
          k_WorkingMemory,
          fmt::format("Feature histogram buffers need {} bytes but only {} bytes are available. Reduce Number of Bins, disable Calculate Modal Bin Ranges or increase the cache budget.", required,
                      grant)));
    }
    return running();
  }
};

usize FindRows(Execution& run, const AbstractDataStore<int32>& ids)
{
  const usize size = ids.getNumberOfTuples();
  if(size == 0 || !run.running())
  {
    return 0;
  }
  auto grant = CacheMemoryBudgetManager::Instance().reserveWorkingMemory(std::min(size, k_Page) * sizeof(int32));
  if(!run.fits(sizeof(int32), grant.sizeBytes()))
  {
    return 0;
  }
  std::vector<int32> page(grant.sizeBytes() / sizeof(int32));
  int32 maximum = -1;
  run.progress.reset(size, "Finding feature IDs");
  for(usize offset = 0; offset < size;)
  {
    const usize count = std::min(size - offset, page.size());
    if(!run.running() || !run.check(ids.copyIntoBuffer(offset, {page.data(), count})))
    {
      return 0;
    }
    maximum = std::max(maximum, *std::max_element(page.data(), page.data() + count));
    offset += count;
    run.progress.incrementPercent(count);
  }
  return maximum < 0 ? 0 : static_cast<usize>(maximum) + 1;
}

struct Outputs
{
  UInt64ArrayType& counts;
  Float64ArrayType& ranges;
  UInt64ArrayType& winners;
  NeighborList<float64>* modes;

  bool prepare(Execution& run, usize rows, usize bins) const
  {
    if(modes != nullptr && rows > static_cast<usize>(std::numeric_limits<int32>::max()))
    {
      return run.check(MakeErrorResult(k_RowLimit, fmt::format("The modal list needs {} rows, above its Int32 limit. Renumber the feature IDs or disable Calculate Modal Bin Ranges.", rows)));
    }
    constexpr uint64 k_MaxBytes = std::numeric_limits<usize>::max();
    const uint64 rowBytes = static_cast<uint64>(bins) * 24 + 16;
    if(rows > k_MaxBytes / rowBytes)
    {
      return run.check(
          MakeErrorResult(k_OutputOverflow, fmt::format("The byte count for {} feature rows of {} bins exceeds the platform limit. Reduce Number of Bins or renumber the feature IDs.", rows, bins)));
    }
    if(rows != 0 && !run.fits(k_Fixed + rowBytes - 16, CacheMemoryBudgetManager::Instance().maximumWorkingMemoryBytes()))
    {
      return false;
    }
    // The output actions have no data yet. Admit the combined resident allocations before growing any one of them.
    uint64 resident = 0;
    for(auto* outputPtr : std::array<IDataArray*, 3>{&counts, &ranges, &winners})
    {
      if(!IsOutOfCore(*outputPtr))
      {
        resident += outputPtr->getNumberOfComponents() * sizeof(uint64);
      }
    }

    const bool diskList = modes != nullptr && IsOutOfCore(*modes);
    // A list store can retain every row, plus size and offset tables during
    // transfer. Allow space for per-row allocation bookkeeping even for gaps.
    constexpr uint64 k_ListRowBytes = sizeof(std::vector<float64>) + 2 * sizeof(uint64) + sizeof(int32) + 32;
    const uint64 listMetadata = rows * k_ListRowBytes + 2 * sizeof(uint64);
    if(modes != nullptr && !diskList)
    {
      resident += k_ListRowBytes;
    }
    if(!run.admitResident(rows, resident))
    {
      return false;
    }
    if(diskList && rows != 0)
    {
      // Check the capacity before changing any shape. Take the actual grant
      // only after destination preparation so it cannot block that operation.
      auto& manager = CacheMemoryBudgetManager::Instance();
      const uint64 limit = manager.maximumWorkingMemoryBytes();
      if(!run.fits(listMetadata, limit - std::min(limit, manager.reservedWorkingMemoryBytes())))
      {
        return false;
      }
    }
    for(auto* outputPtr : std::array<IDataArray*, 3>{&counts, &ranges, &winners})
    {
      if(!run.running() || !run.check(outputPtr->resizeTuples({rows})))
      {
        return false;
      }
    }
    if(rows != 0)
    {
      for(auto* outputPtr : std::array<IDataArray*, 3>{&counts, &ranges, &winners})
      {
        if(!run.running() || !run.check(PrepareStoreForWrite(outputPtr->getIDataStoreRef())))
        {
          return false;
        }
      }
      if(diskList && !run.retain(listMetadata))
      {
        return false;
      }
    }
    if(modes != nullptr && (!run.running() || !run.check(modes->resizeTuples({rows}))))
    {
      return false;
    }
    return rows != 0;
  }
};
struct Input
{
  const IDataArray& values;
  const Int32ArrayType& ids;
  const IDataArray* mask = nullptr;
  usize rows = 0;
  usize bins = 0;
  const ComputeArrayHistogramByFeatureInputValues& settings;
  uint64 excluded = 0;
};

// Pages are measured in scalars. The first and last tuple may each be partial.
template <class T, class VisitorT>
void Visit(Execution& run, const Input& input, usize capacity, const VisitorT& visit)
{
  const auto& values = input.values.getIDataStoreRefAs<AbstractDataStore<T>>();
  const auto& ids = input.ids.getDataStoreRef();
  const usize components = values.getNumberOfComponents();
  std::vector<T> page(capacity);
  std::vector<int32> features(capacity);
  const bool boolean = input.mask != nullptr && input.mask->getDataType() == DataType::boolean;
  std::unique_ptr<bool[]> flags;
  std::vector<uint8> bytes;
  if(boolean)
  {
    flags = std::make_unique<bool[]>(capacity);
  }
  else if(input.mask != nullptr)
  {
    bytes.resize(capacity);
  }
  const usize size = values.getSize();
  run.progress.reset(size, "Reading feature values");
  for(usize offset = 0; offset < size && run.running();)
  {
    const usize count = std::min(size - offset, capacity);
    const usize first = offset / components;
    const usize tuples = (offset + count - 1) / components - first + 1;
    if(!run.check(values.copyIntoBuffer(offset, {page.data(), count})) || !run.check(ids.copyIntoBuffer(first, {features.data(), tuples})))
    {
      return;
    }
    if(input.mask != nullptr)
    {
      auto result = boolean ? input.mask->getIDataStoreRefAs<AbstractDataStore<bool>>().copyIntoBuffer(first, {flags.get(), tuples}) :
                              input.mask->getIDataStoreRefAs<AbstractDataStore<uint8>>().copyIntoBuffer(first, {bytes.data(), tuples});
      if(!run.check(std::move(result)))
      {
        return;
      }
    }
    for(usize i = 0; i < count; ++i)
    {
      const usize tuple = (offset + i) / components - first;
      if(input.mask != nullptr && !(boolean ? flags[tuple] : bytes[tuple] != 0))
      {
        continue;
      }
      const int32 id = features[tuple];
      if(id <= 0 || !std::isfinite(page[i]))
      {
        continue;
      }
      if(static_cast<usize>(id) >= input.rows)
      {
        run.check(MakeErrorResult(k_InvalidId,
                                  fmt::format("Feature ID {} exceeds the {} rows discovered for '{}'. Check that the IDs did not change during execution.", id, input.rows, input.ids.getName())));
        return;
      }
      if(!visit(id, page[i]))
      {
        return;
      }
    }
    offset += count;
    run.progress.incrementPercent(count);
  }
}

template <class T>
struct Domain
{
  histogram::BinDefinition definition;
  histogram::PreparedBins<T> prepared;

  bool build(Execution& run, const Input& input, const histogram::Extent& extent, usize edgeBudget)
  {
    const auto range = input.settings.user_defined_range ? histogram::Range::Custom(input.settings.min_range, input.settings.max_range) : histogram::Range::Automatic(extent);
    auto bins = histogram::MakeBins(range, input.settings.number_of_bins, run.cancel, edgeBudget);
    if(bins.valid())
    {
      definition = std::move(bins.value());
    }
    if(!run.check(ConvertResult(std::move(bins))) || !run.fits(definition.storageBytes(), edgeBudget))
    {
      return false;
    }
    const usize cutBudget = sizeof(T) == 1 ? 0 : edgeBudget - definition.storageBytes();
    auto classifier = histogram::Prepare<T>(definition, cutBudget, run.cancel);
    if(classifier.valid())
    {
      prepared = std::move(classifier.value());
    }
    return run.check(ConvertResult(std::move(classifier))) && run.fits(definition.storageBytes() + prepared.storageBytes(), edgeBudget);
  }

  // A single custom domain serves every feature. Only this domain can hold a
  // byte table, and only after mandatory buffers have been admitted.
  bool accelerateBytes(Execution& run, ReservationType& grant)
  {
    if constexpr(std::is_same_v<T, uint8> || std::is_same_v<T, int8>)
    {
      constexpr usize k_TableBytes = 256 * sizeof(int32);
      grant = CacheMemoryBudgetManager::Instance().tryReserveWorkingMemoryWithoutEviction(k_TableBytes);
      if(grant.sizeBytes() == k_TableBytes)
      {
        auto classifier = histogram::Prepare<T>(definition, k_TableBytes, run.cancel);
        if(classifier.valid())
        {
          prepared = std::move(classifier.value());
        }
        return run.check(ConvertResult(std::move(classifier))) && run.fits(prepared.storageBytes(), grant.sizeBytes());
      }
    }
    return run.running();
  }
};

// Serial publication preserves completed prefixes and stops at the first failed transfer.
bool Publish(Execution& run, const Outputs& output, usize row, nonstd::span<const uint64> counts, const histogram::BinDefinition* definition, std::vector<float64>& ranges)
{
  const usize offset = row * counts.size();
  for(usize i = 0; i < counts.size(); ++i)
  {
    if(i % 4096 == 0 && !run.running())
    {
      return false;
    }
    const auto bounds = definition != nullptr ? definition->pair(i) : std::pair{std::numeric_limits<float64>::quiet_NaN(), std::numeric_limits<float64>::quiet_NaN()};
    ranges[2 * i] = bounds.first;
    ranges[2 * i + 1] = bounds.second;
  }
  const auto winner = histogram::FirstMaximum(counts, run.cancel);
  return run.running() && run.check(output.counts.getDataStoreRef().copyFromBuffer(offset, counts)) &&
         run.check(output.ranges.getDataStoreRef().copyFromBuffer(2 * offset, {ranges.data(), ranges.size()})) &&
         run.check(output.winners.getDataStoreRef().copyFromBuffer(2 * row, {winner.data(), winner.size()}));
}

// Keep only a bounded set of counters. When all rows fit, the common mode-disabled
// case needs one input pass for custom limits and two for independent automatic limits.
template <class T>
void CountResident(Execution& run, Input& input, const Outputs& output, usize capacity, usize edgeBudget)
{
  const bool custom = input.settings.user_defined_range;
  ReservationType byteTable;
  std::vector<Domain<T>> domains(custom ? 1 : input.rows);
  if(custom)
  {
    if(!domains.front().build(run, input, {}, edgeBudget) || !domains.front().accelerateBytes(run, byteTable))
    {
      return;
    }
  }
  else
  {
    std::vector<histogram::Extent> extents(input.rows);
    Visit<T>(run, input, capacity, [&](int32 id, T value) {
      extents[id].observe(value);
      return true;
    });
    for(usize i = 1; i < input.rows && run.running(); ++i)
    {
      if(extents[i].hasFinite() && !domains[i].build(run, input, extents[i], edgeBudget))
      {
        return;
      }
    }
  }
  if(!run.running())
  {
    return;
  }
  std::vector<uint64> counts(input.rows * input.bins);
  Visit<T>(run, input, capacity, [&](int32 id, T value) {
    const auto bin = domains[custom ? 0 : id].prepared.classify(value);
    if(bin)
    {
      ++counts[static_cast<usize>(id) * input.bins + *bin];
    }
    else
    {
      ++input.excluded;
    }
    return true;
  });
  std::vector<float64> ranges(2 * input.bins);
  run.progress.reset(input.rows, "Writing feature histograms");
  for(usize i = 0; i < input.rows && run.running(); ++i)
  {
    const auto& definition = domains[custom ? 0 : i].definition;
    if(!Publish(run, output, i, {counts.data() + i * input.bins, input.bins}, definition.size() == 0 ? nullptr : &definition, ranges))
    {
      return;
    }
    run.progress.incrementPercent(1);
  }
}

// Pack precisely the feature and native value. Equal records are interchangeable
// for a frequency reduction. No source ordinal or input-typed range is needed.
template <class T>
struct Record
{
  std::array<std::byte, sizeof(int32) + sizeof(T)> data{};

  Record() = default;
  Record(int32 id, T value)
  {
    std::memcpy(data.data(), &id, sizeof(id));
    std::memcpy(data.data() + sizeof(id), &value, sizeof(value));
  }

  int32 feature() const
  {
    int32 id = 0;
    std::memcpy(&id, data.data(), sizeof(id));
    return id;
  }

  T value() const
  {
    T scalar{};
    std::memcpy(&scalar, data.data() + sizeof(int32), sizeof(T));
    return scalar;
  }

  bool operator<(const Record& other) const
  {
    return feature() == other.feature() ? value() < other.value() : feature() < other.feature();
  }
};

// In the absence of a provider, keep a single batch resident. Larger populations
// use two alternating files of sorted runs. Both merge cursors read sequentially.
template <class T>
class SortedRecords
{
  using RecordType = Record<T>;

public:
  SortedRecords(Execution& run, usize capacity, bool external)
  : m_Run(run)
  , m_Capacity(capacity)
  {
    if(external && data_store_utilities::GetIOCollection().hasExternalSortCapability())
    {
      ExternalSortConfig config;
      config.record_size = sizeof(RecordType);
      config.max_records_per_batch = capacity;
      config.compare = [](nonstd::span<const std::byte> lhs, nonstd::span<const std::byte> rhs) -> int32 {
        RecordType left;
        RecordType right;
        std::memcpy(&left, lhs.data(), sizeof(left));
        std::memcpy(&right, rhs.data(), sizeof(right));
        if(left < right)
        {
          return -1;
        }
        return right < left ? 1 : 0;
      };
      auto provider = data_store_utilities::GetIOCollection().createExternalSort(config);
      if(provider.valid())
      {
        m_Provider = std::move(provider.value());
      }
      if(!run.check(ConvertResult(std::move(provider))))
      {
        return;
      }
      if(!m_Provider)
      {
        run.check(MakeErrorResult(k_NullProvider, "The selected storage provider did not create a feature sorter. Check the storage configuration."));
        return;
      }
    }
    m_Batch.reserve(capacity);
  }

  SortedRecords(const SortedRecords&) = delete;
  SortedRecords(SortedRecords&&) = delete;
  SortedRecords& operator=(const SortedRecords&) = delete;
  SortedRecords& operator=(SortedRecords&&) = delete;
  ~SortedRecords() noexcept = default;

  bool add(int32 id, T value)
  {
    if(m_Batch.size() == m_Capacity && !flushBatch())
    {
      return false;
    }
    if(m_Count >= static_cast<uint64>(std::numeric_limits<std::streamoff>::max()) / sizeof(RecordType))
    {
      return m_Run.check(MakeErrorResult(k_FileLimit, fmt::format("The feature sort exceeds the file offset limit after {} values. Select fewer tuples.", m_Count)));
    }
    m_Batch.emplace_back(id, value);
    ++m_Count;
    return true;
  }

  bool finish()
  {
    if(!m_Provider && m_Directory.path.empty())
    {
      std::sort(m_Batch.begin(), m_Batch.end());
      return m_Run.running();
    }
    if(!m_Batch.empty() && !flushBatch())
    {
      return false;
    }
    std::vector<RecordType>().swap(m_Batch);
    if(m_Provider)
    {
      if(!m_Run.check(m_Provider->finish(m_Run.cancel, {})))
      {
        return false;
      }
      if(m_Provider->recordCount() != m_Count)
      {
        return m_Run.check(MakeErrorResult(k_SortCount, fmt::format("The sorted feature data contains {} records instead of {}. Check the temporary storage.", m_Provider->recordCount(), m_Count)));
      }
      return true;
    }
    m_File.close();
    if(!m_File)
    {
      return writeError();
    }
    auto source = m_Directory.path / "runs";
    auto target = m_Directory.path / "merged";
    for(usize length = m_Capacity; length<m_Count; length = length> m_Count / 2 ? m_Count : length * 2)
    {
      if(!m_Run.running() || !merge(source, target, length))
      {
        return false;
      }
      source.swap(target);
    }
    m_File.open(source, std::ios::binary | std::ios::in);
    return m_File ? m_Run.running() : readError();
  }

  bool read(usize offset, nonstd::span<RecordType> page)
  {
    if(m_Provider)
    {
      auto result = m_Provider->read(offset, page.size(), {reinterpret_cast<std::byte*>(page.data()), page.size() * sizeof(RecordType)}, m_Run.cancel);
      const auto received = result.valid() ? result.value() : 0;
      if(!m_Run.check(ConvertResult(std::move(result))))
      {
        return false;
      }
      if(received != page.size())
      {
        return m_Run.check(MakeErrorResult(k_ShortRead, fmt::format("The feature sort returned {} of {} records at offset {}. Check the temporary storage.", received, page.size(), offset)));
      }
    }
    else if(m_Directory.path.empty())
    {
      std::copy_n(m_Batch.data() + offset, page.size(), page.data());
    }
    else
    {
      m_File.seekg(static_cast<std::streamoff>(offset * sizeof(RecordType)));
      if(!m_File.read(reinterpret_cast<char*>(page.data()), static_cast<std::streamsize>(page.size() * sizeof(RecordType))))
      {
        return readError();
      }
    }
    return m_Run.running();
  }
  uint64 residentBytes() const
  {
    return m_Batch.capacity() * sizeof(RecordType);
  }
  usize size() const
  {
    return m_Count;
  }

private:
  bool writeError()
  {
    return m_Run.check(MakeErrorResult(k_TempWrite, fmt::format("Cannot write feature sort data in '{}'. Check free space and permissions.", m_Directory.path.string())));
  }
  bool readError()
  {
    return m_Run.check(MakeErrorResult(k_TempRead, fmt::format("Cannot read feature sort data in '{}'. Check the temporary storage.", m_Directory.path.string())));
  }

  bool flushBatch()
  {
    const usize bytes = m_Batch.size() * sizeof(RecordType);
    if(m_Provider)
    {
      if(!m_Run.check(m_Provider->append(m_Batch.size(), {reinterpret_cast<const std::byte*>(m_Batch.data()), bytes}, m_Run.cancel, {})))
      {
        return false;
      }
    }
    else
    {
      if(m_Directory.path.empty())
      {
        std::error_code error;
        const auto root = fs::temp_directory_path(error);
        auto directory = root / fmt::format("simplnx-feature-histogram-{}", Uuid::GenerateV4().str());
        if(error || !fs::create_directory(directory, error))
        {
          return m_Run.check(MakeErrorResult(k_TempLocation, fmt::format("Cannot create the temporary feature sort directory '{}'. Check permissions. {}", directory.string(), error.message())));
        }
        m_Directory.path = std::move(directory);
        m_File.open(m_Directory.path / "runs", std::ios::binary | std::ios::out);
      }
      std::sort(m_Batch.begin(), m_Batch.end());
      if(!m_Run.running())
      {
        return false;
      }
      if(!m_File.write(reinterpret_cast<const char*>(m_Batch.data()), static_cast<std::streamsize>(bytes)))
      {
        return writeError();
      }
    }
    m_Batch.clear();
    return m_Run.running();
  }

  bool merge(const fs::path& source, const fs::path& target, usize length)
  {
    std::ifstream left(source, std::ios::binary);
    std::ifstream right(source, std::ios::binary);
    std::ofstream output(target, std::ios::binary);
    m_Run.progress.reset(m_Count, "Merging feature values");
    for(usize start = 0; start < m_Count;)
    {
      const usize mid = start + std::min(length, m_Count - start);
      const usize end = mid + std::min(length, m_Count - mid);
      left.seekg(static_cast<std::streamoff>(start * sizeof(RecordType)));
      right.seekg(static_cast<std::streamoff>(mid * sizeof(RecordType)));
      RecordType a;
      RecordType b;
      auto next = [](auto& file, auto& record) { return static_cast<bool>(file.read(reinterpret_cast<char*>(&record), sizeof(record))); };
      if(!next(left, a) || (mid < end && !next(right, b)))
      {
        return readError();
      }
      usize i = start;
      usize j = mid;
      while(i < mid || j < end)
      {
        if((i + j - mid) % 4096 == 0 && !m_Run.running())
        {
          return false;
        }
        const bool takeLeft = j == end || (i < mid && !(b < a));
        const auto& record = takeLeft ? a : b;
        if(!output.write(reinterpret_cast<const char*>(&record), sizeof(record)))
        {
          return writeError();
        }
        if(takeLeft ? (++i < mid && !next(left, a)) : (++j < end && !next(right, b)))
        {
          return readError();
        }
      }
      m_Run.progress.incrementPercent(end - start);
      start = end;
    }
    output.close();
    return output ? m_Run.running() : writeError();
  }

  Execution& m_Run;
  usize m_Capacity;
  usize m_Count = 0;
  std::unique_ptr<IExternalSort> m_Provider;
  std::vector<RecordType> m_Batch;
  // Declared before the stream so cancellation closes the file before cleanup.
  struct Directory
  {
    fs::path path;
    Directory() = default;
    Directory(const Directory&) = delete;
    Directory(Directory&&) = delete;
    Directory& operator=(const Directory&) = delete;
    Directory& operator=(Directory&&) = delete;
    ~Directory() noexcept
    {
      if(!path.empty())
      {
        std::error_code error;
        fs::remove_all(path, error);
      }
    }
  };
  Directory m_Directory;
  std::fstream m_File;
};

// Two independent sequential cursors avoid rereading a page for every small feature.
// The leader finds extrema and mode frequency. The follower classifies that same row.
template <class T>
struct Cursor
{
  SortedRecords<T>& records;
  std::vector<Record<T>> page;
  usize offset = 0;
  usize index = 0;
  usize count = 0;

  template <class ConsumerT>
  bool groups(usize row, const ConsumerT& consume)
  {
    T value{};
    uint64 frequency = 0;
    while(index < count || offset < records.size())
    {
      if(index == count)
      {
        count = std::min(page.size(), records.size() - offset);
        if(!records.read(offset, {page.data(), count}))
        {
          return false;
        }
        offset += count;
        index = 0;
      }
      const auto& record = page[index];
      if(static_cast<usize>(record.feature()) != row)
      {
        break;
      }
      if(frequency != 0 && record.value() != value)
      {
        consume(value, frequency);
        frequency = 0;
      }
      value = record.value();
      ++frequency;
      ++index;
    }
    if(frequency != 0)
    {
      consume(value, frequency);
    }
    return true;
  }
};

struct ModeSummary
{
  uint64 frequency = 0;
  usize ties = 0;

  template <class T>
  void observe(T value, uint64 count, const Domain<T>& shared, bool custom)
  {
    if(count > frequency)
    {
      frequency = count;
      ties = 0;
    }
    if(count == frequency && (!custom || shared.prepared.classify(value)))
    {
      ++ties;
    }
  }
};

// Determine actual list sizes before writing. The number of selected values
// alone can overestimate the number of modes by orders of magnitude.
template <class T>
bool AdmitModes(Execution& run, const Input& input, const Outputs& output, const Domain<T>& shared, SortedRecords<T>& records, usize capacity, ReservationType& transient, ReservationType& grant,
                uint64 retained)
{
  if(output.modes == nullptr)
  {
    return true;
  }
  uint64 total = 0;
  uint64 largest = 0;
  {
    Cursor<T> scan{.records = records, .page = std::vector<Record<T>>(capacity)};
    run.progress.reset(input.rows, "Sizing feature modal lists");
    for(usize row = 0; row < input.rows; ++row)
    {
      ModeSummary summary;
      if(!run.running() || !scan.groups(row, [&](T value, uint64 count) { summary.observe(value, count, shared, input.settings.user_defined_range); }))
      {
        return false;
      }
      constexpr usize k_MaxTies = std::min(static_cast<usize>(std::numeric_limits<int32>::max()) / 2, std::numeric_limits<usize>::max() / (4 * sizeof(float64)));
      if(summary.ties > k_MaxTies)
      {
        return run.check(
            MakeErrorResult(k_ListLimit, fmt::format("Feature {} has {} tied modes, above the modal list limit. Disable Calculate Modal Bin Ranges or select fewer values.", row, summary.ties)));
      }
      const uint64 bytes = static_cast<uint64>(summary.ties) * 2 * sizeof(float64);
      if(bytes > std::numeric_limits<usize>::max() - total)
      {
        return run.check(MakeErrorResult(k_ModeOverflow, fmt::format("The modal lists for '{}' exceed the addressable byte count. Disable Calculate Modal Bin Ranges.", input.values.getName())));
      }
      largest = std::max(largest, bytes);
      total += bytes;
      run.progress.incrementPercent(1);
    }
  }
  grant.shrinkTo(retained);
  // A disk-backed list can retain the entire result and need an additional
  // contiguous copy on flush. Keep the retained grant across subsequent arrays.
  const bool disk = IsOutOfCore(*output.modes);
  if(!run.running() || !(disk ? run.retain(total) : run.admitResident(total, 1)))
  {
    return false;
  }
  const uint64 scratch = disk ? total : 2 * largest;
  transient = CacheMemoryBudgetManager::Instance().reserveWorkingMemory(scratch);
  return run.fits(scratch, transient.sizeBytes());
}

template <class T>
void CountSorted(Execution& run, Input& input, const Outputs& output, usize capacity, usize edgeBudget, bool external, ReservationType& grant, uint64 rowBytes)
{
  SortedRecords<T> records(run, capacity, external);
  if(!run.running())
  {
    return;
  }
  Visit<T>(run, input, capacity, [&](int32 id, T value) { return records.add(id, value); });
  if(!run.running() || !records.finish())
  {
    return;
  }
  const bool custom = input.settings.user_defined_range;
  ReservationType byteTable;
  Domain<T> shared;
  if(custom && !shared.build(run, input, {}, edgeBudget))
  {
    return;
  }
  // The sizing pass uses just one cursor within the ingestion grant. Release
  // its page before asking for modal space and splitting the rest between readers.
  const uint64 retained = rowBytes + records.residentBytes();
  ReservationType listScratch;
  if(output.modes != nullptr)
  {
    if(!AdmitModes(run, input, output, shared, records, capacity, listScratch, grant, retained))
    {
      return;
    }
  }
  else
  {
    grant.shrinkTo(retained);
  }
  constexpr uint64 k_ReaderBytes = 2 * sizeof(Record<T>);
  auto pages = CacheMemoryBudgetManager::Instance().reserveWorkingMemory(capacity * k_ReaderBytes);
  if(!run.fits(k_ReaderBytes, pages.sizeBytes()))
  {
    return;
  }
  capacity = static_cast<usize>(pages.sizeBytes() / k_ReaderBytes);
  if(custom && !shared.accelerateBytes(run, byteTable))
  {
    return;
  }
  Cursor<T> leader{.records = records, .page = std::vector<Record<T>>(capacity)};
  Cursor<T> follower{.records = records, .page = std::vector<Record<T>>(capacity)};
  std::vector<uint64> counts(input.bins);
  std::vector<float64> ranges(2 * input.bins);
  run.progress.reset(input.rows, "Reducing feature histograms");
  for(usize row = 0; row < input.rows && run.running(); ++row)
  {
    histogram::Extent extent;
    ModeSummary summary;
    if(!leader.groups(row,
                      [&](T value, uint64 frequency) {
                        if(!custom)
                        {
                          extent.observe(value);
                        }
                        if(output.modes != nullptr)
                        {
                          summary.observe(value, frequency, shared, custom);
                        }
                      }) ||
       !run.running())
    {
      return;
    }
    std::vector<float64> modes;
    modes.reserve(2 * summary.ties);
    if(!run.fits(modes.capacity() * sizeof(float64), listScratch.sizeBytes()))
    {
      return;
    }
    Domain<T> local;
    if(!custom && extent.hasFinite() && !local.build(run, input, extent, edgeBudget))
    {
      return;
    }
    const auto& domain = custom ? shared : local;
    std::ranges::fill(counts, 0);
    // The total population is bounded by the validated flat input size. Disjoint
    // groups therefore cannot overflow a UInt64 frequency, bin or exclusion count.
    if(!follower.groups(row,
                        [&](T value, uint64 frequency) {
                          const auto bin = domain.prepared.classify(value);
                          if(!bin)
                          {
                            input.excluded += frequency;
                            return;
                          }
                          counts[*bin] += frequency;
                          if(output.modes != nullptr && frequency == summary.frequency)
                          {
                            const auto pair = domain.definition.pair(*bin);
                            modes.push_back(pair.first);
                            modes.push_back(pair.second);
                          }
                        }) ||
       !run.running())
    {
      return;
    }
    if(!Publish(run, output, row, {counts.data(), counts.size()}, domain.definition.size() != 0 ? &domain.definition : nullptr, ranges))
    {
      return;
    }
    if(output.modes != nullptr && run.running())
    {
      output.modes->setList(static_cast<int32>(row), modes);
    }
    run.progress.incrementPercent(1);
  }
  if(output.modes != nullptr && run.running())
  {
    run.check(output.modes->flushChecked());
  }
}

struct Compute
{
  template <class T>
  void operator()(Execution& run, Input& input, const Outputs& output, bool external) const
  {
    // Allow wide-boundary corrections and optional native cuts. Data held by the
    // shared domain, stream buffers and the bounded sort stack have fixed allowances.
    const uint64 edgeBudget = (static_cast<uint64>(input.bins) + 1) * (sizeof(float64) + sizeof(int16) + sizeof(T));
    constexpr uint64 k_InputBytes = sizeof(T) + sizeof(int32) + std::max(sizeof(bool), sizeof(uint8));
    constexpr uint64 k_SortBytes = std::max<uint64>(k_InputBytes + sizeof(Record<T>) + 2 * sizeof(uint64), 3 * sizeof(Record<T>));
    const uint64 rowBytes = 24 * static_cast<uint64>(input.bins) + edgeBudget + k_Fixed;
    auto& manager = CacheMemoryBudgetManager::Instance();
    const usize size = input.values.getIDataStoreRef().getSize();
    const usize block = std::min(k_Page, std::max<usize>(size, 1));

    if(output.modes == nullptr)
    {
      constexpr uint64 k_DenseLimit = 32ULL * 1024 * 1024;
      const uint64 perDomain = sizeof(histogram::Extent) + sizeof(Domain<T>) + 256 + edgeBudget;
      const uint64 perRow = sizeof(uint64) * static_cast<uint64>(input.bins) + (input.settings.user_defined_range ? 0 : perDomain);
      const uint64 overhead = k_Fixed + 2 * sizeof(float64) * static_cast<uint64>(input.bins) + (input.settings.user_defined_range ? perDomain : 0);
      if(overhead < k_DenseLimit && input.rows <= (k_DenseLimit - overhead) / perRow)
      {
        const uint64 fixed = overhead + perRow * input.rows;
        auto grant = manager.reserveWorkingMemory(fixed + block * k_InputBytes);
        if(grant.sizeBytes() >= fixed + k_InputBytes)
        {
          CountResident<T>(run, input, output, static_cast<usize>((grant.sizeBytes() - fixed) / k_InputBytes), static_cast<usize>(edgeBudget));
          return;
        }
      }
    }

    // Page capacity covers input, ID, mask, encoded records, provider order and
    // stable-sort scratch, or a resident batch and two simultaneous read cursors.
    // Leave space for the modal pairs of one full batch even when a competing
    // reservation reduces the grant. The actual row size is known only after sorting.
    const uint64 perSample = k_SortBytes + (output.modes != nullptr ? 4 * sizeof(float64) : 0);
    auto grant = manager.reserveWorkingMemory(rowBytes + block * perSample);
    if(!run.fits(rowBytes + k_SortBytes, grant.sizeBytes()))
    {
      return;
    }
    const usize capacity = std::max<usize>(1, static_cast<usize>((grant.sizeBytes() - rowBytes) / perSample));
    grant.shrinkTo(rowBytes + capacity * k_SortBytes);
    CountSorted<T>(run, input, output, capacity, static_cast<usize>(edgeBudget), external, grant, rowBytes);
  }
};

template <bool External>
struct Calculate
{
  Execution& run;
  Input& input;
  const Outputs& output;

  Result<> operator()() const
  {
    if(output.prepare(run, input.rows, input.bins))
    {
      ExecuteDataFunctionNoBool(Compute{}, input.values.getDataType(), run, input, output, External);
    }
    return std::move(run.status);
  }
};
} // namespace

ComputeArrayHistogramByFeature::ComputeArrayHistogramByFeature(DataStructure& dataStructure, const IFilter::MessageHandler& msgHandler, const std::atomic_bool& shouldCancel,
                                                               ComputeArrayHistogramByFeatureInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(msgHandler)
, m_Throttle(m_MessageHandler)
{
}

ComputeArrayHistogramByFeature::~ComputeArrayHistogramByFeature() noexcept = default;

Result<> ComputeArrayHistogramByFeature::operator()()
{
  Execution run{.cancel = m_ShouldCancel, .progress = m_Throttle, .status = {}};
  try
  {
    const auto& settings = *m_InputValues;
    const auto& ids = m_DataStructure.getDataRefAs<Int32ArrayType>(settings.feature_ids_array_path);
    const auto* maskPtr = settings.use_mask ? &m_DataStructure.getDataRefAs<IDataArray>(settings.mask_array_path) : nullptr;
    const usize rows = FindRows(run, ids.getDataStoreRef());
    for(usize i = 0; i < settings.selected_array_paths.size() && run.running(); ++i)
    {
      Input input{.values = m_DataStructure.getDataRefAs<IDataArray>(settings.selected_array_paths[i]),
                  .ids = ids,
                  .mask = maskPtr,
                  .rows = rows,
                  .bins = static_cast<usize>(settings.number_of_bins),
                  .settings = settings};
      Outputs output{.counts = m_DataStructure.getDataRefAs<UInt64ArrayType>(settings.created_histogram_counts_data_paths[i]),
                     .ranges = m_DataStructure.getDataRefAs<Float64ArrayType>(settings.created_bin_range_data_paths[i]),
                     .winners = m_DataStructure.getDataRefAs<UInt64ArrayType>(settings.created_bin_most_populated_data_paths[i]),
                     .modes = settings.created_bin_modal_ranges_data_paths ? &m_DataStructure.getDataRefAs<NeighborList<float64>>((*settings.created_bin_modal_ranges_data_paths)[i]) : nullptr};
      const AlgorithmArrayTargets targets{&input.values, &ids, maskPtr, &output.ranges, &output.counts, &output.winners, output.modes};
      run.status = DispatchAlgorithm<Calculate<false>, Calculate<true>>(targets, run, input, output);
      if(run.running() && input.excluded != 0)
      {
        m_MessageHandler.sendInfoMessage(fmt::format("{} values not categorized into bin for array {}", input.excluded, input.values.getName()));
      }
    }
  } catch(const std::bad_alloc&)
  {
    run.check(MakeErrorResult(k_Allocation, "Cannot allocate feature histogram storage. Reduce Number of Bins, renumber feature IDs or disable Calculate Modal Bin Ranges."));
  } catch(const std::exception& error)
  {
    run.check(MakeErrorResult(k_StoreException, fmt::format("Cannot complete the feature histograms. Check the data and temporary storage. {}", error.what())));
  }
  return std::move(run.status);
}
