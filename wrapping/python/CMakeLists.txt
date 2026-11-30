find_package(pybind11 2.10.0 CONFIG REQUIRED)

add_library(NxPybind INTERFACE)

target_include_directories(NxPybind INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/NxPybind)

target_link_libraries(NxPybind
  INTERFACE
    simplnx
    pybind11::headers
)

add_library(NxPythonEmbed INTERFACE)

target_include_directories(NxPythonEmbed
  INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/NxPythonEmbed
)

target_link_libraries(NxPythonEmbed
  INTERFACE
    simplnx
    pybind11::embed
)

pybind11_add_module(simplnxpy "${SimplnxCore_SOURCE_DIR}/wrapping/python/simplnxpy.cpp")

# Keep LTO enabled while avoiding GCC's serial LTRANS compilation warning.
target_link_options(simplnxpy PRIVATE $<$<CXX_COMPILER_ID:GNU>:-flto=auto>)

target_compile_definitions(simplnxpy PUBLIC PYBIND11_DETAILED_ERROR_MESSAGES)

# we want the CMake target name to be "simplnxpy", but the Python module to be "simplnx"
set_target_properties(simplnxpy
  PROPERTIES
    OUTPUT_NAME ${SIMPLNX_PYTHON_MODULE}
    ARCHIVE_OUTPUT_NAME ${SIMPLNX_PYTHON_MODULE}py
    LIBRARY_OUTPUT_DIRECTORY $<TARGET_FILE_DIR:simplnx>
)


#--------------------------------------------------------------------------------------------------
# Turn on some warnings, Turn other warnings into errors
#--------------------------------------------------------------------------------------------------
simplnx_enable_warnings(TARGET simplnxpy)

# pybind11 sets CXX_VISIBILITY_PRESET to hidden (though this may change in the future see https://github.com/pybind/pybind11/pull/4072)
# This can cause issues when using libc++ and std::any across shared libraries
# The hidden visibility causes some objects to have different RTTI which then results in std::bad_any_cast
option(SIMPLNX_PY_DISABLE_HIDDEN_VISIBILITY "Controls CXX_VISIBILITY_PRESET for python modules" OFF)

if(SIMPLNX_PY_DISABLE_HIDDEN_VISIBILITY)
  set_target_properties(simplnxpy
    PROPERTIES
      CXX_VISIBILITY_PRESET default
  )
endif()

target_link_libraries(simplnxpy
  PUBLIC
    SimplnxCore
    NxPybind
)

target_compile_options(simplnxpy
  PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/MP>
)

#-------------------------------------------------------------------------------
# FUNCTION: simplnx_generate_filter_bindings
# ARGS:
#   One Value:
#      CPP_PLUGIN_NAME:
#      PYTHON_MODULE_NAME:
#   Multi Value:
#      FILTER_LIST
#-------------------------------------------------------------------------------
function(simplnx_generate_filter_bindings)
  set(options)
  set(oneValueArgs CPP_PLUGIN_NAME PYTHON_MODULE_NAME)
  set(multiValueArgs FILTER_LIST)
  cmake_parse_arguments(ARGS "${options}" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})

  set(PLUGIN_NAME ${ARGS_CPP_PLUGIN_NAME})
  set(FILTER_INCLUDE_CODE "")
  set(FILTER_BINDING_CODE "")
  
  foreach(FILTER IN LISTS ARGS_FILTER_LIST)
    string(APPEND FILTER_INCLUDE_CODE "#include <${PLUGIN_NAME}/Filters/${FILTER}.hpp>\n")
    string(APPEND FILTER_BINDING_CODE "  BindFilter<${FILTER}>(scope, internals);\n")
  endforeach()

  set(GENERATED_PYTHON_DIR ${PROJECT_BINARY_DIR}/python/generated/${PLUGIN_NAME})

  set(GENERATED_FILTER_BINDING_HPP ${GENERATED_PYTHON_DIR}/${PLUGIN_NAME}/${PLUGIN_NAME}FilterBinding.hpp)
  set(GENERATED_FILTER_BINDING_CPP ${GENERATED_PYTHON_DIR}/${PLUGIN_NAME}/${PLUGIN_NAME}FilterBinding.cpp)

  configure_file(${PROJECT_SOURCE_DIR}/wrapping/python/cmake/FilterBinding.hpp.in ${GENERATED_FILTER_BINDING_HPP} @ONLY)
  configure_file(${PROJECT_SOURCE_DIR}/wrapping/python/cmake/FilterBinding.cpp.in ${GENERATED_FILTER_BINDING_CPP} @ONLY)

  target_sources(${ARGS_PYTHON_MODULE_NAME}
    PRIVATE
      ${GENERATED_FILTER_BINDING_HPP}
      ${GENERATED_FILTER_BINDING_CPP}
  )

  target_include_directories(${ARGS_PYTHON_MODULE_NAME}
    PRIVATE
      ${GENERATED_PYTHON_DIR}
  )
endfunction()

#-------------------------------------------------------------------------------
# FUNCTION: simplnx_create_pyi
# ARGS:
#   One Value:
#      PYTHON_MODULE_NAME:
#      PYTHON_TARGET:
#   Multi Value:
#      
#-------------------------------------------------------------------------------
function(simplnx_create_pyi)
  set(options)
  set(oneValueArgs PYTHON_MODULE_NAME PYTHON_TARGET)
  set(multiValueArgs)
  cmake_parse_arguments(ARGS "${options}" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})

  find_program(MYPY_STUBGEN_EXE stubgen REQUIRED)

  set(PYI_TARGET_NAME ${ARGS_PYTHON_MODULE_NAME}CreateStubFile)

  add_custom_target(${PYI_TARGET_NAME} ALL
    COMMAND "${MYPY_STUBGEN_EXE}" -m "${ARGS_PYTHON_MODULE_NAME}" -o "$<TARGET_FILE_DIR:simplnx>"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/utils/fix_pyi_file.py" --input_file "$<TARGET_FILE_DIR:simplnx>/${ARGS_PYTHON_MODULE_NAME}.pyi"
    COMMENT "${ARGS_PYTHON_MODULE_NAME}: Generating .pyi files"
    WORKING_DIRECTORY $<TARGET_FILE_DIR:simplnx>
  )
  set_property(TARGET ${PYI_TARGET_NAME} PROPERTY FOLDER "Python/Stub")
  add_dependencies(${PYI_TARGET_NAME} ${ARGS_PYTHON_TARGET})
endfunction()

#-------------------------------------------------------------------------------
# FUNCTION: simplnx_create_plugin_pyi
# ARGS:
#   One Value:
#      PLUGIN_NAME:
#   Multi Value:
#      
#-------------------------------------------------------------------------------
function(simplnx_create_plugin_pyi)
  set(options)
  set(oneValueArgs PLUGIN_NAME)
  set(multiValueArgs)
  cmake_parse_arguments(ARGS "${options}" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})

  string(TOLOWER ${ARGS_PLUGIN_NAME} PLUGIN_NAME_LOWER)

  simplnx_create_pyi(PYTHON_MODULE_NAME ${PLUGIN_NAME_LOWER} PYTHON_TARGET ${PLUGIN_NAME_LOWER})
  add_dependencies(${PLUGIN_NAME_LOWER} simplnxpy)
endfunction()

get_property(SIMPLNX_CORE_FILTER_LIST TARGET SimplnxCore PROPERTY SIMPLNX_FILTER_LIST)

simplnx_generate_filter_bindings(CPP_PLUGIN_NAME SimplnxCore
  PYTHON_MODULE_NAME simplnxpy
  FILTER_LIST ${SIMPLNX_CORE_FILTER_LIST}
)

set_property(TARGET simplnxpy PROPERTY FOLDER "Python")

option(SIMPLNX_PY_GENERATE_PYI "Generate .pyi files for python bindings" OFF)
if(SIMPLNX_PY_GENERATE_PYI)
  simplnx_create_pyi(PYTHON_MODULE_NAME simplnx PYTHON_TARGET simplnxpy)
endif()

# Disabled due to auto generation not fully working
# option(SIMPLNX_PY_ENABLE_DOCS "Generate python documentation using sphinx" OFF)
# if(SIMPLNX_PY_ENABLE_DOCS)
#   find_package(Sphinx REQUIRED)

#   set(SPHINX_SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/docs)
#   set(SPHINX_BUILD ${PROJECT_BINARY_DIR}/docs/python)

#   add_custom_target(simplnxpy_docs
#     COMMAND
#       ${CMAKE_COMMAND} -E env "PYTHONPATH=$<TARGET_FILE_DIR:simplnx>"
#       ${SPHINX_BUILD_EXECUTABLE} -b html ${SPHINX_SOURCE} ${SPHINX_BUILD}
#     WORKING_DIRECTORY $<TARGET_FILE_DIR:simplnx>
#     COMMENT "Generating simplnxpy docs with Sphinx"
#     VERBATIM
#   )
#   add_dependencies(simplnxpy_docs simplnxCreateStubFile)
# endif()

option(SIMPLNX_PY_ENABLE_INSTALL "Enables install simplnxpy" OFF)
if(SIMPLNX_PY_ENABLE_INSTALL)
  include(GNUInstallDirs)
  set(SIMPLNX_PY_INSTALL_DIR ${CMAKE_INSTALL_LIBDIR} CACHE PATH "Path to install simplnxpy")

  install(TARGETS simplnxpy
    LIBRARY
      DESTINATION ${SIMPLNX_PY_INSTALL_DIR}
  )
  install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/utils/simplnx_utilities.py
    DESTINATION ${SIMPLNX_PY_INSTALL_DIR}
  )
  if(SIMPLNX_PY_GENERATE_PYI)
    install(FILES $<TARGET_FILE_DIR:simplnx>/simplnx.pyi
      DESTINATION ${SIMPLNX_PY_INSTALL_DIR}
    )
  endif()
endif()

#-------------------------------------------------------------------------------
# Copy the Pipeline to Python Code utilities at build time
#-------------------------------------------------------------------------------
add_custom_target(CopySimplnxUtilities ALL
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_CURRENT_SOURCE_DIR}/utils/simplnx_utilities.py"
    "$<TARGET_FILE_DIR:simplnxpy>/simplnx_utilities.py"
  COMMENT "Copying simplnx_utilities.py to build output"
)

#-------------------------------------------------------------------------------
# FUNCTION: simplnx_add_python_plugin
# ARGS:
#   One Value:
#      PLUGIN_NAME:
#   Multi Value:
#      
#-------------------------------------------------------------------------------
function(simplnx_add_python_plugin)
  set(options)
  set(oneValueArgs PLUGIN_NAME PYTHON_MODULE_NAME)
  set(multiValueArgs)
  cmake_parse_arguments(ARGS "${options}" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})

  set(PYTHON_MODULE_NAME ${ARGS_PYTHON_MODULE_NAME})
  set(PYTHON_WRAPPING_DIR "${${ARGS_PLUGIN_NAME}_SOURCE_DIR}/wrapping/python")

  pybind11_add_module(${PYTHON_MODULE_NAME} ${PYTHON_WRAPPING_DIR}/${PYTHON_MODULE_NAME}.cpp)

  # Keep LTO enabled while avoiding GCC's serial LTRANS compilation warning.
  target_link_options(${PYTHON_MODULE_NAME} PRIVATE $<$<CXX_COMPILER_ID:GNU>:-flto=auto>)

  get_property(FILTER_LIST TARGET ${ARGS_PLUGIN_NAME} PROPERTY SIMPLNX_FILTER_LIST)

  simplnx_generate_filter_bindings(CPP_PLUGIN_NAME ${ARGS_PLUGIN_NAME}
    PYTHON_MODULE_NAME ${PYTHON_MODULE_NAME}
    FILTER_LIST ${FILTER_LIST}
  )

  target_link_libraries(${PYTHON_MODULE_NAME}
    PUBLIC
      ${ARGS_PLUGIN_NAME}
      NxPybind
  )

  target_compile_definitions(${PYTHON_MODULE_NAME} PUBLIC PYBIND11_DETAILED_ERROR_MESSAGES)

  target_compile_options(${PYTHON_MODULE_NAME}
    PRIVATE
      $<$<CXX_COMPILER_ID:MSVC>:/MP>
  )

  set_target_properties(${PYTHON_MODULE_NAME}
    PROPERTIES
      ARCHIVE_OUTPUT_NAME ${PYTHON_MODULE_NAME}py
  )

  if(SIMPLNX_PY_DISABLE_HIDDEN_VISIBILITY)
    set_target_properties(${PYTHON_MODULE_NAME}
      PROPERTIES
        CXX_VISIBILITY_PRESET default
    )
  endif()

  set_property(TARGET ${PYTHON_MODULE_NAME} PROPERTY FOLDER "Python")

  if(SIMPLNX_PY_GENERATE_PYI)
    simplnx_create_plugin_pyi(PLUGIN_NAME ${ARGS_PLUGIN_NAME})

    if(SIMPLNX_PY_ENABLE_INSTALL)
      install(FILES $<TARGET_FILE_DIR:simplnx>/${PYTHON_MODULE_NAME}.pyi
        DESTINATION ${SIMPLNX_PY_INSTALL_DIR}
      )
    endif()
  endif()

  if(SIMPLNX_PY_ENABLE_INSTALL)
    install(TARGETS ${PYTHON_MODULE_NAME}
      LIBRARY
        DESTINATION ${SIMPLNX_PY_INSTALL_DIR}
    )
  endif()
endfunction()

get_property(simplnxPluginTargets GLOBAL PROPERTY simplnxPluginTargets)
foreach(d3dPlugin ${simplnxPluginTargets})
  # message(STATUS "PYTHON: Checking Plugin ${d3dPlugin}")
  string(TOLOWER ${d3dPlugin} python_module_name)
  if(NOT "${d3dPlugin}" STREQUAL "SimplnxCore")
    if(SIMPLNX_PLUGIN_ENABLE_${d3dPlugin})
      message(STATUS "PYTHON: Wrapping Plugin ${d3dPlugin}")
      simplnx_add_python_plugin(PLUGIN_NAME ${d3dPlugin} PYTHON_MODULE_NAME ${python_module_name})
    endif()
  endif()
endforeach()

#------------------------------------------------------------------------------
# Create the Sphinx based Documentation
#------------------------------------------------------------------------------
option(SIMPLNX_BUILD_PYTHON_DOCS "Enables the Sphinx based documentation generation" OFF)
if(SIMPLNX_BUILD_PYTHON_DOCS)
  add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/docs ${simplnx_BINARY_DIR}/sphinx_docs)
endif()

#------------------------------------------------------------------------------
# Create the Python Unit tests
#------------------------------------------------------------------------------
option(SIMPLNX_BUILD_PYTHON_TESTS "Enables python based unit tests" ON)
if(SIMPLNX_BUILD_PYTHON_TESTS)
  get_property(is_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
  if(is_multi_config)
    set(CX_CONFIG_DIR "$<CONFIG>")
  else()
    set(CX_CONFIG_DIR ".")
  endif()

  set(DATA_DEST_DIR "${CMAKE_LIBRARY_OUTPUT_DIRECTORY}/${CX_CONFIG_DIR}/Data")
  
  # Create a computer specific python file that defines the locations of various directories
  file(READ ${simplnx_SOURCE_DIR}/wrapping/python/testing/simplnx_test_dirs.in.py SIMPLNX_TEST_DIRS_FILE)

  string(CONFIGURE "${SIMPLNX_TEST_DIRS_FILE}" SIMPLNX_TEST_DIRS_FILE)

  file(GENERATE
    OUTPUT "$<TARGET_FILE_DIR:simplnx>/simplnx_test_dirs.py"
    CONTENT ${SIMPLNX_TEST_DIRS_FILE}
  )

  # Include CMake files that define the tests that need to be run
  include(${simplnx_SOURCE_DIR}/wrapping/python/examples/scripts/SourceList.cmake)
  include(${simplnx_SOURCE_DIR}/wrapping/python/examples/pipelines/SourceList.cmake)

  CreatePythonTests(PREFIX "PY_SIMPLNX"
    INPUT_DIR ${simplnx_SOURCE_DIR}/wrapping/python/testing
    TEST_NAMES geometry_units_test storage_contract_test
  )
  AddPythonTest(NAME PY_SIMPLNX_array_selection_test
    FILE ${simplnx_SOURCE_DIR}/wrapping/python/testing/array_selection_test.py
    PYTHONPATH
      "$<TARGET_FILE_DIR:simplnx>"
      "${simplnx_SOURCE_DIR}/wrapping/python/plugins/ExamplePlugin/src"
      "${simplnx_SOURCE_DIR}/wrapping/python/plugins/NXDataAnalysisToolkit/src"
  )
  if(TARGET nximageprocessing AND TARGET orientationanalysis)
    CreatePythonTests(PREFIX "PY_SIMPLNX"
      INPUT_DIR ${simplnx_SOURCE_DIR}/wrapping/python/testing
      TEST_NAMES threshold_boundary_modes_test
    )
  endif()
endif()
