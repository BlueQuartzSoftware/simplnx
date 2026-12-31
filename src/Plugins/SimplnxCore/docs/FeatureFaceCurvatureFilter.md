# Compute Feature Face Curvature

## Group (Subgroup)

Surface Meshing (Curvature)

## Description

This filter calculates *principal direction vectors* and the *principal curvatures*, and optionally the *mean* and *Gaussian* curvature, for each **Triangle** in a **Triangle Geometry** (a surface mesh built from triangles) using the technique in [1]. The groups of **Triangles** over which to compute the curvatures are determined by the **Features** they belong to, as denoted by their **Face Labels** (the pair of **Feature** Ids on either side of each triangle). The curvature information is stored in a **Face Attribute Matrix**.

**Curvature** measures how sharply the surface bends at a point: a flat region has zero curvature, while a tightly rounded region has high curvature. The *principal curvatures* are the maximum and minimum bending values at a point, and the *principal directions* are the (unit) directions along the surface in which those extreme bends occur.

Principal Curvatures 1 and 2 are the &kappa;<sub>1</sub> and &kappa;<sub>2</sub> from [1] and are the eigenvalues of the Weingarten matrix. The Principal Directions 1 and 2 are the eigenvectors from the solution to the least-squares fit. The Mean Curvature is (&kappa;<sub>1</sub> + &kappa;<sub>2</sub>) / 2, while the Gaussian curvature is (&kappa;<sub>1</sub> * &kappa;<sub>2</sub>).

The principal directions can have their signs flipped: they come from eigenvectors, which are unique only up to a sign.

*Note*: Computing the Weingarten matrix values is an experimental feature, and there is no guarantee at this time that the values are correct.

The fitting neighborhood contains the triangle itself and its neighbors within the **Neighborhood Ring Count**. Only neighbors with the same pair of **Face Labels** are included. If this neighborhood contains fewer than two triangles, all requested outputs for that triangle are NaN and the filter continues. This includes a Feature face with only one triangle. This differs from DREAM3D 6.5.171, which wrote invalid values for one-triangle faces. Triangles with a NaN component in their face normal or face centroid are excluded from the fit. If the evaluated triangle is excluded, all of its requested outputs are NaN. The outputs are also NaN if this exclusion leaves fewer than two triangles. The evaluated triangle counts toward this minimum.

The filter uses the triangle normal and a neighboring centroid to define two axes in the tangent plane. It skips neighbors whose centroids coincide with the triangle centroid or lie along the normal within rounding precision. If the normal has zero length or no neighbor defines a tangent direction, all requested outputs for that triangle are NaN. The filter continues and reports the number of affected triangles in one warning.

The fit also needs at least seven other triangles with usable rows when **Use Face Normals for Curve Fitting** is on. It needs at least three when this option is off. The evaluated triangle does not count toward this minimum. A usable row has finite values and at least one nonzero coefficient in the fit. If too few usable rows remain, all requested outputs for the evaluated triangle are NaN. Enough usable rows are not always enough: the neighbor centroids must also determine every coefficient of the fit. This fails when all centroids lie on one line through the evaluated triangle, and, with **Use Face Normals for Curve Fitting** on, when they lie on two parallel lines, as in a strip that is one triangle wide. The outputs are also NaN for such a patch, and for a patch that differs from one of these cases only by rounding.

### Units

Principal curvatures and mean curvature are reported in **1/length** (the reciprocal of the geometry length units; the radius of the best-fit circle is its reciprocal). Gaussian curvature, being a product of two curvatures, is reported in **1/length^2**. Principal directions are **dimensionless** unit 3-vectors.

![Curvature Coloring](Images/FeatureFaceCurvatureFilter_3.png)

## Ring Neighbor Schematic

![Ring Neighbor Schematic](Images/FeatureFaceCurvatureFilter_1.png)

### Required Input Sources

- **Triangle Geometry** -- a surface mesh, typically produced by a surface-meshing filter such as [Create Surface Mesh (Surface Nets)](SurfaceNetsFilter.md) or [Create Surface Mesh (QuickMesh)](QuickSurfaceMeshFilter.md).
- **Face Labels** -- the per-triangle pair of **Feature** Ids, produced alongside the mesh by the surface-meshing filter above.
- **Feature Face Ids** -- computed by [Compute Triangle Face Ids](SharedFeatureFaceFilter.md).
- **Face Normals** -- computed by [Compute Triangle Normals](TriangleNormalFilter.md). Always required, because they define the tangent plane of each triangle even when **Use Face Normals for Curve Fitting** is off.
- **Face Centroids** -- computed by [Compute Triangle Centroids](TriangleCentroidFilter.md).

### Valid Parameter Values

**Neighborhood Ring Count** must be a whole number of at least 1.
It sets the number of rings of neighbors for each curvature calculation.

% Auto generated parameter table will be inserted here

## References

[1] J. Goldfeather, V. Interrante, "A Novel Cubic-Order Algorithm for Approximating Principal Direction Vectors", ACM Transactions on Graphics 2004, 23(1), pp. 45 - 63.

## Example Pipelines

- Compute_Feature_Face_Curvature
- Compute_Feature_Face_Curvature_2

## Connectivity lifetime and saving

This filter reuses supplied connectivity without recalculating it. Supplied support objects keep their identity, geometry associations, parent paths, and contents. A named support child that exists without an association also remains caller-owned.

The filter preserves supplied vertex incidence and leaves element neighbors unchanged. Cleanup also runs after the existing worker join when cancellation is set. A connectivity producer failure returns its original error before worker setup.

Only support objects created by this invocation are temporary. The filter removes these objects on success and returned errors. Cleanup can throw if allocation or DataStructure removal fails. Cleanup during arbitrary exception unwinding is outside this guarantee. Existing output changes are not rolled back.

Saving to a `.dream3d` file omits the connectivity lists and their geometry associations. Saving leaves the lists in memory unchanged. A geometry read back from the file has no connectivity. Filters that need it rebuild it from the vertex and face lists.

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
