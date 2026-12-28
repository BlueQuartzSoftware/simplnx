# Create Surface Mesh (QuickMesh)

## Group (Subgroup)

Surface Meshing (Generation)

## ⚠ Deprecation Notice

**This filter is deprecated.** Use the [Surface Nets](SurfaceNetsFilter.md) filter instead. Surface Nets produces a smoother mesh (no stair-stepping), runs faster, and includes smoothing in a single pass. This filter is retained for compatibility with legacy pipelines.

## Description

This **Filter** generates a **Triangle Geometry** surface mesh from a grid **Geometry** (Image or Rectilinear Grid). For every cell face shared between two different **Features** (i.e., a Feature boundary), the filter emits two triangles, producing the *stair-stepped* surface that defines the boundary of each Feature.

The number of vertices and triangles depends on the boundaries between features. Preflight shows these counts as undetermined. Later filters can still select the output arrays by name. During execution, **Node Types** receives one tuple per vertex. **Face Labels** and each transferred array receive one tuple per triangle. If no surface remains, both counts are zero.

**Cell Feature Ids** must have one tuple per cell of the selected Image or Rectilinear Grid Geometry. When **Attempt to Fix Problem Voxels** is on, **Cell Feature Ids** must also be in that geometry's Cell Attribute Matrix because the filter modifies this array in place. When this option is off, **Cell Feature Ids** may be in any Attribute Matrix.

With the same starting **Cell Feature Ids**, settings, and software build, each run makes the same voxel corrections, even when another run processes separate data at the same time.

The resulting mesh is "blocky" because each triangle aligns with a voxel face. To smooth it, apply [Laplacian Smoothing](LaplacianSmoothingFilter.md) afterward -- or, preferably, use [Surface Nets](SurfaceNetsFilter.md), which combines meshing and smoothing in one step.

![Example Quick Mesh Output](Images/QuickSurface_Output.png)

*Quick Surface Mesh output without smoothing.*

![Example Quick Mesh Output](Images/QuickSurface_Smooth_Output.png)

*Quick Surface Mesh output with Laplacian Smoothing applied.*

### Cell Data Transfer

The user may select any number of **Cell Attribute Arrays** to transfer onto the new **Triangle Geometry**. Each output **Face** inherits the values of the **Cell** it came from. Only scalar and vector arrays can be transferred; multi-dimensional component shapes (e.g., N×M matrices) are not supported.

Selected feature arrays are transferred in the same way. Each **Face** has two sides, so a transferred array
with N components per tuple has 2N components per **Face**. The first N components come from the side of
Face Labels[0]. The last N components come from the side of Face Labels[1]. In DREAM3D 6.5.171, the two
halves were reversed on some internal faces. This filter corrects that, so its output is different there.

### Face Labels Convention

Each triangle gets a 2-component *Face Labels* attribute storing the two Feature IDs on either side of the boundary. The filter guarantees the smaller Feature ID is in component 0, so downstream filters can rely on a consistent ordering.

If a triangle borders the outer volume rather than a real Feature (i.e., the cell on one side is outside the geometry), one of its Face Labels is set to **-1**.

### Node Types

A *Node Type* vertex array is produced classifying each vertex by its mesh role:

The value is the number of distinct **Features** meeting at the node, capped at 4, plus 10 when the
node lies on the outer surface of the bounding box. The region outside the volume counts as one of
those owners, which is why an ordinary vertex on the wall between the exterior and a single Feature
is `12` — two owners, one of them the exterior — rather than `11`.

| Value | Description |
|-------|-------------|
| 2 | Vertex on the interior of a grain face |
| 3 | Vertex on a triple line (3 grains meet) |
| 4 | Vertex on a quadruple point (4 grains meet) |
| 12 | Vertex on the exterior of the mesh, on a grain face |
| 13 | Vertex on the exterior of the mesh, on a triple line |
| 14 | Vertex on the exterior of the mesh, on a quadruple point |

When the **Bounding Box Skin** option below prunes wall faces, the Node Type of every surviving
vertex is unchanged from the value it had in the full (unpruned) mesh; this is asserted by a unit
test. Create Surface Mesh (M3C) offers no such guarantee.

### Exterior or Boundary Triangles

*Node Type 2 -- interior face vertex.*

![NodeType = 3](Images/QuickMesh_NodeType_3.png)

*Node Type 3 -- triple line vertex.*

![NodeType = 4](Images/QuickMesh_NodeType_4.png)

*Node Type 4 -- quadruple point vertex.*

### Winding

The filter attempts to repair mesh windings so that triangle normals point outward consistently. This may not always succeed -- see [Verify Triangle Winding](VerifyTriangleWindingFilter.md) for cases where the mesh storage scheme prevents fully consistent windings.

### Required Input Sources

- **Cell Feature Ids** -- produced by a segmentation filter such as [Segment Features (Misorientation)](../OrientationAnalysis/EBSDSegmentFeaturesFilter.md) or [Segment Features (Scalar)](ScalarSegmentFeaturesFilter.md).
- **Image Geometry** -- typically produced by [Create Image Geometry](CreateImageGeometryFilter.md), [Read Image Stack](../NXImageProcessing/ReadImageStackFilter.md), or an EBSD reader.

## Comparison of Surface Meshing Filters

DREAM3D-NX provides three **Filters** that convert a segmented grid into a multi-material triangle surface mesh. All three produce the same output data model (a **Triangle Geometry** with **Face Labels** and **Node Types**), so they are interchangeable inputs to downstream mesh **Filters**; they differ in how the triangles are generated and therefore in mesh smoothness, triangle count, and performance.

| Aspect | Create Surface Mesh (QuickMesh) | Create Surface Mesh (Surface Nets) | Create Surface Mesh (M3C) |
|---|---|---|---|
| Algorithm | Voxel-face ("staircase") | Dual (SurfaceNets) | Primal multi-material marching cubes |
| Vertex placement | Voxel corners | One relaxed vertex per boundary **Cell** | On **Cell** edges/faces |
| Surface quality | Blocky / stair-stepped | Smooth, sharp edges preserved | Faceted (marching-cubes) |
| Built-in smoothing | No (apply Laplacian Smoothing afterward) | Yes, optional and accuracy-controlled | No (apply Laplacian Smoothing afterward) |
| Relative triangle count | Highest | Lowest | Moderate to high (configuration dependent) |
| Multi-material junctions | Yes | Native | Yes (via case table) |
| Performance | Fastest | Fast (parallelized) | Moderate (multithreaded) |
| Status | Deprecated | Recommended default | Specialized / legacy-compatible |

**Guidance:** Surface Nets is the recommended default for most workflows — it yields the smoothest mesh with the fewest triangles and preserves sharp boundaries. Use M3C when a primal, marching-cubes case-table topology is required for a specific downstream modeling or simulation workflow. QuickMesh is retained for backward compatibility.

### Bounding Box Skin

The six outer walls of the **Image Geometry**'s bounding box are not real interfaces — they are
artifacts of where the volume was cropped. This option controls whether triangles are generated to
cover them. Wall faces carry a **Face Label** of `-1` on their exterior side.

#### Off (default)

All six walls are covered. Note that wherever an internal **Feature**-**Feature** boundary meets a
wall, three faces share that edge — the internal boundary plus the two wall faces on either side of
it — a non-manifold T-junction inherent to including the full skin.

#### Background-Backed Walls Only

A wall face is omitted where the **Voxel** behind it is background (**Feature Id** 0), that is,
where its **Face Labels** would be `{-1, 0}`. Wall faces that cap a *real* **Feature** are still
generated, because that cut plane is the only possible closure for a **Feature** flush with the box;
a cylinder sitting flush with the box floor therefore comes out as a closed surface with no
surrounding box.

Because the test is per *face* rather than per *vertex*, no triangles are lost along the rim where an
internal boundary meets a wall, and dropping the background-backed face on such an edge leaves two
faces there rather than three, which is manifold. In the configurations this **Filter**'s tests
exercise — a cylinder **Feature** flush with a wall, and a **Feature** occupying a box corner where
three omitted wall planes meet — this mode therefore yields a watertight mesh where **Off** does not.
That is not a universal guarantee for arbitrary input.

Two inputs leave this mode nothing useful to do. Both are reported as warnings, not errors:

- `-56342` — no bounding-box wall **Voxel** is background, so no face is omitted and the mode has no
  effect. This covers a fully-indexed volume as well as one whose background is entirely enclosed as
  interior porosity; the warning concerns only the walls, not whether background exists elsewhere in
  the volume.
- `-56340` — every **Voxel** is background, so every face is omitted and the **Triangle Geometry** is
  created with zero vertices and zero faces. The input is legal — it holds no internal interface and
  no **Feature** to cap — so this is success.

### Feature Id Validation

Independently of the **Bounding Box Skin** setting, this **Filter** always rejects a **Feature
Ids** array that contains a negative value, because negative values collide with an internal
ghost/exterior sentinel convention. A **Feature Id** must therefore be `>= 0` (this **Filter**,
unlike Create Surface Mesh (Surface Nets) and Create Surface Mesh (M3C), does not additionally
reject `INT32_MAX`). A rejected value produces an error (code `-56343`) naming the offending value,
its tuple index, and the array's **Data Path**. This is a mitigation for the underlying
sentinel-collision design (tracked as issue #1705), not a fix for it.

For each selected feature **DataArray**, the number of tuples must be greater than the largest
**Feature Id**. Feature Ids index these tuples directly, including tuple 0 for background.
Execution fails with error `-62073` if a Feature Id is outside a selected feature DataArray.

% Auto generated parameter table will be inserted here

## Algorithm

The filter counts active vertices and triangles before it allocates the mesh and its attributes. The in-memory path keeps a map of the grid corners and reads the grid directly. When an input uses out-of-core storage, the scanline path reads two slices at a time, tracks node IDs on two planes and uses temporary records for vertex ownership. Both paths write the mesh and the selected values in the order established by the count pass.

## Example Pipelines

+ (01) SmallIN100 Quick Mesh

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
