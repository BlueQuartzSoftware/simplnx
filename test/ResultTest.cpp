#include "simplnx/Common/Result.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <utility>
#include <vector>

using namespace nx::core;

TEMPLATE_TEST_CASE("MergeResults preserves failure with an empty error collection", "[simplnx][Result]", void, int32)
{
  const int failedOperands = GENERATE(1, 2, 3);
  CAPTURE(failedOperands);
  Result<TestType> first;
  Result<TestType> second;
  if((failedOperands & 1) != 0)
  {
    first.expected = nonstd::make_unexpected(std::vector<Error>{});
  }
  if((failedOperands & 2) != 0)
  {
    second.expected = nonstd::make_unexpected(std::vector<Error>{});
  }
  first.warnings().push_back({.code = 10, .message = "before"});
  second.warnings().push_back({.code = 11, .message = "after"});

  const auto merged = MergeResults(std::move(first), std::move(second));
  REQUIRE(merged.warnings().size() == 2);
  CHECK(merged.warnings()[0].code == 10);
  CHECK(merged.warnings()[0].message == "before");
  CHECK(merged.warnings()[1].code == 11);
  CHECK(merged.warnings()[1].message == "after");
  SIMPLNX_RESULT_REQUIRE_INVALID(merged);
  CHECK(merged.errors().empty());
}

TEMPLATE_TEST_CASE("MergeResults preserves ordered error and warning records", "[simplnx][Result]", void, int32)
{
  const int failedOperands = GENERATE(1, 2, 3);
  CAPTURE(failedOperands);
  Result<TestType> first;
  Result<TestType> second;
  if((failedOperands & 1) != 0)
  {
    first = MakeErrorResult<TestType>(-10, "first failure");
  }
  if((failedOperands & 2) != 0)
  {
    second = MakeErrorResult<TestType>(-11, "second failure");
  }
  first.warnings().push_back({.code = 10, .message = "before"});
  second.warnings().push_back({.code = 11, .message = "after"});

  const auto merged = MergeResults(std::move(first), std::move(second));
  SIMPLNX_RESULT_REQUIRE_INVALID(merged);
  REQUIRE(merged.errors().size() == (failedOperands == 3 ? 2 : 1));
  CHECK(merged.errors().front().code == (failedOperands == 2 ? -11 : -10));
  CHECK(merged.errors().front().message == (failedOperands == 2 ? "second failure" : "first failure"));
  CHECK(merged.errors().back().code == (failedOperands == 1 ? -10 : -11));
  CHECK(merged.errors().back().message == (failedOperands == 1 ? "first failure" : "second failure"));
  REQUIRE(merged.warnings().size() == 2);
  CHECK(merged.warnings()[0].code == 10);
  CHECK(merged.warnings()[1].code == 11);
}

TEMPLATE_TEST_CASE("MergeResults retains successful default value behavior", "[simplnx][Result]", void, int32)
{
  Result<TestType> first;
  Result<TestType> second;
  if constexpr(!std::is_void_v<TestType>)
  {
    first.value() = 42;
    second.value() = 73;
  }
  first.warnings().push_back({.code = 10, .message = "before"});
  second.warnings().push_back({.code = 11, .message = "after"});

  const auto merged = MergeResults(std::move(first), std::move(second));
  SIMPLNX_RESULT_REQUIRE_VALID(merged);
  if constexpr(!std::is_void_v<TestType>)
  {
    CHECK(merged.value() == 0);
  }
  REQUIRE(merged.warnings().size() == 2);
  CHECK(merged.warnings()[0].code == 10);
  CHECK(merged.warnings()[1].code == 11);
}

TEST_CASE("MergeResults vector preserves empty failures through later successes", "[simplnx][Result]")
{
  const usize failureIndex = GENERATE(0, 1, 2);
  CAPTURE(failureIndex);
  std::vector<Result<>> results(3);
  results[failureIndex].expected = nonstd::make_unexpected(std::vector<Error>{});
  results[0].warnings().push_back({.code = 10, .message = "first"});
  results[1].warnings().push_back({.code = 11, .message = "second"});
  results[2].warnings().push_back({.code = 12, .message = "third"});

  const auto merged = MergeResults(std::move(results));
  REQUIRE(merged.warnings().size() == 3);
  CHECK(merged.warnings()[0].code == 10);
  CHECK(merged.warnings()[1].code == 11);
  CHECK(merged.warnings()[2].code == 12);
  SIMPLNX_RESULT_REQUIRE_INVALID(merged);
  CHECK(merged.errors().empty());
}

TEST_CASE("MergeResults vector accepts empty and successful collections", "[simplnx][Result]")
{
  const usize count = GENERATE(0, 1, 3);
  CAPTURE(count);
  const auto merged = MergeResults(std::vector<Result<>>(count));
  SIMPLNX_RESULT_REQUIRE_VALID(merged);
  CHECK(merged.warnings().empty());
}

TEST_CASE("MergeResults vector retains mixed failures and ordered diagnostics", "[simplnx][Result]")
{
  std::vector<Result<>> results;
  results.push_back(MakeErrorResult(-10, "first failure"));
  Result<> emptyFailure;
  emptyFailure.expected = nonstd::make_unexpected(std::vector<Error>{});
  emptyFailure.warnings().push_back({.code = 10, .message = "empty failure warning"});
  results.push_back(std::move(emptyFailure));
  results.push_back(MakeErrorResult(-11, "last failure"));
  results.push_back(MakeWarningVoidResult(11, "following success"));

  const auto merged = MergeResults(std::move(results));
  SIMPLNX_RESULT_REQUIRE_INVALID(merged);
  REQUIRE(merged.errors().size() == 2);
  CHECK(merged.errors()[0].code == -10);
  CHECK(merged.errors()[0].message == "first failure");
  CHECK(merged.errors()[1].code == -11);
  CHECK(merged.errors()[1].message == "last failure");
  REQUIRE(merged.warnings().size() == 2);
  CHECK(merged.warnings()[0].code == 10);
  CHECK(merged.warnings()[1].code == 11);
}
