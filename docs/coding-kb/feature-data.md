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
`ComputeShapes`, `ComputeShapesTriangleGeom` and `ComputeSurfaceAreaToVolume` Direct divide by zero for an empty feature
(issue #1875).

**Why:** feature 0 is not a grain; a value computed for it is meaningless, and a value left over from the previous loop
iteration looks real.

**What to look for:** a feature loop that starts at 0; a division before an empty check; a per-feature output written
only for non-empty features.

**Pattern to use:** the explicit feature-0 and empty-feature handling in `ComputeNeighborhoods`.

## Treat Feature data as stale after a filter changes the cells it was computed from

**Rule:** Feature arrays (`NumElements`, `Volumes`, `EquivalentDiameters`, `Centroids`, `AxisLengths`, `AvgQuats`,
`SurfaceFeatures`, every `NeighborList`, ...) are computed from the cell data: which cells exist, their Feature Ids and
their positions. A filter that crops, resamples, pads, rotates, translates or smooths the geometry, removes or renumbers
features, or writes Feature Ids in place makes them stale. Such a filter never passes the old Feature data on as if it
were valid: it clears the affected Feature data, updates it, or names every stale array in preflight so that the user
computes it again. Code after such a filter never uses a Feature array computed before it. When a filter renumbers
features, it maps every Feature ID stored inside Feature data too (the contents of a `NeighborList`), not only the
tuple order.

**Example of the broken rule:** **Crop Geometry (Image)** copied the whole Feature Attribute Matrix with its old values
and warned only about NeighborLists. Features cut by the crop kept their old sizes and centroids, and features entirely
outside it kept their tuples; a user could take `EquivalentDiameters` from a cropped geometry straight into statistics.
Resample and the feature-removal filters had the same defect (issue #1699; PRs #1748 and #1913). Issue #1918 lists 17
more filters that still do it, among them Replace Element Attributes with Neighbor (Threshold), the Align Sections
filters and the NeighborList contents of Randomize Feature Ids.

**Why:** the stale arrays keep their names and plausible values, so nothing downstream fails: the results are wrong
without any error.

**What to look for:**

- A filter that writes Feature Ids, copies neighbor tuples into all cell arrays (Feature Ids included), shifts sections,
  zero-fills cells, or changes the cell count, origin, spacing or vertex positions, while a Feature Attribute Matrix can
  persist, and that neither clears nor flags it.
- A filter that permutes Feature tuples with `swapTuples()` without mapping the IDs stored in `NeighborList`s.
- An action that copies a Feature Attribute Matrix into a new geometry.

**Pattern to use:** the feature-removal filters (`RequireMinimumSizeFeatures`, `RequireMinNumNeighbors`,
`RemoveFlaggedFeatures`, `KeepRemoveRankedFeatures`) name the stale Feature arrays in preflight and remove the
NeighborLists they cannot keep; the geometry-changing filters clear or flag their Feature Attribute Matrix. Use the
shared helpers in `simplnx/Utilities/FilterUtilities.hpp` rather than a new message of your own, and say in the filter's
documentation which Feature data must be computed again.

Before clearing a Feature Attribute Matrix, check its object ID against the registered element Attribute Matrices of **every** geometry in the DataStructure. A link can make one geometry's Feature matrix another geometry's element matrix. Checking only the selected geometry can delete the second geometry's arrays (PR #1913). Use `ValidateFeatureAttributeMatrixNotElementData` before scheduling the clear. During recursive copies, exclude every link to stale Feature data by object identity; deleting only the top-level copy leaves nested aliases behind (PR #1913).

## Use the same population in every pass of a statistic

**Rule:** counting, gathering, summing and variance passes use the same eligibility test. Reset the denominator of each
group before the code processes that group.

**Example of the broken rule:** **Compute Feature Average Orientations** counted only cells with a valid phase but
gathered the phase-0 quaternions into its vMF and Watson averages (issue #1659, PR #1664).
`ComputeFeatureNeighborMisorientations` and `ComputeFeatureNeighborCAxisMisalignments` reset their neighbor-average
denominators in the wrong loop (PR #1631).

**Why:** the numerator, the denominator and the deviations must describe the same population.

**What to look for:** a statistic with several passes whose `if` conditions differ; a denominator initialized outside
the loop over the groups it counts.

**Pattern to use:** the matching phase and feature predicates of the counting and gather passes in
`ComputeAvgOrientations`.
