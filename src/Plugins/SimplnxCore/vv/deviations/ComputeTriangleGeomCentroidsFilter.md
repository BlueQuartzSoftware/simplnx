# Deviations from DREAM.3D v6.5.171: ComputeTriangleGeomCentroidsFilter

Part 1 records differences from `FindTriangleGeomCentroids` in the SurfaceMeshing plugin. Part 2 records fixed SIMPLNX defects. Both parts use one stable ID sequence.

## Part 1 — Differences from DREAM.3D v6.5.171

### ComputeTriangleGeomCentroidsFilter-D1

| Field | Value |
|---|---|
| **Deviation ID** | `ComputeTriangleGeomCentroidsFilter-D1` |
| **Filter UUID** | `074c0523-ab7a-4097-b0c3-c4dcbfb9a05e` |
| **Status** | active |

**Symptom:** SIMPLNX offers an `Is Periodic` option that DREAM.3D v6.5.171 does not provide.

**Root cause:** Algorithmic choice. Both filters calculate the arithmetic mean of each feature's unique vertices. SIMPLNX can also adjust an axis when a feature touches both opposing geometry faces. It calculates a minimum-image mean around the largest empty gap in the vertex coordinates. If the largest gaps tie, it keeps the arithmetic mean. The option defaults to false.

**Affected users:** Users who enable `Is Periodic` for a surface mesh that wraps across domain boundaries.

**Recommendation:** Trust SIMPLNX. The analytical fixture checks symmetric wrapping, asymmetric wrapping, and the tied-gap fallback. DREAM.3D v6.5.171 has no periodic output for comparison.

**Evidence:** The DREAM.3D `v6.5.171` source at `Source/Plugins/SurfaceMeshing/SurfaceMeshingFilters/FindTriangleGeomCentroids.cpp` has no periodic parameter or adjustment. `Periodic Minimum-Image Oracle` in `src/Plugins/SimplnxCore/test/ComputeTriangleGeomCentroidsTest.cpp` checks both settings against literal centroid values.

---

### ComputeTriangleGeomCentroidsFilter-D2

| Field | Value |
|---|---|
| **Deviation ID** | `ComputeTriangleGeomCentroidsFilter-D2` |
| **Filter UUID** | `074c0523-ab7a-4097-b0c3-c4dcbfb9a05e` |
| **Status** | active |

**Symptom:** SIMPLNX grows an undersized feature Attribute Matrix. DREAM.3D v6.5.171 reports `-99500` for a positive face label greater than the matrix tuple count; a label equal to that count receives no centroid.

**Root cause:** Algorithmic choice. With N feature tuples, DREAM.3D v6.5.171 allocates N + 1 vertex sets and rejects labels at least N + 1. It calculates centroids only for indices below N. Thus label N enters a set but has no output tuple. SIMPLNX grows the matrix to `maxFeatureId + 1` tuples before gathering vertices and returns an error if resizing fails.

**Affected users:** Users with a positive face label greater than or equal to the feature-matrix tuple count.

**Recommendation:** Trust SIMPLNX. It provides an output tuple for each positive label. Add a separate size check if a pipeline requires rejection of an undersized matrix.

**Evidence:** DREAM.3D tag `v6.5.171`, `Source/Plugins/SurfaceMeshing/SurfaceMeshingFilters/FindTriangleGeomCentroids.cpp`, contains the N + 1 guard and the N-bound output loop. Current `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/Algorithms/ComputeTriangleGeomCentroids.cpp` contains the resize and error propagation. No current fixture requires the feature matrix to grow.

---

### ComputeTriangleGeomCentroidsFilter-D5

| Field | Value |
|---|---|
| **Deviation ID** | `ComputeTriangleGeomCentroidsFilter-D5` |
| **Filter UUID** | `074c0523-ab7a-4097-b0c3-c4dcbfb9a05e` |
| **Status** | active |

**Symptom:** SIMPLNX rejects empty Face Labels with `-12903` and any nonempty label array with a tuple count different from the face count with `-12902`.

**Root cause:** Bug. DREAM.3D v6.5.171 collects the triangle and label arrays but never compares their lengths. Its loop reads two labels per triangle, so a short array causes an out-of-bounds read and surplus tuples are ignored. With zero faces and zero labels, the loop skips all faces and leaves the initialized centroids at zero. SIMPLNX checks both counts during preflight.

**Affected users:** Users with an empty mesh or a Face Labels array that does not contain one tuple per face.

**Recommendation:** Trust SIMPLNX. Supply a nonempty mesh and one pair of labels for each triangle.

**Evidence:** DREAM.3D v6.5.171, `Source/Plugins/SurfaceMeshing/SurfaceMeshingFilters/FindTriangleGeomCentroids.cpp:117-146,174-199,211-226`, reads two labels per triangle without comparing the label count with the face count. SIMPL commit `0afaa6854`, `Source/SIMPLib/DataContainers/AttributeMatrix.h:527-549`, checks only that the labels match the tuple count of their own AttributeMatrix, so a face matrix with the wrong tuple count passes. DREAM3D-NX v7.0.0 through v7.4.2 also omit the face-count check in `ComputeTriangleGeomCentroidsFilter.cpp`, and from v7.2.1 `ComputeTriangleGeomCentroids.cpp` dereferences the end of an empty maximum-label scan. Commit `cf6ce721c` adds the fix. `Face Labels Tuple Count` checks seven and nine label tuples for eight faces. `Empty Face Labels` checks -12903.

---

### ComputeTriangleGeomCentroidsFilter-D7

| Field | Value |
|---|---|
| **Deviation ID** | `ComputeTriangleGeomCentroidsFilter-D7` |
| **Filter UUID** | `074c0523-ab7a-4097-b0c3-c4dcbfb9a05e` |
| **Status** | active |

**Symptom:** The arithmetic centroid of a feature with large coordinate offsets can differ from the DREAM.3D v6.5.171 result.

**Root cause:** Precision. DREAM.3D v6.5.171 adds each unique vertex directly into a float32 centroid component and divides the rounded sum by the vertex count. Repeated additions can lose coordinate increments. SIMPLNX sums and divides in float64, then rounds each mean once for float32 output.

**Affected users:** Users averaging many unique vertices or coordinates with large offsets.

**Recommendation:** Trust SIMPLNX. The analytical fixture checks the correctly rounded mean of the input coordinates.

**Evidence:** DREAM.3D v6.5.171, `Source/Plugins/SurfaceMeshing/SurfaceMeshingFilters/FindTriangleGeomCentroids.cpp:138-145,193-204,211-226`. The affected DREAM3D-NX releases span v7.0.0 through v7.4.2. ComputeTriangleGeomCentroids.cpp adds each coordinate directly into float32 output in all ten releases. Commit `cf6ce721c` adds the fix. `Large Coordinate Analytical Mean` checks the exact float32 centroid (100000000, -100000000, 64) for 3,000 vertices. The archive comparison allows 0.05 absolute error for the stored float32 sums. The largest reference difference is 0.04154 at feature 518, X.

---

## Part 2 — SIMPLNX defects and behavior changes

### ComputeTriangleGeomCentroidsFilter-D3

| Field | Value |
|---|---|
| **Deviation ID** | `ComputeTriangleGeomCentroidsFilter-D3` |
| **Filter UUID** | `074c0523-ab7a-4097-b0c3-c4dcbfb9a05e` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.2.1 through v7.4.2. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** Periodic adjustment could give an incorrect centroid outside the geometry bounds.

**Root cause:** Bug. The adjustment added half the domain length to the arithmetic mean without considering the vertex distribution. On X in [0,4], vertices at `{0,3,3.5,4}` gave 4.625 instead of 3.625. The filter now uses the largest-empty-gap minimum-image mean and maps the result into the domain. Equal largest gaps select the arithmetic mean.

**Affected users:** Users who enable `Is Periodic` for features that touch both opposing faces on an axis. DREAM3D-NX v7.0.0 through v7.2.0 and DREAM.3D v6.5.171 have no periodic path.

**Recommendation:** Use the DREAM3D-NX release after v7.4.2 for periodic centroids. Disabling periodic mode avoids this adjustment but gives the ordinary arithmetic mean.

**Evidence:** All release sources from `upstream/release/v7.2.1` through `upstream/release/v7.4.2` add the constant offset in `src/simplnx/Utilities/GeometryHelpers.cpp`. PR #1670 (`4a7b71e5f`) replaces it with `PeriodicMean1D`. The `Periodic Minimum-Image Oracle` test checks F3 = `(3.625,3,0)` and geometry bounds; all pass in CI at `419f9db35`.

---

### ComputeTriangleGeomCentroidsFilter-D4

| Field | Value |
|---|---|
| **Deviation ID** | `ComputeTriangleGeomCentroidsFilter-D4` |
| **Filter UUID** | `074c0523-ab7a-4097-b0c3-c4dcbfb9a05e` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.2.1 through v7.4.2. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** Periodic adjustment could stop with `std::bad_function_call` when no message callback was installed.

**Root cause:** Bug. After periodic adjustment, the algorithm invoked `m_MessageHandler.m_Callback` directly. An empty callback throws. The filter now uses `sendMessage`, which checks the callback before invoking it.

**Affected users:** API users who execute periodic adjustment without a message callback. DREAM3D-NX v7.0.0 through v7.2.0 and DREAM.3D v6.5.171 have no periodic path.

**Recommendation:** Use the DREAM3D-NX release after v7.4.2. In affected releases, install a message callback to avoid this exception; this does not correct D3.

**Evidence:** `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/Algorithms/ComputeTriangleGeomCentroids.cpp` directly invokes the callback in all release sources from `upstream/release/v7.2.1` through `upstream/release/v7.4.2`. PR #1670 (`4a7b71e5f`) adds the guarded call. `Periodic Minimum-Image Oracle` executes with no callback argument and verifies successful output; all pass in CI at `419f9db35`.

---

### ComputeTriangleGeomCentroidsFilter-D6

| Field | Value |
|---|---|
| **Deviation ID** | `ComputeTriangleGeomCentroidsFilter-D6` |
| **Filter UUID** | `074c0523-ab7a-4097-b0c3-c4dcbfb9a05e` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.2.1 through v7.4.2. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** A mesh whose largest face label is below -1 can trigger an excessive feature-matrix resize.

**Root cause:** Bug. The affected releases add one to the largest signed label and compare the result with an unsigned tuple count. A negative result converts to a large unsigned size. DREAM.3D v6.5.171 ignores nonpositive labels and leaves the initialized centroids at zero. SIMPLNX now resizes only for a positive maximum and calculates the required size in 64 bits.

**Affected users:** Users whose face labels are all below -1.

**Recommendation:** Trust SIMPLNX. A mesh without positive labels contributes no vertices and needs no additional feature tuples.

**Evidence:** DREAM.3D v6.5.171, `Source/Plugins/SurfaceMeshing/SurfaceMeshingFilters/FindTriangleGeomCentroids.cpp:138-145,180-204,211-227`. The affected DREAM3D-NX releases span v7.2.1 through v7.4.2. ComputeTriangleGeomCentroids.cpp has no resize through v7.2.0. PR #1280 (799abb740, merged 2025-04-24) introduced the signed-to-unsigned comparison present in all five releases from v7.2.1 through v7.4.2. Commit `cf6ce721c` adds the fix. `Nonpositive Face Labels` checks that uniform labels of -2, INT32_MIN, -1 and 0 preserve five tuples with zero centroids in both periodic modes.
