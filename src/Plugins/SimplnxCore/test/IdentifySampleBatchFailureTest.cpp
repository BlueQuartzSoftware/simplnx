#include "IdentifySampleBenchmarkUtilities.hpp"
#include "SimplnxCore/Filters/Algorithms/IdentifySample.hpp"

#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/IO/Generic/DataIOCollection.hpp"
#include "simplnx/DataStructure/IO/Generic/IDataIOManager.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/UnitTest/RequireValue.hpp"
#include "simplnx/Utilities/InMemoryTemporaryRecordStore.hpp"

#include <array>
#include <atomic>
#include <exception>
#include <new>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

using namespace nx::core;

namespace
{
using namespace identify_sample_benchmark_test;
constexpr usize k_X = 19;
constexpr usize k_Y = 11;
constexpr usize k_Z = 13;
constexpr int32 k_PrimaryCode = -77891;
constexpr int32 k_SecondaryCode = -77892;
constexpr int32 k_PrimaryWarning = -77893;
constexpr int32 k_SecondaryWarning = -77894;

/**
 * @enum FaultKind
 * @brief Selects a carrier without changing the actual failing operation.
 */
enum class FaultKind
{
  None,       ///< Leaves the selected operation unchanged.
  Result,     ///< Returns a distinct error and warning.
  Standard,   ///< Throws PlaneFailure with its original text and payload.
  Allocation, ///< Throws AllocationFailure with its original payload.
  Nonstandard ///< Throws a payload that does not derive from std::exception.
};
/**
 * @enum CopyPhase
 * @brief Identifies actual mask-copy phases in the first batch.
 */
enum class CopyPhase
{
  GatherRead, ///< Reads source values before any plane finishes.
  CommitRead, ///< Reads fresh source values before completed planes are written.
  CommitWrite ///< Writes source values with only the completed planes replaced.
};
/**
 * @enum CancelAt
 * @brief Selects independently witnessed cancellation sites.
 */
enum class CancelAt
{
  None,         ///< Leaves the cancellation flag clear.
  Pre,          ///< Sets cancellation before the target call.
  Gather,       ///< Sets cancellation in the Z=1 source read.
  BeforePlane,  ///< Sets cancellation in the selected plane's progress message.
  RecordWrite,  ///< Sets cancellation after a successful scratch write inside CCL.
  CommitRead,   ///< Sets cancellation in the first completed-prefix read.
  WithPrimary,  ///< Sets cancellation when the record read also fails.
  WithSecondary ///< Sets cancellation when publication also fails.
};
/**
 * @enum HandlerKind
 * @brief Distinguishes valid empty callbacks from Error-only throwing callbacks.
 */
enum class HandlerKind
{
  Empty,     ///< Requests an empty handler unless a progress control is armed.
  Capturing, ///< Counts ordinary messages without adding an Error failure.
  ErrorThrow ///< Throws from the Error-message branch.
};

/**
 * @class PlaneFailure
 * @brief Carries a test payload that must survive a lone standard exception.
 */
class PlaneFailure : public std::runtime_error
{
public:
  /**
   * @brief Stores the payload and chooses the primary or secondary error text.
   * @param value Exception payload; 101 selects the primary message.
   */
  explicit PlaneFailure(int value)
  : std::runtime_error(value == 101 ? "primary record payload 101" : "secondary copy payload 202")
  , payload(value)
  {
  }

  ~PlaneFailure() override = default;
  PlaneFailure(const PlaneFailure&) = default;
  PlaneFailure(PlaneFailure&&) = default;
  PlaneFailure& operator=(const PlaneFailure&) = default;
  PlaneFailure& operator=(PlaneFailure&&) = default;

  int payload;
};
/**
 * @class AllocationFailure
 * @brief Proves that allocation subclasses retain their payload on a lone failure.
 */
class AllocationFailure : public std::bad_alloc
{
public:
  /**
   * @brief Stores a payload that identifies the original allocation failure.
   * @param value Payload checked after the exception leaves the target call.
   */
  explicit AllocationFailure(int value)
  : payload(value)
  {
  }

  ~AllocationFailure() override = default;
  AllocationFailure(const AllocationFailure&) = default;
  AllocationFailure(AllocationFailure&&) = default;
  AllocationFailure& operator=(const AllocationFailure&) = default;
  AllocationFailure& operator=(AllocationFailure&&) = default;

  int payload;
};
/**
 * @struct NonstandardFailure
 * @brief Supplies a nonstandard exception with an independently checked payload.
 */
struct NonstandardFailure
{
  int payload;
};

/**
 * @brief Produces the selected error or exception at a witnessed test operation.
 * @param kind Chooses the Result or exception carrier.
 * @param primary True for the plane failure, false for its publication failure.
 * @return A distinct error and warning for a Result failure, otherwise a valid Result.
 * @throws PlaneFailure When kind selects a standard exception.
 * @throws AllocationFailure When kind selects an allocation exception.
 * @throws NonstandardFailure When kind selects a nonstandard exception.
 */
Result<> RaiseFault(FaultKind kind, bool primary)
{
  const int payload = primary ? 101 : 202;
  switch(kind)
  {
  case FaultKind::Result: {
    auto result = MakeErrorResult(primary ? k_PrimaryCode : k_SecondaryCode, primary ? "primary record Result" : "secondary copy Result");
    result.warnings().push_back({primary ? k_PrimaryWarning : k_SecondaryWarning, primary ? "primary warning" : "secondary warning"});
    return result;
  }
  case FaultKind::Standard:
    throw PlaneFailure(payload);
  case FaultKind::Allocation:
    throw AllocationFailure(payload);
  case FaultKind::Nonstandard:
    throw NonstandardFailure{payload};
  case FaultKind::None:
    return {};
  }
  return {};
}

/**
 * @struct FailureState
 * @brief Collects actual record/copy witnesses; all fixtures execute serially.
 * @note A null selected array tests identity filtering. State and any selected array outlive all installed callbacks and decorated stores.
 */
struct FailureState
{
  FaultKind primary = FaultKind::None;
  FaultKind secondary = FaultKind::None;
  CopyPhase secondary_phase = CopyPhase::CommitWrite;
  CancelAt cancel_at = CancelAt::None;
  usize primary_plane = 1;
  usize secondary_z = 1;
  bool message_primary = false;
  bool aggregate_failure = false;
  bool diagnostic_match = true;
  bool armed = false;
  bool primary_fired = false;
  bool secondary_fired = false;
  bool cancel_fired = false;
  usize aggregate_calls = 0;
  usize record_factories = 0;
  usize live_records = 0;
  usize record_reads = 0;
  usize record_writes = 0;
  usize reads = 0;
  usize writes = 0;
  usize successful_writes = 0;
  usize progress_calls = 0;
  usize error_calls = 0;
  const IDataArray* selected = nullptr;
  std::atomic_bool cancel = false;
};

/**
 * @class RecordDecorator
 * @brief Injects only from an actual CCL scratch read or successful scratch write.
 */
class RecordDecorator : public ITemporaryRecordStore
{
public:
  /**
   * @brief Takes ownership of the real scratch store and records its plane identity.
   * @param delegate Owns the validated resident record store.
   * @param state Receives operation counts and supplies faults; outlives this decorator.
   * @param plane Zero-based plane selected by actual record-provider creation order.
   */
  RecordDecorator(std::unique_ptr<ITemporaryRecordStore> delegate, FailureState& state, usize plane)
  : m_Delegate(std::move(delegate))
  , m_State(state)
  , m_Plane(plane)
  {
    ++m_State.live_records;
  }

  RecordDecorator(const RecordDecorator&) = delete;
  RecordDecorator(RecordDecorator&&) = delete;
  RecordDecorator& operator=(const RecordDecorator&) = delete;
  RecordDecorator& operator=(RecordDecorator&&) = delete;

  /**
   * @brief Marks the decorator as closed before its owned store is destroyed.
   */
  ~RecordDecorator() noexcept override
  {
    --m_State.live_records;
  }
  uint64 recordSize() const override
  {
    return m_Delegate->recordSize();
  }
  uint64 recordCount() const override
  {
    return m_Delegate->recordCount();
  }
  uint64 maxRecordsPerBatch() const override
  {
    return m_Delegate->maxRecordsPerBatch();
  }
  bool isReadOnly() const override
  {
    return m_Delegate->isReadOnly();
  }

  /**
   * @brief Delegates one CCL read or injects the selected primary carrier.
   * @param offset First scratch record.
   * @param count Number of requested records.
   * @param records Receives the record bytes.
   * @param cancel Cancellation flag passed to the real store.
   * @return Actual read result or the deliberate primary Result.
   * @throws PlaneFailure For the selected standard primary fault.
   * @throws AllocationFailure For the selected allocation primary fault.
   * @throws NonstandardFailure For the selected nonstandard primary fault.
   */
  Result<uint64> read(uint64 offset, uint64 count, nonstd::span<std::byte> records, const std::atomic_bool& cancel) const override
  {
    ++m_State.record_reads;
    if(!m_State.message_primary && m_Plane == m_State.primary_plane && m_State.primary != FaultKind::None && !m_State.primary_fired)
    {
      m_State.primary_fired = true;
      if(m_State.cancel_at == CancelAt::WithPrimary)
      {
        m_State.cancel = true;
        m_State.cancel_fired = true;
      }
      return ConvertResultTo<uint64>(RaiseFault(m_State.primary, true), 0);
    }
    return m_Delegate->read(offset, count, records, cancel);
  }

  /**
   * @brief Delegates a scratch write before setting the selected mid-CCL cancellation.
   * @param offset First scratch record.
   * @param count Number of records.
   * @param records Supplies the record bytes.
   * @param cancel Cancellation flag passed to the real store.
   * @return The real store's Result.
   */
  Result<> write(uint64 offset, uint64 count, nonstd::span<const std::byte> records, const std::atomic_bool& cancel) override
  {
    ++m_State.record_writes;
    auto result = m_Delegate->write(offset, count, records, cancel);
    if(result.valid() && m_Plane == m_State.primary_plane && m_State.cancel_at == CancelAt::RecordWrite)
    {
      // Cancel after a real flush, while the unchanged per-plane CCL is still active.
      m_State.cancel = true;
      m_State.cancel_fired = true;
    }
    return result;
  }
  /**
   * @brief Passes a fill to the real record store without adding a fault.
   * @param offset First record to fill.
   * @param count Number of records to fill.
   * @param record Supplies one complete record to repeat.
   * @param cancel Cancellation flag passed to the real store.
   * @return The real store's fill Result.
   */
  Result<> fill(uint64 offset, uint64 count, nonstd::span<const std::byte> record, const std::atomic_bool& cancel) override
  {
    return m_Delegate->fill(offset, count, record, cancel);
  }
  /**
   * @brief Passes a size change to the real record store without adding a fault.
   * @param count New logical record count.
   * @param cancel Cancellation flag passed to the real store.
   * @return The real store's resize Result.
   */
  Result<> resize(uint64 count, const std::atomic_bool& cancel) override
  {
    return m_Delegate->resize(count, cancel);
  }

private:
  std::unique_ptr<ITemporaryRecordStore> m_Delegate;
  FailureState& m_State;
  usize m_Plane;
};

/**
 * @class RecordManager
 * @brief Supplies real resident records behind a fault decorator for this one execution.
 */
class RecordManager : public IDataIOManager
{
public:
  /**
   * @brief Borrows the execution state used by all created record decorators.
   * @param state Receives provider counts and supplies faults; outlives this manager and its stores.
   */
  explicit RecordManager(FailureState& state)
  : m_State(state)
  {
  }

  ~RecordManager() override = default;
  RecordManager(const RecordManager&) = default;
  RecordManager(RecordManager&&) = default;
  RecordManager& operator=(const RecordManager&) = delete;
  RecordManager& operator=(RecordManager&&) = delete;

  std::string formatName() const override
  {
    return "IdentifySample test records";
  }
  bool supportsTemporaryRecordStore() const override
  {
    return true;
  }
  /**
   * @brief Creates the actual scratch owner, then assigns this plane's read/write decorator.
   * @param config Production CCL record configuration.
   * @return Decorated scratch store or its original creation error.
   */
  Result<std::unique_ptr<ITemporaryRecordStore>> createTemporaryRecordStore(const TemporaryRecordStoreConfig& config) const override
  {
    auto result = InMemoryTemporaryRecordStore::Create(config);
    if(result.invalid())
    {
      return ConvertInvalidResult<std::unique_ptr<ITemporaryRecordStore>>(std::move(result));
    }
    // With hole filling disabled, each plane creates exactly one equivalence store.
    const usize plane = m_State.record_factories++;
    return {std::unique_ptr<ITemporaryRecordStore>(new RecordDecorator(std::move(result.value()), m_State, plane))};
  }

private:
  FailureState& m_State;
};

/**
 * @class ScopedRecordManager
 * @brief Restores the exact first map entry after a serial, fixture-only execution.
 * @note Construct all fixtures and filter/pipeline objects before this scope. No unrelated factories may run inside it.
 */
class ScopedRecordManager
{
public:
  /**
   * @brief Replaces the first existing manager entry during one serial execution.
   * @param state Receives provider calls and supplies record faults; outlives this scope.
   * @pre The manager collection is nonempty and no concurrent factory activity occurs.
   */
  explicit ScopedRecordManager(FailureState& state)
  : m_Collection(data_store_utilities::GetIOCollection())
  , m_Entry(m_Collection.begin())
  , m_Original(m_Entry->second)
  , m_Replacement(std::make_shared<RecordManager>(state))
  {
    m_Entry->second = m_Replacement;
  }
  /**
   * @brief Restores the exact saved manager shared pointer.
   */
  ~ScopedRecordManager() noexcept
  {
    m_Entry->second = m_Original;
  }
  ScopedRecordManager(const ScopedRecordManager&) = delete;
  ScopedRecordManager(ScopedRecordManager&&) = delete;
  ScopedRecordManager& operator=(const ScopedRecordManager&) = delete;
  ScopedRecordManager& operator=(ScopedRecordManager&&) = delete;
  /**
   * @brief Checks that capability selection starts with this scope's record manager.
   * @return True when the first collection entry still owns the installed manager.
   */
  bool selected() const
  {
    return m_Collection.begin()->second == m_Replacement;
  }

private:
  DataIOCollection& m_Collection;
  DataIOCollection::iterator m_Entry;
  std::shared_ptr<IDataIOManager> m_Original;
  std::shared_ptr<IDataIOManager> m_Replacement;
};

/**
 * @class MaskStore
 * @brief Adds phase-aware faults to real resident mask copies after setup.
 * @tparam T Bool or UInt8 mask element type.
 */
template <class T>
class MaskStore : public DataStore<T>
{
public:
  /**
   * @brief Creates the small resident mask and borrows its transfer/fault state.
   * @param state Supplies faults only after setup arms the store; outlives this store.
   */
  explicit MaskStore(FailureState& state)
  : DataStore<T>(ShapeType{k_Z, k_Y, k_X}, ShapeType{1}, std::optional<T>{})
  , m_State(state)
  {
  }

  ~MaskStore() override = default;
  MaskStore(const MaskStore&) = default;
  MaskStore(MaskStore&&) = default;
  MaskStore& operator=(const MaskStore&) = delete;
  MaskStore& operator=(MaskStore&&) = delete;

  /**
   * @brief Reads the mask or injects a witnessed gather/prefix-read fault.
   * @param start First flat mask value.
   * @param values Receives the requested values.
   * @return Real read Result or deliberate publication Result.
   * @throws PlaneFailure For the selected standard copy fault.
   * @throws AllocationFailure For the selected allocation copy fault.
   * @throws NonstandardFailure For the selected nonstandard copy fault.
   */
  Result<> copyIntoBuffer(usize start, nonstd::span<T> values) const override
  {
    if(m_State.armed)
    {
      ++m_State.reads;
      const usize z = start / (k_X * k_Y);
      const bool gather = m_State.record_factories == 0 && !m_State.primary_fired;
      const CopyPhase phase = gather ? CopyPhase::GatherRead : CopyPhase::CommitRead;
      if((gather && m_State.cancel_at == CancelAt::Gather && z == 1) || (!gather && m_State.cancel_at == CancelAt::CommitRead && z == 0))
      {
        m_State.cancel = true;
        m_State.cancel_fired = true;
      }
      if(m_State.secondary != FaultKind::None && phase == m_State.secondary_phase && z == m_State.secondary_z && !m_State.secondary_fired)
      {
        m_State.secondary_fired = true;
        if(m_State.cancel_at == CancelAt::WithSecondary)
        {
          m_State.cancel = true;
          m_State.cancel_fired = true;
        }
        return RaiseFault(m_State.secondary, false);
      }
    }
    return DataStore<T>::copyIntoBuffer(start, values);
  }
  /**
   * @brief Writes a mask prefix or fails before the selected Z write.
   * @param start First flat mask value.
   * @param values Supplies the replacement values.
   * @return Real write Result or deliberate publication Result.
   * @throws PlaneFailure For the selected standard copy fault.
   * @throws AllocationFailure For the selected allocation copy fault.
   * @throws NonstandardFailure For the selected nonstandard copy fault.
   */
  Result<> copyFromBuffer(usize start, nonstd::span<const T> values) override
  {
    if(m_State.armed)
    {
      ++m_State.writes;
      const usize z = start / (k_X * k_Y);
      if(m_State.secondary != FaultKind::None && m_State.secondary_phase == CopyPhase::CommitWrite && z == m_State.secondary_z && !m_State.secondary_fired)
      {
        m_State.secondary_fired = true;
        if(m_State.cancel_at == CancelAt::WithSecondary)
        {
          m_State.cancel = true;
          m_State.cancel_fired = true;
        }
        return RaiseFault(m_State.secondary, false);
      }
    }
    auto result = DataStore<T>::copyFromBuffer(start, values);
    if(m_State.armed && result.valid())
    {
      ++m_State.successful_writes;
    }
    return result;
  }

private:
  FailureState& m_State;
};

/**
 * @brief Places the removable island at Z=0 so an early successful write is visible.
 * @param x Selects the alternating rectangle position for this YZ plane.
 * @param y First coordinate within the plane.
 * @param z Second coordinate within the plane.
 * @return True for the unfilled rectangle or the separate Z=0 island.
 */
bool FailureInput(usize x, usize y, usize z)
{
  return identify_sample_batch_test::ExpectedValue(y, z, x, false) || (y == 0 && z == 0);
}

/**
 * @brief Initializes the independent early-island fixture before faults are armed.
 * @tparam T Bool or UInt8 mask type.
 * @param store Reports real mask transfers during execution.
 * @return Geometry and initialized mask.
 */
template <class T>
DataStructure CreateFailureFixture(const std::shared_ptr<MaskStore<T>>& store)
{
  auto data = identify_sample_batch_test::CreateFixture<T>(2, k_X, store);
  std::array<T, k_X * k_Y> xy{};
  for(usize z = 0; z < k_Z; ++z)
  {
    for(usize y = 0; y < k_Y; ++y)
    {
      for(usize x = 0; x < k_X; ++x)
      {
        xy[y * k_X + x] = static_cast<T>(FailureInput(x, y, z));
      }
    }
    const auto result = store->copyFromBuffer(z * xy.size(), nonstd::span<const T>(xy.data(), xy.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }
  return data;
}

/**
 * @brief Compares all cells against only the completed X and successful Z prefixes.
 * @tparam T Bool or UInt8 mask element type.
 * @param data Contains the output mask after the fault controls are disarmed.
 * @param completedPlanes Number of fully classified X planes, starting at zero.
 * @param successfulZ Number of committed Z slices, starting at zero.
 */
template <class T>
void RequirePrefix(const DataStructure& data, usize completedPlanes, usize successfulZ)
{
  REQUIRE_NOTHROW(data.getDataRefAs<DataArray<T>>(identify_sample_batch_test::k_MaskPath));
  const auto& store = data.getDataRefAs<DataArray<T>>(identify_sample_batch_test::k_MaskPath).getDataStoreRef();
  std::array<T, k_X * k_Y> xy{};
  for(usize z = 0; z < k_Z; ++z)
  {
    const auto result = store.copyIntoBuffer(z * xy.size(), nonstd::span<T>(xy.data(), xy.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    for(usize y = 0; y < k_Y; ++y)
    {
      for(usize x = 0; x < k_X; ++x)
      {
        const bool expected = x < completedPlanes && z < successfulZ ? identify_sample_batch_test::ExpectedValue(y, z, x, false) : FailureInput(x, y, z);
        INFO("xyz=" << x << ',' << y << ',' << z << " completed=" << completedPlanes << " successful Z=" << successfulZ);
        REQUIRE(xy[y * k_X + x] == static_cast<T>(expected));
      }
    }
  }
  unit_test::CheckArraysInheritTupleDims(data);
}

/**
 * @brief Selects unfilled YZ classification for the terminal-failure fixtures.
 * @return Slice-by-slice YZ inputs using the fixture geometry and mask paths, with hole filling disabled.
 */
IdentifySampleInputValues Inputs()
{
  IdentifySampleInputValues inputs{};
  inputs.fill_holes = false;
  inputs.input_image_geometry_path = identify_sample_batch_test::k_ImagePath;
  inputs.mask_array_path = identify_sample_batch_test::k_MaskPath;
  inputs.slice_by_slice = true;
  inputs.slice_by_slice_plane_index = 2;
  return inputs;
}

/**
 * @brief Builds an empty, observing, or deliberately failing message callback.
 * @param state Records progress calls and the selected message/cancel event.
 * @param handler Chooses how Error messages behave.
 * @return Callback with a lifetime bounded by state.
 */
IFilter::MessageHandler Messages(FailureState& state, HandlerKind handler)
{
  if(handler == HandlerKind::Empty && !state.message_primary && state.cancel_at != CancelAt::BeforePlane)
  {
    return {};
  }
  return IFilter::MessageHandler{[&state, handler](const IFilter::Message& message) {
    if(message.type == IFilter::Message::Type::Error)
    {
      ++state.error_calls;
      if(handler == HandlerKind::ErrorThrow)
      {
        throw PlaneFailure(303);
      }
    }
    if(message.type == IFilter::Message::Type::Progress && message.message.starts_with("Identifying Sample Slices: "))
    {
      ++state.progress_calls;
      if(message.message == fmt::format("Identifying Sample Slices: {}/{}", state.primary_plane, k_X))
      {
        if(state.cancel_at == CancelAt::BeforePlane)
        {
          state.cancel = true;
          state.cancel_fired = true;
        }
        if(state.message_primary && state.primary != FaultKind::None)
        {
          state.primary_fired = true;
          (void)RaiseFault(state.primary, true);
        }
      }
    }
  }};
}

/**
 * @brief Fails only the selected mask's guarded diagnostic assembly.
 * @param context Points to its FailureState.
 * @param mask Identifies the algorithm input at the real assembly boundary.
 * @throws AllocationFailure When this exact guard is armed.
 */
void FailDiagnostic(void* context, const IDataArray* mask)
{
  auto& state = *static_cast<FailureState*>(context);
  if(mask == state.selected)
  {
    ++state.aggregate_calls;
    if(state.aggregate_failure)
    {
      throw AllocationFailure(404);
    }
  }
}

/**
 * @struct Outcome
 * @brief Captures a lone exception without losing its concrete payload.
 */
struct Outcome
{
  std::optional<Result<>> result;
  FaultKind thrown = FaultKind::None;
  int payload = 0;
};

/**
 * @brief Captures only the test's concrete failure classes; unrelated exceptions remain visible.
 * @tparam Callable Callable returning the algorithm Result.
 * @param callable Performs one target execution.
 * @return Original Result or the selected exception type and payload.
 */
template <class Callable>
Outcome CaptureOutcome(Callable&& callable)
{
  Outcome outcome;
  try
  {
    outcome.result.emplace(std::forward<Callable>(callable)());
  } catch(const AllocationFailure& error)
  {
    outcome.thrown = FaultKind::Allocation;
    outcome.payload = error.payload;
  } catch(const PlaneFailure& error)
  {
    outcome.thrown = FaultKind::Standard;
    outcome.payload = error.payload;
  } catch(const NonstandardFailure& error)
  {
    outcome.thrown = FaultKind::Nonstandard;
    outcome.payload = error.payload;
  }
  return outcome;
}

/**
 * @brief Requires every observed owner, transfer, and reservation scope to be closed.
 * @param counts Final observations for the selected mask after the target call ends.
 */
void RequireReleased(const LogicalCounters& counts)
{
  REQUIRE_FALSE(counts.invalid);
  REQUIRE_FALSE(counts.invalid_extra_accounting);
  REQUIRE(counts.active == 0);
  REQUIRE(counts.plane_live == 0);
  REQUIRE(counts.xy_live == 0);
  REQUIRE(counts.extra_live_bytes == 0);
  REQUIRE(counts.extra_retained_bytes == 0);
  REQUIRE(counts.allocation_events == counts.release_events);
  REQUIRE(counts.extra_allocation_count == counts.extra_release_count);
  REQUIRE(counts.extra_retain_count == counts.extra_reservation_release_count);
}

/**
 * @brief Executes one failure fixture with a full first batch and returns its original carrier.
 * @tparam T Bool or UInt8 mask type.
 * @param state Supplies faults and records actual operation witnesses.
 * @param handler Selects the independent callback condition.
 * @param completedPlanes Expected completed X prefix.
 * @param successfulZ Expected successful publication Z prefix.
 * @return Result or concrete lone exception payload.
 */
template <class T>
Outcome RunFailure(FailureState& state, HandlerKind handler, usize completedPlanes, usize successfulZ)
{
  const identify_sample_batch_test::ScopedPreferenceRestore restorePreferences;
  const unit_test::PreferencesSentinel resident(DataStorageMode::ForceInCore, 1);
  auto store = std::make_shared<MaskStore<T>>(state);
  DataStructure data = CreateFailureFixture<T>(store);
  REQUIRE_NOTHROW(data.getDataRefAs<DataArray<T>>(identify_sample_batch_test::k_MaskPath));
  auto& mask = data.getDataRefAs<DataArray<T>>(identify_sample_batch_test::k_MaskPath);
  state.selected = state.diagnostic_match ? &mask : nullptr;
  auto inputs = Inputs();
  auto messages = Messages(state, handler);
  IdentifySampleCCL algorithm(data, messages, state.cancel, &inputs);
  LogicalCounters counts;
  counts.selected = &mask;
  auto& budget = CacheMemoryBudgetManager::Instance();
  REQUIRE(budget.reservedWorkingMemoryBytes() == 0);
  const BudgetRestore restoreBudget;
  REQUIRE_FALSE(budget.setBudgetBytes(4ULL * 1024 * 1024));
  const auto occupied = budget.reserveWorkingMemory(budget.maximumWorkingMemoryBytes() - 7 * k_Y * k_Z * sizeof(T));
  REQUIRE(occupied.sizeBytes() == budget.maximumWorkingMemoryBytes() - 7 * k_Y * k_Z * sizeof(T));
  auto& collection = data_store_utilities::GetIOCollection();
  REQUIRE(collection.begin() != collection.end());
  const auto originalManager = collection.begin()->second;
  Outcome outcome;
  {
    const auto oldObserver = SetIdentifySampleSliceObserverForTesting({.context = &counts, .callback = &LogicalCounters::Observe});
    const auto restoreObserver = MakeScopeGuard([&]() noexcept { (void)SetIdentifySampleSliceObserverForTesting(oldObserver); });
    REQUIRE(oldObserver.callback == nullptr);
    const auto oldDiagnostic = SetIdentifySampleDiagnosticControlForTesting({.context = &state, .before_aggregate = &FailDiagnostic});
    const auto restoreDiagnostic = MakeScopeGuard([&]() noexcept { (void)SetIdentifySampleDiagnosticControlForTesting(oldDiagnostic); });
    REQUIRE(oldDiagnostic.before_aggregate == nullptr);
    const ScopedRecordManager overrideManager(state);
    REQUIRE(overrideManager.selected());
    state.armed = true;
    const auto disarm = MakeScopeGuard([&]() noexcept { state.armed = false; });
    if(state.cancel_at == CancelAt::Pre)
    {
      state.cancel = true;
      state.cancel_fired = true;
    }
    outcome = CaptureOutcome([&] { return algorithm(); });
  }
  REQUIRE(collection.begin()->second == originalManager);
  REQUIRE(mask.getDataStore() == store.get());
  REQUIRE(budget.reservedWorkingMemoryBytes() == occupied.sizeBytes());
  RequireReleased(counts);
  REQUIRE(state.live_records == 0);
  REQUIRE(state.error_calls == 0);
  REQUIRE(state.successful_writes == successfulZ);
  if(state.cancel_at == CancelAt::Pre)
  {
    REQUIRE(counts.allocation_events == 0);
    REQUIRE(counts.extra_request_count == 0);
    REQUIRE(counts.batch_count == 0);
    REQUIRE(state.reads == 0);
    REQUIRE(state.writes == 0);
  }
  else
  {
    REQUIRE(counts.batch_count == 1);
    REQUIRE(counts.maximum_batch_width == 8);
    REQUIRE(counts.extra_peak_bytes == 7 * k_Y * k_Z * sizeof(T));
  }
  RequirePrefix<T>(data, completedPlanes, successfulZ);
  return outcome;
}

/**
 * @brief Maps the scoped fault carrier to the established filter error code.
 * @param kind Selects a returned, standard, allocation, or nonstandard failure.
 * @param primary True for the plane failure, false for the publication failure.
 * @return Original Result code, -272 for allocation failure, or -2 for another exception.
 * @pre kind is not FaultKind::None.
 */
int32 ExpectedCode(FaultKind kind, bool primary)
{
  if(kind == FaultKind::Result)
  {
    return primary ? k_PrimaryCode : k_SecondaryCode;
  }
  return kind == FaultKind::Allocation ? -272 : -2;
}

/**
 * @brief Checks original returned diagnostics and original standard-exception text.
 * @param error Diagnostic returned by the target call.
 * @param kind Identifies the configured failure carrier.
 * @param primary True for the plane failure, false for the publication failure.
 */
void RequireOriginalError(const Error& error, FaultKind kind, bool primary)
{
  REQUIRE(error.code == ExpectedCode(kind, primary));
  if(kind == FaultKind::Result)
  {
    REQUIRE(error.message == (primary ? "primary record Result" : "secondary copy Result"));
  }
  else
  {
    REQUIRE(error.message.find("Mask") != std::string::npos);
    if(kind == FaultKind::Standard)
    {
      REQUIRE(error.message.find(primary ? "primary record payload 101" : "secondary copy payload 202") != std::string::npos);
    }
  }
}

/**
 * @brief Checks both ordered carriers, unchanged warnings, exact locations, and operation witnesses.
 * @param outcome Holds the returned combined Result.
 * @param state Records the configured faults and the actual operations that reached them.
 */
void RequireDual(const Outcome& outcome, const FailureState& state)
{
  REQUIRE(outcome.thrown == FaultKind::None);
  const auto& result = unit_test::RequireValue(outcome.result);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == 2);
  RequireOriginalError(result.errors()[0], state.primary, true);
  RequireOriginalError(result.errors()[1], state.secondary, false);
  const usize warningCount = static_cast<usize>(state.primary == FaultKind::Result) + static_cast<usize>(state.secondary == FaultKind::Result);
  REQUIRE(result.warnings().size() == warningCount);
  usize warning = 0;
  if(state.primary == FaultKind::Result)
  {
    REQUIRE(result.warnings()[warning].code == k_PrimaryWarning);
    REQUIRE(result.warnings()[warning++].message == "primary warning");
  }
  else
  {
    const auto& message = result.errors()[0].message;
    REQUIRE(message.find(state.message_primary ? "reporting plane" : "classifying plane") != std::string::npos);
    REQUIRE(message.find("plane 1") != std::string::npos);
  }
  if(state.secondary == FaultKind::Result)
  {
    REQUIRE(result.warnings()[warning].code == k_SecondaryWarning);
    REQUIRE(result.warnings()[warning].message == "secondary warning");
  }
  else
  {
    const auto& message = result.errors()[1].message;
    REQUIRE(message.find(state.secondary_phase == CopyPhase::CommitRead ? "reading completed prefix" : "writing completed prefix") != std::string::npos);
    REQUIRE(message.find(fmt::format("starting at plane 0 with 1 planes at Z {}", state.secondary_z)) != std::string::npos);
  }
  REQUIRE(state.primary_fired);
  REQUIRE(state.secondary_fired);
  REQUIRE(state.aggregate_calls == static_cast<usize>(state.diagnostic_match));
  REQUIRE(state.record_factories == (state.message_primary ? 1 : 2));
  REQUIRE(state.record_reads >= 1);
  REQUIRE(state.reads == k_Z + state.secondary_z + 1);
  REQUIRE(state.writes == state.secondary_z + static_cast<usize>(state.secondary_phase == CopyPhase::CommitWrite));
}
} // namespace

TEST_CASE("IdentifySample batch retains both terminal failures in primary order", "[.IdentifySampleObservation][.IdentifySampleBatchFailures]")
{
  unit_test::LoadPlugins();
  const auto primary = GENERATE(FaultKind::Result, FaultKind::Standard, FaultKind::Allocation, FaultKind::Nonstandard);
  const auto secondary = GENERATE(FaultKind::Result, FaultKind::Standard, FaultKind::Allocation, FaultKind::Nonstandard);
  const auto phase = GENERATE(CopyPhase::CommitRead, CopyPhase::CommitWrite);
  const auto handler = GENERATE(HandlerKind::Empty, HandlerKind::Capturing, HandlerKind::ErrorThrow);
  const bool useBool = GENERATE(false, true);
  DYNAMIC_SECTION("primary=" << static_cast<int>(primary) << " secondary=" << static_cast<int>(secondary) << " phase=" << static_cast<int>(phase) << " handler=" << static_cast<int>(handler)
                             << " Bool=" << useBool)
  {
    FailureState state;
    state.primary = primary;
    state.secondary = secondary;
    state.secondary_phase = phase;
    const auto outcome = useBool ? RunFailure<bool>(state, handler, 1, 1) : RunFailure<uint8>(state, handler, 1, 1);
    RequireDual(outcome, state);
  }
}

TEST_CASE("IdentifySample batch captures a progress callback failure before publication", "[.IdentifySampleObservation][.IdentifySampleBatchFailures]")
{
  unit_test::LoadPlugins();
  const auto primary = GENERATE(FaultKind::Standard, FaultKind::Allocation, FaultKind::Nonstandard);
  const auto secondary = GENERATE(FaultKind::Result, FaultKind::Standard, FaultKind::Allocation);
  FailureState state;
  state.message_primary = true;
  state.primary = primary;
  state.secondary = secondary;
  const auto outcome = RunFailure<uint8>(state, HandlerKind::ErrorThrow, 1, 1);
  RequireDual(outcome, state);
  REQUIRE(state.progress_calls == 2);
}

TEST_CASE("IdentifySample batch preserves lone plane failures and skips an empty prefix", "[.IdentifySampleObservation][.IdentifySampleBatchFailures]")
{
  unit_test::LoadPlugins();
  const auto kind = GENERATE(FaultKind::Result, FaultKind::Standard, FaultKind::Allocation, FaultKind::Nonstandard);
  const usize plane = GENERATE(usize{0}, usize{1});
  const bool useBool = GENERATE(false, true);
  FailureState state;
  state.primary = kind;
  state.primary_plane = plane;
  const auto outcome = useBool ? RunFailure<bool>(state, HandlerKind::Empty, plane, plane == 0 ? 0 : k_Z) : RunFailure<uint8>(state, HandlerKind::Empty, plane, plane == 0 ? 0 : k_Z);
  REQUIRE(state.primary_fired);
  REQUIRE_FALSE(state.secondary_fired);
  REQUIRE(state.record_factories == plane + 1);
  REQUIRE(state.aggregate_calls == 0);
  REQUIRE(state.reads == (plane == 0 ? k_Z : 2 * k_Z));
  REQUIRE(state.writes == (plane == 0 ? 0 : k_Z));
  if(kind == FaultKind::Result)
  {
    const auto& result = unit_test::RequireValue(outcome.result);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    RequireOriginalError(result.errors()[0], kind, true);
    REQUIRE(result.warnings().size() == 1);
    REQUIRE(result.warnings()[0].code == k_PrimaryWarning);
    REQUIRE(result.warnings()[0].message == "primary warning");
  }
  else
  {
    REQUIRE_FALSE(outcome.result.has_value());
    REQUIRE(outcome.thrown == kind);
    REQUIRE(outcome.payload == 101);
  }
}

TEST_CASE("IdentifySample batch preserves lone gather and commit exceptions", "[.IdentifySampleObservation][.IdentifySampleBatchFailures]")
{
  unit_test::LoadPlugins();
  const auto phase = GENERATE(CopyPhase::GatherRead, CopyPhase::CommitRead, CopyPhase::CommitWrite);
  const auto kind = GENERATE(FaultKind::Standard, FaultKind::Allocation, FaultKind::Nonstandard);
  FailureState state;
  state.secondary = kind;
  state.secondary_phase = phase;
  state.secondary_z = 0;
  const auto outcome = RunFailure<uint8>(state, HandlerKind::Empty, phase == CopyPhase::GatherRead ? 0 : 8, 0);
  REQUIRE_FALSE(outcome.result.has_value());
  REQUIRE(outcome.thrown == kind);
  REQUIRE(outcome.payload == 202);
  REQUIRE(state.secondary_fired);
  REQUIRE_FALSE(state.primary_fired);
  REQUIRE(state.aggregate_calls == 0);
  REQUIRE(state.record_factories == (phase == CopyPhase::GatherRead ? 0 : 8));
  REQUIRE(state.reads == (phase == CopyPhase::GatherRead ? 1 : k_Z + 1));
  REQUIRE(state.writes == static_cast<usize>(phase == CopyPhase::CommitWrite));
}

TEST_CASE("IdentifySample batch preserves primary when diagnostic assembly fails", "[.IdentifySampleObservation][.IdentifySampleBatchFailures]")
{
  unit_test::LoadPlugins();
  const auto primary = GENERATE(FaultKind::Result, FaultKind::Standard, FaultKind::Allocation, FaultKind::Nonstandard);
  const auto secondary = GENERATE(FaultKind::Result, FaultKind::Standard, FaultKind::Allocation);
  const auto handler = GENERATE(HandlerKind::Empty, HandlerKind::ErrorThrow);
  FailureState state;
  state.primary = primary;
  state.secondary = secondary;
  state.aggregate_failure = true;
  const auto outcome = RunFailure<uint8>(state, handler, 1, 1);
  REQUIRE(state.primary_fired);
  REQUIRE(state.secondary_fired);
  REQUIRE(state.aggregate_calls == 1);
  REQUIRE(state.record_factories == 2);
  REQUIRE(state.reads == k_Z + 2);
  REQUIRE(state.writes == 2);
  if(primary == FaultKind::Result)
  {
    const auto& result = unit_test::RequireValue(outcome.result);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    RequireOriginalError(result.errors()[0], primary, true);
    REQUIRE(result.warnings().size() == 1);
    REQUIRE(result.warnings()[0].code == k_PrimaryWarning);
    REQUIRE(result.warnings()[0].message == "primary warning");
  }
  else
  {
    REQUIRE_FALSE(outcome.result.has_value());
    REQUIRE(outcome.thrown == primary);
    REQUIRE(outcome.payload == 101);
  }
}

TEST_CASE("IdentifySample batch cancellation publishes only completed planes", "[.IdentifySampleObservation][.IdentifySampleBatchFailures]")
{
  unit_test::LoadPlugins();
  const auto point = GENERATE(CancelAt::Pre, CancelAt::Gather, CancelAt::BeforePlane, CancelAt::RecordWrite, CancelAt::CommitRead);
  const bool useBool = GENERATE(false, true);
  const usize completedBeforeCommit = point == CancelAt::BeforePlane || point == CancelAt::RecordWrite ? 1 : 0;
  const usize completed = point == CancelAt::CommitRead ? 8 : completedBeforeCommit;
  FailureState state;
  state.cancel_at = point;
  const auto outcome =
      useBool ? RunFailure<bool>(state, HandlerKind::Capturing, completed, completed == 0 ? 0 : k_Z) : RunFailure<uint8>(state, HandlerKind::Capturing, completed, completed == 0 ? 0 : k_Z);
  REQUIRE(state.cancel_fired);
  SIMPLNX_RESULT_REQUIRE_VALID(unit_test::RequireValue(outcome.result));
  REQUIRE(state.aggregate_calls == 0);
  REQUIRE_FALSE(state.primary_fired);
  REQUIRE_FALSE(state.secondary_fired);
  REQUIRE(state.record_factories == (point == CancelAt::RecordWrite ? 2 : completed));
  if(point == CancelAt::Gather)
  {
    // Cancellation set by the Z=1 read must stop before another gather read.
    REQUIRE(state.reads == 2);
    REQUIRE(state.writes == 0);
  }
  if(point == CancelAt::RecordWrite)
  {
    REQUIRE(state.record_writes == 2);
  }
}

TEST_CASE("IdentifySample batch failures take precedence over cancellation", "[.IdentifySampleObservation][.IdentifySampleBatchFailures]")
{
  unit_test::LoadPlugins();
  const auto cancelAt = GENERATE(CancelAt::WithPrimary, CancelAt::WithSecondary);
  FailureState state;
  state.primary = FaultKind::Result;
  state.secondary = FaultKind::Standard;
  state.cancel_at = cancelAt;
  const auto outcome = RunFailure<uint8>(state, HandlerKind::Empty, 1, 1);
  REQUIRE(state.cancel_fired);
  RequireDual(outcome, state);
}

TEST_CASE("IdentifySample lone progress failure still publishes the completed prefix", "[.IdentifySampleObservation][.IdentifySampleBatchFailures]")
{
  unit_test::LoadPlugins();
  const auto kind = GENERATE(FaultKind::Standard, FaultKind::Allocation, FaultKind::Nonstandard);
  const usize plane = GENERATE(usize{0}, usize{1});
  FailureState state;
  state.primary = kind;
  state.message_primary = true;
  state.primary_plane = plane;
  const auto outcome = RunFailure<uint8>(state, HandlerKind::Capturing, plane, plane == 0 ? 0 : k_Z);
  REQUIRE(state.primary_fired);
  REQUIRE_FALSE(outcome.result.has_value());
  REQUIRE(outcome.thrown == kind);
  REQUIRE(outcome.payload == 101);
  REQUIRE(state.record_factories == plane);
  REQUIRE(state.progress_calls == plane + 1);
  REQUIRE(state.aggregate_calls == 0);
}

TEST_CASE("IdentifySample cancellation cannot hide a lone publication failure", "[.IdentifySampleObservation][.IdentifySampleBatchFailures]")
{
  unit_test::LoadPlugins();
  const auto kind = GENERATE(FaultKind::Result, FaultKind::Standard, FaultKind::Allocation, FaultKind::Nonstandard);
  FailureState state;
  state.secondary = kind;
  state.secondary_phase = CopyPhase::CommitWrite;
  state.cancel_at = CancelAt::CommitRead;
  const auto outcome = RunFailure<uint8>(state, HandlerKind::Empty, 8, 1);
  REQUIRE(state.cancel_fired);
  REQUIRE(state.secondary_fired);
  REQUIRE_FALSE(state.primary_fired);
  REQUIRE(state.record_factories == 8);
  REQUIRE(state.aggregate_calls == 0);
  REQUIRE(state.reads == k_Z + 2);
  REQUIRE(state.writes == 2);
  if(kind == FaultKind::Result)
  {
    const auto& result = unit_test::RequireValue(outcome.result);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    RequireOriginalError(result.errors()[0], kind, false);
    REQUIRE(result.warnings().size() == 1);
    REQUIRE(result.warnings()[0].code == k_SecondaryWarning);
    REQUIRE(result.warnings()[0].message == "secondary warning");
  }
  else
  {
    REQUIRE_FALSE(outcome.result.has_value());
    REQUIRE(outcome.thrown == kind);
    REQUIRE(outcome.payload == 202);
  }
}

namespace
{
/**
 * @struct AllocationControl
 * @brief Selects the real extra-allocation call to fail, after its reservation exists.
 * @note These fixtures use one-byte mask values, so requested values also give the required byte count.
 */
struct AllocationControl
{
  const IDataArray* selected = nullptr;
  usize calls = 0;
  usize fail_on = 1;
  usize last_values = 0;
  uint64 occupied = 0;
  bool reservation_missing = false;

  /**
   * @brief Checks the real reservation before failing the selected extra allocation.
   * @param context Points to the live AllocationControl for this execution.
   * @param mask Identifies the array passed by the algorithm.
   * @param values Number of extra mask values about to be allocated.
   * @throws AllocationFailure When the matching array reaches failOn.
   */
  static void Before(void* context, const IDataArray* mask, usize values)
  {
    auto& control = *static_cast<AllocationControl*>(context);
    if(mask != control.selected)
    {
      return;
    }
    ++control.calls;
    control.last_values = values;
    control.reservation_missing = control.reservation_missing || CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes() != control.occupied + values;
    if(control.calls == control.fail_on)
    {
      throw AllocationFailure(505);
    }
  }
};

/**
 * @struct OwnerObservations
 * @brief Checks actual manager state at both extra-owner and token release observations.
 */
struct OwnerObservations
{
  LogicalCounters counts;
  uint64 occupied = 0;
  bool invalid_order = false;

  /**
   * @brief Checks release order against live manager bytes, then records the logical event.
   * @param context Points to the live OwnerObservations for this execution.
   * @param mask Identifies the array that produced the event.
   * @param event Identifies a transfer, owner, or reservation boundary.
   * @param values Number of elements, bytes, or planes as defined by event.
   * @param elementBytes Converts values to bytes; admission and width events use one.
   * @param success Reports transfer completion; lifetime events require true.
   */
  static void Observe(void* context, const IDataArray* mask, IdentifySampleSliceEventForTesting event, usize values, usize elementBytes, bool success) noexcept
  {
    auto& observation = *static_cast<OwnerObservations*>(context);
    if(mask != observation.counts.selected)
    {
      return;
    }
    const uint64 reserved = CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes();
    if(event == IdentifySampleSliceEventForTesting::ExtraPlanesReleased)
    {
      observation.invalid_order = observation.invalid_order || reserved != observation.occupied + values * elementBytes;
    }
    if(event == IdentifySampleSliceEventForTesting::ExtraReservationReleased)
    {
      observation.invalid_order = observation.invalid_order || reserved != observation.occupied || observation.counts.extra_live_bytes != 0;
    }
    LogicalCounters::Observe(&observation.counts, mask, event, values, elementBytes, success);
  }
};

/**
 * @brief Verifies the reservation and actual-owner order on early and later allocation failures.
 * @tparam T Bool or UInt8 mask type.
 * @param failOn One-based real extra-allocation call to fail.
 * @param matchIdentity True to arm the selected mask; false to prove identity filtering.
 * @param hasHeadroom True to admit eight planes; false to prove the hook is skipped.
 */
template <class T>
void CheckAllocationFailure(usize failOn, bool matchIdentity, bool hasHeadroom = true)
{
  static_assert(sizeof(T) == 1);
  const identify_sample_batch_test::ScopedPreferenceRestore restorePreferences;
  const unit_test::PreferencesSentinel resident(DataStorageMode::ForceInCore, 1);
  FailureState state;
  auto store = std::make_shared<MaskStore<T>>(state);
  DataStructure data = CreateFailureFixture<T>(store);
  REQUIRE_NOTHROW(data.getDataRefAs<DataArray<T>>(identify_sample_batch_test::k_MaskPath));
  auto& mask = data.getDataRefAs<DataArray<T>>(identify_sample_batch_test::k_MaskPath);
  auto inputs = Inputs();
  const IFilter::MessageHandler messages;
  IdentifySampleCCL algorithm(data, messages, state.cancel, &inputs);
  AllocationControl control;
  control.selected = matchIdentity ? &mask : nullptr;
  control.fail_on = failOn;
  OwnerObservations observations;
  observations.counts.selected = &mask;
  auto& budget = CacheMemoryBudgetManager::Instance();
  REQUIRE(budget.reservedWorkingMemoryBytes() == 0);
  const BudgetRestore restoreBudget;
  REQUIRE_FALSE(budget.setBudgetBytes(4ULL * 1024 * 1024));
  const uint64 extraBytes = hasHeadroom ? 7 * k_Y * k_Z * sizeof(T) : 0;
  auto occupied = budget.reserveWorkingMemory(budget.maximumWorkingMemoryBytes() - extraBytes);
  REQUIRE(occupied.sizeBytes() == budget.maximumWorkingMemoryBytes() - extraBytes);
  observations.occupied = occupied.sizeBytes();
  control.occupied = occupied.sizeBytes();
  Outcome outcome;
  {
    const auto old = SetIdentifySampleExtraAllocationControlForTesting({.context = &control, .before_allocate = &AllocationControl::Before});
    const auto restore = MakeScopeGuard([&]() noexcept { (void)SetIdentifySampleExtraAllocationControlForTesting(old); });
    REQUIRE(old.before_allocate == nullptr);
    const auto oldObserver = SetIdentifySampleSliceObserverForTesting({.context = &observations, .callback = &OwnerObservations::Observe});
    const auto restoreObserver = MakeScopeGuard([&]() noexcept { (void)SetIdentifySampleSliceObserverForTesting(oldObserver); });
    REQUIRE(oldObserver.callback == nullptr);
    state.armed = true;
    const auto disarm = MakeScopeGuard([&]() noexcept { state.armed = false; });
    outcome = CaptureOutcome([&] { return algorithm(); });
  }
  REQUIRE(budget.reservedWorkingMemoryBytes() == occupied.sizeBytes());
  REQUIRE_FALSE(control.reservation_missing);
  REQUIRE_FALSE(observations.invalid_order);
  RequireReleased(observations.counts);
  if(matchIdentity && hasHeadroom)
  {
    REQUIRE_FALSE(outcome.result.has_value());
    REQUIRE(outcome.thrown == FaultKind::Allocation);
    REQUIRE(outcome.payload == 505);
    REQUIRE(control.calls == failOn);
    REQUIRE(control.last_values == 7 * k_Y * k_Z);
    REQUIRE(observations.counts.extra_retain_count == failOn);
    REQUIRE(observations.counts.extra_allocation_count == failOn - 1);
    REQUIRE(observations.counts.batch_count == failOn - 1);
    REQUIRE(state.reads == (failOn - 1) * 2 * k_Z);
    REQUIRE(state.writes == (failOn - 1) * k_Z);
    RequirePrefix<T>(data, (failOn - 1) * 8, failOn == 1 ? 0 : k_Z);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(unit_test::RequireValue(outcome.result));
    REQUIRE(control.calls == 0);
    REQUIRE(observations.counts.extra_allocation_count == (hasHeadroom ? 3 : 0));
    REQUIRE(observations.counts.batch_count == (hasHeadroom ? 3 : k_X));
    RequirePrefix<T>(data, k_X, k_Z);
  }
}
} // namespace

TEST_CASE("IdentifySample extra allocation failure releases owners before reservations", "[.IdentifySampleObservation][.IdentifySampleBatchFailures]")
{
  unit_test::LoadPlugins();
  const usize failOn = GENERATE(usize{1}, usize{2});
  const bool useBool = GENERATE(false, true);
  const bool matchIdentity = GENERATE(false, true);
  if(useBool)
  {
    CheckAllocationFailure<bool>(failOn, matchIdentity);
  }
  else
  {
    CheckAllocationFailure<uint8>(failOn, matchIdentity);
  }
}

TEST_CASE("IdentifySample allocation and diagnostic controls restore nested and thread state", "[.IdentifySampleObservation][.IdentifySampleBatchFailures]")
{
  AllocationControl outer;
  AllocationControl inner;
  FailureState outerDiagnostic;
  FailureState innerDiagnostic;
  const auto originalAllocation = SetIdentifySampleExtraAllocationControlForTesting({.context = &outer, .before_allocate = &AllocationControl::Before});
  const auto restoreAllocation = MakeScopeGuard([&]() noexcept { (void)SetIdentifySampleExtraAllocationControlForTesting(originalAllocation); });
  const auto originalDiagnostic = SetIdentifySampleDiagnosticControlForTesting({.context = &outerDiagnostic, .before_aggregate = &FailDiagnostic});
  const auto restoreDiagnostic = MakeScopeGuard([&]() noexcept { (void)SetIdentifySampleDiagnosticControlForTesting(originalDiagnostic); });
  REQUIRE(originalAllocation.context == nullptr);
  REQUIRE(originalAllocation.before_allocate == nullptr);
  REQUIRE(originalDiagnostic.context == nullptr);
  REQUIRE(originalDiagnostic.before_aggregate == nullptr);
  {
    const auto priorAllocation = SetIdentifySampleExtraAllocationControlForTesting({.context = &inner, .before_allocate = &AllocationControl::Before});
    const auto restoreInnerAllocation = MakeScopeGuard([&]() noexcept { (void)SetIdentifySampleExtraAllocationControlForTesting(priorAllocation); });
    const auto priorDiagnostic = SetIdentifySampleDiagnosticControlForTesting({.context = &innerDiagnostic, .before_aggregate = &FailDiagnostic});
    const auto restoreInnerDiagnostic = MakeScopeGuard([&]() noexcept { (void)SetIdentifySampleDiagnosticControlForTesting(priorDiagnostic); });
    REQUIRE(priorAllocation.context == &outer);
    REQUIRE(priorAllocation.before_allocate == &AllocationControl::Before);
    REQUIRE(priorDiagnostic.context == &outerDiagnostic);
    REQUIRE(priorDiagnostic.before_aggregate == &FailDiagnostic);
  }
  std::atomic_bool childWasNull = false;
  std::thread child([&] {
    const auto allocation = SetIdentifySampleExtraAllocationControlForTesting({});
    const auto diagnostic = SetIdentifySampleDiagnosticControlForTesting({});
    childWasNull = allocation.context == nullptr && allocation.before_allocate == nullptr && diagnostic.context == nullptr && diagnostic.before_aggregate == nullptr;
    (void)SetIdentifySampleExtraAllocationControlForTesting(allocation);
    (void)SetIdentifySampleDiagnosticControlForTesting(diagnostic);
  });
  child.join();
  REQUIRE(childWasNull.load());
  const auto currentAllocation = SetIdentifySampleExtraAllocationControlForTesting({});
  const auto currentDiagnostic = SetIdentifySampleDiagnosticControlForTesting({});
  REQUIRE(currentAllocation.context == &outer);
  REQUIRE(currentAllocation.before_allocate == &AllocationControl::Before);
  REQUIRE(currentDiagnostic.context == &outerDiagnostic);
  REQUIRE(currentDiagnostic.before_aggregate == &FailDiagnostic);
}

TEST_CASE("IdentifySample checked slice dimensions fail before owners and transfers", "[.IdentifySampleObservation][.IdentifySampleBatchFailures]")
{
  unit_test::LoadPlugins();
  const identify_sample_batch_test::ScopedPreferenceRestore restorePreferences;
  const unit_test::PreferencesSentinel resident(DataStorageMode::ForceInCore, 1);
  constexpr usize k_SignedMaximum = static_cast<usize>(std::numeric_limits<int64>::max());
  /**
   * @struct InvalidDimensions
   * @brief Pairs oversized geometry metadata with its first reachable error code.
   */
  struct InvalidDimensions
  {
    SizeVec3Type dimensions;
    int32 code;
  };
  const usize labelByteBound = std::numeric_limits<usize>::max() / sizeof(int64);
  std::vector<InvalidDimensions> cases{{.dimensions = {std::numeric_limits<usize>::max(), 1, 1}, .code = -45464}, {.dimensions = {k_SignedMaximum, 3, 1}, .code = -45463},
                                       {.dimensions = {1, k_SignedMaximum / 2 + 1, 1}, .code = -45464},           {.dimensions = {k_SignedMaximum / 2 + 1, 2, 1}, .code = -45465},
                                       {.dimensions = {8, 1, k_SignedMaximum / 7 + 1}, .code = -45465},           {.dimensions = {1, labelByteBound / 2 + 1, 1}, .code = -45463}};
  const usize vectorBound = std::vector<int64>().max_size();
  REQUIRE(vectorBound <= labelByteBound);
  const usize overCapacityRowWidth = vectorBound / 2 + 1;
  const bool vectorCapacityReachable = overCapacityRowWidth * 2 <= labelByteBound;
  if(vectorCapacityReachable)
  {
    // Some standard libraries impose a lower vector bound than byte arithmetic does.
    cases.push_back({{1, overCapacityRowWidth, 1}, -45465});
  }
  else
  {
    INFO("Vector capacity rejection is preceded by checked label-byte overflow on this standard library");
  }
  CAPTURE(vectorBound, labelByteBound, vectorCapacityReachable);
  const auto value = GENERATE_COPY(from_range(cases));
  FailureState state;
  auto store = std::make_shared<MaskStore<uint8>>(state);
  auto data = CreateFailureFixture<uint8>(store);
  REQUIRE_NOTHROW(data.getDataRefAs<ImageGeom>(identify_sample_batch_test::k_ImagePath));
  auto& image = data.getDataRefAs<ImageGeom>(identify_sample_batch_test::k_ImagePath);
  const auto dimensions = image.getDimensions();
  const auto restoreDimensions = MakeScopeGuard([&]() noexcept { image.setDimensions(dimensions); });
  image.setDimensions(value.dimensions);
  auto inputs = Inputs();
  const IFilter::MessageHandler messages;
  IdentifySampleCCL algorithm(data, messages, state.cancel, &inputs);
  LogicalCounters counts;
  REQUIRE_NOTHROW(data.getDataRefAs<IDataArray>(identify_sample_batch_test::k_MaskPath));
  counts.selected = &data.getDataRefAs<IDataArray>(identify_sample_batch_test::k_MaskPath);
  const uint64 reserved = CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes();
  {
    const auto prior = SetIdentifySampleSliceObserverForTesting({.context = &counts, .callback = &LogicalCounters::Observe});
    const auto restoreObserver = MakeScopeGuard([&]() noexcept { (void)SetIdentifySampleSliceObserverForTesting(prior); });
    state.armed = true;
    const auto disarm = MakeScopeGuard([&]() noexcept { state.armed = false; });
    const auto result = algorithm();
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    REQUIRE(result.errors()[0].code == value.code);
    REQUIRE(result.errors()[0].message.find("Mask") != std::string::npos);
    REQUIRE((result.errors()[0].message.find("bound") != std::string::npos || result.errors()[0].message.find("supported") != std::string::npos ||
             result.errors()[0].message.find("must fit") != std::string::npos));
  }
  REQUIRE(CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes() == reserved);
  REQUIRE(state.reads == 0);
  REQUIRE(state.writes == 0);
  REQUIRE(counts.allocation_events == 0);
  REQUIRE(counts.extra_request_count == 0);
  RequireReleased(counts);
  image.setDimensions(dimensions);
  RequirePrefix<uint8>(data, 0, 0);
}

TEST_CASE("IdentifySample safe zero dimensions retain valid empty work", "[.IdentifySampleObservation][.IdentifySampleBatchFailures]")
{
  unit_test::LoadPlugins();
  const usize zeroAxis = GENERATE(usize{0}, usize{1}, usize{2});
  const identify_sample_batch_test::ScopedPreferenceRestore restorePreferences;
  const unit_test::PreferencesSentinel resident(DataStorageMode::ForceInCore, 1);
  FailureState state;
  auto store = std::make_shared<MaskStore<uint8>>(state);
  auto data = CreateFailureFixture<uint8>(store);
  REQUIRE_NOTHROW(data.getDataRefAs<ImageGeom>(identify_sample_batch_test::k_ImagePath));
  auto& image = data.getDataRefAs<ImageGeom>(identify_sample_batch_test::k_ImagePath);
  const auto original = image.getDimensions();
  auto dimensions = original;
  dimensions[zeroAxis] = 0;
  const auto restoreDimensions = MakeScopeGuard([&]() noexcept { image.setDimensions(original); });
  image.setDimensions(dimensions);
  auto inputs = Inputs();
  const IFilter::MessageHandler messages;
  IdentifySampleCCL algorithm(data, messages, state.cancel, &inputs);
  LogicalCounters counts;
  REQUIRE_NOTHROW(data.getDataRefAs<IDataArray>(identify_sample_batch_test::k_MaskPath));
  counts.selected = &data.getDataRefAs<IDataArray>(identify_sample_batch_test::k_MaskPath);
  {
    const auto prior = SetIdentifySampleSliceObserverForTesting({.context = &counts, .callback = &LogicalCounters::Observe});
    const auto restoreObserver = MakeScopeGuard([&]() noexcept { (void)SetIdentifySampleSliceObserverForTesting(prior); });
    state.armed = true;
    const auto disarm = MakeScopeGuard([&]() noexcept { state.armed = false; });
    const auto result = algorithm();
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }
  RequireReleased(counts);
  REQUIRE(counts.extra_allocation_count == 0);
  if(zeroAxis == 0)
  {
    REQUIRE(counts.allocation_events == 0);
    REQUIRE(counts.batch_count == 0);
    REQUIRE(state.reads == 0);
    REQUIRE(state.writes == 0);
  }
  else
  {
    REQUIRE(counts.batch_count == k_X);
    REQUIRE(counts.minimum_batch_width == 1);
    REQUIRE(counts.maximum_batch_width == 1);
  }
  image.setDimensions(original);
  RequirePrefix<uint8>(data, 0, 0);
}

TEST_CASE("IdentifySample diagnostic control ignores another mask identity", "[.IdentifySampleObservation][.IdentifySampleBatchFailures]")
{
  unit_test::LoadPlugins();
  FailureState state;
  state.primary = FaultKind::Result;
  state.secondary = FaultKind::Standard;
  state.aggregate_failure = true;
  state.diagnostic_match = false;
  const auto outcome = RunFailure<uint8>(state, HandlerKind::Empty, 1, 1);
  RequireDual(outcome, state);
  REQUIRE(state.aggregate_calls == 0);
}

namespace
{
/**
 * @brief Checks actual filter and pipeline Result storage with a dispatch witness.
 * @tparam T Bool or UInt8 mask type.
 * @param scenario Standard resident algorithm/store scenario.
 * @param pipeline True to inspect a PipelineFilter's stored error collection.
 * @param primary Selects a returned, standard, or allocation primary failure.
 * @param dual True to also fail publication after one successful Z write.
 */
template <class T>
void CheckCaller(unit_test::AlgorithmTestScenario scenario, bool pipeline, FaultKind primary, bool dual)
{
  const identify_sample_batch_test::ScopedPreferenceRestore restorePreferences;
  unit_test::AlgorithmTestScope scope(scenario);
  const bool expectCcl = scenario == unit_test::AlgorithmTestScenario::OutOfCoreAlgorithmOnInMemoryStore;
  FailureState state;
  state.primary = expectCcl ? primary : FaultKind::None;
  state.secondary = expectCcl && dual ? FaultKind::Standard : FaultKind::None;
  if(expectCcl && dual)
  {
    state.cancel_at = CancelAt::WithPrimary;
  }
  auto store = std::make_shared<MaskStore<T>>(state);
  DataStructure data = CreateFailureFixture<T>(store);
  REQUIRE_NOTHROW(data.getDataRefAs<DataArray<T>>(identify_sample_batch_test::k_MaskPath));
  auto& mask = data.getDataRefAs<DataArray<T>>(identify_sample_batch_test::k_MaskPath);
  scope.requireExpectedStore(mask);
  IdentifySampleFilter filter;
  const auto args = identify_sample_batch_test::ArgumentsFor(2, false);
  Pipeline owningPipeline;
  auto node = std::make_shared<PipelineFilter>(std::make_unique<IdentifySampleFilter>(), args);
  REQUIRE(owningPipeline.push_back(node));
  REQUIRE(node->getParentPipeline() == &owningPipeline);
  LogicalCounters counts;
  counts.selected = &mask;
  auto& budget = CacheMemoryBudgetManager::Instance();
  REQUIRE(budget.reservedWorkingMemoryBytes() == 0);
  const BudgetRestore restoreBudget;
  REQUIRE_FALSE(budget.setBudgetBytes(4ULL * 1024 * 1024));
  auto occupied = budget.reserveWorkingMemory(budget.maximumWorkingMemoryBytes() - 7 * k_Y * k_Z * sizeof(T));
  REQUIRE(occupied.sizeBytes() == budget.maximumWorkingMemoryBytes() - 7 * k_Y * k_Z * sizeof(T));
  auto& collection = data_store_utilities::GetIOCollection();
  REQUIRE(collection.begin() != collection.end());
  const auto originalManager = collection.begin()->second;
  ErrorCollectionType errors;
  WarningCollectionType warnings;
  {
    const auto prior = SetIdentifySampleSliceObserverForTesting({.context = &counts, .callback = &LogicalCounters::Observe});
    const auto restoreObserver = MakeScopeGuard([&]() noexcept { (void)SetIdentifySampleSliceObserverForTesting(prior); });
    const ScopedRecordManager overrideManager(state);
    REQUIRE(overrideManager.selected());
    state.armed = true;
    const auto disarm = MakeScopeGuard([&]() noexcept { state.armed = false; });
    if(pipeline)
    {
      const bool success = scope.execute([&] { return node->execute(data, state.cancel); });
      REQUIRE(success == !expectCcl);
      errors = node->getErrors();
      warnings = node->getWarnings();
    }
    else
    {
      const auto result = scope.executeFilter(filter, data, args, nullptr, IFilter::MessageHandler{}, state.cancel);
      REQUIRE(result.result.valid() == !expectCcl);
      if(result.result.invalid())
      {
        errors = result.result.errors();
      }
      warnings = result.result.warnings();
    }
  }
  REQUIRE(collection.begin()->second == originalManager);
  REQUIRE(mask.getDataStore() == store.get());
  REQUIRE(budget.reservedWorkingMemoryBytes() == occupied.sizeBytes());
  RequireReleased(counts);
  REQUIRE(state.live_records == 0);
  if(expectCcl)
  {
    REQUIRE(state.primary_fired);
    REQUIRE(state.secondary_fired == dual);
    REQUIRE(state.record_factories == 2);
    REQUIRE(errors.size() == (dual ? 2 : 1));
    REQUIRE(errors[0].code == ExpectedCode(primary, true));
    if(primary == FaultKind::Result)
    {
      REQUIRE(errors[0].message == "primary record Result");
      REQUIRE(warnings.size() == 1);
      REQUIRE(warnings[0].code == k_PrimaryWarning);
      REQUIRE(warnings[0].message == "primary warning");
    }
    else
    {
      REQUIRE(warnings.empty());
      if(primary == FaultKind::Standard)
      {
        REQUIRE(errors[0].message.find("primary record payload 101") != std::string::npos);
      }
    }
    if(dual)
    {
      REQUIRE(state.cancel_fired);
      REQUIRE(errors[1].code == -2);
      REQUIRE(errors[1].message.find("secondary copy payload 202") != std::string::npos);
      REQUIRE(errors[1].message.find("writing completed prefix starting at plane 0 with 1 planes at Z 1") != std::string::npos);
    }
    REQUIRE(state.writes == (dual ? 2 : k_Z));
    RequirePrefix<T>(data, 1, dual ? 1 : k_Z);
  }
  else
  {
    REQUIRE(errors.empty());
    REQUIRE(warnings.empty());
    REQUIRE_FALSE(state.primary_fired);
    REQUIRE_FALSE(state.secondary_fired);
    REQUIRE(state.record_factories == 0);
    RequirePrefix<T>(data, k_X, k_Z);
  }
}
} // namespace

TEST_CASE("IdentifySample filter and pipeline retain failure Results without Output callbacks", "[SimplnxCore][IdentifySampleFilter][.IdentifySampleObservation][.IdentifySampleBatchFailures]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const bool pipeline = GENERATE(false, true);
  const auto primary = GENERATE(FaultKind::Result, FaultKind::Standard, FaultKind::Allocation);
  const bool dual = GENERATE(false, true);
  const bool useBool = GENERATE(false, true);
  DYNAMIC_SECTION("scenario=" << scenario << " pipeline=" << pipeline << " primary=" << static_cast<int>(primary) << " dual=" << dual << " Bool=" << useBool)
  {
    if(useBool)
    {
      CheckCaller<bool>(scenario, pipeline, primary, dual);
    }
    else
    {
      CheckCaller<uint8>(scenario, pipeline, primary, dual);
    }
  }
}

TEST_CASE("IdentifySample zero extra grant does not call its allocation control", "[.IdentifySampleObservation][.IdentifySampleBatchFailures]")
{
  unit_test::LoadPlugins();
  CheckAllocationFailure<uint8>(1, true, false);
}

TEST_CASE("IdentifySample orthogonal CCL owns only its used plane carrier", "[.IdentifySampleObservation][.IdentifySampleBatchFailures]")
{
  unit_test::LoadPlugins();
  const auto plane = GENERATE(ChoicesParameter::ValueType{0}, ChoicesParameter::ValueType{1});
  const bool useBool = GENERATE(false, true);
  const bool fillHoles = GENERATE(false, true);
  const auto check = [&]<class T>() {
    const identify_sample_batch_test::ScopedPreferenceRestore restorePreferences;
    const unit_test::PreferencesSentinel resident(DataStorageMode::ForceInCore, 1);
    DataStructure data = identify_sample_batch_test::CreateFixture<T>(plane);
    REQUIRE_NOTHROW(data.getDataRefAs<IDataArray>(identify_sample_batch_test::k_MaskPath));
    LogicalCounters counts;
    counts.selected = &data.getDataRefAs<IDataArray>(identify_sample_batch_test::k_MaskPath);
    auto inputs = Inputs();
    inputs.slice_by_slice_plane_index = plane;
    inputs.fill_holes = fillHoles;
    const IFilter::MessageHandler messages;
    const std::atomic_bool cancel = false;
    IdentifySampleCCL algorithm(data, messages, cancel, &inputs);
    {
      const auto prior = SetIdentifySampleSliceObserverForTesting({.context = &counts, .callback = &LogicalCounters::Observe});
      const auto restore = MakeScopeGuard([&]() noexcept { (void)SetIdentifySampleSliceObserverForTesting(prior); });
      const auto result = algorithm();
      SIMPLNX_RESULT_REQUIRE_VALID(result);
    }
    RequireReleased(counts);
    REQUIRE(counts.allocation_events == 1);
    REQUIRE(counts.named_carrier_peak == 11ULL * 13 * sizeof(T));
    REQUIRE(counts.extra_request_count == 0);
    REQUIRE(counts.batch_count == 0);
    REQUIRE(counts.reads == (plane == 0 ? 19 : 19 * 13));
    REQUIRE(counts.writes == counts.reads);
    REQUIRE(counts.read_success == counts.reads);
    REQUIRE(counts.write_success == counts.writes);
    identify_sample_batch_test::RequireOutput<T>(data, plane, fillHoles);
  };
  if(useBool)
  {
    check.template operator()<bool>();
  }
  else
  {
    check.template operator()<uint8>();
  }
}

TEST_CASE("IdentifySample filter pre-cancellation stops before algorithm dispatch", "[SimplnxCore][IdentifySampleFilter][.IdentifySampleObservation][.IdentifySampleBatchFailures]")
{
  unit_test::LoadPlugins();
  const bool useBool = GENERATE(false, true);
  const auto check = [&]<class T>() {
    const identify_sample_batch_test::ScopedPreferenceRestore restorePreferences;
    const unit_test::PreferencesSentinel resident(DataStorageMode::ForceInCore, 1);
    FailureState state;
    auto store = std::make_shared<MaskStore<T>>(state);
    DataStructure data = CreateFailureFixture<T>(store);
    REQUIRE_NOTHROW(data.getDataRefAs<IDataArray>(identify_sample_batch_test::k_MaskPath));
    auto& mask = data.getDataRefAs<IDataArray>(identify_sample_batch_test::k_MaskPath);
    LogicalCounters counts;
    counts.selected = &mask;
    IdentifySampleFilter filter;
    const auto args = identify_sample_batch_test::ArgumentsFor(2, false);
    const uint64 reserved = CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes();
    {
      const auto prior = SetIdentifySampleSliceObserverForTesting({.context = &counts, .callback = &LogicalCounters::Observe});
      const auto restoreObserver = MakeScopeGuard([&]() noexcept { (void)SetIdentifySampleSliceObserverForTesting(prior); });
      const auto priorDispatch = GetAlgorithmPathExecutionCounts();
      const auto restoreDispatch = MakeScopeGuard([&]() noexcept { SetAlgorithmPathExecutionCounts(priorDispatch); });
      ResetAlgorithmPathExecutionCounts();
      state.armed = true;
      state.cancel = true;
      const auto disarm = MakeScopeGuard([&]() noexcept { state.armed = false; });
      // Preflight rejects this call before the selector, so no execution witness is required.
      const auto result = filter.execute(data, args, nullptr, IFilter::MessageHandler{}, state.cancel);
      SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
      REQUIRE(result.result.errors().size() == 1);
      REQUIRE(result.result.errors()[0].code == -1);
      REQUIRE(result.result.warnings().empty());
      const auto dispatch = GetAlgorithmPathExecutionCounts();
      REQUIRE(dispatch.in_core == 0);
      REQUIRE(dispatch.out_of_core == 0);
      REQUIRE(dispatch.in_core_on_in_memory_store == 0);
      REQUIRE(dispatch.in_core_on_out_of_core_store == 0);
      REQUIRE(dispatch.out_of_core_on_in_memory_store == 0);
      REQUIRE(dispatch.out_of_core_on_out_of_core_store == 0);
    }
    REQUIRE(mask.getIDataStore() == store.get());
    REQUIRE(CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes() == reserved);
    REQUIRE(state.reads == 0);
    REQUIRE(state.writes == 0);
    REQUIRE(counts.allocation_events == 0);
    REQUIRE(counts.extra_request_count == 0);
    RequireReleased(counts);
    RequirePrefix<T>(data, 0, 0);
  };
  if(useBool)
  {
    check.template operator()<bool>();
  }
  else
  {
    check.template operator()<uint8>();
  }
}

namespace
{
/**
 * @enum OrthogonalStop
 * @brief Selects a real XY or XZ transfer or message boundary on the second plane.
 */
enum class OrthogonalStop
{
  ReadFailure,   ///< Refuses the selected read before any values are copied.
  WriteFailure,  ///< Refuses the selected write before any values are changed.
  ReadCancel,    ///< Sets cancellation after the selected successful read.
  MessageCancel, ///< Sets cancellation after the first plane's completed progress message.
  WriteCancel    ///< Sets cancellation after the second plane's first successful write.
};

/**
 * @struct OrthogonalTransfer
 * @brief Records one actual resident bulk call, including an incomplete call that throws.
 */
struct OrthogonalTransfer
{
  bool write = false;
  usize start = 0;
  usize count = 0;
  bool success = false;
};

/**
 * @struct OrthogonalTransferState
 * @brief Arms deterministic controls after fixture setup and keeps a bounded call trace.
 * @note The state outlives the reporting store and all callbacks. Tests execute serially.
 */
struct OrthogonalTransferState
{
  OrthogonalStop stop = OrthogonalStop::ReadFailure;
  FaultKind fault = FaultKind::None;
  usize trigger_copy = 0;
  bool armed = false;
  bool fired = false;
  usize reads = 0;
  usize writes = 0;
  usize transfer_count = 0;
  usize slice_messages = 0;
  bool slice_order_matches = true;
  std::atomic_bool cancel = false;
  // Two XZ planes require thirteen read rows and thirteen write rows each.
  std::array<OrthogonalTransfer, 2ULL * 13 * 2> transfers{};

  /**
   * @brief Records the actual requested range before the selected operation can fail.
   * @param write True for a mask write, false for a mask read.
   * @param start First flat value in the store.
   * @param count Number of requested values.
   * @return Trace entry whose success flag the real copy result sets.
   */
  OrthogonalTransfer& beginTransfer(bool write, usize start, usize count)
  {
    REQUIRE(transfer_count < transfers.size());
    auto& transfer = transfers[transfer_count++];
    transfer = {.write = write, .start = start, .count = count, .success = false};
    return transfer;
  }
};

/**
 * @class OrthogonalMaskStore
 * @brief Reports real resident copies and injects a fault or cancellation at one selected call.
 * @tparam T Bool or UInt8 mask element type.
 */
template <class T>
class OrthogonalMaskStore : public DataStore<T>
{
public:
  /**
   * @brief Creates a resident store with the requested fixture shape.
   * @param tupleShape Matches the image dimensions in Z, Y, X order.
   * @param state Supplies controls and receives actual transfers; outlives this store.
   */
  OrthogonalMaskStore(const ShapeType& tupleShape, OrthogonalTransferState& state)
  : DataStore<T>(tupleShape, ShapeType{1}, std::optional<T>{})
  , m_State(state)
  {
  }

  ~OrthogonalMaskStore() override = default;
  OrthogonalMaskStore(const OrthogonalMaskStore&) = default;
  OrthogonalMaskStore(OrthogonalMaskStore&&) = default;
  OrthogonalMaskStore& operator=(const OrthogonalMaskStore&) = delete;
  OrthogonalMaskStore& operator=(OrthogonalMaskStore&&) = delete;

  /**
   * @brief Copies source values unless the selected read refuses the transfer.
   * @param start First flat mask value.
   * @param values Receives the requested mask values.
   * @return Real copy Result or the selected error and warning.
   * @throws PlaneFailure For a selected standard failure.
   * @throws AllocationFailure For a selected allocation failure.
   * @throws NonstandardFailure For a selected nonstandard failure.
   */
  Result<> copyIntoBuffer(usize start, nonstd::span<T> values) const override
  {
    if(!m_State.armed)
    {
      return DataStore<T>::copyIntoBuffer(start, values);
    }
    auto& transfer = m_State.beginTransfer(false, start, values.size());
    const usize call = ++m_State.reads;
    if(m_State.stop == OrthogonalStop::ReadFailure && call == m_State.trigger_copy)
    {
      m_State.fired = true;
      return RaiseFault(m_State.fault, false);
    }
    auto result = DataStore<T>::copyIntoBuffer(start, values);
    transfer.success = result.valid();
    if(result.valid() && m_State.stop == OrthogonalStop::ReadCancel && call == m_State.trigger_copy)
    {
      m_State.fired = true;
      m_State.cancel = true;
    }
    return result;
  }

  /**
   * @brief Copies output values unless the selected write refuses the transfer.
   * @param start First flat mask value.
   * @param values Supplies replacement mask values.
   * @return Real copy Result or the selected error and warning.
   * @throws PlaneFailure For a selected standard failure.
   * @throws AllocationFailure For a selected allocation failure.
   * @throws NonstandardFailure For a selected nonstandard failure.
   */
  Result<> copyFromBuffer(usize start, nonstd::span<const T> values) override
  {
    if(!m_State.armed)
    {
      return DataStore<T>::copyFromBuffer(start, values);
    }
    auto& transfer = m_State.beginTransfer(true, start, values.size());
    const usize call = ++m_State.writes;
    if(m_State.stop == OrthogonalStop::WriteFailure && call == m_State.trigger_copy)
    {
      m_State.fired = true;
      return RaiseFault(m_State.fault, false);
    }
    auto result = DataStore<T>::copyFromBuffer(start, values);
    transfer.success = result.valid();
    if(result.valid() && m_State.stop == OrthogonalStop::WriteCancel && call == m_State.trigger_copy)
    {
      m_State.fired = true;
      m_State.cancel = true;
    }
    return result;
  }

private:
  OrthogonalTransferState& m_State;
};

/**
 * @brief Checks all mask values against independent initial and processed plane predicates.
 * @tparam T Bool or UInt8 mask element type.
 * @param data Contains the mask after instrumentation is disarmed.
 * @param plane XY=0 or XZ=1.
 * @param completedPlanes Number of complete output planes before the partial plane.
 * @param partialRows Number of successfully written rows in the next XZ plane.
 */
template <class T>
void RequireOrthogonalPrefix(const DataStructure& data, ChoicesParameter::ValueType plane, usize completedPlanes, usize partialRows)
{
  const auto dimensions = identify_sample_batch_test::Dimensions(plane);
  REQUIRE_NOTHROW(data.getDataRefAs<DataArray<T>>(identify_sample_batch_test::k_MaskPath));
  const auto& store = data.getDataRefAs<DataArray<T>>(identify_sample_batch_test::k_MaskPath).getDataStoreRef();
  const usize xyValues = dimensions[0] * dimensions[1];
  auto xy = std::make_unique<T[]>(xyValues);
  for(usize z = 0; z < dimensions[2]; ++z)
  {
    const auto result = store.copyIntoBuffer(z * xyValues, nonstd::span<T>(xy.get(), xyValues));
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    for(usize y = 0; y < dimensions[1]; ++y)
    {
      for(usize x = 0; x < dimensions[0]; ++x)
      {
        const auto coordinates = identify_sample_batch_test::PlaneCoordinates(plane, x, y, z);
        const usize u = coordinates[0];
        const usize v = coordinates[1];
        const usize fixed = coordinates[2];
        const bool processed = fixed < completedPlanes || (plane == 1 && fixed == completedPlanes && v < partialRows);
        const bool initial = identify_sample_batch_test::InputValue(u, v, fixed) || (u == 0 && v == 0);
        const bool expected = processed ? identify_sample_batch_test::ExpectedValue(u, v, fixed, false) : initial;
        INFO("plane=" << plane << " xyz=" << x << ',' << y << ',' << z << " complete=" << completedPlanes << " partial rows=" << partialRows);
        REQUIRE(xy[y * dimensions[0] + x] == static_cast<T>(expected));
      }
    }
  }
  unit_test::CheckArraysInheritTupleDims(data);
}

/**
 * @brief Runs one direct CCL case and checks its complete transfer trace and output.
 * @tparam T Bool or UInt8 mask element type.
 * @param plane XY=0 or XZ=1.
 * @param stop Chooses the second plane's failure or cancellation boundary.
 * @param fault Result or exception carrier for a transfer failure; None for cancellation.
 * @return Original Result or concrete exception payload.
 */
template <class T>
Outcome RunOrthogonalTransfer(ChoicesParameter::ValueType plane, OrthogonalStop stop, FaultKind fault)
{
  const identify_sample_batch_test::ScopedPreferenceRestore restorePreferences;
  const unit_test::PreferencesSentinel resident(DataStorageMode::ForceInCore, 1);
  const auto dimensions = identify_sample_batch_test::Dimensions(plane);
  const usize copiesPerPlane = plane == 0 ? 1 : dimensions[2];
  OrthogonalTransferState state;
  state.stop = stop;
  state.fault = fault;
  state.trigger_copy = copiesPerPlane + (plane == 1 && stop != OrthogonalStop::WriteCancel ? 2 : 1);
  auto store = std::make_shared<OrthogonalMaskStore<T>>(ShapeType{dimensions[2], dimensions[1], dimensions[0]}, state);
  DataStructure data = identify_sample_batch_test::CreateFixture<T>(plane, 19, store);
  // The early isolated cell makes a successful first-row write distinguishable from unchanged input.
  for(usize fixed = 0; fixed < 19; ++fixed)
  {
    const usize offset = plane == 0 ? fixed * dimensions[0] * dimensions[1] : fixed * dimensions[0];
    store->setValue(offset, static_cast<T>(true));
  }
  REQUIRE_NOTHROW(data.getDataRefAs<DataArray<T>>(identify_sample_batch_test::k_MaskPath));
  const auto& mask = data.getDataRefAs<DataArray<T>>(identify_sample_batch_test::k_MaskPath);
  REQUIRE(mask.getIDataStore() == store.get());
  REQUIRE(store->getStoreType() == IDataStore::StoreType::InMemory);
  REQUIRE_FALSE(store->getChunkShape().has_value());
  auto inputs = Inputs();
  inputs.slice_by_slice_plane_index = plane;
  const IFilter::MessageHandler messages{[&state](const IFilter::Message& message) {
    if(message.type == IFilter::Message::Type::Progress && message.message.starts_with("Identifying Sample Slices: "))
    {
      state.slice_order_matches = state.slice_order_matches && message.message.starts_with(fmt::format("Identifying Sample Slices: {}/19", state.slice_messages + 1));
      ++state.slice_messages;
      if(state.stop == OrthogonalStop::MessageCancel && message.message.starts_with("Identifying Sample Slices: 1/19"))
      {
        state.fired = true;
        state.cancel = true;
      }
    }
  }};
  IdentifySampleCCL algorithm(data, messages, state.cancel, &inputs);
  LogicalCounters counts;
  counts.selected = &mask;
  FailureState recordState;
  auto& collection = data_store_utilities::GetIOCollection();
  REQUIRE(collection.begin() != collection.end());
  const auto originalManager = collection.begin()->second;
  const uint64 reserved = CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes();
  Outcome outcome;
  std::string exceptionMessage;
  {
    const auto prior = SetIdentifySampleSliceObserverForTesting({.context = &counts, .callback = &LogicalCounters::Observe});
    const auto restoreObserver = MakeScopeGuard([&]() noexcept { (void)SetIdentifySampleSliceObserverForTesting(prior); });
    const ScopedRecordManager overrideManager(recordState);
    REQUIRE(overrideManager.selected());
    state.armed = true;
    const auto disarm = MakeScopeGuard([&]() noexcept { state.armed = false; });
    outcome = CaptureOutcome([&] {
      try
      {
        return algorithm();
      } catch(const PlaneFailure& error)
      {
        exceptionMessage = error.what();
        throw;
      }
    });
  }
  REQUIRE_FALSE(state.armed);
  REQUIRE(collection.begin()->second == originalManager);
  REQUIRE(CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes() == reserved);
  REQUIRE(recordState.live_records == 0);
  REQUIRE(state.fired);
  REQUIRE(state.slice_order_matches);
  REQUIRE(state.slice_messages == (stop == OrthogonalStop::WriteCancel ? 2 : 1));
  const bool readFailure = stop == OrthogonalStop::ReadFailure;
  const bool writeFailure = stop == OrthogonalStop::WriteFailure;
  const bool writeCancel = stop == OrthogonalStop::WriteCancel;
  REQUIRE(state.cancel.load() == (!readFailure && !writeFailure));
  REQUIRE(recordState.record_factories == (writeFailure || writeCancel ? 2 : 1));
  if(fault == FaultKind::Standard)
  {
    REQUIRE(exceptionMessage == "secondary copy payload 202");
  }

  const usize copiesBeforeFailure = plane == 0 ? 1 : 2;
  const usize readsBeforeStop = readFailure ? copiesBeforeFailure : copiesPerPlane;
  const usize secondReadCount = stop == OrthogonalStop::MessageCancel ? 0 : readsBeforeStop;
  const usize writesBeforeStop = writeCancel ? copiesPerPlane : 0;
  const usize secondWriteCount = writeFailure ? copiesBeforeFailure : writesBeforeStop;
  REQUIRE(state.reads == copiesPerPlane + secondReadCount);
  REQUIRE(state.writes == copiesPerPlane + secondWriteCount);
  REQUIRE(state.transfer_count == state.reads + state.writes);
  usize transferIdx = 0;
  for(usize fixed = 0; fixed < 2; ++fixed)
  {
    for(const bool write : {false, true})
    {
      const usize secondCopyCount = write ? secondWriteCount : secondReadCount;
      const usize copyCount = fixed == 0 ? copiesPerPlane : secondCopyCount;
      for(usize row = 0; row < copyCount; ++row)
      {
        REQUIRE(transferIdx < state.transfer_count);
        const auto& transfer = state.transfers[transferIdx++];
        const usize expectedStart = plane == 0 ? fixed * dimensions[0] * dimensions[1] : row * dimensions[0] * dimensions[1] + fixed * dimensions[0];
        const usize expectedCount = plane == 0 ? dimensions[0] * dimensions[1] : dimensions[0];
        const bool refused = fixed == 1 && row + 1 == copyCount && (write ? writeFailure : readFailure);
        CAPTURE(fixed, write, row);
        REQUIRE(transfer.write == write);
        REQUIRE(transfer.start == expectedStart);
        REQUIRE(transfer.count == expectedCount);
        REQUIRE(transfer.success == !refused);
      }
    }
  }
  REQUIRE(transferIdx == state.transfer_count);
  RequireReleased(counts);
  REQUIRE(counts.allocation_events == 1);
  REQUIRE(counts.named_carrier_peak == 11ULL * 13 * sizeof(T));
  REQUIRE(counts.extra_request_count == 0);
  REQUIRE(counts.batch_count == 0);
  REQUIRE(counts.reads == state.reads);
  REQUIRE(counts.writes == state.writes);
  REQUIRE(counts.read_success == state.reads - static_cast<usize>(readFailure));
  REQUIRE(counts.write_success == state.writes - static_cast<usize>(writeFailure));
  // A failed XZ write retains the first row. Write cancellation lets every row of that plane finish.
  RequireOrthogonalPrefix<T>(data, plane, writeCancel ? 2 : 1, writeFailure && plane == 1 ? 1 : 0);
  return outcome;
}
} // namespace

TEST_CASE("IdentifySample orthogonal transfer failures preserve exact completed values", "[.IdentifySampleObservation][.IdentifySampleBatchFailures]")
{
  unit_test::LoadPlugins();
  const auto plane = GENERATE(ChoicesParameter::ValueType{0}, ChoicesParameter::ValueType{1});
  const auto stop = GENERATE(OrthogonalStop::ReadFailure, OrthogonalStop::WriteFailure);
  const auto fault = GENERATE(FaultKind::Result, FaultKind::Standard, FaultKind::Allocation, FaultKind::Nonstandard);
  const bool useBool = GENERATE(false, true);
  DYNAMIC_SECTION("plane=" << plane << " stop=" << static_cast<int>(stop) << " fault=" << static_cast<int>(fault) << " Bool=" << useBool)
  {
    const auto outcome = useBool ? RunOrthogonalTransfer<bool>(plane, stop, fault) : RunOrthogonalTransfer<uint8>(plane, stop, fault);
    if(fault == FaultKind::Result)
    {
      REQUIRE(outcome.thrown == FaultKind::None);
      const auto& result = unit_test::RequireValue(outcome.result);
      SIMPLNX_RESULT_REQUIRE_INVALID(result);
      REQUIRE(result.errors().size() == 1);
      REQUIRE(result.errors()[0].code == k_SecondaryCode);
      REQUIRE(result.errors()[0].message == "secondary copy Result");
      REQUIRE(result.warnings().size() == 1);
      REQUIRE(result.warnings()[0].code == k_SecondaryWarning);
      REQUIRE(result.warnings()[0].message == "secondary warning");
    }
    else
    {
      REQUIRE_FALSE(outcome.result.has_value());
      REQUIRE(outcome.thrown == fault);
      REQUIRE(outcome.payload == 202);
    }
  }
}

TEST_CASE("IdentifySample orthogonal cancellation preserves per-plane publication", "[.IdentifySampleObservation][.IdentifySampleBatchFailures]")
{
  unit_test::LoadPlugins();
  const auto plane = GENERATE(ChoicesParameter::ValueType{0}, ChoicesParameter::ValueType{1});
  const auto stop = GENERATE(OrthogonalStop::ReadCancel, OrthogonalStop::MessageCancel, OrthogonalStop::WriteCancel);
  const bool useBool = GENERATE(false, true);
  DYNAMIC_SECTION("plane=" << plane << " stop=" << static_cast<int>(stop) << " Bool=" << useBool)
  {
    const auto outcome = useBool ? RunOrthogonalTransfer<bool>(plane, stop, FaultKind::None) : RunOrthogonalTransfer<uint8>(plane, stop, FaultKind::None);
    REQUIRE(outcome.thrown == FaultKind::None);
    const auto& result = unit_test::RequireValue(outcome.result);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(result.warnings().empty());
  }
}
