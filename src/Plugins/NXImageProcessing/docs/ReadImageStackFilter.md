# Read Images [3D Stack]

## Group (Subgroup)

IO (Input)

## Description

Reads a numbered sequence of 2D image files and stacks them into a 3D volume. This filter does not depend on ITK; it uses stb_image for PNG/JPEG/BMP files and libtiff for TIFF files. The per-slice read is delegated to the [Read Image](ReadImageFilter.md) filter, so any option available there (data type conversion, origin/spacing overrides, 2D cropping) is also available per-slice here.

Supported image types:

- PNG (via stb)
- JPEG / JPG (via stb)
- BMP (via stb)
- TIFF / TIF (via libtiff)
- NRRD (`.nrrd`, `.nhdr`)

Each file gives one slice. For a multi-page TIFF or a 3D NRRD file, the filter reads only the first page or Z slice and reports warning `-2005`.

### File List and Slice Ordering

The stack is defined by a file list rather than a single file. The user supplies an input directory plus a numeric naming pattern (a file prefix, suffix, file extension, and the start/end index with a padding digit count). The filter expands that pattern into an ordered list of files, where each file becomes one Z-slice of the resulting 3D volume. The first file in the list becomes Z = 0, the next file Z = 1, and so on, so the numeric ordering of the file names directly determines the slice order along the Z axis. The total number of files becomes the Z dimension of the created **Image Geometry**.

### Processing Order

Image operations are applied in the following order:

1. Read image
2. Crop image (X / Y in 2D; Z applied across the stack)
3. Resample image
4. Convert to grayscale
5. Flip image in X or Y

### Origin & Spacing Caveats

The filter will create a new **Image Geometry**. The user can optionally override the origin and spacing for the created geometry. *Spacing* is the physical size of each voxel and *Origin* is the coordinate of the lower-left-back corner of the volume; both are expressed in the same physical length units (for example microns). The default values from the input files will be used unless the user explicitly enables the "Set Origin" and/or "Set Spacing" options.

### Origin & Spacing Processing

The *Origin & Spacing Processing* parameter provides the following choices:

- **Preprocessed [0]**: Origin and spacing overrides are applied before the image cropping step.
- **Postprocessed [1]**: Origin and spacing overrides are applied after the image flipping step.

When **Preprocessed** is selected, the processing order becomes:

1. Read image
2. Set origin and spacing values
3. Crop image
4. Resample image
5. Convert to grayscale
6. Flip image in X or Y

When **Postprocessed** is selected, the processing order becomes:

1. Read image
2. Crop image
3. Resample image
4. Convert to grayscale
5. Flip image in X or Y
6. Set origin and spacing values

### Resampling Caveats

Use **Resample Images** to choose how the filter reads each image.

- *Do Not Resample (0)* keeps the original pixel counts.
- *Scaling (1)* multiplies each cropped X and Y pixel count by **Scaling (%)** and divides by 100. The filter drops any fractional pixel and keeps at least one pixel per axis. For example, at 150%, a 10 × 5 image becomes 15 × 7 pixels. The spacing changes inversely with the percentage, so discarding a fractional pixel can shorten the physical width or height.
- *Exact X/Y Dimensions (2)* uses the pixel counts in **Exact 2D Dimensions (Pixels)** directly. The filter calculates the X and Y spacing from the size of each cropped image. Rounding the spacing to Float32 does not change the requested counts.

For the *Scaling* pixel counts, the filter uses the shortest decimal percentage that gives the saved Float32 value. For example, 33.3% of 1,000 pixels gives 333 pixels.

In all three modes, the Z dimension is the number of images left after Z cropping. A *Postprocessed* spacing override changes the final spacing without changing the pixel counts.

### Valid Parameter Values

In *Scaling (1)* mode, **Scaling (%)** must be finite and at least 1.
In *Exact X/Y Dimensions (2)* mode, each value in **Exact 2D Dimensions (Pixels)** must be a whole number of at least 1.
The filter checks the total pixel count across all selected slices.
If the stack is too large, decrease **Scaling (%)** or **Exact 2D Dimensions (Pixels)** for the selected mode, or select fewer slices.

If preflight cannot calculate a valid output cell count or spacing, it warns and uses a temporary size for the preview.
The filter calculates the size again as it reads each image. If that calculation fails, it stops before it copies that image.
If rounding the spacing puts a pixel center at or beyond the far edge, the filter copies the nearest edge pixel on that axis.
Images copied earlier can remain in the output.

### Grayscale Conversion

When *Convert To GrayScale* is enabled, RGB image data is converted to a scalar grayscale array using the luminosity algorithm. The luminosity algorithm computes each gray value as a weighted sum of the red, green, and blue channels (gray = wR·R + wG·G + wB·B), where the weights come from the supplied *Color Weighting* values (dimensionless). This produces a perceptually weighted brightness rather than a simple channel average. Only uint8 input DataArrays with at least 3 components are supported for grayscale conversion. Scalar input is rejected during preflight.

When grayscale conversion is enabled, each weight must be finite and nonnegative, and at least one weight must be greater than zero. The filter divides the weights by their sum. When the weights already sum to 1.0, it uses the entered weights unchanged. Otherwise, preflight shows the normalized weights and the entered sum.

### Output Data Type

The *Output Data Type* parameter provides the following choices:

- **uint8 [0]**: Convert image data to 8-bit unsigned integer.
- **uint16 [1]**: Convert image data to 16-bit unsigned integer.
- **uint32 [2]**: Convert image data to 32-bit unsigned integer.

Preflight reads only the first file's image header. During execution, the filter checks each decoded slice kept by the Z crop before further processing or copying it into the stack. When *Set Image Data Type* is off, the first file in the list sets the stack's output type, also when the Z crop removes that file. If a slice cannot match the stack's output type, error `-23534` names the file and the expected and actual types. Earlier slices may already have been written when this error occurs. Mixed uint8 and uint16 slices can be read together when *Set Image Data Type* converts them to the same output type. This intentionally differs from the failure described in DREAM3D 6.5.171 errata KI-051.

### Cropping Caveats

The user can crop the incoming image geometry using the Cropping Options section. The cropping type options are:

- **No Cropping**: Read the full volume into an image geometry
- **Voxel Subvolume**: Read a subvolume into an image geometry using voxel coordinates
- **Physical Subvolume**: Read a subvolume into an image geometry using physical coordinates

Both subvolume cropping types have checkboxes to turn on/off cropping in each of the X, Y, and Z dimensions. A Z crop moves the Z origin to the first kept slice. A postprocessed origin override replaces this shifted origin after cropping.

Physical Z cropping includes the final slice when its maximum equals the upper stack bound (`origin.z + number of files × spacing.z`), without a warning. For a crop that overlaps the stack, the filter clamps a minimum below the origin to the first slice with warning `-50503`. It clamps a maximum above the upper bound to the last slice with warning `-50565`. Preflight also reports warnings from the per-image read and resampling operations. A physical Z bound that is NaN fails preflight with error `-23526`.

### Image Operations

The user can select to flip the images about the X or Y axis during import.

### Geometry Metadata Overrides

Each origin coordinate must be finite. Each spacing value must be finite and greater than zero. If a slice has an invalid file value, the filter reports an error that names the file, axis, and value. Enable **Set Origin** or **Set Spacing** for the field named in the error and enter valid values. With **Postprocessed** selected, the filter uses the replacement during slice cropping if the stored value is invalid.

A TIFF resolution tag with a zero or negative value requires **Set Spacing**. When a resolution tag is absent, the reader uses its default spacing.

## Required Input Sources

None — this filter reads from a file list of image files on disk.

![Figure 1](Images/import_image_stack_fig_1.png)
![Figure 2](Images/import_image_stack_fig_2.png)
![Figure 3](Images/import_image_stack_fig_3.png)

% Auto generated parameter table will be inserted here

## Example Pipelines

## License & Copyright

Please see the description file distributed with this plugin.

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
