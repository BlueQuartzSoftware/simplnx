# Geometry

Part of the [coding knowledge base](README.md). Read when the code creates a geometry, sets its metadata, or computes
positions or support data from it.

## Validate geometry metadata before assigning it

**Rule:** An `ImageGeom` origin must be finite on every axis. Its spacing must be finite and greater than zero on
every axis. A `RectGridGeom` requires at least two bounds per supplied axis (error -4006). The bounds must be finite
and strictly increasing, with one component per tuple. The setters enforce these requirements and return `Result<>`. Propagate failures
from library and filter code. In tests, require success for valid inputs and require the expected error for invalid
inputs. Validate file metadata with the static geometry validators before creating or modifying a geometry. For image
readers, offer linked **Set Origin** and **Set Spacing** overrides and validate the effective values. Report invalid
stored values with the standard reader message and its file, field, axis and value. The H5 Esprit, H5 OIM, and H5 OINA
readers can report the core setter diagnostic, which names the geometry. They retain their format-specific checks.
GrainMapper3D can create two image geometries and has no metadata overrides. Validate the final bounds before
publishing in-place Rectilinear Grid changes or writing them to a file. Filters that consume an existing geometry
rely on the invariant. Avoid nonfinite or zero-value checks and fallbacks that only check existing metadata.

**Example of the broken rule:** PR #1952 added per-filter checks and fallback paths for nonfinite geometry metadata
in **Partition Geometry** and related filters. The MHA and NIfTI readers replaced stored zero spacing with 1.
`ImageGeom::findElementSizes()` used to reject nonpositive spacing with -1530, after the geometry already existed.
The legacy file `6_6_import_h5_esprit_data.dream3d` stored spacing `[0, 0, 1]` for `Exemplar Data` (issue #1994).
A large translation in **Align Geometries** could round adjacent Rectilinear Grid bounds to the same value, making a
subsequent DREAM.3D write unreadable.

**Why:** Invalid metadata leaves cells without a valid physical position or size. Silent replacements can change
measurements. Checking values before creating a geometry lets the reader name the input file instead of a temporary
geometry used for calculations.

**What to look for:**

- A discarded `Result<>` from `setOrigin()`, `setSpacing()` or `setBounds()`.
- An image reader that sends raw file values to a setter outside the listed reader exceptions, or silently replaces
  explicit zero spacing with 1.
- A filter that changes bounds in place or a writer that exports bounds without checking they are valid.
- A filter that checks `isfinite()` or substitutes a default for an origin or spacing taken from an existing geometry.

**Pattern to use:** Call `ImageGeom::ValidateOrigin()`, `ImageGeom::ValidateSpacing()` or
`RectGridGeom::ValidateBounds()` on input values. `ImageIO::GeometryOverrides::apply()` uses the image validators
and formats errors for stored values as `Input file '<file>' has invalid <origin|spacing> values. Error Message: <msg>
Enable 'Set <Origin|Spacing>' to use your own values.` See `ReadMhaFileFilter::preflightImpl()` for a reader and
`test/GeometryTest.cpp` for tests that require setter results. **Read DREAM3D-NX File** uses the separate opt-in
**Use Default Origin/Spacing for Invalid Values** setting for stored image metadata. Selective import checks the
rectilinear grids selected for import. Full reads and writes check all rectilinear grids. For a translation, pass
the offset to `RectGridGeom::ValidateBounds()` to check the float32 result before changing any array.

## Take Image Geometry cell centers from the geometry

**Rule:** the Image Geometry origin is the minimum corner of cell 0, and the center of cell `i` is
`origin + (i + 0.5) * spacing`. Get cell centers from `ImageGeom::getCoordsf()` or `getCoords()` instead of a local
formula. Boundary (corner) coordinates and cell-center coordinates need different formulas; name which one the code
computes.

**Example of the broken rule:** `ComputeShapes` computed its moments from corner coordinates (PR #1124). `FlyingEdges`
`getPosCube()`, the boundary coordinates of `WriteVtkRectilinearGrid` and the odd-size sampling of
`ComputeGBCDPoleFigure` used a local formula. `ResampleImageGeom` and `NearestPointFuseRegularGrids` sampled the
minimum corner of each destination cell instead of its center. Each one shifted its output by half a cell (issue #1878).

**Why:** a local formula that treats the origin as the center of cell 0, or that omits the half cell, shifts every
result by half a cell.

**What to look for:** `origin + index * spacing` used as a cell center; half the spacing subtracted from an origin
that is already a corner; integer half-dimension arithmetic.

**Pattern to use:** `ImageGeom::getCoordsf()`, as the corrected `ComputeShapes::findMoments()` uses it.

## Set the length unit of every geometry you create

**Rule:** a reader that creates a geometry sets its length unit from the file or from its **Length Unit** parameter. A
geometry whose coordinates are not lengths (orientation-space values, projection values, image pixels without a
physical scale) uses `IGeometry::LengthUnit::Unspecified`, and the filter documentation says why.
`CreateImageGeometryAction` requires an explicit unit in both C++ and Python. When creating a new grid in the
coordinate system of an existing geometry, pass the source geometry's unit.

**Example of the broken rule:** the Rodrigues geometry of `ConvertOrientationsToVertexGeometry` reported Meter, and the
pole-figure images of `WritePoleFigure` and `ComputeGBCDPoleFigure` reported Micrometer (issue #1803, PR #1838). The
NRRD path of `ReadImage`, `ReadNIfTIFile` and `ReadVolumeGraphicsFile` dropped the unit supplied by the file or the
parameter (issue #1878).

**Why:** the coordinates can be correct while their unit metadata is false, and every later measurement inherits the
wrong unit.

**What to look for:** a geometry-creation action without a unit argument; a parsed unit that is never passed on.

**Pattern to use:** the explicit `LengthUnit::Unspecified` arguments in the three filters of PR #1838.

## Apply the hexagonal axis correction to both hexagonal Laue classes

**Rule:** the Oxford-to-EDAX hexagonal axis correction applies to `Hexagonal_Low` and `Hexagonal_High`. Express the
30-degree offset in the angular unit of the source data.

**Example of the broken rule:** **Read H5OINA Data** added 30 to angles in radians (PR #1728). **Read Oxford Instr.
Channel 5 (.cpr/.crc)** exposed the alignment option but never applied it, and the readers tested only
`Hexagonal_High` (PR #1781, which also fixed `ReadCtfData` and `ReadH5OinaData`).

**Why:** the a/a* axis convention belongs to the hexagonal lattice, not only to its high-symmetry Laue class.

**What to look for:** reader alignment code that tests one symmetry enum value; a literal `30` applied to radian data;
an alignment option that the algorithm never reads.

**Pattern to use:** `EbsdReaderUtilities::IsHexagonalCrystalStructure()` with `k_HexagonalAlignmentDegrees` or
`k_HexagonalAlignmentRadiansD`, as `ReadChannel5Data`, `ReadCtfData` and `ReadH5OinaData` use them.

## Delete only geometry support data created by the current invocation

**Rule:** before a geometry `find*` call, record which support objects already exist. Cleanup removes only
temporary objects created by this invocation, including on applicable error and cancellation exits. Reuse or
recalculation does not transfer ownership. Explicit deletion and documented invalidation contracts remain
separate.

**Example of the broken rule:** LaplacianSmoothing deleted supplied edges; FeatureFaceCurvature deleted supplied
vertex incidence; LabelTriangleGeometry and VerifyTriangleWinding deleted supplied incidence and element
neighbors. Evidence: #1861 (BUG: C01: Copy-paste index drift in 15 filters), PR #1919 (BUG: Fix copy-paste index
drift in 15 filters), and LabelTriangleGeometry's #1917 item M16 / #1908 item L41.

**Why:** `findElementsContainingVert(false)` and `findElementNeighbors(false)` can reuse input objects.
Unconditional cleanup then destroys data that existed before the filter ran.

**What to look for:**

- A geometry `find*` call followed by `delete*`, `removeData()`, or association clearing, without an entry-state
  ownership check. Check each support object separately, including dependencies created by the helper.

**Pattern to use:** the entry-state checks in `LaplacianSmoothing::operator()()`. Preserve supplied object IDs,
associations, and contents; test supplied and absent support separately across success and applicable failure
exits. Do not treat core recalculation-failure invalidation as temporary-object cleanup.
