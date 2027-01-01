# Compute Coordinate Threshold

## Group (Subgroup)

Geometry

## Description

This filter produces a mask that marks cells that fall inside or outside a given bounding shape within a supplied geometry. The filter outputs a mask to provide the greatest flexibility, while leveraging existing algorithms. This filter doesn't modify the input geometry in any way; if you wish to modify the data within the bounding box, consider using one of the cleanup filters on the marked values. See [Remove Flagged Vertices](RemoveFlaggedVerticesFilter.md), [Remove Flagged Edges](RemoveFlaggedEdgesFilter.md), or [Remove Flagged Triangles](RemoveFlaggedTrianglesFilter.md) for examples of potential followup filters.

For a node geometry, the mask has one tuple per vertex, edge or face according to the geometry type. A mask inside an Attribute Matrix uses that matrix’s tuple dimensions. A standalone mask can have an undetermined size until an earlier filter creates the mesh.

All threshold bounds (the rectangle minimum/maximum coordinates and the sphere center/radius) are specified in **physical coordinates** — the same length units as the input geometry's vertex positions (or, for an **Image Geometry**, its origin and spacing) — not in cell/voxel indices.

### Coordinate Container Shape

The *Coordinate Container Shape* parameter selects the shape used to define the threshold region:

- **Rectangle [0]**: Uses an axis-aligned rectangular box (bounding box) defined by minimum and maximum coordinate values along each axis. Cells are flagged based on whether their coordinates fall within this box.
- **Sphere [1]**: Uses a spherical region defined by a center point and a radius. Cells are flagged based on whether their coordinates satisfy the sphere equation (see the **Sphere Bounding Type** section below for details).

This filter has a check at runtime (during the execute phase, before individual mask value determination begins) that will return a warning (not error) if the bounds don't intersect any cells in the geometry. The intention of this is to alert the user that the mask will contain the same value throughout to allow the user to adapt the pipeline/parameters accordingly. When this check causes early bailout and warning, the mask will still be filled with outside bounds flag at every value. `ImageGeom` is the exception to this as it has checks done at preflight to prevent this from occurring.

There are several issues to be aware of with this filter, detailed thoroughly in the following sections.

### Input Geometry Types

This filter is meant to be as widely applicable as possible, so **cells will only be included in the bounding box if all points fall within the bounds**.

Starting with the simple case, a `VertexGeom`, if a vertex/point (cell-level) falls inside the bounding box, it will be flagged as within the bounds in the mask. For `EdgeGeom`, the edges (cell-level) must have both points fall inside the bounds to be considered inside. For `TriangleGeom`, the faces (cell-level) must have all 3 points fall inside the bounds to be considered inside. For `QuadGeom`, the faces (cell-level) must have all 4 points fall inside the bounds to be considered inside.

`ImageGeom` is a nuanced case. For it to be considered inside, all eight of the vertices making up the cell/voxel must fall within the bounds. This differs from various other places in the code where the centroids of the voxel are used to make determinations.

### Sphere Bounding Type

The filter uses this test to determine if a point is in the sphere.

`(p_x - c_x)^2 + (p_y - c_y)^2 + (p_z - c_z)^2 <= r^2`

In the formula, `p` is the point. The first three values in **Sphere centroid and Radius (Physical Units)** give the center `c`. The fourth value gives the radius `r`.

### Inverting the Mask

This is primarily a convenience option provided to the user. If toggled on the values will be true (`1`) by default and values withing the bounds will be marked false (`0`). This doesn't modify anything other than switching what value is set for bounds that fall inside or outside respectively.

### Valid Parameter Values

When **Coordinate Container Shape** is *Sphere*, use **Sphere centroid and Radius (Physical Units)**.
The three center coordinates must be finite.
The radius must be finite and greater than zero.
Use the geometry's length units for all four values.

When **Coordinate Container Shape** is *Rectangle*, use finite **Lower Bound (Physical Units)** and **Upper Bound (Physical Units)** coordinates.

% Auto generated parameter table will be inserted here

## Example Pipelines

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
