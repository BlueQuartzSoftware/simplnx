# V&V Report: ComputeCAxisLocationsFilter

|        |              |
|--------|--------------|
| Plugin | OrientationAnalysis |
| SIMPLNX UUID | `a51c257a-ddc1-499a-9b21-f2d25a19d098` |
| SIMPLNX Human Name | Compute C-Axis Locations |
| DREAM.3D v6.5.171 equivalent | `FindCAxisLocations` (SIMPL UUID `68ae7b7e-b9f7-5799-9f82-ce21d0ccd55e`) |
| Verified commit | *<filled at SBIR deliverable assembly>* |
| Status | READY FOR REVIEW |
| Sign-off | Jared Duffey, 2026-07-31; second engineer: Nathan Young, 2026-08-06 |

## At a glance

| Aspect | Current state |
|--------|---------------|
| Algorithm Relationship | Port of `FindCAxisLocations` in DREAM.3D v6.5.171. SIMPLNX preserves the rotation equation and adds phase validation and non-hexagonal handling. |
| Oracle (confirmed) | Class 1 analytical vectors are encoded in 15 orientation fixtures and a mixed-phase companion in `test/ComputeCAxisLocationsTest.cpp`. All pass in CI. |
| Code paths enumerated | 14 of 21 exercised. Phase zero, cancellation, empty input and transfer failures are outside the stated coverage. |
| Tests today | 8 ordinary test cases cover analytical values, mixed phases, undefined directions, diagnostics, phase bounds and SIMPL conversion. Two hidden out-of-core tests define a 65,537-cell boundary fixture and repeat the undefined-direction fixture. |
| Exemplar archive | None used by the current tests; inputs and expected values are defined in C++. `caxis_data.tar.gz` is retired for this filter. |
| Legacy comparison | On 2026-12-07 DREAM3D-NX ran all three cases again in-core and out-of-core. Two outputs are unchanged. All 15 original vectors and the eight hexagonal vectors in the mixed case match DREAM.3D v6.5.171. The seven mixed-case cubic vectors remain NaN in DREAM3D-NX and finite in stock (D1). The all-cubic case again returned `-3522` without output. Stock wrote finite vectors (D2). |
| Bug flags | None. |
| V&V phase | The current algorithm passed verification and the legacy recheck. A second engineer must review the changes since sign-off. |

## Summary

`ComputeCAxisLocationsFilter` computes the C-axis direction in the sample reference frame for each hexagonal cell. Class 1 analytical fixtures check the rotation, normalization, whole-vector sign reversal and mixed-phase NaN output. The filter now rejects invalid phase indices before the lookup, and it writes NaN for a hexagonal cell whose quaternion gives no defined C-axis direction.

## Algorithm Relationship

*Classification:* Port

*Evidence:* DREAM.3D v6.5.171 `FindCAxisLocations::execute()` and SIMPLNX `ComputeCAxisLocations::operator()()` transpose the quaternion rotation matrix, apply it to `[0, 0, 1]`, normalize the vector and reverse all components when Z is negative.

## Oracle

*Class:* 1 (Analytical).

*Applied:* Hand-derived rotations give 15 expected vectors, including an oblique rotation with three distinct components; the mixed-phase fixture requires analytical vectors for hexagonal cells and NaN for cubic cells.

*Encoded:* `src/Plugins/OrientationAnalysis/test/ComputeCAxisLocationsTest.cpp::OrientationAnalysis::ComputeCAxisLocationsFilter: Class 1 Oracle` — 15 fixtures; `Class 1 Oracle - Mixed hexagonal and non-hexagonal phases` reuses them with alternating phases. All pass in CI.

*Second-engineer review:* Nathan Young, 2026-08-06.

## Bugs found and fixed

All defects in this table are fixed. The fixes will be in the DREAM3D-NX release after v7.4.2.

| Deviation | Defect | Affected released versions | Resolution |
|-----------|--------|----------------------------|------------|
| `ComputeCAxisLocationsFilter-D4` | A negative or out-of-range cell phase could cause an out-of-bounds read from Crystal Structures. | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was not affected. | The filter checks the phase before the lookup and returns error `-3524` for an invalid phase index. |

## Code path coverage

14 of 21 paths exercised. The algorithm has no separate out-of-core branch. Both storage modes use the same chunk loop.

Source: `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/Algorithms/ComputeCAxisLocations.cpp` (146 lines) and `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/ComputeCAxisLocationsFilter.cpp` (149 lines).

Test names below omit the common `OrientationAnalysis::ComputeCAxisLocationsFilter:` prefix.

| # | Phase | Path | Test case |
|---|-------|------|-----------|
| 1 | Preflight | Cell tuple counts differ → error `-3520` | `Preflight Error - Cell array tuple count mismatch (-3520)` |
| 2 | Preflight | Valid tuple counts → create a three-component output and emit warning `-3521` | `Not all hexagonal phases warning`; `Class 1 Oracle` |
| 3 | Ensemble scan | No hexagonal entry after ensemble index zero → error `-3522` | `No hexagonal phases error` |
| 4 | Ensemble scan | Hexagonal and non-hexagonal entries coexist → warning `-3523` | `Not all hexagonal phases warning`; `Class 1 Oracle - Mixed hexagonal and non-hexagonal phases` |
| 5 | Chunk loop | Cancellation → return before the next chunk | *Not directly tested. No fixture injects cancellation.* |
| 6 | Per-cell calculation | Hexagonal-High → calculate and normalize the C-axis vector | `Class 1 Oracle` |
| 7 | Per-cell calculation | Z is negative → reverse all three components | `Class 1 Oracle` — 180° rotations about X and Y |
| 8 | Per-cell calculation | Non-hexagonal cell → write three NaNs | `Not all hexagonal phases warning`; `Class 1 Oracle - Mixed hexagonal and non-hexagonal phases` |
| 9 | Per-cell calculation | Hexagonal-Low → calculate and normalize the C-axis vector | `Undefined quaternion directions` — identity control only |
| 10 | Phase validation | Negative cell phase → error `-3524` | `Phase Index Bounds` — phase -1 |
| 11 | Phase validation | Cell phase reaches or exceeds the ensemble size → error `-3524` | `Phase Index Bounds` — phase 2 with two ensemble tuples |
| 12 | Phase validation | Phase zero → use Crystal Structures entry zero | *Not directly tested. Successful fixtures use positive cell phases.* |
| 13 | Per-cell calculation | Z is zero or positive → keep the vector sign | `Class 1 Oracle` — identity, 90° and 45° rotations |
| 14 | Bulk transfer | Read the ensemble cache and cell buffers; write a partial chunk | `Class 1 Oracle`; `Class 1 Oracle - Mixed hexagonal and non-hexagonal phases` |
| 15 | Chunk loop | Process a full 65,536-cell chunk and a one-cell tail | `genuine HDF5 65536-page tail oracle` runs through `OrientationAnalysisOocStoreContracts` in the out-of-core build. |
| 16 | Chunk loop | Zero cells → skip the loop | *Not directly tested. No fixture supplies empty cell arrays.* |
| 17 | Bulk transfer | Ensemble read fails → return the transfer error | *Not directly tested. No fixture injects an ensemble read failure.* |
| 18 | Bulk transfer | Quaternion read fails → return the transfer error | *Not directly tested. No fixture injects a quaternion read failure.* |
| 19 | Bulk transfer | Phase read fails → return the transfer error | *Not directly tested. No fixture injects a phase read failure.* |
| 20 | Bulk transfer | Output write fails → return the transfer error | *Not directly tested. No fixture injects an output write failure.* |
| 21 | Per-cell calculation | Computed direction has zero or non-finite length → write three NaNs, no warning or error | `Undefined quaternion directions` — all-zero, NaN and infinite quaternions in Hexagonal-High and Hexagonal-Low phases |

## Test inventory

On 2026-12-07 all eight ordinary cases passed in both builds. The two hidden cases run through `OrientationAnalysisOocStoreContracts` in out-of-core builds.

| Test case | Status | Notes |
|-----------|--------|-------|
| `OrientationAnalysis::ComputeCAxisLocationsFilter: Preflight Error - Cell array tuple count mismatch (-3520)` | kept | Checks error `-3520` for 10 quaternion tuples and 9 phase tuples. |
| `OrientationAnalysis::ComputeCAxisLocationsFilter: No hexagonal phases error` | new-for-V&V | Checks execution error `-3522` when the only non-background ensemble is cubic. |
| `OrientationAnalysis::ComputeCAxisLocationsFilter: Not all hexagonal phases warning` | new-for-V&V | Checks warnings `-3521` and `-3523` and all 30 output components for NaN. |
| `OrientationAnalysis::ComputeCAxisLocationsFilter: Class 1 Oracle` | new-for-V&V | Checks all 45 components of 15 hand-derived vectors with `Approx(...).margin(1e-7f)`, including sign reversal. |
| `OrientationAnalysis::ComputeCAxisLocationsFilter: Class 1 Oracle - Mixed hexagonal and non-hexagonal phases` | new-for-V&V | Checks 24 analytical components for 8 hexagonal cells, 21 NaNs for 7 cubic cells and warning `-3523`. |
| `OrientationAnalysis::ComputeCAxisLocationsFilter: SIMPL Backwards Compatibility` | kept | Loads the 6_4 and 6_5 fixtures and checks the quaternion path and output name. |
| `OrientationAnalysis::ComputeCAxisLocationsFilter: Phase Index Bounds` | kept | Added by #1568. Checks error `-3524` for phases -1 and 2 with two ensemble tuples (D4). |
| `OrientationAnalysis::ComputeCAxisLocationsFilter: genuine HDF5 65536-page tail oracle` | new-for-V&V | Hidden. Requires HDF5 input/output stores; checks distinct literal vectors at indices 65,535 and 65,536, output shape and warning codes. |
| `OrientationAnalysis::ComputeCAxisLocationsFilter: Undefined quaternion directions` | kept | Added by #1943. Checks `[0, 0, 1]` for the identity quaternion and three NaNs for all-zero, NaN-x, positive-infinity-y and negative-infinity-w quaternions. Each fixture runs in a Hexagonal-High and a Hexagonal-Low phase. Fails without the length check: the all-zero quaternion gave zero instead of NaN (D5). |
| `OrientationAnalysis::ComputeCAxisLocationsFilter: genuine HDF5 undefined quaternion directions` | kept | Added by #1943. Hidden. Repeats the undefined-direction fixture and expected values, and checks that all inputs and the output use out-of-core HDF5 stores. |

## Exemplar archive

- **Archive:** None used by the current tests. `caxis_data.tar.gz` is retired for this filter and remains registered in the plugin's `test/CMakeLists.txt`.
- **SHA512:** `56468d3f248661c0d739d9acd5a1554abc700bf136586f698a313804536916850b731603d42a0b93aae47faf2f7ee49d4181b1c3e833f054df6f5c70b5e041dc` (retired archive; matches `src/Plugins/OrientationAnalysis/test/CMakeLists.txt`).
- **Provenance:** Not applicable to the inline Class 1 fixtures; their inputs and expected values are in `src/Plugins/OrientationAnalysis/test/ComputeCAxisLocationsTest.cpp`.

## Deviations from DREAM.3D v6.5.171

See `vv/deviations/ComputeCAxisLocationsFilter.md` for the root cause, affected users and recommendation for each Part 1 entry.

| Deviation | Observed difference |
|-----------|---------------------|
| `ComputeCAxisLocationsFilter-D1` | SIMPLNX writes NaN for non-hexagonal cells; DREAM.3D v6.5.171 computes a vector for every quaternion. |
| `ComputeCAxisLocationsFilter-D2` | SIMPLNX returns error `-3522` when no non-background ensemble is hexagonal; DREAM.3D v6.5.171 executes without that restriction. |
| `ComputeCAxisLocationsFilter-D3` | SIMPLNX emits preflight warning `-3521` and mixed-ensemble warning `-3523`; DREAM.3D v6.5.171 emits neither warning. |
| `ComputeCAxisLocationsFilter-D5` | SIMPLNX writes NaN for a hexagonal cell with an all-zero quaternion; DREAM.3D v6.5.171 writes `0, 0, 0`. |
