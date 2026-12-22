#pragma once

#include "simplnx/simplnx_export.hpp"

#include "simplnx/Common/Types.hpp"

#include <chrono>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace nx::core
{
/**
 * @namespace nx::core
 * @brief Contains simplnx core types and functions.
 */

/**
 * @class CacheMemoryBudgetManager
 * @brief Coordinates one memory budget across registered cache subsystems.
 *
 * Cache subsystems register allocation size and recency with this singleton.
 * Direct entry eviction selects the globally oldest unpinned entry.
 * A delegated subsystem receives a non-blocking byte request and releases its
 * own entries later. Accounting can temporarily exceed the budget until that release.
 *
 * @note This budget covers only registered cache entries. It does not cap total
 * application memory, loaded in-memory arrays, temporary working buffers,
 * rendering allocations, or allocator-retained pages. Temporary algorithm
 * buffers may reserve cache headroom through WorkingMemoryReservation without
 * being reported as cache usage.
 *
 * Thread-safe: Cache registrations and working-memory reservations can be made
 * from any thread.
 *
 * Eviction callbacks and delegated handlers run under the manager mutex. They
 * can only update an atomic or a leaf mark queue. They must not re-enter this manager.
 */
class SIMPLNX_EXPORT CacheMemoryBudgetManager
{
private:
  struct WorkingMemoryReservationKey
  {
  };

public:
  /**
   * @brief Defines an opaque registration identifier.
   */
  using AllocationHandleType = uint64;

  /**
   * @struct AllocationOptions
   * @brief Specifies optional state for a new cache registration.
   */
  struct AllocationOptions
  {
    bool initially_pinned = false; ///< Excludes the entry from eviction until a matching unpin() call.
  };

  /**
   * @enum PinResult
   * @brief Identifies the result of a budget-aware pin attempt.
   */
  enum class PinResult
  {
    Success,       ///< The manager added the pin.
    UnknownHandle, ///< The allocation is not registered.
    BudgetExceeded ///< Unique pinned bytes cannot fit within the current budget.
  };

  /**
   * @brief Move-only reservation that returns algorithm working-memory
   * headroom to the cache budget manager on destruction.
   *
   * The reserved bytes are not cache entries and are not included in
   * usedBytes(). They reduce effectiveCacheBudgetBytes() while the token lives.
   */
  class SIMPLNX_EXPORT WorkingMemoryReservation
  {
  public:
    WorkingMemoryReservation() = default;
    WorkingMemoryReservation(WorkingMemoryReservationKey /*unused*/, CacheMemoryBudgetManager* manager, uint64 sizeBytes) noexcept;
    ~WorkingMemoryReservation() noexcept;

    WorkingMemoryReservation(const WorkingMemoryReservation&) = delete;
    WorkingMemoryReservation& operator=(const WorkingMemoryReservation&) = delete;
    WorkingMemoryReservation(WorkingMemoryReservation&& other) noexcept;
    WorkingMemoryReservation& operator=(WorkingMemoryReservation&& other) noexcept;

    /** @brief Returns the number of bytes granted to this reservation. */
    [[nodiscard]] uint64 sizeBytes() const noexcept;

    /** @brief Returns unused bytes to the cache budget while retaining @p sizeBytes in this reservation. */
    void shrinkTo(uint64 sizeBytes) noexcept;

  private:
    void release() noexcept;

    CacheMemoryBudgetManager* m_Manager = nullptr;
    uint64 m_SizeBytes = 0;
  };

  /**
   * @brief Callback invoked when an entry is evicted.
   *
   * The callback runs under the manager mutex. It must only mark state for
   * later removal. Manager calls, structural cache locks, and I/O can deadlock or block allocation.
   * Captured objects must remain valid until the registration is released or cleared.
   */
  using EvictionCallbackType = std::function<void()>;

  /**
   * @brief Names a non-blocking request to free retained cache bytes.
   *
   * The manager invokes this handler while holding its mutex. The handler must
   * record the request. It must not take subsystem locks, perform I/O, or call
   * this manager. The subsystem later calls release() to reconcile accounting.
   * The argument requests the minimum number of retained bytes to release.
   */
  using SubsystemEvictionHandlerType = std::function<void(uint64 bytesToFree)>;

  /**
   * @brief Registers or replaces a delegated eviction handler for a cache subsystem.
   * @param subsystem Identifies the cache subsystem.
   * @param handler Replaces the stored handler for subsystem.
   * @pre handler is valid.
   *
   * A subsystem without a handler uses per-entry eviction callbacks.
   * Captured objects must remain valid until replacement or the end of cache activity.
   */
  void registerSubsystem(const std::string& subsystem, SubsystemEvictionHandlerType handler);

  /**
   * @brief Returns the singleton instance.
   * @return Process-wide cache budget manager.
   */
  static CacheMemoryBudgetManager& Instance();

  /**
   * @brief Calculates the default cache budget.
   * @return Half of system RAM, with a 1-GiB floor and maxBudgetBytes() ceiling.
   */
  static uint64 DefaultBudgetBytes();

  /**
   * @brief Calculates the maximum permitted cache budget.
   * @return Budget that reserves operating-system and application headroom.
   *
   * cap = max( min(totalRAM - 6 GiB, 0.95 * totalRAM), 1 GiB )
   *
   * The 6-GiB reserve applies below approximately 120 GiB. The 95-percent limit
   * applies above that value. Unknown or very small memory uses the 1-GiB floor.
   */
  static uint64 MaxBudgetBytes();

  /**
   * @brief Registers an allocation and makes room under the shared budget.
   * @param subsystem Identifies the owning subsystem.
   * @param key Identifies the entry within its subsystem.
   * @param sizeBytes Specifies allocation size in bytes.
   * @param onEvict Marks the entry for deferred removal after direct eviction.
   * @return New handle and handles that direct entry eviction removed.
   *
   * A delegated handler can defer removal. In that case, this method registers
   * the new entry before the subsystem later calls release().
   * If no entry can be evicted, an allocation can temporarily exceed the budget.
   */
  std::pair<AllocationHandleType, std::vector<AllocationHandleType>> allocate(const std::string& subsystem, const std::string& key, uint64 sizeBytes, EvictionCallbackType onEvict);

  /**
   * @brief Registers an allocation with optional initial pin state.
   * @param subsystem Identifies the owning subsystem.
   * @param key Identifies the entry within its subsystem.
   *
   * @param[in] sizeBytes Allocation size in bytes.
   * @param onEvict Marks the entry for deferred removal after direct eviction.
   * @param options Specifies initial registration state.
   *
   * @return New handle and handles that direct entry eviction removed.
   * @note A pinned registration remains in usedBytes() but is not an eviction candidate.
   * @note An all-pinned cache can exceed the budget after this registration.
   */
  std::pair<AllocationHandleType, std::vector<AllocationHandleType>> allocate(const std::string& subsystem, const std::string& key, uint64 sizeBytes, EvictionCallbackType onEvict,
                                                                              const AllocationOptions& options);

  /**
   * @brief Registers a temporary pinned allocation if unique pinned bytes remain within the budget.
   * @param subsystem Identifies the requesting subsystem.
   * @param key Identifies the temporary allocation.
   * @param sizeBytes Specifies the reserved capacity in bytes.
   * @return New handle, or no value when pinned residency cannot admit the reservation.
   *
   * This method requests eviction before it registers the reservation.
   * A delegated subsystem can reconcile its accounting later.
   * The caller must call release() after the temporary allocation becomes inactive.
   */
  std::optional<AllocationHandleType> reservePinned(const std::string& subsystem, const std::string& key, uint64 sizeBytes);

  /**
   * @brief Marks a registered allocation as most recently used.
   * @param handle Identifies the allocation. An unknown handle has no effect.
   */
  void touch(AllocationHandleType handle);

  /**
   * @brief Increments the pin count for a registered allocation.
   * @param handle Identifies the allocation.
   * @return True if the handle exists.
   * @note The call updates recency.
   * Pinned entries remain registered but are not eviction candidates.
   */
  bool pin(AllocationHandleType handle);

  /**
   * @brief Pins an allocation if total unique pinned bytes remain within the budget.
   * @param handle Identifies the allocation.
   * @return Result that distinguishes budget rejection from an unknown handle.
   *
   * A nested pin does not add unique pinned bytes and succeeds for a valid handle.
   * The check and first pin use one manager lock to prevent concurrent over-admission.
   */
  PinResult pinWithinBudget(AllocationHandleType handle);

  /**
   * @brief Decrements the pin count for a registered allocation.
   * @param handle Identifies the allocation.
   * @return True if the handle exists. A zero pin count remains unchanged.
   *
   * @note The final matching call updates recency before the entry becomes an eviction candidate.
   */
  bool unpin(AllocationHandleType handle);

  /**
   * @brief Releases a registered allocation.
   * @param handle Identifies the allocation. An unknown handle has no effect.
   */
  void release(AllocationHandleType handle);

  /**
   * @brief Reserves temporary algorithm working memory against cache headroom.
   *
   * All active working-memory reservations together are limited to one quarter
   * of the configured cache budget. A request is partially granted when less
   * than the requested amount remains, and an exhausted or zero request returns
   * an empty reservation. Cache entries remain separately accounted by
   * usedBytes().
   */
  [[nodiscard]] WorkingMemoryReservation reserveWorkingMemory(uint64 requestedBytes);

  /**
   * @brief Reserves all requested working bytes when registered cache headroom is available.
   * @param requestedBytes Number of bytes to reserve.
   * @return Full token, or empty token on
   * failure.
   *
   * The request must fit the one-quarter working limit and remaining registered
   * cache headroom. This method does not request eviction.
   *
   * Direct eviction can defer
   * physical release beyond accounting removal.
   */
  [[nodiscard]] WorkingMemoryReservation tryReserveWorkingMemoryWithoutEviction(uint64 requestedBytes);

  /**
   * @brief Sets the cache memory budget in bytes, clamped to maxBudgetBytes().
   *
   * Only the upper bound is clamped. Tests can set a value below the 1-GiB
   * default floor. Existing entries are not evicted until a later allocation.
   * @param bytes Requested budget in bytes.
   * @return True if the requested value exceeded the cap and was reduced.
   */
  bool setBudgetBytes(uint64 bytes);

  /**
   * @brief Returns the current cache memory budget in bytes.
   * @return Current shared budget in bytes.
   */
  uint64 budgetBytes() const;

  /**
   * @brief Returns the total bytes currently registered by cache subsystems.
   * @return Registered cache bytes. Deferred subsystem requests remain included until release().
   */
  uint64 usedBytes() const;

  /** @brief Returns one quarter of the configured cache budget. */
  uint64 maximumWorkingMemoryBytes() const;

  /** @brief Returns bytes held by active algorithm working-memory reservations. */
  uint64 reservedWorkingMemoryBytes() const;

  /** @brief Returns cache capacity after active working-memory reservations. */
  uint64 effectiveCacheBudgetBytes() const;

  /**
   * @brief Returns bytes held by allocations with one or more pins.
   * @return Unique pinned allocation bytes. Nested pins do not duplicate the byte count.
   */
  uint64 pinnedBytes() const;

  /**
   * @brief Clears all tracked cache entries and resets cache used bytes to zero.
   * Active working-memory reservations remain valid and keep their headroom.
   *
   * This test utility does not invoke eviction callbacks, clear subsystem
   * handlers, reset the budget, or reuse allocation handles.
   */
  void clear();

  CacheMemoryBudgetManager(const CacheMemoryBudgetManager&) = delete;
  CacheMemoryBudgetManager(CacheMemoryBudgetManager&&) = delete;
  CacheMemoryBudgetManager& operator=(const CacheMemoryBudgetManager&) = delete;
  CacheMemoryBudgetManager& operator=(CacheMemoryBudgetManager&&) = delete;

private:
  CacheMemoryBudgetManager();
  ~CacheMemoryBudgetManager() = default;

  /**
   * @struct Entry
   * @brief Stores one cache registration, pin count, and direct-eviction callback.
   */
  struct Entry
  {
    std::string subsystem;
    std::string key;
    uint64 size_bytes = 0;
    uint64 pin_count = 0;
    std::chrono::steady_clock::time_point last_accessed;
    EvictionCallbackType on_evict;
  };

  /**
   * @brief Makes room for a new registration.
   * @param needed Required bytes for the new registration.
   * @return Handles removed through direct entry eviction.
   * @pre m_Mutex is held.
   *
   * Direct eviction removes globally oldest unpinned entries. A delegated handler
   * records one byte request and stops until its subsystem releases entries.
   * An all-pinned cache can exceed the
   * budget after the new registration.
   */
  std::vector<AllocationHandleType> makeRoom(uint64 needed);

  /** @brief Releases bytes held by a WorkingMemoryReservation. */
  void releaseWorkingMemory(uint64 sizeBytes) noexcept;

  /**
   * @brief Returns total physical system RAM in bytes (0 if it cannot be read).
   * @return Physical system RAM in bytes, or zero when detection fails.
   *
   * Delegates directly to the OS via Memory::GetTotalMemory(); it is not cached,
   * so do not call it on hot paths.
   */
  static uint64 TotalSystemRamBytes();

  mutable std::mutex m_Mutex;
  std::unordered_map<AllocationHandleType, Entry> m_Entries;
  std::unordered_map<std::string, SubsystemEvictionHandlerType> m_SubsystemHandlers;
  uint64 m_BudgetBytes = 0;
  uint64 m_UsedBytes = 0;
  uint64 m_PinnedBytes = 0;
  uint64 m_ReservedWorkingMemoryBytes = 0;
  AllocationHandleType m_NextHandle = 1;
};

} // namespace nx::core
