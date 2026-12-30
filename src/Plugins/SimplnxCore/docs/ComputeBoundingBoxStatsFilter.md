# Compute Statistics Within Bounding Boxes

## Group (Subgroup)

Statistics

## Description

This filter computes statistics for a scalar numeric array within each supplied bounding box. A **Cell** can belong to several overlapping boxes or to none. Unlike [Compute Attribute Array Statistics](ComputeArrayStatisticsFilter.md), this filter cannot standardize a cell against a single group.

Select the statistics you need. **Mode** requires integer input. Boolean arrays are not supported. **BoundsHasData** is false for an empty box. Check this flag before using the statistics.

| Statistic               | Primitive Type                      |
|-------------------------|-------------------------------------|
| Length                  | unsigned 64-bit integer             |
| Minimum                 | same type as input                  |
| Maximum                 | same type as input                  |
| Mean                    | 32-bit float                        |
| Median                  | 32-bit float                        |
| Mode                    | same type as input                  |
| Standard Deviation      | 32-bit float                        |
| Summation               | 32-bit float                        |
| Number of Unique Values | signed 32-bit integer               |

The *Unified Bounds Array* is a 6-component **DataArray** that contains the lower XYZ bound and upper XYZ bound for each bounding box. The component ordering is `{Min-X, Min-Y, Min-Z, Max-X, Max-Y, Max-Z}`. These bounds are expressed in the **Geometry**'s physical coordinate units (the same length units as the geometry's origin and spacing, typically microns). This ordering is provided so the user knows how to format imported external data. The [Compute Feature Bounding Boxes](ComputeFeatureBoundsFilter.md) filter's *Unified Array* option produces a correctly formatted array for input to this filter.

The user must select or create a destination **Attribute Matrix** in which the computed statistics are stored. When selecting an existing **Attribute Matrix**, a reasonable choice is the **Attribute Matrix** that the *Unified Bounds Array* comes from. However, the only requirement is that the number of tuples in the selected destination **Attribute Matrix** match the number of tuples (boxes) in the *Unified Bounds Array*. This requirement is enforced during preflight. If the option to create a new **Attribute Matrix** is selected, it is created in the supplied **Geometry**, sized appropriately.

### Summation, Mean and Standard Deviation

The filter counts cells with an integer. The sum can exceed the range of the input type. For example, two UInt8 cells with values 200 and 200 give a sum of 400, a mean of 200 and a standard deviation of 0.

For **Int64** input, the filter keeps an exact integer sum for each box while every partial sum fits in Int64. Before an addition would exceed either limit, the filter switches that box to compensated Float64 summation for the rest of the calculation. This prevents integer overflow, but the result can then round even if the final sum fits in Int64. The filter converts a completed integer sum to Float64 before calculating the mean or storing the sum.

**Standard Deviation** uses the population formula. The filter divides the sum of squared differences from the mean by the number of cells, then takes the square root. It uses the Float64 mean even if you do not request a Mean array. The results have the same units as the input values.

Other input types use Float64 sums. The filter uses compensated summation for Int32, UInt32, UInt64 and floating-point values and for squared differences of all input types.

Compensated summation reduces rounding errors. When positive and negative values differ greatly in magnitude, cancellation can still produce a small residual even when the mathematical sum is zero.

Float64 cannot distinguish every integer above 2⁵³ in magnitude. Small differences between large Int64 or UInt64 cells can still disappear when calculating standard deviation. Extreme Float64 inputs can overflow an intermediate sum or squared difference.

Each result is stored independently as Float32. The stored value can round, underflow to zero or overflow to positive or negative infinity without a warning. For example, two values of `2e38` give an infinite Float32 sum, but the mean remains approximately `2e38` and the standard deviation is zero. NaN and infinity can propagate through the calculation. Check downstream thresholds when comparing results from different versions.

### Required Input Sources

- **Unified Bounds Array** -- a 6-component bounds array produced by the *Unified Array* output option of [Compute Feature Bounding Boxes](ComputeFeatureBoundsFilter.md).

**Attribute Array to Compute Statistics** must have one tuple per cell of the selected geometry. It can be in any Attribute Matrix.

## Algorithm

When you request **Summation**, **Mean** or **Standard Deviation**, the filter counts the cells in each box and calculates the sum, minimum and maximum in one pass.

**Standard Deviation** normally requires a second pass through the cells. For a nonempty box, the filter compares the minimum and maximum in the input type. If they are equal and the Float64 mean is finite, the filter writes zero without reading the cells again. This gives a uniform box zero deviation even when the mean rounds slightly. A nonfinite mean disables this shortcut. The filter uses the same calculation in memory and on disk.

% Auto generated parameter table will be inserted here

## Example Pipelines

## License & Copyright

Please see the description file distributed with this plugin.

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
