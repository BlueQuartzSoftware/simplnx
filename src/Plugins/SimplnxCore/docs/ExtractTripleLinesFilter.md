# Extract Triple Lines

## Group (Subgroup)

Surface Meshing (Generation)

## Description

This **Filter** finds the *triple lines* in a surface mesh and saves them as a new **Edge Geometry**.

Preflight declares the edge and vertex lists with undetermined counts. The *Number of Features* array has one tuple per extracted edge. If *Copy Node Types* is enabled, the copied array follows the extracted vertices.

### What is a Triple Line?

A **Feature** is one region of the microstructure, for example one grain. Each Feature has a number, its
**Feature Id**. A surface mesh separates the Features with triangles. The **Face Labels** array stores,
for each triangle, the two Feature Ids on either side of that triangle.

A **triple line** is a line where three or more Features meet. The **Filter** checks each edge of the
mesh. It collects the Feature Ids of all triangles that use that edge. If the edge has three or more
different Feature Ids, the edge is a triple line segment.

- Three different Feature Ids: the edge is part of a *triple line*.
- Four or more different Feature Ids: the edge is part of a *quadruple point line*.

An edge where only two Features meet is part of a normal grain boundary. It is not a triple line, even
when many triangles use that edge.

![Fig. 1: Four grains from the Small IN100 data set meet at one quadruple point. The green lines are the triple lines that this Filter extracts. Each line is where three of the grains meet, and the four lines meet at the quadruple point.](Images/ExtractTripleLines_Definition.png)

### Where to Use This Filter in a Pipeline

The **Filter** uses the **Triangle Geometry** that you give it. The triple lines are always exactly on
that mesh. If you smooth the mesh first, the triple lines follow the smoothed surface.

A typical pipeline is:

1. Create the surface mesh with [Create Surface Mesh (QuickMesh)](QuickSurfaceMeshFilter.md),
   [Create Surface Mesh (Surface Nets)](SurfaceNetsFilter.md), or
   [Create Surface Mesh (M3C Multi-Material Marching Cubes)](M3CSurfaceMeshingFilter.md).
2. Smooth the mesh with [Laplacian Smoothing](LaplacianSmoothingFilter.md).
3. Extract the triple lines with this **Filter**.

If you run this **Filter** before the smoothing step, you get the triple lines of the mesh before
smoothing.

| Before smoothing | After smoothing |
|------------------|-----------------|
| ![Triple lines extracted from the unsmoothed mesh](Images/ExtractTripleLines_BeforeAfterSmoothing_1.png) | ![Triple lines extracted after Laplacian Smoothing](Images/ExtractTripleLines_BeforeAfterSmoothing_2.png) |

Fig. 2: The same 40 x 40 x 40 voxel part of Small IN100, meshed with QuickMesh. Left: the triple lines
of the unsmoothed mesh follow the voxel steps. Right: the triple lines of the same mesh after
Laplacian Smoothing follow the smoothed surface.

### Parameter Guidance

#### Include Exterior Triple Lines

Any negative **Face Label** means the space outside the volume. All negative values count as
one outside region. All three surface meshing filters listed above write `-1` for this region.

- **Off (default):** the **Filter** ignores all negative labels. You get only the triple lines inside the volume.
- **On:** the **Filter** treats the outside as one more region. A grain boundary that touches the
  outside surface of the volume then becomes a triple line. You get many more segments.

**Feature Id 0** is treated as a normal Feature. Only negative values mean "outside".
Feature 0 counts toward the three regions needed for a triple line, even when this option is off.
This also applies if your data uses Feature 0 for background or bad data.

| Include Exterior Triple Lines: Off | Include Exterior Triple Lines: On |
|------------------------------------|-----------------------------------|
| ![Interior triple lines only](Images/ExtractTripleLines_ExteriorOff.png) | ![Triple lines that include the outside surface](Images/ExtractTripleLines_ExteriorOn.png) |

Fig. 3: Left: with the option off, the **Filter** finds only the triple lines inside the volume.
Right: with the option on, the grain boundaries on the outside surface of the volume are also triple
lines.

#### Copy Node Types

When this option is on (the default), the **Filter** copies the **Node Types** value of each vertex from
the surface mesh onto the new vertices. Some filters need a Node Types array, for example
[Laplacian Smoothing](LaplacianSmoothingFilter.md), which can also smooth an **Edge Geometry**. Turn the
option off when your **Triangle Geometry** has no Node Types array. Node Types is never used to decide
which edges are triple lines.

### Required Input Sources

- **Triangle Geometry** and **Face Labels** -- produced by
  [Create Surface Mesh (QuickMesh)](QuickSurfaceMeshFilter.md),
  [Create Surface Mesh (Surface Nets)](SurfaceNetsFilter.md), or
  [Create Surface Mesh (M3C Multi-Material Marching Cubes)](M3CSurfaceMeshingFilter.md).
  **Face Labels** must have one tuple for each triangle.
- **Node Types** (only when *Copy Node Types* is on) -- produced by the same surface meshing filters.
  It must have one tuple for each vertex of the **Triangle Geometry**.

Preflight compares the available counts for each input. For example, if the number of triangles
depends on execution, the **Face Attribute Matrix** can still give the required number of **Face Labels**
tuples. The filter checks the final counts before it reads the mesh. A mismatch gives error **-57402**
for **Face Labels** or **-57403** for **Node Types** when *Copy Node Types* is on.

### Created Outputs

The new **Edge Geometry** contains:

- A vertex list with only the vertices that are on a triple line. The coordinates are copied from the
  surface mesh.
- An edge list with the triple line segments.
- **Number of Features** (one value for each edge): `3` when three Features meet at the edge. `4` when
  four **or more** Features meet. The value is never larger than 4.
- **Node Types** (one value for each vertex, only when *Copy Node Types* is on).

The new **Edge Geometry** has its own copy of the vertices. If you change or delete the
**Triangle Geometry** later, the triple lines do not change. If you need the triple lines to match a
changed mesh, run this **Filter** again.

The order of the output is the same on every computer. The vertices are in the same order as in the
surface mesh. The edges are sorted by their vertex numbers.

![Fig. 4: The triple lines of the smoothed mesh in Fig. 2, colored by Number of Features. Red edges have 3 Features. The short yellow edges have 4 Features. In a voxel-based mesh, these edges occur where four grains meet at a voxel edge.](Images/ExtractTripleLines_NumFeatures.png)

## Algorithm

The **Filter** first finds candidate vertices. A candidate is a vertex that touches at least three
regions. It processes the vertices in batches. Each batch contains at most 8,388,608 vertices
(about 8 million).

1. For one batch, read all input triangles and their Face Labels in order. Record up to three different
   region labels for each vertex in that batch. Set a candidate bit for each vertex with three labels.
2. Repeat for the next batch. The input triangles and labels are read once per batch.
3. Read the triangles once more. Collect up to four different region labels for each edge whose two
   endpoints are candidates. Keep the edge if it borders at least three regions.
4. Sort the selected edges. Copy only their vertices into the output geometry. Copy Node Types when
   requested. Store the region count for each edge, with counts above four stored as `4`.

Every triangle that uses an edge also uses both endpoints. The regions bordering an edge therefore
also touch both endpoints. The candidate check cannot remove a triple line.

The working memory contains:

- 1 bit per input mesh vertex for the candidate flags.
- About 12 bytes per vertex in one batch. The default maximum is about 96 MiB (101 MB).
  The batch label sets are released before the next batch is allocated.
- One hash-map entry for each candidate edge, roughly 50 bytes per entry. The exact size depends on
  the platform and the hash-map allocation overhead.
- 16 bytes per selected output edge for its source indices and region count, plus vector capacity
  overhead. Vertex compaction reserves a further 16 bytes per output edge for source vertex indices.

These amounts exclude the input and output data arrays. Only the candidate bits scale with all input
vertices. The label sets are limited to one batch. The edge tables scale with candidate or selected
edges, which can still be numerous in a complex mesh. Smaller batches use less memory but read the
input more times.

When a source or destination coordinate array, or a copied Node Types array, uses out-of-core
storage, vertex copying uses a source read page and a contiguous output block. Selected source
indices are visited in order. A read page is kept until the next selected index falls outside it.
When the edge list or Number of Features array uses out-of-core storage, endpoints and counts are
written in contiguous blocks. Each phase keeps the original direct loops when all of its arrays
are resident in memory.

The copy buffers use a working-memory grant from the cache memory budget. For a block of `C`
vertices, the buffer payload is `24*C` bytes, or `26*C` bytes when Node Types are copied. For a block
of `C` edges, it is `17*C` bytes. The two phases use separate grants and release their buffers before
the next phase. Block sizes follow the actual grants. If a grant cannot hold one vertex or edge,
the filter returns an error. Increase the cache memory budget or finish other processing before
retrying. Output resizing has its own memory requirements before these copy phases.

These grants bound the additional copy-buffer payload. They do not bound the candidate bits,
classification batches, edge tables, or compact source-index vector described above. Cancellation
can leave resized output with only some blocks written. A failed bulk transfer stops copying and
returns the store error.

If no triple lines are found, the **Filter** creates an empty Edge Geometry and returns a warning.
The warning reports the **Include Exterior Triple Lines** setting. No edge borders three or more
Features with that setting. If the mesh should contain triple lines, check that its triangles share
vertices. Two triangles share an edge only when they use the same vertex indices at both ends. A mesh
with duplicated vertices, such as an imported STL, has no shared edges; merge coincident vertices first.

% Auto generated parameter table will be inserted here

## Example Pipelines

- (10) Small IN100 Triple Lines

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the
[DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where
the community of DREAM3D-NX users can help answer your questions.
