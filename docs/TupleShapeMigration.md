# Migrating a C++ filter to typed tuple shapes

A field guide for plugin authors using typed tuple shapes in simplnx · C++20

## 1. Start with one filter

**Goal.** Rebuild an existing C++ plugin against the new tuple interfaces while preserving the results of its saved pipelines. Work on a local copy of the plugin. This guide needs no network connection, upload or automated source editor.

**Version boundary.** This guide covers the typed interfaces and deferred storage. If your SDK has only the B+C interface changes, keep concrete output sizes until you upgrade. The deferred storage API adds `OutputActions::appendExecutionDependentPath()` and supports execution-dependent shapes in creation actions.

### Set up a comparison

1. With the old build, run a small representative pipeline. Save the input, filter arguments, output paths, tuple and component shapes, values, warnings and errors.
2. Configure a separate C++20 build against the matching simplnx headers and libraries. Keep the old plugin binaries out of the new application’s plugin directory.
3. Start with one filter that reads an array and creates an output in the same matrix. Port its preflight, execution, helpers and tests together. Build that plugin and compare with the saved run before continuing.
4. After the last filter, rebuild every dependent plugin and library. Verify the plugin loads in the matching application. The C++ binary interface changed.

### Find the edits

Use your IDE’s **Find in Files** on the plugin, including templates and tests. Search for each family separately. Include calls through pointers, references and `auto`.

| Search text | Question to answer |
|---|---|
| `getNumberOfTuples`, `getElementCount`, `getSize`, `empty` | Is the count known here? Does the operation need rows or individual values? |
| `getTupleShape`, `getShape`, `ShapeType` | Can this code forward the shape, or does it need the actual extents? |
| `CreateArrayAction`, `CreateStringArrayAction`, `CreateNeighborListAction`, `CreateAttributeMatrixAction` | Who determines the output layout? |
| `AttributeMatrix::Create`, `AttributeMatrix::Import`, `resizeTuples` | Does this call take a typed shape or a concrete vector? |
| `ValidateSameTupleCount`, `ValidateCellTupleCount` | What should happen when the comparison is undecided? |

## 2. Read the new types

Include `simplnx/Common/TupleShapeType.hpp` wherever you name the new types. The examples use `nx::core` names without qualification, as in a filter implementation file.

| Expression | Return type at this checkpoint |
|---|---|
| `array.getNumberOfTuples()`, `matrix.getNumberOfTuples()` | `TupleCountType`, an `std::optional<KnownTupleCount>` |
| `array.getTupleShape()` | `TupleShapeType` by value |
| `matrix.getShape()` | `const TupleShapeType&` |
| `store.getTupleShape()` | `const TupleShapeType&` for numeric, string and list stores |
| `array.getElementCount()` | `std::optional<usize>` |
| `array.getComponentShape()` | Concrete component dimensions, still a `ShapeType` |

### Four states worth testing

| Construction | Dimensions | Tuple count |
|---|---|---|
| `TupleShapeType({2, 3})` | Two ordered extents | 6 |
| `TupleShapeType({0})` | One zero extent | 0, known |
| `TupleShapeType({1})` | One extent of length one | 1, known |
| `TupleShapeType::ExecutionDependent()` | Unavailable | No value |

A storage scalar has no axes and one tuple. `TupleShapeType::Scalar()` and `FromStorage({})` preserve it. Runtime `Create` rejects an empty dimension list with `-79011` and product overflow with `-79001`.

### Read a count safely

```cpp
const auto count = input.getNumberOfTuples();
if(count.has_value() && count->value == 0)
{
  // Apply the filter's existing empty-input policy here.
}
```

**Watch for code that still compiles.** `if(count)` checks whether the optional contains a value. A known zero passes that test. `*count` is a `KnownTupleCount`. Its `value` data member is the integer. For an element count, the optional already contains a `usize`.

A neighbor list has one tuple per row. Its `getSize()` counts stored entries. Four empty rows have four tuples and zero entries.

## 3. Port the output actions

In `preflightImpl()`, pass the shape straight through whenever the output follows an existing object. Keep the dimensions in the same order. For a grid of X=4, Y=3, Z=2 cells, the cell tuple shape is `{2, 3, 4}`.

Use the action’s own header under `simplnx/Filter/Actions/`, for example `CreateArrayAction.hpp`. Include `simplnx/DataStructure/AttributeMatrix.hpp` to query the parent and `<memory>` for `std::make_unique`.

### Worked example · one scalar per input tuple

The filter receives a validated input path and writes a float array. For an output in an existing Attribute Matrix, take the matrix’s shape. For an independent output, take the input array’s shape. Keep the filter’s existing input and destination checks.

**Before**

```cpp
const ShapeType dims = input.getTupleShape();
actions.appendAction(std::make_unique<CreateArrayAction>(
    DataType::float32, dims, ShapeType{1}, outputPath));
```

**After**

```cpp
const auto* parent =
    data.getDataAs<AttributeMatrix>(outputPath.getParent());
const auto dims = parent == nullptr ? input.getTupleShape()
                                    : parent->getShape();
actions.appendAction(std::make_unique<CreateArrayAction>(
    DataType::float32, dims, ShapeType{1}, outputPath));
```

Here `actions` is an `OutputActions` object. If your filter uses `Result<OutputActions>`, append to its valid payload with `actions.value().appendAction(...)`. If the filter reads one input row per output row, verify count compatibility as shown in section 4.

### Create a matrix and children together

```cpp
const TupleShapeType rows({2, 3});
actions.appendAction(
    std::make_unique<CreateAttributeMatrixAction>(tablePath, rows));
actions.appendAction(std::make_unique<CreateArrayAction>(
    DataType::float32, rows, ShapeType{3},
    tablePath.createChildPath("Vectors")));
actions.appendAction(std::make_unique<CreateStringArrayAction>(
    rows, tablePath.createChildPath("Names")));
actions.appendAction(std::make_unique<CreateNeighborListAction>(
    DataType::int32, rows, tablePath.createChildPath("Neighbors")));
```

The same `rows` supplies all four actions. Only the numeric array in this example has three components. An explicit `TupleShapeType({6})` would flatten the matrix even though it has the same total count.

### When the output count depends on values

In the example above, use `const auto rows = TupleShapeType::ExecutionDependent();` when the filter must read values to count the output rows. Pass that same shape to the matrix and its children. Keep the component dimensions concrete. A row-preserving filter can pass its input shape directly, even when that shape is pending.

In execution, once the algorithm knows the row count, call `matrix.resizeTuples({rowCount})` on the owning Attribute Matrix. Check the returned result before accessing the children. For a standalone array, resize the array itself. The first resize can replace a store, so acquire store references and views after it succeeds. A final count of zero still requires this step.

For an in-place change, call `actions.appendExecutionDependentPath(finalPath)` during preflight. Use the path that survives deferred actions. This marks the output preview as pending while leaving the input values available to the algorithm. A successful filter must resolve every surviving declared output before downstream execution.

## 4. Keep validation early and precise

Continue to check required paths, data types, component counts, parameters and all known bounds in preflight. If only the tuple count is unknown, delay only the check that depends on it. Execution calls preflight again with the actual upstream results.

### Two inputs, two kinds of comparison

There is no shape `operator==`. Use `compareTupleCount` for flat indexing or `compareShape` for ordered axes. Both return `ShapeComparison`.

| Inputs | Compare count | Compare shape |
|---|---|---|
| `{2, 3}` and `{3, 2}` | `Equal` | `Different` |
| `{2, 3}` and `{6}` | `Equal` | `Different` |
| `{0}` and `{1}` | `Different` | `Different` |
| Either input unresolved | `Undetermined` | `Undetermined` |

```cpp
const auto shape = input.getTupleShape();
if(shape.compareTupleCount(matrix.getShape()) == ShapeComparison::Different)
{
  return IFilter::MakePreflightErrorResult(
      mismatchCode, "Select one input tuple per destination row.");
}
```

Use your filter’s existing diagnostic code for `mismatchCode`. If the comparison is undetermined, continue with the other checks. A filter that needs concrete rows at execution must resolve the count before accessing data.

### More than two inputs

Include `simplnx/Utilities/DataArrayUtilities.hpp` for the free validation functions. Supply all participating paths, including an enabled mask. A pending first operand must never hide a mismatch between the next two known arrays.

```cpp
auto checked = ValidateSameTupleCount(data, "Selected Arrays", paths, mismatchCode);
if(checked.invalid())
{
  return IFilter::MakePreflightErrorResult(
      mismatchCode, checked.errors().front().message);
}
```

The return type is `Result<>`. The check rejects missing arrays and conflicting known counts. A valid result allows unresolved counts. Use `CompareTupleCounts` when you need to distinguish `Equal` from `Undetermined`. For inputs from different parameters, pass a vector of `NamedArrayPath` entries so the message identifies each selection. Keep grid checks using `ValidateCellTupleCount`, which accepts a typed count.

## 5. Resolve once before a loop

In execution code that returns `Result<>`, resolve the count before allocating, indexing, subtracting a background row or starting parallel work. Retain any existing cancellation checks, bounds checks and error propagation.

**Before**

```cpp
const usize rows = input.getNumberOfTuples();
for(usize i = 0; i < rows; ++i)
{
  processRow(i);
}
```

**After**

```cpp
auto resolved = ResolveTupleCount(
    input.getNumberOfTuples(), inputPath.toString());
if(resolved.invalid())
{
  return ConvertResult(std::move(resolved));
}
const usize rows = resolved.value();
for(usize i = 0; i < rows; ++i)
{
  processRow(i);
}
```

`processRow` represents the existing loop body. The loop still uses a plain `usize`. A known zero makes zero iterations. If the algorithm skips background, start at row one or verify a nonzero count before subtracting one.

### Choose the right access

| Need | Use |
|---|---|
| Optional count in preflight | `count.has_value()` followed by `count->value` |
| Required count with an error result | `ResolveTupleCount(count, name)` |
| Count already guaranteed by the caller | `RequireTupleCount(count)` throws `std::logic_error` if unresolved |
| Text for a count | `FormatTupleCount(count)` shows a number or `Execution-dependent` |
| Elements in a numeric array | `getElementCount()` returns an optional integer and checks product overflow |
| Concrete sizes | `getSize()`, `size()` and `empty()` can throw on pending input. `ResolveTupleCount` reports `-79012` instead. |
| Memory in a preview | `getMemoryUsageEstimate()` returns an optional byte count. `memoryUsage()` throws when it is absent. |

Do not use a numeric fallback to get code through the compiler. A missing tuple count gives no safe loop bound. A real empty array may still be a valid input.

## 6. Work with concrete dimensions

### Inspect dimensions without copying the vector

```cpp
const auto shape = input.getTupleShape();
const auto dims = shape.dimensions();
if(dims.has_value() && !dims->empty())
{
  const usize fastestAxis = dims->back();
  inspectExtent(fastestAxis);
}
```

`dimensions()` returns an optional read-only span. Keep `shape` alive and unchanged while using the span. Calling `input.getTupleShape().dimensions()` borrows from a temporary and is rejected by the compiler. Check the rank before indexing, including for a resolved storage scalar.

### Validate dimensions entered by a user

```cpp
auto rows = TupleShapeType::Create(requestedDims, tablePath.toString());
if(rows.invalid())
{
  return IFilter::MakePreflightErrorResult(
      rows.errors().front().code, rows.errors().front().message);
}
actions.appendAction(std::make_unique<CreateAttributeMatrixAction>(
    tablePath, rows.value()));
```

`Create` checks an empty dimension list and product overflow. Apply your filter’s own rules for negative, fractional or zero inputs before converting to unsigned dimensions. The direct constructor can throw and is appropriate for trusted dimensions such as fixed constants.

### Pass dimensions to storage APIs

- `shape.requireDimensions()` borrows a concrete vector. It requires a named, live shape.
- `shape.copyDimensions()` returns an owned vector. Use it when changing extents or passing them beyond the shape’s lifetime.
- Both require concrete dimensions and throw if the shape is unresolved.
- `resizeTuples(...)` still takes a concrete `ShapeType`. Resize a matrix once and check the result. Reacquire references and views after resizing. Direct store constructors and `DataArray<T>::CreateWithStore` also use concrete dimensions.

For action inspection, `CreateArrayAction` and `CreateStringArrayAction` expose `dims()`. The matrix and neighbor-list actions expose `tupleShape()`. Each returns a reference to a typed shape.

A known shape during preflight describes metadata. It does not guarantee that values exist. Avoid accessing the array’s values while building output actions.

## 7. Repair common compiler errors

Compiler wording varies. Use the operation in the left column to locate the fix.

| Symptom or old expression | Change to make |
|---|---|
| Cannot convert `TupleCountType` to `usize` | Check the count in preflight or resolve it once in execution. |
| `getNumberOfTuples() == 0` or `count - 1` | Check presence, then use the integer member. Handle zero before subtraction. |
| No matching constructor for a creation action | Use a `TupleShapeType` for tuple dimensions. Keep component dimensions concrete. |
| `AttributeMatrix::Create(data, name, {n})` | Use `AttributeMatrix::Create(data, name, TupleShapeType({n}))`. The same change applies to `Import`. |
| Cannot subscript or iterate `getTupleShape()` | Keep the shape in a local variable and use `dimensions()` or an owned copy. |
| Call to a deleted function involving `dimensions` | An array returns its shape by value. Name that value before borrowing the extents. |
| No conversion from `ShapeComparison` to `bool` | Choose the case you mean. An undetermined comparison cannot prove equality. |
| `validateNumberOfTuples(...).error()` fails to compile | Use `ValidateSameTupleCount` with parameter names and the filter’s error code. Check `invalid()` and retain the path details. |
| A formatter rejects the optional count | Use `FormatTupleCount` or format the checked integer. |

### If the plugin implements its own stores

Synchronize metadata access with resize. Reacquire references and views after any storage change.

- An `IArray` subclass returns `TupleShapeType` by value from `getTupleShape()` and `TupleCountType` from `getNumberOfTuples()`.
- `IDataStore`, `IListStore` and `AbstractStringStore` return `const TupleShapeType&` from `getTupleShape()`. Keep the shape in the store. A reference to a temporary will dangle.
- These store bases derive the count from the shape. Remove obsolete `getNumberOfTuples()` overrides and redundant cached products. Update derived constructors, resize, copy and move operations together.
- In a storage adapter only, `TupleShapeType::FromStorage(dims)` maps an empty vector to a rank-zero scalar. Do not use it to interpret missing user input.

## 8. Verify each migrated filter

Use this checklist on a local build. The examples assume a row-preserving filter unless the case names a different operation.

| Case | Expected observation |
|---|---|
| Empty input `{0}` | Preserve the existing empty-input behavior. An extraction at index 0 fails. |
| Single tuple `{1}` | One real row. A one-row array does not acquire scalar broadcasting just because its count is one. |
| Six tuples `{2, 3}` with three components | Output keeps the ordered extents and the intended component count. |
| `{2, 3}` against `{6}` | A count check succeeds. An exact layout check detects a difference. |
| Two known inputs with 3 and 4 rows | Preflight reports the mismatch and identifies the offending inputs. |
| Value-dependent output | Preflight preserves the unknown count. Execution resolves the matrix and children. Exercise a zero-row result as well. |
| Unknown count with known bad components | The component error is still reported. Test with a metadata fixture if one is available. |
| Saved pipeline with distinct dimensions on each axis | Compare the new result with the original paths, types, tuple order, components and values. |

### Sign-off

- [ ] Clean C++20 build and link against the intended SDK.
- [ ] Plugin loads with its existing filter UUIDs and parameter keys.
- [ ] Preflight accesses metadata only. Check any remaining implicit Boolean tests of counts.
- [ ] Normal, empty, singleton and invalid cases have the expected outcomes.
- [ ] Execution uses concrete loop bounds and reports failures before unsafe access.
- [ ] Reopen a saved output. Compare data and dimensions with the baseline.
- [ ] Run both storage configurations if the plugin supports them.

### Reference files in the public source tree

`src/simplnx/Common/TupleShapeType.hpp` defines the types and accessors. `src/simplnx/DataStructure/IArray.hpp` and `AttributeMatrix.hpp` show the array and matrix contracts. For a complete output-action example, see `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/ComputeFeatureSizesFilter.cpp`. See `test/TupleShapeTest.cpp` for comparisons, `test/DeferredTupleStoreTest.cpp` for first allocation and `test/TupleShapePipelineTest.cpp` for completion checks.

**Filter** ____________________    **Build** ____________________    **Checked by** ____________________
