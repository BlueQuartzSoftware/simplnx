# Concurrency and storage

Part of the [coding knowledge base](README.md). Read when the code uses threads or mutexes, writes a data store, or
allocates from a shape.

## Lock one mutex around a filter's static header cache

**Rule:** `preflightImpl()` and `executeImpl()` are `const`, so data that preflight reads (a file header) and execute
reuses lives in a file-level static cache keyed by an instance id. `IFilter::execute()` runs preflight on the same
instance just before `executeImpl()`, so a successful preflight leaves every entry that execute needs. The cache is
shared by every instance, and the GUI preflights on one thread while a pipeline executes on another: lock one mutex
around every access, in the constructor, the destructor, `preflightImpl()` and `executeImpl()`.

**Example of the broken rule:** `CropImageGeometry` changes its file-static `s_HeaderCache` without a mutex, and so do
the caches of `ReadBinaryCTNorthstar`, `ReadVolumeGraphicsFile`, `ReadCSVFile` and `SplitDataArrayByTuple` (issue
#1876).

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
- A `ParallelDataAlgorithm` or `ParallelTaskAlgorithm` whose workers access a store passes every array they read or
  write to `requireArraysInMemory()` (or `requireStoresInMemory()`). That does not load data: it runs the algorithm
  serially when any listed array is out-of-core. Each call replaces the previous decision, so call it once with all
  arrays, and call `setParallelizationEnabled(false)` after it, not before.

**Example of the broken rule:** `ComputeAvgOrientations::computeVmfWatsonAverage()` ran workers that wrote the
per-feature output stores without a gate (PR #1645 made it serial). `ComputeFeatureFaceMisorientation` was fixed in
PR #1618, and `FeatureFaceCurvature` in PR #1981. `CombineStlFiles` (issue
#1876), `ConvertOrientations` and `PointSampleEdgeGeometry` still launch workers that write shared stores without a gate.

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
accept an overflowing tuple shape (issue #1883), and `StringStore` and `ListStore` erase their data when the product
overflows (issue #1884).

**Why:** a wrapped count allocates a buffer that is too small, and every later index is out of bounds.

**What to look for:** `std::accumulate(..., std::multiplies<>())` over a shape, or `tuples * components * sizeof(T)`,
before an allocation or a member change.

**Pattern to use:** `EmptyDataStore::CheckedPlaceholderProduct()`; the checked `DataStore::resizeTuples()`.
