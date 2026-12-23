# Compute Attribute Array Statistics

## Group (Subgroup)

Statistics

## Description

This filter computes statistics for a single-component array, either for the whole array or for each group of tuples with the same ID.

Select one or more statistics. **Length** counts the selected values. **Number of Unique Values** counts distinct selected values. These counts are dimensionless. Minimum, maximum, mean, median, mode, summation and population standard deviation have the units of the input. For a frequency histogram, use [Compute Attribute Array Frequency Histogram](ComputeArrayHistogramFilter.md).

### Selecting values and outputs

- With **Use Mask Array**, supply a single-component Boolean or UInt8 mask with the same tuple count as the input. A true or nonzero mask value selects the corresponding tuple.
- **Find Mode** accepts signed and unsigned integers. Boolean and floating-point arrays do not support this option. For a whole array, the mode list contains all values tied for the highest frequency in ascending order.
- For Boolean input, the sum counts true values. The mean is the fraction `p` of selected values that are true. The population standard deviation is `sqrt(p * (1 - p))`.
- **Length** uses UInt64. **Number of Unique Values** uses Int32. Minimum, maximum and mode retain the input type. The other statistics use Float32, so large values can lose precision.
- For floating-point input, **Minimum** and **Maximum** skip NaN values. **Median** and **Number of Unique Values** sort all NaN values after every number and count them as one value. A selected NaN makes **Summation**, **Mean** and **Standard Deviation** NaN.

### Standardizing the data

Select **Find Mean** and **Find Standard Deviation** to use **Standardize Data**. The filter stores the result next to the input and leaves the input unchanged. For a whole array, it computes each result in Float64: the distance of the value from the mean, divided by the population standard deviation, rounded once to Float32. The result is dimensionless. When the standard deviation is zero, every selected value of that array or group is NaN in the output.

With grouping enabled, each selected value uses the statistics of its own group. The reported statistics describe the original values. Masked-out tuples keep their initial output values.

### Precision

For a whole array, the filter adds integer values exactly, at any count and magnitude, and computes the mean, the standard deviation and the standardized values in Float64. It rounds each result once to Float32. A constant array has a standard deviation of exactly zero.

With **Compute Statistics Per Feature/Ensemble**, the per-feature results use an older calculation that rounds the mean in Float32. The same values can therefore give a slightly different **Summation**, **Mean** and **Standard Deviation** with the option on and off.

Whole-array results can differ slightly from those of earlier DREAM3D-NX versions:

- **Summation** of integer input whose sum passes the 64-bit range is now exact before rounding.
- **Mean** divides in Float64 instead of Float32.
- **Standard Deviation** uses the Float64 mean and corrects for its rounding. It is exactly zero for a constant array.
- Standardized values use the Float64 terms for every input type.
- **Median** of wide input, requested without mode or unique count, averages the two middle values in 64-bit arithmetic.

### Median

Enable **Find Length** when you enable **Find Median**. The filter orders the selected values
within each group. For an odd count, it returns the middle value. For an even count, it
averages the two middle values. For example, the median of *1, 1, 2, 2* is *1.5*.
An empty group has a median of *0*. Use **Length** to distinguish it from a group whose
median is zero.

The filter uses 64-bit arithmetic to avoid overflow when averaging large values. The
**Median** array stores 32-bit floating-point values. Large integers and high-precision
inputs can round, and a result beyond the output range can become infinity.

### Destination Attribute Matrix

Choose a new **Destination Attribute Matrix** at the top level of the data structure, inside a geometry or inside a data group. An attribute matrix cannot contain another attribute matrix.

![Destination inside the DataContainer geometry](Images/Compute_Array_Statistics_1.png)

![Destination inside the Statistics group](Images/Compute_Array_Statistics_2.png)

### Feature Range Type

With **Compute Statistics Per Feature/Ensemble**, the filter groups the input by **Cell Feature Ids**. A **feature** can represent a grain. An **ensemble** can represent a phase. Use the ID array that identifies the groups you want to compare.

| Range type | IDs represented by the output rows |
|---|---|
| *None* | Zero through the largest observed ID |
| *Ignore Feature 0* | One through the largest observed ID |
| *Shrink To Fit* | The smallest through the largest observed ID |
| *Padded Custom Range* | Every ID in the requested range, including IDs outside the observed range |
| *Minimum Size in Custom Range* | The overlap of the requested range and the observed range |

The **Custom Feature ID Range** uses inclusive integer bounds. Set the upper bound to `-1` to use the largest observed ID. Otherwise, the upper bound must exceed the nonnegative lower bound. Except with *None*, an indexing array gives the source ID for each output row. Check **FeatureHasData** before using a row because an ID in the range can have no selected values.

### Required Input Sources

Select a scalar array from an earlier processing step or from imported data. When grouping is enabled, **Cell Feature Ids** must be a single-component Int32 array with the same tuple count as the input. A segmentation filter such as [Segment Features (Scalar)](ScalarSegmentFeaturesFilter.md) can create these IDs.

## Algorithm

For a whole array, the filter reads resident values in place and reads disk-backed values in pages. It processes independent blocks in parallel. The working-memory grant limits the size of disk-backed pages and the number of simultaneous histograms. When the grant cannot hold the minimum working set, the filter processes small pieces of at most a few MiB without a reservation, so it finishes with the same results.

- For Boolean and 8-bit or 16-bit integer values, the filter counts each possible value. It combines the counts and computes statistics in value order.
- For wider integers and floating-point values, it computes partial sums and extrema in fixed blocks of 1 MiB of input values. It combines the partial results in input order. When standard deviation is requested, a second pass sums the differences of each value from a first estimate of the mean, measured from the minimum, and corrects the estimate with them.
- For wider types, median, mode and unique count require additional work. For resident input, the filter copies the selected values. When median is the only order statistic, it selects the middle value or values directly. For mode or unique count, it sorts the copy once. Disk-backed or mixed inputs use an external sort when available. Otherwise the filter can read the data repeatedly to find successive distinct values.
- Standardization uses a separate pass after the reduction buffers are released.

The block boundaries and the order of addition stay the same when storage, page size, thread count or requested order statistics change. Floating-point addition rounds intermediate results. Adding block sums can therefore give a different result from adding values one at a time, especially when positive and negative values nearly cancel.

Grouped calculations keep separate accumulators for the requested IDs. The memory required for those accumulators grows with the number of output rows.

% Auto generated parameter table will be inserted here

## Example Pipelines

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
