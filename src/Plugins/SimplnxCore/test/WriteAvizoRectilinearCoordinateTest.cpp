#include "AvizoWriterFailureTestUtilities.hpp"
#include "SimplnxCore/Filters/WriteAvizoRectilinearCoordinateFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/UnitTest/CellTupleCountTest.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <catch2/catch.hpp>

#include <array>
#include <bit>
#include <filesystem>
#include <fmt/format.h>
#include <fstream>
#include <string>

using namespace nx::core;
namespace fs = std::filesystem;

TEST_CASE("SimplnxCore::WriteAvizoRectilinearCoordinateFilter: Cell centers and label order", "[SimplnxCore][WriteAvizoRectilinearCoordinateFilter]")
{
  using FilterType = WriteAvizoRectilinearCoordinateFilter;
  const bool binary = GENERATE(false, true);
  const bool tinySpacing = GENERATE(false, true);
  CAPTURE(binary, tinySpacing);

  // Issues #1824 and #1825. The singleton Z axis still has one sample at its cell center.
  DataStructure dataStructure;
  auto* imagePtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imagePtr != nullptr);
  imagePtr->setDimensions({3, 2, 1});
  const auto originResult = imagePtr->setOrigin({10, -5, tinySpacing ? 0.0F : 2.0F});
  SIMPLNX_RESULT_REQUIRE_VALID(originResult);
  const auto spacingResult = imagePtr->setSpacing({2, 3, tinySpacing ? 1.0e-7F : 4.0F});
  SIMPLNX_RESULT_REQUIRE_VALID(spacingResult);

  const ShapeType shape = {1, 2, 3};
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cells", TupleShapeType::FromStorage(shape), imagePtr->getId());
  REQUIRE(cellsPtr != nullptr);
  imagePtr->setCellData(*cellsPtr);
  const DataPath labelsPath({"Image", "Cells", "Labels"});
  auto* labelsPtr = Int32ArrayType::Create(dataStructure, "Labels", data_store_utilities::CreateDataStore<int32>(dataStructure, labelsPath, shape, {1}), cellsPtr->getId());
  REQUIRE(labelsPtr != nullptr);
  constexpr std::array<int32, 6> k_Labels = {101, 102, 103, 104, 105, 106};
  const auto copyResult = labelsPtr->getDataStoreRef().copyFromBuffer(0, k_Labels);
  SIMPLNX_RESULT_REQUIRE_VALID(copyResult);

  const fs::path path = fs::path(unit_test::k_BinaryTestOutputDir.view()) / fmt::format("RectilinearCenters_{}_{}.am", binary, tinySpacing);
  FilterType filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(FilterType::k_OutputFile_Key, std::make_any<fs::path>(path));
  args.insertOrAssign(FilterType::k_WriteBinaryFile_Key, std::make_any<bool>(binary));
  args.insertOrAssign(FilterType::k_GeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FilterType::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(labelsPath));
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto execution = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(execution.result);
  unit_test::CheckArraysInheritTupleDims(dataStructure);

  std::ifstream file(path, std::ios::binary);
  REQUIRE(file.is_open());
  std::string header;
  std::string line;
  while(std::getline(file, line) && !line.starts_with("@1"))
  {
    header += line + '\n';
  }
  REQUIRE(line.starts_with("@1"));
  constexpr const char* k_BinaryHeader = std::endian::native == std::endian::little ? "# AmiraMesh BINARY-LITTLE-ENDIAN 2.1\n" : "# AmiraMesh BINARY 2.1\n";
  CHECK(header.starts_with(binary ? k_BinaryHeader : "# AmiraMesh 3D ASCII 2.0\n"));
  CHECK(header.find("define Lattice 3 2 1\n") != std::string::npos);
  CHECK(header.find("define Coordinates 6\n") != std::string::npos);
  CHECK(header.find("Coordinates \"microns\"") != std::string::npos);
  CHECK(header.find("CoordType \"rectilinear\"") != std::string::npos);
  CHECK(header.find("Lattice { int FeatureIds } = @1") != std::string::npos);
  CHECK(header.find("Coordinates { float xyz } = @2") != std::string::npos);

  const auto checkBlock = [&file, binary](const auto& expected) {
    for(auto value : expected)
    {
      decltype(value) actual{};
      if(binary)
      {
        REQUIRE(static_cast<bool>(file.read(reinterpret_cast<char*>(&actual), sizeof(actual))));
      }
      else
      {
        REQUIRE(static_cast<bool>(file >> actual));
      }
      CHECK(actual == value);
    }
    if(binary)
    {
      CHECK(file.get() == '\n');
    }
    else
    {
      file >> std::ws;
    }
  };
  checkBlock(k_Labels);
  REQUIRE(static_cast<bool>(std::getline(file, line)));
  REQUIRE(line.starts_with("@2"));
  const std::array<float32, 6> centers = {11, 13, 15, -3.5F, -0.5F, tinySpacing ? 5.0e-8F : 4.0F};
  checkBlock(centers);
  CHECK(file.peek() == std::char_traits<char>::eof());
}

TEST_CASE("SimplnxCore::WriteAvizoRectilinearCoordinateFilter: SIMPL Backwards Compatibility", "[SimplnxCore][WriteAvizoRectilinearCoordinateFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "WriteAvizoRectilinearCoordinateFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<WriteAvizoRectilinearCoordinateFilter>::uuid);
  CHECK(args.value<FileSystemPathParameter::ValueType>(WriteAvizoRectilinearCoordinateFilter::k_OutputFile_Key) == fs::path("/test/path/file.txt"));
  CHECK(args.value<bool>(WriteAvizoRectilinearCoordinateFilter::k_WriteBinaryFile_Key) == true);
  CHECK(args.value<DataPath>(WriteAvizoRectilinearCoordinateFilter::k_GeometryPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<DataPath>(WriteAvizoRectilinearCoordinateFilter::k_FeatureIdsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<std::string>(WriteAvizoRectilinearCoordinateFilter::k_Units_Key) == "TestName");
}

TEST_CASE("SimplnxCore::WriteAvizoRectilinearCoordinateFilter: Geometry cell tuple count", "[SimplnxCore][WriteAvizoRectilinearCoordinateFilter][TupleCount]")
{
  unit_test::LoadPlugins();
  using FilterType = WriteAvizoRectilinearCoordinateFilter;
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image");
  unit_test::SetGridDimensionsAndCellData(imageGeomPtr, {2, 3, 2}, {12});
  REQUIRE(imageGeomPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());

  const usize tuples = GENERATE(usize{0}, usize{11}, usize{12}, usize{13});
  CAPTURE(tuples);

  // A matching input in another Attribute Matrix must remain valid.
  const auto inputPath = unit_test::CreateCellTupleCountInput<int32>(dataStructure, {tuples}, 1);

  FilterType filter;
  Arguments args;
  args.insertOrAssign(FilterType::k_GeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FilterType::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(FilterType::k_OutputFile_Key, std::make_any<fs::path>(fs::path(unit_test::k_BinaryTestOutputDir.view()) / "TupleCountWriteAvizoRectilinearCoordinate.txt"));

  const auto result = filter.preflight(dataStructure, args);
  if(tuples == 12)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    unit_test::RequireCellTupleCountError(result.output_actions, -5834, inputPath, tuples, "'Image' has 12 cells");
  }
}

TEST_CASE("SimplnxCore::WriteAvizoRectilinearCoordinateFilter: Source read failure preserves destination", "[SimplnxCore][WriteAvizoRectilinearCoordinateFilter][AvizoWriter]")
{
  unit_test::LoadPlugins();
  const bool writeBinary = GENERATE(false, true);
  const bool existingDestination = GENERATE(false, true);
  const bool throwAllocation = GENERATE(false, true);
  DYNAMIC_SECTION("binary=" << writeBinary << ", existing destination=" << existingDestination << ", allocation failure=" << throwAllocation)
  {
    auto store = std::make_shared<unit_test::avizo_writer_failure::SecondBlockFailureStore<DataStore<int32>>>(ShapeType{1, 1, 65537}, ShapeType{1}, std::optional<int32>{7});
    unit_test::avizo_writer_failure::CheckSecondBlockFailure<WriteAvizoRectilinearCoordinateFilter>(writeBinary, existingDestination, store, throwAllocation);
  }
}
