# V&V Report: ReadCtfDataFilter

|        |              |
|--------|--------------|
| Plugin | OrientationAnalysis |
| SIMPLNX UUID | `7751923c-afb9-4032-8372-8078325c69a4` |
| SIMPLNX Human Name | Read Oxford Instr. EBSD Data (.ctf) |
| DREAM.3D v6.5.171 equivalent | `ReadCtfData` (SIMPL UUID `d1df969c-0428-53c3-b61d-99ea2bb6da28`) |
| Verified commit | *<filled at SBIR deliverable assembly>* |
| Status | READY FOR REVIEW |
| Sign-off | Michael Jackson, 2026-07-24; second engineer: Jared Duffey, 2026-07-28 |

## At a glance

| Aspect | Current state |
|--------|---------------|
| Algorithm Relationship | Minor changes to `ReadCtfData` in DREAM.3D v6.5.171. SIMPLNX preserves phase zero, validates malformed input, and aligns both hexagonal Laue classes. |
| Oracle (confirmed) | Classes 1 and 4 use hand-authored CTF fixtures and exact expected values in `test/ReadCtfDataTest.cpp`. The phase-line case compares all three ensemble arrays with the CTF phase definitions. |
| Code paths enumerated | 24 of 38 exercised. Remaining paths include defensive guards, cancellation, display text, and I/O failures. |
| Tests today | 16 test cases include 4 analytical cases, 10 error cases, 1 SIMPL conversion case, and 1 hidden block-boundary case. The 15 default cases cover geometry, arrays, phase lines, conversions, geometry overrides, and input errors. |
| Exemplar archive | None. The retired `6_6_read_ctf_data_2.tar.gz` was replaced by inline analytical fixtures. |
| Legacy comparison | Run against DREAM.3D v6.5.171 on 2026-07-24. On 2026-12-07 both DREAM3D-NX storage settings reproduced all four archived current-pipeline outputs. In those four outputs, only unindexed phase values and their aligned Euler angles differ from stock (D1 and D2). |
| Bug flags | None |
| V&V phase | The current legacy comparison is complete. Changes since sign-off need a second-engineer review. |

## Summary

`ReadCtfDataFilter` imports an Oxford/HKL CTF file into an Image Geometry with cell and phase data. Hand-authored CTF files check geometry, array values, angle conversions, and header errors. The phase-line comparison confirmed the fix for truncated phase lines and empty names (D10).

## Algorithm Relationship

*Classification:* Minor changes

*Evidence:* `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/OrientationAnalysisLegacyUUIDMapping.hpp` maps `ReadCtfData` to this filter; both use phase loading, Euler interleaving, and column copying, with the differences listed in the deviations sidecar.

## Oracle

*Class:* 1 (Analytical) and 4 (Invariant).

*Applied:* Hand-authored CTF text defines geometry and copied values; double-precision angle formulas define float32 expectations, and invariants check phase preservation and ensemble sizing.

*Encoded:* In `src/Plugins/OrientationAnalysis/test/ReadCtfDataTest.cpp`, `Class 1 Analytical Oracle`, `Euler Conversion Combinations`, and `3D Multi-Slice CTF` use three fixture layouts, including four conversion modes and two slice-spacing variants. Those three cases pass in both builds. `Phase Line Endings and Empty Fields` checks five phase lines with both LF and CRLF against the fixture text and the CTF Laue-group table.

*Second-engineer review:* Jared Duffey, 2026-07-28; separate oracle re-derivation skipped because the expectations follow direct copies and elementwise formulas.

## Bugs found and fixed

All defects in this table are fixed. DREAM3D-NX v7.4.2 contains the fixes for `ReadCtfDataFilter-D3`, `ReadCtfDataFilter-D4`, `ReadCtfDataFilter-D6`, and `ReadCtfDataFilter-D7`. The fixes for `ReadCtfDataFilter-D5`, `ReadCtfDataFilter-D8`, `ReadCtfDataFilter-D9`, and `ReadCtfDataFilter-D10` will be in the DREAM3D-NX release after v7.4.2.

| Deviation | Defect | Affected released versions | Resolution |
|-----------|--------|----------------------------|------------|
| `ReadCtfDataFilter-D3` | Missing columns or invalid phase data could cause invalid memory access or incorrect output. | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was affected. | Reject missing columns, empty phase definitions, invalid phase values, invalid cell counts, and changed input sizes. |
| `ReadCtfDataFilter-D4` | Multi-slice CTF imports silently kept only the first slice. | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. | Use the header's Z extent and positive Z spacing; default missing spacing to 1. |
| `ReadCtfDataFilter-D5` | EDAX alignment omitted the 6/m hexagonal class. | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was affected. | Add 30 degrees to phi2 for both 6/m and 6/mmm before optional radian conversion. |
| `ReadCtfDataFilter-D6` | Float32 intermediates changed the rounded Euler-angle results. | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. | Use double-precision intermediates before storing each float32 result. |
| `ReadCtfDataFilter-D7` | Some reader failures produced error code zero. | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. | Use the negative reader return code when its error-code member is not negative. |
| `ReadCtfDataFilter-D8` | An unsupported Laue Group crashed the preflight preview. Invalid stored steps reached the Image Geometry. | DREAM3D-NX v7.0.0 through v7.4.2; the preview crash affects v7.2.1 through v7.4.2. DREAM.3D v6.5.171 accepted negative and NaN steps and unsupported Laue Group values. | Preflight returns `-67600` for an unsupported Laue Group and `-1556` for a stored step that is not finite and positive. |
| `ReadCtfDataFilter-D9` | An explicit ZCells 0 passed preflight and failed only when the data was read. | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 also accepted the header and wrote a partial file. | Preflight returns `-67601` for an explicit ZCells 0. A missing ZCells key still gives one slice. |
| `ReadCtfDataFilter-D10` | An LF phase line could give the wrong crystal structure or lose a comment character. A truncated Laue group or an empty phase name could stop the import. | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was not affected. | Read LF and CRLF phase lines in full and keep empty fields in position. |

## Code path coverage

24 of 38 paths exercised. The algorithm has no separate out-of-core branch.

Source: `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/Algorithms/ReadCtfData.cpp` (294 lines), `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/ReadCtfDataFilter.cpp` (302 lines), and `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/utilities/EbsdReaderUtilities.hpp` (783 lines).

Test names below omit the common `OrientationAnalysis::ReadCtfDataFilter: ` prefix. The two header-validation tests use the prefix `OrientationAnalysis::ReadCtfData: `.

| # | Phase | Path | Test case |
|---|-------|------|-----------|
| 1 | Preflight | Header read fails; propagate its error with a return-code fallback | *Not directly tested. No fixture fails the header read after file-path validation.* |
| 2 | Preflight | X cell count below 1 → `-19604` | `Invalid Cells Preflight Error (-19604)` / `Zero XCells` |
| 3 | Preflight | Y cell count below 1 → `-19604` | *Not directly tested. The invalid-dimension fixture sets X to zero.* |
| 4 | Preflight | Negative Z cell count → `-19604` | `Invalid Cells Preflight Error (-19604)` / `Negative ZCells` |
| 5 | Preflight | Create a 2D geometry with origin zero and micrometer units | `Class 1 Analytical Oracle` |
| 6 | Preflight | Create a multi-slice geometry with positive Z spacing | `3D Multi-Slice CTF` / `ZStep 0.75` |
| 7 | Preflight | Missing Z spacing → default to 1 | `3D Multi-Slice CTF` / `ZStep absent` |
| 8 | Preflight | Stored ZStep is zero or negative, and Set Spacing is off → `-1556` | `Zero Step Rejected by Geometry Validation (-1556)` — explicit `ZStep 0` variant |
| 9 | Preflight | Create int32 and float32 cell arrays | `Class 1 Analytical Oracle` — all nine cell arrays |
| 10 | Ensemble | Allocate phase count plus one; fill invalid slot and phase metadata | `Class 1 Analytical Oracle` and `Phase Line Endings and Empty Fields` check all three ensemble arrays |
| 11 | Preflight | Generate scan and phase display text | *Not directly tested. Tests do not assert display strings.* |
| 12 | Read | Propagate reader failures | `EbsdLib Error Passthrough - Truncated Data (-105)`, `EbsdLib Error Passthrough - Unknown Column (-107)` |
| 13 | Ensemble | No phase definitions → `-19600` | `Empty Phases rejected (-19600)` |
| 14 | Ensemble | Phase index exceeds preflight allocation → `-19605` | *Not directly tested. Requires a file change between preflight and the algorithm read.* |
| 15 | Copy | Reader supplies fewer cells than the geometry → `-19603` | *Not directly tested. The zero-Z fixture now fails in preflight with `-67601`; this guard needs a file change after preflight.* |
| 16 | Copy | Missing Phase or Euler column → `-19601` | *Not directly tested. The missing-column fixture removes BS only.* |
| 17 | Copy | Missing pass-through column → `-19601` | `Missing Data Column rejected (-19601)` — checks BS in the message |
| 18 | Copy | Phase equals the ensemble tuple count → `-19602` | `Out-of-Range Phase Value rejected (-19602)` — phase 3 with two defined phases |
| 19 | Copy | Negative phase → `-19602` | *Not directly tested. The invalid-phase fixture uses a positive value.* |
| 20 | Copy | Preserve phase zero and interleave Euler components | `Class 1 Analytical Oracle`; `3D Multi-Slice CTF` |
| 21 | Convert | Degrees, no hexagonal alignment | `Euler Conversion Combinations` / `Degrees, No Hex Alignment` |
| 22 | Convert | Degrees with alignment for 6/m and 6/mmm; preserve cubic and unindexed values | `Euler Conversion Combinations` / `Degrees, Hex Alignment` |
| 23 | Convert | Radians, no hexagonal alignment | `Euler Conversion Combinations` / `Radians, No Hex Alignment` |
| 24 | Convert | Radians with alignment for 6/m and 6/mmm; preserve phase values | `Euler Conversion Combinations` / `Radians, Hex Alignment` |
| 25 | Copy | Copy four int32 and three float32 pass-through columns | `Class 1 Analytical Oracle` — checks every value |
| 26 | Copy | Process a full 65,536-point block and a tail | `real HDF5 65536-block conversion oracle` through `OrientationAnalysisOocStoreContracts` |
| 27 | Cancellation | Return at any of four cancellation checks | *Not directly tested. Requires cancellation injection.* |
| 28 | I/O | Phase bulk write fails | *Not directly tested. Requires an injected store write failure.* |
| 29 | I/O | Crystal-structure cache read fails | *Not directly tested. Requires an injected store read failure.* |
| 30 | I/O | Euler block write fails | *Not directly tested. Requires an injected store write failure.* |
| 31 | I/O | Int32 pass-through write fails | *Not directly tested. Requires an injected store write failure.* |
| 32 | I/O | Float32 pass-through write fails | *Not directly tested. Requires an injected store write failure.* |
| 33 | Conversion | Convert SIMPL UUID/name and arguments | `SIMPL Backwards Compatibility` |
| 34 | Preflight | Explicit ZCells 0 → `-67601`; the message names the file and ZCells (D9) | `Zero ZCells preflight rejected (-67601)` |
| 35 | Read | Reader failure leaves its error-code member at zero → use the negative return code | *Not directly tested. The zero-step fixture that reached this fallback now fails in preflight with `-1556`.* |
| 36 | Preflight | Unsupported phase Laue Group → `-67600` before the phase preview looks up orientation operations (D8) | `OrientationAnalysis::ReadCtfData: HeaderValidation symmetry` |
| 37 | Preflight | Stored XStep or YStep is not finite and positive, and Set Spacing is off → `-1556`; the message names the file (D8) | `OrientationAnalysis::ReadCtfData: HeaderValidation steps`; `Zero Step Rejected by Geometry Validation (-1556)` — `XStep 0` variant |
| 38 | Preflight | Set Origin and Set Spacing replace the zero origin and the stored spacing | `Zero Step Rejected by Geometry Validation (-1556)` — execution with both overrides |

## Test inventory

All cases are in `src/Plugins/OrientationAnalysis/test/ReadCtfDataTest.cpp` (754 lines). On 2026-12-07 all 14 ordinary cases then present passed in both builds. The hidden block-boundary case passed in the out-of-core build through `OrientationAnalysisOocStoreContracts`. On 2026-12-29 all 15 ordinary cases, including the new phase-line case, passed in both builds, and the hidden block-boundary case passed in the out-of-core build.

| Test case | Status | Notes |
|-----------|--------|-------|
| `OrientationAnalysis::ReadCtfDataFilter: Class 1 Analytical Oracle` | new-for-V&V | Checks 3×2×1 geometry, spacing, origin, units, all nine cell arrays, all three ensemble arrays, and tuple dimensions. |
| `OrientationAnalysis::ReadCtfDataFilter: Phase Line Endings and Empty Fields` | new-for-V&V | Checks preflight, execution, and all three tuples of CrystalStructures, MaterialName, and LatticeConstants. Covers D10 with three terminal Laue groups, empty internal fields, and an empty phase name, each with LF and CRLF. |
| `OrientationAnalysis::ReadCtfDataFilter: Euler Conversion Combinations` | new-for-V&V | Checks 18 Euler values, crystal structures, and unchanged phases in `Degrees, No Hex Alignment`, `Degrees, Hex Alignment`, `Radians, No Hex Alignment`, and `Radians, Hex Alignment`. Includes 6/m and 6/mmm witnesses for D5 and rounding witnesses for D6. |
| `OrientationAnalysis::ReadCtfDataFilter: 3D Multi-Slice CTF` | new-for-V&V | Checks 2×2×2 dimensions, phases, Bands, and EulerAngles in `ZStep 0.75` and `ZStep absent`; covers D4. |
| `OrientationAnalysis::ReadCtfDataFilter: Empty Phases rejected (-19600)` | new-for-V&V | Checks the explicit error for a file with no phase definitions; covers D3. |
| `OrientationAnalysis::ReadCtfDataFilter: Missing Data Column rejected (-19601)` | new-for-V&V | Removes BS and checks the error code and column name; covers D3. |
| `OrientationAnalysis::ReadCtfDataFilter: Out-of-Range Phase Value rejected (-19602)` | new-for-V&V | Uses the first invalid phase value, 3; checks the error code and valid range `[0, 2]`; covers D3. |
| `OrientationAnalysis::ReadCtfDataFilter: Reader/Geometry Cell Count Mismatch rejected (-101105)` | retired | Replaced by `Zero ZCells rejected at execute (-102312)` in #1976. Preflight now rejects the same zero-Z fixture before the reader runs. |
| `OrientationAnalysis::ReadCtfDataFilter: Zero ZCells rejected at execute (-102312)` | retired | Added by #1976. Replaced by the preflight rejection in #1973. |
| `OrientationAnalysis::ReadCtfDataFilter: Zero ZCells preflight rejected (-67601)` | kept | Added by #1973. Sets ZCells to zero. Checks `-67601` in preflight and execute, and that the message names ZCells and the file. Fails without the preflight check. Covers D9. |
| `OrientationAnalysis::ReadCtfDataFilter: Invalid Cells Preflight Error (-19604)` | new-for-V&V | Checks `Zero XCells` and `Negative ZCells` preflight rejections; covers D3. |
| `OrientationAnalysis::ReadCtfDataFilter: EbsdLib Error Passthrough - Zero Step (-102)` | retired | Replaced by `Zero Step Rejected by Geometry Validation (-1556)`. Preflight now rejects a stored zero step before the reader reads the data. |
| `OrientationAnalysis::ReadCtfDataFilter: Zero Step Rejected by Geometry Validation (-1556)` | kept | Added by #1997. Two variants: XStep 0, and an explicit ZStep 0. Checks `-1556` without overrides. Execution with overrides gives origin (4, −3, 8) and spacing (0.25, 0.5, 4). |
| `OrientationAnalysis::ReadCtfData: HeaderValidation symmetry` | kept | Added by #1973. A synthetic header with Laue Group 999. Checks `-67600` in preflight and execute. Covers D8. |
| `OrientationAnalysis::ReadCtfData: HeaderValidation steps` | kept | Added by #1973. Sets XStep or YStep to -1, NaN, or infinity, with and without `ZCells 2`. Checks `-1556` in preflight and execute, and that the message names the file. Covers D8. |
| `OrientationAnalysis::ReadCtfDataFilter: EbsdLib Error Passthrough - Truncated Data (-105)` | new-for-V&V | Supplies four of six data rows and checks the premature-end error. |
| `OrientationAnalysis::ReadCtfDataFilter: EbsdLib Error Passthrough - Unknown Column (-107)` | new-for-V&V | Replaces BS with Bogus and checks the column-allocation error. |
| `OrientationAnalysis::ReadCtfDataFilter: real HDF5 65536-block conversion oracle` | new-for-V&V | Hidden case. Requires HDF5 stores; checks Euler values across a 65,536-point boundary, phase-zero preservation, Bands, and array storage formats. |
| `OrientationAnalysis::ReadCtfDataFilter: SIMPL Backwards Compatibility` | new-for-V&V | Loads the 6_4 name and 6_5 UUID fixtures with the shared conversion helper. Checks filter identity, empty comments and all six converted arguments. |

## Exemplar archive

- **Archive:** None. `6_6_read_ctf_data_2.tar.gz` is retired; current fixtures are inline.
- **SHA512:** Not applicable. `src/Plugins/OrientationAnalysis/test/CMakeLists.txt` has no ReadCtfData archive registration.
- **Provenance:** [src/Plugins/OrientationAnalysis/vv/provenance/ReadCtfDataFilter.md](provenance/ReadCtfDataFilter.md)

## Deviations from DREAM.3D v6.5.171

See [vv/deviations/ReadCtfDataFilter.md](deviations/ReadCtfDataFilter.md) for the root cause, affected users, and recommendation. This table lists only Part 1 entries.

| Deviation | Observed difference |
|-----------|---------------------|
| `ReadCtfDataFilter-D1` | SIMPLNX preserves unindexed phase zero; DREAM.3D remaps it to phase 1. |
| `ReadCtfDataFilter-D2` | SIMPLNX does not apply phase 1's hexagonal correction to unindexed points. |
| `ReadCtfDataFilter-D3` | SIMPLNX rejects malformed input that can crash DREAM.3D or cause invalid memory access. |
| `ReadCtfDataFilter-D5` | SIMPLNX applies EDAX alignment to both 6/m and 6/mmm; DREAM.3D applies it only to 6/mmm. |
| `ReadCtfDataFilter-D8` | SIMPLNX rejects a negative or NaN step and an unsupported Laue Group; DREAM.3D v6.5.171 writes the step as spacing and stores the phase as unknown (999). |
