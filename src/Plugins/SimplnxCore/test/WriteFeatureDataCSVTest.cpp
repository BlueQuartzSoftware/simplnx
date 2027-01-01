#include "SimplnxCore/Filters/WriteFeatureDataCSVFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace nx::core;
using namespace nx::core::constants;

namespace
{
const std::string k_TestOutput = fmt::format("{}", unit_test::k_BinaryTestOutputDir);
const std::string k_CSVExemplarFileName = "CSV_Exemplar.csv";
const usize k_NumTuples = 3;
const std::vector<usize> k_VertexTupleDims = {k_NumTuples};
const std::vector<usize> k_VertexCompDims = {2};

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

    return contents;
  }
  return {};
}
} // namespace

TEST_CASE("SimplnxCore::WriteFeatureDataCSVFilter: Test Algorithm", "[WriteFeatureDataCSVFilter]")
{
  unit_test::LoadPlugins();

  WriteFeatureDataCSVFilter filter;
  DataStructure dataStructure;
  AttributeMatrix& topLevelGroup = *AttributeMatrix::Create(dataStructure, "TestData", TupleShapeType::FromStorage(k_VertexTupleDims));
  auto path = dataStructure.getAllDataPaths()[0];

  auto* neighborListPtr = NeighborList<float32>::Create(dataStructure, "Neighbor List", topLevelGroup.getShape().requireDimensions(), topLevelGroup.getId());
  std::vector<float32> list1 = {117, 875, 1035, 3905, 4214};
  std::vector<float32> list2 = {750, 1905, 1912, 2015, 2586, 3180, 3592, 4041, 4772};
  std::vector<float32> list3 = {309, 775, 2625, 2818, 3061, 3751, 4235, 4817};
  neighborListPtr->setList(0, std::make_shared<std::vector<float32>>(list1));
  neighborListPtr->setList(1, std::make_shared<std::vector<float32>>(list2));
  neighborListPtr->setList(2, std::make_shared<std::vector<float32>>(list3));

  auto* dataArray1Ptr = unit_test::CreateTestDataArray<float32>(dataStructure, "floats", k_VertexTupleDims, k_VertexCompDims, topLevelGroup.getId());
  dataArray1Ptr->fill(1.23);
  auto* dataArray2Ptr = unit_test::CreateTestDataArray<int32>(dataStructure, "negatives", k_VertexTupleDims, k_VertexCompDims, topLevelGroup.getId());
  dataArray2Ptr->fill(-678);
  auto* dataArray3Ptr = unit_test::CreateTestDataArray<uint64>(dataStructure, "basic", k_VertexTupleDims, k_VertexCompDims, topLevelGroup.getId());
  dataArray3Ptr->fill(24343);

  auto file = std::filesystem::path(fmt::format("{}/{}.csv", k_TestOutput, "CSV_Test"));

  Arguments args;
  args.insertOrAssign(WriteFeatureDataCSVFilter::k_FeatureDataFile_Key, std::make_any<FileSystemPathParameter::ValueType>(file));
  args.insertOrAssign(WriteFeatureDataCSVFilter::k_WriteNeighborListData_Key, std::make_any<bool>(true));
  args.insertOrAssign(WriteFeatureDataCSVFilter::k_WriteNumFeaturesLine_Key, std::make_any<bool>(true));
  args.insertOrAssign(WriteFeatureDataCSVFilter::k_DelimiterChoiceInt_Key, std::make_any<ChoicesParameter::ValueType>(2ULL));
  args.insertOrAssign(WriteFeatureDataCSVFilter::k_CellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(path));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "ascii_exemplars.tar.gz", "ascii_exemplars");

  auto exemplarPath = fs::path(fmt::format("{}/ascii_exemplars/{}", unit_test::k_TestFilesDir, k_CSVExemplarFileName));
  REQUIRE(fs::exists(exemplarPath));

  REQUIRE(ReadIn(file) == ReadIn(exemplarPath));

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteFeatureDataCSVFilter: SIMPL Backwards Compatibility", "[SimplnxCore][WriteFeatureDataCSVFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "WriteFeatureDataCSVFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<WriteFeatureDataCSVFilter>::uuid);
  CHECK(args.value<FileSystemPathParameter::ValueType>(WriteFeatureDataCSVFilter::k_FeatureDataFile_Key) == fs::path("/test/path/file.txt"));
  CHECK(args.value<bool>(WriteFeatureDataCSVFilter::k_WriteNeighborListData_Key) == true);
  CHECK(args.value<bool>(WriteFeatureDataCSVFilter::k_WriteNumFeaturesLine_Key) == true);
  CHECK(args.value<ChoicesParameter::ValueType>(WriteFeatureDataCSVFilter::k_DelimiterChoiceInt_Key) == 0);
  CHECK(args.value<DataPath>(WriteFeatureDataCSVFilter::k_CellFeatureAttributeMatrixPath_Key) == DataPath({"DataContainer", "CellData"}));
}

TEST_CASE("SimplnxCore::WriteFeatureDataCSVFilter: No writable feature columns", "[SimplnxCore][WriteFeatureDataCSVFilter]")
{
  DataStructure ds;
  auto* matrixPtr = AttributeMatrix::Create(ds, "Features", TupleShapeType({1}));
  REQUIRE(matrixPtr != nullptr);
  if(GENERATE(false, true))
  {
    REQUIRE(NeighborList<int32>::Create(ds, "Neighbors", {1}, matrixPtr->getId()) != nullptr);
  }
  const bool existing = GENERATE(false, true);
  const auto path = fs::path(k_TestOutput) / (existing ? "empty_matrix_existing.csv" : "empty_matrix_absent.csv");
  if(existing)
  {
    std::ofstream(path) << "original";
  }
  WriteFeatureDataCSVFilter filter;
  Arguments args;
  args.insertOrAssign(WriteFeatureDataCSVFilter::k_FeatureDataFile_Key, path);
  args.insertOrAssign(WriteFeatureDataCSVFilter::k_CellFeatureAttributeMatrixPath_Key, DataPath({"Features"}));
  auto preflight = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflight.output_actions);
  CHECK(preflight.output_actions.errors().front().code == -64643);
  auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  CHECK(result.result.errors().front().code == -64643);
  REQUIRE(fs::exists(path) == existing);
  if(existing)
  {
    const auto bytes = ReadIn(path);
    CHECK(std::string(bytes.begin(), bytes.end()) == "original");
  }
}
