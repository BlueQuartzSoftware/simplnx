# Conventions

Part of the [coding knowledge base](README.md). Read when you add or change C++ code in simplnx or a plugin.

These are the project's conventions for new and changed code. They are short rules without the entry format of the
other area files; `.clang-format` and `.clang-tidy` enforce formatting and naming.

## Types and names

- Use the simplnx aliases, not raw types: `usize`, `int8` to `int64`, `uint8` to `uint64`, `float32`, `float64`,
  the `DataArray` aliases and `MeshIndexType`. Pass a pointer and a count as `nonstd::span`.
- Use `TupleShapeType` for tuple metadata and `TupleCountType` for a count that can depend on execution.
  Use `ShapeType` for component dimensions and concrete storage or resize arguments. A present count of zero is known.
- In a `.cpp` file, write `namespace fs = std::filesystem;` after the `using` declarations and before the anonymous
  namespace, then use `fs::`. Public header signatures keep `std::filesystem::path`.
- Cast with `static_cast`, never a C-style cast.
- Do not write `inline` on a `static constexpr` data member; it is already inline. A namespace-scope `inline constexpr`
  variable still needs it.

## File layout

- A header starts with `#pragma once` and includes the plugin's export header early. Everything is inside
  `namespace nx::core`. A class declares a `noexcept` destructor and all four copy and move operations.
- A `.cpp` file includes, in this order, separated by blank lines: its own header; headers from the same plugin;
  `simplnx/...` headers; third-party and standard headers in angle brackets.
- An algorithm `.cpp` file has its includes, then `using namespace nx::core;`, then an anonymous namespace for its
  helpers, then the class methods.

## Filters

- A filter's `parameters()` declares every parameter itself. Do not move shared parameter blocks into a helper: the list
  is the filter's user interface and pipeline contract, and it must read in one place. Shared preflight or execute
  logic may move into a helper.
- For a filter ported from ITK, behavior that matches ITK is not a defect, even where ITK is wrong. Report it at most as
  a known limitation, and check that the help text does not claim more. A pull request may deviate from ITK to fix a
  real ITK bug when its description says so.

## Test data

- A published test-data archive does not change. Changed data goes in a new `_vN` archive next to the old one, with
  the new name and SHA-512 in CMake. Do not republish an archive for a text-only correction.
- Do not set `DATA_ARCHIVE_WEB_SITE` in a CMake configuration or preset. The default in `CMakeLists.txt` is the
  download location.

## When a contract changes

When a change alters what a method, filter or file format promises, update in the same change: the method's Doxygen,
the filter's documentation page, its V&V report when one exists, the tests, and the pull request description.
