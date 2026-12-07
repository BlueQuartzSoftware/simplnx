# V&V Report: ComputeFaceIPFColoringFilter

|        |              |
|--------|--------------|
| Plugin | OrientationAnalysis |
| SIMPLNX UUID | `30759600-7c02-4650-b5ca-e7036d6b568e` |
| SIMPLNX Human Name | Compute IPF Colors (Face) |
| DREAM.3D v6.5.171 equivalent | `GenerateFaceIPFColoring` (SIMPL UUID `0a121e03-3922-5c29-962d-40d88653f4b6`) |
| Verified commit | *<filled at SBIR deliverable assembly>* |
| Status | COMPLETE |
| Sign-off | Michael Jackson, 2026-06-30; second engineer: Nathan Young, 2026-07-10 |

## At a glance

| Aspect | Current state |
|--------|---------------|
| Algorithm Relationship | Minor changes to `GenerateFaceIPFColoring` in DREAM.3D v6.5.171. SIMPLNX separates the two RGB outputs, adds color keys and corrects phase handling. |
| Oracle (confirmed) | Classes 1 and 4: exact TSL corner colors and a zero-red basal-plane invariant. One five-face fixture in `test/ComputeFaceIPFColoringTest.cpp` encodes these checks for the resident and the out-of-core algorithm. All pass in CI. |
| Code paths enumerated | 21 of 32 exercised by the mapped tests. Gaps include invalid array types, invalid choices, read failures, memory-limited lookups, cancellation and unsupported phase or symmetry inputs. |
| Tests today | Seven test cases cover analytical colors in both algorithm paths, phase bounds, unreferenced phases, working-memory limits, invalid selections, color-key routing and SIMPL conversion. Companion out-of-core tests in the SimplnxOoc repository replace the retired hidden boundary case. |
| Exemplar archive | `6_6_Small_IN100_GBCD.tar.gz` supplies inputs for validation and color-key tests. The archived face colors are no longer a correctness oracle. |
| Legacy comparison | Not run on the current algorithm. The available comparison is dated 2026-06-30; algorithm source changed after that run. |
| Bug flags | None |
| V&V phase | COMPLETE. The seven test cases cover the analytical oracle and both fixed defects. All pass in CI. |

## Summary

`ComputeFaceIPFColoringFilter` calculates an IPF color for each side of a surface-mesh face. A five-face analytical fixture and a basal-plane invariant check the corrections for wrong-phase coloring in the resident and the out-of-core algorithm; phase-bounds tests check the correction for out-of-range phase access. All pass in CI.

## Algorithm Relationship

*Classification:* Minor changes

*Evidence:* `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/OrientationAnalysisLegacyUUIDMapping.hpp` maps the legacy UUID to this filter; the same per-side orientation calculation now uses separate RGB arrays, selectable color keys and validated phase indices.

## Oracle

*Class:* 1 (Analytical), with 4 (Invariant).

*Applied:* Hand-derived TSL corner colors specify both RGB arrays on five cubic/hexagonal faces with distinct feature orientations; the hexagonal basal direction must have a zero red channel.

*Encoded:* `src/Plugins/OrientationAnalysis/test/ComputeFaceIPFColoringTest.cpp::OrientationAnalysis::ComputeFaceIPFColoringFilter: Class 1 Oracle - mixed-phase analytical` — one five-face fixture, 30 exact color-byte checks and one invariant. All pass in CI.

*Second-engineer review:* Nathan Young, 2026-07-10.

## Bugs found and fixed

All defects in this table are fixed. The fixes will be in the DREAM3D-NX release after v7.4.2. DREAM3D-NX v7.4.2 contains the fix for `ComputeFaceIPFColoringFilter-D1`.

| Deviation | Defect | Affected released versions | Resolution |
|-----------|--------|----------------------------|------------|
| `ComputeFaceIPFColoringFilter-D1` | The second face side used the first side's symmetry operator. Mixed-phase colors were wrong, and some exterior sides stayed black. | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was affected. | Each side uses its own phase and orientation. The five-face oracle checks exact colors. |
| `ComputeFaceIPFColoringFilter-D3` | A referenced positive phase outside the ensemble range caused an out-of-bounds read. | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was affected. | Validation returns `-24341` before coloring either side; it ignores unreferenced feature phases. |

## Code path coverage

21 of 32 paths exercised. Each uncovered path has a reason below.

Source: `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/Algorithms/ComputeFaceIPFColoring.cpp` (490 lines), its shared `OrientationTupleLookup.hpp`, and `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/ComputeFaceIPFColoringFilter.cpp` (216 lines).

The resident path uses direct array access with parallelization disabled. The out-of-core path reads at most 262,144 faces per block and uses a smaller block when the working-memory grant requires it. Both paths use the same per-face color calculation. Validation reads Face Labels in blocks of 65,536 and copies the complete Feature Phases array.

Test names below omit `OrientationAnalysis::ComputeFaceIPFColoringFilter:`. Rows that name companion tests are not counted as exercised: those tests are in the SimplnxOoc repository, not in this filter's test file.

| # | Phase | Path | Test case |
|---|-------|------|-----------|
| 1 | Preflight | Reject selected arrays with incompatible types or component shapes | *Not directly tested. The array-selection parameters reject these arrays; no current test selects one.* |
| 2 | Preflight | Face Labels and Face Normals have different tuple counts → `-2430` | `Invalid filter execution` / `Inconsistent face data tuple dimensions` |
| 3 | Preflight | Missing Face Labels → parameter error `-204` | `Invalid filter execution` / `Missing face labels` |
| 4 | Preflight | Feature Euler Angles and Feature Phases have different tuple counts → `-2432` | `Invalid filter execution` / `Inconsistent feature data tuple dimensions` |
| 5 | Preflight | Create two uint8 RGB arrays with the face tuple shape | `Class 1 Oracle - mixed-phase analytical` |
| 6 | Routing | Color Key 0 selects TSL | `Class 1 Oracle - mixed-phase analytical` — exact RGB values |
| 7 | Routing | Color Key 1 selects PUCM | `ColorKey choice reaches algorithm` — first-side array differs from TSL; no independent PUCM values |
| 8 | Routing | Color Key 2 selects Nolze-Hielscher | `ColorKey choice reaches algorithm` — first-side array differs from TSL; no independent Nolze-Hielscher values |
| 9 | Routing | Invalid color-key index → `-24340` | *Not directly tested. ChoicesParameter rejects an invalid index before execution.* |
| 10 | Validation | Propagate a Feature Phases bulk-read failure | *Not directly tested. Requires an injected store read failure.* |
| 11 | Validation | Propagate a Face Labels bulk-read failure | *Not directly tested. Requires an injected store read failure.* |
| 12 | Validation | Skip non-positive face labels | `Class 1 Oracle - mixed-phase analytical`; `Phase Index Bounds` |
| 13 | Validation | Accept referenced positive phases within the ensemble range | `Class 1 Oracle - mixed-phase analytical` |
| 14 | Validation | Reject an out-of-range phase on the first side → `-24341` | `Phase Index Bounds` / `First Feature Phase returns an error` |
| 15 | Validation | Reject an out-of-range phase on the second side → `-24341` | `Phase Index Bounds` / `Second Feature Phase returns an error` |
| 16 | Validation | Ignore an invalid phase on an unreferenced feature | `Unreferenced Feature Phase resident scenarios` — both algorithms |
| 17 | First color | Use the first feature's phase, Euler angles and face normal | `Class 1 Oracle - mixed-phase analytical` — cubic red/blue and hexagonal c-axis red |
| 18 | First color | Non-positive first label gives phase zero and black | `Class 1 Oracle - mixed-phase analytical` — face 1 |
| 19 | First color | Positive phase has an unsupported Laue index → skip color write | *Not directly tested. No fixture assigns an unsupported structure to a referenced positive phase.* |
| 20 | Second color | Use the second feature's phase, Euler angles and reversed normal | `Class 1 Oracle - mixed-phase analytical` — hexagonal green and cubic red/blue |
| 21 | Second color | Non-positive second label gives phase zero and black | `Class 1 Oracle - mixed-phase analytical` — face 2 |
| 22 | Second color | Positive phase has an unsupported Laue index → skip color write | *Not directly tested. No fixture assigns an unsupported structure to a referenced positive phase.* |
| 23 | Both colors | Positive feature label maps to a zero or negative phase → black | *Not directly tested. The black-color fixtures use non-positive feature labels.* |
| 24 | Validation | Read full 65,536-face blocks and a partial final block | `ColorKey choice reaches algorithm` — the 756,474-face input spans both block sizes |
| 25 | Loops | Empty face array skips validation and coloring loops | *Not directly tested. All fixtures contain faces.* |
| 26 | Dispatch | Any out-of-core store, or a forced out-of-core algorithm, selects the block path; otherwise the resident path runs | `Class 1 Oracle - mixed-phase analytical` — both algorithm scenarios check the same exact colors |
| 27 | Out-of-core block | Working memory admits whole lookup tables → cache Feature Phases, Euler angles and Crystal Structures | `Class 1 Oracle - mixed-phase analytical` — out-of-core algorithm scenario |
| 28 | Out-of-core block | Working memory admits only part → gather lookup tuples per face block in pages, with a smaller block if needed | *Not directly tested in this repository. Companion tests in SimplnxOoc check exact colors with limited working memory.* |
| 29 | Out-of-core block | Working memory admits less than one face and one lookup page → `-24359`; the resident algorithm needs no grant | `working headroom applies only to OOC computation` |
| 30 | Out-of-core block | Lookup, face or color read or write fails → `-24350` through `-24358` with the array path; read warnings are kept | *Not directly tested in this repository. Companion read-failure and warning tests in SimplnxOoc.* |
| 31 | Out-of-core block | Cancellation → return before the next block or lookup; outputs keep their default values | *Not directly tested in this repository. Companion cancellation tests in SimplnxOoc.* |
| 32 | Out-of-core block | Full 262,144-face blocks and a partial final block | `ColorKey choice reaches algorithm` — out-of-core algorithm scenario on 756,474 faces; no exact values. Companion disk-backed tests in SimplnxOoc check analytical colors across both block boundaries. |

## Test inventory

| Test case | Status | Notes |
|-----------|--------|-------|
| `OrientationAnalysis::ComputeFaceIPFColoringFilter: Class 1 Oracle - mixed-phase analytical` | new-for-V&V | Checks 30 RGB bytes and one zero-red invariant on five faces with distinct feature orientations. Runs the resident and the out-of-core algorithm on in-memory stores. Covers D1 and the current hexagonal hue convention. |
| `OrientationAnalysis::ComputeFaceIPFColoringFilter: Phase Index Bounds` | kept | Checks `-24341` for a referenced invalid phase on each side. Uses HDF5-OOC stores when that backend is available. Covers D3. |
| `OrientationAnalysis::ComputeFaceIPFColoringFilter: Unreferenced Feature Phase resident scenarios` | new-for-V&V | Runs both algorithms on in-memory stores and checks success for an invalid phase that no face references. Covers D3. |
| `OrientationAnalysis::ComputeFaceIPFColoringFilter: working headroom applies only to OOC computation` | new-for-V&V | Reserves all working memory. Checks `-24359` for the out-of-core algorithm and red for the resident algorithm on the same fixture. |
| `OrientationAnalysis::ComputeFaceIPFColoringFilter: genuine HDF5 65536-block tail oracle` | retired | Moved to the companion out-of-core tests in the SimplnxOoc repository. They check analytical colors across the validation and computation block boundaries on disk-backed stores. |
| `OrientationAnalysis::ComputeFaceIPFColoringFilter: Invalid filter execution` | kept | Three sections check one preflight error and one execute error each: `-2430` for a face tuple mismatch, `-2432` for a feature tuple mismatch and `-204` for missing Face Labels. |
| `OrientationAnalysis::ComputeFaceIPFColoringFilter: ColorKey choice reaches algorithm` | kept | Runs all three color keys on Small IN100 with both algorithms. Checks equal first-side array sizes and that each nondefault first-side array differs from TSL. |
| `OrientationAnalysis::ComputeFaceIPFColoringFilter: SIMPL Backwards Compatibility` | kept | `SIMPL 6.5 (UUID)` and `SIMPL 6.4 (Filter_Name)` sections check UUID, comments, five input paths and the first output name. |

## Exemplar archive

- **Archive:** `6_6_Small_IN100_GBCD.tar.gz`
- **SHA512:** `543e3bdcee24ff9e5cd80dfdedc39ceef1529e7172cebd01d8e5518292ffdf4e0eb2e79d75854cb3eaca5c60e19c861ca67f369e21b81c306edb66327f47a1e3`
- **Provenance:** `src/Plugins/OrientationAnalysis/vv/provenance/ComputeFaceIPFColoringFilter-circular-oracle.md`

## Deviations from DREAM.3D v6.5.171

See `vv/deviations/ComputeFaceIPFColoringFilter.md` for the root cause, affected users and recommendation for each difference. Only Part 1 entries appear here.

| Deviation | Observed difference |
|-----------|---------------------|
| `ComputeFaceIPFColoringFilter-D1` | SIMPLNX uses each side's own symmetry operator; DREAM.3D v6.5.171 uses the first phase on the second side. |
| `ComputeFaceIPFColoringFilter-D2` | The tested hexagonal basal direction is green in SIMPLNX and blue with the legacy library after correction of D1 in a local proof version. |
| `ComputeFaceIPFColoringFilter-D4` | SIMPLNX writes two three-component RGB arrays; DREAM.3D v6.5.171 writes one six-component array. |
| `ComputeFaceIPFColoringFilter-D5` | SIMPLNX adds PUCM and Nolze-Hielscher color keys; DREAM.3D v6.5.171 uses TSL only. |
