# Otsu Multiple Thresholds Image Filter

## Group (Subgroup)

NXImageProcessing (Thresholding)

## Description

This filter separates a scalar image into intensity classes and writes an 8-bit unsigned label for each pixel.

- **Number Of Histogram Bins** sets the number of intensity intervals used to fit the thresholds. **Number Of Thresholds** sets the number of class boundaries. One threshold separates two classes.
- **Label Offset** sets the first class label. Add the number of thresholds to the offset to find the last class label. The last label must be at most 255.
- **Valley Emphasis** favors thresholds in sparsely populated intensity intervals. It can help when the object occupies a small part of the image.
- **ReturnBinMidpoint** uses the midpoint of a threshold bin instead of its upper edge. The thresholds use the units of the input intensities.

### Input Data Warning

NaN values in the input data can lead to undefined behavior. Only finite selected samples contribute to the histogram.

### Mask and excluded labels

Enable **Use Mask Array** to fit the thresholds from part of the image. Select a scalar Boolean or unsigned 8-bit **Mask Array** with one value per input pixel. A zero or false value excludes the pixel. Any nonzero value selects it.

Each excluded pixel receives **Excluded Label**, which defaults to 255. Choose a value outside the ordinary class interval. If the mask excludes every pixel, the filter writes the excluded label throughout the output.

Use the mask or an explicit exclusion rule in downstream measurements that must omit these pixels. A mask can change the thresholds and the labels of selected pixels, as Figure 1 shows.

### Example of a mask changing the fitted classes

Figure 1 shows a crop from the NIST melt-pool frame in the *AM Melt-Pool and Track Inspection* example. The input is the example’s **Sigmoid Contrast** array. Both runs use two thresholds, 128 histogram bins, **Valley Emphasis**, and **Label Offset** 0. The unmasked run fits all 45,720 pixels in the frame. The masked run fits the 1,925 pixels inside the rectangle.

![Fig. 1. The same input crop with labels fitted to the full frame and to a rectangular mask. Blue shades show classes 0, 1, and 2. Purple shows Excluded Label 255.](Images/OtsuMultipleThresholds_MeltPoolMask.png)

Pixels A and B have the same input value of 113.36183081015406. Both receive label 1 without a mask. Pixel A at (143, 40) stays inside the mask and changes to label 2 when the thresholds are fitted again. Pixel B at (157, 20) lies outside the mask and receives label 255. Coordinates are zero-based (column, row) in the full frame.

### Older pipelines

Pipelines saved before the mask options were added load with **Use Mask Array** off. Corrected treatment of samples on bin edges can change thresholds and labels even for finite, unmasked images. Recheck downstream selections and measurements that use these labels.

Very large integer intensities can round to the same value during fitting, and an unusable intensity range can stop the filter with a numeric error.

## Algorithm

The filter groups selected finite intensities into histogram bins. It uses Otsu's method to find thresholds that separate those intensities into classes. A pixel whose intensity equals a threshold goes in the lower class.

% Auto generated parameter table will be inserted here

## Example Pipelines

- [AM Melt-Pool and Track Inspection](https://github.com/BlueQuartzSoftware/simplnx/blob/develop/src/Plugins/NXImageProcessing/pipelines/07_AM_Melt-Pool_and_Track_Inspection/07_AM_Melt-Pool_and_Track_Inspection.md)

## License & Copyright

Please see the description file distributed with this plugin.

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
