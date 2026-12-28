# Create AM Scan Paths

## Group (Subgroup)

Core (Geometry/Processing)

## Description

Given an input **Edge Geometry**, hatch spacing, hatch length, and hatch rotation angle, this **Filter** will generate an **Edge Geometry** representing the additive manufacturing scan paths along with arrays containing region ids and slice ids for each scan path.

The number of hatch segments depends on the outlines and spacing. Preflight declares the output vertices, edges and identifiers with undetermined counts. Execution assigns one slice ID and one region ID to each hatch segment.

### Units

- **Hatch Spacing** and **Hatch Length** are lengths expressed in the same coordinate units as the input **Edge Geometry** (e.g., millimeters if the slicing was done in millimeters). They are not dimensionless and not pixels.
- **Hatch Rotation Angle** is specified in **degrees**. It is the per-slice rotation applied to the hatch direction.

### Required Input Sources

- An input **Edge Geometry** together with its per-edge **Slice Ids** and **Region Ids** arrays. These are typically produced by the [Slice Triangle Geometry](SliceTriangleGeometryFilter.md) filter, which slices a surface-mesh **Triangle Geometry** into the edge geometry consumed here.

![](Images/CreateAMScanVectors_5.png)

## Examples of Scan Vector Width and Spacing Values

|   | Hatch Spacing=0.5 | Hatch Spacing=3.0 |
|----------------|--------------------|--------|
| Hatch Length=0.5  | ![](Images/CreateAMScanVectors_2.png) | ![](Images/CreateAMScanVectors_3.png)  |
| Hatch Length=3.0  | ![](Images/CreateAMScanVectors_4.png) | ![](Images/CreateAMScanVectors_1.png)  |

### Valid Parameter Values

**Hatch Spacing** must be finite and greater than zero in the geometry's length units.
If a slice would have too many scan lines, increase **Hatch Spacing**.
**Hatch Rotation Angle (Degrees)** must be finite. Zero and negative angles are valid.
The filter stops if a hatch position exceeds the coordinate range. Check the coordinates in **Slice Data Container**, **Hatch Spacing**, and **Hatch Rotation Angle (Degrees)**.

% Auto generated parameter table will be inserted here

## Example Pipelines

CreateScanVectors

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
