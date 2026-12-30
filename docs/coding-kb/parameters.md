# Parameters

Part of the [coding knowledge base](README.md). Read when you add or change a parameter in a filter's `parameters()`, or
code that reads a parameter's value.

## Declare the component shape the algorithm reads

**Rule:** when an algorithm assumes a component count for an input `DataArray`, the parameter that selects that array
declares it with `AllowedComponentShapesType`. The declared shape describes the data the algorithm expects, for example
`{{4, 4}}` for a 4x4 matrix. An array matches when it has the same number of components: `{{1}}` accepts `{1, 1}`,
`{{3}}` accepts `{1, 3}` and `{3, 1}`, and `{{4, 4}}` accepts `{16}`. Data read from files often carries such an
equivalent shape. `IsComponentShapeCompatible()` in `ComponentShapeCompatibility.hpp` is the one implementation of this
rule; a filter or algorithm that checks a component shape itself calls it instead of comparing shapes with `==`. The
order of the values in memory is not checked. When a change adds a shape or type constraint to an existing parameter, its pull request lists the shapes and types that
saved pipelines can no longer use. When the code means "number of tuples", call `getNumberOfTuples()`; `getSize()`
returns tuples times components.

**Example of the broken rule:** **Write STL File** accepted a one-component phase array although it reads two phases per
face (PR #1763). PR #1766 added the missing declarations to eight more filters.

**Why:** without the declaration, a three-component array with the right number of tuples passes preflight, and the
algorithm reads it with the wrong stride: wrong output, or a read past the end.

**What to look for:** a fixed-stride read (`index * 3`, `[2 * i + 1]`) of an input whose parameter has no
`AllowedComponentShapes`.

**Pattern to use:**

```cpp
params.insert(std::make_unique<ArraySelectionParameter>(k_FeatureIdsPath_Key, "Cell Feature Ids", "...", DataPath{},
                                                        GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32},
                                                        ArraySelectionParameter::AllowedComponentShapesType{{1}}));
```

## Support every type and value that a parameter accepts

**Rule:** every `DataType` that a parameter allows is handled by the execute code, and every value that preflight
accepts is usable. Either narrow the parameter or support the type. Do not allow `GetAllDataTypes()` when the algorithm
cannot handle `bool`, and do not allow `int8` when the algorithm stores face indices in the label type.

**Example of the broken rule:** `InterpolatePointCloudToRegularGrid` created outputs of the source type, but execute
required `float64`, and a Boolean input reached a dispatch that did not support it (PR #1763). `ComputeNumFeatures`
accepted types beyond its `Int32Array` implementation (PR #1766). PR #1765 fixed a filter that cast its output storage
to the input label type.

**Why:** a type that preflight accepts and execute cannot handle fails only at run time, with a `std::bad_cast` or a
wrong result.

**What to look for:** a broad allowed-type list followed by a fixed typed access (`getDataRefAs<Int32Array>`); an
output-type option that the writing code ignores.

**Pattern to use:** an explicit `int32` selection in `ComputeNumFeaturesFilter`; output-type dispatch in
`RegularGridSampleSurfaceMesh`.

## Declare numeric value bounds on the parameter

**Rule**

Declare value bounds on `NumberParameter` and `VectorParameter`. A filter's `preflightImpl()` leaves checks that a
bound can express to the parameter. A vector bound applies to every component. Floating-point parameters reject
NaN and infinity by default, even without bounds. Choose a valid default and link each mode-specific parameter
to the choices that use it.

**Example of the broken rule**

PR #1964 addressed issue #1873 by adding separate checks for values such as **Hatch Spacing** in
`CreateAMScanPathsFilter::preflightImpl()`. Other filters added their own checks for the same conditions.
Issue #1991 put those checks in the parameter classes.

**Why**

Separate checks can disagree about valid endpoints, miss NaN, or check values that a mode ignores.
`IFilter::preflight()` validates active parameters before calling `preflightImpl()`. Parameter bounds give
filters the same errors and messages for the same invalid values.

**What to look for**

Look for finiteness checks, comparisons with a constant, and loops that apply the same limits to every vector
component in `preflightImpl()`. Check that each default satisfies its own parameter and that mode-specific
parameters have a `linkParameters()` call for each mode that uses them.

**Pattern to use**

```cpp
using BoundsType = Float32ParameterType::BoundsType;
params.insert(std::make_unique<Float32ParameterType>(k_HatchSpacing_Key, "Hatch Spacing",
    "Distance between adjacent scan lines.", 0.14F, BoundsType::Positive()));
```

Use `BoundsType::AtLeast(1)` for integer counts that start at one. Use `BoundsType::NonNegative()` when zero is valid.
For a range with an exclusive lower end and an upper end, chain `andAtMost()` or `andLessThan()`, for example
`BoundsType::GreaterThan(0.0F).andAtMost(180.0F)`.
Keep supported no-op values, such as zero iterations, valid.
Keep parameter combinations, size products, and checks on available geometry metadata in `preflightImpl()`.
Check values that depend on the final geometry in execute.

## Compare a choice with its named value

**Rule:** when the values of an enum are the indices of a `ChoicesParameter`, compare the selected value, and pass
defaults and parameter links, with `to_underlying(Enum::Value)`, never with a raw index such as `== 2`. Keep the order
of the choices and of the enum values stable: a saved pipeline stores the index. When the enum values are not the
indices, map the index through a lookup; never `static_cast` a choice index to the enum.

**Example of the broken rule:** `ReadBinaryCTNorthstar`, `ReadImageFilter` and one other filter used to cast a
**Length Unit** choice index straight to `IGeometry::LengthUnit` (issue #1878). `LengthUnit::Unspecified` is 100, but
it is choice index 27, so the cast gives the wrong unit.

**Why:** a raw index breaks when choices are reordered, and a cast is wrong whenever the enum is not dense from 0.

**What to look for:** `static_cast<SomeEnum>(choiceIndex)`; `== 2` on a choice value.

**Pattern to use:** `RemoveFlaggedFeaturesFilter` uses `to_underlying(...)` for a dense enum.
For a length-unit choice, use `IGeometry::GetLengthUnitFromChoiceIndex()`.

## Convert filesystem paths to and from UTF-8

**Rule:** Use `file_utilities::PathToUtf8` for a filesystem path passed to JSON or HDF5. Use
`file_utilities::PathFromUtf8` to construct a native path from JSON text.

**Example of the broken rule:** FileSystemPathParameter serialized paths with `path.string()` (#2113).
H5FileIO passed the same representation to HDF5 (#2117). FileUtilities needed a safe diagnostic conversion in #2125.

**Why:** On Windows the narrow conversion uses the active code page. It can throw or supply bytes
that JSON and HDF5 interpret as a different file name.

**What to look for:** Check implicit path construction, assignments between paths and strings, and
`path.string()` at serialization, validation and file-open boundaries.

**Pattern to use:** Keep native paths for filesystem operations and UTF-8 strings for text APIs. Convert
at the boundary with the functions declared in `simplnx/Utilities/PathUtilities.hpp`.
