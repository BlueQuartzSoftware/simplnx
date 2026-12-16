# Combine Attribute Arrays

## Group (Subgroup)

Core (Memory/Management)

## Description

This **Filter** will "stack" any number of user-chosen **Attribute Arrays** into a single attribute array and allows the option to remove the original **Attribute Arrays** once this operation is completed. The arrays must all share the same primitive type and number of tuples, but may have differing component dimensions. The resulting combined array will have a total number of components equal to the sum of the number of components for each stacked array. The order in which the components are placed in the combined array is the same as the ordering chosen by the user when selecting the arrays. For example, consider two arrays, one that is a 3-vector and one that is a scalar. The values in memory appear as follows:

_Vector_: tuple 1 - { v1 v2 v3 } ; tuple 2 - { v1 v2 v3 } ; tuple 3 - { v1 v2 v3 } ...

_Scalar_: tuple 1 - { s1 } ; tuple 2 - { s1 } ; tuple 3 - { s1 } ...

To have the components of the combined array contain the scalar values first, use the box and arrows to the right of the array selection to move the scalar array above the vector array:

![Combine Attribute Arrays: Scalar First](Images/CombineAttributeArraysGUI_1.png)

After executing the **Filter**, the combined array will have component dimensions of 1 x 4, and will have values in memory as follows:

_Combined (scalar first)_: tuple 1 - { s1 v1 v2 v3 } ; tuple 2 - { s1 v1 v2 v3 } ; tuple 3 - { s1 v1 v2 v3 } ...

To have the components of the combined array contain the vector values first, simply move the vector array above the scalar array:

![Combine Attribute Arrays: Vector First](Images/CombineAttributeArraysGUI_2.png)

After executing the **Filter**, the combined array will still have component dimensions of 1 x 4, and but now the values in memory are as follows:

_Combined (vector first)_: tuple 1 - { v1 v2 v3 s1 } ; tuple 2 - { v1 v2 v3 s1 } ; tuple 3 - { v1 v2 v3 s1 } ...

**Normalize Array (Float32 or Float64 output)** is off by default. With the option off, the combined array keeps the input values and their primitive type.

With the option on, **Float64** inputs produce **Float64** output. **Float32**, integer and Boolean inputs produce **Float32** output.

For finite input, the filter scales each component independently across all tuples to the dimensionless interval [0, 1]. A constant component becomes zero. For example, integer values `10, 15, 20` in one component become `0.0, 0.5, 1.0`.

Saved pipelines keep their normalization setting. If you normalize integer or Boolean arrays, check downstream filters that require the original type and thresholds that previously used integer results. Use [Convert AttributeArray DataType](ConvertDataFilter.md) if a downstream filter needs another type. Converting fractions to integers loses the fractional part.

**NOTE:** If you are wanting to instead concatenate/append data arrays together into a longer array, please see the [Concatenate Data Arrays](ConcatenateDataArraysFilter.md) filter.

A typical use case is building a multi-component coordinate or quaternion array from three or four separate single-component scalar arrays (e.g., combining `X_Coord`, `Y_Coord`, `Z_Coord` into a single 3-component `Vertices` array before passing to [Create Geometry](CreateGeometryFilter.md)).

### Required Input Sources

- **Input Attribute Arrays** -- two or more arrays of the same primitive type and tuple count, in the order you want their components to appear in the combined array.

% Auto generated parameter table will be inserted here

## Example Pipelines

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
