# Deviations from DREAM.3D v6.5.171: ConvertOrientationsFilter

Part 1 lists the differences from DREAM.3D v6.5.171. D1 is retired; D2 through D6 are active. The shared ID sequence is `ConvertOrientationsFilter-D<N>`, and the Filter UUID is the permanent cross-reference anchor.

The filter dispatch is a rewrite. The shared representations retain their conversion roles; D2 through D5 define the input, capability, validation, and Euler-normalization differences. D6 records a library defect at the 180-degree boundary of the Cubochoric conversion. The test source checks all 56 cross-type pairs against EbsdLib reference values and independently checks the stereographic formula.

---

## Part 1 — Differences from DREAM.3D v6.5.171

### ConvertOrientationsFilter-D1

| Field | Value |
|---|---|
| **Deviation ID** | `ConvertOrientationsFilter-D1` |
| **Filter UUID** | `501e54e6-a66f-4eeb-ae37-00e649c00d4b` |
| **Status** | retired 2026-09-17 |

**Symptom:** The claimed maximum difference of `1.78e-6` did not compare against DREAM.3D v6.5.171. The legacy output came from a local proof version.

**Root cause:** Library. The comparison used the wrong legacy application. The official DREAM.3D v6.5.171 comparison on 2026-09-17 gives identical components for all six shared Euler-input conversions on the original 45°/30°/60° tuple and on 1,288 interior tuples. Both DREAM3D-NX v7.4.1 and v7.4.2 match. These results do not establish a library precision difference.

**Affected users:** None for the claimed precision difference on these fixtures. The Euler-boundary defect is documented separately in D5.

**Recommendation:** Either application gives identical results on the tested interior fixtures. Do not use the withdrawn `1.78e-6` value as a tolerance bound for other orientations or representation pairs.

**Evidence:** `vv_work:ConvertOrientationsFilter/ReadMe.md` identifies the official `PipelineRunner 1.2.828` and withdraws the earlier result. `vv_work:ConvertOrientationsFilter/results/proof_matrix.json` and `vv_work:ConvertOrientationsFilter/results/proof_matrix.md` record zero differing components for all six interior conversions. On 2026-12-07 both storage modes reproduced the four v7.4.2 release outputs (`vv_work:ConvertOrientationsFilter/recheck_2026-12-07/`).

---

### ConvertOrientationsFilter-D2

| Field | Value |
|---|---|
| **Deviation ID** | `ConvertOrientationsFilter-D2` |
| **Filter UUID** | `501e54e6-a66f-4eeb-ae37-00e649c00d4b` |
| **Status** | active |

**Symptom:** SIMPLNX rejects float64 orientation arrays that DREAM.3D v6.5.171 accepts.

**Root cause:** Algorithmic choice. DREAM.3D selects `generateRepresentation<float>` or `generateRepresentation<double>` from the input type. SIMPLNX restricts `ArraySelectionParameter` to `DataType::float32` and converts float32 tuples.

**Affected users:** Users whose input orientation arrays use float64.

**Recommendation:** Trust SIMPLNX for float32 input. Convert float64 input to float32 only when that precision meets the application requirements; DREAM.3D v6.5.171 retains float64 conversion support.

**Evidence:** The DREAM.3D v6.5.171 source `Source/Plugins/OrientationAnalysis/OrientationAnalysisFilters/ConvertOrientations.cpp` contains both conversion types. `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/ConvertOrientationsFilter.cpp` accepts only float32. Every inspected DREAM3D-NX release from v7.0.0 through v7.4.2 has that restriction.

---

### ConvertOrientationsFilter-D3

| Field | Value |
|---|---|
| **Deviation ID** | `ConvertOrientationsFilter-D3` |
| **Filter UUID** | `501e54e6-a66f-4eeb-ae37-00e649c00d4b` |
| **Status** | active |

**Symptom:** SIMPLNX offers Stereographic as input and output type 7; DREAM.3D v6.5.171 does not.

**Root cause:** Algorithmic choice. DREAM.3D creates seven converter classes. SIMPLNX dispatches eight representations, including Stereographic.

**Affected users:** Users who select Stereographic. DREAM.3D v6.5.171 has no equivalent conversion path.

**Recommendation:** Trust SIMPLNX. `Stereographic closed form (Class 1)` checks Quaternion-to-Stereographic values from `(qx,qy,qz)/(1+qw)`; the dispatch matrix checks the other Stereographic pairs against EbsdLib reference values.

**Evidence:** The seven legacy converters are in `Source/Plugins/OrientationAnalysis/OrientationAnalysisFilters/ConvertOrientations.cpp`. The eight current dispatch groups are in `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/Algorithms/ConvertOrientations.cpp`; the checks are in `src/Plugins/OrientationAnalysis/test/ConvertOrientationsTest.cpp`.

---

### ConvertOrientationsFilter-D4

| Field | Value |
|---|---|
| **Deviation ID** | `ConvertOrientationsFilter-D4` |
| **Filter UUID** | `501e54e6-a66f-4eeb-ae37-00e649c00d4b` |
| **Status** | active |

**Symptom:** Invalid inputs return different error codes in SIMPLNX and DREAM.3D v6.5.171.

**Root cause:** Algorithmic choice. SIMPLNX returns `-67005` for equal representation types and `-67004` for an incorrect component count. DREAM.3D uses `-1000` and `-1006`. SIMPLNX delegates out-of-range type indices to `ChoicesParameter`; DREAM.3D uses `-1001` and `-1002` for input and output indices. SIMPLNX validates the input component shape with `ArraySelectionParameter`: a shape that is not equivalent to `{3}`, `{4}` or `{9}` returns parameter error `-208`.

**Affected users:** Scripts and tests that match numeric error codes from DREAM.3D v6.5.171.

**Recommendation:** Trust SIMPLNX. Update numeric error checks to the SIMPLNX codes; both applications reject equal types, out-of-range indices, and incorrect component counts.

**Evidence:** Compare DREAM.3D v6.5.171 `ConvertOrientations::dataCheck()` with current `ConvertOrientationsFilter::preflightImpl()`. `Invalid preflight` checks the index and component-count errors; `Equal Representations` checks all eight equal-type choices; `Unsupported component shapes` checks `-208`. `Equivalent component shapes` checks that Euler arrays with shapes `{1, 3}` and `{3, 1}` pass preflight and execute with nine output components. The legacy converter returns `-1004` when it produces no output array. SIMPLNX writes converted tuples directly to the output store and propagates store I/O errors.

---

### ConvertOrientationsFilter-D5

| Field | Value |
|---|---|
| **Deviation ID** | `ConvertOrientationsFilter-D5` |
| **Filter UUID** | `501e54e6-a66f-4eeb-ae37-00e649c00d4b` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.0 changed the converted orientation through Euler normalization. DREAM.3D v6.5.171 was affected and also changed the stored input. |
| **Fixed in** | DREAM3D-NX v7.4.1 |

**Symptom:** Euler normalization can change the represented rotation for negative angles, out-of-range `Phi`, or float32 `Phi = pi`. DREAM.3D v6.5.171 also overwrites the stored Euler tuple.

**Root cause:** Bug. DREAM.3D calls `EulerConverter::sanityCheckInputData()` before conversion. It applies modulo `2*pi`, `pi`, and `2*pi`, then changes negative values to positive values. These operations do not preserve every rotation. The float32 value of `pi` exceeds the double modulo constant, so the middle angle can wrap to nearly zero. DREAM3D-NX v7.0.0 through v7.4.0 apply the same normalization to a local tuple, without changing the stored array. DREAM3D-NX v7.4.1 and later omit this normalization and convert the supplied tuple.

**Affected users:** Users with these Euler inputs in the affected releases. Changed rotations can alter downstream orientation analysis. On the comparison matrix, DREAM.3D v6.5.171 changed 143 of 1,288 stored tuples at the float32 `Phi = pi` boundary.

**Recommendation:** Trust SIMPLNX. Use DREAM3D-NX v7.4.1 or later, which preserves the input and omits the lossy normalization. Recalculate outputs produced from affected Euler tuples in earlier releases.

**Evidence:** The DREAM.3D v6.5.171 source `Source/OrientationLib/OrientationMath/OrientationConverter.hpp` applies `EulerSanityCheck` to the stored input. Source on every `upstream/release/v7.0.0` through `upstream/release/v7.4.0` calls `m_CheckFunc(input.data())` after copying a tuple in `src/Plugins/OrientationAnalysis/src/OrientationAnalysis/Filters/ConvertOrientationsFilter.cpp`. The v7.4.1 and v7.4.2 algorithm sources call `inputInstance.to##TO_REP()` without that check. The 2026-09-17 artifacts `vv_work:ConvertOrientationsFilter/results/proof_matrix.json`, `vv_work:ConvertOrientationsFilter/results/proof_matrix.md`, and `vv_work:ConvertOrientationsFilter/LegacyPatch.md` isolate the legacy normalization with a local proof version. For `(-0.75, 4.0, 7.0)`, removing the normalization preserves the input and brings all six outputs within `1.2e-7` of DREAM3D-NX v7.4.2. On the boundary matrix, corrected orientation matrices agree within `5.96e-8` and quaternions are identical; raw Rodrigues and Cubochoric representations still differ at the 180-degree singularity. The `d5` and `valid_matrix` rechecks cover the negative-angle and `Phi = pi` inputs. On 2026-12-07 both storage modes reproduced the four v7.4.2 release outputs (`vv_work:ConvertOrientationsFilter/recheck_2026-12-07/`).

---

### ConvertOrientationsFilter-D6

| Field | Value |
|---|---|
| **Deviation ID** | `ConvertOrientationsFilter-D6` |
| **Filter UUID** | `501e54e6-a66f-4eeb-ae37-00e649c00d4b` |
| **Status** | active |
| **Affected released versions** | Every DREAM3D-NX release through v7.4.2 (EbsdLib 1.0.35 through 3.1.5). DREAM.3D v6.5.171 is affected. |
| **Fixed in** | EbsdLib PR #92 (commit `4a514ea`). Not in EbsdLib 3.1.5, the version `vcpkg.json` requires; it needs a later EbsdLib release. |

**Symptom:** Converting a rotation by `pi` (180 degrees) to Cubochoric can return `(0, 0, 0)`, the identity rotation, without an error. It affects Quaternion, Axis-Angle, Homochoric and Euler input; Euler input is affected when `Phi` is at or near `pi`. With the fixed EbsdLib, SIMPLNX returns a correct Cubochoric point for every tested input; DREAM.3D v6.5.171 returns the identity for 10% to 58% of them. Cubochoric input is not affected in this filter.

**Root cause:** Bug in the library. A rotation by `pi` maps to the surface of the homochoric ball of radius `R1 = (3*pi/4)^(1/3)`, and that surface maps to the faces of the cubochoric cube. `ModifiedLambertProjection3D::LambertBallToCube` rejects any point with `rs > R1`, with no tolerance. When rounding puts a surface point slightly outside the ball, it sets `ierr = -1` and returns `(0, 0, 0)`; the caller ignores `ierr`. DREAM.3D v6.5.171 has the same check in `Source/OrientationLib/Utilities/ModifiedLambertProjection3D.hpp`. EbsdLib commit `4a514ea` accepts points within `max(1e-8, 16 * epsilon)` of the value type outside the ball and moves them back onto the surface; points farther out are still rejected. The commit applies the same tolerance to the cube faces in `LambertCubeToBall`, where the old `1e-8` was smaller than one float32 rounding step. That half does not change this filter: `float32(ap/2)` is `4.5e-8` below `ap/2`, so no stored float32 point on a cube face exceeds the old tolerance.

**Affected users:** Users who convert rotations by `pi`, or Euler data with `Phi` near `pi`, to Cubochoric. On uniformly random orientations the two applications give identical output. The identity results also break round trips: Cubochoric output converted back to Quaternion returns the identity for the same tuples.

**Recommendation:** Trust SIMPLNX once it uses an EbsdLib release that contains commit `4a514ea`. Until then both applications can return the identity rotation for these inputs: check Cubochoric output for `(0, 0, 0)` tuples whose input is not the identity rotation.

**Evidence:** `vv_work:ConvertOrientationsFilter/d6_pi_boundary_2026-12-10/` compares official DREAM.3D v6.5.171 (`PipelineRunner` banner and output attribute `1.2.828.f45085c83`) with `nxrunner` built on 2026-12-10 from simplnx `42ea71773` and EbsdLib `4a514ea`. Both read one legacy-format input of 10,000 float32 tuples per case. Every output is mapped back to a rotation in float64 and compared with the rotation of the stored input; a tuple is wrong when the misorientation exceeds 1 degree.

| Conversion (10,000 tuples) | DREAM.3D v6.5.171 wrong | SIMPLNX wrong |
|---|---|---|
| Quaternion `{n, 0}` -> Cubochoric | 3,783 | 0 |
| Axis-Angle `{n, float32(pi)}` -> Cubochoric | 1,988 | 0 |
| Homochoric on the ball surface -> Cubochoric | 5,770 | 0 |
| Euler, `Phi` in `[pi - 1e-6, pi)` -> Cubochoric | 1,054 | 0 |
| Cubochoric on a cube face -> Quaternion and -> Euler | 0 | 0 |
| Uniformly random Quaternion -> Cubochoric | 0 | 0 |

Every wrong DREAM.3D tuple is `(0, 0, 0)`, 180 degrees from the input rotation. Both applications left every input array unchanged; the Euler case keeps `Phi` below `pi`, so D5 does not apply to it. On the random control the outputs are bit-identical; both carry the same float32 Cubochoric rounding of up to 0.07 degrees. Some correct outputs also differ because a rotation by `pi` has two Cubochoric points on opposite faces. EbsdLib commit `4a514ea` adds tests that fail before the fix and pass with it: `LambertBallToCube_JustOutsideSurface`, `LambertBallToCube_JustOutsideSurface_Float` and `LambertBallToCube_BeyondTolerance` in `Source/Test/ModifiedLambertProjection3DTest.cpp`, and `RotationByPi_CubochoricRoundTrip_Double` and `RotationByPi_CubochoricRoundTrip_Float` in `Source/Test/OrientationTransformationTest.cpp`. With the fix, all 526 OrientationAnalysis tests pass. The `results/proof_matrix.md` note that "Rodrigues and Cubochoric representations still differ at the 180-degree singularity" covers the same Cubochoric cases.
