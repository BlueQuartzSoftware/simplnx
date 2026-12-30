
file(TO_CMAKE_PATH "${PROJECT_SOURCE_DIR}" SIMPLNX_SOURCE_DIR_NORM)
file(TO_CMAKE_PATH "${PROJECT_BINARY_DIR}" SIMPLNX_BINARY_DIR_NORM)



set(SIMPLNX_TEST_DIRS_HEADER ${SIMPLNX_GENERATED_HEADER_DIR}/unit_test/simplnx_test_dirs.hpp)
message(STATUS "SIMPLNX_BUILD_DIR: ${SIMPLNX_BUILD_DIR}")

set(SIMPLNX_BUILD_DIR "${SIMPLNX_BINARY_DIR_NORM}")

configure_file(${simplnx_SOURCE_DIR}/test/simplnx_test_dirs.hpp.in ${SIMPLNX_TEST_DIRS_HEADER} @ONLY)
file(MAKE_DIRECTORY "${SIMPLNX_BINARY_DIR_NORM}/simplnx/conversion_test_output")

find_package(Catch2 CONFIG REQUIRED)

include(Catch)

add_executable(conversion_test
  ${SIMPLNX_TEST_DIRS_HEADER}
  conversion_test_main.cpp
  ../ProfileIsolationContract.cpp
  SIMPLMapInventoryTest.cpp
)
simplnx_enable_utf8_code_page(conversion_test)

target_link_libraries(conversion_test
  PRIVATE
    simplnx::simplnx
    Catch2::Catch2
    simplnx::UnitTestCommon
)

simplnx_enable_warnings(TARGET conversion_test)



#------------------------------------------------------------------------------
# Require that the test plugins are built before tests because some tests
# require loading from those plugins but don't want to link to them.
get_property(SIMPLNX_PLUGIN_COUNT GLOBAL PROPERTY SIMPLNX_PLUGIN_COUNT)

set_target_properties(conversion_test
  PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY $<TARGET_FILE_DIR:simplnx>
)

target_compile_definitions(conversion_test
  PRIVATE
    SIMPLNX_BUILD_DIR="$<TARGET_FILE_DIR:conversion_test>"
    SIMPLNX_PLUGIN_COUNT=${SIMPLNX_PLUGIN_COUNT}
)

target_compile_options(conversion_test
  PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/MP>
)

target_include_directories(conversion_test PRIVATE ${SIMPLNX_GENERATED_DIR})

catch_discover_tests(conversion_test)


add_test(NAME "conversion_test_profile_isolation"
  COMMAND ${CMAKE_COMMAND}
    "-DPROFILE_TEST_EXECUTABLE=$<TARGET_FILE:conversion_test>"
    "-DPROFILE_TEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/ProfileIsolation"
    -DPROFILE_RUNNER_ONLY=TRUE
    -P "${simplnx_SOURCE_DIR}/test/VerifyTestProfileLifecycle.cmake")
set_tests_properties("conversion_test_profile_isolation" PROPERTIES RUN_SERIAL TRUE TIMEOUT 60)
