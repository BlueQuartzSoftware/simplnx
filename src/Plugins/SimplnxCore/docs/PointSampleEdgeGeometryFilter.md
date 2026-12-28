# Point Sample Edge Geometry

## Group (Subgroup)

Sampling (Geometry)

## Description

This filter divides each edge into equal segments based on the requested spacing and places a sample point at the center of each segment. The resulting **Vertex Geometry** uses the input geometry's length unit.

Preflight leaves the point count undetermined because it depends on the lengths of the input edges. Each array selected for transfer must have one tuple per edge. The output identifiers, optional distances and transferred arrays have one tuple per sampled point.

In additive manufacturing, an edge can represent a **scan vector**, the path a laser travels in one pass. The sample points give discrete positions along that path.

Each sample point records its source **edge ID** and inherits the selected edge array values. Enable **Calculate Cumulative Sample Distance** to record the distance from the start of the source edge to each point. This distance starts over on each edge.

### Parameter Guidance

Enter **Sampling Spacing** in the input geometry's length unit. For example, on a Micrometer geometry, enter `0.25` for a target spacing of 0.25 μm. The optional sample distances use the same unit.

### Required Input Sources

Select an **Input Edge Geometry**, such as the output of [Slice Triangle Geometry](SliceTriangleGeometryFilter.md) or [Create AM Scan Paths](CreateAMScanPathsFilter.md).

The filter returns an error if the **Input Edge Geometry** has no edges to sample.

### Valid Parameter Values

**Sampling Spacing** must be finite and greater than zero.
A smaller spacing creates more sample points.
If the filter reports too many points or an output array that is too large, increase **Sampling Spacing**.

% Auto generated parameter table will be inserted here

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
