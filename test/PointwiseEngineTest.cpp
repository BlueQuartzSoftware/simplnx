#include "simplnx/Utilities/ImageProcessing/PointwiseEngine.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>
#include <nonstd/span.hpp>

#include <atomic>
#include <vector>

using namespace nx::core;

TEST_CASE("ApplyPointwise: buffered warnings survive success cancellation and a later write failure", "[simplnx][ApplyPointwise]")
{
  class WarningInput : public DataStore<int32>
  {
  public:
    using DataStore<int32>::DataStore;
    Result<> copyIntoBuffer(usize start, nonstd::span<int32> values) const override
    {
      auto result = DataStore<int32>::copyIntoBuffer(start, values);
      result.warnings().push_back({.code = 100 + static_cast<int32>(start), .message = "Read batch"});
      return result;
    }
  };
  class ReportingOutput : public DataStore<int32>
  {
  public:
    using DataStore<int32>::DataStore;
    void failSecondBatch()
    {
      m_FailSecondBatch = true;
    }
    Result<> copyFromBuffer(usize start, nonstd::span<const int32> values) override
    {
      if(m_FailSecondBatch && start == 2)
      {
        return MakeErrorResult(-9911, "Second batch failed");
      }
      auto result = DataStore<int32>::copyFromBuffer(start, values);
      result.warnings().push_back({.code = 200 + static_cast<int32>(start), .message = "Wrote batch"});
      return result;
    }

  private:
    bool m_FailSecondBatch = false;
  };
  WarningInput input({4}, {1}, 3);
  ReportingOutput output({4}, {1}, -1);
  std::atomic_bool shouldCancel{false};
  bool cancelDuringMapping = false;
  bool writeFailure = false;
  std::vector<int32> expected;
  SECTION("Successful batches preserve transfer order")
  {
    expected = {100, 200, 102, 202};
  }
  SECTION("An error preserves warnings from both reads")
  {
    expected = {100, 200, 102};
    output.failSecondBatch();
    writeFailure = true;
  }
  SECTION("Cancellation preserves the completed read warning")
  {
    expected = {100};
    cancelDuringMapping = true;
  }
  const auto map = [&](int32 value) {
    if(cancelDuringMapping)
    {
      shouldCancel = true;
    }
    return value + 1;
  };
  const image_processing::detail::PointwiseExecutionOptions options{.target_scratch_bytes = 2 * sizeof(int32), .force_buffered = true};
  const auto result = image_processing::detail::ApplyPointwiseImpl(input, output, map, shouldCancel, {}, options);
  if(writeFailure)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE_FALSE(result.errors().empty());
    REQUIRE(result.errors().front().code == -9911);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }
  std::vector<int32> actual;
  for(const auto& warning : result.warnings())
  {
    actual.push_back(warning.code);
  }
  REQUIRE(actual == expected);
  const usize committedWithoutCancellation = writeFailure ? 2 : 4;
  const usize committed = cancelDuringMapping ? 0 : committedWithoutCancellation;
  for(usize i = 0; i < 4; ++i)
  {
    CHECK(output.getValue(i) == (i < committed ? 4 : -1));
  }
}
