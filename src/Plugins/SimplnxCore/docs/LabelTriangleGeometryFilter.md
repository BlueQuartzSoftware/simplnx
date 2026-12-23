# Label CAD Geometry

## Group (Subgroup)

Surface Meshing (Geometry)

## Description

This **Filter** accepts a **Triangle Geometry** and checks the connectivity of **Triangles** and assigns them **region ID**s in a mask accordingly as well as providing a count for the number of **Triangles** in each **Region**.

Note: Our connectivity is different from other connectivity algorithms, in that it is dependent on the dimensionality of the geometry it is run on. A triangle geometry is two dimensional thus it must share one edge with another triangle to be considered connected. Only one shared vertex will not be enough to count triangles as connected. See the following image for reference:

![Connectivity Image](Images/connectivity_image.png)

The image in question demonstrates what geometric shapes would be considered connected according to matching color scheme. The colors are relative to the shapes dimensionality. Thus the fact there is a yellow triangle and a yellow cube does not mean they are related.

- 1D Geometry: Two edges are considered connected if they share a vertex.
- 2D Geometry: Triangle and Quad Geometries are considered connected if they share an entire edge. As shown in the image above, Triangles 1 & 2 are connected while triangles 2 & 3 are **not** connected.
- 3D Geometry: Hexahedron/Tetrahedron: In the image above the hexahedrons 4,5, and 6 are **not** considered connected while 6 & 7 are considered connected.

### Output size during preflight

Each triangle receives one **Region ID**. A standalone Region IDs array keeps the tuple dimensions of the triangle list. If you place Region IDs in an existing **Attribute Matrix**, that matrix must have one tuple per triangle. The output keeps the matrix’s tuple dimensions.

The number of connected regions depends on which triangles share edges. The region Attribute Matrix and its triangle counts show **Execution-dependent** until labeling finishes. These counts are separate from the number of triangles.

## Example Output

The image below shows a single STL file that contains 12 different geometries. This filter labeled each geometry with a unique "Region ID" and the visualization is colored by those "Region Ids"

![Filter Output](Images/LabelTriangleGeometry_1.png)

### Required Input Sources

- **Triangle Geometry** -- the surface mesh whose triangles will be labeled, typically read from a CAD mesh via [Read STL File](ReadStlFileFilter.md). STL is a common CAD mesh file format that stores a surface as a collection of triangles.

% Auto generated parameter table will be inserted here

## Connectivity lifetime and saving

This filter reuses supplied connectivity without recalculating it. Supplied support objects keep their identity, geometry associations, parent paths, and contents. A named support child that exists without an association also remains caller-owned.

The filter tracks element neighbors and vertex incidence independently. Neighbors can exist without incidence. Temporary neighbors are removed before temporary incidence, including after a returned feature-matrix resize error. A pre-cancelled direct algorithm call still completes under the existing behavior.

Only support objects created by this invocation are temporary. The filter removes these objects on success and returned errors. Cleanup can throw if allocation or DataStructure removal fails. Cleanup during arbitrary exception unwinding is outside this guarantee. Existing output changes are not rolled back.

Saving to a `.dream3d` file omits the connectivity lists and their geometry associations. Saving leaves the lists in memory unchanged. A geometry read back from the file has no connectivity. Filters that need it rebuild it from the vertex and face lists.

## License & Copyright

Please see the description file distributed with this plugin.

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
