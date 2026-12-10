.. _Geometry Descriptions:

Geometry Descriptions
=====================

DREAM3D-NX is capable of working with several different kinds of geometric grids that describe the spatial location
of geometric features in regular cartesian space. There are three main types of geometric grids in DREAM3D-NX:

- Regular Grid
- Semi-Regular Grid
- Unstructured Grids

Read or assign a geometry's length unit with its ``units`` property. For example,
if the vertex coordinates in an imported point cloud are in millimeters, set
``geometry.units = nx.IGeometry.LengthUnit.Millimeter``. Assignment updates the
unit label and leaves the coordinate values unchanged.

.. _ImageGeom:

Image Geom (Regular Grid)
-------------------------

A *structured grid*, this :ref:`Geometry<Geometry Descriptions>` is composed of *pixels* (in 2D) or 
*voxels* (in 3D) with constant spacing along each axis. The voxel is a primary three-dimensional cell. 
The voxel is topologically equivalent to the hexahedron with additional geometric 
constraints. Each face of the voxel is perpendicular to one of the coordinate x-y-z axes.

When creating an ImageGeometry the dimension values are specified as X, Y, Z, *IN THAT ORDER* since this
is the most natural way to express a 3-dimensional cube. If you are going to be using an AttributeMatrix with the
Image Geometry, note that the tuple dimensions will be given in **ZYX** order since the tuple dimensions
are **ALWAYS** given in "C" order, or slowest to fastest order. The spacing value is also given as **XYZ** order and denotes
the real units value of the distance that each voxel along that axis will span. The origin is also specified
using 3 real length unit values that will locate the first voxel of the grid. The data is rastered from slowest dimension
Z to the fastest moving dimension X in a positive direction.
Each origin coordinate must be finite. Spacing must be finite and greater than zero on every axis.

The dimensionality of images is defined exclusively by the dimensions array. If a "1" appears in the dimensions array that
dimension is considered empty. Thus the general case of a 2D image is represented by a "1" and 2 numbers greater than "1" in
the dimensions array. This handling extends to lower dimensions as well where 2 "1"s in dimension array signifies a 1D (line).
Algorithms that are dimensional dependent may fork if a 1 is present, think about volume versus surface area.

There exists cases where proper output is use case dependent, and rather than enforce an opinionated solution, we leave it up to
the user. Image spacing is one such case, specifically images with one or more "empty" dimensions. Since 2D and 3D images share 
the same image container, we know some users may want "2D" images to have depth, like a piece of paper, and others may want a 
2D analysis that could not be replicated in a 3D space by ignoring depth. In order to accommodate both cases, we do NOT treat
the empty dimension's spacing as "empty" for any calculations, thus for a 2D calculation to ignore depth the user must simply 
set the empty dimension's spacing to "1.0".

To illustrate the 2D image handling consider the following example:
A digital representation of a piece of paper. Say we want each voxel (cell) to be defined in half inches. This makes our length
measurement unit inches. The set dimensions would be {17, 22, 1}. The set spacing would be {0.5, 0.5, 0.004}. For the sake of 
simplicity, origin is irrelevant. Now assume we want to find the shared surface area between 2 neighboring voxels, 
index 0 and index 1. The shared face in this case is the positive X face so the calculation would be Y spacing times Z spacing,
giving us 0.002 inches. Now assume we want to evaluate the image printed on said paper, rather than the paper itself. In this case,
the dimensions remain the same, but the spacing becomes {0.5, 0.5, 1.0}. This may seem counter-intuitive initially, as the empty
dimension is larger than the "real" dimensions, but the same shared surface area calculation gives us 0.5 inches. Logically this
is no longer shared surface area, but instead shared edge length. Thus it is left up to the user to determine what analysis is
required and supply the appropriate spacing accordingly.

For a 3D example, if you set the dimensions at 10,10,10 and the origin of -10, -10, -10 and the spacing of 2.0, 2.0, 2.0 then the
physical length of each side of the Image Geometry will be 20, 20, 20 units and have a physical bounds of (-10 to 10) length 
units in each direction.

.. figure:: Images/Image_Geometry.png
   :scale: 50 %
   :alt: Definition of Image Geometry

   Definition of Image Geometry

.. py:class:: ImageGeom

   :ivar dimensions: Returns dimensions of the Image Geometry in [XYZ] as integers
   :ivar spacing: Returns the spacing of the Image Geometry in [XYZ] as float32
   :ivar origin: Returns the origin of the Image Geometry in [XYZ] as float32
   :ivar num_x_cells: Returns the number of Cells along the X Axis.
   :ivar num_y_cells: Returns the number of Cells along the Y Axis.
   :ivar num_z_cells: Returns the number of Cells along the Z Axis.



.. _RectGridGeometry:

RectilinearGrid Geometry (Semi-Regular Grid)
--------------------------------------------

An *rectilinear grid*; this :ref:`Geometry<Geometry Descriptions>` is composed of *pixels* (in 2D) or *voxels* 
(in 3D) with variable spacing along each axis. RectilinearGrid represents a geometric structure 
that is topologically regular with variable spacing in the three coordinate directions x-y-z.
Each axis has at least two finite bounds in strictly increasing order.
To define a RectilinearGrid, you must specify the dimensions of the 3 axis and provide 
three arrays of values specifying the coordinates along the x-y-z axes. The coordinate arrays are 
specified using three DataArray objects (one for X, one for Y, one for Z).

In the figure below, the geometry has dimensions of X=5, Y=3 and Z=1 but note that the number of values
in each array is +1 from the dimension size.


.. figure:: Images/RectGrid_Geometry.png
   :scale: 50 %
   :alt: Definition of RectGrid Geometry

   Definition of RectGrid Geometry

.. py:class:: RectilinearGrid

   :ivar dimensions: Returns dimensions of the Image Geometry in [XYZ] as integers
   :ivar num_x_cells: Returns the number of Cells along the X Axis.
   :ivar num_y_cells: Returns the number of Cells along the Y Axis.
   :ivar num_z_cells: Returns the number of Cells along the Z Axis.
   :ivar x_bounds: Returns the axis values along the X Axis
   :ivar y_bounds: Returns the axis values along the Y Axis
   :ivar z_bounds: Returns the axis values along the Z Axis


.. code:: python

    # This code snippet assumes the developer has already generated the
    # needed DataArrays and added them to the DataStructure through the proper
    # CreateDataArrayFilter filters (or any other way)
    result = nx.CreateGeometryFilter.execute(data_structure=data_structure,
        array_handling= 1,  # Move the arrays from their original location.
        cell_attribute_matrix_name="Cell Data",
        geometry_name=nx.DataPath(["RectGrid Geometry"]),
        geometry_type=1,
        x_bounds=nx.DataPath("RectGridCoords/X Coords"),
        y_bounds=nx.DataPath("RectGridCoords/Y Coords"),
        z_bounds=nx.DataPath("RectGridCoords/Z Coords")
      )
    if len(result.errors) != 0:
        print('Errors: {}', result.errors)
        print('Warnings: {}', result.warnings)
    else:
        print("No errors running the CreateGeometryFilter filter")

    rect_grid_geom = data_structure[nx.DataPath(["RectGrid Geometry"])]
    x_cell_count = rect_grid_geom.num_x_cells
    print(f'num_x_cells: {x_cell_count}')
    x_bounds = rect_grid_geom.x_bounds
    print(f'x_bounds: {x_bounds.store.npview()}')

The output produced is:

::

    num_x_cells: 9
    x_bounds: [[0.]
    [1.]
    [2.]
    [3.]
    [4.]
    [5.]
    [6.]
    [7.]
    [8.]
    [9.]]


Node Based Geometries (Unstructured Grid)
-----------------------------------------

These are geometries that consist of an array of vertices (points) where each vertex is
defined by a vector of 3 x 32 bit floating point values representing the X, Y, and Z value for that point. Each vertex could be shared by 0 or more higher order elements.
The higher dimensional node geometries will also include a second array that defines the topology or connectivity of
each element (edge, triangle, ...) for that geometry. There are specific API functions that you can use to resize the Nodes/Edges/Faces/Cells of each
node based geometry.

.. code:: python

   # Example, this will get a reference to the Edge Geometry
   edge_geom: nx.EdgeGeom = data_structure[output_edge_geom_path]
   # Now resize the edge geometry to have 30 Edges
   edge_geom.resize_edges(30)
   # Now resize the vertices to have 31 vertices
   edge_geom.resize_vertices(31)
   # Both of the resize operations will also resize any attribute matrix that is associated with the vertices and edges.



VertexGeometry
^^^^^^^^^^^^^^^^

A collection of points, commonly referred to as a *point cloud*. The vertex is a primary zero-dimensional cell. It is defined by a single point.

  Array of vertex positions
  - float[nV][3]: 12 bytes per vertex
  - (3 coordinates x 4 bytes) per vertex

.. figure:: Images/Vertex_Geometry.png
   :scale: 50 %
   :alt: Definition of Vertex Geometry

   Definition of Vertex Geometry

EdgeGeometry
^^^^^^^^^^^^^^^^

A collection of edges defined by two vertices, forming *lines*. The line is a 
primary one-dimensional cell. It is defined by two points. The direction along the line is from the first point to the second point.

.. figure:: Images/Edge_Geometry.png
   :scale: 50 %
   :alt: Definition of Edge Geometry

   Definition of Edge Geometry

Inherits from VertexGeometry and adds the following:

- array of pairs of indices (per edge)

  - (2 indices x 8 bytes) per edge
  - 16 bytes per edge

- represents topology and geometry separately
- finding neighbors is at least well defined

TriangleGeometry
^^^^^^^^^^^^^^^^

The triangle is a primary two-dimensional cell. The triangle is a primary 
two-dimensional cell. The triangle is defined by a counterclockwise 
ordered list of three points. The order of the points specifies the direction of the surface normal using the right-hand rule.

.. figure:: Images/Triangle_Geometry.png
   :scale: 50 %
   :alt: Definition of Triangle Geometry

   Definition of Triangle Geometry

Inherits from VertexGeometry and adds the following:

- array of triples of indices (per triangle)

  - (3 indices x 8 bytes) per triangle
  - 24 bytes per triangle

- represents topology and geometry separately
- finding neighbors is at least well defined

QuadGeometry
^^^^^^^^^^^^^^^^

A collection of quadrilaterals; one type of *surface mesh* . The quadrilateral is a primary 
two-dimensional cell. It is defined by an ordered list of four points lying in a plane. The quadrilateral
is convex and its edges must not intersect. The points are ordered counterclockwise around the quadrilateral, 
defining a surface normal using the right-hand rule.

Inherits from VertexGeometry and adds the following:

- array of triples of indices (per quad)

  - (4 indices x 8 bytes) per quad
  - 32 bytes per quad

- represents topology and geometry separately
- finding neighbors is at least well defined


.. figure:: Images/Quad_Geometry.png
   :scale: 50 %
   :alt: Definition of Quad Geometry

   Definition of Quad Geometry


HexahedralGeometry
^^^^^^^^^^^^^^^^^^^

A collection of hexahedra; one type of *volume mesh*. The hexahedron is a primary three-dimensional 
cell consisting of six quadrilateral faces, twelve edges, and eight vertices. The hexahedron is defined by an ordered list of eight points. The faces and edges must not intersect any other faces and edges, and the hexahedron must be convex.

Inherits from QuadGeometry and adds the following:

- array of triples of indices (per hexahedra)

  - (8 indices x 8 bytes) per hexahedra
  - 64 bytes per hexahedra

- represents topology and geometry separately
- finding neighbors is at least well defined


TetrahedralGeometry
^^^^^^^^^^^^^^^^^^^^

 A collection of tetrahedra; one type of *volume mesh*. The tetrahedron is a primary three-dimensional 
 cell. The tetrahedron is defined by a list of four non-planar points. The tetrahedron has six edges and four triangular faces.
 
 Inherits from TriangleGeometry and adds the following:

- array of triples of indices (per tetrahedra)

  - (4 indices x 8 bytes) per tetrahedra
  - 32 bytes per tetrahedra

- represents topology and geometry separately
- finding neighbors is at least well defined

