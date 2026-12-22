#include "simplnx/Utilities/ImageProcessing/StreamingStatistics.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/UnitTest/RequireValue.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"
#include "simplnx/Utilities/ImageProcessing/WorkingMemory.hpp"

#include <catch2/catch.hpp>
#include <nonstd/expected.hpp>

#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <limits>
#include <mutex>
#include <numbers>
#include <numeric>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace nx::core;

namespace
{
template <class T>
class OocStatisticsStore : public DataStore<T>
{
public:
  explicit OocStatisticsStore(usize valueCount)
  : DataStore<T>(ShapeType{valueCount}, ShapeType{1}, T{})
  {
  }

  IDataStore::StoreType getStoreType() const override
  {
    return IDataStore::StoreType::OutOfCore;
  }

  Result<> copyIntoBuffer(usize startIndex, nonstd::span<T> buffer) const override
  {
    {
      std::lock_guard<std::mutex> lock(m_Mutex);
      ++m_ActiveReads;
      m_MaxConcurrentReads = std::max(m_MaxConcurrentReads, m_ActiveReads);
      m_ReadBatchValues.push_back(buffer.size());
    }
    Result<> result = DataStore<T>::copyIntoBuffer(startIndex, buffer);
    usize completedReads = 0;
    {
      std::lock_guard<std::mutex> lock(m_Mutex);
      --m_ActiveReads;
      completedReads = m_ReadBatchValues.size();
    }
    if(m_Cancel != nullptr && m_CancelAfterReadCalls > 0 && completedReads >= m_CancelAfterReadCalls)
    {
      m_Cancel->store(true);
    }
    if(result.valid() && completedReads <= m_ReadResults.size())
    {
      return m_ReadResults.at(completedReads - 1);
    }
    return result;
  }

  void setReadResults(std::vector<Result<>> results)
  {
    m_ReadResults = std::move(results);
  }

  void cancelAfterReadCalls(std::atomic_bool& shouldCancel, usize readCalls)
  {
    m_Cancel = &shouldCancel;
    m_CancelAfterReadCalls = readCalls;
  }

  [[nodiscard]] std::vector<usize> readBatchValues() const
  {
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_ReadBatchValues;
  }

  [[nodiscard]] usize maxConcurrentReads() const
  {
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_MaxConcurrentReads;
  }

private:
  mutable std::mutex m_Mutex;
  mutable std::vector<usize> m_ReadBatchValues;
  mutable usize m_ActiveReads = 0;
  mutable usize m_MaxConcurrentReads = 0;
  std::atomic_bool* m_Cancel = nullptr;
  std::vector<Result<>> m_ReadResults;
  usize m_CancelAfterReadCalls = 0;
};

class StatisticsCacheBudgetScope
{
public:
  explicit StatisticsCacheBudgetScope(uint64 budgetBytes)
  : m_Manager(CacheMemoryBudgetManager::Instance())
  , m_PreviousBudget(m_Manager.budgetBytes())
  {
    m_Manager.clear();
    m_Manager.setBudgetBytes(budgetBytes);
  }

  ~StatisticsCacheBudgetScope()
  {
    m_Manager.clear();
    m_Manager.setBudgetBytes(m_PreviousBudget);
  }

  StatisticsCacheBudgetScope(const StatisticsCacheBudgetScope&) = delete;
  StatisticsCacheBudgetScope(StatisticsCacheBudgetScope&&) = delete;
  StatisticsCacheBudgetScope& operator=(const StatisticsCacheBudgetScope&) = delete;
  StatisticsCacheBudgetScope& operator=(StatisticsCacheBudgetScope&&) = delete;

private:
  CacheMemoryBudgetManager& m_Manager;
  uint64 m_PreviousBudget = 0;
};

template <class T>
void RequireStatisticsExactlyEqual(const image_processing::ArrayStatistics<T>& actual, const image_processing::ArrayStatistics<T>& expected)
{
  REQUIRE(actual.count == expected.count);
  REQUIRE(actual.min == expected.min);
  REQUIRE(actual.max == expected.max);
  REQUIRE(actual.sum == expected.sum);
  REQUIRE(actual.sum_of_squares == expected.sum_of_squares);
  REQUIRE(actual.mean == expected.mean);
  REQUIRE(actual.variance == expected.variance);
  REQUIRE(actual.sigma == expected.sigma);
}

template <class T>
image_processing::ArrayMinMax<T> ComputeSerialMinMaxReference(const std::vector<T>& values)
{
  image_processing::ArrayMinMax<T> result;
  result.count = values.size();
  if(values.empty())
  {
    return result;
  }
  result.min = values.front();
  result.max = values.front();
  for(usize index = 1; index < values.size(); ++index)
  {
    if(values[index] < result.min)
    {
      result.min = values[index];
    }
    if(values[index] > result.max)
    {
      result.max = values[index];
    }
  }
  return result;
}

void RequireMinMaxBitsEqual(const image_processing::ArrayMinMax<float32>& actual, const image_processing::ArrayMinMax<float32>& expected)
{
  REQUIRE(actual.count == expected.count);
  REQUIRE(std::bit_cast<uint32>(actual.min) == std::bit_cast<uint32>(expected.min));
  REQUIRE(std::bit_cast<uint32>(actual.max) == std::bit_cast<uint32>(expected.max));
}
} // namespace

TEST_CASE("NXImageProcessing::StreamingStatistics: OOC default scan reservation scales with input bytes", "[NXImageProcessing][StreamingStatistics][WorkingMemory]")
{
  constexpr uint64 k_MiB = 1024ULL * 1024ULL;
  constexpr usize k_ValueCount = 384ULL * k_MiB / sizeof(int16);
  OocStatisticsStore<int16> store(1);
  auto& manager = CacheMemoryBudgetManager::Instance();
  const uint64 previousBudget = manager.budgetBytes();
  manager.clear();
  manager.setBudgetBytes(384 * k_MiB);
  {
    auto planResult = image_processing::detail::CreateStreamingScanBufferPlan(store, k_ValueCount);
    SIMPLNX_RESULT_REQUIRE_VALID(planResult);
    REQUIRE(planResult.value().reservation.sizeBytes() == 96 * k_MiB);
    REQUIRE(planResult.value().batch_values == (96 * k_MiB) / sizeof(int16));
  }
  REQUIRE(manager.reservedWorkingMemoryBytes() == 0);
  manager.setBudgetBytes(previousBudget);
}

TEST_CASE("NXImageProcessing::StreamingStatistics: OOC scan rejects a grant smaller than one input value", "[NXImageProcessing][StreamingStatistics][WorkingMemory]")
{
  OocStatisticsStore<float32> store(1);
  const StatisticsCacheBudgetScope budgetScope(4);
  const image_processing::ScopedWorkingMemoryTuningOverride workingMemoryOverride(1);
  const auto planResult = image_processing::detail::CreateStreamingScanBufferPlan(store);
  SIMPLNX_RESULT_REQUIRE_INVALID(planResult);
  REQUIRE(planResult.errors()[0].code == -8790);
  REQUIRE(planResult.errors()[0].message.find("1-byte") != std::string::npos);
  REQUIRE(planResult.errors()[0].message.find("4-byte") != std::string::npos);
  REQUIRE(CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes() == 0);
}

TEST_CASE("NXImageProcessing::StreamingStatistics: OOC normalize blocks match in-memory statistics exactly with serial bounded reads", "[NXImageProcessing][StreamingStatistics][WorkingMemory]")
{
  constexpr usize k_BlockValues = image_processing::detail::k_NormalizeStatisticsBlockValues;
  constexpr usize k_ValueCount = 3 * k_BlockValues + 17;
  constexpr uint64 k_GrantedBytes = 2ULL * (k_BlockValues * sizeof(float64) + sizeof(image_processing::detail::NormalizeStatisticsBlock<float64>));
  DataStore<float64> inMemoryStore(ShapeType{k_ValueCount}, ShapeType{1}, 0.0);
  OocStatisticsStore<float64> oocStore(k_ValueCount);
  constexpr std::array<float64, 8> k_Pattern = {1.0e12, 1.0, -1.0e12, 0.125, std::numbers::pi, -2.75, 1.0e-9, -1.0e-9};
  for(usize index = 0; index < k_ValueCount; ++index)
  {
    const float64 value = k_Pattern[index % k_Pattern.size()];
    inMemoryStore.setValue(index, value);
    oocStore.setValue(index, value);
  }

  const StatisticsCacheBudgetScope budgetScope(4 * k_GrantedBytes);
  const image_processing::ScopedWorkingMemoryTuningOverride workingMemoryOverride(k_GrantedBytes);
  std::atomic_bool shouldCancel{false};
  const auto expectedResult = image_processing::ComputeNormalizeStatistics<float64>(inMemoryStore, shouldCancel);
  const auto actualResult = image_processing::ComputeNormalizeStatistics<float64>(oocStore, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(expectedResult);
  SIMPLNX_RESULT_REQUIRE_VALID(actualResult);
  RequireStatisticsExactlyEqual(actualResult.value(), expectedResult.value());

  const usize workerBlocks = std::max<usize>(1, static_cast<usize>(std::thread::hardware_concurrency()));
  const usize batchBlocks = std::min<usize>(2, workerBlocks);
  const usize batchValues = batchBlocks * k_BlockValues;
  std::vector<usize> expectedReads;
  for(usize start = 0; start < k_ValueCount; start += batchValues)
  {
    expectedReads.push_back(std::min(batchValues, k_ValueCount - start));
  }
  REQUIRE(oocStore.readBatchValues() == expectedReads);
  REQUIRE(oocStore.maxConcurrentReads() == 1);
}

TEST_CASE("NXImageProcessing::StreamingStatistics: OOC normalize handles a total shorter than one statistics block", "[NXImageProcessing][StreamingStatistics][WorkingMemory]")
{
  constexpr usize k_ValueCount = image_processing::detail::k_NormalizeStatisticsBlockValues / 2 + 3;
  constexpr uint64 k_GrantedBytes = static_cast<uint64>(k_ValueCount) * sizeof(float32);
  DataStore<float32> inMemoryStore(ShapeType{k_ValueCount}, ShapeType{1}, 0.0f);
  OocStatisticsStore<float32> oocStore(k_ValueCount);
  for(usize index = 0; index < k_ValueCount; ++index)
  {
    const float32 value = static_cast<float32>(static_cast<int32>(index % 257) - 128) * 0.25f;
    inMemoryStore.setValue(index, value);
    oocStore.setValue(index, value);
  }

  const StatisticsCacheBudgetScope budgetScope(4 * k_GrantedBytes);
  const image_processing::ScopedWorkingMemoryTuningOverride workingMemoryOverride(k_GrantedBytes);
  std::atomic_bool shouldCancel{false};
  const auto expectedResult = image_processing::ComputeNormalizeStatistics<float32>(inMemoryStore, shouldCancel);
  const auto actualResult = image_processing::ComputeNormalizeStatistics<float32>(oocStore, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(expectedResult);
  SIMPLNX_RESULT_REQUIRE_VALID(actualResult);
  RequireStatisticsExactlyEqual(actualResult.value(), expectedResult.value());
  REQUIRE(oocStore.readBatchValues() == std::vector<usize>{k_ValueCount});
  REQUIRE(oocStore.maxConcurrentReads() == 1);
}

TEST_CASE("NXImageProcessing::StreamingStatistics: an under-block OOC grant preserves fixed-block arithmetic with bounded reads", "[NXImageProcessing][StreamingStatistics][WorkingMemory]")
{
  constexpr usize k_BlockValues = image_processing::detail::k_NormalizeStatisticsBlockValues;
  constexpr usize k_ValueCount = k_BlockValues + 19;
  constexpr usize k_GrantedValues = k_BlockValues / 2 - 1;
  constexpr uint64 k_GrantedBytes = static_cast<uint64>(k_GrantedValues) * sizeof(float64);
  DataStore<float64> inMemoryStore(ShapeType{k_ValueCount}, ShapeType{1}, 0.0);
  OocStatisticsStore<float64> oocStore(k_ValueCount);
  constexpr std::array<float64, 8> k_Pattern = {1.0e12, 1.0, -1.0e12, 0.125, std::numbers::pi, -2.75, 1.0e-9, -1.0e-9};
  for(usize index = 0; index < k_ValueCount; ++index)
  {
    const float64 value = k_Pattern[index % k_Pattern.size()];
    inMemoryStore.setValue(index, value);
    oocStore.setValue(index, value);
  }

  const StatisticsCacheBudgetScope budgetScope(4 * k_GrantedBytes);
  const image_processing::ScopedWorkingMemoryTuningOverride workingMemoryOverride(k_GrantedBytes);
  std::atomic_bool shouldCancel{false};
  const auto expectedResult = image_processing::ComputeNormalizeStatistics<float64>(inMemoryStore, shouldCancel);
  const auto actualResult = image_processing::ComputeNormalizeStatistics<float64>(oocStore, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(expectedResult);
  SIMPLNX_RESULT_REQUIRE_VALID(actualResult);
  RequireStatisticsExactlyEqual(actualResult.value(), expectedResult.value());
  REQUIRE(oocStore.readBatchValues() == std::vector<usize>{k_GrantedValues, k_GrantedValues, 2, k_ValueCount - k_BlockValues});
  REQUIRE(oocStore.maxConcurrentReads() == 1);
}

TEST_CASE("NXImageProcessing::StreamingStatistics: cancellation after the final OOC read skips its block merge", "[NXImageProcessing][StreamingStatistics][WorkingMemory]")
{
  constexpr usize k_BlockValues = image_processing::detail::k_NormalizeStatisticsBlockValues;
  constexpr usize k_ValueCount = 2 * k_BlockValues + 17;
  constexpr uint64 k_GrantedBytes = static_cast<uint64>(k_BlockValues) * sizeof(int16);
  OocStatisticsStore<int16> oocStore(k_ValueCount);
  for(usize index = 0; index < k_ValueCount; ++index)
  {
    oocStore.setValue(index, static_cast<int16>(index % 101));
  }

  const StatisticsCacheBudgetScope budgetScope(4 * k_GrantedBytes);
  const image_processing::ScopedWorkingMemoryTuningOverride workingMemoryOverride(k_GrantedBytes);
  std::atomic_bool shouldCancel{false};
  oocStore.cancelAfterReadCalls(shouldCancel, 3);
  const auto result = image_processing::ComputeNormalizeStatistics<int16>(oocStore, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE(shouldCancel.load());
  REQUIRE(result.value().count == 2 * k_BlockValues);
  REQUIRE(oocStore.readBatchValues() == std::vector<usize>{k_BlockValues, k_BlockValues, 17});
  REQUIRE(oocStore.maxConcurrentReads() == 1);
}

TEMPLATE_TEST_CASE("NXImageProcessing::StreamingStatistics: ComputeArraySum matches serial statistics sum", "[NXImageProcessing][StreamingStatistics]", int16, uint16, float32, float64)
{
  using T = TestType;
  std::vector<T> values = {static_cast<T>(1), static_cast<T>(3), static_cast<T>(5), static_cast<T>(7), static_cast<T>(11), static_cast<T>(13), static_cast<T>(17)};
  DataStore<T> store(ShapeType{values.size()}, ShapeType{1}, T{});
  const Result<> copyResult = store.copyFromBuffer(0, values);
  SIMPLNX_RESULT_REQUIRE_VALID(copyResult);
  std::atomic_bool shouldCancel{false};
  const auto statistics = image_processing::ComputeArrayStatistics(store, shouldCancel);
  const auto sum = image_processing::ComputeArraySum(store, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(statistics);
  SIMPLNX_RESULT_REQUIRE_VALID(sum);
  REQUIRE(sum.value() == statistics.value().sum);
}

TEST_CASE("NXImageProcessing::StreamingStatistics: ComputeArraySum OOC blocks are serial with a short final batch", "[NXImageProcessing][StreamingStatistics][WorkingMemory]")
{
  constexpr usize k_BlockValues = image_processing::detail::k_NormalizeStatisticsBlockValues;
  constexpr usize k_ValueCount = 2 * k_BlockValues + 17;
  const std::array<float64, 8> pattern = {1.0e16, 1.0, -1.0e16, 0.125, std::numbers::pi, -2.75, 1.0e-9, -1.0e-9};
  OocStatisticsStore<float64> oocStore(k_ValueCount);
  DataStore<float64> inMemoryStore(ShapeType{k_ValueCount}, ShapeType{1}, 0.0);
  for(usize index = 0; index < k_ValueCount; ++index)
  {
    const float64 value = pattern[index % pattern.size()];
    oocStore.setValue(index, value);
    inMemoryStore.setValue(index, value);
  }
  image_processing::ScopedWorkingMemoryTuningOverride tuningOverride(k_BlockValues * sizeof(float64));
  std::atomic_bool shouldCancel{false};
  const auto expected = image_processing::ComputeArrayStatistics(inMemoryStore, shouldCancel);
  const auto actual = image_processing::ComputeArraySum(oocStore, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(expected);
  SIMPLNX_RESULT_REQUIRE_VALID(actual);
  REQUIRE(actual.value() == expected.value().sum);
  REQUIRE(oocStore.readBatchValues() == std::vector<usize>{k_BlockValues, k_BlockValues, 17});
  REQUIRE(oocStore.maxConcurrentReads() == 1);
}

TEST_CASE("NXImageProcessing::StreamingStatistics: exact integral sum plan is bounded and overflow-safe", "[NXImageProcessing][StreamingStatistics][WorkingMemory]")
{
  constexpr usize k_BlockValues = image_processing::detail::k_ArraySumBlockValues;
  constexpr usize k_ValueBytes = sizeof(int16);
  constexpr usize k_TwoBlockPayload = 2 * k_BlockValues * k_ValueBytes + 2 * sizeof(int64);
  const auto plan = unit_test::RequireValue(image_processing::detail::CreateExactIntegralSumBatchPlan(/*totalValues=*/2 * k_BlockValues + 17, k_ValueBytes, k_TwoBlockPayload, /*workerCount=*/8));
  REQUIRE(plan.batch_values == 2 * k_BlockValues);
  REQUIRE(plan.block_capacity == 2);
  REQUIRE(plan.resident_bytes == k_TwoBlockPayload);

  REQUIRE_FALSE(image_processing::detail::CreateExactIntegralSumBatchPlan(/*totalValues=*/k_BlockValues, k_ValueBytes,
                                                                          /*availableBytes=*/k_BlockValues * k_ValueBytes, /*workerCount=*/8)
                    .has_value());
  REQUIRE_FALSE(image_processing::detail::CreateExactIntegralSumBatchPlan(/*totalValues=*/k_BlockValues, /*valueBytes=*/0, std::numeric_limits<usize>::max(), /*workerCount=*/8).has_value());
  REQUIRE_FALSE(image_processing::detail::CreateExactIntegralSumBatchPlan(std::numeric_limits<usize>::max(), std::numeric_limits<usize>::max(), std::numeric_limits<usize>::max(),
                                                                          /*workerCount=*/8)
                    .has_value());

  constexpr usize k_Int32ExactBoundary = (usize{1} << 53) / (uint64{1} << 31);
  REQUIRE(image_processing::detail::CanUseExactIntegralArraySum<int16>(268'435'456));
  REQUIRE(image_processing::detail::CanUseExactIntegralArraySum<int32>(k_Int32ExactBoundary));
  REQUIRE_FALSE(image_processing::detail::CanUseExactIntegralArraySum<int32>(k_Int32ExactBoundary + 1));
  REQUIRE_FALSE(image_processing::detail::CanUseExactIntegralArraySum<uint64>(1));
  REQUIRE_FALSE(image_processing::detail::CanUseExactIntegralArraySum<float32>(1));
}

TEST_CASE("NXImageProcessing::StreamingStatistics: exact integral OOC sum uses parallel bounded blocks", "[NXImageProcessing][StreamingStatistics][WorkingMemory]")
{
  constexpr usize k_BlockValues = image_processing::detail::k_ArraySumBlockValues;
  constexpr usize k_ValueCount = 2 * k_BlockValues + 17;
  constexpr uint64 k_GrantedBytes = 2ULL * k_BlockValues * sizeof(int16) + 2ULL * sizeof(int64);
  DataStore<int16> inMemoryStore(ShapeType{k_ValueCount}, ShapeType{1}, int16{});
  OocStatisticsStore<int16> oocStore(k_ValueCount);
  constexpr std::array<int16, 8> k_Pattern = {32767, -32768, 1, -1, 73, -91, 2048, -4096};
  for(usize index = 0; index < k_ValueCount; ++index)
  {
    const int16 value = k_Pattern[index % k_Pattern.size()];
    inMemoryStore.setValue(index, value);
    oocStore.setValue(index, value);
  }

  const StatisticsCacheBudgetScope budgetScope(4 * k_GrantedBytes);
  const image_processing::ScopedWorkingMemoryTuningOverride tuningOverride(k_GrantedBytes);
  std::atomic_bool shouldCancel{false};
  const auto expected = image_processing::ComputeArrayStatistics(inMemoryStore, shouldCancel);
  image_processing::detail::ArraySumExecutionDetails execution;
  const auto actual = image_processing::ComputeArraySum(oocStore, shouldCancel, &execution);
  SIMPLNX_RESULT_REQUIRE_VALID(expected);
  SIMPLNX_RESULT_REQUIRE_VALID(actual);
  REQUIRE(actual.value() == expected.value().sum);
  REQUIRE(execution.used_exact_integral_parallel);
  REQUIRE(execution.block_capacity == 2);
  REQUIRE(execution.resident_bytes == k_GrantedBytes);
  REQUIRE(oocStore.readBatchValues() == std::vector<usize>{2 * k_BlockValues, 17});
  REQUIRE(oocStore.maxConcurrentReads() == 1);
  REQUIRE(CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes() == 0);
}

TEMPLATE_TEST_CASE("NXImageProcessing::StreamingStatistics: unsafe integral and floating sums keep serial Kahan", "[NXImageProcessing][StreamingStatistics]", uint64, float64)
{
  using T = TestType;
  constexpr usize k_ValueCount = 17;
  DataStore<T> store(ShapeType{k_ValueCount}, ShapeType{1}, T{});
  for(usize index = 0; index < k_ValueCount; ++index)
  {
    store.setValue(index, static_cast<T>(index + 1));
  }
  std::atomic_bool shouldCancel{false};
  const auto expected = image_processing::ComputeArrayStatistics(store, shouldCancel);
  image_processing::detail::ArraySumExecutionDetails execution;
  const auto actual = image_processing::ComputeArraySum(store, shouldCancel, &execution);
  SIMPLNX_RESULT_REQUIRE_VALID(expected);
  SIMPLNX_RESULT_REQUIRE_VALID(actual);
  REQUIRE(actual.value() == expected.value().sum);
  REQUIRE_FALSE(execution.used_exact_integral_parallel);
}

TEST_CASE("NXImageProcessing::StreamingStatistics: cancelled integral sum does not merge a partial batch", "[NXImageProcessing][StreamingStatistics][WorkingMemory]")
{
  constexpr usize k_BlockValues = image_processing::detail::k_ArraySumBlockValues;
  constexpr usize k_ValueCount = k_BlockValues + 4;
  constexpr uint64 k_GrantedBytes = static_cast<uint64>(k_BlockValues) * sizeof(int16) + sizeof(int64);
  OocStatisticsStore<int16> oocStore(k_ValueCount);
  for(usize index = 0; index < k_ValueCount; ++index)
  {
    oocStore.setValue(index, int16{1});
  }
  const StatisticsCacheBudgetScope budgetScope(4 * k_GrantedBytes);
  const image_processing::ScopedWorkingMemoryTuningOverride tuningOverride(k_GrantedBytes);
  std::atomic_bool shouldCancel{false};
  oocStore.cancelAfterReadCalls(shouldCancel, 1);
  image_processing::detail::ArraySumExecutionDetails execution;
  const auto result = image_processing::ComputeArraySum(oocStore, shouldCancel, &execution);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE(shouldCancel.load());
  REQUIRE(result.value() == 0.0);
  REQUIRE(execution.used_exact_integral_parallel);
  REQUIRE(oocStore.readBatchValues() == std::vector<usize>{k_BlockValues});
  REQUIRE(CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes() == 0);
}

// Regression for the sqrt-of-negative NaN in ComputeArrayStatistics: the one-pass (SumSq - Sum^2/N) variance
// form can cancel a few ULPs NEGATIVE on a constant / near-uniform image, which would make std::sqrt return NaN
// and poison sigma (and NormalizeImageFilter, which divides by it). Variance is non-negative by definition, so
// sigma must be finite and 0 for a constant image, never NaN.
TEST_CASE("NXImageProcessing::StreamingStatistics: constant image yields finite zero variance/sigma", "[NXImageProcessing][StreamingStatistics]")
{
  std::atomic_bool shouldCancel{false};

  SECTION("float32 constant 0.1 (rounding makes Sum^2/N vs SumSq cancellation-prone)")
  {
    DataStore<float32> store(ShapeType{4, 5, 6}, ShapeType{1}, 0.1f);
    const auto result = image_processing::ComputeArrayStatistics<float32>(store, shouldCancel);
    REQUIRE(result.valid());
    const image_processing::ArrayStatistics<float32>& stats = result.value();
    REQUIRE(stats.min == 0.1f);
    REQUIRE(stats.max == 0.1f);
    REQUIRE(std::isfinite(stats.variance));
    REQUIRE(stats.variance == 0.0);
    REQUIRE(std::isfinite(stats.sigma));
    REQUIRE(stats.sigma == 0.0);
  }

  SECTION("float64 constant large magnitude")
  {
    DataStore<float64> store(ShapeType{3, 3, 3}, ShapeType{1}, 1.0e6);
    const auto result = image_processing::ComputeArrayStatistics<float64>(store, shouldCancel);
    REQUIRE(result.valid());
    const image_processing::ArrayStatistics<float64>& stats = result.value();
    REQUIRE(std::isfinite(stats.sigma));
    REQUIRE(stats.sigma == 0.0);
  }

  SECTION("single voxel: n==1 -> variance/sigma 0, no divide-by-(n-1)")
  {
    DataStore<int32> store(ShapeType{1, 1, 1}, ShapeType{1}, 42);
    const auto result = image_processing::ComputeArrayStatistics<int32>(store, shouldCancel);
    REQUIRE(result.valid());
    const image_processing::ArrayStatistics<int32>& stats = result.value();
    REQUIRE(stats.count == 1);
    REQUIRE(stats.min == 42);
    REQUIRE(stats.max == 42);
    REQUIRE(stats.variance == 0.0);
    REQUIRE(stats.sigma == 0.0);
  }
}

TEST_CASE("NXImageProcessing::StreamingStatistics: min-max-only reduction", "[NXImageProcessing][StreamingStatistics]")
{
  std::atomic_bool shouldCancel{false};

  SECTION("finds extrema and ignores a later NaN")
  {
    DataStore<float32> store(ShapeType{6}, ShapeType{1}, 0.0f);
    const std::array<float32, 6> values = {5.0f, -3.0f, std::numeric_limits<float32>::quiet_NaN(), 9.0f, 2.0f, -1.0f};
    for(usize i = 0; i < values.size(); ++i)
    {
      store.setValue(i, values[i]);
    }

    const auto result = image_processing::ComputeArrayMinMax<float32>(store, shouldCancel);
    REQUIRE(result.valid());
    REQUIRE(result.value().count == values.size());
    REQUIRE(result.value().min == -3.0f);
    REQUIRE(result.value().max == 9.0f);
  }

  SECTION("propagates a leading NaN like the full sequential statistics pass")
  {
    DataStore<float32> store(ShapeType{3}, ShapeType{1}, 1.0f);
    store.setValue(0, std::numeric_limits<float32>::quiet_NaN());
    const auto result = image_processing::ComputeArrayMinMax<float32>(store, shouldCancel);
    REQUIRE(result.valid());
    REQUIRE(std::isnan(result.value().min));
    REQUIRE(std::isnan(result.value().max));
  }

  SECTION("combines extrema from separate parallel partitions")
  {
    constexpr usize k_ValueCount = 262145;
    DataStore<int32> store(ShapeType{k_ValueCount}, ShapeType{1}, 7);
    store.setValue(1024, -123456);
    store.setValue(k_ValueCount - 2048, 654321);

    const auto result = image_processing::ComputeArrayMinMax<int32>(store, shouldCancel);
    REQUIRE(result.valid());
    REQUIRE(result.value().count == k_ValueCount);
    REQUIRE(result.value().min == -123456);
    REQUIRE(result.value().max == 654321);
  }
}

TEST_CASE("NXImageProcessing::StreamingStatistics: OOC fixed-block min-max preserves serial special values", "[NXImageProcessing][StreamingStatistics][WorkingMemory]")
{
  constexpr usize k_BlockValues = image_processing::detail::k_ArrayMinMaxBlockValues;
  constexpr usize k_ValueCount = 2 * k_BlockValues + 17;
  constexpr uint64 k_GrantedBytes = 2ULL * k_BlockValues * sizeof(float32) + 2ULL * sizeof(image_processing::detail::ArrayMinMaxBlock<float32>);

  const auto runCase = [&](const std::vector<float32>& values) {
    OocStatisticsStore<float32> oocStore(values.size());
    for(usize index = 0; index < values.size(); ++index)
    {
      oocStore.setValue(index, values[index]);
    }

    const StatisticsCacheBudgetScope budgetScope(4 * k_GrantedBytes);
    const image_processing::ScopedWorkingMemoryTuningOverride workingMemoryOverride(k_GrantedBytes);
    usize batchValues = 0;
    usize blockCapacity = 0;
    {
      const auto planResult = image_processing::detail::CreateArrayMinMaxBatchPlan<float32>(oocStore);
      SIMPLNX_RESULT_REQUIRE_VALID(planResult);
      batchValues = planResult.value().batch_values;
      blockCapacity = planResult.value().block_capacity;
      REQUIRE(blockCapacity >= 2);
      REQUIRE(planResult.value().resident_bytes <= k_GrantedBytes);
    }

    std::atomic_bool shouldCancel{false};
    image_processing::detail::ArrayMinMaxExecutionDetails execution;
    const auto actualResult = image_processing::ComputeArrayMinMax<float32>(oocStore, shouldCancel, &execution);
    SIMPLNX_RESULT_REQUIRE_VALID(actualResult);
    RequireMinMaxBitsEqual(actualResult.value(), ComputeSerialMinMaxReference(values));
    const std::vector<usize> reads = oocStore.readBatchValues();
    REQUIRE(std::accumulate(reads.cbegin(), reads.cend(), usize{0}) == values.size());
    REQUIRE(reads.size() >= 2);
    REQUIRE(reads.back() < batchValues);
    REQUIRE(oocStore.maxConcurrentReads() == 1);
    REQUIRE(execution.used_fixed_block_parallel);
    REQUIRE(execution.block_capacity == blockCapacity);
    REQUIRE(execution.resident_bytes == batchValues * sizeof(float32) + blockCapacity * sizeof(image_processing::detail::ArrayMinMaxBlock<float32>));
    REQUIRE(execution.resident_bytes <= k_GrantedBytes);
  };

  SECTION("later NaNs do not replace the first signed zero")
  {
    std::vector<float32> values(k_ValueCount, std::bit_cast<float32>(uint32{0}));
    values[1] = std::bit_cast<float32>(uint32{0x80000000});
    values[k_BlockValues + 3] = std::bit_cast<float32>(uint32{0x7FC01234});
    runCase(values);
  }

  SECTION("infinities remain extrema while later NaNs are ignored")
  {
    std::vector<float32> values(k_ValueCount, 7.0F);
    values[k_BlockValues - 1] = std::numeric_limits<float32>::infinity();
    values[k_BlockValues + 2] = -std::numeric_limits<float32>::infinity();
    values[k_ValueCount - 1] = std::bit_cast<float32>(uint32{0x7FC05678});
    runCase(values);
  }

  SECTION("the leading NaN payload remains the result")
  {
    std::vector<float32> values(k_ValueCount, 3.0F);
    values[0] = std::bit_cast<float32>(uint32{0x7FC0ABCD});
    values[k_BlockValues] = -std::numeric_limits<float32>::infinity();
    values[k_ValueCount - 1] = std::numeric_limits<float32>::infinity();
    runCase(values);
  }
}

TEST_CASE("NXImageProcessing::StreamingStatistics: OOC fixed-block min-max cancels before the first merge", "[NXImageProcessing][StreamingStatistics][WorkingMemory]")
{
  constexpr usize k_BlockValues = image_processing::detail::k_ArrayMinMaxBlockValues;
  constexpr usize k_ValueCount = 2 * k_BlockValues + 17;
  constexpr uint64 k_GrantedBytes = 2ULL * k_BlockValues * sizeof(float32) + 2ULL * sizeof(image_processing::detail::ArrayMinMaxBlock<float32>);
  OocStatisticsStore<float32> oocStore(k_ValueCount);
  for(usize index = 0; index < k_ValueCount; ++index)
  {
    oocStore.setValue(index, 42.0F);
  }

  const StatisticsCacheBudgetScope budgetScope(4 * k_GrantedBytes);
  const image_processing::ScopedWorkingMemoryTuningOverride workingMemoryOverride(k_GrantedBytes);
  std::atomic_bool shouldCancel{false};
  oocStore.cancelAfterReadCalls(shouldCancel, 1);
  image_processing::detail::ArrayMinMaxExecutionDetails execution;
  const auto result = image_processing::ComputeArrayMinMax<float32>(oocStore, shouldCancel, &execution);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE(shouldCancel.load());
  REQUIRE(result.value().count == k_ValueCount);
  REQUIRE(result.value().min == 0.0F);
  REQUIRE(result.value().max == 0.0F);
  REQUIRE(oocStore.readBatchValues().size() == 1);
  REQUIRE(execution.used_fixed_block_parallel);
}

TEST_CASE("NXImageProcessing::StreamingStatistics: OOC fixed-block min-max stops on a failed read and preserves warnings", "[NXImageProcessing][StreamingStatistics][WorkingMemory]")
{
  constexpr usize k_BlockValues = image_processing::detail::k_ArrayMinMaxBlockValues;
  constexpr usize k_ValueCount = 3 * k_BlockValues + 17;
  constexpr uint64 k_GrantedBytes = 2ULL * k_BlockValues * sizeof(float32) + 2ULL * sizeof(image_processing::detail::ArrayMinMaxBlock<float32>);
  OocStatisticsStore<float32> oocStore(k_ValueCount);
  for(usize index = 0; index < k_ValueCount; ++index)
  {
    oocStore.setValue(index, index == 0 ? -7.0F : 42.0F);
  }

  const StatisticsCacheBudgetScope budgetScope(4 * k_GrantedBytes);
  const image_processing::ScopedWorkingMemoryTuningOverride workingMemoryOverride(k_GrantedBytes);
  std::atomic_bool shouldCancel{false};
  enum class ReadOutcome
  {
    Cancel,
    FailureWithError,
    FailureWithoutError
  };
  const auto outcome = GENERATE(ReadOutcome::Cancel, ReadOutcome::FailureWithError, ReadOutcome::FailureWithoutError);
  CAPTURE(static_cast<int>(outcome));
  Result<> firstRead;
  firstRead.warnings().push_back({.code = -102, .message = "First batch warning"});
  Result<> secondRead;
  if(outcome == ReadOutcome::FailureWithError)
  {
    secondRead = MakeErrorResult(-101, "Second batch read failed");
  }
  else if(outcome == ReadOutcome::FailureWithoutError)
  {
    secondRead = Result<>{nonstd::make_unexpected(std::vector<Error>{})};
  }
  else
  {
    oocStore.cancelAfterReadCalls(shouldCancel, 2);
  }
  secondRead.warnings().push_back({.code = -103, .message = "Second batch warning"});
  oocStore.setReadResults({firstRead, secondRead});
  const auto result = image_processing::ComputeArrayMinMax<float32>(oocStore, shouldCancel);
  if(outcome != ReadOutcome::Cancel)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    if(outcome == ReadOutcome::FailureWithoutError)
    {
      REQUIRE(result.errors().empty());
    }
    else
    {
      REQUIRE(result.errors().size() == 1);
      REQUIRE(result.errors().front().code == -101);
      REQUIRE(result.errors().front().message == "Second batch read failed");
    }
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(shouldCancel.load());
    REQUIRE(result.value().count == k_ValueCount);
    REQUIRE(result.value().min == 0.0F);
    REQUIRE(result.value().max == 0.0F);
  }
  REQUIRE(oocStore.readBatchValues().size() == 2);
  REQUIRE(result.warnings().size() == 2);
  REQUIRE(result.warnings().front().code == -102);
  REQUIRE(result.warnings().front().message == "First batch warning");
  REQUIRE(result.warnings().back().code == -103);
  REQUIRE(result.warnings().back().message == "Second batch warning");
}

TEST_CASE("NXImageProcessing::StreamingStatistics: OOC fixed-block min-max handles an empty store", "[NXImageProcessing][StreamingStatistics][WorkingMemory]")
{
  OocStatisticsStore<float32> oocStore(0);
  std::atomic_bool shouldCancel{false};
  image_processing::detail::ArrayMinMaxExecutionDetails execution;
  const auto result = image_processing::ComputeArrayMinMax<float32>(oocStore, shouldCancel, &execution);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE(result.value().count == 0);
  REQUIRE(oocStore.readBatchValues().empty());
  REQUIRE_FALSE(execution.used_fixed_block_parallel);
}

TEST_CASE("NXImageProcessing::StreamingStatistics: parallel normalize statistics match streaming", "[NXImageProcessing][StreamingStatistics]")
{
  constexpr usize k_ValueCount = 600013;
  DataStore<int16> store(ShapeType{k_ValueCount}, ShapeType{1}, 0);
  for(usize i = 0; i < k_ValueCount; ++i)
  {
    store.setValue(i, static_cast<int16>(static_cast<int32>((i * 37) % 1001) - 500));
  }
  std::atomic_bool shouldCancel{false};
  const auto streamingResult = image_processing::ComputeArrayStatistics<int16>(store, shouldCancel);
  const auto parallelResult = image_processing::ComputeNormalizeStatistics<int16>(store, shouldCancel);
  REQUIRE(streamingResult.valid());
  REQUIRE(parallelResult.valid());
  const auto& streaming = streamingResult.value();
  const auto& parallel = parallelResult.value();
  REQUIRE(parallel.count == streaming.count);
  REQUIRE(parallel.min == streaming.min);
  REQUIRE(parallel.max == streaming.max);
  REQUIRE(parallel.mean == Approx(streaming.mean).margin(1.0e-12));
  REQUIRE(parallel.sigma == Approx(streaming.sigma).margin(1.0e-12));
}
