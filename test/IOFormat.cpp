#include <algorithm>
#include <catch2/catch.hpp>

#include "simplnx/Common/SimplnxConfig.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/IO/Generic/DataIOCollection.hpp"
#include "simplnx/DataStructure/IO/Generic/IDataIOManager.hpp"
#include "simplnx/DataStructure/IO/Generic/IExternalSort.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/Filter/Actions/CreateNeighborListAction.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/MemoryUtilities.hpp"

#include <array>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace nx::core;

TEST_CASE("Contains HDF5 IO Support", "IOTest")
{
  auto app = Application::GetOrCreateInstance();

  auto& ioCollection = app->getIOCollection();
  auto h5IO = ioCollection.getManager("HDF5");
  REQUIRE(h5IO != nullptr);
}

TEST_CASE("Memory Check", "IOTest")
{
  REQUIRE(memory_utilities::GetTotalMemory() > 0);
  const auto storage = memory_utilities::GetAvailableStorage();
  REQUIRE(storage.total > 0);
  REQUIRE(storage.free > 0);
}

// These tests verify DataStorageMode behavior when no OOC manager is registered.
// Every created store is therefore in memory. useOocData() still reports user intent.
// OOC builds cover disk-backed format selection in the OOC plugin tests.

TEST_CASE("Data Format: ForceInCore keeps useOocData false and stores in memory", "[IOTest][DataFormat]")
{
  auto app = Application::GetOrCreateInstance();
  unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceInCore, app->getPreferences()->value(Preferences::k_LargeDataSize_Key));

  // ForceInCore is the only mode for which OOC is "not in use".
  REQUIRE_FALSE(app->getPreferences()->useOocData());

  // CreateDataStore should produce an InMemory store regardless of size.
  DataStructure dataStructure;
  DataPath dp({"TestArray"});
  auto store = data_store_utilities::CreateDataStore<float32>(dataStructure, dp, {100, 100, 100}, {1});
  REQUIRE(store != nullptr);
  REQUIRE(store->getStoreType() == IDataStore::StoreType::InMemory);
}

TEST_CASE("Data Format: Adaptive and ForceOutOfCore report useOocData true", "[IOTest][DataFormat]")
{
  auto app = Application::GetOrCreateInstance();
  unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::Adaptive, app->getPreferences()->value(Preferences::k_LargeDataSize_Key));

  // OOC is "in use" for both size-driven and always-out-of-core intents.
  REQUIRE(app->getPreferences()->useOocData());

  app->getPreferences()->setDataStorageMode(DataStorageMode::ForceOutOfCore);
  REQUIRE(app->getPreferences()->useOocData());

  // With no OOC manager registered in this build, even ForceOutOfCore can only
  // produce an in-memory store — the resolver has no disk-backed format to return.
  DataStructure dataStructure;
  DataPath dp({"TestArray"});
  auto store = data_store_utilities::CreateDataStore<float32>(dataStructure, dp, {100, 100, 100}, {1});
  REQUIRE(store != nullptr);
  REQUIRE(store->getStoreType() == IDataStore::StoreType::InMemory);
}

TEST_CASE("Data Format: Cannot register IO manager with reserved InMemory name", "[IOTest][DataFormat]")
{
  // Create a dummy IDataIOManager subclass that returns k_InMemoryFormat
  class ReservedNameManager : public IDataIOManager
  {
  public:
    std::string formatName() const override
    {
      return std::string(Preferences::k_InMemoryFormat);
    }
  };

  auto& ioCollection = Application::GetOrCreateInstance()->getIOCollection();
  auto badManager = std::make_shared<ReservedNameManager>();
  auto addResult = ioCollection.addIOManager(badManager);
  SIMPLNX_RESULT_REQUIRE_INVALID(addResult);
}

TEST_CASE("Data Format: core factories reject null managers and retain in-memory fallback", "[IOTest][DataFormat]")
{
  class OtherManager : public IDataIOManager
  {
  public:
    std::string formatName() const override
    {
      return "OtherFormat";
    }
  };

  DataIOCollection collection;
  const Result<> nullResult = collection.addIOManager(nullptr);
  REQUIRE(nullResult.invalid());
  REQUIRE(nullResult.errors().size() == 1);
  REQUIRE(nullResult.errors().front().code == -6010);

  auto addIOManagerResult = collection.addIOManager(std::make_shared<OtherManager>());
  SIMPLNX_RESULT_REQUIRE_VALID(addIOManagerResult);

  const ShapeType tupleShape = {2, 3};
  const ShapeType componentShape = {2};
  auto inMemoryStore = collection.createDataStoreWithType<int32>(std::string(Preferences::k_InMemoryFormat), tupleShape, componentShape);
  REQUIRE(inMemoryStore != nullptr);
  CHECK(inMemoryStore->getDataType() == DataType::int32);
  CHECK(inMemoryStore->getStoreType() == IDataStore::StoreType::InMemory);
  CHECK(inMemoryStore->getTupleShape().copyDimensions() == tupleShape);
  CHECK(inMemoryStore->getComponentShape() == componentShape);
  inMemoryStore->setValue(7, 42);
  CHECK(inMemoryStore->getValue(7) == 42);

  auto fallbackStore = collection.createDataStoreWithType<int32>("UnknownFormat", tupleShape, componentShape);
  REQUIRE(fallbackStore != nullptr);
  CHECK(fallbackStore->getDataType() == DataType::int32);
  CHECK(fallbackStore->getStoreType() == IDataStore::StoreType::InMemory);
  CHECK(fallbackStore->getTupleShape().copyDimensions() == tupleShape);
  CHECK(fallbackStore->getComponentShape() == componentShape);
  fallbackStore->setValue(11, 84);
  CHECK(fallbackStore->getValue(11) == 84);

  auto fallbackListStore = collection.createListStoreWithType<int32>("UnknownFormat", tupleShape);
  REQUIRE(fallbackListStore != nullptr);
  CHECK_FALSE(fallbackListStore->isOutOfCore());
  CHECK(fallbackListStore->getTupleShape().copyDimensions() == tupleShape);
  fallbackListStore->setList(4, {3, 5, 8});
  CHECK((fallbackListStore->getList(4) == std::vector<int32>{3, 5, 8}));
}

TEST_CASE("Data Format: added setup functions run in order on each later collection", "[simplnx][IOTest][DataFormat]")
{
  const DataIOCollection existingCollection;
  const auto existingDisplayNames = existingCollection.getFormatDisplayNames();

  // The functions stay registered for the rest of the process. They hold the call log weakly, so they do nothing in
  // collections created after this test ends.
  auto callLog = std::make_shared<std::vector<std::string>>();
  // formatName must be a string literal: the function keeps the pointer.
  const auto addLoggingSetupFunction = [&callLog](const char* formatName) {
    DataIOCollection::AddSetupFunction([weakCallLog = std::weak_ptr<std::vector<std::string>>(callLog), formatName](DataIOCollection& collection) {
      const auto log = weakCallLog.lock();
      if(log == nullptr)
      {
        return;
      }
      const auto hasManager = [&collection](const std::string& name) { return std::ranges::any_of(collection, [&name](const auto& entry) { return entry.first == name; }); };
      const std::string name(formatName);
      log->push_back(hasManager(std::string(Preferences::k_InMemoryFormat)) && hasManager("HDF5") ? name : name + " before the built-in managers");
      collection.registerFormatDisplayName(name, name);
    });
  };
  addLoggingSetupFunction("SetupFunctionTest-First");
  addLoggingSetupFunction("SetupFunctionTest-Second");

  // Adding a function runs it on no collection, including those that already exist.
  CHECK(callLog->empty());
  CHECK(existingCollection.getFormatDisplayNames() == existingDisplayNames);

  const DataIOCollection newCollection;
  REQUIRE((*callLog == std::vector<std::string>{"SetupFunctionTest-First", "SetupFunctionTest-Second"}));
  const auto newDisplayNames = newCollection.getFormatDisplayNames();
  for(const std::string formatName : {"SetupFunctionTest-First", "SetupFunctionTest-Second"})
  {
    CHECK(std::ranges::find(newDisplayNames, std::make_pair(formatName, formatName)) != newDisplayNames.end());
  }
  CHECK(existingCollection.getFormatDisplayNames() == existingDisplayNames);
}

TEST_CASE("Data Format: NeighborList action retains an explicit InMemory format", "[IOTest][DataFormat]")
{
  const DataPath path({"Neighbors"});
  const CreateNeighborListAction action(DataType::int32, TupleShapeType({3}), path, std::string(Preferences::k_InMemoryFormat));

  const auto clonedAction = action.clone();
  const auto* clonedNeighborListActionPtr = dynamic_cast<const CreateNeighborListAction*>(clonedAction.get());
  REQUIRE(clonedNeighborListActionPtr != nullptr);
  CHECK(clonedNeighborListActionPtr->dataFormat() == Preferences::k_InMemoryFormat);

  DataStructure preflightDataStructure;
  auto applyResult2 = action.apply(preflightDataStructure, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applyResult2);
  NeighborList<int32>* preflightListPtr = nullptr;
  REQUIRE_NOTHROW(preflightListPtr = &preflightDataStructure.getDataRefAs<NeighborList<int32>>(path));
  REQUIRE(preflightListPtr != nullptr);
  CHECK(preflightListPtr->getIListStore()->getTupleShape().copyDimensions() == ShapeType{3});

  DataStructure executeDataStructure;
  auto applyResult = action.apply(executeDataStructure, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(applyResult);
  NeighborList<int32>* executeListPtr = nullptr;
  REQUIRE_NOTHROW(executeListPtr = &executeDataStructure.getDataRefAs<NeighborList<int32>>(path));
  REQUIRE(executeListPtr != nullptr);
  CHECK(executeListPtr->getDataType() == DataType::int32);
  CHECK_FALSE(executeListPtr->getIListStore()->isOutOfCore());
  CHECK(executeListPtr->getIListStore()->getTupleShape().copyDimensions() == ShapeType{3});
  executeListPtr->setList(1, {13, 21});
  CHECK((executeListPtr->getList(1) == std::vector<int32>{13, 21}));
}

TEST_CASE("Data Format: external-sort capability is optional and storage neutral", "[IOTest][ExternalSort]")
{
  class FakeExternalSort : public IExternalSort
  {
  public:
    Result<> append(uint64 recordCount, nonstd::span<const std::byte> records, const std::atomic_bool& shouldCancel, const ExternalSortProgressCallbackType& progressCallback) override
    {
      if(shouldCancel)
      {
        return MakeErrorResult(-7000, "cancelled");
      }
      m_appended_record_count += recordCount;
      m_last_batch_size = records.size();
      if(progressCallback)
      {
        progressCallback(recordCount, recordCount);
      }
      return {};
    }

    Result<> finish(const std::atomic_bool& shouldCancel, const ExternalSortProgressCallbackType& /*progressCallback*/) override
    {
      return shouldCancel ? MakeErrorResult(-7001, "cancelled") : Result<>{};
    }

    Result<uint64> read(uint64 /*recordOffset*/, uint64 recordCount, nonstd::span<std::byte> records, const std::atomic_bool& shouldCancel) const override
    {
      if(shouldCancel)
      {
        return MakeErrorResult<uint64>(-7002, "cancelled");
      }
      std::ranges::fill(records, std::byte{0x5A});
      return {recordCount};
    }

    uint64 recordCount() const override
    {
      return m_appended_record_count;
    }

    uint64 m_appended_record_count = 0;
    usize m_last_batch_size = 0;
  };

  class FakeExternalSortManager : public IDataIOManager
  {
  public:
    std::string formatName() const override
    {
      return "FakeExternalSort";
    }

    bool supportsExternalSort() const override
    {
      return true;
    }

    Result<std::unique_ptr<IExternalSort>> createExternalSort(const ExternalSortConfig& config) const override
    {
      if(config.record_size != 2 || config.max_records_per_batch != 3 || !config.compare)
      {
        return MakeErrorResult<std::unique_ptr<IExternalSort>>(-7004, "unexpected config");
      }
      return {std::make_unique<FakeExternalSort>()};
    }
  };

  DataIOCollection collection;
  REQUIRE_FALSE(collection.hasExternalSortCapability());

  auto addResult = collection.addIOManager(std::make_shared<FakeExternalSortManager>());
  SIMPLNX_RESULT_REQUIRE_VALID(addResult);
  REQUIRE(collection.hasExternalSortCapability());

  ExternalSortConfig config;
  config.record_size = 2;
  config.max_records_per_batch = 3;
  config.compare = [](nonstd::span<const std::byte> left, nonstd::span<const std::byte> right) {
    if(left[0] < right[0])
    {
      return -1;
    }
    return left[0] > right[0] ? 1 : 0;
  };

  auto sortResult = collection.createExternalSort(config);
  SIMPLNX_RESULT_REQUIRE_VALID(sortResult);
  auto sort = std::move(sortResult.value());

  const std::array<std::byte, 6> input = {std::byte{3}, std::byte{0}, std::byte{1}, std::byte{0}, std::byte{2}, std::byte{0}};
  const std::atomic_bool shouldCancel = false;
  uint64 reportedProgress = 0;
  auto sortAppendResult = sort->append(3, input, shouldCancel, [&reportedProgress](uint64 completed, uint64 total) {
    REQUIRE(completed == 3);
    REQUIRE(total == 3);
    reportedProgress = completed;
  });
  SIMPLNX_RESULT_REQUIRE_VALID(sortAppendResult);
  auto sortFinishResult = sort->finish(shouldCancel, {});
  SIMPLNX_RESULT_REQUIRE_VALID(sortFinishResult);

  std::array<std::byte, 6> output = {};
  auto readResult = sort->read(0, 3, output, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(readResult);
  REQUIRE(readResult.value() == 3);
  REQUIRE(reportedProgress == 3);
  REQUIRE(output.front() == std::byte{0x5A});
}

TEST_CASE("DataIOCollection: store finalization preserves diagnostics and stops at the first failure", "[simplnx][IOTest][DataIOCollection]")
{
  class Finalizer : public IDataIOManager
  {
  public:
    explicit Finalizer(std::string name)
    : m_Name(std::move(name))
    {
    }

    ~Finalizer() noexcept override = default;
    Finalizer(const Finalizer&) = delete;
    Finalizer(Finalizer&&) = delete;
    Finalizer& operator=(const Finalizer&) = delete;
    Finalizer& operator=(Finalizer&&) = delete;

    std::string formatName() const override
    {
      return m_Name;
    }

    Result<> onFinalizeStores([[maybe_unused]] DataStructure& dataStructure) override
    {
      ++m_Calls;
      return m_Outcome;
    }

    usize calls() const
    {
      return m_Calls;
    }

    void setOutcome(Result<> outcome)
    {
      m_Outcome = std::move(outcome);
    }

  private:
    std::string m_Name;
    usize m_Calls = 0;
    Result<> m_Outcome;
  };

  DataIOCollection collection;
  DataStructure data;
  auto first = std::make_shared<Finalizer>("A");
  auto second = std::make_shared<Finalizer>("B");
  auto last = std::make_shared<Finalizer>("C");
  for(const auto& manager : {first, second, last})
  {
    const auto added = collection.addIOManager(manager);
    SIMPLNX_RESULT_REQUIRE_VALID(added);
  }

  first->setOutcome(MakeWarningVoidResult(1, "first"));
  second->setOutcome(MergeResults(MakeWarningVoidResult(2, "second"), MakeErrorResult(-3, "close failed")));
  const auto failed = collection.finalizeStores(data);
  SIMPLNX_RESULT_REQUIRE_INVALID(failed);
  REQUIRE(failed.errors().size() == 1);
  CHECK(failed.errors().front().code == -3);
  CHECK(failed.errors().front().message == "close failed");
  REQUIRE(failed.warnings().size() == 2);
  CHECK(failed.warnings()[0].code == 1);
  CHECK(failed.warnings()[1].code == 2);
  CHECK(last->calls() == 0);

  second->setOutcome({});
  const auto retried = collection.finalizeStores(data);
  SIMPLNX_RESULT_REQUIRE_VALID(retried);
  REQUIRE(retried.warnings().size() == 1);
  CHECK(retried.warnings().front().code == 1);
  CHECK(first->calls() == 2);
  CHECK(second->calls() == 2);
  CHECK(last->calls() == 1);
}
