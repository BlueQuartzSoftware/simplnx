# Deviations from DREAM.3D v6.5.171: WriteDREAM3DFilter

Part 1 lists file-format, data-representation and error-reporting differences from `DataContainerWriter` in DREAM.3D v6.5.171; D6 and D7 are also SIMPLNX defects. Part 2 lists shared-I/O defects found and fixed during this filter's V&V, and two defects found after it (D5 and D8). Both parts use the stable `WriteDREAM3DFilter-D<N>` sequence.

---

## Part 1 — Differences from DREAM.3D v6.5.171

### WriteDREAM3DFilter-D1

| Field | Value |
|---|---|
| **Deviation ID** | `WriteDREAM3DFilter-D1` |
| **Filter UUID** | `b3a95784-2ced-41ec-8d3d-0242ac130003` |
| **Status** | active |

**Symptom:** A SIMPLNX `.dream3d` file uses a different HDF5 layout from a DREAM.3D v6.5.171 file and cannot serve as a legacy-format replacement.

**Root cause:** Algorithmic choice. SIMPLNX writes file version 8.0 with a `DataStructure` group. DREAM.3D v6.5.171 writes version 7.0 with a `DataContainers` group. The new writer supports nested data objects, optional gzip compression and atomic replacement of the HDF5 destination. The legacy UUID mapping preserves the save-data role and converts the output-path and XDMF parameters; it does not promise the same file layout. Converted SIMPL pipelines disable compression, and the legacy time-series option has no corresponding writer parameter.

**Affected users:** Users who exchange `.dream3d` files with DREAM.3D v6.5.171 or read the HDF5 layout directly.

**Recommendation:** Trust SIMPLNX for the new file format. Use `ReadDREAM3DFilter` to import legacy files into DREAM3D-NX, and update external readers to the version 8 layout.

**Evidence:** `src/simplnx/Utilities/Parsing/DREAM3D/Dream3dIO.hpp` defines versions 7.0 and 8.0. `WriteDREAM3DFilter::FromSIMPLJson()` defines the parameter conversion. SIMPL source `0afaa6854` (the last revision before the DREAM.3D v6.5.171 tag date) defines version 7.0 and `DataContainers` in `Source/SIMPLib/Common/Constants.h`; `Source/SIMPLib/CoreFilters/DataContainerWriter.cpp` writes that layout. The round-trip tests compare constructed values, not bytes from a legacy file.

---

### WriteDREAM3DFilter-D2

| Field | Value |
|---|---|
| **Deviation ID** | `WriteDREAM3DFilter-D2` |
| **Filter UUID** | `b3a95784-2ced-41ec-8d3d-0242ac130003` |
| **Status** | active |

**Symptom:** Imported legacy statistics use groups and arrays in SIMPLNX instead of native `StatsDataArray` and `StructArray` objects.

**Root cause:** Library. SIMPLNX has no `StatsDataArray` or `StructArray` DataObject type. Its legacy reader recognizes the `Statistics` object type, creates a `Statistics` DataGroup and recursively imports supported child groups, datasets and attributes. The writer has HDF5 factories for the resulting groups and arrays. The absence of the legacy C++ types does not mean that statistics must be absent from exported files.

**Affected users:** Users who migrate legacy statistics or use software that expects the legacy statistics object types and schema.

**Recommendation:** Trust SIMPLNX for saving its supported groups and arrays. Adapt consumers to the imported representation instead of expecting legacy object types or a legacy-format export.

**Evidence:** `src/simplnx/Utilities/Parsing/DREAM3D/Dream3dIO.cpp` implements `readLegacyStatsDataArray()` and `readLegacyStatsDataArrayChild()`. `src/simplnx/DataStructure/IO/HDF5/DataIOManager.cpp` registers DataGroup, numeric-array and StringArray factories. SIMPL source `0afaa6854` contains `Source/SIMPLib/DataArrays/StatsDataArray.cpp` and `StructArray.hpp`. The writer test file has no statistics-specific import/export fixture.

---

### WriteDREAM3DFilter-D6

| Field | Value |
|---|---|
| **Deviation ID** | `WriteDREAM3DFilter-D6` |
| **Filter UUID** | `b3a95784-2ced-41ec-8d3d-0242ac130003` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 also ignored a failed `.xdmf` open. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** A save could succeed although part of it failed. When the `.xdmf` file could not be opened, written or closed, the filter reported success and left a missing, truncated or outdated `.xdmf` file. When an HDF5 attribute such as `TupleDims` could not be written, or the `.dream3d` file or one of its datasets could not be closed, the filter also reported success for an incomplete `.dream3d` file. SIMPLNX now reports `-6062`, `-6063` or `-6064` for the `.xdmf` file and the HDF5 error for the `.dream3d` file, for example `-20634` for an attribute. A failed or cancelled save leaves the existing `.dream3d` and `.xdmf` files unchanged.

**Root cause:** Bug, and a difference from DREAM.3D v6.5.171. The XDMF writer returned nothing, and the HDF5 writers did not check the result of attribute writes and closes. The writer now returns each of these errors, and it writes both files beside the destination before it replaces the existing files. DREAM.3D v6.5.171 wrote the `.xdmf` file only when it could open it and reported no error when it could not.

**Affected users:** Users who save to a full disk, a read-only or locked `.xdmf` file, or a network folder that fails during the save, and users whose Attribute Matrix shape does not fit in an HDF5 attribute. Ordinary saves to a writable folder are not affected.

**Recommendation:** Trust SIMPLNX. When the save reports one of these errors, fix the cause that the message names and save again. A `.dream3d` file written by an earlier release that later fails to open, or whose `.xdmf` file does not match it, should be written again.

**Evidence:** Issue #1853 and PRs #2116 and #2125. `upstream/release/v7.0.0` through `upstream/release/v7.4.2` declare `void dream3d::WriteXdmf()` in `Dream3dIO.cpp`, and `AttributeMatrixIO::writeData()` in v7.4.2 ignores the result of `writeVectorAttribute(IOConstants::k_TupleDims, ...)`. In SIMPL `0afaa6854`, `DataContainerWriter::execute()` writes the `.xdmf` header only `if(xdmfFile.open(...))` and continues without an error. `DREAM3D::WriteXdmf reports open, write and close failures` and `DREAM3D::WriteFile keeps the existing files when a save fails or is cancelled` in `test/H5Test.cpp`, `HDF5 writers propagate required metadata close failures` in `test/H5IdHandleTest.cpp` and `SimplnxCore::WriteDREAM3DFilter: failed TupleDims write preserves the destination` check the new errors and the unchanged files. All passed in the in-core build on 2026-12-29.

---

### WriteDREAM3DFilter-D7

| Field | Value |
|---|---|
| **Deviation ID** | `WriteDREAM3DFilter-D7` |
| **Filter UUID** | `b3a95784-2ced-41ec-8d3d-0242ac130003` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 wrote the same selectors. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** The `.xdmf` file splits an array with 2 or 6 components into two attributes, `(Feature 0)` and `(Feature 1)`, with an XDMF hyperslab. For an Image Geometry cell array, the hyperslab selectors had two columns, but the HDF5 dataset has four dimensions (Z, Y, X and components). The selectors did not describe the stored dataset. SIMPLNX now writes one start, stride and count value for each stored HDF5 axis, with the tuple dimensions in HDF5 order. Arrays with 1, 3 or 9 components, and arrays with one tuple dimension, are not affected. The `.dream3d` file is not affected.

**Root cause:** Bug, and a difference from DREAM.3D v6.5.171. The XDMF writer copied the two-column selector of `AttributeMatrix::writeXdmfAttributeDataHelper()` in DREAM.3D v6.5.171. It now builds the selector from the stored tuple and component shape.

**Affected users:** Users who open the `.xdmf` file of an Image Geometry with 2- or 6-component cell arrays in ParaView or another XDMF reader.

**Recommendation:** Trust SIMPLNX. Save the data again to get a valid `.xdmf` file. The data in the `.dream3d` file is correct in every release.

**Evidence:** PR #2125. `upstream/release/v7.0.0` through `upstream/release/v7.4.2` write `<DataItem Dimensions="3 2"` for both halves in `Dream3dIO.cpp`. SIMPL `0afaa6854` writes the same selector in `AttributeMatrix::writeXdmfAttributeDataHelper()`. `DREAM3D::WriteFile matches XDMF hyperslabs to the stored cell dimensions` in `test/H5Test.cpp` checks the dataset shapes `{2, 3, 4, 2}`, `{2, 3, 4, 6}` and `{2, 3, 4, 2, 3}` and each hyperslab's dimensions, selector and source shape. It passed in the in-core build on 2026-12-29. The comparison with a ParaView rendering was not run.

---

## Part 2 — SIMPLNX defects and behavior changes

### WriteDREAM3DFilter-D3

| Field | Value |
|---|---|
| **Deviation ID** | `WriteDREAM3DFilter-D3` |
| **Filter UUID** | `b3a95784-2ced-41ec-8d3d-0242ac130003` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | DREAM3D-NX v7.4.2 |

**Symptom:** XDMF attribute references on node geometries could contain the geometry name where the HDF5 filename was required.

**Root cause:** Bug. `WriteXdmfNodeGeometry1D`, `WriteXdmfNodeGeometry2D` and `WriteXdmfNodeGeometry3D` exchanged two `std::string_view` arguments when they called the lower-dimensional helper. The compiler accepted the swapped arguments. The helpers now preserve the geometry-name and filename order. DREAM.3D v6.5.171 uses a different writer and has no such forwarding chain.

**Affected users:** Users who generate XDMF sidecars for edge, surface or volume node geometries with attributes handled by a lower-dimensional helper.

**Recommendation:** Trust SIMPLNX. Regenerate affected sidecars with DREAM3D-NX v7.4.2 or later.

**Evidence:** PR #1683 (`9bcf794e9`) fixes all three calls in `src/simplnx/Utilities/Parsing/DREAM3D/Dream3dIO.cpp`. Direct source checks of every `upstream/release/v7.0.0` through `upstream/release/v7.4.1` show the exchanged arguments; `upstream/release/v7.4.2` has the corrections. `CheckXdmfFile()` in `src/Plugins/SimplnxCore/test/DREAM3DFileTest.cpp` checks filename prefixes in the pipeline/sidecar combination and file-I/O tests. It does not resolve every referenced HDF5 dataset. SIMPL `0afaa6854`, `Source/SIMPLib/DataContainers/DataContainer.cpp`, passes the container name and HDF5 filename separately to its geometry and attribute writers.

---

### WriteDREAM3DFilter-D4

| Field | Value |
|---|---|
| **Deviation ID** | `WriteDREAM3DFilter-D4` |
| **Filter UUID** | `b3a95784-2ced-41ec-8d3d-0242ac130003` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | DREAM3D-NX v7.4.2 |

**Symptom:** The shared file reader could access an invalid result instead of returning a DataStructure import error.

**Root cause:** Bug. After a successful pipeline import, the shared `ReadFile()` utility imported the DataStructure but checked `pipeline.invalid()` again. A failed DataStructure import then reached `dataStructure.value()`. The reader now tests `dataStructure.invalid()` and returns its errors. DREAM.3D v6.5.171 does not use this combined Result-based reader.

**Affected users:** Callers of the shared `ReadFile` utility, including writer round-trip checks, when pipeline import succeeds but DataStructure import fails.

**Recommendation:** Trust SIMPLNX. Use DREAM3D-NX v7.4.2 or later to receive the DataStructure import error.

**Evidence:** PR #1683 (`9bcf794e9`) changes the tested result in `src/simplnx/Utilities/Parsing/DREAM3D/Dream3dIO.cpp`. Every release source from `upstream/release/v7.0.0` through `upstream/release/v7.4.1` repeats the pipeline check; `upstream/release/v7.4.2` checks the DataStructure result. SIMPL `0afaa6854`, `Source/SIMPLib/CoreFilters/DataContainerReader.cpp`, uses a separate DataContainerArray reader. The writer tests cover successful combined reads but do not inject this DataStructure import failure.

---

### WriteDREAM3DFilter-D5

| Field | Value |
|---|---|
| **Deviation ID** | `WriteDREAM3DFilter-D5` |
| **Filter UUID** | `b3a95784-2ced-41ec-8d3d-0242ac130003` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** The pipeline saved in a `.dream3d` file showed every filter as enabled and lost all filter comments. Replaying that pipeline, for example after **Extract DREAM3D-NX Pipeline To File**, ran filters that the original pipeline skipped.

**Root cause:** Bug. The writer saves a copy of the pipeline that precedes it. `PipelineFilter::deepCopy()` copied only the filter and its arguments, so each copied node had the default disabled flag (`false`) and empty comments. The node copy now keeps both. DREAM.3D v6.5.171 was not affected: its writer serializes the pipeline's own filter objects and writes each filter's `FilterEnabled` value. It has no filter comments.

**Affected users:** Users who disable filters or write filter comments in a pipeline that saves a `.dream3d` file, and then recover or replay the pipeline stored in that file.

**Recommendation:** Trust SIMPLNX. Files written by earlier releases keep the wrong pipeline. Before you replay one, compare it with the original pipeline file and disable the same filters again.

**Evidence:** Issue #1807. `PipelineFilter::deepCopy()` on `upstream/release/v7.0.0` through `upstream/release/v7.4.2` constructs `PipelineFilter(m_Filter->clone(), m_Arguments)`, and `Pipeline::copySegment()` calls it for each node that `getPrecedingPipeline()` returns to the writer. In SIMPL `0afaa6854`, `DataContainerWriter::writePipeline()` passes the pipeline's own filters to `JsonFilterParametersWriter`, which writes `filter->getEnabled()`. PR #1974 (`7b9983ec7`) fixed the copies. `Pipeline persistent state: write extract replay` in `PipelineTest.cpp` writes a file after a disabled reader with a missing input, then extracts and replays its pipeline.

---

### WriteDREAM3DFilter-D8

| Field | Value |
|---|---|
| **Deviation ID** | `WriteDREAM3DFilter-D8` |
| **Filter UUID** | `b3a95784-2ced-41ec-8d3d-0242ac130003` |
| **Status** | active |
| **Affected released versions** | DREAM3D-NX v7.0.0 through v7.4.2. DREAM.3D v6.5.171 was not affected. |
| **Fixed in** | The DREAM3D-NX release after v7.4.2 |

**Symptom:** A `.dream3d` file could hold the wrong data at the second location of a shared object. That location became a link named `<NeighborList>_NumNeighbors` to the counts dataset of a NeighborList, and the object's own name was missing there. The save reported no error.

**Root cause:** Bug. The writer saves each NeighborList's counts from a temporary DataStructure, and it recorded those counts as the written copy of the object with the same id. A real object with that id that was written later became a hard link to the counts. Only importable objects are now recorded as link targets. DREAM.3D v6.5.171 has no objects with more than one parent and writes no hard links.

**Affected users:** Users who save a DataStructure in which an object has more than one parent, or the object with id 1 is written after a NeighborList. Ordinary pipelines write that object first, at the top level, so they are not affected.

**Recommendation:** Trust SIMPLNX. A file written by an earlier release from such a DataStructure should be written again.

**Evidence:** Issue #1831 and PRs #2116 and #2125. In `upstream/release/v7.0.0` through `upstream/release/v7.4.2`, `NeighborListIO::writeData()` writes the counts with `dataArrayIO.writeData(dataStructureWriter, *numNeighborsArray, ...)`, which calls `DataStructureWriter::addWriter()` with the id of the temporary counts array. `HDF5 auxiliary metadata cannot redirect a hard link` in `test/H5IdHandleTest.cpp` gives a counts dataset the id of a written group and checks that the group's second location holds the group. It passed in the in-core build on 2026-12-29.

---
