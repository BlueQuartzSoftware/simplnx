# Remove Minimum Size Features

## Group (Subgroup)

Processing (Cleanup)

## Description

This **Filter** removes small **Features** from a segmented dataset and fills in the space they leave behind by expanding their neighbors. Features whose cell count is below the user-specified *Minimum Allowed Features Size* are erased; the remaining features grow outward into the erased cells until every cell is reassigned to a surviving feature.

Cell Feature Ids must be in the selected Image Geometry's Cell Attribute Matrix. The parent of Feature Num. Cells must be a different Attribute Matrix directly under the selected Image Geometry.

This is typically used immediately after segmentation ([Segment Features (Misorientation)](../OrientationAnalysis/EBSDSegmentFeaturesFilter.md) or similar) to discard spurious single-cell or few-cell "grains" that are almost always noise rather than real features.

### Output size during preflight

The number of surviving features depends on the input values. After this step, preflight shows **Execution-dependent** for the Feature Attribute Matrix and the arrays that remain in it. The number of cells stays the same.

### How This Filter Works

1. For each **Feature**, look up its cell count from the input *Feature Num. Cells* array.
2. If the feature's count is below the threshold, mark it for removal. All of its cells are temporarily set to Feature Id 0 ("unassigned").
3. After all small features are removed, the remaining features are *isotropically coarsened* to fill the gaps.

### What is Isotropic Coarsening?

"Isotropic coarsening" is an iterative dilation that grows each surviving feature outward by one cell layer at a time, uniformly in all directions. On each pass, an unassigned cell is given the Feature Id of whichever neighbor feature touches it; if multiple features touch it, one is picked. The process repeats until no unassigned cells remain. The result is that every removed cell is absorbed into the closest surviving feature, with no preferred direction.

### Minimum Size Units

The *Minimum Allowed Features Size* is in **cells** (integer voxel count), not physical units. A threshold of 10 means "remove any feature with fewer than 10 cells," regardless of the image's spacing. To convert a physical-volume threshold into a cell count, divide by the product of the cell spacing (dx * dy * dz).

Entering a number larger than the size of the largest feature produces an error, since every feature would be removed. If the size distribution is unknown, compute feature sizes first with [Compute Feature Sizes](ComputeFeatureSizesFilter.md) and inspect the range.

### Apply to Single Phase

When *Apply to Single Phase* is enabled, the size threshold is applied only to features of the specified phase. Features of other phases are untouched regardless of their size. This is useful when small features are noise in one phase but meaningful in another (e.g., small precipitates in a matrix).

## Algorithm

### What the filter does (conceptually)

The input is a segmented volume: every **Cell** has a **Feature ID** identifying which **Feature** (grain, particle, phase domain, etc.) it belongs to. Small features — often from noise, bad data, or over-segmentation — are frequently not physically meaningful. This filter removes any feature whose voxel count is below a user-specified threshold and then reassigns those voxels to their neighbors so the volume remains fully labeled.

Running the filter leaves the volume without any sub-threshold features and with no "holes" (no voxels left unlabeled), ready for downstream analysis. Any previously-computed **feature-level** data (centroids, average orientations, neighbor lists) is invalidated by the cleanup and must be recomputed.

### Phase 1 — Mark small features as removed

The filter first walks the **per-feature voxel count** array (an array indexed by Feature ID, typically of length "thousands") and marks any feature with a count below the threshold as inactive. If "Apply Single Phase" is enabled, only features belonging to the selected phase are considered.

Then it scans the full per-cell **Feature IDs** volume in 64K-tuple chunks:

1. Bulk-read one chunk of Feature IDs into RAM (`copyIntoBuffer`).
2. For each voxel in the chunk, if its feature was marked inactive, overwrite the voxel's Feature ID with `-1` (the "bad voxel" sentinel).
3. If the chunk contained any modifications, write the chunk back (`copyFromBuffer`); otherwise skip the write.

This replaces a naive per-voxel `setValue(-1)` loop, which would issue one HDF5 chunk-op per voxel on OOC-backed data. Only chunks that actually changed incur a write.

If **every** feature would be removed by the threshold, the filter errors out — this is almost always a sign the user chose the threshold incorrectly.

### Phase 2 — Fill the gaps by majority neighbor vote

After phase 1, every voxel whose feature was too small is sitting at Feature ID `-1`. The filter iteratively relabels these bad voxels by **majority vote among their 6 face-neighbors** (±X, ±Y, ±Z):

1. **Scan pass** — Walk the volume in Z-major order using previous/current/next Feature ID slices. Each bad voxel tallies at most six IDs in a fixed local vote table; the filter does not allocate a counter proportional to the feature or cell count.
2. **Transfer pass** — Process one cell array at a time with rolling three-slice Feature ID and target-array windows. The winning neighbor tuple is copied within those local buffers and each modified target slice is written back in bulk.
3. **Feature IDs last** — Update Feature IDs only after every other cell array. This makes every array observe the same Feature ID snapshot for the iteration and preserves synchronous growth semantics without storing a cell-wide destination/source map.
4. **Iteration** — Repeat until no negative voxel has a non-negative face neighbor. Each iteration grows the surviving features by one cell layer.

### Why the rolling buffer matters

Without it, each bad-voxel evaluation would read six neighbors through per-element OOC access. With rolling slices, all neighbor decisions and tuple transfers use contiguous bulk reads and writes.

### Memory footprint

Cell arrays are processed sequentially, so peak scratch is three Feature ID slices plus three slices of the largest transferred tuple, or four Feature ID slices while Feature IDs themselves are updated. This is `O(Dx * Dy * largest_tuple_width)`. There are no cell-count-wide vectors, maps, or per-array concurrent slabs.

## WARNING: Feature Data Will Become Invalid

By modifying the cell-level Feature Ids, any feature-level data that was previously computed (sizes, centroids, average orientations, etc.) will almost certainly be invalid after this filter runs. Re-run any feature-level computation filters downstream of this one to ensure accurate results.

Preflight lists each Data Array in the Feature **Attribute Matrix** under *Stale Arrays* so you can see which ones to recompute.

## WARNING: NeighborList Removal

If the Cell Feature **Attribute Matrix** contains any *NeighborList* arrays, they will be **removed** because the list of neighbors for each surviving feature has changed. Re-run [Compute Feature Neighbors](ComputeFeatureNeighborsFilter.md) afterward to rebuild the neighbor relationships.

### Required Input Sources

- **Cell Feature Ids** -- produced by a segmentation filter such as [Segment Features (Misorientation)](../OrientationAnalysis/EBSDSegmentFeaturesFilter.md) or [Segment Features (Scalar)](ScalarSegmentFeaturesFilter.md).
- **Feature Num. Cells** -- the cell count per feature, produced by [Compute Feature Sizes](ComputeFeatureSizesFilter.md).
- **Feature Phases** (only when *Apply to Single Phase* is enabled) -- produced by [Compute Feature Phases](ComputeFeaturePhasesFilter.md).

% Auto generated parameter table will be inserted here

## Example Pipelines

+ (02) Small IN100 Full Reconstruction

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
