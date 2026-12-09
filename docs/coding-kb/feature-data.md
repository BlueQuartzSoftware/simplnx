# Feature data

Part of the [coding knowledge base](README.md). Read when the code computes, reads or invalidates Feature (per-feature)
data.

## Do not compute anything for feature 0, and give empty features a defined output

**Rule:** Feature Id 0 marks cells that belong to no feature (mount material or bad data). Code does not compute
anything for feature 0, does not store results in it, and does not treat it as a neighbor feature, unless the user
explicitly asked for that; the filter's documentation then says so. The feature-0 tuple of a per-feature output, and the
tuple of any feature with no cells or faces, get a defined value (normally the output's default) without a calculation:
never 0/0, and never the value of the previous feature. A review flags every computation for feature 0 and asks the
author what feature 0 means there.

**Example of the broken rule:** `ComputeNeighborhoods` included feature 0 as a search source and candidate (PR #1652).
`ComputeShapes` and two other filters divide by zero for an empty feature (issue #1875).

**Why:** feature 0 is not a grain; a value computed for it is meaningless, and a value left over from the previous loop
iteration looks real.

**What to look for:** a feature loop that starts at 0; a division before an empty check; a per-feature output written
only for non-empty features.

**Pattern to use:** the explicit feature-0 and empty-feature handling in `ComputeNeighborhoods`.

## Treat Feature data as stale after a filter changes the cells it was computed from

**Rule:** Feature arrays (`NumElements`, `Volumes`, `EquivalentDiameters`, `Centroids`, `AxisLengths`, `AvgQuats`,
`SurfaceFeatures`, every `NeighborList`, ...) are computed from which cells exist, their Feature Ids and their
positions. A filter that crops, resamples, pads, rotates, translates or smooths the geometry, removes or renumbers
features, or writes Feature Ids in place makes them stale. It never passes old Feature data on as valid: it clears or
updates it, or names every stale array in preflight so that the user computes it again. Code
after such a filter never uses a Feature array computed before it. A filter that renumbers features also maps every
Feature ID stored inside Feature data (the contents of a `NeighborList`), not only the tuple order.

**Example of the broken rule:** **Crop Geometry (Image)** copied the whole Feature Attribute Matrix with its old values
and warned only about NeighborLists, so features cut by the crop kept their old sizes and centroids, and features
outside it kept their tuples. Resample and the feature-removal filters had the same defect (issue #1699; PRs #1748 and
#1913). Issue #1918 lists 17 more filters that still do it.

**Why:** stale arrays keep their names and plausible values, so the results are wrong without any error.

**What to look for:**

- A filter that writes Feature Ids, copies neighbor tuples into all cell arrays (Feature Ids included), shifts sections,
  zero-fills cells, or changes the cell count, origin, spacing or vertex positions, and leaves a Feature Attribute
  Matrix uncleared and unflagged.
- A filter that permutes Feature tuples with `swapTuples()` without mapping the IDs stored in `NeighborList`s.
- An action that copies a Feature Attribute Matrix into a new geometry.

**Pattern to use:** the feature-removal filters (`RequireMinimumSizeFeatures`, `RequireMinNumNeighbors`,
`RemoveFlaggedFeatures`, `KeepRemoveRankedFeatures`) name the stale Feature arrays in preflight and remove the
NeighborLists they cannot keep; the geometry-changing filters clear or flag their Feature Attribute Matrix. Use the
shared helpers in `simplnx/Utilities/FilterUtilities.hpp` for the message, and list in the filter's documentation the
Feature data to compute again.

Before scheduling the clear of a Feature Attribute Matrix, call `ValidateFeatureAttributeMatrixNotElementData` to check
its object ID against the registered element Attribute Matrices of **every** geometry in the DataStructure. A link can
make it another geometry's element matrix, and clearing it would delete that geometry's arrays (PR #1913). In recursive
copies, exclude every link to stale Feature data by object identity; deleting only the top-level copy leaves nested
aliases behind.

## Use the same population in every pass of a statistic

**Rule:** counting, gathering, summing and variance passes use the same eligibility test. Reset the denominator of each
group before the code processes that group.

**Example of the broken rule:** **Compute Feature Average Orientations** counted only cells with a valid phase but
gathered the phase-0 quaternions into its vMF and Watson averages (issue #1659, PR #1664).
`ComputeFeatureNeighborMisorientations` and one other filter reset their neighbor-average denominators in the wrong
loop (PR #1631).

**Why:** the numerator, the denominator and the deviations must describe the same population.

**What to look for:** a statistic with several passes whose `if` conditions differ; a denominator initialized outside
the loop over the groups it counts.

**Pattern to use:** the matching phase and feature predicates of the counting and gather passes in
`ComputeAvgOrientations`.
