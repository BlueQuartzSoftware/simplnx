# Public code

Part of the [coding knowledge base](README.md). Read when you add or change code, names, comments or documentation that
touch out-of-core storage or another private repository.

## Keep private implementations out of simplnx

**Rule:** simplnx is public. Proprietary code stays in the private repository that owns it (for example SimplnxOoc or
DREAM3D-NX). simplnx holds only public interfaces and integration points, and their names, comments and documentation
do not describe a private implementation. Core code (`src/simplnx/`) describes shared utilities in generic terms; it
selects a storage backend through `DataStorageMode` and a registered format name, never by naming the backend.

**Example of the broken rule:** none is recorded. This is a standing policy rule: a single violation publishes code
that cannot be withdrawn.

**Why:** everything in this repository, including its history, comments and pull-request descriptions, is public.

**What to look for:**

- A comment, name or document in simplnx that explains how a private store, cache or plugin works.
- Code copied from a private repository, or a header of a private repository included from simplnx.

**Pattern to use:** a public interface in simplnx (for example the data-store and IO-manager interfaces and
`docs/AlgorithmDispatch.md`) and the implementation in the private repository.
