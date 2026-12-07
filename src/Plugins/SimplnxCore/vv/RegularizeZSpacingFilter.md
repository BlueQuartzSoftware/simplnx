# V&V Report: RegularizeZSpacingFilter

|        |              |
|--------|--------------|
| Plugin | SimplnxCore |
| SIMPLNX UUID | `d6599986-1932-4bfc-993d-71eafefe6db0` |
| SIMPLNX Human Name | Regularize Z Spacing |
| DREAM.3D v6.5.171 equivalent | `RegularizeZSpacing` (Sampling plugin, UUID `bc4952fa-34ca-50bf-a1e9-2b9f7e5d47ce`) |
| Verified commit | *<filled at SBIR deliverable assembly>* |
| Status | COMPLETE |
| Sign-off | Michael Jackson, 2026-07-08; second engineer: Jared Duffey, 2026-07-14 |

## At a glance

| Aspect | Current state |
|--------|---------------|
| Algorithm Relationship | Port of `RegularizeZSpacing` in DREAM.3D v6.5.171. The plane mapping is unchanged; SIMPLNX adds validation, an optional separate output geometry and an option that clears the Feature Attribute Matrix. |
| Oracle (confirmed) | Class 1 plane maps and Feature Attribute Matrix contents, and Class 4 geometry invariants, are encoded in `test/RegularizeZSpacingTest.cpp`. All pass in CI. |
| Code paths enumerated | 30 of 37 exercised by the ordinary tests. Gaps include defensive guards, cancellation, grouped child copying and additional array types. |
| Tests today | 26 test cases: 3 valid executions, 1 input-validation case, 3 file-extension cases, 15 Feature Attribute Matrix cases, 1 transfer-failure case, 1 nonnumeric Feature Ids case, 1 SIMPL conversion case and 1 hidden HDF5 case. |
| Exemplar archive | None. The test source constructs inputs and defines analytical expected values. |
| Legacy comparison | Run against DREAM.3D v6.5.171 on 2026-10-22: 1 of 3 cases match; the differences come from RegularizeZSpacingFilter-D1 and RegularizeZSpacingFilter-D3. A local proof version also matches DREAM3D-NX in 1 of 3 cases; these are configuration and DREAM3D-NX-only option differences, not calculation differences. The comparison predates the Clear Feature Attribute Matrix option (RegularizeZSpacingFilter-D4). |
| Bug flags | None |
| V&V phase | Analytical checks, input-validation checks, legacy comparison and second-engineer review are complete. The Feature Attribute Matrix tests run in-core only. |

## Summary

`RegularizeZSpacingFilter` copies image planes onto a uniform Z spacing from a file of slice-boundary positions. Class 1 fixtures check exact output values and Feature Attribute Matrix contents, and Class 4 checks cover geometry properties and loose child data; all pass in CI. Native pipelines clear the selected Feature Attribute Matrix by default, which differs from DREAM.3D v6.5.171 (`RegularizeZSpacingFilter-D4`).

## Algorithm Relationship

*Classification:* Port

*Evidence:* `src/Plugins/SimplnxCore/src/SimplnxCore/SimplnxCoreLegacyUUIDMapping.hpp` maps the legacy UUID to this filter; both implementations use the strict `>` plane-boundary comparison and truncate the output Z dimension with a minimum of one plane.

## Oracle

*Class:* 1 (Analytical), with 4 (Invariant) companions.

*Applied:* Bounds `[0,1,3,6,10]` give source-plane map `[0,1,2,2,3]` at spacing 2 and `[0]` at spacing 20; invariant checks require preserved X/Y dimensions and spacing, origin, and loose child values. For the Feature Attribute Matrix, a 1×1×4 image has Feature Ids {1,2,3,4} and a Feature matrix of 5 tuples with three arrays; bounds {0,1,3,6,10} at spacing 4 give 2 planes from source slices 0 and 2, so the output Ids are {1,3}. With Renumber on, the Ids become {1,2} and the empty matrix has 3 tuples; with Renumber off, it keeps 5 tuples; with Clear off, the three arrays are copied unchanged. The Ensemble data stays {999, 1} in every mode.

*Encoded:* `src/Plugins/SimplnxCore/test/RegularizeZSpacingTest.cpp::SimplnxCore::RegularizeZSpacingFilter: Valid Execution (New Geometry)` and `Valid Execution (Spacing Exceeds Extent)` contain 2 analytical fixtures; `Valid Execution (In Place)` adds geometry checks. `Clear ON, renumber ON execute` and the other Feature Attribute Matrix cases encode the Feature oracle. All pass in CI.

*Second-engineer review:* Jared Duffey, 2026-07-14.

## Bugs found and fixed

None.

## Code path coverage

30 of 37 paths exercised. Each uncovered row states the missing fixture or required injection.

Source: `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/Algorithms/RegularizeZSpacing.cpp` (249 lines), `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/RegularizeZSpacingFilter.cpp` (391 lines), and `src/simplnx/Utilities/FilterUtilities.cpp` (215 lines, unchanged-AttributeMatrix warning).

Test names below omit the common `SimplnxCore::RegularizeZSpacingFilter: ` prefix.

| # | Phase | Path | Test case |
|---|-------|------|-----------|
| 1 | Preflight | Non-positive Z spacing returns `-5555` | `Invalid Parameters` / `Non-positive Z spacing` |
| 2 | Preflight | Boundary file cannot be opened; return `-5556` | *Not directly tested. Requires a file-open failure after parameter validation or a direct helper call.* |
| 3 | Preflight | Fewer than `ZPoints + 1` parseable values return `-5557` | `Invalid Parameters` / `File with too few values` |
| 4 | Preflight | Decreasing boundary values return `-5558` | `Invalid Parameters` / `Non-monotonic Z boundary values` |
| 5 | Preflight | Non-positive final boundary returns `-5559` | `Invalid Parameters` / `Zero total Z extent` |
| 6 | Geometry | Missing assigned cell AttributeMatrix returns `-5560` | `Invalid Parameters` / `Missing cell Attribute Matrix` |
| 7 | Geometry | Non-DataArray cell member returns `-5561` | `Invalid Parameters` / `Non-DataArray member in cell Attribute Matrix` |
| 8 | Geometry | In-place mode replaces the source geometry through deferred actions | `Valid Execution (In Place)` checks the resulting name, Z dimension and spacing |
| 9 | Geometry | Separate-output mode retains the source geometry | `Valid Execution (New Geometry)` checks geometry properties and all output cell values |
| 10 | Geometry | Copy a loose array with its values intact | `Valid Execution (New Geometry)` checks all four `LooseData` values |
| 11 | Mapping | Output Z dimension truncates to zero; clamp to one plane | `Valid Execution (Spacing Exceeds Extent)` checks dimensions and values `[0,1]` |
| 12 | Mapping | Strict `>` comparison selects source planes, including an exact boundary | `Valid Execution (New Geometry)` checks map `[0,1,2,2,3]` |
| 13 | Copy | Copy each mapped int32 plane as a contiguous slab | `Valid Execution (New Geometry)` and `Valid Execution (Spacing Exceeds Extent)` check every output value |
| 14 | Cancellation | Stop before an array, before a plane copy, or after the copy before renumbering | *Not directly tested. Requires cancellation injection.* |
| 15 | Copy | Copy planes and loose data through HDF5 stores | *Not directly tested. Requires the hidden `real HDF5 slice-copy oracle`; the cited CI evidence covers in-memory execution.* |
| 16 | Execution | Propagate an error when the boundary file is read again | *Not directly tested. Requires a file change between preflight and execution or a direct algorithm call.* |
| 17 | Execution | Reject a non-DataArray cell member with `-5561` | *Not directly tested. Preflight rejects the same member before execution.* |
| 18 | Geometry | Copy a loose group and rebase descendant paths | *Not directly tested. The fixtures contain a loose array, not a loose group.* |
| 19 | Preflight | Warn `-4041` when an additional AttributeMatrix is copied unchanged | `Preflight warns for unchanged Attribute Matrices`: lists the Ensemble path, excludes the cleared Feature matrix, and gives no warning for a geometry with only its Cell Attribute Matrix; `Clear OFF preflight` |
| 20 | Copy | Dispatch boolean and other numeric types, or copy multiple components | *Not directly tested. The fixtures use scalar int32 arrays.* |
| 21 | Parameters | Accept a readable boundary file with a `.dat` or `.csv` extension | `Supported Extensions` |
| 22 | Conversion | Convert legacy geometry selection, file, spacing and in-place default | `SIMPL Backwards Compatibility` / `SIMPL 6.5 (UUID)` and `SIMPL 6.4 (Filter_Name)` |
| 23 | Parameters | A boundary file with another extension returns `-3003` | `Unsupported Extension` |
| 24 | Parameters | A boundary file without an extension returns `-3002` | `Missing Extension` |
| 25 | Feature AM | Clear off: copy every non-cell AttributeMatrix unchanged, report "Feature Data Not Cleared", and ignore the stored Renumber and Feature selections | `Clear OFF preflight`; `Clear OFF execute copies Feature AM unchanged`; `Clear OFF ignores stored renumber` |
| 26 | Feature AM | Clear on: recreate the Feature AttributeMatrix with its source shape and no arrays, list the cleared arrays in "Cleared Feature Data", and copy the Ensemble data unchanged | `Clear ON, renumber OFF preflight`; `Clear ON, renumber OFF execute` |
| 27 | Feature AM | Accept a Feature AttributeMatrix and Feature Ids selected through a second parent, also when that parent is inside another child group, without a second copy | `Clear ON accepts shared parent paths`; `StrictFeatureIds preflight` (alias section); `Feature AM nested alias regression` |
| 28 | Feature AM | Feature AttributeMatrix is not a direct child of the geometry; return `-67431` | `Clear ON Feature AM errors`: code and corrective hint. Parameter validation rejects a missing path first, so the null branch of this check is defensive. |
| 29 | Feature AM | Feature AttributeMatrix is the Cell AttributeMatrix; return `-67432` | `Clear ON Feature AM errors` |
| 30 | Feature AM | Clear and Renumber on, Cell Feature Ids not in the Cell AttributeMatrix; return `-67433`. Accept the same array with Renumber off | `StrictFeatureIds preflight`: code and message |
| 31 | Feature AM | Clear and Renumber on, Cell Feature Ids tuple count differs from the cell count; return `-67434` | `Renumber requires one Feature Id per cell` |
| 32 | Feature AM | Clear and Renumber on, a source Feature Id is negative (`-5355`) or not less than the Feature tuple count (`-5351`); unused slices are also checked | `Renumber validates source Feature Id range`: both codes |
| 33 | Feature AM | Clear and Renumber on: compact the Feature Ids and resize the empty matrix, for a new geometry and in place | `Clear ON, renumber ON execute`; `Clear ON in place`; `Clear ON accepts shared parent paths`; `StrictFeatureIds preflight` (alias section) |
| 34 | Conversion | SIMPL 6.x conversion sets Clear off; the converted pipeline preflights on a geometry with only cell data | `SIMPL Backwards Compatibility` |
| 35 | Feature AM | Feature AttributeMatrix is element data of another geometry; return `-67460` | `Reject another geometry element Feature AM`: linked Vertex AttributeMatrix |
| 36 | Copy | A slice transfer fails; return the store error before compaction or deferred source replacement | `Transfer failure preserves source`: injects `-95120` on the second slice |
| 37 | Parameters | A StringArray or NeighborList Cell Feature Ids selection returns `-211` | `Reject nonnumeric Feature Ids`: both array kinds |

## Test inventory

All 26 cases are in `src/Plugins/SimplnxCore/test/RegularizeZSpacingTest.cpp`. The 25 ordinary cases run in Linux, macOS and Windows in-core builds. All pass in CI.

| Test case | Status | Notes |
|-----------|--------|-------|
| `SimplnxCore::RegularizeZSpacingFilter: Valid Execution (New Geometry)` | new-for-V&V | Checks all 10 output values against `[0,1,2,3,4,5,4,5,6,7]`, geometry dimensions, spacing, origin, four loose child values and source retention. Sets Clear off and the other Feature arguments explicitly. |
| `SimplnxCore::RegularizeZSpacingFilter: Valid Execution (Spacing Exceeds Extent)` | new-for-V&V | Checks the one-plane minimum at spacing 20, output dimensions `(2,1,1)` and values `[0,1]`. Sets the Feature arguments explicitly. |
| `SimplnxCore::RegularizeZSpacingFilter: Valid Execution (In Place)` | new-for-V&V | Checks replacement under the original name, absence of the separate output name, Z dimension 5 and Z spacing 2. Does not assert cell values. Sets the Feature arguments explicitly. |
| `SimplnxCore::RegularizeZSpacingFilter: Invalid Parameters` | new-for-V&V | Six sections check exact codes `-5555`, `-5557`, `-5558`, `-5559`, `-5560` and `-5561`. Each section sets the Feature arguments explicitly. |
| `SimplnxCore::RegularizeZSpacingFilter: real HDF5 slice-copy oracle` | new-for-V&V | Hidden. Requires HDF5 input and output stores; both in-place settings check all 10 cell values, four loose child values and tuple dimensions. Sets the Feature arguments explicitly. |
| `SimplnxCore::RegularizeZSpacingFilter: SIMPL Backwards Compatibility` | new-for-V&V | Dynamic sections `SIMPL 6.5 (UUID)` and `SIMPL 6.4 (Filter_Name)` check the filter UUID, geometry path, input file, spacing and in-place default. Also checks Clear off, Renumber off and the default Feature paths, and preflights the converted pipeline on a geometry with only cell data. |
| `SimplnxCore::RegularizeZSpacingFilter: Supported Extensions` | new-for-V&V | `.dat` and `.csv` inputs pass preflight and execute; output arrays inherit the geometry tuple dimensions. Sets Clear and Renumber off. |
| `SimplnxCore::RegularizeZSpacingFilter: Unsupported Extension` | new-for-V&V | An existing `.zpos` file fails preflight with `-3003`. Covers D5. |
| `SimplnxCore::RegularizeZSpacingFilter: Missing Extension` | new-for-V&V | An existing file without an extension fails preflight with `-3002`. Covers D5. |
| `SimplnxCore::RegularizeZSpacingFilter: Preflight warns for unchanged Attribute Matrices` | new-for-V&V | Checks warning `-4041`. The warning lists the Ensemble path and excludes the cleared Feature matrix. A geometry with only its Cell AttributeMatrix gives no warning. |
| `SimplnxCore::RegularizeZSpacingFilter: Clear ON, renumber OFF preflight` | new-for-V&V | Checks that "Cleared Feature Data" lists the three Feature arrays and no Ensemble array, parameters version 2, Clear default on and Renumber default off. After the actions run, the new matrix has shape {5} and no arrays, and the Ensemble array is {999, 1}. Covers D4. |
| `SimplnxCore::RegularizeZSpacingFilter: Clear OFF preflight` | new-for-V&V | Checks "Feature Data Not Cleared", no "Cleared Feature Data", and warning `-4041`. |
| `SimplnxCore::RegularizeZSpacingFilter: Clear OFF ignores stored renumber` | new-for-V&V | Clear off with Renumber on and nonexistent Feature paths. Preflight and execute succeed, and the copied matrix keeps shape {5} and its 3 arrays. |
| `SimplnxCore::RegularizeZSpacingFilter: StrictFeatureIds preflight` | new-for-V&V | Feature Ids in another AttributeMatrix return `-67433` with the exact message when Renumber is on and are accepted when Renumber is off. Feature Ids in the Cell AttributeMatrix are accepted. Through a second parent, execute gives Ids {1,2}. |
| `SimplnxCore::RegularizeZSpacingFilter: Renumber requires one Feature Id per cell` | new-for-V&V | A Cell AttributeMatrix of 3 tuples on a 4-cell geometry returns one error, `-67434`. |
| `SimplnxCore::RegularizeZSpacingFilter: Renumber validates source Feature Id range` | new-for-V&V | Puts -1 or 5 in slice 1, which the resample does not use. Preflight passes and execute fails with `-5355` or `-5351`. |
| `SimplnxCore::RegularizeZSpacingFilter: Clear ON Feature AM errors` | new-for-V&V | Checks `-67431` and the corrective hint for a matrix outside the geometry, `-67432` for the Cell AttributeMatrix, and an error for a missing path. |
| `SimplnxCore::RegularizeZSpacingFilter: Clear ON accepts shared parent paths` | new-for-V&V | Feature matrix and Feature Ids selected through a second parent, with Renumber off and on. Checks an empty matrix with 5 or 3 tuples, Ids {1,3} or {1,2}, and an unchanged source matrix. |
| `SimplnxCore::RegularizeZSpacingFilter: Clear ON, renumber OFF execute` | new-for-V&V | Checks an empty matrix with shape {5}, Ids {1,3}, Ensemble {999, 1}, and 3 arrays in the source matrix. Covers D4. |
| `SimplnxCore::RegularizeZSpacingFilter: Clear ON, renumber ON execute` | new-for-V&V | Checks the renumber text in "Cleared Feature Data", an empty matrix with shape {3}, Ids {1,2} and Ensemble {999, 1}. Covers D4. |
| `SimplnxCore::RegularizeZSpacingFilter: Clear OFF execute copies Feature AM unchanged` | new-for-V&V | Renumber off and on (ignored). Checks a copied matrix with shape {5} and 3 arrays, `NumElements` {0,1,1,1,1}, unchanged neighbor lists and names, Ids {1,3} and Ensemble {999, 1}. |
| `SimplnxCore::RegularizeZSpacingFilter: Clear ON in place` | new-for-V&V | Clear and Renumber on, in place. Checks that `Image/Cell Feature Data` is empty with shape {3}, dimensions (1,1,2), Ids {1,2}, Ensemble {999, 1}, and that no temporary or output geometry remains. |
| `SimplnxCore::RegularizeZSpacingFilter: Feature AM nested alias regression` | new-for-V&V | The Feature matrix is also linked inside another child group of the geometry. Clear, Renumber and the direct or nested selection are each on and off. Checks the output matrix arrays, the nested copy, an unrelated value of 123 in every case, and an unchanged source matrix. |
| `SimplnxCore::RegularizeZSpacingFilter: Reject another geometry element Feature AM` | new-for-V&V | Clearing a linked matrix that a second geometry registers as element data returns `-67460`. |
| `SimplnxCore::RegularizeZSpacingFilter: Transfer failure preserves source` | new-for-V&V | One successful slice precedes the injected read error. Checks `-95120`, unchanged source geometry and data, and no Feature compaction. |
| `SimplnxCore::RegularizeZSpacingFilter: Reject nonnumeric Feature Ids` | new-for-V&V | StringArray and NeighborList inputs return selection error `-211` without an exception. The message names the path and the accepted array kind. |

## Exemplar archive

- **Archive:** None — inline analytical fixtures.
- **SHA512:** Not applicable. `src/Plugins/SimplnxCore/test/CMakeLists.txt` registers no archive for this filter.
- **Provenance:** Not applicable. The Class 1 and Class 4 oracles are in `src/Plugins/SimplnxCore/test/RegularizeZSpacingTest.cpp`.

## Deviations from DREAM.3D v6.5.171

See `vv/deviations/RegularizeZSpacingFilter.md` for the source comparison and migration guidance. These Part 1 entries describe parameter, validation and Feature data differences.

| Deviation | Observed difference |
|-----------|---------------------|
| `RegularizeZSpacingFilter-D1` | SIMPLNX selects the geometry's assigned cell AttributeMatrix; legacy conversion discards the explicitly selected AttributeMatrix name. |
| `RegularizeZSpacingFilter-D2` | SIMPLNX rejects incomplete or nonnumeric boundary files, decreasing boundaries and a non-positive final boundary. DREAM.3D v6.5.171 lacks these checks. |
| `RegularizeZSpacingFilter-D3` | SIMPLNX can retain the input geometry and create a separate output. DREAM.3D v6.5.171 replaces the selected cell data in place. |
| `RegularizeZSpacingFilter-D4` | Native SIMPLNX pipelines clear the selected Feature AttributeMatrix by default and can renumber the Feature Ids. DREAM.3D v6.5.171 leaves the Feature AttributeMatrix unchanged. Converted 6.x pipelines start with Clear off. |
| `RegularizeZSpacingFilter-D5` | SIMPLNX accepts only `.txt`, `.dat` and `.csv` boundary files (`-3003` for another extension, `-3002` for none). DREAM.3D v6.5.171 reads a file with any name. |
