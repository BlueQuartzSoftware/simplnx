# Progress and cancel

Part of the [coding knowledge base](README.md). Read when the code reports progress, sends status messages, or runs a
loop that can take more than a second.

The API is documented in `simplnx/Filter/IFilter.hpp` (the `MessageHandler` send methods, and when to send a count or a
percent) and `simplnx/Utilities/ThrottledMessageHandler.hpp`. These entries hold the rules that changes keep breaking.

## Check for cancel in every long loop

**Rule:** every loop that can run for a long time checks `shouldCancel` (or `getCancel()`) and has a progress
guarantee: it counts real changes, caps the iterations or applies a timeout. Check `shouldCancel` also between the steps
before the loop, and again after a step that can take a long time (a write, a complete read). A filter that modifies its
input in place may finish once its first in-place write has happened, when its documentation says so.

When a neighborhood traversal discards positions outside a finite contributing domain, intersect its loop bounds with
that domain before iteration, and keep the contributing positions, their order and their weights. A valid large radius
is not invalid merely because the traversal spends time on discarded positions. Cancellation checks remain required.

**Example of the broken rule:** PR #1582 added missing cancel checks to 28 algorithms, among them ComputeAvgCAxes,
ComputeBoundaryStrengths, ComputeGBCDMetricBased, ComputeSchmids, MergeTwins, AlignGeometries, ComputeFeatureClustering,
MultiThresholdObjects and RobustAutomaticThreshold. `PointSampleTriangleGeometry` still has a masked rejection loop with
no cancel check or progress bound (issue #1876). `AdaptiveHistogramEqualizationEngine.hpp` enumerated the full radius
around each voxel and then discarded out-of-image coordinates (issue #1873); `ComputeNeighborhoods.cpp` similarly
enumerates radius-derived bins and discards absent bins (issue #1908).

**Why:** the user cannot stop a long filter, and a loop without a progress guarantee can run forever on bad input. Work
can also keep growing with a valid parameter after the useful neighborhood already covers the data.

**What to look for:** an inner rejection or convergence loop whose outer cancel check is never reached; an expensive
phase with no check between its steps; a radius-driven coordinate or bin loop followed by an out-of-domain `continue` or
an unsuccessful lookup.

**Pattern to use:** a check at each interruptible work boundary, as PR #1582 added them, at the same granularity as
the progress call (see
[Report progress at the work unit the algorithm already has](#report-progress-at-the-work-unit-the-algorithm-already-has)).
For an image axis, intersect `[-radius, radius]` with
`[-position, dimension - 1 - position]` using signed arithmetic before iteration. Apply this only when omitted positions
contribute nothing; clipping a neighborhood that repeats clamped boundary samples changes its result.

## Send progress through the progress methods, never as formatted text

**Rule:** report progress with `sendProgressCount()` or `sendProgressPercent()`, or a throttle's `updateCount()`,
`updatePercent()`, `incrementCount()` or `incrementPercent()`. These set `Message::progress`, which drives the progress
bar. `queueMessage()`, `trySendMessage()` and `sendInfoMessage()` send text with no progress value, so use them only for
status that is not a fraction of a known total.

- A label carries no `%`, no `{}` and no trailing punctuation. The method appends `: 7/40` or `: 42.00%`.
- Use a count for units a user recognizes (iterations, slices, files, arrays) and a percent for tuples, voxels, faces
  and features. Send a count after its unit finishes.
- A loop that sends progress directly, not through a throttle, passes a `ProgressEstimator` estimate as the detail, so
  the user sees the time remaining. A throttle supplies the estimate itself.

**Example of the broken rule:** PR #1760 moved loop progress out of Info messages such as `"Iteration {} of {}"` and
`"(File 2/5)"` in `LaplacianSmoothing`, `ErodeDilateMask`, `CombineStlFiles`, `ReadH5OinaData` and others; those
messages had no progress value, so `nxrunner` and the progress bar could not see them. `IdentifySampleCCL` and
`RemoveFlaggedFeatures` sent one unthrottled message per slice or per feature.

**Why:** text with a hand-formatted fraction never moves the progress bar, and an unthrottled message per item floods
the GUI and slows the loop.

**What to look for:** `queueMessage` or `sendInfoMessage` text containing `{}/{}`, `of {}` or `%`; a new call to
`CalculatePercentComplete()`; a progress label built with `fmt::format` on every iteration; a direct progress send in a
loop with no estimator.

**Pattern to use:** `progressThrottle.reset(total, "Computing cell sums")` before the loop and
`progressThrottle.incrementPercent(chunkSize)` inside it. Format a label that varies once, in `reset()`.

## Share one throttle behind a mutex across worker threads

**Rule:** an algorithm owns one `ThrottledMessageHandler` per phase, never one per worker. `ThrottledMessageHandler` is
not thread-safe: workers reach it only through one method that locks a mutex, and the driver thread sends its own
messages through the same mutex while workers run. Call `reset()` before the workers start, never inside one. Pass the
throttle by reference, and declare a member throttle after the `MessageHandler` reference it uses.

**Example of the broken rule:** before PR #1697, algorithms created a progress messenger per worker, so each thread
sent its own percentage and the bar jumped between them. PR #1760 found `RotateSampleRefFrame` and
`FeatureFaceCurvature` sending driver-thread messages through the raw handler while workers sent progress through a
mutex.

**Why:** `incrementCount()` and `incrementPercent()` add into a plain counter, and `reset()` writes the label and total
while other threads read them. Each throttle also starts its own timer thread, so one per worker multiplies the message
rate by the thread count.

**What to look for:** a `ThrottledMessageHandler` constructed inside a worker functor or lambda; a worker that calls the
throttle or the raw `MessageHandler` directly; a driver-thread `sendInfoMessage()` while workers run, outside the mutex.

**Pattern to use:** `ComputeAvgOrientations::sendThreadSafeProgressMessage()`, which locks `m_ProgressMessageMutex`
and calls `m_Throttle.incrementPercent()`. A worker that needs to send any message, not just progress, gets a
lock-forwarding handler such as `AlignSections::getThreadSafeMessageHandler()`.

## Report progress at the work unit the algorithm already has

**Rule:** call the throttle and check `shouldCancel` once per batch, slab, plane, tile or array, not once per cell. Do
not read the clock to decide when to send; the throttle already does that. Do not split a bulk read, write or copy into
smaller transfers to report a percentage: when a transfer is one operation, announce it with `sendInfoMessage()` and
report it when it finishes.

**Example of the broken rule:** PR #1697 removed `steady_clock::now()` gates from the loop bodies of 27 files. Each read
cost about 15 ns, against 0.25 ns for the throttle's flag and about 1 ns for a typical loop body.

**Why:** a check per cell costs time on every iteration of a loop that runs hundreds of millions of times, and the
throttle drops all but one message per second anyway. Splitting a transfer adds copies and can bypass the store-type
dispatch that picks the fastest path for an out-of-core store; the values stay the same, so tests do not notice.

**What to look for:** a throttle call or cancel check in the innermost loop; `steady_clock::now()` in a loop body; a
bulk copy or dataset read rewritten as a batch loop in a change that only adds progress.

**Pattern to use:** an outer loop over chunks that checks `shouldCancel`, processes the chunk in an inner loop with no
checks, and then calls `incrementPercent(chunkSize)`. A count stride (`if(i % 10000 == 0)`) is fine for a loop whose
body is one element.
