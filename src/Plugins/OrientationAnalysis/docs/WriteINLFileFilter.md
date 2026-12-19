# Write INL File

## Group (Subgroup)

IO (Output)

## Description

This filter writes **Image Geometry** cell data to a space-delimited Idaho National Laboratory (INL) file. Header lines start with `#`. Each data row describes one cell.

- `phi1`, `PHI`, `phi2` are the Bunge Euler angles in radians.
- `x`, `y`, `z` are the coordinates of the **cell center**.
- `FeatureId` identifies the grain. `PhaseId` identifies its phase.
- `Symmetry` gives the crystal symmetry of the phase.

The header minima are the image origin. The maxima are the opposite outer boundaries. Along each axis, the first cell center is half a step above the minimum and the last is half a step below the maximum. This also applies to a single layer. For example, a layer from `Z_MIN = -1` to `Z_MAX = 0` has `z = -0.5` in every row.

Coordinates, bounds and step sizes use the length unit of the input geometry. The filter does not convert units.

The **Symmetry** column holds the TSL phase-symmetry code for the cell's crystal structure. For example, *43* denotes cubic m-3m and *62* denotes hexagonal 6/mmm. The filter converts the **Crystal Structures** values to these codes. The phase headers and data rows use the same mapping for all 11 Laue classes. Unknown or unsupported structures use *999*. Cells with phase zero also use *999*.

This intentionally differs from DREAM.3D 6.5.171. That version wrote *999* in data rows for every Laue class except cubic-high and hexagonal-high.

### Example Output

The first two rows of this single-layer image have the same Y and Z coordinates. X increases by one step.

    # File written from simplnx Version 1.7.0
    # X_STEP: 0.25
    # Y_STEP: 0.25
    # Z_STEP: 1
    #
    # X_MIN: -47.25
    # Y_MIN: 0
    # Z_MIN: -1
    #
    # X_MAX: 0
    # Y_MAX: 50.25
    # Z_MAX: 0
    #
    # X_DIM: 189
    # Y_DIM: 201
    # Z_DIM: 1
    #
    # Phase_1: Nickel
    # Symmetry_1: 43
    # Features_1: 268
    #
    # Num_Features: 269
    #
    # phi1 PHI phi2 x y z FeatureId PhaseId Symmetry
    4.712389 0.000000 0.000000 -47.125 0.125 -0.5 0 1 43
    4.712389 0.000000 0.000000 -46.875 0.125 -0.5 0 1 43

### Required Input Sources

- **Cell Euler Angles** -- typically read from EBSD data via [Read H5EBSD File](ReadH5EbsdFilter.md), [Read EDAX EBSD Data (.ang)](ReadAngDataFilter.md), or [Read Oxford Instr. EBSD Data (.ctf)](ReadCtfDataFilter.md). Must be in radians (Bunge Z-X-Z convention).
- **Cell Phases** -- read alongside the Euler angles from the same EBSD reader.
- **Crystal Structures** and **Material Names** come from the ensemble data in the EBSD file.
- **Number of Features** gives the count for each phase. Use [Compute Number of Features](../SimplnxCore/ComputeNumFeaturesFilter.md) to calculate it.
- **Cell Feature Ids** -- produced by a segmentation filter such as [Segment Features (Misorientation)](EBSDSegmentFeaturesFilter.md) or [Segment Features (Scalar)](../SimplnxCore/ScalarSegmentFeaturesFilter.md).

**Cell Feature Ids**, **Cell Phases** and **Cell Euler Angles** must each have one tuple per cell of the selected geometry. They can be in any Attribute Matrix.

## Algorithm

The filter first counts distinct feature IDs for the header. It then writes cells in order, with X changing fastest, followed by Y and Z. Both passes read contiguous in-memory arrays directly and read other arrays in blocks of up to 65,536 cells. The filter also keeps the ensemble data and the set of distinct feature IDs in memory.

% Auto generated parameter table will be inserted here

## Example Pipelines

- INL Export

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
