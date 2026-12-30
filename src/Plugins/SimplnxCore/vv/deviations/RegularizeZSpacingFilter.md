# Deviations from DREAM.3D v6.5.171: RegularizeZSpacingFilter

Part 1 records differences confirmed by source comparison with `RegularizeZSpacing` in the Sampling plugin. D4 and D5 are newer than the 2026-10-22 legacy comparison package. Entries use stable IDs from one sequence. The Filter UUID is the permanent cross-reference anchor.

---

## Part 1 — Differences from DREAM.3D v6.5.171

### RegularizeZSpacingFilter-D1

| Field | Value |
|---|---|
| **Deviation ID** | `RegularizeZSpacingFilter-D1` |
| **Filter UUID** | `d6599986-1932-4bfc-993d-71eafefe6db0` |
| **Status** | active |

**Symptom:** A converted pipeline selects the geometry's assigned cell AttributeMatrix, even if its legacy parameter names another AttributeMatrix.

**Root cause:** Algorithmic choice. DREAM.3D v6.5.171 selects cell data through the full `CellAttributeMatrixPath`. SIMPLNX selects an Image Geometry and reads its assigned cell AttributeMatrix. `FromSIMPLJson()` keeps only the DataContainer name from the legacy path. With one matching cell AttributeMatrix, this preserves the selection. With multiple cell AttributeMatrices, it can select different data. A stale AttributeMatrix name that DREAM.3D rejects does not survive conversion. SIMPLNX returns `-5560` when the geometry has no assigned cell AttributeMatrix and `-5561` for a non-DataArray cell member.

**Affected users:** Users who convert pipelines with multiple cell AttributeMatrices or a stale AttributeMatrix name.

**Recommendation:** Trust SIMPLNX after checking the converted selection. Assign the intended cell AttributeMatrix to the selected Image Geometry before execution.

**Evidence:** `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/RegularizeZSpacingFilter.cpp` uses `DataArraySelectionToGeometrySelectionFilterParameterConverter`, whose implementation in `src/simplnx/Parameters/GeometrySelectionParameter.cpp` retains only the DataContainer name. DREAM.3D v6.5.171 `Source/Plugins/Sampling/SamplingFilters/RegularizeZSpacing.cpp` validates and uses the full AttributeMatrix path. `SIMPL Backwards Compatibility` in `src/Plugins/SimplnxCore/test/RegularizeZSpacingTest.cpp` checks the converted geometry path. On 2026-10-22, `D1_matrix_selection` produced two cell-array shape differences against DREAM3D-NX for both DREAM.3D v6.5.171 and a local proof version, with matching geometry properties and no proof patch needed for this selection difference (`vv_work:RegularizeZSpacingFilter/comparison/LegacyComparison.md`, `vv_work:RegularizeZSpacingFilter/notes/proof_commits.md`). On 2026-12-07 DREAM3D-NX ran all three archived native pipelines in-core and out-of-core. None reproduced its archived output. All three stopped at validation with -203 and -204 because Clear Feature Attribute Matrix defaults on (D4). With Clear off, all three reproduced the archived datasets. Only the output geometry unit changed, from Micrometer (6) to Meter (10), the imported input unit (D6). See `vv_work:RegularizeZSpacingFilter/recheck_2026-12-07/`.

---

### RegularizeZSpacingFilter-D2

| Field | Value |
|---|---|
| **Deviation ID** | `RegularizeZSpacingFilter-D2` |
| **Filter UUID** | `d6599986-1932-4bfc-993d-71eafefe6db0` |
| **Status** | active |

**Symptom:** SIMPLNX rejects incomplete or nonnumeric boundary files, decreasing boundaries and a non-positive final boundary that DREAM.3D v6.5.171 does not explicitly reject.

**Root cause:** Algorithmic choice. SIMPLNX checks every requested extraction and returns `-5557` if it fails. Preflight requires nondecreasing boundaries (`-5558`) and a positive final boundary (`-5559`). DREAM.3D v6.5.171 reads values without checking extraction success, order or the final boundary. Both implementations reject non-positive requested spacing and an input file that cannot be opened.

**Affected users:** Users whose Z-position files are incomplete, contain nonnumeric tokens among the required values, decrease between boundaries, or end at zero or a negative value.

**Recommendation:** Trust SIMPLNX. Supply at least `ZPoints + 1` parseable boundary values in nondecreasing order, with a positive final boundary.

**Evidence:** Compare `ReadZBoundsFile()` in `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/Algorithms/RegularizeZSpacing.cpp` and `preflightImpl()` in `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/RegularizeZSpacingFilter.cpp` with `dataCheck()` and `execute()` in DREAM.3D v6.5.171 `Source/Plugins/Sampling/SamplingFilters/RegularizeZSpacing.cpp`. The `Invalid Parameters` test checks short files, decreasing boundaries and zero extent with their exact error codes. The 2026-10-22 package excludes D2 invalid-input cases and records an exact match across all three implementations for valid input in `neutral_in_place`, with no proof patch needed (`vv_work:RegularizeZSpacingFilter/ReadMe.md`, `vv_work:RegularizeZSpacingFilter/comparison/LegacyComparison.md`, `vv_work:RegularizeZSpacingFilter/notes/proof_commits.md`). On 2026-12-07 DREAM3D-NX ran all three archived native pipelines in-core and out-of-core. None reproduced its archived output. All three stopped at validation with -203 and -204 because Clear Feature Attribute Matrix defaults on (D4). With Clear off, all three reproduced the archived datasets. Only the output geometry unit changed, from Micrometer (6) to Meter (10), the imported input unit (D6). See `vv_work:RegularizeZSpacingFilter/recheck_2026-12-07/`.

---

### RegularizeZSpacingFilter-D3

| Field | Value |
|---|---|
| **Deviation ID** | `RegularizeZSpacingFilter-D3` |
| **Filter UUID** | `d6599986-1932-4bfc-993d-71eafefe6db0` |
| **Status** | active |

**Symptom:** SIMPLNX can keep the input geometry and write the resampled data to a separate geometry.

**Root cause:** Algorithmic choice. `Perform In Place` defaults to true. When false, SIMPLNX creates the requested output geometry and retains the input. DREAM.3D v6.5.171 replaces the selected cell AttributeMatrix and changes the input geometry dimensions and spacing. SIMPLNX preserves the same strict `>` plane-selection rule and output Z-dimension calculation in both modes.

**Affected users:** Users who disable `Perform In Place` and expect the input geometry to contain the resampled data.

**Recommendation:** Trust SIMPLNX. Select the created geometry in downstream filters, or keep `Perform In Place` enabled for the legacy output arrangement.

**Evidence:** `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/RegularizeZSpacingFilter.cpp` creates output geometry and applies deferred replacement actions only in in-place mode. `Valid Execution (New Geometry)` and `Valid Execution (In Place)` in `src/Plugins/SimplnxCore/test/RegularizeZSpacingTest.cpp` check the two output arrangements. DREAM.3D v6.5.171 `Source/Plugins/Sampling/SamplingFilters/RegularizeZSpacing.cpp::execute()` replaces the selected AttributeMatrix. On 2026-10-22, `D3_separate_output` gave identical resampled values and result geometry properties in all three implementations, with four records for the retained input present only in DREAM3D-NX and no proof patch needed for this output option (`vv_work:RegularizeZSpacingFilter/comparison/LegacyComparison.md`, `vv_work:RegularizeZSpacingFilter/notes/proof_commits.md`). On 2026-12-07 DREAM3D-NX ran all three archived native pipelines in-core and out-of-core. None reproduced its archived output. All three stopped at validation with -203 and -204 because Clear Feature Attribute Matrix defaults on (D4). With Clear off, all three reproduced the archived datasets. Only the output geometry unit changed, from Micrometer (6) to Meter (10), the imported input unit (D6). See `vv_work:RegularizeZSpacingFilter/recheck_2026-12-07/`.

---

### RegularizeZSpacingFilter-D4

| Field | Value |
|---|---|
| **Deviation ID** | `RegularizeZSpacingFilter-D4` |
| **Filter UUID** | `d6599986-1932-4bfc-993d-71eafefe6db0` |
| **Status** | active |

**Symptom:** In a native DREAM3D-NX pipeline, the selected Feature AttributeMatrix is cleared by default. The output geometry keeps the matrix, but with no arrays. DREAM.3D v6.5.171 leaves the Feature AttributeMatrix unchanged. With *Renumber Features* off (the default), the matrix keeps its source tuple shape and the cell data output is the same in both. With Renumber on, the Feature Ids are renumbered to 1 through N, and the matrix is resized to N+1 tuples (tuple 0 plus the remaining features).

**Root cause:** Algorithmic choice. SIMPLNX adds *Clear Feature Attribute Matrix*, default on. Resampling along Z can remove features and change their cell counts, so every Feature value computed before the filter is stale. DREAM.3D v6.5.171 kept those stale values. Crop Geometry (Image) and Resample Data (Image Geometry) use the same treatment. With Clear on, the optional *Renumber Features* compacts the Feature Ids and resizes the empty matrix; DREAM.3D v6.5.171 has no such option. With Clear on, preflight returns `-67431` when the selected matrix is not a direct child of the geometry, `-67432` when it is the Cell AttributeMatrix, and `-67460` when another geometry uses it as element data. With Renumber also on, preflight returns `-67433` when the Cell Feature Ids are not in the Cell AttributeMatrix and `-67434` when their tuple count differs from the cell count; execute returns `-5355` for a negative source Feature Id and `-5351` for an Id that is not less than the Feature tuple count. Preflight warning `-4041` lists the other AttributeMatrices that are copied unchanged.

**Affected users:** Users of native DREAM3D-NX pipelines that use Feature data after this filter. Older native pipelines load with Clear on and need valid Feature AttributeMatrix and Cell Feature Ids selections, also with Renumber off; without them, preflight fails at this filter. This error is intended. An older pipeline that does not clear the Feature Attribute Matrix keeps Feature values that no longer describe the geometry, and the error makes the user choose. After the selections are set, a later filter that reads a cleared Feature array fails preflight until that array is recomputed. Converted DREAM.3D 6.x pipelines are not affected: `FromSIMPLJson()` sets Clear off, so they copy the Feature AttributeMatrix unchanged and keep the DREAM.3D v6.5.171 behavior for Feature data.

**Recommendation:** Trust SIMPLNX. Select the Feature AttributeMatrix and Cell Feature Ids, then recompute the Feature data that later filters need. If the input has no Feature data, or to keep the DREAM.3D v6.5.171 behavior, turn *Clear Feature Attribute Matrix* off; the copied values then still describe the original geometry.

**Evidence:** Michael Jackson chose this default in 2026-10 and confirmed on 2026-12-08 that the error for older native pipelines is intended. PR #1913 (`098d62054`) adds the option. Fifteen Feature AttributeMatrix tests in `src/Plugins/SimplnxCore/test/RegularizeZSpacingTest.cpp` check both settings, renumbering, the errors and the warning; `SIMPL Backwards Compatibility` checks that conversion sets Clear off. On 2026-12-07 DREAM3D-NX ran all three archived native pipelines in-core and out-of-core. None reproduced its archived output. All three stopped at validation with -203 and -204 because Clear Feature Attribute Matrix defaults on (D4). With Clear off, all three reproduced the archived datasets. Only the output geometry unit changed, from Micrometer (6) to Meter (10), the imported input unit (D6). The original logs identify the missing Feature Attribute Matrix (-203) and Cell Feature Ids (-204) in all six runs. See `vv_work:RegularizeZSpacingFilter/recheck_2026-12-07/original/`.

---

### RegularizeZSpacingFilter-D5

| Field | Value |
|---|---|
| **Deviation ID** | `RegularizeZSpacingFilter-D5` |
| **Filter UUID** | `d6599986-1932-4bfc-993d-71eafefe6db0` |
| **Status** | active |

**Symptom:** SIMPLNX accepts only a boundary file with a `.txt`, `.dat` or `.csv` extension. Another extension returns `-3003` in preflight, and a file without an extension returns `-3002`. DREAM.3D v6.5.171 and DREAM3D-NX v7.4.2 read a boundary file with any name.

**Root cause:** Algorithmic choice. DREAM3D-NX offers every filter whose input file parameter accepts all extensions for each file that a user drops into the application. The boundary-file parameter now lists only the file types that the Z-positions reader accepts, so this filter is no longer offered for unrelated files.

**Affected users:** Users of converted DREAM.3D pipelines or DREAM3D-NX v7.4.2 pipelines whose boundary file has another extension or no extension.

**Recommendation:** Trust SIMPLNX. Rename the boundary file to a `.txt`, `.dat` or `.csv` extension and update the path in the pipeline.

**Evidence:** PR #1897 (`a7dffc440`) restricts the extensions. `upstream/release/v7.4.2` sets `acceptAllExtensions` for this parameter. `Supported Extensions`, `Unsupported Extension` and `Missing Extension` in `src/Plugins/SimplnxCore/test/RegularizeZSpacingTest.cpp` check `.dat` and `.csv` input, `-3003` for a `.zpos` file and `-3002` for a file without an extension.

---

## Part 2 — SIMPLNX defects and behavior changes

### RegularizeZSpacingFilter-D6

| Field | Value |
|---|---|
| **Deviation ID** | `RegularizeZSpacingFilter-D6` |
| **Filter UUID** | `d6599986-1932-4bfc-993d-71eafefe6db0` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.4.2. The filter was absent from the earlier releases. DREAM.3D v6.5.171 updates the existing geometry in place. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** The output image geometry in v7.4.2 always reports Micrometer, even when its input uses a different length unit.

**Root cause:** Bug. The filter creates an image geometry in both output modes. It omitted the unit argument, so the creation action applied its default of Micrometer.

**Affected users:** Users who interpret output spacing or coordinates from the geometry unit when the input uses another unit.

**Recommendation:** Use the input geometry unit to interpret existing v7.4.2 results. The correction preserves that unit without scaling the data or coordinates.

**Evidence:** The filter is absent from the release trees for v7.0.0 through v7.0.3, v7.2.0 through v7.2.2, v7.4.0 and v7.4.1. In `upstream/release/v7.4.2`, the filter calls `CreateImageGeometryAction` without units and the action sets its default Micrometer. PR #2009 (`6decabb8e`) passes `srcImageGeom.getUnits()`. The new-geometry execution test checks a Millimeter input. The archived legacy inputs have no unit and import with the geometry default of Meter. All three Clear-off results changed only the output Units attribute from 6 to 10 (`vv_work:RegularizeZSpacingFilter/recheck_2026-12-07/clear_off/`).
