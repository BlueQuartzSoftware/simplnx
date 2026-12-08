# V&V Report: RotateSampleRefFrameFilter

|        |              |
|--------|--------------|
| Plugin | SimplnxCore |
| SIMPLNX UUID | `d2451dc1-a5a1-4ac2-a64d-7991669dcffc` |
| SIMPLNX Human Name | Rotate Sample Reference Frame |
| DREAM.3D v6.5.171 equivalent | `RotateSampleRefFrame` (Sampling plugin, SIMPL UUID `e25d9b4c-2b37-578c-b1de-cf7032b5ef19`) |
| Verified commit | *<filled at SBIR deliverable assembly>* |
| Status | READY FOR REVIEW |
| Sign-off | Michael Jackson, 2026-07-02; second engineer: Nathan Young, 2026-07-08 |

## At a glance

| Aspect | Current state |
|--------|---------------|
| Algorithm Relationship | Rewrite of `RotateSampleRefFrame` in DREAM.3D v6.5.171. SIMPLNX uses shared affine transformation utilities, restricts rotations to proper signed axis permutations and can clear the Feature Attribute Matrix. |
| Oracle (confirmed) | Class 1 analytical permutations, geometry values and Feature Attribute Matrix contents, with Class 4 value conservation and composition checks. Ten rotation cases and ten Feature Attribute Matrix cases in `test/RotateSampleRefFrameTest.cpp` encode these checks; all passed in both builds. |
| Code paths enumerated | 32 of 47 exercised. The hidden HDF5 case covers disk-backed rotation. Gaps include defensive guards, native pipeline migration, cancellation and I/O failures. |
| Tests today | 29 test cases: 10 positive rotation cases, 2 rotation rejection cases, 4 axis-angle input cases, 10 Feature Attribute Matrix cases, 1 conversion case, 1 child-name regression and 1 hidden HDF5 case. |
| Exemplar archive | None. Inline analytical expectations replace the retired `Rotate_Sample_Ref_Frame_Test_v2.tar.gz` and `Rotate_Sample_Ref_Frame_Test_v3.tar.gz` archives. |
| Legacy comparison | Run on 2026-12-07. With Clear Feature Attribute Matrix off, all four principal-axis rotations match DREAM.3D v6.5.171 bit for bit in dimensions and all 24 cell values, in-core and out-of-core. The saved version 1 pipelines stop with `-203` (RotateSampleRefFrameFilter-D5). |
| Bug flags | None. |
| V&V phase | READY FOR REVIEW. The comparison and both test builds passed with the recorded settings. The four native version 1 pipelines stop with `-203` as intended (D5). The changes since sign-off require second-engineer review. |

## Summary

`RotateSampleRefFrameFilter` rotates Image Geometry cell data by nearest-neighbor sampling and supports whole-volume or slice-by-slice operation. Class 1 permutations, geometry values and Feature Attribute Matrix contents, with Class 4 conservation and composition checks, verify the supported rotations. The record covers five fixed defects, including loss of the input geometry unit. The four principal-axis comparison cases match DREAM.3D v6.5.171 with Clear off.

## Algorithm Relationship

*Classification:* Rewrite

*Evidence:* `src/Plugins/SimplnxCore/src/SimplnxCore/SimplnxCoreLegacyUUIDMapping.hpp` maps the legacy UUID to this filter; shared Eigen affine transforms and origin-aware cell-center sampling replace the legacy matrix kernel and truncated source indices.

## Oracle

*Class:* 1 (Analytical), with 4 (Invariant).

*Applied:* Hand-derived permutations specify voxel order, dimensions, spacing and origin; value conservation and full-circle composition check the remaining positive fixtures. For the Feature Attribute Matrix, a 2×2×1 image with Feature Ids {1,1,3,3} and a Feature matrix of shape {2,2} with three children is rotated 180 degrees about Z. The hand-computed result is Feature Ids {3,3,1,1}, an empty matrix of shape {2,2} with Clear on, an exact copy of all three children with Clear off, and an unchanged Ensemble matrix in both modes.

*Encoded:* `src/Plugins/SimplnxCore/test/RotateSampleRefFrameTest.cpp::SimplnxCore::RotateSampleRefFrame: Class 1 - 180 about Z reverses a slice` and nine companion cases include 18 principal-axis rotation variants, three chirality fixtures and an anisotropic three-axis rotation. `SimplnxCore::RotateSampleRefFrame: Clear ON execute` and nine companion cases encode the Feature Attribute Matrix oracle. All passed in both builds.

*Second-engineer review:* Michael Jackson, 2026-07-16 (technical authority).

## Bugs found and fixed

All defects in this table are fixed. DREAM3D-NX v7.4.2 contains the fix for `RotateSampleRefFrameFilter-D2`. The fixes for `RotateSampleRefFrameFilter-D3`, `RotateSampleRefFrameFilter-D4`, `RotateSampleRefFrameFilter-D6` and `RotateSampleRefFrameFilter-D8` will be in the DREAM3D-NX release after v7.4.2.

| Deviation | Defect | Affected released versions | Resolution |
|-----------|--------|----------------------------|------------|
| `RotateSampleRefFrameFilter-D2` | The transform-derived output origin counted the nonzero input origin twice. | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. | The output origin equals the absolute minimum corner of the transformed bounding box. |
| `RotateSampleRefFrameFilter-D3` | Copying geometry children replaced the geometry name inside child names and parent paths. | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was not affected. | Copy actions replace only the source geometry path prefix and preserve child names. |
| `RotateSampleRefFrameFilter-D4` | A rotation that moves all three axes, such as 120 degrees about (111), took each output spacing from the wrong source axis. Anisotropic output spacing and dimensions were wrong. | DREAM.3D v6.5.171; DREAM3D-NX v7.0.0 through v7.4.2. | Each output axis takes the spacing of the source axis that the rotation maps onto it. Spacing (2,3,5) becomes (5,2,3). |
| `RotateSampleRefFrameFilter-D6` | A very large or very small finite rotation axis, such as (0,0,1e20), gave a wrong rotation matrix. | DREAM3D-NX v7.0.0 through v7.4.2. | The axis is scaled and normalized in double precision. A zero axis returns `-86052` in preflight. |
| `RotateSampleRefFrameFilter-D8` | The output geometry used Micrometer regardless of the input length unit. | DREAM3D-NX v7.0.0 through v7.4.2. | The output geometry inherits the input unit. |

## Code path coverage

32 of 47 paths exercised. Each uncovered row states the gap.

Source: `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/RotateSampleRefFrameFilter.cpp` (464 lines); `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/Algorithms/RotateSampleRefFrame.cpp` (110 lines); `src/simplnx/Utilities/ImageRotationUtilities.hpp` (1376 lines); `src/simplnx/Utilities/ImageRotationUtilities.cpp` (383 lines).

Test names below omit the `SimplnxCore::RotateSampleRefFrame: ` and `SimplnxCore::RotateSampleRefFrameFilter: ` prefixes. Rows 18, 19 and 47 distinguish the resident slab path, the disk-backed page path and forced page access on resident arrays.

| # | Phase | Path | Test case |
|---|-------|------|-----------|
| 1 | Preflight | Accept a proper signed axis permutation | `accepts 120-degree rotation about (111)`; `Class 1/4 - principal-90 rotations are lossless permutations` |
| 2 | Preflight | Reject a matrix entry outside the allowed tolerance with `-6850` | `rejects non-principal-90 rotations`, two axis-angle cases and one matrix case |
| 3 | Preflight | Reject a matrix without exactly one signed unit entry in each row and column | *Not directly tested. No fixture supplies a degenerate matrix with only zero and signed unit entries.* |
| 4 | Preflight | Reject a reflection with determinant -1 | *Not directly tested. No fixture supplies a reflection matrix.* |
| 5 | Preflight | Reject slice-by-slice rotation that exchanges Z with another axis with `-6851` | `rejects slice-by-slice with a slice-reordering rotation` |
| 6 | Transform | Construct the matrix from axis-angle parameters | `Class 1 - exact 90-degree permutation pins chirality`, X, Y and Z |
| 7 | Transform | Read the supplied rotation matrix | `Class 1 - 180 about Z reverses a slice`; `Class 1/4 - principal-90 rotations are lossless permutations`, matrix variants |
| 8 | Sampling | Inverse-map cell centers for a whole-volume rotation | `Class 1 - exact 90-degree permutation pins chirality`; `Class 4 - full-circle composition is identity` |
| 9 | Sampling | Keep source Z equal to output Z in slice-by-slice mode | `slice-by-slice 180 about Y is a lossless per-slice flip`, value conservation and different results from whole-volume mode |
| 10 | Geometry | Keep the input origin | `Class 1 - non-zero input origin`, keep-origin section |
| 11 | Geometry | Use the transformed bounding-box origin | `Class 1 - non-zero input origin`, expects (-22,10,0) and exact voxel values |
| 12 | Geometry | Create output at a separate geometry path | `Class 1 - 180 about Z reverses a slice` |
| 13 | Geometry | Replace the input geometry through deferred rename and delete actions | `Clear ON in place`: the empty Feature matrix stays at the input geometry path, and no temporary geometry remains |
| 14 | Copy | Copy an additional group and declare its descendant paths | `Child names containing the geometry name are kept`, declared paths and copied objects |
| 15 | Copy | Copy an additional non-group child | *Not directly tested. The child-name fixture adds an AttributeMatrix, not a direct array child.* |
| 16 | Copy | No extra geometry children require copying | `Class 1 - 180 about Z reverses a slice` |
| 17 | Preflight | Warn `-4041` that copied Attribute Matrices other than the Cell Attribute Matrix are unchanged | `Preflight warns for unchanged Attribute Matrices`: lists the Ensemble path, excludes the cleared Feature matrix, and gives no warning for a geometry with only its Cell Attribute Matrix; `Clear OFF copies Feature AM unchanged` |
| 18 | Storage | Run resident array tasks in parallel. Read source slabs, reuse overlapping slices and write output slices | `Class 1/4 - principal-90 rotations are lossless permutations`; `Class 4 - full-circle composition is identity` |
| 19 | Storage | Use bounded source pages and serialize array tasks | `real HDF5 1MiB-page permutation oracle` in `SimplnxCoreOocStoreContracts`. Checks every value in both slice modes. |
| 20 | Sampling | A mapped coordinate is outside the source geometry; retain zero fill | *Not directly tested. Current fixtures map all output cell centers inside the source.* |
| 21 | Sampling | A whole output slice is outside the source; write zeros | *Not directly tested. No fixture produces an exterior output slice.* |
| 22 | Cancellation | Stop before an array task or output slice | *Not directly tested. No fixture injects cancellation.* |
| 23 | Storage | Return a source read, page range or page allocation error | *Not directly tested. No fixture injects these failures.* |
| 24 | Storage | Return a destination slice write error | *Not directly tested. No fixture injects a write failure.* |
| 25 | Dispatch | Rotate a scalar Int32 cell array | `Class 1 - 180 about Z reverses a slice` |
| 26 | Dispatch | Rotate a boolean cell array | *Not directly tested in the supplied runs. The SimplnxOoc repository registers `SimplnxCore::OOC bulk I/O: bounded rotation cache preserves numeric and boolean arrays`, which checks Int32 and boolean values. The recheck logs do not record its execution.* |
| 27 | Geometry | Permute unequal X and Y spacing for 90 degrees about Z | `Class 1 - anisotropic spacing permutes with the axes`, checks (5,2,1) |
| 28 | Geometry | Clamp a computed zero output dimension to one | *Not directly tested. Fixtures have nonzero dimensions and positive spacing.* |
| 29 | Sampling | A valid source Z is outside the cached slab; retain zero fill | *Not directly tested. The calculated slab contains the source cells used by the fixtures.* |
| 30 | Preflight | Reject a zero Axis-Angle axis with `-86052` before the lossless-rotation check | `Axis domain regression`; `Execute invalid axis preserves arrays`: no output geometry is created and existing arrays keep their values |
| 31 | Parameter | Reject a nonfinite Axis-Angle value with `-86200` | `Axis domain regression`: NaN angle |
| 32 | Preflight | Reject a nonfinite axis (`-86051`) or angle (`-86053`) that passes the parameter check | *Not directly tested. The parameter check rejects nonfinite values first (`-86200`).* |
| 33 | Transform | Scale a very large finite axis by its largest component and normalize it in double precision | `Large axis regression`: axis (0,0,1e20) at 90 degrees gives [4,1,5,2,6,3] |
| 34 | Transform | Ignore the Axis-Angle values when the Rotation Matrix representation is selected | `Inactive axis-angle values`: a NaN angle with a 180-degree Z matrix gives [6,5,4,3,2,1] |
| 35 | Geometry | Take each output spacing from the source axis of a grid rotation | `anisotropic three-cycle preserves the voxel grid`: dimensions (4,2,3), spacing (5,2,3) and every cell value |
| 36 | Feature AM | Clear off: copy every non-Cell Attribute Matrix unchanged and report "Feature Data Not Cleared" | `Clear OFF copies Feature AM unchanged` |
| 37 | Feature AM | Clear on: recreate the selected matrix with its source shape and no arrays, and list the cleared paths | `Clear ON preflight`; `Clear ON execute` |
| 38 | Feature AM | Selected matrix is outside the geometry or not a direct child; return `-67441` | `Clear ON requires a direct child Feature AM`: outside and nested sections |
| 39 | Feature AM | Selected matrix is the Cell Attribute Matrix; return `-67442` | `Clear ON rejects the Cell AM` |
| 40 | Feature AM | Selected matrix is element data of another geometry; return `-67460` | `Reject another geometry element Feature AM` |
| 41 | Feature AM | Exclude every path to the selected matrix from the generic copy, also a link through another parent or inside another child group | `Clear ON accepts shared parent paths`; `Feature AM nested alias regression` |
| 42 | Conversion | A converted SIMPL 6.x pipeline sets Clear off | `SIMPL Backwards Compatibility` |
| 43 | Geometry | Preserve the input geometry length unit | `Class 1 - anisotropic spacing permutes with the axes` checks Millimeter (D8) |
| 44 | Native pipeline | Version 1 loads with Clear on and validation fails if the selected Feature matrix is absent | *Not directly tested. The four comparison pipelines show error `-203` (D5).* |
| 45 | Geometry | Propagate a rejected origin or spacing during rotation | *Not directly tested. The fixtures use valid geometry.* |
| 46 | Dispatch | Rotate a multi-component cell array | *Not directly tested. The fixtures use scalar arrays.* |
| 47 | Storage | Force serialized tasks and bounded pages on resident arrays | `anisotropic three-cycle preserves the voxel grid` checks every output value in both algorithm modes |

## Test inventory

On 2026-12-07 all 28 ordinary cases passed in both builds. The hidden HDF5 case passed through the out-of-core build’s `SimplnxCoreOocStoreContracts` entry.

| Test case | Status | Notes |
|-----------|--------|-------|
| `SimplnxCore::RotateSampleRefFrame: Class 1 - 180 about Z reverses a slice` | new-for-V&V | Checks [6,5,4,3,2,1] on a 3×2×1 input in Axis-Angle and Rotation-Matrix sections. Sets Clear off. |
| `SimplnxCore::RotateSampleRefFrame: Class 1 - exact 90-degree permutation pins chirality` | new-for-V&V | Three variants check exact dimensions and arrays for 90 degrees about Z, X and Y. The expected arrays distinguish positive from negative rotations. Sets Clear off. |
| `SimplnxCore::RotateSampleRefFrame: Class 1 - anisotropic spacing permutes with the axes` | new-for-V&V | Checks that 90 degrees about Z changes spacing (2,5,1) to (5,2,1) and preserves the Millimeter unit (D8). Sets Clear off. |
| `SimplnxCore::RotateSampleRefFrame: accepts 120-degree rotation about (111)` | new-for-V&V | Checks all 24 values form a bijection on a 2×3×4 input with unit spacing. Sets Clear off. |
| `SimplnxCore::RotateSampleRefFrame: Class 1 - non-zero input origin` | new-for-V&V | Checks exact voxel values and origin (-22,10,0), or the preserved input origin (10,20,0). Covers D2. Sets Clear off. |
| `SimplnxCore::RotateSampleRefFrame: Class 1/4 - principal-90 rotations are lossless permutations` | new-for-V&V | Nine rotations (90, 180 and 270 degrees about X, Y and Z), each in both representations. Checks dimensions, all input values exactly once, and no zero fill. Sets Clear off. |
| `SimplnxCore::RotateSampleRefFrame: Class 4 - full-circle composition is identity` | new-for-V&V | Four variants: four 90-degree rotations about Z, X or Y, and two 180-degree rotations about Z. Checks the original dimensions and every original value. Sets Clear off. |
| `SimplnxCore::RotateSampleRefFrame: KeepInputGeometryOrigin controls output origin` | new-for-V&V | Checks (0,0,0) with keep-origin enabled and (-3,0,0) with it disabled. Sets Clear off. |
| `SimplnxCore::RotateSampleRefFrame: slice-by-slice 180 about Y is a lossless per-slice flip` | new-for-V&V | Checks value conservation in both slice and whole-volume modes and requires their output arrays to differ. Sets Clear off. |
| `SimplnxCore::RotateSampleRefFrame: rejects non-principal-90 rotations` | new-for-V&V | Checks `-6850` for 45 degrees about Z, 90 degrees about (111), and a 45-degree rotation matrix. Sets Clear off. |
| `SimplnxCore::RotateSampleRefFrame: rejects slice-by-slice with a slice-reordering rotation` | new-for-V&V | Checks `-6851` for 90 degrees about X with slice-by-slice enabled. Sets Clear off. |
| `SimplnxCore::RotateSampleRefFrame: real HDF5 1MiB-page permutation oracle` | new-for-V&V | Hidden. Checks HDF5 input and output stores, dispatch counters, and all 264,196 values against a per-plane reversal formula in both slice modes. Sets Clear off. |
| `SimplnxCore::RotateSampleRefFrameFilter: SIMPL Backwards Compatibility` | kept | Generates the 6.4 and 6.5 fixtures. `LoadSIMPLConversionPipeline` checks identity and empty comments. Both cases check the axis-angle and geometry path. The 6.5 case also checks the matrix representation and its 4×4 values. Also checks that Clear is off and that the converted pipeline preflights on a geometry without a Feature Attribute Matrix. |
| `SimplnxCore::RotateSampleRefFrame: Child names containing the geometry name are kept` | kept | Added by #1765. Checks declared descendant paths and copied object names when `Geom` contains `Geom Feature Data/Geom Values`. Covers D3. Sets Clear off. |
| `SimplnxCore::RotateSampleRefFrame: anisotropic three-cycle preserves the voxel grid` | kept | Added by #1915. 120 degrees about (111) maps (x,y,z) to (z,x,y). Checks dimensions (2,3,4) to (4,2,3), spacing (2,3,5) to (5,2,3), and every output value 1+j+2k+6i in both algorithm paths. Covers D4. |
| `SimplnxCore::RotateSampleRefFrame: Axis domain regression` | kept | Added by #1952. Checks `-86052` for a zero axis and `-86200` for a NaN angle. Covers D6 and D7. |
| `SimplnxCore::RotateSampleRefFrame: Large axis regression` | kept | Added by #1952. Axis (0,0,1e20) at 90 degrees passes preflight and gives [4,1,5,2,6,3] in both algorithm paths. Covers D6 and D7. |
| `SimplnxCore::RotateSampleRefFrame: Execute invalid axis preserves arrays` | kept | Added by #1952. A zero axis at execute returns `-86052`, creates no output geometry, and leaves the input and existing output arrays unchanged. |
| `SimplnxCore::RotateSampleRefFrame: Inactive axis-angle values` | kept | Added by #1952. With the Rotation Matrix representation, a NaN angle is ignored and a 180-degree Z matrix gives [6,5,4,3,2,1]. |
| `SimplnxCore::RotateSampleRefFrameFilter: Preflight warns for unchanged Attribute Matrices` | kept | Added by #1913. Checks warning `-4041`. The warning lists the Ensemble path and excludes the cleared Feature matrix. A geometry with only its Cell Attribute Matrix gives no warning. |
| `SimplnxCore::RotateSampleRefFrame: Clear ON preflight` | kept | Added by #1913. Checks parameters version 2 and the default Clear on. The preflight information lists numeric, string and neighbor-list children, excludes the Ensemble matrix and has no renumber text. The actions keep shape {2,2}, four tuples and no children. Covers D5. |
| `SimplnxCore::RotateSampleRefFrame: Clear OFF copies Feature AM unchanged` | kept | Added by #1913. A missing disabled selection is ignored. Checks the information value, warning `-4041`, an exact copy of every Feature child and Ensemble value, and rotated Ids {3,3,1,1}. |
| `SimplnxCore::RotateSampleRefFrame: Clear ON execute` | kept | Added by #1913. Checks an empty Feature matrix with the source shape and tuple count, unchanged source children, rotated Ids {3,3,1,1} and Ensemble {999,1}. Covers D5. |
| `SimplnxCore::RotateSampleRefFrame: Clear ON requires a direct child Feature AM` | kept | Added by #1913. Outside and nested matrices each return `-67441` and the hint to select a direct child matrix or turn off Clear. |
| `SimplnxCore::RotateSampleRefFrame: Clear ON rejects the Cell AM` | kept | Added by #1913. The geometry Cell Attribute Matrix returns `-67442`. |
| `SimplnxCore::RotateSampleRefFrame: Clear ON accepts shared parent paths` | kept | Added by #1913. Selects the matrix through a second parent. Checks an empty output matrix with no duplicate copy, both source paths with their children, and unchanged cell and Ensemble values. |
| `SimplnxCore::RotateSampleRefFrame: Clear ON in place` | kept | Added by #1913. Checks an empty matrix at the input path, dimensions {2,2,1}, exact Ids and Ensemble values, and that no temporary geometry remains. |
| `SimplnxCore::RotateSampleRefFrameFilter: Feature AM nested alias regression` | kept | Added by #1913. The Feature matrix is also linked inside another child group of the geometry. Clear and the direct or nested selection are each on and off. Checks the output matrix children, the nested copy, an unrelated value of 123 in every case, and an unchanged source matrix. |
| `SimplnxCore::RotateSampleRefFrameFilter: Reject another geometry element Feature AM` | kept | Added by #1913. A linked Vertex Attribute Matrix owned by a second geometry returns `-67460`, and the message names both paths. |

## Exemplar archive

- **Archive:** None. The v2 and v3 rotation archives are retired; the oracle is inline in the test source.
- **SHA512:** Not applicable. `src/Plugins/SimplnxCore/test/CMakeLists.txt` has no active archive registration for this filter.
- **Provenance:** `src/Plugins/SimplnxCore/vv/provenance/RotateSampleRefFrameFilter.md`

## Deviations from DREAM.3D v6.5.171

See `vv/deviations/RotateSampleRefFrameFilter.md` for the root cause, affected users and recommendation. This table lists only Part 1.

| Deviation | Observed difference |
|-----------|---------------------|
| `RotateSampleRefFrameFilter-D1` | SIMPLNX rejects rotations outside the proper signed axis permutations (`-6850`) and rejects slice-by-slice rotations that exchange Z with another axis (`-6851`). DREAM.3D v6.5.171 has neither guard. |
| `RotateSampleRefFrameFilter-D4` | For a rotation that moves all three axes, SIMPLNX takes each output spacing from the matching source axis. DREAM.3D v6.5.171 gives wrong spacing and dimensions for anisotropic input. |
| `RotateSampleRefFrameFilter-D5` | Native SIMPLNX pipelines clear the selected Feature Attribute Matrix by default. DREAM.3D v6.5.171 copies it unchanged. Converted 6.x pipelines start with Clear off. |
| `RotateSampleRefFrameFilter-D7` | SIMPLNX normalizes the rotation axis. DREAM.3D v6.5.171 uses it as entered: (0,0,2) gave wrong output, (0,0,1e20) crashed and (0,0,0) gave a 1x1x1 geometry. |
