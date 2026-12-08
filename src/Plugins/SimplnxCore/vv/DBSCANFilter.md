# V&V Report: DBSCANFilter

<!-- Write the report in ASD-STE100 Simplified Technical English. Use short sentences, active voice, one meaning per sentence, and consistent technical terms. -->

|        |              |
|--------|--------------|
| Plugin | SimplnxCore |
| SIMPLNX UUID | `763dad44-fad7-4606-808f-617867257b98` |
| SIMPLNX Human Name | DBSCAN |
| DREAM.3D v6.5.171 equivalent | `DBSCAN` (DREAM3DReview plugin, SIMPL UUID `c2d4f1e8-2b04-5d82-b90f-2191e8f4262e`) |
| Verified commit | *<filled at SBIR deliverable assembly>* |
| Status | COMPLETE |
| Sign-off | Nathan Young, 2026-08-07; second engineer: Michael Jackson, 2026-08-28 |

## At a glance

| Aspect   | Current state|
|----------|--------------|
| Algorithm Relationship | Rewrite. The legacy equivalent is `DBSCAN` in DREAM.3D v6.5.171. SIMPLNX uses grid-based DBSCAN (GDCF), so a core object is a grid cell, not a point. |
| Oracle (confirmed) | Class 2 (scikit-learn 1.7.1 DBSCAN), with Class 1 fixtures and Class 4 invariants. The out-of-core build also ran the hidden HDF5 oracle. |
| Code paths enumerated | 34 of 37 exercised. The resident invalid-component guard, the adjacent unvisited border-grid case and the empty-forest label guard have no direct test. |
| Tests today | 29 cases. `DBSCANTest.cpp` contains 19 ordinary cases and two hidden HDF5 cases. Eight SimplnxOoc cases check disk-backed clustering, warnings, provider errors and cancellation. |
| Exemplar archive       | `dbscan_test.tar.gz` gives inputs and outputs. Four 2D fixtures match the sklearn cluster counts and sizes; two differ as designed. The 3D label array has no external oracle. |
| Legacy comparison | Run. On 2026-12-07 the current in-core and out-of-core algorithms reproduced every saved exemplar label on all six 2D datasets. Four match the DREAM.3D v6.5.171 cluster counts, noise counts and sorted sizes. Aniso and Varied differ through DBSCANFilter-D1. |
| Bug flags| `DBSCANFilter-D4`. Open: `upgradeParametersImpl()` is not implemented, so pipelines saved with parameter version 1 lose a non-default parse order. |
| V&V phase | Oracle review, the current-algorithm legacy comparison and out-of-core execution are complete. On 2026-12-07 all 27 DBSCAN tests selected in the out-of-core build passed. |

## Summary

`DBSCANFilter` puts points into clusters by density with the GDCF algorithm (Boonchoo et al. 2019), which defines core objects on grid cells. Verification uses a Class 2 scikit-learn oracle, Class 1 fixtures and Class 4 invariants. Four of six 2D exemplar datasets match the reference cluster counts and sizes, two differ as designed (`DBSCANFilter-D1`), and the V&V found and fixed four SIMPLNX defects.

## Algorithm Relationship

*Classification:* Rewrite

*Evidence:* DREAM3D-NX v7.2.2 replaced point-by-point DBSCAN with GDCF. Core identification uses grid-cell occupancy instead of the point-level neighborhood count.

## Oracle

*Class:* 2 (Reference, scikit-learn 1.7.1 `sklearn.cluster.DBSCAN`), with 1 (Analytical) and 4 (Invariant) companions.

*Applied:* scikit-learn ran on the six sklearn input datasets with the same epsilon and minimum points as the tests. The comparison uses the cluster count and the sorted cluster sizes. Hand-derived fixtures give exact labels for the paths that scikit-learn cannot reach. `CheckClusterInvariants()` checks that IDs are not negative, that IDs 1 to N have no gaps, and that the AttributeMatrix has N + 1 tuples.

*Encoded:* `src/Plugins/SimplnxCore/test/DBSCANTest.cpp`, 6 2D regression fixtures (`2D Test: *`), 4 Class 1 fixtures (`Analytical Fixture F1`, `F2`, `F3`, `genuine HDF5 65536-batch tail oracle`) and Class 4 invariants in the 2D helpers and F1 to F3. The out-of-core build ran both hidden HDF5 cases through `SimplnxCoreOocStoreContracts`.

*Second-engineer review:* *Michael Jackson, 2026-08-28*

## Bugs found and fixed

All defects in this table are fixed. The fixes will be in the DREAM3D-NX release after v7.4.2. DREAM3D-NX v7.4.2 contains the fix for `DBSCANFilter-D5`, `DBSCANFilter-D7` and `DBSCANFilter-D8`. `DBSCANFilter-D9`, `DBSCANFilter-D10` and `DBSCANFilter-D11` were found after the V&V. They are also differences from DREAM.3D v6.5.171, so their entries are in Part 1 of the deviations file.

| Deviation | Defect | Affected released versions | Resolution |
|-----------|--------|----------------------------|------------|
| `DBSCANFilter-D5` | The `SeededRandom` shuffle was biased. It never selected the last index, and it drew partners from the full range. | DREAM3D-NX v7.2.2 through v7.4.1. DREAM.3D v6.5.171 was not affected. | `std::shuffle` replaces the hand-written shuffle. |
| `DBSCANFilter-D6` | The filter accepted a multi-component mask or a mask with fewer tuples than the input. The in-core algorithm then read wrong mask values or read past the end of the mask. | DREAM3D-NX v7.0.0 through v7.4.2. | Preflight rejects a mask with a component shape other than `{1}` (`-208`) and a mask with a different tuple count (`-7587`). |
| `DBSCANFilter-D7` | The `Random` parse order used the user seed, not a time-based seed. `Random` gave the same result as `SeededRandom` with the default seed. | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. | The filter gives the generated seed to the algorithm. |
| `DBSCANFilter-D8` | A mask with no true values left the grid bounds as NaN. The algorithm then cast NaN to `usize`, which is undefined behavior. | DREAM3D-NX v7.2.2 through v7.4.1. DREAM.3D v6.5.171 was not affected. | An explicit check returns warning `-85640` with a message about the mask. |
| `DBSCANFilter-D9` | Preflight accepted a NaN or infinite Epsilon. The grid search then converted a NaN or infinite cell count to `usize`, which is undefined behavior. | DREAM3D-NX v7.2.2 through v7.4.2. DREAM.3D v6.5.171 and DREAM3D-NX v7.0.0 through v7.2.1 accepted it but gave a defined result. | Parameter validation rejects a non-finite Epsilon (`-86200`, path 24). |
| `DBSCANFilter-D10` | A very small Epsilon or a very large coordinate range overflowed the grid size: the axis cell count cast was undefined, and the total cell count could wrap, so binning wrote past the end of the grid. | DREAM3D-NX v7.2.2 through v7.4.2. DREAM.3D v6.5.171 was not affected. | Execute checks the grid dimensions before it allocates the grid (`-54091`, `-54092`, paths 26 and 27). |
| `DBSCANFilter-D11` | An unmasked NaN or infinite coordinate was skipped by the bounds scan and then converted to a grid index, which is undefined behavior. | DREAM3D-NX v7.2.2 through v7.4.2. DREAM.3D v6.5.171 was not affected. | Execute stops at the first unmasked non-finite coordinate (`-54093`, path 28). |

## Code path coverage

34 of 37 paths exercised. Paths 3, 14 and 18 have no direct test. Rows 29 to 31 distinguish the three execution routes.

Source: `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/Algorithms/DBSCANDirect.cpp` (1357 lines) and `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/Algorithms/DBSCANScanline.cpp` (3719 lines). `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/Algorithms/DBSCAN.cpp` (33 lines) selects one of the two. `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/Algorithms/DBSCANCommon.hpp` (167 lines) holds the shared grid-size and coordinate checks.

The phases are (p) preflight, (a) grid construction, (b) core identification, (c) cluster merge, (d) expansion, (e) cleanup and label, and (f) external storage I/O.

| #  | Phase           | Path    | Test case      |
|----|-----------------|---------|----------------|
| 1  | (a) Grid | Input has 2 components → 2D grid | All `2D Test: *` cases |
| 2  | (a) Grid | Input has 3 components → 3D grid | `3D Test (LowDensityFirst)` |
| 3  | (a) Grid | Resident input has another component count → error `-54060` | *Not directly tested. Preflight accepts only two or three components. Path 32 covers the external guard.* |
| 4  | (a) Grid | Mask is enabled → the algorithm skips masked points in the bounds and in binning | `Analytical Fixture F2 - Mask Exclusion` |
| 5  | (a) Grid | No point passes the mask → warning `-85640` | `Analytical Fixture F3 - All Points Masked` |
| 6  | (b) Core | No grid has the minimum number of points → warning `-85640` | `Analytical Fixture F1 - No Clusters Warning` |
| 7  | (b) Core | `LowDensityFirst` → sort core grids by occupancy, ascending | All `2D Test: *` cases, `3D Test (LowDensityFirst)` |
| 8  | (b) Core | `Random` → shuffle with a time-based seed | All `2D Test: *` cases (Class 4 invariants only) |
| 9  | (b) Core | `SeededRandom` → shuffle with the user seed | All `2D Test: *` cases |
| 10 | (c) Merge | Neighbor grid is already in the same cluster → skip | All `2D Test: *` cases |
| 11 | (c) Merge | Neighbor grid is an unvisited border grid → join the current cluster | All `2D Test: *` cases |
| 12 | (c) Merge | Neighbor grid is a core grid or a visited border grid → union-find merge | All `2D Test: *` cases |
| 13 | (d) Expansion | Non-core grid has a density-reachable neighbor → join that cluster | `2D Test: Aniso` |
| 14 | (d) Expansion | Grid and neighbor are both unvisited border grids → skip | *Not directly tested. No fixture isolates two adjacent unvisited border grids.* |
| 15 | (e) Label | Root grid is a core grid → number the cluster 1 to N | All `2D Test: *` cases, `3D Test (LowDensityFirst)` |
| 16 | (e) Label | Root grid is not a core grid → label as noise (0) | `2D Test: Varied`, `2D Test: Aniso` |
| 17 | (e) Label | Write the cluster ID of each grid to its points | All `2D Test: *` cases, `3D Test (LowDensityFirst)` |
| 18 | (e) Label | `label()` runs with an empty forest → warning `-85640` | *Not directly tested. The filter does not call `label()` when `forestBuilt()` is false.* |
| 19 | (f) External | Input has a full 65,536-point batch and a partial tail batch | `genuine HDF5 65536-batch tail oracle` in `SimplnxCoreOocStoreContracts` |
| 20 | (f) External | Adjacent core grids merge across a batch boundary | `genuine HDF5 65536-batch tail oracle` in `SimplnxCoreOocStoreContracts` |
| 21 | (p) Preflight | Mask is disabled → no cell-sized temporary mask | `No-mask preflight does not create a cell-sized temporary mask` |
| 22 | (p) Preflight | Mask component shape is not `{1}` → error `-208` | `Reject multi-component mask in preflight` |
| 23 | (p) Preflight | Mask tuple count is not equal to the input tuple count → error `-7587` | `Reject short mask in preflight` |
| 24 | (p) Preflight | Epsilon is not greater than 0 → error `-7584`. A NaN or infinite Epsilon fails parameter validation first with `-86200` | `Reject invalid parameters in preflight` (0 and -1 give `-7584`; NaN and infinity give `-86200`) |
| 25 | (p) Preflight | Minimum Points is not greater than 0 → error `-7585` | `Reject invalid parameters in preflight` (0, -1) |
| 26 | (a) Grid | One axis needs too many grid cells, or its extent padded by one cell leaves the float32 range → error `-54091` (resident 2D and 3D grids) | `Reject a search grid too large to index` (Epsilon 1e-30, 1e-36 and the largest float32 value; 2D and 3D; both algorithm paths) |
| 27 | (a) Grid | Each axis fits, but the cell count or byte count of the dense resident grid does not fit in `usize` → error `-54092` | `Reject a search grid too large to index` (cell count: Epsilon 1e-7 in 2D, 1e-4 in 3D; byte count: 8e-7 in 2D, 1.2e-3 in 3D; both algorithm paths) |
| 28 | (a) Grid | An unmasked coordinate is NaN or infinite → error `-54093` in the bounds scan; a masked one is ignored | `Reject a non-finite unmasked coordinate` (NaN and infinity; 2D and 3D; both algorithm paths) |
| 29 | Dispatch | Direct algorithm on resident arrays | `2D Test: Aniso` |
| 30 | Dispatch | Forced Scanline algorithm on resident arrays | `2D Test: Aniso` |
| 31 | Dispatch | Scanline uses ExternalGDCF when coordinates, mask or labels are disk-backed | `generated 3D mixed-residency targets route to actual OOC` (SimplnxOoc) |
| 32 | External validation | Reject invalid coordinate or mask shape before external sorting | `DBSCANScanline: Direct out-of-core call rejects invalid input shapes` |
| 33 | External grid | Axis too large for the grid gives `-54091` | `genuine HDF5 search grid and coordinate checks` |
| 34 | External grid | Non-finite unmasked coordinate gives `-54093` | `genuine HDF5 search grid and coordinate checks` |
| 35 | External I/O | Return the provider or temporary-store error | `propagates bounded external provider and temporary-store faults` (SimplnxOoc) |
| 36 | External I/O | Cancel after the first bounded label write | `cancellation after first bounded output write stops before external allocation` (SimplnxOoc) |
| 37 | Parameter validation | Reject a StringArray mask with `-211` before comparing tuple counts | `Reject StringArray mask before checking tuple counts` |

## Test inventory

On 2026-12-07 all 19 ordinary cases passed in both builds. The out-of-core build also passed eight cases from the SimplnxOoc repository and both hidden cases through `SimplnxCoreOocStoreContracts`.

| Test case | Status | Notes |
|-----------|--------|-------|
| `SimplnxCore::DBSCAN: 2D Test: Aniso` | kept | Class 2 regression fixture. `LowDensityFirst` compares all labels with the exemplar. `SeededRandom` compares the cluster sizes. `Random` checks the Class 4 invariants only. Runs the Direct and Scanline algorithms. |
| `SimplnxCore::DBSCAN: 2D Test: Blobs` | kept | Same checks as `Aniso`. The exemplar cluster counts and sorted sizes match scikit-learn. |
| `SimplnxCore::DBSCAN: 2D Test: Noisy Circles` | kept | Same checks as `Aniso`. The exemplar cluster counts and sorted sizes match scikit-learn. |
| `SimplnxCore::DBSCAN: 2D Test: Noisy Moons` | kept | Same checks as `Aniso`. The exemplar cluster counts and sorted sizes match scikit-learn. |
| `SimplnxCore::DBSCAN: 2D Test: No Structure` | kept | Same checks as `Aniso`. The exemplar cluster counts and sorted sizes match scikit-learn. |
| `SimplnxCore::DBSCAN: 2D Test: Varied` | kept | Same checks as `Aniso`. Differs from scikit-learn as `DBSCANFilter-D1` predicts. |
| `SimplnxCore::DBSCAN: 3D Test (LowDensityFirst)` | kept | Compares all labels with the 3D exemplar and checks the AttributeMatrix tuple count. The exemplar has no external oracle. |
| `SimplnxCore::DBSCAN: Analytical Fixture F1 - No Clusters Warning` | new-for-V&V | Class 1. Four corner points, epsilon 0.1, minimum points 5. Expects warning `-85640` and all IDs 0. |
| `SimplnxCore::DBSCAN: Analytical Fixture F2 - Mask Exclusion` | new-for-V&V | Class 1. Three points, one masked, epsilon 1.0, minimum points 2. Expects IDs `[1, 1, 0]`. |
| `SimplnxCore::DBSCAN: Analytical Fixture F3 - All Points Masked` | new-for-V&V | Class 1. The F2 points with all points masked. Expects warning `-85640`, all IDs 0 and 1 AttributeMatrix tuple. Pins the `DBSCANFilter-D8` fix. |
| `SimplnxCore::DBSCAN: genuine HDF5 65536-batch tail oracle` | new-for-V&V | Hidden (`[.OocStoreContract]`); runs in the OOC build only. Class 1. Of 65,538 points, 5 are active. Four points form one cluster across the batch boundary, and all other labels are 0. |
| `SimplnxCore::DBSCANFilter: No-mask preflight does not create a cell-sized temporary mask` | kept | Checks the preflight actions when the mask is disabled. |
| `SimplnxCore::DBSCAN: Reject multi-component mask in preflight` | kept | Added by #1766. Mask component shape `{2}`. Expects `-208` with the mask enabled, and no error with the mask disabled. Pins the `DBSCANFilter-D6` fix. |
| `SimplnxCore::DBSCAN: Reject short mask in preflight` | kept | Added by #1766. Four input tuples and three mask tuples. Expects `-7587` with the mask enabled, and no error with the mask disabled. Pins the `DBSCANFilter-D6` fix. |
| `SimplnxCore::DBSCAN: Reject StringArray mask before checking tuple counts` | kept | Added by #1766. #2006 changed the expected error. A `StringArray` mask with a different tuple count. Expects one preflight error, `-211`, with a message that contains "'Mask' has kind StringArray", and no exception. |
| `SimplnxCore::DBSCANScanline: Direct out-of-core call rejects invalid input shapes` | kept | Added by #1766. Calls the external algorithm directly with a replacement HDF5 manager. Expects `-54060` for four coordinate components and `-54062` for a two-component mask or a short mask. Checks that the built-in manager comes back after the test. |
| `SimplnxCore::DBSCAN: Reject invalid parameters in preflight` | kept | Added by #1958. Expects one preflight error for each rejected value: `-7584` for Epsilon 0 and -1, `-86200` for NaN and infinity, and `-7585` for Minimum Points 0 and -1. Pins the `DBSCANFilter-D9` fix. |
| `SimplnxCore::DBSCAN: Reject a search grid too large to index` | kept | Added by #1958. Corner points from 0 to 1000 in 2D and 3D, on both algorithm paths. Expects `-54091` or `-54092` and the message text for each grid limit. Pins the `DBSCANFilter-D10` fix. |
| `SimplnxCore::DBSCAN: Reject a non-finite unmasked coordinate` | kept | Added by #1958. NaN and infinity in 2D and 3D, on both algorithm paths. One unmasked value or every value gives `-54093`. A masked value is ignored, and the other points form clusters. Pins the `DBSCANFilter-D11` fix. |
| `SimplnxCore::DBSCAN: genuine HDF5 search grid and coordinate checks` | kept | Added by #1958. Hidden (`[.OocStoreContract]`); runs in the OOC build only. Uses an HDF5-OOC point store and checks that ExternalGDCF ran. Expects `-54091` for Epsilon 1e-30 and `-54093` for a NaN coordinate. Pins the `DBSCANFilter-D10` and `DBSCANFilter-D11` fixes. |
| `SimplnxCore::DBSCANFilter: SIMPL Backwards Compatibility` | kept | `LoadSIMPLConversionArguments` loads the generated `6_4` and `6_5` fixtures. The test checks one filter, its UUID, empty comments and eight converted argument values: Epsilon, Minimum Points, distance metric, mask flag, input and mask paths, cluster ID name and feature Attribute Matrix. |
| `SimplnxCore::DBSCAN: generated actual-OOC parity across parse orders and distance metrics` | kept | SimplnxOoc repository. Compares disk-backed labels and feature tuple counts with Direct across three parse orders and six distance metrics. |
| `SimplnxCore::DBSCAN: seeded connected border has complete actual-OOC parity` | kept | SimplnxOoc repository. Checks border membership, exact label parity and three feature tuples. |
| `SimplnxCore::DBSCAN: generated actual-OOC preserves compressed-axis and Float64 distance semantics` | kept | SimplnxOoc repository. Checks label parity for compressed coordinates and float64 distances. |
| `SimplnxCore::DBSCAN: generated 3D mixed-residency targets route to actual OOC` | kept | SimplnxOoc repository. Checks input, mask and output residency and compares the labels with Direct. |
| `SimplnxCore::DBSCAN: generated actual-OOC Bool mask parity` | kept | SimplnxOoc repository. Compares labels with Direct for a boolean mask. |
| `SimplnxCore::DBSCAN: generated actual-OOC warnings retain zero output and one feature tuple` | kept | SimplnxOoc repository. Checks warning `-85640`, zero labels and one feature tuple for an empty mask or no core grid. |
| `SimplnxCore::DBSCAN: propagates bounded external provider and temporary-store faults` | kept | SimplnxOoc repository. Injects four provider or temporary-store faults and checks the returned error. |
| `SimplnxCore::DBSCAN: cancellation after first bounded output write stops before external allocation` | kept | SimplnxOoc repository. Cancels after the first output write and checks zero labels and one feature tuple. |

## Exemplar archive

- **Archive:** `dbscan_test.tar.gz`
- **SHA512:** `77d7886e2550b63176b564e827d7de320b5a28b1c8a55bf107d53acd6962757275bc86b3382ff789f612a6838f55ab8f4af29435aec83a7a804b9487e57a6386`
- **Provenance:** `src/Plugins/SimplnxCore/vv/provenance/dbscan_test.md`

## Deviations from DREAM.3D v6.5.171

See `vv/deviations/DBSCANFilter.md` for the root cause, affected users, and recommendation for each deviation. The provenance sidecar records the comparison of DREAM.3D v6.5.171 with the saved 2D exemplar labels. Current output reproduced those labels in both storage modes.

| Deviation | Observed difference |
|-----------|---------------------|
| `DBSCANFilter-D1` | Sparse data can give fewer clusters and more noise points, because a core object is a grid cell and not a point. |
| `DBSCANFilter-D2` | Cluster ID numbers can be different, because `LowDensityFirst` is the new default parse order. |
| `DBSCANFilter-D3` | The filter ignores the legacy `use_precaching` parameter. |
| `DBSCANFilter-D9` | A NaN or infinite Epsilon is an error. DREAM.3D v6.5.171 ran with NaN and positive infinity. |
| `DBSCANFilter-D10` | An Epsilon too small for the search grid is an error. DREAM.3D v6.5.171 ran and labeled most points as noise. |
| `DBSCANFilter-D11` | An unmasked NaN or infinite coordinate is an error. DREAM.3D v6.5.171 labeled that point as noise. |
