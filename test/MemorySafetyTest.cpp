#include <catch2/catch.hpp>

#include "simplnx/Common/StoreCopyConfig.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/EmptyDataStore.hpp"
#include "simplnx/Filter/Arguments.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Filter/Parameters.hpp"
#include "simplnx/Utilities/ArrayCreationUtilities.hpp"

#if SIMPLNX_STORE_COPY_STRICT_FORMAT
#include "simplnx/UnitTest/PlaceholderPlanManager.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#endif

#include <algorithm>
#include <limits>
#include <new>

using namespace nx::core;

namespace
{
void RegisterPlaceholderManagerForStrictBuild()
{
#if SIMPLNX_STORE_COPY_STRICT_FORMAT
  auto registration = unit_test::RegisterPlaceholderPlanManager(Application::GetOrCreateInstance()->getIOCollection(), "HDF5-OOC");
  SIMPLNX_RESULT_REQUIRE_VALID(registration);
#endif
}
} // namespace

TEST_CASE("MemorySafety: WouldExceedAvailableMemory pure overload", "[MemorySafety]")
{
  const uint64 oneGiB = uint64{1} * 1024 * 1024 * 1024;

  // Fits: 1 GiB used + 1 GiB required < 4 GiB available.
  REQUIRE_FALSE(array_creation_utilities::WouldExceedAvailableMemory(oneGiB, oneGiB, 4 * oneGiB));

  // Exactly at the limit does NOT trigger (strictly-greater semantics):
  // 2 GiB used + 2 GiB required == 4 GiB available.
  REQUIRE_FALSE(array_creation_utilities::WouldExceedAvailableMemory(2 * oneGiB, 2 * oneGiB, 4 * oneGiB));

  // Over by one byte triggers.
  REQUIRE(array_creation_utilities::WouldExceedAvailableMemory(2 * oneGiB, 2 * oneGiB + 1, 4 * oneGiB));

  // Required alone exceeds available (and the sum would overflow if added naively).
  REQUIRE(array_creation_utilities::WouldExceedAvailableMemory(oneGiB, std::numeric_limits<uint64>::max(), 4 * oneGiB));

  // Available of 0 (query failure) -> any non-zero requirement exceeds it.
  REQUIRE(array_creation_utilities::WouldExceedAvailableMemory(0, 1, 0));

  // Boundary: required == available with non-zero current usage -> exceeds.
  REQUIRE(array_creation_utilities::WouldExceedAvailableMemory(1, 4 * oneGiB, 4 * oneGiB));

  // NOTE: the DataStructure overload is intentionally not unit-tested here because it
  // calls Memory::GetSystemMemoryInfo() (the live OS); its arithmetic is covered by the
  // pure overload above.
}

TEST_CASE("MemorySafety: EmptyDataStore::memoryUsage in-core vs OOC", "[MemorySafety]")
{
  RegisterPlaceholderManagerForStrictBuild();
  using StoreTType = EmptyDataStore<float32>;
  const ShapeType tupleShape{100}; // 100 tuples
  const ShapeType compShape{4};    // x4 components
  const uint64 logicalBytes = uint64{100} * 4 * sizeof(float32);

  // Empty format (in-core) -> logical size.
  auto inCore = StoreTType::Create(tupleShape, compShape, "");
  REQUIRE(inCore.valid());
  REQUIRE(inCore.value()->memoryUsage() == logicalBytes);

#if SIMPLNX_STORE_COPY_STRICT_FORMAT
  // Non-empty format (OOC placeholder) -> 0 (data lives on disk).
  auto ooc = StoreTType::Create(tupleShape, compShape, "HDF5-OOC");
  REQUIRE(ooc.valid());
  REQUIRE(ooc.value()->memoryUsage() == 0);
#endif

  // Zero tuples -> zero bytes regardless of storage strategy.
  auto empty = StoreTType::Create(ShapeType{0}, compShape, "");
  REQUIRE(empty.valid());
  REQUIRE(empty.value()->memoryUsage() == 0);
}

TEST_CASE("MemorySafety: CreateArray preflight emits -271 only for over-available in-core arrays", "[MemorySafety]")
{
  RegisterPlaceholderManagerForStrictBuild();
  // A tuple count whose float32 size (~4 PB) exceeds available RAM on any machine,
  // but is far below uint64 overflow. Preflight never allocates, so this is safe.
  const std::vector<usize> hugeTupleShape{uint64{1} * 1000 * 1000 * 1000 * 1000}; // 1e12 tuples
  const std::vector<usize> compShape{4};
  const std::vector<usize> smallTupleShape{10};

  // 1) Huge IN-CORE array (empty dataFormat) -> exactly one -271 warning.
  {
    DataStructure dataStructure;
    DataGroup::Create(dataStructure, "Group");
    const DataPath path({"Group", "BigInCore"});
    Result<> r = array_creation_utilities::CreateArray<float32>(dataStructure, hugeTupleShape, compShape, path, IDataAction::Mode::Preflight, "");
    REQUIRE_FALSE(r.invalid());
    const auto count = std::count_if(r.warnings().cbegin(), r.warnings().cend(), [](const Warning& w) { return w.code == -271; });
    REQUIRE(count == 1);
  }

  // 2) Huge array with a non-empty (out-of-core) format -> NO -271 warning.
  //    A non-empty dataFormat makes isInCore false regardless of OOC build config,
  //    so the preflight warning branch is correctly skipped.
  {
    DataStructure dataStructure;
    DataGroup::Create(dataStructure, "Group");
    const DataPath path({"Group", "BigOoc"});
    Result<> r = array_creation_utilities::CreateArray<float32>(dataStructure, hugeTupleShape, compShape, path, IDataAction::Mode::Preflight, "HDF5-OOC");
    REQUIRE_FALSE(r.invalid());
    const auto count = std::count_if(r.warnings().cbegin(), r.warnings().cend(), [](const Warning& w) { return w.code == -271; });
#if SIMPLNX_STORE_COPY_STRICT_FORMAT
    REQUIRE(count == 0);
#else
    REQUIRE(count == 1);
#endif
  }

  // 3) Small in-core array -> NO -271 warning.
  {
    DataStructure dataStructure;
    DataGroup::Create(dataStructure, "Group");
    const DataPath path({"Group", "SmallInCore"});
    Result<> r = array_creation_utilities::CreateArray<float32>(dataStructure, smallTupleShape, compShape, path, IDataAction::Mode::Preflight, "");
    REQUIRE_FALSE(r.invalid());
    const auto count = std::count_if(r.warnings().cbegin(), r.warnings().cend(), [](const Warning& w) { return w.code == -271; });
    REQUIRE(count == 0);
  }
}

TEST_CASE("MemorySafety: DataStructure::memoryUsage counts OOC preflight arrays as 0", "[MemorySafety]")
{
  RegisterPlaceholderManagerForStrictBuild();
  DataStructure dataStructure;
  DataGroup::Create(dataStructure, "Group");
  const std::vector<usize> tupleShape{1000};
  const std::vector<usize> compShape{1};
  const uint64 inCoreBytes = uint64{1000} * 1 * sizeof(float32);

  REQUIRE_FALSE(array_creation_utilities::CreateArray<float32>(dataStructure, tupleShape, compShape, DataPath({"Group", "InCore"}), IDataAction::Mode::Preflight, "").invalid());
  REQUIRE_FALSE(array_creation_utilities::CreateArray<float32>(dataStructure, tupleShape, compShape, DataPath({"Group", "Ooc"}), IDataAction::Mode::Preflight, "HDF5-OOC").invalid());

  // In-core builds normalize an unavailable OOC request to memory. Strict OOC builds preserve the OOC plan.
#if SIMPLNX_STORE_COPY_STRICT_FORMAT
  REQUIRE(dataStructure.memoryUsage() == inCoreBytes);
#else
  REQUIRE(dataStructure.memoryUsage() == 2 * inCoreBytes);
#endif
}

namespace
{
// Minimal in-test filter whose executeImpl throws std::bad_alloc, to exercise the
// IFilter::execute safety net.
class MockOomFilter : public IFilter
{
public:
  MockOomFilter() = default;
  ~MockOomFilter() noexcept override = default;

  MockOomFilter(const MockOomFilter&) = delete;
  MockOomFilter(MockOomFilter&&) = delete;
  MockOomFilter& operator=(const MockOomFilter&) = delete;
  MockOomFilter& operator=(MockOomFilter&&) = delete;

  std::string name() const override
  {
    return "MockOomFilter";
  }
  std::string className() const override
  {
    return "MockOomFilter";
  }
  // A malformed literal fails to compile.
  static constexpr Uuid k_Uuid = *Uuid::FromString("11111111-1111-1111-1111-111111111111");

  Uuid uuid() const override
  {
    return k_Uuid;
  }
  std::string humanName() const override
  {
    return "Mock OOM Filter";
  }
  Parameters parameters() const override
  {
    return {};
  }
  VersionType parametersVersion() const override
  {
    return 1;
  }
  UniquePointerType clone() const override
  {
    return std::make_unique<MockOomFilter>();
  }

  PreflightResult preflightImpl(const DataStructure& /*dataStructure*/, const Arguments& /*filterArgs*/, const MessageHandler& /*messageHandler*/, const std::atomic_bool& /*shouldCancel*/,
                                const ExecutionContext& /*executionContext*/) const override
  {
    return {.output_actions = {OutputActions{}}};
  }

  Result<> executeImpl(DataStructure& /*dataStructure*/, const Arguments& /*filterArgs*/, const PipelineFilter* /*pipelineNode*/, const MessageHandler& /*messageHandler*/,
                       const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const override
  {
    throw std::bad_alloc{};
  }
};
} // namespace

TEST_CASE("MemorySafety: IFilter::execute converts std::bad_alloc to a -272 error", "[MemorySafety]")
{
  MockOomFilter filter;
  DataStructure dataStructure;
  Arguments args;
  std::atomic_bool shouldCancel{false};

  IFilter::ExecuteResult result = filter.execute(dataStructure, args, nullptr, {}, shouldCancel, {});

  REQUIRE(result.result.invalid());
  REQUIRE(result.result.errors().size() == 1);
  REQUIRE(result.result.errors()[0].code == -272);
  REQUIRE(result.result.errors()[0].message.find("Mock OOM Filter") != std::string::npos);
}
