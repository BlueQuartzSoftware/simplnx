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
(PR #1766). The EBSD reader phase previews indexed orientation operations with an unsupported symmetry sentinel, which
caused preflight crashes (issue #1867). PR #1765 fixed two Direct algorithms that skipped the bounds check.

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

**Example of the broken rule:** QuickSurfaceMesh Direct and one other Direct algorithm lacked the feature-transfer
bounds check of their Scanline algorithms (PR #1765). DBSCAN handled a multi-component mask differently in its two
algorithms (PR #1766).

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
`Grain/Grain Data` became `New/New Data`. PR #1765 fixed the same pattern in `CropEdgeGeometry` and five other filters;
the copies failed with error -5102.

**Why:** a string replacement also changes a parent or child whose name contains the same text, and
`DataPath({geometryName, "Cell Data", name})` is wrong when the geometry is inside a `DataGroup`.

**What to look for:** `string_utilities::Replace(path.toString(), ...)`; a `DataPath` built from a vector of names; an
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

**Example of the broken rule:** QuickSurfaceMesh dropped its winding warnings (PR #1767; PR #1765 fixed similar
drops). Issue #1868 lists sub-call results and warnings discarded in 22 filters. In issue #2042, `MergeResults`
selected success from the combined error count, losing an empty failure through image-transfer accumulation and the
public filter completion path.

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

**Example of the broken rule:** **Write DREAM3D-NX File** returned success while its `H5FileIO` object was still in
scope, so the destructor closed the file and discarded the result of `H5Fclose()`; an injected close failure still gave
a valid `Result` (issue #1832). `H5FileIO::close()` returns a `Result<>` that reports a failed close.
PR #2085 fixed the unchecked close in `DataStructureWriter::WriteFile()` and `dream3d::AppendFile()`. The stream in
`dream3d::WriteXdmf()` still goes unchecked (issue #1853). Issue #1868 describes the same gap in four filters.

**Why:** HDF5 writes buffered metadata when it closes the file, and a stream buffers its last bytes until `flush()`:
successful writes before that do not prove that the file is complete.

**What to look for:** a path-based writer that returns while its file object is still in scope; a stream that is
written and closed without a state check; an atomic-file commit that follows either.

**Pattern to use:** merge the write result and a checked close before the commit. `H5FileIO::close()` and
`H5DatasetIO::close()` return a `Result<>`, so the writer merges the close result before it returns or commits, as
`dream3d::WriteFile()` does with `result = MergeResults(std::move(result), fileWriter.close());`. HDF5 writes a file
only when its last holder closes, so close every group, dataset and attribute wrapper before the file:
`H5FileIO::close()` refuses with -20623 while one is open. A successful `close()` means that `H5Fclose()` succeeded
for that id. It cannot see every holder (a file mounted into another file stays open until it is unmounted), so a
writer that publishes the file first releases every other holder it controls. A test of the close injects the
failure with the driver in `simplnx/UnitTest/FailCloseVfd.hpp`, as the "Writers report a failed file close" test
does. A test that only counts open ids after a successful write passes even when the writer discards the close
result.

## Replace files through InstallReplacementFile

**Rule:** use `InstallReplacementFile()` to replace an existing file with a complete new file. Do not use a bare
replacing `std::filesystem::rename()` or `MoveFileExW()`. Close the replacement file's writer before the rename.

**Example of the broken rule:** `AtomicFile::commit()` used a direct `MoveFileExW()` call on Windows, and
`WriteDREAM3D` used a direct rename for the XDMF file (another case: `BlueQuartzSoftware/SimplnxOoc#39`). A kernel
trace showed the Windows Search indexer (`SearchProtocolHost.exe`) opening the destination six microseconds before a
failed replace. A workload that replaced the same file thousands of times failed in 11 of 17 runs on the CI machine
where the Windows Search service runs, and in 0 of 8 runs on the one where it is disabled.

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

## Write floating-point data as text that reads back to the same value

**Rule:** write floating-point data in files, text headers inside binary files, generated code and saved state with fmt
`{}` (shortest round-trip text) or `max_digits10` of the type actually written. Never use `%f`, `std::fixed`, `{:.Nf}`,
`std::to_string(float|double)`, `digits10` or default stream precision for this data. The exception is a precision
that the user selects or that a file-format specification fixes; name that contract.

**Example of the broken rule:** `WriteAvizoUniformCoordinate::generateHeader()` writes the `BoundingBox` with `%f`,
including the text header in binary files (PR #1919 fixes this case). `WriteAbaqusHexahedron::writeNodes()` formats
computed float64 coordinates with `{:.9g}`; float32 inputs do not make the double expressions safe to write with 9
digits. Issue #1927 lists 14 other places that lose floating-point data (see also issue #1908 item L29, PR #1915 and
issue #1867).

**Why:** fixed decimal places turn small nonzero values into zero, and too few significant digits change a value when
a reader parses the text. `digits10` is the decimal-to-binary guarantee, not the binary-to-text-to-binary one. Wider
arithmetic can need more digits than the input type.

**What to look for:**

- `%f`, `{:f}`, `{:.Nf}`, `std::fixed`, `std::to_string()`, `digits10` or default stream precision on exported
  floating-point data.
- A precision taken from the input type when arithmetic produces a wider type.
- Display formatting on a binary header, a saved-state string or generated numeric code.
- Tiny positive values that become zero, or nearby values that become the same text.
- A precision exception with no named user setting or file-format requirement.

**Pattern to use:** prefer `fmt::format("{}", value)`, as `WriteVtkStructuredPoints::operator()()` writes spacing and
origin. For streams, use `std::defaultfloat << std::setprecision(std::numeric_limits<T>::max_digits10)` for the type
actually written, as `MhaImageIO::writePixelData()` does for float32. Reset a prior fixed notation explicitly with
`std::defaultfloat`. For printf, use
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

**Example of the broken rule:** `ExpImageFilter` and two other math filters previously cast their computed results
straight to integer output; Exp now produces Float64 for integer input. `SquareImageFilter` previously cast the UInt8
square of 16 straight to UInt8. It now returns the exact UInt16 value 256 and checks the bounds of 64-bit inputs before
multiplying (issue #1874).

**Why:** a `static_cast` of NaN or an out-of-range floating-point value to an integer type is undefined behavior.

**What to look for:** `static_cast<U>(floatingExpression)` where `U` can be integral.

**Pattern to use:** `SaturateCastFromDouble<U>()` in
`simplnx/Utilities/ImageProcessing/ImageProcessingFilterUtilities.hpp` for finite values; the nonfinite integer-output
error and the clipping warning of `SmoothingRecursiveGaussianImageFilter` and `CurvatureFlowImageFilter` (PR #1888).

## Decide NaN and infinity handling by where the value comes from

**Rule:** handle NaN and positive and negative infinity (nonfinite values) by their source:

- **Parameter values.** Floating-point `NumberParameter` and `VectorParameter` checks reject them unless the parameter
  explicitly allows them and the filter documentation defines their meaning. Other parameter types apply their own
  validation, for example to allow NaN in a floating-point fill value.
- **Values read from a file:** reject a nonfinite value where the format requires a finite one, with an error that
  names the file and the field. In preflight, check signed header dimensions before converting them to a shape, and
  require finite, positive steps before creating a geometry. Keep an explicit format-specific zero default only where
  the reader documents it. For image origins, image spacing and rectilinear bounds, see
  [Validate geometry metadata before assigning it](geometry.md#validate-geometry-metadata-before-assigning-it).
- **Floating-point input arrays.** The caller supplies suitable data. Add no parameter, validation pass, warning or
  error only to detect or report nonfinite values in the user's array. Keep the checks needed for valid indices and
  safe conversions, and use the same arithmetic on in-memory and out-of-core paths.
- **Element-wise floating-point results** can be NaN, for example the square root of a finite negative value. When
  integer input can produce a fraction or NaN, the output type is floating point.
- **A computed value written to an integer output:** see
  [Write floating-point output through a saturating cast](#write-floating-point-output-through-a-saturating-cast).
- **A result that is undefined for degenerate input** (a zero-length vector, an all-zero quaternion) is NaN in a
  floating-point output, and the documentation says so. It is not reported as bad input data.

These rules apply to new filters and to filters a change already fixes. Changing an existing filter's output type or
failure behavior to meet them is a breaking change that its pull request names.

**Example of the broken rule:** **Compute Bounding Box Stats** gives two different wrong answers for Float32 values
{NaN, 1, 2}. In-core, `Equivalent()` in `ComputeBoundingBoxStatsDirect` treats NaN as equal to every value (one unique
value, NaN median). Out-of-core, the `operator<` sort is undefined with NaN (issue #1867). Issues #1873, #1874 and
#1877 record similar defects.

In #2026, both copies of the MultiThresholdObjects custom-mask test used values far beyond the integer limits and
passed while preflight accepted NaN for integer masks, `2^63` for int64 and `2^64` for uint64. Each integer maximum
rounds up to that first invalid value in float64. Test it and the adjacent representable float64 on the valid side.

**Why:** ordered comparisons with NaN are false, so a less-than sort over NaNs and finite values can break the
ordering the sort requires, and converting NaN or infinity to an integer is undefined behavior. Guard these
operations where they occur.

**What to look for:**

- `std::sort`, `std::stable_sort`, `std::map`, `std::set` or `std::unique` over floating-point input values;
- `!(a < b) && !(b < a)` as a floating-point equivalence;
- a threshold, tolerance or bin index computed from an input value with no finiteness test;
- a parameter check written as `value < 0` or `value <= 0`, which NaN passes;
- an unchecked header dimension or step passed to `CreateImageGeometryAction`.

**Pattern to use (issue #1874):**

- Otsu Multiple Thresholds fits the histogram to finite, mask-selected samples and guarantees no label for a
  nonfinite input. Test the labels of the finite samples with a NaN first and with it later.
- Threshold Maximum Connected Components takes its search bounds from finite intensities and assigns Outside Value to
  nonfinite pixels, or to every pixel when no finite samples exist. Upper Boundary is a finite numeric cutoff. If it
  is below the lowest finite pixel value after native conversion, fill with Outside Value and issue one warning.
- Write Image preserves raw floating-point pixels. In color-table mode, finite values set the palette range, masked
  pixels use the mask color, and unmasked nonfinite pixels use the first palette color, even with no finite samples.

## Copy every field that sets behavior when you clone an object

**Rule:** the `clone()` of an action or a parameter keeps all of its configuration. Pipeline node `deepCopy()` and
`copySegment()` keep persistent settings, including comments and disabled state, and pipeline value operations keep
the pipeline's disabled state. Update the copy paths in the same change that adds a constructor argument. Test copies
with non-default values. For actions, apply the original and the copy to separate `DataStructure`s and compare. For
pipeline nodes, check the copied settings and serialized JSON, then change the copy's metadata and verify that the
source is unchanged. New fields keep the existing contracts: Pipeline copy construction and copy assignment share
child nodes with the source, and move construction and move assignment transfer them.

**Example of the broken rule:** five geometry-creation actions, among them `CreateGeometry1DAction`, lost their created
geometry path when cloned (PR #802). A cloned `CreateImageGeometryAction` reverted to Micrometer, losing the length
unit that PR #1838 added. Issue #1807 lists the pipeline copy paths that lost comments or disabled state.

**Why:** the framework copies actions and parameters through `clone()` (see `AnyCloneable`) with no call visible in
the filter, and the DREAM3D writer embeds the pipeline through its copy paths. A lost field silently changes the
output or replay behavior.

**What to look for:** a new constructor argument without copy-path changes; a pipeline copy of only the wrapped filter
and arguments; a placeholder copy that restores stale JSON state.

**Pattern to use:**

```cpp
return std::make_unique<CreateImageGeometryAction>(getCreatedPath(), m_Dims, m_Origin, m_Spacing, m_CellDataName,
                                                   m_Units);
```

For pipeline nodes, copy persistent metadata through the existing accessors, and read a placeholder's current
disabled flag from the node, not the saved JSON. Do not copy the whole `AbstractPipelineNode` base: parent pointers,
observers and cached execution results belong to the current node. `test/PipelineSaveTest.cpp` covers independent
node copies and the shared-child Pipeline value operations.

## Determine symmetry support from Crystal Structures, not phase numbers

**Rule:** use a validated phase index to read Crystal Structures, then compare that property with the named
supported symmetry. Apply this distinction to computations and support warnings. Keep phase-zero and same-phase
eligibility policies separate from symmetry support.

**Example of the broken rule:** ComputeSlipTransmissionMetrics skipped cubic material at phase 2;
ComputeBoundaryStrengths warned for cubic phase 2 but missed noncubic phase 1. Evidence: #1861 and PR #1919
(copy-paste index drift in 15 filters), and #1880 finding #3.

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
select `{2,4}`, not `{2,2}` or `{2,3}`. Evidence: #1861 and PR #1919 (copy-paste index drift in 15 filters).

**Why:** paired storage repeats interior boundaries, and integer bounds can truncate the counting width. An
edge-based interpretation selects the wrong interval.

**What to look for:**

- A `FillBinRanges` consumer using `ranges[b]` / `ranges[b+1]`, `ranges.size()-1` as the bin count, or a width
  reconstructed from stored bounds.

**Pattern to use:** `StatisticsCalculations::findModalBinRange()` in `StatisticsCalculations.hpp`, with the
caller's existing counting policy and eligibility. Test a nonzero modal bin and assert the stored pair
independently, including integer ranges with fractional counting widths.
