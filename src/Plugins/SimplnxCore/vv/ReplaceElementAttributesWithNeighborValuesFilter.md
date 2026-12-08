# V&V Report: ReplaceElementAttributesWithNeighborValuesFilter

|        |              |
|--------|--------------|
| Plugin | SimplnxCore |
| SIMPLNX UUID | `65128c53-d3be-4a69-a559-32a48d603884` |
| SIMPLNX Human Name | Replace Element Attributes with Neighbor (Threshold) |
| DREAM.3D v6.5.171 equivalent | `ReplaceElementAttributesWithNeighborValues` (OrientationAnalysis plugin, SIMPL UUID `17410178-4e5f-58b9-900e-8194c69200ab`) |
| Verified commit | *<filled at SBIR deliverable assembly>* |
| Status | COMPLETE |
| Sign-off | Nathan Young, 2026-07-21; second engineer: Matthew Marine, 2026-07-22 |

## At a glance

| Aspect | Current state |
|--------|---------------|
| Algorithm Relationship | Minor changes to `ReplaceElementAttributesWithNeighborValues` in DREAM.3D v6.5.171. SIMPLNX retains the face-neighbor rules, preserves the comparison value's type, and transfers numeric tuples one Z slice at a time. |
| Oracle (confirmed) | Classes 1 and 4 use four synthetic sections and seven hand-derived line-fixture cases in `test/ReplaceElementAttributesWithNeighborValuesTest.cpp`. All pass in CI. |
| Code paths enumerated | 28 of 34 paths exercised. Gaps include cancellation before the first pass, I/O failures and other comparison types. |
| Tests today | 13 plugin test cases: synthetic replacement, archive regression, SIMPL conversion, geometry cell tuple counts, seven loop-termination and Cell Data regressions, a hidden real-store regression and a hidden data generator. Two additional cases in the SimplnxOoc repository check threshold counts. |
| Exemplar archive | `6_6_replace_element_attributes_with_neighbor.tar.gz` is used by the archive regression. The test loads the same file as input and reference; the independent oracle is in the synthetic test. |
| Legacy comparison | Run against DREAM.3D v6.5.171 on 2026-07-21. LessThan and GreaterThan each matched all 125 ConfidenceIndex and 125 Marker values. On 2026-12-07 both DREAM3D-NX storage modes reproduced both archived outputs. Neither fixture stalls. |
| Bug flags | None. |
| V&V phase | COMPLETE. Three defects are fixed, including the loop-termination defect. |

## Summary

`ReplaceElementAttributesWithNeighborValuesFilter` replaces a cell that fails the threshold by copying the Boolean and numeric tuples of the geometry's Cell Attribute Matrix from the best passing face neighbor. Four synthetic sections and seven line-fixture cases check analytical values, threshold saturation, copying to other arrays and loop termination; all pass in CI. Three defects are fixed; in loop mode, a pass that selects no replacement now returns `-15002`.

## Algorithm Relationship

*Classification:* Minor changes

*Evidence:* `src/Plugins/SimplnxCore/src/SimplnxCore/SimplnxCoreLegacyUUIDMapping.hpp` maps the legacy UUID to this filter; both implementations use six face neighbors, while SIMPLNX preserves the candidate type and transfers one Z slice at a time.

## Oracle

*Class:* 1 (Analytical), with 4 (Invariant).

*Applied:* Hand-derived values on a 3×3×3 grid specify replacement of isolated bad cells and preservation of a center with no passing neighbor; invariants check threshold saturation and a changed marker. Hand-derived values on four- and five-cell lines specify the source of every tuple of the comparison, three-component Euler-angle and phase arrays after each loop mode, including the stall error and the changes made before it.

*Encoded:* `src/Plugins/SimplnxCore/test/ReplaceElementAttributesWithNeighborValuesTest.cpp::SimplnxCore::ReplaceElementAttributesWithNeighborValuesFilter: Synthetic neighbor replacement` (four fixture sections) and the seven `[Termination]` cases. All pass in CI.

*Second-engineer review:* Matthew Marine, 2026-07-22.

## Bugs found and fixed

All defects in this table are fixed. DREAM3D-NX v7.4.2 contains the fixes for `ReplaceElementAttributesWithNeighborValuesFilter-D1` and `ReplaceElementAttributesWithNeighborValuesFilter-D2`. The fix for `ReplaceElementAttributesWithNeighborValuesFilter-D3` will be in the DREAM3D-NX release after v7.4.2.

| Deviation | Defect | Affected released versions | Resolution |
|-----------|--------|----------------------------|------------|
| `ReplaceElementAttributesWithNeighborValuesFilter-D1` | A float32 temporary could change the selected neighbor for a float64 or large-integer comparison array. | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was affected. | The best candidate retains the comparison array's numeric type. |
| `ReplaceElementAttributesWithNeighborValuesFilter-D2` | A nonnumeric sibling in the cell AttributeMatrix could cause a failed reference cast during replacement. | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. | The filter copies numeric `IDataArray` siblings and skips other objects. |
| `ReplaceElementAttributesWithNeighborValuesFilter-D3` | With loop mode enabled, a pass that could not replace any failing cell started another identical pass, so the filter ran until cancelled. | DREAM.3D v6.5.171; DREAM3D-NX v7.0.0 through v7.4.2. | A loop pass that selects no replacement returns `-15002`. Loop mode requires the comparison array in the geometry's Cell Attribute Matrix (`-15003`). |

## Code path coverage

28 of 34 paths exercised. The algorithm uses the same rolling slice window in both storage modes and has no separate out-of-core branch.

Source: `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/Algorithms/ReplaceElementAttributesWithNeighborValues.cpp` (388 lines); `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/ReplaceElementAttributesWithNeighborValuesFilter.cpp` (176 lines).

Rows that name a section refer to `SimplnxCore::ReplaceElementAttributesWithNeighborValuesFilter: Synthetic neighbor replacement`. Other test names omit the `SimplnxCore::ReplaceElementAttributesWithNeighborValuesFilter: ` prefix. Each pass selects neighbors from a rolling comparison window and transfers each completed Z slice.

| # | Phase | Path | Test case |
|---|-------|------|-----------|
| 1 | Loop | Cancel before a pass | *Not directly tested in the algorithm. Cancellation requested before execution stops in the filter with `-1` before the first pass (`Cancellation takes priority over stall`).* |
| 2 | Scan | A passing cell skips the neighbor search | `LessThan replaces low voxels and loops until none remain` |
| 3 | Scan | A failing cell increments the count and searches neighbors | `LessThan replaces low voxels and loops until none remain`; `GreaterThan replaces high voxels and loops until none remain` |
| 4 | Scan | Reject the -Z neighbor at the boundary | `LessThan replaces low voxels and loops until none remain` — cell 0 |
| 5 | Scan | Reject the -Y neighbor at the boundary | `LessThan replaces low voxels and loops until none remain` — cell 0 |
| 6 | Scan | Reject the -X neighbor at the boundary | `LessThan replaces low voxels and loops until none remain` — cell 0 |
| 7 | Scan | Reject the +X neighbor at the boundary | `LessThan replaces low voxels and loops until none remain` — cell 26 |
| 8 | Scan | Reject the +Y neighbor at the boundary | `LessThan replaces low voxels and loops until none remain` — cell 26 |
| 9 | Scan | Reject the +Z neighbor at the boundary | `LessThan replaces low voxels and loops until none remain` — cell 26 |
| 10 | Scan | A passing, better candidate becomes the selected source | `LessThan replaces low voxels and loops until none remain` |
| 11 | Scan | Reject a neighbor that fails the threshold | `bad voxel surrounded only by bad neighbors is not replaced (compare1=false skip)` |
| 12 | Scan | Reject a passing neighbor whose value equals the best value | `LessThan replaces low voxels and loops until none remain` — equal candidates at cell 13 |
| 13 | Copy | Copy a selected source into the comparison and marker arrays | `LessThan replaces low voxels and loops until none remain` — exact replaced values and changed center marker |
| 14 | Copy | Preserve cells with no selected source | `bad voxel surrounded only by bad neighbors is not replaced (compare1=false skip)` — center stays 0.1 |
| 15 | Loop | Repeat when loop mode is enabled and the pass counted failing cells | `LessThan replaces low voxels and loops until none remain` |
| 16 | Loop | Exit after a pass counts no failing cells | `LessThan replaces low voxels and loops until none remain`; `GreaterThan replaces high voxels and loops until none remain` |
| 17 | Loop | Stop after one pass when loop mode is disabled | `loop disabled performs a single pass`; `bad voxel surrounded only by bad neighbors is not replaced (compare1=false skip)` |
| 18 | Setup | Select LessThan and prefer larger passing values | `LessThan replaces low voxels and loops until none remain` |
| 19 | Setup | Select GreaterThan and prefer smaller passing values | `GreaterThan replaces high voxels and loops until none remain` |
| 20 | Slices | Read initial slices, rotate the window, read the next slice, and reset source marks after each transfer | `bad voxel surrounded only by bad neighbors is not replaced (compare1=false skip)`; both loop sections |
| 21 | Slices | Process a single Z slice without reading a second slice | `No donor termination`; `Repeated donor propagation`: line fixtures with one Z slice |
| 22 | I/O | Return a first-slice comparison read error | *Not directly tested. Requires an injected read failure.* |
| 23 | I/O | Return a second-slice comparison read error | *Not directly tested. Requires an injected read failure.* |
| 24 | I/O | Return a comparison read error after window rotation | *Not directly tested. Requires an injected read failure.* |
| 25 | I/O | Return a sibling tuple-transfer error | *Not directly tested. Requires an injected transfer read or write failure.* |
| 26 | Copy | Skip a sibling that is not an `IDataArray` | `External comparison array`: single-pass section; a StringArray in Cell Data is unchanged after a tuple is copied |
| 27 | Loop | Cancel after a completed pass; return before the stall check. The filter reports `-1` and earlier tuple writes remain | `Cancellation takes priority over stall`: cancellation requested at the end of the first pass |
| 28 | Dispatch | Compare boolean, integer, or float64 values instead of float32 | *Not directly tested. All executing test cases select a float32 comparison array.* |
| 29 | Loop | Loop mode has failing cells and the pass selected no replacement; return `-15002`, keep earlier tuple writes | `No donor termination`; `Partial progress before stall`: the message names the array, the remaining cell count and the threshold. Covers D3. |
| 30 | Preflight | Accept the comparison array and declare the Boolean and numeric arrays of the geometry's Cell Attribute Matrix modified; single-pass mode also accepts a comparison array outside Cell Data | `Synthetic neighbor replacement`: preflight succeeds in all four sections; `External comparison array`: single-pass section checks the declared paths, the copied tuple and the unchanged external array |
| 31 | Preflight | Reject a comparison array whose tuple count differs from the selected geometry's cell count with error `-15001` | `SimplnxCore::ReplaceElementAttributesWithNeighborValuesFilter: Geometry cell tuple count` — 0, 11, and 13 tuples for 12 cells |
| 32 | Preflight | Loop mode with a comparison array outside the geometry's Cell Attribute Matrix; return `-15003` before any tuple is copied | `External comparison array`: top-level and separate Attribute Matrix inputs, in preflight and execute |
| 33 | Preflight | The selected geometry has no Cell Attribute Matrix; return `-15003` in both modes | `Missing Cell Data` |
| 34 | Preflight | Loop mode accepts a second path to a Boolean or numeric comparison array in Cell Data; a StringArray alias fails parameter validation with `-211` | `Comparison array alias`; the donor case of `real-store termination and donor propagation` in `SimplnxCoreOocStoreContracts` |

## Test inventory

On 2026-12-07 the 11 ordinary plugin cases passed in both builds. The hidden real-store case passed through `SimplnxCoreOocStoreContracts`, and the two SimplnxOoc cases passed in the out-of-core build. The hidden data generator supplies fixtures and does not execute the filter.

| Test case | Status | Notes |
|-----------|--------|-------|
| `SimplnxCore::ReplaceElementAttributesWithNeighborValuesFilter: Generate Test Data` | kept | Hidden (`[.GenerateTestData]`). Writes patterned 20×20×20 and 200×200×200 inputs with confidence, Euler-angle, and phase arrays; does not execute the filter. |
| `SimplnxCore::ReplaceElementAttributesWithNeighborValuesFilter` | kept | Loads the same archive file as input and reference, runs LessThan at 0.1 with loop enabled, compares cell arrays, and checks tuple dimensions. This checks stability on the stored data. |
| `SimplnxCore::ReplaceElementAttributesWithNeighborValuesFilter: Synthetic neighbor replacement` | kept | The V&V added the surrounded-center section to the existing test. Four sections check LessThan, GreaterThan, one pass, and a bad center surrounded by bad neighbors. Checks all 27 values against the threshold in the loop sections, exact replacement values, and a changed center marker. Added by #1644. |
| `SimplnxCore::ReplaceElementAttributesWithNeighborValuesFilter: SIMPL Backwards Compatibility` | kept | The shared loader reads generated 6_4 and 6_5 fixtures. The case checks identity, comments, threshold, comparison, loop, and both input paths. Does not execute replacement. |
| `SimplnxCore::ReplaceElementAttributesWithNeighborValuesFilter: No donor termination` | kept | Four failing cells under both comparisons. Loop mode returns `-15002`; one-pass mode returns success. Every tuple of all three arrays is unchanged. Covers D3. Added by #1974. |
| `SimplnxCore::ReplaceElementAttributesWithNeighborValuesFilter: External comparison array` | kept | A four-cell line with one passing donor and a comparison array at the top level or in a separate Attribute Matrix. Loop mode returns `-15003` in preflight and execute and copies nothing. One-pass mode declares only the Cell Data arrays modified, copies one tuple, and leaves the external array and a StringArray unchanged. Added by #1974. |
| `SimplnxCore::ReplaceElementAttributesWithNeighborValuesFilter: Comparison array alias` | kept | Loop mode through a second path to the comparison array fills the four-cell line from one donor. The selection parameter rejects a StringArray alias with `-211` before the filter checks Cell Data membership. Added by #1974. |
| `SimplnxCore::ReplaceElementAttributesWithNeighborValuesFilter: Missing Cell Data` | kept | A geometry with no Cell Attribute Matrix returns `-15003` with and without looping. Added by #1974. |
| `SimplnxCore::ReplaceElementAttributesWithNeighborValuesFilter: Repeated donor propagation` | kept | One donor fills a four-cell line over three passes under both comparisons, including all three Euler-angle components and the phase value. One-pass mode changes only the adjacent tuple. Added by #1974. |
| `SimplnxCore::ReplaceElementAttributesWithNeighborValuesFilter: Partial progress before stall` | kept | A NaN separator isolates two failing cells after another cell receives its donor tuple. Checks `-15002` with 2 remaining cells and that the completed replacement remains. Covers D3. Added by #1974. |
| `SimplnxCore::ReplaceElementAttributesWithNeighborValuesFilter: Cancellation takes priority over stall` | kept | Cancellation before the first pass or at the end of a complete pass returns `-1`, not `-15002`. The data is unchanged. Added by #1974. |
| `SimplnxCore::ReplaceElementAttributesWithNeighborValuesFilter: real-store termination and donor propagation` | kept | Hidden (`[.OocStoreContract]`). Requires out-of-core stores with backing files for all three arrays. Both comparisons, with and without a donor; the donor case selects a second path to the comparison array. Checks `-15002` or a complete fill. Added by #1974. |
| `SimplnxCore::ReplaceElementAttributesWithNeighborValuesFilter: Geometry cell tuple count` | kept | Checks a 12-cell geometry with comparison arrays of 0, 11, 12, and 13 tuples in another AttributeMatrix. Accepts 12 tuples; otherwise requires one error with code `-15001` and a message that names the array path, tuple count, geometry, and cell count. Added by #1840. |
| `SimplnxCore::ReplaceElementAttributesWithNeighborValuesFilter: Small Correctness` | kept | SimplnxOoc repository. Checks that the count failing the threshold does not increase on a 20×20×20 grid for both comparisons with looping on and off. |
| `SimplnxCore::ReplaceElementAttributesWithNeighborValuesFilter: 200x200x200 Large OOC` | kept | SimplnxOoc repository. Checks that the number below threshold does not increase after looped replacement on a 200×200×200 grid. |

## Exemplar archive

- **Archive:** `6_6_replace_element_attributes_with_neighbor.tar.gz`
- **SHA512:** `319ebdf08b83ce5ec915afda8ee2af1e0952a3ce26b3e65a4171eb3125c7bc6613c3994610bf526f70413c00da9061c3e6c2d867643220d62faa8c3cd79a96cd`
- **Provenance:** `src/Plugins/SimplnxCore/vv/provenance/ReplaceElementAttributesWithNeighborValues.md`

## Deviations from DREAM.3D v6.5.171

See `vv/deviations/ReplaceElementAttributesWithNeighborValuesFilter.md` for the root cause, affected users, and recommendation. This table lists only Part 1.

| Deviation | Observed difference |
|-----------|---------------------|
| `ReplaceElementAttributesWithNeighborValuesFilter-D1` | SIMPLNX retains the comparison value's numeric type when it selects the best neighbor; DREAM.3D v6.5.171 rounds the candidate to float32. |
| `ReplaceElementAttributesWithNeighborValuesFilter-D3` | In loop mode, SIMPLNX returns `-15002` when a pass cannot replace any failing cell, and `-15003` when the comparison array is not in the geometry's Cell Attribute Matrix; DREAM.3D v6.5.171 repeats unchanged passes until cancelled. |
