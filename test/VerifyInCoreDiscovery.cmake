cmake_minimum_required(VERSION 3.26)
include("${CMAKE_CURRENT_LIST_DIR}/../cmake/DiscoverTests.cmake")

# Record the discovery passes Catch2 would run. An OOC-only pass on an
# executable with no [OOC] cases produces a "contains no tests!" warning.
function(catch_discover_tests target)
  cmake_parse_arguments(PARSE_ARGV 1 args "" "TEST_LIST" "TEST_SPEC;PROPERTIES")
  set_property(GLOBAL APPEND PROPERTY discovery_calls "${target} ${args_TEST_SPEC}")
endfunction()

simplnx_discover_tests(InCoreTests)
get_property(discovery_calls GLOBAL PROPERTY discovery_calls)
if(NOT discovery_calls STREQUAL "InCoreTests ~[.]")
  message(FATAL_ERROR "Expected one discovery pass for all visible InCoreTests cases (~[.]), got '${discovery_calls}'")
endif()
