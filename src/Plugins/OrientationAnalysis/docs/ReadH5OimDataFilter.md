# Read EDAX OIMAnalysis Data (.h5)

## Group (Subgroup)

IO (Input)

## Description

This filter reads a single `.h5` file (the HDF5-based EBSD export from EDAX OIM Analysis software) into a new **Image Geometry**. Reading the file directly lets the data be used immediately by other filters, instead of having to first build an intermediate `.h5ebsd` file. A **Cell Attribute Matrix** (per-pixel data) and an **Ensemble Attribute Matrix** (per-phase data) are created to hold the imported EBSD information. The user currently has no control over the names of the created **Attribute Arrays**.

All selected scans must have the same number of columns and rows; otherwise, the filter reports an error.

The scan stores an **orientation** at every pixel as three **Euler angles** (three angles, in the Bunge Z-X-Z convention, describing how the measured crystal at that pixel is rotated relative to the sample). When stacking multiple slices into a 3D volume, the *Z Spacing* parameter sets the out-of-plane distance between adjacent slices in microns, and the *Origin* parameter sets the location of the volume's corner in microns.

![User interface before entering a proper "Z Spacing" value and selecting which scans to include.](Images/ReadEDAXH5_1.png)

![User interface AFTER setting the "Z Spacing" and selecting files.](Images/ReadEDAXH5_2.png)

The **Origin** and **Z Spacing (Microns)** parameters supply the output origin and Z spacing. The filter reads X and Y spacing from the file without an override. Invalid in-plane spacing or origin produces a geometry validation error that identifies the Image Geometry.

## Notes About Reference Frames

The user should be aware that simply reading the file then performing operations that are dependent on the proper crystal reference frame (the axes fixed to the crystal lattice) and sample reference frame (the axes fixed to the physical specimen) will be undefined or simply **wrong**. To bring the crystal and sample reference frames into coincidence, rotations may need to be applied to the data. The recommended filters are:

- [Rotate Euler Reference Frame](RotateEulerRefFrameFilter.md)
- [Rotate Sample Reference Frame](../SimplnxCore/RotateSampleRefFrameFilter.md)

If the data has come from a TSL acquisition system and the settings of the acquisition software were in the default modes, the following reference frame transformations may need to be performed based on the version of the OIM Analysis software being used to collect the data:

- Crystal Reference Frame: 90<sup>o</sup> about the <001> Axis
- Sample Reference Frame: 180<sup>o</sup> about the <010> Axis

### Important Consideration for Sample Reference Frame

If the user is importing more than a single slice from the HDF5 file and using the [Rotate Sample Reference Frame](../SimplnxCore/RotateSampleRefFrameFilter.md) filter,
the user should **CHECK** the option **ON** for "Perform Slice By Slice Transform".

## Algorithm

The **Scan Names** stacking order controls placement along the **Image Geometry** Z direction. **Low to High** places the first selected scan at the lowest Z slice. **High to Low** places it at the highest Z slice and places the last selected scan at the lowest Z slice. A single scan has the same placement in either order. High to Low output intentionally differs from DREAM3D 6.5.171, which ignored this setting (errata KI-011).

Phase values are clamped and Euler components are interleaved into their output array; scalar measurements, including X and Y positions, are copied at that scan's tuple offset. Pattern data uses the same tuple offset multiplied by its pattern component count. Output arrays are written in bounded bulk transfers, which supports out-of-core output storage.

### Optional Fit and SEM Signal

Some OIM HDF5 files do not contain the *Fit* or *SEM Signal* datasets. The filter creates the *Fit* array only when every selected scan contains a *Fit* dataset, and the same rule applies to *SEM Signal*. When only some of the selected scans contain the dataset, preflight reports warning `-9593` and the array is not created. All other scalar channels are required, and a missing one is an error.

### X Position and Y Position

The *X Position* and *Y Position* arrays hold the location where the microscope measured each pixel. The values are in microns and are copied from the file without change:

- The *Origin* parameter does not change these values. They can differ from the cell positions of the **Image Geometry**.
- These arrays contain no Z coordinate. Each slice keeps the X and Y values from its selected scan, which can differ between scans.

## Thresholding out Unindexed Scan Points

The user also may want to assign un-indexed pixels to be ignored by flagging them as "bad". The [Multi-Threshold Objects](../SimplnxCore/MultiThresholdObjectsFilter.md) filter can be used to define this *mask* by thresholding on values such as *Confidence Index* > xx or *Image Quality* > desired quality. **Confidence Index** and **Image Quality** are per-pixel metrics that describe how reliable each individual measurement is.

## Downstream Processing

Once the reference frames are correct, the imported Euler angles are typically converted to other orientation representations (quaternions, and so on) with [Convert Orientation Representation](ConvertOrientationsFilter.md) before computing misorientations, segmenting grains, or generating pole figures.

## Required Input Sources

None — this filter reads directly from a `.h5` file on disk.

### Header validation

Every selected scan must contain supported phase Symmetry values and positive nColumns and nRows. Step X and Step Y must be finite and greater than zero. When Import Pattern Data is enabled, Pattern Height and Pattern Width must be positive. Preflight reports invalid header values before it creates the geometry.

Scans must share grid dimensions, spacing, and phase tables; imported patterns require matching unsigned 8-bit datasets shaped (points, height, width) in every scan.

% Auto generated parameter table will be inserted here

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
