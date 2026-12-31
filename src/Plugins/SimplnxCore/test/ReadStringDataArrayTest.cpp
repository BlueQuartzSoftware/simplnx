#include "SimplnxCore/Filters/ReadTextDataArrayFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"

#include "SimplnxCore/Filters/ReadStringDataArrayFilter.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Parameters/DynamicTableParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <algorithm>
#include <catch2/catch.hpp>

#include <fstream>

namespace fs = std::filesystem;
#include <cmath>
#include <limits>

using namespace nx::core;
using namespace nx::core::constants;
using namespace nx::core::unit_test;

namespace
{
const std::vector<std::string> k_InputNames = {"comma", "semi_colon", "space", "colon", "tab", "new_line"};
} // namespace

TEST_CASE("SimplnxCore::ReadStringDataArrayFilter: Valid filter execution", "[SimplnxCore][ReadStringDataArrayFilter]")
{

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "7_ReadStringArray.tar.gz", "7_ReadStringArray");

  // Read Exemplar DREAM3D File Filter
  auto exemplarFilePath = fs::path(fmt::format("{}/7_ReadStringArray/7_read_string_array.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = LoadDataStructure(exemplarFilePath);

  {
    const usize kInputIndex = 0;
    const DataPath kCreatedDataArrayPath({fmt::format("computed_{}", k_InputNames[kInputIndex])});
    const DataPath kExemplarDataArrayPath({fmt::format("exemplar_{}", k_InputNames[kInputIndex])});

    auto inputFilePath = fs::path(fmt::format("{}/7_ReadStringArray/{}", unit_test::k_TestFilesDir, fmt::format("random_words_{}.csv", k_InputNames[kInputIndex])));
    // Instantiate the filter and an Arguments Object
    Arguments args;

    ReadStringDataArrayFilter filter;
    args.insertOrAssign(ReadStringDataArrayFilter::k_InputFile_Key, std::make_any<fs::path>(fs::path(inputFilePath)));
    args.insertOrAssign(ReadStringDataArrayFilter::k_NTuples_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableParameter::ValueType{{100}}));
    args.insertOrAssign(ReadStringDataArrayFilter::k_NSkipLines_Key, std::make_any<uint64>(1));
    args.insertOrAssign(ReadStringDataArrayFilter::k_DelimiterChoice_Key, std::make_any<uint64>(kInputIndex));
    args.insertOrAssign(ReadStringDataArrayFilter::k_DataArrayPath_Key, std::make_any<DataPath>(kCreatedDataArrayPath));
    args.insertOrAssign(ReadStringDataArrayFilter::k_DataFormat_Key, std::make_any<std::string>(""));
    args.insertOrAssign(ReadStringDataArrayFilter::k_SetTupleDimensions, std::make_any<bool>(true));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

    nx::core::unit_test::CompareStringArrays(dataStructure, kExemplarDataArrayPath, kCreatedDataArrayPath);
  }

  {
    const usize kInputIndex = 1;
    const DataPath kCreatedDataArrayPath({fmt::format("computed_{}", k_InputNames[kInputIndex])});
    const DataPath kExemplarDataArrayPath({fmt::format("exemplar_{}", k_InputNames[kInputIndex])});
    auto inputFilePath = fs::path(fmt::format("{}/7_ReadStringArray/{}", unit_test::k_TestFilesDir, fmt::format("random_words_{}.csv", k_InputNames[kInputIndex])));
    // Instantiate the filter and an Arguments Object
    Arguments args;

    ReadStringDataArrayFilter filter;
    args.insertOrAssign(ReadStringDataArrayFilter::k_InputFile_Key, std::make_any<fs::path>(fs::path(inputFilePath)));
    args.insertOrAssign(ReadStringDataArrayFilter::k_NTuples_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableParameter::ValueType{{100}}));
    args.insertOrAssign(ReadStringDataArrayFilter::k_NSkipLines_Key, std::make_any<uint64>(1));
    args.insertOrAssign(ReadStringDataArrayFilter::k_DelimiterChoice_Key, std::make_any<uint64>(kInputIndex));
    args.insertOrAssign(ReadStringDataArrayFilter::k_DataArrayPath_Key, std::make_any<DataPath>(kCreatedDataArrayPath));
    args.insertOrAssign(ReadStringDataArrayFilter::k_DataFormat_Key, std::make_any<std::string>(""));
    args.insertOrAssign(ReadStringDataArrayFilter::k_SetTupleDimensions, std::make_any<bool>(true));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

    nx::core::unit_test::CompareStringArrays(dataStructure, kExemplarDataArrayPath, kCreatedDataArrayPath);
  }

  {
    const usize kInputIndex = 3;
    const DataPath kCreatedDataArrayPath({fmt::format("computed_{}", k_InputNames[kInputIndex])});
    const DataPath kExemplarDataArrayPath({fmt::format("exemplar_{}", k_InputNames[kInputIndex])});
    auto inputFilePath = fs::path(fmt::format("{}/7_ReadStringArray/{}", unit_test::k_TestFilesDir, fmt::format("random_words_{}.csv", k_InputNames[kInputIndex])));
    // Instantiate the filter and an Arguments Object
    Arguments args;

    ReadStringDataArrayFilter filter;
    args.insertOrAssign(ReadStringDataArrayFilter::k_InputFile_Key, std::make_any<fs::path>(fs::path(inputFilePath)));
    args.insertOrAssign(ReadStringDataArrayFilter::k_NTuples_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableParameter::ValueType{{100}}));
    args.insertOrAssign(ReadStringDataArrayFilter::k_NSkipLines_Key, std::make_any<uint64>(1));
    args.insertOrAssign(ReadStringDataArrayFilter::k_DelimiterChoice_Key, std::make_any<uint64>(kInputIndex));
    args.insertOrAssign(ReadStringDataArrayFilter::k_DataArrayPath_Key, std::make_any<DataPath>(kCreatedDataArrayPath));
    args.insertOrAssign(ReadStringDataArrayFilter::k_DataFormat_Key, std::make_any<std::string>(""));
    args.insertOrAssign(ReadStringDataArrayFilter::k_SetTupleDimensions, std::make_any<bool>(true));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

    nx::core::unit_test::CompareStringArrays(dataStructure, kExemplarDataArrayPath, kCreatedDataArrayPath);
  }

  {
    const usize kInputIndex = 4;
    const DataPath kCreatedDataArrayPath({fmt::format("computed_{}", k_InputNames[kInputIndex])});
    const DataPath kExemplarDataArrayPath({fmt::format("exemplar_{}", k_InputNames[kInputIndex])});
    auto inputFilePath = fs::path(fmt::format("{}/7_ReadStringArray/{}", unit_test::k_TestFilesDir, fmt::format("random_words_{}.csv", k_InputNames[kInputIndex])));
    // Instantiate the filter and an Arguments Object
    Arguments args;

    ReadStringDataArrayFilter filter;
    args.insertOrAssign(ReadStringDataArrayFilter::k_InputFile_Key, std::make_any<fs::path>(fs::path(inputFilePath)));
    args.insertOrAssign(ReadStringDataArrayFilter::k_NTuples_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableParameter::ValueType{{100}}));
    args.insertOrAssign(ReadStringDataArrayFilter::k_NSkipLines_Key, std::make_any<uint64>(1));
    args.insertOrAssign(ReadStringDataArrayFilter::k_DelimiterChoice_Key, std::make_any<uint64>(kInputIndex));
    args.insertOrAssign(ReadStringDataArrayFilter::k_DataArrayPath_Key, std::make_any<DataPath>(kCreatedDataArrayPath));
    args.insertOrAssign(ReadStringDataArrayFilter::k_DataFormat_Key, std::make_any<std::string>(""));
    args.insertOrAssign(ReadStringDataArrayFilter::k_SetTupleDimensions, std::make_any<bool>(true));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

    nx::core::unit_test::CompareStringArrays(dataStructure, kExemplarDataArrayPath, kCreatedDataArrayPath);
  }

  {
    const usize kInputIndex = 5;
    const DataPath kCreatedDataArrayPath({fmt::format("computed_{}", k_InputNames[kInputIndex])});
    const DataPath kExemplarDataArrayPath({fmt::format("exemplar_{}", k_InputNames[kInputIndex])});
    auto inputFilePath = fs::path(fmt::format("{}/7_ReadStringArray/{}", unit_test::k_TestFilesDir, fmt::format("random_words_{}.csv", k_InputNames[kInputIndex])));
    // Instantiate the filter and an Arguments Object
    Arguments args;

    ReadStringDataArrayFilter filter;
    args.insertOrAssign(ReadStringDataArrayFilter::k_InputFile_Key, std::make_any<fs::path>(fs::path(inputFilePath)));
    args.insertOrAssign(ReadStringDataArrayFilter::k_NTuples_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableParameter::ValueType{{100}}));
    args.insertOrAssign(ReadStringDataArrayFilter::k_NSkipLines_Key, std::make_any<uint64>(1));
    args.insertOrAssign(ReadStringDataArrayFilter::k_DelimiterChoice_Key, std::make_any<uint64>(kInputIndex));
    args.insertOrAssign(ReadStringDataArrayFilter::k_DataArrayPath_Key, std::make_any<DataPath>(kCreatedDataArrayPath));
    args.insertOrAssign(ReadStringDataArrayFilter::k_DataFormat_Key, std::make_any<std::string>(""));
    args.insertOrAssign(ReadStringDataArrayFilter::k_SetTupleDimensions, std::make_any<bool>(true));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

    nx::core::unit_test::CompareStringArrays(dataStructure, kExemplarDataArrayPath, kCreatedDataArrayPath);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ReadStringDataArrayFilter: Extra values on a line are ignored with a warning", "[SimplnxCore][ReadStringDataArrayFilter]")
{
  std::string input;
  DynamicTableParameter::ValueType tupleDims;
  std::vector<std::string> expected;

  SECTION("Extra values on the first line")
  {
    input = "a,b,c\n";
    tupleDims = {{2}};
    expected = {"a", "b"};
  }

  SECTION("Extra values after a partially filled array")
  {
    input = "a\nb,c,d\n";
    tupleDims = {{3}};
    expected = {"a", "b", "c"};
  }

  const fs::path inputFilePath = fs::path(unit_test::k_BinaryTestOutputDir.str()) / "ReadStringDataArray_extra_values.csv";
  fs::create_directories(inputFilePath.parent_path());
  {
    std::ofstream output(inputFilePath);
    REQUIRE(output.is_open());
    output << input;
    output.close();
    REQUIRE(output.good());
  }

  DataStructure dataStructure;
  const DataPath outputArrayPath({"RS1"});
  ReadStringDataArrayFilter filter;
  Arguments args;
  args.insertOrAssign(ReadStringDataArrayFilter::k_InputFile_Key, std::make_any<fs::path>(inputFilePath));
  args.insertOrAssign(ReadStringDataArrayFilter::k_NTuples_Key, std::make_any<DynamicTableParameter::ValueType>(tupleDims));
  args.insertOrAssign(ReadStringDataArrayFilter::k_NSkipLines_Key, std::make_any<uint64>(0));
  args.insertOrAssign(ReadStringDataArrayFilter::k_DelimiterChoice_Key, std::make_any<uint64>(0));
  args.insertOrAssign(ReadStringDataArrayFilter::k_DataArrayPath_Key, std::make_any<DataPath>(outputArrayPath));
  args.insertOrAssign(ReadStringDataArrayFilter::k_DataFormat_Key, std::make_any<std::string>(""));
  args.insertOrAssign(ReadStringDataArrayFilter::k_SetTupleDimensions, std::make_any<bool>(true));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
  REQUIRE(executeResult.result.warnings().size() == 1);
  REQUIRE(executeResult.result.warnings()[0].code == -22702);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<StringArray>(outputArrayPath));
  const auto& arr = dataStructure.getDataRefAs<StringArray>(outputArrayPath);
  REQUIRE(arr.getSize() == expected.size());
  for(usize tupleIdx = 0; tupleIdx < expected.size(); tupleIdx++)
  {
    CAPTURE(tupleIdx);
    REQUIRE(arr[tupleIdx] == expected[tupleIdx]);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ReadStringDataArrayFilter: Invalid filter execution", "[SimplnxCore][ReadStringDataArrayFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "7_ReadStringArray.tar.gz", "7_ReadStringArray");

  // Read Exemplar DREAM3D File Filter
  auto exemplarFilePath = fs::path(fmt::format("{}/7_ReadStringArray/7_read_string_array.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = LoadDataStructure(exemplarFilePath);

  {
    const usize kInputIndex = 5;
    const DataPath kCreatedDataArrayPath({fmt::format("computed_{}", k_InputNames[kInputIndex])});
    const DataPath kExemplarDataArrayPath({fmt::format("exemplar_{}", k_InputNames[kInputIndex])});
    auto inputFilePath = fs::path(fmt::format("{}/7_ReadStringArray/{}", unit_test::k_TestFilesDir, fmt::format("random_words_{}.csv", k_InputNames[kInputIndex])));
    // Instantiate the filter and an Arguments Object
    Arguments args;

    ReadStringDataArrayFilter filter;
    args.insertOrAssign(ReadStringDataArrayFilter::k_InputFile_Key, std::make_any<fs::path>(fs::path(inputFilePath)));
    args.insertOrAssign(ReadStringDataArrayFilter::k_NTuples_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableParameter::ValueType{0}));
    args.insertOrAssign(ReadStringDataArrayFilter::k_NSkipLines_Key, std::make_any<uint64>(1));
    args.insertOrAssign(ReadStringDataArrayFilter::k_DelimiterChoice_Key, std::make_any<uint64>(kInputIndex));
    args.insertOrAssign(ReadStringDataArrayFilter::k_DataArrayPath_Key, std::make_any<DataPath>(kCreatedDataArrayPath));
    args.insertOrAssign(ReadStringDataArrayFilter::k_DataFormat_Key, std::make_any<std::string>(""));
    args.insertOrAssign(ReadStringDataArrayFilter::k_SetTupleDimensions, std::make_any<bool>(true));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ReadStringDataArray: Dimension RED fractional", "[SimplnxCore][ReadStringDataArray][DimensionRed]")
{
  ReadStringDataArrayFilter filter;
  DataStructure dataStructure;
  auto args = filter.getDefaultArguments();
  const fs::path input = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ReadStringDataArrayDimensions.txt";
  {
    std::ofstream stream(input);
    stream << "1\n2\n";
  }
  args.insertOrAssign(ReadStringDataArrayFilter::k_InputFile_Key, std::make_any<fs::path>(input));
  args.insertOrAssign(ReadStringDataArrayFilter::k_SetTupleDimensions, std::make_any<bool>(true));
  args.insertOrAssign(ReadStringDataArrayFilter::k_DataArrayPath_Key, std::make_any<DataPath>(DataPath({"Dimensions"})));
  args.insertOrAssign(ReadStringDataArrayFilter::k_NTuples_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableParameter::ValueType{{1.5}}));
  auto result = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors()[0].code == -79000);
}

TEST_CASE("SimplnxCore::ReadStringDataArray: Dimension fixed-only tuples and inherited shapes", "[SimplnxCore][ReadStringDataArray]")
{
  ReadStringDataArrayFilter filter;
  SECTION("Consumed explicit dimensions")
  {
    const float64 value = GENERATE(-1.0, std::numeric_limits<float64>::quiet_NaN(), std::numeric_limits<float64>::infinity(), std::ldexp(1.0, 64), 0.0, 1.5);
    CAPTURE(value);
    DataStructure dataStructure;
    auto args = filter.getDefaultArguments();
    const fs::path input = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ReadStringDataArrayDimensionsBoundary.txt";
    {
      std::ofstream stream(input, std::ios::binary);
      stream << "1\n2\n";
    }
    args.insertOrAssign(ReadStringDataArrayFilter::k_InputFile_Key, std::make_any<fs::path>(input));

    args.insertOrAssign(ReadStringDataArrayFilter::k_SetTupleDimensions, std::make_any<bool>(true));
    args.insertOrAssign(ReadStringDataArrayFilter::k_DataArrayPath_Key, std::make_any<DataPath>(DataPath({"Dimensions"})));
    args.insertOrAssign(ReadStringDataArrayFilter::k_NTuples_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableParameter::ValueType{{value}}));
    auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors()[0].code == (value == 0 ? -22705 : -79000));
    REQUIRE(result.output_actions.errors()[0].message.find("index 0") != std::string::npos);
    REQUIRE(result.output_actions.errors()[0].message.find("finite whole numbers") != std::string::npos);
  }
  SECTION("Invalid ignored table, including an inherited empty matrix")
  {
    const usize count = GENERATE(usize{0}, usize{2});
    const bool useDimensions = GENERATE(false, true);
    DataStructure dataStructure;
    REQUIRE(AttributeMatrix::Create(dataStructure, "Parent", {count}) != nullptr);
    auto args = filter.getDefaultArguments();
    const fs::path input = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ReadStringDataArrayDimensionsBoundary.txt";
    {
      std::ofstream stream(input, std::ios::binary);
      stream << "1\n2\n";
    }
    args.insertOrAssign(ReadStringDataArrayFilter::k_InputFile_Key, std::make_any<fs::path>(input));

    const DataPath path({"Parent", "Dimensions"});
    args.insertOrAssign(ReadStringDataArrayFilter::k_SetTupleDimensions, std::make_any<bool>(useDimensions));
    args.insertOrAssign(ReadStringDataArrayFilter::k_DataArrayPath_Key, std::make_any<DataPath>(path));
    args.insertOrAssign(ReadStringDataArrayFilter::k_NTuples_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableParameter::ValueType{{-1}}));
    auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
    CHECK(std::ranges::any_of(result.output_actions.warnings(), [](const Warning& warning) { return warning.code == -22703; }) == useDimensions);
    auto applied = result.output_actions.value().applyAll(dataStructure, IDataAction::Mode::Preflight);
    SIMPLNX_RESULT_REQUIRE_VALID(applied);
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<IArray>(path));
    REQUIRE(dataStructure.getDataRefAs<IArray>(path).getTupleShape() == ShapeType{count});
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("SimplnxCore::ReadStringDataArray: Dimension tuple product overflow", "[SimplnxCore][ReadStringDataArray]")
{
  ReadStringDataArrayFilter filter;
  DataStructure dataStructure;
  auto args = filter.getDefaultArguments();
  const fs::path input = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ReadStringDataArrayDimensionsBoundary.txt";
  {
    std::ofstream stream(input, std::ios::binary);
    stream << "1\n2\n";
  }
  args.insertOrAssign(ReadStringDataArrayFilter::k_InputFile_Key, std::make_any<fs::path>(input));
  args.insertOrAssign(ReadStringDataArrayFilter::k_SetTupleDimensions, std::make_any<bool>(true));
  args.insertOrAssign(ReadStringDataArrayFilter::k_DataArrayPath_Key, std::make_any<DataPath>(DataPath({"Overflow"})));
  args.insertOrAssign(ReadStringDataArrayFilter::k_NTuples_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableParameter::ValueType{{4294967296.0, 4294967296.0}}));
  auto result = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors()[0].code == -79001);
  REQUIRE(result.output_actions.errors()[0].message.find("product") != std::string::npos);
}
