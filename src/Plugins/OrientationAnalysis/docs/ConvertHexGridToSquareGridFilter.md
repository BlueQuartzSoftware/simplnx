# Convert EDAX Hex Grid to Square Grid (.ang)

## Group (Subgroup)

Processing (Conversion)

## Description

This filter converts EDAX/TSL `.ang` files from a hexagonal grid to a square grid. For each output point, it copies the orientation, phase and other measurements from the nearest input point. A point that coincides with an input point keeps that point's measurements.

Preflight shows the input X and Y steps under **Suggested Spacing**. It refreshes these values when the file timestamp changes. Set **Spacing** in the same length units as the input file. The first output point is at *(0, 0)*. The filter uses the input header's X and Y steps and the half-step shift of alternate rows to locate the source points. The filter stores **Spacing** and the input steps as 32-bit floating-point numbers. When an output point lies halfway between two input points in a row, the rounding of those numbers decides which of the two points it uses. Finer spacing can repeat a measurement across several output points. Coarser spacing can skip measurements.

Select an **Input File** for a single scan. Enable **Convert Multiple Files** to use a **Generated File List** instead. The `.ang` extension can use any letter case. The filter preserves short header comments. Choose an **Output Directory** and **Output Prefix** that keep each output path separate from its input.

Conversion does not require a stacking order or a reference frame change. To combine the converted files, use [Import Orientation File(s) to H5EBSD](EbsdToH5EbsdFilter.md). Then use [Read H5EBSD File](ReadH5EbsdFilter.md) to load the data for analysis.

![Images/ConvertHexGridToSquareGridFilter_1.png](Images/ConvertHexGridToSquareGridFilter_1.png)

## Example Output (Correct Spacing)

This image shows a reasonable conversion where the X and Y Spacing are close to the original hex grid spacing.

![Images/ConvertHexGridToSquareGrid_1.png](Images/ConvertHexGridToSquareGrid_1.png)

## Example Output (Coarse Spacing)

This image shows where the spacing is set a bit too large resulting in a more coarse sampling of the original hex grid data

![Images/ConvertHexGridToSquareGrid_2.png](Images/ConvertHexGridToSquareGrid_2.png)

## Example Output (Fine Spacing)

This image shows where the spacing is set much too fine resulting in over sampling of the hex grid and a markedly larger file.

![Images/ConvertHexGridToSquareGrid_3.png](Images/ConvertHexGridToSquareGrid_3.png)

% Auto generated parameter table will be inserted here

## Example Pipelines

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
