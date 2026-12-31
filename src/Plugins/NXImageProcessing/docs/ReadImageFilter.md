# Read Image

## Group (Subgroup)

IO (Input)

## Description

Reads an image file into a newly created **Image Geometry**. This filter is dimension-aware: a single-page raster file is read as a 2D image (`Z = 1`), a multi-page TIFF is read as a 3D Z-stack (one page per Z slice), and a NRRD file is read as its native 2D or 3D volume. This filter does not depend on ITK. It uses stb_image for PNG/JPEG/BMP files, libtiff for TIFF files, and an ITK-free (zlib-only) reader for NRRD files.

In a multi-page TIFF, the first page (page 0) sets the component count and the stored data type. The output array has this data type, unless **Set Image Data Type** is on: then the filter converts the values to the **Output Data Type**. Each page that the filter reads must have the same component count, stored data type, width and height as page 0. Otherwise, the filter returns an error. The filter reads only the pages inside the Z crop. When it reads a single page (as Read Image Stack does), it reads only page 0. It does not check the pages that it does not read.

The following image types are supported:

- PNG (via stb)
- JPEG / JPG (via stb)
- BMP (via stb)
- TIFF / TIF, including multi-page TIFF read as a 3D Z-stack (via libtiff)
- NRRD (`.nrrd` attached, `.nhdr` detached) (ITK-free, zlib only)

All pages of a multi-page TIFF that the filter reads must have the same dimensions, component count, and scalar type. Before it reads any pixels, the filter compares the component count and stored data type of each of these pages with page 0. A difference is error `-50579`, for example when page 0 is 8-bit RGB and a later page is 8-bit grayscale. A page without the SamplesPerPixel tag also returns error `-50579`: the filter requires this tag on every page that it reads, as it does on page 0. While it reads, the filter compares the dimensions of each page with page 0. A difference is error `-2007`. This intentionally differs from DREAM3D 6.5.171, which could crash on mixed-page TIFF files (KI-053).

### NRRD Volumes

The **Length Unit** parameter labels the output geometry for both a full NRRD volume and a cropped volume.

For a [NRRD](https://teem.sourceforge.net/nrrd/format.html) input (attached single-file `.nrrd`, or detached `.nhdr` + external data file), the geometry is built directly from the NRRD header. Supported header features:

- `encoding: raw` and `encoding: gzip` (only the data segment is compressed).
- `endian: little` / `big` (multi-byte types are byte-swapped to host order).
- Scalar images and interleaved component images (a leading `vector`/`none` axis, e.g. RGB) — the component axis must be the fastest axis (axis 0).
- Axis-aligned `space directions` (spacing is the magnitude of each direction vector), scalar `spacings`, and `space origin`.
- A leading `none` entry in `space directions` marks the component axis. Once axis 0 is the component axis, a later spatial `none` uses 1 as the spacing on that axis. When `space directions` is absent, a spatial `nan`, `+nan`, or `-nan` entry in `spacings` uses 1 (any letter case).
- 2D images are loaded with `Z = 1`.

Unsupported NRRD header features produce explicit errors or warnings:

- `encoding` other than raw/gzip (ascii, hex, bzip2) → error.
- `type: block` and unrecognized types → error.
- A component axis that is not the fastest axis → error.
- Non-axis-aligned `space directions` (rotation / permutation) → **warning**; the rotation is dropped (simplnx `ImageGeom` is axis-aligned), spacing/origin are still extracted, and voxels are loaded in their stored order.

The origin, spacing, and cropping options apply to every backend. The data-type override applies to raster images. `.mha`/`.mhd` files are handled by the separate Read Mha File filter (which is transform-aware).

### Origin & Spacing Caveats

The user can optionally override the origin and spacing for the imported image. *Spacing* is the physical size of each pixel and *Origin* is the coordinate of the lower-left corner of the geometry; both are expressed in the same physical length units (for example microns). The default values from the input file will be used unless the user explicitly enables the "Set Origin" and/or "Set Spacing" options.

When **Set Origin** is enabled, the **Center Geometry on (0, 0, 0)** option controls centering. When on, the origin is set so that the center of the Image Geometry is at (0, 0, 0). **Origin (Physical Units)** applies when centering is disabled.

### Origin & Spacing Processing

The *Origin & Spacing Processing* parameter provides the following choices:

- **Preprocessed [0]**: Origin and spacing overrides are applied before any cropping operations.
- **Postprocessed [1]**: Origin and spacing overrides are applied after cropping operations.

### Output Data Type

The *Output Data Type* parameter provides the following choices:

- **uint8 [0]**: Convert image data to 8-bit unsigned integer.
- **uint16 [1]**: Convert image data to 16-bit unsigned integer.
- **uint32 [2]**: Convert image data to 32-bit unsigned integer.

### Data Type Conversion

The user can optionally convert the image data to a different data type by enabling the "Set Image Data Type" option. Conversion is performed by normalizing the source value against the source type's maximum and scaling to the destination type's maximum.

### Cropping Caveats

The user can crop the incoming image using the Cropping Options section. The cropping type options are:

- **No Cropping**: Read the full image into an image geometry
- **Voxel Subvolume**: Crop the image using voxel (pixel) coordinates
- **Physical Subvolume**: Crop the image using physical coordinates

Both subvolume cropping types have checkboxes to turn on/off cropping in the X, Y, and Z dimensions. For example, if **Physical Subvolume** is selected and only **Crop Y Dimension** is enabled, the image will be cropped in the Y dimension only using physical coordinate bounds. Z cropping only applies to a genuine multi-page/volume input (`Z > 1`); for a 2D image the Z crop flag is ignored. A pipeline saved before the Z controls were shown (`is_2d` is true in its cropping options) reads every Z slice.

A physical crop maximum equal to `origin + dimensions * spacing` on an axis includes the final cell on that axis. The maximum cell index is clamped to `dimensions - 1`. Physical coordinates use the Image Geometry's length units. A maximum beyond the upper bound still produces a warning and is clamped when the requested range overlaps the geometry.

A physical crop minimum below the Image Geometry's origin is clamped to the first cell when the requested range overlaps the geometry. Preflight reports warning `-50503`, and execution reads the clamped region. A physical crop bound that is NaN fails preflight with error `-50561`.

### Geometry Metadata Overrides

Each origin coordinate must be finite. Each spacing value must be finite and greater than zero. If a file value is invalid, the filter reports an error that names the file, axis, and value. Enable **Set Origin** or **Set Spacing** for the field named in the error and enter valid values. With **Postprocessed** selected, physical cropping uses the file metadata when it is valid. If an enabled override replaces an invalid field, the crop uses the replacement for that field.

A TIFF resolution tag with a zero or negative value requires **Set Spacing**. When a resolution tag is absent, the reader uses its default spacing.

## Required Input Sources

None — this filter reads directly from a single image file on disk.

% Auto generated parameter table will be inserted here

## Example Pipelines

## License & Copyright

Please see the description file distributed with this plugin.

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
