# Deviations from DREAM.3D v6.5.171: ReplaceElementAttributesWithNeighborValuesFilter

Part 1 lists the numeric-selection and loop-termination differences from DREAM.3D v6.5.171. Part 2 lists the fixed sibling-cast defect. All entries use one stable ID sequence.

---

## Part 1 — Differences from DREAM.3D v6.5.171

### ReplaceElementAttributesWithNeighborValuesFilter-D1

| Field | Value |
|---|---|
| **Deviation ID** | `ReplaceElementAttributesWithNeighborValuesFilter-D1` |
| **Filter UUID** | `65128c53-d3be-4a69-a559-32a48d603884` |
| **Status** | active |

**Symptom:** A float64 or large-integer comparison array can select a different neighbor in SIMPLNX than in DREAM.3D v6.5.171.

**Root cause:** Bug. DREAM.3D v6.5.171 stores the best candidate in a `float`; affected DREAM3D-NX releases use `float32`. The comparison then converts this rounded value back to the array type. For LessThan at threshold 0.5, two passing float64 candidates encountered as 1.00000004 then 1.00000002 both round to 1.0 in the temporary. The second candidate replaces the larger first candidate. SIMPLNX now uses `T best` and `T& best`, so it retains the larger value.

**Affected users:** Users with comparison values that lose precision when converted to float32. DREAM3D-NX v7.0.0 through v7.4.1 were affected. DREAM.3D v6.5.171 was affected.

**Recommendation:** Trust SIMPLNX. DREAM3D-NX v7.4.2 contains the fix and selects the best candidate in the input array's numeric type.

**Evidence:** PR #1680 (`4fd0abee9`) changes the temporary and reference from float32 to `T`. Direct inspection of all `upstream/release/v7.0.0` through `upstream/release/v7.4.1` algorithm snapshots finds float32; `upstream/release/v7.4.2` has `T`. The DREAM.3D `v6.5.171` source is `Source/Plugins/OrientationAnalysis/OrientationAnalysisFilters/ReplaceElementAttributesWithNeighborValues.cpp`. The current test file uses float32 comparison arrays and has no precision-specific regression fixture.

### ReplaceElementAttributesWithNeighborValuesFilter-D3

| Field | Value |
|---|---|
| **Deviation ID** | `ReplaceElementAttributesWithNeighborValuesFilter-D3` |
| **Filter UUID** | `65128c53-d3be-4a69-a559-32a48d603884` |
| **Status** | active |

**Symptom:** With loop mode enabled, DREAM.3D v6.5.171 repeats unchanged passes until cancelled when the failing cells have no passing face neighbor. SIMPLNX returns error `-15002`, and tuples copied in earlier passes remain changed.

**Root cause:** Bug in DREAM.3D v6.5.171, which DREAM3D-NX v7.0.0 through v7.4.2 also had. The loop counts failing cells, not completed replacements. If no neighbor passes the threshold, no value changes, but `loopUntilDone && count > 0` starts another pass. SIMPLNX now also counts the selected replacements. In loop mode, a complete pass with failing cells and no selected replacement returns `-15002`. The message names the comparison array, the remaining cell count and the threshold, and suggests a change to *Threshold Value* or *Loop Until Gone*. Each pass must be able to update the values that the next pass reads, so in loop mode preflight returns `-15003` when the comparison array is not in the geometry's Cell Attribute Matrix; a second path to the same array is accepted. Preflight also returns `-15003` in both modes when the geometry has no Cell Attribute Matrix. Single-pass mode accepts a comparison array outside Cell Data and still leaves cells without a passing neighbor unchanged. Cancellation between passes is reported as `-1`, before the stall check. The fix will be in the DREAM3D-NX release after v7.4.2.

**Affected users:** Users who enable Loop Until Gone on data with no passing comparison value, or on a failing region that cannot receive a passing value. Users who enable Loop Until Gone with a comparison array outside the geometry's Cell Attribute Matrix.

**Recommendation:** Trust SIMPLNX. When `-15002` occurs, change *Threshold Value* or disable *Loop Until Gone*. A single pass returns with cells unchanged when they have no passing face neighbor. For loop mode, select a comparison array in the geometry's Cell Attribute Matrix.

**Evidence:** All ten release snapshots from `upstream/release/v7.0.0` through `upstream/release/v7.4.2` and the DREAM.3D `v6.5.171` source repeat based on the count of failing cells. PR #1974 (`7b9983ec7`) adds the stall error and the Cell Data check; its test plan records the regression runs. `No donor termination`, `Partial progress before stall`, `External comparison array`, `Missing Cell Data`, `Comparison array alias`, `Repeated donor propagation` and `Cancellation takes priority over stall` check the errors and the exact tuples with hand-derived line fixtures. The hidden `real-store termination and donor propagation` case repeats the stall and donor checks with out-of-core stores. The 2026-07-21 legacy comparison does not cover a stalled loop. On 2026-12-07 the in-core and forced out-of-core outputs matched the archived DREAM3D-NX output for all 2 cases (`vv_work:ReplaceElementAttributesWithNeighborValuesFilter/recheck_2026-12-07/`).

---

## Part 2 — SIMPLNX defects and behavior changes

### ReplaceElementAttributesWithNeighborValuesFilter-D2

| Field | Value |
|---|---|
| **Deviation ID** | `ReplaceElementAttributesWithNeighborValuesFilter-D2` |
| **Filter UUID** | `65128c53-d3be-4a69-a559-32a48d603884` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | DREAM3D-NX v7.4.2 |

**Symptom:** Replacing a cell could throw `std::bad_cast` when the cell AttributeMatrix also contained a nonnumeric object, such as a `StringArray` or `NeighborList`.

**Root cause:** Bug. The copy loop applied `dynamic_cast<IDataArray&>` to every child without checking its type. SIMPLNX now uses a pointer cast and skips null results. It copies numeric `IDataArray` siblings; other children remain unchanged. DREAM.3D v6.5.171 calls the legacy `IDataArray::copyTuple()` interface without the failing SIMPLNX reference cast.

**Affected users:** Users whose cell AttributeMatrix contains nonnumeric children and at least one cell selected for replacement.

**Recommendation:** Trust SIMPLNX. Use DREAM3D-NX v7.4.2 or later to avoid this cast failure. Handle nonnumeric sibling values separately if they must follow the copied numeric tuples.

**Evidence:** PR #1680 (`4fd0abee9`) replaces the unchecked cast with typed child collection. Every release snapshot from `upstream/release/v7.0.0` through `upstream/release/v7.4.1` has the unchecked reference cast; `upstream/release/v7.4.2` has typed collection. The current algorithm retains the protection with a checked pointer cast. The DREAM.3D `v6.5.171` source uses the legacy array interface. The single-pass section of `External comparison array` puts a StringArray in Cell Data and checks that it is unchanged after a tuple is copied.
