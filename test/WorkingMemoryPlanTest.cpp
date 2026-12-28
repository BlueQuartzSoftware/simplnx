#include "simplnx/Utilities/WorkingMemoryPlan.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"

#include <catch2/catch.hpp>

using namespace nx::core;

namespace
{
constexpr uint64 k_BudgetBytes = uint64{16} * 1024 * 1024;

/**
 * @class StoreTypeProbe
 * @brief Resident store that reports a configurable store type.
 */
class StoreTypeProbe final : public DataStore<int32>
{
public:
  explicit StoreTypeProbe(IDataStore::StoreType storeType)
  : DataStore<int32>(ShapeType{1}, ShapeType{1}, 0)
  , m_StoreType(storeType)
  {
  }

  ~StoreTypeProbe() noexcept override = default;
  StoreTypeProbe(const StoreTypeProbe&) = delete;
  StoreTypeProbe(StoreTypeProbe&&) = delete;
  StoreTypeProbe& operator=(const StoreTypeProbe&) = delete;
  StoreTypeProbe& operator=(StoreTypeProbe&&) = delete;

  IDataStore::StoreType getStoreType() const override
  {
    return m_StoreType;
  }

private:
  IDataStore::StoreType m_StoreType;
};

/**
 * @class BudgetFixture
 * @brief Sets a 16 MiB budget, leaves a chosen amount of working memory free and records any budget call.
 *
 * A pressure reservation takes all working memory except the free bytes. A cache entry then fills the rest of the
 * cache budget, so any working-memory reservation that grants bytes evicts it. Everything is restored on destruction.
 */
class BudgetFixture
{
public:
  explicit BudgetFixture(uint64 freeWorkingBytes)
  : m_Manager(CacheMemoryBudgetManager::Instance())
  , m_PreviousBudget(m_Manager.budgetBytes())
  , m_Pressure([this, freeWorkingBytes] {
    m_Manager.clear();
    m_Manager.setBudgetBytes(k_BudgetBytes);
    return m_Manager.reserveWorkingMemory(m_Manager.maximumWorkingMemoryBytes() - freeWorkingBytes);
  }())
  , m_InitialReservedBytes(m_Manager.reservedWorkingMemoryBytes())
  {
    m_Witness = m_Manager.allocate("WorkingMemoryPlanTest", "witness", m_Manager.effectiveCacheBudgetBytes(), [this]() { m_WitnessEvicted = true; }).first;
  }

  ~BudgetFixture() noexcept
  {
    m_Manager.release(m_Witness);
    m_Pressure = {};
    m_Manager.setBudgetBytes(m_PreviousBudget);
  }

  BudgetFixture(const BudgetFixture&) = delete;
  BudgetFixture(BudgetFixture&&) = delete;
  BudgetFixture& operator=(const BudgetFixture&) = delete;
  BudgetFixture& operator=(BudgetFixture&&) = delete;

  /**
   * @brief Returns the working-memory bytes reserved before the planner ran.
   */
  uint64 initialReservedBytes() const
  {
    return m_InitialReservedBytes;
  }

  /**
   * @brief Returns the working-memory bytes reserved now.
   */
  uint64 reservedBytes() const
  {
    return m_Manager.reservedWorkingMemoryBytes();
  }

  /**
   * @brief Tells if a working-memory reservation evicted the witness entry, which shows that the budget was called.
   */
  bool budgetCalled() const
  {
    return m_WitnessEvicted;
  }

private:
  CacheMemoryBudgetManager& m_Manager;
  uint64 m_PreviousBudget = 0;
  CacheMemoryBudgetManager::WorkingMemoryReservation m_Pressure;
  uint64 m_InitialReservedBytes = 0;
  CacheMemoryBudgetManager::AllocationHandleType m_Witness = 0;
  bool m_WitnessEvicted = false;
};
} // namespace

TEST_CASE("WorkingMemoryPlan reserves nothing when every store is resident", "[simplnx][WorkingMemoryPlan]")
{
  BudgetFixture budget(uint64{1024} * 1024);
  const StoreTypeProbe resident(IDataStore::StoreType::InMemory);
  const StoreTypeProbe empty(IDataStore::StoreType::Empty);
  WorkingMemoryRequest request{.preferred_bytes = 4096, .minimum_bytes = 1024};
  SECTION("Every store is null")
  {
  }
  SECTION("Resident stores next to null entries")
  {
    request.stores = {&resident, nullptr, &empty};
  }
  const WorkingMemoryPlan plan = PlanWorkingMemory(request);
  CHECK(plan.mode == WorkingMemoryMode::Resident);
  CHECK(plan.reservation.sizeBytes() == 0);
  CHECK(budget.reservedBytes() == budget.initialReservedBytes());
  CHECK_FALSE(budget.budgetCalled());
}

TEST_CASE("WorkingMemoryPlan falls back without a budget call when the request has no usable minimum", "[simplnx][WorkingMemoryPlan]")
{
  BudgetFixture budget(uint64{1024} * 1024);
  const StoreTypeProbe outOfCore(IDataStore::StoreType::OutOfCore);
  WorkingMemoryRequest request{.stores = {&outOfCore}};
  SECTION("The minimum is 0")
  {
    request.preferred_bytes = 4096;
    request.minimum_bytes = 0;
  }
  SECTION("The preferred bytes are below the minimum")
  {
    request.preferred_bytes = 1024;
    request.minimum_bytes = 1025;
  }
  const WorkingMemoryPlan plan = PlanWorkingMemory(request);
  CHECK(plan.mode == WorkingMemoryMode::Fallback);
  CHECK(plan.reservation.sizeBytes() == 0);
  CHECK(budget.reservedBytes() == budget.initialReservedBytes());
  CHECK_FALSE(budget.budgetCalled());
}

TEST_CASE("WorkingMemoryPlan keeps the whole grant at or above the minimum", "[simplnx][WorkingMemoryPlan]")
{
  constexpr uint64 k_Preferred = uint64{1024} * 1024;
  constexpr uint64 k_Minimum = 4096;
  uint64 freeBytes = 2 * k_Preferred;
  uint64 expectedGrant = k_Preferred;
  SECTION("Full grant")
  {
  }
  SECTION("Partial grant above the minimum is not rounded")
  {
    freeBytes = k_Minimum + 3;
    expectedGrant = k_Minimum + 3;
  }
  SECTION("Grant equal to the minimum")
  {
    freeBytes = k_Minimum;
    expectedGrant = k_Minimum;
  }
  BudgetFixture budget(freeBytes);
  const StoreTypeProbe outOfCore(IDataStore::StoreType::OutOfCore);
  {
    const WorkingMemoryPlan plan = PlanWorkingMemory({.stores = {&outOfCore}, .preferred_bytes = k_Preferred, .minimum_bytes = k_Minimum});
    CHECK(plan.mode == WorkingMemoryMode::Reserved);
    CHECK(plan.reservation.sizeBytes() == expectedGrant);
    CHECK(budget.reservedBytes() == budget.initialReservedBytes() + expectedGrant);
  }
  CHECK(budget.reservedBytes() == budget.initialReservedBytes());
}

TEST_CASE("WorkingMemoryPlan releases a grant below the minimum and falls back", "[simplnx][WorkingMemoryPlan]")
{
  constexpr uint64 k_Minimum = 4096;
  BudgetFixture budget(k_Minimum - 1);
  const StoreTypeProbe outOfCore(IDataStore::StoreType::OutOfCore);
  const WorkingMemoryPlan plan = PlanWorkingMemory({.stores = {&outOfCore}, .preferred_bytes = uint64{1024} * 1024, .minimum_bytes = k_Minimum});
  CHECK(plan.mode == WorkingMemoryMode::Fallback);
  CHECK(plan.reservation.sizeBytes() == 0);
  CHECK(budget.reservedBytes() == budget.initialReservedBytes());
  CHECK(budget.budgetCalled());
}

TEST_CASE("WorkingMemoryPlan reserves when only the output store is out of core", "[simplnx][WorkingMemoryPlan]")
{
  constexpr uint64 k_Preferred = 8192;
  BudgetFixture budget(uint64{1024} * 1024);
  const StoreTypeProbe input(IDataStore::StoreType::InMemory);
  const StoreTypeProbe output(IDataStore::StoreType::OutOfCore);
  const WorkingMemoryPlan plan = PlanWorkingMemory({.stores = {&input, nullptr, &output}, .preferred_bytes = k_Preferred, .minimum_bytes = 1024});
  CHECK(plan.mode == WorkingMemoryMode::Reserved);
  CHECK(plan.reservation.sizeBytes() == k_Preferred);
  CHECK(budget.reservedBytes() == budget.initialReservedBytes() + k_Preferred);
}
