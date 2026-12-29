# V&V Report: WriteDREAM3DFilter

|        |              |
|--------|--------------|
| Plugin | SimplnxCore |
| SIMPLNX UUID | `b3a95784-2ced-41ec-8d3d-0242ac130003` |
| SIMPLNX Human Name | Write DREAM3D-NX File |
| DREAM.3D v6.5.171 equivalent | `DataContainerWriter` (SIMPL UUID `3fcd4c43-9d75-5b86-aad4-4441bc914f37`) |
| Verified commit | *<filled at SBIR deliverable assembly>* |
| Status | READY FOR REVIEW |
| Sign-off | Matthew Marine, 2026-07-23; second engineer: Michael Jackson, 2026-08-20 |

## At a glance

| Aspect | Current state |
|--------|---------------|
| Algorithm Relationship | Rewrite of DREAM.3D v6.5.171 `DataContainerWriter`. SIMPLNX writes the version 8 HDF5 layout, with atomic file replacement and optional compression. |
| Oracle (confirmed) | Class 1 constructed values, HDF5 layout checks and XDMF filename checks, with a Class 4 compression-size check. The ordinary tests in `test/DREAM3DFileTest.cpp` encode these checks. All pass in CI. |
| Code paths enumerated | 20 of 23 exercised: the ordinary test cases, the shared-writer tests in `test/H5Test.cpp` and `test/H5IdHandleTest.cpp`, and, in the out-of-core build, the hidden storage-boundary case. The staged-file creation, detached-pipeline and commit failure paths have no test. |
| Tests today | 26 test cases in the shared file (25 ordinary, 1 hidden storage-boundary case that the out-of-core build runs), 1 pipeline-state integration case and 6 shared-writer cases. They cover writing, reading, compression, geometry ownership, sidecar failure, failed and cancelled saves, XDMF hyperslabs, hard links, pipeline state and SIMPL conversion. |
| Exemplar archive | None for writer verification. The writer fixtures construct their input and expected values in C++. |
| Legacy comparison | Not run — comparison artifacts are not available. |
| Bug flags | None |
| V&V phase | READY FOR REVIEW. After sign-off, fixes changed the writer's behavior: it reports failed `.xdmf` and HDF5 metadata writes (D6), writes full-rank XDMF hyperslabs (D7) and no longer links a shared object to NeighborList counts (D8). A failed or cancelled save leaves the existing files unchanged. The second engineer must review these changes. |

## Summary

`WriteDREAM3DFilter` saves a DataStructure and its preceding pipeline in a `.dream3d` file, with optional compression and an XDMF sidecar. Constructed values and direct HDF5 layout checks verify the writer; the ordinary tests all pass in CI. DREAM3D-NX v7.4.2 contains the two shared-I/O defect fixes found during V&V. The release after v7.4.2 contains fixes for four defects found after it (D5 through D8).

## Algorithm Relationship

*Classification:* Rewrite

*Evidence:* `SimplnxCoreLegacyUUIDMapping.hpp` maps `DataContainerWriter` to this filter; `Dream3dIO.hpp` defines version 8.0 with a `DataStructure` layout instead of the legacy version 7.0 `DataContainers` layout.

## Oracle

*Class:* 1 (Analytical), with 4 (Invariant) companions.

*Applied:* Constructed values define expected arrays and geometry links; HDF5 probes check compression, and XDMF text checks require the output filename in data references.

*Encoded:* `src/Plugins/SimplnxCore/test/DREAM3DFileTest.cpp::WriteDREAM3DFilter:Valid Parameters`, [File I/O test](../test/DREAM3DFileTest.cpp#L1415), and the five `WriteDREAM3DFilter: Compression_*` cases provide seven content, layout and validation fixtures. All pass in CI.

*Second-engineer review:* Michael Jackson, 2026-08-20.

## Bugs found and fixed

All defects in this table are fixed. DREAM3D-NX v7.4.2 contains the fixes for `WriteDREAM3DFilter-D3` and `WriteDREAM3DFilter-D4`. `WriteDREAM3DFilter-D5` through `WriteDREAM3DFilter-D8` were found after the V&V. Their fixes will be in the DREAM3D-NX release after v7.4.2.

| Deviation | Defect | Affected released versions | Resolution |
|-----------|--------|----------------------------|------------|
| `WriteDREAM3DFilter-D3` | XDMF node-geometry helpers exchanged the geometry name and HDF5 filename, which broke attribute references. | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. | Each helper forwards the geometry name and filename in the correct order. |
| `WriteDREAM3DFilter-D4` | The shared `ReadFile` utility checked the pipeline result twice and could access a failed DataStructure result. | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. | The reader returns DataStructure import errors before it accesses the value. |
| `WriteDREAM3DFilter-D5` | The saved pipeline lost each filter's disabled flag and comments, so a replay ran filters that the original pipeline skipped. | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was not affected. | Pipeline node copies keep the disabled flag and comments. |
| `WriteDREAM3DFilter-D6` | A failed `.xdmf` write or a failed HDF5 metadata write or close was reported as a successful save. | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 also ignored a failed `.xdmf` open. | Report `-6062`, `-6063` or `-6064` for the `.xdmf` file and the HDF5 error for the `.dream3d` file. Stage both files and keep the existing files when a save fails or is cancelled. |
| `WriteDREAM3DFilter-D7` | The XDMF hyperslabs of 2- and 6-component arrays had two-column selectors that did not match the rank of an Image Geometry dataset. | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 wrote the same selectors. | Write one start, stride and count value for each stored HDF5 axis. |
| `WriteDREAM3DFilter-D8` | A shared object written after a NeighborList could be saved as a link to the NeighborList counts. | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was not affected. | Only importable objects become hard-link targets. |

## Code path coverage

20 of 23 paths exercised. The algorithm has no separate out-of-core branch; the hidden storage-boundary case checks the shared HDF5 writer with out-of-core input stores.

Source: `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/Algorithms/WriteDREAM3D.cpp` (50 lines) and `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/WriteDREAM3DFilter.cpp` (142 lines). The algorithm passes the save to the path overload of `dream3d::WriteFile` in `src/simplnx/Utilities/Parsing/DREAM3D/Dream3dIO.cpp` (3387 lines), which stages both files and runs paths 6, 7 and 13 to 23.

| # | Phase | Path | Test case |
|---|-------|------|-----------|
| 1 | Preflight | Empty output path is rejected | `WriteDREAM3DFilter:Invalid Parameters` — `Empty FilePath` checks an invalid result, not a specific error code |
| 2 | Preflight | Compression enabled, level below 1 → error `-2` | `WriteDREAM3DFilter:Invalid Parameters`; `WriteDREAM3DFilter: Compression_Preflight_RejectsOutOfRangeLevel` |
| 3 | Preflight | Compression enabled, level above 9 → error `-2` | `WriteDREAM3DFilter: Compression_Preflight_RejectsOutOfRangeLevel` |
| 4 | Preflight | Compression disabled → ignore an out-of-range level | `WriteDREAM3DFilter: Compression_Preflight_RejectsOutOfRangeLevel` |
| 5 | Preflight | Valid parameters → success | `WriteDREAM3DFilter:Valid Parameters` |
| 6 | Setup | `AtomicFile::Create` fails for the staged file → return its error | *Not directly tested. No fixture injects a destination or permission failure at creation.* |
| 7 | Setup | `AtomicFile::Create` succeeds | `WriteDREAM3DFilter:Valid Parameters` |
| 8 | Pipeline | A pipeline node has no preceding pipeline → error `-15` | *Not directly tested. No fixture supplies a detached pipeline node.* |
| 9 | Pipeline | A pipeline node supplies its preceding pipeline | [Single-file import/export test](../test/DREAM3DFileTest.cpp#L1499); [Multiple-file import/export test](../test/DREAM3DFileTest.cpp#L1606); `SimplnxCore::Pipeline persistent state: write extract replay` checks the disabled flags and comments of the embedded pipeline (`WriteDREAM3DFilter-D5`) |
| 10 | Pipeline | No pipeline node → write an empty pipeline | `WriteDREAM3DFilter:Valid Parameters` — combined reader accepts the saved pipeline and data |
| 11 | Compression | Enabled → use the selected compression level | `WriteDREAM3DFilter: Compression_On_IsChunkedAndDeflated`; `WriteDREAM3DFilter: Compression_SmallArray_Bypasses`; `WriteDREAM3DFilter: Compression_LevelsRoundTrip` |
| 12 | Compression | Disabled → set compression level to zero | `WriteDREAM3DFilter: Compression_Off_IsContiguous` |
| 13 | Write | Writing the staged `.dream3d` file fails → return its error; the existing files are unchanged | `WriteDREAM3DFilter:Unwritable DataObject Type` — error `-5`, no destination file; `DREAM3D::WriteFile keeps the existing files when a save fails or is cancelled` (`test/H5Test.cpp`) — error `-5` over an existing pair, both files keep their bytes |
| 14 | Write | `WriteFile` succeeds | `WriteDREAM3DFilter:Valid Parameters` — expected data values survive the round trip |
| 15 | File replacement | Atomic file replacement fails → return its error | *Not directly tested. No fixture injects a failure after the temporary file is written.* |
| 16 | File replacement | Atomic file replacement succeeds | `WriteDREAM3DFilter:Valid Parameters` — destination exists and can be read |
| 17 | XDMF | Enabled → write the staged sidecar and install it | `DREAM3D::WriteFile replaces existing files and creates missing folders` (`test/H5Test.cpp`); [Single-file import/export test](../test/DREAM3DFileTest.cpp#L1499) exercises the install; [Pipeline and XDMF combinations test](../test/DREAM3DFileTest.cpp#L1307) checks references from the shared writer |
| 18 | XDMF | Sidecar replacement fails after the main file is committed → error `-78500` with partial-save advice and the system error | `SimplnxCore::WriteDREAM3DFilter: Reports a blocked XDMF replacement`. An existing directory blocks the sidecar path |
| 19 | XDMF | Disabled → skip sidecar rename | `WriteDREAM3DFilter:Valid Parameters`; `WriteDREAM3DFilter: Compression_Off_IsContiguous` |
| 20 | Storage boundary | Write a full source chunk and one extra tuple | `SimplnxCore::WriteDREAM3DFilter: real HDF5 chunk-tail raw-read oracle` — hidden; the out-of-core build runs it through `SimplnxCoreOocStoreContracts` |
| 21 | Cancellation | Cancellation after both staged files are written → return `-1`; the existing files are unchanged | `DREAM3D::WriteFile keeps the existing files when a save fails or is cancelled` (`test/H5Test.cpp`), section "the save is cancelled". The filter passes its cancel flag to the same function. |
| 22 | XDMF | Opening, writing or closing the staged sidecar fails → error `-6062`, `-6063` or `-6064`; no commit, the existing files are unchanged | `DREAM3D::WriteXdmf reports open, write and close failures` and `DREAM3D::WriteFile keeps the existing files when a save fails or is cancelled` (`test/H5Test.cpp`) |
| 23 | Write | An HDF5 attribute write or a required metadata close fails → return the error; the existing file is unchanged | `SimplnxCore::WriteDREAM3DFilter: failed TupleDims write preserves the destination` — error `-20634`; `HDF5 writers propagate required metadata close failures` (`test/H5IdHandleTest.cpp`) |

## Test inventory

`src/Plugins/SimplnxCore/test/DREAM3DFileTest.cpp` contains 26 of the cases below. Its other 15 TEST_CASEs are read-side or core cases outside this V&V. Six shared-writer cases are in `test/H5Test.cpp` and `test/H5IdHandleTest.cpp`. The pipeline-state integration case is in `src/Plugins/SimplnxCore/test/PipelineTest.cpp`. Core cases in `test/PipelineSaveTest.cpp` check pipeline copies, segments, value operations and placeholder state (`Pipeline persistent state: filter deep copy`, `deep copy and segments`, `value operations`, `placeholder JSON loading`, `placeholder copies current disabled state` and `placeholder keeps malformed disabled payload`). On 2026-12-07 the ordinary cases passed in the in-core and out-of-core builds, and the hidden case passed in the out-of-core build. On 2026-12-29 the ordinary cases and the six shared-writer cases passed in the in-core build. Linked test labels point to the exact declarations in `DREAM3DFileTest.cpp`.

| Test case | Status | Notes |
|-----------|--------|-------|
| `WriteDREAM3DFilter:Invalid Parameters` | kept | Rejects an empty output path and compression level 0 when compression is enabled. |
| `SimplnxCore::WriteDREAM3DFilter: real HDF5 chunk-tail raw-read oracle` | kept | Added by #1750. Hidden; runs in the out-of-core build through the `SimplnxCoreOocStoreContracts` ctest entry. Direct HDF5 reads compare 262,148 uint32 values across a 65,536-tuple boundary, with compression off and on; checks the deflate flag. |
| `WriteDREAM3DFilter:Valid Parameters` | kept | Executes the filter and checks constructed values, geometry links and tuple shapes after reading the result. |
| [Pipeline and XDMF combinations test](../test/DREAM3DFileTest.cpp#L1307) | kept | Calls the shared writer for four pipeline/sidecar combinations. Checks XDMF filename prefixes when enabled. |
| [FileData overload test](../test/DREAM3DFileTest.cpp#L1328) | new-for-V&V | Calls the FileData overload and checks pipeline size, constructed values and tuple shapes after reading. |
| [Invalid-file test](../test/DREAM3DFileTest.cpp#L1353) | kept | Checks failure for an empty path in all four pipeline/sidecar combinations. |
| `SimplnxCore::WriteDREAM3DFilter: Reports a blocked XDMF replacement` | kept | Added by #1990. An existing directory at the sidecar path blocks the replacement. Checks one error `-78500`, a message that starts "The .dream3d file '…' was saved. Its .xdmf file '…' could not be saved.", a regular `.dream3d` file and the unchanged sidecar directory. |
| `SimplnxCore::Pipeline persistent state: write extract replay` | kept | Added by #1974. In `PipelineTest.cpp`. Writes an empty DataStructure after a disabled reader with a missing input file, with fixed comments on both filters. Checks the disabled flags and comments in the embedded JSON, extracts the pipeline with `ExtractPipelineToFileFilter`, then preflights and executes it. The missing reader must stay skipped; an enabled reader makes the replay fail. It does not check out-of-core storage of real arrays. Pins the `WriteDREAM3DFilter-D5` fix. |
| `WriteDREAM3DFilter:Unwritable DataObject Type` | new-for-V&V | A GridMontage has no registered HDF5 factory. Checks error `-5` and no destination file. |
| `SimplnxCore::WriteDREAM3DFilter: failed TupleDims write preserves the destination` | kept | A one-tuple matrix with 16,384 unit extents exceeds the compact HDF5 attribute size. Checks error `-20634`, the unchanged bytes of the existing file and the original matrix shape after reading it again (D6). |
| `DREAM3D::WriteFile keeps the existing files when a save fails or is cancelled` | kept | In `test/H5Test.cpp`. Over an existing `.dream3d` and `.xdmf` pair, a failed `.dream3d` write (`-5`), a failed `.xdmf` write (`-6063`) or close (`-6064`) and a cancel (`-1`) each return one error. Both files keep their bytes and no temporary folder remains (D6). |
| `DREAM3D::WriteXdmf reports open, write and close failures` | kept | In `test/H5Test.cpp`. Checks `-6062`, `-6063` and `-6064` (D6). |
| `DREAM3D::WriteFile replaces existing files and creates missing folders` | kept | In `test/H5Test.cpp`. Checks that a save replaces an existing pair and creates a missing output folder. |
| `DREAM3D::WriteFile matches XDMF hyperslabs to the stored cell dimensions` | kept | In `test/H5Test.cpp`. A 4×3×2 Image Geometry with 2-, 6- and 2×3-component cell arrays. Checks the HDF5 dataset shapes and each hyperslab's dimensions, selector and source shape (D7). |
| `HDF5 auxiliary metadata cannot redirect a hard link` | kept | In `test/H5IdHandleTest.cpp`. A counts dataset from a separate DataStructure has the same object id as a written group. Checks that the counts dataset is not importable, and that the group's second location holds the group and not the counts (D8). |
| `HDF5 writers propagate required metadata close failures` | kept | In `test/H5IdHandleTest.cpp`. A test hook fails the close of required metadata, such as NextObjectId. Checks that the writer returns the error (D6). |
| [File I/O test](../test/DREAM3DFileTest.cpp#L1415) | kept | Checks arrays, scalar values, eight geometry types and links, pipeline size and filter names; validates XDMF filename prefixes. |
| `DREAM3DFileTest::StringArray` | kept | Writes and reads `foo`, `bar`, `baz` through the filters and compares every string. |
| [Single-file import/export test](../test/DREAM3DFileTest.cpp#L1499) | kept | Executes an export pipeline; checks imported objects and the difference between execution stores and metadata-only preflight stores. |
| `DREAM3DFileTest: Preflight imports geometry connectivity as metadata-only stores` | kept | Reader check on `geoms.dream3d`: ten connectivity/bounds paths in each of the `Preflight`, `Execute` and `DataStructureReader::ReadFile` dynamic-section groups. Checks store type and tuple count. |
| [Multiple-file import/export test](../test/DREAM3DFileTest.cpp#L1606) | kept | Imports two exported files; checks both top-level groups and tuple shapes. |
| `DREAM3DFileTest: Existing Data Objects Test` | kept | Reader check: imports Small IN100 into a populated DataStructure and checks tuple shapes. |
| `DREAM3DFileTest: Path Import Policy Tests` | kept | Reader check: imports all paths or includes/excludes selected leaves and parents from Small IN100. |
| `SimplnxCore::ReadDREAM3DFilter: SIMPL Backwards Compatibility` | kept | Reader conversion check in generated `6_4` and `6_5` variants. Checks one filter, its UUID, empty comments, the file path, the `LegacySelection` import policy, six data paths and the excluded containers. |
| `SimplnxCore::WriteDREAM3DFilter: SIMPL Backwards Compatibility` | kept | Generated `6_4` and `6_5` variants check one filter, its UUID, empty comments, the output path `/test/path/output.dream3d`, XDMF on and compression off. |
| `DREAM3DFileTest: DataArray datasets are chunked+deflated when WriteOptions requests it` | kept | Shared writer: 500,000 float32 values, level 5 deflate, chunked layout and exact array round trip. |
| `WriteDREAM3DFilter: Compression_Off_IsContiguous` | kept | Checks contiguous layout and no deflate for 200,000 float32 values. |
| `WriteDREAM3DFilter: Compression_On_IsChunkedAndDeflated` | kept | Checks chunked layout, level 5 deflate and an exact round trip of 500,000 float32 values. |
| `WriteDREAM3DFilter: Compression_SmallArray_Bypasses` | kept | A 400-byte array stays contiguous; a 2 MB array uses chunking and deflate. |
| `WriteDREAM3DFilter: Compression_LevelsRoundTrip` | kept | Checks one million repeating values at levels 1, 5 and 9, then requires non-increasing file size for this fixture. |
| `DREAM3DFileTest: Geometry Nested In DataGroup Round Trip` | kept | Eight dynamic sections: VertexGeom, EdgeGeom, TriangleGeom, QuadGeom, TetrahedralGeom, HexahedralGeom, ImageGeom and RectGridGeom. Checks concrete types at top level and inside a group. |
| `WriteDREAM3DFilter: Compression_Preflight_RejectsOutOfRangeLevel` | kept | Rejects levels 0 and 10 with compression enabled; accepts level 0 with compression disabled. |
| `DREAM3DFileTest: PreflightCache avoids re-reading unchanged files` | kept | Reader cache check: repeated preflight adds no miss or file open; execution reads values, and file replacement invalidates the cache. |

## Exemplar archive

- **Archive:** None for writer verification. The two Small IN100 reader cases use `Small_IN100_dream3d_v3.tar.gz`; writer expectations are constructed in C++.
- **SHA512:** No writer archive. The shared reader archive matches `test/CMakeLists.txt`: `bfa9547e787b0f8e8122702da0eb4e519f48a48bf4f94aad020f72479d071d32dfc96a1425705874c68507a61ed391d28606d9c4f4acd559043ef0ace64fd33f`.
- **Provenance:** Not applicable to the constructed writer fixtures; their builders and expected values are in `src/Plugins/SimplnxCore/test/DREAM3DFileTest.cpp`.

## Deviations from DREAM.3D v6.5.171

See `vv/deviations/WriteDREAM3DFilter.md` for the root cause, affected users and recommendation. D1 and D2 follow from source inspection. D6 and D7 are also SIMPLNX defects.

| Deviation | Observed difference |
|-----------|---------------------|
| `WriteDREAM3DFilter-D1` | SIMPLNX writes version 8 `DataStructure` files instead of version 7 `DataContainers` files. |
| `WriteDREAM3DFilter-D2` | SIMPLNX imports legacy statistics as groups and arrays; it does not write legacy `StatsDataArray` or `StructArray` objects. |
| `WriteDREAM3DFilter-D6` | SIMPLNX reports a failed `.xdmf` open, write or close, and keeps the existing files when a save fails. DREAM.3D v6.5.171 ignored a failed `.xdmf` open. |
| `WriteDREAM3DFilter-D7` | SIMPLNX writes full-rank XDMF hyperslab selectors for 2- and 6-component arrays. DREAM.3D v6.5.171 wrote two-column selectors. |
