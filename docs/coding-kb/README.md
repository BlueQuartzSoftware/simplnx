# Coding Knowledge Base

This is the rules document for simplnx and its plugins. Each entry is a rule that code in this repository has broken in
many places: a defect that kept coming back, or a project rule that many changes missed. Each entry gives the
rule, a real example of the broken rule, why the mistake fails, what to look for, and the pattern to use. The audience
is developers and the coding agents that work in this repository. Before you write or review code, read the index below
and the area file for each area you change, and treat each rule as binding.

These rules are not repeated here:

- **Formatting:** `.clang-format`, which the *clang-format pr* check enforces on every pull request. Line endings come
  from `.gitattributes`.
- **Naming:** `.clang-tidy`, which the *clang-tidy pr* check enforces on every pull request.
- **Rules that depend on how the out-of-core stores work inside:** the coding knowledge base of the private SimplnxOoc
  repository.

Add or update an entry as "Where new rules go" in `AGENTS.md` describes. An entry needs a rule that was broken in many
places; a rule broken in one place, or a fix needed in one place only, does not get an entry. A systemic class of
defects that produce wrong data always gets one. Search the knowledge base first and extend an existing entry instead of
adding a second one. Cite pull requests and issues by number, but do not say whether they are open, merged or closed:
that changes, and the entry would go stale. A function, file or test that an entry names from a pull request may not be
in your checkout yet: check that it exists before you use it. Refer to code by file and function or test name, not by
line number. simplnx is public: an entry can name a private repository, but contains no code from one.

## Index

### [Conventions](conventions.md)

Read when you add or change C++ code in simplnx or a plugin. Short rules, not entries.

- [Types and names](conventions.md#types-and-names)
- [File layout](conventions.md#file-layout)
- [Filters](conventions.md#filters)
- [Test data](conventions.md#test-data)
- [When a contract changes](conventions.md#when-a-contract-changes)

### [Public code](public-code.md)

Read when you add or change code, names, comments or documentation that touch out-of-core storage or another private
repository.

- [Keep private implementations out of simplnx](public-code.md#keep-private-implementations-out-of-simplnx)

### [Parameters](parameters.md)

Read when you add or change a parameter in a filter's `parameters()`, or code that reads a parameter's value.

- [Declare the component shape the algorithm reads](parameters.md#declare-the-component-shape-the-algorithm-reads)
- [Support every type and value that a parameter accepts](parameters.md#support-every-type-and-value-that-a-parameter-accepts)
- [Declare numeric value bounds on the parameter](parameters.md#declare-numeric-value-bounds-on-the-parameter)
- [Compare a choice with its named value](parameters.md#compare-a-choice-with-its-named-value)
- [Convert filesystem paths to and from UTF-8](parameters.md#convert-filesystem-paths-to-and-from-utf-8)

### [Preflight](preflight.md)

Read when you change `preflightImpl()`, the actions it creates, or any check on a filter's inputs.

- [Run a filter, not its algorithm](preflight.md#run-a-filter-not-its-algorithm)
- [Put each check at the earliest point that can see its data](preflight.md#put-each-check-at-the-earliest-point-that-can-see-its-data)
- [Check tuple counts in preflight](preflight.md#check-tuple-counts-in-preflight)
- [Validate derived parameter values in preflight](preflight.md#validate-derived-parameter-values-in-preflight)
- [Never throw in preflight](preflight.md#never-throw-in-preflight)
- [Do not allocate or read array data in preflight](preflight.md#do-not-allocate-or-read-array-data-in-preflight)
- [Make the same decisions in preflight and execute](preflight.md#make-the-same-decisions-in-preflight-and-execute)
- [Check every final output path in preflight](preflight.md#check-every-final-output-path-in-preflight)
- [Match every array's tuple shape to its Attribute Matrix](preflight.md#match-every-arrays-tuple-shape-to-its-attribute-matrix)

### [Algorithms and results](algorithms-and-results.md)

Read when you change an algorithm, code that returns a `Result`, writes a file, or runs a long loop.

- [Range-check every index that comes from data](algorithms-and-results.md#range-check-every-index-that-comes-from-data)
- [Give the same result from the in-core and out-of-core algorithms](algorithms-and-results.md#give-the-same-result-from-the-in-core-and-out-of-core-algorithms)
- [Build DataPaths from DataPaths](algorithms-and-results.md#build-datapaths-from-datapaths)
- [Never drop a Result](algorithms-and-results.md#never-drop-a-result)
- [Check the file close and the stream state before you report a successful write](algorithms-and-results.md#check-the-file-close-and-the-stream-state-before-you-report-a-successful-write)
- [Replace files through InstallReplacementFile](algorithms-and-results.md#replace-files-through-installreplacementfile)
- [Write floating-point data as text that reads back to the same value](algorithms-and-results.md#write-floating-point-data-as-text-that-reads-back-to-the-same-value)
- [Write floating-point output through a saturating cast](algorithms-and-results.md#write-floating-point-output-through-a-saturating-cast)
- [Decide NaN and infinity handling by where the value comes from](algorithms-and-results.md#decide-nan-and-infinity-handling-by-where-the-value-comes-from)
- [Copy every field that sets behavior when you clone an object](algorithms-and-results.md#copy-every-field-that-sets-behavior-when-you-clone-an-object)
- [Determine symmetry support from Crystal Structures, not phase numbers](algorithms-and-results.md#determine-symmetry-support-from-crystal-structures-not-phase-numbers)
- [Read histogram bin ranges as stored lower/upper pairs](algorithms-and-results.md#read-histogram-bin-ranges-as-stored-lowerupper-pairs)

### [Progress and cancel](progress-and-cancel.md)

Read when the code reports progress, sends status messages, or runs a loop that can take more than a second.

- [Check for cancel in every long loop](progress-and-cancel.md#check-for-cancel-in-every-long-loop)
- [Send progress through the progress methods, never as formatted text](progress-and-cancel.md#send-progress-through-the-progress-methods-never-as-formatted-text)
- [Share one throttle behind a mutex across worker threads](progress-and-cancel.md#share-one-throttle-behind-a-mutex-across-worker-threads)
- [Report progress at the work unit the algorithm already has](progress-and-cancel.md#report-progress-at-the-work-unit-the-algorithm-already-has)

### [Feature data](feature-data.md)

Read when the code computes, reads or invalidates Feature (per-feature) data.

- [Do not compute anything for feature 0, and give empty features a defined output](feature-data.md#do-not-compute-anything-for-feature-0-and-give-empty-features-a-defined-output)
- [Treat Feature data as stale after a filter changes the cells it was computed from](feature-data.md#treat-feature-data-as-stale-after-a-filter-changes-the-cells-it-was-computed-from)
- [Use the same population in every pass of a statistic](feature-data.md#use-the-same-population-in-every-pass-of-a-statistic)

### [Geometry](geometry.md)

Read when the code creates a geometry, sets its metadata, or computes positions or support data from it.

- [Validate geometry metadata before assigning it](geometry.md#validate-geometry-metadata-before-assigning-it)
- [Take Image Geometry cell centers from the geometry](geometry.md#take-image-geometry-cell-centers-from-the-geometry)
- [Set the length unit of every geometry you create](geometry.md#set-the-length-unit-of-every-geometry-you-create)
- [Apply the hexagonal axis correction to both hexagonal Laue classes](geometry.md#apply-the-hexagonal-axis-correction-to-both-hexagonal-laue-classes)
- [Delete only geometry support data created by the current invocation](geometry.md#delete-only-geometry-support-data-created-by-the-current-invocation)

### [Concurrency and storage](concurrency-and-storage.md)

Read when the code uses threads or mutexes, writes a data store, allocates from a shape, or opens an HDF5 id.

- [Lock one mutex around a filter's static header cache](concurrency-and-storage.md#lock-one-mutex-around-a-filters-static-header-cache)
- [Write out-of-core stores from one thread](concurrency-and-storage.md#write-out-of-core-stores-from-one-thread)
- [Prepare the destination before reserving write buffers](concurrency-and-storage.md#prepare-the-destination-before-reserving-write-buffers)
- [Check shape products before you allocate](concurrency-and-storage.md#check-shape-products-before-you-allocate)
- [Read raw chunks from the open dataset’s file](concurrency-and-storage.md#read-raw-chunks-from-the-open-datasets-file)
- [Own every HDF5 id with an H5IdHandle](concurrency-and-storage.md#own-every-hdf5-id-with-an-h5idhandle)

### [Error codes and messages](error-codes-and-messages.md)

Read when you add or change an error or warning code, or text that the user sees.

- [Give every condition its own error code](error-codes-and-messages.md#give-every-condition-its-own-error-code)
- [Name the right values in each message, and test the mask first](error-codes-and-messages.md#name-the-right-values-in-each-message-and-test-the-mask-first)
- [Write each message so the user can act on it](error-codes-and-messages.md#write-each-message-so-the-user-can-act-on-it)

### [Legacy pipeline compatibility](legacy-pipeline-compatibility.md)

Read when you change a `FromSIMPLJson()` conversion, move a filter, or retire a plugin.

- [Convert an optional legacy SIMPL key only when it is present](legacy-pipeline-compatibility.md#convert-an-optional-legacy-simpl-key-only-when-it-is-present)
- [Keep the legacy conversions when a filter moves or a plugin is retired](legacy-pipeline-compatibility.md#keep-the-legacy-conversions-when-a-filter-moves-or-a-plugin-is-retired)

### [Testing](testing.md)

Read when you add or change a test.

- [Take expected values from an independent oracle](testing.md#take-expected-values-from-an-independent-oracle)
- [Check numeric array structure and nonfinite values before accepting an exemplar match](testing.md#check-numeric-array-structure-and-nonfinite-values-before-accepting-an-exemplar-match)
- [Compare associated neighbor values in their stored slots](testing.md#compare-associated-neighbor-values-in-their-stored-slots)
- [Test every axis and plane](testing.md#test-every-axis-and-plane)
- [Assert a valid Result with SIMPLNX_RESULT_REQUIRE_VALID](testing.md#assert-a-valid-result-with-simplnx_result_require_valid)
- [Test core code in the core test target with the simplnx tag](testing.md#test-core-code-in-the-core-test-target-with-the-simplnx-tag)
- [Name a filter test after its plugin](testing.md#name-a-filter-test-after-its-plugin)
- [Call UnitTest::LoadPlugins() only when the test looks up filters by UUID](testing.md#call-unittestloadplugins-only-when-the-test-looks-up-filters-by-uuid)
- [Give Catch2 a bool when you compare file times](testing.md#give-catch2-a-bool-when-you-compare-file-times)
- [Never put a semicolon in a Catch2 test case name](testing.md#never-put-a-semicolon-in-a-catch2-test-case-name)
- [Define shared test helpers in a source file, not inline in a header](testing.md#define-shared-test-helpers-in-a-source-file-not-inline-in-a-header)
- [Do not tag a test with an issue number](testing.md#do-not-tag-a-test-with-an-issue-number)

## Entry template


Copy this block for a new entry, put it in the area file it belongs to, and add it to the index in this README.

```markdown
## <The rule, stated as an instruction>

**Rule:** what to do and what not to do.

**Example of the broken rule:** what broke, where (file and function, filter or test), and the pull requests or
issues. Name the places: an entry needs a rule that was broken in many places.

**Why:** the mechanism that makes the mistake fail.

**What to look for:**

- the code shape, call or message that gives it away.

**Pattern to use:** a short code example, or the file and function that already does it right.
```
