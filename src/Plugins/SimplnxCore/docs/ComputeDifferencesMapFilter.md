# Compute Differences Map

## Group (Subgroup)

Statistics (Misc)

## Description

This filter computes the **absolute difference** between corresponding components of two **Attribute Arrays**. The **Difference Map** uses the same primitive type as the inputs. It has the tuple and component shapes of the first input.

> **WARNING — Check the numeric range before running this filter.**
>
> Both inputs can fit their data type while their absolute difference exceeds its maximum. The filter can then produce incorrect values without reporting an error. For example, Int8 can store both `100` and `-100`, but their difference is `200`. The largest Int8 value is `127`.
>
> If a wider type can represent both inputs and their difference, convert **both inputs to that type before computing the difference**. For the Int8 example, use [Convert AttributeArray DataType](ConvertDataFilter.md) to convert both arrays to Int16. Converting the result afterward cannot recover a lost value.

For signed integers, Int16 covers the full range of Int8 differences, Int32 covers Int16 differences, and Int64 covers Int32 differences. For Int64 inputs, check that each difference fits in Int64. Float64 can lose precision for large integers.

### Required Input Sources

Select **First Input Array** and **Second Input Array** with the same primitive type, tuple count and number of components. The arrays can come from any source. Use the same units for both inputs. The result has those units.

## Algorithm

For each component, the filter subtracts the smaller value from the larger value. For example, the tuples `(3, 8, 2)` and `(5, 1, 2)` give `(2, 7, 0)` in either order. The filter reads and writes batches of complete tuples for both in-memory and out-of-core arrays. The working buffers scale with the batch size.

% Auto generated parameter table will be inserted here

## License & Copyright

Please see the description file distributed with this plugin.

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
