# Preflight

Part of the [coding knowledge base](README.md). Read when you change `preflightImpl()`, the actions it creates, or any
check on a filter's inputs.

## Run a filter, not its algorithm

**Rule:** a filter checks its inputs only in parameter validation and `preflightImpl()`, which `IFilter::execute()`
runs before every `executeImpl()`. The algorithm class (the class that `executeImpl()` constructs and runs) does not
repeat those checks and is not an entry point for other code. Code that needs a filter's work (another filter, an
algorithm or a test) runs the filter, as `ReadImageStack` runs `ReadImageFilter` for each file, and
`IFilter::execute()` returns any preflight errors.

- The algorithm still checks what preflight cannot see: array values used as indices (feature ids, phases) and the
  result of every read and write, because a file can change after preflight.
- Do not reject in preflight a count that an upstream filter computes in execute: `QuickSurfaceMeshFilter` creates its
  Triangle Geometry with 0 faces as a placeholder. Check the final count (an empty mesh, for example) in execute, as
  `SliceTriangleGeometryFilter` does with warning -62105.
- Do not call `IFilter::preflight()` before `IFilter::execute()`, which runs preflight itself. Call `preflight()` alone
  only to get the preflight result without running the filter.
- Construct an algorithm class directly only in the rare case where its filter cannot do the work. The caller then
  establishes every precondition that the filter's parameters and preflight would check, and a comment at the call
  names them.
- Document the algorithm's assumptions with `@pre`, written as properties of its inputs
  (`@pre Epsilon and MinPoints are positive.`).
- Test an input check through the filter and assert its error code. A test constructs the algorithm only for
  something the filter hides, with inputs that preflight accepts.
- An algorithm that, called without its filter, accepts an input that the filter's preflight rejects is not a defect.
  Issue #1887 reported this for the DBSCAN Epsilon; only its NaN case was a defect, because the preflight check
  `Epsilon <= 0` lets a NaN through.

**Example of the broken rule:** an algorithm's `operator()()` repeated the `ValidateInputs()` call of its filter's
`preflightImpl()`. In the review of PR #1763, a new preflight empty-mesh check broke every pipeline that ran
**Create Surface Mesh (QuickMesh)** or **Create Surface Mesh (Surface Nets)** before it.

**Why:** an algorithm check never fails for a caller that runs the filter, so it only costs time and adds a second error
code and message for one condition. A caller that bypasses the filter also bypasses parameter validation, which the
algorithm cannot replace.

**What to look for:** an algorithm that repeats a parameter or preflight check; an algorithm class constructed outside
its filter, including by a test to reach an input check; a preflight check that rejects a count that an upstream action
sets to 0 on purpose.

**Pattern to use:**

```cpp
// Run another filter from inside an algorithm or a filter.
const ReadImageFilter imageReader;
IFilter::ExecuteResult executeResult = imageReader.execute(importedDataStructure, BuildReadImageFilterArgs(subConfig));
if(executeResult.result.invalid())
{
  return executeResult.result;
}
```

## Put each check at the earliest point that can see its data

**Rule:** a filter checks its inputs at three levels. Put each check at the earliest level that has the information:

1. **Parameter:** structure and value constraints independent of other inputs (`AllowedTypes`,
   `AllowedComponentShapes`, numeric bounds). This runs before `preflightImpl()`.
2. **`preflightImpl()`:** constraints that parameter declarations cannot express, relationships between inputs,
   and checks on geometry and file metadata available in preflight.
3. **Execute:** checks that need array values, such as feature ids or phases used as indices.

Do not repeat a parameter or preflight check in the filter's `executeImpl()` or in its algorithm class.

**Example of the broken rule:** PR #1535 removed geometry and Attribute Matrix existence checks that
`ComputeFeatureSizesFilter`, `ComputeFeaturePhasesFilter` and one other filter repeated in preflight although their
parameters already made them.

**Why:** a repeated check adds a second error code and message for one condition, and a check placed too late lets the
user run a pipeline that preflight could have rejected.

**What to look for:** preflight code that repeats what a selection parameter guarantees; execute code that first
checks metadata that preflight could have checked.

**Pattern to use:** parameter validation in `IFilter::preflight()`; relational checks in `preflightImpl()`;
value-dependent checks in the algorithm.

## Check tuple counts in preflight

**Rule:**

- **An element array that the filter only reads** has one tuple per geometry element (cell, face, edge or vertex), in
  any Attribute Matrix. For Image and RectGrid cells use `ValidateCellTupleCount()`. Take the cell count from
  the geometry. For node geometries use `ValidateMeshTupleCount()` with the vertex or connectivity list and
  its optional Attribute Matrix. For multiple arrays indexed by the same elements use
  `ValidateMeshTupleCounts()` with the mask and the copied arrays. Compare all known counts, including zero.
  For example, a pending face list
  still allows preflight to reject two Face Labels tuples against a three-row Face Attribute Matrix (#1863).
  Check that all required inputs have resolved before execution indexes them.
- **Sibling inputs** read with the same index have the same tuple count. `ValidateSameTupleCount()` is the only way to
  compare the tuple counts of arrays: pass each array with its parameter display name, or one multiple-array selection
  with its one name, and return its error unchanged. Do not compare `getNumberOfTuples()` of two arrays by hand and do
  not write a filter-local helper for it. Include an optional input (a mask) only when its option is on.
- **Scans stacked into one Image Geometry:** in preflight, read only the headers and compare each scan's columns and
  rows separately with the first scan's; equal point counts do not imply equal dimensions. Recheck each loaded scan
  against the destination geometry before copying, because the file can change after preflight.
- **Outputs sized from an Attribute Matrix:** every input that sets the loop count has that matrix's tuple count.
- **A filter that changes Feature Ids, their sibling cell arrays or the Feature Attribute Matrix in place** requires
  Feature Ids in the geometry's own Cell Attribute Matrix. Check membership by object ID, not by path, because one
  DataObject can have several DataPaths: use `ValidateArrayInGeometryCellData()`, `ValidateArraysInGeometryCellData()`
  and `ValidateFeatureAttributeMatrixInGeometry()`, then `MapToGeometryCellDataPath()` before the algorithm compares
  paths or finds sibling arrays. Check the ignored arrays only when the selected operation uses them. A Feature
  Attribute Matrix that a removal uses is a direct child of the selected geometry and differs from its Cell Attribute
  Matrix.

Every message names both paths and both counts.

**Example of the broken rule:** `AddBadData` and two other filters did not check an input against the geometry's cell
count (PR #1840). `ErodeDilateBadData` and two other filters found the arrays to change through an unchecked
`featureIds.getParent()` and compared paths as strings (PR #1829). Two multi-scan readers sized a volume from the
first scan only, then copied that many points from smaller later scans (issue #1882). Sibling counts were compared
through two helpers, one filter-local helper and hand-written comparisons, each with its own message, and eight
filters lacked a check (PR #2157).

**Why:** an array with the wrong tuple count is read past its end or at unrelated tuples, and an unrelated parent
selects the wrong arrays to change.

**What to look for:** a geometry-indexed input checked only against its siblings, or not at all; a multi-scan reader
that checks only the first header or the product of columns and rows; `featureIdsPath.getParent()` used to find the
arrays to change; `==` between selected `DataPath`s to decide membership; `getNumberOfTuples() !=` between two arrays.

**Pattern to use:** `ValidateCellTupleCount()`, `ValidateSameTupleCount()` and the membership helpers in
`simplnx/Utilities/DataArrayUtilities.hpp`, as `RemoveFlaggedFeaturesFilter` uses them.

```text
"The selected DataArray 'Mesh/Face Data/Face Labels' has 12 tuples, but the Triangle Geometry 'Mesh' has 24 faces."
```

## Validate derived parameter values in preflight

**Rule:** after parameter validation, `preflightImpl()` checks every derived value it can safely calculate from the
inputs.

- Accept `min <= max` when the operation defines equal bounds. Write floating-point comparisons so that NaN fails them.
- Before casting a value to a selected array's element type, check that it fits that type. For integer destinations,
  do not use a rounded floating-point maximum as an inclusive upper bound.
- For radii and dimensions, check derived widths, signed coordinate and loop limits, padded extents, and element and
  byte counts before the arithmetic or allocation that uses them.
- Check an index that depends on an input size as `0 <= index < count` for every array or axis it selects. Compare
  with the count directly so the check stays valid for an empty input.
- When fractional conversion is supported, validate the converted value, check related values in the type the
  consumer uses, and preserve supported equality.
- A direction or axis parameter has a nonzero default, and preflight rejects a zero-length vector. Normalize it as the
  pattern below does, safely for every finite nonzero direction, then use the normalized value.
- Every parameter reaches the algorithm and changes the operation; remove unused parameters. When a filter stores the
  random seed it used, the algorithm uses that seed so the stored seed reproduces the output.

**Example of the broken rule:** `CreateDataArrayAdvanced` converted negative or fractional tuple dimensions to `usize`,
and PR #1763 fixed two more filters; PR #1765 fixed a negative smoothing distance and iteration count.
`WhiteTopHatImageFilter` narrowed unsigned radii before constructing kernels and used unchecked derived sizes. Issue
#1873 lists four more filters with derived-value defects.

**Why:** casting an out-of-range or NaN value is undefined behavior, and `value < 0` alone lets NaN through. A valid
value can still give an invalid derived size, converted value or index, and a finite vector can overflow during
normalization.

**What to look for:**

- a `static_cast` of a parameter, fill or replacement value before a range check; `if(value < 0)` on a floating-point
  value; a zero step; an unchecked `min`/`max` pair; a parameter that does not reach the algorithm;
- radius-derived widths, padding, products or signed loop endpoints computed before validation;
- a selector checked against only one of the counts it indexes; an upper bound written as `count - 1`;
- integer-range guards using floating-point `max()`; relations checked only before conversion;
- normalization that squares components in a narrow type.

**Pattern to use:**

```cpp
const float64 dim = rowData[idx];
const float64 upperExclusive = std::ldexp(1.0, std::numeric_limits<usize>::digits);
if(!std::isfinite(dim) || !(dim >= 1.0) || !(dim < upperExclusive) || std::floor(dim) != dim)
{
  return MakePreflightErrorResult(k_InvalidTupleDim, fmt::format("Tuple dimension at index {} must be a whole number in [1, {}), but was {}", idx, upperExclusive, dim));
}
tupleDims.push_back(static_cast<usize>(dim));
```

`ValidateKernelRadius()` in `simplnx/Utilities/ImageProcessing/StructuringElement.hpp` and `ValidateMorphologyLayout()`
in `MorphologyEngine.hpp` validate derived sizes without constructing the kernel or allocating image values. For a
direction, reject nonfinite components and the zero vector, scale by the largest absolute component, and normalize the
scaled vector with wide enough arithmetic.

## Never throw in preflight

**Rule:** `IFilter::preflight()` does not convert exceptions into errors, so an exception in `preflightImpl()` can end
the application. In preflight:

- Use `getDataRefAs<T>()` only when a selection parameter or an earlier check guarantees the object and its type.
  Otherwise use `getDataAs<T>()` and check for `nullptr`. Active `ArraySelectionParameter` and
  `MultiArraySelectionParameter` selections validate the path, array kind, declared element types for data arrays
  and neighbor lists, and declared component shapes (by component count). Declare `GetDataArrayOnlyTypes()` for a selection read as
  `IDataArray`. Declare the accepted element types when the selection allows data arrays or neighbor lists. Use
  `AllowedDataTypesType::StringOnly()` when the only allowed kind is `StringArray`. An empty brace initializer for
  `AllowedDataTypesType` fails to compile. A check that needs only the tuple count reads the selection as `IArray`.
- Use `getCellData()`, `getVertexAttributeMatrix()`, `getFaceAttributeMatrix()` and similar accessors and check for
  `nullptr`: a geometry can have lost its Attribute Matrix.
- Use non-throwing library calls (`std::filesystem::directory_iterator(path, errorCode)`,
  `nlohmann::json::parse(text, nullptr, false)`), or catch and return an error `Result`.
- Check `Result::invalid()` and `std::optional::has_value()` before `.value()`.
- Forward the existing `TupleShapeType` when an output follows a matrix or array. For dimensions computed at
  runtime use `TupleShapeType::Create(dimensions, path.toString())` and propagate an invalid result. The direct
  constructor throws for an empty shape or product overflow. Reserve it for constants or already checked extents.
  `FromStorage({})` describes a rank-zero scalar in storage. Never use it for missing user input.
- When code walks every child of an Attribute Matrix, handle each array kind (`IDataArray`, `StringArray`,
  `INeighborList`) or return an error that names the array.

**Example of the broken rule:** a `StringArray` selection passed parameter validation and caused `std::bad_cast` in
`ConvertDataFilter::preflightImpl()` (issues #1821 and #1833). The parameter now rejects that selection before
the filter reads it as an `IDataArray`. `CropEdgeGeometry` cast every child of an Attribute Matrix by reference
(PR #1765). Another filter dereferences a missing Cell Attribute Matrix (issue #1843).

**Why:** `getDataRefAs<T>()` throws `std::out_of_range` for a missing path and `std::bad_cast` for another type.

**What to look for:** `getDataRefAs` in `preflightImpl()` where the selection admits a wider array kind or element type,
a reference cast in a loop over Attribute Matrix children, or an unchecked `getCellData()`. Look for a throwing
tuple constructor on grid dimensions. An unchecked cell product can wrap to zero and pass an array-length check.
The overflow cases for Scalar Segment Features and Interpolate Point Cloud to Regular Grid in #2167 exercise this path.

**Pattern to use:** `getDataAs<Int32Array>()` with a `nullptr` check for a derived path, as
`RequireMinNumNeighborsFilter` does for remapped Feature Ids. See the mask-size check of `DBSCANFilter`, which reads
the selection as `IArray`, and the per-kind handling in `CropEdgeGeometryFilter`.

## Do not allocate or read array data in preflight

**Rule:** preflight runs on every parameter change in the GUI, usually on placeholder stores. Its memory may grow with
metadata and short previews, never with an array's element data.

- Declare every output through an action. In preflight, `CreateArrayAction` and the array-creation paths of the
  geometry actions create an `EmptyDataStore`, `CreateNeighborListAction` creates an `EmptyListStore`, and
  `CreateStringArrayAction` creates an `EmptyStringStore`. Do not create an array with real storage in
  `preflightImpl()` or in a helper it calls.
- Use `IDataCreationAction::CopyDataObject` to copy objects in an action. It selects
  `DataObject::CopyMode::MetadataOnly` in preflight, including for descendants and arrays referenced by a
  geometry outside its subtree (issue #2065). `CopyArrayInstanceAction` also creates a placeholder.
- When a filter needs array values to determine its output tuple dimensions, declare
  `TupleShapeType::ExecutionDependent()` on the matrix and all affected child actions. Forward the typed shape to
  derived outputs. Keep genuinely known zero and one distinct. The placeholders in #1787 and #1867 made
  ranking reject valid feature tables during pipeline preflight.
- Validate independent parameters immediately. Compare all known counts even when another count is unresolved.
  For an in-place shape change, use `OutputActions::appendExecutionDependentPath()` with the final path to change
  only the preview. The algorithm still receives its original values.
- In execution, resolve a pending matrix or standalone array through its own `resizeTuples()` before accessing
  values. Check the result and acquire store references after the resize. A preview resize stays metadata-only.
  A successful filter must resolve every surviving declared output. Never write a fabricated count to a file.
- Compute output shapes from tuple, element and file-derived counts.
- Metadata may grow with phases, columns, files, tiles, output objects (even one per input tuple, as in
  `SplitDataArrayByTupleFilter`) and the coordinates along one axis (`RegularizeZSpacingFilter` reads the Z + 1 slice
  bounds). A preview built from parameter values holds a few tuples and may grow with the component count
  (`InitializeDataFilter`). Otherwise, do not allocate a scratch buffer, vector or set with one entry per cell, vertex,
  face or tuple.
- Do not read element values from a `DataStructure` array, only its shape, type and counts. An element read from an
  `EmptyDataStore` throws.
- A reader may read past the file header when the format requires it to find or check the output structure
  (`ReadCSVFileFilter` counts all lines; `ReadGrainMapper3DFilter` reads whole HDF5 metadata datasets), but
  only what preflight needs. A scan over array data holds at most a fixed-size buffer or the one record it needs, keeps
  no scanned records, checks `shouldCancel` when long, and caches the result (see "Lock one mutex around a filter's
  static header cache"). Do not decode image pixels or load an array's data only to find metadata.

**Example of the broken rule:** `CreateStringArrayAction::apply()` ignored the mode and allocated every string in
preflight (issue #1892, until PR #2153). Geometry import read connectivity data (until PR #1667) and NeighborList
creation allocated real lists (until PR #1483) in preflight.

**Why:** with large data, the GUI becomes slow or runs out of memory on every parameter change.

**What to look for:** an action `apply()` that ignores `mode`; a populated store, or a read of connectivity or element
values, in `preflightImpl()`; scratch storage proportional to the element count.

**Pattern to use:** `CreateNeighbors()` in `DataArrayUtilities.hpp`, which selects an `EmptyListStore` in preflight.

## Make the same decisions in preflight and execute

**Rule:** preflight and execute reach the same decision from the same inputs: which arrays are processed, output
names, crop or resample indices, which outputs are enabled. Put the decision in one function and call it from both.

- Check every mode, geometry type and list item (every scan, file and input geometry), not only the first one.
- Execute writes every output that preflight creates, with the shape that preflight gave it.
- Preflight declares every object that execute deletes or changes in place.
- Preflight leaves no temporary objects in the `DataStructure`.

**Example of the broken rule:** `ReadImageStack` computed its physical Z crop indices differently in preflight and
execute, and `ReadImage` clamped a crop below the origin only in one of them (PR #1765). PR #1763 fixed a filter that
declared outputs of one type and wrote another.

**Why:** the pipeline plans memory, names and downstream filters from preflight; an execute that decides differently
writes data that no downstream filter expected.

**What to look for:** coordinate, path or option logic written twice; a function that preflight calls with the input
geometry and execute calls with the output geometry.

**Pattern to use:** `ComputeCroppedZRange()` in `ReadImageStackCropping.hpp`, shared by both phases.

## Check every final output path in preflight

**Rule:** for outputs that must stay distinct from their inputs, preflight resolves each output to its final file path
or `DataPath`, after prefixes and suffixes, and rejects:

- two outputs that resolve to the same path (ignore case for file names);
- an output that equals an input;
- a destination that equals or is inside its source;
- a selection that holds a path twice, or a path and its ancestor.

An intentional in-place update or a deferred replacement follows the filter's documented contract and keeps the input
until the replacement is ready (for example **Convert AttributeArray DataType** with **Perform in Place**).

**Example of the broken rule:** `WriteASCIIData` let two selected arrays resolve to the same case-insensitive file name
(PR #1765). Two other writers still allow it, and in one, equal node and element paths make the second write truncate
the first (issue #1877).

`UncertainRegularGridSampleSurfaceMeshFilter::preflightImpl()` passed the geometry name as the cell-matrix name to
`CreateImageGeometryAction`, then appended `CreateAttributeMatrixAction` for the selected cell matrix. Equal names
caused duplicate creation; different names left the selected matrix outside the geometry's cell-data association.
Evidence: #1800, #1861 and PR #1919 (copy-paste index drift in 15 filters).

**Why:** a later write silently replaces an earlier output, or a copy reads from the place it is writing.

**What to look for:** output names built from base names and checked before the suffix is added; no comparison of
outputs with inputs.

- A composite creation action followed by another action for a child it already creates.
  `CreateImageGeometryAction` creates and associates its named Cell Attribute Matrix: pass the selected matrix
  name to that action and do not create that matrix again. Check children as well as top-level output paths. Apply
  the actions in regression tests with equal and distinct geometry/matrix names; a valid action list alone does
  not prove successful creation or the correct association.

**Pattern to use:** the final file-name collision map in `WriteASCIIDataFilter`.

## Match every array's tuple shape to its Attribute Matrix

**Rule:** every array in an Attribute Matrix (cell, vertex, edge, face, feature or ensemble) has exactly that matrix's
tuple shape; matching tuple counts is not enough. Take the shape from the existing matrix
(`AttributeMatrix::getShape()`) or, when the same action list creates the matrix, from that action. Image Geometry and
Rectilinear Grid Geometry dimensions are `{X,Y,Z}`, but their Cell Attribute Matrix and cell arrays use `{Z,Y,X}`, as
`CreateImageGeometryAction` and `CreateRectGridGeometryAction` create them.

**Examples of the broken rule:**

- Compute Triangle Areas, Normals, Centroids and Minimum Dihedral Angle rebuilt a one-dimensional shape from
  the face count (#1867). This flattened multidimensional outputs and required a concrete count during preflight.
  Use the destination face matrix’s `getShape()` after geometry selection validates the lists and known counts.
- `UncertainRegularGridSampleSurfaceMeshFilter::preflightImpl()` passed `{X,Y,Z}` to the label-array action although
  `CreateImageGeometryAction` created its cell matrix with `{Z,Y,X}` (#1800).
- `WritePoleFigure` created later phases' intensity arrays with `{N,N,1}` in execute, while preflight created the
  matrix and the phase-one arrays with `{1,N,N}` (#1894).

#1861 and PR #1919 list more filters.

**Why:** reordered dimensions keep the tuple count and the flat values, so a count check misses them. Then
`UnitTest::CheckArraysInheritTupleDims()` fails and code that reads the tuple shape sees the axes in the wrong order.

**What to look for:**

- One dimension vector passed to `CreateImageGeometryAction` or `CreateRectGridGeometryAction` and, unreversed, to a
  cell `CreateArrayAction`.
- A tuple shape built from literals or geometry dimensions (for example `{dim, dim, 1}`) for an array in an existing
  Attribute Matrix, often in a later loop pass or in execute, or built separately for a feature or ensemble matrix.

**Pattern to use:** `RegularGridSampleSurfaceMeshFilter::preflightImpl()` uses XYZ for new geometry dimensions and ZYX
for cell tuples, and takes the actual cell-matrix shape for an existing geometry. `WritePoleFigure` creates later-phase
arrays with `getDataRefAs<AttributeMatrix>(amPath).getShape()`. Test unequal dimensions such as `{2,3,4}`: assert
geometry `{2,3,4}` and matrix/array tuples `{4,3,2}`, and call `UnitTest::CheckArraysInheritTupleDims()` on the output.
