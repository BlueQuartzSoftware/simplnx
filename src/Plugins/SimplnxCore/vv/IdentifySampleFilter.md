# V&V Report: IdentifySampleFilter

|        |              |
|--------|--------------|
| Plugin | SimplnxCore |
| SIMPLNX UUID | `94d47495-5a89-4c7f-a0ee-5ff20e6bd273` |
| SIMPLNX Human Name | Isolate Largest Feature (Identify Sample) |
| DREAM.3D v6.5.171 equivalent | `IdentifySample` (Processing plugin, UUID `0e8c0818-a3fb-57d4-a5c8-7cb8ae54a40a`) |
| Verified commit | *<filled at SBIR deliverable assembly>* |
| Status | READY FOR REVIEW |
| Sign-off | Nathan Young, 2026-06-17; second engineer: pending |

## At a glance

| Aspect | Current state |
|--------|---------------|
| Algorithm Relationship | Rewrite of `IdentifySample` in DREAM.3D v6.5.171. BFS retains the two-pass search; CCL uses component labels and replay, and SIMPLNX adds slice processing. |
| Oracle (confirmed) | Class 1 masks in the three non-square cases in `test/IdentifySampleTest.cpp` check largest-component selection. All pass in CI. |
| Code paths enumerated | 43 of 58 exercised. Gaps include one-dimensional images, ties, cancellation, and some storage failures. |
| Tests today | 37 simplnx correctness test definitions produce 38 cases, including the bool and uint8 template instances. Nine companion cases check HDF5 storage, batching and codec observations. |
| Exemplar archive | `identify_sample_v2.tar.gz` supplies inputs and SIMPLNX-generated regression outputs. Inline analytical masks provide the independent oracle. |
| Legacy comparison | Not run — comparison artifacts are not available. |
| Bug flags | None. |
| V&V phase | Source review, analytical fixtures, and archive regression are complete. Second-engineer oracle review and a current legacy comparison remain open. |

## Summary

`IdentifySampleFilter` keeps the largest face-connected mask component and can fill enclosed holes, either for the whole image or for each selected slice. Class 1 masks check connectivity, and twelve archive sections check regression behavior. The fixed defects are listed below; BFS and CCL ignore flat axes when they check whether a hole reaches the image boundary.

## Algorithm Relationship

*Classification:* Rewrite

*Evidence:* `SimplnxCoreLegacyUUIDMapping.hpp` maps the legacy filter to this filter; BFS retains the two-pass search, while `IdentifySampleCCL.cpp` replaces it with label equivalences and replay.

## Oracle

*Class:* 1 (Analytical).

*Applied:* A hand-built 3×4 mask has components of four and two cells; only indices 0, 1, 3, and 4 must remain true.

*Encoded:* `src/Plugins/SimplnxCore/test/IdentifySampleTest.cpp::SimplnxCore::IdentifySampleFilter: 2D Empty Z Non-Square {3,4,1}` and the Empty Y and Empty X companion cases encode three rotated fixtures. All pass in CI.

*Second-engineer review:* Pending.

## Bugs found and fixed

All defects in this table are corrected in the current source. DREAM3D-NX v7.4.2 contains the BFS fix for `IdentifySample-D1` and the fixes for `IdentifySampleFilter-D2` and `IdentifySampleFilter-D3`. DREAM3D-NX v7.4.1 contains the fixes for `IdentifySampleFilter-D4` and `IdentifySampleFilter-D5`.

| Deviation | Defect | Affected released versions | Resolution |
|-----------|--------|----------------------------|------------|
| `IdentifySample-D1` | Whole-image hole filling treated a flat axis as a boundary at every cell. | DREAM3D-NX v7.0.0 through v7.4.1. DREAM.3D v6.5.171 was affected. | BFS ignores flat axes when it checks enclosure. The separate CCL issue is `IdentifySampleFilter-D6`. |
| `IdentifySampleFilter-D2` | The dimensional BFS filled a lone false voxel because its neighbor loop was empty. | None. DREAM3D-NX v7.0.0 through v7.4.2 were not affected. DREAM.3D v6.5.171 was not affected. | A single voxel starts with its boundary flag set and stays false. |
| `IdentifySampleFilter-D3` | Slice processing kept the first of two equally large components, unlike whole-image BFS. | DREAM3D-NX v7.0.2 through v7.4.1. DREAM.3D v6.5.171 was not affected. | The slice BFS uses `>=` and keeps the later component on a tie. |
| `IdentifySampleFilter-D4` | Slice hole filling used a local plane index as a global index for XZ and YZ planes. | DREAM3D-NX v7.0.2 through v7.4.0. DREAM.3D v6.5.171 was not affected. | Plane coordinates and strides place each filled voxel in the selected slice. |
| `IdentifySampleFilter-D5` | Slice hole filling reused visited flags from component selection and skipped removed internal islands. | DREAM3D-NX v7.0.2 through v7.4.0. DREAM.3D v6.5.171 was not affected. | Slice BFS clears its visited flags before hole filling. CCL labels the false components in a separate pass. |
| `IdentifySampleFilter-D6` | Whole-image CCL treated a flat axis as a boundary at every cell and left enclosed holes unfilled. | None. DREAM3D-NX v7.0.0 through v7.4.2 do not contain CCL. DREAM.3D v6.5.171 has the same boundary-rule defect. | CCL ignores flat axes when it marks boundary roots. The unit-dimensions test checks all three flat orientations. |

## Code path coverage

43 of 58 paths exercised.

Source: `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/Algorithms/IdentifySample.cpp` (27 lines); `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/Algorithms/IdentifySampleBFS.cpp` (292 lines); `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/Algorithms/IdentifySampleCCL.cpp` (1619 lines); `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/Algorithms/IdentifySampleCommon.hpp` (521 lines); `src/Plugins/SimplnxCore/src/SimplnxCore/Filters/IdentifySampleFilter.cpp` (146 lines).

`Archive` below means `SimplnxCore::IdentifySampleFilter`. Other names omit the `SimplnxCore::IdentifySampleFilter: ` prefix. The in-core build selects both BFS and CCL on resident masks. The out-of-core build also runs CCL with HDF5 masks. Companion tests named below are in the SimplnxOoc repository.

| # | Phase | Path | Test case |
|---|-------|------|-----------|
| 1 | BFS dispatch | Whole image, uint8 mask, all dimensions greater than one. | Archive — `whole_*`. |
| 2 | BFS dispatch | Boolean mask. | All three `2D Empty * Non-Square` cases. |
| 3 | BFS dispatch | Flat Z dimension. | `2D Empty Z Non-Square {3,4,1}`. |
| 4 | BFS dispatch | Flat Y dimension. | `2D Empty Y Non-Square {3,1,4}`. |
| 5 | BFS dispatch | Flat X dimension. | `2D Empty X Non-Square {1,3,4}`. |
| 6 | BFS dispatch | X-only line. | *Not directly tested. No one-dimensional fixture exists.* |
| 7 | BFS dispatch | Y-only line. | *Not directly tested. No one-dimensional fixture exists.* |
| 8 | BFS dispatch | Z-only line. | *Not directly tested. No one-dimensional fixture exists.* |
| 9 | BFS dispatch | Single voxel, including its hole-fill boundary guard. | `unit dimensions hole filling` — the false 1×1×1 voxel stays false with filling off and on. |
| 10 | BFS selection | Expand through valid true neighbors; skip invalid, false, and visited neighbors. | Archive; all three non-square cases. |
| 11 | BFS selection | Keep the largest component and clear smaller components. | Archive; all three non-square cases. |
| 12 | BFS filling | `FillHoles=false`. | Archive — `whole_*_nofill`; all three non-square cases. |
| 13 | BFS filling | Fill an enclosed 3D false component after resetting visited flags. | Archive — `whole_*_fill`, including the internal island. |
| 14 | BFS filling | Leave a boundary-connected false component unchanged. | Archive — `whole_*_fill`. |
| 15 | BFS filling | Fill an enclosed hole in a flat image. | `unit dimensions hole filling` — all three flat orientations, bool and uint8 masks. |
| 16 | BFS selection | Equal-size whole-image components select the later component. | *Not directly tested. No fixture isolates an equal-size largest-component tie.* |
| 17 | Slice BFS | XY plane, filling disabled and enabled; contiguous plane transfers. | Archive — `sliced_xy_nofill`, `sliced_xy_fill`. |
| 18 | Slice BFS | XZ plane, filling disabled and enabled; contiguous row transfers. | Archive — `sliced_xz_nofill`, `sliced_xz_fill`. |
| 19 | Slice BFS | uint8 YZ plane, filling disabled and enabled; column batch transfers. | Archive — `sliced_yz_nofill`, `sliced_yz_fill`. |
| 20 | Slice BFS | Boolean YZ plane uses scalar transfers. | `orthogonal literal masks` checks every cell with filling off and on. |
| 21 | Slice BFS | A full 64-column YZ batch followed by another batch. | *Not directly tested. The YZ tail fixtures have at most 19 columns.* |
| 22 | Slice BFS | Reset visited flags and fill a removed internal island. | Archive — `sliced_*_fill`. |
| 23 | Slice BFS | Equal-size components select the later component. | *Not directly tested. No fixture isolates an equal-size largest-component tie.* |
| 24 | CCL dispatch | Whole-image labeling on resident bool and uint8 masks. | Archive — `whole_*`; all three non-square cases. |
| 25 | Slice CCL | XY planes with filling disabled and enabled. | Archive — `sliced_xy_nofill`, `sliced_xy_fill`. |
| 26 | Slice CCL | XZ planes with filling disabled and enabled. | Archive — `sliced_xz_nofill`, `sliced_xz_fill`. |
| 27 | Slice CCL | YZ planes with filling disabled and enabled. | Archive — `sliced_yz_nofill`, `sliced_yz_fill`. |
| 28 | CCL selection | Whole image has no true component; return without replay. | `unit dimensions hole filling` — the all-false 1×1×1 image stays false. |
| 29 | Slice CCL | An empty plane returns without component removal. | Archive — slices outside all documented features. |
| 30 | CCL selection | Create labels, merge connected labels, and replay to remove smaller roots. | Archive; all three non-square cases. |
| 31 | CCL filling | Label false components, mark boundary roots, and fill enclosed roots. | Archive — `whole_*_fill` and `sliced_*_fill`. |
| 32 | CCL filling | Ignore flat axes when marking boundary roots; fill enclosed holes and preserve boundary-connected false cells. | `unit dimensions hole filling` — all three flat orientations, bool and uint8 masks, filling off and on. |
| 33 | CCL storage | HDF5 mask and equivalences cross a 4,096-record page boundary. | `genuine HDF5 equivalence-page and slice oracle` runs through `SimplnxCoreOocStoreContracts`. |
| 34 | CCL storage | A failed temporary-store request falls back to resident records. | *Not directly tested. No fixture isolates provider failure and fallback.* |
| 35 | CCL storage | Provider failure without fallback, or null store (`-45460`). | *Not directly tested. No fixture injects these provider responses.* |
| 36 | CCL storage | Maximum label count overflows the sentinel slot (`-45461`). | *Not directly tested. Requires an image count of UINT64_MAX.* |
| 37 | CCL storage | Boundary-root cache allocation fails (`-45462`). | *Not directly tested. No fixture injects allocation failure.* |
| 38 | Storage | Mask transfers fail during BFS or whole-image CCL. | *Not directly tested. The injected transfer failures exercise slice CCL.* |
| 39 | CCL storage | Scratch creation or flush fails. | *Not directly tested. The injected scratch failure is a record read.* |
| 40 | Cancellation | Cancel during BFS or whole-image CCL. | *Not directly tested. Injected cancellations exercise slice CCL or stop before dispatch.* |
| 41 | CCL selection | Equal-size roots select the larger root label. | *Not directly tested. No fixture isolates a tie between largest roots.* |
| 42 | CCL dispatch | One-dimensional or single-voxel whole image. | *Not directly tested. No line fixture exists. `unit dimensions hole filling` checks only the false single voxel.* |
| 43 | Slice CCL | Boolean masks in XY, XZ or YZ planes. | `orthogonal literal masks` and SimplnxOoc `HDF5 orthogonal literal masks`. |
| 44 | Slice BFS | Boolean masks in XY or XZ planes. | `orthogonal literal masks`. |
| 45 | Preflight | Reject a mask whose tuple count differs from the selected geometry cell count (`-45463`). | `Geometry cell tuple count` — rejects 0, 11, and 13 tuples for 12 cells; accepts 12 tuples in another Attribute Matrix. |
| 46 | CCL dispatch | Whole image on an HDF5 mask with external scratch | SimplnxOoc `HDF5 mask dispatch and parity` compares every bool with BFS. |
| 47 | Slice CCL | Process HDF5 XY and XZ planes with external scratch | SimplnxOoc `HDF5 orthogonal literal masks` checks each mask with filling off and on. |
| 48 | Slice CCL | Publish the first HDF5 YZ plane before requesting extra working memory | SimplnxOoc `imported read-only YZ mask publishes before grouped planes`. |
| 49 | Slice CCL | Process grouped HDF5 YZ planes and the final partial group | SimplnxOoc `HDF5 YZ real reservation widths` and `HDF5 YZ literal tail masks`. |
| 50 | Slice CCL | Use a single resident YZ plane when the working-memory grant cannot fund another | `YZ without working headroom`. |
| 51 | Slice CCL | Group resident YZ planes up to the granted width | `YZ real reservation widths` checks widths 1, 2, 3 and 8. |
| 52 | Slice CCL | Reject overflowing slice dimensions before allocating or copying | `IdentifySample checked slice dimensions fail before owners and transfers`. |
| 53 | Slice CCL | Handle a zero dimension as empty work | `IdentifySample safe zero dimensions retain valid empty work`. |
| 54 | Slice CCL | An extra plane allocation fails after a grant | `IdentifySample extra allocation failure releases owners before reservations`. |
| 55 | Slice CCL | A scratch read, callback or transfer fails during classification or publication | `IdentifySample batch retains both terminal failures in primary order` and `IdentifySample orthogonal transfer failures preserve exact completed values`. |
| 56 | Slice CCL | Diagnostic assembly fails while combining errors | `IdentifySample batch preserves primary when diagnostic assembly fails`. |
| 57 | Slice CCL | Cancel during a batch or an orthogonal plane transfer | `IdentifySample batch cancellation publishes only completed planes` and `IdentifySample orthogonal cancellation preserves per-plane publication`. |
| 58 | Dispatch | Cancel before algorithm dispatch | `IdentifySample filter pre-cancellation stops before algorithm dispatch`. |

## Test inventory

On 2026-12-07 the ordinary cases and the batch correctness, observation and failure suites passed in both builds. The hidden page-boundary case passed through `SimplnxCoreOocStoreContracts` in the out-of-core build, which also ran the SimplnxOoc cases below.

| Test case | Status | Notes |
|-----------|--------|-------|
| `SimplnxCore::IdentifySampleFilter` | kept | Compares every uint8 mask value with `Mask Exemplar` in 12 archive sections: whole/sliced × XY/XZ/YZ × fill/nofill. Checks tuple dimensions. |
| `SimplnxCore::IdentifySampleFilter: genuine HDF5 equivalence-page and slice oracle` | kept | Added by #1750. Hidden. Builds a 129×129×3 mask and checks every value with filling off/on, removal of disconnected components, and the CCL dispatch counter. |
| `SimplnxCore::IdentifySampleFilter: SIMPL Backwards Compatibility` | kept | The shared loader checks identity and empty comments for the generated 6_4 and 6_5 fixtures. The case checks Fill Holes, geometry and mask paths. |
| `SimplnxCore::IdentifySampleFilter: 2D Empty Z Non-Square {3,4,1}` | kept | Checks all 12 bool values against the four-cell analytical component in the XY plane. |
| `SimplnxCore::IdentifySampleFilter: 2D Empty Y Non-Square {3,1,4}` | kept | Checks the same analytical component in the XZ plane. |
| `SimplnxCore::IdentifySampleFilter: 2D Empty X Non-Square {1,3,4}` | kept | Checks the same analytical component in the YZ plane. |
| `SimplnxCore::IdentifySampleFilter: unit dimensions hole filling` | new-for-V&V | Template cases for bool and uint8 check every value on 5×5×1, 5×1×5, 1×5×5, and 1×1×1 images with filling off and on. Enclosed centers fill only when enabled; a false corner and the lone false voxel stay false. |
| `SimplnxCore::IdentifySampleFilter: Geometry cell tuple count` | kept | Added by #1840. Preflight rejects masks with 0, 11, or 13 tuples for a 12-cell geometry with error `-45463`. Checks the array path and tuple/cell counts in the message; accepts 12 tuples in another Attribute Matrix. |
| `SimplnxCore::IdentifySampleFilter: orthogonal literal masks` | kept | Added by #1940. Checks every bool and uint8 cell on XY, XZ and YZ planes with filling off and on. |
| `SimplnxCore::IdentifySampleFilter: YZ literal tail masks` | kept | Added by #1940. Checks the literal mask at 1, 7, 8, 9, 16, 17 and 19 planes. |
| `SimplnxCore::IdentifySampleFilter: YZ without working headroom` | kept | Added by #1940. Exhausts working memory and checks mask values and transfers without extra planes. |
| `SimplnxCore::IdentifySampleFilter: YZ real reservation widths` | kept | Added by #1940. Checks literal masks and transfer schedules for widths 1, 2, 3 and 8, with 0 or 17 extra bytes. |
| `IdentifySample observation preserves results through success and copy failures` | kept | Added by #1940. Checks success and read/write faults on observed bool and uint8 stores. |
| `IdentifySample observation ignores null and unrelated identities` | kept | Added by #1940. Checks that null and unrelated identities do not receive matching observations. |
| `IdentifySample observation restores nested observers and isolates threads` | kept | Added by #1940. Checks restoration after nesting and isolation across threads. |
| `IdentifySample benchmark decimal fields reject malformed values` | kept | Added by #1940. Rejects malformed decimal benchmark inputs. |
| `IdentifySample positive headroom batches YZ transfers` | kept | Added by #1940. Checks grouped YZ transfer counts with available memory for both mask types and fill settings. |
| `IdentifySample batch retains both terminal failures in primary order` | kept | Added by #1940. Checks the primary error precedes the publication error and preserves warnings. |
| `IdentifySample batch captures a progress callback failure before publication` | kept | Added by #1940. Injects a throwing progress callback before publication and checks the reported failure. |
| `IdentifySample batch preserves lone plane failures and skips an empty prefix` | kept | Added by #1940. Checks error propagation and skips publication when no plane completed. |
| `IdentifySample batch preserves lone gather and commit exceptions` | kept | Added by #1940. Checks gather and commit exceptions without a second failure. |
| `IdentifySample batch preserves primary when diagnostic assembly fails` | kept | Added by #1940. Forces diagnostic aggregation to fail and checks the original failure survives. |
| `IdentifySample batch cancellation publishes only completed planes` | kept | Added by #1940. Injects cancellation at transfer and classification points and checks the completed prefix. |
| `IdentifySample batch failures take precedence over cancellation` | kept | Added by #1940. Combines cancellation with transfer or classification failures and checks the failure remains visible. |
| `IdentifySample lone progress failure still publishes the completed prefix` | kept | Added by #1940. Checks that a callback failure still publishes earlier completed planes. |
| `IdentifySample cancellation cannot hide a lone publication failure` | kept | Added by #1940. Checks that publication errors survive concurrent cancellation. |
| `IdentifySample extra allocation failure releases owners before reservations` | kept | Added by #1940. Checks allocation failure releases plane storage before the memory reservation. |
| `IdentifySample allocation and diagnostic controls restore nested and thread state` | kept | Added by #1940. Checks nested and thread-local allocation and diagnostic controls. |
| `IdentifySample checked slice dimensions fail before owners and transfers` | kept | Added by #1940. Checks oversized dimensions return the expected error before allocation or transfer. |
| `IdentifySample safe zero dimensions retain valid empty work` | kept | Added by #1940. Sets each dimension to zero and checks empty work succeeds. |
| `IdentifySample diagnostic control ignores another mask identity` | kept | Added by #1940. Confirms the diagnostic hook ignores a different mask. |
| `IdentifySample filter and pipeline retain failure Results without Output callbacks` | kept | Added by #1940. Checks error and warning propagation through the filter and pipeline with no output callback. |
| `IdentifySample zero extra grant does not call its allocation control` | kept | Added by #1940. Checks a zero grant bypasses extra-plane allocation. |
| `IdentifySample orthogonal CCL owns only its used plane carrier` | kept | Added by #1940. Checks only the plane storage needed by the selected orientation is allocated. |
| `IdentifySample filter pre-cancellation stops before algorithm dispatch` | kept | Added by #1940. Checks pre-cancellation returns error -1 before either algorithm runs. |
| `IdentifySample orthogonal transfer failures preserve exact completed values` | kept | Added by #1940. Injects XY and XZ read and write failures and checks the published mask prefix. |
| `IdentifySample orthogonal cancellation preserves per-plane publication` | kept | Added by #1940. Cancels on XY and XZ reads, progress and writes and checks which planes were published. |

The following cases run in the SimplnxOoc repository.

| Test case | Status | Notes |
|-----------|--------|-------|
| `SimplnxCore::IdentifySampleFilter: HDF5 mask dispatch and parity` | kept | Compares the HDF5 CCL bool mask with resident BFS. |
| `SimplnxCore::IdentifySampleFilter: HDF5 orthogonal literal masks` | kept | Checks all three planes, mask types and fill settings against literal masks. |
| `SimplnxCore::IdentifySampleFilter: HDF5 YZ literal tail masks` | kept | Checks YZ results through full and partial plane groups. |
| `SimplnxCore::IdentifySampleFilter: HDF5 YZ real reservation widths` | kept | Checks HDF5 values and the batch schedule under different grants. |
| `SimplnxCore::IdentifySampleFilter: imported read-only YZ mask publishes before grouped planes` | kept | Checks writable promotion and publication before grouped YZ transfers. |
| `IdentifySample codec observation proves factory raw and typed writes` | kept | Checks raw and typed write observations on factory-created stores. |
| `IdentifySample codec observation proves skipped reads and decode failures` | kept | Checks skipped reads and decode errors. |
| `IdentifySample codec observation filters identity and restores nested hooks` | kept | Checks store identity filtering and nested hook restoration. |
| `IdentifySample typed-write observation preserves native and throwing failures` | kept | Checks typed writes preserve error results and exceptions. |

## Exemplar archive

- **Archive:** `identify_sample_v2.tar.gz`
- **SHA512:** `a7ffac3eaad479c07215c1dd16274c45a52466708a9d27b5f85a29b0eba3b6705b627e1052a7a27e9bfe89cd6e7df673beb7a1e98b262b6c52ea383b4848ac31`
- **Provenance:** `src/Plugins/SimplnxCore/vv/provenance/IdentifySampleFilter.md`

## Deviations from DREAM.3D v6.5.171

See `vv/deviations/IdentifySampleFilter.md` for the root cause, affected users, and recommendation. Part 1 contains the following source-confirmed difference.

| Deviation | Observed difference |
|-----------|---------------------|
| `IdentifySample-D1` | Whole-image BFS fills enclosed holes on 2D images; DREAM.3D v6.5.171 treats every cell on a flat axis as a boundary cell. |
