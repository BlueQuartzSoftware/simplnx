# Compute GBCD

## Group (Subgroup)

Statistics (Crystallography)

## Description

This **Filter** computes the Grain Boundary Character Distribution (GBCD) for a **Triangle Geometry**. The GBCD is a statistical description of the types of grain boundaries present in a polycrystalline material. It answers the question: *"What fraction of the total grain boundary area has a given misorientation and boundary plane orientation?"*

### What is the GBCD?

In a polycrystalline material, grains meet at boundaries. Each boundary can be described by five parameters:

- **3 parameters** for the *misorientation* -- the rotational difference between the crystal orientations of the two grains on either side of the boundary
- **2 parameters** for the *boundary plane normal* -- the direction the boundary surface faces, expressed in the crystal reference frame

The GBCD is a histogram over this 5-dimensional space. It records how much grain boundary area exists for each combination of misorientation and boundary plane orientation, normalized so that a random distribution would give a value of 1.0. Results are reported in *multiples of a random distribution* (MRD), so a value of 2.0 means there is twice as much boundary of that type as would be expected in a random polycrystal.

### How This Filter Works

1. For each triangular face on the grain boundary mesh, the filter identifies the two grains on either side.
2. It computes the misorientation between the two grains and determines the boundary plane normal in the crystal reference frame.
3. Crystal symmetry is applied to map each boundary into a unique representation.
4. The boundary is placed into the appropriate bin of the 5D histogram, weighted by its area.
5. The result is normalized by the total boundary area.

### Choosing the spacing

**GBCD Spacing (Degrees)** accepts values from **2° to 180°**, inclusive. Start with the default of **9°**.
Smaller values give finer angular resolution, but they spread the same boundary data over more bins.
With too few measured boundaries, many bins can be empty.

| Spacing | Bins per **Crystal Structures** entry | Output size per entry |
|---|---:|---:|
| 9° | 800,000 | 6.1 MiB |
| 5° | 15,116,544 | 115 MiB |
| 2° | 1,476,225,000 | 11 GiB |

Multiply the size per entry by the number of entries, including the background. The filter also
keeps a temporary buffer in RAM as large as the entire output, even when the output is on disk.
At 2°, two phases plus the background require about 33 GiB for the output and another 33 GiB
for the buffer. Increase the spacing to reduce memory use.

Binning takes more time as the number of triangles and the number of crystal symmetry operator
pairs increase. Normalization and writing the output visit every bin, including empty ones.
At 2° these steps process about 1,845 times as many bins as at 9°.

For example, a mesh with 10,000 triangles, two triclinic phases and a background entry took
about 0.05 seconds at 9°, 0.20 seconds at 5° and 21 seconds at 2°. These are median times from
three in-memory runs per spacing on an Intel Core i9-13900K. Larger meshes, higher crystal
symmetry and disk storage can increase the time.

### Note

Only boundaries between grains of the same phase are included in the calculation. The GBCD can be visualized by using the [Write GBCD Pole Figure (GMT 5)](WriteGBCDGMTFileFilter.md) or [Compute GBCD Pole Figure](ComputeGBCDPoleFigureFilter.md) filters.

For an alternative approach to computing the GBCD using continuous metrics instead of binning, see the [Compute GBCD (Metric-Based Approach)](ComputeGBCDMetricBasedFilter.md) filter.

### Required Input Sources

This filter operates on a grain-boundary surface mesh and requires the following upstream steps:

- **Triangle Geometry** -- produced by a surface meshing filter such as [Create Surface Mesh (QuickMesh)](../SimplnxCore/QuickSurfaceMeshFilter.md), optionally followed by [Laplacian Smoothing](../SimplnxCore/LaplacianSmoothingFilter.md).
- **Face Labels** -- produced alongside the mesh by [Create Surface Mesh (QuickMesh)](../SimplnxCore/QuickSurfaceMeshFilter.md). Every nonnegative Face Label, including a label on a skipped face, must be a valid tuple index into the Feature arrays, or the filter stops with error `-5351`.
- **Face Normals** -- produced by [Compute Triangle Normals](../SimplnxCore/TriangleNormalFilter.md).
- **Face Areas** -- produced by [Compute Triangle Areas](../SimplnxCore/ComputeTriangleAreasFilter.md).
- **Feature Euler Angles / Feature Phases** -- the feature-level average Euler angles and phases. Get the orientations from [Compute Feature Average Orientations](ComputeAvgOrientationsFilter.md) and the phases from [Compute Feature Phases](../SimplnxCore/ComputeFeaturePhasesFilter.md).
- **Crystal Structures** -- ensemble-level array read from EBSD data or created by [Create Ensemble Info](CreateEnsembleInfoFilter.md).

## References

[1] G. S. Rohrer, "Grain boundary energy anisotropy: a review," *Journal of Materials Science*, vol. 46, pp. 5881-5895, 2011. DOI: [10.1007/s10853-011-5677-3](https://doi.org/10.1007/s10853-011-5677-3)

[2] G. S. Rohrer, "Measuring and Interpreting the Structure of Grain-Boundary Networks," *Journal of the American Ceramic Society*, vol. 94, no. 3, pp. 633-646, 2011. DOI: [10.1111/j.1551-2916.2011.04384.x](https://doi.org/10.1111/j.1551-2916.2011.04384.x)

## Algorithm

The filter computes the 5D grain boundary character distribution by iterating over all triangle faces in chunks. For each triangle, the Euler angles of the two adjacent features are used with all pairs of crystal symmetry operators to compute the symmetric misorientation and the crystal normal direction. These are mapped to a 5D GBCD bin index. The triangle's area is accumulated into the corresponding bin. After all triangles are processed, the histogram is normalized by total face area per phase to produce a distribution in multiples of the random distribution (MRD).

For both in-memory and out-of-core data, the filter reads the feature orientations, phases and crystal structures once. It processes up to 50,000 triangles at a time and computes their bin indices in parallel. It writes the full histogram after normalization.

% Auto generated parameter table will be inserted here

## Example Pipelines

+ `(08) Small IN100 GBCD`

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
