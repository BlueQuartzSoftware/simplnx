# V&V Report: ComputeFeatureNeighborMisorientationsFilter

|        |              |
|--------|--------------|
| Plugin | OrientationAnalysis |
| SIMPLNX UUID | `0b68fe25-b5ef-4805-ae32-20acb8d4e823` |
| SIMPLNX Human Name | Compute Feature Neighbor Misorientations |
| DREAM.3D v6.5.171 equivalent | `FindMisorientations` (UUID `286dd493-4fea-54f4-b59e-459dd13bbe57`) |
| Verified commit | *<filled at SBIR deliverable assembly>* |
| Status | COMPLETE |
| Sign-off | Michael Jackson, 2026-06-02; second engineer: Nathan Young, 2026-06-09 |

## At a glance

| Aspect | Current state |
|--------|---------------|
| Algorithm Relationship | Minor changes. The port of DREAM.3D v6.5.171 `FindMisorientations` corrects the averaging divisor and checks phase bounds. |
| Oracle (confirmed) | Classes 1 and 4: three analytical fixtures and one invariant fixture in `test/ComputeFeatureNeighborMisorientationsTest.cpp`. All pass in CI. |
| Code paths enumerated | 10 of 16 exercised. Gaps include cancellation, zero-divisor assertions, non-cubic Laue classes and background-only input. |
| Tests today | Ten test cases cover analytical values, invariants, validation, conversion and storage. The out-of-core storage contract suite passed both hidden cases. |
| Exemplar archive | `6_6_stats_test_v2.tar.gz` is retired for this filter's tests. Inline analytical fixtures define the expected outputs. |
| Legacy comparison | Run against DREAM.3D v6.5.171 on 2026-09-17. On 2026-12-07 both storage modes reproduced all five archived DREAM3D-NX outputs. The stock comparison shows the divisor and precision differences (D1 and D2). A local proof version matches all five within the comparison tolerance. |
| Bug flags | None |
| V&V phase | The oracle checks, defect corrections, second-engineer review and legacy comparison are complete. |

## Summary

`ComputeFeatureNeighborMisorientationsFilter` calculates neighbor misorientation angles in degrees when the two features have the same valid Laue class. It can also calculate the mean of those angles, excluding incompatible neighbors. Three Class 1 fixtures and one Class 4 fixture check the outputs; the divisor and phase-bounds defects are fixed.

## Algorithm Relationship

*Classification:* Minor changes

*Evidence:* DREAM.3D v6.5.171 `FindMisorientations::execute()` and the current algorithm use the same nested loops and crystal-structure gate. SIMPLNX corrects the averaging divisor and checks phase bounds.

## Oracle

*Class:* 1 (Analytical), with 4 (Invariant).

*Applied:* Cubic rotations about Z give 5° and 10° neighbor angles and a 7.5° mean; incompatible crystal structures give NaN entries, and the invariant fixture checks finite-entry bounds and the mean formula.

*Encoded:* `src/Plugins/OrientationAnalysis/test/ComputeFeatureNeighborMisorientationsTest.cpp` — `Class 1 - Single Phase Two Neighbors`, `Class 1 - Mixed Phase Neighbors (exposes divisor bug)`, `Class 1 - Mismatch Last Order`, and `Class 4 - Invariants`; 4 fixtures. All pass in CI.

*Second-engineer review:* Nathan Young, 2026-06-09.

## Bugs found and fixed

All defects in this table are fixed. The fixes will be in the DREAM3D-NX release after v7.4.2. DREAM3D-NX v7.4.2 contains the fix for `ComputeFeatureNeighborMisorientationsFilter-D1`.

| Deviation | Defect | Affected released versions | Resolution |
|-----------|--------|----------------------------|------------|
| `ComputeFeatureNeighborMisorientationsFilter-D1` | Resetting the divisor for each neighbor discarded earlier exclusions and made the mean depend on neighbor order. | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was affected. | The filter initializes the divisor once per feature and decrements it for each incompatible neighbor. |
| `ComputeFeatureNeighborMisorientationsFilter-D3` | A negative or out-of-range phase index could read outside Crystal Structures. | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was affected. | The filter checks current and neighbor phase indices before each ensemble lookup and returns `-34502` for an invalid index. |

## Code path coverage

10 of 16 paths exercised. The algorithm has no separate out-of-core branch.

Source: `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/Algorithms/ComputeFeatureNeighborMisorientations.cpp` (125 lines) and `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/ComputeFeatureNeighborMisorientationsFilter.cpp` (211 lines).

Test names below omit the common `OrientationAnalysis::ComputeFeatureNeighborMisorientationsFilter:` prefix.

| # | Phase | Path | Test case |
|---|-------|------|-----------|
| 1 | Per-feature | Cancellation → return before calculation | *Not directly tested. No fixture injects cancellation.* |
| 2 | Per-neighbor | Same valid cubic Laue class → calculate the angle and accumulate it | `Class 1 - Single Phase Two Neighbors` |
| 3 | Per-neighbor | Different Laue classes → NaN entry and divisor decrement | `Class 1 - Mixed Phase Neighbors (exposes divisor bug)`; `Class 1 - Mismatch Last Order` |
| 4 | Finalize | Nonzero divisor → divide the sum by the compatible-neighbor count | All three `Class 1` cases; `Class 4 - Invariants` |
| 5 | Finalize | No neighbors or no compatible neighbors → NaN average | *Not directly tested. Fixtures execute empty lists without checking their averages; no test asserts an all-incompatible list.* |
| 6 | Preflight | Feature tuple counts differ → error `-34501` | `Preflight Error - Feature array tuple count mismatch (-34501)` |
| 7 | Per-feature | Current phase is negative or beyond the ensemble array → error `-34502` | `Phase Index Bounds` — `Current Feature Phase returns an error`, values -1 and 2 |
| 8 | Per-neighbor | Neighbor phase is negative or beyond the ensemble array → error `-34502` | `Phase Index Bounds` — `Neighbor Feature Phase returns an error`, values -1 and 2 |
| 9 | Storage | Quaternion data crosses a 65,536-tuple chunk boundary into a one-tuple tail | `genuine HDF5 1MiB-chunk tail oracle` checks the single-entry lists and feature means at tuples 65,535 and 65,536 against 15° and 30°, respectively. |
| 10 | Optional output | Averaging disabled → omit the average array and calculate lists only | `Averages Disabled - Resident Lists` and `Averages Disabled - HDF5 Lists` check five list sizes, the three focal values and the absence of the average array. |
| 11 | Per-feature | Skip background feature zero | `Phase Index Bounds` — `Feature zero is ignored` checks successful execution with invalid background phases |
| 12 | Per-neighbor | Different phase IDs with the same valid Laue class → calculate the angle | *Not directly tested. The mixed-phase fixtures use different Laue classes.* |
| 13 | Per-neighbor | Equal Laue indices outside the operator range → NaN entry | *Not directly tested. No fixture gives a participating pair equal invalid Laue indices.* |
| 14 | Per-neighbor | Same valid non-cubic Laue class → select that orientation operator | *Not directly tested. Test angle assertions use cubic pairs; hexagonal features only supply incompatible neighbors.* |
| 15 | Output | Copy calculated lists to the output NeighborList in input order | All three `Class 1` cases check list lengths and entries. `Averages Disabled - HDF5 Lists` checks the ordered focal list [5°, NaN, 10°] and compares all input lists with their original values. |
| 16 | Loop limits | Only background feature exists → no calculation or output-copy iteration | *Not directly tested. Every fixture contains non-background features.* |

## Test inventory

All names are in `src/Plugins/OrientationAnalysis/test/ComputeFeatureNeighborMisorientationsTest.cpp`. On 2026-12-07 the eight ordinary cases passed in both builds. Both hidden cases passed through `OrientationAnalysisOocStoreContracts` in the out-of-core build.

| Test case | Status | Notes |
|-----------|--------|-------|
| `OrientationAnalysis::ComputeFeatureNeighborMisorientationsFilter: Preflight Error - Feature array tuple count mismatch (-34501)` | kept | Ten quaternion and neighbor-list tuples versus nine phase tuples; expects preflight error `-34501`. |
| `OrientationAnalysis::ComputeFeatureNeighborMisorientationsFilter: SIMPL Backwards Compatibility` | kept | Generates the `6_4` and `6_5` fixtures. Checks filter identity, empty comments, the averaging flag, four distinct input paths and two distinct output names. |
| `OrientationAnalysis::ComputeFeatureNeighborMisorientationsFilter: Class 1 - Single Phase Two Neighbors` | new-for-V&V | Four feature tuples including background; expects the focal list `[5°, 10°]` and mean 7.5°, within `1e-3°`. |
| `OrientationAnalysis::ComputeFeatureNeighborMisorientationsFilter: Class 1 - Mixed Phase Neighbors (exposes divisor bug)` | new-for-V&V | Five feature tuples; neighbor order `[2, 4, 3]` gives `[5°, NaN, 10°]` and mean 7.5°. Detects D1. |
| `OrientationAnalysis::ComputeFeatureNeighborMisorientationsFilter: Class 1 - Mismatch Last Order` | new-for-V&V | Neighbor order `[2, 3, 4]` gives `[5°, 10°, NaN]` and mean 7.5°. Controls for neighbor order. |
| `OrientationAnalysis::ComputeFeatureNeighborMisorientationsFilter: Class 4 - Invariants` | new-for-V&V | Neighbor order `[4, 2, 3]`; focal rotations are 0°, 7.5°, and 12°. Checks finite entries in `[0°, 62.8°]`, a positive finite-entry count, and the mean within `1e-4°`. |
| `OrientationAnalysis::ComputeFeatureNeighborMisorientationsFilter: genuine HDF5 1MiB-chunk tail oracle` | new-for-V&V | Hidden (`[.OocStoreContract]`). Requires HDF5 stores and a 65,536-tuple quaternion chunk; asserts list and mean values of 15° and 30° across the boundary. |
| `OrientationAnalysis::ComputeFeatureNeighborMisorientationsFilter: Averages Disabled - Resident Lists` | kept | Added by #1937. Checks resident lists, five list sizes, unchanged input lists, focal values 5°, NaN and 10°, and absence of the average array. |
| `OrientationAnalysis::ComputeFeatureNeighborMisorientationsFilter: Averages Disabled - HDF5 Lists` | kept | Added by #1937. Hidden storage contract. Checks the same list values, input preservation and absent average with HDF5-backed arrays and lists. |
| `OrientationAnalysis::ComputeFeatureNeighborMisorientationsFilter: Phase Index Bounds` | kept | Added by #1568. Tests phases -1 and 2 on current and neighbor features, expecting `-34502`; also checks that invalid background phases do not prevent execution. |

## Exemplar archive

- **Archive:** `6_6_stats_test_v2.tar.gz` — retired for this filter's tests; current expectations are inline.
- **SHA512:** `e84999dec914d81efce4fc4237c49c9bf32e48381b1e79f58aa4df934f0d7606cd7a948f9a5e7b17a126a7944cc531b531cfdc70756ca3e2207b20734e089723`
- **Provenance:** `src/Plugins/OrientationAnalysis/vv/provenance/ComputeFeatureNeighborMisorientationsFilter.md`

## Deviations from DREAM.3D v6.5.171

See `vv/deviations/ComputeFeatureNeighborMisorientationsFilter.md` for root causes, affected users, and recommendations. Only Part 1 entries appear here.

| Deviation | Observed difference |
|-----------|---------------------|
| `ComputeFeatureNeighborMisorientationsFilter-D1` | SIMPLNX excludes every incompatible neighbor from the averaging divisor; DREAM.3D v6.5.171 resets that divisor inside the neighbor loop. |
| `ComputeFeatureNeighborMisorientationsFilter-D2` | Quaternion arithmetic and library precision change individual angles and their means. |
