file(TO_CMAKE_PATH "${PROJECT_SOURCE_DIR}" SIMPLNX_SOURCE_DIR_NORM)
file(TO_CMAKE_PATH "${PROJECT_BINARY_DIR}" SIMPLNX_BINARY_DIR_NORM)

#------------------------------------------------------------------------------
# Create the targets to download the test files
#------------------------------------------------------------------------------
include("${CMAKE_CURRENT_LIST_DIR}/DownloadTestData.cmake")

set(SIMPLNX_TEST_DIRS_HEADER ${SIMPLNX_GENERATED_HEADER_DIR}/unit_test/simplnx_test_dirs.hpp)

#------------------------------------------------------------------------------
# Populate with all plugin source dirs
set (SIMPLNX_PLUGIN_SOURCE_DIRS "const std::vector<fs::path> k_PluginSourceDirs = {")
foreach(d3dPlugin ${SIMPLNX_PLUGIN_LIST})
    set (SIMPLNX_PLUGIN_SOURCE_DIRS "${SIMPLNX_PLUGIN_SOURCE_DIRS}\n  fs::path(\"${${d3dPlugin}_SOURCE_DIR}\"),")
endforeach()
set (SIMPLNX_PLUGIN_SOURCE_DIRS "${SIMPLNX_PLUGIN_SOURCE_DIRS}\n};\n")

configure_file(${simplnx_SOURCE_DIR}/test/simplnx_test_dirs.hpp.in ${SIMPLNX_TEST_DIRS_HEADER} @ONLY)
file(MAKE_DIRECTORY "${SIMPLNX_TEST_OUTPUT_DIR}")

find_package(Catch2 CONFIG REQUIRED)

include(Catch)

add_subdirectory(UnitTestCommon)
add_subdirectory(ConversionTest)

set(SIMPLNX_TEST_SRCS
  simplnx_test_main.cpp
  ProfileIsolationContract.cpp
  AppTest.cpp
  ArraySelectionParameterTest.cpp
  ArgumentsTest.cpp
  AtomicFileTest.cpp
  BitTest.cpp
  CheckedFlushTest.cpp
  ChunkIndexTest.cpp
  ChunkShapePolicyTest.cpp
  ClusteringUtilitiesTest.cpp
  ColorTableUtilitiesTest.cpp
  ConnectedComponentLabelCapacityTest.cpp
  DimensionConversionTest.cpp
  DataArrayTest.cpp
  DataStoreBulkTest.cpp
  DataIOCollectionExternalSortCompileTest.cpp
  TemporaryRecordStoreTest.cpp
  DataPathTest.cpp
  Dream3dLoadingApiTest.cpp
  DataStructObserver.hpp
  DataStructObserver.cpp
  DataStructTest.cpp
  DelayVfd.hpp
  DelayVfd.cpp
  Dream3dPreflightCacheTest.cpp
  DynamicFilterInstantiationTest.cpp
  EmptyStringStoreTest.cpp
  ExtentTest.cpp
  GeometryUtilitiesTest.cpp
  OtsuNumericContractsTest.cpp
  PointwiseEngineTest.cpp
  ImageRotationUtilitiesTest.cpp
  ImageTransferResultTest.cpp
  MorphologicalReconstructionTest.cpp
  FilePathGeneratorTest.cpp
  FileReplacementTest.cpp
  FileUtilitiesTest.cpp
  FilterTest.cpp
  FloatArrayComparisonTest.cpp
  GeometryTest.cpp
  PreflightUtilitiesTest.cpp
  GeometryBulkContractsTest.cpp
  GeometryTestUtilities.hpp
  H5IdHandleTest.cpp
  H5Test.cpp
  H5IOTest.cpp
  HistogramUtilitiesTest.cpp
  ImageGeometryResampleTest.cpp
  ImageNumericContractsTest.cpp
  GaussianTestUtilities.cpp
  RecursiveGaussianEngineTest.cpp
  IntersectionUtilitiesTest.cpp
  StatisticsCalculationsTest.cpp
  RayTest.cpp
  IOFormat.cpp
  IParallelAlgorithmTest.cpp
  CacheMemoryBudgetManagerTest.cpp
  MemorySafetyTest.cpp
  MessageHandlerTest.cpp
  MontageTest.cpp
  NeighborListComparisonTest.cpp
  NumericComponentComparisonTest.cpp
  NeighborUtilitiesTest.cpp
  ParallelChunkCodecTest.cpp
  NxInfoTest.cpp
  OStreamUtilitiesTest.cpp
  RenameDataActionTest.cpp
  ResultTest.cpp
  PluginTest.cpp
  ParametersTest.cpp
  PipelineFilterMessagingTest.cpp
  PipelineFlushTest.cpp
  PipelineSaveTest.cpp
  PrebuiltPipelineTest.cpp
  UuidTest.cpp
  UpdateImageGeomActionTest.cpp
  Vec3Test.cpp
  StringUtilitiesTest.cpp
  StructuringElementValidationTest.cpp
  StbImageIOTest.cpp
  StoreResizeContractsTest.cpp
  ThresholdMaximumConnectedComponentsEngineTest.cpp
  ThrottledMessageHandlerTest.cpp
  TupleShapeTest.cpp
  ScaleBarRendererTest.cpp
  SelectiveImportReferencesTest.cpp
  FilterValidationTest.cpp
  SimplJsonConversionTest.cpp
  StorageFormatPlanTest.cpp
  DataStoreFormatResolverTest.cpp
  DataStorageModeMigrationTest.cpp
  OocThresholdScopeTest.cpp
  PreferencesSizeGBTest.cpp
  TiffImageIOTest.cpp
)

add_executable(simplnx_test
  ${SIMPLNX_TEST_DIRS_HEADER}
  ${SIMPLNX_TEST_SRCS}
)
simplnx_enable_utf8_code_page(simplnx_test)

# Organize the unit-test sources into IDE folders, mirroring the plugin-test
# convention in cmake/Plugin.cmake (source_group "test" + "Generated").
source_group("test" FILES ${SIMPLNX_TEST_SRCS})
source_group("Generated" FILES ${SIMPLNX_TEST_DIRS_HEADER})

target_link_libraries(simplnx_test
  PRIVATE
    simplnx
    nxinfo_core
    Catch2::Catch2
    simplnx::UnitTestCommon
)

simplnx_enable_warnings(TARGET simplnx_test)

#------------------------------------------------------------------------------
# Require that the test plugins are built before tests because some tests
# require loading from those plugins but don't want to link to them.
get_property(SIMPLNX_PLUGIN_COUNT GLOBAL PROPERTY SIMPLNX_PLUGIN_COUNT)

#------------------------------------------------------------------------------
# Create dependencies with simplnx_test on each of the test plugins
#------------------------------------------------------------------------------
if(SIMPLNX_PLUGIN_ENABLE_TestOne)
  add_dependencies(simplnx_test TestOne)
endif()

if(SIMPLNX_PLUGIN_ENABLE_TestTwo)
  add_dependencies(simplnx_test TestTwo)
endif()

set_target_properties(simplnx_test
  PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY $<TARGET_FILE_DIR:simplnx>
)

target_compile_definitions(simplnx_test
  PRIVATE
    SIMPLNX_BUILD_DIR="$<TARGET_FILE_DIR:simplnx_test>"
    SIMPLNX_PLUGIN_COUNT=${SIMPLNX_PLUGIN_COUNT}
    SIMPLNX_TEST_ALL_OPTIONAL_PLUGINS_ENABLED=$<AND:$<BOOL:${SIMPLNX_ENABLE_OrientationAnalysis}>,$<BOOL:${SIMPLNX_ENABLE_NXImageProcessing}>>
)

target_compile_options(simplnx_test
  PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/MP>
    # Test templates can exceed MSVC's default object section limit.
    $<$<CXX_COMPILER_ID:MSVC>:/bigobj>
)

target_include_directories(simplnx_test PRIVATE ${SIMPLNX_GENERATED_DIR})

include("${simplnx_SOURCE_DIR}/cmake/DiscoverTests.cmake")
simplnx_discover_tests(simplnx_test PROPERTIES SKIP_REGULAR_EXPRESSION "SIMPLNX_POSIX_PATH_STATUS_SKIPPED")

add_test(NAME simplnx_test_discovery_ooc_unset
  COMMAND ${CMAKE_COMMAND} -P "${CMAKE_CURRENT_SOURCE_DIR}/VerifyInCoreDiscovery.cmake")
add_test(NAME simplnx_test_discovery_ooc_off
  COMMAND ${CMAKE_COMMAND} -DDREAM3D_ENABLE_OOC=OFF -P "${CMAKE_CURRENT_SOURCE_DIR}/VerifyInCoreDiscovery.cmake")

add_test(NAME "simplnx_test_profile_isolation"
  COMMAND ${CMAKE_COMMAND}
    "-DPROFILE_TEST_EXECUTABLE=$<TARGET_FILE:simplnx_test>"
    "-DPROFILE_TEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/ProfileIsolation"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/VerifyTestProfileIsolation.cmake")
set_tests_properties("simplnx_test_profile_isolation" PROPERTIES RUN_SERIAL TRUE TIMEOUT 150)

add_executable(ProfileIsolationLifecycleProbe ProfileIsolationLifecycleProbe.cpp)
simplnx_enable_utf8_code_page(ProfileIsolationLifecycleProbe)
target_link_libraries(ProfileIsolationLifecycleProbe PRIVATE simplnx::TestProfile)
simplnx_enable_warnings(TARGET ProfileIsolationLifecycleProbe)
add_test(NAME "simplnx_test_profile_lifecycle"
  COMMAND ${CMAKE_COMMAND}
    "-DPROFILE_TEST_EXECUTABLE=$<TARGET_FILE:simplnx_test>"
    "-DPROFILE_PROBE_EXECUTABLE=$<TARGET_FILE:ProfileIsolationLifecycleProbe>"
    "-DPROFILE_TEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/ProfileIsolation"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/VerifyTestProfileLifecycle.cmake")
set_tests_properties("simplnx_test_profile_lifecycle" PROPERTIES RUN_SERIAL TRUE TIMEOUT 150)

add_executable(P1BenchmarkPreferenceSnapshotTest
  ${simplnx_SOURCE_DIR}/src/Plugins/NXImageProcessing/benchmark/BenchmarkPreferenceSnapshotTest.cpp)
simplnx_enable_utf8_code_page(P1BenchmarkPreferenceSnapshotTest)
target_link_libraries(P1BenchmarkPreferenceSnapshotTest PRIVATE simplnx::simplnx Catch2::Catch2)
simplnx_enable_warnings(TARGET P1BenchmarkPreferenceSnapshotTest)
add_test(NAME "P1 benchmark preference snapshot"
  COMMAND P1BenchmarkPreferenceSnapshotTest "[Core][Preferences][OocThreshold]" --warn NoTests)
set_tests_properties("P1 benchmark preference snapshot" PROPERTIES RUN_SERIAL TRUE TIMEOUT 30)

foreach(p1_case IN ITEMS
  "P1 owned shared sentinel restores exact threshold and presence"
  "P1 owned public algorithm scope retains maximum threshold"
  "P1 owned Application retains startup correction through clean reload")
  string(MAKE_C_IDENTIFIER "${p1_case}" p1_case_id)
  add_test(NAME "P1_owned_${p1_case_id}"
    COMMAND ${CMAKE_COMMAND}
      "-DP1_TEST_EXECUTABLE=$<TARGET_FILE:simplnx_test>"
      "-DP1_TEST_NAME=${p1_case}"
      "-DP1_ROOT_BASE=${CMAKE_CURRENT_BINARY_DIR}/P1Owned"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/OwnedP1CatchCase.cmake")
  set_tests_properties("P1_owned_${p1_case_id}" PROPERTIES RUN_SERIAL TRUE TIMEOUT 150)
endforeach()



if(EXISTS "${DREAM3D_DATA_DIR}" AND SIMPLNX_DOWNLOAD_TEST_FILES) 
  if(NOT EXISTS ${DREAM3D_DATA_DIR}/TestFiles/)
    file(MAKE_DIRECTORY "${DREAM3D_DATA_DIR}/TestFiles/")
  endif()
  download_test_data(DREAM3D_DATA_DIR ${DREAM3D_DATA_DIR} ARCHIVE_NAME simpl_json_exemplars.tar.gz SHA512 550a1ad3c9c31b1093d961fdda2057d63a48f08c04d2831c70c1ec65d499f39b354a5a569903ff68e9b703ef45c23faba340aa0c61f9a927fbc845c15b87d05e )
  download_test_data(DREAM3D_DATA_DIR ${DREAM3D_DATA_DIR} ARCHIVE_NAME itk_image_reader_test_v3.tar.gz SHA512 e583911e69958f5a270f72f22a07527af313c1e3870923f1c95f1f55bb7c242d9e99daeed7100bfa1f5b4af37c952cf98abe0eb2486c1ec5248470b0ca2dcb85)
  download_test_data(DREAM3D_DATA_DIR ${DREAM3D_DATA_DIR} ARCHIVE_NAME import_image_stack_test_v3.tar.gz SHA512 e9305ac5c3592129cba937bd426c3d987a020a05229cf4519d826bcc538d054b4a173d613ed3e72b7646a523f2f3874c7dab39404cc0ddabffa653cba845abd5)
endif()

add_custom_target(Copy_simplnx_Test_Data ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${simplnx_SOURCE_DIR}/test/Data" "${DATA_DEST_DIR}/Test_Data"
    WORKING_DIRECTORY "${simplnx_SOURCE_DIR}/test"
    COMMENT "Copying ${simplnx_SOURCE_DIR}/test/Data data into Binary Directory"
    COMMAND_EXPAND_LISTS
    VERBATIM
  )
set_target_properties(Copy_simplnx_Test_Data PROPERTIES FOLDER ZZ_COPY_FILES)
