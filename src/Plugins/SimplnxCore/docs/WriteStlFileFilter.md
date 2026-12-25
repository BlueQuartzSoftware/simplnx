# Write STL Files from Triangle Geometry

## Group (Subgroup)

IO (Output)

## Description

***WARNING:*** The filter now provides implicit overflow capabilities for very large datasets, but **this will lead to many duplicated vertices being produced**. Be sure to run a cleaning algorithm when importing these files into DREAM3DNX or other software. For more info see below.

This **Filter** can generate a single or multiple binary STL (StereoLithography) files for a given **Triangle Geometry**. The vertex coordinates written to each STL file are in the **Triangle Geometry**'s physical units.

### File Grouping Type

The *File Grouping Type* parameter provides the following choices:

- **Features [0]**: The user must supply a 2-component Int32 array (a **FaceLabels**-style array) where the two values for each triangle are the **Feature** IDs on either side of that triangle. One STL file is written per feature.
- **Phases and Features [1]**: The same 2-component Face Labels array as Features. The second array, Face Phases, is a face-level Int32 array with 2 components, one tuple per triangle: the phase on each side of the triangle, in the same order as the Face Labels. Each file is named `{prefix}Ensemble_{phase}_Feature_{id}.stl`, using the phase on the first triangle where the Feature appears.
- **Single File [2]**: The entire Triangle Geometry is saved as a single STL file.
- **Part Index [3]**: The user must supply a single-component Int32 array at the triangle level that indicates which part each triangle belongs to.

Each array required by the selected grouping must have one tuple per triangle. If an earlier filter determines the triangle count during execution, preflight still checks any known row count in the **Face Attribute Matrix**. A mismatch gives error **-27888**. For *Phases and Features*, preflight also rejects different known counts for *Face Labels* and *Face Phases* (**-27889**). *Single File* uses neither array.

The filter checks the final counts before writing. If the vertex list, triangle list or a required array still has an undetermined count, execution stops with error **-79012** before opening an output file.

### Overflow files

The writer limits each file to 2,147,483,647 triangles. When the triangle count is known and exceeds that limit, preflight warns that *Single File* will produce overflow files (**-27871**). For the other grouping modes, preflight warns that a group may exceed the limit (**-27875**). Only groups that exceed the limit need overflow files.

The writer appends `_overflow_1`, `_overflow_2` and so on before the file extension. Each STL file stores the vertex coordinates for its triangles. Vertices shared across files appear in each file.

## Required Input Sources

- **Triangle Geometry** -- a surface mesh produced by a surface-meshing filter such as [Create Surface Mesh (QuickMesh)](QuickSurfaceMeshFilter.md).
- **Face Labels** (only when grouping by feature) -- a 2-component array, on the triangle/face data, holding the two **Feature** IDs on either side of each triangle. This is produced by the same surface-meshing step, for example [Create Surface Mesh (QuickMesh)](QuickSurfaceMeshFilter.md).

% Auto generated parameter table will be inserted here

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
