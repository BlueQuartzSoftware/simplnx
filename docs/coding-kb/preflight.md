# Preflight

Part of the [coding knowledge base](README.md). Read when you change `preflightImpl()`, the actions it creates, or any
check on a filter's inputs.

## Run a filter, not its algorithm

**Rule:** a filter checks its inputs in one place: parameter validation and `preflightImpl()`. The algorithm class (the
class that the filter's `executeImpl()` constructs and runs) relies on those checks and does not repeat them, because
`IFilter::execute()` runs them before every `executeImpl()` and a second copy would check the same inputs twice on
every run. An algorithm class is therefore not an entry point for other code. Code that needs a filter's work (another
filter, an algorithm or a test) constructs the filter and runs it: `IFilter::execute()` validates the arguments and
runs `preflightImpl()` before `executeImpl()`, and returns the preflight errors when they fail. `ReadImageStack` runs
`ReadImageFilter` this way for each file of the stack.

- The algorithm still checks what preflight cannot see: array values used as indices, such as feature ids and phases,
  and the result of every read and write (a file can change after preflight).
- A count that an upstream filter computes in execute is only a placeholder in preflight: `QuickSurfaceMeshFilter`
  creates its Triangle Geometry with 0 faces. Do not reject that placeholder in preflight; a check that needs the final
  count (an empty mesh, for example) runs in execute, as `SliceTriangleGeometryFilter` does with warning -62105.
- Do not call `IFilter::preflight()` before `IFilter::execute()`; `execute()` runs preflight itself. Call `preflight()`
  on its own only when the caller needs the preflight result without running the filter.
- Construct an algorithm class directly from other code only in the rare case where its filter cannot do the work.
  That caller then establishes every precondition that the filter's parameters and preflight would have checked, and a
  comment at the call names them.
- Document what the algorithm relies on with `@pre`, written as properties of its inputs
  (`@pre Epsilon and MinPoints are positive.`).
- Test an input check through the filter and assert its error code. Construct the algorithm in a test only when the
  test needs something that the filter hides, and then pass it inputs that preflight accepts.
- A report that an algorithm accepts an input that its filter's preflight rejects, when the algorithm is called
  without the filter, is not a defect. Issue #1887 reported this for the DBSCAN Epsilon; only its NaN case was a
  defect, because the preflight check `Epsilon <= 0` lets a NaN through.

**Example of the broken rule:** an algorithm's `operator()()` called the same static `ValidateInputs()` that its
filter's `preflightImpl()` had already called, so every run checked its inputs twice. During the review of PR #1763, a new empty-mesh check in preflight broke every pipeline that used **Create Surface Mesh
(QuickMesh)**, **Create Surface Mesh (Surface Nets)** or M3C before it ran.

**Why:** `IFilter::execute()` always runs preflight before `executeImpl()`, so an input check in the algorithm never
fails for a caller that runs the filter; it only costs time on every run and adds a second error code and message for
one condition. A caller that bypasses the filter also bypasses parameter validation, which the algorithm cannot
replace.

**What to look for:**

- An algorithm that repeats a parameter or preflight check, including a static `ValidateInputs()` that both
  `preflightImpl()` and `operator()()` call.
- Code outside a filter that constructs the filter's algorithm class instead of running the filter.
- A test that calls an algorithm's `operator()()` to reach an input check.
- A preflight check that rejects a count that an upstream action sets to 0 on purpose.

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
`ComputeFeatureSizesFilter`, `ComputeFeaturePhasesFilter` and `ErodeDilateBadDataFilter` repeated in preflight although
their parameters already made them.

**Why:** a repeated check adds a second error code and message for one condition, and a check placed too late lets the
user run a pipeline that preflight could have rejected.

**What to look for:** preflight code that repeats what a selection parameter guarantees; execute code that first
checks metadata that preflight could have checked.

**Pattern to use:** parameter validation in `IFilter::preflight()`; relational checks in `preflightImpl()`;
value-dependent checks in the algorithm.

## Check tuple counts in preflight

**Rule:**

- **An element array that the filter only reads** has one tuple per geometry element (cells, faces, edges or
  vertices). It may live in any Attribute Matrix. For Image and RectGrid cells use `ValidateCellTupleCount()`; for node
  geometries compare `getNumberOfTuples()` with `getNumberOfFaces()`, `getNumberOfEdges()` or `getNumberOfVertices()`.
  Get the cell count from the geometry, never from `getCellData()->getNumberOfTuples()`.
- **Sibling inputs** that the algorithm reads with the same index have the same tuple count:
  `CheckArraysHaveSameTupleCount()`. Include an optional input (a mask) only when its option is on.
- **Scans stacked into one Image Geometry:** compare every selected scan's columns and rows separately with the
  first scan, using header-only reads in preflight. Recheck the loaded scan against the destination geometry before
  copying cell data, because the file can change after preflight. Equal point counts do not imply equal dimensions.
- **Outputs sized from an Attribute Matrix:** every input that sets the loop count has that matrix's tuple count.
- **A filter that changes Feature Ids, their sibling cell arrays or the Feature Attribute Matrix in place** requires
  Feature Ids in the geometry's own Cell Attribute Matrix. Check membership by object ID, not by path: one DataObject
  can have several DataPaths. Use `ValidateArrayInGeometryCellData()`, `ValidateArraysInGeometryCellData()` and
  `ValidateFeatureAttributeMatrixInGeometry()`, then `MapToGeometryCellDataPath()` before the algorithm compares paths
  or finds sibling arrays. Check the ignored arrays only when the selected operation uses them. A Feature Attribute
  Matrix that a removal uses is a direct child of the selected geometry and differs from its Cell Attribute Matrix.

Every message names both paths and both counts.

**Example of the broken rule:** `AddBadData` did not check its Boundary Euclidean Distances input against the
geometry's cell count, nor did `ComputeFeatureSizes` and `WriteINLFile` (PR #1840). `ErodeDilateBadData`, `FillBadData`
and `RemoveFlaggedFeatures` took the arrays to change from `featureIds.getParent()` without checking that parent, and
compared selected paths as strings (PR #1829). `ReadH5OimDataFilter` and `ReadH5EspritDataFilter` sized a volume from
only the first scan, then copied that many points from smaller later scans without rejecting them (issue #1882).

**Why:** an array with the wrong tuple count is indexed past its end or reads unrelated tuples. A path comparison misses
an array selected through another path to the same Attribute Matrix, and an unrelated parent selects the wrong arrays
to change.

**What to look for:**

- A geometry-indexed input checked only against its siblings, or not at all.
- A multi-scan reader that checks only the first header or compares only the product of columns and rows.
- `featureIdsPath.getParent()` used to find the arrays to change.
- `==` between selected `DataPath`s to decide membership.

**Pattern to use:** `ValidateCellTupleCount()`, `CheckArraysHaveSameTupleCount()` and the membership helpers in
`simplnx/Utilities/DataArrayUtilities.hpp`, as `RemoveFlaggedFeaturesFilter` uses them.

```text
"The selected DataArray 'Mesh/Face Data/Face Labels' has 12 tuples, but the Triangle Geometry 'Mesh' has 24 faces."
```

## Validate derived parameter values in preflight

**Rule:** after parameter validation, `preflightImpl()` checks the derived values it can calculate safely from
the inputs. Accept `min <= max` when the operation defines equal bounds. Write floating-point comparisons so
that NaN fails the check. Before casting a value to a selected array's element type, check that the value fits
that type. A direction or axis parameter uses a nonzero default, and preflight rejects a zero-length vector.
Pass each parameter to the algorithm's input values and use it to change the operation. Remove unused parameters.
When a filter stores the random seed it used, the algorithm uses that same seed so the stored seed reproduces the output.

Validate the derived representation as well as the parameter value. For radii and dimensions, check derived widths,
signed coordinate and loop limits, padded extents, element counts and byte counts before the affected arithmetic or
allocation. If an index depends on an input size, check `0 <= index < count` for every array or axis it selects.
Use the count directly to keep the check valid when the input is empty. For integer destinations, do not use a rounded
floating-point representation of the maximum as an inclusive upper bound. When fractional conversion is supported,
validate the effective value and check related values in the type the consumer uses. Preserve supported equality.
Validate and normalize direction parameters with arithmetic that remains safe for finite nonzero directions, then
use that normalized value.

**Example of the broken rule:** `CreateDataArrayAdvanced` converted negative or fractional tuple dimensions to `usize`;
`InitializeData` accepted a reversed random range; `SliceTriangleGeometry` accepted an invalid slice spacing (all
PR #1763); SurfaceNets accepted a negative smoothing distance and iteration count (PR #1765). `WhiteTopHatImageFilter`
and `BinaryDilateImageFilter` narrowed unsigned radii before constructing kernels, and the constructor also used
unchecked derived sizes; `BinaryProjectionImageFilter` checked against rounded Float64 integer maxima;
`WriteGBCDGMTFileFilter` checked a phase against GBCD tuples but also used it to index Crystal Structures;
`ComputeGBCDPoleFigureDirect` normalized Float32 axes through a squared magnitude that can overflow for finite
components (issue #1873).

**Why:** a cast of an out-of-range or NaN value is undefined behavior, and `value < 0` alone lets NaN through. A value
can also fit its declared type while its derived size, converted value or contextual index is invalid, and a finite
vector can overflow during normalization; checking only the original value leaves these failures reachable.

**What to look for:** a `static_cast` of a parameter before a domain check; `if(value < 0)` on a floating-point value; a
zero step; an unchecked `min`/`max` pair. Look for a fill or replacement value cast to the selected array type
without a range check, and for parameters that do not reach the algorithm. Also:

- radius-derived widths, padding, products or signed loop endpoints computed before validation;
- one selector used with several arrays but checked against only one count; an upper bound written as `count - 1`;
- integer-range guards using floating-point `max()` values; relations checked only before conversion;
- a direction check followed by normalization that squares components in a narrow type.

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
in `MorphologyEngine.hpp` validate derived sizes without constructing the kernel or allocating image values. Check each
contextual count before access and each relation after safe conversion. For a direction, first reject nonfinite
components and the zero vector, scale by the largest absolute component, and normalize the scaled vector with
sufficiently wide arithmetic.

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
- When code walks every child of an Attribute Matrix, handle each array kind (`IDataArray`, `StringArray`,
  `INeighborList`) or return an error that names the array.

**Example of the broken rule:** a `StringArray` selection passed parameter validation and caused `std::bad_cast` in
`ConvertDataFilter::preflightImpl()` (issues #1821 and #1833). The parameter now rejects that selection before
the filter reads it as an `IDataArray`. `CropEdgeGeometry` cast every child of an Attribute Matrix by reference
(PR #1765). QuickSurfaceMesh dereferences a missing Cell Attribute Matrix (issue #1843).

**Why:** `getDataRefAs<T>()` throws `std::out_of_range` for a missing path and `std::bad_cast` for another type.

**What to look for:** `getDataRefAs` in `preflightImpl()` where the selection admits a wider array kind or element type,
a reference cast in a loop over Attribute Matrix children, or an unchecked `getCellData()`.

**Pattern to use:** `getDataAs<Int32Array>()` with a `nullptr` check for a derived path, as
`RequireMinNumNeighborsFilter` does for remapped Feature Ids. See the mask-size check of `DBSCANFilter`, which reads
the selection as `IArray`, and the per-kind handling in `CropEdgeGeometryFilter`.

## Do not allocate or read array data in preflight

**Rule:** preflight runs every time a parameter changes in the GUI, on arrays whose stores are usually placeholders. Its
memory may grow with metadata and short previews, but not with the element data of an array.

- Declare every output through an action. In preflight an action does not allocate element storage:
  `CreateArrayAction` and the array-creation paths of the geometry actions create an `EmptyDataStore`, and
  `CreateNeighborListAction` creates an `EmptyListStore`. Do not create an array with real storage in `preflightImpl()`
  or in a helper it calls.
- `CopyDataObjectAction` and the copy paths of the geometry actions copy the store of their source. In pipeline
  preflight the source is usually a placeholder, so the copy is one too. `CopyArrayInstanceAction` creates a new array
  with the shape and type of its source, a placeholder in preflight.
- Compute output shapes from tuple, element and file-derived counts.
- Metadata may grow with phases, columns, files, tiles, output objects (even one output per input tuple, as in
  `SplitDataArrayByTupleFilter`) and the coordinates along one axis (`RegularizeZSpacingFilter` reads the Z + 1 slice
  bounds). A preview that preflight builds from parameter values holds a few tuples and may grow with the component
  count, as in `InitializeDataFilter`. Apart from these, do not allocate a scratch buffer, vector or set with one entry
  per cell, vertex, face or tuple.
- Do not read element values from a `DataStructure` array; read only its shape, type and counts. An element read from
  an `EmptyDataStore` throws.
- A reader may read past the file header when the format requires it to find or check the output structure
  (`ReadCSVFileFilter` counts the lines of the whole file; `ReadGrainMapper3DFilter` reads whole HDF5 metadata
  datasets). Read only what preflight needs. When a scan passes over array data, hold at most a fixed-size buffer or the
  one record it needs, keep none of the scanned records, check `shouldCancel` during a long scan, and cache the result
  (see "Lock one mutex around a filter's static header cache"). Do not decode image pixels or load an array's data only
  to find metadata.

**Example of the broken rule:** `CreateStringArrayAction::apply()` ignores the mode and allocates every string in
preflight (issue #1892). Geometry import read connectivity data in preflight until PR #1667. NeighborList creation
allocated real lists in preflight until PR #1483.

**Why:** a preflight that allocates or reads array data makes the GUI slow or out of memory for large data, on every
parameter change.

**What to look for:** an action `apply()` that ignores `mode`; populated stores created in preflight; a read of
connectivity or element values in `preflightImpl()`; scratch storage proportional to the element count.

**Pattern to use:** `CreateNeighbors()` in `DataArrayUtilities.hpp`, which selects an `EmptyListStore` in preflight.

## Make the same decisions in preflight and execute

**Rule:** preflight and execute reach the same decision from the same inputs: which arrays are processed, output
names, crop or resample indices, which outputs are enabled. Put the decision in one function and call it from both.

- Check every mode, geometry type and list item (every scan, file and input geometry), not only the first one.
- Execute writes every output that preflight creates, with the shape that preflight gave it.
- Preflight declares every object that execute deletes or changes in place.
- Preflight leaves no temporary objects in the `DataStructure`.

**Example of the broken rule:** `ReadImageStack` computed its physical Z crop indices differently in preflight and
execute, and `ReadImage` clamped a crop below the origin only in one of them (PR #1765).
`InterpolatePointCloudToRegularGrid` declared outputs of one type and wrote another (PR #1763).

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
(PR #1765). `WriteBinaryData` and `WriteNodesAndElementsFiles` still allow it; with equal node and element paths, the
second write truncates the first (issue #1877).

`UncertainRegularGridSampleSurfaceMeshFilter::preflightImpl()` passed the geometry name as the cell-matrix name to
`CreateImageGeometryAction`, then appended `CreateAttributeMatrixAction` for the selected cell matrix. Equal names
caused duplicate creation; different names left the selected matrix outside the geometry's cell-data association.
Evidence: #1800, #1861 (BUG: C01: Copy-paste index drift in 15 filters), and PR #1919 (BUG: Fix copy-paste index
drift in 15 filters).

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

**Rule:** every array in an Attribute Matrix has exactly that matrix's tuple shape: cell, vertex, edge, face,
feature and ensemble matrices alike. Take an array's tuple shape from its owning matrix (`AttributeMatrix::getShape()`)
when the matrix exists. When the same action list creates the matrix, use the shape that action gives it. Grid
geometries need the most care: Image Geometry and Rectilinear Grid Geometry dimensions are `{X,Y,Z}`, but their Cell
Attribute Matrix and cell arrays use `{Z,Y,X}`, as `CreateImageGeometryAction` and `CreateRectGridGeometryAction`
create them. Matching tuple counts is not enough.

**Examples of the broken rule:**

- `UncertainRegularGridSampleSurfaceMeshFilter::preflightImpl()` passed `{X,Y,Z}` to the label-array action although
  `CreateImageGeometryAction` created its cell matrix with `{Z,Y,X}` (#1800).
- `WritePoleFigure` created the intensity arrays of later phases with `{N,N,1}` in execute, while preflight created the
  matrix and the phase-one arrays with `{1,N,N}` (#1894).
- `ResampleRectGridToImageGeomFilter::preflightImpl()` passed the `{X,Y,Z}` output dimensions both to
  `CreateImageGeometryAction` and to every copied cell array.

Evidence: #1861 and PR #1919.

**Why:** reversing or reordering dimensions keeps the tuple count, so a count check misses the error even when the flat
values are unchanged. Tuple-shape checks such as `UnitTest::CheckArraysInheritTupleDims()` then fail, and code that
reads an array's tuple shape sees its axes in the wrong order.

**What to look for:**

- One dimension vector reused for both `CreateImageGeometryAction` or `CreateRectGridGeometryAction` and a cell
  `CreateArrayAction`, without reversing its tuple axes.
- A tuple shape built from literals or geometry dimensions (for example `{dim, dim, 1}`) for an array created in an
  existing Attribute Matrix, often in a later loop pass or in execute.
- An array created in a feature or ensemble matrix with a shape built separately instead of the matrix's shape.

**Pattern to use:** `RegularGridSampleSurfaceMeshFilter::preflightImpl()` uses XYZ for new geometry dimensions and ZYX
for cell tuples; its existing-geometry branch takes the actual cell-matrix shape. `WritePoleFigure` creates later-phase
arrays with `getDataRefAs<AttributeMatrix>(amPath).getShape()`. `CreateRectGridGeometryAction` reverses the grid
dimensions for its Cell Attribute Matrix. Test unequal dimensions such as `{2,3,4}`, assert
geometry `{2,3,4}` and matrix/array tuples `{4,3,2}`, and call `UnitTest::CheckArraysInheritTupleDims()` on the output
DataStructure.
