# Write Image

## Group (Subgroup)

NXImageProcessing (IO)

## Description

Writes a 2D image or a series of 2D slices from an **Image Geometry**. The output filename extension selects the encoder. Use raw output to keep quantitative pixel values, or enable *Create Color Table* to export a color preview.

### Raw pixel formats

With *Create Color Table* off (the default), preflight checks the input type and number of components against the output format.

| Output format | Accepted pixel types | Input components per pixel |
| --- | --- | --- |
| PNG, JPEG/JPG, BMP | uint8 | 1, 3, 4 |
| TIFF/TIF | uint8, uint16, float32 | 1, 3, 4 |
| MHA (MetaImage) | int8, uint8, int16, uint16, int32, uint32, int64, uint64, float32, float64 | 1, 2, 3, 4, 10, 11, 36 |

Use TIFF or MHA for raw float32 measurements and MHA for raw float64 measurements. These floating-point exports preserve finite values, NaN and the sign of each infinity, including when *Use Mask Array* is on. MHA stores the selected plane's origin and spacing with its compressed pixel data.

For a single-component floating-point input, enable *Create Color Table* to write an RGB PNG. PNG preserves the color bytes. JPEG uses lossy compression and drops the alpha channel of a four-component input.

### Inline color table

Enable *Create Color Table* and choose a color scheme under *Select Preset...*. The input must have one numeric component per pixel. The writer accepts all ten pixel types listed for MHA and sends three uint8 components (red, green, blue) per pixel to the encoder.

The writer finds the smallest and largest **finite** values across the entire volume, including finite values excluded by a mask. Every slice uses that same range. The finite minimum maps to the first preset color. When the range spans two or more values, the finite maximum maps to the last color.

An unmasked NaN, positive infinity or negative infinity receives the first preset color. That color is black for *Grayscale* and white for *X Ray*. If all finite values are equal, they also receive this color. An image containing only nonfinite values exports successfully without a nonfinite-data warning. The first color alone cannot distinguish a valid minimum from a nonfinite value.

The writer keeps integer differences exact before computing the color fraction. With *Grayscale* and uint32 input `[0, 8421505, 16777217]`, the middle pixel in a lossless PNG has RGB `(127, 127, 127)`. The same preset and input give `(128, 128, 128)` in the array produced by [Create Color Map](../SimplnxCore/CreateColorMapFilter.md).

### Masked pixels

Enable *Use Mask Array* to select a *Mask Array* and *Masked Color (RGB)*. The switch is independent of *Create Color Table*. Masking affects the output pixels only in color-table mode.

Use a single-component boolean or uint8 mask with the same tuple shape `[Z, Y, X]` as the input image. A mask with the same tuple count but a different shape can pass preflight and fail during the write. A false or zero mask value selects the masked color for that pixel, even when the intensity is NaN or infinite. A true or nonzero value selects the preset color for the intensity. The default masked color is black. Choose a distinct color to make excluded pixels visible.

![Fig. 1. Two Grayscale PNG exports of the same eight input intensities, printed below the pixels. With the mask off, zero and nonfinite values appear black. With the mask on, pixels 3, 4, 7 and 8 appear red. The two pixels with intensity 4 stay white.](Images/WriteImage_MaskedGrayscale.png)

### Plane, filenames and orientation

*Plane* selects the order of the slice series. **XY** steps along Z, **XZ** along Y and **YZ** along X. A single slice uses the exact output filename. A series appends the slice index to the filename stem, starting at *Index Offset*. With an offset of 0, *Total Number of Index Digits* set to 3 and *Fill Character* set to `0`, an eight-slice series runs from `section_preview_000.tif` through `section_preview_007.tif`.

*Flip About X Axis* reverses the row order in each output image. *Flip About Y Axis* reverses the pixel order within each row. The default, *None*, preserves the original order.

Each encoded slice replaces its destination atomically. If a later slice fails or the export is cancelled, earlier completed files can remain in the output folder.

### Physical scale bar

*Add Physical Scale Bar* adds a white band below the image containing a black bar and its physical length. The band is 8% of the slice height, rounded to the nearest pixel, with a minimum of 24 pixels. Preflight reports the padded image size. The writer flips the image data before adding the band, so the bar stays upright.

The scale bar requires positive, finite spacing along the horizontal axis. The labeled physical length is at most one quarter of the slice width and is rounded to the nearest pixel for drawing. Metric lengths use a readable SI prefix, other named units retain their geometry label, and an unspecified unit displays the number alone.

The scale bar produces 8-bit RGB output. Use a uint8 input with 1, 3 or 4 components, or enable *Create Color Table* for a single-component input. For a four-component input the scale-bar image uses the RGB channels and drops alpha.

### Required input sources

Select an **Image Geometry** and a matching **Cell Data** array. These can come from [Read Image](ReadImageFilter.md), [Read Images [3D Stack]](ReadImageStackFilter.md) or an upstream filter that computes an image array.

Saved pipelines that name the original ITK Write Image filter use it when ITKImageProcessing is available. Otherwise NXImageProcessing uses this filter in its place.

## Algorithm

Both storage paths use the same finite range, mask priority and color sampling. Color-table mode scans scalar values in pages of at most 1 MiB, then converts and writes one RGB slice at a time.

- **In memory.** When the image and any selected mask are resident, the writer reads one XY, XZ or YZ slice from each required array.
- **Out of core.** When the image or selected mask is disk-backed, the writer reads XY slices individually. For XZ and YZ, it can read adjacent slices together within its working-memory grant. The preferred group size is 64 MiB, or one slice if larger. It writes each slice in the same order as the in-memory path.

% Auto generated parameter table will be inserted here

## Example Pipelines

Bookmark 19 imports eight numbered serial sections and writes **Section Intensity** as a raw XY TIFF series. [Serial-Section Stack Reconstruction](https://github.com/BlueQuartzSoftware/simplnx/blob/develop/src/Plugins/NXImageProcessing/pipelines/19_Serial-Section_Stack_Reconstruction/19_Serial-Section_Stack_Reconstruction.md)

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3D-NX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
