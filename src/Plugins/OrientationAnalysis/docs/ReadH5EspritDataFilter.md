# Read Bruker Nano Esprit Data (.h5)

## Group (Subgroup)

IO (Input)

## Description

This filter reads a single `.h5` file (the HDF5-based EBSD export from Bruker Nano's Esprit software) into a new **Image Geometry**. Reading the file directly lets the data be used immediately by other filters, instead of having to first build an intermediate `.h5ebsd` file. A **Cell Attribute Matrix** (per-pixel data) and an **Ensemble Attribute Matrix** (per-phase data) are created to hold the imported EBSD information. The user currently has no control over the names of the created **Attribute Arrays**.

All selected scans must have the same number of columns and rows; otherwise, the filter reports an error.

Each measurement is placed at the grid cell named by its own `X BEAM` and `Y BEAM` values, not at its position in the file. Esprit can store measurements in acquisition order, which differs from grid order for a few percent of the points. If the beam coordinates do not cover every cell of the `NCOLS` x `NROWS` grid exactly once, the filter stops with an error that names the first offending point.

The scan stores an **orientation** at every pixel as three **Euler angles** (three angles, in the Bunge Z-X-Z convention, describing how the measured crystal at that pixel is rotated relative to the sample).

The **Scan Names** stacking order controls placement along the **Image Geometry** Z direction. **Low to High** places the first selected scan at the lowest Z slice. **High to Low** places it at the highest Z slice and places the last selected scan at the lowest Z slice. A single scan has the same placement in either order. High to Low output intentionally differs from DREAM3D 6.5.171, which ignored this setting (errata KI-011).

| User interface before entering a proper "Z Spacing" value and selecting which scans to include. |
|-------|
|![](Images/ReadEspritH5_1.png)|

| User interface AFTER setting the "Z Spacing" and selecting files.  |
|-------|
|![](Images/ReadEspritH5_2.png)|

The **Origin** and **Z Spacing (Microns)** parameters supply the output origin and Z spacing. The filter reads X and Y spacing from the file without an override. A stored zero step uses unit spacing. An invalid origin or spacing that reaches geometry creation produces an error that identifies the Image Geometry.

## Notes About Reference Frames

The user should be aware that simply reading the file then performing operations that are dependent on the proper crystal reference frame (the axes fixed to the crystal lattice) and sample reference frame (the axes fixed to the physical specimen) will be undefined or simply **wrong**. To bring the crystal and sample reference frames into coincidence, rotations may need to be applied to the data. The recommended filters are:

+ [Rotate Euler Reference Frame](RotateEulerRefFrameFilter.md)
+ [Rotate Sample Reference Frame](../SimplnxCore/RotateSampleRefFrameFilter.md)

If the data has come from a TSL acquisition system and the settings of the acquisition software were in the default modes, the following reference frame transformations may need to be performed based on the version of the OIM Analysis software being used to collect the data:

+ Sample Reference Frame: 180<sup>o</sup> about the <010> Axis
+ Crystal Reference Frame: 90<sup>o</sup> about the <001> Axis

The user also may want to assign un-indexed pixels to be ignored by flagging them as "bad". The [Multi-Threshold Objects](../SimplnxCore/MultiThresholdObjectsFilter.md) filter can be used to define this *mask* by thresholding on values such as *Mean Angular Deviation (MAD)* > xx. The **Mean Angular Deviation (MAD)** is a per-pixel metric describing how well the indexed solution fit the measured pattern (lower is better).

+ Note: If the X Step or Y Step within the HDF5 file for a scan is ZERO, those values will be set to 1.0 micron when the filter runs. This is needed
as the user has no effective way to fix the HDF5 file. If the user needs a different
spacing value, the user can utilize the [Set Origin & Spacing (Image Geom)](../SimplnxCore/SetImageGeomOriginScalingFilter.md) filter.

### Downstream Processing

Once the reference frames are correct, the imported Euler angles are typically converted to other orientation representations (quaternions, and so on) with [Convert Orientation Representation](ConvertOrientationsFilter.md) before computing misorientations, segmenting grains, or generating pole figures.

### Required Input Sources

None — this filter reads directly from a `.h5` file on disk.

### Header validation

Every selected scan must contain phase IT numbers from 1 through 230 and positive scan dimensions. XSTEP and YSTEP must be finite and positive; an exact zero retains the default spacing of 1 micrometer. When Import Pattern Data is enabled, PatternHeight and PatternWidth must be positive. Preflight reports invalid header values before it creates the geometry.

Scans must share grid dimensions, spacing, and phase tables; imported patterns require matching unsigned 8-bit datasets shaped (points, height, width) in every scan.

% Auto generated parameter table will be inserted here

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
