# V&V Report: ComputeFeatureCentroidsFilter

|        |              |
|--------|--------------|
| Plugin | SimplnxCore |
| SIMPLNX UUID | `c6875ac7-8bdd-4f69-b6ce-82ac09bd3421` |
| SIMPLNX Human Name | Compute Feature Centroids |
| DREAM.3D v6.5.171 equivalent | `FindFeatureCentroids` (Generic plugin, SIMPL UUID `6f8ca36f-2995-5bd3-8672-6b0b80d5b2ca`) |
| Verified commit | *<filled at SBIR deliverable assembly>* |
| Status | READY FOR REVIEW |
| Sign-off | Michael Jackson, 2026-07-07; second engineer: Matthew Marine, 2026-07-10 |

## At a glance

| Aspect | Current state |
|--------|---------------|
| Algorithm Relationship | Port of the non-periodic `FindFeatureCentroids` calculation in DREAM.3D v6.5.171. SIMPLNX adds periodic centroids, double-precision cell coordinates and bulk data access. |
| Oracle (confirmed) | Class 1 analytical means, a sorted-coordinate periodic oracle and Class 4 invariants are encoded in `test/ComputeFeatureCentroidsTest.cpp`. All pass in CI. |
| Code paths enumerated | 28 of 35 exercised by the ordinary and hidden tests. The table identifies validation, cancellation and I/O gaps. |
| Tests today | 11 test cases: nine ordinary cases and two hidden HDF5 storage-contract cases. |
| Exemplar archive | None. The tests construct inputs and expected values in C++. |
| Legacy comparison | Run against DREAM.3D v6.5.171 on 2026-10-22. The in-core and forced out-of-core outputs on 2026-12-07 match the archived DREAM3D-NX output. 1 of 3 cases match; the differences come from `ComputeFeatureCentroidsFilter-D1` and `ComputeFeatureCentroidsFilter-D2`. A local proof version with the D1 fix matches DREAM3D-NX in 2 of 3 cases; the remaining case uses the DREAM3D-NX-only periodic option (D2). |
| Bug flags | None. |
| V&V phase | The legacy comparison is current. A second engineer must review the periodic algorithm and tests added since sign-off. |

## Summary

`ComputeFeatureCentroidsFilter` calculates each feature's mean cell-center position with compensated summation. Its optional periodic mode finds the unique largest empty gap on each axis where the feature spans the image, unwraps the cells across that gap and takes their arithmetic mean. Analytical fixtures, a sorted-coordinate oracle and invariants verify the results; the V&V found and fixed two periodic-centroid defects.

## Algorithm Relationship

*Classification:* Port

*Evidence:* The non-periodic calculation preserves the Kahan sums and division by cell count in `Source/Plugins/Generic/GenericFilters/FindFeatureCentroids.cpp`; SIMPLNX adds double-precision coordinates, periodic means, validation and bulk reads.

## Oracle

*Class:* 1 (Analytical), with 4 (Invariant) companions.

*Applied:* Hand-derived arithmetic means check ordinary features. Independently unwrapped coordinates check the periodic fixtures: fixtures D and E, a five-cell feature with unequal populations (4.7, where a circular mean gives 4.75), the same feature on each axis, origin and spacing, wrapping on all three axes and a populated feature 0. Fixture F and the full-occupancy and tied-gap fixtures check the arithmetic fallback, and fixture D checks an unchanged non-spanning feature. A sorted-coordinate oracle in the test file computes the expected periodic centroids of 48 seeded random images without the algorithm.

*Encoded:* `src/Plugins/SimplnxCore/test/ComputeFeatureCentroidsTest.cpp::Class 1 - Analytical Centroids` and `::Class 1/4 - Periodic Boundary` contain fixtures A–F and eight periodic sections with absolute margin `1e-4`; `::sorted-coordinate periodic oracle` uses margin `2e-4`; `::Bulk boundary and failure propagation` adds a 65,537-cell analytical fixture. All pass in CI.

*Second-engineer review:* Michael Jackson, 2026-07-16 (recorded technical-authority review).

## Bugs found and fixed

All defects in this table are fixed. DREAM3D-NX v7.4.2 contains the fix for `ComputeFeatureCentroidsFilter-D3`. The fix for `ComputeFeatureCentroidsFilter-D4` will be in the DREAM3D-NX release after v7.4.2.

| Deviation | Defect | Affected released versions | Resolution |
|-----------|--------|----------------------------|------------|
| `ComputeFeatureCentroidsFilter-D3` | The periodic offset ignored spacing and mixed cell-index distances with physical coordinates. | DREAM3D-NX v7.2.1 through v7.4.1. DREAM.3D v6.5.171 was not affected. | Periodic calculations use physical coordinates and domain lengths that include spacing. |
| `ComputeFeatureCentroidsFilter-D4` | A constant half-span offset gave incorrect centroids for asymmetric wrapped features and could place them outside the domain. | DREAM3D-NX v7.2.1 through v7.4.2. DREAM.3D v6.5.171 was not affected. | The unique largest empty gap sets the cut; cells at or before it move by one domain length before the arithmetic mean. A tie or full occupancy keeps the ordinary mean. |

## Code path coverage

28 of 35 paths exercised. The algorithm has no separate out-of-core branch.

Source: `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/Algorithms/ComputeFeatureCentroids.cpp` (473 lines), `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/ComputeFeatureCentroidsFilter.cpp` (173 lines), and `src/simplnx/Utilities/DataArrayUtilities.cpp` (731 lines; shared FeatureIds and cell tuple-count validation).

| # | Phase | Path | Test case |
|---|-------|------|-----------|
| 1 | Preflight | Create a float32 centroid array with three components per feature | `Class 1 - Analytical Centroids` |
| 2 | Preflight | Missing feature AttributeMatrix → error `-12700` | *Not directly tested. Parameter validation rejects a missing selection before this guard.* |
| 3 | Validation | FeatureId exceeds the feature tuple count → error `-5351` | `Error - FeatureId exceeds Feature AM` checks an invalid result, without asserting the error code |
| 4 | Validation | Negative FeatureId → error `-5355` | *Not directly tested. No fixture supplies a negative ID.* |
| 5 | Validation | Propagate a FeatureIds bulk-read failure | `Bulk boundary and failure propagation` injects `-91911` on the second validation read and checks that output remains zero |
| 6 | Sweep | Cancellation after validation or before a chunk → return | *Not directly tested. The cancellation fixtures cancel only the periodic passes (path 33).* |
| 7 | Sweep | Read a full 65,536-cell chunk and a partial tail | `Bulk boundary and failure propagation` and the hidden `real HDF5 65536-block tail oracle` check centroids across the boundary |
| 8 | Sweep | Propagate a FeatureIds read failure during accumulation | *Not directly tested. The injected second-read failure occurs during validation.* |
| 9 | Sweep | Skip a negative FeatureId | *Not directly tested. Validation rejects negative IDs before the sweep.* |
| 10 | Sweep | Accumulate cells assigned to feature 0 | `Class 1/4 - Periodic Boundary`, "populated feature zero is corrected while an unused feature stays zero", feature 0 = (10, 0.5, 0.5) |
| 11 | Sweep | Track index ranges and accumulate X, Y and Z with Kahan sums | `Class 1 - Analytical Centroids`, fixtures A–C |
| 12 | Periodic | Select feature/axis candidates that reach both faces of an axis with more than one cell | `Class 1/4 - Periodic Boundary`, fixtures D–F and the eight periodic sections |
| 13 | Finalize | Nonempty feature → divide each sum by its count | `Class 1 - Analytical Centroids`, fixtures A–C |
| 14 | Finalize | Empty feature → retain zero centroid | `Class 1 - Analytical Centroids`, fixtures A–C |
| 15 | Periodic | Periodic mode off → retain arithmetic means | `Class 1/4 - Periodic Boundary`, fixtures D and E, non-periodic controls |
| 16 | Periodic | Empty feature → skip adjustment | `Class 1/4 - Periodic Boundary`, empty feature 0 in fixtures D–F and the unused feature 2 in "populated feature zero…" |
| 17 | Periodic | Feature does not span an axis → retain its component | `Class 1/4 - Periodic Boundary`, fixture D, feature 2; `bounded periodic scans and failures`, "no wrapped pair…" (2 reads) |
| 18 | Periodic | Every coordinate on the axis is occupied → retain arithmetic mean | `Class 1/4 - Periodic Boundary`, fixture F and "complete axis occupancy…" (13.5/7) |
| 19 | Periodic | Tied largest gaps → retain arithmetic mean | `Class 1/4 - Periodic Boundary`, "tied largest gaps…" (3.3); `bounded periodic scans and failures`, "equal maxima across windows…" |
| 20 | Periodic | Unique largest gap → unwrap, average, map back into the domain and convert with origin and spacing | `Class 1/4 - Periodic Boundary`, fixtures D (X = 3.5) and E (X = 11), the 4.7, origin and spacing and circular-anchor (8/3) sections; `sorted-coordinate periodic oracle` |
| 21 | Periodic | No component adjusted → skip the weighted pass and the adjustment message | `bounded periodic scans and failures`, "tied or full-axis gaps omit the weighted correction scan" (3 reads) |
| 22 | Periodic | At least one component adjusted → run the weighted pass and send the adjustment message | `bounded periodic scans and failures`, "one wrapped pair…" (4 reads); the message is not checked |
| 23 | Output | Publish finalized centroids with one bulk write | `Class 1 - Analytical Centroids` and `Bulk boundary and failure propagation` |
| 24 | Output | Propagate a centroid write failure | *Not directly tested. No fixture injects an output-store failure.* |
| 25 | Sweep | Empty image → skip all chunks | *Not directly tested. Every fixture has at least one cell.* |
| 26 | Periodic | Wrap a feature across a multi-cell Y or Z extent | `Class 1/4 - Periodic Boundary`, "works on each axis" and "a feature can wrap on all three axes" |
| 27 | Preflight | Cell Feature Ids tuple count differs from the selected geometry's cell count → error `-12701` | `Geometry cell tuple count` checks 0, 11 and 13 tuples against 12 cells |
| 28 | Validation | Feature-sized or geometry working sizes overflow → error `-5320` | `checked working sizes` |
| 29 | Periodic | Working-memory grant below 8 bytes → error `-5321`; output not published | `bounded periodic scans and failures`, "subminimum and zero grants…" |
| 30 | Periodic | Batch candidates into occupancy scans that fit the grant | `bounded periodic scans and failures`, "two wrapped features batch into one or two occupancy scans" (4 and 5 reads) |
| 31 | Periodic | Split an axis into windows that carry the gap and tie state | `bounded periodic scans and failures`, "minimum grant carries…", "word 63/64 boundary…" and "equal maxima across windows…" |
| 32 | Periodic | Propagate a FeatureIds read failure in the occupancy or weighted pass; output not published | `bounded periodic scans and failures`, "occupancy and weighted read failures…" (`-91912`) |
| 33 | Periodic | Cancellation in the occupancy or weighted pass → return; output not published | `bounded periodic scans and failures`, "cancellation in occupancy or weighted pass…" |
| 34 | Periodic | Return read warnings from the occupancy and weighted passes | `bounded periodic scans and failures`, "successful occupancy and weighted read warnings reach the caller" (`-91913`) |
| 35 | Periodic | Send an occupancy-scan message after scan 1, 2, 4 and each later power of two | `bounded periodic scans and failures`, "minimum grant carries…" exercises the path without checking the message |

## Test inventory

On 2026-12-07 the nine ordinary cases passed in both builds. Both hidden HDF5 cases passed in the out-of-core build through `SimplnxCoreOocStoreContracts`.

| Test case | Status | Notes |
|-----------|--------|-------|
| `SimplnxCore::ComputeFeatureCentroidsFilter: real HDF5 65536-block tail oracle` | kept | Added by #1750. Hidden. Defines exact centroids for feature 0, a two-cell feature across the block boundary and an empty feature, with periodic mode off and on. |
| `SimplnxCore::ComputeFeatureCentroidsFilter: real HDF5 wrapped weighted oracle` | kept | Added by #1936. Hidden. Checks the unequal-population result (4.7, 0.9, 0.5) with HDF5 out-of-core FeatureIds and centroid stores. With `SIMPLNX_CENTROID_TIMING` set, it also runs a 32768×16 working-memory probe at several grants. |
| `SimplnxCore::ComputeFeatureCentroidsFilter: Class 1 - Analytical Centroids` | new-for-V&V | Fixtures A–C check arithmetic means, empty features, a single-cell feature and 3D Z indexing at margin `1e-4`. |
| `SimplnxCore::ComputeFeatureCentroidsFilter: Class 1/4 - Periodic Boundary` | new-for-V&V | Fixtures D–F check X = 3.5 and X = 11 for wrapped features, an unchanged non-spanning feature and the domain-filling fallback. D and E replace the constant-offset expectations (`ComputeFeatureCentroidsFilter-D4`). Eight more sections check the unequal-population result 4.7 (ordinary mean 2.7), the same case on each axis, (19.4, -1.3, 9.0) with spacing (2, 3, 4) and origin (10, -4, 7), X = 8/3 where circular-anchor recentering differs, full occupancy (13.5/7), tied gaps (3.3), wrapping on all three axes and a populated feature 0. |
| `SimplnxCore::ComputeFeatureCentroidsFilter: sorted-coordinate periodic oracle` | kept | Added by #1936. 48 random label images (seed 19077, 2–6 × 2–5 × 2–4 cells, origin (10, -3, 7), spacing (2, 1.25, 0.5)) compared with an independent sorted-coordinate calculation at margin `2e-4`. |
| `SimplnxCore::ComputeFeatureCentroidsFilter: bounded periodic scans and failures` | kept | Added by #1936. Counts FeatureIds reads for each scan plan, checks small grants and window edges, error `-5321` for a grant below 8 bytes, injected read failure `-91912`, cancellation and warning `-91913`. Failures leave the output unpublished and release the working-memory reservation. |
| `SimplnxCore::ComputeFeatureCentroidsFilter: checked working sizes` | kept | Added by #1936. Checks error `-5320` when feature-sized byte counts or the geometry XY or XYZ products overflow, before any scratch allocation or voxel scan. |
| `SimplnxCore::ComputeFeatureCentroidsFilter: Error - FeatureId exceeds Feature AM` | new-for-V&V | Supplies ID 5 with two feature tuples and requires an invalid execution result. |
| `SimplnxCore::ComputeFeatureCentroidsFilter: Bulk boundary and failure propagation` | kept | Checks physical centroids across 65,536 cells plus a tail; checks validation-read error `-91911` and an unchanged zero output. |
| `SimplnxCore::ComputeFeatureCentroidsFilter: SIMPL Backwards Compatibility` | kept | The shared loader checks filter identity and empty comments for the generated `6_4` and `6_5` variants. The expected arguments are `Scan`, `Scan/Cells/GrainIds`, `Scan/Grains` and `GrainCenters`. |
| `SimplnxCore::ComputeFeatureCentroidsFilter: Geometry cell tuple count` | kept | Added by #1840. For a 12-cell image, rejects 0, 11 and 13 tuples with error `-12701` and checks the input path and counts in the message. Accepts 12 tuples in another Attribute Matrix with a different tuple shape. |

## Exemplar archive

- **Archive:** None. Inputs and analytical expectations are defined in the test source.
- **SHA512:** Not applicable; these tests consume no exemplar archive from `src/Plugins/SimplnxCore/test/CMakeLists.txt`.
- **Provenance:** `src/Plugins/SimplnxCore/vv/provenance/ComputeFeatureCentroidsFilter.md`

## Deviations from DREAM.3D v6.5.171

See `vv/deviations/ComputeFeatureCentroidsFilter.md` for the source comparison, affected users and recommendations. Only Part 1 entries appear here.

| Deviation | Observed difference |
|-----------|---------------------|
| `ComputeFeatureCentroidsFilter-D1` | SIMPLNX computes cell-center coordinates in float64; DREAM.3D v6.5.171 rounds them to float32 before accumulation. |
| `ComputeFeatureCentroidsFilter-D2` | SIMPLNX adds an optional periodic centroid calculation. DREAM.3D v6.5.171 has no periodic mode. |
