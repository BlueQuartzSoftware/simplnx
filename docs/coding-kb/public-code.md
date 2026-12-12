# Public code

Part of the [coding knowledge base](README.md). Read when you add or change code, names, comments or documentation that
touch out-of-core storage or another private repository.

## Keep private implementations out of simplnx

**Rule:** simplnx is public. Proprietary code stays in the private repository that owns it (for example SimplnxOoc or
DREAM3D-NX). simplnx holds only public interfaces and integration points, and their names, comments and documentation
do not describe a private implementation. Core code (`src/simplnx/`) describes shared utilities in generic terms; it
selects a storage backend through `DataStorageMode` and a registered format name, never by naming the backend.

No file in this repository, in core, plugins, tests, benchmarks or build scripts, includes a header of a private
repository or names its types, functions or files. This holds also for code that only a private build compiles, for
example behind a macro that only the private build defines. When a program here needs the private storage, the
private repository adds its own source file to that program's target, and the code here uses only simplnx
interfaces. Naming a private repository, or linking to it, is fine; describing how it works inside or how its build
connects to simplnx is not.

**Example of the broken rule:** the two NXImageProcessing benchmark programs (`benchmark/main.cpp` and
`benchmark/WriteImageBenchmark.cpp`) included private out-of-core headers and called private functions behind macros
that only the private build defined, and comments in `benchmark/CMakeLists.txt` explained how the private build
connects to simplnx. The code now uses `DataIOCollection::shutdownManagers()` and `IDataStore::getChunkShape()`, and
the private repository adds the store registration to both targets. This is a standing policy rule: a single violation
publishes code that cannot be withdrawn.

**Why:** everything in this repository, including its history, comments and pull-request descriptions, is public.
Code that only a private build compiles also never runs in simplnx CI, and a change in the private repository breaks
it in a public file.

**What to look for:**

- A comment, name or document in simplnx that explains how a private store, cache or plugin works.
- Code copied from a private repository, or a header of a private repository included from simplnx.
- An `#ifdef` around code that only a private build turns on.

**Pattern to use:** a public interface in simplnx (for example the data-store and IO-manager interfaces and
`docs/AlgorithmDispatch.md`) and the implementation in the private repository.
