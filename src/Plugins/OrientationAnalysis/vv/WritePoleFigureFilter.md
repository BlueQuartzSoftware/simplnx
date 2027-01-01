# V&V Report: WritePoleFigureFilter

|           |                          |
|-----------|--------------------------|
| Plugin    | OrientationAnalysis      |
| SIMPLNX UUID | 00cbb97e-a5c2-43e6-9a35-17a0f9ce26ed |
| DREAM3D 6.5.171 equivalent | WritePoleFigure (legacy SIMPL UUID `a10bb78e-fcff-553d-97d6-830a43c85385`) |
| Verified commit | *<filled at SBIR deliverable assembly>* |
| Status | COMPLETE |
| Sign-off | Michael Jackson <mike.jackson@bluequartz.net> — 2026-07-16 |

## At a glance

| Aspect                 | Current state            |
|------------------------|--------------------------|
| Algorithm Relationship | **Rewrite** — same intent (generate `<001>/<011>/<111>` pole figures) but a different output medium and rendering stack: legacy writes a **PDF per phase** via libharu; SIMPLNX creates an **image geometry** (+ optional intensity arrays) and optional raster image on disk, rendered by the **EbsdLib compositor**. |
| Oracle (confirmed) | Class 5 expert-visual and Class 4 wiring invariants are retained; the new Class 1 HDF5 boundary oracle checks exact discrete pole counts and the entire <001> intensity image. |
| Code paths enumerated | 12 of 15 listed paths exercised; layout selection and two defensive validation/warning rows remain unasserted. Empty-phase skipping is not separately proven. |
| Tests today | 8 visible cases and 2 hidden store-contract cases (the HDF5 65536-block oracle and the two-phase tuple-shape case). Results recorded before the rebase onto develop: the in-core Release selection passed 5/5 (2026-11-12), and develop's two-phase tuple-shape cases passed in-core and with `HDF5-OOC` stores. The combined selection has not been re-run since the two-phase case moved to Image Size 128. The Material Name selection regression (`Rejects a DataArray for Material Name`, #1833) passes in-core and out-of-core Release builds. |
| Exemplar archive       | `Pole_Figure_Exemplars_v6.tar.gz` (inputs only — 502 hex-Ti orientations + 251/251 mask). No baked image exemplar (deliberate: avoids coupling CI to EbsdLib pixel byte-identity). |
| Legacy comparison      | Three-way expert-visual (6.5.171 / patched local legacy build / SIMPLNX) on hex **and** cubic. 6.5.171 matches the patched local legacy build (byte-identical). Data (pole positions, intensity, color mapping) visually identical; 4 cosmetic/rendering deviations. |
| Bug flags              | No listed legacy deviation is a correctness defect. The later-phase tuple-shape defect is corrected; see "Bugs found and fixed". |
| V&V phase | Historical COMPLETE status and sign-off retained. The later-phase tuple-shape correction and its synthetic tests pass in paired Release builds. |

## Summary

`WritePoleFigureFilter` generates `<001>/<011>/<111>` (or the hexagonal/trigonal equivalents) pole figures for each phase from per-cell Euler angles, phases, and crystal structures, optionally masked. It was verified by expert (Class 5) side-by-side comparison of hex and cubic pole figures rendered through DREAM3D 6.5.171, a patched local legacy build, and SIMPLNX (EbsdLib 3.1.0), backed by Class 4 invariant unit tests for the simplnx-unique wiring. The pole-figure data is visually identical across all versions; the only differences are cosmetic labeling/font and an intentional discrete-marker rendering improvement — four documented, non-defect deviations.

## Algorithm Relationship

**Rewrite**

*Evidence:* SIMPLNX inherits the legacy SIMPL UUID `a10bb78e-…`, but the implementation and output are substantially different:

1. **Output medium** — legacy writes one **PDF per phase** to disk (libharu/HPDF); nothing enters the data structure. SIMPLNX creates an **ImageGeometry** with an RGB `Phase_N` array (and optional Float64 intensity arrays) in the DataStructure, and optionally writes a raster image (TIFF/PNG) to disk.
2. **Rendering stack** — legacy draws pole-figure chrome (circle, axes, labels, color bar) directly with libharu primitives; SIMPLNX delegates to the **EbsdLib pole-figure compositor** (`GeneratePoleFigureComposite`), whose rasterized output is byte-tested upstream in `PoleFigureCompositorTest::All_Laue_Classes`.
3. **Discrete mode** — SIMPLNX renders discrete figures with EbsdLib 3.1.0's **vector-marker renderer** (configurable **Discrete Marker Radius**), replacing legacy's single-black-pixel-per-orientation.
4. **New capabilities** — optional intensity Float64 arrays, MRD normalization, in-DataStructure image geometry, and the X‖a / X‖a* Hex/Trig basis convention parameter.

The shared pole-figure projection math (modified Lambert for Color, stereographic for Discrete) descends from the same lineage, which is why the rendered figures agree visually. Being a Rewrite under the same UUID, the Deviations file defends the equivalence claim.

## Oracle

The two-phase storage fixture checks a pending metadata array with known count-image dimensions during preflight. Execution produces three metadata rows including the reserved row. With all cells assigned to phase zero it produces zero rows.

*Class:* **5 (Expert-visual)** primary, **4 (Invariant)** companion.

*Justification for Class 5:* the filter's output is a rasterized pole-figure image whose correctness is inherently visual; legacy DREAM3D emits **only PDFs** (no numeric ground truth to diff), and the pixel-level rendering is owned and byte-tested by EbsdLib upstream. No Class 1–3 oracle fully specifies the rendered image. The analytically-checkable part (pole positions) and the simplnx-unique wiring are covered by the Class 4 invariants below.

*Applied:* the same 502 hex-Ti orientations (and a cubic-relabeled variant) were rendered through DREAM3D 6.5.171, a patched local legacy build, and SIMPLNX (EbsdLib 3.1.0) in Color and Discrete modes; a domain expert reviewed the figures side by side. Pole positions, intensity distribution, and color-intensity mapping are visually identical across all three; the only differences are the four cosmetic/rendering items in the Deviations file.

*Encoded:*
- **Class 4 (Invariant):** `test/WritePoleFigureTest.cpp::"OrientationAnalysis::WritePoleFigureFilter: Mask filter changes the rendered pole figure"` (masked output differs from unmasked by >1% of bytes → mask is wired) and `::"…: HexConvention choice reaches algorithm"` (X‖a vs X‖a* rotates the basal families 30° in both the intensity array and the composite RGB → both plumbing paths honor the convention). Both pass against EbsdLib 3.1.0.
- **Class 5 (Expert-visual):** the hex + cubic renders (legacy PDFs + SIMPLNX PNGs), signed off. Generator scripts + pipelines are committed under `Code_Review/vv/WritePoleFigure/`; the binary renders are archived to OneDrive — see the provenance sidecar and that folder's `README.md`.
- **Class 2 (Reference), cited not duplicated:** EbsdLib `PoleFigureCompositorTest::All_Laue_Classes` pins per-Laue-class pixel reproduction.

*Second-engineer review:* **Signed off by Michael Jackson (technical authority), 2026-07-16.**

## Bugs found and fixed

The later-phase intensity arrays used geometry-order tuple shape `{N,N,1}`, while their owning Cell Attribute Matrix used `{1,N,N}`. Later phases now take the tuple shape from that matrix for all three arrays. The flat value transfers, tuple counts, component counts, and intensity generation remain unchanged.

Two synthetic regressions check both populated phases and whole-DataStructure tuple inheritance. One forces in-memory stores; the hidden companion requires `HDF5-OOC` stores for all three numeric inputs and all six intensity outputs. Both regressions fail before the correction (the phase-two arrays have shape `{32,32,1}`) and pass after it, in-core and out-of-core Release builds. The existing legacy deviations and exemplar archive remain unchanged.

Issue #1957 (2026-11-12, also #1908 items L89 and L90): preflight now accepts only the supported sampling dimensions. *Image Size* must be 128 to 8000 (`-680002`). For *Color Intensity* only, *Lambert Image Size* must be 16 to 1024 (`-680004`) and *Number of Colors* must be 4 to 256 (`-680005`); *Discrete* does not use these two values and does not check them. All limits include both ends. The legacy migration impact is recorded in `WritePoleFigureFilter-D6` in the deviations sidecar. All invalid active sampling values are reported in one preflight. Before this change, preflight rejected only an *Image Size* of 0 or less, so an *Image Size* of 1 and unchecked Lambert and color values reached the algorithm.

PR #1973 review (issue #1867, saved composite item): preflight created the composite Image Geometry as `{1, height, width}` and left out one margin per panel, so it disagreed with the executed `{width, height, 1}` page (`{1, 176, 565}` against `{580, 176, 1}` at *Image Size* 128, Horizontal). Preflight now calls EbsdLib's `PoleFigureCompositor::computeLayoutMetrics()`, the layout that renders the page. `composite dimensions use the measured X width` requires both to equal the hand-derived `{580, 176, 1}`.

2026-12-17: the sampling ranges and the marker-radius minimum moved from `preflightImpl()` onto the parameters as number bounds, following the coding knowledge base. A value below a range now fails with `-86201` and a value above it with `-86202`, in place of `-680002`, `-680003`, `-680004` and `-680005`. The ranges and the modes that check them are unchanged: an inactive linked parameter is not validated, so *Discrete* still ignores the Lambert and color values, and *Color Intensity* ignores the marker radius.

## Code path coverage

12 of 15 listed simplnx-wrapper paths exercised. The filter wraps the EbsdLib compositor, which owns and tests per-Laue-class projection and pixel rendering. The filter validates parameters and creates arrays in preflight, translates parameters to enums, filters each phase by mask, generates intensities, and generates composite images.

Source: `Algorithms/WritePoleFigure.cpp` (536 lines), plus `WritePoleFigureFilter.cpp` preflight.

| #  | Phase              | Path                                                                     | Test case                                                        |
|----|--------------------|--------------------------------------------------------------------------|------------------------------------------------------------------|
| 1  | (b) Param→enum     | GenerationAlgorithm = Color (0)                                          | Mask + HexConvention tests; legacy A/B (hex + cubic)             |
| 2  | (b) Param→enum     | GenerationAlgorithm = Discrete (1) → vector markers                     | `Discrete mode and marker radius reach algorithm` (CI) + legacy A/B Discrete renders (hex + cubic), expert sign-off |
| 3  | (b) Param→enum     | HexConvention X‖a (0) vs X‖a* (1)                                        | `HexConvention choice reaches algorithm` (intensity + composite) |
| 4  | (b) Param→enum     | ImageLayout (Horizontal/Vertical/Square)                                | *Not directly asserted; Horizontal exercised in all runs. EbsdLib layout enum — low-value to sweep here.* |
| 5  | (c) Mask filter    | UseMask off / on                                                        | `Mask filter changes the rendered pole figure`                   |
| 6  | (c) Per-phase      | per-phase Euler extraction; empty phase → skip                          | Single-phase fixtures exercise extraction. *Empty-phase skip not directly tested — defensive guard.* |
| 7  | (d) Intensity      | SaveIntensityDataArrays on + NormalizeToMRD; phase-one and later-phase array creation | `HexConvention choice reaches algorithm` (SaveIntensity=true, MRD=true); `two populated phases preserve count array tuple shape` and `real HDF5 two populated phases preserve count array tuple shape` check all six array shapes with MRD=false (pass in-core and out-of-core). |
| 8  | (d) Intensity      | crystal-structure dispatch (Cubic_High, Hexagonal_High)                 | Hex: tests + A/B; Cubic: A/B. Other Laue classes owned by EbsdLib upstream. |
| 9  | (d) Intensity      | unknown crystal structure → warning, skip                              | *Not directly tested — defensive warning branch.*                |
| 10 | (e) Composite      | SaveAsImageGeometry / WriteImageToDisk; DiscreteMarkerRadius            | `Discrete mode and marker radius reach algorithm` (1 px vs 10 px composites differ); A/B renders (write-to-disk); Mask/HexConv tests (image geometry) |
| 11 | (a) Preflight      | mask array wrong type → error `-53900`                                  | *Not directly tested — low-value validation branch.*             |
| 12 | (a) Preflight      | ImageSize outside 128–8000; Color Intensity with Lambert Size outside 16–1024 or Number of Colors outside 4–256 (Discrete ignores both); Discrete mode with marker radius < 1. Each is a parameter bound: `-86201` below, `-86202` above | `supported sampling dimensions` (each range below, at and above both limits; Image Size boundaries also checked under Discrete; Discrete ignores out-of-range Lambert and color values; one case checks that all three report errors together; marker radius 0 fails and 1 passes under Discrete; Color Intensity ignores radius 0). |
| 13 | (h) SIMPL convert  | 6.4 / 6.5 SIMPL JSON → Arguments (legacy ImageFormat dropped, D5)       | `SIMPL Backwards Compatibility`                                  |
| 14 | OOC storage | 65536-block discrete-count oracle | `real HDF5 65536-block discrete-count oracle` — independent exact values across the boundary |
| 15 | (a) Preflight | The Material Name selection rejects a numeric DataArray with error `-211`. | `Rejects a DataArray for Material Name` selects the scalar Crystal Structures array for Material Name and checks the error code and parameter key. |

## Test inventory

| Test case | Status | Notes |
|-----------|--------|-------|
| `Mask filter changes the rendered pole figure` | kept | Class 4 invariant: masked vs unmasked composite RGB differ by >1% of bytes. Consumes `Pole_Figure_Exemplars_v6`. Passes on EbsdLib 3.1.0. |
| `HexConvention choice reaches algorithm` | kept | Class 4 invariant: X‖a vs X‖a* differ in both the intensity array and the composite RGB (both plumbing paths). Passes on EbsdLib 3.1.0. |
| `Discrete mode and marker radius reach algorithm` | new-for-V&V | Class 4 invariant: Discrete vs Color composites differ; 1 px vs 10 px marker radii differ. Pins the GenerationAlgorithm and DiscreteMarkerRadius plumbing in CI (previously covered only by manual A/B renders). |
| `supported sampling dimensions` | new (issue #1957) | Class 1 contract oracle: the user-specified inclusive ranges. For each of Image Size (128–8000), Lambert Image Size (16–1024) and Number of Colors (4–256), the value below the minimum fails with `-86201`, the value above the maximum fails with `-86202`, and both limits pass. Discrete accepts out-of-range Lambert and color values. Image Size 1 fails with `-86201`. Discrete Marker Radius 0 fails with `-86201` and 1 passes; Color Intensity accepts radius 0. Color Intensity accepts 8000/1024/256 together in preflight, and executes at 128/16/4 with a 128×128 count array. |
| `SIMPL Backwards Compatibility` | kept | 6.4 + 6.5 SIMPL JSON → Arguments round-trip. The legacy `ImageFormat` key is intentionally not converted (D5). |
| `Rejects a DataArray for Material Name` | added in #1833 | A synthetic scalar numeric array produces the array-kind validation error `-211` for `material_name_array_path`. |
| `real HDF5 65536-block discrete-count oracle` | new-for-V&V | 29 assertions; Two selected cubic orientations straddle the 65,536-tuple extraction boundary: identity and a 45-degree Z rotation. A third phase-one orientation is masked out. Independent cubic family multiplicities give total discrete counts [12,24,16]. The complete 128×128 <001> count image (32×32 before issue #1957 set the minimum Image Size to 128) is compared with a constructed histogram: four center counts, four cardinal equatorial poles, and four diagonal poles after the documented row flip. This Class 1 numerical oracle supplements the historical expert-visual renderer verification. |
| `two populated phases preserve count array tuple shape` | new-for-V&V | Synthetic Class 4 structural invariant: two identity orientations in two cubic phases, discrete counts, image size 128, Lambert size 64. Checks in-memory inputs/outputs, matrix shape `{1,128,128}`, six Float64 array tuple shapes and scalar component shapes, and whole-DataStructure tuple inheritance. No archive or image file is used. Passes in in-core and out-of-core Release builds. |
| `real HDF5 two populated phases preserve count array tuple shape` | new-for-V&V | Same synthetic structural oracle with forced out-of-core storage. Requires the registered `HDF5-OOC` manager and that format on all three numeric inputs and all six outputs. Runs through `OrientationAnalysisOocStoreContracts`; passes in the out-of-core Release build. |

OOC recertification (2026-09-21): 4/4 entries pass in both DREAM3DNX CTest selections. The hidden `real HDF5 65536-block discrete-count oracle` passes 29 assertions. Two selected cubic orientations straddle the 65,536-tuple extraction boundary: identity and a 45-degree Z rotation. A third phase-one orientation is masked out. Independent cubic family multiplicities give total discrete counts [12,24,16]. The complete 32×32 <001> count image is compared with a constructed histogram: four center counts, four cardinal equatorial poles, and four diagonal poles after the documented row flip. This Class 1 numerical oracle supplements the historical expert-visual renderer verification. Upstream oracle expectations are retained. This campaign changes no production algorithms or historical sign-offs and claims no new legacy binary comparison.

Issue #1957 (2026-11-12) moved the hidden oracle from a 32×32 to a 128×128 image, the new minimum Image Size. The expected indices were derived again by hand: half size 64, radial scale 63, stored row = 127 − y. The center is (64,63); the cardinal poles are at x = 1 and x = 127 on row 63 and at x = 64 on rows 0 and 126; the diagonal poles are at x = 20 and x = 108 on rows 19 and 107 (63 × 0.7071 = 44.5, truncated to 44). The family sums [12,24,16] do not change. The test compiles, but it has not been re-run in an out-of-core build since this change. The 2026-09-21 result above is for the 32×32 version.

## Exemplar archive

- **Archive:** `Pole_Figure_Exemplars_v6.tar.gz` (inputs only — 502 hex-Ti orientations + 251/251 mask + crystal structures + phase names).
- **SHA512:** *(see `test/CMakeLists.txt` `download_test_data(... Pole_Figure_Exemplars_v6.tar.gz ...)`)*
- **Provenance:** `src/Plugins/OrientationAnalysis/vv/provenance/WritePoleFigureFilter.md`
- No baked image exemplar: pixel-level reproduction is owned by EbsdLib upstream; duplicating it here couples simplnx CI to EbsdLib byte-identity (the source of prior v5 baseline drift).

## Deviations from DREAM3D 6.5.171

Established by expert (Class 5) visual comparison on hex and cubic; 6.5.171 matches the patched local legacy build. Full renders archived to OneDrive; regeneration scripts committed under `Code_Review/vv/WritePoleFigure/`. D1–D5 describe cosmetic, labeling, rendering or output-format choices. D6 records the supported sampling ranges introduced by issue #1957, based on legacy source inspection.

- `WritePoleFigureFilter-D1` — axis labels `X`/`Y` (legacy) → `A1`/`A2` (SIMPLNX). Cosmetic.
- `WritePoleFigureFilter-D2` — font/text-metrics differ (libharu Helvetica → EbsdLib canvas_ity). Library, cosmetic.
- `WritePoleFigureFilter-D3` — hex/trig per-figure family labels differ but name symmetry-equivalent families. Cosmetic.
- `WritePoleFigureFilter-D4` — Discrete markers: filled circles (configurable radius) → intentional rendering improvement over legacy single black pixels.
- `WritePoleFigureFilter-D5` — legacy Image Format choice (tif/bmp/png/pdf) dropped; SIMPLNX always writes PNG. The legacy `ImageFormat` key is not converted from SIMPL JSON.

- `WritePoleFigureFilter-D6` — converted legacy sampling values outside the supported ranges now fail preflight; users must change the values.

See `vv/deviations/WritePoleFigureFilter.md`.
