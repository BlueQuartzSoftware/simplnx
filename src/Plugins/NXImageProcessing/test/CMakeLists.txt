set(${PLUGIN_NAME}UnitTest_SRCS
  SmokeTest.cpp
  ImageFilterExecutorsLinkTest.cpp
  ImageFilterIntegrationTestUtils.cpp
  ExamplePipelineCoverageTest.cpp
  ExamplePipelineExecutionTest.cpp
  ItkGoldenTestUtilsSelfTest.cpp
  ApplyPointwiseTest.cpp
  WorkingMemoryTest.cpp
  StoreElementwiseUtilitiesTest.cpp
  ThresholdImageFilterTest.cpp
  PipelineUuidRedirectTest.cpp
  SimplConversionCoverageTest.cpp
  AbsImageFilterTest.cpp
  AcosImageFilterTest.cpp
  AdaptiveHistogramEqualizationImageFilterTest.cpp
  AsinImageFilterTest.cpp
  AtanImageFilterTest.cpp
  CosImageFilterTest.cpp
  SinImageFilterTest.cpp
  TanImageFilterTest.cpp
  ExpImageFilterTest.cpp
  ExpNegativeImageFilterTest.cpp
  LogImageFilterTest.cpp
  Log10ImageFilterTest.cpp
  SqrtImageFilterTest.cpp
  SquareImageFilterTest.cpp
  NotImageFilterTest.cpp
  SigmoidImageFilterTest.cpp
  InvertIntensityImageFilterTest.cpp
  BoundedReciprocalImageFilterTest.cpp
  BinaryThresholdImageFilterTest.cpp
  IntensityWindowingImageFilterTest.cpp
  RescaleIntensityImageFilterTest.cpp
  NormalizeImageFilterTest.cpp
  NormalizeToConstantImageFilterTest.cpp
  MaskImageFilterTest.cpp
  MaximumProjectionImageFilterTest.cpp
  MeanProjectionImageFilterTest.cpp
  MedianImageFilterTest.cpp
  MedianProjectionImageFilterTest.cpp
  MinimumProjectionImageFilterTest.cpp
  BinaryProjectionImageFilterTest.cpp
  BinaryContourImageFilterTest.cpp
  LabelContourImageFilterTest.cpp
  ContourEngineTest.cpp
  AdaptiveHistogramEqualizationEngineTest.cpp
  BinaryDilateImageFilterTest.cpp
  BinaryErodeImageFilterTest.cpp
  BinaryMorphologicalOpeningImageFilterTest.cpp
  BinaryMorphologicalClosingImageFilterTest.cpp
  StandardDeviationProjectionImageFilterTest.cpp
  SumProjectionImageFilterTest.cpp
  HistogramEngineTest.cpp
  StreamingStatisticsTest.cpp
  OtsuMultipleThresholdsImageFilterTest.cpp
  AxisProjectionEngineTest.cpp
  StructuringElementTest.cpp
  MorphologyEngineTest.cpp
  GrayscaleDilateImageFilterTest.cpp
  GrayscaleErodeImageFilterTest.cpp
  MorphologicalGradientImageFilterTest.cpp
  GrayscaleMorphologicalOpeningImageFilterTest.cpp
  GrayscaleMorphologicalClosingImageFilterTest.cpp
  WhiteTopHatImageFilterTest.cpp
  BlackTopHatImageFilterTest.cpp
  ObjectMorphologyEngineTest.cpp
  DilateObjectMorphologyImageFilterTest.cpp
  ErodeObjectMorphologyImageFilterTest.cpp
  MorphologicalReconstructionEngineTest.cpp
  RegionalExtremaEngineTest.cpp
  MaurerDistanceMapEngineTest.cpp
  ConnectedComponentEngineTest.cpp
  ConnectedComponentImageFilterTest.cpp
  DoubleThresholdImageFilterTest.cpp
  RelabelComponentImageFilterTest.cpp
  ThresholdMaximumConnectedComponentsImageFilterTest.cpp
  DanielssonDistanceMapEngineTest.cpp
  DanielssonDistanceMapImageFilterTest.cpp
  SignedDanielssonDistanceMapImageFilterTest.cpp
  IsoContourDistanceEngineTest.cpp
  IsoContourDistanceImageFilterTest.cpp
  FastChamferDistanceEngineTest.cpp
  RecursiveGaussianEngineTest.cpp
  GradientMagnitudeEngineTest.cpp
  GradientMagnitudeImageFilterTest.cpp
  GradientMagnitudeRecursiveGaussianImageFilterTest.cpp
  DiscreteGaussianEngineTest.cpp
  DiscreteGaussianImageFilterTest.cpp
  FiniteDifferenceEngineTest.cpp
  CurvatureFlowImageFilterTest.cpp
  MinMaxCurvatureFlowImageFilterTest.cpp
  GradientAnisotropicDiffusionImageFilterTest.cpp
  CurvatureAnisotropicDiffusionImageFilterTest.cpp
  LaplacianRecursiveGaussianImageFilterTest.cpp
  SmoothingRecursiveGaussianImageFilterTest.cpp
  ApproximateSignedDistanceMapImageFilterTest.cpp
  ValuedRegionalMaximaImageFilterTest.cpp
  ValuedRegionalMinimaImageFilterTest.cpp
  RegionalMaximaImageFilterTest.cpp
  RegionalMinimaImageFilterTest.cpp
  SignedMaurerDistanceMapImageFilterTest.cpp
  GrayscaleFillholeImageFilterTest.cpp
  GrayscaleGrindPeakImageFilterTest.cpp
  HConvexImageFilterTest.cpp
  OpeningByReconstructionImageFilterTest.cpp
  ClosingByReconstructionImageFilterTest.cpp
  BinaryOpeningByReconstructionImageFilterTest.cpp
  HMaximaImageFilterTest.cpp
  HMinimaImageFilterTest.cpp
  ImportFijiMontageTest.cpp
  ZeroCrossingEngineTest.cpp
  ZeroCrossingImageFilterTest.cpp
  BinaryThinningEngineTest.cpp
  BinaryThinningImageFilterTest.cpp
  WatershedFromMarkersEngineTest.cpp
  MorphologicalWatershedFromMarkersImageFilterTest.cpp
  MorphologicalWatershedImageFilterTest.cpp
  NrrdUtilitiesTest.cpp
  ReadBinaryCTNorthstarTest.cpp
  ReadImageTest.cpp
  ReadImageStackTest.cpp
  ReadMhaFileTest.cpp
  ReadNIfTIFileTest.cpp
  ReconstructionFilterTestUtils.cpp
  ReadVolumeGraphicsFileTest.cpp
  ReadZeissTxmFileTest.cpp
  UnaryFilterTestUtils.cpp
  WriteImageTest.cpp
  WriteImageTestUtilities.cpp
  WriteImageTestUtilities.hpp
)

create_simplnx_plugin_unit_test(PLUGIN_NAME ${PLUGIN_NAME}
                                FILTER_LIST ${${PLUGIN_NAME}UnitTest_SRCS})

target_sources(${PLUGIN_NAME}UnitTest PRIVATE "${simplnx_SOURCE_DIR}/test/GaussianTestUtilities.cpp")

if(DREAM3D_ENABLE_OOC)
  add_test(NAME ImageProcessingOocStoreContracts
    COMMAND ${PLUGIN_NAME}UnitTest "[.OocStoreContract]" --reporter compact)
  set_tests_properties(ImageProcessingOocStoreContracts PROPERTIES RUN_SERIAL TRUE TIMEOUT 1500 LABELS "ooc")
endif()

target_include_directories(${PLUGIN_NAME}UnitTest
    PUBLIC
    ${simplnx_SOURCE_DIR}/test
)

# WriteImageTest uses SimplnxCore's CreateColorMapFilter as test setup. The NXImageProcessing plugin target remains independent.
target_link_libraries(${PLUGIN_NAME}UnitTest PRIVATE SimplnxCore)

find_package(ZLIB REQUIRED)
target_link_libraries(${PLUGIN_NAME}UnitTest PUBLIC ZLIB::ZLIB)

if(SIMPLNX_DOWNLOAD_TEST_FILES)
  download_test_data(DREAM3D_DATA_DIR ${DREAM3D_DATA_DIR} ARCHIVE_NAME ReadZeissTxmFileTest_v2.tar.gz SHA512 2d962655d919480fa7baf0c8720affbcbd1182e8482480f5413b53ead41787d35d0f15487219163ba0dcffad69be90e627730fc780107d80df3d97e14fb15cac)
endif()

if(MSVC)
  target_compile_options(${PLUGIN_NAME}UnitTest PRIVATE /bigobj)
  target_compile_definitions(${PLUGIN_NAME}UnitTest PRIVATE _SILENCE_CXX17_ITERATOR_BASE_CLASS_DEPRECATION_WARNING)
endif()

# Register each real-world pipeline as an independent nxrunner test.
include(${simplnx_SOURCE_DIR}/cmake/Utility.cmake)
set(PREBUILT_PIPELINE_NAMES)
foreach(example_name IN LISTS ${PLUGIN_NAME}_EXAMPLE_PIPELINE_NAMES)
  list(APPEND PREBUILT_PIPELINE_NAMES "${${PLUGIN_NAME}_SOURCE_DIR}/pipelines/${example_name}/${example_name}.d3dpipeline")
endforeach()

create_pipeline_tests(PLUGIN_NAME ${PLUGIN_NAME} PIPELINE_LIST ${PREBUILT_PIPELINE_NAMES})

# VerifyExamplePipelineCitations.py resolves every citation over the network (doi.org and publisher sites),
# so it depends on external services and on each agent's certificate store. It is not registered with CTest;
# run it manually when pipeline citations change.

target_sources(${PLUGIN_NAME}UnitTest PRIVATE "${simplnx_SOURCE_DIR}/test/ProfileIsolationContract.cpp")

add_test(NAME "${PLUGIN_NAME}_test_profile_isolation"
  COMMAND ${CMAKE_COMMAND}
    "-DPROFILE_TEST_EXECUTABLE=$<TARGET_FILE:${PLUGIN_NAME}UnitTest>"
    "-DPROFILE_TEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/ProfileIsolation"
    -DPROFILE_RUNNER_ONLY=TRUE
    -P "${simplnx_SOURCE_DIR}/test/VerifyTestProfileLifecycle.cmake")
set_tests_properties("${PLUGIN_NAME}_test_profile_isolation" PROPERTIES RUN_SERIAL TRUE TIMEOUT 60)
