include("${simplnx_SOURCE_DIR}/cmake/Plugin.cmake")

set(PLUGIN_NAME "NXImageProcessing")
set(${PLUGIN_NAME}_SOURCE_DIR ${simplnx_SOURCE_DIR}/src/Plugins/${PLUGIN_NAME})

# All filters in the plugin. Keep them in NXImageProcessing/src/NXImageProcessing/Filters/.
set(FilterList
  AbsImageFilter
  AcosImageFilter
  AdaptiveHistogramEqualizationImageFilter
  ApproximateSignedDistanceMapImageFilter
  AsinImageFilter
  AtanImageFilter
  BinaryContourImageFilter
  BinaryDilateImageFilter
  BinaryErodeImageFilter
  BinaryMorphologicalClosingImageFilter
  BinaryMorphologicalOpeningImageFilter
  BinaryOpeningByReconstructionImageFilter
  BinaryProjectionImageFilter
  BinaryThinningImageFilter
  BinaryThresholdImageFilter
  BlackTopHatImageFilter
  BoundedReciprocalImageFilter
  ClosingByReconstructionImageFilter
  ConnectedComponentImageFilter
  CosImageFilter
  CurvatureAnisotropicDiffusionImageFilter
  CurvatureFlowImageFilter
  DanielssonDistanceMapImageFilter
  DilateObjectMorphologyImageFilter
  DiscreteGaussianImageFilter
  DoubleThresholdImageFilter
  ErodeObjectMorphologyImageFilter
  ExpImageFilter
  ExpNegativeImageFilter
  GradientAnisotropicDiffusionImageFilter
  GradientMagnitudeImageFilter
  GradientMagnitudeRecursiveGaussianImageFilter
  GrayscaleDilateImageFilter
  GrayscaleErodeImageFilter
  GrayscaleFillholeImageFilter
  GrayscaleGrindPeakImageFilter
  GrayscaleMorphologicalClosingImageFilter
  GrayscaleMorphologicalOpeningImageFilter
  HConvexImageFilter
  HMaximaImageFilter
  HMinimaImageFilter
  ImportFijiMontageFilter
  IntensityWindowingImageFilter
  InvertIntensityImageFilter
  IsoContourDistanceImageFilter
  LabelContourImageFilter
  LaplacianRecursiveGaussianImageFilter
  Log10ImageFilter
  LogImageFilter
  MaskImageFilter
  MaximumProjectionImageFilter
  MeanProjectionImageFilter
  MedianImageFilter
  MedianProjectionImageFilter
  MinimumProjectionImageFilter
  MinMaxCurvatureFlowImageFilter
  MorphologicalGradientImageFilter
  MorphologicalWatershedFromMarkersImageFilter
  MorphologicalWatershedImageFilter
  NormalizeImageFilter
  NormalizeToConstantImageFilter
  NotImageFilter
  OpeningByReconstructionImageFilter
  OtsuMultipleThresholdsImageFilter
  RegionalMaximaImageFilter
  RegionalMinimaImageFilter
  ReadBinaryCTNorthstarFilter
  ReadImageFilter
  ReadImageStackFilter
  ReadMhaFileFilter
  ReadNIfTIFileFilter
  ReadVolumeGraphicsFileFilter
  ReadZeissTxmFileFilter
  RelabelComponentImageFilter
  RescaleIntensityImageFilter
  SigmoidImageFilter
  SignedDanielssonDistanceMapImageFilter
  SignedMaurerDistanceMapImageFilter
  SinImageFilter
  SmoothingRecursiveGaussianImageFilter
  SqrtImageFilter
  SquareImageFilter
  StandardDeviationProjectionImageFilter
  SumProjectionImageFilter
  TanImageFilter
  ThresholdImageFilter
  ThresholdMaximumConnectedComponentsImageFilter
  ValuedRegionalMaximaImageFilter
  ValuedRegionalMinimaImageFilter
  WhiteTopHatImageFilter
  WriteImageFilter
  ZeroCrossingImageFilter
)

set(AlgorithmList
  NormalizeImage
  ReadBinaryCTNorthstar
  ReadImage
  ReadImageStack
  ReadMhaFile
  ReadNIfTIFile
  ReadNrrdFile
  ReadVolumeGraphicsFile
  ReadZeissTxmFile
  WriteImage
  WriteImageDirect
  WriteImageScanline
)

create_simplnx_plugin(NAME ${PLUGIN_NAME}
                      FILTER_LIST ${FilterList}
                      ALGORITHM_LIST ${AlgorithmList}
                      DESCRIPTION "ITK-free image processing filters"
                      VERSION "0.1.0"
                      DOC_CHECK
                      ADD_TO_GLOBAL_LIST
)

find_package(ZLIB REQUIRED)
target_link_libraries(${PLUGIN_NAME} PRIVATE ZLIB::ZLIB)
if(MSVC)
  target_compile_options(${PLUGIN_NAME} PRIVATE /bigobj)
endif()

set(PLUGIN_EXTRA_SOURCES
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/Filters/Algorithms/WriteImageColorUtilities.hpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/ImageFilterExecutors.hpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/ImageFilterTemplateExecutors.hpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/TerminalConversionDiagnostics.hpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/SmoothingRecursiveGaussian2D.hpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/ImageFilterExecutorDetail.hpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/HConvexUtilities.hpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/MaskImageFilterExecutors.cpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/AdaptiveHistogramEqualizationExecutors.cpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/MorphologyImageFilterExecutors.cpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/ObjectMorphologyImageFilterExecutors.cpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/BinaryMorphologyImageFilterExecutors.cpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/ReconstructionImageFilterExecutors.cpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/RegionalExtremaImageFilterExecutors.cpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/DistanceMapImageFilterExecutors.cpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/GaussianImageFilterExecutors.cpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/ComponentImageFilterExecutors.cpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/WatershedImageFilterExecutors.cpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/WatershedMarkerConversion.hpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/FijiMontageUtilities.hpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/FijiMontageUtilities.cpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/MetaImageUtilities.hpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/MetaImageUtilities.cpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/NrrdUtilities.hpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/NrrdUtilities.cpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/NiftiUtilities.hpp"
  "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}/utils/NiftiUtilities.cpp"
)

set(OLESS_SOURCES
  "${SIMPLNX_THIRD_PARTY_DIR}/oless/oless/oless_common.hpp"
  "${SIMPLNX_THIRD_PARTY_DIR}/oless/oless/oless.cpp"
  "${SIMPLNX_THIRD_PARTY_DIR}/oless/oless/oless.h"
  "${SIMPLNX_THIRD_PARTY_DIR}/oless/oless/pole.cpp"
  "${SIMPLNX_THIRD_PARTY_DIR}/oless/oless/pole.h"
)

set(NIFTI_HEADER "${SIMPLNX_THIRD_PARTY_DIR}/nifti/nifti1.h")

target_sources(${PLUGIN_NAME} PRIVATE ${PLUGIN_EXTRA_SOURCES} ${OLESS_SOURCES} "${NIFTI_HEADER}")
target_include_directories(${PLUGIN_NAME} SYSTEM PRIVATE "${SIMPLNX_THIRD_PARTY_DIR}/oless")
source_group(TREE "${${PLUGIN_NAME}_SOURCE_DIR}/src/${PLUGIN_NAME}" PREFIX ${PLUGIN_NAME} FILES ${PLUGIN_EXTRA_SOURCES})
source_group(TREE "${SIMPLNX_THIRD_PARTY_DIR}" PREFIX "3rdParty" FILES ${OLESS_SOURCES} "${NIFTI_HEADER}")

set(${PLUGIN_NAME}_TUTORIAL_PIPELINE_NAMES
  "05_AM_XCT_Porosity_Segmentation"
  "06_AM_Powder-Bed_Layer_Inspection"
  "07_AM_Melt-Pool_and_Track_Inspection"
  "08_Powder_Particle_Watershed_Segmentation"
  "09_Microstructure_Watershed_Segmentation"
  "10_Binary_Mask_Repair_and_Skeletonization"
  "11_Grayscale_Surface-Defect_Morphology"
  "12_Pore_Distance_and_Wall-Thickness_Metrology"
  "13_Denoising_and_Edge_Detection"
  "14_Projection-Based_Quality_Summaries"
  "15_Radiography_Intensity_Calibration"
  "16_Phase_and_Angle_Field_Transforms"
  "17_Scientific_Volume_Interoperability"
  "18_Industrial_XCT_Format_Import"
  "19_Serial-Section_Stack_Reconstruction"
  "20_Fiji_Microscopy_Montage_Import"
)

# The inherited examples have no Markdown/YAML companions; all pipelines share the same folder layout.
set(${PLUGIN_NAME}_EXAMPLE_PIPELINE_NAMES
  "02_Image_Segmentation"
  "03_Porosity_Mesh_Export"
  "04_Porosity_Analysis"
  ${${PLUGIN_NAME}_TUTORIAL_PIPELINE_NAMES}
)

set(${PLUGIN_NAME}_EXAMPLE_PIPELINE_FILES "${${PLUGIN_NAME}_SOURCE_DIR}/pipelines/PythonGeneration.yaml")
foreach(example_name IN LISTS ${PLUGIN_NAME}_EXAMPLE_PIPELINE_NAMES)
  list(APPEND ${PLUGIN_NAME}_EXAMPLE_PIPELINE_FILES
    "${${PLUGIN_NAME}_SOURCE_DIR}/pipelines/${example_name}/${example_name}.d3dpipeline"
  )
endforeach()
foreach(example_name IN LISTS ${PLUGIN_NAME}_TUTORIAL_PIPELINE_NAMES)
  list(APPEND ${PLUGIN_NAME}_EXAMPLE_PIPELINE_FILES
    "${${PLUGIN_NAME}_SOURCE_DIR}/pipelines/${example_name}/${example_name}.yaml"
    "${${PLUGIN_NAME}_SOURCE_DIR}/pipelines/${example_name}/${example_name}.md"
  )
endforeach()

if(SIMPLNX_BUILD_TESTS)
  enable_testing()
  add_subdirectory(${${PLUGIN_NAME}_SOURCE_DIR}/test)
endif()

# Standalone developer benchmark tool, plus tiny registered smoke tests for its custom input preparations. Default ON
# locally. It reuses the golden-test harness and generated test-dirs header.
# It is only available when SIMPLNX_BUILD_TESTS is ON (default ON then) and is forced OFF otherwise. It is added after the test subdir.
include(CMakeDependentOption)
cmake_dependent_option(SIMPLNX_BUILD_NXIMAGEPROCESSING_BENCHMARK "Build the ImageProcessing benchmark tool (requires SIMPLNX_BUILD_TESTS)" ON "SIMPLNX_BUILD_TESTS" OFF)
if(SIMPLNX_BUILD_NXIMAGEPROCESSING_BENCHMARK)
  add_subdirectory(${${PLUGIN_NAME}_SOURCE_DIR}/benchmark)
endif()

# -----------------------------------------------------------------------
# Copy and install the real-world example pipelines.
# -----------------------------------------------------------------------
get_property(is_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(is_multi_config)
  set(CX_CONFIG_DIR "$<CONFIG>")
else()
  set(CX_CONFIG_DIR ".")
endif()

if(EXISTS "${${PLUGIN_NAME}_SOURCE_DIR}/pipelines")
  set(PIPELINE_DEST_DIR "${CMAKE_LIBRARY_OUTPUT_DIRECTORY}/${CX_CONFIG_DIR}/pipelines/${PLUGIN_NAME}")
  add_custom_target(Copy_${PLUGIN_NAME}_Pipeline_Folder ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${PIPELINE_DEST_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${${PLUGIN_NAME}_SOURCE_DIR}/pipelines" ${PIPELINE_DEST_DIR}
    COMMENT "Copying ${PLUGIN_NAME} example pipelines into the runtime directory"
    COMMAND_EXPAND_LISTS
    VERBATIM
  )
  set_target_properties(Copy_${PLUGIN_NAME}_Pipeline_Folder PROPERTIES FOLDER Plugins/${PLUGIN_NAME})

  option(${PLUGIN_NAME}_INSTALL_PIPELINES "Enables install of ${PLUGIN_NAME} pipelines" ON)
  if(${PLUGIN_NAME}_INSTALL_PIPELINES)
    install(FILES
      ${${PLUGIN_NAME}_EXAMPLE_PIPELINE_FILES}
      DESTINATION "${SIMPLNX_PIPELINE_INSTALL_DIR}/${PLUGIN_NAME}"
      COMPONENT Applications
    )
  endif()
endif()

# -----------------------------------------------------------------------
# Download, copy, and install the real-world example inputs.
# -----------------------------------------------------------------------
include(${simplnx_SOURCE_DIR}/cmake/Utility.cmake)
set(DATA_DEST_DIR "${CMAKE_LIBRARY_OUTPUT_DIRECTORY}/${CX_CONFIG_DIR}/Data")

if(EXISTS "${DREAM3D_DATA_DIR}" AND SIMPLNX_DOWNLOAD_TEST_FILES)
  download_test_data(DREAM3D_DATA_DIR ${DREAM3D_DATA_DIR}
    ARCHIVE_NAME Porosity_Image.tar.gz
    SHA512 950c71b4f4721f14ea532ed5830b0786f49d2855b950bdf867c335b9fb0eb5dc28727b0899d665af0a2bc56816e1e66a08a008ef06a62b71efea4a6e46bff168
    INSTALL
    COPY_DATA
  )
  download_test_data(DREAM3D_DATA_DIR ${DREAM3D_DATA_DIR}
    ARCHIVE_NAME ImageProcessing_Examples_v1.tar.gz
    SHA512 9bd8174a6c00041b042cd2482ad7a1d2e5df9ffb567a180c93fad34a91b1815c544c3b37481b66f1ffc8f7ad58b7bcbf2446df037d9a5933f534b2761b3df766
  )

  add_custom_target(Copy_${PLUGIN_NAME}_Example_Data ALL
    COMMAND ${CMAKE_COMMAND} -E tar xzf "${DREAM3D_DATA_DIR}/TestFiles/ImageProcessing_Examples_v1.tar.gz"
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${DREAM3D_DATA_DIR}/TestFiles/ImageProcessing_Examples" "${DATA_DEST_DIR}/ImageProcessing_Examples"
    COMMAND ${CMAKE_COMMAND} -E rm -rf "${DREAM3D_DATA_DIR}/TestFiles/ImageProcessing_Examples"
    WORKING_DIRECTORY "${DREAM3D_DATA_DIR}/TestFiles"
    COMMENT "Copying ${PLUGIN_NAME} real-world example data into the runtime directory"
    DEPENDS Fetch_Remote_Data_Files
    COMMAND_EXPAND_LISTS
    VERBATIM
  )
  set_target_properties(Copy_${PLUGIN_NAME}_Example_Data PROPERTIES FOLDER Plugins/${PLUGIN_NAME})

  install(DIRECTORY
    "${DATA_DEST_DIR}/ImageProcessing_Examples"
    DESTINATION Data
    COMPONENT Applications
  )
endif()
