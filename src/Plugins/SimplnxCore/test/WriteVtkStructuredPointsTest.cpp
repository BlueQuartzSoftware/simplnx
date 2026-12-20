#include "WriteVtkStructuredPointsTestUtilities.hpp"

#include <catch2/catch.hpp>

#include "SimplnxCore/Filters/WriteVtkStructuredPointsFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/EmptyDataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <nonstd/span.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

namespace fs = std::filesystem;
using namespace nx::core;

namespace
{
constexpr usize k_BenchmarkDim = 200;
constexpr usize k_BenchmarkSliceTuples = k_BenchmarkDim * k_BenchmarkDim;
constexpr usize k_BenchmarkTotalTuples = k_BenchmarkDim * k_BenchmarkDim * k_BenchmarkDim;
constexpr usize k_BenchmarkPayloadBytes = k_BenchmarkTotalTuples * sizeof(uint16);
const std::string k_BenchmarkGeomName = "Benchmark ImageGeom";
const std::string k_BenchmarkCellDataName = "Cell Data";
const std::string k_BenchmarkScalarsName = "Benchmark Scalars";
const DataPath k_BenchmarkGeomPath({k_BenchmarkGeomName});
const DataPath k_BenchmarkCellDataPath = k_BenchmarkGeomPath.createChildPath(k_BenchmarkCellDataName);
const DataPath k_BenchmarkScalarsPath = k_BenchmarkCellDataPath.createChildPath(k_BenchmarkScalarsName);

uint16 ExpectedValue(usize tupleIndex)
{
  return static_cast<uint16>(((tupleIndex * 17) + 23) % 65521);
}
} // namespace

TEST_CASE("SimplnxCore::WriteVtkStructuredPointsFilter: Binary correctness", "[SimplnxCore][WriteVtkStructuredPointsFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  constexpr usize k_DimX = 2;
  constexpr usize k_DimY = 2;
  constexpr usize k_DimZ = 1;
  constexpr std::array<uint16, 4> k_ExpectedValues = {0x0123, 0x4567, 0x89AB, 0xCDEF};
  const std::string geomName = "Small ImageGeom";
  const std::string cellDataName = "Cell Data";
  const std::string scalarsName = "Small Scalars";
  const DataPath geomPath({geomName});
  const DataPath cellDataPath = geomPath.createChildPath(cellDataName);
  const DataPath scalarsPath = cellDataPath.createChildPath(scalarsName);

  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, geomName);
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({k_DimX, k_DimY, k_DimZ});
  REQUIRE(imageGeomPtr->setOrigin({-1.0F, 2.0F, 3.0F}).valid());
  REQUIRE(imageGeomPtr->setSpacing({0.5F, 1.5F, 2.0F}).valid());

  const ShapeType tupleShape = {k_DimZ, k_DimY, k_DimX};
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, cellDataName, TupleShapeType::FromStorage(tupleShape), imageGeomPtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  imageGeomPtr->setCellData(*cellDataPtr);

  auto scalarsStore = data_store_utilities::CreateDataStore<uint16>(dataStructure, scalarsPath, tupleShape, {1});
  auto* scalarsPtr = UInt16ArrayType::Create(dataStructure, scalarsName, scalarsStore, cellDataPtr->getId());
  REQUIRE(scalarsPtr != nullptr);
  auto scalarsStoreWriteResult = scalarsStore->copyFromBuffer(0, nonstd::span<const uint16>(k_ExpectedValues.data(), k_ExpectedValues.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(scalarsStoreWriteResult);
  scope.requireExpectedStore(*scalarsPtr);

  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "WriteVtkStructuredPointsCorrectness.vtk";
  auto outputFileGuard = MakeScopeGuard([&outputPath]() noexcept {
    std::error_code errorCode;
    fs::remove(outputPath, errorCode);
  });

  WriteVtkStructuredPointsFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(WriteVtkStructuredPointsFilter::k_OutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(outputPath));
  args.insertOrAssign(WriteVtkStructuredPointsFilter::k_WriteBinaryFile_Key, std::make_any<bool>(true));
  args.insertOrAssign(WriteVtkStructuredPointsFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(WriteVtkStructuredPointsFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{scalarsPath}));

  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  std::ifstream vtkFile(outputPath, std::ios::binary);
  REQUIRE(vtkFile.is_open());
  constexpr std::array<const char*, 10> k_ExpectedHeaderLines = {"# vtk DataFile Version 3.0",
                                                                 "vtk output",
                                                                 "BINARY",
                                                                 "DATASET STRUCTURED_POINTS",
                                                                 "DIMENSIONS 3 3 2",
                                                                 "SPACING 0.5 1.5 2",
                                                                 "ORIGIN -1 2 3",
                                                                 "CELL_DATA 4",
                                                                 "SCALARS Small_Scalars unsigned_short 1",
                                                                 "LOOKUP_TABLE default"};
  std::string line;
  for(const char* expectedLinePtr : k_ExpectedHeaderLines)
  {
    REQUIRE(std::getline(vtkFile, line));
    REQUIRE(line == expectedLinePtr);
  }

  for(const uint16 expected : k_ExpectedValues)
  {
    std::array<uint8, sizeof(uint16)> bytes = {};
    vtkFile.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    REQUIRE(vtkFile.gcount() == static_cast<std::streamsize>(bytes.size()));
    const uint16 actual = static_cast<uint16>((static_cast<uint16>(bytes[0]) << 8U) | bytes[1]);
    CHECK(actual == expected);
  }

  char terminator = '\0';
  REQUIRE(vtkFile.get(terminator));
  REQUIRE(terminator == '\n');
  REQUIRE(vtkFile.peek() == std::ifstream::traits_type::eof());
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteVtkStructuredPointsFilter: cancellation leaves the existing output untouched", "[SimplnxCore][WriteVtkStructuredPointsFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  constexpr std::array<uint16, 4> k_Values = {1, 2, 3, 4};
  const std::string geomName = "Cancellation ImageGeom";
  const std::string cellDataName = "Cell Data";
  const std::string scalarsName = "Cancellation Scalars";
  const DataPath geomPath({geomName});
  const DataPath cellDataPath = geomPath.createChildPath(cellDataName);
  const DataPath scalarsPath = cellDataPath.createChildPath(scalarsName);

  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, geomName);
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({2, 2, 1});

  const ShapeType tupleShape = {1, 2, 2};
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, cellDataName, TupleShapeType::FromStorage(tupleShape), imageGeomPtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  imageGeomPtr->setCellData(*cellDataPtr);

  auto scalarsStore = data_store_utilities::CreateDataStore<uint16>(dataStructure, scalarsPath, tupleShape, {1});
  auto* scalarsPtr = UInt16ArrayType::Create(dataStructure, scalarsName, scalarsStore, cellDataPtr->getId());
  REQUIRE(scalarsPtr != nullptr);
  auto scalarsStoreWriteResult = scalarsStore->copyFromBuffer(0, nonstd::span<const uint16>(k_Values.data(), k_Values.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(scalarsStoreWriteResult);
  scope.requireExpectedStore(*scalarsPtr);

  const fs::path outputPath = fs::temp_directory_path() / "nx_cancel_vtk_writer.vtk";
  auto outputFileGuard = MakeScopeGuard([&outputPath]() noexcept {
    std::error_code errorCode;
    fs::remove(outputPath, errorCode);
  });
  const std::string sentinel = "PRE-EXISTING USER OUTPUT";
  {
    std::ofstream outputStream(outputPath, std::ios::binary | std::ios::trunc);
    REQUIRE(outputStream.is_open());
    outputStream << sentinel;
  }

  WriteVtkStructuredPointsFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(WriteVtkStructuredPointsFilter::k_OutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(outputPath));
  args.insertOrAssign(WriteVtkStructuredPointsFilter::k_WriteBinaryFile_Key, std::make_any<bool>(true));
  args.insertOrAssign(WriteVtkStructuredPointsFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(WriteVtkStructuredPointsFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{scalarsPath}));

  std::atomic_bool shouldCancel = false;
  IFilter::MessageHandler cancelOnFirstMessage{[&shouldCancel](const IFilter::Message&) { shouldCancel.store(true); }};
  auto executeResult = scope.executeFilter(filter, dataStructure, args, nullptr, cancelOnFirstMessage, shouldCancel);

  REQUIRE(shouldCancel.load());
  REQUIRE(executeResult.result.invalid());
  std::ifstream inputStream(outputPath, std::ios::binary);
  REQUIRE(inputStream.is_open());
  const std::string contents((std::istreambuf_iterator<char>(inputStream)), std::istreambuf_iterator<char>());
  REQUIRE(contents == sentinel);
}

TEST_CASE("SimplnxCore::WriteVtkStructuredPointsFilter: ASCII correctness", "[SimplnxCore][WriteVtkStructuredPointsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  write_vtk_structured_points_test::CheckAsciiOutput(scope, "");
}

TEST_CASE("SimplnxCore::WriteVtkStructuredPointsFilter: Legacy scalar component limits", "[SimplnxCore][WriteVtkStructuredPointsFilter]")
{
  const usize components = GENERATE(1, 2, 3, 4, 5, 6, 9);
  const bool binary = GENERATE(false, true);
  CAPTURE(components, binary);
  DataStructure dataStructure;
  auto* imagePtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imagePtr != nullptr);
  imagePtr->setDimensions({1, 1, 1});
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cells", TupleShapeType({1, 1, 1}), imagePtr->getId());
  REQUIRE(cellsPtr != nullptr);
  imagePtr->setCellData(*cellsPtr);
  const DataPath arrayPath({"Image", "Cells", "Values"});
  auto store = data_store_utilities::CreateDataStore<float32>(dataStructure, arrayPath, ShapeType{1, 1, 1}, ShapeType{components});
  auto* valuesPtr = Float32ArrayType::Create(dataStructure, "Values", store, cellsPtr->getId());
  REQUIRE(valuesPtr != nullptr);

  WriteVtkStructuredPointsFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(WriteVtkStructuredPointsFilter::k_OutputFile_Key,
                      std::make_any<FileSystemPathParameter::ValueType>(fs::path(unit_test::k_BinaryTestOutputDir.view()) / "component_limits_StructuredPoints.vtk"));
  args.insertOrAssign(WriteVtkStructuredPointsFilter::k_WriteBinaryFile_Key, std::make_any<bool>(binary));
  args.insertOrAssign(WriteVtkStructuredPointsFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(WriteVtkStructuredPointsFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{arrayPath}));

  // Independent format oracle: legacy VTK SCALARS permits 1 through 4 components.
  // Counts 5, 6 and 9 must be rejected before a file can be written, for either encoding.
  IFilter::PreflightResult result;
  REQUIRE_NOTHROW(result = filter.preflight(dataStructure, args));
  if(components <= 4)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    REQUIRE(result.output_actions.errors()[0].code == -12074);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteVtkStructuredPointsFilter: Rejects Boolean scalar arrays in preflight", "[SimplnxCore][WriteVtkStructuredPointsFilter]")
{
  DataStructure dataStructure;
  auto* imagePtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imagePtr != nullptr);
  imagePtr->setDimensions({1, 1, 1});
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cells", TupleShapeType({1, 1, 1}), imagePtr->getId());
  REQUIRE(cellsPtr != nullptr);
  imagePtr->setCellData(*cellsPtr);
  const DataPath arrayPath({"Image", "Cells", "Values"});
  REQUIRE(BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, "Values", {1, 1, 1}, {1}, cellsPtr->getId()) != nullptr);

  const WriteVtkStructuredPointsFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(WriteVtkStructuredPointsFilter::k_OutputFile_Key, fs::path(unit_test::k_BinaryTestOutputDir.view()) / "boolean_StructuredPoints.vtk");
  args.insertOrAssign(WriteVtkStructuredPointsFilter::k_ImageGeometryPath_Key, DataPath({"Image"}));
  args.insertOrAssign(WriteVtkStructuredPointsFilter::k_SelectedDataArrayPaths_Key, MultiArraySelectionParameter::ValueType{arrayPath});
  const auto result = filter.preflight(dataStructure, args);

  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  const auto& error = result.output_actions.errors().front();
  CHECK(error.code == filter_parameter::constants::k_ValidateAllowedTypeError);
  CHECK(error.message.find(arrayPath.toString()) != std::string::npos);
}

TEST_CASE("SimplnxCore::WriteVtkStructuredPointsFilter: binary read error keeps its cause and names the array and file", "[SimplnxCore][WriteVtkStructuredPointsFilter]")
{
  // A metadata-only store has no values, so every bulk read fails.
  auto storeResult = EmptyDataStore<uint16>::Create(ShapeType{1, 1, 2}, ShapeType{1}, "");
  SIMPLNX_RESULT_REQUIRE_VALID(storeResult);
  std::shared_ptr<EmptyDataStore<uint16>> store(std::move(storeResult.value()));
  std::array<uint16, 2> values = {};
  const Result<> expectedError = store->copyIntoBuffer(0, nonstd::span<uint16>(values.data(), values.size()));
  SIMPLNX_RESULT_REQUIRE_INVALID(expectedError);

  DataStructure dataStructure;
  auto* imagePtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imagePtr != nullptr);
  imagePtr->setDimensions({2, 1, 1});
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cells", TupleShapeType({1, 1, 2}), imagePtr->getId());
  REQUIRE(cellsPtr != nullptr);
  imagePtr->setCellData(*cellsPtr);
  const DataPath arrayPath({"Image", "Cells", "Values"});
  REQUIRE(UInt16ArrayType::Create(dataStructure, "Values", std::move(store), cellsPtr->getId()) != nullptr);

  const std::string outputName = "read_error_StructuredPoints.vtk";
  WriteVtkStructuredPointsFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(WriteVtkStructuredPointsFilter::k_OutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(fs::path(unit_test::k_BinaryTestOutputDir.view()) / outputName));
  args.insertOrAssign(WriteVtkStructuredPointsFilter::k_WriteBinaryFile_Key, std::make_any<bool>(true));
  args.insertOrAssign(WriteVtkStructuredPointsFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(WriteVtkStructuredPointsFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{arrayPath}));

  const auto executeResult = filter.execute(dataStructure, args);

  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  const auto& errors = executeResult.result.errors();
  const Error& cause = expectedError.errors()[0];
  REQUIRE(std::ranges::any_of(errors, [&cause](const Error& error) { return error.code == cause.code && error.message == cause.message; }));
  REQUIRE(std::ranges::any_of(errors, [&arrayPath, &outputName](const Error& error) {
    return error.code == -2091 && error.message.find(arrayPath.toString()) != std::string::npos && error.message.find(outputName) != std::string::npos;
  }));
}
