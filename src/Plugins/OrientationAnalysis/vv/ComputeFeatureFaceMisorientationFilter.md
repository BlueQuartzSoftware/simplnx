# V&V Report: ComputeFeatureFaceMisorientationFilter

|        |              |
|--------|--------------|
| Plugin | OrientationAnalysis |
| SIMPLNX UUID | `f3473af9-db77-43db-bd25-60df7230ea73` |
| SIMPLNX Human Name | Compute Feature Face Misorientation (Face) |
| DREAM.3D v6.5.171 equivalent | `GenerateFaceMisorientationColoring` |
| Verified commit | *<filled at SBIR deliverable assembly>* |
| Status | READY FOR REVIEW |
| Sign-off | Nathan Young, 2026-05-19; second engineer: Michael Jackson, 2026-05-28 |

## At a glance

| Aspect | Current state |
|--------|---------------|
| Algorithm Relationship | Rewrite of `GenerateFaceMisorientationColoring` in DREAM.3D v6.5.171. SIMPLNX returns one angle, supports all 11 Laue classes and writes NaN for faces without a computed value. |
| Oracle (confirmed) | Class 1 analytical expectations in `test/ComputeFeatureFaceMisorientationTest.cpp` check 33 angles and four NaN values for the resident and the out-of-core algorithm. |
| Code paths enumerated | 18 of 27 exercised. Two hidden cases in the SimplnxOoc repository check disk-backed outputs. Gaps include resident cancellation, validation read failures and block I/O errors. |
| Tests today | Five test cases cover analytical values in both algorithm paths, phase bounds, mismatched phases, working-memory limits and SIMPL conversion. Two hidden SimplnxOoc cases passed on disk-backed stores. |
| Exemplar archive | None. The tests construct their inputs in C++. |
| Legacy comparison | Run against DREAM.3D v6.5.171 on 2026-09-17. On 2026-12-07 both storage modes reproduced all three archived DREAM3D-NX outputs. Stock matches 639,631 of 640,880 comparable faces within 0.0001°. A local proof version matches all comparable faces within that tolerance. |
| Bug flags | None |
| V&V phase | The legacy comparison is complete on the current algorithm. A second engineer must review the changes since sign-off. |

## Summary

`ComputeFeatureFaceMisorientationFilter` computes the symmetry-reduced misorientation angle between the features on each mesh face. Class 1 expectations check all 11 Laue classes and distinguish missing values from zero angles. The filter includes the cubic precision and phase-bounds fixes below.

## Algorithm Relationship

*Classification:* Rewrite

*Evidence:* SIMPLNX replaces the three-component axis-times-angle output with one angle; `OrientationAnalysisLegacyUUIDMapping.hpp` maps the legacy UUID to this filter.

## Oracle

*Class:* 1 (Analytical).

*Applied:* Pure c-axis rotations of 45°, 90° and 180° give three symmetry-reduced angles for each of 11 Laue classes; two background and two mixed-phase faces must give NaN.

*Encoded:* `src/Plugins/OrientationAnalysis/test/ComputeFeatureFaceMisorientationTest.cpp::OrientationAnalysis::ComputeFeatureFaceMisorientationFilter: Curated Data` — 37 face expectations, with absolute angle error below 0.000012°. All pass in CI.

*Second-engineer review:* Michael Jackson, 2026-05-28, as recorded in the report sign-off.

## Bugs found and fixed

All defects in this table are fixed. The fixes will be in the DREAM3D-NX release after v7.4.2. DREAM3D-NX v7.4.2 contains the fix for `ComputeFeatureFaceMisorientations-D4`.

| Deviation | Defect | Affected released versions | Resolution |
|-----------|--------|----------------------------|------------|
| `ComputeFeatureFaceMisorientations-D4` | Cubic angle extraction loses precision near zero; the SIMPLNX 90° symmetry fixture gave a false residual of about 0.0212°. | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was affected by precision loss in its float calculation. | The filter computes cubic angles through EbsdLib with explicit reduced-quaternion components and `2*atan2` angle extraction. |
| `ComputeFeatureFaceMisorientationFilter-D5` | A positive phase outside Crystal Structures can cause an out-of-bounds read. | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was affected. | The filter validates participating phases before the lookup, returns `-98412` for an invalid shared phase and skips mismatched phases. |

## Code path coverage

18 of 27 paths exercised. The count includes the resident and forced out-of-core algorithms on the curated fixture. The two hidden SimplnxOoc cases passed. Row 24 has partial coverage and is excluded from the count.

Source: `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/Algorithms/ComputeFeatureFaceMisorientation.cpp` (381 lines), its shared `OrientationTupleLookup.hpp`, and `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/ComputeFeatureFaceMisorientationFilter.cpp` (179 lines).

The resident path uses direct array access with parallelization disabled. The out-of-core path reads at most 262,144 faces per block and uses a smaller block when the working-memory grant requires it. Both paths use the same per-face angle calculation. Validation reads Face Labels in blocks of 65,536 and copies the complete Feature Phases array.

| # | Phase | Path | Test case |
|---|-------|------|-----------|
| 1 | Validation | Read feature phases and a partial block of face labels successfully | `Curated Data`; `Phase Index Bounds` |
| 2 | Validation | Participating shared phase exceeds the ensemble bounds → error `-98412` | `Phase Index Bounds` — `Participating Phase returns an error` |
| 3 | Validation | Mismatched phases bypass the participating-phase bounds check | `Mismatched Phase resident scenarios` — both algorithms, NaN output |
| 4 | Cancellation | Resident path: cancel before processing a face → return | *Not directly tested. The sparse lookup test injects cancellation only on an out-of-core quaternion read.* |
| 5 | Per-face | Front feature is zero → NaN | `Curated Data` — face 30 |
| 6 | Per-face | Back feature is zero → NaN | `Curated Data` — face 31 |
| 7 | Per-face | Positive features have different phases → NaN | `Curated Data` — faces 32 and 33 |
| 8 | Per-face | Shared positive phase has an unsupported Laue index → NaN | *Not directly tested. No fixture assigns an unsupported Laue index to a participating phase.* |
| 9 | Per-face | Supported Laue index → calculate and write an angle in degrees | `Curated Data` — three values for each of 11 classes |
| 10 | Per-face math | Cubic symmetry reduction gives zero for a 90° c-axis rotation | `Curated Data` — face 4 |
| 11 | Preflight | Valid input → create one float32 output component per face | `Curated Data` — output creation and angle checks |
| 12 | Preflight | Quaternion and feature-phase tuple counts differ → error `-98410` | *Not directly tested. No fixture changes these tuple counts.* |
| 13 | Preflight | Face Labels array is missing → parameter error `-204` | *Not directly tested. No fixture selects a missing Face Labels array.* |
| 14 | Validation | Feature-phase bulk read fails → return the store error | *Not directly tested. The sparse lookup test injects the phase read failure on the second read, after validation.* |
| 15 | Validation | Face-label bulk read fails → return the store error | *Not directly tested. Neither hidden case injects a face-label read failure.* |
| 16 | Per-face | A feature label is negative → use phase zero and write NaN | `sparse lookup tables respect admitted working headroom` checks NaN for a negative front label. `real HDF5 65536-validation and 262144-computation tails` checks NaN for all faces with two negative labels. |
| 17 | Per-face | A positive feature has a nonpositive phase → NaN | *Not directly tested. Referenced positive features have positive phases.* |
| 18 | Validation | No faces → skip the validation and face loops | *Not directly tested. All fixtures contain faces.* |
| 19 | Validation | Read a full 65,536-face block and a partial tail | `real HDF5 65536-validation and 262144-computation tails` requires successful execution on 262,145 faces and checks 15° and 30° on opposite sides of the 65,536-face validation boundary. |
| 20 | Dispatch | Resident algorithm uses direct array access | `Curated Data` — both algorithm scenarios check the same angles |
| 21 | Out-of-core block | Working memory admits whole lookup tables → cache Feature Phases, Average Quaternions and Crystal Structures | `Curated Data` checks angles. `sparse lookup tables respect admitted working headroom` checks a single full quaternion-table read and all output values with 131,072 bytes available. |
| 22 | Out-of-core block | Working memory admits only part → gather lookup tuples per face block in pages, with a smaller block if needed | `sparse lookup tables respect admitted working headroom` checks multiple computation blocks, bounded quaternion transfers and every output value with 1,024 bytes available. |
| 23 | Out-of-core block | Working memory admits less than one face and one lookup page → `-98425`; the resident algorithm needs no grant (D6) | `working headroom applies only to OOC computation` checks both algorithms. `sparse lookup tables respect admitted working headroom` also checks error `-98425` with zero or one byte available. |
| 24 | Out-of-core block | Lookup read failures add array-path context. Face-label read and output write failures add block context. Successful reads retain warnings. | *Partially tested, excluded from count.* `sparse lookup tables respect admitted working headroom` checks the injected store error `-97531` and the affected lookup array name for phases, quaternions and structures. It checks warning `-97532` on success. No assertion checks the added context codes `-98420` through `-98422`, a face-label read failure or an output write failure. |
| 25 | Out-of-core block | Cancellation → return before the next block or lookup; the output keeps its default values | `sparse lookup tables respect admitted working headroom` cancels during a quaternion read, checks cancellation error `-1` and checks that all 263 output values remain zero. The warning-injection section also checks that cancellation clears the warning. |
| 26 | Out-of-core block | Full 262,144-face blocks and a partial final block | `real HDF5 65536-validation and 262144-computation tails` checks 15° at face 262,143 and 30° at face 262,144 on HDF5-backed output. |
| 27 | Dispatch | An out-of-core store or a forced out-of-core algorithm selects the block calculation | `Curated Data` checks all 37 values with the out-of-core algorithm selected. |

## Test inventory

On 2026-12-07 the five ordinary cases passed in both builds. Both hidden cases from the SimplnxOoc repository passed through `OrientationAnalysisOocStoreContracts` in the out-of-core build.

| Test case | Status | Notes |
|-----------|--------|-------|
| `OrientationAnalysis::ComputeFeatureFaceMisorientationFilter: Curated Data` | new-for-V&V | Checks 33 analytical angles and four NaN values in the resident and the out-of-core algorithm. Replaces the former archive regression; the cubic 90° expectation is zero after D4. |
| `OrientationAnalysis::ComputeFeatureFaceMisorientationFilter: Phase Index Bounds` | kept | Added by #1568. Checks `-98412` for an invalid shared phase. Uses HDF5-OOC stores when that backend is available. Pins D5. |
| `OrientationAnalysis::ComputeFeatureFaceMisorientationFilter: Mismatched Phase resident scenarios` | kept | Added by #1939. Runs both algorithms on in-memory stores and checks NaN for a face whose features have different phases. Pins the mismatched-phase part of D5. |
| `OrientationAnalysis::ComputeFeatureFaceMisorientationFilter: working headroom applies only to OOC computation` | kept | Added by #1939. Reserves all working memory. Checks `-98425` for the out-of-core algorithm and 0° for the resident algorithm on the same fixture. |
| `OrientationAnalysis::ComputeFeatureFaceMisorientationFilter: genuine HDF5 65536-block tail oracle` | retired | Moved to the companion out-of-core tests in the SimplnxOoc repository. They check analytical 15° and 30° angles across the validation and computation block boundaries on disk-backed stores. |
| `OrientationAnalysis::ComputeFeatureFaceMisorientationFilter: SIMPL Backwards Compatibility` | kept | Generates the `6_4` and `6_5` fixtures and checks filter identity, empty comments, four input paths and the output name. |
| `OrientationAnalysis::ComputeFeatureFaceMisorientationFilter: sparse lookup tables respect admitted working headroom` | kept | Hidden SimplnxOoc case. Checks angles, lookup transfers, errors, warnings and cancellation under limited working memory. |
| `OrientationAnalysis::ComputeFeatureFaceMisorientationFilter: real HDF5 65536-validation and 262144-computation tails` | kept | Hidden SimplnxOoc case. Checks angle values on disk across the validation and calculation block boundaries. |

## Exemplar archive

- **Archive:** None; inputs are constructed in `test/ComputeFeatureFaceMisorientationTest.cpp`.
- **SHA512:** Not applicable; these tests consume no archive from `src/Plugins/OrientationAnalysis/test/CMakeLists.txt`.
- **Provenance:** `src/Plugins/OrientationAnalysis/vv/provenance/ComputeFeatureFaceMisorientationFilter.md`

## Deviations from DREAM.3D v6.5.171

See `vv/deviations/ComputeFeatureFaceMisorientationFilter.md` for the root cause, affected users and recommendation. D1–D4 retain their existing IDs.

| Deviation | Observed difference |
|-----------|---------------------|
| `ComputeFeatureFaceMisorientations-D1` | SIMPLNX computes angles for all 11 Laue classes; DREAM.3D v6.5.171 computes only Hexagonal_High and Cubic_High. |
| `ComputeFeatureFaceMisorientations-D2` | SIMPLNX returns one angle in degrees; DREAM.3D v6.5.171 returns three axis-times-angle components. |
| `ComputeFeatureFaceMisorientations-D3` | SIMPLNX writes NaN for faces without a computed value; DREAM.3D v6.5.171 leaves zero vectors. |
| `ComputeFeatureFaceMisorientations-D4` | SIMPLNX uses stable cubic angle extraction in EbsdLib; DREAM.3D v6.5.171 uses float intermediates and `acos`. |
