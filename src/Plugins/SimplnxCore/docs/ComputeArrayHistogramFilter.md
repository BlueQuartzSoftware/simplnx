# Compute Attribute Array Frequency Histogram

## Group (Subgroup)

Statistics

## Description

This filter counts how many values fall in each of a set of equal-width intervals, called **bins**. It makes a separate histogram for each numeric **Data Array** in **Input Data Arrays**. Each histogram combines all components of its array.

### Selecting values

When **Use Mask Array** is enabled, **Mask Array** must have one Boolean or UInt8 component and the same tuple count as every selected array. A nonzero mask value selects every component of that tuple. A zero excludes the entire tuple. The filter skips NaN and both infinities when it determines the range, counts values and finds modes.

### Choosing the range

**Number of Bins** is a dimensionless count of at least 1. Bin bounds use the units of the input array. A value on an interior boundary belongs to the bin that starts there.

- **Automatic range** uses the smallest and largest selected finite values. The final bin includes the maximum. If all selected finite values equal *v*, bin zero contains all of them and each pair of bounds is *(v, v)*.
- **Use Custom Min & Max Range** applies the same limits to each input. Enter finite values with **Min Value** less than **Max Value**. Fractional limits are valid for integer arrays. The filter includes **Min Value** and excludes **Max Value**. Values outside this interval do not increase any count.

For example, with two automatic bins, the values *0, 127, 128, 255* give the intervals *[0, 127.5)* and *[127.5, 255]*. Each count is 2. With custom bounds *0* and *255*, the second count is 1 because 255 is excluded.

### Interpreting the results

**Bin Counts** contains one UInt64 count per bin. Each **Bin Ranges** tuple contains the lower and upper bounds as Float64 values. **Most Populated Bin** contains the zero-based index of the first bin with the largest count and that count, both as UInt64. If all counts are zero, the pair is *(0, 0)*.

When **Calculate Modal Bin Ranges** is enabled, the **mode** is the selected finite value that occurs most often. The filter finds all tied modes before it applies custom limits. Each mode in range contributes its bin's stored pair to **Modal Bin Ranges**, a Float64 **Neighbor List**. Two distinct modes in the same bin give two copies of the pair. A mode outside the custom range contributes no pair.

An empty array or a mask that selects no tuples cannot supply an automatic range. If values are selected but none are finite, the counts are zero, automatic bounds are NaN and the modal list is empty. Custom bounds remain available even when no values qualify.

### Existing pipelines

Automatic bounds now end at the observed maximum. Older versions added 1 to the maximum, so counts and modes can move to different bins. Check any thresholds or measurements that depend on the previous bins. Both range outputs now use Float64. Check downstream filters that require the input array's original type. Each pair occupies 16 bytes before compression or storage overhead.

Some Int64 and UInt64 values beyond 2⁵³ in magnitude round to the same Float64 value. Different bins can therefore show identical bounds. The counts use the original integer values. Use the reported counts instead of recomputing membership from rounded bounds.

### Required Input Sources

Any numeric Data Array can supply the values. For a histogram for each feature, use [Compute Attribute Array Frequency Histogram (Feature)](ComputeArrayHistogramByFeatureFilter.md).

## Example Data

Using the "Old Faithful" geyser data set from the [R site](http://www.r-tutor.com/elementary-statistics/quantitative-data/frequency-distribution-quantitative-data) (272 eruptions; the full data set is not reproduced here), the first few rows of the *Duration* and *Wait Time* columns are:

 Duration, Wait Time
 {3.6,79},
 {1.8,54},
 {3.333,74},
 {2.283,62},
 {4.533,85},
 {2.883,55},
 {4.7,88},
    ..

### Example Output

The durations range from 1.6 to 5.1 minutes. Use custom limits of 1.5 and 5.5 minutes and 8 bins. Each bin spans 0.5 minutes.

~~~text
 [1.5,2)            51
 [2,2.5)            41
 [2.5,3)             5
 [3,3.5)             7
 [3.5,4)            30
 [4,4.5)            73
 [4.5,5)            61
 [5,5.5)             4
~~~

### Example Plot

![Example Plot of the Frequency Data from the Old Faithful data set](Images/HistogramExample.png)

## Algorithm

The filter reads the input and optional mask in pages. An automatic range needs one pass to find the finite extrema and another to count values. A custom range needs only the counting pass. The working space for counts and bounds grows with the number of bins.

Modal ranges require an additional pass. In memory, the filter keeps a frequency for each distinct finite value. With disk-backed input or masks, it sorts values in blocks and merges the blocks using temporary files. Allow disk space for two copies of the selected finite values. Both paths use the same bin rules as the counts.

% Auto generated parameter table will be inserted here

## Example Pipelines

+ Confidence Index Histogram (CI_Histogram.d3dpipeline)

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
