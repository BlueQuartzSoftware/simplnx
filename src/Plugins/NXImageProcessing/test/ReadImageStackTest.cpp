#include "simplnx/UnitTest/ReaderGeometryTest.hpp"

#include <algorithm>
#include <catch2/catch.hpp>

#include "NXImageProcessing/Filters/ReadImageFilter.hpp"
#include "NXImageProcessing/Filters/ReadImageStackFilter.hpp"
#include "NXImageProcessing/NXImageProcessing_test_dirs.hpp"

#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Common/Uuid.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/DataStructure/IDataStore.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Filter/Arguments.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/CropGeometryParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeneratedFileListParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/ImageIO/ImageIOEnums.hpp"
#include "simplnx/Utilities/ImageIO/ImageIOFactory.hpp"
#include "simplnx/Utilities/ImageIO/ImageMetadata.hpp"

#include <tiffio.h>

#include <any>
#include <array>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <system_error>
#include <vector>

using namespace nx::core;
using namespace nx::core::unit_test;

namespace fs = std::filesystem;

namespace
{
// The read-image-stack test re-uses the ImageStack data from the ITKImageProcessing plugin source
// tree. See the note in WriteImageTest.cpp for why we reach across plugin boundaries here.
const std::string k_ImageStackDir = std::string(unit_test::k_SimplnxSourceDIr.view()) + "/src/Plugins/NXImageProcessing/data/ImageStack";
const DataPath k_ImageGeomPath = {{"ImageGeometry"}};
const DataPath k_ImageDataPath = k_ImageGeomPath.createChildPath(ImageGeom::k_CellAttributeMatrixName).createChildPath("ImageData");
// The image_flip_test_images directory lives inside the import_image_stack_test_v3 archive
// alongside the main exemplar file. The k_ImageFlipStackDir path below resolves to
// .../TestFiles/import_image_stack_test_v3/image_flip_test_images.
const std::string k_FlippedImageStackSubDirName = "image_flip_test_images";
const DataPath k_XGeneratedImageGeomPath = DataPath({"xGeneratedImageGeom"});
const DataPath k_YGeneratedImageGeomPath = DataPath({"yGeneratedImageGeom"});
const DataPath k_XFlipImageGeomPath = DataPath({"xFlipImageGeom"});
const DataPath k_YFlipImageGeomPath = DataPath({"yFlipImageGeom"});
const std::string k_ImageDataName = "ImageData";
const ChoicesParameter::ValueType k_NoImageTransform = 0;
const ChoicesParameter::ValueType k_FlipAboutXAxis = 1;
const ChoicesParameter::ValueType k_FlipAboutYAxis = 2;
const fs::path k_ImageFlipStackDir = fs::path(fmt::format("{}/import_image_stack_test_v3/{}", unit_test::k_TestFilesDir, k_FlippedImageStackSubDirName));

// Exemplar Array Paths
const DataPath k_XFlippedImageDataPath = k_XFlipImageGeomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(::k_ImageDataName);
const DataPath k_YFlippedImageDataPath = k_YFlipImageGeomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(::k_ImageDataName);

void ExecuteImportImageStackXY(DataStructure& dataStructure, const std::string& filePrefix)
{
  unit_test::LoadPlugins();

  // Define Shared parameters
  const std::vector<float32> origin = {0.0f, 0.0f, 0.0f};
  const std::vector<float32> spacing = {1.0f, 1.0f, 1.0f};
  GeneratedFileListParameter::ValueType fileListInfo;

  // Set File list for reads
  {
    fileListInfo.input_path = k_ImageFlipStackDir.string();
    fileListInfo.start_index = 1;
    fileListInfo.end_index = 1;
    fileListInfo.increment_index = 1;
    fileListInfo.file_extension = ".tiff";
    fileListInfo.file_prefix = filePrefix;
    fileListInfo.file_suffix = "";
    fileListInfo.padding_digits = 1;
    fileListInfo.ordering = GeneratedFileListParameter::OrderingType::LowToHigh;
  }

  // Run generated X flip
  {
    ReadImageStackFilter filter;
    Arguments args;

    args.insertOrAssign(ReadImageStackFilter::k_Origin_Key, std::make_any<std::vector<float32>>(origin));
    args.insertOrAssign(ReadImageStackFilter::k_Spacing_Key, std::make_any<std::vector<float32>>(spacing));
    args.insertOrAssign(ReadImageStackFilter::k_InputFileListInfo_Key, std::make_any<GeneratedFileListParameter::ValueType>(fileListInfo));
    args.insertOrAssign(ReadImageStackFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(::k_XGeneratedImageGeomPath));
    args.insertOrAssign(ReadImageStackFilter::k_ImageTransformChoice_Key, std::make_any<ChoicesParameter::ValueType>(::k_FlipAboutXAxis));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
  }

  // Run generated Y flip
  {
    ReadImageStackFilter filter;
    Arguments args;

    args.insertOrAssign(ReadImageStackFilter::k_Origin_Key, std::make_any<std::vector<float32>>(origin));
    args.insertOrAssign(ReadImageStackFilter::k_Spacing_Key, std::make_any<std::vector<float32>>(spacing));
    args.insertOrAssign(ReadImageStackFilter::k_InputFileListInfo_Key, std::make_any<GeneratedFileListParameter::ValueType>(fileListInfo));
    args.insertOrAssign(ReadImageStackFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(::k_YGeneratedImageGeomPath));
    args.insertOrAssign(ReadImageStackFilter::k_ImageTransformChoice_Key, std::make_any<ChoicesParameter::ValueType>(::k_FlipAboutYAxis));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
  }
}

void ReadInFlippedXYExemplars(DataStructure& dataStructure, const std::string& filePrefix)
{
  {
    ReadImageFilter filter;
    Arguments args;

    fs::path filePath = k_ImageFlipStackDir / (filePrefix + "flip_x.tiff");
    args.insertOrAssign(ReadImageFilter::k_FileName_Key, filePath);
    args.insertOrAssign(ReadImageFilter::k_ImageGeometryPath_Key, ::k_XFlipImageGeomPath);
    args.insertOrAssign(ReadImageFilter::k_ImageDataArrayPath_Key, static_cast<DataObjectNameParameter::ValueType>(::k_ImageDataName));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
  }
  {
    ReadImageFilter filter;
    Arguments args;

    fs::path filePath = k_ImageFlipStackDir / (filePrefix + "flip_y.tiff");
    args.insertOrAssign(ReadImageFilter::k_FileName_Key, filePath);
    args.insertOrAssign(ReadImageFilter::k_ImageGeometryPath_Key, ::k_YFlipImageGeomPath);
    args.insertOrAssign(ReadImageFilter::k_ImageDataArrayPath_Key, static_cast<DataObjectNameParameter::ValueType>(::k_ImageDataName));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
  }
}

void CompareXYFlippedGeometries(DataStructure& dataStructure)
{
  unit_test::CompareImageGeometry(dataStructure, ::k_XFlipImageGeomPath, k_XGeneratedImageGeomPath);
  unit_test::CompareImageGeometry(dataStructure, ::k_YFlipImageGeomPath, k_YGeneratedImageGeomPath);

  // Processed
  DataPath kXGeneratedImageDataPath = k_XGeneratedImageGeomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(::k_ImageDataName);
  DataPath kYGeneratedImageDataPath = k_YGeneratedImageGeomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(::k_ImageDataName);
  const auto& xGeneratedImageData = dataStructure.getDataRefAs<UInt8ArrayType>(kXGeneratedImageDataPath);
  const auto& yGeneratedImageData = dataStructure.getDataRefAs<UInt8ArrayType>(kYGeneratedImageDataPath);

  // Exemplar
  const auto& xFlippedImageData = dataStructure.getDataRefAs<UInt8ArrayType>(k_XFlippedImageDataPath);
  const auto& yFlippedImageData = dataStructure.getDataRefAs<UInt8ArrayType>(k_YFlippedImageDataPath);

  unit_test::CompareDataArrays<uint8_t>(xGeneratedImageData, xFlippedImageData);
  unit_test::CompareDataArrays<uint8_t>(yGeneratedImageData, yFlippedImageData);
}

// Test data paths
const std::string k_TestDataDirName = "import_image_stack_test_v3";
const fs::path k_TestDataDir = fs::path(unit_test::k_TestFilesDir.view()) / k_TestDataDirName;
const fs::path k_InputImagesDir = k_TestDataDir / "input_images";
const fs::path k_ExemplarFile = k_TestDataDir / "import_image_stack_test_v3.dream3d";

// Standard test parameters
const std::string k_FilePrefix = "200x200_";
const std::string k_FileExtension = ".tif";

// Cropping boundaries (crop to the colored square: 50:150 in X/Y, all Z)
const SizeVec2Type k_VoxelCropX = {50, 150};
const SizeVec2Type k_VoxelCropY = {50, 150};
const SizeVec2Type k_VoxelCropZ = {0, 1};

const FloatVec2Type k_PhysicalCropX = {50.0f, 150.0f};
const FloatVec2Type k_PhysicalCropY = {50.0f, 150.0f};
const FloatVec2Type k_PhysicalCropZ = {0.0f, 1.0f};

// Resampling/flip/timing constants
const ChoicesParameter::ValueType k_NoResample = 0;
const ChoicesParameter::ValueType k_ScalingFactor = 1;
const ChoicesParameter::ValueType k_ExactDimensions = 2;
const ChoicesParameter::ValueType k_NoFlip = 0;
const ChoicesParameter::ValueType k_FlipX = 1;
const ChoicesParameter::ValueType k_FlipY = 2;
const ChoicesParameter::ValueType k_Preprocessed = 0;
const ChoicesParameter::ValueType k_Postprocessed = 1;

/**
 * @brief Helper to create standard file list for test images
 */
GeneratedFileListParameter::ValueType CreateStandardFileList()
{
  GeneratedFileListParameter::ValueType fileList;
  fileList.input_path = k_InputImagesDir.string();
  fileList.file_prefix = k_FilePrefix;
  fileList.file_suffix = "";
  fileList.file_extension = k_FileExtension;
  fileList.start_index = 0;
  fileList.end_index = 2;
  fileList.increment_index = 1;
  fileList.padding_digits = 1;
  fileList.ordering = GeneratedFileListParameter::OrderingType::LowToHigh;
  return fileList;
}

/**
 * @brief Helper to create cropping options
 */
CropGeometryParameter::ValueType CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum type, bool cropX, bool cropY, bool cropZ)
{
  CropGeometryParameter::ValueType crop;
  crop.type = type;
  crop.crop_x = cropX;
  crop.crop_y = cropY;
  crop.crop_z = cropZ;

  if(type == CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume)
  {
    crop.x_bound_voxels = k_VoxelCropX;
    crop.y_bound_voxels = k_VoxelCropY;
    crop.z_bound_voxels = k_VoxelCropZ;
  }
  else if(type == CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume)
  {
    crop.x_bound_physical = k_PhysicalCropX;
    crop.y_bound_physical = k_PhysicalCropY;
    crop.z_bound_physical = k_PhysicalCropZ;
  }

  return crop;
}

/**
 * @brief Execute filter with standard parameters + custom overrides
 */
Result<> ExecuteImportImageStack(DataStructure& dataStructure, const DataPath& outputGeomPath, const CropGeometryParameter::ValueType& cropOptions = {},
                                 ChoicesParameter::ValueType resampleMode = k_NoResample, float32 scalingFactor = 100.0f, const VectorUInt64ParameterType::ValueType& exactDims = {200, 200},
                                 ChoicesParameter::ValueType flipMode = k_NoFlip, bool convertToGrayscale = false, bool changeOrigin = false, const std::vector<float32>& origin = {0.0, 0.0, 0.0},
                                 bool changeSpacing = false, const std::vector<float32>& spacing = {1.0, 1.0, 1.0}, ChoicesParameter::ValueType originSpacingTiming = k_Postprocessed)
{
  ReadImageStackFilter filter;
  Arguments args;

  auto fileList = CreateStandardFileList();

  args.insertOrAssign(ReadImageStackFilter::k_InputFileListInfo_Key, fileList);
  args.insertOrAssign(ReadImageStackFilter::k_ImageGeometryPath_Key, outputGeomPath);
  args.insertOrAssign(ReadImageStackFilter::k_CroppingOptions_Key, cropOptions);
  args.insertOrAssign(ReadImageStackFilter::k_ResampleImagesChoice_Key, resampleMode);
  args.insertOrAssign(ReadImageStackFilter::k_ImageTransformChoice_Key, flipMode);
  args.insertOrAssign(ReadImageStackFilter::k_ConvertToGrayScale_Key, convertToGrayscale);
  args.insertOrAssign(ReadImageStackFilter::k_ChangeOrigin_Key, changeOrigin);
  args.insertOrAssign(ReadImageStackFilter::k_Origin_Key, origin);
  args.insertOrAssign(ReadImageStackFilter::k_ChangeSpacing_Key, changeSpacing);
  args.insertOrAssign(ReadImageStackFilter::k_Spacing_Key, spacing);
  args.insertOrAssign(ReadImageStackFilter::k_OriginSpacingProcessing_Key, originSpacingTiming);

  if(resampleMode == k_ScalingFactor)
  {
    args.insertOrAssign(ReadImageStackFilter::k_Scaling_Key, scalingFactor);
  }
  else if(resampleMode == k_ExactDimensions)
  {
    args.insertOrAssign(ReadImageStackFilter::k_ExactXYDimensions_Key, exactDims);
  }

  auto preflightResult = filter.preflight(dataStructure, args);
  if(preflightResult.output_actions.invalid())
  {
    return ConvertResult(std::move(preflightResult.output_actions));
  }

  auto executeResult = filter.execute(dataStructure, args);
  return executeResult.result;
}

// Compare against the full-resolution reference for this crop and color mode. The exact ratio of
// source to output pixel widths gives an integer oracle for the source pixel containing each center.
void CheckResampledStack(const UInt8ArrayType& source, const UInt8ArrayType& output, usize stepNumerator, usize stepDenominator, bool flipAboutX)
{
  const auto src = source.getTupleShape();
  const auto dest = output.getTupleShape();
  REQUIRE(src.size() == 3);
  REQUIRE(dest.size() == 3);
  REQUIRE(src[0] == dest[0]);
  REQUIRE(source.getComponentShape() == output.getComponentShape());
  const usize components = source.getNumberOfComponents();
  const auto sourcePixel = [=](usize pixel) { return ((2 * pixel + 1) * stepNumerator) / (2 * stepDenominator); };
  REQUIRE(sourcePixel(dest[1] - 1) < src[1]);
  REQUIRE(sourcePixel(dest[2] - 1) < src[2]);
  for(usize z = 0; z < dest[0]; ++z)
  {
    for(usize y = 0; y < dest[1]; ++y)
    {
      const usize sourceY = sourcePixel(flipAboutX ? dest[1] - 1 - y : y);
      for(usize x = 0; x < dest[2]; ++x)
      {
        const usize in = ((z * src[1] + sourceY) * src[2] + sourcePixel(x)) * components;
        const usize out = ((z * dest[1] + y) * dest[2] + x) * components;
        for(usize component = 0; component < components; ++component)
        {
          const auto expected = source[in + component];
          const auto actual = output[out + component];
          if(actual != expected)
          {
            CAPTURE(x, y, z, component);
            REQUIRE(actual == expected);
          }
        }
      }
    }
  }
}

/**
 * @brief Verify expected geometry dimensions
 */
void VerifyGeometryDimensions(const DataStructure& dataStructure, const DataPath& geomPath, usize expectedX, usize expectedY, usize expectedZ)
{
  const auto* geomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  REQUIRE(geomPtr != nullptr);

  SizeVec3Type dims = geomPtr->getDimensions();
  REQUIRE(dims[0] == expectedX);
  REQUIRE(dims[1] == expectedY);
  REQUIRE(dims[2] == expectedZ);
}

/**
 * @brief Verify origin and spacing
 */
void VerifyOriginSpacing(const DataStructure& dataStructure, const DataPath& geomPath, const FloatVec3Type& expectedOrigin, const FloatVec3Type& expectedSpacing)
{
  const auto* geomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  REQUIRE(geomPtr != nullptr);

  FloatVec3Type origin = geomPtr->getOrigin();
  FloatVec3Type spacing = geomPtr->getSpacing();

  REQUIRE(origin[0] == Approx(expectedOrigin[0]));
  REQUIRE(origin[1] == Approx(expectedOrigin[1]));
  REQUIRE(origin[2] == Approx(expectedOrigin[2]));

  REQUIRE(spacing[0] == Approx(expectedSpacing[0]));
  REQUIRE(spacing[1] == Approx(expectedSpacing[1]));
  REQUIRE(spacing[2] == Approx(expectedSpacing[2]));
}

} // namespace

TEST_CASE("NXImageProcessing::ReadImageStackFilter: NoInput", "[NXImageProcessing][ReadImageStackFilter]")
{
  ReadImageStackFilter filter;
  DataStructure dataStructure;
  Arguments args;

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter: NoImageGeometry", "[NXImageProcessing][ReadImageStackFilter]")
{
  ReadImageStackFilter filter;
  DataStructure dataStructure;
  Arguments args;

  GeneratedFileListParameter::ValueType fileListInfo;

  fileListInfo.input_path = k_ImageStackDir;

  args.insertOrAssign(ReadImageStackFilter::k_InputFileListInfo_Key, std::make_any<GeneratedFileListParameter::ValueType>(fileListInfo));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter: NoFiles", "[NXImageProcessing][ReadImageStackFilter]")
{
  ReadImageStackFilter filter;
  DataStructure dataStructure;
  Arguments args;

  GeneratedFileListParameter::ValueType fileListInfo;
  fileListInfo.input_path = "doesNotExist.ghost";
  fileListInfo.start_index = 75;
  fileListInfo.end_index = 77;
  fileListInfo.file_extension = "dcm";
  fileListInfo.file_prefix = "Image";
  fileListInfo.file_suffix = "";
  fileListInfo.padding_digits = 4;

  args.insertOrAssign(ReadImageStackFilter::k_InputFileListInfo_Key, std::make_any<GeneratedFileListParameter::ValueType>(fileListInfo));
  args.insertOrAssign(ReadImageStackFilter::k_Origin_Key, std::make_any<std::vector<float32>>(3));
  args.insertOrAssign(ReadImageStackFilter::k_Spacing_Key, std::make_any<std::vector<float32>>(3));
  args.insertOrAssign(ReadImageStackFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(k_ImageGeomPath));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter: FileDoesNotExist", "[NXImageProcessing][ReadImageStackFilter]")
{
  ReadImageStackFilter filter;
  DataStructure dataStructure;
  Arguments args;

  GeneratedFileListParameter::ValueType fileListInfo;
  fileListInfo.input_path = k_ImageStackDir;
  fileListInfo.start_index = 75;
  fileListInfo.end_index = 79;
  fileListInfo.file_extension = "dcm";
  fileListInfo.file_prefix = "Image";
  fileListInfo.file_suffix = "";
  fileListInfo.padding_digits = 4;

  args.insertOrAssign(ReadImageStackFilter::k_InputFileListInfo_Key, std::make_any<GeneratedFileListParameter::ValueType>(fileListInfo));
  args.insertOrAssign(ReadImageStackFilter::k_Origin_Key, std::make_any<std::vector<float32>>(3));
  args.insertOrAssign(ReadImageStackFilter::k_Spacing_Key, std::make_any<std::vector<float32>>(3));
  args.insertOrAssign(ReadImageStackFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(k_ImageGeomPath));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter: CompareImage", "[NXImageProcessing][ReadImageStackFilter]")
{
  unit_test::LoadPlugins();

  ReadImageStackFilter filter;
  DataStructure dataStructure;
  Arguments args;

  GeneratedFileListParameter::ValueType fileListInfo;
  fileListInfo.input_path = k_ImageStackDir;
  fileListInfo.start_index = 11;
  fileListInfo.end_index = 13;
  fileListInfo.increment_index = 1;
  fileListInfo.file_extension = ".tif";
  fileListInfo.file_prefix = "slice_";
  fileListInfo.file_suffix = "";
  fileListInfo.padding_digits = 2;
  fileListInfo.ordering = GeneratedFileListParameter::OrderingType::LowToHigh;

  std::vector<float32> origin = {1.0f, 4.0f, 8.0f};
  std::vector<float32> spacing = {0.3f, 0.2f, 0.9f};

  args.insertOrAssign(ReadImageStackFilter::k_InputFileListInfo_Key, std::make_any<GeneratedFileListParameter::ValueType>(fileListInfo));
  args.insertOrAssign(ReadImageStackFilter::k_ChangeOrigin_Key, true);
  args.insertOrAssign(ReadImageStackFilter::k_Origin_Key, std::make_any<std::vector<float32>>(origin));
  args.insertOrAssign(ReadImageStackFilter::k_ChangeSpacing_Key, true);
  args.insertOrAssign(ReadImageStackFilter::k_Spacing_Key, std::make_any<std::vector<float32>>(spacing));
  args.insertOrAssign(ReadImageStackFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(k_ImageGeomPath));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  const auto* imageGeomPtr = dataStructure.getDataAs<ImageGeom>(k_ImageGeomPath);
  REQUIRE(imageGeomPtr != nullptr);

  SizeVec3Type imageDims = imageGeomPtr->getDimensions();
  FloatVec3Type imageOrigin = imageGeomPtr->getOrigin();
  FloatVec3Type imageSpacing = imageGeomPtr->getSpacing();

  std::array<usize, 3> dims = {524, 390, 3};

  REQUIRE(imageDims[0] == dims[0]);
  REQUIRE(imageDims[1] == dims[1]);
  REQUIRE(imageDims[2] == dims[2]);

  REQUIRE(imageOrigin[0] == Approx(origin[0]));
  REQUIRE(imageOrigin[1] == Approx(origin[1]));
  REQUIRE(imageOrigin[2] == Approx(origin[2]));

  REQUIRE(imageSpacing[0] == Approx(spacing[0]));
  REQUIRE(imageSpacing[1] == Approx(spacing[1]));
  REQUIRE(imageSpacing[2] == Approx(spacing[2]));

  const auto* imageDataPtr = dataStructure.getDataAs<UInt8ArrayType>(k_ImageDataPath);
  REQUIRE(imageDataPtr != nullptr);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter: Flipped Image Even-Even X/Y", "[NXImageProcessing][ReadImageStackFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  const std::string filePrefix = "image_flip_even_even_";

  DataStructure dataStructure;

  // Generate XY Image Geometries with ReadImageStackFilter
  ::ExecuteImportImageStackXY(dataStructure, filePrefix);

  // Read in exemplars
  ::ReadInFlippedXYExemplars(dataStructure, filePrefix);

#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fmt::format("{}/even_even_import_image_stack_test.dream3d", unit_test::k_BinaryTestOutputDir));
#endif

  // Compare against exemplars
  ::CompareXYFlippedGeometries(dataStructure);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter: Flipped Image Even-Odd X/Y", "[NXImageProcessing][ReadImageStackFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  const std::string filePrefix = "image_flip_even_odd_";

  DataStructure dataStructure;

  // Generate XY Image Geometries with ReadImageStackFilter
  ::ExecuteImportImageStackXY(dataStructure, filePrefix);

  // Read in exemplars
  ::ReadInFlippedXYExemplars(dataStructure, filePrefix);

#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fmt::format("{}/even_odd_import_image_stack_test.dream3d", unit_test::k_BinaryTestOutputDir));
#endif

  // Compare against exemplars
  ::CompareXYFlippedGeometries(dataStructure);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter: Flipped Image Odd-Even X/Y", "[NXImageProcessing][ReadImageStackFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  const std::string filePrefix = "image_flip_odd_even_";

  DataStructure dataStructure;

  ::ExecuteImportImageStackXY(dataStructure, filePrefix);
  ::ReadInFlippedXYExemplars(dataStructure, filePrefix);

#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fmt::format("{}/odd_even_import_image_stack_test.dream3d", unit_test::k_BinaryTestOutputDir));
#endif

  ::CompareXYFlippedGeometries(dataStructure);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter: Flipped Image Odd-Odd X/Y", "[NXImageProcessing][ReadImageStackFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  const std::string filePrefix = "image_flip_odd_odd_";

  DataStructure dataStructure;

  ::ExecuteImportImageStackXY(dataStructure, filePrefix);
  ::ReadInFlippedXYExemplars(dataStructure, filePrefix);

#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fmt::format("{}/odd_odd_import_image_stack_test.dream3d", unit_test::k_BinaryTestOutputDir));
#endif

  ::CompareXYFlippedGeometries(dataStructure);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Baseline_NoProcessing", "[NXImageProcessing][ReadImageStackFilter][Baseline]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"Baseline_Geometry"});
  auto result = ExecuteImportImageStack(dataStructure, geomPath);

  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 200, 200, 3);
  VerifyOriginSpacing(dataStructure, geomPath, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f});

  // Compare against exemplar
  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"Baseline_Geometry"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Baseline_Geometry", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);
}

// =============================================================================
// CROPPING TESTS
// =============================================================================

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Crop_Voxel_XOnly", "[NXImageProcessing][ReadImageStackFilter][Cropping]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"Crop_Voxel_X"});
  auto cropOptions = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume, true, false, false);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, cropOptions);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 101, 200, 3);

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"Crop_Voxel_X"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Crop_Voxel_X", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Crop_Voxel_YOnly", "[NXImageProcessing][ReadImageStackFilter][Cropping]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"Crop_Voxel_Y"});
  auto cropOptions = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume, false, true, false);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, cropOptions);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 200, 101, 3);

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"Crop_Voxel_Y"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Crop_Voxel_Y", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Crop_Voxel_ZOnly", "[NXImageProcessing][ReadImageStackFilter][Cropping]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"Crop_Voxel_Z"});
  auto cropOptions = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume, false, false, true);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, cropOptions);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 200, 200, 2);

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"Crop_Voxel_Z"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Crop_Voxel_Z", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Crop_Voxel_XY", "[NXImageProcessing][ReadImageStackFilter][Cropping]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"Crop_Voxel_XY"});
  auto cropOptions = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume, true, true, false);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, cropOptions);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 101, 101, 3);

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"Crop_Voxel_XY"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Crop_Voxel_XY", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Crop_Voxel_XYZ", "[NXImageProcessing][ReadImageStackFilter][Cropping]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"Crop_Voxel_XYZ"});
  auto cropOptions = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume, true, true, true);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, cropOptions);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 101, 101, 2);

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"Crop_Voxel_XYZ"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Crop_Voxel_XYZ", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Crop_Physical_XY", "[NXImageProcessing][ReadImageStackFilter][Cropping]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"Crop_Physical_XY"});
  auto cropOptions = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume, true, true, false);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, cropOptions);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 101, 101, 3);

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"Crop_Physical_XY"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Crop_Physical_XY", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Crop_Physical_Z", "[NXImageProcessing][ReadImageStackFilter][Cropping]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"Crop_Physical_Z"});
  auto cropOptions = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume, false, false, true);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, cropOptions);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 200, 200, 2);

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"Crop_Physical_Z"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Crop_Physical_Z", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);
}

// =============================================================================
// RESAMPLING TESTS
// =============================================================================

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Resample_ScalingFactor", "[NXImageProcessing][ReadImageStackFilter][Resampling]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"Resample_Scaling50"});
  auto noCrop = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::NoCropping, false, false, false);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, noCrop, k_ScalingFactor, 50.0f);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 100, 100, 3);

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"Resample_Scaling_50"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Baseline_Geometry", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  CheckResampledStack(exemplarArray, generatedArray, 2, 1, false);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Resample_ExactDimensions", "[NXImageProcessing][ReadImageStackFilter][Resampling]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"Resample_Exact128x128"});
  auto noCrop = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::NoCropping, false, false, false);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, noCrop, k_ExactDimensions, 100.0f, {128, 128});
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 128, 128, 3);

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"Resample_Exact_128x128"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Baseline_Geometry", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  CheckResampledStack(exemplarArray, generatedArray, 200, 128, false);
}

// =============================================================================
// GRAYSCALE TESTS
// =============================================================================

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Grayscale_Conversion", "[NXImageProcessing][ReadImageStackFilter][Grayscale]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"Grayscale"});
  auto noCrop = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::NoCropping, false, false, false);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, noCrop, k_NoResample, 100.0f, {200, 200}, k_NoFlip, true);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 200, 200, 3);

  DataPath grayscalePath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(grayscalePath));

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"Grayscale_Conversion"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Grayscale_Conversion", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter: normalizes grayscale weights", "[NXImageProcessing][ReadImageStackFilter][Grayscale]")
{
  const bool cancelAfterFirstImage = GENERATE(false, true);
  const fs::path dir = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "GrayClippingStack";
  fs::create_directories(dir);
  for(usize index = 0; index < 2; index++)
  {
    const fs::path path = dir / fmt::format("slice{}.png", index);
    auto io = CreateImageIO(path);
    SIMPLNX_RESULT_REQUIRE_VALID(io);
    ImageMetadata metadata;
    metadata.width = 3;
    metadata.height = 2;
    metadata.num_components = 3;
    metadata.data_type = DataType::uint8;
    const std::vector<uint8_t> pixels = {200, 100, 0, 200, 100, 0, 200, 100, 0, 200, 100, 0, 200, 100, 0, 200, 100, 0};
    auto writeResult = io.value()->writePixelData(path, pixels, metadata);
    SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  }

  GeneratedFileListParameter::ValueType files;
  files.input_path = dir.string();
  files.file_prefix = "slice";
  files.file_extension = ".png";
  files.start_index = 0;
  files.end_index = 1;
  files.increment_index = 1;
  files.padding_digits = 1;
  files.ordering = GeneratedFileListParameter::OrderingType::LowToHigh;

  ReadImageStackFilter filter;
  DataStructure dataStructure;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ReadImageStackFilter::k_InputFileListInfo_Key, files);
  args.insertOrAssign(ReadImageStackFilter::k_ImageGeometryPath_Key, DataPath({"Stack"}));
  args.insertOrAssign(ReadImageStackFilter::k_CellDataName_Key, std::string("Cells"));
  args.insertOrAssign(ReadImageStackFilter::k_ImageDataArrayPath_Key, std::string("Image"));
  args.insertOrAssign(ReadImageStackFilter::k_ConvertToGrayScale_Key, true);
  args.insertOrAssign(ReadImageStackFilter::k_ColorWeights_Key, std::vector<float32>{2.0F, 7.0F, 1.0F});
  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  CHECK(std::ranges::any_of(preflight.output_values, [](const auto& value) { return value.name == "Normalized Color Weighting"; }));

  SECTION("All-zero weights fail when conversion is enabled")
  {
    args.insertOrAssign(ReadImageStackFilter::k_ColorWeights_Key, std::vector<float32>{0.0F, 0.0F, 0.0F});
    auto zeroPreflight = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(zeroPreflight.output_actions);
    CHECK(zeroPreflight.output_actions.errors().front().code == -10715);
    return;
  }
  SECTION("All-zero weights are ignored when conversion is disabled")
  {
    args.insertOrAssign(ReadImageStackFilter::k_ConvertToGrayScale_Key, false);
    args.insertOrAssign(ReadImageStackFilter::k_ColorWeights_Key, std::vector<float32>{0.0F, 0.0F, 0.0F});
    auto disabledPreflight = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(disabledPreflight.output_actions);
    CHECK(std::ranges::none_of(disabledPreflight.output_values, [](const auto& value) { return value.name == "Normalized Color Weighting"; }));
    return;
  }
  SECTION("Default weights do not add a normalization value")
  {
    args.insertOrAssign(ReadImageStackFilter::k_ColorWeights_Key, std::vector<float32>{0.2125F, 0.7154F, 0.0721F});
    auto defaultPreflight = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(defaultPreflight.output_actions);
    CHECK(std::ranges::none_of(defaultPreflight.output_values, [](const auto& value) { return value.name == "Normalized Color Weighting"; }));
    return;
  }
  SECTION("Conversion uses the normalized values")
  {
    std::atomic_bool cancel = false;
    usize arraysStarted = 0;
    IFilter::MessageHandler handler{[&](const IFilter::Message& message) {
      if(cancelAfterFirstImage && message.message.starts_with("Converting data") && ++arraysStarted == 2)
      {
        cancel = true;
      }
    }};
    auto execution = filter.execute(dataStructure, args, nullptr, handler, cancel);
    if(cancelAfterFirstImage)
    {
      SIMPLNX_RESULT_REQUIRE_INVALID(execution.result);
      REQUIRE(execution.result.errors().size() == 1);
      CHECK(execution.result.errors()[0].code == -1);
      CHECK(execution.result.warnings().empty());
      return;
    }
    SIMPLNX_RESULT_REQUIRE_VALID(execution.result);
    CHECK(execution.result.warnings().empty());

    const DataPath outputPath({"Stack", "Cells", "Image"});
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt8ArrayType>(outputPath));
    const auto& gray = dataStructure.getDataRefAs<UInt8ArrayType>(outputPath);
    REQUIRE(gray.getNumberOfTuples() == 12);
    for(usize index = 0; index < gray.getNumberOfTuples(); index++)
    {
      CHECK(gray[index] == 110);
    }
  }
}

// =============================================================================
// FLIP TESTS
// =============================================================================

TEST_CASE("NXImageProcessing::ReadImageStackFilter::FlipY", "[NXImageProcessing][ReadImageStackFilter][Flip]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"FlipY_Test"});
  auto noCrop = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::NoCropping, false, false, false);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, noCrop, k_NoResample, 100.0f, {200, 200}, k_FlipY);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 200, 200, 3);

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"FlipY_Test"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"FlipY_Test", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);
}

// =============================================================================
// ORIGIN/SPACING TESTS
// =============================================================================

TEST_CASE("NXImageProcessing::ReadImageStackFilter::OriginSpacing_Preprocessed", "[NXImageProcessing][ReadImageStackFilter][OriginSpacing]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"OriginSpacing_Preprocessed"});
  auto cropOptions = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume, true, true, false);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, cropOptions, k_NoResample, 100.0f, {200, 200}, k_NoFlip, false, true, {10.0, 20.0, 30.0}, true, {2.0, 2.0, 2.0}, k_Preprocessed);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 101, 101, 3);
  VerifyOriginSpacing(dataStructure, geomPath, {110.0f, 120.0f, 30.0f}, {2.0f, 2.0f, 2.0f});

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"OriginSpacing_Preprocessed"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"OriginSpacing_Preprocessed", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::OriginSpacing_Postprocessed", "[NXImageProcessing][ReadImageStackFilter][OriginSpacing]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"OriginSpacing_Postprocessed"});
  auto cropOptions = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume, true, true, false);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, cropOptions, k_NoResample, 100.0f, {200, 200}, k_NoFlip, false, true, {10.0, 20.0, 30.0}, true, {2.0, 2.0, 2.0}, k_Postprocessed);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 101, 101, 3);
  VerifyOriginSpacing(dataStructure, geomPath, {10.0f, 20.0f, 30.0f}, {2.0f, 2.0f, 2.0f});

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"OriginSpacing_Postprocessed"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"OriginSpacing_Postprocessed", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::OriginSpacing_Preprocessed_WithZCrop", "[NXImageProcessing][ReadImageStackFilter][OriginSpacing]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"OriginSpacing_Preprocessed_WithZCrop"});
  auto cropOptions = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume, false, false, true);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, cropOptions, k_NoResample, 100.0f, {200, 200}, k_NoFlip, false, true, {10.0, 20.0, 30.0}, true, {2.0, 2.0, 2.0}, k_Preprocessed);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 200, 200, 2);
  VerifyOriginSpacing(dataStructure, geomPath, {10.0f, 20.0f, 30.0f}, {2.0f, 2.0f, 2.0f});

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"OriginSpacing_Preprocessed_WithZCrop"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"OriginSpacing_Preprocessed_WithZCrop", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::OriginSpacing_Postprocessed_WithZCrop", "[NXImageProcessing][ReadImageStackFilter][OriginSpacing]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"OriginSpacing_Postprocessed_WithZCrop"});
  auto cropOptions = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume, false, false, true);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, cropOptions, k_NoResample, 100.0f, {200, 200}, k_NoFlip, false, true, {10.0, 20.0, 30.0}, true, {2.0, 2.0, 2.0}, k_Postprocessed);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 200, 200, 2);
  VerifyOriginSpacing(dataStructure, geomPath, {10.0f, 20.0f, 30.0f}, {2.0f, 2.0f, 2.0f});

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"OriginSpacing_Postprocessed_WithZCrop"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"OriginSpacing_Postprocessed_WithZCrop", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);
}

// =============================================================================
// INTERACTION TESTS
// =============================================================================

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Interaction_Crop_Resample", "[NXImageProcessing][ReadImageStackFilter][Interaction]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"Crop_Then_Resample"});
  auto cropOptions = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume, true, true, false);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, cropOptions, k_ExactDimensions, 100, {64, 64});
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 64, 64, 3);

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"Crop_And_Resample"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Crop_Voxel_XY", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  CheckResampledStack(exemplarArray, generatedArray, 101, 64, false);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Interaction_Crop_Flip", "[NXImageProcessing][ReadImageStackFilter][Interaction]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"Crop_Then_FlipX"});
  auto cropOptions = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume, true, true, false);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, cropOptions, k_NoResample, 100.0f, {200, 200}, k_FlipX);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 101, 101, 3);

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"Crop_And_FlipX"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Crop_And_FlipX", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Interaction_Resample_Flip", "[NXImageProcessing][ReadImageStackFilter][Interaction]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"Resample_Then_FlipX"});
  auto noCrop = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::NoCropping, false, false, false);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, noCrop, k_ExactDimensions, 100.0f, {128, 128}, k_FlipX);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 128, 128, 3);

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"Resample_And_FlipX"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Baseline_Geometry", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  CheckResampledStack(exemplarArray, generatedArray, 200, 128, true);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Interaction_Crop_Grayscale", "[NXImageProcessing][ReadImageStackFilter][Interaction]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"Crop_Then_Grayscale"});
  auto cropOptions = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume, true, true, false);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, cropOptions, k_NoResample, 100.0f, {200, 200}, k_NoFlip, true);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 101, 101, 3);

  DataPath grayscalePath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(grayscalePath));

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"Crop_And_Grayscale"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Crop_And_Grayscale", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Interaction_Resample_Grayscale", "[NXImageProcessing][ReadImageStackFilter][Interaction]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"Resample_Then_Grayscale"});
  auto noCrop = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::NoCropping, false, false, false);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, noCrop, k_ExactDimensions, 100.0f, {128, 128}, k_NoFlip, true);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 128, 128, 3);

  DataPath grayscalePath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(grayscalePath));

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"Resample_And_Grayscale"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Grayscale_Conversion", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  CheckResampledStack(exemplarArray, generatedArray, 200, 128, false);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Interaction_Grayscale_Flip", "[NXImageProcessing][ReadImageStackFilter][Interaction]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"Grayscale_Then_FlipX"});
  auto noCrop = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::NoCropping, false, false, false);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, noCrop, k_NoResample, 100.0f, {200, 200}, k_FlipX, true);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 200, 200, 3);

  DataPath grayscalePath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(grayscalePath));

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"Grayscale_And_FlipX"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Grayscale_And_FlipX", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Interaction_FullPipeline", "[NXImageProcessing][ReadImageStackFilter][Interaction]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "import_image_stack_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  DataStructure dataStructure;

  const DataPath geomPath({"Full_Pipeline_Calculated"});
  auto cropOptions = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume, true, true, false);

  auto result = ExecuteImportImageStack(dataStructure, geomPath, cropOptions, k_ScalingFactor, 50.0f, {100, 100}, k_FlipX, true);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  VerifyGeometryDimensions(dataStructure, geomPath, 50, 50, 3);

  DataPath grayscalePath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(grayscalePath));

  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  const auto* generatedGeomPtr = dataStructure.getDataAs<ImageGeom>(geomPath);
  const auto* exemplarGeomPtr = exemplarDS.getDataAs<ImageGeom>(DataPath({"Full_Pipeline"}));
  unit_test::CompareImageGeometry(exemplarGeomPtr, generatedGeomPtr);

  DataPath generatedDataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Crop_And_Grayscale", constants::k_CellDataWithSpaces, k_ImageDataName});
  const auto& generatedArray = dataStructure.getDataRefAs<UInt8ArrayType>(generatedDataPath);
  const auto& exemplarArray = exemplarDS.getDataRefAs<UInt8ArrayType>(exemplarDataPath);
  CheckResampledStack(exemplarArray, generatedArray, 2, 1, true);
}

// =============================================================================
// MULTI-PAGE INPUT TESTS
// =============================================================================

namespace
{
// Directory for the synthesized multi-page TIFF inputs (created at runtime, no committed binaries).
fs::path MultiPageStackOutputDir()
{
  fs::path dir = fs::path(std::string(unit_test::k_BinaryTestOutputDir.view())) / "ReadImageStackMultiPage";
  fs::create_directories(dir);
  return dir;
}

// Writes an N-page uint8_t (single-component) TIFF. pagePixels[p] is row-major (top-to-bottom),
// size == width*height. Mirrors the libtiff synthesis idiom used in ReadImageTest.cpp/ImageIOTest.cpp.
void WriteMultiPageTiff(const fs::path& path, uint32_t width, uint32_t height, const std::vector<std::vector<uint8_t>>& pagePixels, std::optional<double> xResolution = {})
{
  TIFF* tifPtr = TIFFOpen(path.string().c_str(), "w");
  REQUIRE(tifPtr != nullptr);
  for(const auto& pixels : pagePixels)
  {
    REQUIRE(pixels.size() == static_cast<size_t>(width) * height);
    // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
    REQUIRE(TIFFSetField(tifPtr, TIFFTAG_IMAGEWIDTH, width) != 0);
    REQUIRE(TIFFSetField(tifPtr, TIFFTAG_IMAGELENGTH, height) != 0);
    // NOLINTEND(cppcoreguidelines-pro-type-vararg)
    if(xResolution.has_value())
    {
      // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
      REQUIRE(TIFFSetField(tifPtr, TIFFTAG_XRESOLUTION, *xResolution) != 0);
    }
    // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
    REQUIRE(TIFFSetField(tifPtr, TIFFTAG_SAMPLESPERPIXEL, static_cast<uint16_t>(1)) != 0);
    REQUIRE(TIFFSetField(tifPtr, TIFFTAG_BITSPERSAMPLE, 8) != 0);
    REQUIRE(TIFFSetField(tifPtr, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT) != 0);
    REQUIRE(TIFFSetField(tifPtr, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT) != 0);
    REQUIRE(TIFFSetField(tifPtr, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) != 0);
    REQUIRE(TIFFSetField(tifPtr, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK) != 0);
    REQUIRE(TIFFSetField(tifPtr, TIFFTAG_ROWSPERSTRIP, TIFFDefaultStripSize(tifPtr, 0)) != 0);
    // NOLINTEND(cppcoreguidelines-pro-type-vararg)
    for(uint32_t row = 0; row < height; ++row)
    {
      // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast) TIFFWriteScanline takes void* for these read-only input pixels.
      REQUIRE(TIFFWriteScanline(tifPtr, const_cast<uint8_t*>(pixels.data() + static_cast<size_t>(row) * width), row, 0) >= 0);
    }
    REQUIRE(TIFFWriteDirectory(tifPtr) != 0);
  }
  TIFFClose(tifPtr);
}

enum class NestedImageStackResampling : nx::core::uint8
{
  Scale50,
  ExactDimensions,
  Scale100
};

void CheckNestedImageStack(NestedImageStackResampling resampling, const SizeVec3Type& expectedDimensions, bool requireDiskStore)
{
  constexpr nx::core::uint32 k_Width = 4;
  constexpr nx::core::uint32 k_Height = 6;
  constexpr usize k_InputSliceSize = static_cast<usize>(k_Width) * k_Height;
  constexpr std::array<nx::core::uint8, 2> k_SliceValues = {17, 203};
  const fs::path inputDir = fs::path(unit_test::k_BinaryTestOutputDir.view()) / ("NestedReadImageStack-" + Uuid::GenerateV4().str());
  REQUIRE(fs::create_directories(inputDir));
  const std::array<fs::path, 2> inputFiles = {inputDir / "slice_0.tif", inputDir / "slice_1.tif"};
  const auto removeInputs = MakeScopeGuard([&inputDir, &inputFiles]() noexcept {
    std::error_code error;
    for(const auto& path : inputFiles)
    {
      fs::remove(path, error);
    }
    fs::remove(inputDir, error);
  });
  for(usize slice = 0; slice < k_SliceValues.size(); ++slice)
  {
    WriteMultiPageTiff(inputFiles.at(slice), k_Width, k_Height, {std::vector<nx::core::uint8>(k_InputSliceSize, k_SliceValues.at(slice))});
  }

  const DataPath geometryPath({"Stack Parent", "Stack"});
  const DataPath rootDecoyPath({"Stack"});
  const std::string cellDataName = "Stack Cells";
  const std::string imageArrayName = "Stack Values";
  const DataPath imagePath = geometryPath.createChildPath(cellDataName).createChildPath(imageArrayName);
  DataStructure dataStructure;
  REQUIRE((DataGroup::Create(dataStructure, "Stack Parent") != nullptr));
  auto* decoyPtr = DataGroup::Create(dataStructure, "Stack");
  REQUIRE((decoyPtr != nullptr));
  auto* decoyChildPtr = DataGroup::Create(dataStructure, "Keep Me", decoyPtr->getId());
  REQUIRE((decoyChildPtr != nullptr));
  const auto decoyId = decoyPtr->getId();
  const auto decoyChildId = decoyChildPtr->getId();

  GeneratedFileListParameter::ValueType fileList;
  fileList.input_path = inputDir.string();
  fileList.file_prefix = "slice_";
  fileList.file_suffix = "";
  fileList.file_extension = ".tif";
  fileList.start_index = 0;
  fileList.end_index = 1;
  fileList.increment_index = 1;
  fileList.padding_digits = 1;
  fileList.ordering = GeneratedFileListParameter::OrderingType::LowToHigh;

  const ReadImageStackFilter filter;
  const ChoicesParameter::ValueType resampleMode = resampling == NestedImageStackResampling::ExactDimensions ? 2 : 1;
  const float32 scaling = resampling == NestedImageStackResampling::Scale50 ? 50.0F : 100.0F;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ReadImageStackFilter::k_InputFileListInfo_Key, std::make_any<GeneratedFileListParameter::ValueType>(fileList));
  args.insertOrAssign(ReadImageStackFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(geometryPath));
  args.insertOrAssign(ReadImageStackFilter::k_CellDataName_Key, std::make_any<std::string>(cellDataName));
  args.insertOrAssign(ReadImageStackFilter::k_ImageDataArrayPath_Key, std::make_any<std::string>(imageArrayName));
  args.insertOrAssign(ReadImageStackFilter::k_ResampleImagesChoice_Key, std::make_any<ChoicesParameter::ValueType>(resampleMode));
  args.insertOrAssign(ReadImageStackFilter::k_Scaling_Key, std::make_any<float32>(scaling));
  args.insertOrAssign(ReadImageStackFilter::k_ExactXYDimensions_Key, std::make_any<VectorUInt64ParameterType::ValueType>(std::vector<nx::core::uint64>{3, 2}));
  const auto preflightResult = filter.preflight(dataStructure, args);
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-do-while) -- The project assertion macro uses a do-while wrapper.
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto executeResult = filter.execute(dataStructure, args);
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-do-while) -- The project assertion macro uses a do-while wrapper.
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto& geometry = unit_test::GetRequiredData<ImageGeom>(dataStructure, geometryPath);
  const auto& image = unit_test::GetRequiredData<UInt8ArrayType>(dataStructure, imagePath);
  REQUIRE((geometry.getDimensions() == expectedDimensions));
  REQUIRE((image.getTupleShape() == ShapeType{2, expectedDimensions[1], expectedDimensions[0]}));
  REQUIRE((image.getNumberOfComponents() == 1));
  if(requireDiskStore)
  {
    unit_test::RequireDiskBackedStore(image);
  }
  else
  {
    REQUIRE((image.getIDataStoreRef().getStoreType() == IDataStore::StoreType::InMemory));
  }

  // A constant slice retains its value under resampling, independently of interpolation details.
  const usize sliceSize = expectedDimensions[0] * expectedDimensions[1];
  for(usize slice = 0; slice < k_SliceValues.size(); ++slice)
  {
    for(usize pixel = 0; pixel < sliceSize; ++pixel)
    {
      CAPTURE(slice, pixel);
      CHECK((image[(slice * sliceSize) + pixel] == k_SliceValues.at(slice)));
    }
  }
  CHECK((dataStructure.getDataAs<ImageGeom>(rootDecoyPath) == nullptr));
  CHECK_FALSE(dataStructure.containsData(DataPath({"Stack_resampled"})));
  CHECK_FALSE(dataStructure.containsData(geometryPath.replaceName("Stack_resampled")));
  const auto& decoy = unit_test::GetRequiredData<DataGroup>(dataStructure, rootDecoyPath);
  const auto& decoyChild = unit_test::GetRequiredData<DataGroup>(dataStructure, rootDecoyPath.createChildPath("Keep Me"));
  CHECK((decoy.getId() == decoyId));
  CHECK((decoyChild.getId() == decoyChildId));
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace

TEST_CASE("NXImageProcessing::ReadImageStackFilter: nested resampling preserves output path", "[NXImageProcessing][ReadImageStackFilter][NestedPaths]")
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 1);
  SECTION("50 percent scaling")
  {
    CheckNestedImageStack(NestedImageStackResampling::Scale50, {2, 3, 2}, false);
  }
  SECTION("Exact dimensions")
  {
    CheckNestedImageStack(NestedImageStackResampling::ExactDimensions, {3, 2, 2}, false);
  }
  SECTION("100 percent scaling")
  {
    CheckNestedImageStack(NestedImageStackResampling::Scale100, {4, 6, 2}, false);
  }
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter: nested resampling preserves output path with real OOC stores", "[NXImageProcessing][ReadImageStackFilter][NestedPaths][.OocStoreContract]")
{
  REQUIRE(data_store_utilities::GetIOCollection().hasDataStoreCreationFunction("HDF5-OOC"));
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceOutOfCore, 1);
  SECTION("50 percent scaling")
  {
    CheckNestedImageStack(NestedImageStackResampling::Scale50, {2, 3, 2}, true);
  }
  SECTION("Exact dimensions")
  {
    CheckNestedImageStack(NestedImageStackResampling::ExactDimensions, {3, 2, 2}, true);
  }
  SECTION("100 percent scaling")
  {
    CheckNestedImageStack(NestedImageStackResampling::Scale100, {4, 6, 2}, true);
  }
}

// Stacks a list of multi-page TIFFs. Legacy ITKImportImageStack behavior (and the expected NX behavior)
// is: Z == number of FILES, each slice is the FIRST page of the corresponding file, and pages past the
// first are dropped with a diagnostic warning. This guards against the naive "read every page" behavior
// that would make Z == the sum of all pages and waste IO/memory on large multi-page stacks.
TEST_CASE("NXImageProcessing::ReadImageStackFilter::MultiPage_FirstPagePerFile", "[NXImageProcessing][ReadImageStackFilter]")
{
  unit_test::LoadPlugins();

  constexpr uint32_t k_Width = 5;
  constexpr uint32_t k_Height = 4;
  constexpr usize k_NumFiles = 3;
  constexpr usize k_PagesPerFile = 3;
  constexpr usize k_SliceElems = static_cast<usize>(k_Width) * k_Height; // 20

  // pixel(file f, page p, index i) = f*10 + p*100 + i (all < 256). First page (p == 0) of file f is
  // therefore f*10 + i, and every later page differs, so reading the wrong page fails the comparison.
  const fs::path inputDir = MultiPageStackOutputDir();
  for(usize f = 0; f < k_NumFiles; ++f)
  {
    std::vector<std::vector<uint8_t>> pagePixels(k_PagesPerFile, std::vector<uint8_t>(k_SliceElems));
    for(usize p = 0; p < k_PagesPerFile; ++p)
    {
      for(usize i = 0; i < k_SliceElems; ++i)
      {
        pagePixels[p][i] = static_cast<uint8_t>(f * 10 + p * 100 + i);
      }
    }
    WriteMultiPageTiff(inputDir / fmt::format("multipage_{}.tif", f), k_Width, k_Height, pagePixels);
  }

  GeneratedFileListParameter::ValueType fileList;
  fileList.input_path = inputDir.string();
  fileList.file_prefix = "multipage_";
  fileList.file_suffix = "";
  fileList.file_extension = ".tif";
  fileList.start_index = 0;
  fileList.end_index = k_NumFiles - 1;
  fileList.increment_index = 1;
  fileList.padding_digits = 1;
  fileList.ordering = GeneratedFileListParameter::OrderingType::LowToHigh;

  const DataPath geomPath({"MultiPage_Stack"});

  ReadImageStackFilter filter;
  DataStructure dataStructure;
  Arguments args;
  args.insertOrAssign(ReadImageStackFilter::k_InputFileListInfo_Key, std::make_any<GeneratedFileListParameter::ValueType>(fileList));
  args.insertOrAssign(ReadImageStackFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(geomPath));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  // (a) Z equals the number of FILES, not the summed page count (which would be numFiles*pagesPerFile).
  VerifyGeometryDimensions(dataStructure, geomPath, k_Width, k_Height, k_NumFiles);

  // (b) Each slice equals the FIRST page of the corresponding file.
  const DataPath dataPath = geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName);
  const auto& store = dataStructure.getDataRefAs<UInt8ArrayType>(dataPath).getDataStoreRef();
  REQUIRE(store.getNumberOfTuples() == k_SliceElems * k_NumFiles);
  for(usize f = 0; f < k_NumFiles; ++f)
  {
    for(usize i = 0; i < k_SliceElems; ++i)
    {
      REQUIRE(store.getValue(f * k_SliceElems + i) == static_cast<uint8_t>(f * 10 + i));
    }
  }

  // (c) The execute result carries the multi-page diagnostic warning (one per multi-page file).
  const auto& warnings = executeResult.result.warnings();
  const bool hasMultiPageWarning = std::ranges::any_of(warnings, [](const Warning& w) { return w.message.find("reading only the first page") != std::string::npos; });
  REQUIRE(hasMultiPageWarning);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::MixedSliceDataTypes", "[NXImageProcessing][ReadImageStackFilter]")
{
  const bool firstSliceIsUint16 = GENERATE(false, true);
  CAPTURE(firstSliceIsUint16);
  const fs::path inputDir = fs::path(std::string(unit_test::k_BinaryTestOutputDir.view())) / "ReadImageStackMixedSliceDataTypes";
  fs::create_directories(inputDir);
  for(usize slice = 0; slice < 2; ++slice)
  {
    const fs::path path = inputDir / fmt::format("slice_{}.tif", slice);
    if((slice == 0) == firstSliceIsUint16)
    {
      TIFF* tifPtr = TIFFOpen(path.string().c_str(), "w");
      REQUIRE(tifPtr != nullptr);
      // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
      REQUIRE(TIFFSetField(tifPtr, TIFFTAG_IMAGEWIDTH, 2) != 0);
      REQUIRE(TIFFSetField(tifPtr, TIFFTAG_IMAGELENGTH, 2) != 0);
      REQUIRE(TIFFSetField(tifPtr, TIFFTAG_SAMPLESPERPIXEL, 1) != 0);
      REQUIRE(TIFFSetField(tifPtr, TIFFTAG_BITSPERSAMPLE, 16) != 0);
      REQUIRE(TIFFSetField(tifPtr, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT) != 0);
      REQUIRE(TIFFSetField(tifPtr, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT) != 0);
      REQUIRE(TIFFSetField(tifPtr, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) != 0);
      REQUIRE(TIFFSetField(tifPtr, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK) != 0);
      // NOLINTEND(cppcoreguidelines-pro-type-vararg)
      std::vector<uint16_t> pixels = {1000, 1000, 1000, 1000};
      REQUIRE(TIFFWriteScanline(tifPtr, pixels.data(), 0, 0) >= 0);
      REQUIRE(TIFFWriteScanline(tifPtr, pixels.data() + 2, 1, 0) >= 0);
      TIFFClose(tifPtr);
    }
    else
    {
      WriteMultiPageTiff(path, 2, 2, {{10, 10, 10, 10}});
    }
  }

  GeneratedFileListParameter::ValueType fileList;
  fileList.input_path = inputDir.string();
  fileList.file_prefix = "slice_";
  fileList.file_suffix = "";
  fileList.file_extension = ".tif";
  fileList.start_index = 0;
  fileList.end_index = 1;
  fileList.increment_index = 1;
  fileList.padding_digits = 1;
  fileList.ordering = GeneratedFileListParameter::OrderingType::LowToHigh;

  ReadImageStackFilter filter;
  DataStructure dataStructure;
  Arguments args;
  args.insertOrAssign(ReadImageStackFilter::k_InputFileListInfo_Key, std::make_any<GeneratedFileListParameter::ValueType>(fileList));
  args.insertOrAssign(ReadImageStackFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(k_ImageGeomPath));

  SECTION("Reject mismatched slice data types")
  {
    // With conversion disabled, uint8 and uint16 cannot share a typed stack array.
    // Preflight reads only file 0. Execute must report the mismatched slice without throwing.
    DataStructure preflightDs;
    IFilter::PreflightResult preflightResult;
    REQUIRE_NOTHROW(preflightResult = filter.preflight(preflightDs, args));
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    IFilter::ExecuteResult executeResult;
    REQUIRE_NOTHROW(executeResult = filter.execute(dataStructure, args));
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    const auto& sliceError = executeResult.result.errors().front();
    CAPTURE(sliceError.code, sliceError.message);
    CHECK(sliceError.code == -23534);
    CHECK(sliceError.message.find("slice_1.tif") != std::string::npos);
    CHECK(sliceError.message.find("uint8") != std::string::npos);
    CHECK(sliceError.message.find("uint16") != std::string::npos);
  }

  SECTION("Preflight does not read later slice headers")
  {
    // An existing file with an invalid TIFF header distinguishes header I/O from file-list checks.
    {
      std::ofstream invalidSlice(inputDir / "slice_1.tif", std::ios::binary | std::ios::trunc);
      REQUIRE(invalidSlice.is_open());
      invalidSlice << "not a TIFF";
      REQUIRE(invalidSlice.good());
    }
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  }

  SECTION("Explicit conversion permits mixed types")
  {
    args.insertOrAssign(ReadImageStackFilter::k_ChangeDataType_Key, true);
    args.insertOrAssign(ReadImageStackFilter::k_ImageDataType_Key, std::make_any<ChoicesParameter::ValueType>(1));
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    const auto& store = dataStructure.getDataRefAs<UInt16ArrayType>(k_ImageDataPath).getDataStoreRef();
    REQUIRE(store.getNumberOfTuples() == 8);
    // Read Image's normalized conversion gives 10 * (65535 / 255) = 2570;
    // uint16(1000) remains 1000 when the source and destination types match.
    for(usize slice = 0; slice < 2; ++slice)
    {
      const uint16_t expected = ((slice == 0) == firstSliceIsUint16) ? 1000 : 2570;
      for(usize pixel = 0; pixel < 4; ++pixel)
      {
        REQUIRE(store[slice * 4 + pixel] == expected);
      }
    }
  }

  SECTION("Z crop excludes the mismatched slice")
  {
    auto crop = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume, false, false, true);
    crop.z_bound_voxels = {0, 0};
    args.insertOrAssign(ReadImageStackFilter::k_CroppingOptions_Key, std::make_any<CropGeometryParameter::ValueType>(crop));
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    VerifyGeometryDimensions(dataStructure, k_ImageGeomPath, 2, 2, 1);
  }
}

namespace
{
/**
 * @brief Writes four scalar slices with pixel values 10 * file index + pixel index.
 * @param name Selects a separate directory for each regression test.
 * @return Arguments that read the complete 3 by 2 by 4 stack.
 */
Arguments CreateZCropStackArgs(const std::string& name, std::optional<double> xResolution = {})
{
  const fs::path inputDir = fs::path(std::string(unit_test::k_BinaryTestOutputDir.view())) / name;
  fs::create_directories(inputDir);
  for(usize fileIdx = 0; fileIdx < 4; ++fileIdx)
  {
    std::vector<uint8_t> pixels(6);
    for(usize pixelIdx = 0; pixelIdx < pixels.size(); ++pixelIdx)
    {
      pixels[pixelIdx] = static_cast<uint8_t>(10 * fileIdx + pixelIdx);
    }
    WriteMultiPageTiff(inputDir / fmt::format("slice_{}.tif", fileIdx), 3, 2, {pixels}, xResolution);
  }

  GeneratedFileListParameter::ValueType fileList;
  fileList.input_path = inputDir.string();
  fileList.file_prefix = "slice_";
  fileList.file_suffix = "";
  fileList.file_extension = ".tif";
  fileList.start_index = 0;
  fileList.end_index = 3;
  fileList.increment_index = 1;
  fileList.padding_digits = 1;
  fileList.ordering = GeneratedFileListParameter::OrderingType::LowToHigh;

  Arguments args;
  args.insertOrAssign(ReadImageStackFilter::k_InputFileListInfo_Key, std::make_any<GeneratedFileListParameter::ValueType>(fileList));
  args.insertOrAssign(ReadImageStackFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(k_ImageGeomPath));
  return args;
}
} // namespace

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Crop_Physical_Z_NonZeroStart", "[NXImageProcessing][ReadImageStackFilter][Cropping]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure;
  ReadImageStackFilter filter;
  auto args = CreateZCropStackArgs("ReadImageStackPhysicalZNonZeroStart");
  auto crop = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume, false, false, true);
  crop.z_bound_physical = {1.0f, 2.5f};
  args.insertOrAssign(ReadImageStackFilter::k_CroppingOptions_Key, std::make_any<CropGeometryParameter::ValueType>(crop));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  VerifyGeometryDimensions(dataStructure, k_ImageGeomPath, 3, 2, 2);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt8ArrayType>(k_ImageDataPath));
  const auto& store = dataStructure.getDataRefAs<UInt8ArrayType>(k_ImageDataPath).getDataStoreRef();
  for(usize sliceIdx = 0; sliceIdx < 2; ++sliceIdx)
  {
    for(usize pixelIdx = 0; pixelIdx < 6; ++pixelIdx)
    {
      REQUIRE(store[sliceIdx * 6 + pixelIdx] == 10 * (sliceIdx + 1) + pixelIdx);
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Crop_Physical_Z_MaxAtBound", "[NXImageProcessing][ReadImageStackFilter][Cropping]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure;
  ReadImageStackFilter filter;
  auto args = CreateZCropStackArgs("ReadImageStackPhysicalZMaxAtBound");
  auto fileList = args.value<GeneratedFileListParameter::ValueType>(ReadImageStackFilter::k_InputFileListInfo_Key);
  fileList.end_index = 2;
  args.insertOrAssign(ReadImageStackFilter::k_InputFileListInfo_Key, std::make_any<GeneratedFileListParameter::ValueType>(fileList));
  const usize firstSlice = GENERATE(0, 1);
  auto crop = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume, false, false, true);
  crop.z_bound_physical = {static_cast<float32>(firstSlice), 3.0f};
  args.insertOrAssign(ReadImageStackFilter::k_CroppingOptions_Key, std::make_any<CropGeometryParameter::ValueType>(crop));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  VerifyGeometryDimensions(dataStructure, k_ImageGeomPath, 3, 2, 3 - firstSlice);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt8ArrayType>(k_ImageDataPath));
  const auto& store = dataStructure.getDataRefAs<UInt8ArrayType>(k_ImageDataPath).getDataStoreRef();
  REQUIRE(store.getNumberOfTuples() == 6 * (3 - firstSlice));
  for(usize sliceIdx = 0; sliceIdx < 3 - firstSlice; ++sliceIdx)
  {
    for(usize pixelIdx = 0; pixelIdx < 6; ++pixelIdx)
    {
      REQUIRE(store[sliceIdx * 6 + pixelIdx] == 10 * (sliceIdx + firstSlice) + pixelIdx);
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Crop_Z_ShiftsOrigin", "[NXImageProcessing][ReadImageStackFilter][Cropping]")
{
  unit_test::LoadPlugins();
  const bool useOverrides = GENERATE(false, true);
  DYNAMIC_SECTION("Spatial overrides: " << useOverrides)
  {
    DataStructure dataStructure;
    ReadImageStackFilter filter;
    auto args = CreateZCropStackArgs("ReadImageStackZShiftsOrigin");
    auto crop = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume, false, false, true);
    crop.z_bound_voxels = {1, 2};
    args.insertOrAssign(ReadImageStackFilter::k_CroppingOptions_Key, std::make_any<CropGeometryParameter::ValueType>(crop));
    args.insertOrAssign(ReadImageStackFilter::k_OriginSpacingProcessing_Key, std::make_any<ChoicesParameter::ValueType>(0));
    args.insertOrAssign(ReadImageStackFilter::k_ChangeOrigin_Key, useOverrides);
    args.insertOrAssign(ReadImageStackFilter::k_ChangeSpacing_Key, useOverrides);
    args.insertOrAssign(ReadImageStackFilter::k_Origin_Key, std::make_any<VectorFloat32ParameterType::ValueType>(std::vector<float32>{5, 6, 7}));
    args.insertOrAssign(ReadImageStackFilter::k_Spacing_Key, std::make_any<VectorFloat32ParameterType::ValueType>(std::vector<float32>{2, 3, 4}));

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    VerifyGeometryDimensions(dataStructure, k_ImageGeomPath, 3, 2, 2);
    VerifyOriginSpacing(dataStructure, k_ImageGeomPath, useOverrides ? FloatVec3Type{5, 6, 11} : FloatVec3Type{0, 0, 1}, useOverrides ? FloatVec3Type{2, 3, 4} : FloatVec3Type{1, 1, 1});
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Grayscale_ScalarInput_Rejected", "[NXImageProcessing][ReadImageStackFilter][Grayscale]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure;
  ReadImageStackFilter filter;
  auto args = CreateZCropStackArgs("ReadImageStackGrayscaleScalarInput");
  args.insertOrAssign(ReadImageStackFilter::k_ConvertToGrayScale_Key, true);

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors().front().code == -23507);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Crop_Physical_Z_UpperBound", "[NXImageProcessing][ReadImageStackFilter][Cropping]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure;
  ReadImageStackFilter filter;
  auto args = CreateZCropStackArgs("ReadImageStackPhysicalZUpperBound");
  auto crop = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume, false, false, true);
  // Four slices at Z = 7, 11, 15, 19 have an upper physical bound of 23.
  crop.z_bound_physical = {11.0f, 23.0f};
  args.insertOrAssign(ReadImageStackFilter::k_CroppingOptions_Key, std::make_any<CropGeometryParameter::ValueType>(crop));
  args.insertOrAssign(ReadImageStackFilter::k_OriginSpacingProcessing_Key, std::make_any<ChoicesParameter::ValueType>(0));
  args.insertOrAssign(ReadImageStackFilter::k_ChangeOrigin_Key, true);
  args.insertOrAssign(ReadImageStackFilter::k_ChangeSpacing_Key, true);
  args.insertOrAssign(ReadImageStackFilter::k_Origin_Key, std::make_any<VectorFloat32ParameterType::ValueType>(std::vector<float32>{0, 0, 7}));
  args.insertOrAssign(ReadImageStackFilter::k_Spacing_Key, std::make_any<VectorFloat32ParameterType::ValueType>(std::vector<float32>{1, 1, 4}));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.warnings().empty());
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  VerifyGeometryDimensions(dataStructure, k_ImageGeomPath, 3, 2, 3);
  VerifyOriginSpacing(dataStructure, k_ImageGeomPath, {0, 0, 11}, {1, 1, 4});
  const auto& store = dataStructure.getDataRefAs<UInt8ArrayType>(k_ImageDataPath).getDataStoreRef();
  for(usize sliceIdx = 0; sliceIdx < 3; ++sliceIdx)
  {
    for(usize pixelIdx = 0; pixelIdx < 6; ++pixelIdx)
    {
      REQUIRE(store[sliceIdx * 6 + pixelIdx] == 10 * (sliceIdx + 1) + pixelIdx);
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Crop_Physical_Z_Clamped", "[NXImageProcessing][ReadImageStackFilter][Cropping]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure;
  ReadImageStackFilter filter;
  auto args = CreateZCropStackArgs("ReadImageStackPhysicalZClamped");
  auto crop = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume, false, false, true);
  usize firstSlice = 0;
  usize expectedSlices = 3;
  nx::core::int32 expectedWarning = -50503;
  SECTION("Minimum below origin")
  {
    crop.z_bound_physical = {-1.0f, 2.5f};
  }
  SECTION("Maximum above upper bound")
  {
    crop.z_bound_physical = {1.0f, 5.0f};
    expectedWarning = -50565;
    firstSlice = 1;
  }
  args.insertOrAssign(ReadImageStackFilter::k_CroppingOptions_Key, std::make_any<CropGeometryParameter::ValueType>(crop));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto& warnings = preflightResult.output_actions.warnings();
  REQUIRE(std::ranges::any_of(warnings, [expectedWarning](const Warning& warning) { return warning.code == expectedWarning; }));
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  VerifyGeometryDimensions(dataStructure, k_ImageGeomPath, 3, 2, expectedSlices);
  VerifyOriginSpacing(dataStructure, k_ImageGeomPath, {0, 0, static_cast<float32>(firstSlice)}, {1, 1, 1});
  const auto& store = dataStructure.getDataRefAs<UInt8ArrayType>(k_ImageDataPath).getDataStoreRef();
  for(usize sliceIdx = 0; sliceIdx < expectedSlices; ++sliceIdx)
  {
    for(usize pixelIdx = 0; pixelIdx < 6; ++pixelIdx)
    {
      REQUIRE(store[sliceIdx * 6 + pixelIdx] == 10 * (sliceIdx + firstSlice) + pixelIdx);
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Crop_Physical_Z_NaN", "[NXImageProcessing][ReadImageStackFilter][Cropping]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure;
  ReadImageStackFilter filter;
  auto args = CreateZCropStackArgs("ReadImageStackPhysicalZNaN");
  auto crop = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume, false, false, true);
  SECTION("NaN minimum")
  {
    crop.z_bound_physical = {std::numeric_limits<float32>::quiet_NaN(), 2.5f};
  }
  SECTION("NaN maximum")
  {
    crop.z_bound_physical = {1.0f, std::numeric_limits<float32>::quiet_NaN()};
  }
  args.insertOrAssign(ReadImageStackFilter::k_CroppingOptions_Key, std::make_any<CropGeometryParameter::ValueType>(crop));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  const auto& errors = preflightResult.output_actions.errors();
  REQUIRE(std::ranges::any_of(errors, [](const Error& error) { return error.code == -23526; }));
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter::Crop_Physical_X_PreflightWarning", "[NXImageProcessing][ReadImageStackFilter][Cropping]")
{
  unit_test::LoadPlugins();
  const ChoicesParameter::ValueType resampleMode = GENERATE(0ULL, 2ULL);
  CAPTURE(resampleMode);
  DataStructure dataStructure;
  ReadImageStackFilter filter;
  auto args = CreateZCropStackArgs("ReadImageStackPhysicalXPreflightWarning");
  auto crop = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume, true, false, false);
  crop.x_bound_physical = {-1.0f, 2.0f};
  args.insertOrAssign(ReadImageStackFilter::k_CroppingOptions_Key, std::make_any<CropGeometryParameter::ValueType>(crop));
  args.insertOrAssign(ReadImageStackFilter::k_ResampleImagesChoice_Key, std::make_any<ChoicesParameter::ValueType>(resampleMode));
  args.insertOrAssign(ReadImageStackFilter::k_ExactXYDimensions_Key, std::make_any<VectorUInt64ParameterType::ValueType>(std::vector<nx::core::uint64>{3, 2}));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto& warnings = preflightResult.output_actions.warnings();
  REQUIRE(std::ranges::any_of(warnings, [](const Warning& warning) { return warning.code == -50503; }));
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter: postprocessed override rescues per-slice cropping", "[NXImageProcessing][ReadImageStackFilter]")
{
  auto args = CreateZCropStackArgs("ReadImageStackBadSpacing", 0.0);
  auto crop = CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume, true, false, false);
  crop.x_bound_physical = {2.1F, 3.9F};
  args.insertOrAssign(ReadImageStackFilter::k_CroppingOptions_Key, crop);
  args.insertOrAssign(ReadImageStackFilter::k_OriginSpacingProcessing_Key, static_cast<ChoicesParameter::ValueType>(OriginSpacingProcessing::Postprocessed));

  const ReadImageStackFilter filter;
  const auto& fileList = args.value<GeneratedFileListParameter::ValueType>(ReadImageStackFilter::k_InputFileListInfo_Key);
  unit_test::RequireBadReaderMetadata(filter, args, fileList.generate().front(), true);
  unit_test::SetReaderGeometryOverrides(args, {4, -3, 8}, {2, 3, 4});
  DataStructure dataStructure;
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  unit_test::RequireReaderGeometry(dataStructure, k_ImageGeomPath, {4, -3, 8}, {2, 3, 4});
  const auto& pixels = unit_test::GetRequiredData<UInt8ArrayType>(dataStructure, k_ImageDataPath);
  REQUIRE(pixels.getSize() == 8);
  for(usize slice = 0; slice < 4; ++slice)
  {
    CHECK(pixels[2 * slice] == 10 * slice + 1);
    CHECK(pixels[2 * slice + 1] == 10 * slice + 4);
  }
}

namespace
{
/**
 * @brief Writes two single-page scalar TIFFs for independent resampling tests.
 * @param name Selects test-owned temporary output storage.
 * @return Arguments for the 2 by 1 by 2 stack with pixels 7, 9, 11 and 13.
 */
Arguments CreateResamplingDomainStackArgs(const std::string& name)
{
  const fs::path inputDir = fs::path(std::string(unit_test::k_BinaryTestOutputDir.view())) / name;
  fs::create_directories(inputDir);
  WriteMultiPageTiff(inputDir / "stack_0.tif", 2, 1, {{7, 9}});
  WriteMultiPageTiff(inputDir / "stack_1.tif", 2, 1, {{11, 13}});
  GeneratedFileListParameter::ValueType fileList;
  fileList.input_path = inputDir.string();
  fileList.file_prefix = "stack_";
  fileList.file_suffix = "";
  fileList.file_extension = ".tif";
  fileList.start_index = 0;
  fileList.end_index = 1;
  fileList.increment_index = 1;
  fileList.padding_digits = 1;
  fileList.ordering = GeneratedFileListParameter::OrderingType::LowToHigh;
  ReadImageStackFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ReadImageStackFilter::k_InputFileListInfo_Key, fileList);
  args.insertOrAssign(ReadImageStackFilter::k_ImageGeometryPath_Key, DataPath({"Stack"}));
  args.insertOrAssign(ReadImageStackFilter::k_CellDataName_Key, std::string("Cell Data"));
  args.insertOrAssign(ReadImageStackFilter::k_ImageDataArrayPath_Key, std::string("Pixels"));
  args.insertOrAssign(ReadImageStackFilter::k_ResampleImagesChoice_Key, nx::core::uint64{0});
  args.insertOrAssign(ReadImageStackFilter::k_Scaling_Key, 100.0F);
  args.insertOrAssign(ReadImageStackFilter::k_ExactXYDimensions_Key, std::vector<nx::core::uint64>{2, 1});
  args.insertOrAssign(ReadImageStackFilter::k_ConvertToGrayScale_Key, false);
  args.insertOrAssign(ReadImageStackFilter::k_ImageTransformChoice_Key, nx::core::uint64{0});
  args.insertOrAssign(ReadImageStackFilter::k_CroppingOptions_Key, CreateCropOptions(CropGeometryParameter::CropValues::TypeEnum::NoCropping, false, false, false));
  args.insertOrAssign(ReadImageStackFilter::k_ChangeOrigin_Key, false);
  args.insertOrAssign(ReadImageStackFilter::k_ChangeSpacing_Key, false);
  args.insertOrAssign(ReadImageStackFilter::k_Origin_Key, std::vector<float32>{0, 0, 0});
  args.insertOrAssign(ReadImageStackFilter::k_Spacing_Key, std::vector<float32>{1, 1, 1});
  args.insertOrAssign(ReadImageStackFilter::k_ChangeDataType_Key, false);
  args.insertOrAssign(ReadImageStackFilter::k_ImageDataType_Key, nx::core::uint64{0});
  return args;
}
} // namespace

namespace
{
/**
 * @brief Checks the geometry and every pixel against a hand-derived stack oracle.
 * @param ds Contains the final stack.
 * @param dimensions Gives expected XYZ counts.
 * @param spacing Gives expected XYZ physical cell lengths.
 * @param expected Gives expected pixels in slice order.
 */
void CheckResamplingDomainStack(const DataStructure& ds, const SizeVec3Type& dimensions, const FloatVec3Type& spacing, const std::vector<nx::core::uint8>& expected)
{
  REQUIRE_NOTHROW(ds.getDataRefAs<ImageGeom>(DataPath({"Stack"})));
  const auto& geometry = ds.getDataRefAs<ImageGeom>(DataPath({"Stack"}));
  CHECK(geometry.getDimensions() == dimensions);
  CHECK(geometry.getSpacing() == spacing);
  CHECK(geometry.getOrigin() == FloatVec3Type{0, 0, 0});
  REQUIRE_NOTHROW(ds.getDataRefAs<UInt8ArrayType>(DataPath({"Stack", "Cell Data", "Pixels"})));
  const auto& pixels = ds.getDataRefAs<UInt8ArrayType>(DataPath({"Stack", "Cell Data", "Pixels"}));
  CHECK(pixels.getNumberOfComponents() == 1);
  REQUIRE(pixels.getNumberOfTuples() == expected.size());
  for(usize index = 0; index < expected.size(); ++index)
  {
    CHECK(pixels[index] == expected[index]);
  }
  unit_test::CheckArraysInheritTupleDims(ds);
}
} // namespace

TEST_CASE("NXImageProcessing::ReadImageStackFilter: Requested dimension boundaries", "[NXImageProcessing][ReadImageStackFilter][ResamplingParameterDomains]")
{
  DataStructure ds;
  auto args = CreateResamplingDomainStackArgs("ReadImageStackResamplingBoundaries");
  ReadImageStackFilter filter;
  args.insertOrAssign(ReadImageStackFilter::k_ResampleImagesChoice_Key, ChoicesParameter::ValueType{2});
  SECTION("Requested product overflow")
  {
    args.insertOrAssign(ReadImageStackFilter::k_ExactXYDimensions_Key, VectorUInt64ParameterType::ValueType{nx::core::uint64{1} << 63, 2});
    auto result = filter.preflight(ds, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    CHECK(result.output_actions.errors()[0].code == -86175);
    const auto& message = result.output_actions.errors()[0].message;
    CHECK(message.find("Exact 2D Dimensions (Pixels)") != std::string::npos);
    CHECK(message.find("too many cells") != std::string::npos);
    CHECK(message.find(std::to_string(nx::core::uint64{1} << 63)) != std::string::npos);
    CHECK(message.find("Y=2") != std::string::npos);
    CHECK(message.find("Z=1") != std::string::npos);
  }
  SECTION("Representable large requested dimension")
  {
    // The two slices fit. Rounding X up to 2^63 would incorrectly overflow the stack count.
    const usize count = GENERATE(usize{1} << 32, (usize{1} << 63) - 1);
    args.insertOrAssign(ReadImageStackFilter::k_ExactXYDimensions_Key, VectorUInt64ParameterType::ValueType{count, 1});
    auto result = filter.preflight(ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
    CHECK(result.output_actions.warnings().empty());
    bool found = false;
    for(const auto& action : result.output_actions.value().actions)
    {
      const auto* geometryPtr = dynamic_cast<const CreateImageGeometryAction*>(action.get());
      if(geometryPtr != nullptr && geometryPtr->path() == DataPath({"Stack_resampled"}))
      {
        CHECK(geometryPtr->dims() == std::vector<usize>{count, 1, 2});
        found = true;
      }
    }
    CHECK(found);
  }
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter: Exact resampling pixel oracle", "[NXImageProcessing][ReadImageStackFilter][ResamplingParameterDomains]")
{
  DataStructure ds;
  auto args = CreateResamplingDomainStackArgs("ReadImageStackExactPixelOracle");
  ReadImageStackFilter filter;
  const bool minimum = GENERATE(false, true);
  CAPTURE(minimum);
  args.insertOrAssign(ReadImageStackFilter::k_ResampleImagesChoice_Key, ChoicesParameter::ValueType{2});
  args.insertOrAssign(ReadImageStackFilter::k_ExactXYDimensions_Key, VectorUInt64ParameterType::ValueType{minimum ? 1ULL : 4ULL, 1});
  auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  if(minimum)
  {
    // The one output pixel per slice samples at its center, on the edge between the two input pixels, and takes the second pixel.
    CheckResamplingDomainStack(ds, {1, 1, 2}, {2, 1, 1}, {9, 13});
  }
  else
  {
    CheckResamplingDomainStack(ds, {4, 1, 2}, {0.5F, 1, 1}, {7, 7, 9, 9, 11, 11, 13, 13});
  }
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter: Rounded spacing preserves all seven columns", "[NXImageProcessing][ReadImageStackFilter][ResamplingParameterDomains]")
{
  DataStructure ds;
  auto args = CreateResamplingDomainStackArgs("ReadStackSevenColumns");
  const bool exact = GENERATE(false, true);
  CAPTURE(exact);
  args.insertOrAssign(ReadImageStackFilter::k_ResampleImagesChoice_Key, exact ? k_ExactDimensions : k_ScalingFactor);
  args.insertOrAssign(ReadImageStackFilter::k_ExactXYDimensions_Key, VectorUInt64ParameterType::ValueType{7, 1});
  args.insertOrAssign(ReadImageStackFilter::k_Scaling_Key, 350.0F);
  ReadImageStackFilter filter;
  const auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  // Scaling the single row to 3.5 rows keeps three. Each slice must retain its own values.
  const usize rows = exact ? 1 : 3;
  std::vector<nx::core::uint8> expected;
  for(const nx::core::uint8 left : std::array<nx::core::uint8, 2>{7, 11})
  {
    for(usize row = 0; row < rows; ++row)
    {
      expected.insert(expected.end(), 3, left);
      expected.insert(expected.end(), 4, static_cast<nx::core::uint8>(left + 2));
    }
  }
  CheckResamplingDomainStack(ds, {7, rows, 2}, {2.0F / 7, exact ? 1.0F : 2.0F / 7, 1}, expected);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter: Inactive resampling parameters", "[NXImageProcessing][ReadImageStackFilter][ResamplingParameterDomains]")
{
  DataStructure ds;
  auto args = CreateResamplingDomainStackArgs("ReadImageStackInactiveResampling");
  ReadImageStackFilter filter;
  const auto row = GENERATE(0, 1, 2);
  CAPTURE(row);
  args.insertOrAssign(ReadImageStackFilter::k_ResampleImagesChoice_Key, ChoicesParameter::ValueType{row == 0 ? 0ULL : 1ULL});
  args.insertOrAssign(ReadImageStackFilter::k_ExactXYDimensions_Key, row == 2 ? VectorUInt64ParameterType::ValueType{0, 0} : VectorUInt64ParameterType::ValueType{});
  args.insertOrAssign(ReadImageStackFilter::k_Scaling_Key, row == 0 ? std::numeric_limits<float32>::quiet_NaN() : 100.0F);
  auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  CheckResamplingDomainStack(ds, {2, 1, 2}, {1, 1, 1}, {7, 9, 11, 13});
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter: Resampling uses single-slice metadata", "[NXImageProcessing][ReadImageStackFilter][ResamplingParameterDomains]")
{
  DataStructure ds;
  auto args = CreateResamplingDomainStackArgs("ReadImageStackResamplingSliceMetadata");
  ReadImageStackFilter filter;
  constexpr float32 k_ZSpacing = 2e38F;
  args.insertOrAssign(ReadImageStackFilter::k_ChangeSpacing_Key, true);
  args.insertOrAssign(ReadImageStackFilter::k_Spacing_Key, std::vector<float32>{1, 1, k_ZSpacing});
  args.insertOrAssign(ReadImageStackFilter::k_OriginSpacingProcessing_Key, static_cast<ChoicesParameter::ValueType>(OriginSpacingProcessing::Preprocessed));
  const auto mode = GENERATE(ChoicesParameter::ValueType{1}, ChoicesParameter::ValueType{2});
  CAPTURE(mode);
  args.insertOrAssign(ReadImageStackFilter::k_ResampleImagesChoice_Key, mode);
  args.insertOrAssign(ReadImageStackFilter::k_Scaling_Key, 200.0F);
  args.insertOrAssign(ReadImageStackFilter::k_ExactXYDimensions_Key, VectorUInt64ParameterType::ValueType{4, 2});

  auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  CheckResamplingDomainStack(ds, {4, 2, 2}, {0.5F, 0.5F, k_ZSpacing}, {7, 7, 9, 9, 7, 7, 9, 9, 11, 11, 13, 13, 11, 11, 13, 13});
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter: Resampled stack product must fit", "[NXImageProcessing][ReadImageStackFilter][ResamplingParameterDomains]")
{
  DataStructure ds;
  auto args = CreateResamplingDomainStackArgs("ReadImageStackResampledProduct");
  ReadImageStackFilter filter;
  const auto mode = GENERATE(ChoicesParameter::ValueType{1}, ChoicesParameter::ValueType{2});
  CAPTURE(mode);
  args.insertOrAssign(ReadImageStackFilter::k_ResampleImagesChoice_Key, mode);
  // At 215 billion percent the 2 by 1 image gives 4.3 billion by 2.15 billion pixels. One slice fits, two overflow.
  args.insertOrAssign(ReadImageStackFilter::k_Scaling_Key, 215000000000.0F);
  args.insertOrAssign(ReadImageStackFilter::k_ExactXYDimensions_Key, VectorUInt64ParameterType::ValueType{nx::core::uint64{1} << 63, 1});

  auto preflight = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflight.output_actions);
  REQUIRE(preflight.output_actions.errors().size() == 1);
  CHECK(preflight.output_actions.errors().front().code == -86235);
  const auto& message = preflight.output_actions.errors().front().message;
  CHECK(message.find("resampled stack (X=") != std::string::npos);
  CHECK(message.find("Z=2 slices") != std::string::npos);
  CHECK(message.find(mode == 1 ? "Decrease Scaling (%)" : "Decrease Exact 2D Dimensions (Pixels)") != std::string::npos);
  CHECK(message.find(mode == 1 ? "Exact 2D Dimensions (Pixels)" : "Scaling (%)") == std::string::npos);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter: Derived spacing overflow warning uses shared terminology", "[NXImageProcessing][ReadImageStackFilter][ResamplingParameterDomains]")
{
  DataStructure ds;
  auto args = CreateResamplingDomainStackArgs("ReadImageStackDerivedSpacing");
  ReadImageStackFilter filter;
  args.insertOrAssign(ReadImageStackFilter::k_ResampleImagesChoice_Key, ChoicesParameter::ValueType{2});
  args.insertOrAssign(ReadImageStackFilter::k_ExactXYDimensions_Key, VectorUInt64ParameterType::ValueType{1, 1});
  args.insertOrAssign(ReadImageStackFilter::k_ChangeSpacing_Key, true);
  args.insertOrAssign(ReadImageStackFilter::k_Spacing_Key, std::vector<float32>{2e38F, 1, 1});
  args.insertOrAssign(ReadImageStackFilter::k_OriginSpacingProcessing_Key, static_cast<ChoicesParameter::ValueType>(OriginSpacingProcessing::Preprocessed));

  const auto preflight = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  REQUIRE(preflight.output_actions.warnings().size() == 1);
  const auto& countWarning = preflight.output_actions.warnings().front();
  CHECK(countWarning.code == -86129);
  CHECK(countWarning.message.find("output spacing") != std::string::npos);
  CHECK(countWarning.message.find("Scale Factor (percentages)") == std::string::npos);
  CHECK(countWarning.message.find("Exact Dimensions (pixels)") == std::string::npos);

  const auto execution = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(execution.result);
  REQUIRE(execution.result.errors().size() == 1);
  CHECK(execution.result.errors()[0].code == -86126);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter: Requested stack overflows even with a one-cell preview", "[NXImageProcessing][ReadImageStackFilter][ResamplingParameterDomains]")
{
  DataStructure ds;
  auto args = CreateResamplingDomainStackArgs("ReadImageStackExactProduct");
  ReadImageStackFilter filter;
  constexpr nx::core::uint64 k_HalfRange = nx::core::uint64{1} << 63;
  args.insertOrAssign(ReadImageStackFilter::k_ResampleImagesChoice_Key, ChoicesParameter::ValueType{2});
  // Keep X at one so the two input columns require an unrepresentable spacing of 4e38.
  // The requested Y count still overflows with two slices, even though preflight falls back to one cell.
  args.insertOrAssign(ReadImageStackFilter::k_ExactXYDimensions_Key, VectorUInt64ParameterType::ValueType{1, k_HalfRange});
  args.insertOrAssign(ReadImageStackFilter::k_ChangeSpacing_Key, true);
  args.insertOrAssign(ReadImageStackFilter::k_Spacing_Key, std::vector<float32>{2e38F, 1, 1});
  args.insertOrAssign(ReadImageStackFilter::k_OriginSpacingProcessing_Key, static_cast<ChoicesParameter::ValueType>(OriginSpacingProcessing::Preprocessed));
  const auto preflight = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflight.output_actions);
  REQUIRE(preflight.output_actions.errors().size() == 1);
  CHECK(preflight.output_actions.errors().front().code == -86235);
}

TEST_CASE("NXImageProcessing::ReadImageStackFilter: NRRD files give one slice each", "[NXImageProcessing][ReadImageStackFilter]")
{
  unit_test::LoadPlugins();
  const usize depth = GENERATE(usize{1}, usize{2});
  const bool cropZ = GENERATE(false, true);
  CAPTURE(depth, cropZ);

  // Voxel i of slice z in file f = 50 f + 10 z + i.
  constexpr usize k_NumFiles = 3;
  constexpr usize k_SliceSize = 6;
  const fs::path inputDir = MultiPageStackOutputDir();
  for(usize f = 0; f < k_NumFiles; f++)
  {
    std::ofstream file(inputDir / fmt::format("volume_{}.nrrd", f), std::ios::binary);
    REQUIRE(file.is_open());
    file << "NRRD0004\ntype: uint8\ndimension: 3\nsizes: 3 2 " << depth << "\nkinds: domain domain domain\nencoding: raw\n\n";
    for(usize i = 0; i < k_SliceSize * depth; i++)
    {
      file.put(static_cast<char>(50 * f + 10 * (i / k_SliceSize) + i % k_SliceSize));
    }
  }

  GeneratedFileListParameter::ValueType fileList;
  fileList.input_path = inputDir.string();
  fileList.file_prefix = "volume_";
  fileList.file_extension = ".nrrd";
  fileList.start_index = 0;
  fileList.end_index = k_NumFiles - 1;
  fileList.increment_index = 1;
  fileList.padding_digits = 1;
  fileList.ordering = GeneratedFileListParameter::OrderingType::LowToHigh;

  CropGeometryParameter::ValueType crop;
  if(cropZ)
  {
    crop.type = CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume;
    crop.crop_x = false;
    crop.crop_y = false;
    crop.z_bound_voxels = {1, 2};
  }
  const DataPath geomPath({"NRRD Stack"});
  const ReadImageStackFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ReadImageStackFilter::k_InputFileListInfo_Key, std::make_any<GeneratedFileListParameter::ValueType>(fileList));
  args.insertOrAssign(ReadImageStackFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(ReadImageStackFilter::k_CroppingOptions_Key, std::make_any<CropGeometryParameter::ValueType>(crop));
  DataStructure dataStructure;
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  const usize firstFile = cropZ ? 1 : 0;
  VerifyGeometryDimensions(dataStructure, geomPath, 3, 2, k_NumFiles - firstFile);
  const auto& voxels = dataStructure.getDataRefAs<UInt8ArrayType>(geomPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_ImageDataName));
  REQUIRE(voxels.getSize() == k_SliceSize * (k_NumFiles - firstFile));
  for(usize i = 0; i < voxels.getSize(); i++)
  {
    CAPTURE(i);
    CHECK(voxels[i] == 50 * (firstFile + i / k_SliceSize) + i % k_SliceSize);
  }
  // Each file that has more than one slice reports the slices that it drops.
  const auto dropped = std::ranges::count_if(result.result.warnings(), [](const Warning& warning) { return warning.code == -2005; });
  CHECK(dropped == (depth > 1 ? static_cast<std::ptrdiff_t>(k_NumFiles - firstFile) : 0));
}
