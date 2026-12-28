# Compute Attribute Array Frequency Histogram

## Group (Subgroup)

Statistics

## Description

This filter counts how many values fall in each of a set of equal-width intervals, called **bins**. It makes a separate histogram for each numeric **Data Array** in **Input Data Arrays**. Each histogram combines all components of its array.

### Selecting values

When **Use Mask Array** is enabled, **Mask Array** must have one Boolean or UInt8 component and the same tuple count as every selected array. A nonzero mask value selects every component of that tuple. A zero excludes the entire tuple. The filter skips NaN and both infinities when it determines the range, counts values and finds modes.

### Choosing the range

**Number of Bins** is a dimensionless count of at least 1. Bin bounds use the units of the input array. The bin indices start at zero.

- **Automatic range** uses the smallest and largest selected finite values. The final bin includes the maximum. If all selected finite values equal *v*, bin zero contains all of them and each pair of bounds is *(v, v)*.
- **Use Custom Min & Max Range** applies the same limits to each input. Enter finite values with **Min Value** less than **Max Value**. Fractional limits are valid for integer arrays. The filter includes **Min Value** and excludes **Max Value**. Values outside this interval do not increase any count. The custom limits apply even when every input value is the same.

For example, with two automatic bins, the values *0, 127, 128, 255* give the intervals *[0, 127.5)* and *[127.5, 255]*. Each count is 2. With custom bounds *0* and *255*, the second count is 1 because 255 is excluded.

### Values on a boundary

The filter rounds each boundary once to the nearest Float64 value. For a value inside the range, it uses the last bin whose stored lower bound is less than or equal to the value. For example, with 10 bins from *0* to *1*, the Float64 value *0.3* belongs to bin 3. If rounding gives several bins the same lower bound, the exact range minimum still belongs to bin zero. The automatic maximum of a nonconstant array always belongs to the final bin.

For Int64 and UInt64 data, a boundary outside the interval *[−2⁵³, 2⁵³]* can round to the same Float64 value as a neighboring integer. At these boundaries, the filter compares the original integer to the exact boundary before rounding. Different bins can therefore show identical bounds. Use the reported counts instead of recomputing membership from rounded bounds.

### Interpreting the results

**Bin Counts** contains one UInt64 count per bin. Each **Bin Ranges** tuple contains the lower and upper bounds as Float64 values. **Most Populated Bin** contains the zero-based index of the first bin with the largest count and that count, both as UInt64. If all counts are zero, the pair is *(0, 0)*.

When **Calculate Modal Bin Ranges** is enabled, the **mode** is the selected finite value that occurs most often. The filter finds all tied modes before it applies custom limits. Each mode in range contributes its bin's stored pair to **Modal Bin Ranges**, a Float64 **Neighbor List**. The pairs follow the modes in ascending order. If each value occurs once, all values are modes. Two distinct modes in the same bin give two copies of the pair. A mode outside the custom range contributes no pair.

An empty array or a mask that selects no tuples cannot supply an automatic range and causes error `-23766`. If values are selected but none are finite, the counts are zero, automatic bounds are NaN and the modal list is empty. Custom bounds remain available even when no values qualify.

A failure or cancellation can leave partial output for one or more arrays. Use the results only after the filter finishes successfully.

### Existing pipelines

Automatic bounds now end at the observed maximum. Older versions added 1 to the maximum, so counts and modes can move to different bins. Check any thresholds or measurements that depend on the previous bins. Both range outputs now use Float64. Check downstream filters that require the input array's original type. Each pair occupies 16 bytes before compression or storage overhead.

> **Custom range validation:** When **Use Custom Min & Max Range** is enabled, Min Value must be strictly less than Max Value. Reversed bounds previously returned error `-23760` during execution. Both reversed and equal bounds now return error `-57298` during preflight. Existing pipelines with equal custom bounds must specify a nonzero range or disable the custom range option. Scripts that handle error `-23760` for this filter should be updated accordingly.

### Required Input Sources

Any numeric Data Array can supply the values. For a histogram for each feature, use [Compute Attribute Array Frequency Histogram (Feature)](ComputeArrayHistogramByFeatureFilter.md).

## Example Data

The [Old Faithful data set](http://www.r-tutor.com/elementary-statistics/quantitative-data/frequency-distribution-quantitative-data) contains 272 geyser eruptions. These rows show the duration and wait time in minutes.

~~~text

 Duration, Wait Time
 {3.6,79},
 {1.8,54},
 {3.333,74},
 {2.283,62},
 {4.533,85},
 {2.883,55},
 {4.7,88},
~~~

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

The filter reads the input and optional mask in pages. For Int8 and UInt8 arrays, one pass counts each of the 256 possible values. The filter uses these frequencies to find the automatic range and add the counts to the bins. For other numeric types, an automatic range needs one pass to find the finite extrema and another to count values. A custom range needs only one input pass for the counts. The filter writes the bin pairs and counts in pages. Working space for counts and boundaries grows with the number of bins.

Modal ranges require an additional pass. In memory, the filter keeps a frequency for each distinct finite value. With disk-backed input or masks, it sorts values in blocks and merges the blocks using temporary files. Allow disk space for two copies of the selected finite values. Both paths use the same bin rules as the counts. The list can grow to one pair per distinct selected finite value. If the list or temporary file is too large, select fewer tuples or disable **Calculate Modal Bin Ranges**.

% Auto generated parameter table will be inserted here

## Example Pipelines

+ Confidence Index Histogram (CI_Histogram.d3dpipeline)

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
