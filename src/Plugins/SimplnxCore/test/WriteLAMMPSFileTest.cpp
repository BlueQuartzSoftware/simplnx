#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include <catch2/catch.hpp>

#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateVertexGeometryAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include "SimplnxCore/Filters/WriteLAMMPSFileFilter.hpp"

#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <tuple>

namespace fs = std::filesystem;
using namespace nx::core;

namespace
{
const fs::path k_ExemplarFilePath = fs::path(fmt::format("{}/write_lammps_test/testing/LAMMPS_Grid.txt", unit_test::k_TestFilesDir));
const fs::path k_WrittenFilePath = fs::path(fmt::format("{}/LAMMPS.txt", unit_test::k_BinaryTestOutputDir));

std::vector<char> ReadIn(const fs::path& filePath)
{
  std::ifstream file(filePath.string(), std::ios_base::binary);

  if(file)
  {
    // get file size
    file.seekg(0, std::ios::end);
    std::streampos length = file.tellg();
    file.seekg(0, std::ios::beg);

    // read whole file into a vector
    std::vector<char> contents(length); // act as a buffer
    file.read(contents.data(), length);

    // build string from psuedo-buffer
    return contents;
  }
  return {};
}

void CompareResults()
{
  std::ifstream reference(k_ExemplarFilePath);
  std::ifstream actual(k_WrittenFilePath);
  REQUIRE(reference.is_open());
  REQUIRE(actual.is_open());

  // The reference uses six decimal places. Its half-integer coordinates are exact.
  std::string expectedLine;
  std::string actualLine;
  bool inAtoms = false;
  while(std::getline(reference, expectedLine))
  {
    REQUIRE(static_cast<bool>(std::getline(actual, actualLine)));
    if(expectedLine.ends_with("lo xhi") || expectedLine.ends_with("lo yhi") || expectedLine.ends_with("lo zhi"))
    {
      std::istringstream expectedBounds(expectedLine);
      std::istringstream actualBounds(actualLine);
      float64 expectedLo = 0;
      float64 expectedHi = 0;
      float64 actualLo = 0;
      float64 actualHi = 0;
      REQUIRE(static_cast<bool>(expectedBounds >> expectedLo >> expectedHi));
      REQUIRE(static_cast<bool>(actualBounds >> actualLo >> actualHi));
      std::string expectedAxis;
      std::string actualAxis;
      std::getline(expectedBounds, expectedAxis);
      std::getline(actualBounds, actualAxis);
      CHECK(actualAxis == expectedAxis);
      CHECK(actualLo == expectedLo);
      CHECK(actualHi == std::nextafter(expectedHi, std::numeric_limits<float64>::infinity()));
    }
    else if(inAtoms && !expectedLine.empty())
    {
      std::istringstream expectedRow(expectedLine);
      std::istringstream actualRow(actualLine);
      for(usize field = 0; field < 8; field++)
      {
        float64 expected = 0;
        float64 value = 0;
        REQUIRE(static_cast<bool>(expectedRow >> expected));
        REQUIRE(static_cast<bool>(actualRow >> value));
        REQUIRE(value == expected);
      }
      std::string extra;
      REQUIRE_FALSE(static_cast<bool>(actualRow >> extra));
    }
    else
    {
      REQUIRE(actualLine == expectedLine);
      if(expectedLine == "Atoms")
      {
        inAtoms = true;
      }
    }
  }
  CHECK(actual.peek() == std::char_traits<char>::eof());
}

const DataPath k_VertexGeom = DataPath({"LAMMPS Geometry"});
const DataPath k_AtomLabelsGeom = k_VertexGeom.createChildPath(constants::k_VertexDataWithSpaces).createChildPath("AtomFeature");
} // namespace

TEST_CASE("SimplnxCore::WriteLAMMPSFileFilter: Valid Filter Execution", "[SimplnxCore][WriteLAMMPSFileFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "write_lammps_test.tar.gz", "write_lammps_test");

  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/write_lammps_test/testing/lammps_precursor.dream3d", unit_test::k_TestFilesDir)));

  {
    // Instantiate the filter and an Arguments Object
    WriteLAMMPSFileFilter filter;
    Arguments args;

    // Create default Parameters for the filter.
    args.insertOrAssign(WriteLAMMPSFileFilter::k_OutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(k_WrittenFilePath));
    args.insertOrAssign(WriteLAMMPSFileFilter::k_VertexGeomPath, std::make_any<DataPath>(k_VertexGeom));
    args.insertOrAssign(WriteLAMMPSFileFilter::k_AtomLabelsPath_Key, std::make_any<DataPath>(k_AtomLabelsGeom));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  ::CompareResults();

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteLAMMPSFileFilter: Eight Vertices", "[SimplnxCore][WriteLAMMPSFileFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure;
  CreateVertexGeometryAction createGeometry(k_VertexGeom, 8, constants::k_VertexDataWithSpaces, VertexGeom::k_SharedVertexListName);
  auto geometryResult = createGeometry.apply(dataStructure, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(geometryResult);
  CreateArrayAction createLabels(DataType::int32, TupleShapeType({8}), {1}, k_AtomLabelsGeom);
  auto labelsResult = createLabels.apply(dataStructure, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(labelsResult);

  auto* verticesPtr = dataStructure.getDataAs<Float32ArrayType>(k_VertexGeom.createChildPath(VertexGeom::k_SharedVertexListName));
  auto* labelsPtr = dataStructure.getDataAs<Int32ArrayType>(k_AtomLabelsGeom);
  REQUIRE(verticesPtr != nullptr);
  REQUIRE(labelsPtr != nullptr);
  // Eight corners of a box, with distinct axis extents and two atom types.
  const std::array<float32, 24> coordinates = {0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 2.0F, 0.0F, 1.0F, 2.0F, 0.0F, 0.0F, 0.0F, 3.0F, 1.0F, 0.0F, 3.0F, 0.0F, 2.0F, 3.0F, 1.0F, 2.0F, 3.0F};
  const std::array<int32, 8> atomLabels = {1, 2, 1, 2, 2, 1, 2, 1};
  auto coordinatesWriteResult = verticesPtr->getDataStoreRef().copyFromBuffer(0, nonstd::span<const float32>(coordinates.data(), coordinates.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(coordinatesWriteResult);
  auto labelsWriteResult = labelsPtr->getDataStoreRef().copyFromBuffer(0, nonstd::span<const int32>(atomLabels.data(), atomLabels.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(labelsWriteResult);

  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "LAMMPSEightVertices.txt";
  auto outputFileGuard = MakeScopeGuard([&outputPath]() noexcept {
    std::error_code errorCode;
    fs::remove(outputPath, errorCode);
  });

  WriteLAMMPSFileFilter filter;
  Arguments args;
  args.insertOrAssign(WriteLAMMPSFileFilter::k_OutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(outputPath));
  args.insertOrAssign(WriteLAMMPSFileFilter::k_VertexGeomPath, std::make_any<DataPath>(k_VertexGeom));
  args.insertOrAssign(WriteLAMMPSFileFilter::k_AtomLabelsPath_Key, std::make_any<DataPath>(k_AtomLabelsGeom));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // Hand-written oracle: ids are one-based; labels and coordinates are unchanged.
  const std::string expected = "LAMMPS data file\n"
                               "\n"
                               "8 atoms\n"
                               "\n"
                               "2 atom types\n"
                               "\n"
                               "0 1.0000000000000002 xlo xhi\n"
                               "0 2.0000000000000004 ylo yhi\n"
                               "0 3.0000000000000004 zlo zhi\n"
                               "\n"
                               "Atoms\n"
                               "\n"
                               "1 1 0 0 0 0 0 0\n"
                               "2 2 1 0 0 0 0 0\n"
                               "3 1 0 2 0 0 0 0\n"
                               "4 2 1 2 0 0 0 0\n"
                               "5 2 0 0 3 0 0 0\n"
                               "6 1 1 0 3 0 0 0\n"
                               "7 2 0 2 3 0 0 0\n"
                               "8 1 1 2 3 0 0 0\n"
                               "\n";
  REQUIRE(fs::exists(outputPath));
  const std::vector<char> contents = ReadIn(outputPath);
  REQUIRE(std::string(contents.begin(), contents.end()) == expected);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteLAMMPSFileFilter: Simulation box bounds", "[SimplnxCore][WriteLAMMPSFileFilter]")
{
  std::vector<float32> xyz;
  std::string flatAxis;
  int32 lastLabel = 1;
  SECTION("Negative, large, and sub-micro coordinates")
  {
    xyz = {-1.0F, 2.0e9F, 1.0e-8F, -10.0F, 3.0e9F, -3.0F, -5.0F, 2.5e9F, 0.0F};
  }
  SECTION("Nonpositive atom type")
  {
    xyz = {0.0F, 0.0F, 0.0F, 1.0F, 1.0F, 1.0F};
    lastLabel = GENERATE(0, -7);
  }
  SECTION("No atoms")
  {
    xyz.clear();
  }
  SECTION("A single atom")
  {
    xyz = {-1.0F, -2.0F, -3.0F};
    flatAxis = "X";
  }
  SECTION("A planar cloud")
  {
    xyz = {-1.0F, -2.0F, -3.0F, 1.0F, -2.0F, 3.0F};
    flatAxis = "Y";
  }
  const usize vertexCount = xyz.size() / 3;
  DataStructure dataStructure;
  CreateVertexGeometryAction createGeometry(k_VertexGeom, vertexCount, constants::k_VertexDataWithSpaces, VertexGeom::k_SharedVertexListName);
  const auto geometryResult = createGeometry.apply(dataStructure, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(geometryResult);
  CreateArrayAction createLabels(DataType::int32, TupleShapeType({vertexCount}), {1}, k_AtomLabelsGeom);
  const auto labelsResult = createLabels.apply(dataStructure, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(labelsResult);
  if(vertexCount != 0)
  {
    auto& coords = dataStructure.getDataRefAs<Float32ArrayType>(k_VertexGeom.createChildPath(VertexGeom::k_SharedVertexListName));
    const auto writeResult = coords.getDataStoreRef().copyFromBuffer(0, nonstd::span<const float32>(xyz.data(), xyz.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
    auto& labels = dataStructure.getDataRefAs<Int32ArrayType>(k_AtomLabelsGeom);
    labels.fill(1);
    labels[vertexCount - 1] = lastLabel;
  }

  const fs::path output = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "LAMMPSBounds.txt";
  auto cleanup = MakeScopeGuard([&output]() noexcept {
    std::error_code error;
    fs::remove(output, error);
  });
  {
    std::ofstream previous(output);
    REQUIRE(previous.is_open());
    previous << "previous export";
  }

  const WriteLAMMPSFileFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(WriteLAMMPSFileFilter::k_OutputFile_Key, std::make_any<fs::path>(output));
  args.insertOrAssign(WriteLAMMPSFileFilter::k_VertexGeomPath, std::make_any<DataPath>(k_VertexGeom));
  args.insertOrAssign(WriteLAMMPSFileFilter::k_AtomLabelsPath_Key, std::make_any<DataPath>(k_AtomLabelsGeom));
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto result = filter.execute(dataStructure, args);
  const auto bytes = ReadIn(output);
  const std::string contents(bytes.begin(), bytes.end());
  if(vertexCount == 0)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
    REQUIRE(result.result.errors().front().code == -77461);
    CHECK(contents == "previous export");
    return;
  }

  if(lastLabel < 1)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
    const auto& error = result.result.errors().front();
    CHECK(error.code == -77463);
    CHECK(error.message.find(fmt::format("Atom 2 has type {}", lastLabel)) != std::string::npos);
    CHECK(contents == "previous export");
    return;
  }
  if(!flatAxis.empty())
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
    const auto& error = result.result.errors().front();
    CHECK(error.code == -77462);
    CHECK(error.message.find(flatAxis + " axis") != std::string::npos);
    CHECK(contents == "previous export");
    return;
  }

  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const std::string header = "atom types\n";
  const auto offset = contents.find(header);
  REQUIRE(offset != std::string::npos);
  const std::string atomMarker = "\nAtoms\n\n";
  const auto atomsOffset = contents.find(atomMarker);
  REQUIRE(atomsOffset != std::string::npos);
  std::istringstream atoms(contents.substr(atomsOffset + atomMarker.size()));
  int32 id = 0;
  int32 type = 0;
  float64 x = 0;
  float64 y = 0;
  float64 z = 0;
  REQUIRE(static_cast<bool>(atoms >> id >> type >> x >> y >> z));
  CHECK(id == 1);
  CHECK(type == 1);
  CHECK(x == -1);
  CHECK(y == 2.0e9);
  CHECK(z == static_cast<float64>(1.0e-8F));

  std::istringstream bounds(contents.substr(offset + header.size()));
  for(const auto& [axis, expectedLo, expectedHi] : {std::tuple{'x', -10.0, -1.0}, std::tuple{'y', 2.0e9, 3.0e9}, std::tuple{'z', -3.0, static_cast<float64>(1.0e-8F)}})
  {
    CAPTURE(axis);
    float64 lo = 0;
    float64 hi = 0;
    std::string loName;
    std::string hiName;
    REQUIRE(static_cast<bool>(bounds >> lo >> hi >> loName >> hiName));
    CHECK(loName == fmt::format("{}lo", axis));
    CHECK(hiName == fmt::format("{}hi", axis));
    CHECK(lo == expectedLo);
    CHECK(hi > expectedHi);
    CHECK(std::nextafter(hi, -std::numeric_limits<float64>::infinity()) == expectedHi);
  }
}

TEST_CASE("SimplnxCore::WriteLAMMPSFileFilter: SIMPL Backwards Compatibility", "[SimplnxCore][WriteLAMMPSFileFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "WriteLAMMPSFileFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<WriteLAMMPSFileFilter>::uuid);
  CHECK(args.value<FileSystemPathParameter::ValueType>(WriteLAMMPSFileFilter::k_OutputFile_Key) == fs::path("/test/path/file.txt"));
  CHECK(args.value<DataPath>(WriteLAMMPSFileFilter::k_VertexGeomPath) == DataPath({"DataContainer"}));
  CHECK(args.value<DataPath>(WriteLAMMPSFileFilter::k_AtomLabelsPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
}
