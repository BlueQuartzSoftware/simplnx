# Write Avizo Rectilinear Coordinate

## Group (Subgroup)

IO (Output)

## Description

This filter writes the cell labels of an **Image Geometry** to an **AmiraMesh** file (`.am`) for use in Avizo. Each label identifies the feature, such as a grain, that contains the cell.

The file stores one coordinate per cell along each axis. The first coordinate is half a cell spacing from the origin, even on an axis with only one cell. For example, an X origin of 10 microns and an X spacing of 2 microns give the first three cell centers at 11, 13 and 15 microns.

Use [Write Avizo Uniform Coordinate](WriteAvizoUniformCoordinateFilter.md) if you want to store only the bounding box of the sample centers.

### Encoding and units

**Write Binary File** is off by default. ASCII output lists each axis on a separate line. Binary output uses the byte order shown in the header. The coordinate block (`@2`) contains consecutive 32-bit floating-point values in X, Y, Z order with no separators between axes. The feature IDs (`@1`) vary fastest along X in both encodings.

Set **Units** to the length unit of the image origin and spacing. The filter writes this label (default `microns`) without scaling the coordinates.

### Example AmiraMesh Header

    # AmiraMesh BINARY-LITTLE-ENDIAN 2.1
    # Dimensions in x-, y-, and z-direction
    define Lattice 3 2 1
    define Coordinates 6
    Parameters {
        DREAM3DParams {
            Author "DREAM3D-NX SimplnxCore Version 7.0.0",
            DateTime "Mon Jun 1 10:01:14 2015"
            FeatureIds Path "Image/Cells/Labels"
        }
        Units {
            Coordinates "microns"
        }
        CoordType "rectilinear"
    }
    Lattice { int FeatureIds } = @1
    Coordinates { float xyz } = @2
    # Data section follows

### Required Input Sources

**Cell Feature Ids** must contain one scalar Int32 label per cell of the selected **Image Geometry**. A segmentation filter such as [Segment Features (Scalar)](ScalarSegmentFeaturesFilter.md) creates these labels. The array can be in any Attribute Matrix.

% Auto generated parameter table will be inserted here

## Example Pipelines

+ AvizoWriters.d3dpipeline

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
