# Curvature Flow Image Filter

Denoise an image using curvature-driven flow, a PDE-based finite-difference filter.

## Group (Subgroup)

NXImageProcessing (Smoothing)

## Description

Iso-brightness contours in the grayscale input image are viewed as a level set. The level set is evolved using a curvature-based speed function:

I_t = kappa * |grad(I)|

where kappa is the curvature of the iso-brightness contour passing through each voxel. The advantage of this approach is that sharp boundaries are preserved while smoothing occurs within a region; continuous application of this scheme will eventually remove all information as each contour shrinks to zero and disappears.

The evolution is computed with a multi-threaded finite-difference solver: at every iteration, an update is computed at each voxel from a frozen (Jacobi) neighborhood of the current image using a zero-flux Neumann (edge-clamp) boundary condition, and then `Output = Output + TimeStep * Update` is applied everywhere. The per-axis image spacing is used when computing derivatives, so the result depends on the Image Geometry's spacing.

The input must be a single-component integer or floating-point array. The output has the same type and tuple shape. The solver works in Float64 and converts the result after the final iteration.

For integer output, each final value must be finite. The filter truncates toward zero, then clips to the output type's range. For UInt8, 93.75 becomes 93, −0.5 becomes 0, and −1.5 clips to 0. A single warning reports how many values clipped. Clipping can create plateaus that change downstream masks and segmentation. Check those results and reduce **Time Step** if the evolution is unstable.

An integer output that encounters a nonfinite computed value produces an error. The error gives the count, the lowest rejected flat output index, and the output type. Discard the output after a conversion error, cancellation or failed transfer. It can contain both completed blocks and untouched values. A partial count means the filter stopped before it inspected every output value.

Floating-point output preserves NaNs and signed infinities. Float32 values just beyond the largest finite magnitude can still round to that limit. At the IEEE overflow midpoint they round to signed infinity. Float64 output retains the working value. For Int64 and UInt64, active evolution can lose integer detail beyond 2⁵³. A zero time step or zero iterations copies the native input values exactly after preflight.

The timestep should be small enough to ensure numerical stability. Stability is guaranteed when the timestep meets the CFL (Courant-Friedrichs-Levy) condition; broadly speaking, this condition ensures that each contour does not move more than one grid position per timestep. The timestep typically must be manually tuned to the application.

## Algorithm

For an exact copy, the solver transfers native values in chunks of up to 1 MiB.

During active evolution of resident arrays, the solver keeps its intermediate and update images resident, computes each frozen-neighborhood update through contiguous spans, and applies updates in parallel without staging copies.

During active evolution of a 3D image with an out-of-core input or output, the solver first asks the shared cache budget for the complete input, output, intermediate, update, and conversion-plane state. A complete grant reads the input once, runs the same resident Jacobi calculation, and writes the output once. A partial grant or allocation failure uses the bounded fallback: a three-plane rolling neighborhood plus two raw temporary-record working stores, with initial/final conversions and updates transferred one Z plane at a time. For true 2D, the existing checked row-block and X-tile plan remains bounded to 64 MiB.

### Time Step

The interval between updates. Preflight rejects negative values, NaN, and infinity. Zero copies the input exactly. The default is 0.05.

### Number Of Iterations

The number of update iterations to perform. Default is 5.

% Auto generated parameter table will be inserted here

## Example Pipelines

The **Denoising and Edge Detection** bookmark compares Curvature Flow with other methods on the same image. [Example pipeline guide](https://github.com/BlueQuartzSoftware/simplnx/blob/develop/src/Plugins/NXImageProcessing/pipelines/13_Denoising_and_Edge_Detection/13_Denoising_and_Edge_Detection.md)

## License & Copyright

Please see the description file distributed with this plugin.

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
