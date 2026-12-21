# Deviations from DREAM.3D v6.5.171: DBSCANFilter

This file has two parts. Part 1 lists every documented behavioral difference between this SIMPLNX filter and its DREAM.3D v6.5.171 equivalent (D1–D3 and D9–D11). Part 2 lists SIMPLNX defects and SIMPLNX behavior changes that are not differences from DREAM.3D v6.5.171 (D4–D8). Both parts use one ID sequence.

Entries are referenced by stable ID (`DBSCANFilter-D<N>`) from the V&V report and from public migration guidance. The Filter UUID is the permanent cross-reference anchor.

---

## Part 1 — Differences from DREAM.3D v6.5.171

### DBSCANFilter-D1

| Field | Value |
|---|---|
| **Deviation ID** | `DBSCANFilter-D1` |
| **Filter UUID** | `763dad44-fad7-4606-808f-617867257b98` |
| **Status** | active |

**Symptom:** SIMPLNX can label sparse points as noise (cluster 0) when traditional DBSCAN puts them in clusters. This occurs when a point neighborhood spans grid cells with fewer than the minimum number of points per cell.

**Root cause:** Algorithmic choice. DREAM.3D uses the number of points within epsilon of a point to identify a core point. SIMPLNX uses GDCF (Boonchoo et al. 2019): a cell with side length epsilon divided by the square root of the dimension count is a core grid when its occupancy reaches the minimum point count. Adjacent cells below that count do not form a core grid, even when a point neighborhood has enough points. The rewrite preserves density-based clustering but changes the core criterion.

**Affected users:** Users with sparse data, point spacing close to the grid-cell size, or a requirement for traditional point-level DBSCAN neighborhoods.

**Recommendation:** Trust SIMPLNX when grid-cell density is the required criterion. Lower the minimum point count or increase epsilon to increase grid occupancy. These changes do not make the two core criteria equivalent.

**Evidence:** The saved comparison in `vv_work:DBSCANFilter/ab_6_5_171_comparison_results.json` uses DREAM.3D v6.5.171 output and SIMPLNX exemplar labels. Four datasets have equal cluster counts, noise counts and sorted sizes. For `ansio` and `varied`, SIMPLNX has 3 clusters; DREAM.3D v6.5.171 has 6 and 11, respectively. The complete table is in `../provenance/dbscan_test.md`. On 2026-12-07 the current in-core and forced out-of-core runs reproduced every exemplar label for all six datasets (`vv_work:DBSCANFilter/recheck_2026-12-07/`). The saved legacy comparison therefore applies to both runs.

---

### DBSCANFilter-D2

| Field | Value |
|---|---|
| **Deviation ID** | `DBSCANFilter-D2` |
| **Filter UUID** | `763dad44-fad7-4606-808f-617867257b98` |
| **Status** | active |

**Symptom:** SIMPLNX can assign different cluster IDs from DREAM.3D when the input has multiple clusters. Numeric labels can differ even when membership is the same. The core-object difference in `DBSCANFilter-D1` can also change membership.

**Root cause:** Algorithmic choice. SIMPLNX adds the default `LowDensityFirst` order, which processes core grids in ascending occupancy order. This changes the order in which the filter assigns cluster IDs. `Random` uses a time-based seed; `SeededRandom` uses the user seed.

**Affected users:** Users whose downstream filters select a cluster by its numeric ID.

**Recommendation:** Trust SIMPLNX. Use `LowDensityFirst` or `SeededRandom` for repeatable results. Select clusters by properties such as size or centroid instead of their numeric IDs.
---

### DBSCANFilter-D3

| Field | Value |
|---|---|
| **Deviation ID** | `DBSCANFilter-D3` |
| **Filter UUID** | `763dad44-fad7-4606-808f-617867257b98` |
| **Status** | active |

**Symptom:** SIMPL pipelines that explicitly set `use_precaching=true` or `use_precaching=false` will load in SIMPLNX without error, but the `use_precaching` value is silently ignored.

**Root cause:** Algorithmic choice. DREAM3D-NX v7.2.2 replaced the distance-query strategy with a grid-based adjacency table and removed `use_precaching`. The filter no longer has this memory/time option. `DBSCANFilter::FromSIMPLJson()` does not read the parameter.

**Affected users:** Users who convert pipelines that set `use_precaching`. The converted pipeline does not retain this setting.

**Recommendation:** Trust SIMPLNX. No action required when converting pipelines — the parameter has no analog in SIMPLNX and its absence does not change the output.

**Evidence:** PR #1421 introduced the GDCF rewrite. `DBSCANFilter::parametersVersion()` records removal of `use_precaching`; `FromSIMPLJson()` does not read that parameter.

---

### DBSCANFilter-D9

| Field | Value |
|---|---|
| **Deviation ID** | `DBSCANFilter-D9` |
| **Filter UUID** | `763dad44-fad7-4606-808f-617867257b98` |
| **Status** | active |

**Symptom:** SIMPLNX rejects a NaN or infinite **Epsilon** with error `-86200`. DREAM.3D v6.5.171 rejected negative infinity but ran with NaN and positive infinity: a NaN Epsilon labeled every point as noise (cluster 0), and an infinite Epsilon put all unmasked points in one cluster when there were at least **Minimum Points** of them.

**Root cause:** Bug, fixed in SIMPLNX. DREAM.3D v6.5.171 rejects only `Epsilon <= 0`, which is false for NaN and for positive infinity. Its point-based search keeps a neighbor when `distance < Epsilon`, so a NaN Epsilon finds no neighbors and an infinite one finds every unmasked point. DREAM3D-NX v7.0.0 through v7.2.1 used the same search with no Epsilon check, so they gave the legacy result. They also ran with an Epsilon of 0 or less, which DREAM.3D v6.5.171 rejects, and labeled every point as noise. DREAM3D-NX v7.2.2 through v7.4.2 reject `Epsilon <= 0` but still accept NaN and infinity. Their grid search divides by the Epsilon-based cell size and converts the result to an integer grid size, which is undefined behavior for NaN or infinity. SIMPLNX now rejects every Epsilon that is not a finite number in parameter validation, before preflight.

**Affected users:** Users who set Epsilon to NaN or infinity.

**Recommendation:** Trust SIMPLNX. A non-finite Epsilon is not a distance. To label every point as noise or put every point in one cluster, use a very small or very large finite Epsilon.

**Evidence:** Legacy source at the DREAM.3D v6.5.171 tag: `DBSCAN.cpp` checks `getEpsilon() <= 0` (`-5555`), and `DBSCANTemplate.hpp` keeps a neighbor when `dist < m_Epsilon`. `DBSCANFilter.cpp` on `upstream/release/v7.0.0` through `upstream/release/v7.2.1` has no Epsilon check, and `upstream/release/v7.2.2` through `upstream/release/v7.4.2` check `pEpsilonValue <= 0.0f` only. PR #1958 added the preflight check (`-7584`), and PR #1964 made every floating-point parameter reject a non-finite value (`-86200`). `Reject invalid parameters in preflight` in `DBSCANTest.cpp` expects `-86200` for NaN and infinity.

---

### DBSCANFilter-D10

| Field | Value |
|---|---|
| **Deviation ID** | `DBSCANFilter-D10` |
| **Filter UUID** | `763dad44-fad7-4606-808f-617867257b98` |
| **Status** | active |

**Symptom:** SIMPLNX stops with error `-54091` or `-54092` when Epsilon is so small, or the coordinate range so large, that its search grid cannot be indexed. DREAM.3D v6.5.171 ran with the same input. Only points closer than Epsilon were neighbors, which usually labels most points as noise.

**Root cause:** Bug, fixed in SIMPLNX. DREAM.3D v6.5.171 and DREAM3D-NX v7.0.0 through v7.2.1 compare the distance between each pair of points with Epsilon, so the size of Epsilon cannot overflow anything. DREAM3D-NX v7.2.2 introduced a grid search with cells of side `Epsilon / sqrt(D)`. Through v7.4.2 it converted the number of cells on each axis to `usize` without a check, which is undefined behavior when the value is too large, and the product of the axis counts could wrap. The filter then wrote grid cells past the end of the grid. SIMPLNX now checks each axis (`-54091`) and the total cell count and byte count (`-54092`) before it allocates the grid. A grid that passes keeps the dimensions it had before.

**Affected users:** Users with an Epsilon many orders of magnitude smaller than the coordinate range, for example Epsilon `1e-7` on 2D coordinates that span 1000 units.

**Recommendation:** Trust SIMPLNX. Increase Epsilon, or rescale the coordinates, until the grid fits. An Epsilon this small also labels most points as noise in DREAM.3D v6.5.171.

**Evidence:** Legacy source at the DREAM.3D v6.5.171 tag: `DBSCANTemplate.hpp` keeps a neighbor when `dist < m_Epsilon` and builds no grid. `DBSCAN.cpp` on `upstream/release/v7.2.2` through `upstream/release/v7.4.2` computes `dims[i] = static_cast<usize>(... / spacing[i]) + 2` and sizes the grid with the product of `dims`, with no check. PR #1958 added `DBSCANCommon::ComputeGridDimensions`. `Reject a search grid too large to index` in `DBSCANTest.cpp` covers both errors in 2D and 3D on both algorithm paths.

---

### DBSCANFilter-D11

| Field | Value |
|---|---|
| **Deviation ID** | `DBSCANFilter-D11` |
| **Filter UUID** | `763dad44-fad7-4606-808f-617867257b98` |
| **Status** | active |

**Symptom:** SIMPLNX stops with error `-54093` when an unmasked coordinate is NaN or infinite. DREAM.3D v6.5.171 ran with it and labeled that point as noise.

**Root cause:** Bug, fixed in SIMPLNX. In DREAM.3D v6.5.171 and DREAM3D-NX v7.0.0 through v7.2.1, the distance from a NaN or infinite coordinate to any point is NaN or infinite, so the test `distance < Epsilon` is false and the point has no neighbors. DREAM3D-NX v7.2.2 through v7.4.2 skip a NaN coordinate when they find the grid bounds, and then convert it to a grid cell index, which is undefined behavior. An infinite coordinate made the grid size itself undefined. The filter then wrote outside the grid. SIMPLNX now checks each unmasked coordinate and stops at the first one that is not finite. A masked coordinate is not checked.

**Affected users:** Users whose clustering array holds NaN or infinite values in unmasked tuples, for example from a reader that writes NaN for missing data.

**Recommendation:** Trust SIMPLNX. Exclude these tuples with a mask, or replace the values, before the filter runs. The error names the tuple and the axis.

**Evidence:** Legacy source at the DREAM.3D v6.5.171 tag: `DBSCANTemplate.hpp` keeps a neighbor when `dist < m_Epsilon`. `DBSCAN.cpp` on `upstream/release/v7.2.2` through `upstream/release/v7.4.2` updates the bounds with `std::min` and `std::max`, which skip a NaN, and then bins each unmasked point with `usize xPos = std::floor(...)`. PR #1958 added `DBSCANCommon::CheckFiniteCoordinates`. `Reject a non-finite unmasked coordinate` in `DBSCANTest.cpp` covers NaN and infinity in 2D and 3D on both algorithm paths.

---

## Part 2 — SIMPLNX defects and behavior changes

### DBSCANFilter-D4

| Field | Value |
|---|---|
| **Deviation ID** | `DBSCANFilter-D4` |
| **Filter UUID** | `763dad44-fad7-4606-808f-617867257b98` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.2.2 through v7.4.2. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | Not fixed |

**Symptom:** Pipelines saved in DREAM3D-NX v7.0.0 through v7.2.1 with the parameter key `init_type_index` lose their parse-order setting when loaded in DREAM3D-NX v7.2.2 or later. The filter loads without error, but the parse order silently falls back to `LowDensityFirst` (the default). DREAM.3D pipelines are not affected; the legacy filter had no `init_type_index` parameter.

**Root cause:** Bug. DREAM3D-NX v7.2.2 renamed `init_type_index` to `parse_order_index`. The filter has no `upgradeParametersImpl()` override to copy the old value, so it uses the default `LowDensityFirst`. The DREAM.3D converter is not affected because the legacy filter had no `init_type_index` parameter.

**Affected users:** SIMPLNX pipeline authors who explicitly saved a pipeline with a non-default parse order (`Random` or `SeededRandom`) using `init_type_index` in DREAM3D-NX v7.0.0 through v7.2.1. These pipelines will silently default to `LowDensityFirst` without warning. Users who used the default `LowDensityFirst` or who saved pipelines with `parse_order_index` in DREAM3D-NX v7.2.2 or later are unaffected.

**Recommendation:** If you have early SIMPLNX pipelines that explicitly set a non-default parse order, verify the `parse_order_index` key is present in the pipeline JSON. Edit the pipeline to use `parse_order_index` if it still contains `init_type_index`.

**Evidence:** PR #1421 renamed the parameter. The local release sources `upstream/release/v7.2.1` and `upstream/release/v7.2.2` use `init_type_index` and `parse_order_index`, respectively. `DBSCANFilter` has no `upgradeParametersImpl()` override. The conversion fixtures in `test/simpl_conversion/6_4/DBSCANFilter.json` and `test/simpl_conversion/6_5/DBSCANFilter.json` have no `init_type_index` parameter.

---

### DBSCANFilter-D5

| Field | Value |
|---|---|
| **Deviation ID** | `DBSCANFilter-D5` |
| **Filter UUID** | `763dad44-fad7-4606-808f-617867257b98` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.2.2 through v7.4.1. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | DREAM3D-NX v7.4.2 |

**Symptom:** DREAM3D-NX v7.4.2 changes the shuffle used by `SeededRandom` from DREAM3D-NX v7.2.2 through v7.4.1. The same seed can give different cluster IDs or different assignments of border points.

**Root cause:** Bug. The previous shuffle excluded the last index as a swap partner and drew each partner from the full range instead of the remaining range. It also converted floating-point draws to indices. These choices biased the permutations. The filter now uses `std::shuffle`.

**Affected users:** Users who need to reproduce a cluster-ID assignment from DREAM3D-NX v7.2.2 through v7.4.1 with `SeededRandom`. `LowDensityFirst` does not use the shuffle.

**Recommendation:** Trust SIMPLNX. Run the same seed in DREAM3D-NX v7.4.2 or later and use that output as the reference for repeatable results.

**Evidence:** PR #1702 replaced the shuffle. The source at `upstream/release/v7.4.2` calls `std::shuffle`; `upstream/release/v7.4.1` has the previous implementation.

---

### DBSCANFilter-D6

| Field | Value |
|---|---|
| **Deviation ID** | `DBSCANFilter-D6` |
| **Filter UUID** | `763dad44-fad7-4606-808f-617867257b98` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** With **Use Mask Array** enabled, SIMPLNX previously accepted a multi-component or short **Cell Mask Array** in preflight. The Direct path read the mask by flat element, while the external Scanline path rejected it during execution with `-54062`. Both paths now reject these inputs before execution: component shape other than `{1}` produces `-208`, and unequal tuple counts produce `-7587`.

**Root cause:** Bug. The mask parameter did not restrict component shape, and preflight did not compare mask and input tuple counts. Validation now applies before algorithm selection. The evidence covers the SIMPLNX correction only.

**Affected users:** Users who select a mask with multiple components or a tuple count different from the clustering array. The Direct algorithm could read unintended mask elements or access data beyond a short mask.

**Recommendation:** Select a boolean or uint8 mask DataArray with component shape `{1}` and one tuple per tuple in **Attribute Array to Cluster**. The preflight tuple-count error identifies both DataArrays and their tuple counts.

**Evidence:** PR #1766 contains the mask correction. Commit `65a3038e` includes the component-shape and tuple-count checks and the `Reject multi-component mask in preflight`, `Reject short mask in preflight` and `Reject short StringArray mask in preflight` cases in `DBSCANTest.cpp`. The source at `upstream/release/v7.4.2` lacks these checks. PR #2006 changed the StringArray case to `Reject StringArray mask before checking tuple counts`. Parameter validation now reports `-211` before preflight compares the tuple counts.

---

### DBSCANFilter-D7

| Field | Value |
|---|---|
| **Deviation ID** | `DBSCANFilter-D7` |
| **Filter UUID** | `763dad44-fad7-4606-808f-617867257b98` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | DREAM3D-NX v7.4.2 |

**Symptom:** In DREAM3D-NX v7.0.0 through v7.4.1, the `Random` parse order gave the same result on every run. It gave the same result as `SeededRandom` with the default seed.

**Root cause:** Bug. `DBSCANFilter::executeImpl` made a time-based seed and wrote it to the seed array. It then gave `k_SeedValue_Key` to the algorithm, not the generated seed. The GUI shows `k_SeedValue_Key` only for `SeededRandom`, so `Random` always used the default seed `5489`. The filter now gives the generated seed to the algorithm.

**Affected users:** Users who selected `Random` and expected a different core-grid order on each run.

**Recommendation:** Trust SIMPLNX. The current `Random` parse order agrees with the documentation; use `SeededRandom` for repeatable results.

**Evidence:** PR #1702 corrected seed forwarding. The source at `upstream/release/v7.4.2` assigns `inputValues.Seed = seed`; `upstream/release/v7.4.1` forwards the user seed.

---

### DBSCANFilter-D8

| Field | Value |
|---|---|
| **Deviation ID** | `DBSCANFilter-D8` |
| **Filter UUID** | `763dad44-fad7-4606-808f-617867257b98` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.2.2 through v7.4.1. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | DREAM3D-NX v7.4.2 |

**Symptom:** None observed. In DREAM3D-NX v7.2.2 through v7.4.1, a mask with no true values gave the correct warning `-85640`, but only by chance.

**Root cause:** Bug. When no point passed the mask, every grid bound stayed `quiet_NaN`. The algorithm then used `static_cast<usize>(NaN)` to calculate the grid dimensions, which is undefined behavior. The filter now has an explicit check that returns warning `-85640` with a message about the mask.

**Affected users:** Users whose mask has no true values. No incorrect output was found.

**Recommendation:** Trust SIMPLNX. The result no longer depends on undefined behavior.

**Evidence:** PR #1702 added the empty-mask guard, which is present at `upstream/release/v7.4.2`. `SimplnxCore::DBSCAN: Analytical Fixture F3 - All Points Masked` checks warning `-85640`, zero labels and one AttributeMatrix tuple.
