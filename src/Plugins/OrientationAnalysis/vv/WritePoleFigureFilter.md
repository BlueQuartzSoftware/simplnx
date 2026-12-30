# V&V Report: WritePoleFigureFilter

|        |              |
|--------|--------------|
| Plugin | OrientationAnalysis |
| SIMPLNX UUID | `00cbb97e-a5c2-43e6-9a35-17a0f9ce26ed` |
| SIMPLNX Human Name | Generate and Write Pole Figure Images |
| DREAM.3D v6.5.171 equivalent | `WritePoleFigure` (SIMPL UUID `a10bb78e-fcff-553d-97d6-830a43c85385`) |
| Verified commit | *<filled at SBIR deliverable assembly>* |
| Status | READY FOR REVIEW |
| Sign-off | Michael Jackson, 2026-06-30; second engineer: Jared Duffey, 2026-07-09 |

## At a glance

| Aspect | Current state |
|--------|---------------|
| Algorithm Relationship | Rewrite of `WritePoleFigure` in DREAM.3D v6.5.171. SIMPLNX uses the EbsdLib compositor and adds image geometry and count-array outputs. |
| Oracle (confirmed) | Class 4 output-change invariants are encoded in three tests in `test/WritePoleFigureTest.cpp`. All pass in CI. |
| Code paths enumerated | 28 of 65 exercised. Other layouts, additional crystal classes, some invalid inputs and failure returns lack direct coverage in the cited CI tests. |
| Tests today | Ten test cases: eight default test cases and two hidden HDF5 fixtures. The eight default test cases run in CI. |
| Exemplar archive | `Pole_Figure_Exemplars_v6.tar.gz` supplies orientation, phase, mask and ensemble inputs. Tests derive expectations without a stored image baseline. |
| Legacy comparison | On 2026-12-07 DREAM3D-NX ran the cubic and hexagonal pipelines again in-core and out-of-core. Both output folders are unchanged. All four Color and Discrete PNGs match the archived DREAM3D-NX images pixel for pixel. The visual comparison with the DREAM.3D v6.5.171 PDFs still applies (D1 through D5). |
| Bug flags | None. |
| V&V phase | The legacy recheck is complete. A second engineer must review the changes since sign-off. |

## Summary

`WritePoleFigureFilter` generates pole figures from Euler angles, phase IDs and crystal structures, with an optional mask. Class 4 tests check the effect of masking, the hexagonal basis convention and discrete marker size. All pass in CI. Other tests check the tuple shape of later-phase count arrays, the preflight composite dimensions, the supported sampling ranges, the Material Name array kind and the units of both output geometries.

## Algorithm Relationship

*Classification:* Rewrite

*Evidence:* `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/OrientationAnalysisLegacyUUIDMapping.hpp` maps the legacy UUID to this filter; the PDF renderer is replaced by an EbsdLib compositor with PNG, RGB image geometry and optional count-array outputs.

## Oracle

*Class:* 4 (Invariant); Class 5 visual comparison artifacts and a Class 1 analytical fixture are described in provenance.

*Applied:* Paired runs must change more than 1% of RGB components when the mask, hexagonal basis, rendering mode or marker radius changes; the basis test also checks intensity differences. Count arrays for every populated phase must have the tuple shape of their Cell Attribute Matrix. Preflight must report the composite dimensions that execution renders.

*Encoded:* `src/Plugins/OrientationAnalysis/test/WritePoleFigureTest.cpp` — `Mask filter changes the rendered pole figure`, `HexConvention choice reaches algorithm`, and `Discrete mode and marker radius reach algorithm`: three paired-output fixtures. All pass in CI. `two populated phases preserve count array tuple shape` encodes the tuple-shape invariant. `composite dimensions use the measured X width` requires the hand-derived dimensions `{580, 176, 1}` at Image Size 128, Horizontal, in preflight and execution.

*Second-engineer review:* Michael Jackson, 2026-07-16, as recorded for the oracle review.

## Bugs found and fixed

All defects in this table are fixed. DREAM3D-NX v7.4.2 contains the fixes for `WritePoleFigureFilter-D6` through `WritePoleFigureFilter-D9`. The fixes for `WritePoleFigureFilter-D11` through `WritePoleFigureFilter-D13` will be in the DREAM3D-NX release after v7.4.2.

| Deviation | Defect | Affected released versions | Resolution |
|-----------|--------|----------------------------|------------|
| `WritePoleFigureFilter-D6` | Preflight accepted non-positive image sizes; the new marker-radius setting also lacked a lower bound during development. | DREAM3D-NX v7.0.0 through v7.4.1 lacked the image-size check. DREAM.3D v6.5.171 was affected by that omission. No release contained the marker-radius omission. | Reject image sizes below 1 with `-680002` and discrete marker radii below 1 with `-680003`. The release after v7.4.2 narrows Image Size to 128 to 8000 (`WritePoleFigureFilter-D10`) and checks both values as parameter bounds: `-86201` below the range and `-86202` above it. |
| `WritePoleFigureFilter-D7` | SIMPL conversion reused an input container name for the new output geometry and could fail preflight. | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. | Keep the default `PoleFigure` output geometry path. |
| `WritePoleFigureFilter-D8` | PNG output had a TIFF example extension and TIFF error text during development. | No released version. DREAM.3D v6.5.171 was not affected. | The example extension and writer error text identify PNG. |
| `WritePoleFigureFilter-D9` | A temporary default selected Discrete instead of Color Intensity. | No released version. DREAM.3D v6.5.171 was not affected. | Default to Color Intensity. |
| `WritePoleFigureFilter-D11` | Count arrays for phases above 1 had tuple shape `{N, N, 1}`, but their Cell Attribute Matrix had `{1, N, N}`. | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was not affected. | Later phases take the tuple shape from the Cell Attribute Matrix for all three arrays. |
| `WritePoleFigureFilter-D12` | Preflight gave composite Image Geometry dimensions that differ from the executed page. | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was not affected. | Preflight takes the page size from the EbsdLib compositor layout that renders the page. |
| `WritePoleFigureFilter-D13` | The composite and intensity geometries labeled pixel coordinates as micrometers. | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 wrote PDFs. | Both geometries now use Unspecified length units. |

## Code path coverage

28 of 65 paths exercised. The algorithm has no separate out-of-core branch. Coverage includes the hidden HDF5 cases in the out-of-core build.

Source: `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/Algorithms/WritePoleFigure.cpp` (534 lines) and `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/WritePoleFigureFilter.cpp` (348 lines).

Test names omit the common `OrientationAnalysis::WritePoleFigureFilter: ` prefix. The algorithm has no cancellation check.

| # | Phase | Path | Test case |
|---|-------|------|-----------|
| 1 | Render | Color Intensity mode | `Mask filter changes the rendered pole figure` |
| 2 | Render | Discrete mode; marker radii 1 and 10 pixels | `Discrete mode and marker radius reach algorithm` |
| 3 | Basis | X parallel to a | `HexConvention choice reaches algorithm` |
| 4 | Basis | X parallel to a* | `HexConvention choice reaches algorithm` |
| 5 | Layout | Horizontal composite | `Mask filter changes the rendered pole figure` |
| 6 | Layout | Vertical composite | *Not directly tested. No fixture selects Vertical.* |
| 7 | Layout | Square composite | *Not directly tested. No fixture selects Square.* |
| 8 | Selection | Mask disabled | `Mask filter changes the rendered pole figure` |
| 9 | Selection | Mask enabled | `Mask filter changes the rendered pole figure` |
| 10 | Selection | Count and extract phase-one Euler angles | `Mask filter changes the rendered pole figure` |
| 11 | Selection | No selected Euler angles in a phase; skip | *Not directly tested. No default fixture masks all orientations or has an empty phase.* |
| 12 | Selection | No phase after background; empty outer loop | *Not directly tested. No fixture supplies only the background ensemble.* |
| 13 | Selection | Extraction crosses the 65,536-tuple boundary | `real HDF5 65536-block discrete-count oracle` checks orientations on both sides of the block boundary |
| 14 | Intensity | Count-array output disabled | `Mask filter changes the rendered pole figure` |
| 15 | Intensity | Color count arrays with MRD normalization | `HexConvention choice reaches algorithm` |
| 16 | Intensity | Color count arrays without MRD normalization | *Not directly tested. No Color fixture disables normalization.* |
| 17 | Intensity | Discrete counts and southern-hemisphere reflection | `real HDF5 65536-block discrete-count oracle` checks literal bin counts and the three family sums |
| 18 | Dispatch | Hexagonal_High intensity and RGB output | `HexConvention choice reaches algorithm` |
| 19 | Dispatch | Cubic_High intensity | `real HDF5 65536-block discrete-count oracle` checks the cubic intensity histogram |
| 20 | Dispatch | Cubic_Low intensity and composite dispatch | *Not directly tested. No current fixture selects this crystal class.* |
| 21 | Dispatch | Hexagonal_Low intensity and composite dispatch | *Not directly tested. No current fixture selects this crystal class.* |
| 22 | Dispatch | Trigonal_High intensity and composite dispatch | *Not directly tested. No current fixture selects this crystal class.* |
| 23 | Dispatch | Trigonal_Low intensity and composite dispatch | *Not directly tested. No current fixture selects this crystal class.* |
| 24 | Dispatch | Tetragonal_High intensity and composite dispatch | *Not directly tested. No current fixture selects this crystal class.* |
| 25 | Dispatch | Tetragonal_Low intensity and composite dispatch | *Not directly tested. No current fixture selects this crystal class.* |
| 26 | Dispatch | OrthoRhombic intensity and composite dispatch | *Not directly tested. No current fixture selects this crystal class.* |
| 27 | Dispatch | Monoclinic intensity and composite dispatch | *Not directly tested. No current fixture selects this crystal class.* |
| 28 | Dispatch | Triclinic intensity and composite dispatch | *Not directly tested. No current fixture selects this crystal class.* |
| 29 | Dispatch | Unknown crystal structure; warn and omit intensity | *Not directly tested. Requires a selected phase with an unsupported crystal-structure value.* |
| 30 | Intensity | Create arrays for phase numbers above 1 with the Cell Attribute Matrix tuple shape | `two populated phases preserve count array tuple shape` |
| 31 | Intensity | Resize and populate phase metadata | *Not directly tested. Tests do not assert metadata values.* |
| 32 | Output | Save RGB image geometry; resize and pack RGBA to RGB | `Discrete mode and marker radius reach algorithm` |
| 33 | Output | Discard temporary image geometry | `two populated phases preserve count array tuple shape` |
| 34 | Output | Disk output disabled | `Mask filter changes the rendered pole figure` |
| 35 | Output | Disk output enabled; existing or newly created directory | *Not directly tested. Default fixtures disable disk output.* |
| 36 | Output | Both composite outputs disabled | `two populated phases preserve count array tuple shape` |
| 37 | Output | Compositor returns no image; skip | *Not directly tested. Requires a compositor failure fixture.* |
| 38 | Validation | Image Size outside 128 to 8000, both limits included; parameter bound error -86201 below, -86202 above | `supported sampling dimensions` |
| 39 | Validation | Discrete marker radius below 1; parameter bound error -86201 | `supported sampling dimensions` (radius 0 fails and 1 passes in Discrete mode) |
| 40 | Validation | Material Name selection is a numeric DataArray; parameter error -211 | `Rejects a DataArray for Material Name` |
| 41 | Validation | Mask instantiation fails; error -53900 | *Not directly tested. Requires a direct algorithm call that bypasses parameter validation.* |
| 42 | Validation | Invalid hexagonal convention; error -680010 | *Not directly tested. Requires a value outside the two parameter choices.* |
| 43 | Failure | Initial image AttributeMatrix resize fails | *Not directly tested. Requires an injected resize failure.* |
| 44 | Failure | Phase read fails during the count scan | *Not directly tested. Requires an injected store read failure.* |
| 45 | Failure | Phase read fails during the extraction scan | *Not directly tested. Requires an injected store read failure.* |
| 46 | Failure | Euler read fails during the extraction scan | *Not directly tested. Requires an injected store read failure.* |
| 47 | Failure | Creation of later-phase intensity array 1 fails | *Not directly tested. Requires a second material phase and an injected creation failure.* |
| 48 | Failure | Creation of later-phase intensity array 2 fails | *Not directly tested. Requires a second material phase and an injected creation failure.* |
| 49 | Failure | Creation of later-phase intensity array 3 fails | *Not directly tested. Requires a second material phase and an injected creation failure.* |
| 50 | Failure | Transfer of intensity array 1 fails | *Not directly tested. Requires an injected store write failure.* |
| 51 | Failure | Transfer of intensity array 2 fails | *Not directly tested. Requires an injected store write failure.* |
| 52 | Failure | Transfer of intensity array 3 fails | *Not directly tested. Requires an injected store write failure.* |
| 53 | Failure | Metadata resize fails | *Not directly tested. Requires an injected StringArray resize failure.* |
| 54 | Failure | Composite AttributeMatrix resize fails | *Not directly tested. Requires an injected allocation or creation failure.* |
| 55 | Failure | RGB array creation fails | *Not directly tested. Requires an injected allocation or creation failure.* |
| 56 | Failure | RGB transfer fails | *Not directly tested. Requires an injected store write failure.* |
| 57 | Failure | Output directory creation fails; error -67020 | *Not directly tested. Requires a filesystem failure fixture.* |
| 58 | Failure | PNG writing fails; error -53900 | *Not directly tested. Requires a filesystem or writer failure fixture.* |
| 59 | Conversion | SIMPL JSON conversion; preserve default output geometry | `SIMPL Backwards Compatibility` |
| 60 | Validation | Color Intensity with Lambert Image Size outside 16 to 1024; parameter bound error -86201 below, -86202 above | `supported sampling dimensions` |
| 61 | Validation | Color Intensity with Number of Colors outside 4 to 256; parameter bound error -86201 below, -86202 above | `supported sampling dimensions` |
| 62 | Validation | Mode-dependent checks: Discrete skips the Lambert Image Size and Number of Colors checks, and Color Intensity skips the marker-radius check | `supported sampling dimensions` |
| 63 | Preflight | Size the composite image geometry from the EbsdLib compositor layout | `composite dimensions use the measured X width` |
| 64 | Dispatch | Cubic_High RGB output | *Not directly tested. The cubic count fixture disables composite output.* |
| 65 | Geometry | Set composite and intensity geometry units to Unspecified | `HexConvention choice reaches algorithm` checks both geometry units |

## Test inventory

All ten `TEST_CASE` definitions are in `src/Plugins/OrientationAnalysis/test/WritePoleFigureTest.cpp`. On 2026-12-07 the eight ordinary cases passed in both builds. Both hidden cases passed through `OrientationAnalysisOocStoreContracts` in the out-of-core build.

| Test case | Status | Notes |
|-----------|--------|-------|
| `OrientationAnalysis::WritePoleFigureFilter: Mask filter changes the rendered pole figure` | kept | Compares masked and unmasked RGB arrays. Requires equal nonzero sizes and more than 1% differing components. |
| `OrientationAnalysis::WritePoleFigureFilter: HexConvention choice reaches algorithm` | kept | Checks Unspecified units on both geometries and more than 1% differing basal-intensity pixels and RGB components between the two basis choices. |
| `OrientationAnalysis::WritePoleFigureFilter: Discrete mode and marker radius reach algorithm` | new-for-V&V | Compares Color with Discrete, and discrete radii of 1 and 10 pixels. Requires more than 1% differing RGB components in each comparison. |
| `OrientationAnalysis::WritePoleFigureFilter: real HDF5 65536-block discrete-count oracle` | new-for-V&V | Hidden fixture. Constructs two selected cubic orientations across the 65,536-tuple boundary and masks a third. Asserts count sums [12, 24, 16] and the full 128×128 <001> histogram. The expected indices were derived again by hand when the minimum Image Size became 128. |
| `OrientationAnalysis::WritePoleFigureFilter: two populated phases preserve count array tuple shape` | kept | Added by #1919. Synthetic fixture with one identity orientation in each of two Cubic_High phases, Discrete counts, Image Size 128 and in-memory stores. Requires all six count arrays to have tuple shape `{1, 128, 128}`, 16,384 tuples and component shape `{1}`. Fails before the D11 correction. |
| `OrientationAnalysis::WritePoleFigureFilter: real HDF5 two populated phases preserve count array tuple shape` | kept | Added by #1919. Hidden fixture. Same checks as the in-memory case. Requires `HDF5-OOC` stores for all three numeric inputs and all six count arrays. |
| `OrientationAnalysis::WritePoleFigureFilter: composite dimensions use the measured X width` | kept | Added by #1973. Requires `{580, 176, 1}` at Image Size 128, Horizontal, in preflight and execution (D12). The expected width comes from the embedded Lato Bold font table. |
| `OrientationAnalysis::WritePoleFigureFilter: supported sampling dimensions` | kept | Added by #1973. Checks each limit of Image Size, Lambert Image Size and Number of Colors, and one value past each limit. Checks that a value below a range fails with `-86201` and a value above it with `-86202`, that Discrete ignores the Lambert and color limits, that one preflight reports all three errors, and that Color Intensity executes at 128/16/4 (D10). Also checks that Discrete Marker Radius 0 fails and 1 passes, and that Color Intensity ignores radius 0 (D6). |
| `OrientationAnalysis::WritePoleFigureFilter: Rejects a DataArray for Material Name` | kept | Added by #2006. Selects a scalar numeric array for Material Name. Requires error `-211` for `material_name_array_path`. |
| `OrientationAnalysis::WritePoleFigureFilter: SIMPL Backwards Compatibility` | kept | Loads the 6_4 and 6_5 fixtures. Checks the converted rendering settings, input paths, disk output settings and default PoleFigure geometry path (D7). |

## Exemplar archive

- **Archive:** `Pole_Figure_Exemplars_v6.tar.gz`
- **SHA512:** `23ad8853c38c66f498c7a9c43d6152419506b2bcb6c7e4854728dd3ad81efd309541981bf703ad9b0a1e9b506a0098da918599d5209cb06353281d9cecf39223`
- **Provenance:** `src/Plugins/OrientationAnalysis/vv/provenance/WritePoleFigureFilter.md`

## Deviations from DREAM.3D v6.5.171

See `vv/deviations/WritePoleFigureFilter.md` for the root cause, affected users and recommendation. This table lists Part 1 only.

| Deviation | Observed difference |
|-----------|---------------------|
| `WritePoleFigureFilter-D1` | Sample-axis labels change from X/Y to A1/A2. |
| `WritePoleFigureFilter-D2` | Font shapes and text spacing differ. |
| `WritePoleFigureFilter-D3` | Hexagonal and trigonal family-label conventions differ. |
| `WritePoleFigureFilter-D4` | Discrete plots use filled-circle markers with a configurable radius. |
| `WritePoleFigureFilter-D5` | Disk output changes from PDF to PNG; SIMPLNX also offers image geometry and count arrays. |
| `WritePoleFigureFilter-D10` | Preflight rejects sampling values outside the supported ranges, which DREAM.3D v6.5.171 accepted. |
