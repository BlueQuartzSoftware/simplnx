# Deviations from DREAM.3D v6.5.171: ReadCtfDataFilter

Part 1 lists differences from DREAM.3D v6.5.171. D8 is also a SIMPLNX defect that added header validation. Part 2 lists SIMPLNX defects and behavior changes. D4, D6, D7, and D10 restore legacy behavior. D9 adds header validation. All entries use one stable ID sequence.

---

## Part 1 — Differences from DREAM.3D v6.5.171

### ReadCtfDataFilter-D1

| Field | Value |
|---|---|
| **Deviation ID** | `ReadCtfDataFilter-D1` |
| **Filter UUID** | `7751923c-afb9-4032-8372-8078325c69a4` |
| **Status** | active |

**Symptom:** Unindexed points have phase 0 in SIMPLNX and phase 1 in DREAM.3D v6.5.171.

**Root cause:** Algorithmic choice. DREAM.3D changes every phase value below 1 to 1 before storing the phase array. SIMPLNX preserves phase zero because it identifies an unindexed point.

**Affected users:** Users who import CTF files with unindexed points and select or mask data by phase.

**Recommendation:** Trust SIMPLNX. Preserve phase zero to distinguish unindexed points from measured phase 1; use an explicit replacement if a workflow requires the old convention.

**Evidence:** The DREAM.3D `v6.5.171` source at `Source/Plugins/OrientationAnalysis/OrientationAnalysisFilters/ReadCtfData.cpp` contains the remap. PR #937 removes it from SIMPLNX. `Class 1 Analytical Oracle` asserts phases `{1, 2, 0, 1, 2, 0}`. The stock comparison on 2026-07-24 records 116,050 changed phase values in the 220,000-point Cugrid scan: `vv_work:ReadCtfDataFilter/results/compare_ab_2026-07-24.txt`. On 2026-12-07 both DREAM3D-NX storage settings reproduced the four archived well-formed outputs (`vv_work:ReadCtfDataFilter/recheck_2026-12-07/`).

---

### ReadCtfDataFilter-D2

| Field | Value |
|---|---|
| **Deviation ID** | `ReadCtfDataFilter-D2` |
| **Filter UUID** | `7751923c-afb9-4032-8372-8078325c69a4` |
| **Status** | active |

**Symptom:** With EDAX alignment enabled and a 6/mmm phase 1, DREAM.3D v6.5.171 adds 30 degrees to unindexed points' phi2; SIMPLNX leaves those values unchanged.

**Root cause:** Algorithmic choice. D1 makes DREAM.3D use phase 1's crystal structure for unindexed points. SIMPLNX uses the unknown-structure slot at phase zero, which does not receive a hexagonal correction.

**Affected users:** Users who retain unindexed Euler angles with EDAX alignment enabled and a 6/mmm phase 1.

**Recommendation:** Trust SIMPLNX. A point without an indexed phase must not inherit the orientation correction for a measured phase.

**Evidence:** `Euler Conversion Combinations` asserts unchanged unindexed values in all four modes. The 2026-07-24 stock comparison records 116,050 differing phi2 values in the Cugrid scan, each approximately 0.5235988 radians apart; the other 543,950 Euler components match exactly. See `vv_work:ReadCtfDataFilter/results/compare_ab_2026-07-24.txt`. On 2026-12-07 both DREAM3D-NX storage settings reproduced the four archived well-formed outputs (`vv_work:ReadCtfDataFilter/recheck_2026-12-07/`).

---

### ReadCtfDataFilter-D3

| Field | Value |
|---|---|
| **Deviation ID** | `ReadCtfDataFilter-D3` |
| **Filter UUID** | `7751923c-afb9-4032-8372-8078325c69a4` |
| **Status** | active |

**Symptom:** Malformed CTF input can crash DREAM.3D v6.5.171 or produce incorrect output; SIMPLNX rejects the input with an error.

**Root cause:** Bug. The import paths lacked checks for missing column buffers, empty phase definitions, phase bounds, and inconsistent dimensions. SIMPLNX now checks these conditions before copying or indexing data. It also rejects phase counts that exceed the preflight allocation after a file change. Errors `-19600` through `-19605` identify these conditions; preflight now rejects the zero-Z fixture earlier with `-67601` (D9).

**Affected users:** Users of DREAM3D-NX v7.0.0 through v7.4.1 who import malformed files or change a file during import. DREAM.3D v6.5.171 was affected by the missing-column, empty-phase, and out-of-range-phase defects.

**Recommendation:** Trust SIMPLNX. DREAM3D-NX v7.4.2 contains the guards; correct the reported input error before importing again.

**Evidence:** All release sources from `upstream/release/v7.0.0` through `upstream/release/v7.4.1` lack the guards; v7.4.2 contains them. The tagged legacy source performs unchecked copies and phase lookups. `vv_work:ReadCtfDataFilter/ReadMe.md` records two stock crashes and an out-of-range phase accepted on 2026-07-24. `vv_work:ReadCtfDataFilter/LegacyPatch.md` records a local proof version that rejects all three inputs on 2026-09-17 and preserves 60 datasets across four well-formed cases. Current error tests assert `-19600`, `-19601`, `-19602`, and `-19604`; `-19603` and `-19605` require file-change injection. On 2026-12-07 both DREAM3D-NX storage settings reproduced the four archived well-formed outputs (`vv_work:ReadCtfDataFilter/recheck_2026-12-07/`).

---

### ReadCtfDataFilter-D5

| Field | Value |
|---|---|
| **Deviation ID** | `ReadCtfDataFilter-D5` |
| **Filter UUID** | `7751923c-afb9-4032-8372-8078325c69a4` |
| **Status** | active |

**Symptom:** EDAX alignment omitted the 30-degree phi2 correction for 6/m phases.

**Root cause:** Bug. The condition selected only `Hexagonal_High` (6/mmm). The Oxford/HKL-to-EDAX axis correction applies to the hexagonal lattice in both 6/m and 6/mmm. The current condition accepts both classes and applies the correction before converting to radians.

**Affected users:** Users of DREAM3D-NX v7.0.0 through v7.4.2 who import 6/m data with EDAX alignment enabled. DREAM.3D v6.5.171 was affected.

**Recommendation:** Trust SIMPLNX. The fix will be in the DREAM3D-NX release after v7.4.2; re-import 6/m data with that correction when EDAX alignment is required.

**Evidence:** All ten release sources and the tagged legacy source select only `Hexagonal_High`. PR #1781 (`84c66066a`) introduces `IsHexagonalCrystalStructure()` in `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/utilities/EbsdReaderUtilities.hpp`. `Euler Conversion Combinations` checks both hexagonal classes, cubic points, and phase-zero points in all four modes.

---

### ReadCtfDataFilter-D8

| Field | Value |
|---|---|
| **Deviation ID** | `ReadCtfDataFilter-D8` |
| **Filter UUID** | `7751923c-afb9-4032-8372-8078325c69a4` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2. The preflight-preview crash affects v7.2.1 through v7.4.2, the releases that contain the phase preview. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** An unsupported Laue Group crashes the preflight preview. An XStep or YStep that is negative or not finite reaches the Image Geometry, also in multi-slice files. DREAM.3D v6.5.171 imports a negative or NaN XStep as the geometry spacing, and stores 999 (unknown crystal structure) for a phase with an unsupported Laue Group. It rejects a zero XStep. SIMPLNX rejects all of these inputs in preflight.

**Root cause:** Bug, and a difference from DREAM.3D v6.5.171. The preview uses an orientation-operations index from the file without a bounds check. Preflight did not check the header steps before it set the spacing. Preflight now returns `-67600` for an unsupported Laue Group; the message names the file, header key, value, and phase. A stored XStep, YStep, or ZStep that is not finite and positive is invalid spacing and returns `-1556`; the message names the file. Set Spacing replaces the stored spacing. Execute returns the same error because it runs preflight first. DREAM.3D v6.5.171 checks only for a zero step, so it accepts a negative or non-finite step and any Laue Group value.

**Affected users:** Users who import malformed or edited CTF files. Valid files keep their symmetry mappings and geometry. DREAM.3D v6.5.171 results made from such files carry the invalid spacing or an unknown crystal structure.

**Recommendation:** Trust SIMPLNX. Correct the named header value or export the file again from the acquisition software. To replace an invalid stored step, enable Set Spacing.

**Evidence:** PR #1973. Synthetic files in `test/ReadCtfDataTest.cpp` reproduce the failure before the fix with EbsdLib 3.1.3. `OrientationAnalysis::ReadCtfData: HeaderValidation symmetry` checks `-67600`. `OrientationAnalysis::ReadCtfData: HeaderValidation steps` checks `-1556` for XStep and YStep values of -1, NaN, and infinity, with and without `ZCells 2`. `Zero Step Rejected by Geometry Validation (-1556)` checks a zero XStep and an explicit zero ZStep, and execution with Set Origin and Set Spacing. The oracle is the supported symmetry domain and the finite, positive grid contract. The release sources v7.2.1 through v7.4.2 contain the unchecked `laueOps[...]` lookup in `EbsdReaderUtilities.hpp`. At the DREAM.3D v6.5.171 tag, `Source/EbsdLib/HKL/CtfReader.cpp` returns `-102` when XStep or YStep is zero. `vv_work:ReadCtfDataFilter/header_validation_2026-12-07/ReadMe.md` records stock DREAM.3D v6.5.171 runs and current SIMPLNX runs, in-core and forced out-of-core, for nine header edits. The two SIMPLNX modes return the same error for each edit.

---

## Part 2 — SIMPLNX defects and behavior changes

### ReadCtfDataFilter-D4

| Field | Value |
|---|---|
| **Deviation ID** | `ReadCtfDataFilter-D4` |
| **Filter UUID** | `7751923c-afb9-4032-8372-8078325c69a4` |
| **Status** | retired 2026-07-24 |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | DREAM3D-NX v7.4.2 |

**Symptom:** A multi-slice CTF file produced a single-slice geometry without a warning.

**Root cause:** Bug. Preflight used a fixed Z extent and spacing of 1. It ignored the header's ZCells and ZStep, so the copy loop read only the first slice. The current filter uses ZCells and ZStep. A missing ZStep gives spacing 1. A stored ZStep that is not finite and positive returns `-1556` unless Set Spacing replaces it (D8).

**Affected users:** Users who imported multi-slice CTF files in DREAM3D-NX v7.0.0 through v7.4.1.

**Recommendation:** Trust SIMPLNX. Re-import these files with DREAM3D-NX v7.4.2 or later to recover all slices.

**Evidence:** Every release source through `upstream/release/v7.4.1` fixes Z to 1; v7.4.2 and the tagged legacy source read the header's Z extent. `vv_work:ReadCtfDataFilter/results/release_matrix.md` records the 2026-09-17 comparison: v7.4.1 gives 2×2×1, while v7.4.2 gives 2×2×2 with Z spacing 0.75. All 24 Euler values match DREAM.3D v6.5.171; two phase values differ as D1 specifies. `3D Multi-Slice CTF` checks both slice-spacing variants.

---

### ReadCtfDataFilter-D6

| Field | Value |
|---|---|
| **Deviation ID** | `ReadCtfDataFilter-D6` |
| **Filter UUID** | `7751923c-afb9-4032-8372-8078325c69a4` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | DREAM3D-NX v7.4.2 |

**Symptom:** Some converted Euler values differed from the double-intermediate result after rounding to float32.

**Root cause:** Bug. The port used a float32 radians constant and float32 arithmetic. The current filter uses double-precision intermediates for the hexagonal shift and radian conversion, then stores float32 values. DREAM.3D v6.5.171 also used double-precision constants.

**Affected users:** Users who compare converted Euler values exactly or rely on the final float32 rounding.

**Recommendation:** Trust SIMPLNX. DREAM3D-NX v7.4.2 restores the more accurate conversion; re-import data when exact converted values matter.

**Evidence:** All release sources through v7.4.1 use `k_PiOver180F`; v7.4.2 uses `k_PiOver180D` and explicit float64 intermediates. The tagged legacy filter uses `SIMPLib::Constants::k_PiOver180`, declared as double in `Source/SIMPLib/Math/SIMPLibMath.h` at the SIMPL snapshot `0afaa6854` selected by the legacy tag date. `Euler Conversion Combinations` checks 7.125, 3.375, 6.75, and shifted 37.125 degrees with literals that distinguish the two conversion methods.

---

### ReadCtfDataFilter-D7

| Field | Value |
|---|---|
| **Deviation ID** | `ReadCtfDataFilter-D7` |
| **Filter UUID** | `7751923c-afb9-4032-8372-8078325c69a4` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | DREAM3D-NX v7.4.2 |

**Symptom:** A reader failure could produce a filter error with code zero instead of its negative error code.

**Root cause:** Bug. The filter read only the reader's error-code member, which some failures leave at zero. The current preflight and execution paths use the negative return code when that member is not negative. DREAM.3D v6.5.171 used the return code directly.

**Affected users:** Users who import files with a zero scan step or other reader failures that set only a return code and message.

**Recommendation:** Trust SIMPLNX. DREAM3D-NX v7.4.2 reports the failure code needed to diagnose these inputs.

**Evidence:** All release sources through v7.4.1 call `MakeErrorResult(reader.getErrorCode(), ...)`; v7.4.2 adds the fallback in both read paths. The tagged legacy `readDataFile()` uses `setErrorCondition(err)`. No current test checks either fallback. The zero-step fixture that checked the execution fallback now fails in preflight with `-1556` (D8).

---


### ReadCtfDataFilter-D9

| Field | Value |
|---|---|
| **Deviation ID** | `ReadCtfDataFilter-D9` |
| **Filter UUID** | `7751923c-afb9-4032-8372-8078325c69a4` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** A header with an explicit `ZCells 0` passed preflight and failed only when the data was read.

**Root cause:** Bug. Preflight changed an explicit zero to one slice. CtfReader keeps an explicit zero and sets an absent ZCells key to one. Preflight now rejects an explicit zero with `-67601`; the message names the file, ZCells, and the value. An absent ZCells key still gives one slice, and a negative ZCells still returns `-19604`. DREAM.3D v6.5.171 also accepts an explicit zero: its writer then fails with `-803` and leaves a partial file without geometry or CrystalStructures, but the process exits with status 0. Neither version produces a usable result, so this is not listed as a difference from DREAM.3D v6.5.171.

**Affected users:** Users who import malformed CTF files with an explicit zero slice count.

**Recommendation:** Trust SIMPLNX. Correct ZCells to a positive slice count, or remove the key for a 2D file.

**Evidence:** PR #1973. `Zero ZCells preflight rejected (-67601)` fails without the preflight check because preflight succeeds. It checks `-67601` in preflight and execute. `Class 1 Analytical Oracle` checks the absent-key one-slice import, and `Invalid Cells Preflight Error (-19604)` checks negative ZCells. The v7.4.2 source changes ZCells 0 to one slice in preflight and relies on an execute-time check. `vv_work:ReadCtfDataFilter/header_validation_2026-12-07/ReadMe.md` records the stock DREAM.3D v6.5.171 run and the current SIMPLNX runs, in-core and forced out-of-core, for `ZCells 0` and `ZCells -1` on a two-slice file.

---

### ReadCtfDataFilter-D10

| Field | Value |
|---|---|
| **Deviation ID** | `ReadCtfDataFilter-D10` |
| **Filter UUID** | `7751923c-afb9-4032-8372-8078325c69a4` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** When an LF phase line ended with Laue group 11 or 10, the import stored Triclinic in `CrystalStructures`. Group 9 at the end of an LF line caused the import to fail with `stoi: no conversion`. An empty phase name caused the same failure with LF or CRLF. When a comment ended an LF line, the preflight text lost the last character of the comment. All output arrays were correct in that case.

**Root cause:** Bug. The reader removed one character after reading each phase line. With CRLF it removed the carriage return. With LF it removed the last data character. The parser also skipped empty fields, which shifted later fields to the left. The corrected reader consumes either line ending and keeps empty fields in position.

**Affected users:** Users who imported LF files with a Laue group number or a comment at the end of a phase line, or files with an empty phase name.

**Recommendation:** Check the line endings in the original CTF file. If it uses LF and a phase line ends with the Laue group number, compare that phase's `CrystalStructures` value with the file. Group 11 means Cubic_High, 10 means Cubic_Low, and 9 means Hexagonal_High. Re-import affected files with the DREAM3D-NX release after v7.4.2.

**Evidence:** `vv_work:ReadCtfDataFilter/phase_line_2026-12-15/ReadMe.md` records in-core runs with DREAM3D-NX v7.4.2, development builds with EbsdLib 3.1.4 and 3.1.5, and stock DREAM.3D v6.5.171. The v7.4.2 and 3.1.4 builds showed the defects. The 3.1.5 and legacy builds read these cases correctly. `Phase Line Endings and Empty Fields` checks all three ensemble arrays for five phase lines with each line ending.
