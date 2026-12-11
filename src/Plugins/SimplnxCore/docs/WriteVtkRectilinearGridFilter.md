# Write Vtk Rectilinear Grid

## Group (Subgroup)

I/O Filters

## Description

This filter writes the selected data to a **VTK legacy file**. A VTK legacy file is the older, human-readable file format used by the Visualization Toolkit (VTK); it can be opened directly by common scientific visualization tools such as **ParaView** and **VisIt**.

The file is written with a dataset type of `RECTILINEAR_GRID`. A rectilinear grid stores three explicit per-axis coordinate arrays (one list of X positions, one of Y positions, and one of Z positions). The grid lines are axis-aligned but the spacing along each axis may vary.

Although the input to this filter is an **Image Geometry** (which has a single uniform spacing along each axis), the output is written in the rectilinear-grid form: the filter expands the image's uniform spacing into the explicit per-axis coordinate arrays that the `RECTILINEAR_GRID` format requires. If the output only needs uniform spacing, the smaller [Write Vtk Structured Points](WriteVtkStructuredPointsFilter.md) format may be preferable.

The user selects which **Cell** **Data Array**s from the **Image Geometry** are written into the file. Each selected array becomes a cell-data field in the VTK file.

The exported coordinates are cell boundaries. On each axis the writer computes each boundary from the image origin, the boundary index, and the cell spacing. Both ASCII and binary files store these coordinates with **Float32 precision**. When the spacing is small relative to the coordinate magnitude, adjacent boundaries can round to the same value. For example, with an X origin of 16,777,216 and X spacing of 1, the first two X boundaries both export as 16,777,216. The file still records the exact cell count, but the first cell has zero width along X.

The *Write Binary File* parameter controls the on-disk encoding. When *false* (the default), the data is written as plain ASCII text, which is portable and easy to inspect but larger and slower to read. When *true*, the data is written in VTK's binary form, producing smaller files that load faster.

The file records the exact **cell count** in both encodings. When the total **point count** exceeds 2,147,483,647, the header uses `EXTENT` to describe the grid. Use a legacy VTK reader that supports `EXTENT` and 64-bit IDs to open these large files. Each axis point dimension must still fit in a signed 32-bit integer. If the grid exceeds the writer's size limits, crop or split it into smaller grids before exporting.

ParaView 6.1.1 can open the tested large binary export, but its default Python `servermanager.Fetch` operation crashed when gathering a grid with 2,197,000,000 cells. This is a limitation of that ParaView operation. Reader compatibility and behavior can vary by version.

ASCII coordinates retain the precision of the computed float values, including small spacing such as `1e-7`. This corrects the six-decimal rounding in DREAM3D 6.5.171, so ASCII coordinate output can differ from that version.

Arrays are written as legacy VTK `SCALARS`, which supports 1 to 4 components. Preflight rejects arrays with more than 4 components, including 6- and 9-component arrays. This corrects DREAM3D 6.5.171 behavior, which wrote these arrays with invalid `SCALARS` headers.

### Required Input Sources

- **Image Geometry** -- the geometry whose dimensions and spacing define the grid.
- **Cell Data Array(s) to write** -- any per-cell arrays with 1 to 4 components on the **Image Geometry**. A common choice is a *FeatureIds* array produced by [Segment Features (Scalar)](ScalarSegmentFeaturesFilter.md).

% Auto generated parameter table will be inserted here

## Example Pipelines

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
