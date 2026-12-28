#include "simplnx/UnitTest/ReaderGeometryTest.hpp"

#include <catch2/catch.hpp>

#include "NXImageProcessing/Filters/ImportFijiMontageFilter.hpp"
#include "NXImageProcessing/Filters/NormalizeImageFilter.hpp"
#include "NXImageProcessing/NXImageProcessing_test_dirs.hpp"
#include "NXImageProcessing/utils/FijiMontageUtilities.hpp"

#include "simplnx/Common/TypeTraits.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Common/Uuid.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/FilterList.hpp"
#include "simplnx/Filter/Output.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/UnitTest/AlgorithmTestScope.hpp"
#include "simplnx/UnitTest/RequireValue.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataGroupUtilities.hpp"
#include "simplnx/Utilities/ImageIO/ImageIOFactory.hpp"
#include "simplnx/Utilities/ImageIO/ImageMetadata.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <tuple>
#include <utility>

namespace fs = std::filesystem;
using namespace nx::core;

namespace
{
fs::path FijiOutputDir()
{
  fs::path dir = fs::path(std::string(nx::core::unit_test::k_BinaryTestOutputDir.view())) / "ImportFijiMontage";
  fs::create_directories(dir);
  return dir;
}

// Writes a minimal Fiji TileConfiguration file next to (nonexistent) tile paths.
void WriteConfig(const fs::path& path, const std::vector<std::string>& lines)
{
  std::ofstream ofs(path, std::ios::binary);
  REQUIRE(ofs.is_open());
  for(const auto& l : lines)
  {
    ofs << l << "\n";
  }
}

// Writes a tiny grayscale uint8 tile (w*h, single component) via the NXImageProcessing image-write path.
void WriteGrayTile(const fs::path& p, usize w, usize h, uint8 fill)
{
  auto ioResult = nx::core::CreateImageIO(p);
  REQUIRE(ioResult.valid());
  nx::core::ImageMetadata md;
  md.width = w;
  md.height = h;
  md.num_components = 1;
  md.data_type = DataType::uint8;
  std::vector<uint8> buffer(w * h, fill);
  auto writeResult = ioResult.value()->writePixelData(p, buffer, md);
  REQUIRE(writeResult.valid());
}

// Writes a tiny 3-component (RGB) uint8 tile with every pixel set to (r, g, b).
void WriteRgbTile(const fs::path& p, usize w, usize h, uint8 r, uint8 g, uint8 b)
{
  auto ioResult = nx::core::CreateImageIO(p);
  REQUIRE(ioResult.valid());
  nx::core::ImageMetadata md;
  md.width = w;
  md.height = h;
  md.num_components = 3;
  md.data_type = DataType::uint8;
  std::vector<uint8> buffer;
  buffer.reserve(w * h * 3);
  for(usize i = 0; i < w * h; i++)
  {
    buffer.push_back(r);
    buffer.push_back(g);
    buffer.push_back(b);
  }
  auto writeResult = ioResult.value()->writePixelData(p, buffer, md);
  REQUIRE(writeResult.valid());
}

// Luminosity grayscale of a uniform RGB pixel using ConvertColorToGrayScale's exact math
// (roundf of the weighted sum, then a narrowing cast to uint8), so expected values match bit-for-bit.
uint8 ExpectedLuminosity(uint8 r, uint8 g, uint8 b, const std::vector<float32>& w)
{
  return static_cast<uint8>(static_cast<int32>(std::roundf(static_cast<float32>(r) * w[0] + static_cast<float32>(g) * w[1] + static_cast<float32>(b) * w[2])));
}

// Returns the DataPath in `paths` whose terminal name equals `name`, failing the test if absent.
DataPath FindGeomByName(const std::vector<DataPath>& paths, const std::string& name)
{
  for(const auto& p : paths)
  {
    if(p.getTargetName() == name)
    {
      return p;
    }
  }
  FAIL(fmt::format("no geometry named '{}' was created", name));
  return {};
}

// Builds the filter's default-style args for a given config file.
Arguments MakeFijiArgs(const fs::path& config, bool parentGroup, bool changeOrigin, const std::vector<float32>& origin)
{
  Arguments args;
  args.insertOrAssign(ImportFijiMontageFilter::k_InputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(config));
  args.insertOrAssign(ImportFijiMontageFilter::k_LengthUnit_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(IGeometry::LengthUnit::Micrometer)));
  args.insertOrAssign(ImportFijiMontageFilter::k_ChangeOrigin_Key, std::make_any<bool>(changeOrigin));
  args.insertOrAssign(ImportFijiMontageFilter::k_Origin_Key, std::make_any<VectorFloat32ParameterType::ValueType>(origin));
  args.insertOrAssign(ImportFijiMontageFilter::k_ConvertToGrayScale_Key, std::make_any<bool>(false));
  args.insertOrAssign(ImportFijiMontageFilter::k_ColorWeights_Key, std::make_any<VectorFloat32ParameterType::ValueType>(std::vector<float32>{0.2125f, 0.7154f, 0.0721f}));
  args.insertOrAssign(ImportFijiMontageFilter::k_ChangeDataType_Key, std::make_any<bool>(false));
  args.insertOrAssign(ImportFijiMontageFilter::k_ImageDataType_Key, std::make_any<ChoicesParameter::ValueType>(0));
  args.insertOrAssign(ImportFijiMontageFilter::k_ParentDataGroup_Key, std::make_any<bool>(parentGroup));
  args.insertOrAssign(ImportFijiMontageFilter::k_DataGroupName_Key, std::make_any<std::string>("Zen DataGroup"));
  args.insertOrAssign(ImportFijiMontageFilter::k_DataContainerPath_Key, std::make_any<std::string>("Mosaic-"));
  args.insertOrAssign(ImportFijiMontageFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>("Tile Data"));
  args.insertOrAssign(ImportFijiMontageFilter::k_ImageDataArrayName_Key, std::make_any<std::string>("Image"));
  return args;
}

// Real-data (Task 3) helpers: the shipped Zeiss Zen montage + its exemplar.
const std::string k_SmallZeissZenDir = fmt::format("{}/fiji_montage/small_zeiss_zen", nx::core::unit_test::k_TestFilesDir);
const DataPath k_ZenGroupPath({"Zen DataGroup"});

// Element-for-element compare two DataArrays of identical DataType.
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
      UNSCOPED_INFO(fmt::format("array element mismatch at {}: ours={}, itk={}", i, sa[i], sb[i]));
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
    RequireStoresEqual<int8>(ours, itk);
    break;
  case DataType::uint8:
    RequireStoresEqual<uint8>(ours, itk);
    break;
  case DataType::int16:
    RequireStoresEqual<int16>(ours, itk);
    break;
  case DataType::uint16:
    RequireStoresEqual<uint16>(ours, itk);
    break;
  case DataType::int32:
    RequireStoresEqual<int32>(ours, itk);
    break;
  case DataType::uint32:
    RequireStoresEqual<uint32>(ours, itk);
    break;
  case DataType::int64:
    RequireStoresEqual<int64>(ours, itk);
    break;
  case DataType::uint64:
    RequireStoresEqual<uint64>(ours, itk);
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

TEST_CASE("NXImageProcessing::FijiMontageUtilities: parse 2x2 TileConfiguration", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  const fs::path cfg = FijiOutputDir() / "TileConfiguration.txt";
  WriteConfig(cfg, {"# Define the number of dimensions we are working on", "dim = 2", "", "# Define the image coordinates", "a.tif; ; (0.0, 0.0)", "b.tif; ; (700.27, 1.48)",
                    "c.tif; ; (696.0, 700.19)", "d.tif; ; (-0.33, 698.02)"});

  auto result = fiji::ParseTileConfiguration(cfg);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  auto tiles = std::move(result.value());
  REQUIRE(tiles.size() == 4);

  // File paths are resolved relative to the config's parent directory.
  REQUIRE(tiles[0].file_path == cfg.parent_path() / "a.tif");
  REQUIRE(tiles[1].origin[0] == Approx(700.27f));
  REQUIRE(tiles[1].origin[1] == Approx(1.48f));
  REQUIRE(tiles[3].origin[0] == Approx(-0.33f));
  REQUIRE(tiles[0].origin[2] == Approx(0.0f)); // 2D → Z=0
}

TEST_CASE("NXImageProcessing::FijiMontageUtilities: name assignment + origin rebase", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  std::vector<fiji::FijiTile> tiles;
  tiles.push_back({fs::path("dir") / "a.tif", FloatVec3Type{10.0f, 20.0f, 0.0f}, ""});
  tiles.push_back({fs::path("dir") / "b.tif", FloatVec3Type{-5.0f, 40.0f, 0.0f}, ""});

  fiji::AssignTileNames(tiles, "Mosaic-");
  REQUIRE(tiles[0].image_name == "Mosaic-a");
  REQUIRE(tiles[1].image_name == "Mosaic-b");

  // Min corner is (-5, 20). Rebase so the min corner lands on the user origin (100, 100).
  fiji::RebaseOrigins(tiles, FloatVec3Type{100.0f, 100.0f, 0.0f});
  REQUIRE(tiles[0].origin[0] == Approx(115.0f)); // 10 - (-5-100) = 10 + 105
  REQUIRE(tiles[0].origin[1] == Approx(100.0f)); // 20 - (20-100)  = 20 + 80
  REQUIRE(tiles[1].origin[0] == Approx(100.0f)); // the min-corner tile sits exactly on the user origin
  REQUIRE(tiles[1].origin[1] == Approx(120.0f));
}

TEST_CASE("NXImageProcessing::FijiMontageUtilities: rejects bad config", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  SECTION("missing file")
  {
    REQUIRE(fiji::ParseTileConfiguration(FijiOutputDir() / "does_not_exist.txt").invalid());
  }
  SECTION("no data header → zero tiles")
  {
    const fs::path cfg = FijiOutputDir() / "no_header.txt";
    WriteConfig(cfg, {"dim = 2", "a.tif; ; (0.0, 0.0)"}); // no "# Define the image coordinates" marker
    REQUIRE(fiji::ParseTileConfiguration(cfg).invalid());
  }
}

TEST_CASE("NXImageProcessing::ImportFijiMontageFilter: synthetic 2x2 montage", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  unit_test::LoadPlugins();

  const fs::path dir = FijiOutputDir();
  WriteGrayTile(dir / "a.png", 3, 2, 10);
  WriteGrayTile(dir / "b.png", 3, 2, 20);
  WriteGrayTile(dir / "c.png", 3, 2, 30);
  WriteGrayTile(dir / "d.png", 3, 2, 40);

  const fs::path cfg = dir / "TileConfiguration_synth.txt";
  WriteConfig(cfg, {"dim = 2", "# Define the image coordinates", "a.png; ; (0.0, 0.0)", "b.png; ; (100.0, 0.0)", "c.png; ; (0.0, 50.0)", "d.png; ; (100.0, 50.0)"});

  ImportFijiMontageFilter filter;
  DataStructure dataStructure;
  Arguments args = MakeFijiArgs(cfg, /*parentGroup=*/true, /*changeOrigin=*/false, {0.0f, 0.0f, 0.0f});
  args.insertOrAssign(ImportFijiMontageFilter::k_LengthUnit_Key, ChoicesParameter::ValueType{28});

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const DataPath groupPath({"Zen DataGroup"});
  std::vector<DataPath> geoms = unit_test::RequireValue(GetAllChildDataPaths(dataStructure, groupPath, DataObject::Type::ImageGeom));
  REQUIRE(geoms.size() == 4);

  struct Expected
  {
    std::string name;
    FloatVec3Type origin;
    uint8 fill;
  };
  const std::vector<Expected> expected = {{.name = "Mosaic-a", .origin = {0.0f, 0.0f, 0.0f}, .fill = 10},
                                          {.name = "Mosaic-b", .origin = {100.0f, 0.0f, 0.0f}, .fill = 20},
                                          {.name = "Mosaic-c", .origin = {0.0f, 50.0f, 0.0f}, .fill = 30},
                                          {.name = "Mosaic-d", .origin = {100.0f, 50.0f, 0.0f}, .fill = 40}};

  for(const auto& e : expected)
  {
    const DataPath geomPath = groupPath.createChildPath(e.name);
    const auto& geom = dataStructure.getDataRefAs<ImageGeom>(geomPath);
    CHECK(geom.getUnits() == IGeometry::LengthUnit::Unknown);
    REQUIRE(geom.getDimensions() == SizeVec3Type{3, 2, 1});
    REQUIRE(geom.getOrigin()[0] == Approx(e.origin[0]));
    REQUIRE(geom.getOrigin()[1] == Approx(e.origin[1]));

    const auto& arr = dataStructure.getDataRefAs<UInt8ArrayType>(geomPath.createChildPath("Tile Data").createChildPath("Image"));
    REQUIRE(RequireTupleCount(arr.getNumberOfTuples()) == 6); // 3*2
    for(usize i = 0; i < RequireTupleCount(arr.getNumberOfTuples()); i++)
    {
      REQUIRE(arr[i] == e.fill);
    }
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ImportFijiMontageFilter: change-origin rebase + no parent group", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  unit_test::LoadPlugins();

  const fs::path dir = FijiOutputDir();
  WriteGrayTile(dir / "a.png", 2, 2, 1);
  WriteGrayTile(dir / "b.png", 2, 2, 2);
  const fs::path cfg = dir / "TileConfiguration_rebase.txt";
  WriteConfig(cfg, {"dim = 2", "# Define the image coordinates", "a.png; ; (10.0, 20.0)", "b.png; ; (-5.0, 40.0)"}); // min corner = (-5, 20)

  ImportFijiMontageFilter filter;
  DataStructure dataStructure;
  Arguments args = MakeFijiArgs(cfg, /*parentGroup=*/false, /*changeOrigin=*/true, {100.0f, 100.0f, 0.0f});

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // No parent group → geoms sit at the root.
  const auto& geomA = dataStructure.getDataRefAs<ImageGeom>(DataPath({"Mosaic-a"}));
  const auto& geomB = dataStructure.getDataRefAs<ImageGeom>(DataPath({"Mosaic-b"}));
  REQUIRE(geomA.getOrigin()[0] == Approx(115.0f)); // 10 - (-5-100)
  REQUIRE(geomA.getOrigin()[1] == Approx(100.0f)); // 20 - (20-100)
  REQUIRE(geomB.getOrigin()[0] == Approx(100.0f)); // min-corner tile lands on the user origin
  REQUIRE(geomB.getOrigin()[1] == Approx(120.0f));
}

TEST_CASE("NXImageProcessing::ImportFijiMontageFilter: exemplar golden (real Zeiss montage)", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  unit_test::LoadPlugins();
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "fiji_montage.tar.gz", "fiji_montage");

  DataStructure exemplar = unit_test::LoadDataStructure(fs::path(fmt::format("{}/fiji_montage/2x2_fiji_montage_test.dream3d", nx::core::unit_test::k_TestFilesDir)));

  ImportFijiMontageFilter filter;
  DataStructure dataStructure;
  Arguments args = MakeFijiArgs(fs::path(k_SmallZeissZenDir) / "TileConfiguration.registered.txt", /*parentGroup=*/true, /*changeOrigin=*/false, {0.0f, 0.0f, 0.0f});

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  std::vector<DataPath> generated = unit_test::RequireValue(GetAllChildDataPaths(dataStructure, k_ZenGroupPath, DataObject::Type::ImageGeom));
  std::vector<DataPath> exemplarGeoms = unit_test::RequireValue(GetAllChildDataPaths(exemplar, k_ZenGroupPath, DataObject::Type::ImageGeom));
  REQUIRE(generated.size() == 4); // the shipped montage is a 2x2 (m01/m02/m13/m14) mosaic
  REQUIRE(exemplarGeoms.size() == 4);

  // Pair geometries BY NAME (not bare index), then compare geometry AND every tile's pixel array
  // against the exemplar .dream3d's "Tile Data/Image" arrays -- a full byte-for-byte golden check.
  for(const DataPath& genGeomPath : generated)
  {
    const DataPath exGeomPath = FindGeomByName(exemplarGeoms, genGeomPath.getTargetName());
    unit_test::CompareImageGeometry(exemplar.getDataAs<ImageGeom>(exGeomPath), dataStructure.getDataAs<ImageGeom>(genGeomPath));

    const DataPath genArr = genGeomPath.createChildPath("Tile Data").createChildPath("Image");
    const DataPath exArr = exGeomPath.createChildPath("Tile Data").createChildPath("Image");
    RequireArraysIdentical(dataStructure.getDataRefAs<IDataArray>(genArr), exemplar.getDataRefAs<IDataArray>(exArr));
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ImportFijiMontageFilter: grayscale conversion", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  unit_test::LoadPlugins();

  const fs::path dir = FijiOutputDir();
  // Uniform RGB tiles so every output pixel collapses to a single known luminosity value.
  WriteRgbTile(dir / "gray_a.png", 3, 2, 200, 100, 50);
  WriteRgbTile(dir / "gray_b.png", 3, 2, 0, 0, 0);
  WriteRgbTile(dir / "gray_c.png", 3, 2, 255, 255, 255);
  WriteRgbTile(dir / "gray_d.png", 3, 2, 10, 20, 30);

  const fs::path cfg = dir / "TileConfiguration_gray.txt";
  WriteConfig(cfg, {"dim = 2", "# Define the image coordinates", "gray_a.png; ; (0.0, 0.0)", "gray_b.png; ; (100.0, 0.0)", "gray_c.png; ; (0.0, 50.0)", "gray_d.png; ; (100.0, 50.0)"});

  const std::vector<float32> weights{0.2125f, 0.7154f, 0.0721f};

  ImportFijiMontageFilter filter;
  DataStructure dataStructure;
  Arguments args = MakeFijiArgs(cfg, /*parentGroup=*/true, /*changeOrigin=*/false, {0.0f, 0.0f, 0.0f});
  args.insertOrAssign(ImportFijiMontageFilter::k_ConvertToGrayScale_Key, std::make_any<bool>(true));
  args.insertOrAssign(ImportFijiMontageFilter::k_ColorWeights_Key, std::make_any<VectorFloat32ParameterType::ValueType>(weights));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const DataPath groupPath({"Zen DataGroup"});
  struct Expected
  {
    std::string name;
    uint8 gray;
  };
  const std::vector<Expected> expected = {{.name = "Mosaic-gray_a", .gray = ExpectedLuminosity(200, 100, 50, weights)},
                                          {.name = "Mosaic-gray_b", .gray = ExpectedLuminosity(0, 0, 0, weights)},
                                          {.name = "Mosaic-gray_c", .gray = ExpectedLuminosity(255, 255, 255, weights)},
                                          {.name = "Mosaic-gray_d", .gray = ExpectedLuminosity(10, 20, 30, weights)}};

  for(const auto& e : expected)
  {
    const DataPath arrPath = groupPath.createChildPath(e.name).createChildPath("Tile Data").createChildPath("Image");
    // After grayscale the color array is deleted and gray<name> renamed back: final array is 1-component uint8 "Image".
    const auto& arr = dataStructure.getDataRefAs<UInt8ArrayType>(arrPath);
    REQUIRE(arr.getNumberOfComponents() == 1);
    REQUIRE(RequireTupleCount(arr.getNumberOfTuples()) == 6); // 3*2
    for(usize i = 0; i < RequireTupleCount(arr.getNumberOfTuples()); i++)
    {
      REQUIRE(arr[i] == e.gray);
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ImportFijiMontageFilter: normalizes grayscale weights", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  const bool cancelAfterFirstImage = GENERATE(false, true);
  const fs::path dir = FijiOutputDir();
  WriteRgbTile(dir / "clip_a.png", 3, 2, 200, 100, 0);
  WriteRgbTile(dir / "clip_b.png", 3, 2, 200, 100, 0);
  const fs::path cfg = dir / "TileConfiguration_clip.txt";
  WriteConfig(cfg, {"dim = 2", "# Define the image coordinates", "clip_a.png; ; (0.0, 0.0)", "clip_b.png; ; (3.0, 0.0)"});

  ImportFijiMontageFilter filter;
  DataStructure dataStructure;
  Arguments args = MakeFijiArgs(cfg, true, false, {0.0F, 0.0F, 0.0F});
  args.insertOrAssign(ImportFijiMontageFilter::k_ConvertToGrayScale_Key, std::make_any<bool>(true));
  args.insertOrAssign(ImportFijiMontageFilter::k_ColorWeights_Key, std::make_any<VectorFloat32ParameterType::ValueType>(std::vector<float32>{2.0F, 7.0F, 1.0F}));

  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  CHECK(std::ranges::any_of(preflight.output_values, [](const auto& value) { return value.name == "Normalized Color Weighting"; }));

  SECTION("All-zero weights fail for RGB tiles")
  {
    args.insertOrAssign(ImportFijiMontageFilter::k_ColorWeights_Key, std::vector<float32>{0.0F, 0.0F, 0.0F});
    auto zeroPreflight = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(zeroPreflight.output_actions);
    CHECK(zeroPreflight.output_actions.errors().front().code == -10715);
    return;
  }
  SECTION("Default weights do not add a normalization value")
  {
    args.insertOrAssign(ImportFijiMontageFilter::k_ColorWeights_Key, std::vector<float32>{0.2125F, 0.7154F, 0.0721F});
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

    for(const auto& tile : {"Mosaic-clip_a", "Mosaic-clip_b"})
    {
      const DataPath path({"Zen DataGroup", tile, "Tile Data", "Image"});
      REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt8ArrayType>(path));
      const auto& gray = dataStructure.getDataRefAs<UInt8ArrayType>(path);
      REQUIRE(RequireTupleCount(gray.getNumberOfTuples()) == 6);
      for(usize index = 0; index < RequireTupleCount(gray.getNumberOfTuples()); index++)
      {
        CHECK(gray[index] == 110);
      }
    }
  }
}

TEST_CASE("NXImageProcessing::ImportFijiMontageFilter: unused zero grayscale weights are ignored", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  const bool convertToGrayscale = GENERATE(false, true);
  const fs::path dir = FijiOutputDir();
  WriteGrayTile(dir / "zero_gray.png", 2, 2, 73);
  const fs::path cfg = dir / "TileConfiguration_zero_gray.txt";
  WriteConfig(cfg, {"dim = 2", "# Define the image coordinates", "zero_gray.png; ; (0.0, 0.0)"});

  ImportFijiMontageFilter filter;
  DataStructure dataStructure;
  Arguments args = MakeFijiArgs(cfg, true, false, {0.0F, 0.0F, 0.0F});
  args.insertOrAssign(ImportFijiMontageFilter::k_ConvertToGrayScale_Key, convertToGrayscale);
  args.insertOrAssign(ImportFijiMontageFilter::k_ColorWeights_Key, std::vector<float32>{0.0F, 0.0F, 0.0F});
  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  CHECK(std::ranges::none_of(preflight.output_values, [](const auto& value) { return value.name == "Normalized Color Weighting"; }));
  auto execution = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(execution.result);
  const DataPath outputPath({"Zen DataGroup", "Mosaic-zero_gray", "Tile Data", "Image"});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt8ArrayType>(outputPath));
  const auto& data = dataStructure.getDataRefAs<UInt8ArrayType>(outputPath);
  REQUIRE(RequireTupleCount(data.getNumberOfTuples()) == 4);
  CHECK(data[0] == 73);
}

TEST_CASE("NXImageProcessing::ImportFijiMontageFilter: zero weights are ignored for non-uint8 RGB tiles", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  const fs::path dir = FijiOutputDir();
  WriteRgbTile(dir / "zero_rgb.png", 2, 2, 200, 100, 0);
  const fs::path cfg = dir / "TileConfiguration_zero_rgb.txt";
  WriteConfig(cfg, {"dim = 2", "# Define the image coordinates", "zero_rgb.png; ; (0.0, 0.0)"});

  ImportFijiMontageFilter filter;
  DataStructure dataStructure;
  Arguments args = MakeFijiArgs(cfg, true, false, {0.0F, 0.0F, 0.0F});
  args.insertOrAssign(ImportFijiMontageFilter::k_ConvertToGrayScale_Key, true);
  args.insertOrAssign(ImportFijiMontageFilter::k_ColorWeights_Key, std::vector<float32>{0.0F, 0.0F, 0.0F});
  args.insertOrAssign(ImportFijiMontageFilter::k_ChangeDataType_Key, true);
  args.insertOrAssign(ImportFijiMontageFilter::k_ImageDataType_Key, ChoicesParameter::ValueType{1});
  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  CHECK(std::ranges::none_of(preflight.output_values, [](const auto& value) { return value.name == "Normalized Color Weighting"; }));
  auto execution = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(execution.result);
  const DataPath outputPath({"Zen DataGroup", "Mosaic-zero_rgb", "Tile Data", "Image"});
  const auto& data = dataStructure.getDataRefAs<UInt16ArrayType>(outputPath);
  REQUIRE(data.getNumberOfComponents() == 3);
  CHECK(data[0] == 200 * 257);
  CHECK(data[1] == 100 * 257);
  CHECK(data[2] == 0);
}

TEST_CASE("NXImageProcessing::ImportFijiMontageFilter: set image data type (uint8 -> uint16)", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  unit_test::LoadPlugins();

  const fs::path dir = FijiOutputDir();
  WriteGrayTile(dir / "dt_a.png", 2, 2, 10);
  WriteGrayTile(dir / "dt_b.png", 2, 2, 255);
  const fs::path cfg = dir / "TileConfiguration_datatype.txt";
  WriteConfig(cfg, {"dim = 2", "# Define the image coordinates", "dt_a.png; ; (0.0, 0.0)", "dt_b.png; ; (50.0, 0.0)"});

  ImportFijiMontageFilter filter;
  DataStructure dataStructure;
  Arguments args = MakeFijiArgs(cfg, /*parentGroup=*/true, /*changeOrigin=*/false, {0.0f, 0.0f, 0.0f});
  args.insertOrAssign(ImportFijiMontageFilter::k_ChangeDataType_Key, std::make_any<bool>(true));
  args.insertOrAssign(ImportFijiMontageFilter::k_ImageDataType_Key, std::make_any<ChoicesParameter::ValueType>(1)); // uint16

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const DataPath groupPath({"Zen DataGroup"});
  // Reader rescales by (clamp(src,0,srcMax)/srcMax)*destMax with srcMax=255, destMax=65535, so src*257.
  struct Expected
  {
    std::string name;
    uint16 value;
  };
  const std::vector<Expected> expected = {{.name = "Mosaic-dt_a", .value = static_cast<uint16>(10 * 257)}, {.name = "Mosaic-dt_b", .value = static_cast<uint16>(65535)}};
  for(const auto& e : expected)
  {
    const DataPath arrPath = groupPath.createChildPath(e.name).createChildPath("Tile Data").createChildPath("Image");
    const auto& arr = dataStructure.getDataRefAs<UInt16ArrayType>(arrPath);
    REQUIRE(arr.getNumberOfComponents() == 1);
    REQUIRE(RequireTupleCount(arr.getNumberOfTuples()) == 4); // 2*2
    for(usize i = 0; i < RequireTupleCount(arr.getNumberOfTuples()); i++)
    {
      REQUIRE(arr[i] == e.value);
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

// Fiji has no ForceOutOfCore coverage (NRRD/MHA both do). Drive the montage-level array juggling --
// per-tile CreateArray, the ConvertColorToGrayScale sub-filter, and the removeData + rename dance --
// with storage forced out-of-core. In an OOC super-build the stores are disk-backed; in an OOC-free
// build ForceOutOfCore is inert and this degrades to in-memory, but the logic is still validated.
TEST_CASE("NXImageProcessing::ImportFijiMontageFilter: forced out-of-core grayscale montage", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  unit_test::LoadPlugins();

  const fs::path dir = FijiOutputDir();
  WriteRgbTile(dir / "ooc_a.png", 4, 3, 200, 100, 50);
  WriteRgbTile(dir / "ooc_b.png", 4, 3, 10, 20, 30);
  WriteRgbTile(dir / "ooc_c.png", 4, 3, 255, 128, 64);
  WriteRgbTile(dir / "ooc_d.png", 4, 3, 30, 60, 90);
  const fs::path cfg = dir / "TileConfiguration_ooc.txt";
  WriteConfig(cfg, {"dim = 2", "# Define the image coordinates", "ooc_a.png; ; (0.0, 0.0)", "ooc_b.png; ; (100.0, 0.0)", "ooc_c.png; ; (0.0, 50.0)", "ooc_d.png; ; (100.0, 50.0)"});

  const std::vector<float32> weights{0.2125f, 0.7154f, 0.0721f};

  // Small large-data threshold + ForceOutOfCore routes the created stores to disk when available.
  const unit_test::PreferencesSentinel sentinel(nx::core::DataStorageMode::ForceOutOfCore, 1024);

  ImportFijiMontageFilter filter;
  DataStructure dataStructure;
  Arguments args = MakeFijiArgs(cfg, /*parentGroup=*/true, /*changeOrigin=*/false, {0.0f, 0.0f, 0.0f});
  args.insertOrAssign(ImportFijiMontageFilter::k_ConvertToGrayScale_Key, std::make_any<bool>(true));
  args.insertOrAssign(ImportFijiMontageFilter::k_ColorWeights_Key, std::make_any<VectorFloat32ParameterType::ValueType>(weights));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const DataPath groupPath({"Zen DataGroup"});
  std::vector<DataPath> geoms = unit_test::RequireValue(GetAllChildDataPaths(dataStructure, groupPath, DataObject::Type::ImageGeom));
  REQUIRE(geoms.size() == 4);

  struct Expected
  {
    std::string name;
    uint8 gray;
  };
  const std::vector<Expected> expected = {{.name = "Mosaic-ooc_a", .gray = ExpectedLuminosity(200, 100, 50, weights)},
                                          {.name = "Mosaic-ooc_b", .gray = ExpectedLuminosity(10, 20, 30, weights)},
                                          {.name = "Mosaic-ooc_c", .gray = ExpectedLuminosity(255, 128, 64, weights)},
                                          {.name = "Mosaic-ooc_d", .gray = ExpectedLuminosity(30, 60, 90, weights)}};
  for(const auto& e : expected)
  {
    const DataPath arrPath = groupPath.createChildPath(e.name).createChildPath("Tile Data").createChildPath("Image");
    const auto& arr = dataStructure.getDataRefAs<UInt8ArrayType>(arrPath);
    REQUIRE(arr.getNumberOfComponents() == 1);
    REQUIRE(RequireTupleCount(arr.getNumberOfTuples()) == 12); // 4*3
    for(usize i = 0; i < RequireTupleCount(arr.getNumberOfTuples()); i++)
    {
      REQUIRE(arr[i] == e.gray);
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

// Exercises the per-instance metadata cache: a second preflight/execute on the SAME filter instance
// with unchanged inputs must produce identical, correct output (a stale cache would corrupt it), and
// a parameter edit (the image-geometry prefix) between runs must be honored (the cache must not serve
// stale, prefix-dependent names -- only the file-derived parse + metadata are cached).
TEST_CASE("NXImageProcessing::ImportFijiMontageFilter: metadata cache correctness across repeated runs", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  unit_test::LoadPlugins();

  const fs::path dir = FijiOutputDir();
  WriteGrayTile(dir / "cache_a.png", 3, 2, 11);
  WriteGrayTile(dir / "cache_b.png", 3, 2, 22);
  const fs::path cfg = dir / "TileConfiguration_cache.txt";
  WriteConfig(cfg, {"dim = 2", "# Define the image coordinates", "cache_a.png; ; (0.0, 0.0)", "cache_b.png; ; (100.0, 0.0)"});

  ImportFijiMontageFilter filter; // one instance -> its cache persists across the calls below

  auto runInto = [&](DataStructure& dataStructure, Arguments& args) {
    auto pre = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(pre.output_actions);
    auto exec = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(exec.result);
  };

  // First run (cold cache).
  DataStructure ds1;
  Arguments args1 = MakeFijiArgs(cfg, /*parentGroup=*/true, /*changeOrigin=*/false, {0.0f, 0.0f, 0.0f});
  runInto(ds1, args1);

  // Second run (warm cache), identical inputs -> identical output.
  DataStructure ds2;
  Arguments args2 = MakeFijiArgs(cfg, /*parentGroup=*/true, /*changeOrigin=*/false, {0.0f, 0.0f, 0.0f});
  runInto(ds2, args2);

  const DataPath groupPath({"Zen DataGroup"});
  for(const std::string& name : {std::string("Mosaic-cache_a"), std::string("Mosaic-cache_b")})
  {
    const DataPath arrPath = groupPath.createChildPath(name).createChildPath("Tile Data").createChildPath("Image");
    const auto& a1 = ds1.getDataRefAs<UInt8ArrayType>(arrPath);
    const auto& a2 = ds2.getDataRefAs<UInt8ArrayType>(arrPath);
    REQUIRE(RequireTupleCount(a1.getNumberOfTuples()) == RequireTupleCount(a2.getNumberOfTuples()));
    for(usize i = 0; i < RequireTupleCount(a1.getNumberOfTuples()); i++)
    {
      REQUIRE(a1[i] == a2[i]);
    }
  }

  // Third run on the SAME instance with a different prefix: the cache must not serve stale names.
  DataStructure ds3;
  Arguments args3 = MakeFijiArgs(cfg, /*parentGroup=*/true, /*changeOrigin=*/false, {0.0f, 0.0f, 0.0f});
  args3.insertOrAssign(ImportFijiMontageFilter::k_DataContainerPath_Key, std::make_any<std::string>("Tile-"));
  runInto(ds3, args3);

  std::vector<DataPath> geoms = unit_test::RequireValue(GetAllChildDataPaths(ds3, groupPath, DataObject::Type::ImageGeom));
  REQUIRE(geoms.size() == 2);
  (void)FindGeomByName(geoms, "Tile-cache_a"); // new prefix honored despite the warm cache
  (void)FindGeomByName(geoms, "Tile-cache_b");
  const auto& renamed = ds3.getDataRefAs<UInt8ArrayType>(groupPath.createChildPath("Tile-cache_a").createChildPath("Tile Data").createChildPath("Image"));
  for(usize i = 0; i < RequireTupleCount(renamed.getNumberOfTuples()); i++)
  {
    REQUIRE(renamed[i] == 11);
  }
}

namespace
{
// Minimal uncompressed TIFF. The normal writer does not support 2 or 5 samples.
void WriteC02Tile(const fs::path& path, const std::vector<uint8>& pixel, bool zeroXResolution = false)
{
  const uint32 count = static_cast<uint32>(pixel.size());
  uint16 extras = 0;
  if(count == 2)
  {
    extras = 1;
  }
  else if(count > 3)
  {
    extras = static_cast<uint16>(count - 3);
  }
  const uint16 entries = static_cast<uint16>((extras == 0 ? 10 : 11) + (zeroXResolution ? 1 : 0));
  const uint32 bitsOffset = 8 + 2 + (entries * 12) + 4;
  const uint32 resolutionOffset = bitsOffset + (count > 2 ? count * 2 : 0);
  const uint32 pixelsOffset = resolutionOffset + (zeroXResolution ? 8 : 0);
  std::ofstream out(path, std::ios::binary);
  REQUIRE(out.is_open());
  auto u16 = [&](uint16 value) {
    out.put(static_cast<char>(value & 255));
    out.put(static_cast<char>((value >> 8) & 255));
  };
  auto u32 = [&](uint32 value) {
    u16(static_cast<uint16>(value & 65535));
    u16(static_cast<uint16>(value >> 16));
  };
  struct TiffEntry
  {
    uint16 tag;
    uint16 type;
    uint32 count;
    uint32 value;
  };
  auto entry = [&](const TiffEntry& item) {
    u16(item.tag);
    u16(item.type);
    u32(item.count);
    u32(item.value);
  };
  out.put('I');
  out.put('I');
  u16(42);
  u32(8);
  u16(entries);
  entry({.tag = 256, .type = 4, .count = 1, .value = 2});
  entry({.tag = 257, .type = 4, .count = 1, .value = 2});
  uint32 bitsValue = bitsOffset;
  if(count == 1)
  {
    bitsValue = 8;
  }
  else if(count == 2)
  {
    bitsValue = 0x00080008;
  }
  entry({.tag = 258, .type = 3, .count = count, .value = bitsValue});
  entry({.tag = 259, .type = 3, .count = 1, .value = 1});
  entry({.tag = 262, .type = 3, .count = 1, .value = count < 3 ? 1U : 2U});
  entry({.tag = 273, .type = 4, .count = 1, .value = pixelsOffset});
  entry({.tag = 277, .type = 3, .count = 1, .value = count});
  entry({.tag = 278, .type = 4, .count = 1, .value = 2});
  entry({.tag = 279, .type = 4, .count = 1, .value = 4 * count});
  if(zeroXResolution)
  {
    entry({.tag = 282, .type = 5, .count = 1, .value = resolutionOffset});
  }
  entry({.tag = 284, .type = 3, .count = 1, .value = 1});
  if(extras != 0)
  {
    entry({.tag = 338, .type = 3, .count = extras, .value = 2});
  }
  u32(0);
  if(count > 2)
  {
    for(uint32 i = 0; i < count; i++)
    {
      u16(8);
    }
  }
  if(zeroXResolution)
  {
    u32(0);
    u32(1);
  }
  for(int i = 0; i < 4; i++)
  {
    for(const uint8 value : pixel)
    {
      out.put(static_cast<char>(value));
    }
  }
  out.close();
  REQUIRE(out.good());
  auto imageIO = CreateImageIO(path);
  SIMPLNX_RESULT_REQUIRE_VALID(imageIO);
  auto metadata = imageIO.value()->readMetadata(path);
  SIMPLNX_RESULT_REQUIRE_VALID(metadata);
  REQUIRE(metadata.value().num_components == count);
  REQUIRE(metadata.value().width == 2);
  REQUIRE(metadata.value().height == 2);
  REQUIRE(metadata.value().data_type == DataType::uint8);
  std::vector<uint8> actual(4 * static_cast<usize>(count));
  auto readResult = imageIO.value()->readPixelData(path, actual);
  SIMPLNX_RESULT_REQUIRE_VALID(readResult);
  for(usize i = 0; i < actual.size(); i++)
  {
    REQUIRE(actual[i] == pixel[i % count]);
  }
}
} // namespace

TEST_CASE("NXImageProcessing::ImportFijiMontage: grayscale rejects unsupported components", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  const auto appPtr = Application::GetOrCreateInstance();
  REQUIRE(appPtr != nullptr);
  const auto count = GENERATE(2, 5);
  const fs::path dir = FijiOutputDir();
  const std::string name = fmt::format("c02_bad_{}.tif", count);
  WriteC02Tile(dir / name, std::vector<uint8>(count, 42));
  WriteC02Tile(dir / "c02_before_bad.tif", {64});
  const fs::path cfg = dir / fmt::format("c02_bad_{}.txt", count);
  WriteConfig(cfg, {"dim = 2", "# Define the image coordinates", "c02_before_bad.tif; ; (0, 0)", fmt::format("{}; ; (2, 0)", name)});
  const ImportFijiMontageFilter filter;
  const DataStructure dataStructure;
  auto args = MakeFijiArgs(cfg, true, false, {0, 0, 0});
  args.insertOrAssign(ImportFijiMontageFilter::k_ConvertToGrayScale_Key, std::make_any<bool>(true));
  auto result = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE_FALSE(result.output_actions.errors().empty());
  REQUIRE(result.output_actions.errors().front().code == -35927);
}

TEST_CASE("NXImageProcessing::ImportFijiMontage: accepted components and grayscale", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  const fs::path dir = FijiOutputDir();
  WriteC02Tile(dir / "c02_scalar.tif", {64});
  WriteC02Tile(dir / "c02_rgb.tif", {200, 100, 50});
  WriteC02Tile(dir / "c02_rgba.tif", {200, 100, 50, 3});
  const fs::path cfg = dir / "c02_mixed.txt";
  WriteConfig(cfg, {"dim = 2", "# Define the image coordinates", "c02_scalar.tif; ; (0, 0)", "c02_rgb.tif; ; (2, 0)", "c02_rgba.tif; ; (4, 0)"});
  const ImportFijiMontageFilter filter;
  auto args = MakeFijiArgs(cfg, true, false, {0, 0, 0});
  args.insertOrAssign(ImportFijiMontageFilter::k_ColorWeights_Key, std::make_any<VectorFloat32ParameterType::ValueType>(std::vector<float32>{0.25f, 0.5f, 0.25f}));
  for(const bool gray : {false, true})
  {
    DataStructure dataStructure;
    args.insertOrAssign(ImportFijiMontageFilter::k_ConvertToGrayScale_Key, std::make_any<bool>(gray));
    auto pre = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(pre.output_actions);
    if(gray)
    {
      auto result = scope.executeFilter(filter, dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    }
    else
    {
      auto result = filter.execute(dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    }
    for(const auto& [name, components, expected] : std::vector<std::tuple<std::string, usize, std::vector<uint8>>>{{"scalar", 1, {64}}, {"rgb", 3, {200, 100, 50}}, {"rgba", 4, {200, 100, 50, 3}}})
    {
      const DataPath path({"Zen DataGroup", "Mosaic-c02_" + name, "Tile Data", "Image"});
      REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt8ArrayType>(path));
      const auto& arr = dataStructure.getDataRefAs<UInt8ArrayType>(path);
      REQUIRE(RequireTupleCount(arr.getNumberOfTuples()) == 4);
      REQUIRE(arr.getNumberOfComponents() == (gray ? 1 : components));
      for(usize i = 0; i < arr.getSize(); i++)
      {
        REQUIRE(arr[i] == (gray ? (components == 1 ? 64 : 113) : expected[i % components]));
      }
    }
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("NXImageProcessing::ImportFijiMontage: real OOC grayscale", "[NXImageProcessing][ImportFijiMontageFilter][.OocStoreContract]")
{
  const auto appPtr = Application::GetOrCreateInstance();
  REQUIRE(appPtr != nullptr);
  REQUIRE(Application::Instance()->getIOManager("HDF5-OOC") != nullptr);
  const unit_test::PreferencesSentinel sentinel(DataStorageMode::ForceOutOfCore, 1);
  const fs::path dir = FijiOutputDir();
  const std::vector<std::pair<std::string, std::vector<uint8>>> inputs = {{"scalar", {64}}, {"rgb", {200, 100, 50}}, {"rgba", {200, 100, 50, 3}}};
  for(const auto& [name, pixel] : inputs)
  {
    const std::string file = "c02_ooc_" + name + ".tif";
    WriteC02Tile(dir / file, pixel);
    const fs::path cfg = dir / ("c02_ooc_" + name + ".txt");
    WriteConfig(cfg, {"dim = 2", "# Define the image coordinates", file + "; ; (0, 0)"});
    const ImportFijiMontageFilter filter;
    auto args = MakeFijiArgs(cfg, true, false, {0, 0, 0});
    args.insertOrAssign(ImportFijiMontageFilter::k_ColorWeights_Key, std::make_any<VectorFloat32ParameterType::ValueType>(std::vector<float32>{0.25f, 0.5f, 0.25f}));
    uint64 baseline = 0;
    for(const bool gray : {false, true})
    {
      DataStructure dataStructure;
      args.insertOrAssign(ImportFijiMontageFilter::k_ConvertToGrayScale_Key, std::make_any<bool>(gray));
      ResetAlgorithmPathExecutionCounts();
      auto result = filter.execute(dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(result.result);
      const auto count = GetAlgorithmPathExecutionCounts().out_of_core_on_out_of_core_store;
      if(!gray)
      {
        baseline = count;
      }
      else
      {
        REQUIRE(count == baseline + (pixel.size() == 1 ? 0 : 1));
      }
      const DataPath path({"Zen DataGroup", "Mosaic-c02_ooc_" + name, "Tile Data", "Image"});
      REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt8ArrayType>(path));
      const auto& array = dataStructure.getDataRefAs<UInt8ArrayType>(path);
      REQUIRE(array.getDataStoreRef().getDataFormat() == "HDF5-OOC");
      REQUIRE(array.getNumberOfComponents() == (gray ? 1 : pixel.size()));
      for(usize i = 0; i < array.getSize(); i++)
      {
        REQUIRE(array[i] == (gray ? (pixel.size() == 1 ? 64 : 113) : pixel[i % pixel.size()]));
      }
      unit_test::CheckArraysInheritTupleDims(dataStructure);
    }
  }
}

TEST_CASE("NXImageProcessing::ImportFijiMontage: datatype conversion before grayscale", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  const auto appPtr = Application::GetOrCreateInstance();
  REQUIRE(appPtr != nullptr);
  const fs::path dir = FijiOutputDir();
  WriteC02Tile(dir / "c02_type_scalar.tif", {64});
  WriteC02Tile(dir / "c02_type_rgb.tif", {200, 100, 50});
  WriteC02Tile(dir / "c02_type_rgba.tif", {200, 100, 50, 3});
  const fs::path cfg = dir / "c02_type_mixed.txt";
  WriteConfig(cfg, {"dim = 2", "# Define the image coordinates", "c02_type_scalar.tif; ; (0, 0)", "c02_type_rgb.tif; ; (2, 0)", "c02_type_rgba.tif; ; (4, 0)"});
  const ImportFijiMontageFilter filter;
  DataStructure dataStructure;
  auto args = MakeFijiArgs(cfg, true, false, {0, 0, 0});
  args.insertOrAssign(ImportFijiMontageFilter::k_ConvertToGrayScale_Key, std::make_any<bool>(true));
  args.insertOrAssign(ImportFijiMontageFilter::k_ChangeDataType_Key, std::make_any<bool>(true));
  args.insertOrAssign(ImportFijiMontageFilter::k_ImageDataType_Key, std::make_any<ChoicesParameter::ValueType>(1));
  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().size() == 2);
  for(const auto& warning : result.result.warnings())
  {
    REQUIRE(warning.code == -35932);
  }
  for(const auto& [name, expected] : std::vector<std::pair<std::string, std::vector<uint16>>>{{"scalar", {16448}}, {"rgb", {51400, 25700, 12850}}, {"rgba", {51400, 25700, 12850, 771}}})
  {
    const DataPath path({"Zen DataGroup", "Mosaic-c02_type_" + name, "Tile Data", "Image"});
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt16ArrayType>(path));
    const auto& array = dataStructure.getDataRefAs<UInt16ArrayType>(path);
    REQUIRE(RequireTupleCount(array.getNumberOfTuples()) == 4);
    REQUIRE(array.getNumberOfComponents() == expected.size());
    for(usize i = 0; i < array.getSize(); i++)
    {
      REQUIRE(array[i] == expected[i % expected.size()]);
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ImportFijiMontage: grayscale feeds scalar pipeline filter", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  const usize components = GENERATE(usize{3}, usize{4});
  CAPTURE(components);
  const fs::path dir = FijiOutputDir();
  const std::string file = fmt::format("c02_pipeline_{}.tif", components);
  const fs::path imagePath = dir / file;
  auto imageIO = CreateImageIO(imagePath);
  SIMPLNX_RESULT_REQUIRE_VALID(imageIO);
  ImageMetadata metadata;
  metadata.width = 2;
  metadata.height = 2;
  metadata.num_components = components;
  metadata.data_type = DataType::uint8;
  constexpr std::array<uint8, 4> k_Intensities = {10, 20, 30, 40};
  // Size the vector up front to avoid a gcc 13 -Wstringop-overflow false positive from vector::insert.
  std::vector<uint8> pixels(k_Intensities.size() * components);
  for(usize pixel = 0; pixel < k_Intensities.size(); pixel++)
  {
    pixels[pixel * components] = k_Intensities[pixel];
    pixels[pixel * components + 1] = k_Intensities[pixel];
    pixels[pixel * components + 2] = k_Intensities[pixel];
    if(components == 4)
    {
      pixels[pixel * components + 3] = 3;
    }
  }
  auto writeResult = imageIO.value()->writePixelData(imagePath, pixels, metadata);
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  const fs::path cfg = dir / fmt::format("c02_pipeline_{}.txt", components);
  WriteConfig(cfg, {"dim = 2", "# Define the image coordinates", file + "; ; (0, 0)"});
  auto montageArgs = MakeFijiArgs(cfg, true, false, {0, 0, 0});
  montageArgs.insertOrAssign(ImportFijiMontageFilter::k_ConvertToGrayScale_Key, std::make_any<bool>(true));
  montageArgs.insertOrAssign(ImportFijiMontageFilter::k_ColorWeights_Key, std::make_any<VectorFloat32ParameterType::ValueType>(std::vector<float32>{0.25f, 0.5f, 0.25f}));
  const DataPath geometryPath({"Zen DataGroup", fmt::format("Mosaic-c02_pipeline_{}", components)});
  const DataPath inputPath = geometryPath.createChildPath("Tile Data").createChildPath("Image");
  Arguments normalizeArgs;
  normalizeArgs.insertOrAssign(NormalizeImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(geometryPath));
  normalizeArgs.insertOrAssign(NormalizeImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  normalizeArgs.insertOrAssign(NormalizeImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Normalized"));
  Pipeline pipeline;
  REQUIRE(pipeline.push_back(std::make_unique<ImportFijiMontageFilter>(), montageArgs));
  REQUIRE(pipeline.push_back(std::make_unique<NormalizeImageFilter>(), normalizeArgs));
  const std::atomic_bool cancel = false;
  DataStructure preflightData;
  REQUIRE(pipeline.preflight(preflightData, cancel));
  REQUIRE_NOTHROW(preflightData.getDataRefAs<UInt8ArrayType>(inputPath));
  const auto& placeholder = preflightData.getDataRefAs<UInt8ArrayType>(inputPath);
  REQUIRE(placeholder.getNumberOfComponents() == 1);
  REQUIRE(placeholder.getComponentShape() == ShapeType{1});
  DataStructure outputData;
  scope.execute([&] { REQUIRE(pipeline.execute(outputData, cancel)); });
  REQUIRE_NOTHROW(outputData.getDataRefAs<UInt8ArrayType>(inputPath));
  const auto& input = outputData.getDataRefAs<UInt8ArrayType>(inputPath);
  REQUIRE(input.getNumberOfComponents() == 1);
  REQUIRE(input.getComponentShape() == ShapeType{1});
  REQUIRE(RequireTupleCount(input.getNumberOfTuples()) == 4);
  const std::vector<uint8> expected{10, 20, 30, 40};
  for(usize i = 0; i < expected.size(); i++)
  {
    REQUIRE(input[i] == expected[i]);
  }
  REQUIRE_NOTHROW(outputData.getDataRefAs<Float64ArrayType>(inputPath.replaceName("Normalized")));
  const auto& output = outputData.getDataRefAs<Float64ArrayType>(inputPath.replaceName("Normalized"));
  REQUIRE(output.getNumberOfComponents() == 1);
  REQUIRE(output.getComponentShape() == ShapeType{1});
  REQUIRE(RequireTupleCount(output.getNumberOfTuples()) == 4);
  // Mean = 25, sample variance = 500/3. Each result is (intensity - 25) / sqrt(500/3).
  const std::vector<float64> normalized{-1.161895, -0.387298, 0.387298, 1.161895};
  for(usize i = 0; i < normalized.size(); i++)
  {
    REQUIRE(output[i] == Approx(normalized[i]).margin(1.0e-6));
  }
  unit_test::CheckArraysInheritTupleDims(outputData);
}

TEST_CASE("NXImageProcessing::ImportFijiMontage: failed color tile retains scalar shape", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  const usize components = GENERATE(usize{3}, usize{4});
  CAPTURE(components);
  const fs::path dir = FijiOutputDir();
  WriteC02Tile(dir / "c02_partial_good.tif", {64, 64, 64});
  const std::string badName = fmt::format("c02_partial_bad_{}.tif", components);
  const fs::path badPath = dir / badName;
  WriteC02Tile(badPath, std::vector<uint8>(components, 42));
  const auto size = fs::file_size(badPath);
  REQUIRE(size > 4 * components);
  fs::resize_file(badPath, size - (4 * components));
  auto imageIO = CreateImageIO(badPath);
  SIMPLNX_RESULT_REQUIRE_VALID(imageIO);
  auto metadata = imageIO.value()->readMetadata(badPath);
  SIMPLNX_RESULT_REQUIRE_VALID(metadata);
  REQUIRE(metadata.value().num_components == components);
  std::vector<uint8> pixels(4 * components);
  auto readResult = imageIO.value()->readPixelData(badPath, pixels);
  SIMPLNX_RESULT_REQUIRE_INVALID(readResult);
  const fs::path cfg = dir / fmt::format("c02_partial_{}.txt", components);
  WriteConfig(cfg, {"dim = 2", "# Define the image coordinates", "c02_partial_good.tif; ; (0, 0)", badName + "; ; (2, 0)"});
  const ImportFijiMontageFilter filter;
  auto args = MakeFijiArgs(cfg, true, false, {0, 0, 0});
  args.insertOrAssign(ImportFijiMontageFilter::k_ConvertToGrayScale_Key, std::make_any<bool>(true));
  args.insertOrAssign(ImportFijiMontageFilter::k_ColorWeights_Key, std::make_any<VectorFloat32ParameterType::ValueType>(std::vector<float32>{0.25f, 0.5f, 0.25f}));
  const DataPath badArrayPath({"Zen DataGroup", fmt::format("Mosaic-c02_partial_bad_{}", components), "Tile Data", "Image"});
  const DataPath goodArrayPath({"Zen DataGroup", "Mosaic-c02_partial_good", "Tile Data", "Image"});
  DataStructure preflightData;
  auto preflight = filter.preflight(preflightData, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  auto actionsResult = preflight.output_actions.value().applyAll(preflightData, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(actionsResult);
  REQUIRE_NOTHROW(preflightData.getDataRefAs<UInt8ArrayType>(badArrayPath));
  REQUIRE(preflightData.getDataRefAs<UInt8ArrayType>(badArrayPath).getComponentShape() == ShapeType{1});
  DataStructure outputData;
  auto result = scope.executeFilter(filter, outputData, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().size() == 1);
  REQUIRE(result.result.warnings().front().code == -35940);
  REQUIRE_NOTHROW(outputData.getDataRefAs<UInt8ArrayType>(goodArrayPath));
  const auto& good = outputData.getDataRefAs<UInt8ArrayType>(goodArrayPath);
  REQUIRE(good.getComponentShape() == ShapeType{1});
  REQUIRE(good.getSize() == 4);
  for(usize i = 0; i < good.getSize(); i++)
  {
    REQUIRE(good[i] == 64);
  }
  REQUIRE_NOTHROW(outputData.getDataRefAs<UInt8ArrayType>(badArrayPath));
  const auto& failed = outputData.getDataRefAs<UInt8ArrayType>(badArrayPath);
  REQUIRE(failed.getComponentShape() == ShapeType{1});
  REQUIRE(RequireTupleCount(failed.getNumberOfTuples()) == 4);
  for(usize i = 0; i < failed.getSize(); i++)
  {
    REQUIRE(failed[i] == 0);
  }
  unit_test::CheckArraysInheritTupleDims(outputData);
}

TEST_CASE("NXImageProcessing::ImportFijiMontage: failed color tile real OOC zeros", "[NXImageProcessing][ImportFijiMontageFilter][.OocStoreContract]")
{
  const usize components = GENERATE(usize{3}, usize{4});
  CAPTURE(components);
  const auto appPtr = Application::GetOrCreateInstance();
  REQUIRE(appPtr != nullptr);
  REQUIRE(Application::Instance()->getIOManager("HDF5-OOC") != nullptr);
  const unit_test::PreferencesSentinel sentinel(DataStorageMode::ForceOutOfCore, 1);
  const fs::path dir = FijiOutputDir();
  WriteC02Tile(dir / "c02_ooc_partial_good.tif", {64, 64, 64});
  const std::string badName = fmt::format("c02_ooc_partial_bad_{}.tif", components);
  const fs::path badPath = dir / badName;
  WriteC02Tile(badPath, std::vector<uint8>(components, 42));
  const auto size = fs::file_size(badPath);
  REQUIRE(size > 4 * components);
  fs::resize_file(badPath, size - (4 * components));
  auto imageIO = CreateImageIO(badPath);
  SIMPLNX_RESULT_REQUIRE_VALID(imageIO);
  auto metadata = imageIO.value()->readMetadata(badPath);
  SIMPLNX_RESULT_REQUIRE_VALID(metadata);
  REQUIRE(metadata.value().num_components == components);
  std::vector<uint8> pixels(4 * components);
  auto readResult = imageIO.value()->readPixelData(badPath, pixels);
  SIMPLNX_RESULT_REQUIRE_INVALID(readResult);
  const fs::path cfg = dir / fmt::format("c02_ooc_partial_{}.txt", components);
  WriteConfig(cfg, {"dim = 2", "# Define the image coordinates", "c02_ooc_partial_good.tif; ; (0, 0)", badName + "; ; (2, 0)"});
  const ImportFijiMontageFilter filter;
  auto args = MakeFijiArgs(cfg, true, false, {0, 0, 0});
  args.insertOrAssign(ImportFijiMontageFilter::k_ConvertToGrayScale_Key, std::make_any<bool>(true));
  args.insertOrAssign(ImportFijiMontageFilter::k_ColorWeights_Key, std::make_any<VectorFloat32ParameterType::ValueType>(std::vector<float32>{0.25f, 0.5f, 0.25f}));
  DataStructure outputData;
  auto result = filter.execute(outputData, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().size() == 1);
  REQUIRE(result.result.warnings().front().code == -35940);
  const DataPath badArrayPath({"Zen DataGroup", fmt::format("Mosaic-c02_ooc_partial_bad_{}", components), "Tile Data", "Image"});
  REQUIRE_NOTHROW(outputData.getDataRefAs<UInt8ArrayType>(badArrayPath));
  const auto& failed = outputData.getDataRefAs<UInt8ArrayType>(badArrayPath);
  REQUIRE(failed.getDataStoreRef().getDataFormat() == "HDF5-OOC");
  REQUIRE(failed.getComponentShape() == ShapeType{1});
  REQUIRE(RequireTupleCount(failed.getNumberOfTuples()) == 4);
  for(usize i = 0; i < failed.getSize(); i++)
  {
    REQUIRE(failed[i] == 0);
  }
  const DataPath goodArrayPath({"Zen DataGroup", "Mosaic-c02_ooc_partial_good", "Tile Data", "Image"});
  REQUIRE_NOTHROW(outputData.getDataRefAs<UInt8ArrayType>(goodArrayPath));
  const auto& good = outputData.getDataRefAs<UInt8ArrayType>(goodArrayPath);
  REQUIRE(good.getDataStoreRef().getDataFormat() == "HDF5-OOC");
  REQUIRE(good.getComponentShape() == ShapeType{1});
  REQUIRE(good.getSize() == 4);
  for(usize i = 0; i < good.getSize(); i++)
  {
    REQUIRE(good[i] == 64);
  }
  unit_test::CheckArraysInheritTupleDims(outputData);
}

TEST_CASE("NXImageProcessing::ImportFijiMontage: imports arbitrary components when grayscale is off", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  const usize components = GENERATE(usize{2}, usize{5});
  CAPTURE(components);
  const fs::path dir = FijiOutputDir();
  const std::string filename = fmt::format("unconverted_{}.tif", components);
  WriteC02Tile(dir / filename, std::vector<uint8>(components, 42));
  const fs::path config = dir / fmt::format("unconverted_{}.txt", components);
  WriteConfig(config, {"dim = 2", "# Define the image coordinates", filename + "; ; (0, 0)"});
  const ImportFijiMontageFilter filter;
  auto args = MakeFijiArgs(config, true, false, {0, 0, 0});
  args.insertOrAssign(ImportFijiMontageFilter::k_ConvertToGrayScale_Key, std::make_any<bool>(false));
  DataStructure dataStructure;
  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const DataPath path({"Zen DataGroup", fmt::format("Mosaic-unconverted_{}", components), "Tile Data", "Image"});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt8ArrayType>(path));
  const auto& output = dataStructure.getDataRefAs<UInt8ArrayType>(path);
  REQUIRE(output.getComponentShape() == ShapeType{components});
  REQUIRE(RequireTupleCount(output.getNumberOfTuples()) == 4);
  for(usize i = 0; i < output.getSize(); i++)
  {
    REQUIRE(output[i] == 42);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ImportFijiMontage: grayscale action clone preserves file components", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  const fs::path dir = FijiOutputDir();
  WriteC02Tile(dir / "clone_rgb.tif", {200, 100, 50});
  const fs::path config = dir / "clone_rgb.txt";
  WriteConfig(config, {"dim = 2", "# Define the image coordinates", "clone_rgb.tif; ; (0, 0)"});
  const ImportFijiMontageFilter filter;
  auto args = MakeFijiArgs(config, true, false, {0, 0, 0});
  args.insertOrAssign(ImportFijiMontageFilter::k_ConvertToGrayScale_Key, std::make_any<bool>(true));
  DataStructure originalData;
  DataStructure clonedData;
  auto preflight = filter.preflight(originalData, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const DataPath path({"Zen DataGroup", "Mosaic-clone_rgb", "Tile Data", "Image"});
  bool foundArrayAction = false;
  for(const auto& action : preflight.output_actions.value().actions)
  {
    const auto* arrayActionPtr = dynamic_cast<const CreateArrayAction*>(action.get());
    if(arrayActionPtr != nullptr && arrayActionPtr->path() == path)
    {
      foundArrayAction = true;
      REQUIRE(arrayActionPtr->componentDims() == ShapeType{1});
    }
    auto clone = action->clone();
    REQUIRE(clone != nullptr);
    auto originalResult = action->apply(originalData, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(originalResult);
    auto cloneResult = clone->apply(clonedData, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(cloneResult);
  }
  REQUIRE(foundArrayAction);
  for(const auto* dataPtr : {&originalData, &clonedData})
  {
    REQUIRE_NOTHROW(dataPtr->getDataRefAs<UInt8ArrayType>(path));
    const auto& array = dataPtr->getDataRefAs<UInt8ArrayType>(path);
    REQUIRE(array.getComponentShape() == ShapeType{3});
    REQUIRE(RequireTupleCount(array.getNumberOfTuples()) == 4);
    unit_test::CheckArraysInheritTupleDims(*dataPtr);
  }
}

TEST_CASE("NXImageProcessing::ImportFijiMontageFilter: rejects a nonfinite tile origin", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  const auto config = FijiOutputDir() / "BadTileOrigin.txt";
  WriteConfig(config, {"dim = 2", "# Define the image coordinates", "tile.png; ; (nan, 2)"});
  Arguments args;
  args.insertOrAssign(ImportFijiMontageFilter::k_InputFile_Key, config);
  DataStructure dataStructure;
  const auto result = ImportFijiMontageFilter{}.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  CHECK(result.output_actions.errors().front().code == ImageGeom::k_InvalidOrigin);
  CHECK(result.output_actions.errors().front().message.find("line 3") != std::string::npos);
  CHECK(result.output_actions.errors().front().message.find(config.string()) != std::string::npos);
}

TEST_CASE("NXImageProcessing::ImportFijiMontageFilter: tile geometry uses configuration coordinates and unit spacing", "[NXImageProcessing][ImportFijiMontageFilter]")
{
  const auto dir = FijiOutputDir();
  const auto tile = dir / "ZeroResolution.tif";
  WriteC02Tile(tile, {9}, true);
  const auto tileIO = CreateImageIO(tile);
  SIMPLNX_RESULT_REQUIRE_VALID(tileIO);
  const auto metadata = tileIO.value()->readMetadata(tile);
  SIMPLNX_RESULT_REQUIRE_VALID(metadata);
  REQUIRE(unit_test::RequireValue(metadata.value().spacing)[0] == 0.0F);

  const auto config = dir / "TileCoordinates.txt";
  WriteConfig(config, {"dim = 2", "# Define the image coordinates", "ZeroResolution.tif; ; (10, 20)"});
  auto args = MakeFijiArgs(config, true, false, {0, 0, 0});
  DataStructure dataStructure;
  const auto result = ImportFijiMontageFilter{}.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  CHECK(result.result.warnings().empty());
  const DataPath geometry({"Zen DataGroup", "Mosaic-ZeroResolution"});
  unit_test::RequireReaderGeometry(dataStructure, geometry, {10, 20, 0}, {1, 1, 1});
  const auto& pixels = unit_test::GetRequiredData<UInt8ArrayType>(dataStructure, geometry.createChildPath("Tile Data").createChildPath("Image"));
  REQUIRE(pixels.getSize() == 4);
  for(usize i = 0; i < pixels.getSize(); ++i)
  {
    CHECK(pixels[i] == 9);
  }
}
