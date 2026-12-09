#include "simplnx/Utilities/ImageProcessing/WatershedFromMarkersEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/WatershedExternalMemory.hpp"

#include "simplnx/Common/Array.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"
#include "simplnx/Utilities/ImageProcessing/WorkingMemory.hpp"
#include "simplnx/Utilities/InMemoryTemporaryRecordStore.hpp"

#include <algorithm>
#include <catch2/catch.hpp>

#include <atomic>
#include <limits>
#include <memory>
#include <vector>

using namespace nx::core;
using namespace nx::core::image_processing;

namespace
{
struct TemporaryRecordStoreStats
{
  uint64 read_bytes = 0;
  uint64 write_bytes = 0;
  std::vector<uint64> read_byte_counts;
  std::vector<uint64> write_byte_counts;
};

class CountingTemporaryRecordStore final : public ITemporaryRecordStore
{
public:
  CountingTemporaryRecordStore(std::unique_ptr<ITemporaryRecordStore> store, std::shared_ptr<TemporaryRecordStoreStats> stats)
  : m_Store(std::move(store))
  , m_Stats(std::move(stats))
  {
  }

  uint64 recordSize() const override
  {
    return m_Store->recordSize();
  }

  uint64 recordCount() const override
  {
    return m_Store->recordCount();
  }

  uint64 maxRecordsPerBatch() const override
  {
    return m_Store->maxRecordsPerBatch();
  }

  bool isReadOnly() const override
  {
    return m_Store->isReadOnly();
  }

  Result<uint64> read(uint64 offset, uint64 count, nonstd::span<std::byte> bytes, const std::atomic_bool& shouldCancel) const override
  {
    auto result = m_Store->read(offset, count, bytes, shouldCancel);
    if(result.valid())
    {
      const uint64 transferredBytes = result.value() * recordSize();
      m_Stats->read_bytes += transferredBytes;
      m_Stats->read_byte_counts.push_back(transferredBytes);
    }
    return result;
  }

  Result<> write(uint64 offset, uint64 count, nonstd::span<const std::byte> bytes, const std::atomic_bool& shouldCancel) override
  {
    auto result = m_Store->write(offset, count, bytes, shouldCancel);
    if(result.valid())
    {
      const uint64 transferredBytes = count * recordSize();
      m_Stats->write_bytes += transferredBytes;
      m_Stats->write_byte_counts.push_back(transferredBytes);
    }
    return result;
  }

  Result<> fill(uint64 offset, uint64 count, nonstd::span<const std::byte> record, const std::atomic_bool& shouldCancel) override
  {
    return m_Store->fill(offset, count, record, shouldCancel);
  }

  Result<> resize(uint64 count, const std::atomic_bool& shouldCancel) override
  {
    return m_Store->resize(count, shouldCancel);
  }

private:
  std::unique_ptr<ITemporaryRecordStore> m_Store;
  std::shared_ptr<TemporaryRecordStoreStats> m_Stats;
};

template <class TInput>
std::vector<uint32> RunFlood(const std::vector<TInput>& gray, const std::vector<uint32>& markers, usize dx, usize dy, usize dz, bool markWatershedLine, bool fullyConnected)
{
  DataStore<TInput> inStore(ShapeType{dz, dy, dx}, ShapeType{1}, 0);
  DataStore<uint32> markerStore(ShapeType{dz, dy, dx}, ShapeType{1}, 0u);
  DataStore<uint32> outStore(ShapeType{dz, dy, dx}, ShapeType{1}, 0u);
  for(usize i = 0; i < gray.size(); ++i)
  {
    inStore.setValue(i, gray[i]);
    markerStore.setValue(i, markers[i]);
  }
  std::atomic_bool shouldCancel{false};
  IFilter::MessageHandler messageHandler{};
  const uint32 borderSentinel = std::numeric_limits<uint32>::max();
  const Result<> r = ApplyWatershedFromMarkers<TInput>(inStore, markerStore, outStore, SizeVec3Type{dx, dy, dz}, markWatershedLine, fullyConnected, borderSentinel, shouldCancel, messageHandler);
  REQUIRE(r.valid());
  std::vector<uint32> out(gray.size());
  for(usize i = 0; i < out.size(); ++i)
  {
    out[i] = outStore.getValue(i);
  }
  return out;
}

template <class TInput>
std::vector<uint32> RunExternalFlood(const std::vector<TInput>& gray, const std::vector<uint32>& markers, usize dimX, usize dimY, usize dimZ, bool markWatershedLine, bool fullyConnected,
                                     const std::shared_ptr<TemporaryRecordStoreStats>& voxelStats = {}, usize targetBytes = image_processing::detail::k_WatershedExternalTargetBytes)
{
  DataStore<TInput> inputStore(ShapeType{dimZ, dimY, dimX}, ShapeType{1}, 0);
  DataStore<uint32> markerStore(ShapeType{dimZ, dimY, dimX}, ShapeType{1}, 0u);
  DataStore<uint32> outputStore(ShapeType{dimZ, dimY, dimX}, ShapeType{1}, 0u);
  for(usize index = 0; index < gray.size(); ++index)
  {
    inputStore.setValue(index, gray[index]);
    markerStore.setValue(index, markers[index]);
  }

  auto planResult = image_processing::detail::CreateWatershedExternalMemoryPlan<TInput>(gray.size(), targetBytes, markWatershedLine);
  SIMPLNX_RESULT_REQUIRE_VALID(planResult);
  const auto& plan = planResult.value();
  TemporaryRecordStoreConfig voxelConfig;
  voxelConfig.record_size = plan.voxel_record_bytes;
  voxelConfig.max_records_per_batch = std::max(plan.voxel_records_per_page, plan.transfer_records);
  voxelConfig.initial_record_count = gray.size();
  if(plan.use_tiled_voxel_layout)
  {
    auto layoutResult = image_processing::detail::CreateWatershedTiledRecordLayout(SizeVec3Type{dimX, dimY, dimZ}, plan.voxel_records_per_page);
    SIMPLNX_RESULT_REQUIRE_VALID(layoutResult);
    voxelConfig.initial_record_count = layoutResult.value().record_count;
  }
  auto voxelStoreResult = InMemoryTemporaryRecordStore::Create(voxelConfig);
  SIMPLNX_RESULT_REQUIRE_VALID(voxelStoreResult);

  TemporaryRecordStoreConfig queueConfig;
  queueConfig.record_size = plan.use_bucket_queue ? sizeof(image_processing::detail::WatershedQueueBlock) : sizeof(image_processing::detail::WatershedHeapRecord<TInput>);
  queueConfig.max_records_per_batch = plan.use_bucket_queue ? plan.bucket_blocks_per_page : plan.heap_records_per_page;
  queueConfig.initial_record_count = plan.use_bucket_queue ? plan.bucket_block_count : gray.size();
  auto queueStoreResult = InMemoryTemporaryRecordStore::Create(queueConfig);
  SIMPLNX_RESULT_REQUIRE_VALID(queueStoreResult);

  std::unique_ptr<ITemporaryRecordStore> voxelStore = std::move(voxelStoreResult.value());
  if(voxelStats != nullptr)
  {
    voxelStore = std::make_unique<CountingTemporaryRecordStore>(std::move(voxelStore), voxelStats);
  }

  std::atomic_bool shouldCancel{false};
  const Result<> result = ApplyWatershedFromMarkersExternal<TInput>(inputStore, markerStore, outputStore, SizeVec3Type{dimX, dimY, dimZ}, markWatershedLine, fullyConnected,
                                                                    std::numeric_limits<uint32>::max(), shouldCancel, std::move(voxelStore), std::move(queueStoreResult.value()), plan);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  std::vector<uint32> output(gray.size());
  auto copyIntoBufferResult = outputStore.copyIntoBuffer(0, nonstd::span<uint32>(output.data(), output.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult);
  return output;
}
} // namespace

TEST_CASE("NXImageProcessing::WatershedFromMarkersEngine: 1D double-well, one marker per well, watershed line at the ridge", "[NXImageProcessing][WatershedFromMarkersEngine]")
{
  // gray: 0 1 2 3 2 1 0  (a ridge at x=3). markers: label 1 at x=0, label 2 at x=6.
  const std::vector<int32> gray = {0, 1, 2, 3, 2, 1, 0};
  std::vector<uint32> markers(7, 0u);
  markers[0] = 1u;
  markers[6] = 2u;
  const std::vector<uint32> withLine = RunFlood(gray, markers, 7, 1, 1, /*markWatershedLine=*/true, /*fullyConnected=*/false);
  // basins fill from each marker up the slopes; the ridge x=3 borders both labels -> watershed line (0).
  REQUIRE(withLine[0] == 1u);
  REQUIRE(withLine[1] == 1u);
  REQUIRE(withLine[2] == 1u);
  REQUIRE(withLine[3] == 0u); // ridge = watershed line
  REQUIRE(withLine[4] == 2u);
  REQUIRE(withLine[5] == 2u);
  REQUIRE(withLine[6] == 2u);
  // Without watershed lines, the ridge is assigned to one basin (no 0s among the labeled region).
  const std::vector<uint32> noLine = RunFlood(gray, markers, 7, 1, 1, /*markWatershedLine=*/false, /*fullyConnected=*/false);
  for(uint32 v : noLine)
  {
    REQUIRE(v != 0u); // every pixel labeled (Beucher: no watershed line)
  }
}

TEST_CASE("NXImageProcessing::WatershedFromMarkersEngine: single marker floods the whole basin", "[NXImageProcessing][WatershedFromMarkersEngine]")
{
  const usize dx = 5;
  const usize dy = 5;
  const usize dz = 1;
  std::vector<int32> gray(dx * dy);
  for(usize y = 0; y < dy; ++y)
  {
    for(usize x = 0; x < dx; ++x)
    {
      gray[y * dx + x] = static_cast<int32>(std::abs(static_cast<int64>(x) - 2) + std::abs(static_cast<int64>(y) - 2)); // bowl, min at center
    }
  }
  std::vector<uint32> markers(dx * dy, 0u);
  markers[2 * dx + 2] = 7u; // one marker at the basin bottom
  const std::vector<uint32> out = RunFlood(gray, markers, dx, dy, dz, true, false);
  for(uint32 v : out)
  {
    REQUIRE(v == 7u); // the whole bowl is one basin
  }
}

TEST_CASE("NXImageProcessing::WatershedFromMarkersEngine: determinism", "[NXImageProcessing][WatershedFromMarkersEngine]")
{
  const usize dx = 8;
  const usize dy = 8;
  const usize dz = 4;
  std::vector<int32> gray(dx * dy * dz);
  std::vector<uint32> markers(dx * dy * dz, 0u);
  for(usize i = 0; i < gray.size(); ++i)
  {
    gray[i] = static_cast<int32>((i * 31) % 17);
  }
  markers[0] = 1u;
  markers[gray.size() - 1] = 2u;
  const std::vector<uint32> a = RunFlood(gray, markers, dx, dy, dz, true, false);
  const std::vector<uint32> b = RunFlood(gray, markers, dx, dy, dz, true, false);
  REQUIRE(a == b);
}

TEST_CASE("NXImageProcessing::WatershedFromMarkersEngine: fullyConnected offset set floods a single bowl", "[NXImageProcessing][WatershedFromMarkersEngine]")
{
  // A single marker always fills the whole (connected) basin regardless of connectivity: there is only ever one real
  // label among a voxel's neighbors, so no collision/watershed line ever forms. This exercises the fullyConnected=true
  // 8-neighbor offset generation and confirms it does not break the flood. A true-vs-false split where the watershed
  // LINE differs is a non-unique-plateau case gated by the direct-ITK grid in Task 2, not asserted analytically here.
  const usize dx = 5;
  const usize dy = 5;
  const usize dz = 1;
  std::vector<int32> gray(dx * dy);
  for(usize y = 0; y < dy; ++y)
  {
    for(usize x = 0; x < dx; ++x)
    {
      gray[y * dx + x] = static_cast<int32>(std::abs(static_cast<int64>(x) - 2) + std::abs(static_cast<int64>(y) - 2)); // bowl
    }
  }
  std::vector<uint32> markers(dx * dy, 0u);
  markers[2 * dx + 2] = 3u;
  const std::vector<uint32> outFull = RunFlood(gray, markers, dx, dy, dz, /*markWatershedLine=*/true, /*fullyConnected=*/true);
  const std::vector<uint32> outFace = RunFlood(gray, markers, dx, dy, dz, /*markWatershedLine=*/true, /*fullyConnected=*/false);
  for(usize i = 0; i < gray.size(); ++i)
  {
    REQUIRE(outFull[i] == 3u); // whole bowl is one basin under 8-connectivity
    REQUIRE(outFace[i] == 3u); // ... and under 4-connectivity
  }
}

TEST_CASE("NXImageProcessing::WatershedFromMarkersEngine: a marker valued at the border sentinel is a normal marker", "[NXImageProcessing][WatershedFromMarkersEngine]")
{
  // A real in-bounds marker whose label == borderSentinel (uint32 max) must be treated as an ordinary label, not as an
  // out-of-image boundary. Place it at a border-touching corner so its OOB neighbors also read as the sentinel: with a
  // single marker the whole grid still floods to that label (OOB reads are neutral and never collide).
  const uint32 sentinel = std::numeric_limits<uint32>::max();
  const usize dx = 4;
  const usize dy = 4;
  const usize dz = 1;
  std::vector<int32> gray(dx * dy);
  for(usize y = 0; y < dy; ++y)
  {
    for(usize x = 0; x < dx; ++x)
    {
      gray[y * dx + x] = static_cast<int32>(x + y); // gentle ramp
    }
  }
  std::vector<uint32> markers(dx * dy, 0u);
  markers[0] = sentinel; // corner marker (touches the image border), labeled with the sentinel value
  const std::vector<uint32> out = RunFlood(gray, markers, dx, dy, dz, /*markWatershedLine=*/true, /*fullyConnected=*/false);
  for(uint32 v : out)
  {
    REQUIRE(v == sentinel);
  }
}

TEMPLATE_TEST_CASE("NXImageProcessing::WatershedExternalMemory: checked plan respects different granted targets", "[NXImageProcessing][WatershedFromMarkersEngine]", uint8, int8, uint16, int16, uint32,
                   int32, uint64, int64, float32, float64)
{
  using T = TestType;
  const usize targetBytes = GENERATE(32ULL * 1024ULL * 1024ULL, 64ULL * 1024ULL * 1024ULL, 256ULL * 1024ULL * 1024ULL);
  CAPTURE(targetBytes);
  const auto planResult = image_processing::detail::CreateWatershedExternalMemoryPlan<T>(33'554'432, targetBytes);
  SIMPLNX_RESULT_REQUIRE_VALID(planResult);
  const auto& plan = planResult.value();
  REQUIRE(plan.voxel_records_per_page > 0);
  REQUIRE(plan.voxel_cache_pages > 0);
  REQUIRE(plan.heap_records_per_page > 0);
  REQUIRE((plan.heap_cache_pages > 0 || plan.use_bucket_queue));
  REQUIRE(plan.use_bucket_queue == (std::is_integral_v<T> && sizeof(T) <= sizeof(uint16)));
  REQUIRE(plan.transfer_records > 0);
  REQUIRE(plan.resident_bytes <= targetBytes);
  if constexpr(image_processing::detail::k_UseWatershedBucketQueue<T>)
  {
    REQUIRE(plan.bucket_block_count > 0);
    REQUIRE(plan.bucket_blocks_per_page > 0);
    REQUIRE(plan.bucket_cache_pages > 0);
  }

  auto createWatershedExternalMemoryPlanResult = image_processing::detail::CreateWatershedExternalMemoryPlan<T>(0);
  SIMPLNX_RESULT_REQUIRE_INVALID(createWatershedExternalMemoryPlanResult);
}

TEMPLATE_TEST_CASE("NXImageProcessing::WatershedExternalMemory: larger working-memory targets retain more fixed-size pages", "[NXImageProcessing][WatershedFromMarkersEngine]", uint8, float32)
{
  using T = TestType;
  constexpr usize k_ValueCount = 33'554'432;
  constexpr usize k_BaseTargetBytes = 64ULL * 1024ULL * 1024ULL;
  constexpr usize k_LargerTargetBytes = 512ULL * 1024ULL * 1024ULL;

  auto baseResult = image_processing::detail::CreateWatershedExternalMemoryPlan<T>(k_ValueCount, k_BaseTargetBytes);
  SIMPLNX_RESULT_REQUIRE_VALID(baseResult);
  const auto& base = baseResult.value();

  auto largerResult = image_processing::detail::CreateWatershedExternalMemoryPlan<T>(k_ValueCount, k_LargerTargetBytes);
  SIMPLNX_RESULT_REQUIRE_VALID(largerResult);
  const auto& larger = largerResult.value();

  REQUIRE(larger.heap_records_per_page == base.heap_records_per_page);
  REQUIRE(larger.voxel_cache_pages > base.voxel_cache_pages);
  if constexpr(image_processing::detail::k_UseWatershedBucketQueue<T>)
  {
    REQUIRE(base.use_packed_resident_status_state);
    REQUIRE(larger.use_packed_combined_state);
    REQUIRE(base.voxel_record_bytes == sizeof(image_processing::detail::WatershedPackedResidentStatusVoxelRecordType<T>));
    REQUIRE(larger.voxel_record_bytes == sizeof(image_processing::detail::WatershedPackedVoxelRecordType<T>));
    REQUIRE(base.use_tiled_voxel_layout);
    REQUIRE(larger.complete_primary_state_cache);
    REQUIRE_FALSE(larger.use_tiled_voxel_layout);
    REQUIRE(larger.voxel_cache_pages * larger.voxel_records_per_page > base.voxel_cache_pages * base.voxel_records_per_page);
    REQUIRE(larger.bucket_cache_pages > base.bucket_cache_pages);
  }
  else
  {
    REQUIRE(larger.voxel_records_per_page == base.voxel_records_per_page);
    REQUIRE(larger.heap_cache_pages > base.heap_cache_pages);
  }
  REQUIRE(base.resident_bytes <= k_BaseTargetBytes);
  REQUIRE(larger.resident_bytes <= k_LargerTargetBytes);
  REQUIRE(larger.resident_bytes > base.resident_bytes);

  auto createWatershedExternalMemoryPlanResult = image_processing::detail::CreateWatershedExternalMemoryPlan<T>(k_ValueCount, /*targetBytes=*/1);
  SIMPLNX_RESULT_REQUIRE_INVALID(createWatershedExternalMemoryPlanResult);
}

TEST_CASE("NXImageProcessing::WatershedExternalMemory: packed combined voxel record preserves every field", "[NXImageProcessing][WatershedFromMarkersEngine]")
{
  using Uint8RecordType = image_processing::detail::WatershedVoxelRecord<uint8>;
  using Uint16RecordType = image_processing::detail::WatershedVoxelRecord<uint16>;
  static_assert(sizeof(image_processing::detail::WatershedPackedVoxelRecordType<uint8>) == 6);
  static_assert(sizeof(image_processing::detail::WatershedPackedVoxelRecordType<uint16>) == 7);

  for(const Uint8RecordType record :
      {Uint8RecordType{0, 0, std::numeric_limits<uint8>::lowest()}, Uint8RecordType{std::numeric_limits<uint32>::max(), std::numeric_limits<uint8>::max(), std::numeric_limits<uint8>::max()}})
  {
    const auto decoded = image_processing::detail::DecodeWatershedPackedVoxelRecord<uint8>(image_processing::detail::EncodeWatershedPackedVoxelRecord(record));
    REQUIRE(decoded.output == record.output);
    REQUIRE(decoded.status == record.status);
    REQUIRE(decoded.gray_value == record.gray_value);
  }
  for(const Uint16RecordType record :
      {Uint16RecordType{0, 0, std::numeric_limits<uint16>::lowest()}, Uint16RecordType{std::numeric_limits<uint32>::max(), std::numeric_limits<uint8>::max(), std::numeric_limits<uint16>::max()}})
  {
    const auto decoded = image_processing::detail::DecodeWatershedPackedVoxelRecord<uint16>(image_processing::detail::EncodeWatershedPackedVoxelRecord(record));
    REQUIRE(decoded.output == record.output);
    REQUIRE(decoded.status == record.status);
    REQUIRE(decoded.gray_value == record.gray_value);
  }
}

TEST_CASE("NXImageProcessing::WatershedExternalMemory: packed resident-status voxel record preserves output and gray value", "[NXImageProcessing][WatershedFromMarkersEngine]")
{
  using Uint8RecordType = image_processing::detail::WatershedVoxelRecord<uint8>;
  using Uint16RecordType = image_processing::detail::WatershedVoxelRecord<uint16>;
  static_assert(sizeof(image_processing::detail::WatershedPackedResidentStatusVoxelRecordType<uint8>) == 5);
  static_assert(sizeof(image_processing::detail::WatershedPackedResidentStatusVoxelRecordType<uint16>) == 6);

  for(const Uint8RecordType record :
      {Uint8RecordType{0, 0, std::numeric_limits<uint8>::lowest()}, Uint8RecordType{std::numeric_limits<uint32>::max(), std::numeric_limits<uint8>::max(), std::numeric_limits<uint8>::max()}})
  {
    const auto decoded = image_processing::detail::DecodeWatershedPackedResidentStatusVoxelRecord<uint8>(image_processing::detail::EncodeWatershedPackedResidentStatusVoxelRecord(record));
    REQUIRE(decoded.output == record.output);
    REQUIRE(decoded.status == 0);
    REQUIRE(decoded.gray_value == record.gray_value);
  }
  for(const Uint16RecordType record :
      {Uint16RecordType{0, 0, std::numeric_limits<uint16>::lowest()}, Uint16RecordType{std::numeric_limits<uint32>::max(), std::numeric_limits<uint8>::max(), std::numeric_limits<uint16>::max()}})
  {
    const auto decoded = image_processing::detail::DecodeWatershedPackedResidentStatusVoxelRecord<uint16>(image_processing::detail::EncodeWatershedPackedResidentStatusVoxelRecord(record));
    REQUIRE(decoded.output == record.output);
    REQUIRE(decoded.status == 0);
    REQUIRE(decoded.gray_value == record.gray_value);
  }
}

TEST_CASE("NXImageProcessing::WatershedExternalMemory: packed resident-status tiled pages retain complete 32 by 32 tiles", "[NXImageProcessing][WatershedFromMarkersEngine]")
{
  constexpr usize k_ValueCount = 268'435'456;
  constexpr usize k_TargetBytes = 512ULL * 1024ULL * 1024ULL;
  auto planResult = image_processing::detail::CreateWatershedExternalMemoryPlan<uint8>(k_ValueCount, k_TargetBytes);
  SIMPLNX_RESULT_REQUIRE_VALID(planResult);
  const auto& plan = planResult.value();
  REQUIRE(plan.use_packed_resident_status_state);
  REQUIRE_FALSE(plan.use_split_bucket_state);
  REQUIRE(plan.use_tiled_voxel_layout);
  REQUIRE(plan.voxel_record_bytes == 5);
  REQUIRE(plan.voxel_records_per_page == 12'288);
  REQUIRE(plan.voxel_records_per_page % (32ULL * 32) == 0);
  REQUIRE(plan.voxel_records_per_page * plan.voxel_record_bytes == 61'440);
}

TEST_CASE("NXImageProcessing::WatershedExternalMemory: 16 MiB route retains packed resident status and one full initialization page", "[NXImageProcessing][WatershedFromMarkersEngine]")
{
  constexpr usize k_ValueCount = 33'554'432;
  constexpr usize k_TargetBytes = 16ULL * 1024ULL * 1024ULL;
  auto planResult = image_processing::detail::CreateWatershedExternalMemoryPlan<uint8>(k_ValueCount, k_TargetBytes, /*markWatershedLine=*/true);
  SIMPLNX_RESULT_REQUIRE_VALID(planResult);
  const auto& plan = planResult.value();
  REQUIRE(plan.use_packed_resident_status_state);
  REQUIRE(plan.use_resident_status);
  REQUIRE_FALSE(plan.complete_primary_state_cache);
  REQUIRE(plan.use_tiled_voxel_layout);
  REQUIRE(plan.voxel_record_bytes == sizeof(image_processing::detail::WatershedPackedResidentStatusVoxelRecordType<uint8>));
  REQUIRE(plan.transfer_records >= plan.voxel_records_per_page);
  REQUIRE(plan.resident_bytes <= k_TargetBytes);
}

TEST_CASE("NXImageProcessing::WatershedFromMarkersEngine: packed bucket state matches resident ordering", "[NXImageProcessing][WatershedFromMarkersEngine]")
{
  struct Geometry
  {
    usize dim_x;
    usize dim_y;
    usize dim_z;
  };
  const std::array<Geometry, 2> geometries = {{{.dim_x = 9, .dim_y = 7, .dim_z = 1}, {.dim_x = 8, .dim_y = 7, .dim_z = 3}}};
  for(const Geometry& geometry : geometries)
  {
    const usize count = geometry.dim_x * geometry.dim_y * geometry.dim_z;
    std::vector<uint8> gray(count);
    std::vector<uint32> markers(count, 0u);
    for(usize index = 0; index < count; ++index)
    {
      gray[index] = static_cast<uint8>((index * 31) % 19);
    }
    markers[0] = std::numeric_limits<uint32>::max();
    markers[geometry.dim_x + 1] = 1u;
    markers[count - 1] = 2u;
    for(const bool markWatershedLine : {false, true})
    {
      for(const bool fullyConnected : {false, true})
      {
        CAPTURE(geometry.dim_x, geometry.dim_y, geometry.dim_z, markWatershedLine, fullyConnected);
        const auto resident = RunFlood(gray, markers, geometry.dim_x, geometry.dim_y, geometry.dim_z, markWatershedLine, fullyConnected);
        const auto external = RunExternalFlood(gray, markers, geometry.dim_x, geometry.dim_y, geometry.dim_z, markWatershedLine, fullyConnected);
        REQUIRE(external == resident);
      }
    }
  }
}

TEST_CASE("NXImageProcessing::WatershedFromMarkersEngine: packed bucket state uses six-byte raw transfers", "[NXImageProcessing][WatershedFromMarkersEngine]")
{
  constexpr usize k_DimX = 64;
  constexpr usize k_DimY = 64;
  constexpr usize k_ValueCount = k_DimX * k_DimY;
  const std::vector<uint8> gray(k_ValueCount, uint8{7});
  const std::vector<uint32> markers(k_ValueCount, 0);
  const auto stats = std::make_shared<TemporaryRecordStoreStats>();

  const auto output = RunExternalFlood(gray, markers, k_DimX, k_DimY, 1, /*markWatershedLine=*/false, /*fullyConnected=*/false, stats);
  REQUIRE(output == markers);
  REQUIRE(stats->write_bytes == 6 * k_ValueCount);
  REQUIRE(stats->read_bytes == 12 * k_ValueCount);
  REQUIRE(stats->write_byte_counts == std::vector<uint64>{6 * k_ValueCount});
  REQUIRE(stats->read_byte_counts == std::vector<uint64>{6 * k_ValueCount, 6 * k_ValueCount});
}

TEST_CASE("NXImageProcessing::WatershedFromMarkersEngine: packed resident-status bucket state uses five-byte raw transfers", "[NXImageProcessing][WatershedFromMarkersEngine]")
{
  constexpr usize k_DimX = 1024;
  constexpr usize k_DimY = 1024;
  constexpr usize k_ValueCount = k_DimX * k_DimY;
  constexpr usize k_TargetBytes = 5ULL * 1024ULL * 1024ULL;
  const std::vector<uint8> gray(k_ValueCount, uint8{7});
  const std::vector<uint32> markers(k_ValueCount, 0);
  const auto stats = std::make_shared<TemporaryRecordStoreStats>();

  auto planResult = image_processing::detail::CreateWatershedExternalMemoryPlan<uint8>(k_ValueCount, k_TargetBytes, /*markWatershedLine=*/true);
  SIMPLNX_RESULT_REQUIRE_VALID(planResult);
  const auto& plan = planResult.value();
  REQUIRE(plan.use_packed_resident_status_state);
  REQUIRE(plan.use_tiled_voxel_layout);
  auto layoutResult = image_processing::detail::CreateWatershedTiledRecordLayout(SizeVec3Type{k_DimX, k_DimY, 1}, plan.voxel_records_per_page);
  SIMPLNX_RESULT_REQUIRE_VALID(layoutResult);
  const uint64 expectedPageBytes = static_cast<uint64>(plan.voxel_records_per_page) * sizeof(image_processing::detail::WatershedPackedResidentStatusVoxelRecordType<uint8>);
  const usize expectedPageCount = layoutResult.value().record_count / plan.voxel_records_per_page;
  const uint64 expectedPhysicalBytes = static_cast<uint64>(expectedPageCount) * expectedPageBytes;

  const auto output = RunExternalFlood(gray, markers, k_DimX, k_DimY, 1, /*markWatershedLine=*/true, /*fullyConnected=*/false, stats, k_TargetBytes);
  REQUIRE(output == markers);
  REQUIRE(stats->write_bytes == expectedPhysicalBytes);
  REQUIRE(stats->read_bytes == 2 * expectedPhysicalBytes);
  REQUIRE(stats->write_byte_counts == std::vector<uint64>(expectedPageCount, expectedPageBytes));
  REQUIRE(stats->read_byte_counts == std::vector<uint64>(2 * expectedPageCount, expectedPageBytes));
}

TEST_CASE("NXImageProcessing::WatershedExternalMemory: useful endpoint retains complete primary state before extra queue pages", "[NXImageProcessing][WatershedFromMarkersEngine]")
{
  constexpr usize k_ValueCount = 33'554'432;
  auto usefulBytesResult = image_processing::detail::CalculateWatershedUsefulWorkingMemoryBytes<uint8>(k_ValueCount);
  SIMPLNX_RESULT_REQUIRE_VALID(usefulBytesResult);
  auto planResult = image_processing::detail::CreateWatershedExternalMemoryPlan<uint8>(k_ValueCount, usefulBytesResult.value());
  SIMPLNX_RESULT_REQUIRE_VALID(planResult);
  const auto& plan = planResult.value();

  const usize expectedVoxelPages = k_ValueCount / plan.voxel_records_per_page + static_cast<usize>(k_ValueCount % plan.voxel_records_per_page != 0);
  const usize completeBucketPages = plan.bucket_block_count / plan.bucket_blocks_per_page + static_cast<usize>(plan.bucket_block_count % plan.bucket_blocks_per_page != 0);
  REQUIRE(plan.complete_primary_state_cache);
  REQUIRE(plan.voxel_cache_pages == expectedVoxelPages);
  REQUIRE(plan.bucket_cache_pages > 2 * plan.bucket_count);
  REQUIRE(plan.bucket_cache_pages <= completeBucketPages);
  REQUIRE(plan.resident_bytes <= usefulBytesResult.value());
}

TEST_CASE("NXImageProcessing::WatershedExternalMemory: resident status selection follows data size and grant", "[NXImageProcessing][WatershedFromMarkersEngine]")
{
  constexpr usize k_TargetBytes = 512ULL * 1024ULL * 1024ULL;
  constexpr usize k_FittingValueCount = 33'554'432;
  auto fittingResult = image_processing::detail::CreateWatershedExternalMemoryPlan<uint8>(k_FittingValueCount, k_TargetBytes, /*markWatershedLine=*/true);
  SIMPLNX_RESULT_REQUIRE_VALID(fittingResult);
  const auto& fitting = fittingResult.value();
  REQUIRE_FALSE(fitting.use_split_bucket_state);
  REQUIRE(fitting.use_packed_combined_state);
  REQUIRE(fitting.use_resident_status);
  REQUIRE(fitting.voxel_record_bytes == sizeof(image_processing::detail::WatershedPackedVoxelRecordType<uint8>));
  REQUIRE(fitting.input_records_per_page == 0);
  REQUIRE(fitting.input_cache_pages == 0);
  REQUIRE(fitting.resident_status_word_count == (k_FittingValueCount + 63) / 64);
  REQUIRE(fitting.resident_status_bytes == fitting.resident_status_word_count * sizeof(uint64));
  REQUIRE(fitting.resident_bytes <= k_TargetBytes);

  constexpr usize k_LargerCompleteValueCount = 67'108'864;
  auto largerCompleteResult = image_processing::detail::CreateWatershedExternalMemoryPlan<uint8>(k_LargerCompleteValueCount, k_TargetBytes, /*markWatershedLine=*/true);
  SIMPLNX_RESULT_REQUIRE_VALID(largerCompleteResult);
  const auto& largerComplete = largerCompleteResult.value();
  REQUIRE_FALSE(largerComplete.use_split_bucket_state);
  REQUIRE(largerComplete.use_packed_combined_state);
  REQUIRE(largerComplete.use_resident_status);
  REQUIRE(largerComplete.voxel_record_bytes == sizeof(image_processing::detail::WatershedPackedVoxelRecordType<uint8>));
  REQUIRE(largerComplete.input_records_per_page == 0);
  REQUIRE(largerComplete.input_cache_pages == 0);

  constexpr usize k_PartialValueCount = 268'435'456;
  auto partialResult = image_processing::detail::CreateWatershedExternalMemoryPlan<uint8>(k_PartialValueCount, k_TargetBytes, /*markWatershedLine=*/true);
  SIMPLNX_RESULT_REQUIRE_VALID(partialResult);
  REQUIRE_FALSE(partialResult.value().use_split_bucket_state);
  REQUIRE(partialResult.value().use_packed_resident_status_state);
  REQUIRE(partialResult.value().use_resident_status);
  REQUIRE_FALSE(partialResult.value().complete_primary_state_cache);
  REQUIRE(partialResult.value().use_tiled_voxel_layout);
  REQUIRE(partialResult.value().bucket_cache_pages <= 2 * partialResult.value().bucket_count);

  constexpr usize k_TooLargeValueCount = 1'073'741'824;
  auto fallbackResult = image_processing::detail::CreateWatershedExternalMemoryPlan<uint8>(k_TooLargeValueCount, 64ULL * 1024ULL * 1024ULL, /*markWatershedLine=*/true);
  SIMPLNX_RESULT_REQUIRE_VALID(fallbackResult);
  REQUIRE_FALSE(fallbackResult.value().use_split_bucket_state);
  REQUIRE_FALSE(fallbackResult.value().use_resident_status);

  auto noLineResult = image_processing::detail::CreateWatershedExternalMemoryPlan<uint8>(k_FittingValueCount, k_TargetBytes, /*markWatershedLine=*/false);
  SIMPLNX_RESULT_REQUIRE_VALID(noLineResult);
  REQUIRE_FALSE(noLineResult.value().use_resident_status);
  REQUIRE_FALSE(noLineResult.value().use_packed_resident_status_state);
  REQUIRE(noLineResult.value().use_packed_combined_state);
}

TEST_CASE("NXImageProcessing::WatershedExternalMemory: tiled voxel layout is a checked 64-bit bijection", "[NXImageProcessing][WatershedFromMarkersEngine]")
{
  const SizeVec3Type kDims = {65, 34, 9};
  constexpr usize k_RecordsPerPage = 8192;
  auto layoutResult = image_processing::detail::CreateWatershedTiledRecordLayout(kDims, k_RecordsPerPage);
  SIMPLNX_RESULT_REQUIRE_VALID(layoutResult);
  const auto& layout = layoutResult.value();
  REQUIRE(layout.tile_dimensions == SizeVec3Type{32, 32, 8});
  REQUIRE(layout.record_count >= kDims[0] * kDims[1] * kDims[2]);

  std::vector<uint8> seen(layout.record_count, uint8{0});
  const usize logicalCount = kDims[0] * kDims[1] * kDims[2];
  for(usize logicalIndex = 0; logicalIndex < logicalCount; ++logicalIndex)
  {
    auto physicalResult = layout.physicalIndex(logicalIndex);
    SIMPLNX_RESULT_REQUIRE_VALID(physicalResult);
    REQUIRE(physicalResult.value() < layout.record_count);
    REQUIRE(seen[physicalResult.value()] == uint8{0});
    seen[physicalResult.value()] = uint8{1};
  }

  const usize center = (4 * kDims[1] + 10) * kDims[0] + 10;
  auto centerResult = layout.physicalIndex(center);
  auto xResult = layout.physicalIndex(center + 1);
  auto yResult = layout.physicalIndex(center + kDims[0]);
  auto zResult = layout.physicalIndex(center + kDims[0] * kDims[1]);
  SIMPLNX_RESULT_REQUIRE_VALID(centerResult);
  SIMPLNX_RESULT_REQUIRE_VALID(xResult);
  SIMPLNX_RESULT_REQUIRE_VALID(yResult);
  SIMPLNX_RESULT_REQUIRE_VALID(zResult);
  REQUIRE(centerResult.value() / k_RecordsPerPage == xResult.value() / k_RecordsPerPage);
  REQUIRE(centerResult.value() / k_RecordsPerPage == yResult.value() / k_RecordsPerPage);
  REQUIRE(centerResult.value() / k_RecordsPerPage == zResult.value() / k_RecordsPerPage);

  auto createWatershedTiledRecordLayoutResult = image_processing::detail::CreateWatershedTiledRecordLayout(kDims, 0);
  SIMPLNX_RESULT_REQUIRE_INVALID(createWatershedTiledRecordLayoutResult);
}

TEST_CASE("NXImageProcessing::WatershedExternalMemory: reserved plan honors the shared quarter-budget ceiling", "[NXImageProcessing][WatershedFromMarkersEngine][WorkingMemory]")
{
  constexpr usize k_ValueCount = 33'554'432;
  constexpr uint64 k_OneGiB = 1024ULL * 1024ULL * 1024ULL;
  constexpr uint64 k_RequestedBytes = 512ULL * 1024ULL * 1024ULL;
  constexpr uint64 k_ExpectedGrantBytes = 256ULL * 1024ULL * 1024ULL;

  auto& manager = CacheMemoryBudgetManager::Instance();
  const uint64 previousBudget = manager.budgetBytes();
  manager.clear();
  manager.setBudgetBytes(k_OneGiB);

  {
    image_processing::ScopedWorkingMemoryTuningOverride override(k_RequestedBytes);
    auto allocationResult = image_processing::detail::ReserveWatershedExternalMemoryPlan<uint8>(k_ValueCount);
    SIMPLNX_RESULT_REQUIRE_VALID(allocationResult);
    const auto& allocation = allocationResult.value();
    REQUIRE(allocation.reservation.sizeBytes() == k_ExpectedGrantBytes);
    REQUIRE(manager.reservedWorkingMemoryBytes() == k_ExpectedGrantBytes);
    REQUIRE(allocation.plan.resident_bytes <= k_ExpectedGrantBytes);

    auto baselineResult = image_processing::detail::CreateWatershedExternalMemoryPlan<uint8>(k_ValueCount);
    SIMPLNX_RESULT_REQUIRE_VALID(baselineResult);
    REQUIRE(allocation.plan.voxel_cache_pages > baselineResult.value().voxel_cache_pages);
  }

  REQUIRE(manager.reservedWorkingMemoryBytes() == 0);
  manager.setBudgetBytes(previousBudget);
}

TEST_CASE("NXImageProcessing::WatershedExternalMemory: production request scales across live cache budgets", "[NXImageProcessing][WatershedFromMarkersEngine][WorkingMemory]")
{
  constexpr usize k_ValueCount = 33'554'432;
  constexpr uint64 k_MiB = 1024ULL * 1024ULL;
  const std::array<uint64, 3> cacheBudgets = {256 * k_MiB, 512 * k_MiB, 1024 * k_MiB};

  // Cache budgets of at most 1 GiB avoid the machine-dependent upper cap.
  auto& manager = CacheMemoryBudgetManager::Instance();
  const uint64 previousBudget = manager.budgetBytes();
  manager.clear();
  uint64 previousGrant = 0;
  for(const uint64 cacheBudget : cacheBudgets)
  {
    REQUIRE_FALSE(manager.setBudgetBytes(cacheBudget));
    {
      auto allocationResult = image_processing::detail::ReserveWatershedExternalMemoryPlan<uint8>(k_ValueCount);
      SIMPLNX_RESULT_REQUIRE_VALID(allocationResult);
      const auto& allocation = allocationResult.value();
      REQUIRE(allocation.reservation.sizeBytes() > previousGrant);
      REQUIRE(allocation.reservation.sizeBytes() <= cacheBudget / 4);
      REQUIRE(allocation.plan.resident_bytes <= allocation.reservation.sizeBytes());
      previousGrant = allocation.reservation.sizeBytes();
    }
    REQUIRE(manager.reservedWorkingMemoryBytes() == 0);
  }
  manager.setBudgetBytes(previousBudget);
}

TEST_CASE("NXImageProcessing::WatershedFromMarkersEngine: resident bucket working state is dataset-scaled and requires a complete reservation",
          "[NXImageProcessing][WatershedFromMarkersEngine][WorkingMemory]")
{
  constexpr usize k_ValueCount = 4'194'304;
  constexpr uint64 k_MiB = 1024ULL * 1024ULL;
  constexpr usize k_ExpectedBytesPerValue = sizeof(uint8) + 2 * sizeof(uint32) + sizeof(uint8) + image_processing::detail::k_WatershedResidentQueueBytesPerValue;
  constexpr usize k_ExpectedBucketBytes = (usize{1} << 8) * image_processing::detail::k_WatershedResidentBucketHeadroomBytes;

  auto requiredResult = image_processing::detail::CalculateWatershedResidentWorkingMemoryBytes<uint8>(k_ValueCount, /*markWatershedLine=*/true);
  SIMPLNX_RESULT_REQUIRE_VALID(requiredResult);
  REQUIRE(requiredResult.value() == k_ValueCount * k_ExpectedBytesPerValue + k_ExpectedBucketBytes);

  auto halfDatasetResult = image_processing::detail::CalculateWatershedResidentWorkingMemoryBytes<uint8>(k_ValueCount / 2, /*markWatershedLine=*/true);
  SIMPLNX_RESULT_REQUIRE_VALID(halfDatasetResult);
  REQUIRE(halfDatasetResult.value() < requiredResult.value());
  auto noLineResult = image_processing::detail::CalculateWatershedResidentWorkingMemoryBytes<uint8>(k_ValueCount, /*markWatershedLine=*/false);
  SIMPLNX_RESULT_REQUIRE_VALID(noLineResult);
  REQUIRE(noLineResult.value() < requiredResult.value());
  auto calculateWatershedResidentWorkingMemoryBytesResult = image_processing::detail::CalculateWatershedResidentWorkingMemoryBytes<float32>(k_ValueCount, /*markWatershedLine=*/true);
  SIMPLNX_RESULT_REQUIRE_INVALID(calculateWatershedResidentWorkingMemoryBytesResult);

  // Cache budgets of at most 1 GiB avoid the machine-dependent upper cap.
  auto& manager = CacheMemoryBudgetManager::Instance();
  const uint64 previousBudget = manager.budgetBytes();
  manager.clear();
  REQUIRE_FALSE(manager.setBudgetBytes(512 * k_MiB));
  {
    auto allocationResult = image_processing::detail::ReserveWatershedResidentWorkingMemory<uint8>(k_ValueCount, /*markWatershedLine=*/true);
    SIMPLNX_RESULT_REQUIRE_VALID(allocationResult);
    REQUIRE_FALSE(allocationResult.value().holdsCompleteState());
    REQUIRE(allocationResult.value().reservation.sizeBytes() == 128 * k_MiB);
  }
  REQUIRE(manager.reservedWorkingMemoryBytes() == 0);

  REQUIRE_FALSE(manager.setBudgetBytes(1024 * k_MiB));
  {
    auto allocationResult = image_processing::detail::ReserveWatershedResidentWorkingMemory<uint8>(k_ValueCount, /*markWatershedLine=*/true);
    SIMPLNX_RESULT_REQUIRE_VALID(allocationResult);
    REQUIRE(allocationResult.value().holdsCompleteState());
    REQUIRE(allocationResult.value().reservation.sizeBytes() == requiredResult.value());
  }
  REQUIRE(manager.reservedWorkingMemoryBytes() == 0);
  manager.setBudgetBytes(previousBudget);
}

TEST_CASE("NXImageProcessing::WatershedExternalMemory: external min-heap preserves level and FIFO order", "[NXImageProcessing][WatershedFromMarkersEngine]")
{
  using HeapType = image_processing::detail::WatershedExternalMinHeap<int32>;
  TemporaryRecordStoreConfig config;
  config.record_size = sizeof(image_processing::detail::WatershedHeapRecord<int32>);
  config.max_records_per_batch = 4;
  config.initial_record_count = 8;
  auto storeResult = InMemoryTemporaryRecordStore::Create(config);
  SIMPLNX_RESULT_REQUIRE_VALID(storeResult);
  std::atomic_bool shouldCancel{false};
  auto heapResult = HeapType::Create(std::move(storeResult.value()), /*recordsPerPage=*/2, /*maximumPages=*/2, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(heapResult);
  auto& heap = *heapResult.value();

  auto pushResult = heap.push(5, 50);
  SIMPLNX_RESULT_REQUIRE_VALID(pushResult);
  auto pushResult2 = heap.push(1, 10);
  SIMPLNX_RESULT_REQUIRE_VALID(pushResult2);
  auto pushResult3 = heap.push(5, 51);
  SIMPLNX_RESULT_REQUIRE_VALID(pushResult3);
  auto pushResult4 = heap.push(-2, 20);
  SIMPLNX_RESULT_REQUIRE_VALID(pushResult4);
  auto pushResult5 = heap.push(image_processing::detail::WatershedEffectiveLevel<int32>(3, 5), 52);
  SIMPLNX_RESULT_REQUIRE_VALID(pushResult5);
  auto pushResult6 = heap.push(image_processing::detail::WatershedEffectiveLevel<int32>(8, 5), 80);
  SIMPLNX_RESULT_REQUIRE_VALID(pushResult6);

  const std::array<std::pair<int32, int64>, 6> expected = {{{-2, 20}, {1, 10}, {5, 50}, {5, 51}, {5, 52}, {8, 80}}};
  for(const auto& [level, flatIndex] : expected)
  {
    auto popResult = heap.pop();
    SIMPLNX_RESULT_REQUIRE_VALID(popResult);
    REQUIRE(popResult.value().level == level);
    REQUIRE(popResult.value().flat_index == flatIndex);
  }
  REQUIRE(heap.empty());
  auto popResult2 = heap.pop();
  SIMPLNX_RESULT_REQUIRE_INVALID(popResult2);
  auto flushResult = heap.flush();
  SIMPLNX_RESULT_REQUIRE_VALID(flushResult);

  shouldCancel = true;
  auto pushResult7 = heap.push(1, 1);
  SIMPLNX_RESULT_REQUIRE_INVALID(pushResult7);
}

TEST_CASE("NXImageProcessing::WatershedExternalMemory: external min-heap rejects capacity and provider metadata", "[NXImageProcessing][WatershedFromMarkersEngine]")
{
  using HeapType = image_processing::detail::WatershedExternalMinHeap<float32>;
  std::atomic_bool shouldCancel{false};

  TemporaryRecordStoreConfig smallConfig;
  smallConfig.record_size = sizeof(image_processing::detail::WatershedHeapRecord<float32>);
  smallConfig.max_records_per_batch = 2;
  smallConfig.initial_record_count = 2;
  auto smallStore = InMemoryTemporaryRecordStore::Create(smallConfig);
  SIMPLNX_RESULT_REQUIRE_VALID(smallStore);
  auto heapResult = HeapType::Create(std::move(smallStore.value()), /*recordsPerPage=*/2, /*maximumPages=*/1, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(heapResult);
  auto pushResult = heapResult.value()->push(1.5f, 1);
  SIMPLNX_RESULT_REQUIRE_VALID(pushResult);
  auto pushResult2 = heapResult.value()->push(1.5f, 2);
  SIMPLNX_RESULT_REQUIRE_VALID(pushResult2);
  auto pushResult3 = heapResult.value()->push(1.5f, 3);
  SIMPLNX_RESULT_REQUIRE_INVALID(pushResult3);

  TemporaryRecordStoreConfig wrongConfig = smallConfig;
  wrongConfig.record_size = sizeof(uint8);
  auto wrongStore = InMemoryTemporaryRecordStore::Create(wrongConfig);
  SIMPLNX_RESULT_REQUIRE_VALID(wrongStore);
  auto createResult = HeapType::Create(std::move(wrongStore.value()), /*recordsPerPage=*/2, /*maximumPages=*/1, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_INVALID(createResult);
}

TEST_CASE("NXImageProcessing::WatershedExternalMemory: fixed-level external buckets preserve numeric and FIFO order", "[NXImageProcessing][WatershedFromMarkersEngine]")
{
  using BlockType = image_processing::detail::WatershedQueueBlock;
  using QueueType = image_processing::detail::WatershedExternalBucketQueue<int16>;
  TemporaryRecordStoreConfig config;
  config.record_size = sizeof(BlockType);
  config.max_records_per_batch = 2;
  config.initial_record_count = 8;
  auto storeResult = InMemoryTemporaryRecordStore::Create(config);
  SIMPLNX_RESULT_REQUIRE_VALID(storeResult);
  std::atomic_bool shouldCancel{false};
  constexpr uint64 k_Capacity = static_cast<uint64>(std::numeric_limits<uint32>::max()) + 16;
  auto queueResult = QueueType::Create(std::move(storeResult.value()), /*recordsPerPage=*/2, /*maximumPages=*/2, k_Capacity, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(queueResult);
  auto& queue = *queueResult.value();

  auto pushResult = queue.push(5, 0);
  SIMPLNX_RESULT_REQUIRE_VALID(pushResult);
  auto pushResult2 = queue.push(-2, 1);
  SIMPLNX_RESULT_REQUIRE_VALID(pushResult2);
  auto pushResult3 = queue.push(5, 2);
  SIMPLNX_RESULT_REQUIRE_VALID(pushResult3);
  auto pushResult4 = queue.push(std::numeric_limits<int16>::lowest(), 3);
  SIMPLNX_RESULT_REQUIRE_VALID(pushResult4);
  auto pushResult5 = queue.push(std::numeric_limits<int16>::max(), 4);
  SIMPLNX_RESULT_REQUIRE_VALID(pushResult5);
  const int64 largeFlatIndex = static_cast<int64>(std::numeric_limits<uint32>::max()) + 7;
  auto pushResult6 = queue.push(image_processing::detail::WatershedEffectiveLevel<int16>(3, 5), largeFlatIndex);
  SIMPLNX_RESULT_REQUIRE_VALID(pushResult6);

  const std::array<std::pair<int16, int64>, 6> expected = {{{std::numeric_limits<int16>::lowest(), 3}, {-2, 1}, {5, 0}, {5, 2}, {5, largeFlatIndex}, {std::numeric_limits<int16>::max(), 4}}};
  for(const auto& [level, flatIndex] : expected)
  {
    auto popResult = queue.pop();
    SIMPLNX_RESULT_REQUIRE_VALID(popResult);
    REQUIRE(popResult.value().level == level);
    REQUIRE(popResult.value().flat_index == flatIndex);
  }
  REQUIRE(queue.empty());
  auto popResult2 = queue.pop();
  SIMPLNX_RESULT_REQUIRE_INVALID(popResult2);

  auto pushResult7 = queue.push(7, 6);
  SIMPLNX_RESULT_REQUIRE_VALID(pushResult7);
  auto pushResult8 = queue.push(7, 7);
  SIMPLNX_RESULT_REQUIRE_VALID(pushResult8);
  auto firstInterleaved = queue.pop();
  SIMPLNX_RESULT_REQUIRE_VALID(firstInterleaved);
  REQUIRE(firstInterleaved.value().flat_index == 6);
  auto pushResult9 = queue.push(7, largeFlatIndex);
  SIMPLNX_RESULT_REQUIRE_VALID(pushResult9);
  auto secondInterleaved = queue.pop();
  auto thirdInterleaved = queue.pop();
  SIMPLNX_RESULT_REQUIRE_VALID(secondInterleaved);
  SIMPLNX_RESULT_REQUIRE_VALID(thirdInterleaved);
  REQUIRE(secondInterleaved.value().flat_index == 7);
  REQUIRE(thirdInterleaved.value().flat_index == largeFlatIndex);
  REQUIRE(queue.empty());
  auto flushResult = queue.flush();
  SIMPLNX_RESULT_REQUIRE_VALID(flushResult);
}

TEST_CASE("NXImageProcessing::WatershedFromMarkersEngine: injected external flood matches resident ordering", "[NXImageProcessing][WatershedFromMarkersEngine]")
{
  struct Geometry
  {
    usize dim_x;
    usize dim_y;
    usize dim_z;
  };
  const std::array<Geometry, 2> geometries = {{{.dim_x = 9, .dim_y = 7, .dim_z = 1}, {.dim_x = 8, .dim_y = 7, .dim_z = 3}}};
  for(const Geometry& geometry : geometries)
  {
    const usize count = geometry.dim_x * geometry.dim_y * geometry.dim_z;
    std::vector<int32> gray(count);
    std::vector<uint32> markers(count, 0u);
    for(usize index = 0; index < count; ++index)
    {
      gray[index] = static_cast<int32>((index * 31) % 19) - 9;
    }
    markers[0] = std::numeric_limits<uint32>::max();
    markers[geometry.dim_x + 1] = 1u;
    markers[count - 1] = 2u;

    for(const bool markWatershedLine : {false, true})
    {
      for(const bool fullyConnected : {false, true})
      {
        CAPTURE(geometry.dim_x, geometry.dim_y, geometry.dim_z, markWatershedLine, fullyConnected);
        const std::vector<uint32> resident = RunFlood(gray, markers, geometry.dim_x, geometry.dim_y, geometry.dim_z, markWatershedLine, fullyConnected);
        const std::vector<uint32> external = RunExternalFlood(gray, markers, geometry.dim_x, geometry.dim_y, geometry.dim_z, markWatershedLine, fullyConnected);
        REQUIRE(external == resident);
      }
    }

    std::ranges::fill(markers, 0u);
    REQUIRE(RunExternalFlood(gray, markers, geometry.dim_x, geometry.dim_y, geometry.dim_z, true, false) == RunFlood(gray, markers, geometry.dim_x, geometry.dim_y, geometry.dim_z, true, false));
  }
}

TEST_CASE("NXImageProcessing::WatershedFromMarkersEngine: external initialization failure preserves output", "[NXImageProcessing][WatershedFromMarkersEngine]")
{
  constexpr usize k_DimX = 5;
  constexpr usize k_DimY = 4;
  constexpr usize k_ValueCount = k_DimX * k_DimY;
  constexpr uint32 k_Poison = 73u;
  DataStore<int32> inputStore(ShapeType{1, k_DimY, k_DimX}, ShapeType{1}, 2);
  DataStore<uint32> markerStore(ShapeType{1, k_DimY, k_DimX}, ShapeType{1}, 0u);
  markerStore.setValue(0, 1u);
  DataStore<uint32> outputStore(ShapeType{1, k_DimY, k_DimX}, ShapeType{1}, k_Poison);
  auto planResult = image_processing::detail::CreateWatershedExternalMemoryPlan<int32>(k_ValueCount);
  SIMPLNX_RESULT_REQUIRE_VALID(planResult);
  const auto& plan = planResult.value();

  TemporaryRecordStoreConfig voxelConfig;
  voxelConfig.record_size = plan.voxel_record_bytes;
  voxelConfig.max_records_per_batch = std::max(plan.voxel_records_per_page, plan.transfer_records);
  voxelConfig.initial_record_count = k_ValueCount;
  voxelConfig.read_only = true;
  auto voxelStore = InMemoryTemporaryRecordStore::Create(voxelConfig);
  SIMPLNX_RESULT_REQUIRE_VALID(voxelStore);

  TemporaryRecordStoreConfig heapConfig;
  heapConfig.record_size = sizeof(image_processing::detail::WatershedHeapRecord<int32>);
  heapConfig.max_records_per_batch = plan.heap_records_per_page;
  heapConfig.initial_record_count = k_ValueCount;
  auto heapStore = InMemoryTemporaryRecordStore::Create(heapConfig);
  SIMPLNX_RESULT_REQUIRE_VALID(heapStore);

  std::atomic_bool shouldCancel{false};
  const Result<> result = ApplyWatershedFromMarkersExternal<int32>(inputStore, markerStore, outputStore, SizeVec3Type{k_DimX, k_DimY, 1}, /*markWatershedLine=*/true, /*fullyConnected=*/false,
                                                                   std::numeric_limits<uint32>::max(), shouldCancel, std::move(voxelStore.value()), std::move(heapStore.value()), plan);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().front().code == -79057);
  for(const uint32 value : outputStore)
  {
    REQUIRE(value == k_Poison);
  }
}
