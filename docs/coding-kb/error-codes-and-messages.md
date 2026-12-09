# Error codes and messages

Part of the [coding knowledge base](README.md). Read when you add or change an error or warning code, or text that the
user sees.

## Give every condition its own error code

**Rule:** each error condition gets its own error code and each warning condition its own warning code; do not copy
the code of the check above. Filter codes are more negative than -10000, and each filter uses one range of 100 codes.
Shared utilities use codes that no filter uses. Declare each code as a named constant and use the same constant in
preflight and execute for the same condition. Before you use a new code, check that it is unique in the repository and
in open pull requests (`git grep -nE -- "-47512([^0-9]|$)"`; do not rely on `\b`).

**Example of the broken rule:** `AppendImageGeometry` uses -8201 for separate Y and Z mismatches, `ColorToGrayScale`
reuses -10704, `CreateAttributeMatrixAction` reuses -5205 and `RenameDataAction` reuses -6601 (issue #1872, which lists
23 filters). PR #1767 corrected colliding codes in QuickSurfaceMesh Scanline.

**Why:** a shared code cannot tell the user, a test or a support engineer which check fired.

**What to look for:** the same numeric literal in two `MakeErrorResult` calls; a code copied with its surrounding
block.

**Pattern to use:** `constexpr int32 k_ZDimMismatch = -47512;` per condition, checked for uniqueness before use.

## Name the right values in each message, and test the mask first

**Rule:** each error and warning message names the correct values in the correct order, fires only on the condition it
describes, and gives advice the user can act on (see
[Write each message so the user can act on it](#write-each-message-so-the-user-can-act-on-it)). A per-cell
loop tests the mask first: cells that the mask excludes are not validated, counted or grown.

**Example of the broken rule:** `ComputeFZQuaternions` counts out-of-range phases also for masked-out cells and returns
error -49008 for cells it never uses, so a valid input fails; `ReadEnsembleInfo` swaps the key and the phase group in
its message (issue
#1880, which lists wrong or misleading diagnostics in 10 filters).

**Why:** a message with swapped values sends the user to fix the wrong thing, and an error about excluded cells
fails a run that has no problem.

**What to look for:** `fmt::format` arguments in a different order from the placeholders' meaning; validation or
counting before the mask check.

**Pattern to use:** check eligibility (mask, phase) first, as the negative-phase branch of `ComputeFZQuaternions` does.

## Write each message so the user can act on it

**Rule:** an error or warning message says what failed, with the values and objects involved, and what the user can
do about it.

- Show the value that failed a check and the limit it failed: `"The number of sampling points ({}) must be greater
  than zero"`.
- Name every DataArray, geometry, Attribute Matrix and file by its path or name, in single quotes:
  `"Could not find array at path '{}'"`.
- Print a `DataType` with `DataTypeToString()`. Print dimensions with `StringUtilities::FormatDimensions3D()` (XYZ,
  from `ImageGeom::getDimensions()`) and tuple shapes with `StringUtilities::FormatTupleShape3D()` (ZYX, from
  `getTupleShape()`), never as raw integers or unlabeled lists.
- When a choice is out of range, list the valid choices.
- When there is a likely fix, say it: "Check that the directory exists and you have write permissions."
- Leave out `__FILE__`, `__LINE__`, `__func__`, raw enum values and internal function names.
- Use `{}` placeholders. `fmt::format` prints `%s` and `%1` as they are.
- A message that tells the user how to recover (an application dialog, a failed save or recovery) gives, in this order:
  what is affected and what is not, one next action, when to stop and ask for help, and technical details last.

**Example of the broken rule:** PR #1576 rewrote messages in 87 files. `AddBadData` and
`ErodeDilateCoordinationNumber` rejected values without showing them; `ConvertData` printed each `DataType` as an
integer; `RequireMinimumSizeFeatures` and `WriteVtkRectilinearGrid` printed `%1` and `%s` literally; `EdgeGeom` and
`HistogramUtilities` put `__FILE__`, `__LINE__` and `__func__` in errors the user sees.

**Why:** the user sees only the message. Without the value, the object and a next step, they cannot find the input to
change, and a support engineer has to reproduce the run to learn what failed.

**What to look for:** a range or comparison check whose message has no `{}`; a path or name printed without quotes or
not at all; `static_cast<int>` on a `DataType` in a message; `%s`, `%d` or `%1` inside `fmt::format`; a source-location
macro in a message.

**Pattern to use:**

```cpp
return MakePreflightErrorResult(k_DimensionMismatch,
    fmt::format("DataArray '{}' dimensions ({}) do not match Image Geometry '{}' dimensions ({}).",
                arrayPath.toString(), StringUtilities::FormatTupleShape3D(dataStore.getTupleShape()),
                geomPath.toString(), StringUtilities::FormatDimensions3D(imageGeom.getDimensions())));
```
