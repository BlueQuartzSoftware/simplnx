#include "simplnx/Utilities/ImageProcessing/ThresholdMaximumConnectedComponentsEngine.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/IDataStoreWritePreparation.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/ImageProcessing/WorkingMemory.hpp"

#include <array>
#include <atomic>
#include <catch2/catch.hpp>
#include <cmath>
#include <limits>
#include <new>
#include <stdexcept>
#include <vector>

using namespace nx::core;

namespace
{
enum class ThresholdFaultType : uint8
{
  None,
  ReadError,
  BadAllocation,
  LengthError
};

template <class T>
class ThresholdTransferStore : public DataStore<T>
{
public:
  explicit ThresholdTransferStore(const std::vector<T>& values)
  : DataStore<T>(ShapeType{1, 1, values.size()}, ShapeType{1}, T{})
  {
    for(usize index = 0; index < values.size(); ++index)
    {
      DataStore<T>::setValue(index, values[index]);
    }
  }
  ~ThresholdTransferStore() noexcept override = default;
  ThresholdTransferStore(const ThresholdTransferStore&) = delete;
  ThresholdTransferStore(ThresholdTransferStore&&) = delete;
  ThresholdTransferStore& operator=(const ThresholdTransferStore&) = delete;
  ThresholdTransferStore& operator=(ThresholdTransferStore&&) = delete;

  IDataStore::StoreType getStoreType() const override
  {
    // Exercise the bulk transfer interface without a contiguous data span.
    return IDataStore::StoreType::Empty;
  }
  Result<> copyIntoBuffer(usize start, nonstd::span<T> buffer) const override
  {
    ++m_Reads;
    if(m_Reads == m_FaultRead)
    {
      if(m_Fault == ThresholdFaultType::ReadError)
      {
        auto result = MakeErrorResult(-28631, "Injected Threshold read error");
        if(m_WarnEveryRead)
        {
          result.warnings().push_back({.code = static_cast<int32>(m_Reads), .message = "Injected read warning"});
        }
        return result;
      }
      if(m_Fault == ThresholdFaultType::BadAllocation)
      {
        throw std::bad_alloc{};
      }
      if(m_Fault == ThresholdFaultType::LengthError)
      {
        throw std::length_error("Injected Threshold addressability failure");
      }
    }
    auto result = DataStore<T>::copyIntoBuffer(start, buffer);
    if(m_WarnEveryRead)
    {
      result.warnings().push_back({.code = static_cast<int32>(m_Reads), .message = "Injected read warning"});
    }
    if(m_WarnOnRead && m_Reads == 1)
    {
      result.warnings().push_back(Warning{.code = -28633, .message = "Injected Threshold read warning"});
    }
    return result;
  }
  Result<> copyFromBuffer(usize start, nonstd::span<const T> buffer) override
  {
    ++m_Writes;
    if(m_FailWrite)
    {
      return MakeErrorResult(-28632, "Injected Threshold write error");
    }
    auto result = DataStore<T>::copyFromBuffer(start, buffer);
    if(m_CancelPtr != nullptr)
    {
      m_CancelPtr->store(true);
    }
    return result;
  }
  void setReadFault(usize read, ThresholdFaultType fault) noexcept
  {
    m_FaultRead = read;
    m_Fault = fault;
  }
  void failWrite() noexcept
  {
    m_FailWrite = true;
  }
  void warnOnEveryRead() noexcept
  {
    m_WarnEveryRead = true;
  }
  void warnOnRead() noexcept
  {
    m_WarnOnRead = true;
  }
  void cancelOnWrite(std::atomic_bool& cancel) noexcept
  {
    m_CancelPtr = &cancel;
  }
  usize reads() const noexcept
  {
    return m_Reads;
  }
  usize writes() const noexcept
  {
    return m_Writes;
  }

private:
  mutable usize m_Reads = 0;
  usize m_Writes = 0;
  usize m_FaultRead = 0;
  ThresholdFaultType m_Fault = ThresholdFaultType::None;
  bool m_FailWrite = false;
  bool m_WarnOnRead = false;
  bool m_WarnEveryRead = false;
  std::atomic_bool* m_CancelPtr = nullptr;
};
enum class ThresholdPreparationOutcome : uint8
{
  Success,
  Failure,
  EmptyFailure
};

class ThresholdPreparedOutput : public ThresholdTransferStore<uint8>, public IDataStoreWritePreparation
{
public:
  using ThresholdTransferStore<uint8>::ThresholdTransferStore;
  ~ThresholdPreparedOutput() noexcept override = default;
  ThresholdPreparedOutput(const ThresholdPreparedOutput&) = delete;
  ThresholdPreparedOutput(ThresholdPreparedOutput&&) = delete;
  ThresholdPreparedOutput& operator=(const ThresholdPreparedOutput&) = delete;
  ThresholdPreparedOutput& operator=(ThresholdPreparedOutput&&) = delete;
  usize preparations = 0;
  std::atomic_bool* cancel = nullptr;
  ThresholdPreparationOutcome outcome = ThresholdPreparationOutcome::Success;
  Result<> prepareForWrite() override
  {
    ++preparations;
    if(cancel != nullptr)
    {
      cancel->store(true);
    }
    Result<> result;
    if(outcome == ThresholdPreparationOutcome::Failure)
    {
      result = MakeErrorResult(-97, "Injected preparation error");
    }
    if(outcome == ThresholdPreparationOutcome::EmptyFailure)
    {
      result.expected = nonstd::make_unexpected(std::vector<Error>{});
    }
    result.warnings().push_back({.code = -98, .message = "Injected preparation warning"});
    return result;
  }
};
} // namespace

TEST_CASE("simplnx::ThresholdMaximumConnectedComponentsEngine: empty-cap output distinguishes mixed and empty input", "[simplnx][ThresholdMaximumConnectedComponentsEngine]")
{
  const std::atomic_bool shouldCancel{false};
  const float64 nonfinite = GENERATE(std::numeric_limits<float64>::quiet_NaN(), -std::numeric_limits<float64>::infinity(), std::numeric_limits<float64>::infinity());
  const ThresholdTransferStore<float64> input({0, nonfinite, 2});
  ThresholdTransferStore<uint8> output({99, 99, 99});
  const image_processing::ThresholdMaxCCOptions options{.upper_boundary = -1.0};
  const auto result = image_processing::ApplyThresholdMaximumConnectedComponents(input, output, SizeVec3Type{3, 1, 1}, options, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE(result.warnings().size() == 1);
  REQUIRE(result.warnings().front().code == -28615);
  REQUIRE(input.reads() == 1);
  REQUIRE(output.writes() == 1);
  REQUIRE(output.getValue(0) == 0);
  REQUIRE(output.getValue(1) == 0);
  REQUIRE(output.getValue(2) == 0);
  const ThresholdTransferStore<float64> emptyInput(std::vector<float64>{});
  ThresholdTransferStore<uint8> emptyOutput(std::vector<uint8>{});
  const auto emptyResult = image_processing::ApplyThresholdMaximumConnectedComponents(emptyInput, emptyOutput, SizeVec3Type{0, 1, 1}, options, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(emptyResult);
  REQUIRE(emptyResult.warnings().empty());
  REQUIRE(emptyInput.reads() == 0);
  REQUIRE(emptyOutput.writes() == 0);
}

TEST_CASE("simplnx::ThresholdMaximumConnectedComponentsEngine: zero-cell geometry rejects nonempty stores before transfers", "[simplnx][ThresholdMaximumConnectedComponentsEngine]")
{
  const usize zeroAxis = GENERATE(0U, 1U, 2U);
  CAPTURE(zeroAxis);
  SizeVec3Type dims{1, 1, 1};
  dims[zeroAxis] = 0;
  const ThresholdTransferStore<uint8> input({100, 102});
  ThresholdTransferStore<uint8> output({99, 99});
  const std::atomic_bool shouldCancel{false};
  const auto result = image_processing::ApplyThresholdMaximumConnectedComponents(input, output, dims, {}, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().front().code == -8372);
  REQUIRE(input.reads() == 0);
  REQUIRE(output.writes() == 0);
  REQUIRE(output.getValue(0) == 99);
  REQUIRE(output.getValue(1) == 99);
}

TEST_CASE("simplnx::ThresholdMaximumConnectedComponentsEngine: no-finite fallback avoids count and reread passes and retains warnings on write failure",
          "[simplnx][ThresholdMaximumConnectedComponentsEngine]")
{
  const bool failWrite = GENERATE(false, true);
  ThresholdTransferStore<float64> input({std::numeric_limits<float64>::quiet_NaN(), -std::numeric_limits<float64>::infinity(), std::numeric_limits<float64>::infinity()});
  input.warnOnRead();
  ThresholdTransferStore<uint8> output({99, 99, 99});
  if(failWrite)
  {
    output.failWrite();
  }
  const std::atomic_bool shouldCancel{false};
  const image_processing::ThresholdMaxCCOptions options{.outside_value = 7};
  const auto result = image_processing::ApplyThresholdMaximumConnectedComponents(input, output, SizeVec3Type{3, 1, 1}, options, shouldCancel);
  REQUIRE(input.reads() == 1);
  REQUIRE(output.writes() == 1);
  REQUIRE(result.warnings().size() == 1);
  REQUIRE(result.warnings().front().code == -28633);
  if(failWrite)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -28632);
    REQUIRE(output.getValue(0) == 99);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(output.getValue(0) == 7);
    REQUIRE(output.getValue(2) == 7);
  }
}

TEST_CASE("simplnx::ThresholdMaximumConnectedComponentsEngine: count failures preserve prior transfer diagnostics", "[simplnx][ThresholdMaximumConnectedComponentsEngine]")
{
  const auto fault = GENERATE(ThresholdFaultType::ReadError, ThresholdFaultType::BadAllocation, ThresholdFaultType::LengthError);
  ThresholdTransferStore<float64> input({0, std::numeric_limits<float64>::quiet_NaN(), 4});
  input.setReadFault(2, fault); // Initial summary succeeds; the first component-count read fails.
  input.warnOnRead();
  ThresholdTransferStore<uint8> output({99, 99, 99});
  const std::atomic_bool shouldCancel{false};
  const image_processing::ThresholdMaxCCOptions options{};
  const auto result = image_processing::ApplyThresholdMaximumConnectedComponents(input, output, SizeVec3Type{3, 1, 1}, options, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  int32 expectedCode = -28631;
  if(fault == ThresholdFaultType::BadAllocation)
  {
    expectedCode = -29304;
  }
  else if(fault == ThresholdFaultType::LengthError)
  {
    expectedCode = -29306;
  }
  REQUIRE(result.errors().front().code == expectedCode);
  REQUIRE(result.warnings().size() == 1);
  REQUIRE(result.warnings().front().code == -28633);
  REQUIRE(output.writes() == 0);
}

TEST_CASE("simplnx::ThresholdMaximumConnectedComponentsEngine: summary and final transfers preserve failures and collected diagnostics", "[simplnx][ThresholdMaximumConnectedComponentsEngine]")
{
  const int32 stage = GENERATE(0, 1, 2, 3, 4, 5, 6);
  ThresholdTransferStore<float64> input({0, std::numeric_limits<float64>::quiet_NaN(), 2});
  ThresholdTransferStore<uint8> output({99, 99, 99});
  int32 expectedCode = -28631;
  if(stage == 0)
  {
    input.setReadFault(1, ThresholdFaultType::ReadError);
  }
  else if(stage == 1)
  {
    input.setReadFault(1, ThresholdFaultType::BadAllocation);
    expectedCode = -28617;
  }
  else if(stage == 2)
  {
    input.setReadFault(1, ThresholdFaultType::LengthError);
    expectedCode = -28618;
  }
  else if(stage == 3)
  {
    input.warnOnRead();
    input.setReadFault(2, ThresholdFaultType::ReadError);
  }
  else if(stage == 4)
  {
    output.failWrite();
    expectedCode = -28632;
  }
  else
  {
    input.warnOnRead();
    input.setReadFault(2, stage == 5 ? ThresholdFaultType::BadAllocation : ThresholdFaultType::LengthError);
    expectedCode = stage == 5 ? -28634 : -28635;
  }
  const std::atomic_bool shouldCancel{false};
  const image_processing::ThresholdMaxCCOptions options{};
  const auto result = image_processing::ApplyThresholdMaximumConnectedComponents(input, output, SizeVec3Type{3, 1, 1}, options, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  CAPTURE(stage);
  CHECK(result.errors().front().code == expectedCode);
  if(stage == 1 || stage == 2)
  {
    REQUIRE(result.errors().front().message.find("scan buffer") != std::string::npos);
  }
  else if(stage >= 5)
  {
    REQUIRE(result.errors().front().message.find("output buffer") != std::string::npos);
  }
  REQUIRE(result.warnings().size() == (stage == 3 || stage >= 5 ? 1 : 0));
  if(stage == 3 || stage >= 5)
  {
    REQUIRE(result.warnings().at(0).code == -28633);
  }
  REQUIRE(output.getValue(0) == 99);
}

TEST_CASE("simplnx::ThresholdMaximumConnectedComponentsEngine: outer exceptions preserve collected warnings before output", "[simplnx][ThresholdMaximumConnectedComponentsEngine]")
{
  const bool allocationFailure = GENERATE(false, true);
  ThresholdTransferStore<float64> input({0, std::numeric_limits<float64>::quiet_NaN(), 2});
  input.warnOnRead();
  ThresholdTransferStore<uint8> output({99, 99, 99});
  const std::atomic_bool shouldCancel{false};
  const image_processing::ThresholdMaxCCOptions options{};
  // The engine sends this message after collecting the transfer warning and before writing any output.
  const IFilter::MessageHandler handler{[allocationFailure](const IFilter::Message& message) {
    if(message.type == IFilter::Message::Type::Info && message.message == "Applying the selected native threshold in bounded batches")
    {
      if(allocationFailure)
      {
        throw std::bad_alloc{};
      }
      throw std::length_error("Injected Threshold addressability failure");
    }
  }};
  const auto result = image_processing::ApplyThresholdMaximumConnectedComponents(input, output, SizeVec3Type{3, 1, 1}, options, shouldCancel, handler);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.warnings().size() == 1);
  REQUIRE(result.warnings().front().code == -28633);
  REQUIRE(input.reads() == 1);
  REQUIRE(output.writes() == 0);
  REQUIRE(output.getValue(0) == 99);
  REQUIRE(result.errors().front().code == (allocationFailure ? -28636 : -28637));
}

TEST_CASE("simplnx::ThresholdMaximumConnectedComponentsEngine: engine cancellation keeps warning Results without inventing a local cancellation error",
          "[simplnx][ThresholdMaximumConnectedComponentsEngine]")
{
  const bool cancelBefore = GENERATE(false, true);
  std::atomic_bool shouldCancel{cancelBefore};
  ThresholdTransferStore<float64> input({0, std::numeric_limits<float64>::quiet_NaN(), 2});
  input.warnOnRead();
  ThresholdTransferStore<uint8> output({99, 99, 99});
  output.cancelOnWrite(shouldCancel);
  const image_processing::ThresholdMaxCCOptions options{};
  const auto result = image_processing::ApplyThresholdMaximumConnectedComponents(input, output, SizeVec3Type{3, 1, 1}, options, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE(shouldCancel);
  REQUIRE(input.reads() == (cancelBefore ? 0 : 2));
  REQUIRE(output.writes() == (cancelBefore ? 0 : 1));
  REQUIRE(result.warnings().size() == (cancelBefore ? 0 : 1));
  if(!cancelBefore)
  {
    REQUIRE(result.warnings().front().code == -28633);
  }
}

TEST_CASE("simplnx::ThresholdMaximumConnectedComponentsEngine: direct engine validates output shape before transfer", "[simplnx][ThresholdMaximumConnectedComponentsEngine]")
{
  const ThresholdTransferStore<float64> input({std::numeric_limits<float64>::quiet_NaN(), std::numeric_limits<float64>::infinity()});
  ThresholdTransferStore<uint8> output({99});
  const std::atomic_bool shouldCancel{false};
  const image_processing::ThresholdMaxCCOptions options{.upper_boundary = 65536};
  const auto result = image_processing::ApplyThresholdMaximumConnectedComponents(input, output, SizeVec3Type{2, 1, 1}, options, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().front().code == -28612);
  REQUIRE(input.reads() == 0);
  REQUIRE(output.writes() == 0);
}

TEST_CASE("simplnx::ThresholdMaximumConnectedComponentsEngine: resident and owned multi-block summaries use finite native extrema", "[simplnx][ThresholdMaximumConnectedComponentsEngine]")
{
  constexpr usize k_Count = 131073;
  std::vector<float32> values(k_Count, 0);
  values.at(1) = 2;
  values.at(65536) = std::numeric_limits<float32>::quiet_NaN();
  values.at(k_Count - 1) = std::numeric_limits<float32>::infinity();
  const std::atomic_bool shouldCancel{false};
  SECTION("owned bulk-transfer buffer")
  {
    const ThresholdTransferStore<float32> input(values);
    const auto result = image_processing::detail::ScanThresholdMaxCC(input, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(result.value().min == 0);
    REQUIRE(result.value().max == 2);
    REQUIRE(result.value().count == k_Count - 2);
  }
  SECTION("direct resident span")
  {
    DataStore<float32> input(ShapeType{1, 1, k_Count}, ShapeType{1}, 0.0F);
    const auto writeResult = input.copyFromBuffer(0, nonstd::span<const float32>(values.data(), values.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
    const auto result = image_processing::detail::ScanThresholdMaxCC(input, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(result.value().min == 0);
    REQUIRE(result.value().max == 2);
    REQUIRE(result.value().count == k_Count - 2);
  }
}

TEMPLATE_TEST_CASE("simplnx::ThresholdMaximumConnectedComponentsEngine: exact floating span controls whether the search scores candidates", "[simplnx][ThresholdMaximumConnectedComponentsEngine]",
                   float32, float64)
{
  struct WidthCase
  {
    TestType low;
    uint8 expected_middle;
  };
  // Each row has a high of 2.5. The first width exceeds two even when subtraction rounds to two.
  const std::array<WidthCase, 3> cases = {{
      {std::nextafter(TestType{0.5}, TestType{0}), 1},
      {TestType{0.5}, 0},
      {std::nextafter(TestType{0.5}, TestType{1}), 0},
  }};

  for(const auto& [low, expectedMiddle] : cases)
  {
    CAPTURE(low, expectedMiddle);
    DataStore<TestType> input(ShapeType{1, 1, 3}, ShapeType{1}, low);
    input.setValue(1, TestType{1.25});
    input.setValue(2, TestType{2.5});
    DataStore<uint8> output(ShapeType{1, 1, 3}, ShapeType{1}, uint8{99});
    const std::atomic_bool shouldCancel{false};
    const auto result = image_processing::ApplyThresholdMaximumConnectedComponents(input, output, SizeVec3Type{3, 1, 1}, {}, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    CHECK(result.warnings().empty());
    CHECK(output.getValue(0) == 0);
    CHECK(output.getValue(1) == expectedMiddle);
    CHECK(output.getValue(2) == 1);
  }
}

TEST_CASE("simplnx::ThresholdMaximumConnectedComponentsEngine: native span and cap math retain exact bounds and ordinary floating rounding", "[simplnx][ThresholdMaximumConnectedComponentsEngine]")
{
  REQUIRE(image_processing::detail::ThresholdMaxCCSpanExceedsTwo(std::numeric_limits<int8>::lowest(), std::numeric_limits<int8>::max()));
  REQUIRE(image_processing::detail::ThresholdMaxCCSpanExceedsTwo(std::numeric_limits<int64>::lowest(), std::numeric_limits<int64>::max()));
  REQUIRE(image_processing::detail::ThresholdMaxCCSpanExceedsTwo(-std::numeric_limits<float64>::max(), std::numeric_limits<float64>::max()));
  REQUIRE_FALSE(image_processing::detail::ThresholdMaxCCSpanExceedsTwo(-1.0, 1.0));
  REQUIRE(image_processing::detail::ConvertThresholdMaxCCCap<float32>(33554438.0).value == 33554440.0F);
  REQUIRE(image_processing::detail::ConvertThresholdMaxCCCap<float32>(33554434.0).value == 33554432.0F);
  REQUIRE(image_processing::detail::ConvertThresholdMaxCCCap<float32>(std::numeric_limits<float64>::max()).value == std::numeric_limits<float32>::max());
  REQUIRE(image_processing::detail::ConvertThresholdMaxCCCap<float32>(-std::numeric_limits<float64>::max()).empty);
  REQUIRE(image_processing::detail::ConvertThresholdMaxCCCap<int64>(std::nextafter(0x1p63, 0.0)).value == std::numeric_limits<int64>::max() - 1023);
  REQUIRE(image_processing::detail::ConvertThresholdMaxCCCap<uint64>(std::nextafter(0x1p64, 0.0)).value == std::numeric_limits<uint64>::max() - 2047);
}

TEST_CASE("simplnx::ThresholdMaximumConnectedComponentsEngine: rejects nonfinite cutoffs before any transfer", "[simplnx][ThresholdMaximumConnectedComponentsEngine]")
{
  const float64 cap = GENERATE(std::numeric_limits<float64>::quiet_NaN(), -std::numeric_limits<float64>::infinity(), std::numeric_limits<float64>::infinity());
  const ThresholdTransferStore<int32> input({1, 2});
  ThresholdTransferStore<uint8> output({99, 99});
  const auto result = image_processing::ApplyThresholdMaximumConnectedComponents(input, output, {2, 1, 1}, {.upper_boundary = cap}, std::atomic_bool{false});
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().at(0).code == -28610);
  REQUIRE(input.reads() == 0);
  REQUIRE(output.writes() == 0);
  REQUIRE(output.getValue(0) == 99);
}

TEST_CASE("simplnx::ThresholdMaximumConnectedComponentsEngine: preparation failure and cancellation preserve ordered warnings and every destination byte",
          "[simplnx][ThresholdMaximumConnectedComponentsEngine]")
{
  const bool fillOutside = GENERATE(false, true);
  const auto outcome = GENERATE(ThresholdPreparationOutcome::Success, ThresholdPreparationOutcome::Failure, ThresholdPreparationOutcome::EmptyFailure);
  ThresholdTransferStore<int32> input({100, 104});
  input.warnOnEveryRead();
  ThresholdPreparedOutput output({99, 99});
  std::atomic_bool shouldCancel{false};
  output.outcome = outcome;
  if(outcome == ThresholdPreparationOutcome::Success)
  {
    output.cancel = &shouldCancel;
  }
  const auto result = image_processing::ApplyThresholdMaximumConnectedComponents(input, output, {2, 1, 1}, {.upper_boundary = fillOutside ? 99.0 : 65536.0}, shouldCancel);
  if(outcome == ThresholdPreparationOutcome::Failure)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().at(0).code == -97);
  }
  else if(outcome == ThresholdPreparationOutcome::EmptyFailure)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().empty());
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(shouldCancel);
  }
  std::vector<int32> codes;
  for(const auto& warning : result.warnings())
  {
    codes.push_back(warning.code);
  }
  std::vector<int32> expectedWarnings{1};
  if(fillOutside)
  {
    REQUIRE(input.reads() == 1);
    expectedWarnings.push_back(-28615);
  }
  else
  {
    REQUIRE(input.reads() >= 3);
    for(usize read = 2; read <= input.reads(); ++read)
    {
      expectedWarnings.push_back(static_cast<int32>(read));
    }
  }
  expectedWarnings.push_back(-98);
  REQUIRE(codes == expectedWarnings);
  REQUIRE(output.preparations == 1);
  REQUIRE(output.writes() == 0);
  REQUIRE(output.getValue(0) == 99);
  REQUIRE(output.getValue(1) == 99);
}

TEST_CASE("simplnx::ThresholdMaximumConnectedComponentsEngine: 2D and 3D count failures retain individual read warnings in order", "[simplnx][ThresholdMaximumConnectedComponentsEngine]")
{
  ThresholdTransferStore<int32> input({100, 100, 104});
  ThresholdPreparedOutput output({99, 99, 99});
  input.warnOnEveryRead();
  SizeVec3Type dims{3, 1, 1};
  image_processing::ThresholdMaxCCOptions options;
  usize failedRead = 2;
  SECTION("first 2D candidate read")
  {
    failedRead = 2;
  }
  SECTION("tiled 2D candidate read")
  {
    options.count_target_2d_bytes = 20;
    failedRead = 4;
  }
  SECTION("second 3D candidate read")
  {
    dims = {1, 1, 3};
    failedRead = 6;
  }
  input.setReadFault(failedRead, ThresholdFaultType::ReadError);
  const auto result = image_processing::ApplyThresholdMaximumConnectedComponents(input, output, dims, options, std::atomic_bool{false});
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().at(0).code == -28631);
  REQUIRE(result.warnings().size() == failedRead);
  for(usize index = 0; index < failedRead; ++index)
  {
    REQUIRE(result.warnings().at(index).code == static_cast<int32>(index + 1));
  }
  REQUIRE(input.reads() == failedRead);
  REQUIRE(output.preparations == 0);
  REQUIRE(output.writes() == 0);
}

TEST_CASE("simplnx::ThresholdMaximumConnectedComponentsEngine: rejects scalar and geometry mismatches before publication", "[simplnx][ThresholdMaximumConnectedComponentsEngine]")
{
  const DataStore<int32> input({2}, {1}, 1);
  ThresholdPreparedOutput output({99, 99});
  const std::atomic_bool shouldCancel{false};
  SECTION("shape product overflow")
  {
    const ThresholdTransferStore<int32> matchingInput({1, 2});
    const auto result = image_processing::ApplyThresholdMaximumConnectedComponents(matchingInput, output, {std::numeric_limits<usize>::max() / 2, 4, 1}, {}, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().at(0).code == -8371);
    REQUIRE(matchingInput.reads() == 0);
  }
  SECTION("equal element count with different tuple dimensions")
  {
    const auto result = image_processing::ApplyThresholdMaximumConnectedComponents(input, output, {2, 1, 1}, {}, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().at(0).code == -28612);
  }
  SECTION("two scalar components per tuple")
  {
    const DataStore<int32> vectorInput({1}, {2}, 1);
    DataStore<uint8> vectorOutput({1}, {2}, 99);
    const auto result = image_processing::ApplyThresholdMaximumConnectedComponents(vectorInput, vectorOutput, {1, 1, 1}, {}, shouldCancel);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().at(0).code == -28612);
    REQUIRE(vectorOutput.getValue(0) == 99);
    REQUIRE(vectorOutput.getValue(1) == 99);
  }
  REQUIRE(output.preparations == 0);
  REQUIRE(output.writes() == 0);
}

TEST_CASE("simplnx::ThresholdMaximumConnectedComponentsEngine: explicit empty bypasses scans and counts and writes bounded batches", "[simplnx][ThresholdMaximumConnectedComponentsEngine]")
{
  using ModeType = image_processing::ThresholdMaxCCUpperBoundaryMode;
  constexpr usize k_Count = 131073;
  std::vector<int32> values(k_Count, 0);
  values.back() = 100;
  ThresholdTransferStore<int32> input(values);
  input.setReadFault(1, ThresholdFaultType::ReadError);
  ThresholdTransferStore<uint8> output(std::vector<uint8>(k_Count, 99));
  std::atomic_bool cancel{false};
  const image_processing::ScopedWorkingMemoryTuningOverride tuning(16);
  image_processing::ThresholdMaxCCOptions options{.outside_value = 7, .count_target_2d_bytes = 1, .upper_boundary_mode = ModeType::SelectNoPixels};
  usize written = k_Count;
  bool expectError = false;
  SECTION("complete fill")
  {
  }
  SECTION("already cancelled")
  {
    cancel = true;
    written = 0;
  }
  SECTION("cancel after first batch")
  {
    output.cancelOnWrite(cancel);
    written = 65536;
  }
  SECTION("destination rejects first write")
  {
    output.failWrite();
    expectError = true;
    written = 0;
  }
  const auto result = image_processing::ApplyThresholdMaximumConnectedComponents(input, output, {k_Count, 1, 1}, options, cancel);
  if(expectError)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().at(0).code == -28632);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }
  REQUIRE(result.warnings().empty());
  REQUIRE(input.reads() == 0);
  REQUIRE(output.writes() == (expectError ? 1 : (written + 65535) / 65536));
  std::vector<uint8> expected(k_Count, 99);
  std::fill_n(expected.begin(), written, uint8{7});
  std::vector<uint8> actual(k_Count);
  const auto read = output.copyIntoBuffer(0, actual);
  SIMPLNX_RESULT_REQUIRE_VALID(read);
  REQUIRE(actual == expected);
}

TEST_CASE("simplnx::ThresholdMaximumConnectedComponentsEngine: mode validation precedes all transfers", "[simplnx][ThresholdMaximumConnectedComponentsEngine]")
{
  using ModeType = image_processing::ThresholdMaxCCUpperBoundaryMode;
  // NOLINTNEXTLINE(modernize-use-designated-initializers) Verify the positional aggregate form used by existing callers.
  constexpr image_processing::ThresholdMaxCCOptions k_OldAggregate{16, 255.0, 9, 7, 1024};
  static_assert(k_OldAggregate.upper_boundary_mode == ModeType::EnterCutoff && k_OldAggregate.count_target_2d_bytes == 1024);
  const ThresholdTransferStore<uint8> input({4, 5});
  ThresholdPreparedOutput output({99, 99});
  image_processing::ThresholdMaxCCOptions options{.upper_boundary_mode = ModeType::SelectNoPixels};
  const bool invalidMode = GENERATE(false, true);
  if(invalidMode)
  {
    options.upper_boundary_mode = static_cast<ModeType>(3);
  }
  const auto result = image_processing::ApplyThresholdMaximumConnectedComponents(input, output, invalidMode ? SizeVec3Type{2, 1, 1} : SizeVec3Type{0, 1, 1}, options, std::atomic_bool{false});
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().front().code == (invalidMode ? -28638 : -8372));
  REQUIRE(input.reads() == 0);
  REQUIRE(output.preparations == 0);
  REQUIRE(output.writes() == 0);
}
