# Threshold Maximum Connected Components Image Filter

## Group (Subgroup)

NXImageProcessing (Segmentation)

## Description

This filter selects a lower intensity threshold with a **component-count heuristic**: it compares the numbers of connected regions at two candidate thresholds and narrows the interval. It does not guarantee a global maximum. The input is a scalar cell array in the selected image geometry. Integer and floating inputs produce the same fixed **uint8** output type, with one byte per pixel or voxel. Output values are **Inside Value** and **Outside Value**; the threshold itself is not saved as an image.

In **Enter a cutoff** and **Use full image range**, a pixel is inside when its native intensity is at or above the selected lower threshold and at or below the upper limit for that mode. Both bounds are inclusive. The search uses **face connectivity**, which joins pixels through shared edges in 2-D or shared faces in 3-D. Diagonal contact alone does not join regions.

The filter stops if a candidate mask requires more than 4,294,967,295 contiguous foreground runs along X, even when those runs form fewer objects.

### Search score and stopping units

The score counts connected components of the would-be **nonzero output**, including components whose size is exactly **Minimum Object Size In Pixels**. This parameter counts pixels or voxels and defaults to *0*. Image spacing does not change the count or the two-intensity-unit stopping rule. Minimum Object Size In Pixels changes the search score. Small objects can remain in the final output.

**Inside Value** defaults to *1* and **Outside Value** defaults to *0*. Both are dimensionless uint8 values. With these defaults, the score counts in-band regions. Inside 0/Outside 1 scores the complement. If both values are nonzero, all pixels participate as foreground. If both are zero, none participate. A nonzero Outside Value can connect regions that would otherwise be separate.

The search stops when the interval is at most **2 input-intensity units** wide. This is an absolute rule for integers and floating inputs. It is not a relative tolerance or a measure of segmentation accuracy. For example, normalized values spanning 0 to 1 skip the search. For the values `[0,1,0,1]` at the default Inside and Outside settings, the integer midpoint rounds toward the lower endpoint to 0 and produces `[1,1,1,1]`. Floating-point input has midpoint 0.5 and produces `[0,1,0,1]`. In both cases the search stops before scoring alternate candidates. Scaling the intensities can change the selected mask. The right candidate wins only if its score is strictly greater; ties select the left candidate.

For floating input, native rounding can repeat the complete search state while the interval is still wider than 2. The filter stops, retains the candidate selected by the normal comparison, and issues one precision warning. It does not choose a different endpoint or perform an exhaustive search.

### Upper Boundary

Choose how to set the inclusive upper intensity limit.

| Mode | Effect |
| --- | --- |
| **Enter a cutoff** | Uses the finite **Upper Boundary** in input units. The default is 65,536. If the cutoff is still below the lowest finite pixel value after native conversion, the filter writes **Outside Value** everywhere and reports one warning. |
| **Use full image range** | Uses the maximum finite value in the actual image. This preserves the exact native maximum of an Int64 or UInt64 array. |
| **Select no pixels** | Writes **Outside Value** everywhere and skips the input scan and component search. This intentional selection is quiet. |

The numeric field is active only for **Enter a cutoff**. Switching away and back preserves a finite custom cutoff. For integer input, a numeric fraction truncates toward zero. For UInt8 input `[0, 2]`, a cutoff of −0.5 becomes 0. With the default output values, the mask is `[1, 0]` and the filter issues no warning. A high cutoff is limited to the native maximum.

**Select no pixels** describes which pixels qualify for Inside. If **Outside Value** is 7, the output contains 7 everywhere. A downstream filter that treats nonzero values as foreground will count those pixels.

Existing pipelines with a finite cutoff reopen in **Enter a cutoff** mode. The historical draft tokens `"+Infinity"` and `"-Infinity"` reopen as **Use full image range** and **Select no pixels**. The loader rejects an old explicit JSON null because its sign was lost. Recover the intended setting from the original pipeline or recreate that step with an explicit mode.

### Input with NaN or infinity

Finite pixels set the native search bounds. A NaN or infinity lies outside the finite band and receives **Outside Value**. If there are no finite pixels, every output pixel receives **Outside Value**. A nonzero Outside Value can connect regions or make the entire image foreground. Clean invalid intensities upstream before relying on object counts, fractions or boundaries.

### Numeric migration

The starting midpoint now includes the image minimum, and interval arithmetic avoids native integer overflow. This corrects offset, negative and wide-range cases. For input `[100,102]`, a nonbinding cap and Inside 1/Outside 0, the old starting threshold 1 gave mask `[1,1]`; the corrected midpoint 101 gives `[0,1]`. The output type is unchanged, but segmentation and downstream measurements can change. Constant images use their actual constant as the threshold.

Figure 1 shows the same offset in a 12-column, 6-row integer image. **Upper Boundary** is 65,536. In every row, the sixth pixel has intensity 100 and the seventh has intensity 102. Their previous mask values were 1 and 1. With the corrected lower threshold of 101, their mask values are 0 and 1. The number of inside pixels falls from 72 to 36.

![Fig. 1. Input intensities of 100 and 102, the previous all-inside mask, and the corrected mask with only the brighter half inside. Gray is Outside Value 0 and blue is Inside Value 1.](Images/ThresholdMaximumConnectedComponents_OffsetMidpoint.png)

## Algorithm

The two modes that search for components start by scanning for the native minimum and maximum of the finite pixels. **Select no pixels** writes the output directly. Existing resident spans are reduced directly; other stores are read serially into bounded owned buffers, whose independent blocks can be reduced in parallel. The filter does not create a full-image finite mask or convert the integer image to Float64. Initial, left and right integer midpoint calculations retain native 64-bit distinctions and their left/right rounding rules.

Each iteration performs two connected-component scans and compares their scores. 3-D counting reads budget-derived bands with a one-plane fallback and retains current/previous run planes. True 2-D counting uses bounded row blocks; very wide rows use bounded X tiles and provisional scratch, using disk storage for out-of-core input. These are shared traversal routes for resident and disk-backed arrays, with serial store I/O and stable owned compute buffers. Final classification and all-Outside fills use bounded writes.

Union-find and size tables still grow with the number of provisional foreground runs. Bounded staging is not a bound on total RAM. A provisional run ID beyond uint32 capacity, an allocation/addressability failure, or an I/O error stops execution. Search changes can change the number of full-image count passes and therefore CPU time and disk I/O. No fixed runtime improvement or legacy byte-parity guarantee is implied.

% Auto generated parameter table will be inserted here

## References

1) Urish KL, August J, Huard J. "Unsupervised segmentation for myofiber counting in immunofluorescent microscopy images". Insight Journal. ISC/NA-MIC/MICCAI Workshop on Open-Source Software (2005) https://insight-journal.org/browse/publication/40
2) Pikaz A, Averbuch, A. "Digital image thresholding based on topological stable-state". Pattern Recognition, 29(5): 829-843, 1996.

## Example Pipelines

The **AM Powder-Bed Layer Inspection** bookmark uses a finite cutoff of 255. [Example pipeline guide](https://github.com/BlueQuartzSoftware/simplnx/blob/develop/src/Plugins/NXImageProcessing/pipelines/06_AM_Powder-Bed_Layer_Inspection/06_AM_Powder-Bed_Layer_Inspection.md)

## License & Copyright

Please see the description file distributed with this plugin.

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
