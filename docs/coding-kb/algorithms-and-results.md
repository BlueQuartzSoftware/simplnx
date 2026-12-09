# Algorithms and results

Part of the [coding knowledge base](README.md). Read when you change an algorithm, code that returns a `Result`, writes
a file, or runs a long loop.

## Range-check every index that comes from data

**Rule:** a feature id, phase, face label or `NeighborList` entry used as an index into another array is checked before
the access. Preflight cannot see these values, so the check runs at the start of execute, or inside the main pass when
that pass reads each value before it uses it and writes no output until the pass ends. For an unmasked one-component
`Int32Array`, call the `ValidateFeatureIdsToFeatureAttributeMatrixIndexing()` overload that takes `shouldCancel`. For
other inputs, scan the minimum and maximum. A masked filter checks only the ids it uses, with the same mask and sentinel
rules as execute. A negative value is out of range unless the code skips it before it indexes. An index that comes from
a parameter value (for example **Phase Index**) is checked in preflight. Header values are also available in preflight.
Check a file-derived symmetry index before a preview lookup, including the unknown-structure sentinel.

**Example of the broken rule:** `ComputeNumFeatures` indexed its ensemble output with unchecked Feature Phases
(PR #1766). The Direct algorithms of QuickSurfaceMesh and SurfaceNets transferred selected feature data without the
bounds check that their Scanline algorithms had (PR #1765). The EBSD reader phase previews indexed orientation operations
with an unsupported symmetry sentinel, which caused preflight crashes (issue #1867).

**Why:** a value read from data can be anything; an unchecked index writes or reads out of bounds.

**What to look for:** `featureArray[featureIds[i]]`, `phaseArray[phases[i]]` or a neighbor-list entry used as an index
with no prior check of its sign and upper bound.

**Pattern to use:** `ValidateFeatureIdsToFeatureAttributeMatrixIndexing()` in `DataArrayUtilities`; the checked phase
scan in `ComputeNumFeaturesFilter`.

## Give the same result from the in-core and out-of-core algorithms

**Rule:** a filter that dispatches between an in-core (Direct) and an out-of-core (Scanline) algorithm has two copies of
its logic, and both give the same output for the same input. A fix, guard, mask rule or initial value in one path goes
into the other, preferably through a shared helper or a check made before the dispatch. Test both paths: run each test
that reaches the dispatch with `GENERATE(from_range(UnitTest::SelectAlgorithmTestScenariosForInMemoryStores()))` and
`UnitTest::AlgorithmTestScope`. When two algorithms would differ only in how they read and write, write one
implementation over bulk transfers, but only when it is not slower in-core (measure in a Release build and record it in
the pull request).

**Example of the broken rule:** QuickSurfaceMesh Direct and SurfaceNets Direct lacked the feature-transfer bounds check
of their Scanline algorithms (PR #1765). DBSCAN handled a multi-component mask differently in its two algorithms
(PR #1766).

**Why:** a user cannot see which branch ran; two branches that disagree give different results for the same pipeline
depending on the data size and the storage preferences.

**What to look for:** a guard or mask rule present in only one of `<Name>Direct.cpp` and `<Name>Scanline.cpp`; a test
that runs only the in-core branch.

**Pattern to use:** validation before the dispatch; checked transfers in `TupleTransfer.hpp`.

## Build DataPaths from DataPaths

**Rule:** build each `DataPath` from the path that the user selected or that preflight created, never from a name
string or with string operations.

- New child: `parentPath.createChildPath(name)`.
- Sibling: `path.replaceName(newName)`.
- Same relative path under another geometry: `childPath.rebase(oldGeometryPath, newGeometryPath)`.
- Copied or moved subtree: rebase each descendant with `DataPath::rebase(oldPrefix, newPrefix)`; the destination can
  have a different depth.

**Example of the broken rule:** `CopyDataObject` replaced every matching substring of the name in descendant paths, so
`Grain/Grain Data` became `New/New Data`. PR #1765 fixed the same pattern in `CropEdgeGeometry`, `RotateSampleRefFrame`,
`RemoveFlaggedVertices`, `PadImageGeometry`, `ImageGeometryCrop` and `ImageGeometryResample`; the copies failed with
error -5102.

**Why:** a string replacement also changes a parent or child whose name contains the same text, and
`DataPath({geometryName, "Cell Data", name})` is wrong when the geometry is inside a `DataGroup`.

**What to look for:** `StringUtilities::replace(path.toString(), ...)`; a `DataPath` built from a vector of names; an
assumption that source and destination have the same depth.

**Pattern to use:** `DataPath::rebase()`, `createChildPath()` and `replaceName()`, as `CopyDataObjectFilter` uses them.

## Never drop a Result

**Rule:** return every `Result` or merge it into the one the function returns. A later warning or error does not
replace an earlier one.

- Preserve the failure discriminator even when an invalid result has an empty error collection. Test `invalid()`,
  not `errors().empty()`, when deciding whether a sub-call failed. Merging diagnostics must not turn that failure
  into success or invent an error record.
- An error from a sub-call keeps its own code and message; add context, do not replace it with a generic code.
- Every `MakePreflightErrorResult(...)` is returned.
- A parallel task that can fail stores its first failed `Result`, and the caller returns it after the tasks finish.
- In execute, a loop over arrays, objects, tuples or chunks returns the first invalid `Result` with the warnings
  collected so far; it does not collect one error per item. Preflight may merge independent checks.
- When independent calls add errors to one list, collect them in a local `std::vector<Error>` and return them only when
  the list is not empty. Never pass `result.errors()` of a valid `Result`.

**Example of the broken rule:** `ReadImage` discarded the warnings of its crop helper (PR #1765); `ReadImageStack`
dropped the warnings of its substeps, and QuickSurfaceMesh its winding warnings (PR #1767). Issue #1868 lists sub-call
results and warnings discarded in 22 filters. In issue #2042, `MergeResults` selected success from the combined error
count, losing an empty failure through image-transfer accumulation and the public filter completion path.

**Why:** a dropped warning hides a changed result from the user; a dropped error turns a failure into a success.

**What to look for:** a sub-result whose `.value()` is used and whose warnings disappear; `return {}` after a call that
returned a `Result`; a new `Result` that replaces accumulated warnings; a merger that reconstructs validity from
the number of error records rather than the input discriminators.

**Pattern to use:**

```cpp
if(suppressedFaceCount == 0)
{
  return MergeResults(std::move(windingResult), MakeNoFacesPrunedWarning(geometryPath));
}
```

## Check the file close and the stream state before you report a successful write

**Rule:** a writer checks that its output is complete before it returns success. An HDF5 writer closes the file
explicitly and checks the result. A text or binary writer checks the stream state (`fail()` or `bad()`) after the last
write and after `flush()`. On failure it returns an error before `AtomicFile::commit()`, so an incomplete file never
replaces the old one.

**Example of the broken rule:** **Write DREAM3D-NX File** returned success while its `FileIO` object was still in
scope, so the destructor closed the file and discarded the result of `H5Fclose()`; an injected close failure still gave
a valid `Result` (issue #1832; PR #1859 adds `FileIO::closeChecked()`). The same gap is in
`DataStructureWriter::WriteFile()`, `DREAM3D::AppendFile()` and `DREAM3D::WriteXdmf()` (issue #1853), and in
`ExtractPipelineToFile`, `WriteGBCDTriangleData`, `WriteNodesAndElementsFiles` and `WriteSPParksSites` (issue #1868).

**Why:** HDF5 writes buffered metadata when it closes the file, and a stream buffers its last bytes until `flush()`:
successful writes before that do not prove that the file is complete.

**What to look for:** a path-based writer that returns while its file object is still in scope; a stream that is
written and closed without a state check; an atomic-file commit that follows either.

**Pattern to use:** merge the write result and a checked close before the commit, as the path-based write of
`DataStructureWriter` does with `closeChecked()` in PR #1859:
`return MergeResults(std::move(writeResult), fileWriter.closeChecked());`.

## Replace files through InstallReplacementFile

**Rule:** use `InstallReplacementFile()` to replace an existing file with a complete new file. Do not use a bare
replacing `std::filesystem::rename()` or `MoveFileExW()`. Close the replacement file's writer before the rename.

**Example of the broken rule:** `AtomicFile::commit()` used a direct `MoveFileExW()` call on Windows, and
`WriteDREAM3D` used a direct rename for the XDMF file. The out-of-core storage plugin also used a conventional
replace (`BlueQuartzSoftware/SimplnxOoc#39`). A kernel trace showed the
Windows Search indexer (`SearchProtocolHost.exe`) opening the destination six microseconds before a failed replace.
A workload that replaced the same file thousands of times failed in 11 of 17 runs on the CI machine where the
Windows Search service runs, and in 0 of 8 runs on the one where it is disabled.

The following results were measured on NTFS with a `GENERIC_READ` handle open on the destination. The trace recorded the
indexer's share mode, and its access mask is unknown.

| Destination handle share mode | `MoveFileExW` replace | POSIX-semantics replace on NTFS |
| --- | --- | --- |
| Read, write and delete (Windows Search indexer) | `ERROR_ACCESS_DENIED` (5) | Succeeds |
| Read and write without delete | `ERROR_ACCESS_DENIED` (5) | `ERROR_SHARING_VIOLATION` (32) |

**Why:** any open destination handle blocks a conventional Windows replace, even when the handle shares read,
write and delete access. The indexer can hold that handle for only a few microseconds. On NTFS, a POSIX-semantics rename
can replace a destination while a handle with delete sharing is open.

**What to look for:**

- A file writer that publishes a replacement with a direct `std::filesystem::rename()` call.
- A direct `MoveFileExW(MOVEFILE_REPLACE_EXISTING)` call.

**Pattern to use:** call `InstallReplacementFile(replacement, destination)` and report any failure with
`DescribeFileReplacementFailure()`. To request write-through on Windows, use `FileReplacementDurability::WriteThrough`
as `AtomicFile::commit()` does. The helper uses one rename on POSIX. On Windows it tries a POSIX-semantics rename first.
If that step fails, it tries a conventional rename. Other Windows file systems use the conventional rename with the same
bounded retry policy. If both steps fail, the helper returns the POSIX-semantics rename error if it permits a retry.
For other primary errors, it returns the conventional rename error.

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

**Pattern to use:** a check at each interruptible work boundary, as PR #1582 added them; the
`bluequartz-skills:progress-messaging` skill. For an image axis, intersect `[-radius, radius]` with
`[-position, dimension - 1 - position]` using signed arithmetic before iteration. Apply this only when omitted positions
contribute nothing; clipping a neighborhood that repeats clamped boundary samples changes its result.

## Write floating-point data as text that reads back to the same value

**Rule:** write floating-point data with fmt `{}` (shortest round-trip text) or `max_digits10` of the type actually
written. Apply this rule to files, text headers inside binary files, generated code and saved state. Never use `%f`,
`std::fixed`, `{:.Nf}`, `std::to_string(float|double)`, `digits10` or default stream precision for this data. A precision
that the user selects or that a file-format specification fixes is an exception; name the applicable contract.

**Example of the broken rule:** these writers lose floating-point data (issue #1927):

- `WriteAvizoUniformCoordinate.cpp`, `WriteAvizoUniformCoordinate::generateHeader()`, writes the `BoundingBox` with
  `%f`, including the text header in binary files. PR #1919 fixes this case.
- `WriteAvizoRectilinearCoordinate.cpp`, `WriteAvizoRectilinearCoordinate::writeData()`, writes ASCII coordinates with
  `%f`. `WriteVtkRectilinearGrid.cpp`, `WriteVtkRectilinearGrid::writeCoords()`, does the same (issue #1908 item L29;
  PR #1915).
- `WriteLAMMPSFile.cpp`, `WriteLAMMPSFile::operator()()`, writes bounds and atom coordinates with `{:f}`.
  `WriteINLFile.cpp`, `WriteINLFile::operator()()`, uses fixed stream formatting for header values and data rows.
- `WriteLosAlamosFFT.cpp`, `WriteChunkedData()` and `WriteDirectData()`, writes Euler angles with `{:.3f}`.
  `WriteGBCDTriangleData.cpp`, `WriteGBCDTriangleData::operator()()`, uses `{:0.4f}` for angles, normals and areas.
- `WriteGBCDGMTFile.cpp`, `WriteGBCDGMTFile::operator()()`, uses `%.1f` for misorientation parameters and `%f` for data
  rows. `WriteStatsGenOdfAngleFile.cpp`, `WriteEulerLine()`, uses fixed stream formatting with precision 8.
- `WriteNodesAndElementsFiles.cpp`, `WriteValue<T>()`, writes floating-point node data with fixed stream formatting
  and precision 4.
- `ConvertHexGridToSquareGrid.cpp`, `Converter::operator()()`, writes `.ang` rows with default stream precision.
  Its `modifyAngHeaderLine()` calls `StringUtilities::number()` with `digits10` for XSTEP and YSTEP.
- `Dream3dIO.cpp`, `WriteGeomXdmf()` for `ImageGeom`, writes XDMF origin and spacing with default stream precision.
  `OStreamUtilities.cpp`, `TupleWriter::write()`, uses 8 digits for float32 and 16 for float64 (issue #1867).
- `WriteAbaqusHexahedron.cpp`, `writeNodes()`, and `WriteAbaqusCrystalPlasticity.cpp`, `WriteNodes()`, format computed
  float64 coordinates with `{:.9g}`. Float32 inputs do not make the double expressions safe to write with 9 digits.
- `wrapping/python/utils/simplnx_utilities.py`, `_encode_float()`, rounds numeric parameters before it generates
  Python code.

**Why:** fixed decimal places turn small nonzero values into zero. Too few significant digits change a value when a
reader parses the text. `digits10` describes the decimal-to-binary guarantee, not the binary-to-text-to-binary
guarantee. Wider arithmetic can require more digits than the input type.

**What to look for:**

- `%f`, `{:f}`, `{:.Nf}`, `std::fixed`, `std::to_string()` or default stream precision on exported floating-point data.
- `digits10`, or a precision selected from the input type before arithmetic produces a wider type.
- Text in a binary header, a saved-state string or generated numeric code that passes through display formatting.
- Tiny positive values that become zero, or nearby values that become the same text.
- A claimed precision exception without a named user setting or file-format requirement.

**Pattern to use:** prefer `fmt::format("{}", value)`, as `WriteVtkStructuredPoints.cpp`,
`WriteVtkStructuredPoints::operator()()`, writes spacing and origin. For streams, use
`std::defaultfloat << std::setprecision(std::numeric_limits<T>::max_digits10)` for the type actually written.
`MhaImageIO.cpp`, `MhaImageIO::writePixelData()`, sets float32 `max_digits10` on a fresh stream with default notation.
Reset a prior fixed notation explicitly with `std::defaultfloat`. For printf, use
`fprintf(file, "%.*g", std::numeric_limits<T>::max_digits10, static_cast<double>(value))` for float32 or float64 `T`.

## Write floating-point output through a saturating cast

**Rule:** a filter whose output type can be an integer type (for example an output type that follows the input type)
writes each computed finite floating-point value through `image_processing::detail::SaturateCastFromDouble<U>()`, which
clamps it to the range of `U`, and reports one warning with the number of clipped values. A NaN or an infinity computed
for an integer output is an error that names the value's index and the output type; it is never written as 0. The
general rule is in the numeric-correctness reference of `cpp-best-practices`.

**Exact integer arithmetic:** A filter can use a wider integer output when its documented contract allows the type
change and the wider type can hold the exact result. Apply the same type mapping in preflight and execution. When
an exact result can exceed the widest supported type, check the input bounds before calculating. Document the
output type and the effect on downstream filters.

**Example of the broken rule:** `ExpImageFilter`, `LogImageFilter`, and `TanImageFilter` previously cast their computed
results straight to integer output. Exp and Log now produce Float64 for integer input. Tan produces Float32.
`SquareImageFilter` previously cast the UInt8 square of 16 straight to UInt8. It now returns the exact UInt16 value 256
and checks the bounds of 64-bit inputs before multiplying (issue #1874).

**Why:** a `static_cast` of NaN or an out-of-range floating-point value to an integer type is undefined behavior.

**What to look for:** `static_cast<U>(floatingExpression)` where `U` can be integral.

**Pattern to use:** `SaturateCastFromDouble<U>()` in
`simplnx/Utilities/ImageProcessing/ImageProcessingFilterUtilities.hpp` for finite values; the nonfinite integer-output
error and the clipping warning of `SmoothingRecursiveGaussianImageFilter` and `CurvatureFlowImageFilter` (PR #1888).

## Decide NaN and infinity handling by where the value comes from

**Rule:** NaN and positive and negative infinity (nonfinite values) are handled by where the value comes from:

- **Parameter values.** Floating-point `NumberParameter` and `VectorParameter` checks reject NaN and infinity
  by default. A parameter can explicitly allow them when the filter documentation defines their meaning.
  Other parameter types apply their own validation, for example to allow NaN in a floating-point fill value.
- **Values read from a file:** the reader rejects a nonfinite value where the format requires a finite one, with an
  error that names the file and the field. Header values are available in preflight: check signed header dimensions
  before converting them to a shape, and require finite, positive steps before creating a geometry. Keep an explicit
  format-specific zero default only where the reader documents it. For image origins, image spacing and rectilinear
  bounds, see [Validate geometry metadata before assigning it](geometry.md#validate-geometry-metadata-before-assigning-it).
- **Floating-point input arrays.** The caller is responsible for supplying data suitable for the filter. Do not add a
  parameter, validation pass, warning or error solely to detect or report NaN or infinity in the user's array.
  Keep the checks required to compute valid indices and perform safe conversions. Apply the same arithmetic on
  in-memory and out-of-core paths.
- **Element-wise floating-point results.** Element-wise math can produce an IEEE result such as NaN from the square
  root of a finite negative value. When integer input can produce a fraction or NaN, the output type is floating point.
- **A computed value written to an integer output:** see
  [Write floating-point output through a saturating cast](#write-floating-point-output-through-a-saturating-cast).
- **A result that is undefined for degenerate input** (a zero-length vector, an all-zero quaternion) is NaN in a
  floating-point output, and the documentation says so. It is not reported as bad input data.

These rules apply to new filters and to filters a change already fixes; changing an existing filter's output type or
failure behavior to meet them is a breaking change that its pull request names.

**Example of the broken rule:** **Compute Bounding Box Stats** gives two different wrong answers for Float32 values
{NaN, 1, 2}: the in-core algorithm treats NaN as equal to every value (`Equivalent()` in
`ComputeBoundingBoxStatsDirect`) and reports one unique value and a NaN median, and the out-of-core algorithm sorts with
`operator<`, which is undefined when a value is NaN (issue #1867). **Compute Array
Histogram** groups values with the same equality test, and the shared statistics helpers in `StatisticsCalculations.hpp`
and `HistogramUtilities.hpp` sort and key floating-point values with `operator<`. `ComputeArrayMinMax` is not NaN-aware
(issue #1874). **Invert Intensity Image** accepts a NaN **Maximum** and writes 0 to every integer pixel (issue #1873).
The EBSD readers passed unchecked header dimensions and steps to Image Geometry creation (issue #1877).

In #2026, both copies of the MultiThresholdObjects custom-mask test tried values far beyond the integer limits.
Both passed while preflight accepted NaN for integer masks, as well as `2^63` for int64 and `2^64` for uint64.
Converting either integer maximum to float64 rounds it up to the first invalid value. Test that exact value
and the adjacent representable float64 on the valid side.

**Why:** ordered comparisons with NaN are false. Sorting a mixture of NaNs and finite values with ordinary less-than
comparisons can violate the ordering the sort requires. Converting NaN or infinity to an integer is undefined behavior.
Guard these operations where they occur.

**What to look for:**

- `std::sort`, `std::stable_sort`, `std::map`, `std::set` or `std::unique` over floating-point input values;
- an equivalence written as `!(a < b) && !(b < a)` on floating-point values;
- a threshold, tolerance or bin index computed from an input value with no finiteness test;
- a parameter check written as `value < 0` or `value <= 0`, which NaN passes;
- a header dimension or step passed to `CreateImageGeometryAction` without a sign and finiteness check.

**Pattern to use (issue #1874):**

- Otsu Multiple Thresholds fits the histogram using finite, mask-selected samples. Test the labels of the finite
  samples with a NaN first and with it later. The filter makes no guarantee about the label of a nonfinite input.
- Threshold Maximum Connected Components uses finite intensities for its search bounds and assigns Outside Value to
  nonfinite pixels. If no finite samples exist, fill with Outside Value. Upper Boundary is a finite numeric cutoff. If the cutoff is below the lowest finite pixel value after native conversion, fill with Outside Value and issue one warning.
- Write Image preserves raw floating-point pixels. In color-table mode, finite values establish the palette range.
  Masked pixels use the mask color. Unmasked nonfinite pixels use the first palette color, including when there are
  no finite samples.

## Copy every field that sets behavior when you clone an object

**Rule:** the `clone()` of an action or a parameter keeps all of its configuration. Pipeline node `deepCopy()` and
`copySegment()` keep persistent settings, including comments and disabled state. Pipeline value operations also keep
the pipeline's disabled state. When a constructor gets a new argument, update the copy paths in the same change.
Test copies with values that are not the defaults. For actions, apply the original and copy to separate
`DataStructure`s and compare. For pipeline nodes, check the copied settings and serialized JSON, then change the
copy's metadata and verify that the source keeps its values. Pipeline copy construction and copy assignment share
child nodes with the source. Move construction and move assignment transfer the existing child nodes. Preserve
these contracts when adding fields.

**Example of the broken rule:** five geometry-creation actions (`CreateGeometry1DAction`, `CreateGeometry2DAction`,
`CreateGeometry3DAction`, `CreateRectGridGeometryAction`, `CreateVertexGeometryAction`) lost their created geometry path
when cloned (PR #802). PR #1838 added length units to geometry creation, and a cloned `CreateImageGeometryAction`
reverted to Micrometer. Pipeline filter copies lost comments and disabled state; Pipeline copies, segments and value
operations lost disabled state. Placeholder filters also lost their current disabled state when copied (issue #1807).

**Why:** the framework copies actions and parameters through `clone()` (see `AnyCloneable`) with no visible call at
the filter. The DREAM3D writer uses pipeline copy paths to embed the pipeline. A field that a copy loses can change
the output or replay behavior without an error.

**What to look for:** a constructor that gets a new argument while its copy paths are not part of the change; a
pipeline copy that copies only the wrapped filter and arguments; a placeholder copy that restores stale JSON state.

**Pattern to use:**

```cpp
return std::make_unique<CreateImageGeometryAction>(getCreatedPath(), m_Dims, m_Origin, m_Spacing, m_CellDataName,
                                                   m_Units);
```

For pipeline nodes, copy persistent metadata explicitly through the existing accessors. Read a placeholder's current
disabled flag from the node, because it can differ from the saved JSON. Do not copy the complete
`AbstractPipelineNode` base: parent pointers, observers and cached execution results belong to the current node.
`test/PipelineSaveTest.cpp` covers independent node copies and the existing shared-child Pipeline value operations.

## Determine symmetry support from Crystal Structures, not phase numbers

**Rule:** use a validated phase index to read Crystal Structures, then compare that property with the named
supported symmetry. Apply this distinction to computations and support warnings. Keep phase-zero and same-phase
eligibility policies separate from symmetry support.

**Example of the broken rule:** ComputeSlipTransmissionMetrics skipped cubic material at phase 2;
ComputeBoundaryStrengths warned for cubic phase 2 but missed noncubic phase 1. Evidence: #1861 (BUG: C01:
Copy-paste index drift in 15 filters), PR #1919 (BUG: Fix copy-paste index drift in 15 filters), and #1880 finding
#3.

**Why:** a phase number identifies an ensemble tuple; it does not encode that tuple's crystal structure.

**What to look for:**

- `phase == 1` or `phase != 1` deciding cubic support, including warning-only branches. Trace the operand: a
  crystal-structure value and a phase index are different domains.

**Pattern to use:** the Crystal Structures lookup and named `Cubic_High` comparisons in
`ComputeSlipTransmissionMetrics::operator()()`. Test cubic material at phase 2 and noncubic material at phase 1;
relabeling the same material must not change its symmetry eligibility.

## Read histogram bin ranges as stored lower/upper pairs

**Rule:** `FillBinRanges` stores two scalars per bin: lower and upper at offsets `2*b` and `2*b+1`. Do not
interpret that buffer as `N+1` edges or reconstruct counting widths from stored, possibly truncated bounds. Modal
lookup uses the original counting parameters and classification policy, then reads the selected stored pair.

**Example of the broken rule:** ComputeArrayHistogramByFeature used an unscaled bin offset;
ComputeArrayHistogram's Direct and Scanline lookups inferred an edge sequence. For ranges `{0,2,2,4}`, mode 2 must
select `{2,4}`, not `{2,2}` or `{2,3}`. Evidence: #1861 (BUG: C01: Copy-paste index drift in 15 filters) and PR
#1919 (BUG: Fix copy-paste index drift in 15 filters).

**Why:** paired storage repeats interior boundaries, and integer bounds can truncate the counting width. An
edge-based interpretation selects the wrong interval.

**What to look for:**

- A `FillBinRanges` consumer using `ranges[b]` / `ranges[b+1]`, `ranges.size()-1` as the bin count, or a width
  reconstructed from stored bounds.

**Pattern to use:** `StatisticsCalculations::findModalBinRange()` in `StatisticsCalculations.hpp`, with the
caller's existing counting policy and eligibility. Test a nonzero modal bin and assert the stored pair
independently, including integer ranges with fractional counting widths.
