# Compute Attribute Array Frequency Histogram (Feature)

## Group (Subgroup)

Statistics

## Description

This filter counts the finite values in each **bin** (a numerical interval) for each **Feature** and each selected numeric array. A feature is a group of cells with the same positive integer ID. Use [Compute Attribute Array Frequency Histogram](ComputeArrayHistogramFilter.md) for one histogram across all selected tuples of an array.

### Required Input Sources

- **Cell Feature Ids** contains one Int32 label per tuple. [Segment Features (Scalar)](ScalarSegmentFeaturesFilter.md) can produce these labels.
- **Input Data Arrays** contain measurements for the same tuples in the same order. Each array must have the same tuple count as **Cell Feature Ids**. Each finite component contributes one sample. For example, two selected tuples *(0, 1)* and *(2, 3)* in one feature give four samples.
- When **Use Mask Array** is enabled, **Mask Array** must contain one Boolean or UInt8 component per tuple and have the same tuple count as the inputs. A true or nonzero value selects the entire tuple. A zero excludes it.

ID zero is background. Negative IDs do not contribute. The filter ignores NaN and both infinities when it calculates limits, counts and modes.

### Choosing the range

**Number of Bins** is a dimensionless integer count of at least 1. Each bin has a lower and upper bound in the units of the input array. Bin indices start at zero.

- With automatic limits, each feature uses its own finite minimum and maximum. The last bin includes the maximum. If every finite sample equals *v*, bin zero contains all samples and each pair of bounds is *(v, v)*.
- When **Use Custom Min & Max Range** is enabled, all features and arrays use the same finite limits. **Min Value** must be less than **Max Value**. The interval includes **Min Value** and excludes **Max Value**. Fractional limits are valid for integer data. Custom limits apply to constant data too.

Bins divide the interval into equal widths before rounding. The filter stores the boundaries as Float64 pairs. A sample at an interior boundary enters the bin on its right. If several starts round to the same value, the rightmost start applies. An exact lower endpoint goes in bin zero and an included upper endpoint goes in the final bin.

For Int64 and UInt64 data, a boundary outside the interval from −2⁵³ through 2⁵³ can fall between integers that Float64 cannot distinguish. The filter uses the exact boundary to classify those integers. Adjacent reported bounds can be equal even when the bin contains samples. Use the stored counts when you need the distribution.

### Reading feature results

The row index equals the feature ID. The largest nonnegative ID before masking sets the last row. If all IDs are negative or the input is empty, the outputs have zero rows. IDs with large gaps can require substantial storage. For *B* bins, the numeric outputs use *24B + 16* bytes per row per input array.

**Bin Counts** stores *B* UInt64 sample counts per row. **Bin Ranges** stores *2B* Float64 components in lower, upper order. For example, the four samples above with two automatic bins give counts *[2, 2]* and ranges *[0, 1.5, 1.5, 3]*. **Most Populated Bin** stores two UInt64 components, the first bin index with the largest count and that count. Its value in the example is *[0, 2]*.

When **Calculate Modal Bin Ranges** is enabled, a **mode** is a most frequent finite sample value before the custom range excludes any samples. The Float64 neighbor list contains one stored pair per in-range mode, in ascending order of mode value. Distinct modes can give duplicate pairs. The example gives *[0, 1.5, 0, 1.5, 1.5, 3, 1.5, 3]* because all four values occur once. An excluded mode adds no pair.

Row zero, unused IDs and rows with no selected finite samples have zero counts, winner *(0, 0)* and an empty modal list when enabled. Automatic bounds are NaN for these rows. Custom bounds remain available.

### Using saved pipelines

Earlier pipelines can keep their parameter keys and output names. Set distinct custom limits or disable the custom range. Check downstream filters for Float64 bin and modal ranges, even when the input is an integer array. Results can change for background cells, arrays with multiple components, and values at or near a boundary.

### Migrating C++ histogram code

Include `simplnx/Utilities/Histogram/HistogramBins.hpp` and use `nx::core::histogram`. The filter UUID and parameter keys are unchanged. Read the outputs for both bin and modal ranges as Float64.

1. Replace `statistics_calculations::FindHistogramRange` with `Range::Automatic(extent)` after calling `Extent::observe` on eligible native values, or use `Range::Custom(lower, upper)` for explicit limits. Use `Range::SharedAutomatic` when several inputs share observed limits. This preserves the rule for the upper endpoint.
2. Replace `GenerateHistogram`, `GenerateHistogramAtComponent`, `GenerateHistogramFunctor`, `GenerateHistogramImpl` and `InstantiateHistogramImplFunctor` with a pass over the desired values or component. First call `MakeBins(range, count, cancel, edgeBudget)` and `Prepare<T>(definition, cutBudget, cancel)` once per domain. Check both results and cancellation before using the returned objects.
3. Replace `HistogramBinPolicy`, `CalculateIncrement` and `CalculateBin` with `prepared.classify(value)`. Increment a UInt64 count only when the result contains an index.
4. Replace both `FillBinRanges` overloads and `FindModalBinRange` with `definition.pair(index)`. For modes, classify the native value with the same prepared bins used for counting. Store the two Float64 bounds at offsets `2 * index` and `2 * index + 1`.

For a valid bin index in a row of stored pairs, you can still use `nx::core::histogram_utilities::serial::BinRangeIndex(index)` from `simplnx/Utilities/HistogramUtilities.hpp`. It returns the offset of the lower bound in that row. The upper bound follows at the next offset.

## Algorithm

The filter reads IDs in blocks to determine the output size. It processes one selected array at a time. With modes disabled, if the counters and ranges fit the working memory budget, it reads the selected values once for custom limits or twice for automatic limits.

For modes or larger groups, the filter groups finite samples by feature ID and native value. With any disk-backed input, mask or output, the filter uses a registered external sorter if available. With resident data or no available sorter, it sorts bounded batches and merges larger runs in temporary files. When modes are enabled, a preliminary pass over the sorted values measures the required list sizes. One pass over each sorted group then finds the limits and mode frequencies. A second pass counts the samples and collects modal pairs. The filter writes numeric results one row at a time.

Working memory must hold a histogram row and read buffers. With modes enabled, each reported mode needs 16 bytes in the final list. A resident list also needs working space to copy the largest row. A disk-backed list can retain all rows in memory. The filter budgets for row metadata, all modal pairs and a second copy of the pairs during the write. It includes lists retained from earlier input arrays. If memory is insufficient, select fewer arrays, renumber sparse IDs, reduce **Number of Bins** or disable **Calculate Modal Bin Ranges**. If the filter fails or you cancel it, earlier writes can remain. Discard partial results.

% Auto generated parameter table will be inserted here

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
