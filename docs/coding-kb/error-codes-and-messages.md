# Error codes and messages

Part of the [coding knowledge base](README.md). Read when you add or change an error or warning code, or text that the
user sees.

## Give every condition its own error code

**Rule:** Give each error or warning condition its own code. Two filters that report the same kind of problem use
different codes. Each filter owns a block of 100 codes starting at a round number. For example, a block starting at
-21500 contains -21500, -21501 and so on through -21599. For an existing filter, use the next free number in its
range. For a new filter, choose a block more negative than -10000 that is unused in the repository and open pull requests.

A check in shared code reports its own code whichever filter calls it. No filter uses that code for a condition
of its own. If the shared check accepts a code as an argument, pass the calling filter's code.

**Example of the broken rule:** In issue #2175, five filters used -87000 for three unrelated failures.
`AppendImageGeometry` used -8201 for separate Y and Z mismatches, and `ColorToGrayScale` reused -10704
(issue #1872). PR #1767 corrected colliding codes in one Scanline algorithm.

**Why:** A unique code tells a user, test or support engineer which check fired.

**What to look for:** A code copied from another filter or shared check, different conditions that report the same
code, or separate paths through one filter that give different codes for the same condition.

**Pattern to use:** Write a single-use code as a number at the call. When one filter reports the same condition
from several places in a file, give the code a named constant and use it at each site. Follow a file that already
names its codes. Check each new code with `git grep -nE -- "-47512([^0-9]|$)"` and check open pull requests.

## Name the right values in each message, and test the mask first

**Rule:** each error and warning message names the correct values in the correct order, fires only on the condition it
describes, and gives advice the user can act on (see
[Write each message so the user can act on it](#write-each-message-so-the-user-can-act-on-it)). A per-cell
loop tests the mask first: cells that the mask excludes are not validated, counted or grown.

**Example of the broken rule:** `ComputeFZQuaternions` counts out-of-range phases also for masked-out cells and returns
error -49008 for cells it never uses, so a valid input fails; `ReadEnsembleInfo` swaps the key and the phase group in
its message (issue #1880, which lists wrong or misleading diagnostics in 10 filters).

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
- Print a `DataType` with `DataTypeToString()`. Print dimensions with `string_utilities::FormatDimensions3D()` (XYZ,
  from `ImageGeom::getDimensions()`) and tuple shapes with `string_utilities::FormatTupleShape3D()` (ZYX, from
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
                arrayPath.toString(), string_utilities::FormatTupleShape3D(dataStore.getTupleShape()),
                geomPath.toString(), string_utilities::FormatDimensions3D(imageGeom.getDimensions())));
```
