# Deviations from DREAM.3D v6.5.171: RotateSampleRefFrameFilter

Part 1 describes the differences from DREAM.3D v6.5.171: the supported-rotation guard, the corrected spacing for rotations that move all three axes, the Feature Attribute Matrix default, and axis normalization. Part 2 records four fixed SIMPLNX defects. All entries use one stable ID sequence and the filter UUID as a permanent reference.

## Part 1 — Differences from DREAM.3D v6.5.171

### RotateSampleRefFrameFilter-D1

| Field | Value |
|---|---|
| **Deviation ID** | `RotateSampleRefFrameFilter-D1` |
| **Filter UUID** | `d2451dc1-a5a1-4ac2-a64d-7991669dcffc` |
| **Status** | active |

**Symptom:** DREAM.3D v6.5.171 accepts arbitrary rotation angles. SIMPLNX returns `-6850` for rotations outside the proper signed axis permutations and `-6851` when slice-by-slice operation exchanges Z with another axis.

**Root cause:** Algorithmic choice. SIMPLNX checks the rotation block for one signed unit entry per row and column and a determinant of +1, within tolerance `1e-4`. This includes 120-degree rotations about (111), as well as principal-axis quarter turns. The slice guard also requires the Z axis to remain on Z. Arbitrary nearest-neighbor rotations can duplicate or omit source cells and introduce zero background. DREAM.3D v6.5.171 has neither guard. DREAM3D-NX v7.4.2 contains both guards.

**Affected users:** Users who request arbitrary rotations or combine a slice-axis exchange with slice-by-slice operation. `ReadH5Ebsd` calls this filter in slice-by-slice mode for recommended sample transformations and propagates its errors during import.

**Recommendation:** Trust SIMPLNX for the supported rotations. Use `Apply Transformation To Geometry` for arbitrary resampling. Disable `Use Recommended Transformations` in `ReadH5Ebsd` when the stored transform cannot use slice-by-slice operation, and apply the required transformation separately.

**Evidence:** `RotateSampleRefFrameFilter.cpp::IsLosslessGridRotation` and `preflightImpl()` implement the guards. The two rejection tests check `-6850` and `-6851`; the 120-degree fixture checks acceptance and value conservation. Tagged DREAM.3D v6.5.171 source has no equivalent validation. `vv_work:RotateSampleRefFrameFilter/results.md` records four matching principal-axis cases on 2026-07-02; the 2026-12-07 repeat matched the dimensions and all 24 values in all four cases with Clear off in both storage modes (`vv_work:RotateSampleRefFrameFilter/recheck_2026-12-07/`).

---

### RotateSampleRefFrameFilter-D4

| Field | Value |
|---|---|
| **Deviation ID** | `RotateSampleRefFrameFilter-D4` |
| **Filter UUID** | `d2451dc1-a5a1-4ac2-a64d-7991669dcffc` |
| **Status** | active |

**Symptom:** For a rotation that moves all three axes, such as 120 degrees about (111), DREAM.3D v6.5.171 gives wrong output spacing and dimensions when the input spacing is anisotropic. SIMPLNX gives the correct spacing and dimensions.

**Root cause:** Bug in DREAM.3D v6.5.171 (Known Issue KI-008), which DREAM3D-NX v7.0.0 through v7.4.2 also had. The output spacing for each axis came from the wrong source axis. The rotation R(x,y,z)=(z,x,y) on a 2×3×4 input with spacing (2,3,5) gave dimensions (7,1,5), spacing (3,5,2) and 35 cells instead of 24. SIMPLNX now classifies the transform as a grid rotation and gives each output axis the spacing and column scale of its source axis, so the result has dimensions (4,2,3) and spacing (5,2,3). Transforms that are not grid rotations keep the earlier spacing rule. The fix is in the shared `ImageRotationUtilities::CreateRotationArgs()`. It will be in the DREAM3D-NX release after v7.4.2.

**Affected users:** Users who rotate an anisotropic Image Geometry with a rotation that moves all three axes. Quarter and half turns about one principal axis, and isotropic inputs, are not affected. The four saved legacy comparison fixtures are isotropic and do not cover this case.

**Recommendation:** Trust SIMPLNX. The DREAM.3D v6.5.171 output has the wrong grid for these rotations.

**Evidence:** `anisotropic three-cycle preserves the voxel grid` checks the dimensions, spacing and every cell value in both algorithm paths on in-memory stores; both paths failed before the fix in PR #1915 (`010b34e67`). The shared-helper tests `ImageRotationUtilities: Scaled three-cycle takes spacing from the scaled source axis` and `ImageRotationUtilities: Uneven scaling keeps the classified source axis`, and `SimplnxCore::ApplyTransformationToGeometryFilter: Uneven scaling keeps the classified source axis`, check the same helper with scaling and a small shear. The four principal-axis comparison cases do not exercise this anisotropic three-cycle. The legacy source chooses each output spacing from the closest source axis to the rotated axis.

---

### RotateSampleRefFrameFilter-D5

| Field | Value |
|---|---|
| **Deviation ID** | `RotateSampleRefFrameFilter-D5` |
| **Filter UUID** | `d2451dc1-a5a1-4ac2-a64d-7991669dcffc` |
| **Status** | active |

**Symptom:** Native DREAM3D-NX pipelines clear the selected Feature Attribute Matrix by default. The output matrix keeps the source tuple shape but has no arrays. DREAM.3D v6.5.171 copied this matrix unchanged.

**Root cause:** Algorithmic choice. A lossless rotation does not change the cell Feature Ids, Feature membership or Feature sizes. Positions and directions in the sample frame, such as Centroids, bounding boxes and AxisEulerAngles, still describe the old frame. The *Clear Feature Attribute Matrix* option (default on) recreates the selected matrix with no arrays, which forces recomputation. Clearing also removes size arrays such as NumElements. No renumbering is needed because no Feature loses cells or disappears. With Clear on, preflight returns `-67441` when the selected matrix is not a direct child of the geometry, `-67442` when it is the Cell Attribute Matrix, and `-67460` when another geometry uses it as element data. Preflight warning `-4041` lists the other Attribute Matrices that are copied unchanged. A converted DREAM.3D 6.x pipeline starts with Clear off.

**Affected users:** Users of native DREAM3D-NX pipelines that use Feature data after this filter. Older native pipelines load with Clear on and need a valid Feature Attribute Matrix selection; without it, validation fails with `-203`. This error is intended. An older pipeline that does not clear the Feature Attribute Matrix keeps Feature values that no longer describe the geometry, and the error makes the user choose. A later filter that selects a cleared array fails preflight until the array is recomputed. Shipped pipelines set Clear off to keep their existing behavior. Converted DREAM.3D 6.x pipelines start with Clear off and match DREAM.3D v6.5.171 for Feature data.

**Recommendation:** Trust SIMPLNX. Select the Feature Attribute Matrix and recompute the Feature data that later filters need. If the geometry has no Feature data, or to keep the DREAM.3D v6.5.171 behavior, turn Clear off; copied position and direction values then still describe the old sample frame.

**Evidence:** Michael Jackson chose this default on 2026-10-29 and confirmed on 2026-12-08 that the error for older native pipelines is intended. PR #1913 (`098d62054`) adds the option. Ten Feature Attribute Matrix tests in `RotateSampleRefFrameTest.cpp` check both settings, the three errors and the warning; `SIMPL Backwards Compatibility` checks that conversion sets Clear off. A mutation that bypassed the Clear branch made the six Clear-on tests fail, and `Clear OFF copies Feature AM unchanged` and `SIMPL Backwards Compatibility` passed. On 2026-12-07 all four native parameters-version-1 pipelines loaded with Clear on and stopped at validation with `-203` because the input had no `Cell Feature Data` matrix. With Clear off, the current in-core and out-of-core runs matched the dimensions and all 24 values from DREAM.3D v6.5.171 in every case. See `vv_work:RotateSampleRefFrameFilter/recheck_2026-12-07/ReadMe.md`.

---

### RotateSampleRefFrameFilter-D7

| Field | Value |
|---|---|
| **Deviation ID** | `RotateSampleRefFrameFilter-D7` |
| **Filter UUID** | `d2451dc1-a5a1-4ac2-a64d-7991669dcffc` |
| **Status** | active |

**Symptom:** SIMPLNX rotates about the direction of the Axis-Angle axis, whatever its length. DREAM.3D v6.5.171 uses the axis components as entered, so an axis that is not a unit vector gives wrong output. At 90 degrees on a 4x3x2 image, axis (0,0,2) gave a 5x7x5 geometry with 4 nonzero cells, axis (0,0,1e20) crashed, and axis (0,0,0) gave a 1x1x1 geometry without an error. SIMPLNX gives the (0,0,1) result for the first two and rejects the zero axis with `-86052`.

**Root cause:** Bug in DREAM.3D v6.5.171. `RotateSampleRefFrame` passes the axis unchanged to `ax2om`, which assumes a unit axis: a component of length t enters the matrix as t and t squared, so the matrix scales the image as well as rotating it. SIMPLNX normalizes the axis before it builds the matrix, in every DREAM3D-NX release. The normalization itself failed for very large or very small axes until the release after v7.4.2 (`RotateSampleRefFrameFilter-D6`).

**Affected users:** Users who convert a DREAM.3D v6.5.171 pipeline whose rotation axis is not a unit vector. The legacy output for such a pipeline was not a rotation of the input.

**Recommendation:** Trust SIMPLNX. Check legacy results made with a non-unit axis; rerun them with the axis normalized.

**Evidence:** `RotateSampleRefFrame.cpp` at the DREAM.3D v6.5.171 tag calls `ax2om(FOrientArrayType(m_RotationAxis.x, m_RotationAxis.y, m_RotationAxis.z, rotAngle), om)` with no normalization, and `ax2om` in `OrientationTransforms.hpp` computes `res[8] = a[2] * a[2] * omc + c`. `vv_work:RotateSampleRefFrameFilter/axis_normalization_2026-12-07/ReadMe.md` records stock DREAM.3D v6.5.171 and current SIMPLNX runs (in-core and forced out-of-core, identical) for (0,0,1), (0,0,2), (0,0,1e20) and (0,0,0) at 90 degrees. `Large axis regression` and `Axis domain regression` check the SIMPLNX results for (0,0,1e20) and the zero axis.

---

## Part 2 — SIMPLNX defects and behavior changes

### RotateSampleRefFrameFilter-D2

| Field | Value |
|---|---|
| **Deviation ID** | `RotateSampleRefFrameFilter-D2` |
| **Filter UUID** | `d2451dc1-a5a1-4ac2-a64d-7991669dcffc` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | DREAM3D-NX v7.4.2 |

**Symptom:** A rotation with a nonzero input origin placed the output geometry at the wrong origin when the filter used the transform-derived origin.

**Root cause:** Bug. Preflight added the input origin to the minimum corner of the transformed bounding box. That corner already included the input origin. Preflight now assigns the corner directly, so the stored origin agrees with the geometry used for sampling. DREAM.3D v6.5.171 does not add an input origin to an absolute transformed corner and was not affected by this defect.

**Affected users:** Users with a nonzero input origin who use the transform-derived output origin. For a 3×2×1 input at (10,20,0), a 90-degree Z rotation previously stored (-12,30,0) instead of (-22,10,0).

**Recommendation:** Trust SIMPLNX in DREAM3D-NX v7.4.2 or later. The output origin now uses the transformed bounding box once.

**Evidence:** Direct inspection of every release source from `upstream/release/v7.0.0` through `upstream/release/v7.4.1` shows `origin +=` with origin-aware bounds; v7.4.2 assigns the bounds. PR #1651 (`790d9ca18`) contains the fix. `Class 1 - non-zero input origin` checks both origin modes and exact voxel values. Tagged legacy `Source/Plugins/Sampling/SamplingFilters/RotateSampleRefFrame.cpp` constructs coordinates without the input origin and calls `setOrigin(xMin, yMin, zMin)`.

---

### RotateSampleRefFrameFilter-D3

| Field | Value |
|---|---|
| **Deviation ID** | `RotateSampleRefFrameFilter-D3` |
| **Filter UUID** | `d2451dc1-a5a1-4ac2-a64d-7991669dcffc` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** Copying extra geometry children could change their names or produce an invalid destination path when a child or parent name contained the source geometry name.

**Root cause:** Bug. Preflight replaced every occurrence of the geometry name in each complete path string. For example, copying `Geom/Geom Feature Data/Geom Values` to `Geom Out` also changed both child names. `DataPath::rebase()` now changes only the source geometry path prefix, including the declared recursive paths. DREAM.3D v6.5.171 rotates its selected container in place and has no corresponding child-copy path.

**Affected users:** Users whose geometry has additional children, or parent groups, with names that contain the geometry name. The copied object names or their destination paths could change unexpectedly.

**Recommendation:** Trust SIMPLNX with the fix in the DREAM3D-NX release after v7.4.2. On affected releases, use names that do not repeat the geometry name in parent or child components.

**Evidence:** Each release source from `upstream/release/v7.0.0` through `upstream/release/v7.4.2` uses `StringUtilities::replace()` for copied paths. PR #1765 (`1986127eb`) replaces both sites with `DataPath::rebase()`. `Child names containing the geometry name are kept` checks declared paths and copied objects. Tagged DREAM.3D v6.5.171 source has no corresponding copy operation.

---

### RotateSampleRefFrameFilter-D6

| Field | Value |
|---|---|
| **Deviation ID** | `RotateSampleRefFrameFilter-D6` |
| **Filter UUID** | `d2451dc1-a5a1-4ac2-a64d-7991669dcffc` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 does not normalize the axis at all; see `RotateSampleRefFrameFilter-D7`. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** A very large or very small finite rotation axis, such as (0,0,1e20) at 90 degrees, gave a wrong rotation matrix. A zero axis gave a misleading error or an invalid matrix.

**Root cause:** Bug. The filter normalized the Axis-Angle axis in single precision without a check. The squared length of a large axis overflowed and that of a very small axis underflowed. In DREAM3D-NX v7.4.2 the rotation guard then rejected a valid rotation with `-6850`; earlier releases have no guard and rotated with the wrong matrix. SIMPLNX now validates the Axis-Angle value in preflight before the lossless-rotation check: a zero axis returns `-86052`, and the parameter check rejects a nonfinite value with `-86200`. The axis is scaled by its largest component and normalized in double precision. Matrices for ordinary axes are unchanged to within 2e-6. The Rotation Matrix representation ignores the Axis-Angle values.

**Affected users:** Users who enter an unnormalized rotation axis with very large or very small components, or a zero axis. Ordinary axes such as (0,0,1) are not affected.

**Recommendation:** Trust SIMPLNX with the fix in the DREAM3D-NX release after v7.4.2. On affected releases, enter a rotation axis with components near 1.

**Evidence:** PR #1952 (`2029b0a13`) contains the fix. `Axis domain regression`, `Large axis regression`, `Execute invalid axis preserves arrays` and `Inactive axis-angle values` check the errors, the large-axis result and the inactive values. The shared-helper tests `ImageRotationUtilities: Scaled axis regression`, `ImageRotationUtilities: Axis-angle input validation` and `ImageRotationUtilities: Ordinary angle compatibility` check the helper. `upstream/release/v7.0.0` normalizes with `MatrixMath::Normalize3x1<float32>`, and `upstream/release/v7.4.2` normalizes with `FloatVec3::normalize()`.

---

### RotateSampleRefFrameFilter-D8

| Field | Value |
|---|---|
| **Deviation ID** | `RotateSampleRefFrameFilter-D8` |
| **Filter UUID** | `d2451dc1-a5a1-4ac2-a64d-7991669dcffc` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** The output Image Geometry reported Micrometer even when the input used another length unit.

**Root cause:** Bug. The filter omitted the input unit when it created the rotated geometry. The creation action applied its default unit of Micrometer.

**Affected users:** Users who interpret rotated coordinates or spacing using the output geometry unit.

**Recommendation:** Interpret affected results using the original input unit. The correction preserves that unit without rescaling coordinates.

**Evidence:** In each release from DREAM3D-NX v7.0.0 through v7.4.2, `RotateSampleRefFrameFilter.cpp` omits the unit argument to `CreateImageGeometryAction`. Its constructor defaults to Micrometer and its apply method sets the geometry unit. PR #2009 passes `selectedImageGeom.getUnits()`. The test `Class 1 - anisotropic spacing permutes with the axes` sets the input to Millimeter and checks the output unit.
