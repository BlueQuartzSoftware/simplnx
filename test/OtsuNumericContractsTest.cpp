#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/IDataStoreWritePreparation.hpp"
#include "simplnx/UnitTest/OtsuTransferStore.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"
#include "simplnx/Utilities/ImageProcessing/HistogramEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/OtsuImageEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/StreamingStatistics.hpp"
#include "simplnx/Utilities/ImageProcessing/WorkingMemory.hpp"
#include <catch2/catch.hpp>
#include <nonstd/span.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace nx::core;
TEST_CASE("Otsu histogram: a positive bin width must have a finite reciprocal", "[simplnx][OtsuNumericContracts]")
{
  image_processing::Histogram histogram{.counts = std::vector<usize>(8), .min = 0.0, .max = std::numeric_limits<float64>::min()};
  const std::atomic_bool shouldCancel{false};
  const auto result = image_processing::detail::ConfigureHistogramBins(histogram, false, shouldCancel);
  // NOLINTBEGIN(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while) Catch2 and simplnx assertion macros trigger these checks.
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE_FALSE(result.errors().empty());
  REQUIRE(result.errors().front().code == image_processing::k_OtsuInvalidBinWidth);
  REQUIRE(result.errors().front().message.find("reciprocal of histogram bin width") != std::string::npos);
  REQUIRE(result.errors().front().message.find("8 bins") != std::string::npos);
  REQUIRE(histogram.bin_width > 0.0);
  REQUIRE(histogram.bin_width < 1.0 / std::numeric_limits<float64>::max());
  // NOLINTEND(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while)
}

TEST_CASE("Otsu masked labeling: preparation and classification preserve transfer order, destination values and cancellation", "[simplnx][OtsuNumericContracts]")
{
  class CountedInput : public DataStore<uint8>
  {
  public:
    CountedInput(uint8 initial, int32 code)
    : DataStore<uint8>({4}, {1}, initial)
    , m_WarningCode(code)
    {
    }

    IDataStore::StoreType getStoreType() const override
    {
      return IDataStore::StoreType::Empty;
    }
    Result<> copyIntoBuffer(usize start, nonstd::span<uint8> values) const override
    {
      ++m_ReadCount;
      auto result = DataStore<uint8>::copyIntoBuffer(start, values);
      result.warnings().push_back({.code = m_WarningCode, .message = "Read Otsu batch"});
      return result;
    }
    usize readCount() const
    {
      return m_ReadCount;
    }

  private:
    int32 m_WarningCode;
    mutable usize m_ReadCount = 0;
  };
  enum class Preparation
  {
    Success,
    Fail,
    EmptyFailure,
    Cancel
  };
  class PreparedOutput : public DataStore<uint8>, public IDataStoreWritePreparation
  {
  public:
    explicit PreparedOutput(Preparation mode)
    : DataStore<uint8>({4}, {1}, uint8{99})
    , m_Mode(mode)
    {
    }
    const std::atomic_bool& cancellationFlag() const
    {
      return m_ShouldCancel;
    }
    Result<> prepareForWrite() override
    {
      ++m_Preparations;
      m_ShouldCancel = (m_Mode == Preparation::Cancel);
      auto result = m_Mode == Preparation::Fail ? MakeErrorResult(-39401, "Could not prepare destination") : Result<>{};
      if(m_Mode == Preparation::EmptyFailure)
      {
        result.expected = nonstd::make_unexpected(std::vector<Error>{});
      }
      result.warnings().push_back({.code = 3, .message = "Preparation warning"});
      return result;
    }
    Result<> copyFromBuffer(usize start, nonstd::span<const uint8> values) override
    {
      ++m_Writes;
      auto result = DataStore<uint8>::copyFromBuffer(start, values);
      result.warnings().push_back({.code = 4, .message = "Wrote Otsu batch"});
      return result;
    }
    usize preparations() const
    {
      return m_Preparations;
    }
    usize writes() const
    {
      return m_Writes;
    }

  private:
    Preparation m_Mode;
    std::atomic_bool m_ShouldCancel{false};
    usize m_Preparations = 0;
    usize m_Writes = 0;
  };
  const auto mode = GENERATE(Preparation::Success, Preparation::Fail, Preparation::EmptyFailure, Preparation::Cancel);
  const CountedInput input(0, 1);
  CountedInput mask(1, 2);
  mask.setValue(3, 0);
  PreparedOutput output(mode);
  const auto result = image_processing::ApplyOtsuImage(input, output, &mask, image_processing::OtsuImageOptions{}, output.cancellationFlag(), {});
  // NOLINTBEGIN(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while) Catch2 and simplnx assertion macros.
  if(mode == Preparation::Fail)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors().front().code == -39401);
  }
  else if(mode == Preparation::EmptyFailure)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().empty());
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }
  REQUIRE(output.cancellationFlag().load() == (mode == Preparation::Cancel));
  REQUIRE(output.preparations() == 1);
  const bool completed = mode == Preparation::Success;
  REQUIRE(output.writes() == (completed ? 1 : 0));
  REQUIRE(input.readCount() == (completed ? 2 : 1));
  REQUIRE(mask.readCount() == input.readCount());
  std::vector<int32> warnings;
  for(const auto& warning : result.warnings())
  {
    warnings.push_back(warning.code);
  }
  const std::vector<int32> expectedWarnings = completed ? std::vector<int32>{2, 1, 3, 2, 1, 4} : std::vector<int32>{2, 1, 3};
  REQUIRE(warnings == expectedWarnings);
  const std::vector<uint8> expectedLabels = completed ? std::vector<uint8>{0, 0, 0, 255} : std::vector<uint8>{99, 99, 99, 99};
  const auto labels = output.createSpan();
  REQUIRE(std::ranges::equal(labels, expectedLabels));

  // NOLINTEND(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while)
}

TEST_CASE("Image finite range: native bounds distinguish adjacent large integers", "[simplnx][OtsuNumericContracts]")
{
  constexpr uint64 k_Base = uint64{1} << 54;
  image_processing::ArrayMinMax<uint64> wide;
  wide.addValue(k_Base + 1);
  wide.addValue(k_Base + 2);
  // NOLINTBEGIN(bugprone-chained-comparison) Catch2 comparison decomposition.
  REQUIRE(wide.min == k_Base + 1);
  REQUIRE(wide.max == k_Base + 2);
  // NOLINTEND(bugprone-chained-comparison)
}

// NOLINTBEGIN(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while) Catch2 and simplnx assertion macros trigger these checks.
TEST_CASE("Otsu image engine: true constants and detectable numeric collapse are distinct", "[simplnx][Issue1874][OtsuNumericContracts]")
{
  const std::atomic_bool shouldCancel{false};
  const image_processing::OtsuImageOptions options{.number_of_bins = 2};
  SECTION("true tiny constant is valid")
  {
    const DataStore<float64> input({2}, {1}, 1e-200);
    DataStore<uint8> output({2}, {1}, uint8{99});
    const auto result = image_processing::ApplyOtsuImage(input, output, static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel, {});
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(output.getValue(0) == 0);
    REQUIRE(output.getValue(1) == 0);
  }
  SECTION("rounded-away marginal extension retains usable bins")
  {
    DataStore<float64> input({2}, {1}, 1.0);
    input.setValue(1, 1.0 + (4.0 * std::numeric_limits<float64>::epsilon()));
    DataStore<uint8> output({2}, {1}, uint8{99});
    const auto histogramResult = image_processing::ComputeOtsuHistogram(input, static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_VALID(histogramResult);
    REQUIRE(histogramResult.value().histogram_data.counts == std::vector<usize>{1, 1});
    const auto result = image_processing::ApplyOtsuImage(input, output, static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel, {});
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(output.getValue(0) == 0);
    REQUIRE(output.getValue(1) == 1);
  }
  SECTION("adjacent int64 extrema collapse only after conversion")
  {
    DataStore<int64> input({2}, {1}, std::numeric_limits<int64>::lowest());
    input.setValue(1, std::numeric_limits<int64>::lowest() + 1);
    const auto result = image_processing::ComputeOtsuHistogram(input, static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors().front().code == -28956);
    REQUIRE(result.errors().front().message.find("[-9223372036854775808, -9223372036854775807] both convert to Float64") != std::string::npos);
    REQUIRE(result.errors().front().message.find("2 bins") != std::string::npos);
  }
  SECTION("adjacent uint64 extrema collapse only after conversion")
  {
    DataStore<uint64> input({2}, {1}, std::numeric_limits<uint64>::max());
    input.setValue(0, std::numeric_limits<uint64>::max() - 1);
    const auto result = image_processing::ComputeOtsuHistogram(input, static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors().front().code == -28956);
    REQUIRE(result.errors().front().message.find("[18446744073709551614, 18446744073709551615] both convert to Float64") != std::string::npos);
    REQUIRE(result.errors().front().message.find("2 bins") != std::string::npos);
  }
  SECTION("opposite float64 extrema overflow the range")
  {
    DataStore<float64> input({2}, {1}, std::numeric_limits<float64>::max());
    input.setValue(0, -std::numeric_limits<float64>::max());
    const auto result = image_processing::ComputeOtsuHistogram(input, static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors().front().code == -28956);
    REQUIRE(result.errors().front().message.find("Float64 range of inf") != std::string::npos);
    REQUIRE(result.errors().front().message.find("2 bins") != std::string::npos);
  }
  SECTION("the extended upper edge overflows for a finite range")
  {
    DataStore<float64> input({2}, {1}, 0.0);
    input.setValue(1, std::numeric_limits<float64>::max());
    const auto result = image_processing::ComputeOtsuHistogram(input, static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors().front().code == -28956);
    REQUIRE(result.errors().front().message.find("upper edge of inf for 2 bins") != std::string::npos);
  }
  SECTION("an extended range overflows while both endpoints stay finite")
  {
    const float64 halfMax = std::numeric_limits<float64>::max() / 2.0;
    DataStore<float64> input({2}, {1}, -halfMax);
    input.setValue(1, halfMax);
    const auto result = image_processing::ComputeOtsuHistogram(input, static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors().front().code == -28956);
    REQUIRE(result.errors().front().message.find("bin width of inf for 2 bins") != std::string::npos);
  }
  SECTION("nonzero means square to zero")
  {
    const image_processing::Histogram histogram{.counts = {1, 1, 100}, .min = 0, .max = 3e-200, .bin_width = 1e-200};
    const auto result = image_processing::ComputeCheckedOtsuThresholds(histogram, options, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors().front().code == -28950);
  }
  SECTION("finite means square to infinity")
  {
    const image_processing::Histogram histogram{.counts = {1, 1, 100}, .min = 1e200, .max = 4e200, .bin_width = 1e200};
    const auto result = image_processing::ComputeCheckedOtsuThresholds(histogram, options, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors().front().code == -28950);
  }
  SECTION("unique rational optimum stays unchanged at ordinary scale")
  {
    // Doubled bin centers are [1,3,5]. Split 1 scores 2508; split 0 scores 253110/101.
    // The positive exact margin is 198/101, so the unique optimum is after bin 1.
    const image_processing::Histogram histogram{.counts = {1, 1, 100}, .min = 0, .max = 3, .bin_width = 1};
    const auto result = image_processing::ComputeCheckedOtsuThresholds(histogram, options, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(result.value() == std::vector<float64>{2});
  }
}
// NOLINTEND(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while)

// NOLINTBEGIN(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while) Catch2 and simplnx assertion macros trigger these checks.
TEST_CASE("Otsu image engine: optional integer ring preserves full payload batches at its grant boundary", "[simplnx][Issue1874][OtsuNumericContracts][OtsuRingGrant]")
{
  // The counting store exercises charged scan buffers and records caller transfers. It has no disk backing.
  constexpr usize k_ValueCount = 16;
  constexpr uint64 k_PayloadBytes = k_ValueCount * sizeof(uint16);
  constexpr uint64 k_RingBytes = 65536ULL * sizeof(image_processing::detail::HistogramFrequencyEntry<uint16>);
  const uint64 grant = GENERATE_COPY(k_RingBytes - 1, k_RingBytes, k_RingBytes + k_PayloadBytes);
  CAPTURE(grant);

  unit_test::OtsuTransferStore<uint16> input(k_ValueCount, IDataStore::StoreType::OutOfCore);
  constexpr std::array<uint16, 4> k_Intensities = {0, 5, 5, 8};
  for(usize i = 0; i < k_ValueCount; ++i)
  {
    input.setValue(i, k_Intensities.at(i % k_Intensities.size()));
  }

  auto& budget = CacheMemoryBudgetManager::Instance();
  const uint64 reservedBefore = budget.reservedWorkingMemoryBytes();
  const uint64 ceiling = budget.maximumWorkingMemoryBytes();
  REQUIRE(ceiling >= reservedBefore + grant);
  const uint64 pressureBytes = ceiling - reservedBefore - grant;
  {
    const auto pressure = budget.tryReserveWorkingMemoryWithoutEviction(pressureBytes);
    REQUIRE(pressure.sizeBytes() == pressureBytes);
    const uint64 reservedWithPressure = budget.reservedWorkingMemoryBytes();
    REQUIRE(ceiling - reservedWithPressure == grant);

    const std::atomic_bool shouldCancel{false};
    const image_processing::OtsuImageOptions options{.number_of_bins = 3};
    const auto result = image_processing::ComputeOtsuHistogram(input, static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(result.value().finite_count == 16);
    // The interior intensity 5 belongs to the middle bin. Both scan routes must count all eight occurrences.
    REQUIRE(result.value().histogram_data.counts == std::vector<usize>{4, 8, 4});
    REQUIRE(budget.reservedWorkingMemoryBytes() == reservedWithPressure);
    // The grant must fit both resources for a single pass. The fallback reads one full buffer per pass.
    CHECK(input.maximumRead() == k_ValueCount);
    CHECK(input.reads() == (grant == k_RingBytes + k_PayloadBytes ? 1 : 2));
  }
  REQUIRE(budget.reservedWorkingMemoryBytes() == reservedBefore);
}
// NOLINTEND(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while)

// NOLINTBEGIN(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while) Catch2 and simplnx assertion macros trigger these checks.
TEST_CASE("Otsu image engine: bounded transfers preserve failures and cancellation", "[simplnx][Issue1874][OtsuNumericContracts]")
{
  std::atomic_bool shouldCancel{false};
  unit_test::OtsuTransferStore<int32> input(8);
  unit_test::OtsuTransferStore<bool> mask(8);
  unit_test::OtsuTransferStore<uint8> output(8);
  for(usize i = 0; i < 8; ++i)
  {
    input.setValue(i, i < 4 ? 0 : 4);
    mask.setValue(i, true);
    output.setValue(i, 99);
  }
  const image_processing::ScopedWorkingMemoryTuningOverride tuning(8);
  const image_processing::OtsuImageOptions options{.number_of_bins = 2};
  int32 expectedCode = 0;
  bool expectWarning = false;
  bool wideRange = false;
  SECTION("bounded compact route and mask output")
  {
  }
  SECTION("input read failure")
  {
    input.failRead();
    expectedCode = -28620;
  }
  SECTION("mask read failure")
  {
    mask.failRead();
    expectedCode = -28620;
  }
  SECTION("classification read failure")
  {
    input.failReadAt(9);
    expectedCode = -28620;
  }
  SECTION("wide native range uses a second bounded histogram scan")
  {
    wideRange = true;
    for(usize i = 4; i < 8; ++i)
    {
      input.setValue(i, 70000);
    }
  }
  SECTION("read warning survives a later output failure")
  {
    input.warnOnFirstRead();
    output.failWrite();
    expectedCode = -28621;
    expectWarning = true;
  }
  SECTION("output write failure")
  {
    output.failWrite();
    expectedCode = -28621;
  }
  SECTION("cancellation during the first classification read leaves the destination intact")
  {
    input.cancelOnRead(shouldCancel, 9);
  }
  SECTION("cancellation during selected scan does not classify partial histogram")
  {
    input.cancelOnRead(shouldCancel);
  }
  const auto result = image_processing::ApplyOtsuImage(input, output, static_cast<const AbstractDataStore<bool>*>(&mask), options, shouldCancel, {});
  if(expectedCode != 0)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors().front().code == expectedCode);
    if(expectWarning)
    {
      REQUIRE(result.warnings().size() == 1);
      REQUIRE(result.warnings().front().code == -28622);
    }
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    if(shouldCancel)
    {
      REQUIRE(output.writes() == 0);
      for(usize i = 0; i < 8; ++i)
      {
        CHECK(output.getValue(i) == uint8{99});
      }
    }
    else
    {
      REQUIRE(input.reads() > 1);
      REQUIRE(mask.reads() > 1);
      REQUIRE(input.maximumRead() <= 2);
      REQUIRE(input.reads() == (wideRange ? 24 : 16));
      REQUIRE(output.getValue(0) == 0);
      REQUIRE(output.getValue(7) == 1);
    }
  }
}
// NOLINTEND(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while)

// NOLINTBEGIN(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while) Catch2 and simplnx assertion macros trigger these checks.
TEST_CASE("Otsu image engine: constant finite and zero-contributor histograms classify safely", "[simplnx][Issue1874][OtsuNumericContracts]")
{
  const std::atomic_bool shouldCancel{false};
  const image_processing::OtsuImageOptions options{.number_of_bins = 2, .label_offset = 7};
  DataStore<float64> input({4}, {1}, 42.0);
  input.setValue(1, std::numeric_limits<float64>::quiet_NaN());
  input.setValue(2, -std::numeric_limits<float64>::infinity());
  input.setValue(3, std::numeric_limits<float64>::infinity());
  const auto histogramResult = image_processing::ComputeOtsuHistogram(input, static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(histogramResult);
  REQUIRE(histogramResult.value().histogram_data.counts == std::vector<usize>{1, 0});
  DataStore<uint8> output({4}, {1}, uint8{99});
  const auto result = image_processing::ApplyOtsuImage(input, output, static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel, {});
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE(result.warnings().empty());
  REQUIRE(output.getValue(0) == 7);
  input.setValue(0, std::numeric_limits<float64>::quiet_NaN());
  const auto noFiniteResult = image_processing::ComputeOtsuHistogram(input, static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(noFiniteResult);
  REQUIRE(noFiniteResult.value().finite_count == 0);
  REQUIRE(noFiniteResult.value().histogram_data.counts == std::vector<usize>{0, 0});
  const auto classify = image_processing::ApplyOtsuImage(input, output, static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel, {});
  SIMPLNX_RESULT_REQUIRE_VALID(classify);
  REQUIRE(classify.warnings().empty());
  const DataStore<float64> empty({0}, {1}, 0.0);
  const auto emptyResult = image_processing::ComputeOtsuHistogram(empty, static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(emptyResult);
  REQUIRE(emptyResult.value().finite_count == 0);
}
// NOLINTEND(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while)

// NOLINTBEGIN(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while) Catch2 and simplnx assertion macros trigger these checks.
TEST_CASE("Otsu image engine: checked helper configuration errors are actionable", "[simplnx][Issue1874][OtsuNumericContracts]")
{
  const std::atomic_bool shouldCancel{false};
  image_processing::OtsuImageOptions options{.number_of_bins = 2};
  DataStore<float64> input({2}, {1}, 0.0);
  input.setValue(1, 4.0);
  SECTION("bin count")
  {
    options.number_of_bins = 1;
    const auto result = image_processing::ComputeOtsuHistogram(input, static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors().front().code == -28900);
    REQUIRE(result.errors().front().message.find("bin count is 1") != std::string::npos);
  }
  SECTION("scalar input required")
  {
    const DataStore<float64> vectorInput({2}, {2}, 0.0);
    const auto result = image_processing::ComputeOtsuHistogram(vectorInput, static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors().front().code == -28910);
    REQUIRE(result.errors().front().message.find("input has 2 components") != std::string::npos);
  }
  SECTION("scalar mask required")
  {
    const DataStore<uint8> vectorMask({2}, {2}, uint8{1});
    const auto result = image_processing::ComputeOtsuHistogram(input, static_cast<const AbstractDataStore<uint8>*>(&vectorMask), options, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors().front().code == -28910);
    REQUIRE(result.errors().front().message.find("mask has 2 components") != std::string::npos);
  }
  SECTION("mask size")
  {
    const DataStore<uint8> mask({1}, {1}, uint8{1});
    const auto result = image_processing::ComputeOtsuHistogram(input, &mask, options, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == image_processing::k_OtsuMaskTupleMismatch);
  }
  SECTION("output size")
  {
    DataStore<uint8> output({1}, {1}, uint8{0});
    const auto result = image_processing::ApplyOtsuImage(input, output, static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel, {});
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors().front().code == -28902);
    REQUIRE(result.errors().front().message.find("input tuple count is 2") != std::string::npos);
    REQUIRE(result.errors().front().message.find("Output tuple count is 1") != std::string::npos);
  }
  SECTION("threshold count")
  {
    options.number_of_thresholds = 0;
    const image_processing::Histogram histogram{.counts = {1, 1}, .min = 0, .max = 4, .bin_width = 2};
    const auto result = image_processing::ComputeCheckedOtsuThresholds(histogram, options, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors().front().code == -28901);
  }
  SECTION("empty histogram")
  {
    const image_processing::Histogram histogram{.counts = {0, 0}, .min = 0, .max = 4, .bin_width = 2};
    const auto result = image_processing::ComputeCheckedOtsuThresholds(histogram, options, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors().front().code == -28905);
  }
  SECTION("nonfinite histogram metadata")
  {
    const image_processing::Histogram histogram{.counts = {1, 1}, .min = std::numeric_limits<float64>::infinity(), .max = std::numeric_limits<float64>::infinity(), .bin_width = 0};
    const auto result = image_processing::ComputeCheckedOtsuThresholds(histogram, options, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors().front().code == -28906);
  }
  SECTION("collapsed required bin boundaries")
  {
    options.number_of_bins = 128;
    input.setValue(0, 1e20);
    input.setValue(1, 1e20 + 32768.0);
    const auto result = image_processing::ComputeOtsuHistogram(input, static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors().front().code == -28957);
  }
}
// NOLINTEND(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while)
