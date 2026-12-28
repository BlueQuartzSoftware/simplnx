# Sample Triangle Geometry on Regular Grid

## Group (Subgroup)

Sampling (Resolution)

## Description

This **Filter** "samples" a triangulated surface mesh onto a regular grid (Image Geometry) using scanline rasterization. The user can either create a new Image Geometry by specifying dimensions, spacing, and origin, or use an existing Image Geometry. The filter assigns a **Feature Id** (or part number) to each voxel based on which region of the surface mesh the voxel falls within.

The **Origin** and **Spacing** are specified in the same physical length unit as the input **Triangle Geometry** coordinates (e.g., microns, millimeters). **Dimensions** are unitless voxel counts along X, Y, and Z. For an uncertain (noisy) sampling variant, see [Sample Triangle Geometry on Uncertain Regular Grid](UncertainRegularGridSampleSurfaceMeshFilter.md).

A newly created sampling grid inherits the input triangle geometry's length unit. The **Length Units (For Description Only)** choice controls the preflight description.

### Use existing geometry

The *Use existing geometry* parameter controls how the target **Image Geometry** is provided:

- **Create geometry [0]**: Creates a new **Image Geometry** with user-specified dimensions, spacing, and origin for sampling the surface mesh.
- **Use existing geometry [1]**: Uses a pre-existing **Image Geometry** from the data structure as the sampling grid.

When creating a new Image Geometry, every **Origin** coordinate must be finite. Every **Spacing** value must be finite and greater than zero. Preflight reports an error if either condition fails.

## Algorithm

The sampling is performed using the following scanline rasterization approach:

1. For each Z-slice of the grid, determine which **Triangles** intersect the Z-plane at the voxel center height and compute 2D edge segments from those intersections
2. For each Y-scanline within a Z-slice, find the X-coordinates where the scanline crosses the 2D edges
3. Sort the crossings by X-coordinate and walk left to right across the voxels, toggling the current **Feature Id** at each boundary crossing
4. Assign the current **Feature Id** to each voxel in the *Feature Ids* output array

### Performance

This filter is optimized for out-of-core (OOC) data storage in two ways:

1. **Input pre-loading**: All triangle geometry data (faces, vertices, face labels) is bulk-read into contiguous memory buffers via `copyIntoBuffer()` at algorithm start. Worker threads then operate on plain memory pointers with no per-element virtual dispatch overhead.
2. **Thread-safe output**: Each Z-slice worker rasterizes into a thread-local buffer, then writes results to the output DataArray via a mutex-protected `copyFromBuffer()` call. This ensures correct and efficient bulk I/O with OOC DataStore implementations.

Z-slices are processed in parallel using `ParallelTaskAlgorithm`, with per-triangle Z-range pre-computation enabling fast rejection of triangles that don't intersect a given slice.

### Face Labels / Part Numbers

The **Face Labels/Part Numbers** input array specifies which **Features** (or parts) border each **Triangle** face. This array accepts any integer data type and supports two formats:

- **2-component arrays**: Each face has two labels identifying the **Features** on either side. When a scanline crosses a face boundary, the algorithm toggles between the two labels. This is the standard format produced by surface meshing filters.
- **1-component arrays**: Each face has a single part number. When a scanline crosses a face boundary, the voxel is assigned the part number of that face. This format is useful for imported meshes (e.g., STL files) where each face belongs to a single part.

The **Triangle Geometry** must have a Face Data Attribute Matrix, and the **Face Labels/Part Numbers** DataArray must belong to that Attribute Matrix.

A Face Label below 0 (the exterior label written by QuickSurfaceMesh and SurfaceNets) is treated as 0.

With **Use Custom Output Type** off, the output *Feature Ids* DataArray has the same integer data type as the input **Face Labels/Part Numbers** DataArray. With this option on, **Output Type for Feature Ids** selects the output integer type.

With Use Custom Output Type on, a Face Label value that does not fit in the chosen type is an error at execute.

### Origin, Dimension, and Spacing's Effect on the Output

***Subsequent images in this section will always have the correct example on the left***. The images below were created by thresholding the `Feature Ids` to `1`.

#### Origin

Take a moment to consider the following image:

![Default and Offset Origin](Images/Regular_Grid_Mesh_Offset.png)

In the above picture, the cylinder on the left is a correct output for a specific `.stl` model, the origin used was (-1, -1, -1). On the right, there is a cylinder that had the origin set to (3, 2, -1). The change of origin caused a truncating of the geometry, the white outline is roughly the bounding box for the objects. Thus, when you are defining the origin it is important to consider how the resulting box will intersect the geometry. *For most cases, it is recommended to ensure the origin of the box falls below that of the Geometry to avoid truncation.*

#### Dimension

Take a moment to consider the following image:

![Default and Undersized Voxel](Images/Regular_Grid_Mesh_Undersized.png)

In the above picture, the cylinder on the left is a correct output for a specific `.stl` model, the dimensions used was (440, 440, 640). On the right, there is a cylinder that had the dimensions set to (240, 240, 240). The change in dimensions led to a large truncation of the overall geometry. This parameter is the most difficult to fine tune since setting the dimensions too large can easily blow out your RAM needlessly, while too small will truncate sections potentially leading to output looking deformed (such as a rectangle appearing as a square).

#### Scaling

Take a moment to consider the following image:

![Default and Rescaled](Images/Regular_Grid_Mesh_Rescaled.png)

In the above picture, the cylinder on the left is a correct output for a specific `.stl` model, the scaling used was (0.05, 0.05, 0.05) with dimensions of (440, 440, 640). On the right, there is a cylinder that had the scaling set to (0.15, 0.15, 0.15) with dimensions of (240, 240, 240). You will notice there is no truncation to the geometry despite the smaller box dimensions, thus scaling can be used to reduce the size of the data. **However, there is a caveat, less points means less detail**. The astute may have noticed the cylinder on the right looks more "pixelated" despite having no truncation. Here's a close up image of the edge for easier viewing:

![Default and Rescaled Edge](Images/Regular_Grid_Mesh_Edge.png)

#### Tips

It's easiest to think about these parameters as if you were defining a 3D image to capture. The Dimensions are the pixels (voxels) in your image. They allow you to define the detail (resolution) of the resulting image:

- lower values will save space and run faster, but be pixelated
- higher values will be detailed, but consume more space and take longer to process.

The spacing allows you to scale the size of the bounding box, which can be thought of as similar to zooming a camera in/out from your focal point.

- larger scaling values can make the capture (bounding box/grid) too large, and your focal point will become pixelated because its "too small" in the overall image. Think about zooming in super close to a picture.
- smaller scaling values are bring the focal point closer, ensuring more detail is captured. However, if you get too close pieces of the focal point will be missing from the image, but what you do capture will have lots of detail.

The origin can be thought of as moving the camera left and right and up and down. Allowing you to center the focal point in the image or cut out unwanted parts.

All in all, it is best practice to try to fit the bounding box as closely to the actual geometry as possible to ensure you get the most detail out of the used memory.

### Required Input Sources

- **Triangle Geometry** -- the surface mesh to sample, typically read from a CAD mesh via [Read STL File](ReadStlFileFilter.md) or produced by a surface-meshing filter such as [Quick Surface Mesh](QuickSurfaceMeshFilter.md).
- **Face Labels / Part Numbers** -- a per-face integer array identifying the **Features** (2-component) or part number (1-component) bordering each triangle.

### Valid Parameter Values

When **Use existing geometry** is set to *Create geometry*, each **Dimensions (Voxels)** value must be at least 1, and
each **Origin** coordinate must be finite.
Zero and negative coordinates are valid. Each **Spacing** value must be finite and greater than zero.
Use the geometry's length units for **Origin** and **Spacing**.

% Auto generated parameter table will be inserted here

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
