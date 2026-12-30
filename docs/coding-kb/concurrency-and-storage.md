# Concurrency and storage

Part of the [coding knowledge base](README.md). Read when the code uses threads or mutexes, writes a data store,
allocates from a shape, or opens an HDF5 id.

## Lock one mutex around a filter's static header cache

**Rule:** `preflightImpl()` and `executeImpl()` are `const`, so data that preflight reads (a file header) and execute
reuses lives in a file-level static cache keyed by an instance id. `IFilter::execute()` runs preflight on the same
instance just before `executeImpl()`, so a successful preflight leaves every entry that execute needs. The cache is
shared by every instance, and the GUI preflights on one thread while a pipeline executes on another: lock one mutex
around every access, in the constructor, the destructor, `preflightImpl()` and `executeImpl()`.

**Example of the broken rule:** `CropImageGeometry` changes its file-static `s_HeaderCache` without a mutex, and so do
the caches of four other filters (issue #1876).

**Why:** two threads that insert into or erase from one `std::map` at the same time corrupt it.

**What to look for:** a `static` map in a filter `.cpp` file that the constructor, destructor, preflight or execute
touch; an atomic instance counter with no lock for the map.

**Pattern to use:** `ReadNIfTIFileFilter`:

```cpp
std::mutex s_HeaderCacheMutex;

MyReaderFilter::MyReaderFilter()
: m_InstanceId(s_InstanceId.fetch_add(1))
{
  std::lock_guard<std::mutex> lock(s_HeaderCacheMutex);
  s_HeaderCache[m_InstanceId] = {};
}
```

## Write out-of-core stores from one thread

**Rule:** out-of-core stores do not support concurrent writes. Threads that write different tuples, or even different
chunks, of the same store can still race.

- Parallelize the computation on in-memory buffers, join the workers, then write the results from one thread.
- When parallel writes matter for in-core speed, write separate in-core (parallel) and out-of-core (serial) algorithms
  and select one with the algorithm dispatch (`docs/AlgorithmDispatch.md`).
- For `ParallelDataAlgorithm` and `ParallelTaskAlgorithm`, pass every array the workers access to
  `requireArraysInMemory()`, or pass the stores to `requireStoresInMemory()`. Neither method loads data.
  Both disable parallel work if any listed store is out-of-core. Each call preserves a disabled state.
- If you use `setParallelizationEnabled(true)`, call it before the memory checks. Calling it afterward
  overrides their decision and can allow concurrent writes.

**Example of the broken rule:** `ComputeAvgOrientations::computeVmfWatsonAverage()` ran workers that wrote the
per-feature output stores without a gate (PR #1645 made it serial); PRs #1618 and #1981 fixed two more filters.
`CombineStlFiles` (issue #1876) and two other filters still launch workers that write shared stores without a gate.

**Why:** out-of-core stores do not support concurrent writes, and a race between two writers can lose values without
an error. Distinct tuple ranges do not make the writes safe.

**What to look for:** `ParallelDataAlgorithm`, `ParallelTaskAlgorithm`, `tbb::parallel_for` or `task_group` whose
workers call `setValue()`, `setComponent()`, `copyFromBuffer()` or a writable iterator on a store that no
`requireArraysInMemory()` call covers.

**Pattern to use:** compute in worker-owned buffers, join, then write serially; or gate the whole algorithm with
`requireArraysInMemory()` as `ComputeFZQuaternions` does.

## Prepare the destination before reserving write buffers

**Rule:** if a writer holds a shared working-memory reservation during its first output transfer, prepare the actual
destination before taking that reservation. Start this sequence only after confirming there is output work to do.

**Example of the broken rule:** masked Otsu labeling and Threshold Maximum Connected Components can reserve output
buffers before a reopened destination has completed first-write setup. Both operations need memory from the same budget.
[PR #1888 review](https://github.com/BlueQuartzSoftware/simplnx/pull/1888#pullrequestreview-6046899942) · [issue
#1874](https://github.com/BlueQuartzSoftware/simplnx/issues/1874)

**Why:** a reopened out-of-core destination can need a temporary memory grant to create a writable copy. A writer can
consume that same shared budget before the first transfer. The transfer then fails even though setup and writing each
fit separately.

**What to look for:** a loop holds a working-memory reservation across its first `copyFromBuffer` or extent write. A
preflight placeholder or a completed read-only scan cannot establish that the execution destination is ready.

**Pattern to use:** check cancellation, then call `PrepareStoreForWrite()` on the execution destination. A store without
the optional capability succeeds without preparation. Check the preparation result directly before combining its
diagnostics with earlier diagnostics. Return on failure and preserve that status even when there are zero error
records. Keep warnings from completed transfers and preparation. Check cancellation again before reserving buffers or
writing output values. Check each transfer result as usual.

A large scratch buffer that holds part of an out-of-core array in memory, such as the piece buffer of
`AbstractDataStore::copyFrom()`, reserves its bytes with `CacheMemoryBudgetManager::Instance().reserveWorkingMemory()`
and is sized from `reservation.sizeBytes()`. `PlanWorkingMemory()` (`simplnx/Utilities/WorkingMemoryPlan.hpp`) makes
that reservation from the bytes the caller would like and the fewest bytes it can use. When the grant is below the
minimum, run a small fixed fallback piece without a reservation when the work has one (`copyFrom()` uses a 1 MiB page;
the largest fallback in simplnx is 2.625 MiB, the 16-bit histogram with a mask on disk); otherwise return an error that
names the granted and required bytes.

Preparation is synchronous and can change physical backing while preserving logical values. If cancellation arrives
during preparation, this writer can stop before its first output transfer. Cancellation or failure after a successful
batch can leave completed batches in the destination.

## Check shape products before you allocate

**Rule:** the product of a tuple shape or a component shape can be too large for `usize`. Every store that computes a
count from a shape (`DataStore`, `EmptyDataStore`, `StringStore`, `ListStore`):

- looks for a zero dimension first (a shape with a zero dimension has a count of 0);
- checks each multiplication for overflow, then the element count and the byte count;
- makes all checks before it allocates memory or changes a member.

`resizeTuples()` returns an error and keeps the store unchanged (-6035 for `DataStore`, `StringStore` and `ListStore`,
`EmptyDataStore::k_ResizeError` -10603 for `EmptyDataStore`). A constructor throws. Each overflow message names the
count that does not fit ("tuple count", "element count" or "byte count").

**Example of the broken rule:** `DataStore` resize multiplied shapes without overflow checks; for `{2^63, 2}` the count
wrapped to 0 and the store kept a buffer that did not match its shape (PR #1834). The `DataStore` constructors still
accept an overflowing tuple shape (issue #1883), and two other stores erase their data when the product overflows
(issue #1884).

**Why:** a wrapped count allocates a buffer that is too small, and every later index is out of bounds.

**What to look for:** `std::accumulate(..., std::multiplies<>())` over a shape, or `tuples * components * sizeof(T)`,
before an allocation or a member change.

**Pattern to use:** `EmptyDataStore::CheckedPlaceholderProduct()`; the checked `DataStore::resizeTuples()`.

## Read raw chunks from the open dataset’s file

**Rule:** Use the file that owns the open dataset for positional reads. Keep the container path for diagnostics.

**Example of the broken rule:** In PR #2116, both lazy dataset writers kept the container filename. For an external
link, the ordinary and bounded readers in `ParallelChunkCodec` could read the container at an offset in the target file.

**Why:** Two files can have valid compressed chunks at the same offset. Decompression can succeed with the wrong values.

**What to look for:** A positional read that combines a file opened by name with offsets queried from a dataset id.

**Pattern to use:** On POSIX, `ParallelChunkCodec::duplicateDatasetDescriptor()` checks the file driver and duplicates
the SEC2 descriptor obtained through the dataset id. Without a usable descriptor, and on Windows, both readers use
`H5Dread_chunk` on the open dataset under `support::ApiLock()`. The bounded reader checks the stored length and reads
into the same granted carrier under the same lock, preserving its memory limit. If closing the temporary access list
or file id fails during setup, release any duplicated descriptor and report the metadata cleanup failure: the ordinary
reader throws and the bounded reader returns `bounded_read::MetadataFailure` before reading payload bytes.

## Own every HDF5 id with an H5IdHandle

**Rule:** hold every HDF5 id that you open, create or copy in a handle from
`simplnx/Utilities/Parsing/HDF5/H5IdHandle.hpp` (`FileIdHandle`, `GroupIdHandle`, `DatasetIdHandle`,
`DataspaceIdHandle`, `DatatypeIdHandle`, `AttributeIdHandle`, `PropertyListIdHandle`). The handle closes the id
when it goes out of scope. Do not call `H5Dclose()`, `H5Sclose()` or another close function yourself.

- Hold `support::ApiLock()` whenever a handle closes an id. Declare handles after the lock guard when possible
  so they close under the HDF5 lock on return or exception. If a handle must stay open across a call that takes the
  HDF5 lock, declare a guard with `hdf5::MakeH5CloseGuard(handle)` after the handle and outside the locked sections.
  It reacquires the lock on every exit path if the handle still owns an id.
- The HDF5 lock is not recursive. Wrapper methods such as `getId()` and most free functions that access HDF5 ids in
  `hdf5::` and `hdf5::support::` take the lock themselves. Examples include `hdf5::GetTypeFromId()` and
  `hdf5::support::StringForHDFType()`. Check each function before calling it inside a locked block. If it takes the
  lock, call it outside the block or use its `...Locked` variant where one exists.
- `close()` keeps an id that HDF5 refuses to close, so the caller can try again. The destructors and move assignments
  of the wrappers and of `ChunkedDataInfo` lock only when they own an id, and call `closeAndRelease()` once per id,
  so no close runs outside the lock.
- Move file, group and dataset wrappers as their own types. Both `H5ObjectIO` and `H5ContainerIO` protect
  their moves because the base classes transfer metadata without the id.
- For writes, see
  [Check the file close and the stream state before you report a successful write](algorithms-and-results.md#check-the-file-close-and-the-stream-state-before-you-report-a-successful-write).
- Turn off HDF5 error printing only with `H5ErrorPrintingGuard`. Keep it around the call that is allowed to fail,
  and declare it after the HDF5 lock guard when you hold the HDF5 lock.
- In OrientationAnalysis, a file opened through EbsdLib's `H5Utilities::openFile()` or `createFile()` is held in an
  `EbsdLibFileIdHandle`, which closes it through `H5Utilities::closeFile()`. Hold `support::ApiLock()` around
  EbsdLib calls that access HDF5, including getters that can read on cache misses. Release the lock before
  invoking callbacks, updating widgets or accessing a store that can call HDF5.
- After `H5FileIO::close()` succeeds or `releaseId()` transfers ownership, use a factory to open a file again.
  File wrappers never reopen a stored path implicitly. Dataset and group wrappers support lazy opens.
- Query metadata with `getClassType()`, `getTypeDescription()` and `getAttributeClass()` when the caller only needs
  the class or a display name. These queries keep temporary ids inside the locked section.
- Check the close status before publishing a bounded read or handing out ownership from a checked operation.
  The destructor can retry a retained id but cannot report the failure to the caller.

**Example of the broken rule:** `H5DatasetIO::writeString()` returned success when `H5Dcreate()` failed, and then called
`H5Dclose()` on the invalid id (issue #2060, PR #2074). The move assignment of `H5ObjectIO` overwrote its id without
closing it. Before the handles, `develop` had 244 direct close calls in `src` and `test` and eight places that switched
the HDF5 error handler off and on. Many functions kept an id open across a call that took the lock and closed it in a
second locked block, so an early return or an exception leaked the id or closed it without the lock.

**Why:** an id that stays open keeps its file open. On Windows the file stays locked, so it cannot be replaced or
written again. The HDF5 library in the vcpkg build is not thread-safe, so a close outside the lock can corrupt the
library state while another thread uses it. A close that fails after a write can lose data, and an unchecked close
reports success anyway. The error handler is global to the process, so a switch that misses its restore on one return
path silences HDF5 errors for the whole application.

**What to look for:**

- `H5Dclose(`, `H5Sclose(`, `H5Tclose(`, `H5Gclose(`, `H5Aclose(`, `H5Fclose(`, `H5Pclose(` outside
  `H5IdHandle.hpp`, including raw closes in scope guards.
- `H5Eset_auto` outside `H5ErrorPrintingGuard.hpp`, except in tests that install a counting error handler to check
  that HDF5 error output stays silent or that a failed close holds the HDF5 lock.
- A `hid_t` local variable that receives the result of an HDF5 open, create or copy call without handing it to a
  handle or wrapper at once.
- A handle that can close an id outside the HDF5 lock, or a call inside the locked block to a function that takes the HDF5 lock.

**Pattern to use:** `H5DatasetIO::writeString()`:

```cpp
const hid_t parentId = getParentId();
const std::string namePath = getNamePath();
const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
const DatatypeIdHandle datatype{H5Tcopy(H5T_C_S1)};
// ... set the size and padding, create the dataspace ...
DatasetIdHandle dataset{H5Dcreate(parentId, namePath.c_str(), datatype.get(), space.get(), H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT)};
if(!dataset.isValid())
{
  return MakeErrorResult(-20604, fmt::format("Cannot create HDF5 dataset '{}'.", namePath));
}
// ... write ...
if(dataset.close() < 0)
{
  return MakeErrorResult(-20606, fmt::format("Cannot close HDF5 dataset '{}'.", namePath));
}
```
