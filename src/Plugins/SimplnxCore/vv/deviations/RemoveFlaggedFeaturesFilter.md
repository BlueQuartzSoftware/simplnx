# Deviations from DREAM.3D v6.5.171: RemoveFlaggedFeaturesFilter

Part 1 lists current differences from DREAM.3D v6.5.171. Part 2 lists fixed SIMPLNX defects and one change to SIMPLNX output between releases (D10). All entries share one stable ID sequence.

---

## Part 1 — Differences from DREAM.3D v6.5.171

### RemoveFlaggedFeaturesFilter-D3

| Field | Value |
|---|---|
| **Deviation ID** | `RemoveFlaggedFeaturesFilter-D3` |
| **Filter UUID** | `6e8cc6ec-8b9b-402e-9deb-85bd1cdba743` |
| **Status** | active |

**Symptom:** SIMPLNX returns `-45436` when no removed cell can be filled; DREAM.3D loops forever. SIMPLNX also prevents FeatureIds from being ignored and emits warning `-45438`.

**Root cause:** bug. An unflagged feature with no cells passes the all-flagged check but cannot supply fill values. Neither earlier implementation detected a pass without progress. Ignoring FeatureIds also prevented progress. The current algorithm checks progress and always copies FeatureIds.

**Affected users:** Users who flag every occupied feature or include FeatureIds among the ignored arrays with fill enabled. DREAM3D-NX v7.0.0 through v7.4.2 and DREAM.3D v6.5.171 were affected.

**Recommendation:** Trust SIMPLNX. The fix will be in the DREAM3D-NX release after v7.4.2. Keep an unflagged feature that owns cells, or disable fill; after `-45436`, removed cells remain -1.

**Evidence:** The tagged legacy removal source and every release source through v7.4.2 omit the progress guard. `Execute Error - no fill progress (-45436)` and `Fill cannot ignore the Feature Ids array (-45438 warning)` cover the fixes. `vv_work:RemoveFlaggedFeaturesFilter/ReadMe.md` and `vv_work:RemoveFlaggedFeaturesFilter/log_6_5_171_C_hang.txt` record the legacy timeout. The 2026-12-07 in-core and out-of-core recheck confirms this result. Both modes returned the archived error -45436 for C. See `vv_work:RemoveFlaggedFeaturesFilter/recheck_2026-12-07/`.

### RemoveFlaggedFeaturesFilter-D4

| Field | Value |
|---|---|
| **Deviation ID** | `RemoveFlaggedFeaturesFilter-D4` |
| **Filter UUID** | `6e8cc6ec-8b9b-402e-9deb-85bd1cdba743` |
| **Status** | active |

**Symptom:** SIMPLNX rejects invalid FeatureIds or tuple counts before removal; DREAM.3D can read beyond an array.

**Root cause:** bug. Earlier removal code indexed the active-feature vector without checking each ID. It also accepted a FeatureIds tuple count that differed from the geometry cell count. Remove and Extract then Remove now validate both before modification, with errors `-45435` and `-45437`.

**Affected users:** Users whose FeatureIds do not match the selected feature data or geometry. DREAM3D-NX v7.0.0 through v7.4.2 and DREAM.3D v6.5.171 were affected.

**Recommendation:** Trust SIMPLNX. The fix will be in the DREAM3D-NX release after v7.4.2. Correct the selected arrays or IDs before removal; validation errors leave the data unchanged.

**Evidence:** The tagged legacy source and every release source through v7.4.2 contain unchecked marking. The two execute-error tests assert the error codes and unchanged IDs. `vv_work:RemoveFlaggedFeaturesFilter/ReadMe.md` records the legacy out-of-range result on fixture D. The 2026-12-07 in-core and out-of-core recheck confirms this result. Both modes returned the archived error -45435 for D. See `vv_work:RemoveFlaggedFeaturesFilter/recheck_2026-12-07/`.

### RemoveFlaggedFeaturesFilter-D6

| Field | Value |
|---|---|
| **Deviation ID** | `RemoveFlaggedFeaturesFilter-D6` |
| **Filter UUID** | `6e8cc6ec-8b9b-402e-9deb-85bd1cdba743` |
| **Status** | active |

**Symptom:** SIMPLNX skips an empty flagged feature with warning `-53905`; DREAM.3D can create a false one-cell geometry at origin (-1,-1,-1). Earlier DREAM3D-NX releases threw an exception.

**Root cause:** bug. DREAM.3D initialized empty bounds to -1. Earlier SIMPLNX passed minimum bounds greater than maximum bounds to the crop. The current algorithm detects empty bounds, skips those features and lists them in one warning.

**Affected users:** Users who flag feature tuples that own no cells. DREAM3D-NX v7.0.0 through v7.4.2 and DREAM.3D v6.5.171 were affected.

**Recommendation:** Trust SIMPLNX. The fix will be in the DREAM3D-NX release after v7.4.2. No geometry should represent a feature that has no cells.

**Evidence:** `vv_work:RemoveFlaggedFeaturesFilter/ReadMe.md` records fixture F: DREAM.3D created `Feature_4` with ID 0 and CellValue 100. Tagged legacy extraction initializes bounds to -1. All DREAM3D-NX release sources through v7.4.2 omit the skip check. The empty-feature test asserts one warning and absent geometries. The 2026-12-07 in-core and out-of-core recheck confirms this result. F still skips the empty feature. Its populated crop now omits the feature matrix (D7). See `vv_work:RemoveFlaggedFeaturesFilter/recheck_2026-12-07/`.

### RemoveFlaggedFeaturesFilter-D7

| Field | Value |
|---|---|
| **Deviation ID** | `RemoveFlaggedFeaturesFilter-D7` |
| **Filter UUID** | `6e8cc6ec-8b9b-402e-9deb-85bd1cdba743` |
| **Status** | active |

**Symptom:** SIMPLNX names extracted geometries `<prefix>-<zero-padded id>`. An extracted geometry contains no Feature Attribute Matrix, but other non-cell Attribute Matrices, such as Ensemble data, are still copied. DREAM.3D uses `Feature_<id>` and copies only cell data. The dimensions, origin, spacing and cell arrays of the extracted geometry are the same in both.

**Root cause:** algorithmic choice. SIMPLNX exposes a prefix and pads IDs to the width of the feature tuple count. It delegates extraction to CropImageGeometry with *Clear Feature Attribute Matrix* off, which copies every non-cell Attribute Matrix. The crop excludes every link to the Feature Attribute Matrix that holds the flagged-features array, also a link inside another child group of the geometry. DREAM3D-NX v7.4.2 and earlier releases copied the Feature Attribute Matrix into each extracted geometry; the DREAM3D-NX release after v7.4.2 does not (`RemoveFlaggedFeaturesFilter-D10`). With *Extract* or *Extract then Remove*, preflight returns `-67460` when another geometry uses the selected Feature Attribute Matrix as element data.

**Affected users:** Users whose scripts use legacy geometry names, users who expect only cell data when other non-feature Attribute Matrices are present, and users of DREAM3D-NX v7.4.2 or earlier who used Feature attributes inside the extracted geometries.

**Recommendation:** Trust SIMPLNX. Update geometry paths for the chosen prefix, the mandatory hyphen and the padded ID. Recompute the required Feature attributes on each extracted geometry.

**Evidence:** The Class 1 extraction tests assert names, crop bounds, cell values and the absence of the Feature Attribute Matrix. `Extraction excludes nested Feature AM aliases` checks a nested link and copied Ensemble values; `Extraction rejects Feature AM registered as vertex data` checks `-67460`. PR #1913 (`098d62054`) removes the Feature Attribute Matrix from extracted geometries. The tagged legacy source builds `Feature_` names. `vv_work:RemoveFlaggedFeaturesFilter/ReadMe.md` records the packaging difference for fixture B. The 2026-12-07 in-core and out-of-core recheck confirms this result. Both B and F now omit the extracted feature matrix and match stock on all eight common arrays. See `vv_work:RemoveFlaggedFeaturesFilter/recheck_2026-12-07/`.

---

## Part 2 — SIMPLNX defects and behavior changes

### RemoveFlaggedFeaturesFilter-D1

| Field | Value |
|---|---|
| **Deviation ID** | `RemoveFlaggedFeaturesFilter-D1` |
| **Filter UUID** | `6e8cc6ec-8b9b-402e-9deb-85bd1cdba743` |
| **Status** | retired 2026-08-13 |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | DREAM3D-NX v7.4.2 |

**Symptom:** Fill could run forever when a removed cell had one valid face neighbor or when all valid neighbors had different feature IDs.

**Root cause:** bug. The tally recorded a source only after a feature appeared twice. The first sighting now counts as one hit and can supply the cell. DREAM.3D counted the first sighting.

**Affected users:** Users who enable fill on thin geometries or isolated removed regions.

**Recommendation:** Trust SIMPLNX in DREAM3D-NX v7.4.2 or later. Earlier releases require fill to be disabled for these inputs.

**Evidence:** Release sources through v7.4.1 omit the initial hit; v7.4.2 sets it in `FeatureRemovalUtilities.cpp`. The Class 1 distinct-neighbor fixture checks the exact IDs and copy sources. PR #1700 fixed the defect.

### RemoveFlaggedFeaturesFilter-D2

| Field | Value |
|---|---|
| **Deviation ID** | `RemoveFlaggedFeaturesFilter-D2` |
| **Filter UUID** | `6e8cc6ec-8b9b-402e-9deb-85bd1cdba743` |
| **Status** | retired 2026-09-02 |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** Fill could run forever when input cells had FeatureId 0.

**Root cause:** bug. The neighbor search treated background cells as unresolved, but tuple copying only changed negative IDs. The search now skips all nonnegative IDs. Background remains a valid fill source.

**Affected users:** Users who enable fill on data with background cells.

**Recommendation:** Trust SIMPLNX with the fix. In DREAM3D-NX v7.4.2 or earlier, disable fill when background cells are present.

**Evidence:** Every release source through v7.4.2 uses `featureName > 0` to skip targets. The current Direct and Scanline sources use `>= 0`. The background Class 1 fixture and termination test cover this defect.

### RemoveFlaggedFeaturesFilter-D5

| Field | Value |
|---|---|
| **Deviation ID** | `RemoveFlaggedFeaturesFilter-D5` |
| **Filter UUID** | `6e8cc6ec-8b9b-402e-9deb-85bd1cdba743` |
| **Status** | retired 2026-09-02 |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was not affected by this result-handling defect. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** Extraction ignored delegated execution failures and threw an exception for delegated preflight failures.

**Root cause:** bug. After execute, SIMPLNX tested the earlier preflight result instead of the execution result. The filter now checks each result and returns errors `-53901` through `-53904` with the delegated message. DREAM.3D had no corresponding Result-based check.

**Affected users:** Users whose bounds computation or crop fails during extraction.

**Recommendation:** Trust SIMPLNX. Use the returned error message to correct the input.

**Evidence:** Every release source through v7.4.2 repeats `preflightResult.outputActions.invalid()` after execute and throws on preflight failure. The current Direct, Scanline and common crop sources return errors. These delegated failure paths have no direct fixture.

### RemoveFlaggedFeaturesFilter-D8

| Field | Value |
|---|---|
| **Deviation ID** | `RemoveFlaggedFeaturesFilter-D8` |
| **Filter UUID** | `6e8cc6ec-8b9b-402e-9deb-85bd1cdba743` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** Extraction left the internal `tempBounds` array in the source and copied it into extracted feature data.

**Root cause:** bug. The bounds sub-filter created an array in the Feature Attribute Matrix, and extraction left it there during cropping. The current algorithm copies bounds into a local buffer and removes the array before cropping. It also removes the array when bounds execution fails. DREAM.3D kept its bounds in a private array.

**Affected users:** Users who extract features and inspect, save or process the resulting feature arrays.

**Recommendation:** Trust SIMPLNX. Extracted feature data no longer contains the internal bounds array.

**Evidence:** All release versions through v7.4.2 read `TempBoundsPath` without removing it. PR #1736 adds the cleanup. `Class 1 Oracle - Extract crops the bounding box of each flagged feature` asserts that `tempBounds` is absent from source and output.

### RemoveFlaggedFeaturesFilter-D9

| Field | Value |
|---|---|
| **Deviation ID** | `RemoveFlaggedFeaturesFilter-D9` |
| **Filter UUID** | `6e8cc6ec-8b9b-402e-9deb-85bd1cdba743` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** Preflight reported the same NeighborList deletion through two warnings.

**Root cause:** bug. The filter emitted `-11505` and then invoked the shared helper, which emitted `-5558`. The current preflight uses only the helper for operations that remove features. DREAM.3D did not use this pair of warnings.

**Affected users:** Users who remove features from a Feature Attribute Matrix with NeighborLists.

**Recommendation:** Trust SIMPLNX. One warning identifies the NeighborLists that removal will delete; extraction alone keeps them.

**Evidence:** Every release filter source through v7.4.2 contains both the local warning and `NeighborListRemovalPreflightCode`. PR #1736 removes the local warning. `Preflight Warning - NeighborLists are removed (-5558)` checks one warning for both removal modes and none for extraction.

---

### RemoveFlaggedFeaturesFilter-D10

| Field | Value |
|---|---|
| **Deviation ID** | `RemoveFlaggedFeaturesFilter-D10` |
| **Filter UUID** | `6e8cc6ec-8b9b-402e-9deb-85bd1cdba743` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2 copied the Feature Attribute Matrix. DREAM.3D v6.5.171 did not copy it. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** With *Extract* or *Extract then Remove*, each extracted geometry in DREAM3D-NX v7.0.0 through v7.4.2 contained a copy of the selected Feature Attribute Matrix. The release after v7.4.2 leaves it out, so pipelines that read Feature attributes from an extracted geometry no longer find them.

**Root cause:** behavior change. Extraction runs CropImageGeometry with *Renumber Features* off. Through v7.4.2, the crop added the Feature Attribute Matrix to its ignore list only when it renumbered features, so it copied the matrix unchanged into each extracted geometry. Those copies described every feature of the source geometry, not the single feature in the crop. Extraction now excludes the selected Feature Attribute Matrix, and every link to it, from the copy. This matches DREAM.3D v6.5.171, which copied only cell data (`RemoveFlaggedFeaturesFilter-D7`).

**Affected users:** Pipelines saved in DREAM3D-NX v7.4.2 or earlier that use Feature attributes inside an extracted geometry.

**Recommendation:** Trust SIMPLNX. Recompute the Feature attributes that the pipeline needs on each extracted geometry, for example with Compute Feature Sizes or Compute Feature Centroids.

**Evidence:** `CropImageGeometryFilter.cpp` on `upstream/release/v7.0.0` through `upstream/release/v7.4.2` calls `ignorePaths.push_back(cellFeatureAmPath)` only inside `if(shouldRenumberFeatures)`, and `Algorithms/RemoveFlaggedFeatures.cpp` sets `k_RenumberFeatures_Key` to `false`. PR #1913 (`098d62054`) excludes the Feature Attribute Matrix from extraction. The extraction tests listed under `RemoveFlaggedFeaturesFilter-D7` assert that it is absent. The 2026-12-07 in-core and out-of-core recheck confirms this result. Both B and F now omit the extracted feature matrix and match stock on all eight common arrays. See `vv_work:RemoveFlaggedFeaturesFilter/recheck_2026-12-07/`.

---
