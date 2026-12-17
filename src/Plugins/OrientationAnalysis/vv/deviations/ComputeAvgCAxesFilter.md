# Deviations from DREAM.3D v6.5.171: ComputeAvgCAxesFilter

Part 1 lists the output differences from DREAM.3D v6.5.171 (D1, D2 and D6). Part 2 lists fixed SIMPLNX defects (D3 through D5). Both parts use one stable ID sequence. The Filter UUID is the permanent cross-reference anchor.

---

## Part 1 — Differences from DREAM.3D v6.5.171

### ComputeAvgCAxesFilter-D1

| Field | Value |
|---|---|
| **Deviation ID** | `ComputeAvgCAxesFilter-D1` |
| **Filter UUID** | `453cdb58-7bbb-4576-ad5e-f75a1c54d348` |
| **Status** | active |

**Symptom:** SIMPLNX writes three NaN components for a feature with no hexagonal contribution. DREAM.3D v6.5.171 leaves feature zero at `(0,0,0)` and writes `(0,0,1)` for an empty positive feature.

**Root cause:** Algorithmic choice. DREAM.3D v6.5.171 `FindAvgCAxes` has no Cell Phases or Crystal Structures inputs. It includes every cell with a positive FeatureId. Its final loop starts at feature 1 and supplies `(0,0,1)` when the count is zero. SIMPLNX accepts only Hexagonal_High and Hexagonal_Low contributions, finalizes from feature zero, and writes NaN when the count is zero. The current code also preserves hexagonal contributions when a feature contains both hexagonal and non-hexagonal cells. DREAM3D-NX v7.0.0 through v7.4.1 wrote NaN into the sum when a non-hexagonal cell occurred. DREAM3D-NX v7.4.2 decides whether to write NaN during finalization.

**Affected users:** Users with empty features, non-hexagonal phases, or mixed-phase features. Downstream calculations must handle NaN values.

**Recommendation:** Trust SIMPLNX for hexagonal C-axis statistics. Exclude features with NaN averages from downstream direction calculations.

**Evidence:** PR #1631 (`ec22ac375`) moved the NaN decision to finalization. DREAM.3D tag `v6.5.171`, `Source/Plugins/OrientationAnalysis/OrientationAnalysisFilters/FindAvgCAxes.cpp`, compared with `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/Algorithms/ComputeAvgCAxes.cpp`. `Class 1 Oracle (hand-built dataset)` checks NaN values for F0 (no assigned cells), F5 (empty positive feature), and F6 (one identity cell marked Cubic_High). The legacy source leaves F0 at zero and writes `(0,0,1)` for F5 and F6. The fixture does not contain a feature with both hexagonal and non-hexagonal cells.

---

### ComputeAvgCAxesFilter-D2

| Field | Value |
|---|---|
| **Deviation ID** | `ComputeAvgCAxesFilter-D2` |
| **Filter UUID** | `453cdb58-7bbb-4576-ad5e-f75a1c54d348` |
| **Status** | active |

**Symptom:** A large feature can have a different average C-axis direction from DREAM.3D v6.5.171, and the SIMPLNX result has unit length.

**Root cause:** Precision. DREAM.3D v6.5.171 transforms and sums the axes in float32 and divides by the count without normalizing the final mean. Rounding at each addition can change the direction even for identical orientations. SIMPLNX transforms, sums and normalizes in float64, then rounds each output component once. Both filters flip an axis when its cosine with the running direction is negative. SIMPLNX increments the count before the sign decision and DREAM.3D v6.5.171 increments it afterward. Near a zero dot product, rounding can change the sign decision.

**Affected users:** Users averaging many cells, comparing vector magnitudes, or processing orientations near the sign boundary.

**Recommendation:** Trust SIMPLNX. For identical orientations the mean direction should equal the common direction, and at the sign boundary the analytical fixture requires unit length.

**Evidence:** DREAM.3D v6.5.171, `Source/Plugins/OrientationAnalysis/OrientationAnalysisFilters/FindAvgCAxes.cpp:144-149,184-224,228-241`. The affected DREAM3D-NX releases span v7.0.0 through v7.4.2. In all ten releases, ComputeAvgCAxes.cpp stores each new component sum in float32. PR #1438 (`e6896714b`) changed orientation precision and removed final normalization, PR #1472 (`413e6fa46`) changed the matrix API, and PR #1631 (`ec22ac375`) restored final normalization. Commit `f3b6947d0` adds the fix. `Large Feature Analytical Precision` checks all three components for 1,000,003 identical orientations within 2e-7. The separate Class 1 fixture checks unit magnitude within 1e-5 at the F7 sign boundary. Its two possible directions are 60 degrees apart (see `../provenance/ComputeAvgCAxesFilter.md`).

---

### ComputeAvgCAxesFilter-D6

| Field | Value |
|---|---|
| **Deviation ID** | `ComputeAvgCAxesFilter-D6` |
| **Filter UUID** | `453cdb58-7bbb-4576-ad5e-f75a1c54d348` |
| **Status** | active |

**Symptom:** SIMPLNX returns error `-76405` for a negative FeatureId or one at or above the feature tuple count, including on non-hexagonal cells.

**Root cause:** Bug. DREAM.3D v6.5.171 skips negative IDs and uses positive IDs directly to index the counts and C-axis components. An oversized positive ID can read and write outside those arrays. SIMPLNX checks every ID before accumulation and phase selection.

**Affected users:** Users whose cell FeatureIds fall outside the output feature matrix.

**Recommendation:** Trust SIMPLNX. Correct the reported ID or supply the feature tuple it identifies.

**Evidence:** DREAM.3D v6.5.171, `Source/Plugins/OrientationAnalysis/OrientationAnalysisFilters/FindAvgCAxes.cpp:181-200,212-224`. The affected DREAM3D-NX releases span v7.0.0 through v7.4.2. Across all ten releases, ComputeAvgCAxes.cpp tests for a positive ID but lacks an upper-bound check before feature indexing. Commit `f3b6947d0` adds the fix. `Feature Id Bounds` requires -76405 for -1, 2 and INT32_MAX with two feature tuples on both cubic and hexagonal cells.

---

## Part 2 — SIMPLNX defects and behavior changes

### ComputeAvgCAxesFilter-D3

| Field | Value |
|---|---|
| **Deviation ID** | `ComputeAvgCAxesFilter-D3` |
| **Filter UUID** | `453cdb58-7bbb-4576-ad5e-f75a1c54d348` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** A participating cell with a negative or out-of-range phase could read outside Crystal Structures.

**Root cause:** Bug. Released algorithms use `crystalStructures[cellPhases[i]]`, or the equivalent lookup through `currentCellPhase`, without a bounds check. The current algorithm rejects a negative phase or a phase at or above the ensemble tuple count with `-76404`. It rejects an invalid FeatureId before accumulation and skips phase lookup for feature zero. DREAM.3D v6.5.171 has no phase lookup and was not affected.

**Affected users:** Users whose positive-FeatureId cells contain invalid phase indices.

**Recommendation:** Trust SIMPLNX with the fix. Correct any participating phase identified by error `-76404`.

**Evidence:** PR #1568 (`4ec21e93f`) adds the phase bounds check. `Phase Index Bounds` checks phase -1 and phase 2 with two ensemble tuples, on participating and background cells. The current guard is in `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/Algorithms/ComputeAvgCAxes.cpp`. Direct inspection of that path in every release branch from `upstream/release/v7.0.0` through `upstream/release/v7.4.2` finds the unchecked lookup.

---

### ComputeAvgCAxesFilter-D4

| Field | Value |
|---|---|
| **Deviation ID** | `ComputeAvgCAxesFilter-D4` |
| **Filter UUID** | `453cdb58-7bbb-4576-ad5e-f75a1c54d348` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | DREAM3D-NX v7.4.2 |

**Symptom:** Converted SIMPL pipelines selected a cell matrix for feature output and supplied AttributeMatrix paths where the filter required phase and crystal-structure arrays.

**Root cause:** Bug. `FromSIMPLJson()` derived the feature matrix from Quats, the phase path from the FeatureIds matrix, and the crystal-structure path from the AvgCAxes matrix. The correction derives the feature matrix from the output AvgCAxes path. It places `Phases` beside FeatureIds and `CrystalStructures` in the same container's `CellEnsembleData`. DREAM.3D v6.5.171 has no SIMPL-to-SIMPLNX conversion path and was not affected.

**Affected users:** Users who import legacy `FindAvgCAxes` pipelines into the affected DREAM3D-NX releases.

**Recommendation:** Trust SIMPLNX with the fix. After conversion, select the phase and crystal-structure arrays manually if their names differ from the conventional names.

**Evidence:** PR #1682 (`5eb69f359`) corrects the converted array paths. `SIMPL Backwards Compatibility` checks six arguments for the generated 6_5 and 6_4 fixtures. Both fixtures use `CellData` for the input and output matrix, so they do not isolate the corrected feature-matrix selection. Direct inspection of `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/ComputeAvgCAxesFilter.cpp` in every release branch finds the wrong mappings through v7.4.1 and the correction in v7.4.2.

---

### ComputeAvgCAxesFilter-D5

| Field | Value |
|---|---|
| **Deviation ID** | `ComputeAvgCAxesFilter-D5` |
| **Filter UUID** | `453cdb58-7bbb-4576-ad5e-f75a1c54d348` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.0. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | DREAM3D-NX v7.4.1 |

**Symptom:** Conversion rejected the legacy AvgCAxes output path instead of extracting its array name.

**Root cause:** Bug. `DataArrayNameFilterParameterConverter` requires a JSON string, but the legacy output parameter is a path object. `DataArrayCreationToDataObjectNameFilterParameterConverter` reads the array-name field from that object. DREAM.3D v6.5.171 has no SIMPL-to-SIMPLNX conversion path and was not affected.

**Affected users:** Users who import legacy `FindAvgCAxes` pipelines into the affected DREAM3D-NX releases.

**Recommendation:** Trust SIMPLNX with the fix. D4 also requires DREAM3D-NX v7.4.2 or later for the array-path mappings.

**Evidence:** PR #1476 (`e45bca2a5`) corrects the output-name converter. `SIMPL Backwards Compatibility` checks the converted output name `TestArray` for both legacy fixtures. The converter implementations are in `src/simplnx/Parameters/DataObjectNameParameter.cpp`. Direct inspection of `ComputeAvgCAxesFilter.cpp` in every release branch finds the string converter through v7.4.0 and the path-object converter in v7.4.1 and v7.4.2.
