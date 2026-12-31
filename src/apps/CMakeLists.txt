project(apps
  VERSION 0.1.0
  DESCRIPTION "simplnx command line applications"
  LANGUAGES CXX
)

# -----------------------------------------------------------------------
# Define install destination directories
# -----------------------------------------------------------------------
set(DEST_DIR ".") # Windows we dump everything into the top level dir

if((UNIX AND NOT APPLE) OR SIMPLNX_CONDA_BUILD) # Linux we obey standard unix layout
  set(DEST_DIR "bin") # Apple we have a custom script somewhere
endif()

# -----------------------------------------------------------------------
# Applies the properties, link libraries, install rules and Linux RPATH
# settings that every simplnx CLI application shares.
# -----------------------------------------------------------------------
function(simplnx_configure_cli_app TARGET_NAME)
  set_target_properties(${TARGET_NAME}
    PROPERTIES
      DEBUG_POSTFIX "${SIMPLNX_DEBUG_POSTFIX}"
  )

  target_link_libraries(${TARGET_NAME} PRIVATE simplnx::simplnx)

  install(TARGETS ${TARGET_NAME}
    COMPONENT Applications
    RUNTIME DESTINATION ${DEST_DIR}
    LIBRARY DESTINATION ${DEST_DIR}
    ARCHIVE DESTINATION ${DEST_DIR}
    BUNDLE DESTINATION ${DEST_DIR}
  )

  if(CMAKE_SYSTEM_NAME MATCHES "Linux")
    set_target_properties(${TARGET_NAME}
      PROPERTIES
        INSTALL_RPATH \$ORIGIN/../lib
    )
    target_link_options(${TARGET_NAME} PRIVATE "-Wl,--disable-new-dtags" "-no-pie")
  endif()
endfunction()

# -----------------------------------------------------------------------
# nxrunner: preflight / execute / convert pipelines
# -----------------------------------------------------------------------
set(NXRUNNER_HDRS
  ${CMAKE_CURRENT_SOURCE_DIR}/src/CliObserver.hpp
)

set(NXRUNNER_SRCS
  ${CMAKE_CURRENT_SOURCE_DIR}/src/nxrunner.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/CliObserver.cpp
)

add_executable(nxrunner)

target_sources(nxrunner
  PRIVATE
    ${NXRUNNER_HDRS}
    ${NXRUNNER_SRCS}
)

source_group("nxrunner" FILES ${NXRUNNER_HDRS} ${NXRUNNER_SRCS})

simplnx_configure_cli_app(nxrunner)

# Applies the shared warning-to-error set, including -Werror=unused-result, so a discarded
# [[nodiscard]] Result in the command line runner fails the build.
include(${simplnx_SOURCE_DIR}/cmake/Utility.cmake)
simplnx_enable_warnings(TARGET nxrunner)

if(BUILD_TESTING)
  add_executable(P1PreferencesDefaultsProbe test/PreferencesDefaultsProbe.cpp)
  target_link_libraries(P1PreferencesDefaultsProbe PRIVATE simplnx::simplnx)
  simplnx_enable_warnings(TARGET P1PreferencesDefaultsProbe)
  add_test(NAME "nxrunner OOC threshold preferences"
    COMMAND ${CMAKE_COMMAND}
      "-DNXRUNNER_EXECUTABLE=$<TARGET_FILE:nxrunner>"
      "-DDEFAULTS_PROBE=$<TARGET_FILE:P1PreferencesDefaultsProbe>"
      "-DPIPELINE_FILE=${CMAKE_CURRENT_SOURCE_DIR}/test/ooc_failure_pipeline.d3dpipeline"
      "-DP1_ROOT_BASE=${CMAKE_CURRENT_BINARY_DIR}/P1ThresholdProfiles"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/test/OocThresholdPreferencesTest.cmake")
  set_tests_properties("nxrunner OOC threshold preferences" PROPERTIES RUN_SERIAL TRUE TIMEOUT 750)

  add_test(
    NAME "nxrunner cache memory budget CLI"
    COMMAND ${CMAKE_COMMAND}
      "-DNXRUNNER_EXECUTABLE=$<TARGET_FILE:nxrunner>"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/test/CacheMemoryBudgetCliTest.cmake"
  )
endif()

if(SIMPLNX_EMBED_PYTHON)
  find_package(pybind11 2.10.0 CONFIG REQUIRED)

  if(BUILD_TESTING)
    add_executable(PythonHomeProbe test/PythonHomeProbe.cpp)
    target_link_libraries(PythonHomeProbe PRIVATE NxPythonEmbed)
    simplnx_enable_warnings(TARGET PythonHomeProbe)

    # CTest applies the two environment changes only to the individual probe process.
    function(add_python_home_test scenario home prefix)
      set(test_name "nxrunner PYTHONHOME ${scenario}")
      add_test(NAME "${test_name}" COMMAND PythonHomeProbe ${ARGN})
      set_tests_properties("${test_name}" PROPERTIES ENVIRONMENT_MODIFICATION
        "PYTHONHOME=${home};CONDA_PREFIX=${prefix}")
    endfunction()

    set(test_prefix "/synthetic/conda/prefix/long-enough-to-require-a-heap-allocation")
    add_python_home_test("fallback" "unset:" "set:${test_prefix}" "${test_prefix}")
    add_python_home_test("no callback" "unset:" "set:${test_prefix}" "${test_prefix}" --no-callback)
    add_python_home_test("precedence" "set:/explicit/home" "set:${test_prefix}" "/explicit/home")
    add_python_home_test("absent" "unset:" "unset:")
    if(UNIX)
      # The Windows CRT removes a variable when it is assigned an empty value.
      add_python_home_test("empty home" "set:" "set:${test_prefix}" "${test_prefix}")
      add_python_home_test("empty prefix" "unset:" "set:")
    endif()
  endif()

  target_link_libraries(nxrunner
    PRIVATE
      NxPythonEmbed
  )
endif()

# -----------------------------------------------------------------------
# nxinfo: report information about simplnx related files
# -----------------------------------------------------------------------
set(NXINFO_CORE_HDRS
  ${CMAKE_CURRENT_SOURCE_DIR}/src/NxInfo.hpp
)

set(NXINFO_CORE_SRCS
  ${CMAKE_CURRENT_SOURCE_DIR}/src/NxInfoRunner.cpp
)

set(NXINFO_SRCS
  ${CMAKE_CURRENT_SOURCE_DIR}/src/nxinfo.cpp
)

add_library(nxinfo_core STATIC)

target_sources(nxinfo_core
  PRIVATE
    ${NXINFO_CORE_HDRS}
    ${NXINFO_CORE_SRCS}
)

target_include_directories(nxinfo_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(nxinfo_core PRIVATE simplnx::simplnx)
simplnx_enable_warnings(TARGET nxinfo_core)

add_executable(nxinfo)

target_sources(nxinfo
  PRIVATE
    ${NXINFO_SRCS}
)

source_group("nxinfo" FILES ${NXINFO_CORE_HDRS} ${NXINFO_CORE_SRCS} ${NXINFO_SRCS})

simplnx_configure_cli_app(nxinfo)
target_link_libraries(nxinfo PRIVATE nxinfo_core)
simplnx_enable_warnings(TARGET nxinfo)

# -----------------------------------------------------------------------
# nxinfo ctest entries. A hidden Catch2 test produces the input file, so these
# tests depend on it through a ctest fixture.
# -----------------------------------------------------------------------
if(SIMPLNX_BUILD_TESTS)
  set(NXINFO_TEST_INPUT "${SIMPLNX_TEST_OUTPUT_DIR}/nxinfo_ctest_input.dream3d")
  set(NXINFO_TEST_INVALID_INPUT "${SIMPLNX_TEST_OUTPUT_DIR}/nxinfo_ctest_invalid.dream3d")
  set(NXINFO_TEST_OUTPUT "${SIMPLNX_TEST_OUTPUT_DIR}/nxinfo_dump.json")
  set(NXINFO_EXE "$<TARGET_FILE:nxinfo>")
  set(NXINFO_WORKING_DIR "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")

  add_test(NAME "NXINFO::GenerateTestFile"
    COMMAND $<TARGET_FILE:simplnx_test> "NXInfo::GenerateTestFile"
    WORKING_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
  set_tests_properties("NXINFO::GenerateTestFile" PROPERTIES FIXTURES_SETUP NxInfoTestFile)

  add_test(NAME NXINFO::DumpJson COMMAND "${NXINFO_EXE}" -d "${NXINFO_TEST_INPUT}" WORKING_DIRECTORY "${NXINFO_WORKING_DIR}")
  set_tests_properties(NXINFO::DumpJson PROPERTIES PASS_REGULAR_EXPRESSION "\"schema_version\": 1")

  add_test(NAME NXINFO::DumpText COMMAND "${NXINFO_EXE}" -d "${NXINFO_TEST_INPUT}" -f TEXT WORKING_DIRECTORY "${NXINFO_WORKING_DIR}")
  set_tests_properties(NXINFO::DumpText PROPERTIES PASS_REGULAR_EXPRESSION "\\|--")

  add_test(NAME NXINFO::DumpDot COMMAND "${NXINFO_EXE}" -d "${NXINFO_TEST_INPUT}" -f dot WORKING_DIRECTORY "${NXINFO_WORKING_DIR}")
  set_tests_properties(NXINFO::DumpDot PROPERTIES PASS_REGULAR_EXPRESSION "digraph DataGraph")

  add_test(NAME NXINFO::InvalidFileDiagnostics
    COMMAND ${CMAKE_COMMAND}
      "-DNXINFO_EXE=${NXINFO_EXE}"
      "-DNXINFO_INVALID_INPUT=${NXINFO_TEST_INVALID_INPUT}"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/VerifyNxInfoInvalidFile.cmake"
    WORKING_DIRECTORY "${NXINFO_WORKING_DIR}")
  set_tests_properties(NXINFO::InvalidFileDiagnostics PROPERTIES FIXTURES_REQUIRED NxInfoTestFile)

  add_test(NAME NXINFO::RemoveDumpFile COMMAND "${CMAKE_COMMAND}" -E rm -f "${NXINFO_TEST_OUTPUT}" WORKING_DIRECTORY "${NXINFO_WORKING_DIR}")
  set_tests_properties(NXINFO::RemoveDumpFile PROPERTIES FIXTURES_SETUP NxInfoOutputFileClean)

  add_test(NAME NXINFO::DumpToFile COMMAND "${NXINFO_EXE}" -d "${NXINFO_TEST_INPUT}" -o "${NXINFO_TEST_OUTPUT}" WORKING_DIRECTORY "${NXINFO_WORKING_DIR}")
  set_tests_properties(NXINFO::DumpToFile PROPERTIES FIXTURES_REQUIRED "NxInfoTestFile;NxInfoOutputFileClean" FIXTURES_SETUP NxInfoDumpFile)

  add_test(NAME NXINFO::VerifyDumpToFile COMMAND "${CMAKE_COMMAND}" -E cat "${NXINFO_TEST_OUTPUT}" WORKING_DIRECTORY "${NXINFO_WORKING_DIR}")
  set_tests_properties(NXINFO::VerifyDumpToFile PROPERTIES FIXTURES_REQUIRED NxInfoDumpFile PASS_REGULAR_EXPRESSION "\"schema_version\": 1")

  add_test(NAME NXINFO::CleanupDumpFile COMMAND "${CMAKE_COMMAND}" -E rm -f "${NXINFO_TEST_OUTPUT}" WORKING_DIRECTORY "${NXINFO_WORKING_DIR}")
  set_tests_properties(NXINFO::CleanupDumpFile PROPERTIES FIXTURES_CLEANUP NxInfoDumpFile)

  add_test(NAME NXINFO::Help COMMAND "${NXINFO_EXE}" --help WORKING_DIRECTORY "${NXINFO_WORKING_DIR}")
  set_tests_properties(NXINFO::Help PROPERTIES PASS_REGULAR_EXPRESSION "Usage:")

  add_test(NAME NXINFO::Version COMMAND "${NXINFO_EXE}" --version WORKING_DIRECTORY "${NXINFO_WORKING_DIR}")
  set_tests_properties(NXINFO::Version PROPERTIES PASS_REGULAR_EXPRESSION "nxinfo: Version")

  # Order after the simplnx_test case that writes the input file.
  set_tests_properties(NXINFO::DumpJson NXINFO::DumpText NXINFO::DumpDot PROPERTIES FIXTURES_REQUIRED NxInfoTestFile)
endif()
