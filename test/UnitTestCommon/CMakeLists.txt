find_package(Catch2 CONFIG REQUIRED)
include("${CMAKE_CURRENT_LIST_DIR}/../TestProfileSupport.cmake")

add_library(SimplnxUnitTestCommon INTERFACE)
add_library(simplnx::UnitTestCommon ALIAS SimplnxUnitTestCommon)

target_include_directories(SimplnxUnitTestCommon
  INTERFACE
    ${PROJECT_SOURCE_DIR}/test/UnitTestCommon/include
)

target_link_libraries(SimplnxUnitTestCommon
  INTERFACE
    simplnx
    Catch2::Catch2
    ZLIB::ZLIB
    simplnx::TestProfile
)

target_sources(SimplnxUnitTestCommon
  PUBLIC
    ${PROJECT_SOURCE_DIR}/test/UnitTestCommon/include/simplnx/UnitTest/AlgorithmTestScope.cpp
    ${PROJECT_SOURCE_DIR}/test/UnitTestCommon/include/simplnx/UnitTest/UnitTestCommon.cpp
    ${PROJECT_SOURCE_DIR}/test/UnitTestCommon/include/simplnx/UnitTest/HDF5DatasetProbe.cpp
  INTERFACE
    ${PROJECT_SOURCE_DIR}/test/UnitTestCommon/include/simplnx/UnitTest/AlgorithmTestScope.hpp
    ${PROJECT_SOURCE_DIR}/test/UnitTestCommon/include/simplnx/UnitTest/UnitTestCommon.hpp
    ${PROJECT_SOURCE_DIR}/test/UnitTestCommon/include/simplnx/UnitTest/DataObjectComparison.hpp
    ${PROJECT_SOURCE_DIR}/test/UnitTestCommon/include/simplnx/UnitTest/FailCloseVfd.hpp
    ${PROJECT_SOURCE_DIR}/test/UnitTestCommon/include/simplnx/UnitTest/HDF5DatasetProbe.hpp
    ${PROJECT_SOURCE_DIR}/test/UnitTestCommon/include/simplnx/UnitTest/OtsuTransferStore.hpp
    ${PROJECT_SOURCE_DIR}/test/UnitTestCommon/include/simplnx/UnitTest/RequireValue.hpp
    ${PROJECT_SOURCE_DIR}/test/UnitTestCommon/include/simplnx/UnitTest/ScopedDefaultFormatResolver.hpp
)
