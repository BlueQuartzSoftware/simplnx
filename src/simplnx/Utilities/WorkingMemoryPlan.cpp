#include "WorkingMemoryPlan.hpp"

#include "simplnx/DataStructure/IDataStore.hpp"

#include <algorithm>
#include <utility>

namespace nx::core
{
WorkingMemoryPlan PlanWorkingMemory(const WorkingMemoryRequest& request)
{
  const bool anyOutOfCore = std::ranges::any_of(request.stores, [](const IDataStore* store) { return store != nullptr && store->getStoreType() == IDataStore::StoreType::OutOfCore; });
  if(!anyOutOfCore)
  {
    return {};
  }

  WorkingMemoryPlan plan{.mode = WorkingMemoryMode::Fallback};
  if(request.minimum_bytes == 0 || request.preferred_bytes < request.minimum_bytes)
  {
    return plan;
  }

  auto reservation = CacheMemoryBudgetManager::Instance().reserveWorkingMemory(request.preferred_bytes);
  if(reservation.sizeBytes() >= request.minimum_bytes)
  {
    plan.mode = WorkingMemoryMode::Reserved;
    plan.reservation = std::move(reservation);
  }
  // A grant below the minimum is released when the local reservation goes out of scope.
  return plan;
}
} // namespace nx::core
