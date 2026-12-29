# Deviations from DREAM.3D v6.5.171: WritePoleFigureFilter

Part 1 lists rendering, output and input-range differences (D1–D5 and D10). Part 2 lists fixed SIMPLNX defects (D6–D9, D11 through D13). Both parts use the stable `WritePoleFigureFilter-D<N>` sequence.

## Part 1 — Differences from DREAM.3D v6.5.171

### WritePoleFigureFilter-D1

| Field | Value |
|---|---|
| **Deviation ID** | `WritePoleFigureFilter-D1` |
| **Filter UUID** | `00cbb97e-a5c2-43e6-9a35-17a0f9ce26ed` |
| **Status** | active |

**Symptom:** Sample-axis labels are X/Y in DREAM.3D v6.5.171 and A1/A2 in SIMPLNX.

**Root cause:** Algorithmic choice. `WritePoleFigure.cpp` supplies A1, A2 and A3 to the EbsdLib compositor. The labels identify the sample axes.

**Affected users:** Users who compare axis annotations between applications.

**Recommendation:** Trust SIMPLNX. The annotation change does not change the selected sample directions.

**Evidence:** The DREAM.3D v6.5.171 source writes X and Y with libharu. Current `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/Algorithms/WritePoleFigure.cpp` sets `config.axisNames`. The visual comparison is recorded in `vv_work:WritePoleFigureFilter/README.md`. On 2026-12-07 both storage modes reproduced the archived cubic and hexagonal Color and Discrete PNGs pixel for pixel (`vv_work:WritePoleFigureFilter/recheck_2026-12-07/`).

---

### WritePoleFigureFilter-D2

| Field | Value |
|---|---|
| **Deviation ID** | `WritePoleFigureFilter-D2` |
| **Filter UUID** | `00cbb97e-a5c2-43e6-9a35-17a0f9ce26ed` |
| **Status** | active |

**Symptom:** Title, label and legend fonts have different shapes and spacing.

**Root cause:** Library. DREAM.3D v6.5.171 uses libharu Helvetica. SIMPLNX renders through the EbsdLib raster compositor, with canvas-based text metrics.

**Affected users:** Users who compare image typography or require a matching publication layout.

**Recommendation:** Either rendering is acceptable for typography. Font differences do not define a numerical tolerance for pole positions or intensities.

**Evidence:** The tagged legacy source selects Helvetica. Current `WritePoleFigureFilter.cpp::GetXCharWidth` uses Lato Bold and canvas_ity. The render comparison is recorded in `vv_work:WritePoleFigureFilter/README.md`. On 2026-12-07 both storage modes reproduced the archived cubic and hexagonal Color and Discrete PNGs pixel for pixel (`vv_work:WritePoleFigureFilter/recheck_2026-12-07/`).

---

### WritePoleFigureFilter-D3

| Field | Value |
|---|---|
| **Deviation ID** | `WritePoleFigureFilter-D3` |
| **Filter UUID** | `00cbb97e-a5c2-43e6-9a35-17a0f9ce26ed` |
| **Status** | active |

**Symptom:** The displayed family labels for hexagonal and trigonal phases use a different convention.

**Root cause:** Algorithmic choice. The EbsdLib renderer selects the family-label strings. The hexagonal basis parameter also controls pole positions and must be held constant when comparing figures.

**Affected users:** Users who read hexagonal or trigonal family labels or compare plots made with different basis conventions.

**Recommendation:** Trust SIMPLNX with the basis convention that matches the input Euler angles. Compare the physical families rather than label text alone.

**Evidence:** The 2026-07-08 visual review of hexagonal images records symmetry-equivalent family labels in `vv_work:WritePoleFigureFilter/README.md`. Current intensity and composite configurations both receive `HexConvention`; `HexConvention choice reaches algorithm` asserts output differences but does not measure a 30-degree rotation. No trigonal comparison fixture is recorded. On 2026-12-07 both storage modes reproduced the archived cubic and hexagonal Color and Discrete PNGs pixel for pixel (`vv_work:WritePoleFigureFilter/recheck_2026-12-07/`).

---

### WritePoleFigureFilter-D4

| Field | Value |
|---|---|
| **Deviation ID** | `WritePoleFigureFilter-D4` |
| **Filter UUID** | `00cbb97e-a5c2-43e6-9a35-17a0f9ce26ed` |
| **Status** | active |

**Symptom:** Discrete plots use filled-circle markers in SIMPLNX instead of the single-pixel marks used by DREAM.3D v6.5.171.

**Root cause:** Algorithmic choice. `GeneratePoleFigureComposite` selects the discrete marker renderer. The filter converts the requested marker radius in pixels to a fraction of image size.

**Affected users:** Users of Discrete mode who compare marker size and visibility.

**Recommendation:** Trust SIMPLNX. Set Discrete Marker Radius to the required display size; it controls the marker glyph.

**Evidence:** `Discrete mode and marker radius reach algorithm` compares radii of 1 and 10 pixels and also compares Color with Discrete. `vv_work:WritePoleFigureFilter/README.md` records the visual rendering difference. On 2026-12-07 both storage modes reproduced the archived cubic and hexagonal Color and Discrete PNGs pixel for pixel (`vv_work:WritePoleFigureFilter/recheck_2026-12-07/`).

---

### WritePoleFigureFilter-D5

| Field | Value |
|---|---|
| **Deviation ID** | `WritePoleFigureFilter-D5` |
| **Filter UUID** | `00cbb97e-a5c2-43e6-9a35-17a0f9ce26ed` |
| **Status** | active |

**Symptom:** DREAM.3D v6.5.171 writes a PDF per phase. SIMPLNX writes PNG files and can retain RGB image geometry and numerical count arrays.

**Root cause:** Algorithmic choice. The legacy image-format selector is inside disabled code, and execution uses `HPDF_SaveToFile`. SIMPLNX uses `PngWriter::WriteColorImage` and does not convert the obsolete `ImageFormat` key. The rewrite keeps the pole-figure purpose but changes the output container and adds numerical outputs.

**Affected users:** Users whose downstream tools expect PDF files, or whose imported pipeline contains an obsolete image-format key.

**Recommendation:** Trust SIMPLNX for PNG and data-array output. Convert PNG externally if a PDF container is required.

**Evidence:** DREAM.3D tag `v6.5.171`, `Source/Plugins/OrientationAnalysis/OrientationAnalysisFilters/WritePoleFigure.cpp`, disables the selector with `#if 0`. Current `WritePoleFigureFilter.cpp::FromSIMPLJson` omits ImageFormat. The SIMPL conversion test checks the remaining supported arguments. On 2026-12-07 both storage modes reproduced the archived cubic and hexagonal Color and Discrete PNGs pixel for pixel (`vv_work:WritePoleFigureFilter/recheck_2026-12-07/`).

---

### WritePoleFigureFilter-D10

| Field | Value |
|---|---|
| **Deviation ID** | `WritePoleFigureFilter-D10` |
| **Filter UUID** | `00cbb97e-a5c2-43e6-9a35-17a0f9ce26ed` |
| **Status** | active |

**Symptom:** A converted legacy pipeline can load but fail preflight because a sampling value is outside the supported range. Image Size must be 128 to 8000 for both modes. For Color Intensity only, Lambert Image Size must be 16 to 1024 and Number of Colors must be 4 to 256. All limits are included. A value below its range fails with `-86201` and a value above it with `-86202`. Discrete does not use the Lambert and color values and does not check them. One preflight reports all invalid sampling values together.

**Root cause:** Algorithmic choice. SIMPLNX defines supported sampling ranges. DREAM.3D v6.5.171 did not check these three values; its defaults were 512, 64 and 32. SIMPL conversion keeps the supplied values, so preflight reports a converted value that is outside its range.

**Affected users:** Users who convert legacy pipelines with sampling values outside the applicable ranges. Both applications set the label font size to Image Size / 16, so a small Image Size also gave labels that are difficult to read in DREAM.3D v6.5.171. For example, Image Size 64 gives labels that are 4 pixels high.

**Recommendation:** Trust SIMPLNX. Change each value that preflight reports to a value in its supported range, then run preflight again. The legacy defaults are in range.

**Evidence:** Issue #1957 and PR #1973 (`d1cc4d618`) add the range checks in `WritePoleFigureFilter.cpp` preflight. Before this change, preflight rejected only an Image Size of 0 or less (D6). PR #2134 moved the three ranges onto the parameters as number bounds; they had been reported with `-680002`, `-680004` and `-680005`. `supported sampling dimensions` checks each limit and one value past it with the bound error codes, the Discrete exemption, the combined error report and execution at 128/16/4. Public legacy source: `BlueQuartzSoftware/DREAM3D`, `Source/Plugins/OrientationAnalysis/OrientationAnalysisFilters/WritePoleFigure.cpp`, constructor, `setupFilterParameters()` and `dataCheck()`.

---

## Part 2 — SIMPLNX defects and behavior changes

### WritePoleFigureFilter-D6

| Field | Value |
|---|---|
| **Deviation ID** | `WritePoleFigureFilter-D6` |
| **Filter UUID** | `00cbb97e-a5c2-43e6-9a35-17a0f9ce26ed` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.1 for the image-size omission. DREAM.3D v6.5.171 was affected by that omission. No released version had the marker-radius omission. |
| **Fixed in** | DREAM3D-NX v7.4.2 |

**Symptom:** Invalid image sizes could reach allocation or rendering. During development, a zero image size also reached marker-radius division, and non-positive marker radii were accepted.

**Root cause:** Bug. Preflight lacked lower-bound checks. It now rejects image sizes below 1 before output calculations and rejects radii below 1 when Discrete mode is selected. DREAM.3D v6.5.171 also omitted an image-size lower bound; it had no marker-radius parameter.

**Affected users:** Users who supply zero or negative image sizes. No released version exposed the missing marker-radius validation.

**Recommendation:** Trust SIMPLNX in DREAM3D-NX v7.4.2 or later. Use a discrete marker radius of at least 1. Use an image size of at least 1 in v7.4.2, and from 128 to 8000 in later releases (`WritePoleFigureFilter-D10`). In releases after v7.4.2, a value below either minimum fails with `-86201`.

**Evidence:** PR #1647 (`64f5f27cb`) adds guards `-680002` and `-680003`. Direct inspection of `WritePoleFigureFilter.cpp` on `upstream/release/v7.0.0` through `upstream/release/v7.4.1` finds no image-size guard; `upstream/release/v7.4.2` has both guards. The legacy `dataCheck()` has no image-size guard. PR #2134 moved both lower bounds onto the parameters, so a value below them now fails with `-86201`. `supported sampling dimensions` checks Image Size 127 and Discrete Marker Radius 0 with `-86201`, and checks that Color Intensity ignores radius 0.

---

### WritePoleFigureFilter-D7

| Field | Value |
|---|---|
| **Deviation ID** | `WritePoleFigureFilter-D7` |
| **Filter UUID** | `00cbb97e-a5c2-43e6-9a35-17a0f9ce26ed` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | DREAM3D-NX v7.4.2 |

**Symptom:** An imported SIMPL pipeline could fail preflight because the output geometry reused an existing input container name.

**Root cause:** Bug. Conversion mapped the crystal-structure input container to the new output geometry path. The output action then attempted to create a geometry at that existing path. Conversion now keeps the default `PoleFigure` output path. DREAM.3D v6.5.171 writes files and does not create this output geometry.

**Affected users:** Users who import a legacy pipeline whose crystal-structure array is in an existing data container.

**Recommendation:** Trust SIMPLNX in DREAM3D-NX v7.4.2 or later. Keep the output geometry path distinct from every input container.

**Evidence:** PR #1682 (`5eb69f359`) removes the erroneous container mapping. `WritePoleFigureFilter.cpp` contains it in every release source from `upstream/release/v7.0.0` through `upstream/release/v7.4.1`; `upstream/release/v7.4.2` omits it. `SIMPL Backwards Compatibility` checks the default `PoleFigure` path for both input formats.

---

### WritePoleFigureFilter-D8

| Field | Value |
|---|---|
| **Deviation ID** | `WritePoleFigureFilter-D8` |
| **Filter UUID** | `00cbb97e-a5c2-43e6-9a35-17a0f9ce26ed` |
| **Status** | active |
| **Affected released versions** | None. DREAM3D-NX v7.0.0 through v7.4.2 were not affected. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | DREAM3D-NX v7.4.2 |

**Symptom:** The output example named TIFF, and an image-write error named a TIFF writer, while execution wrote PNG.

**Root cause:** Bug. The writer changed to PNG before the example extension and error text changed. Both now identify PNG.

**Affected users:** Users of the development version with PNG output and stale TIFF text. No released DREAM3D-NX version contained this mismatch.

**Recommendation:** Trust SIMPLNX in DREAM3D-NX v7.4.2 or later. Use the PNG extension for the generated image files.

**Evidence:** PR #1631 (`ec22ac375`) switches the writer to PNG. PR #1647 (`64f5f27cb`) changes the example extension and error text. Every release source from `upstream/release/v7.0.0` through `upstream/release/v7.4.1` uses TIFF for both output and diagnostics; `upstream/release/v7.4.2` uses PNG for both. DREAM.3D v6.5.171 writes PDF through libharu.

---

### WritePoleFigureFilter-D9

| Field | Value |
|---|---|
| **Deviation ID** | `WritePoleFigureFilter-D9` |
| **Filter UUID** | `00cbb97e-a5c2-43e6-9a35-17a0f9ce26ed` |
| **Status** | active |
| **Affected released versions** | None. DREAM3D-NX v7.0.0 through v7.4.2 were not affected. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | DREAM3D-NX v7.4.2 |

**Symptom:** New filter instances temporarily selected Discrete instead of Color Intensity.

**Root cause:** Bug. A development default changed the output mode when the pipeline did not supply the parameter. The default was restored to Color Intensity before release.

**Affected users:** Users of the temporary development version who omitted Pole Figure Type. No released DREAM3D-NX version contained this default change.

**Recommendation:** Trust SIMPLNX. Set Pole Figure Type explicitly when the mode is part of a reproducible workflow.

**Evidence:** The PR #1647 merge record (`64f5f27cb`) documents the temporary default and its correction. Direct source inspection of all ten release versions from `upstream/release/v7.0.0` through `upstream/release/v7.4.2` confirms default 0 (Color Intensity). DREAM.3D v6.5.171 also defaults to Color. The current render tests supply the mode explicitly.

---

### WritePoleFigureFilter-D11

| Field | Value |
|---|---|
| **Deviation ID** | `WritePoleFigureFilter-D11` |
| **Filter UUID** | `00cbb97e-a5c2-43e6-9a35-17a0f9ce26ed` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** With count arrays enabled, the three count arrays of each phase above 1 had tuple shape `{N, N, 1}`. Their Cell Attribute Matrix and the phase-one arrays had `{1, N, N}`. Tuple counts and values were correct.

**Root cause:** Bug. Preflight creates the phase-one arrays with the matrix tuple shape. Execution created the later-phase arrays from the image dimensions in geometry order, which is the reverse order. Later phases now take the tuple shape from the Cell Attribute Matrix for all three arrays. The flat value transfers, tuple counts, component counts and intensity generation do not change. DREAM.3D v6.5.171 writes PDF files and does not create count arrays.

**Affected users:** Users who save count arrays for data with more than one populated phase and then use a later-phase array in a filter or file writer that checks tuple shape.

**Recommendation:** Trust SIMPLNX in the release after DREAM3D-NX v7.4.2. In an earlier release, use only the phase-one count arrays with tools that check tuple shape.

**Evidence:** PR #1919 (`d62b36b22`) takes the later-phase shape from the Cell Attribute Matrix in `Algorithms/WritePoleFigure.cpp`. The release sources from `upstream/release/v7.0.0` through `upstream/release/v7.4.2` create later-phase arrays with `{imageDim, imageDim, 1}`. `two populated phases preserve count array tuple shape` and the hidden `real HDF5 two populated phases preserve count array tuple shape` check all six arrays and whole-DataStructure tuple inheritance. Both fail before the correction, with phase-two shape `{N, N, 1}`.

---

### WritePoleFigureFilter-D12

| Field | Value |
|---|---|
| **Deviation ID** | `WritePoleFigureFilter-D12` |
| **Filter UUID** | `00cbb97e-a5c2-43e6-9a35-17a0f9ce26ed` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** The composite Image Geometry dimensions from preflight differed from the page that execution rendered. At Image Size 128 with the Horizontal layout, preflight gave a width of 565 in every release. Execution gave `{564, 176, 1}` in DREAM3D-NX v7.0.0 through v7.4.1 and `{580, 176, 1}` in v7.4.2. From v7.2.1, preflight also gave the dimensions as `{1, 176, 565}`.

**Root cause:** Bug. Preflight computed the page size with its own formula, `margins + image size + X width + margins` per panel, and truncated four panel widths together (4 × 141.432 = 565.7, so 565). Through DREAM3D-NX v7.4.1, execution used the same formula but truncated each panel width first (4 × 141 = 564). DREAM3D-NX v7.4.2 renders the page with the EbsdLib compositor, which adds a third margin to each panel (4 × 145 = 580), and preflight did not follow. In DREAM3D-NX v7.2.1 through v7.4.2, preflight also gave the dimensions in the order `{1, height, width}`. Preflight now calls the EbsdLib compositor layout function that execution uses to render the page. DREAM.3D v6.5.171 writes PDF files and does not create this geometry.

**Affected users:** Users who connect filters to the composite Image Geometry and rely on its preflight dimensions.

**Recommendation:** Trust SIMPLNX in the release after DREAM3D-NX v7.4.2. In an earlier release, use the dimensions of the geometry after execution.

**Evidence:** Issue #1867 and PR #1973 (`d1cc4d618`) change `WritePoleFigureFilter.cpp` preflight to call `ebsdlib::PoleFigureCompositor::computeLayoutMetrics()`. The release sources from `upstream/release/v7.0.0` through `upstream/release/v7.4.2` use the same page-width formula, `margins + image size + X width + margins` per panel. `upstream/release/v7.0.0` through `upstream/release/v7.2.0` order the dimensions `{width, height, 1}`, and `upstream/release/v7.2.1` through `upstream/release/v7.4.2` order them `{1, height, width}`. Preflight assigns `pageWidth = subCanvasWidth * 4` to an `int32`. `Algorithms/WritePoleFigure.cpp` on `upstream/release/v7.0.0` through `upstream/release/v7.4.1` uses `static_cast<int32>(subCanvasWidth) * 4`, and on `upstream/release/v7.4.2` it takes `compositeResult.width` from `ebsdlib::GeneratePoleFigureComposite()`. The executed sizes are derived from source; no release executable was run. `composite dimensions use the measured X width` requires `{580, 176, 1}` in preflight and execution. The expected width comes from the embedded Lato Bold font table.

---

### WritePoleFigureFilter-D13

| Field | Value |
|---|---|
| **Deviation ID** | `WritePoleFigureFilter-D13` |
| **Filter UUID** | `00cbb97e-a5c2-43e6-9a35-17a0f9ce26ed` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was not affected; it wrote PDF files, not geometries. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** Both output geometries labeled pole-figure pixel coordinates as micrometers.

**Root cause:** Bug. Both geometry creation actions inherited the default Micrometer unit.

**Affected users:** Users who read the length unit from the composite or intensity Image Geometry.

**Recommendation:** Interpret the coordinates as pixel indices. The corrected geometries use the Unspecified length unit.

**Evidence:** In all ten release sources from `upstream/release/v7.0.0` through `upstream/release/v7.4.2`, both actions in `WritePoleFigureFilter.cpp` omit the unit and `CreateImageGeometryAction.hpp` defaults to Micrometer. PR #1838 (`31cfe8106`, merged 2026-10-26) sets both units explicitly. `HexConvention choice reaches algorithm` checks both values.
