#pragma once

#include "simplnx/simplnx_export.hpp"

#include "simplnx/Common/Types.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"

#include <array>

namespace nx::core
{
class IDataStore;

/**
 * @enum WorkingMemoryMode
 * @brief Tells a caller how to size the scratch buffer of one piece of work.
 */
enum class WorkingMemoryMode : uint8
{
  Resident, ///< No store in the request is out of core; nothing is reserved and the caller uses its resident path.
  Reserved, ///< The reservation holds at least minimum_bytes; the caller rounds it to its own units and shrinks it.
  Fallback  ///< The grant was below minimum_bytes and has been released; the caller runs its fallback piece.
};

/**
 * @struct WorkingMemoryRequest
 * @brief Describes the scratch buffer that a caller would like to reserve.
 */
struct WorkingMemoryRequest
{
  std::array<const IDataStore*, 3> stores = {}; ///< Stores whose values the scratch buffer holds; nullptr entries are ignored.
  uint64 preferred_bytes = 0;                   ///< Scratch bytes the caller would like.
  uint64 minimum_bytes = 0;                     ///< Fewest reserved bytes the caller can use.
};

/**
 * @struct WorkingMemoryPlan
 * @brief Holds the outcome of PlanWorkingMemory() and, in Reserved mode, the reservation that backs the buffer.
 */
struct WorkingMemoryPlan
{
  WorkingMemoryMode mode = WorkingMemoryMode::Resident;           ///< How the caller sizes its scratch buffer.
  CacheMemoryBudgetManager::WorkingMemoryReservation reservation; ///< Holds at least minimum_bytes in Reserved mode; empty otherwise.
};

/**
 * @brief Decides whether a scratch buffer that holds values of out-of-core stores reserves working memory or runs a
 * fixed fallback piece.
 * @param request The stores whose values the buffer holds, and the preferred and minimum scratch bytes.
 * @return The mode and, in Reserved mode, the reservation.
 *
 * The rules apply in this order:
 * 1. No non-null store in the request is out of core: Resident. Nothing is reserved, and the budget is not called.
 * 2. minimum_bytes is 0 or preferred_bytes is below minimum_bytes: Fallback. The budget is not called.
 * 3. Otherwise the planner reserves preferred_bytes. A grant of at least minimum_bytes gives Reserved with the whole
 *    grant, which can be smaller than preferred_bytes.
 * 4. A smaller grant is released before the function returns: Fallback.
 *
 * The planner never fails. The caller turns the grant, `reservation.sizeBytes()`, into its own units (tuples, blocks
 * or slots) and shrinks the reservation to the bytes it uses. In Fallback mode the caller runs its own fallback piece
 * without a reservation. That piece has a fixed size that does not depend on the grant, and it must be small:
 * `AbstractDataStore::copyFrom()` falls back to a 1 MiB page.
 */
[[nodiscard]] SIMPLNX_EXPORT WorkingMemoryPlan PlanWorkingMemory(const WorkingMemoryRequest& request);
} // namespace nx::core
