#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/StaleFileError.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/AbstractListStore.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataObject.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/IListStore.hpp"
#include "simplnx/DataStructure/ListStore.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace nx::core;

namespace
{
/**
 * @enum FlushFailure
 * @brief Selects an exception from a custom flush operation.
 */
enum class FlushFailure
{
  None,      ///< Completes the operation.
  Standard,  ///< Throws a storage error with backing context.
  Stale,     ///< Throws a stale file error.
  Unknown,   ///< Throws a nonstandard exception.
  Allocation ///< Throws a simulated allocation failure.
};

/**
 * @brief Throws the selected exception while diagnostic memory remains available.
 * @param failure Selects the exception category.
 */
void ThrowFlushFailure(FlushFailure failure)
{
  switch(failure)
  {
  case FlushFailure::None:
    return;
  case FlushFailure::Standard:
    throw std::runtime_error("backing.h5:/values: injected flush failure");
  case FlushFailure::Stale:
    throw StaleFileError("source.h5", "LegacyObject", true);
  case FlushFailure::Unknown:
    throw 42;
  case FlushFailure::Allocation:
    throw std::bad_alloc{};
  }
}

/**
 * @class LegacyFlushStore
 * @brief Supplies a legacy numeric override for the checked default adapter.
 */
class LegacyFlushStore : public DataStore<int32>
{
public:
  /**
   * @brief Creates two initialized resident values.
   */
  LegacyFlushStore()
  : DataStore<int32>(ShapeType{2}, ShapeType{1}, int32{0})
  {
  }

  ~LegacyFlushStore() override = default;
  LegacyFlushStore(const LegacyFlushStore&) = default;
  LegacyFlushStore(LegacyFlushStore&&) = default;
  LegacyFlushStore& operator=(const LegacyFlushStore&) = delete;
  LegacyFlushStore& operator=(LegacyFlushStore&&) noexcept = default;

  /**
   * @brief Counts the legacy call and throws the selected exception.
   */
  void flush() const override
  {
    ++flush_calls;
    ThrowFlushFailure(failure);
  }

  FlushFailure failure = FlushFailure::None;
  mutable usize flush_calls = 0;
};

/**
 * @class ReportingFlushStore
 * @brief Supplies numeric diagnostics without calling the legacy operation.
 */
class ReportingFlushStore : public DataStore<int32>
{
public:
  /**
   * @brief Creates two initialized resident values.
   */
  ReportingFlushStore()
  : DataStore<int32>(ShapeType{2}, ShapeType{1}, int32{0})
  {
  }

  ~ReportingFlushStore() override = default;
  ReportingFlushStore(const ReportingFlushStore&) = default;
  ReportingFlushStore(ReportingFlushStore&&) noexcept = default;
  ReportingFlushStore& operator=(const ReportingFlushStore&) = delete;
  ReportingFlushStore& operator=(ReportingFlushStore&&) noexcept = default;

  /**
   * @brief Counts calls to the separate legacy operation.
   */
  void flush() const override
  {
    ++legacy_calls;
  }

  /**
   * @brief Counts the checked call and returns the selected diagnostics.
   * @return The configured result, including warnings.
   */
  [[nodiscard]] Result<> flushChecked() const override
  {
    ++checked_calls;
    return flush_result;
  }

  Result<> flush_result;
  mutable usize checked_calls = 0;
  mutable usize legacy_calls = 0;
};

/**
 * @class ReportingFlushListStore
 * @brief Supplies list diagnostics to a real NeighborList object.
 */
class ReportingFlushListStore : public ListStore<int32>
{
public:
  /**
   * @brief Creates two empty resident lists.
   */
  ReportingFlushListStore()
  : ListStore<int32>(ShapeType{2})
  {
  }

  ~ReportingFlushListStore() override = default;
  ReportingFlushListStore(const ReportingFlushListStore&) = default;
  ReportingFlushListStore(ReportingFlushListStore&&) noexcept = default;
  ReportingFlushListStore& operator=(const ReportingFlushListStore&) = delete;
  ReportingFlushListStore& operator=(ReportingFlushListStore&&) = delete;

  /**
   * @brief Counts the checked call and returns the selected diagnostics.
   * @return The configured result, including warnings.
   */
  [[nodiscard]] Result<> flushChecked() const override
  {
    ++checked_calls;
    return flush_result;
  }

  Result<> flush_result;
  mutable usize checked_calls = 0;
};

/**
 * @class LegacyFlushGroup
 * @brief Supplies a legacy object override for the DataObject default adapter.
 */
class LegacyFlushGroup : public DataGroup
{
public:
  /**
   * @brief Creates a named group with normal DataObject identity.
   * @param dataStructure Owns the group after insertion.
   * @param name Names the group.
   */
  LegacyFlushGroup(DataStructure& dataStructure, std::string name)
  : DataGroup(dataStructure, std::move(name))
  {
  }

  ~LegacyFlushGroup() override = default;
  LegacyFlushGroup(const LegacyFlushGroup&) = default;
  LegacyFlushGroup(LegacyFlushGroup&&) noexcept = default;
  LegacyFlushGroup& operator=(const LegacyFlushGroup&) = delete;
  LegacyFlushGroup& operator=(LegacyFlushGroup&&) = delete;

  /**
   * @brief Counts the legacy call and throws the selected exception.
   */
  void flush() const override
  {
    ++flush_calls;
    ThrowFlushFailure(failure);
  }

  FlushFailure failure = FlushFailure::None;
  mutable usize flush_calls = 0;
};

/**
 * @class ThrowingCheckedFlushGroup
 * @brief Bypasses the default adapter to exercise DataStructure failure handling.
 */
class ThrowingCheckedFlushGroup : public DataGroup
{
public:
  /**
   * @brief Creates a named group with normal DataObject identity.
   * @param dataStructure Owns the group after insertion.
   * @param name Names the group.
   */
  ThrowingCheckedFlushGroup(DataStructure& dataStructure, std::string name)
  : DataGroup(dataStructure, std::move(name))
  {
  }

  ~ThrowingCheckedFlushGroup() override = default;
  ThrowingCheckedFlushGroup(const ThrowingCheckedFlushGroup&) = default;
  ThrowingCheckedFlushGroup(ThrowingCheckedFlushGroup&&) noexcept = default;
  ThrowingCheckedFlushGroup& operator=(const ThrowingCheckedFlushGroup&) = delete;
  ThrowingCheckedFlushGroup& operator=(ThrowingCheckedFlushGroup&&) = delete;

  /**
   * @brief Counts the checked call and throws the selected exception.
   * @return The configured result when no exception is selected.
   */
  [[nodiscard]] Result<> flushChecked() const override
  {
    ++checked_calls;
    ThrowFlushFailure(failure);
    return flush_result;
  }

  FlushFailure failure = FlushFailure::None;
  Result<> flush_result;
  mutable usize checked_calls = 0;
};
} // namespace

TEST_CASE("CheckedFlush resident defaults succeed", "[simplnx][CheckedFlush]")
{
  DataStructure dataStructure;
  const DataStructure& constStructure = dataStructure;
  const auto emptyResult = constStructure.flushChecked();
  REQUIRE(emptyResult.valid());
  CHECK(emptyResult.warnings().empty());

  auto numericStore = std::make_shared<DataStore<int32>>(ShapeType{2}, ShapeType{1}, int32{7});
  auto listStore = std::make_shared<ListStore<int32>>(ShapeType{2});
  listStore->setList(0, std::vector<int32>{11, 13});
  const AbstractDataStore<int32>& constNumericStore = *numericStore;
  const IListStore& constListStore = *listStore;
  REQUIRE(constNumericStore.flushChecked().valid());
  REQUIRE(constListStore.flushChecked().valid());

  const DataStore<bool> boolStore(ShapeType{2}, ShapeType{1}, true);
  REQUIRE(boolStore.flushChecked().valid());
  const auto* groupPtr = DataGroup::Create(dataStructure, "Group");
  REQUIRE(groupPtr != nullptr);
  const auto* arrayPtr = DataArray<int32>::Create(dataStructure, "Values", numericStore, groupPtr->getId());
  const auto* listPtr = NeighborList<int32>::Create(dataStructure, "Neighbors", listStore, groupPtr->getId());
  REQUIRE(arrayPtr != nullptr);
  REQUIRE(listPtr != nullptr);
  REQUIRE(groupPtr->flushChecked().valid());
  REQUIRE(arrayPtr->flushChecked().valid());
  REQUIRE(listPtr->flushChecked().valid());

  const auto result = constStructure.flushChecked();
  REQUIRE(result.valid());
  CHECK(result.warnings().empty());
  CHECK(numericStore->getValue(0) == 7);
  CHECK(listStore->getList(0) == std::vector<int32>{11, 13});
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("CheckedFlush adapts legacy numeric exceptions", "[simplnx][CheckedFlush]")
{
  const auto [failure, expectedCode, detail] = GENERATE(Catch::Generators::table<FlushFailure, int32, const char*>({{FlushFailure::None, 0, ""},
                                                                                                                    {FlushFailure::Stale, -93800, "source.h5"},
                                                                                                                    {FlushFailure::Standard, -6070, "backing.h5:/values"},
                                                                                                                    {FlushFailure::Unknown, -6070, "unknown"},
                                                                                                                    {FlushFailure::Allocation, -272, "alloc"}}));
  DYNAMIC_SECTION("Exception category " << static_cast<int>(failure))
  {
    LegacyFlushStore store;
    store.failure = failure;
    const AbstractDataStore<int32>& abstractStore = store;
    Result<> result;
    REQUIRE_NOTHROW(result = abstractStore.flushChecked());
    CHECK(store.flush_calls == 1);
    CHECK(result.warnings().empty());
    if(expectedCode == 0)
    {
      REQUIRE(result.valid());
    }
    else
    {
      REQUIRE(result.invalid());
      REQUIRE(result.errors().size() == 1);
      CHECK(result.errors()[0].code == expectedCode);
      CHECK(result.errors()[0].message.find(detail) != std::string::npos);
    }
  }
}

TEST_CASE("CheckedFlush adapts legacy object exceptions", "[simplnx][CheckedFlush]")
{
  const auto [failure, expectedCode, detail] = GENERATE(Catch::Generators::table<FlushFailure, int32, const char*>({{FlushFailure::None, 0, ""},
                                                                                                                    {FlushFailure::Stale, -93800, "source.h5"},
                                                                                                                    {FlushFailure::Standard, -6070, "backing.h5:/values"},
                                                                                                                    {FlushFailure::Unknown, -6070, "unknown"},
                                                                                                                    {FlushFailure::Allocation, -272, "alloc"}}));
  DYNAMIC_SECTION("Exception category " << static_cast<int>(failure))
  {
    DataStructure dataStructure;
    auto object = std::make_shared<LegacyFlushGroup>(dataStructure, "LegacyObject");
    REQUIRE(dataStructure.insert(object, DataPath{}));
    object->failure = failure;
    const DataObject& abstractObject = *object;
    Result<> result;
    REQUIRE_NOTHROW(result = abstractObject.flushChecked());
    CHECK(object->flush_calls == 1);
    CHECK(result.warnings().empty());
    if(expectedCode == 0)
    {
      REQUIRE(result.valid());
    }
    else
    {
      REQUIRE(result.invalid());
      REQUIRE(result.errors().size() == 1);
      CHECK(result.errors()[0].code == expectedCode);
      CHECK(result.errors()[0].message.find(detail) != std::string::npos);
      CHECK(result.errors()[0].message.find("LegacyObject") != std::string::npos);
    }
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("CheckedFlush forwards numeric and list diagnostics once", "[simplnx][CheckedFlush]")
{
  const bool useList = GENERATE(false, true);
  const bool hasErrors = GENERATE(false, true);
  DYNAMIC_SECTION("List " << useList << ", errors " << hasErrors)
  {
    DataStructure dataStructure;
    auto numericStore = std::make_shared<ReportingFlushStore>();
    auto listStore = std::make_shared<ReportingFlushListStore>();
    const auto* arrayPtr = DataArray<int32>::Create(dataStructure, "Values", numericStore);
    const auto* listPtr = NeighborList<int32>::Create(dataStructure, "Neighbors", listStore);
    REQUIRE(arrayPtr != nullptr);
    REQUIRE(listPtr != nullptr);

    Result<> reportedResult;
    if(hasErrors)
    {
      reportedResult = MakeErrorResult(-19001, "backing.h5:/values: primary storage error");
      reportedResult.errors().push_back({-272, "backing.h5:/values: memory allocation failed during cleanup"});
    }
    reportedResult.warnings().push_back({19001, "backing.h5:/values: first storage warning"});
    reportedResult.warnings().push_back({19002, "backing.h5:/values: second storage warning"});
    numericStore->flush_result = reportedResult;
    listStore->flush_result = reportedResult;

    const DataObject& object = useList ? static_cast<const DataObject&>(*listPtr) : static_cast<const DataObject&>(*arrayPtr);
    const auto result = object.flushChecked();
    CHECK(numericStore->checked_calls == (useList ? 0 : 1));
    CHECK(listStore->checked_calls == (useList ? 1 : 0));
    CHECK(numericStore->legacy_calls == 0);
    CHECK(result.invalid() == hasErrors);
    REQUIRE(result.warnings().size() == 2);
    CHECK(result.warnings()[0].code == 19001);
    CHECK(result.warnings()[0].message.find("first storage warning") != std::string::npos);
    CHECK(result.warnings()[1].code == 19002);
    CHECK(result.warnings()[1].message.find("second storage warning") != std::string::npos);
    if(hasErrors)
    {
      REQUIRE(result.invalid());
      REQUIRE(result.errors().size() == 2);
      CHECK(result.errors()[0].code == -19001);
      CHECK(result.errors()[0].message.find("backing.h5:/values: primary storage error") != std::string::npos);
      CHECK(result.errors()[1].code == -272);
      CHECK(result.errors()[1].message.find("memory allocation failed during cleanup") != std::string::npos);
    }
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("CheckedFlush stops at the first failed object and keeps all of its paths", "[simplnx][CheckedFlush]")
{
  DataStructure dataStructure;
  const auto* firstParentPtr = DataGroup::Create(dataStructure, "First");
  const auto* secondParentPtr = DataGroup::Create(dataStructure, "Second");
  REQUIRE(firstParentPtr != nullptr);
  REQUIRE(secondParentPtr != nullptr);
  auto warningStore = std::make_shared<ReportingFlushStore>();
  warningStore->flush_result = MakeWarningVoidResult(19100, "earlier warning");
  const auto* warningArrayPtr = DataArray<int32>::Create(dataStructure, "Earlier", warningStore);
  REQUIRE(warningArrayPtr != nullptr);
  auto firstStore = std::make_shared<ReportingFlushStore>();
  firstStore->flush_result = MakeErrorResult(-19101, "backing.h5:/first: primary failure");
  firstStore->flush_result.errors().push_back({-272, "backing.h5:/first: memory allocation failed during cleanup"});
  firstStore->flush_result.warnings().push_back({19101, "first warning"});
  firstStore->flush_result.warnings().push_back({19102, "second warning"});
  const auto* firstArrayPtr = DataArray<int32>::Create(dataStructure, "Values", firstStore, firstParentPtr->getId());
  REQUIRE(firstArrayPtr != nullptr);
  REQUIRE(dataStructure.setAdditionalParent(firstArrayPtr->getId(), secondParentPtr->getId()));
  REQUIRE(firstArrayPtr->getDataPaths().size() == 2);
  REQUIRE(warningArrayPtr->getId() < firstArrayPtr->getId());

  auto laterStore = std::make_shared<ReportingFlushStore>();
  laterStore->flush_result = MakeErrorResult(-19103, "backing.h5:/later: later failure");
  laterStore->flush_result.warnings().push_back({19103, "later warning"});
  const auto* laterArrayPtr = DataArray<int32>::Create(dataStructure, "ALater", laterStore);
  REQUIRE(laterArrayPtr != nullptr);
  REQUIRE(firstArrayPtr->getId() < laterArrayPtr->getId());

  const DataStructure& constStructure = dataStructure;
  const auto result = constStructure.flushChecked();
  REQUIRE(result.invalid());
  CHECK(warningStore->checked_calls == 1);
  CHECK(firstStore->checked_calls == 1);
  // The first failure ends the traversal; later objects keep their unflushed state.
  CHECK(laterStore->checked_calls == 0);
  CHECK(warningStore->legacy_calls == 0);
  CHECK(firstStore->legacy_calls == 0);
  CHECK(laterStore->legacy_calls == 0);
  REQUIRE(result.errors().size() == 2);
  CHECK(result.errors()[0].code == -19101);
  CHECK(result.errors()[1].code == -272);
  for(usize errorIdx = 0; errorIdx < 2; ++errorIdx)
  {
    CHECK(result.errors()[errorIdx].message.find("backing.h5:/first") != std::string::npos);
    CHECK(result.errors()[errorIdx].message.find("First/Values") != std::string::npos);
    CHECK(result.errors()[errorIdx].message.find("Second/Values") != std::string::npos);
    CHECK(result.errors()[errorIdx].message.find(std::to_string(firstArrayPtr->getId())) != std::string::npos);
  }
  CHECK(result.errors()[0].message.find("primary failure") != std::string::npos);
  CHECK(result.errors()[1].message.find("memory allocation failed during cleanup") != std::string::npos);
  REQUIRE(result.warnings().size() == 3);
  CHECK(result.warnings()[0].code == 19100);
  CHECK(result.warnings()[0].message.find("earlier warning") != std::string::npos);
  CHECK(result.warnings()[0].message.find("Earlier") != std::string::npos);
  CHECK(result.warnings()[1].code == 19101);
  CHECK(result.warnings()[1].message.find("first warning") != std::string::npos);
  CHECK(result.warnings()[2].code == 19102);
  CHECK(result.warnings()[2].message.find("second warning") != std::string::npos);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("CheckedFlush forwarders preserve invalid results with no errors", "[simplnx][CheckedFlush]")
{
  const bool useList = GENERATE(false, true);
  DYNAMIC_SECTION("List " << useList)
  {
    DataStructure dataStructure;
    auto numericStore = std::make_shared<ReportingFlushStore>();
    auto listStore = std::make_shared<ReportingFlushListStore>();
    const auto* arrayPtr = DataArray<int32>::Create(dataStructure, "Values", numericStore);
    const auto* listPtr = NeighborList<int32>::Create(dataStructure, "Neighbors", listStore);
    REQUIRE(arrayPtr != nullptr);
    REQUIRE(listPtr != nullptr);
    Result<> emptyFailure;
    emptyFailure.expected = nonstd::make_unexpected(ErrorCollectionType{});
    emptyFailure.warnings().push_back({19501, "backing.h5:/values: retained warning"});
    REQUIRE(emptyFailure.invalid());
    REQUIRE(emptyFailure.errors().empty());
    numericStore->flush_result = emptyFailure;
    listStore->flush_result = emptyFailure;

    const DataObject& object = useList ? static_cast<const DataObject&>(*listPtr) : static_cast<const DataObject&>(*arrayPtr);
    const auto result = object.flushChecked();
    REQUIRE(result.invalid());
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors()[0].code == -6070);
    CHECK(result.errors()[0].message.find(useList ? "Neighbors" : "Values") != std::string::npos);
    REQUIRE(result.warnings().size() == 1);
    CHECK(result.warnings()[0].code == 19501);
    CHECK(result.warnings()[0].message.find("backing.h5:/values: retained warning") != std::string::npos);
    CHECK(numericStore->checked_calls == (useList ? 0 : 1));
    CHECK(listStore->checked_calls == (useList ? 1 : 0));
    CHECK(numericStore->legacy_calls == 0);
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("CheckedFlush traversal preserves invalid custom objects with no errors", "[simplnx][CheckedFlush]")
{
  DataStructure dataStructure;
  auto object = std::make_shared<ThrowingCheckedFlushGroup>(dataStructure, "EmptyFailure");
  object->flush_result.expected = nonstd::make_unexpected(ErrorCollectionType{});
  object->flush_result.warnings().push_back({19601, "empty failure warning"});
  REQUIRE(object->flush_result.invalid());
  REQUIRE(object->flush_result.errors().empty());
  REQUIRE(dataStructure.insert(object, DataPath{}));
  auto laterStore = std::make_shared<ReportingFlushStore>();
  laterStore->flush_result = MakeWarningVoidResult(19602, "later warning");
  const auto* laterArrayPtr = DataArray<int32>::Create(dataStructure, "Later", laterStore);
  REQUIRE(laterArrayPtr != nullptr);
  REQUIRE(object->getId() < laterArrayPtr->getId());

  const auto result = std::as_const(dataStructure).flushChecked();
  REQUIRE(result.invalid());
  REQUIRE(result.errors().size() == 1);
  CHECK(result.errors()[0].code == -6070);
  CHECK(result.errors()[0].message.find("EmptyFailure") != std::string::npos);
  CHECK(result.errors()[0].message.find(std::to_string(object->getId())) != std::string::npos);
  REQUIRE(result.warnings().size() == 1);
  CHECK(result.warnings()[0].code == 19601);
  CHECK(result.warnings()[0].message.find("empty failure warning") != std::string::npos);
  CHECK(object->checked_calls == 1);
  CHECK(laterStore->checked_calls == 0);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("CheckedFlush calls a shared store once for each distinct object", "[simplnx][CheckedFlush]")
{
  DataStructure dataStructure;
  auto store = std::make_shared<ReportingFlushStore>();
  store->flush_result = MakeWarningVoidResult(19201, "shared backing warning");
  REQUIRE(DataArray<int32>::Create(dataStructure, "First", store) != nullptr);
  REQUIRE(DataArray<int32>::Create(dataStructure, "Second", store) != nullptr);
  const auto result = std::as_const(dataStructure).flushChecked();
  REQUIRE(result.valid());
  CHECK(store->checked_calls == 2);
  CHECK(store->legacy_calls == 0);
  REQUIRE(result.warnings().size() == 2);
  CHECK(result.warnings()[0].code == 19201);
  CHECK(result.warnings()[1].code == 19201);
  CHECK(result.warnings()[0].message.find("shared backing warning") != std::string::npos);
  CHECK(result.warnings()[1].message.find("shared backing warning") != std::string::npos);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("CheckedFlush stops at the first failed object before custom checked exceptions", "[simplnx][CheckedFlush]")
{
  const auto [failure, expectedCode, detail] = GENERATE(Catch::Generators::table<FlushFailure, int32, const char*>(
      {{FlushFailure::Stale, -93800, "source.h5"}, {FlushFailure::Standard, -6070, "backing.h5:/values"}, {FlushFailure::Unknown, -6070, "unknown"}, {FlushFailure::Allocation, -272, "alloc"}}));
  DYNAMIC_SECTION("Exception category " << static_cast<int>(failure))
  {
    DataStructure dataStructure;
    auto firstStore = std::make_shared<ReportingFlushStore>();
    firstStore->flush_result = MakeErrorResult(-19301, "first ordinary failure");
    firstStore->flush_result.warnings().push_back({19301, "first warning"});
    const auto* firstArrayPtr = DataArray<int32>::Create(dataStructure, "First", firstStore);
    REQUIRE(firstArrayPtr != nullptr);
    auto throwingObject = std::make_shared<ThrowingCheckedFlushGroup>(dataStructure, "ThrowingObject");
    REQUIRE(dataStructure.insert(throwingObject, DataPath{}));
    throwingObject->failure = failure;
    auto laterStore = std::make_shared<ReportingFlushStore>();
    laterStore->flush_result = MakeErrorResult(-19302, "later ordinary failure");
    laterStore->flush_result.warnings().push_back({19302, "later warning"});
    const auto* laterArrayPtr = DataArray<int32>::Create(dataStructure, "Later", laterStore);
    REQUIRE(laterArrayPtr != nullptr);
    REQUIRE(firstArrayPtr->getId() < throwingObject->getId());
    REQUIRE(throwingObject->getId() < laterArrayPtr->getId());

    Result<> result;
    REQUIRE_NOTHROW(result = std::as_const(dataStructure).flushChecked());
    REQUIRE(result.invalid());
    CHECK(firstStore->checked_calls == 1);
    CHECK(throwingObject->checked_calls == 0);
    CHECK(laterStore->checked_calls == 0);
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors()[0].code == -19301);
    CHECK(result.errors()[0].message.find("first ordinary failure") != std::string::npos);
    REQUIRE(result.warnings().size() == 1);
    CHECK(result.warnings()[0].code == 19301);
    CHECK(result.warnings()[0].message.find("first warning") != std::string::npos);

    // With the ordinary failure repaired, the next flush stops at the throwing object instead.
    firstStore->flush_result = MakeWarningVoidResult(19303, "repaired warning");
    REQUIRE_NOTHROW(result = std::as_const(dataStructure).flushChecked());
    REQUIRE(result.invalid());
    CHECK(firstStore->checked_calls == 2);
    CHECK(throwingObject->checked_calls == 1);
    CHECK(laterStore->checked_calls == 0);
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors()[0].code == expectedCode);
    CHECK(result.errors()[0].message.find(detail) != std::string::npos);
    CHECK(result.errors()[0].message.find("ThrowingObject") != std::string::npos);
    CHECK(result.errors()[0].message.find(std::to_string(throwingObject->getId())) != std::string::npos);
    REQUIRE(result.warnings().size() == 1);
    CHECK(result.warnings()[0].code == 19303);
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("CheckedFlush reports a moved-from numeric store without changing object identity", "[simplnx][CheckedFlush]")
{
  DataStructure dataStructure;
  auto sourceStore = std::make_shared<DataStore<int32>>(ShapeType{2}, ShapeType{1}, int32{7});
  auto destinationStore = std::make_shared<DataStore<int32>>(ShapeType{2}, ShapeType{1}, int32{11});
  auto* sourcePtr = DataArray<int32>::Create(dataStructure, "Source", sourceStore);
  auto* destinationPtr = DataArray<int32>::Create(dataStructure, "Destination", destinationStore);
  REQUIRE(sourcePtr != nullptr);
  REQUIRE(destinationPtr != nullptr);
  const auto sourceId = sourcePtr->getId();
  const auto destinationId = destinationPtr->getId();

  *destinationPtr = std::move(*sourcePtr);
  REQUIRE(sourcePtr->getDataStore() == nullptr);
  REQUIRE(destinationPtr->getDataStore() == sourceStore.get());
  CHECK(sourcePtr->getId() == sourceId);
  CHECK(destinationPtr->getId() == destinationId);
  CHECK(dataStructure.getData(DataPath({"Source"})) == sourcePtr);
  CHECK(dataStructure.getData(DataPath({"Destination"})) == destinationPtr);
  const auto directResult = std::as_const(*sourcePtr).flushChecked();
  REQUIRE(directResult.invalid());
  REQUIRE_FALSE(directResult.errors().empty());
  CHECK(directResult.errors()[0].message.find("Source") != std::string::npos);
  const auto result = std::as_const(dataStructure).flushChecked();
  REQUIRE(result.invalid());
  REQUIRE(result.errors().size() == 1);
  CHECK(result.errors()[0].message.find("Source") != std::string::npos);
  CHECK(sourceStore->getValue(0) == 7);

  REQUIRE(sourcePtr->setDataStore(sourceStore).valid());
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("CheckedFlush reports a missing list store from the public setter", "[simplnx][CheckedFlush]")
{
  DataStructure dataStructure;
  auto store = std::make_shared<ListStore<int32>>(ShapeType{2});
  auto* listPtr = NeighborList<int32>::Create(dataStructure, "Neighbors", store);
  REQUIRE(listPtr != nullptr);
  listPtr->setStore(std::shared_ptr<AbstractListStore<int32>>{});
  REQUIRE(listPtr->getIListStore() == nullptr);
  const auto directResult = std::as_const(*listPtr).flushChecked();
  REQUIRE(directResult.invalid());
  REQUIRE_FALSE(directResult.errors().empty());
  CHECK(directResult.errors()[0].message.find("Neighbors") != std::string::npos);
  const auto result = std::as_const(dataStructure).flushChecked();
  REQUIRE(result.invalid());
  REQUIRE(result.errors().size() == 1);
  CHECK(result.errors()[0].message.find("Neighbors") != std::string::npos);

  listPtr->setStore(store);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("CheckedFlush preserves legacy void failure behavior", "[simplnx][CheckedFlush]")
{
  const auto failure = GENERATE(FlushFailure::Standard, FlushFailure::Unknown, FlushFailure::Allocation);
  DYNAMIC_SECTION("Exception category " << static_cast<int>(failure))
  {
    DataStructure dataStructure;
    auto firstStore = std::make_shared<LegacyFlushStore>();
    firstStore->failure = failure;
    auto laterStore = std::make_shared<ReportingFlushStore>();
    REQUIRE(DataArray<int32>::Create(dataStructure, "First", firstStore) != nullptr);
    REQUIRE(DataArray<int32>::Create(dataStructure, "Later", laterStore) != nullptr);
    const DataStructure& constStructure = dataStructure;
    switch(failure)
    {
    case FlushFailure::Standard:
      REQUIRE_THROWS_AS(constStructure.flush(), std::runtime_error);
      break;
    case FlushFailure::Unknown:
      REQUIRE_THROWS_AS(constStructure.flush(), int);
      break;
    case FlushFailure::Allocation:
      REQUIRE_THROWS_AS(constStructure.flush(), std::bad_alloc);
      break;
    case FlushFailure::Stale:
    case FlushFailure::None:
      FAIL("The legacy failure test requires an exception.");
    }
    CHECK(firstStore->flush_calls == 1);
    CHECK(laterStore->legacy_calls == 0);
    CHECK(laterStore->checked_calls == 0);
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("CheckedFlush leaves legacy success separate from checked overrides", "[simplnx][CheckedFlush]")
{
  DataStructure dataStructure;
  auto numericStore = std::make_shared<ReportingFlushStore>();
  numericStore->flush_result = MakeErrorResult(-19401, "checked numeric failure");
  auto listStore = std::make_shared<ReportingFlushListStore>();
  listStore->flush_result = MakeErrorResult(-19402, "checked list failure");
  REQUIRE(DataArray<int32>::Create(dataStructure, "Values", numericStore) != nullptr);
  REQUIRE(NeighborList<int32>::Create(dataStructure, "Neighbors", listStore) != nullptr);
  REQUIRE_NOTHROW(std::as_const(dataStructure).flush());
  CHECK(numericStore->legacy_calls == 1);
  CHECK(numericStore->checked_calls == 0);
  CHECK(listStore->checked_calls == 0);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
