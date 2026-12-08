# V&V Report: ReadAngDataFilter

|        |              |
|--------|--------------|
| Plugin | OrientationAnalysis |
| SIMPLNX UUID | `5b062816-79ac-47ce-93cb-e7966896bcbd` |
| SIMPLNX Human Name | Read EDAX EBSD Data (.ang) |
| DREAM.3D v6.5.171 equivalent | `ReadAngData` (SIMPL UUID `b8e128a8-c2a3-5e6c-a7ad-e4fb864e5d40`) |
| Verified commit | *<filled at SBIR deliverable assembly>* |
| Status | READY FOR REVIEW |
| Sign-off | Michael Jackson, 2026-07-07; second engineer: Jared Duffey, 2026-07-23 |

## At a glance

| Aspect | Current state |
|--------|---------------|
| Algorithm Relationship | Minor changes to `ReadAngData` in DREAM.3D v6.5.171. SIMPLNX retains the import rules with changes to names, units, validation and array writes. |
| Oracle (confirmed) | Class 1 values and Class 4 ensemble invariants use inline fixtures in `test/ReadAngDataTest.cpp`. All pass in CI. |
| Code paths enumerated | 18 of 33 exercised. Gaps include defensive checks, cancellation and injected write failures. |
| Tests today | 13 test cases: 2 analytical/invariant cases, 8 error cases, 1 geometry-override case, 1 hidden block-boundary case and 1 SIMPL conversion case. |
| Exemplar archive | None in use. `read_ang_test.tar.gz` was retired and replaced by inline fixtures. |
| Legacy comparison | Run against DREAM.3D v6.5.171 on 2026-07-07. Numeric outputs match on toy and Small IN100 data. Stock retains trailing spaces in material names and crashes on the sparse input. A local proof version imports the sparse input. On 2026-12-07 both DREAM3D-NX storage modes reproduced all three archived NX outputs. |
| Bug flags | None |
| V&V phase | The legacy comparison is current. A second engineer must review the changes since sign-off. |

## Summary

`ReadAngDataFilter` imports one EDAX `.ang` scan into an Image Geometry with cell and ensemble arrays. Hand-derived values and ensemble invariants check geometry, phase remapping, Euler interleaving and copied data. The V&V fixed two bounds defects, preflight rejects malformed header values, and the ordinary tests pass in CI.

## Algorithm Relationship

*Classification:* Minor changes

*Evidence:* `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/OrientationAnalysisLegacyUUIDMapping.hpp` maps `ReadAngData` to this filter; both sources retain phase remapping, Euler interleaving and ensemble population, with the documented validation and metadata changes.

## Oracle

*Class:* 1 (Analytical), with 4 (Invariant) companions.

*Applied:* Derive geometry and array values from a 3×2 two-phase ANG fixture; derive unused ensemble-slot defaults from a sparse phase-2 fixture.

*Encoded:* `src/Plugins/OrientationAnalysis/test/ReadAngDataTest.cpp::OrientationAnalysis::ReadAngDataFilter: Class 1 Analytical Oracle` and `OrientationAnalysis::ReadAngDataFilter: Non-Contiguous Phase Index` — 2 inline fixtures. All pass in CI.

*Second-engineer review:* skipped — the recorded reason is that expected values follow directly from header values, column copies and symmetry mappings.

## Bugs found and fixed

All defects in this table are fixed. DREAM3D-NX v7.4.2 contains the fixes for `ReadAngDataFilter-D3` and `ReadAngDataFilter-D6`. The fix for `ReadAngDataFilter-D7` will be in the DREAM3D-NX release after v7.4.2.

| Deviation | Defect | Affected released versions | Resolution |
|-----------|--------|----------------------------|------------|
| `ReadAngDataFilter-D3` | Sparse phase indices could write outside the ensemble arrays. | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was affected. | Size arrays to `max(maxPhaseIndex, phaseCount) + 1`, initialize all slots, and reject indices outside the allocated range. |
| `ReadAngDataFilter-D6` | A geometry larger than the reader buffers caused out-of-bounds reads. | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was affected by inconsistent column counts. | Return `-19503` before copying when the reader has fewer points than the geometry. |
| `ReadAngDataFilter-D7` | An unsupported phase Symmetry crashed the preflight preview. Invalid header dimensions and steps reached the Image Geometry. | DREAM3D-NX v7.0.0 through v7.4.2; the preview crash affects v7.2.1 through v7.4.2. DREAM.3D v6.5.171 accepted negative and NaN steps and unsupported Symmetry values. | Preflight returns `-67600` for an unsupported Symmetry, `-67601` for a non-positive dimension and `-1556` for an invalid stored step. |

## Code path coverage

18 of 33 paths exercised. The algorithm has no separate out-of-core branch.

Source: `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/Algorithms/ReadAngData.cpp` (250 lines) and `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/ReadAngDataFilter.cpp` (280 lines).

Test names below omit the common `OrientationAnalysis::ReadAngDataFilter: ` prefix. The three header-validation tests use the prefix `OrientationAnalysis::ReadAngData: `.

| # | Phase | Path | Test case |
|---|-------|------|-----------|
| 1 | Preflight | Propagate a header-reader error | *Not directly tested. No fixture makes `readHeaderOnly()` fail.* |
| 2 | Preflight | Reject a missing GRID key with `-19501` | `Missing GRID Preflight Error (-19501)` |
| 3 | Preflight | Reject HexGrid with `-19500` | `HexGrid Preflight Error (-19500)` |
| 4 | Preflight | Create geometry with header dimensions and spacing, zero origin and Micrometer units | `Class 1 Analytical Oracle` |
| 5 | Preflight | Create float32 arrays for the six ANG data columns | `Class 1 Analytical Oracle` |
| 6 | Preflight | Create an int32 array in the column-dispatch loop | *Not directly tested. `AngFields::getFilterFeatures()` supplies only float32 fields.* |
| 7 | Preflight | Skip a column with neither supported type | *Not directly tested. The fixed ANG field list supplies only supported float32 fields.* |
| 8 | Preflight | Create int32 Phases and three-component float32 EulerAngles | `Class 1 Analytical Oracle` |
| 9 | Preflight | Size ensemble arrays to `max(maxPhaseIndex, phaseCount) + 1` | `Class 1 Analytical Oracle`; `Non-Contiguous Phase Index` |
| 10 | Read | Propagate `readFile()` errors | `EbsdLib Error Passthrough - No Phase (-150)`; `EbsdLib Error Passthrough - Truncated Data (-600)` |
| 11 | Ensemble | Reject an empty phase vector in `loadMaterialInfo()` | *Not directly tested. The reader returns `-150` before this helper can receive an empty vector.* |
| 12 | Ensemble | Initialize slot 0 and unused slots to invalid-phase defaults | `Class 1 Analytical Oracle`; `Non-Contiguous Phase Index` |
| 13 | Ensemble | Copy symmetry indices, trimmed material names and lattice constants | `Class 1 Analytical Oracle`; `Non-Contiguous Phase Index` |
| 14 | Ensemble | Reject a phase section with index below 1 using `-19502` | `Phase 0 rejected (-19502)` |
| 15 | Ensemble | Reject an index at or above the allocated count using `-19504` | *Not directly tested. Requires a file change between preflight and execution.* |
| 16 | Copy | Reject fewer reader points than geometry cells using `-19503` | *Not directly tested. No fixture changes the file or supplies inconsistent column counts.* |
| 17 | Copy | Map cell phases below 1 to 1; preserve positive phases | `Class 1 Analytical Oracle` |
| 18 | Copy | Interleave and write a partial Euler block | `Class 1 Analytical Oracle` |
| 19 | Copy | Write a full 65,536-tuple Euler block and a tail | `real HDF5 65536-block import oracle` in `OrientationAnalysisOocStoreContracts` |
| 20 | Copy | Copy Image Quality, Confidence Index, SEM Signal, Fit and X/Y Position | `Class 1 Analytical Oracle` |
| 21 | Cancellation | Return at any of the four cancellation checks | *Not directly tested. Requires cancellation injection.* |
| 22 | Write | Propagate a Phases write failure | *Not directly tested. Requires an injected store write failure.* |
| 23 | Write | Propagate an EulerAngles write failure | *Not directly tested. Requires an injected store write failure.* |
| 24 | Write | Propagate an Image Quality write failure | *Not directly tested. Requires an injected store write failure.* |
| 25 | Write | Propagate a Confidence Index write failure | *Not directly tested. Requires an injected store write failure.* |
| 26 | Write | Propagate a SEM Signal write failure | *Not directly tested. Requires an injected store write failure.* |
| 27 | Write | Propagate a Fit write failure | *Not directly tested. Requires an injected store write failure.* |
| 28 | Write | Propagate an X Position write failure | *Not directly tested. Requires an injected store write failure.* |
| 29 | Write | Propagate a Y Position write failure | *Not directly tested. Requires an injected store write failure.* |
| 30 | Preflight | Unsupported phase Symmetry → `-67600` before the phase preview looks up orientation operations (D7) | `OrientationAnalysis::ReadAngData: HeaderValidation symmetry` |
| 31 | Preflight | `NCOLS_EVEN` or `NROWS` is zero or negative → `-67601` before unsigned conversion (D7) | `OrientationAnalysis::ReadAngData: HeaderValidation dimensions` |
| 32 | Preflight | Stored `XSTEP` or `YSTEP` is not finite and positive, and Set Spacing is off → `-1556`; the message names the file (D7) | `OrientationAnalysis::ReadAngData: HeaderValidation steps` |
| 33 | Preflight | Set Origin and Set Spacing replace the zero origin and the stored spacing | `override invalid X step` |

## Test inventory

On 2026-12-07 all twelve ordinary cases passed in both builds. The hidden boundary case passed in the out-of-core build through `OrientationAnalysisOocStoreContracts`.

| Test case | Status | Notes |
|-----------|--------|-------|
| `OrientationAnalysis::ReadAngDataFilter: Class 1 Analytical Oracle` | new-for-V&V | Checks geometry, all eight cell arrays, all three ensemble arrays and inherited tuple dimensions against inline expected values. |
| `OrientationAnalysis::ReadAngDataFilter: Non-Contiguous Phase Index` | new-for-V&V | A phase-2-only header requires three ensemble tuples; slots 0 and 1 retain invalid-phase defaults. Covers D3. |
| `OrientationAnalysis::ReadAngDataFilter: HexGrid Preflight Error (-19500)` | new-for-V&V | Checks preflight error `-19500` for HexGrid. |
| `OrientationAnalysis::ReadAngDataFilter: Missing GRID Preflight Error (-19501)` | new-for-V&V | Checks preflight error `-19501` when GRID is absent. |
| `OrientationAnalysis::ReadAngDataFilter: EbsdLib Error Passthrough - No Phase (-150)` | new-for-V&V | Checks successful preflight and execution error `-150` for a header without phases. |
| `OrientationAnalysis::ReadAngDataFilter: Phase 0 rejected (-19502)` | new-for-V&V | Checks execution error `-19502` for a phase-0 header section. Covers D5. |
| `OrientationAnalysis::ReadAngDataFilter: EbsdLib Error Passthrough - Truncated Data (-600)` | new-for-V&V | Checks execution error `-600` when four data rows are supplied for six points. |
| `OrientationAnalysis::ReadAngDataFilter: real HDF5 65536-block import oracle` | kept | Hidden. Defines 65,537 points and checks EulerAngles, Phases and Image Quality at the full-block boundary and tail, plus geometry and tuple dimensions. Added by #1750. |
| `OrientationAnalysis::ReadAngData: HeaderValidation symmetry` | kept | A synthetic header with Symmetry 999. Checks `-67600` in preflight and execute, and that the message names the value and the file. Covers D7. Added by #1973. |
| `OrientationAnalysis::ReadAngData: HeaderValidation dimensions` | kept | Sets `NCOLS_EVEN` or `NROWS` to -1 or 0. Checks `-67601` in preflight and execute, and that the messages name the key, value and file. A valid header still imports. Covers D7. Added by #1973. |
| `OrientationAnalysis::ReadAngData: HeaderValidation steps` | kept | Sets `XSTEP` or `YSTEP` to -1, 0, NaN or an overflow value. Checks `-1556` in preflight and execute, and that the message names the file. Covers D7. Added by #1973. |
| `OrientationAnalysis::ReadAngDataFilter: override invalid X step` | kept | A file with `XSTEP` 0 fails without overrides. With Set Origin and Set Spacing, execution uses the chosen origin and spacing. Added by #1997. |
| `OrientationAnalysis::ReadAngDataFilter: SIMPL Backwards Compatibility` | new-for-V&V | The shared loader reads the generated `6_4` and `6_5` fixtures. The case checks filter identity, empty comments and all four converted arguments. |

## Exemplar archive

- **Archive:** None in use; `read_ang_test.tar.gz` is retired. Current fixtures are inline.
- **SHA512:** No current registration in `src/Plugins/OrientationAnalysis/test/CMakeLists.txt`; the retired registration was `de7cd89d925da01f291f44686964ec89d469659d0005219f9869afe26b8f62af278461ac3f5deb3afe7f3e65ec074ab3a1357d77a1a5f92eb3a1ea8cc5e4b236`.
- **Provenance:** `src/Plugins/OrientationAnalysis/vv/provenance/ReadAngDataFilter.md`

## Deviations from DREAM.3D v6.5.171

See `vv/deviations/ReadAngDataFilter.md` for the root cause, affected users and recommendation. This table lists only Part 1 entries.

| Deviation | Observed difference |
|-----------|---------------------|
| `ReadAngDataFilter-D1` | SIMPLNX trims material names; DREAM.3D v6.5.171 preserves trailing spaces. |
| `ReadAngDataFilter-D2` | SIMPLNX assigns Micrometer units to TEM/ACOM headers that DREAM.3D v6.5.171 assigns Nanometer units. |
| `ReadAngDataFilter-D3` | SIMPLNX imports sparse phase indices with valid ensemble bounds; DREAM.3D v6.5.171 can crash. |
| `ReadAngDataFilter-D4` | Rejected files can have different error codes and detection stages. |
| `ReadAngDataFilter-D5` | SIMPLNX rejects phase-0 header sections; DREAM.3D v6.5.171 writes them into ensemble slot 0. |
| `ReadAngDataFilter-D7` | SIMPLNX rejects a negative or NaN step and an unsupported Symmetry; DREAM.3D v6.5.171 writes the step as spacing and stores the phase as unknown (999). |
