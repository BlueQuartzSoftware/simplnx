# Geometry

Part of the [coding knowledge base](README.md). Read when the code creates a geometry, sets its metadata, or computes
positions or support data from it.

## Validate geometry metadata before assigning it

**Rule:** an `ImageGeom` needs a finite origin and a finite spacing greater than zero on every axis. A `RectGridGeom`
needs at least two bounds per supplied axis (error -4006), finite and strictly increasing, with one component per
tuple. The setters enforce this and return `Result<>`: propagate failures in library and filter code, and in tests
require success for valid inputs and the expected error for invalid ones. Check file metadata with the static
geometry validators before creating or modifying a geometry. Image readers offer linked **Set Origin** and **Set
Spacing** overrides, validate the effective values, and report an invalid stored value with the standard reader
message naming its file, field, axis and value. Exceptions: the H5 Esprit, H5 OIM and H5 OINA readers can report the
core setter diagnostic, which names the geometry, and keep their format-specific checks. GrainMapper3D can create two
image geometries and has no metadata overrides. Validate the final bounds before publishing in-place Rectilinear Grid
changes or writing them to a file. Filters that consume an existing geometry rely on these invariants: add no
nonfinite or zero-value checks or fallbacks for its metadata.

**Example of the broken rule:** PR #1952 added per-filter checks and fallbacks for nonfinite metadata to **Partition
Geometry** and related filters. A large translation in **Align Geometries** could round adjacent Rectilinear Grid
bounds to one value, making a later DREAM.3D write unreadable. Issue #1994 records a legacy file with spacing
`[0, 0, 1]`.

**Why:** invalid metadata leaves cells without a valid physical position or size, and silent replacements change
measurements. Checking before creating a geometry lets the reader name the input file, not a temporary geometry.

**What to look for:** a discarded `Result<>` from `setOrigin()`, `setSpacing()` or `setBounds()`; a reader outside the
listed exceptions that passes raw file values to a setter or silently replaces explicit zero spacing with 1; bounds
changed in place or exported without a check; an `isfinite()` check or a default for the origin or spacing of an
existing geometry.

**Pattern to use:** call `ImageGeom::ValidateOrigin()`, `ImageGeom::ValidateSpacing()` or
`RectGridGeom::ValidateBounds()` on input values. `ImageIO::GeometryOverrides::apply()` uses the image validators
and formats errors for stored values as `Input file '<file>' has invalid <origin|spacing> values. Error Message: <msg>
Enable 'Set <Origin|Spacing>' to use your own values.` See `ReadMhaFileFilter::preflightImpl()` (reader) and
`test/GeometryTest.cpp` (tests). **Read DREAM3D-NX File** has a separate opt-in **Use Default Origin/Spacing for
Invalid Values** setting for stored image metadata. Selective import checks the selected rectilinear grids, and full
reads and writes check all of them. For a translation, pass the offset to `RectGridGeom::ValidateBounds()` to check the
float32 result before changing any array.

## Take Image Geometry cell centers from the geometry

**Rule:** the Image Geometry origin is the minimum corner of cell 0, and the center of cell `i` is
`origin + (i + 0.5) * spacing`. Get cell centers from `ImageGeom::getCoordsf()` or `getCoords()` instead of a local
formula. Boundary (corner) coordinates and cell-center coordinates need different formulas; name which one the code
computes.

**Example of the broken rule:** `ComputeShapes` computed its moments from corner coordinates (PR #1124).
`ResampleImageGeom` sampled the minimum corner of each destination cell instead of its center. Issue #1878 lists four
more filters with a local formula or corner sampling; each one shifted its output by half a cell.

**Why:** a local formula that treats the origin as the center of cell 0, or that omits the half cell, shifts every
result by half a cell.

**What to look for:** `origin + index * spacing` used as a cell center; half the spacing subtracted from an origin
that is already a corner; integer half-dimension arithmetic.

**Pattern to use:** `ImageGeom::getCoordsf()`, as the corrected `ComputeShapes::findMoments()` uses it.

## Set the length unit of every geometry you create

**Rule:** a reader that creates a geometry sets its length unit from the file or from its **Length Unit** parameter. A
geometry whose coordinates are not lengths (orientation-space values, projection values, image pixels without a
physical scale) uses `IGeometry::LengthUnit::Unspecified`, and the filter documentation says why.
`CreateImageGeometryAction` requires an explicit unit in both C++ and Python. When a filter creates an image or
node geometry in the coordinate system of its input, pass the input unit to the creation action. For example,
surface mesh generators pass the grid's unit to the triangle geometry action (issue #1792).

**Example of the broken rule:** the Rodrigues geometry of `ConvertOrientationsToVertexGeometry` reported Meter, and the
pole-figure images of two other filters reported Micrometer (issue #1803, PR #1838). The NRRD path of `ReadImage` and
two other readers dropped the unit supplied by the file or the parameter (issue #1878).

**Why:** the coordinates can be correct while their unit metadata is false, and every later measurement inherits the
wrong unit.

**What to look for:** a geometry-creation action without a unit argument; a parsed unit that is never passed on.

**Pattern to use:** the explicit `LengthUnit::Unspecified` arguments in the three filters of PR #1838.

## Apply the hexagonal axis correction to both hexagonal Laue classes

**Rule:** the Oxford-to-EDAX hexagonal axis correction applies to `Hexagonal_Low` and `Hexagonal_High`. Express the
30-degree offset in the angular unit of the source data.

**Example of the broken rule:** **Read H5OINA Data** added 30 to angles in radians (PR #1728). **Read Oxford Instr.
Channel 5 (.cpr/.crc)** exposed the alignment option but never applied it, and the readers tested only
`Hexagonal_High` (PR #1781 fixed three readers).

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

**Example of the broken rule:** LaplacianSmoothing deleted supplied edges, and LabelTriangleGeometry deleted supplied
incidence and element neighbors; two other filters also deleted supplied support data. Evidence: #1861 and PR #1919
(copy-paste index drift in 15 filters), and LabelTriangleGeometry's #1917 item M16 / #1908 item L41.

**Why:** `findElementsContainingVert(false)` and `findElementNeighbors(false)` can reuse input objects.
Unconditional cleanup then destroys data that existed before the filter ran.

**What to look for:**

- A geometry `find*` call followed by `delete*`, `removeData()`, or association clearing, without an entry-state
  ownership check. Check each support object separately, including dependencies created by the helper.

**Pattern to use:** the entry-state checks in `LaplacianSmoothing::operator()()`. Preserve supplied object IDs,
associations, and contents; test supplied and absent support separately across success and applicable failure
exits. Do not treat core recalculation-failure invalidation as temporary-object cleanup.
