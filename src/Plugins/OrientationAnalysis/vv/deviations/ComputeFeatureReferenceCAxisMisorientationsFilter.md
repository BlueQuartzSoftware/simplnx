# Deviations from DREAM.3D v6.5.171: ComputeFeatureReferenceCAxisMisorientationsFilter

Part 1 lists differences from DREAM.3D v6.5.171 (D1, D2, D5 and D6). Part 2 lists fixed SIMPLNX defects (D3 and D4). Both parts use the stable `ComputeFeatureReferenceCAxisMisorientationsFilter-D<N>` sequence. The Filter UUID is the permanent cross-reference anchor.

---

## Part 1 — Differences from DREAM.3D v6.5.171

### ComputeFeatureReferenceCAxisMisorientationsFilter-D1

| Field | Value |
|---|---|
| **Deviation ID** | `ComputeFeatureReferenceCAxisMisorientationsFilter-D1` |
| **Filter UUID** | `16c487d2-8f99-4fb5-a4df-d3f70a8e6b25` |
| **Status** | active |

**Symptom:** DREAM.3D v6.5.171 includes non-hexagonal cells in c-axis statistics; SIMPLNX skips them and gives NaN feature statistics when no hexagonal cell contributes.

**Root cause:** Bug. DREAM.3D v6.5.171 gates the angle calculation only on positive FeatureIds and CellPhases. It has no Crystal Structures input or hexagonal-phase check. A cubic cell therefore produces an angle from its quaternion and the supplied feature reference vector. That angle has no meaning under this filter's hexagonal-phase contract.

DREAM3D-NX v7.0.0 through v7.4.2 check Hexagonal-High or Hexagonal-Low before accumulating. DREAM.3D v6.5.171 was affected by the non-hexagonal cell defect; these DREAM3D-NX releases were not affected. DREAM3D-NX v7.0.0 through v7.2.2 write zero mean and standard deviation when no cells contribute. DREAM3D-NX v7.4.0 and v7.4.1 obtain NaN through division by zero. DREAM3D-NX v7.4.2 writes quiet NaN explicitly.

DREAM.3D v6.5.171 also replaces a zero-count feature mean with zero. Its standard-deviation calculation has no zero-count guard. Current SIMPLNX explicitly writes NaN for both outputs. It rejects an ensemble with no hexagonal phase with `-9802` and reports mixed phases with `-9803`.

**Affected users:** Users who process non-hexagonal cells, mixed-phase data, or features with no contributing cells.

**Recommendation:** Trust SIMPLNX. Zero cell angles mark skipped cells, and NaN feature statistics mark the absence of valid contributors.

**Evidence:** The `Class 1 — Realistic Microstructure (exposes divide-by-zero)` and `Class 4 — Invariants` cases assert both results. The source comparison uses `Source/Plugins/OrientationAnalysis/OrientationAnalysisFilters/FindFeatureReferenceCAxisMisorientations.cpp` at the DREAM.3D `v6.5.171` tag and the current SIMPLNX algorithm. The algorithm on all ten `upstream/release/v<version>` branches from v7.0.0 through v7.4.2 contains the hexagonal gate. PR #566 (`6cd130eff`) introduced the gate; PR #1438 (`e6896714b`) changed aggregation; PR #1636 (`c225e8a24`) made NaN output explicit.

---

### ComputeFeatureReferenceCAxisMisorientationsFilter-D2

| Field | Value |
|---|---|
| **Deviation ID** | `ComputeFeatureReferenceCAxisMisorientationsFilter-D2` |
| **Filter UUID** | `16c487d2-8f99-4fb5-a4df-d3f70a8e6b25` |
| **Status** | active |

**Symptom:** Rounding can change cell angles and feature statistics, including the mean and standard deviation of a large feature with one repeated angle.

**Root cause:** Precision. DREAM.3D v6.5.171 uses float matrices, vector operations and `acosf`, then accumulates the count, angle sum and squared differences in float32. Repeated rounding can shift the mean and give identical angles a nonzero spread. SIMPLNX computes angles and feature means in float64 and subtracts the unrounded mean from each participating stored float32 angle to calculate variance in float64. Output arrays remain float32.

**Affected users:** Users comparing angles across releases or calculating statistics for features with many cells.

**Recommendation:** Trust SIMPLNX. Identical angles should give their common angle as the mean and zero population standard deviation within the fixture tolerance.

**Evidence:** DREAM.3D v6.5.171, `Source/Plugins/OrientationAnalysis/OrientationAnalysisFilters/FindFeatureReferenceCAxisMisorientations.cpp:240-244,281-311,328-347`. The affected DREAM3D-NX releases span v7.0.0 through v7.4.2. ComputeFeatureReferenceCAxisMisorientations.cpp sums angles in float32 in all ten releases. Double vector math was present in v7.0.0. PR #1438 (`e6896714b`) changed traversal to plane, row, column order and introduced double variance sums in v7.4.0, while the mean still used float32. Commit `d18b4edf6` adds the fix. `Large constant-angle feature precision` checks two million 13.1° angles for a mean of 13.1° and zero spread within 0.00001°. The three Class 1 cases also check cell angles and feature statistics within 0.001°. The algorithm does not call `LaueOps::calculateMisorientation`.

---

### ComputeFeatureReferenceCAxisMisorientationsFilter-D5

| Field | Value |
|---|---|
| **Deviation ID** | `ComputeFeatureReferenceCAxisMisorientationsFilter-D5` |
| **Filter UUID** | `16c487d2-8f99-4fb5-a4df-d3f70a8e6b25` |
| **Status** | active |

**Symptom:** SIMPLNX returns error `-9806` for a negative FeatureId or one at or above the number of Average C-Axes tuples, even on a phase-zero cell.

**Root cause:** Bug. DREAM.3D v6.5.171 reads the feature reference axis without an upper-bound check on participating cells. Its variance pass uses every ID to index feature arrays, so a negative or oversized ID gives undefined behavior even when the mean skips that cell. SIMPLNX validates every ID before either pass.

**Affected users:** Users whose cell FeatureIds fall outside the feature reference array.

**Recommendation:** Trust SIMPLNX. Correct the reported ID or supply its missing reference tuple.

**Evidence:** DREAM.3D v6.5.171, `Source/Plugins/OrientationAnalysis/OrientationAnalysisFilters/FindFeatureReferenceCAxisMisorientations.cpp:281-296,308-315,336-342`. The affected DREAM3D-NX releases span v7.0.0 through v7.4.2. In all ten releases, ComputeFeatureReferenceCAxisMisorientations.cpp uses the cell ID in the variance pass without checking its range. Commit `d18b4edf6` adds the fix. `Feature Id bounds before statistics` requires -9806 for IDs -1 and 2 on a phase-zero cell with two feature tuples.

---

### ComputeFeatureReferenceCAxisMisorientationsFilter-D6

| Field | Value |
|---|---|
| **Deviation ID** | `ComputeFeatureReferenceCAxisMisorientationsFilter-D6` |
| **Filter UUID** | `16c487d2-8f99-4fb5-a4df-d3f70a8e6b25` |
| **Status** | active |

**Symptom:** A cell excluded from the mean can inflate the population standard deviation in DREAM.3D v6.5.171.

**Root cause:** Bug. DREAM.3D v6.5.171 counts only positive IDs with positive phases for the mean but includes every cell in the sum of squared differences. A phase-zero cell in a populated feature adds the squared difference between zero and the mean without increasing the denominator. The legacy filter also treats positive non-hexagonal phases as contributors (D1). SIMPLNX uses the same positive-ID, positive-hexagonal-phase rule for both statistics.

**Affected users:** Users whose features contain both contributing cells and cells excluded from the mean.

**Recommendation:** Trust SIMPLNX. The mean and population standard deviation must describe the same cells.

**Evidence:** DREAM.3D v6.5.171, `Source/Plugins/OrientationAnalysis/OrientationAnalysisFilters/FindFeatureReferenceCAxisMisorientations.cpp:281-282,308-316,328-347`. The affected DREAM3D-NX releases span v7.0.0 through v7.4.2. In all ten releases, ComputeFeatureReferenceCAxisMisorientations.cpp gates the mean on hexagonal participation but accumulates squared differences over every cell. Commit `d18b4edf6` adds the fix. `Statistics exclude nonparticipating cells` requires a 20° mean and 10° standard deviation from the two participating angles, 10° and 30°.

---

## Part 2 — SIMPLNX defects and behavior changes

### ComputeFeatureReferenceCAxisMisorientationsFilter-D3

| Field | Value |
|---|---|
| **Deviation ID** | `ComputeFeatureReferenceCAxisMisorientationsFilter-D3` |
| **Filter UUID** | `16c487d2-8f99-4fb5-a4df-d3f70a8e6b25` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | DREAM3D-NX v7.4.2 |

**Symptom:** Successful execution omits warning `-9803` when non-hexagonal phases are skipped.

**Root cause:** Bug. The affected algorithms append the warning to a local `Result<> result`, then return an empty result at the end. DREAM3D-NX v7.4.2 and the current filter return `result` and retain the warning. DREAM.3D v6.5.171 has no equivalent mixed-phase warning path.

**Affected users:** Users who depend on execution warnings to identify skipped non-hexagonal phases. The separate preflight warning `-9801` is not affected.

**Recommendation:** Trust SIMPLNX. The returned result now carries the warning that the algorithm creates.

**Evidence:** PR #1636 (`c225e8a24`) changes the final statement to `return result;`. The release sources through v7.4.1 discard the warning; v7.4.2 returns it. `Realistic Microstructure` exercises mixed phases, but its nonempty-warning assertion does not isolate `-9803` from the preflight warning.

---

### ComputeFeatureReferenceCAxisMisorientationsFilter-D4

| Field | Value |
|---|---|
| **Deviation ID** | `ComputeFeatureReferenceCAxisMisorientationsFilter-D4` |
| **Filter UUID** | `16c487d2-8f99-4fb5-a4df-d3f70a8e6b25` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** An invalid phase can read outside Crystal Structures, including on a cell that should be skipped.

**Root cause:** Bug. DREAM3D-NX v7.0.0 through v7.4.2 read `crystalStructures[cellPhases[cellIdx]]` before testing whether the cell participates. No phase-range check precedes that read. The current filter first requires a positive FeatureId and phase, then checks the phase against the ensemble tuple count. An invalid positive participating phase returns `-9804`; a nonpositive phase or feature zero skips the lookup. DREAM.3D v6.5.171 does not read Crystal Structures in this filter, so it has no such lookup.

**Affected users:** Users whose Cell Phases array contains an invalid ensemble index.

**Recommendation:** Trust SIMPLNX. Correct the phase index or supply the corresponding ensemble entry.

**Evidence:** PR #1568 (`4ec21e93f`) adds the participation and phase-range checks. The release algorithm sources from v7.0.0 through v7.4.2 perform the lookup before those checks. `Phase Index Bounds` checks the error and the two skip conditions. All visible tests pass in CI at `419f9db35`.
