# Read Zeiss TXM/TXRM Files

## Group (Subgroup)

IO (Read)

## Description

This filter will read the entire volume or optionally a cropped subvolume from a .txm or .txrm file. These files are Zeiss X-ray computed tomography (xCT) reconstruction files.

The filter reads the volume into a new **Image Geometry**. By default, it uses the spacing from the file and sets the origin to zero. The filter uses micrometers for both values. Enter any replacement origin or spacing in micrometers. The voxel values are stored in a **Cell Attribute Matrix** (default name *Cell Data*) in a single-component array (default name *CT_Data*). The created array uses the source file's data type. Preflight accepts `float32`, `uint16` and `uint8`. It reports error `-33522` for an unsupported type.

The cropping type options in the Cropping Options section are `No Cropping` to read the full volume into an image geometry, `Voxel Subvolume` to read a subvolume into an image geometry using voxel coordinates, and `Physical Subvolume` to read a subvolume into an image geometry using physical coordinates.  Both subvolume cropping types have checkboxes to turn on/off cropping in each of the X, Y, and Z dimensions.  So for example, if the cropping type `Physical Subvolume` is selected, `Crop Y Dimension` is turned on, and `Crop X Dimension` and `Crop Z Dimension` are turned off, then the incoming volume will be cropped in the Y dimension only and the cropping bounds will be in physical units.

A physical crop maximum equal to `origin + dimensions * spacing` on an axis includes the final cell on that axis. The maximum cell index is clamped to `dimensions - 1`. Physical coordinates use the Image Geometry's length units. A maximum beyond the upper bound still produces a warning and is clamped when the requested range overlaps the geometry. A physical crop bound that is NaN fails preflight with error `-50561`.

## WARNING

Be aware of how large of data you are reading into DREAM3D-NX as these files can become quite large and will overwhelm the visualization system.
It is recommended that you view the data as a "2D Slice/Image View" or "Volume Render" view.

## Required Input Sources

None — this filter reads directly from a `.txm` or `.txrm` file on disk.

### Geometry Metadata Overrides

**Set Origin** replaces the input origin with the X, Y, and Z coordinates you provide. **Set Spacing** replaces the input spacing with the X, Y, and Z spacings you provide. Origins must be finite. Spacing must be finite and greater than zero. If a stored value is invalid, the reader reports the file and the invalid axis. Enable the corresponding setting to supply valid values. The default origin is zero. The filter uses the replacement values before it computes the physical crop.

% Auto generated parameter table will be inserted here

## References

This code uses the MIT licensed OLESS software library.

## Example Pipelines

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
