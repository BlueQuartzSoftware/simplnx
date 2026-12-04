#include "GaussianTestUtilities.hpp"

#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/ImageProcessing/GaussianTemporaryStore.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"
#include "simplnx/Utilities/ImageProcessing/RecursiveGaussianEngine.hpp"

#include <catch2/catch.hpp>
#include <fmt/format.h>

#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace nx::core;
using namespace nx::core::image_processing;
using namespace nx::core::gaussian_test;

TEST_CASE("RecursiveGaussianEngine: scratch provider warnings survive later transfer failures", "[simplnx][RecursiveGaussianEngine]")
{
  const auto appPtr = Application::GetOrCreateInstance();
  auto& collection = appPtr->getIOCollection();
  REQUIRE(collection.begin() != collection.end());
  // The first capable manager supplies scratch. Restore the exact entry even if an assertion aborts.
  auto& registeredPtr = collection.begin()->second;
  const auto originalPtr = registeredPtr;
  const auto restore = MakeScopeGuard([&]() noexcept { registeredPtr = originalPtr; });
  auto providerPtr = std::make_shared<GaussianTestRecordManager>();
  registeredPtr = providerPtr;
  const bool failWrite = GENERATE(false, true);
  providerPtr->counters().fail_write_at = failWrite ? 2 : 0;
  providerPtr->counters().fail_read_at = failWrite ? 0 : 2;
  const std::atomic_bool shouldCancel{false};
  auto created = image_processing::detail::CreateGaussianTemporaryStore<float32>(6, 2, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  REQUIRE(created.warnings().size() == 1);
  REQUIRE(created.warnings()[0].code == -23696);
  const std::array<float32, 6> source{7, 8, 9, 10, 11, 12};
  auto written = created.value()->copyFromBuffer(0, source);
  REQUIRE(written.warnings().size() == (failWrite ? 2 : 3));
  for(usize batch = 0; batch < written.warnings().size(); ++batch)
  {
    REQUIRE(written.warnings()[batch].code == -23698);
    REQUIRE(written.warnings()[batch].message == fmt::format("write {}", 2 * batch));
  }
  if(failWrite)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(written);
    REQUIRE(written.errors().size() == 1);
    REQUIRE(written.errors()[0].code == -23611);
    REQUIRE(written.errors()[0].message.find("-7651") != std::string::npos);
    return;
  }
  SIMPLNX_RESULT_REQUIRE_VALID(written);
  std::array<float32, 6> result{};
  const auto read = created.value()->copyIntoBuffer(0, result);
  SIMPLNX_RESULT_REQUIRE_INVALID(read);
  REQUIRE(read.errors().size() == 1);
  REQUIRE(read.errors()[0].code == -23610);
  REQUIRE(read.errors()[0].message.find("-7650") != std::string::npos);
  REQUIRE(read.warnings().size() == 2);
  REQUIRE(read.warnings()[0].code == -23697);
  REQUIRE(read.warnings()[1].code == -23697);
  REQUIRE(read.warnings()[0].message == "read 0");
  REQUIRE(read.warnings()[1].message == "read 2");
  REQUIRE(result == std::array<float32, 6>{7, 8, 0, 0, 0, 0});
}

TEST_CASE("RecursiveGaussianEngine: interrupted scratch transfer keeps the first provider result", "[simplnx][RecursiveGaussianEngine]")
{
  const bool read = GENERATE(false, true);
  const bool fail = GENERATE(false, true);
  CAPTURE(read, fail);
  std::atomic_bool shouldCancel{false};
  auto backendPtr = std::make_unique<TestTemporaryRecordStore>(sizeof(float32), 6, 2);
  auto& backendRef = *backendPtr;
  backendRef.counters().emit_warnings = true;
  backendRef.counters().cancel_on_transfer_ptr = &shouldCancel;
  backendRef.counters().fail_read = fail;
  backendRef.counters().fail_write = fail;
  image_processing::detail::GaussianTemporaryStore<float32> store(std::move(backendPtr), shouldCancel);

  std::array<float32, 6> values{7, 8, 9, 10, 11, 12};
  const auto result = read ? store.copyIntoBuffer(0, values) : store.copyFromBuffer(0, values);
  CHECK(shouldCancel.load());
  CHECK(backendRef.counters().read_calls == (read ? 1 : 0));
  CHECK(backendRef.counters().write_calls == (read ? 0 : 1));
  REQUIRE(result.warnings().size() == 1);
  REQUIRE(result.warnings().front().code == (read ? k_ScratchReadWarning : k_ScratchWriteWarning));
  REQUIRE(result.warnings().front().message == (read ? "read 0" : "write 0"));
  if(fail)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    REQUIRE(result.errors().front().code == (read ? -23610 : -23611));
    REQUIRE(result.errors().front().message.find(read ? "-7650" : "-7651") != std::string::npos);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    if(read)
    {
      REQUIRE(values == std::array<float32, 6>{0, 0, 9, 10, 11, 12});
    }
  }
}

TEST_CASE("RecursiveGaussianEngine: options-only terminal conversion checks signed integer bounds", "[simplnx][RecursiveGaussianEngine]")
{
  const bool buffered = GENERATE(false, true);
  const bool nonfinite = GENERATE(false, true);
  const float32 value = nonfinite ? std::numeric_limits<float32>::infinity() : 2147483648.0F;
  DataStore<float32> source(1, value);
  DataStore<int32> output(1, -9);
  image_processing::detail::PointwiseExecutionOptions options;
  options.force_buffered = buffered;
  const auto result = CastFloat32StoreTo<int32>(source, output, false, options);
  if(nonfinite)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    REQUIRE(result.errors()[0].code == k_SmoothingGaussianNonFiniteIntegerOutput);
    REQUIRE(result.errors()[0].message.find("1 nonfinite value at flat value index 0") != std::string::npos);
    REQUIRE(result.warnings().empty());
    REQUIRE(output.getValue(0) == -9);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(result.warnings().size() == 1);
    REQUIRE(result.warnings()[0].code == k_SmoothingGaussianClippedIntegerOutput);
    REQUIRE(result.warnings()[0].message.find("clipped 1 finite value to") != std::string::npos);
    REQUIRE(output.getValue(0) == 2147483647);
  }
}

TEST_CASE("RecursiveGaussianEngine: checked axis materialization at both signs of Float32 overflow", "[simplnx][RecursiveGaussianEngine]")
{
  const uint32 axis = GENERATE(uint32{0}, uint32{1}, uint32{2});
  const bool fast = GENERATE(false, true);
  const float64 sign = GENERATE(-1.0, 1.0);
  const bool beyondMidpoint = GENERATE(false, true);
  // Values a quarter of a Float32 ULP either side of its overflow midpoint also tolerate roundoff in the order-zero recurrence.
  const float64 largest = static_cast<float64>(std::numeric_limits<float32>::max());
  const float64 sourceValue = sign * (largest + std::ldexp(beyondMidpoint ? 3.0 : 1.0, 102));
  const SizeVec3Type dims{5, 6, 7};
  const DataStore<float64> source(ShapeType{7, 6, 5}, ShapeType{1}, sourceValue);
  DataStore<float32> output(ShapeType{7, 6, 5}, ShapeType{1}, 0.0F);
  RecursiveGaussianPassOptions options;
  options.checked_smoothing = true;
  options.use_in_memory_fast_path = fast;
  options.staging_byte_budget = 256;
  const AbstractDataStore<float64>& inputStore = source;
  AbstractDataStore<float32>& outputStore = output;
  const auto result = RecursiveGaussianAxisPass<float64>(inputStore, outputStore, dims, axis, 1.0, 1.0, 0, false, false, {}, options);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  const float32 magnitude = beyondMidpoint ? std::numeric_limits<float32>::infinity() : std::numeric_limits<float32>::max();
  const float32 expected = sign < 0 ? -magnitude : magnitude;
  for(usize index = 0; index < output.getSize(); ++index)
  {
    REQUIRE(output.getValue(index) == expected);
  }
}

TEST_CASE("RecursiveGaussianEngine: scalar and four-line stores round the exact signed Float32 midpoint", "[simplnx][RecursiveGaussianEngine]")
{
  const float64 sign = GENERATE(-1.0, 1.0);
  const bool atMidpoint = GENERATE(false, true);
  const float64 midpoint = std::ldexp(1.0, 128) - std::ldexp(1.0, 103);
  const float64 value = sign * (atMidpoint ? midpoint : std::nextafter(midpoint, 0.0));
  const float32 magnitude = atMidpoint ? std::numeric_limits<float32>::infinity() : std::numeric_limits<float32>::max();
  const float32 expected = sign < 0 ? -magnitude : magnitude;
  const std::array<float64, 25> inputs = [value] {
    std::array<float64, 25> values{};
    values.fill(value);
    return values;
  }();
  std::array<float32, 25> outputs{};
  // An identity response puts the independently constructed midpoint exactly at the materialization boundary.
  const image_processing::detail::RecursiveGaussianCoefficients identity{.n0 = 1.0};
  image_processing::detail::FilterFourRecursiveGaussianXRows<float64>(inputs, outputs, 5, 5, identity, false, {}, true);
  for(const auto output : outputs)
  {
    REQUIRE(output == expected);
  }
}

TEST_CASE("RecursiveGaussianEngine: selected plane sinks retain successful warnings before error or cancellation", "[simplnx][RecursiveGaussianEngine][Issue1874]")
{
  constexpr int32 k_SinkFailure = -23694;
  constexpr int32 k_SinkWarning = -23695;
  const SmoothingTransferStore<float32> source(64, 7.0F);
  DataStore<float32> output(ShapeType{64}, ShapeType{1}, -3.0F);
  std::atomic_bool shouldCancel{false};
  const bool cancel = GENERATE(false, true);
  usize calls = 0;
  const image_processing::RecursiveGaussianPlaneAxis first{.axis = 0, .sigma = 1.0, .spacing = 1.0, .order = 0, .normalize_across_scale = false, .checked_smoothing = true};
  const image_processing::RecursiveGaussianPlaneAxis second{.axis = 1, .sigma = 1.0, .spacing = 1.0, .order = 0, .normalize_across_scale = false, .checked_smoothing = true};
  const auto sink = [&](usize offset, nonstd::span<float32> values) -> Result<> {
    ++calls;
    if(calls == 2)
    {
      return MakeErrorResult(k_SinkFailure, "Injected later smoothing sink failure.");
    }
    if(cancel)
    {
      shouldCancel.store(true);
    }
    return MergeResults(output.copyFromBuffer(offset, nonstd::span<const float32>(values.data(), values.size())), MakeWarningVoidResult(k_SinkWarning, "Injected smoothing sink warning."));
  };
  const Result<> result = image_processing::RecursiveGaussianXYPlaneCascadeToSink<float32>(source, SizeVec3Type{4, 4, 4}, first, second, shouldCancel, {}, sink);
  for(usize index = 0; index < output.getSize(); ++index)
  {
    REQUIRE(output.getValue(index) == (index < 16 ? 7.0F : -3.0F));
  }
  REQUIRE(result.warnings().size() == (cancel ? 2 : 3));
  REQUIRE(result.warnings()[0].code == -23692);
  REQUIRE(result.warnings()[1].code == -23695);
  if(cancel)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(calls == 1);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -23694);
    REQUIRE(result.warnings()[2].code == -23692);
    REQUIRE(calls == 2);
  }
}

TEST_CASE("RecursiveGaussianEngine: selected tiled transfers keep prior row warnings on failure", "[simplnx][RecursiveGaussianEngine][Issue1874]")
{
  const bool write = GENERATE(false, true);
  SmoothingTransferStore<float32> store(8, 0.0F, {.read_at = write ? usize{0} : usize{2}, .write_at = write ? usize{2} : usize{0}});
  std::array<float32, 2> values{1.0F, 2.0F};
  const std::atomic_bool shouldCancel{false};
  const Result<> result = write ? image_processing::WriteRecursiveGaussian2DBlock<float32>(store, 4, 0, 0, 2, 1, values, shouldCancel) :
                                  image_processing::detail::ReadRecursiveGaussian2DBlock<float32>(store, 4, 0, 2, 0, 1, values, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().front().code == (write ? -23691 : -23690));
  REQUIRE(CountSmoothingWarning(result, write ? -23693 : -23692) == 1);
  REQUIRE((write ? store.writeRanges() : store.readRanges()) == std::vector<std::pair<usize, usize>>{{0, 1}, {4, 1}});
  if(write)
  {
    REQUIRE(store.getValue(0) == 1.0F);
    REQUIRE(store.getValue(4) == 0.0F);
  }
  else
  {
    REQUIRE(values[0] == 0.0F);
    REQUIRE(values[1] == 2.0F);
  }
}
