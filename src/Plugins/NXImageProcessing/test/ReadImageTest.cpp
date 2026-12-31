#include "simplnx/UnitTest/ReaderGeometryTest.hpp"

#include <algorithm>
#include <catch2/catch.hpp>

#include "NXImageProcessing/Filters/ReadImageFilter.hpp"
#include "NXImageProcessing/NXImageProcessing_test_dirs.hpp"
#include "NXImageProcessing/utils/NrrdUtilities.hpp"

#include "simplnx/Common/Types.hpp"
#include "simplnx/Common/Uuid.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Filter/FilterList.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/CropGeometryParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <fmt/format.h>

#include <tiffio.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <memory>
#include <numeric>
#include <system_error>
#include <type_traits>
#include <vector>

namespace fs = std::filesystem;

using namespace nx::core;
using namespace nx::core::unit_test;

namespace
{
const std::string k_TestDataDirName = "itk_image_reader_test_v3";
const fs::path k_TestDataDir = fs::path(unit_test::k_TestFilesDir.view()) / k_TestDataDirName;
const fs::path k_ExemplarFile = k_TestDataDir / "itk_image_reader_test_v3.dream3d";
const fs::path k_InputImageFile = k_TestDataDir / "200x200_0.tif";
const std::string k_ImageGeometryName = "[ImageGeometry]";
const std::string k_ImageCellDataName = "Cell Data";
const std::string k_ImageDataName = "ImageData";

// Values for ReadImageFilter::k_OriginSpacingProcessing_Key
// 0 = Preprocessed, 1 = Postprocessed
constexpr uint64_t k_Preprocessed = 0;
constexpr uint64_t k_Postprocessed = 1;

class TemporaryTiledFilterFixture
{
public:
  TemporaryTiledFilterFixture()
  : m_Path(fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ReadImageFilter_tiled_orientation.tif")
  {
    std::error_code errorCode;
    fs::remove(m_Path, errorCode);

    using TiffHandleType = std::unique_ptr<TIFF, decltype(&TIFFClose)>;
    TiffHandleType tiff(TIFFOpen(m_Path.string().c_str(), "w"), TIFFClose);
    REQUIRE(tiff != nullptr);
    // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
    REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_IMAGEWIDTH, k_Width) == 1);
    REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_IMAGELENGTH, k_Height) == 1);
    REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_BITSPERSAMPLE, 8) == 1);
    REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT) == 1);
    REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_SAMPLESPERPIXEL, 1) == 1);
    REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISWHITE) == 1);
    REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_ORIENTATION, ORIENTATION_BOTRIGHT) == 1);
    REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_TILEWIDTH, k_TileWidth) == 1);
    REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_TILELENGTH, k_TileHeight) == 1);
    REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) == 1);
    REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_COMPRESSION, COMPRESSION_NONE) == 1);
    // NOLINTEND(cppcoreguidelines-pro-type-vararg)

    std::vector<uint8_t> tile(static_cast<usize>(k_TileWidth) * k_TileHeight, 0);
    for(uint32_t tileY = 0; tileY < k_Height; tileY += k_TileHeight)
    {
      for(uint32_t tileX = 0; tileX < k_Width; tileX += k_TileWidth)
      {
        std::ranges::fill(tile, uint8_t{0});
        for(uint32_t localY = 0; localY < k_TileHeight; ++localY)
        {
          for(uint32_t localX = 0; localX < k_TileWidth; ++localX)
          {
            const uint32_t sourceX = tileX + localX;
            const uint32_t sourceY = tileY + localY;
            if(sourceX < k_Width && sourceY < k_Height)
            {
              tile[static_cast<usize>(localY) * k_TileWidth + localX] = static_cast<uint8_t>((sourceX + 3 * sourceY) % 251);
            }
          }
        }
        const ttile_t tileIndex = TIFFComputeTile(tiff.get(), tileX, tileY, 0, 0);
        const auto byteCount = static_cast<tmsize_t>(tile.size());
        REQUIRE(TIFFWriteEncodedTile(tiff.get(), tileIndex, tile.data(), byteCount) == byteCount);
      }
    }
  }

  ~TemporaryTiledFilterFixture() noexcept
  {
    std::error_code errorCode;
    fs::remove(m_Path, errorCode);
  }

  TemporaryTiledFilterFixture(const TemporaryTiledFilterFixture&) = delete;
  TemporaryTiledFilterFixture(TemporaryTiledFilterFixture&&) = delete;
  TemporaryTiledFilterFixture& operator=(const TemporaryTiledFilterFixture&) = delete;
  TemporaryTiledFilterFixture& operator=(TemporaryTiledFilterFixture&&) = delete;

  const fs::path& path() const
  {
    return m_Path;
  }

  static constexpr uint32_t k_Width = 35;
  static constexpr uint32_t k_Height = 19;
  static constexpr uint32_t k_TileWidth = 16;
  static constexpr uint32_t k_TileHeight = 16;

private:
  fs::path m_Path;
};
} // namespace

TEST_CASE("NXImageProcessing::ReadImageFilter: Tiled_Tiff_Photometric_Orientation", "[NXImageProcessing][ReadImageFilter]")
{
  TemporaryTiledFilterFixture fixture;
  unit_test::LoadPlugins();
  ReadImageFilter filter;
  DataStructure dataStructure;
  Arguments args;

  const DataPath imageGeometryPath({"Tiled Image"});
  const std::string cellDataName = "Cell Data";
  const std::string imageDataName = "Pixels";
  args.insertOrAssign(ReadImageFilter::k_FileName_Key, fixture.path());
  args.insertOrAssign(ReadImageFilter::k_LengthUnit_Key, ChoicesParameter::ValueType{27});
  args.insertOrAssign(ReadImageFilter::k_ImageGeometryPath_Key, imageGeometryPath);
  args.insertOrAssign(ReadImageFilter::k_CellDataName_Key, static_cast<DataObjectNameParameter::ValueType>(cellDataName));
  args.insertOrAssign(ReadImageFilter::k_ImageDataArrayPath_Key, static_cast<DataObjectNameParameter::ValueType>(imageDataName));
  args.insertOrAssign(ReadImageFilter::k_ChangeOrigin_Key, false);
  args.insertOrAssign(ReadImageFilter::k_ChangeSpacing_Key, false);

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  const DataPath pixelPath = imageGeometryPath.createChildPath(cellDataName).createChildPath(imageDataName);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(imageGeometryPath));
  CHECK(dataStructure.getDataRefAs<ImageGeom>(imageGeometryPath).getUnits() == IGeometry::LengthUnit::Unspecified);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt8ArrayType>(pixelPath));
  const auto& pixels = dataStructure.getDataRefAs<UInt8ArrayType>(pixelPath).getDataStoreRef();
  REQUIRE(pixels.getSize() == static_cast<usize>(TemporaryTiledFilterFixture::k_Width) * TemporaryTiledFilterFixture::k_Height);
  for(usize outputY = 0; outputY < TemporaryTiledFilterFixture::k_Height; ++outputY)
  {
    for(usize outputX = 0; outputX < TemporaryTiledFilterFixture::k_Width; ++outputX)
    {
      const usize sourceX = TemporaryTiledFilterFixture::k_Width - 1 - outputX;
      const usize sourceY = TemporaryTiledFilterFixture::k_Height - 1 - outputY;
      const uint8_t raw = static_cast<uint8_t>((sourceX + 3 * sourceY) % 251);
      REQUIRE(pixels[outputY * TemporaryTiledFilterFixture::k_Width + outputX] == static_cast<uint8_t>(255 - raw));
    }
  }
}

TEST_CASE("NXImageProcessing::ReadImageFilter: Read_Basic", "[NXImageProcessing][ReadImageFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "itk_image_reader_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  ReadImageFilter filter;
  DataStructure dataStructure;
  Arguments args;

  const DataPath inputGeometryPath({k_ImageGeometryName});

  args.insertOrAssign(ReadImageFilter::k_FileName_Key, k_InputImageFile);
  args.insertOrAssign(ReadImageFilter::k_ImageGeometryPath_Key, inputGeometryPath);
  args.insertOrAssign(ReadImageFilter::k_CellDataName_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageCellDataName));
  args.insertOrAssign(ReadImageFilter::k_ImageDataArrayPath_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageDataName));
  args.insertOrAssign(ReadImageFilter::k_ChangeOrigin_Key, false);
  args.insertOrAssign(ReadImageFilter::k_ChangeSpacing_Key, false);

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  // Compare against exemplar
  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(inputGeometryPath));
  const auto& generatedGeom = dataStructure.getDataRefAs<ImageGeom>(inputGeometryPath);
  REQUIRE_NOTHROW(exemplarDS.getDataRefAs<ImageGeom>(DataPath({"Read_Basic"})));
  const auto& exemplarGeom = exemplarDS.getDataRefAs<ImageGeom>(DataPath({"Read_Basic"}));
  unit_test::CompareImageGeometry(&exemplarGeom, &generatedGeom);

  DataPath generatedDataPath = inputGeometryPath.createChildPath(k_ImageCellDataName).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Read_Basic", constants::k_CellDataWithSpaces, k_ImageDataName});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(generatedDataPath));
  const auto& generatedArray = dataStructure.getDataRefAs<IDataArray>(generatedDataPath);
  REQUIRE_NOTHROW(exemplarDS.getDataRefAs<IDataArray>(exemplarDataPath));
  const auto& exemplarArray = exemplarDS.getDataRefAs<IDataArray>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: Override_Origin", "[NXImageProcessing][ReadImageFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "itk_image_reader_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  ReadImageFilter filter;
  DataStructure dataStructure;
  Arguments args;

  std::vector<float32> kOrigin{-32.0, -32.0, 0.0};

  const DataPath inputGeometryPath({k_ImageGeometryName});

  args.insertOrAssign(ReadImageFilter::k_FileName_Key, k_InputImageFile);
  args.insertOrAssign(ReadImageFilter::k_ImageGeometryPath_Key, inputGeometryPath);
  args.insertOrAssign(ReadImageFilter::k_CellDataName_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageCellDataName));
  args.insertOrAssign(ReadImageFilter::k_ImageDataArrayPath_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageDataName));
  args.insertOrAssign(ReadImageFilter::k_ChangeOrigin_Key, true);
  args.insertOrAssign(ReadImageFilter::k_Origin_Key, kOrigin);
  args.insertOrAssign(ReadImageFilter::k_ChangeSpacing_Key, false);

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  // Compare against exemplar
  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(inputGeometryPath));
  const auto& generatedGeom = dataStructure.getDataRefAs<ImageGeom>(inputGeometryPath);
  REQUIRE_NOTHROW(exemplarDS.getDataRefAs<ImageGeom>(DataPath({"Override_Origin"})));
  const auto& exemplarGeom = exemplarDS.getDataRefAs<ImageGeom>(DataPath({"Override_Origin"}));
  unit_test::CompareImageGeometry(&exemplarGeom, &generatedGeom);

  DataPath generatedDataPath = inputGeometryPath.createChildPath(k_ImageCellDataName).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Override_Origin", constants::k_CellDataWithSpaces, k_ImageDataName});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(generatedDataPath));
  const auto& generatedArray = dataStructure.getDataRefAs<IDataArray>(generatedDataPath);
  REQUIRE_NOTHROW(exemplarDS.getDataRefAs<IDataArray>(exemplarDataPath));
  const auto& exemplarArray = exemplarDS.getDataRefAs<IDataArray>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: Centering_Origin", "[NXImageProcessing][ReadImageFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "itk_image_reader_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  ReadImageFilter filter;
  DataStructure dataStructure;
  Arguments args;

  const DataPath inputGeometryPath({k_ImageGeometryName});

  args.insertOrAssign(ReadImageFilter::k_FileName_Key, k_InputImageFile);
  args.insertOrAssign(ReadImageFilter::k_ImageGeometryPath_Key, inputGeometryPath);
  args.insertOrAssign(ReadImageFilter::k_CellDataName_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageCellDataName));
  args.insertOrAssign(ReadImageFilter::k_ImageDataArrayPath_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageDataName));
  args.insertOrAssign(ReadImageFilter::k_ChangeOrigin_Key, true);
  args.insertOrAssign(ReadImageFilter::k_CenterOrigin_Key, true);
  args.insertOrAssign(ReadImageFilter::k_ChangeSpacing_Key, false);

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  // Compare against exemplar
  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(inputGeometryPath));
  const auto& generatedGeom = dataStructure.getDataRefAs<ImageGeom>(inputGeometryPath);
  REQUIRE_NOTHROW(exemplarDS.getDataRefAs<ImageGeom>(DataPath({"Centering_Origin"})));
  const auto& exemplarGeom = exemplarDS.getDataRefAs<ImageGeom>(DataPath({"Centering_Origin"}));
  unit_test::CompareImageGeometry(&exemplarGeom, &generatedGeom);

  DataPath generatedDataPath = inputGeometryPath.createChildPath(k_ImageCellDataName).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Centering_Origin", constants::k_CellDataWithSpaces, k_ImageDataName});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(generatedDataPath));
  const auto& generatedArray = dataStructure.getDataRefAs<IDataArray>(generatedDataPath);
  REQUIRE_NOTHROW(exemplarDS.getDataRefAs<IDataArray>(exemplarDataPath));
  const auto& exemplarArray = exemplarDS.getDataRefAs<IDataArray>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: Override_Spacing", "[NXImageProcessing][ReadImageFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "itk_image_reader_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  ReadImageFilter filter;
  DataStructure dataStructure;
  Arguments args;

  std::vector<float32> kSpacing{2.5, 3.0, 1.0};

  const DataPath inputGeometryPath({k_ImageGeometryName});

  args.insertOrAssign(ReadImageFilter::k_FileName_Key, k_InputImageFile);
  args.insertOrAssign(ReadImageFilter::k_ImageGeometryPath_Key, inputGeometryPath);
  args.insertOrAssign(ReadImageFilter::k_CellDataName_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageCellDataName));
  args.insertOrAssign(ReadImageFilter::k_ImageDataArrayPath_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageDataName));
  args.insertOrAssign(ReadImageFilter::k_ChangeOrigin_Key, false);
  args.insertOrAssign(ReadImageFilter::k_ChangeSpacing_Key, true);
  args.insertOrAssign(ReadImageFilter::k_Spacing_Key, kSpacing);

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  // Compare against exemplar
  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(inputGeometryPath));
  const auto& generatedGeom = dataStructure.getDataRefAs<ImageGeom>(inputGeometryPath);
  REQUIRE_NOTHROW(exemplarDS.getDataRefAs<ImageGeom>(DataPath({"Override_Spacing"})));
  const auto& exemplarGeom = exemplarDS.getDataRefAs<ImageGeom>(DataPath({"Override_Spacing"}));
  unit_test::CompareImageGeometry(&exemplarGeom, &generatedGeom);

  DataPath generatedDataPath = inputGeometryPath.createChildPath(k_ImageCellDataName).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Override_Spacing", constants::k_CellDataWithSpaces, k_ImageDataName});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(generatedDataPath));
  const auto& generatedArray = dataStructure.getDataRefAs<IDataArray>(generatedDataPath);
  REQUIRE_NOTHROW(exemplarDS.getDataRefAs<IDataArray>(exemplarDataPath));
  const auto& exemplarArray = exemplarDS.getDataRefAs<IDataArray>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: OriginSpacing_Preprocessed", "[NXImageProcessing][ReadImageFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "itk_image_reader_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  ReadImageFilter filter;
  DataStructure dataStructure;
  Arguments args;

  std::vector<float32> kOrigin{10.0, 20.0, 0.0};
  std::vector<float32> kSpacing{2.0, 2.0, 1.0};

  const DataPath inputGeometryPath({k_ImageGeometryName});

  auto cropOptions = CropGeometryParameter::ValueType();
  cropOptions.type = CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume;
  cropOptions.crop_x = true;
  cropOptions.crop_y = true;
  cropOptions.crop_z = false;
  cropOptions.x_bound_voxels = {50, 150};
  cropOptions.y_bound_voxels = {50, 150};

  args.insertOrAssign(ReadImageFilter::k_FileName_Key, k_InputImageFile);
  args.insertOrAssign(ReadImageFilter::k_ImageGeometryPath_Key, inputGeometryPath);
  args.insertOrAssign(ReadImageFilter::k_CellDataName_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageCellDataName));
  args.insertOrAssign(ReadImageFilter::k_ImageDataArrayPath_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageDataName));
  args.insertOrAssign(ReadImageFilter::k_ChangeOrigin_Key, true);
  args.insertOrAssign(ReadImageFilter::k_Origin_Key, kOrigin);
  args.insertOrAssign(ReadImageFilter::k_ChangeSpacing_Key, true);
  args.insertOrAssign(ReadImageFilter::k_Spacing_Key, kSpacing);
  args.insertOrAssign(ReadImageFilter::k_OriginSpacingProcessing_Key, k_Preprocessed);
  args.insertOrAssign(ReadImageFilter::k_CroppingOptions_Key, cropOptions);

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  // Compare against exemplar
  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(inputGeometryPath));
  const auto& generatedGeom = dataStructure.getDataRefAs<ImageGeom>(inputGeometryPath);
  REQUIRE_NOTHROW(exemplarDS.getDataRefAs<ImageGeom>(DataPath({"OriginSpacing_Preprocessed"})));
  const auto& exemplarGeom = exemplarDS.getDataRefAs<ImageGeom>(DataPath({"OriginSpacing_Preprocessed"}));
  unit_test::CompareImageGeometry(&exemplarGeom, &generatedGeom);

  DataPath generatedDataPath = inputGeometryPath.createChildPath(k_ImageCellDataName).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"OriginSpacing_Preprocessed", constants::k_CellDataWithSpaces, k_ImageDataName});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(generatedDataPath));
  const auto& generatedArray = dataStructure.getDataRefAs<IDataArray>(generatedDataPath);
  REQUIRE_NOTHROW(exemplarDS.getDataRefAs<IDataArray>(exemplarDataPath));
  const auto& exemplarArray = exemplarDS.getDataRefAs<IDataArray>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: OriginSpacing_Postprocessed", "[NXImageProcessing][ReadImageFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "itk_image_reader_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  ReadImageFilter filter;
  DataStructure dataStructure;
  Arguments args;

  std::vector<float32> kOrigin{10.0, 20.0, 0.0};
  std::vector<float32> kSpacing{2.0, 2.0, 1.0};

  const DataPath inputGeometryPath({k_ImageGeometryName});

  auto cropOptions = CropGeometryParameter::ValueType();
  cropOptions.type = CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume;
  cropOptions.crop_x = true;
  cropOptions.crop_y = true;
  cropOptions.crop_z = false;
  cropOptions.x_bound_voxels = {50, 150};
  cropOptions.y_bound_voxels = {50, 150};

  args.insertOrAssign(ReadImageFilter::k_FileName_Key, k_InputImageFile);
  args.insertOrAssign(ReadImageFilter::k_ImageGeometryPath_Key, inputGeometryPath);
  args.insertOrAssign(ReadImageFilter::k_CellDataName_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageCellDataName));
  args.insertOrAssign(ReadImageFilter::k_ImageDataArrayPath_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageDataName));
  args.insertOrAssign(ReadImageFilter::k_ChangeOrigin_Key, true);
  args.insertOrAssign(ReadImageFilter::k_Origin_Key, kOrigin);
  args.insertOrAssign(ReadImageFilter::k_ChangeSpacing_Key, true);
  args.insertOrAssign(ReadImageFilter::k_Spacing_Key, kSpacing);
  args.insertOrAssign(ReadImageFilter::k_OriginSpacingProcessing_Key, k_Postprocessed);
  args.insertOrAssign(ReadImageFilter::k_CroppingOptions_Key, cropOptions);

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  // Compare against exemplar
  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(inputGeometryPath));
  const auto& generatedGeom = dataStructure.getDataRefAs<ImageGeom>(inputGeometryPath);
  REQUIRE_NOTHROW(exemplarDS.getDataRefAs<ImageGeom>(DataPath({"OriginSpacing_Postprocessed"})));
  const auto& exemplarGeom = exemplarDS.getDataRefAs<ImageGeom>(DataPath({"OriginSpacing_Postprocessed"}));
  unit_test::CompareImageGeometry(&exemplarGeom, &generatedGeom);

  DataPath generatedDataPath = inputGeometryPath.createChildPath(k_ImageCellDataName).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"OriginSpacing_Postprocessed", constants::k_CellDataWithSpaces, k_ImageDataName});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(generatedDataPath));
  const auto& generatedArray = dataStructure.getDataRefAs<IDataArray>(generatedDataPath);
  REQUIRE_NOTHROW(exemplarDS.getDataRefAs<IDataArray>(exemplarDataPath));
  const auto& exemplarArray = exemplarDS.getDataRefAs<IDataArray>(exemplarDataPath);
  unit_test::CompareDataArrays<uint8_t>(exemplarArray, generatedArray);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: DataType_Conversion", "[NXImageProcessing][ReadImageFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "itk_image_reader_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  ReadImageFilter filter;
  DataStructure dataStructure;
  Arguments args;

  const DataPath inputGeometryPath({k_ImageGeometryName});

  const uint64_t kDataTypeUInt16 = 1;

  args.insertOrAssign(ReadImageFilter::k_FileName_Key, k_InputImageFile);
  args.insertOrAssign(ReadImageFilter::k_ImageGeometryPath_Key, inputGeometryPath);
  args.insertOrAssign(ReadImageFilter::k_CellDataName_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageCellDataName));
  args.insertOrAssign(ReadImageFilter::k_ImageDataArrayPath_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageDataName));
  args.insertOrAssign(ReadImageFilter::k_ChangeOrigin_Key, false);
  args.insertOrAssign(ReadImageFilter::k_ChangeSpacing_Key, false);
  args.insertOrAssign(ReadImageFilter::k_ChangeDataType_Key, true);
  args.insertOrAssign(ReadImageFilter::k_ImageDataType_Key, kDataTypeUInt16);

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  // Compare against exemplar
  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(inputGeometryPath));
  const auto& generatedGeom = dataStructure.getDataRefAs<ImageGeom>(inputGeometryPath);
  REQUIRE_NOTHROW(exemplarDS.getDataRefAs<ImageGeom>(DataPath({"DataType_Conversion"})));
  const auto& exemplarGeom = exemplarDS.getDataRefAs<ImageGeom>(DataPath({"DataType_Conversion"}));
  unit_test::CompareImageGeometry(&exemplarGeom, &generatedGeom);

  DataPath generatedDataPath = inputGeometryPath.createChildPath(k_ImageCellDataName).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"DataType_Conversion", constants::k_CellDataWithSpaces, k_ImageDataName});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(generatedDataPath));
  const auto& generatedArray = dataStructure.getDataRefAs<IDataArray>(generatedDataPath);
  REQUIRE_NOTHROW(exemplarDS.getDataRefAs<IDataArray>(exemplarDataPath));
  const auto& exemplarArray = exemplarDS.getDataRefAs<IDataArray>(exemplarDataPath);
  unit_test::CompareDataArrays<uint16_t>(exemplarArray, generatedArray);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: Interaction_Crop_DataType", "[NXImageProcessing][ReadImageFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "itk_image_reader_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  ReadImageFilter filter;
  DataStructure dataStructure;
  Arguments args;

  const DataPath inputGeometryPath({k_ImageGeometryName});

  auto cropOptions = CropGeometryParameter::ValueType();
  cropOptions.type = CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume;
  cropOptions.crop_x = true;
  cropOptions.crop_y = true;
  cropOptions.crop_z = false;
  cropOptions.x_bound_voxels = {50, 150};
  cropOptions.y_bound_voxels = {50, 150};

  const uint64_t kDataTypeUInt32 = 2;

  args.insertOrAssign(ReadImageFilter::k_FileName_Key, k_InputImageFile);
  args.insertOrAssign(ReadImageFilter::k_ImageGeometryPath_Key, inputGeometryPath);
  args.insertOrAssign(ReadImageFilter::k_CellDataName_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageCellDataName));
  args.insertOrAssign(ReadImageFilter::k_ImageDataArrayPath_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageDataName));
  args.insertOrAssign(ReadImageFilter::k_ChangeOrigin_Key, false);
  args.insertOrAssign(ReadImageFilter::k_ChangeSpacing_Key, false);
  args.insertOrAssign(ReadImageFilter::k_CroppingOptions_Key, cropOptions);
  args.insertOrAssign(ReadImageFilter::k_ChangeDataType_Key, true);
  args.insertOrAssign(ReadImageFilter::k_ImageDataType_Key, kDataTypeUInt32);

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  // Compare against exemplar
  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(inputGeometryPath));
  const auto& generatedGeom = dataStructure.getDataRefAs<ImageGeom>(inputGeometryPath);
  REQUIRE_NOTHROW(exemplarDS.getDataRefAs<ImageGeom>(DataPath({"Interaction_Crop_DataType"})));
  const auto& exemplarGeom = exemplarDS.getDataRefAs<ImageGeom>(DataPath({"Interaction_Crop_DataType"}));
  unit_test::CompareImageGeometry(&exemplarGeom, &generatedGeom);

  DataPath generatedDataPath = inputGeometryPath.createChildPath(k_ImageCellDataName).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Interaction_Crop_DataType", constants::k_CellDataWithSpaces, k_ImageDataName});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(generatedDataPath));
  const auto& generatedArray = dataStructure.getDataRefAs<IDataArray>(generatedDataPath);
  REQUIRE_NOTHROW(exemplarDS.getDataRefAs<IDataArray>(exemplarDataPath));
  const auto& exemplarArray = exemplarDS.getDataRefAs<IDataArray>(exemplarDataPath);
  unit_test::CompareDataArrays<uint32_t>(exemplarArray, generatedArray);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: Interaction_All", "[NXImageProcessing][ReadImageFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "itk_image_reader_test_v3.tar.gz", k_TestDataDirName, true, true);

  unit_test::LoadPlugins();
  ReadImageFilter filter;
  DataStructure dataStructure;
  Arguments args;

  std::vector<float32> kOrigin{5.0, 10.0, 0.0};
  std::vector<float32> kSpacing{2.0, 2.0, 1.0};
  const DataPath inputGeometryPath({k_ImageGeometryName});

  auto cropOptions = CropGeometryParameter::ValueType();
  cropOptions.type = CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume;
  cropOptions.crop_x = true;
  cropOptions.crop_y = true;
  cropOptions.crop_z = false;
  cropOptions.x_bound_voxels = {50, 150};
  cropOptions.y_bound_voxels = {50, 150};

  const uint64_t kDataTypeUInt16 = 1;

  args.insertOrAssign(ReadImageFilter::k_FileName_Key, k_InputImageFile);
  args.insertOrAssign(ReadImageFilter::k_ImageGeometryPath_Key, inputGeometryPath);
  args.insertOrAssign(ReadImageFilter::k_CellDataName_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageCellDataName));
  args.insertOrAssign(ReadImageFilter::k_ImageDataArrayPath_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageDataName));
  args.insertOrAssign(ReadImageFilter::k_ChangeOrigin_Key, true);
  args.insertOrAssign(ReadImageFilter::k_Origin_Key, kOrigin);
  args.insertOrAssign(ReadImageFilter::k_ChangeSpacing_Key, true);
  args.insertOrAssign(ReadImageFilter::k_Spacing_Key, kSpacing);
  args.insertOrAssign(ReadImageFilter::k_OriginSpacingProcessing_Key, k_Preprocessed);
  args.insertOrAssign(ReadImageFilter::k_CroppingOptions_Key, cropOptions);
  args.insertOrAssign(ReadImageFilter::k_ChangeDataType_Key, true);
  args.insertOrAssign(ReadImageFilter::k_ImageDataType_Key, kDataTypeUInt16);

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  // Compare against exemplar
  DataStructure exemplarDS = unit_test::LoadDataStructure(k_ExemplarFile);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(inputGeometryPath));
  const auto& generatedGeom = dataStructure.getDataRefAs<ImageGeom>(inputGeometryPath);
  REQUIRE_NOTHROW(exemplarDS.getDataRefAs<ImageGeom>(DataPath({"Interaction_Crop_OriginSpacing_Preprocessed_DataType"})));
  const auto& exemplarGeom = exemplarDS.getDataRefAs<ImageGeom>(DataPath({"Interaction_Crop_OriginSpacing_Preprocessed_DataType"}));
  unit_test::CompareImageGeometry(&exemplarGeom, &generatedGeom);

  DataPath generatedDataPath = inputGeometryPath.createChildPath(k_ImageCellDataName).createChildPath(k_ImageDataName);
  DataPath exemplarDataPath = DataPath({"Interaction_Crop_OriginSpacing_Preprocessed_DataType", constants::k_CellDataWithSpaces, k_ImageDataName});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(generatedDataPath));
  const auto& generatedArray = dataStructure.getDataRefAs<IDataArray>(generatedDataPath);
  REQUIRE_NOTHROW(exemplarDS.getDataRefAs<IDataArray>(exemplarDataPath));
  const auto& exemplarArray = exemplarDS.getDataRefAs<IDataArray>(exemplarDataPath);
  unit_test::CompareDataArrays<uint16_t>(exemplarArray, generatedArray);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

// -----------------------------------------------------------------------------
// Dimension-aware smoke tests: a multi-page (3D) TIFF read as a Z-stack, and a small NRRD volume
// read through the same filter. These synthesize their inputs at runtime (no committed binaries).
// -----------------------------------------------------------------------------
namespace
{
fs::path ReadImageOutputDir()
{
  fs::path dir = fs::path(std::string(nx::core::unit_test::k_BinaryTestOutputDir.view())) / "ReadImage";
  fs::create_directories(dir);
  return dir;
}

// Writes an N-page uint8_t TIFF where every page has the same width/height/1-component layout.
// pagePixels[p] is row-major (top-to-bottom), size == width*height.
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

// Writes an attached NRRD: ASCII header lines, a blank line, then raw data bytes.
void WriteNrrdRaw(const fs::path& path, const std::vector<std::string>& headerLines, const std::vector<uint8_t>& data)
{
  std::ofstream ofs(path, std::ios::binary);
  REQUIRE(ofs.is_open());
  for(const auto& line : headerLines)
  {
    ofs << line << "\n";
  }
  ofs << "\n"; // blank line terminates the header
  if(!data.empty())
  {
    ofs.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
  }
}
} // namespace

TEST_CASE("NXImageProcessing::ReadImageFilter: MultiPage_TIFF_ZStack", "[NXImageProcessing][ReadImageFilter]")
{
  unit_test::LoadPlugins();

  constexpr uint32_t k_Width = 5;
  constexpr uint32_t k_Height = 4;
  constexpr usize k_NumPages = 3;

  // Each pixel encodes its page and in-plane position so both the Z ordering and the X-fastest
  // in-plane ordering can be verified: pixel(page p, row y, col x) = p*100 + (y*width + x).
  std::vector<std::vector<uint8_t>> pagePixels(k_NumPages, std::vector<uint8_t>(static_cast<size_t>(k_Width) * k_Height));
  for(usize p = 0; p < k_NumPages; ++p)
  {
    for(size_t i = 0; i < pagePixels[p].size(); ++i)
    {
      pagePixels[p][i] = static_cast<uint8_t>(p * 100 + i);
    }
  }

  const fs::path tiffPath = ReadImageOutputDir() / "three_page_zstack.tif";
  WriteMultiPageTiff(tiffPath, k_Width, k_Height, pagePixels);

  ReadImageFilter filter;
  DataStructure dataStructure;
  Arguments args;

  const DataPath inputGeometryPath({k_ImageGeometryName});
  args.insertOrAssign(ReadImageFilter::k_FileName_Key, tiffPath);
  args.insertOrAssign(ReadImageFilter::k_ImageGeometryPath_Key, inputGeometryPath);
  args.insertOrAssign(ReadImageFilter::k_CellDataName_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageCellDataName));
  args.insertOrAssign(ReadImageFilter::k_ImageDataArrayPath_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageDataName));
  args.insertOrAssign(ReadImageFilter::k_ChangeOrigin_Key, false);
  args.insertOrAssign(ReadImageFilter::k_ChangeSpacing_Key, false);

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  const auto& geom = dataStructure.getDataRefAs<ImageGeom>(inputGeometryPath);
  REQUIRE(geom.getDimensions()[0] == k_Width);
  REQUIRE(geom.getDimensions()[1] == k_Height);
  REQUIRE(geom.getDimensions()[2] == k_NumPages);

  const DataPath arrayPath = inputGeometryPath.createChildPath(k_ImageCellDataName).createChildPath(k_ImageDataName);
  const auto& store = dataStructure.getDataRefAs<DataArray<uint8_t>>(arrayPath).getDataStoreRef();
  REQUIRE(store.getNumberOfTuples() == static_cast<usize>(k_Width) * k_Height * k_NumPages);
  for(usize z = 0; z < k_NumPages; ++z)
  {
    for(usize i = 0; i < static_cast<usize>(k_Width) * k_Height; ++i)
    {
      const usize flatIndex = z * k_Width * k_Height + i;
      REQUIRE(store.getValue(flatIndex) == pagePixels[z][i]);
    }
  }
}

TEST_CASE("NXImageProcessing::ReadImageFilter: MultiPage_TIFF_RGB_Then_Grayscale_Rejected_Before_Copy", "[NXImageProcessing][ReadImageFilter]")
{
  const bool convertData = GENERATE(false, true);
  CAPTURE(convertData);
  const fs::path tiffPath = ReadImageOutputDir() / "rgb_then_grayscale.tif";
  constexpr uint32_t k_Width = 3;
  constexpr uint32_t k_Height = 2;
  {
    std::unique_ptr<TIFF, decltype(&TIFFClose)> tiff(TIFFOpen(tiffPath.string().c_str(), "w"), TIFFClose);
    REQUIRE(tiff != nullptr);
    for(const uint16_t components : {uint16_t{3}, uint16_t{1}})
    {
      // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
      REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_IMAGEWIDTH, k_Width) == 1);
      REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_IMAGELENGTH, k_Height) == 1);
      REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_BITSPERSAMPLE, 8) == 1);
      REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT) == 1);
      REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_SAMPLESPERPIXEL, components) == 1);
      REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_PHOTOMETRIC, components == 3 ? PHOTOMETRIC_RGB : PHOTOMETRIC_MINISBLACK) == 1);
      REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT) == 1);
      REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) == 1);
      REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_COMPRESSION, COMPRESSION_NONE) == 1);
      REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_ROWSPERSTRIP, k_Height) == 1);
      // NOLINTEND(cppcoreguidelines-pro-type-vararg)
      std::vector<uint8_t> row(static_cast<usize>(k_Width) * components, components == 3 ? uint8_t{255} : uint8_t{127});
      for(uint32_t y = 0; y < k_Height; ++y)
      {
        REQUIRE(TIFFWriteScanline(tiff.get(), row.data(), y, 0) == 1);
      }
      REQUIRE(TIFFWriteDirectory(tiff.get()) == 1);
    }
  }

  const DataPath geomPath({"Mixed Pages"});
  const DataPath arrayPath = geomPath.createChildPath("Cell Data").createChildPath("Pixels");
  Arguments args;
  args.insertOrAssign(ReadImageFilter::k_FileName_Key, tiffPath);
  args.insertOrAssign(ReadImageFilter::k_ImageGeometryPath_Key, geomPath);
  args.insertOrAssign(ReadImageFilter::k_CellDataName_Key, std::string("Cell Data"));
  args.insertOrAssign(ReadImageFilter::k_ImageDataArrayPath_Key, std::string("Pixels"));
  args.insertOrAssign(ReadImageFilter::k_ChangeOrigin_Key, false);
  args.insertOrAssign(ReadImageFilter::k_ChangeSpacing_Key, false);
  args.insertOrAssign(ReadImageFilter::k_ChangeDataType_Key, convertData);
  args.insertOrAssign(ReadImageFilter::k_ImageDataType_Key, ChoicesParameter::ValueType{1});
  ReadImageFilter filter;
  DataStructure dataStructure;
  // Page 1 has 1 component and page 0 has 3, so the page-layout check rejects the file
  // before any output exists. Execute repeats the check, so no pixel is ever copied.
  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflight.output_actions);
  REQUIRE(preflight.output_actions.errors()[0].code == -50579);
  IFilter::ExecuteResult execute;
  REQUIRE_NOTHROW(execute = filter.execute(dataStructure, args));
  SIMPLNX_RESULT_REQUIRE_INVALID(execute.result);
  REQUIRE(execute.result.errors()[0].code == -50579);
  CHECK(dataStructure.getData(arrayPath) == nullptr);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: Nrrd_Scalar3D", "[NXImageProcessing][ReadImageFilter]")
{
  unit_test::LoadPlugins();

  constexpr usize k_X = 4;
  constexpr usize k_Y = 3;
  constexpr usize k_Z = 2;
  std::vector<int16_t> fileValues(k_X * k_Y * k_Z);
  for(usize i = 0; i < fileValues.size(); ++i)
  {
    fileValues[i] = static_cast<int16_t>(static_cast<int16_t>(i) - 5);
  }
  std::vector<uint8_t> rawBytes(fileValues.size() * sizeof(int16_t));
  std::memcpy(rawBytes.data(), fileValues.data(), rawBytes.size());

  const fs::path nrrdPath = ReadImageOutputDir() / "read_image_scalar3d.nrrd";
  WriteNrrdRaw(nrrdPath, {"NRRD0004", "type: short", "dimension: 3", "sizes: 4 3 2", "kinds: domain domain domain", "endian: little", "encoding: raw"}, rawBytes);

  ReadImageFilter filter;
  DataStructure dataStructure;
  Arguments args;

  const DataPath inputGeometryPath({k_ImageGeometryName});
  args.insertOrAssign(ReadImageFilter::k_FileName_Key, nrrdPath);
  args.insertOrAssign(ReadImageFilter::k_ImageGeometryPath_Key, inputGeometryPath);
  args.insertOrAssign(ReadImageFilter::k_CellDataName_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageCellDataName));
  args.insertOrAssign(ReadImageFilter::k_ImageDataArrayPath_Key, static_cast<DataObjectNameParameter::ValueType>(k_ImageDataName));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  const auto& geom = dataStructure.getDataRefAs<ImageGeom>(inputGeometryPath);
  REQUIRE(geom.getDimensions()[0] == k_X);
  REQUIRE(geom.getDimensions()[1] == k_Y);
  REQUIRE(geom.getDimensions()[2] == k_Z);

  const DataPath arrayPath = inputGeometryPath.createChildPath(k_ImageCellDataName).createChildPath(k_ImageDataName);
  const auto& store = dataStructure.getDataRefAs<DataArray<int16_t>>(arrayPath).getDataStoreRef();
  REQUIRE(store.getNumberOfTuples() == k_X * k_Y * k_Z);
  // No cropping => destination tuple order equals file order, so store[i] == fileValues[i].
  for(usize i = 0; i < fileValues.size(); ++i)
  {
    REQUIRE(store.getValue(i) == fileValues[i]);
  }
}

// =============================================================================
// NRRD filter-level cases, migrated from the retired standalone NRRD reader.
// ReadImage reads .nrrd/.nhdr through its NRRD backend: preflight builds the
// ImageGeom + Cell DataArray (incl. optional crop delegation to
// CropImageGeometryFilter + the non-axis-aligned 'space directions' warning
// -35750), and execute streams voxels through the ReadNrrdFile algorithm. These
// prove ReadImage's NRRD path == the live-ITK oracle and that its bulk-copy OOC
// path is byte-exact. (Pure header-parse / algorithm-level NRRD unit tests live
// in NrrdUtilitiesTest.cpp.)
// =============================================================================
namespace
{
template <typename T>
std::vector<uint8_t> ToBytes(const std::vector<T>& values)
{
  std::vector<uint8_t> out(values.size() * sizeof(T));
  std::memcpy(out.data(), values.data(), out.size());
  return out;
}

// Compress @p data as a gzip stream (windowBits 15+16). Used to synthesize
// `encoding: gzip` NRRD data segments in tests.
std::vector<uint8_t> GzipCompress(const std::vector<uint8_t>& data)
{
  z_stream zs{};
  REQUIRE(deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY) == Z_OK);
  std::vector<uint8_t> out(deflateBound(&zs, static_cast<uLong>(data.size())));
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast) zlib reads next_in through a legacy mutable pointer.
  zs.next_in = const_cast<Bytef*>(data.data());
  zs.avail_in = static_cast<uInt>(data.size());
  zs.next_out = out.data();
  zs.avail_out = static_cast<uInt>(out.size());
  const int rc = deflate(&zs, Z_FINISH);
  REQUIRE(rc == Z_STREAM_END);
  out.resize(zs.total_out);
  deflateEnd(&zs);
  return out;
}

// Builds a ReadImageFilter Arguments set for a NRRD input, mapping the retired NRRD reader's
// keys onto ReadImageFilter's (file_name / cropping_options / output_geometry_path /
// cell_attribute_matrix_name / image_data_array_name). Tests can add geometry overrides
// after constructing these arguments.
Arguments MakeReadImageNrrdArgs(const fs::path& inputFile, const DataPath& geomPath, const std::string& amName, const std::string& arrName,
                                const CropGeometryParameter::ValueType& crop = CropGeometryParameter::ValueType{})
{
  Arguments args;
  args.insertOrAssign(ReadImageFilter::k_FileName_Key, std::make_any<fs::path>(inputFile));
  args.insertOrAssign(ReadImageFilter::k_CroppingOptions_Key, std::make_any<CropGeometryParameter::ValueType>(crop));
  args.insertOrAssign(ReadImageFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(ReadImageFilter::k_CellDataName_Key, std::make_any<std::string>(amName));
  args.insertOrAssign(ReadImageFilter::k_ImageDataArrayPath_Key, std::make_any<std::string>(arrName));
  return args;
}

template <typename T>
void RequireNrrdArrayEquals(const DataStructure& dataStructure, const DataPath& arrPath, const std::vector<T>& expected)
{
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<DataArray<T>>(arrPath));
  const auto& store = dataStructure.getDataRefAs<DataArray<T>>(arrPath).getDataStoreRef();
  REQUIRE(store.getSize() == expected.size());
  for(usize i = 0; i < expected.size(); i++)
  {
    if(store[i] != expected[i])
    {
      UNSCOPED_INFO(fmt::format("Mismatch at index {}: expected {}, got {}", i, expected[i], store[i]));
      REQUIRE(store[i] == expected[i]);
    }
  }
}
} // namespace

TEST_CASE("NXImageProcessing::ReadImageFilter: NRRD scalar 3D round trip (raw + gzip)", "[NXImageProcessing][ReadImageFilter]")
{
  unit_test::LoadPlugins();

  const std::array<usize, 3> dims = {4, 3, 2}; // X,Y,Z
  const usize numVoxels = dims[0] * dims[1] * dims[2];
  std::vector<int16_t> voxels(numVoxels);
  for(usize i = 0; i < numVoxels; i++)
  {
    voxels[i] = static_cast<int16_t>(static_cast<int16_t>(i) - 5);
  }
  const std::vector<uint8_t> raw = ToBytes(voxels);

  const DataPath geomPath({"NRRD Image"});
  const std::string amName = "Cell Data";
  const std::string arrName = "ImageData";
  const DataPath arrPath = geomPath.createChildPath(amName).createChildPath(arrName);

  for(bool gzip : {false, true})
  {
    DYNAMIC_SECTION("encoding=" << (gzip ? "gzip" : "raw"))
    {
      const fs::path p = ReadImageOutputDir() / (gzip ? "rt_scalar.gzip.nrrd" : "rt_scalar.raw.nrrd");
      WriteNrrdRaw(p,
                   {"NRRD0004", "type: short", "dimension: 3", "space: left-posterior-superior", "sizes: 4 3 2", "space directions: (0.5,0,0) (0,0.75,0) (0,0,1.25)", "kinds: domain domain domain",
                    "endian: little", gzip ? "encoding: gzip" : "encoding: raw", "space origin: (-1,2,3.5)"},
                   gzip ? GzipCompress(raw) : raw);

      DataStructure dataStructure;
      ReadImageFilter filter;
      Arguments args = MakeReadImageNrrdArgs(p, geomPath, amName, arrName);
      args.insertOrAssign(ReadImageFilter::k_LengthUnit_Key, static_cast<ChoicesParameter::ValueType>(IGeometry::LengthUnit::Millimeter));
      const auto preflight = filter.preflight(dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
      const auto execute = filter.execute(dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(execute.result);

      const auto& geom = dataStructure.getDataRefAs<ImageGeom>(geomPath);
      CHECK(geom.getUnits() == IGeometry::LengthUnit::Millimeter);
      REQUIRE(geom.getDimensions()[0] == 4);
      REQUIRE(geom.getDimensions()[1] == 3);
      REQUIRE(geom.getDimensions()[2] == 2);
      REQUIRE(geom.getSpacing()[0] == Approx(0.5f));
      REQUIRE(geom.getOrigin()[2] == Approx(3.5f));
      RequireNrrdArrayEquals<int16_t>(dataStructure, arrPath, voxels);
      unit_test::CheckArraysInheritTupleDims(dataStructure);
    }
  }
}

TEST_CASE("NXImageProcessing::ReadImageFilter: NRRD big-endian uint16_t round trip", "[NXImageProcessing][ReadImageFilter]")
{
  unit_test::LoadPlugins();
  const std::array<usize, 3> dims = {3, 3, 2};
  const usize n = dims[0] * dims[1] * dims[2];
  std::vector<uint16_t> voxels(n);
  for(usize i = 0; i < n; i++)
  {
    voxels[i] = static_cast<uint16_t>(0x0100 + i);
  }
  // Byte-swap the payload so the file is big-endian.
  std::vector<uint16_t> swapped = voxels;
  for(auto& v : swapped)
  {
    v = nx::core::Byteswap(v);
  }
  const fs::path p = ReadImageOutputDir() / "rt_be_uint16.nrrd";
  WriteNrrdRaw(p, {"NRRD0004", "type: ushort", "dimension: 3", "sizes: 3 3 2", "kinds: domain domain domain", "endian: big", "encoding: raw"}, ToBytes(swapped));

  const DataPath geomPath({"NRRD BE"});
  const DataPath arrPath = geomPath.createChildPath("Cell Data").createChildPath("ImageData");
  DataStructure dataStructure;
  ReadImageFilter filter;
  const Arguments args = MakeReadImageNrrdArgs(p, geomPath, "Cell Data", "ImageData");
  // Bind results to locals: SIMPLNX_RESULT_REQUIRE_VALID evaluates its argument
  // multiple times, and preflight()/execute() mutate `ds` (they apply their
  // create-actions), so passing the calls inline would re-run them.
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  RequireNrrdArrayEquals<uint16_t>(dataStructure, arrPath, voxels);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: NRRD RGB (uint8_t x3) round trip", "[NXImageProcessing][ReadImageFilter]")
{
  unit_test::LoadPlugins();
  const usize x = 4;
  const usize y = 3; // 2D image, 3 components
  std::vector<uint8_t> voxels(x * y * 3);
  for(usize i = 0; i < voxels.size(); i++)
  {
    voxels[i] = static_cast<uint8_t>(i);
  }
  const fs::path p = ReadImageOutputDir() / "rt_rgb.nrrd";
  WriteNrrdRaw(p,
               {"NRRD0004", "type: unsigned char", "dimension: 3", "space dimension: 2", "sizes: 3 4 3", "space directions: none (1,0) (0,1)", "kinds: vector domain domain", "encoding: raw",
                "space origin: (0,0)"},
               voxels);

  const DataPath geomPath({"NRRD RGB"});
  const DataPath arrPath = geomPath.createChildPath("Cell Data").createChildPath("ImageData");
  DataStructure dataStructure;
  ReadImageFilter filter;
  const Arguments args = MakeReadImageNrrdArgs(p, geomPath, "Cell Data", "ImageData");
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  const auto& arr = dataStructure.getDataRefAs<DataArray<uint8_t>>(arrPath);
  REQUIRE(arr.getNumberOfComponents() == 3);
  const auto& geom = dataStructure.getDataRefAs<ImageGeom>(geomPath);
  REQUIRE(geom.getDimensions()[0] == 4);
  REQUIRE(geom.getDimensions()[1] == 3);
  REQUIRE(geom.getDimensions()[2] == 1);
  RequireNrrdArrayEquals<uint8_t>(dataStructure, arrPath, voxels);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: NRRD permuted directions emits warning -35750", "[NXImageProcessing][ReadImageFilter]")
{
  unit_test::LoadPlugins();
  const fs::path p = ReadImageOutputDir() / "rt_permuted.nrrd";
  WriteNrrdRaw(p,
               {"NRRD0004", "type: unsigned char", "dimension: 3", "space: left-posterior-superior", "sizes: 2 2 2", "space directions: (0,-2,0) (0,0,-2) (2.5,0,0)", "kinds: domain domain domain",
                "encoding: raw", "space origin: (0,0,0)"},
               std::vector<uint8_t>(8, 0));
  DataStructure dataStructure;
  ReadImageFilter filter;
  const Arguments args = MakeReadImageNrrdArgs(p, DataPath({"NRRD Perm"}), "Cell Data", "ImageData");
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  bool found = false;
  for(const auto& w : preflight.output_actions.warnings())
  {
    if(w.code == -35750)
    {
      found = true;
    }
  }
  REQUIRE(found);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: NRRD VoxelSubvolume crop", "[NXImageProcessing][ReadImageFilter]")
{
  unit_test::LoadPlugins();
  const usize x = 6;
  const usize y = 5;
  const usize z = 4;
  std::vector<uint16_t> voxels(x * y * z);
  for(usize i = 0; i < voxels.size(); i++)
  {
    voxels[i] = static_cast<uint16_t>(i);
  }
  const fs::path p = ReadImageOutputDir() / "rt_crop.nrrd";
  WriteNrrdRaw(p, {"NRRD0004", "type: ushort", "dimension: 3", "sizes: 6 5 4", "kinds: domain domain domain", "endian: little", "encoding: raw"}, ToBytes(voxels));

  CropGeometryParameter::ValueType crop;
  crop.type = CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume;
  crop.crop_x = crop.crop_y = crop.crop_z = true;
  crop.x_bound_voxels = {1, 3};
  crop.y_bound_voxels = {1, 3};
  crop.z_bound_voxels = {1, 2};

  const DataPath geomPath({"NRRD Crop"});
  const DataPath arrPath = geomPath.createChildPath("Cell Data").createChildPath("ImageData");
  DataStructure dataStructure;
  ReadImageFilter filter;
  Arguments args = MakeReadImageNrrdArgs(p, geomPath, "Cell Data", "ImageData", crop);
  // Saved pipelines encode the Unknown choice at index 28.
  args.insertOrAssign(ReadImageFilter::k_LengthUnit_Key, ChoicesParameter::ValueType{28});
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto& geom = dataStructure.getDataRefAs<ImageGeom>(geomPath);
  CHECK(geom.getUnits() == IGeometry::LengthUnit::Unknown);
  REQUIRE(geom.getDimensions()[0] == 3);
  REQUIRE(geom.getDimensions()[1] == 3);
  REQUIRE(geom.getDimensions()[2] == 2);
  std::vector<uint16_t> expected;
  for(usize dz = 0; dz < 2; dz++)
  {
    for(usize dy = 0; dy < 3; dy++)
    {
      for(usize dx = 0; dx < 3; dx++)
      {
        const usize src = (1 + dz) * y * x + (1 + dy) * x + (1 + dx);
        expected.push_back(static_cast<uint16_t>(src));
      }
    }
  }
  RequireNrrdArrayEquals<uint16_t>(dataStructure, arrPath, expected);
}

// PhysicalSubvolume crop path. This is the one place preflight (delegating to
// CropImageGeometryFilter with physical bounds) and execute (ComputeCropBounds ->
// ImageGeom::getIndex) map the physical box to voxel indices INDEPENDENTLY, so a
// 1-voxel disagreement would silently under-fill the array or trip CopyData -2034.
// Non-unit spacing + non-zero origin exercise that mapping; the chosen bounds land
// mid-voxel so both the float64 (preflight) and float32 (execute) floors agree.
TEST_CASE("NXImageProcessing::ReadImageFilter: NRRD PhysicalSubvolume crop", "[NXImageProcessing][ReadImageFilter]")
{
  unit_test::LoadPlugins();
  constexpr usize k_X = 6;
  constexpr usize k_Y = 5;
  constexpr usize k_Z = 4;
  std::vector<uint16_t> voxels(k_X * k_Y * k_Z);
  std::iota(voxels.begin(), voxels.end(), static_cast<uint16_t>(0)); // value == flat file position (X-fastest)

  // spacing {2,3,4}, origin {10,20,30} via axis-aligned space directions + space origin.
  const fs::path p = ReadImageOutputDir() / "rt_crop_physical.nrrd";
  WriteNrrdRaw(p,
               {"NRRD0004", "type: ushort", "dimension: 3", "space: left-posterior-superior", "sizes: 6 5 4", "space directions: (2,0,0) (0,3,0) (0,0,4)", "kinds: domain domain domain",
                "endian: little", "encoding: raw", "space origin: (10,20,30)"},
               ToBytes(voxels));

  // Physical box chosen so each bound floors to a voxel center-region:
  //   X: [13,17] -> voxels floor((13-10)/2)=1 .. floor((17-10)/2)=3
  //   Y: [24.5,30.5] -> floor((24.5-20)/3)=1 .. floor((30.5-20)/3)=3
  //   Z: [36,40] -> floor((36-30)/4)=1 .. floor((40-30)/4)=2
  // => voxel subrange x:1..3, y:1..3, z:1..2, i.e. dims (3,3,2).
  CropGeometryParameter::ValueType crop;
  crop.type = CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume;
  crop.crop_x = crop.crop_y = crop.crop_z = true;
  crop.x_bound_physical = {13.0f, 17.0f};
  crop.y_bound_physical = {24.5f, 30.5f};
  crop.z_bound_physical = {36.0f, 40.0f};

  const DataPath geomPath({"NRRD PhysCrop"});
  const DataPath arrPath = geomPath.createChildPath("Cell Data").createChildPath("ImageData");
  DataStructure dataStructure;
  ReadImageFilter filter;
  const Arguments args = MakeReadImageNrrdArgs(p, geomPath, "Cell Data", "ImageData", crop);
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto& geom = dataStructure.getDataRefAs<ImageGeom>(geomPath);
  REQUIRE(geom.getDimensions()[0] == 3);
  REQUIRE(geom.getDimensions()[1] == 3);
  REQUIRE(geom.getDimensions()[2] == 2);
  // Cropped origin = min-voxel corner: xMin*sp+origin = {12,23,34}.
  REQUIRE(geom.getOrigin()[0] == Approx(12.0f));
  REQUIRE(geom.getOrigin()[1] == Approx(23.0f));
  REQUIRE(geom.getOrigin()[2] == Approx(34.0f));

  std::vector<uint16_t> expected;
  for(usize dz = 1; dz <= 2; dz++)
  {
    for(usize dy = 1; dy <= 3; dy++)
    {
      for(usize dx = 1; dx <= 3; dx++)
      {
        expected.push_back(static_cast<uint16_t>((dz * k_Y + dy) * k_X + dx));
      }
    }
  }
  RequireNrrdArrayEquals<uint16_t>(dataStructure, arrPath, expected);
}

// Regression for the physical-crop preflight/execute divergence: an out-of-range physical
// box green-preflights (CropImageGeometryFilter clamps the bounds into the volume with a
// warning) but the old execute path hard-errored (ImageGeom::getIndex returns nullopt for
// an OOB coordinate). Execute now clamps identically, so preflight and execute agree.
TEST_CASE("NXImageProcessing::ReadImageFilter: NRRD PhysicalSubvolume crop clamps out-of-range bounds", "[NXImageProcessing][ReadImageFilter]")
{
  unit_test::LoadPlugins();
  constexpr usize k_X = 6;
  constexpr usize k_Y = 5;
  constexpr usize k_Z = 4;
  std::vector<uint16_t> voxels(k_X * k_Y * k_Z);
  std::iota(voxels.begin(), voxels.end(), static_cast<uint16_t>(0)); // value == flat file position (X-fastest)

  // spacing {2,3,4}, origin {10,20,30}; far corner = origin + dims*spacing = {22,35,46}.
  // LPS keeps the origin unflipped so this test isolates the crop-clamp behavior.
  const fs::path p = ReadImageOutputDir() / "rt_crop_physical_oob.nrrd";
  WriteNrrdRaw(p,
               {"NRRD0004", "type: ushort", "dimension: 3", "space: left-posterior-superior", "sizes: 6 5 4", "space directions: (2,0,0) (0,3,0) (0,0,4)", "kinds: domain domain domain",
                "endian: little", "encoding: raw", "space origin: (10,20,30)"},
               ToBytes(voxels));

  // Bounds extend far below the origin and far above the far corner on every axis, so both
  // ends clamp to the full extent -> the whole 6x5x4 volume is read.
  CropGeometryParameter::ValueType crop;
  crop.type = CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume;
  crop.crop_x = crop.crop_y = crop.crop_z = true;
  crop.x_bound_physical = {-100.0f, 1000.0f};
  crop.y_bound_physical = {-100.0f, 1000.0f};
  crop.z_bound_physical = {-100.0f, 1000.0f};

  const DataPath geomPath({"NRRD PhysCropOOB"});
  const DataPath arrPath = geomPath.createChildPath("Cell Data").createChildPath("ImageData");
  DataStructure dataStructure;
  ReadImageFilter filter;
  const Arguments args = MakeReadImageNrrdArgs(p, geomPath, "Cell Data", "ImageData", crop);
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto& geom = dataStructure.getDataRefAs<ImageGeom>(geomPath);
  REQUIRE(geom.getDimensions()[0] == k_X);
  REQUIRE(geom.getDimensions()[1] == k_Y);
  REQUIRE(geom.getDimensions()[2] == k_Z);
  RequireNrrdArrayEquals<uint16_t>(dataStructure, arrPath, voxels);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: NRRD rejects missing file and bad encoding", "[NXImageProcessing][ReadImageFilter]")
{
  unit_test::LoadPlugins();
  SECTION("missing file")
  {
    DataStructure dataStructure;
    ReadImageFilter filter;
    const Arguments args = MakeReadImageNrrdArgs(ReadImageOutputDir() / "does_not_exist_987.nrrd", DataPath({"X"}), "Cell Data", "ImageData");
    REQUIRE(filter.preflight(dataStructure, args).output_actions.invalid());
  }
  SECTION("ascii encoding")
  {
    const fs::path p = ReadImageOutputDir() / "bad_ascii.nrrd";
    WriteNrrdRaw(p, {"NRRD0004", "type: short", "dimension: 2", "sizes: 2 2", "encoding: ascii"}, {});
    DataStructure dataStructure;
    ReadImageFilter filter;
    const Arguments args = MakeReadImageNrrdArgs(p, DataPath({"X"}), "Cell Data", "ImageData");
    REQUIRE(filter.preflight(dataStructure, args).output_actions.invalid());
  }
}

// -----------------------------------------------------------------------------
// Live-ITK read-parity gate. Reads each real ITK regression .nrrd with BOTH
// ReadImageFilter (NRRD backend) AND the runtime-loaded ITKImageReaderFilter
// (fetched from the FilterList by UUID so no ITK header/link is pulled into
// NXImageProcessing) and asserts identical geometry (dims/origin/spacing/type) +
// byte-identical pixel array. Self-skips with a WARN when the ITK plugin is not
// loaded so ITK-free NXImageProcessing builds still compile and pass.
// -----------------------------------------------------------------------------
namespace
{
// The real ITK regression .nrrd files are committed under the ITKImageProcessing
// plugin source tree.
fs::path ItkJsonFiltersDir()
{
  return fs::path(std::string(nx::core::unit_test::k_SimplnxSourceDIr.view())) / "src" / "Plugins" / "NXImageProcessing" / "data" / "ItkGolden";
}

// ITKImageReaderFilter param-key STRINGS (hard-coded to avoid linking the ITK plugin).
constexpr StringLiteralType k_ItkFileName = "file_name";
constexpr StringLiteralType k_ItkGeometryPath = "output_geometry_path";
constexpr StringLiteralType k_ItkArrayName = "image_data_array_name";
constexpr StringLiteralType k_ItkCellDataName = "cell_attribute_matrix_name";
constexpr StringLiteralType k_ItkChangeOrigin = "change_origin";
constexpr StringLiteralType k_ItkChangeSpacing = "change_spacing";

template <class T>
void RequireStoresEqual(const IDataArray& a, const IDataArray& b)
{
  const auto& sa = dynamic_cast<const DataArray<T>&>(a).getDataStoreRef();
  const auto& sb = dynamic_cast<const DataArray<T>&>(b).getDataStoreRef();
  REQUIRE(sa.getSize() == sb.getSize());
  for(usize i = 0; i < sa.getSize(); i++)
  {
    if(sa[i] != sb[i])
    {
      UNSCOPED_INFO(fmt::format("byte/element mismatch at {}: ours={}, itk={}", i, sa[i], sb[i]));
      REQUIRE(sa[i] == sb[i]);
    }
  }
}

void RequireArraysIdentical(const IDataArray& ours, const IDataArray& itk)
{
  REQUIRE(ours.getDataType() == itk.getDataType());
  REQUIRE(ours.getNumberOfComponents() == itk.getNumberOfComponents());
  switch(ours.getDataType())
  {
  case DataType::int8:
    RequireStoresEqual<int8_t>(ours, itk);
    break;
  case DataType::uint8:
    RequireStoresEqual<uint8_t>(ours, itk);
    break;
  case DataType::int16:
    RequireStoresEqual<int16_t>(ours, itk);
    break;
  case DataType::uint16:
    RequireStoresEqual<uint16_t>(ours, itk);
    break;
  case DataType::int32:
    RequireStoresEqual<int32_t>(ours, itk);
    break;
  case DataType::uint32:
    RequireStoresEqual<uint32_t>(ours, itk);
    break;
  case DataType::int64:
    RequireStoresEqual<int64_t>(ours, itk);
    break;
  case DataType::uint64:
    RequireStoresEqual<uint64_t>(ours, itk);
    break;
  case DataType::float32:
    RequireStoresEqual<float32>(ours, itk);
    break;
  case DataType::float64:
    RequireStoresEqual<float64>(ours, itk);
    break;
  default:
    FAIL("unexpected DataType");
  }
}
} // namespace

// -----------------------------------------------------------------------------
// Multi-buffer gzip inflate refill. Reads a gzip-encoded NRRD whose *compressed*
// data segment exceeds nrrd::k_GzReadBufferSize (the 4 MiB compressed-input
// buffer), which forces NrrdDataReader::readBytes to refill that buffer from the
// stream at least once mid-inflate. A high-entropy / incompressible payload keeps
// the gzip stream larger than the buffer -- the exact condition that drives the
// refill branch, which the smaller round-trip tests never reach.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::ReadImageFilter: NRRD multi-buffer gzip inflate refill", "[NXImageProcessing][ReadImageFilter]")
{
  unit_test::LoadPlugins();

  // 128^3 int32_t == 8 MiB decompressed. A splitmix64-mixed fill is effectively
  // incompressible, so the gzip stream stays above the 4 MiB compressed buffer.
  constexpr usize k_X = 128;
  constexpr usize k_Y = 128;
  constexpr usize k_Z = 128;
  std::vector<int32_t> voxels(k_X * k_Y * k_Z);
  uint64_t state = 0x9E3779B97F4A7C15ULL;
  for(int& voxel : voxels)
  {
    state += 0x9E3779B97F4A7C15ULL;
    uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    z = z ^ (z >> 31);
    voxel = static_cast<int32_t>(static_cast<uint32_t>(z));
  }

  const std::vector<uint8_t> raw = ToBytes(voxels);
  const std::vector<uint8_t> compressed = GzipCompress(raw);

  // Decompressed segment exceeds 4 MiB...
  REQUIRE(raw.size() > nrrd::k_GzReadBufferSize);
  // ...and, crucially, so does the *compressed* segment, so readBytes must refill
  // its 4 MiB compressed-input buffer at least once while inflating.
  REQUIRE(compressed.size() > nrrd::k_GzReadBufferSize);

  const fs::path p = ReadImageOutputDir() / "multibuf_gzip.nrrd";
  WriteNrrdRaw(p, {"NRRD0004", "type: int", "dimension: 3", "sizes: 128 128 128", "kinds: domain domain domain", "endian: little", "encoding: gzip"}, compressed);

  const DataPath geomPath({"NRRD MultiBuf"});
  const DataPath arrPath = geomPath.createChildPath("Cell Data").createChildPath("ImageData");
  DataStructure dataStructure;
  ReadImageFilter filter;
  const Arguments args = MakeReadImageNrrdArgs(p, geomPath, "Cell Data", "ImageData");
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  RequireNrrdArrayEquals<int32_t>(dataStructure, arrPath, voxels);
}

// =============================================================================
// 3D multi-page TIFF: live-ITK read parity + out-of-core byte-match.
//
// ReadImage reads a multi-page TIFF as a 3D Z-stack (Z == subfile-aware page
// count) through its raster slice-streaming backend. The legacy ITK reader
// (ITKImageReader, UUID d72eaf98-...) reads the same file as a 3D volume too, so
// it is a valid parity oracle -- the Z==3 assertion below confirms that. These
// mirror the NRRD [itk-parity] + OOC idioms above; the input is synthesized at
// runtime (no committed binary). The OOC byte-match extends the NRRD OOC proof to
// the raster backend, showing its bulk-copy path is byte-exact on a disk-backed
// store.
// =============================================================================
namespace
{
// Writes an N-page TIFF of element type T with `numComponents` samples per pixel (contiguous /
// interleaved). Generalizes WriteMultiPageTiff (which is uint8_t, 1-component) to uint16_t and
// multi-component (RGB) stacks so the 3D parity + OOC tests can exercise those layouts.
// pagePixels[p] is row-major (top-to-bottom), X-fastest, component-interleaved;
// size == width*height*numComponents.
template <typename T>
void WriteMultiPageTiffTyped(const fs::path& path, uint32_t width, uint32_t height, uint16_t numComponents, const std::vector<std::vector<T>>& pagePixels)
{
  static_assert(std::is_same_v<T, uint8_t> || std::is_same_v<T, uint16_t>, "WriteMultiPageTiffTyped supports only uint8_t/uint16_t sample types");
  const uint16_t bitsPerSample = static_cast<uint16_t>(sizeof(T) * 8);
  const uint16_t photometric = (numComponents == 1) ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_RGB;
  TIFF* tifPtr = TIFFOpen(path.string().c_str(), "w");
  REQUIRE(tifPtr != nullptr);
  for(const auto& pixels : pagePixels)
  {
    REQUIRE(pixels.size() == static_cast<size_t>(width) * height * numComponents);
    // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
    REQUIRE(TIFFSetField(tifPtr, TIFFTAG_IMAGEWIDTH, width) != 0);
    REQUIRE(TIFFSetField(tifPtr, TIFFTAG_IMAGELENGTH, height) != 0);
    REQUIRE(TIFFSetField(tifPtr, TIFFTAG_SAMPLESPERPIXEL, numComponents) != 0);
    REQUIRE(TIFFSetField(tifPtr, TIFFTAG_BITSPERSAMPLE, bitsPerSample) != 0);
    REQUIRE(TIFFSetField(tifPtr, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT) != 0);
    REQUIRE(TIFFSetField(tifPtr, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT) != 0);
    REQUIRE(TIFFSetField(tifPtr, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) != 0);
    REQUIRE(TIFFSetField(tifPtr, TIFFTAG_PHOTOMETRIC, photometric) != 0);
    REQUIRE(TIFFSetField(tifPtr, TIFFTAG_ROWSPERSTRIP, TIFFDefaultStripSize(tifPtr, 0)) != 0);
    // NOLINTEND(cppcoreguidelines-pro-type-vararg)
    for(uint32_t row = 0; row < height; ++row)
    {
      // TIFFWriteScanline takes a non-const void* but does not modify the buffer.
      REQUIRE(TIFFWriteScanline(tifPtr, const_cast<T*>(pixels.data() + static_cast<size_t>(row) * width * numComponents), row, 0) >= 0);
    }
    REQUIRE(TIFFWriteDirectory(tifPtr) != 0);
  }
  TIFFClose(tifPtr);
}
} // namespace

TEST_CASE("NXImageProcessing::ReadImageFilter: Raster_PhysicalCrop_MinBelowOrigin_Clamps", "[NXImageProcessing][ReadImageFilter]")
{
  unit_test::LoadPlugins();
  const fs::path filePath = ReadImageOutputDir() / "physical_min_below_origin.tif";
  WriteMultiPageTiff(filePath, 5, 4, {{0, 1, 2, 3, 4, 10, 11, 12, 13, 14, 20, 21, 22, 23, 24, 30, 31, 32, 33, 34}});

  const DataPath geomPath({"Physical Crop"});
  const DataPath pixelsPath = geomPath.createChildPath("Cell Data").createChildPath("Pixels");
  CropGeometryParameter::ValueType crop;
  crop.type = CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume;
  crop.crop_x = true;
  crop.crop_y = true;
  crop.crop_z = false;
  crop.x_bound_physical = {-2.0F, 2.0F};
  crop.y_bound_physical = {1.0F, 2.0F};
  Arguments args;
  args.insertOrAssign(ReadImageFilter::k_FileName_Key, filePath);
  args.insertOrAssign(ReadImageFilter::k_ImageGeometryPath_Key, geomPath);
  args.insertOrAssign(ReadImageFilter::k_CellDataName_Key, std::string("Cell Data"));
  args.insertOrAssign(ReadImageFilter::k_ImageDataArrayPath_Key, std::string("Pixels"));
  args.insertOrAssign(ReadImageFilter::k_ChangeOrigin_Key, false);
  args.insertOrAssign(ReadImageFilter::k_ChangeSpacing_Key, false);
  args.insertOrAssign(ReadImageFilter::k_CroppingOptions_Key, crop);
  ReadImageFilter filter;
  DataStructure dataStructure;
  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto& warnings = preflight.output_actions.warnings();
  REQUIRE(std::ranges::any_of(warnings, [](const auto& warning) { return warning.code == -50503; }));
  auto execute = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(execute.result);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(geomPath));
  const auto& geom = dataStructure.getDataRefAs<ImageGeom>(geomPath);
  REQUIRE(geom.getDimensions() == SizeVec3Type{3, 2, 1});
  REQUIRE(geom.getOrigin() == FloatVec3Type{0.0F, 1.0F, 0.0F});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt8ArrayType>(pixelsPath));
  const auto& pixels = dataStructure.getDataRefAs<UInt8ArrayType>(pixelsPath);
  const std::vector<uint8_t> expected = {10, 11, 12, 20, 21, 22};
  REQUIRE(pixels.getNumberOfTuples() == expected.size());
  for(usize tupleIdx = 0; tupleIdx < expected.size(); ++tupleIdx)
  {
    REQUIRE(pixels[tupleIdx] == expected[tupleIdx]);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: Raster_PhysicalCrop_NaN_Rejected", "[NXImageProcessing][ReadImageFilter]")
{
  unit_test::LoadPlugins();
  const fs::path filePath = ReadImageOutputDir() / "physical_nan_rejected.tif";
  WriteMultiPageTiff(filePath, 5, 4, {{0, 1, 2, 3, 4, 10, 11, 12, 13, 14, 20, 21, 22, 23, 24, 30, 31, 32, 33, 34}});

  const DataPath geomPath({"Physical Crop"});
  CropGeometryParameter::ValueType crop;
  crop.type = CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume;
  crop.crop_x = true;
  crop.crop_y = true;
  crop.crop_z = false;
  crop.x_bound_physical = {-2.0F, 2.0F};
  crop.y_bound_physical = {1.0F, 2.0F};
  SECTION("NaN minimum")
  {
    crop.x_bound_physical = {std::numeric_limits<float32>::quiet_NaN(), 2.0F};
  }
  SECTION("NaN maximum")
  {
    crop.y_bound_physical = {1.0F, std::numeric_limits<float32>::quiet_NaN()};
  }

  Arguments args;
  args.insertOrAssign(ReadImageFilter::k_FileName_Key, filePath);
  args.insertOrAssign(ReadImageFilter::k_ImageGeometryPath_Key, geomPath);
  args.insertOrAssign(ReadImageFilter::k_CellDataName_Key, std::string("Cell Data"));
  args.insertOrAssign(ReadImageFilter::k_ImageDataArrayPath_Key, std::string("Pixels"));
  args.insertOrAssign(ReadImageFilter::k_ChangeOrigin_Key, false);
  args.insertOrAssign(ReadImageFilter::k_ChangeSpacing_Key, false);
  args.insertOrAssign(ReadImageFilter::k_CroppingOptions_Key, crop);
  ReadImageFilter filter;
  DataStructure dataStructure;
  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflight.output_actions);
  const auto& errors = preflight.output_actions.errors();
  REQUIRE(std::ranges::any_of(errors, [](const auto& error) { return error.code == -50561; }));
}

TEST_CASE("NXImageProcessing::ReadImageFilter: Raster_CenterGeometry_IgnoresInputOrigin", "[NXImageProcessing][ReadImageFilter]")
{
  unit_test::LoadPlugins();
  const fs::path filePath = ReadImageOutputDir() / "center_geometry.tif";
  WriteMultiPageTiff(filePath, 5, 4, {{0, 1, 2, 3, 4, 10, 11, 12, 13, 14, 20, 21, 22, 23, 24, 30, 31, 32, 33, 34}});

  const DataPath geomPath({"Centered Image"});
  Arguments args;
  args.insertOrAssign(ReadImageFilter::k_FileName_Key, filePath);
  args.insertOrAssign(ReadImageFilter::k_ImageGeometryPath_Key, geomPath);
  args.insertOrAssign(ReadImageFilter::k_ChangeOrigin_Key, true);
  args.insertOrAssign(ReadImageFilter::k_CenterOrigin_Key, true);
  args.insertOrAssign(ReadImageFilter::k_Origin_Key, std::vector<float32>{10.0F, 20.0F, 30.0F});
  args.insertOrAssign(ReadImageFilter::k_ChangeSpacing_Key, true);
  args.insertOrAssign(ReadImageFilter::k_Spacing_Key, std::vector<float32>{2.0F, 3.0F, 4.0F});
  ReadImageFilter filter;
  DataStructure dataStructure;
  auto execute = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(execute.result);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(geomPath));
  const auto& geom = dataStructure.getDataRefAs<ImageGeom>(geomPath);
  REQUIRE(geom.getDimensions() == SizeVec3Type{5, 4, 1});
  REQUIRE(geom.getSpacing() == FloatVec3Type{2.0F, 3.0F, 4.0F});
  REQUIRE(geom.getOrigin() == FloatVec3Type{-5.0F, -6.0F, -2.0F});
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: Raster_PhysicalCrop_MaxAtBound", "[NXImageProcessing][ReadImageFilter]")
{
  unit_test::LoadPlugins();
  const fs::path filePath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ReadImage_physical_max_at_bound.tif";
  {
    std::unique_ptr<TIFF, decltype(&TIFFClose)> tiff(TIFFOpen(filePath.string().c_str(), "w"), TIFFClose);
    REQUIRE(tiff != nullptr);
    // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
    REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_IMAGEWIDTH, 5) == 1);
    REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_IMAGELENGTH, 4) == 1);
    REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_BITSPERSAMPLE, 8) == 1);
    REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_SAMPLESPERPIXEL, 1) == 1);
    REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK) == 1);
    REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT) == 1);
    REQUIRE(TIFFSetField(tiff.get(), TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) == 1);
    // NOLINTEND(cppcoreguidelines-pro-type-vararg)
    for(uint32_t y = 0; y < 4; ++y)
    {
      std::vector<uint8_t> row(5);
      for(uint32_t x = 0; x < 5; ++x)
      {
        row[x] = static_cast<uint8_t>(10 * y + x);
      }
      REQUIRE(TIFFWriteScanline(tiff.get(), row.data(), y, 0) == 1);
    }
  }

  const DataPath geomPath({"Physical Crop"});
  const DataPath pixelsPath = geomPath.createChildPath("Cell Data").createChildPath("Pixels");
  CropGeometryParameter::ValueType crop;
  crop.type = CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume;
  crop.crop_x = true;
  crop.crop_y = false;
  crop.crop_z = false;
  crop.x_bound_physical = {1.0F, 5.0F};
  Arguments args;
  args.insertOrAssign(ReadImageFilter::k_FileName_Key, filePath);
  args.insertOrAssign(ReadImageFilter::k_ImageGeometryPath_Key, geomPath);
  args.insertOrAssign(ReadImageFilter::k_CellDataName_Key, std::string("Cell Data"));
  args.insertOrAssign(ReadImageFilter::k_ImageDataArrayPath_Key, std::string("Pixels"));
  args.insertOrAssign(ReadImageFilter::k_ChangeOrigin_Key, false);
  args.insertOrAssign(ReadImageFilter::k_ChangeSpacing_Key, false);
  args.insertOrAssign(ReadImageFilter::k_CroppingOptions_Key, crop);
  ReadImageFilter filter;
  DataStructure dataStructure;
  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  auto execute = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(execute.result);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(geomPath));
  const auto& geom = dataStructure.getDataRefAs<ImageGeom>(geomPath);
  REQUIRE(geom.getDimensions() == SizeVec3Type{4, 4, 1});
  REQUIRE(geom.getOrigin()[0] == 1.0F);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt8ArrayType>(pixelsPath));
  const auto& pixels = dataStructure.getDataRefAs<UInt8ArrayType>(pixelsPath);
  REQUIRE(pixels.getNumberOfTuples() == 16);
  for(usize y = 0; y < 4; ++y)
  {
    for(usize x = 0; x < 4; ++x)
    {
      REQUIRE(pixels[y * 4 + x] == 10 * y + x + 1);
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: postprocessed override rescues physical cropping", "[NXImageProcessing][ReadImageFilter]")
{
  const auto file = ReadImageOutputDir() / "BadRasterSpacing.tif";
  WriteMultiPageTiff(file, 3, 1, {{11, 22, 33}}, 0.0);
  const DataPath geometry({"Crop with Override"});
  CropGeometryParameter::ValueType crop;
  crop.type = CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume;
  crop.crop_x = true;
  crop.crop_y = false;
  crop.crop_z = false;
  crop.x_bound_physical = {2.1F, 3.9F};
  auto args = MakeReadImageNrrdArgs(file, geometry, "Cell Data", "Pixels", crop);
  args.insertOrAssign(ReadImageFilter::k_OriginSpacingProcessing_Key, static_cast<ChoicesParameter::ValueType>(OriginSpacingProcessing::Postprocessed));
  const ReadImageFilter filter;
  unit_test::RequireBadReaderMetadata(filter, args, file, true);
  unit_test::SetReaderGeometryOverrides(args, {4, -3, 8}, {2, 3, 4});
  DataStructure dataStructure;
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  unit_test::RequireReaderGeometry(dataStructure, geometry, {4, -3, 8}, {2, 3, 4});
  const auto& pixels = unit_test::GetRequiredData<UInt8ArrayType>(dataStructure, geometry.createChildPath("Cell Data").createChildPath("Pixels"));
  REQUIRE(pixels.getSize() == 1);
  CHECK(pixels[0] == 22);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: NRRD unknown spacing uses one and explicit invalid spacing errors", "[NXImageProcessing][ReadImageFilter]")
{
  const auto [spacing, usesDefault] = GENERATE(table<std::string, bool>({{"nan", true}, {"+NaN", true}, {"-nAN", true}, {"0", false}, {"-2", false}, {"inf", false}}));
  CAPTURE(spacing);
  const auto file = ReadImageOutputDir() / "NrrdSpacingMarkers.nrrd";
  WriteNrrdRaw(file, {"NRRD0004", "type: uchar", "dimension: 3", "sizes: 1 1 1", "encoding: raw", "spacings: 2 " + spacing + " 4"}, {42});

  const DataPath geometry({"NRRD Image"});
  const ReadImageFilter filter;
  auto args = MakeReadImageNrrdArgs(file, geometry, "Cell Data", "Pixels");
  if(usesDefault)
  {
    unit_test::RequireReaderGeometryExecution(filter, args, geometry, {0, 0, 0}, {2, 1, 4});
  }
  else
  {
    unit_test::RequireBadReaderMetadata(filter, args, file, true);
  }

  unit_test::SetReaderGeometryOverrides(args, {1, 2, 3}, {4, 5, 6});
  unit_test::RequireReaderGeometryExecution(filter, args, geometry, {1, 2, 3}, {4, 5, 6});
}

namespace
{
// Appends one 2x2 page. A component count of 0 leaves out the SamplesPerPixel tag and writes 1 sample per pixel.
template <typename T>
void WriteLayoutPage(TIFF* tiff, nx::core::uint16 components, nx::core::uint16 format, const std::vector<T>& pixels)
{
  const nx::core::uint16 storedComponents = components == 0 ? 1 : components;
  REQUIRE(pixels.size() == usize{4} * storedComponents);
  // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
  REQUIRE(TIFFSetField(tiff, TIFFTAG_IMAGEWIDTH, 2) == 1);
  REQUIRE(TIFFSetField(tiff, TIFFTAG_IMAGELENGTH, 2) == 1);
  // NOLINTEND(cppcoreguidelines-pro-type-vararg)
  if(components != 0)
  {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
    REQUIRE(TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, components) == 1);
  }
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
  REQUIRE(TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, static_cast<nx::core::uint16>(sizeof(T) * 8)) == 1);
  if(format != 0) // Exercise TIFF's default unsigned sample format too.
  {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
    REQUIRE(TIFFSetField(tiff, TIFFTAG_SAMPLEFORMAT, format) == 1);
  }
  // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
  REQUIRE(TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) == 1);
  REQUIRE(TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, components == 4 ? PHOTOMETRIC_RGB : PHOTOMETRIC_MINISBLACK) == 1);
  // NOLINTEND(cppcoreguidelines-pro-type-vararg)
  if(components == 4)
  {
    nx::core::uint16 extra = EXTRASAMPLE_UNASSALPHA;
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
    REQUIRE(TIFFSetField(tiff, TIFFTAG_EXTRASAMPLES, 1, &extra) == 1);
  }
  for(nx::core::uint32 row = 0; row < 2; ++row)
  {
    REQUIRE(TIFFWriteScanline(tiff, const_cast<T*>(pixels.data() + row * 2 * storedComponents), row, 0) == 1);
  }
  REQUIRE(TIFFWriteDirectory(tiff) == 1);
}

// A TIFF path that is unique to one test run and is removed when the test ends, also when an assertion fails.
class ScopedLayoutTiffPath
{
public:
  explicit ScopedLayoutTiffPath(const std::string& stem)
  : m_Path(ReadImageOutputDir() / fmt::format("{}_{}.tif", stem, Uuid::GenerateV4().str()))
  {
  }

  ~ScopedLayoutTiffPath() noexcept
  {
    std::error_code errorCode;
    fs::remove(m_Path, errorCode);
  }

  ScopedLayoutTiffPath(const ScopedLayoutTiffPath&) = delete;
  ScopedLayoutTiffPath(ScopedLayoutTiffPath&&) = delete;
  ScopedLayoutTiffPath& operator=(const ScopedLayoutTiffPath&) = delete;
  ScopedLayoutTiffPath& operator=(ScopedLayoutTiffPath&&) = delete;

  const fs::path& path() const
  {
    return m_Path;
  }

private:
  fs::path m_Path;
};
} // namespace

TEST_CASE("NXImageProcessing::ReadImageFilter: TIFF_PageLayout", "[NXImageProcessing][ReadImageFilter]")
{
  const ScopedLayoutTiffPath tiffPath("page_layout");
  const fs::path& path = tiffPath.path();
  bool mismatch = true;
  std::string expectedPhrase = "page 0 is";
  {
    std::unique_ptr<TIFF, decltype(&TIFFClose)> tiff(TIFFOpen(path.string().c_str(), "w"), TIFFClose);
    REQUIRE(tiff != nullptr);
    SECTION("RGBA uint8 versus grayscale float32")
    {
      WriteLayoutPage<nx::core::uint8>(tiff.get(), 4, SAMPLEFORMAT_UINT, {1, 2, 3, 255, 4, 5, 6, 255, 7, 8, 9, 255, 10, 11, 12, 255});
      WriteLayoutPage<float32>(tiff.get(), 1, SAMPLEFORMAT_IEEEFP, {1, 2, 3, 4});
    }
    SECTION("uint16 versus int16")
    {
      WriteLayoutPage<nx::core::uint16>(tiff.get(), 1, 0, {1, 2, 3, 4});
      WriteLayoutPage<nx::core::int16>(tiff.get(), 1, SAMPLEFORMAT_INT, {-1, -2, -3, -4});
    }
    SECTION("uint16 versus a page without SamplesPerPixel")
    {
      // TIFF defaults the missing tag to 1, but the reader requires it, as it does on page 0.
      expectedPhrase = "SamplesPerPixel";
      WriteLayoutPage<nx::core::uint16>(tiff.get(), 1, SAMPLEFORMAT_UINT, {1, 2, 3, 4});
      WriteLayoutPage<nx::core::uint16>(tiff.get(), 0, SAMPLEFORMAT_UINT, {11, 12, 13, 14});
    }
    SECTION("identical uint16 layouts")
    {
      mismatch = false;
      WriteLayoutPage<nx::core::uint16>(tiff.get(), 1, 0, {1, 2, 3, 4});
      WriteLayoutPage<nx::core::uint16>(tiff.get(), 1, SAMPLEFORMAT_UINT, {11, 12, 13, 14});
    }
  }
  DataStructure ds;
  ReadImageFilter filter;
  const DataPath geomPath({"Layout"});
  const auto args = MakeReadImageNrrdArgs(path, geomPath, "Cell Data", "Pixels");
  if(mismatch)
  {
    const auto preflight = filter.preflight(ds, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflight.output_actions);
    const auto& error = preflight.output_actions.errors().front();
    REQUIRE(error.code == -50579);
    REQUIRE(error.message.find(path.string()) != std::string::npos);
    REQUIRE(error.message.find("page 1 is") != std::string::npos);
    REQUIRE(error.message.find("page 0 is") != std::string::npos);
    REQUIRE(error.message.find(expectedPhrase) != std::string::npos);
    REQUIRE(ds.getDataAs<ImageGeom>(geomPath) == nullptr); // Preflight rejects before output creation.
  }
  else
  {
    const auto result = filter.execute(ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    const auto arrayPath = geomPath.createChildPath("Cell Data").createChildPath("Pixels");
    REQUIRE_NOTHROW(ds.getDataRefAs<UInt16ArrayType>(arrayPath));
    const auto& array = ds.getDataRefAs<UInt16ArrayType>(arrayPath);
    const std::array<nx::core::uint16, 8> expected = {1, 2, 3, 4, 11, 12, 13, 14};
    REQUIRE(array.getSize() == expected.size());
    for(usize i = 0; i < expected.size(); ++i)
    {
      REQUIRE(array[i] == expected[i]);
    }
  }
  unit_test::CheckArraysInheritTupleDims(ds);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: TIFF_PageLayout_SinglePageOnly", "[NXImageProcessing][ReadImageFilter]")
{
  // Read Image Stack reads only page 0 of each file. Pages it never reads must not be validated.
  const ScopedLayoutTiffPath tiffPath("page_layout_single_page");
  const fs::path& path = tiffPath.path();
  {
    std::unique_ptr<TIFF, decltype(&TIFFClose)> tiff(TIFFOpen(path.string().c_str(), "w"), TIFFClose);
    REQUIRE(tiff != nullptr);
    WriteLayoutPage<nx::core::uint8>(tiff.get(), 4, SAMPLEFORMAT_UINT, {1, 2, 3, 255, 4, 5, 6, 255, 7, 8, 9, 255, 10, 11, 12, 255});
    WriteLayoutPage<float32>(tiff.get(), 1, SAMPLEFORMAT_IEEEFP, {1, 2, 3, 4});
  }
  DataStructure ds;
  ReadImageFilter filter;
  filter.setReadSinglePageOnly(true);
  const DataPath geomPath({"Layout"});
  const auto args = MakeReadImageNrrdArgs(path, geomPath, "Cell Data", "Pixels");
  const auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto arrayPath = geomPath.createChildPath("Cell Data").createChildPath("Pixels");
  REQUIRE_NOTHROW(ds.getDataRefAs<UInt8ArrayType>(arrayPath));
  const auto& array = ds.getDataRefAs<UInt8ArrayType>(arrayPath);
  REQUIRE(array.getNumberOfComponents() == 4);
  const std::array<nx::core::uint8, 16> expected = {1, 2, 3, 255, 4, 5, 6, 255, 7, 8, 9, 255, 10, 11, 12, 255};
  REQUIRE(array.getSize() == expected.size());
  for(usize i = 0; i < expected.size(); ++i)
  {
    CAPTURE(i);
    REQUIRE(array[i] == expected[i]);
  }
  const auto& warnings = result.result.warnings();
  REQUIRE(std::ranges::any_of(warnings, [](const Warning& warning) { return warning.message.find("reading only the first page") != std::string::npos; }));
  unit_test::CheckArraysInheritTupleDims(ds);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: TIFF_PageLayout_ZCrop", "[NXImageProcessing][ReadImageFilter]")
{
  // A Z crop decodes only the pages inside the crop. Page 0 sets the output type and component count,
  // so each decoded page must match page 0, and pages outside the crop are not checked.
  const ScopedLayoutTiffPath tiffPath("page_layout_zcrop");
  const fs::path& path = tiffPath.path();
  CropGeometryParameter::ValueType crop;
  crop.type = CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume;
  crop.crop_x = false;
  crop.crop_y = false;
  crop.crop_z = true;
  bool expectError = false;
  std::vector<nx::core::uint16> expected;
  {
    std::unique_ptr<TIFF, decltype(&TIFFClose)> tiff(TIFFOpen(path.string().c_str(), "w"), TIFFClose);
    REQUIRE(tiff != nullptr);
    SECTION("Different page after the crop is not checked")
    {
      WriteLayoutPage<nx::core::uint16>(tiff.get(), 1, SAMPLEFORMAT_UINT, {1, 2, 3, 4});
      WriteLayoutPage<nx::core::uint16>(tiff.get(), 1, SAMPLEFORMAT_UINT, {11, 12, 13, 14});
      WriteLayoutPage<float32>(tiff.get(), 1, SAMPLEFORMAT_IEEEFP, {1, 2, 3, 4});
      crop.z_bound_voxels = {0, 1};
      expected = {1, 2, 3, 4, 11, 12, 13, 14};
    }
    SECTION("Different page before a one-page crop is not checked")
    {
      WriteLayoutPage<nx::core::uint16>(tiff.get(), 1, SAMPLEFORMAT_UINT, {1, 2, 3, 4});
      WriteLayoutPage<float32>(tiff.get(), 1, SAMPLEFORMAT_IEEEFP, {1, 2, 3, 4});
      WriteLayoutPage<nx::core::uint16>(tiff.get(), 1, SAMPLEFORMAT_UINT, {21, 22, 23, 24});
      crop.z_bound_voxels = {2, 2};
      expected = {21, 22, 23, 24};
    }
    SECTION("Physical crop skips a different page before the crop")
    {
      WriteLayoutPage<nx::core::uint16>(tiff.get(), 1, SAMPLEFORMAT_UINT, {1, 2, 3, 4});
      WriteLayoutPage<float32>(tiff.get(), 1, SAMPLEFORMAT_IEEEFP, {1, 2, 3, 4});
      WriteLayoutPage<nx::core::uint16>(tiff.get(), 1, SAMPLEFORMAT_UINT, {21, 22, 23, 24});
      WriteLayoutPage<nx::core::uint16>(tiff.get(), 1, SAMPLEFORMAT_UINT, {31, 32, 33, 34});
      // Default TIFF origin 0 and spacing 1: Z [2.5, 3.5] selects pages 2 and 3.
      crop.type = CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume;
      crop.z_bound_physical = {2.5f, 3.5f};
      expected = {21, 22, 23, 24, 31, 32, 33, 34};
    }
    SECTION("Different page inside the crop is rejected")
    {
      WriteLayoutPage<nx::core::uint16>(tiff.get(), 1, SAMPLEFORMAT_UINT, {1, 2, 3, 4});
      WriteLayoutPage<float32>(tiff.get(), 1, SAMPLEFORMAT_IEEEFP, {1, 2, 3, 4});
      WriteLayoutPage<nx::core::uint16>(tiff.get(), 1, SAMPLEFORMAT_UINT, {21, 22, 23, 24});
      crop.z_bound_voxels = {0, 1};
      expectError = true;
    }
    SECTION("Cropped pages that differ from page 0 are rejected")
    {
      // The output type comes from page 0, so matching cropped pages are not enough.
      WriteLayoutPage<nx::core::uint16>(tiff.get(), 1, SAMPLEFORMAT_UINT, {1, 2, 3, 4});
      WriteLayoutPage<nx::core::int16>(tiff.get(), 1, SAMPLEFORMAT_INT, {-1, -2, -3, -4});
      WriteLayoutPage<nx::core::int16>(tiff.get(), 1, SAMPLEFORMAT_INT, {-5, -6, -7, -8});
      crop.z_bound_voxels = {1, 2};
      expectError = true;
    }
    SECTION("One-page crop that differs from page 0 is rejected")
    {
      WriteLayoutPage<nx::core::uint16>(tiff.get(), 1, SAMPLEFORMAT_UINT, {1, 2, 3, 4});
      WriteLayoutPage<nx::core::uint16>(tiff.get(), 1, SAMPLEFORMAT_UINT, {11, 12, 13, 14});
      WriteLayoutPage<float32>(tiff.get(), 1, SAMPLEFORMAT_IEEEFP, {1, 2, 3, 4});
      crop.z_bound_voxels = {2, 2};
      expectError = true;
    }
  }
  DataStructure ds;
  ReadImageFilter filter;
  const DataPath geomPath({"Layout"});
  const auto args = MakeReadImageNrrdArgs(path, geomPath, "Cell Data", "Pixels", crop);
  if(expectError)
  {
    const auto preflight = filter.preflight(ds, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflight.output_actions);
    const auto& error = preflight.output_actions.errors().front();
    REQUIRE(error.code == -50579);
    REQUIRE(error.message.find("page 0 is") != std::string::npos);
    REQUIRE(ds.getDataAs<ImageGeom>(geomPath) == nullptr);
  }
  else
  {
    const auto result = filter.execute(ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    const auto arrayPath = geomPath.createChildPath("Cell Data").createChildPath("Pixels");
    REQUIRE_NOTHROW(ds.getDataRefAs<UInt16ArrayType>(arrayPath));
    const auto& array = ds.getDataRefAs<UInt16ArrayType>(arrayPath);
    REQUIRE(array.getSize() == expected.size());
    for(usize i = 0; i < expected.size(); ++i)
    {
      CAPTURE(i);
      REQUIRE(array[i] == expected[i]);
    }
  }
  unit_test::CheckArraysInheritTupleDims(ds);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: TIFF_PageLayout changed after preflight", "[NXImageProcessing][ReadImageFilter]")
{
  // Execute checks the page layouts of the file again when it reads it, because the file can change after preflight.
  const ScopedLayoutTiffPath tiffPath("page_layout_execute");
  const auto writeFile = [&tiffPath](bool mismatch) {
    std::unique_ptr<TIFF, decltype(&TIFFClose)> tiff(TIFFOpen(tiffPath.path().string().c_str(), "w"), TIFFClose);
    REQUIRE(tiff != nullptr);
    // Both page 1 layouts use 4 bytes per pixel, so only the layout check can tell them apart.
    WriteLayoutPage<nx::core::uint8>(tiff.get(), 4, SAMPLEFORMAT_UINT, {1, 2, 3, 255, 4, 5, 6, 255, 7, 8, 9, 255, 10, 11, 12, 255});
    if(mismatch)
    {
      WriteLayoutPage<float32>(tiff.get(), 1, SAMPLEFORMAT_IEEEFP, {1, 2, 3, 4});
    }
    else
    {
      WriteLayoutPage<nx::core::uint8>(tiff.get(), 4, SAMPLEFORMAT_UINT, {13, 14, 15, 255, 16, 17, 18, 255, 19, 20, 21, 255, 22, 23, 24, 255});
    }
  };
  writeFile(false);

  // Preflight inside execute() sees two matching pages. The algorithm sends "Reading image file" before it opens the
  // file, so the handler replaces page 1 at that point.
  bool rewritten = false;
  const IFilter::MessageHandler messageHandler{[&](const IFilter::Message& message) {
    if(!rewritten && message.message.find("Reading image file") != std::string::npos)
    {
      writeFile(true);
      rewritten = true;
    }
  }};
  DataStructure ds;
  const ReadImageFilter filter;
  const auto args = MakeReadImageNrrdArgs(tiffPath.path(), DataPath({"Layout"}), "Cell Data", "Pixels");
  const auto result = filter.execute(ds, args, nullptr, messageHandler);
  REQUIRE(rewritten);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().front().code == -50579);
  REQUIRE(result.result.errors().front().message.find("page 1 is 1-component float32, page 0 is 4-component uint8") != std::string::npos);
}

TEST_CASE("NXImageProcessing::ReadImageFilter: Hidden Z crop does not reduce a volume", "[NXImageProcessing][ReadImageFilter]")
{
  unit_test::LoadPlugins();
  // The filter reads volumes, so a new filter shows the Z crop controls.
  const auto defaults = ReadImageFilter().getDefaultArguments().value<CropGeometryParameter::ValueType>(ReadImageFilter::k_CroppingOptions_Key);
  CHECK_FALSE(defaults.is_2d);

  const bool nrrd = GENERATE(false, true);
  const bool is2D = GENERATE(false, true);
  CAPTURE(nrrd, is2D);
  // Pixel (x, y, z) = 100 z + 5 y + x.
  std::vector<std::vector<uint8_t>> pages(2, std::vector<uint8_t>(20));
  std::vector<uint8_t> volume;
  for(usize z = 0; z < 2; z++)
  {
    for(usize i = 0; i < 20; i++)
    {
      pages[z][i] = static_cast<uint8_t>(100 * z + i);
    }
    volume.insert(volume.end(), pages[z].begin(), pages[z].end());
  }
  const fs::path inputPath = ReadImageOutputDir() / (nrrd ? "hidden_z_crop.nrrd" : "hidden_z_crop.tif");
  if(nrrd)
  {
    WriteNrrdRaw(inputPath, {"NRRD0004", "type: uint8", "dimension: 3", "sizes: 5 4 2", "kinds: domain domain domain", "encoding: raw"}, volume);
  }
  else
  {
    WriteMultiPageTiff(inputPath, 5, 4, pages);
  }

  // Keep X 1 to 2 and Y 3. The Z bounds hold their default of 0 to 0, and is_2d hides them.
  CropGeometryParameter::ValueType crop;
  crop.type = CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume;
  crop.is_2d = is2D;
  crop.x_bound_voxels = {1, 2};
  crop.y_bound_voxels = {3, 3};
  crop.z_bound_voxels = {0, 0};
  const DataPath geomPath({"Volume"});
  const auto args = MakeReadImageNrrdArgs(inputPath, geomPath, "Cells", "Pixels", crop);
  const ReadImageFilter filter;
  DataStructure dataStructure;
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const std::vector<uint8_t> expected = is2D ? std::vector<uint8_t>{16, 17, 116, 117} : std::vector<uint8_t>{16, 17};
  CHECK(dataStructure.getDataRefAs<ImageGeom>(geomPath).getDimensions()[2] == (is2D ? 2 : 1));
  RequireNrrdArrayEquals<uint8_t>(dataStructure, geomPath.createChildPath("Cells").createChildPath("Pixels"), expected);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
