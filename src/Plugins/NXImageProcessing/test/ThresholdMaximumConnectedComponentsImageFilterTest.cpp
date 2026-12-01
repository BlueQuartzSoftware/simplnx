#include "ImageFilterIntegrationTestUtils.hpp"

#include "ItkGoldenTestUtils.hpp"
#include "ReconstructionFilterTestUtils.hpp"

#include "NXImageProcessing/Filters/ThresholdMaximumConnectedComponentsImageFilter.hpp"

#include "MD5/MD5.hpp"
#include "simplnx/Common/Aliases.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/DataStructure/IDataStore.hpp"
#include "simplnx/Filter/Arguments.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Filter/Parameters.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"

#include <catch2/catch.hpp>
#include <nlohmann/json.hpp>
#include <nonstd/span.hpp>

#include <algorithm>
#include <any>
#include <array>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace nx::core;
namespace rt = recon_test;

namespace
{
using TmccFilterType = ThresholdMaximumConnectedComponentsImageFilter;

// Sets the geometry, input, and output keys plus the four operation parameters on the Arguments. The helper runs
// preflight and execute, and requires that both steps succeed.
void RunTMCC(IFilter& filter, DataStructure& dataStructure, const DataPath& inputPath, uint32 minimumObjectSizeInPixels, float64 upperBoundary, uint8 insideValue, uint8 outsideValue,
             const std::string& outputName = "Output")
{
  const DataPath geomPath = inputPath.getParent().getParent();
  Arguments args;
  args.insertOrAssign(TmccFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(TmccFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(TmccFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>(outputName));
  args.insertOrAssign(TmccFilterType::k_MinimumObjectSizeInPixels_Key, std::make_any<uint32>(minimumObjectSizeInPixels));
  args.insertOrAssign(TmccFilterType::k_UpperBoundary_Key, std::make_any<float64>(upperBoundary));
  args.insertOrAssign(TmccFilterType::k_InsideValue_Key, std::make_any<uint8>(insideValue));
  args.insertOrAssign(TmccFilterType::k_OutsideValue_Key, std::make_any<uint8>(outsideValue));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
}
struct ThresholdTestOptions
{
  float64 upper_boundary = 65536.0;
  uint8 inside_value = 1;
  uint8 outside_value = 0;
  uint32 minimum_size = 0;
};

Arguments ThresholdArguments(const DataPath& inputPath, const ThresholdTestOptions& options = {})
{
  const ThresholdMaximumConnectedComponentsImageFilter filter;
  Arguments arguments = filter.getDefaultArguments();
  arguments.insertOrAssign(TmccFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(inputPath.getParent().getParent()));
  arguments.insertOrAssign(TmccFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  arguments.insertOrAssign(TmccFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  arguments.insertOrAssign(TmccFilterType::k_UpperBoundary_Key, std::make_any<float64>(options.upper_boundary));
  arguments.insertOrAssign(TmccFilterType::k_InsideValue_Key, std::make_any<uint8>(options.inside_value));
  arguments.insertOrAssign(TmccFilterType::k_OutsideValue_Key, std::make_any<uint8>(options.outside_value));
  arguments.insertOrAssign(TmccFilterType::k_MinimumObjectSizeInPixels_Key, std::make_any<uint32>(options.minimum_size));
  return arguments;
}

void RequireThresholdMask(const DataStructure& dataStructure, const DataPath& inputPath, const std::vector<uint8>& expected)
{
  const IDataArray* inputPtr = nullptr;
  const IDataArray* outputPtr = nullptr;
  REQUIRE_NOTHROW(inputPtr = &dataStructure.getDataRefAs<IDataArray>(inputPath));
  const DataPath outputPath = inputPath.replaceName("Output");
  REQUIRE_NOTHROW(outputPtr = &dataStructure.getDataRefAs<IDataArray>(outputPath));
  REQUIRE(outputPtr->getDataType() == DataType::uint8);
  REQUIRE(outputPtr->getTupleShape() == inputPtr->getTupleShape());
  REQUIRE(outputPtr->getComponentShape() == ShapeType{1});
  REQUIRE(outputPtr->getNumberOfTuples() == expected.size());
  const UInt8ArrayType* maskPtr = nullptr;
  REQUIRE_NOTHROW(maskPtr = &dataStructure.getDataRefAs<UInt8ArrayType>(outputPath));
  std::vector<uint8> actual(expected.size());
  const auto readResult = maskPtr->getDataStoreRef().copyIntoBuffer(0, nonstd::span<uint8>(actual.data(), actual.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(readResult);
  REQUIRE(actual == expected);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace
TEST_CASE("NXImageProcessing::ThresholdMaximumConnectedComponentsImageFilter: initial midpoint includes the finite image minimum",
          "[NXImageProcessing][Issue1874][ThresholdMaximumConnectedComponentsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel prefsSentinel(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const int32 offset = GENERATE(100, 0);
  const DataPath inputPath = rt::BuildImageFromPattern<int32>(dataStructure, 2, 1, 1, {offset, offset + 2});
  const ThresholdMaximumConnectedComponentsImageFilter filter;
  const auto arguments = ThresholdArguments(inputPath);
  REQUIRE(filter.getDefaultArguments().value<float64>(TmccFilterType::k_UpperBoundary_Key) == 65536.0);
  const DataPath outputPath = inputPath.replaceName("Output");
  const auto preflightResult = filter.preflight(dataStructure, arguments);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto executeResult = filter.execute(dataStructure, arguments);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const IDataArray* outputArrayPtr = nullptr;
  REQUIRE_NOTHROW(outputArrayPtr = &dataStructure.getDataRefAs<IDataArray>(outputPath));
  REQUIRE(outputArrayPtr->getDataType() == DataType::uint8);
  REQUIRE(outputArrayPtr->getTupleShape() == ShapeType{1, 1, 2});
  REQUIRE(outputArrayPtr->getComponentShape() == ShapeType{1});
  const UInt8ArrayType* maskPtr = nullptr;
  REQUIRE_NOTHROW(maskPtr = &dataStructure.getDataRefAs<UInt8ArrayType>(outputPath));

  // At offset 100, the historical midpoint was 1 and selected both cells. The corrected midpoint is 101.
  CHECK(maskPtr->getValue(0) == uint8{0});
  CHECK(maskPtr->getValue(1) == uint8{1});
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEMPLATE_TEST_CASE("NXImageProcessing::ThresholdMaximumConnectedComponentsImageFilter: native integer endpoints retain exact width-one and width-two masks",
                   "[NXImageProcessing][Issue1874][ThresholdMaximumConnectedComponentsImageFilter]", int8, uint8, int16, uint16, int32, uint32, int64, uint64)
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const TestType width = static_cast<TestType>(GENERATE(1, 2));
  const bool nearMaximum = GENERATE(false, true);
  const TestType low = nearMaximum ? static_cast<TestType>(std::numeric_limits<TestType>::max() - width) : std::numeric_limits<TestType>::lowest();
  const TestType high = static_cast<TestType>(low + width);
  DataStructure dataStructure;
  const auto inputPath = rt::BuildImageFromPattern<TestType>(dataStructure, 2, 1, 1, {low, high});
  const ThresholdMaximumConnectedComponentsImageFilter filter;
  const auto result = filter.execute(dataStructure, ThresholdArguments(inputPath, {.upper_boundary = std::numeric_limits<float64>::max()}));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().empty());
  // Width one rounds the midpoint to low; width two places it strictly between the endpoints.
  RequireThresholdMask(dataStructure, inputPath, width == 1 ? std::vector<uint8>{1, 1} : std::vector<uint8>{0, 1});
}

TEMPLATE_TEST_CASE("NXImageProcessing::ThresholdMaximumConnectedComponentsImageFilter: full native integer spans keep the absolute-two heuristic",
                   "[NXImageProcessing][Issue1874][ThresholdMaximumConnectedComponentsImageFilter]", int8, uint8, int16, uint16, int32, uint32, int64, uint64)
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const auto inputPath = rt::BuildImageFromPattern<TestType>(dataStructure, 2, 1, 1, {std::numeric_limits<TestType>::lowest(), std::numeric_limits<TestType>::max()});
  const ThresholdMaximumConnectedComponentsImageFilter filter;
  const auto result = filter.execute(dataStructure, ThresholdArguments(inputPath, {.upper_boundary = std::numeric_limits<float64>::max()}));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().empty());
  // Two adjacent pixels always score one component. Left ties halve the odd span until width 1; midpoint is then the native minimum.
  RequireThresholdMask(dataStructure, inputPath, {1, 1});
}

TEST_CASE("NXImageProcessing::ThresholdMaximumConnectedComponentsImageFilter: caps clamp before 64-bit conversion and preserve lower truncation",
          "[NXImageProcessing][Issue1874][ThresholdMaximumConnectedComponentsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  SECTION("ordinary default includes its upper endpoint and excludes the next value")
  {
    DataStructure dataStructure;
    const auto inputPath = rt::BuildImageFromPattern<int32>(dataStructure, 2, 1, 1, {65536, 65537});
    const ThresholdMaximumConnectedComponentsImageFilter filter;
    auto args = image_integration::ImageArguments(filter, inputPath, "Output");
    const auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    REQUIRE(result.result.warnings().empty());
    RequireThresholdMask(dataStructure, inputPath, {1, 0});
  }
  SECTION("signed exclusive high and finite overflow")
  {
    const float64 cap = GENERATE(0x1p63, std::numeric_limits<float64>::max());
    DataStructure dataStructure;
    const auto inputPath = rt::BuildImageFromPattern<int64>(dataStructure, 2, 1, 1, {std::numeric_limits<int64>::max() - 2, std::numeric_limits<int64>::max()});
    const ThresholdMaximumConnectedComponentsImageFilter filter;
    const auto result = filter.execute(dataStructure, ThresholdArguments(inputPath, {.upper_boundary = cap}));
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    REQUIRE(result.result.warnings().empty());
    RequireThresholdMask(dataStructure, inputPath, {0, 1});
  }
  SECTION("unsigned exclusive high and finite overflow")
  {
    const float64 cap = GENERATE(0x1p64, std::numeric_limits<float64>::max());
    DataStructure dataStructure;
    const auto inputPath = rt::BuildImageFromPattern<uint64>(dataStructure, 2, 1, 1, {std::numeric_limits<uint64>::max() - 2, std::numeric_limits<uint64>::max()});
    const ThresholdMaximumConnectedComponentsImageFilter filter;
    const auto result = filter.execute(dataStructure, ThresholdArguments(inputPath, {.upper_boundary = cap}));
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    REQUIRE(result.result.warnings().empty());
    RequireThresholdMask(dataStructure, inputPath, {0, 1});
  }
  SECTION("unsigned negative fraction remains zero")
  {
    DataStructure dataStructure;
    const auto inputPath = rt::BuildImageFromPattern<uint8>(dataStructure, 2, 1, 1, {0, 2});
    const ThresholdMaximumConnectedComponentsImageFilter filter;
    const auto result = filter.execute(dataStructure, ThresholdArguments(inputPath, {.upper_boundary = -0.5}));
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    REQUIRE(result.result.warnings().empty());
    RequireThresholdMask(dataStructure, inputPath, {1, 0});
  }
  SECTION("signed low fraction truncates into range")
  {
    DataStructure dataStructure;
    const auto inputPath = rt::BuildImageFromPattern<int8>(dataStructure, 2, 1, 1, {-128, -126});
    const ThresholdMaximumConnectedComponentsImageFilter filter;
    const auto result = filter.execute(dataStructure, ThresholdArguments(inputPath, {.upper_boundary = -128.75}));
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    REQUIRE(result.result.warnings().empty());
    RequireThresholdMask(dataStructure, inputPath, {1, 0});
  }
}

TEST_CASE("NXImageProcessing::ThresholdMaximumConnectedComponentsImageFilter: low and empty bands return warned Outside values",
          "[NXImageProcessing][Issue1874][ThresholdMaximumConnectedComponentsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const float64 cap = GENERATE(-1.0, 99.0);
  const uint8 outside = GENERATE(uint8{0}, uint8{7});
  DataStructure dataStructure;
  const auto inputPath = rt::BuildImageFromPattern<uint64>(dataStructure, 2, 1, 1, {100, 102});
  const ThresholdMaximumConnectedComponentsImageFilter filter;
  const auto result = filter.execute(dataStructure, ThresholdArguments(inputPath, {.upper_boundary = cap, .outside_value = outside}));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().size() == 1);
  REQUIRE(result.result.warnings().front().code == -28615);
  RequireThresholdMask(dataStructure, inputPath, {outside, outside});
}

TEST_CASE("NXImageProcessing::ThresholdMaximumConnectedComponentsImageFilter: nonfinite Upper Boundary fails preflight and execute",
          "[NXImageProcessing][Issue1874][ThresholdMaximumConnectedComponentsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const auto inputPath = rt::BuildImageFromPattern<uint64>(dataStructure, 2, 1, 1, {100, 102});
  const ThresholdMaximumConnectedComponentsImageFilter filter;
  const float64 cap = GENERATE(std::numeric_limits<float64>::quiet_NaN(), -std::numeric_limits<float64>::infinity(), std::numeric_limits<float64>::infinity());
  const auto args = ThresholdArguments(inputPath, {.upper_boundary = cap});
  const auto result = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().front().code == -28610);
  REQUIRE(result.output_actions.errors().front().message.find("Upper Boundary") != std::string::npos);
  REQUIRE(result.output_actions.errors().front().message.find("finite cutoff") != std::string::npos);
  const auto execution = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(execution.result);
  REQUIRE(execution.result.errors().front().code == -28610);
  REQUIRE(dataStructure.getDataAs<IDataArray>(inputPath.replaceName("Output")) == nullptr);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::ThresholdMaximumConnectedComponentsImageFilter: finite bounds classify mixed data in any order",
          "[NXImageProcessing][Issue1874][ThresholdMaximumConnectedComponentsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const usize placement = GENERATE(usize{0}, usize{1}, usize{2});
  const uint8 outside = GENERATE(uint8{0}, uint8{7});
  std::vector<float64> values{0, 2};
  values.insert(values.begin() + static_cast<std::vector<float64>::difference_type>(placement),
                {std::numeric_limits<float64>::quiet_NaN(), -std::numeric_limits<float64>::infinity(), std::numeric_limits<float64>::infinity()});
  std::vector<uint8> expected{outside, 1};
  expected.insert(expected.begin() + static_cast<std::vector<uint8>::difference_type>(placement), {outside, outside, outside});
  DataStructure dataStructure;
  const auto inputPath = rt::BuildImageFromPattern<float64>(dataStructure, values.size(), 1, 1, values);
  const ThresholdMaximumConnectedComponentsImageFilter filter;
  const auto result = filter.execute(dataStructure, ThresholdArguments(inputPath, {.outside_value = outside}));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().empty());
  RequireThresholdMask(dataStructure, inputPath, expected);
}

TEST_CASE("NXImageProcessing::ThresholdMaximumConnectedComponentsImageFilter: all nonfinite input fills the outside value",
          "[NXImageProcessing][Issue1874][ThresholdMaximumConnectedComponentsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const int32 kind = GENERATE(0, 1, 2, 3);
  const uint8 outside = GENERATE(uint8{0}, uint8{7});
  const uint8 inside = GENERATE(uint8{0}, uint8{1});
  const std::array<float64, 3> nonfinite{std::numeric_limits<float64>::quiet_NaN(), -std::numeric_limits<float64>::infinity(), std::numeric_limits<float64>::infinity()};
  const std::vector<float64> values = kind == 3 ? std::vector<float64>{nonfinite.at(2), nonfinite.at(0), nonfinite.at(1)} : std::vector<float64>(3, nonfinite.at(static_cast<usize>(kind)));
  DataStructure dataStructure;
  const auto inputPath = rt::BuildImageFromPattern<float64>(dataStructure, 3, 1, 1, values);
  const ThresholdMaximumConnectedComponentsImageFilter filter;
  const auto result = filter.execute(dataStructure, ThresholdArguments(inputPath, {.upper_boundary = 65536, .inside_value = inside, .outside_value = outside, .minimum_size = 10}));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().empty());
  RequireThresholdMask(dataStructure, inputPath, {outside, outside, outside});
}

TEST_CASE("NXImageProcessing::ThresholdMaximumConnectedComponentsImageFilter: floating rounding distinguishes convergence from a repeated wide state",
          "[NXImageProcessing][Issue1874][ThresholdMaximumConnectedComponentsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const bool roundUp = GENERATE(false, true);
  DataStructure dataStructure;
  const auto inputPath = rt::BuildImageFromPattern<float32>(dataStructure, 2, 1, 1, roundUp ? std::vector<float32>{33554436.0F, 33554440.0F} : std::vector<float32>{33554432.0F, 33554436.0F});
  const ThresholdMaximumConnectedComponentsImageFilter filter;
  const auto result = filter.execute(dataStructure, ThresholdArguments(inputPath, {.upper_boundary = std::numeric_limits<float64>::max()}));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().size() == (roundUp ? 1 : 0));
  if(roundUp)
  {
    REQUIRE(result.result.warnings().front().code == -28616);
  }
  // A lower rounded midpoint moves high down to low (width 0); only the upper-rounded state repeats at width 4.
  RequireThresholdMask(dataStructure, inputPath, roundUp ? std::vector<uint8>{0, 1} : std::vector<uint8>{1, 1});
}

TEMPLATE_TEST_CASE("NXImageProcessing::ThresholdMaximumConnectedComponentsImageFilter: opposite finite floating extrema keep finite search candidates",
                   "[NXImageProcessing][Issue1874][ThresholdMaximumConnectedComponentsImageFilter]", float32, float64)
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const auto inputPath = rt::BuildImageFromPattern<TestType>(dataStructure, 2, 1, 1, {-std::numeric_limits<TestType>::max(), std::numeric_limits<TestType>::max()});
  const ThresholdMaximumConnectedComponentsImageFilter filter;
  const auto result = filter.execute(dataStructure, ThresholdArguments(inputPath, {.upper_boundary = std::numeric_limits<float64>::max()}));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().size() == 1);
  REQUIRE(result.result.warnings().front().code == -28616);
  // Every score ties. Near -MAX, adjacent native endpoints are farther than 2 apart; ties-to-even retains the upper candidate.
  RequireThresholdMask(dataStructure, inputPath, {0, 1});
}

TEST_CASE("NXImageProcessing::ThresholdMaximumConnectedComponentsImageFilter: nonzero scoring minimum sizes and the fixed scale stop are preserved",
          "[NXImageProcessing][Issue1874][ThresholdMaximumConnectedComponentsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const ThresholdMaximumConnectedComponentsImageFilter filter;
  SECTION("strict-right score selects isolated bright peaks")
  {
    const auto inputPath = rt::BuildImageFromPattern<int32>(dataStructure, 8, 1, 1, {0, 4, 6, 4, 6, 4, 0, 8});
    const auto result = filter.execute(dataStructure, ThresholdArguments(inputPath));
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    RequireThresholdMask(dataStructure, inputPath, {0, 0, 1, 0, 1, 0, 0, 1});
  }
  SECTION("minimum size affects scoring but does not remove the final singleton")
  {
    const auto inputPath = rt::BuildImageFromPattern<int32>(dataStructure, 8, 1, 1, {0, 4, 6, 4, 6, 4, 0, 8});
    const auto result = filter.execute(dataStructure, ThresholdArguments(inputPath, {.upper_boundary = 65536, .minimum_size = 2}));
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    RequireThresholdMask(dataStructure, inputPath, {0, 1, 1, 1, 1, 1, 0, 1});
  }
  SECTION("size exactly one qualifies for a minimum of one")
  {
    const auto inputPath = rt::BuildImageFromPattern<int32>(dataStructure, 8, 1, 1, {0, 4, 6, 4, 6, 4, 0, 8});
    const auto result = filter.execute(dataStructure, ThresholdArguments(inputPath, {.upper_boundary = 65536, .minimum_size = 1}));
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    RequireThresholdMask(dataStructure, inputPath, {0, 0, 1, 0, 1, 0, 0, 1});
  }
  SECTION("zero Inside and nonzero Outside score the complement")
  {
    const auto inputPath = rt::BuildImageFromPattern<int32>(dataStructure, 8, 1, 1, {0, 4, 0, 4, 0, 4, 0, 8});
    const auto result = filter.execute(dataStructure, ThresholdArguments(inputPath, {.upper_boundary = 65536, .inside_value = 0, .outside_value = 1}));
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    RequireThresholdMask(dataStructure, inputPath, {1, 0, 1, 0, 1, 0, 1, 0});
  }
  SECTION("both nonzero score the whole image and ties select left")
  {
    const auto inputPath = rt::BuildImageFromPattern<int32>(dataStructure, 8, 1, 1, {0, 4, 6, 4, 6, 4, 0, 8});
    const auto result = filter.execute(dataStructure, ThresholdArguments(inputPath, {.upper_boundary = 65536, .outside_value = 7}));
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    RequireThresholdMask(dataStructure, inputPath, {7, 1, 1, 1, 1, 1, 7, 1});
  }
  SECTION("binary width one still skips search")
  {
    const auto inputPath = rt::BuildImageFromPattern<int32>(dataStructure, 4, 1, 1, {0, 1, 0, 1});
    const auto result = filter.execute(dataStructure, ThresholdArguments(inputPath));
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    RequireThresholdMask(dataStructure, inputPath, {1, 1, 1, 1});
  }
  SECTION("constant negative data use their actual constant")
  {
    const auto inputPath = rt::BuildImageFromPattern<int32>(dataStructure, 2, 1, 1, {-5, -5});
    const auto result = filter.execute(dataStructure, ThresholdArguments(inputPath));
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    RequireThresholdMask(dataStructure, inputPath, {1, 1});
  }
  SECTION("normalized width one remains distinct from the scaled image")
  {
    const bool scaled = GENERATE(false, true);
    const auto inputPath = rt::BuildImageFromPattern<float64>(dataStructure, 8, 1, 1, scaled ? std::vector<float64>{0, 40, 10, 40, 10, 40, 0, 100} : std::vector<float64>{0, .4, .1, .4, .1, .4, 0, 1});
    const auto result = filter.execute(dataStructure, ThresholdArguments(inputPath));
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    RequireThresholdMask(dataStructure, inputPath, scaled ? std::vector<uint8>{0, 1, 0, 1, 0, 1, 0, 1} : std::vector<uint8>{0, 0, 0, 0, 0, 0, 0, 1});
  }
}

TEST_CASE("NXImageProcessing::ThresholdMaximumConnectedComponentsImageFilter: version-one numeric cutoffs survive a JSON text round trip",
          "[NXImageProcessing][ThresholdMaximumConnectedComponentsImageFilter]")
{
  const ThresholdMaximumConnectedComponentsImageFilter filter;
  const auto defaults = filter.getDefaultArguments();
  REQUIRE(filter.parametersVersion() == 1);
  REQUIRE(defaults.value<float64>(TmccFilterType::k_UpperBoundary_Key) == 65536.0);
  REQUIRE_FALSE(filter.parameters().contains("nonfinite_input_handling_index"));
  auto args = defaults;
  const float64 cutoff = GENERATE(-0.75, 0.0, 137.125, 65536.0);
  args.insertOrAssign(TmccFilterType::k_UpperBoundary_Key, std::make_any<float64>(cutoff));
  const auto saved = nlohmann::json::parse(filter.toJson(args).dump());
  const auto& parameter = saved.at("upper_boundary");
  REQUIRE(parameter.at("version") == 1);
  REQUIRE(parameter.at("value").is_number());
  REQUIRE(parameter.at("value").get<float64>() == cutoff);
  const auto restored = filter.fromJson(saved);
  SIMPLNX_RESULT_REQUIRE_VALID(restored);
  REQUIRE(restored.value().value<float64>(TmccFilterType::k_UpperBoundary_Key) == cutoff);
}

// -----------------------------------------------------------------------------
// (1) Preflight guards: a multi-component input is rejected (requireScalar); a valid scalar input (of ANY numeric
//     type, incl. float) produces a FIXED uint8 output array (AlwaysUInt8Type).
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::ThresholdMaximumConnectedComponentsImageFilter: preflight guards", "[NXImageProcessing][ThresholdMaximumConnectedComponentsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  SECTION("multi-component rejected")
  {
    DataStructure dataStructure;
    const DataPath scalarPath = rt::BuildImageFromPattern<int32>(dataStructure, 6, 6, 1, std::vector<int32>(36, 0));
    const DataPath vecPath({"Image Geometry", "CellData", "Vec"});
    auto vecStore = data_store_utilities::CreateDataStore<int32>(dataStructure, vecPath, {1, 6, 6}, {3});
    const auto& cellAM = dataStructure.getDataRefAs<AttributeMatrix>(DataPath({"Image Geometry", "CellData"}));
    DataArray<int32>::Create(dataStructure, "Vec", vecStore, cellAM.getId());
    const DataPath geomPath = vecPath.getParent().getParent();
    TmccFilterType filter;
    Arguments args;
    args.insertOrAssign(TmccFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
    args.insertOrAssign(TmccFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(vecPath));
    args.insertOrAssign(TmccFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(TmccFilterType::k_MinimumObjectSizeInPixels_Key, std::make_any<uint32>(0u));
    args.insertOrAssign(TmccFilterType::k_UpperBoundary_Key, std::make_any<float64>(65536.0));
    args.insertOrAssign(TmccFilterType::k_InsideValue_Key, std::make_any<uint8>(uint8{1}));
    args.insertOrAssign(TmccFilterType::k_OutsideValue_Key, std::make_any<uint8>(uint8{0}));
    const auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().front().code == nx::core::image_processing::k_NonScalarInput);
  }
  SECTION("scalar input (incl. float) creates a uint8 output")
  {
    DataStructure dataStructure;
    const std::vector<float32> field = rt::MakeGradientNoisePattern<float32>(12, 12, 1);
    const DataPath inputPath = rt::BuildImageFromPattern<float32>(dataStructure, 12, 12, 1, field);
    TmccFilterType filter;
    RunTMCC(filter, dataStructure, inputPath, /*minimumObjectSizeInPixels=*/0u, /*upperBoundary=*/65536.0, /*insideValue=*/1u, /*outsideValue=*/0u);
    const DataPath outputPath({"Image Geometry", "CellData", "Output"});
    REQUIRE(dataStructure.getDataRefAs<IDataArray>(outputPath).getDataType() == DataType::uint8);
  }
}

// -----------------------------------------------------------------------------
// ITK-sourced real-image golden -- duplicates ITKThresholdMaximumConnectedComponentsImageTest.cpp on our ITK-free
// filter. The output is a fixed uint8 binary image (AlwaysUInt8Type). The durable golden is an md5 pin. The helper pins
// ForceInCore.
//   default:    cthead1.png, defaults (MinimumObjectSizeInPixels 0, UpperBoundary 65536, Inside 1, Outside 0).
//   parameters: cthead1.png, MinimumObjectSizeInPixels = 40 AND UpperBoundary = 150.
// RA-Float.nrrd has distinct corrected and historical mask oracles below.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::ThresholdMaximumConnectedComponentsImageFilter: ITK real-image golden (default)", "[NXImageProcessing][ItkGolden][ThresholdMaximumConnectedComponentsImageFilter]")
{
  rt::RunReconstructionMd5ItkGolden<ThresholdMaximumConnectedComponentsImageFilter>("cthead1.png", "c84b75c78c33844251a1095d9cbcffb9");
}

TEST_CASE("NXImageProcessing::ThresholdMaximumConnectedComponentsImageFilter: ITK real-image golden (parameters)", "[NXImageProcessing][ItkGolden][ThresholdMaximumConnectedComponentsImageFilter]")
{
  rt::RunReconstructionMd5ItkGolden<ThresholdMaximumConnectedComponentsImageFilter>("cthead1.png", "27c6cf8494fcc4e414f1c420e7a9ca6f", [](Arguments& args) {
    args.insertOrAssign(ThresholdMaximumConnectedComponentsImageFilter::k_MinimumObjectSizeInPixels_Key, std::make_any<uint32>(40u));
    args.insertOrAssign(ThresholdMaximumConnectedComponentsImageFilter::k_UpperBoundary_Key, std::make_any<float64>(150.0));
  });
}

TEST_CASE("NXImageProcessing::ThresholdMaximumConnectedComponentsImageFilter: corrected-midpoint real-image regression (float)",
          "[NXImageProcessing][Issue1874][ThresholdMaximumConnectedComponentsImageFilter][MidpointMigration]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const DataPath geometryPath({"Image Geometry"});
  const DataPath inputPath({"Image Geometry", "CellData", "Input"});
  const auto readResult = ip_golden::ReadInputImage(dataStructure, ip_golden::InputPath("RA-Float.nrrd"), geometryPath, "CellData", "Input");
  SIMPLNX_RESULT_REQUIRE_VALID(readResult);
  const IDataArray* inputArrayPtr = nullptr;
  REQUIRE_NOTHROW(inputArrayPtr = &dataStructure.getDataRefAs<IDataArray>(inputPath));
  REQUIRE(inputArrayPtr->getDataType() == DataType::float32);
  REQUIRE(inputArrayPtr->getTupleShape() == ShapeType{64, 64, 64});
  REQUIRE(inputArrayPtr->getComponentShape() == ShapeType{1});
  REQUIRE(inputArrayPtr->getNumberOfTuples() == 262144);
  const Float32ArrayType* inputPtr = nullptr;
  REQUIRE_NOTHROW(inputPtr = &dataStructure.getDataRefAs<Float32ArrayType>(inputPath));

  // Independent six-neighbor counts on RA-Float.nrrd give the historical and corrected cutoffs below.
  constexpr float32 legacyThreshold = 24164.05859375F;
  constexpr float32 correctedThreshold = 24166.107421875F;
  constexpr float32 upperBoundary = 65536.0F;
  std::vector<uint8> legacyMask(inputPtr->getNumberOfTuples());
  std::vector<uint8> correctedMask(inputPtr->getNumberOfTuples());
  usize legacyForeground = 0;
  usize correctedForeground = 0;
  usize changedPixels = 0;
  bool allFinite = true;
  float32 minimum = std::numeric_limits<float32>::max();
  float32 maximum = std::numeric_limits<float32>::lowest();
  for(usize index = 0; index < inputPtr->getNumberOfTuples(); ++index)
  {
    const float32 value = inputPtr->getValue(index);
    allFinite = allFinite && std::isfinite(value);
    minimum = std::min(minimum, value);
    maximum = std::max(maximum, value);
    const bool legacyInside = value >= legacyThreshold && value <= upperBoundary;
    const bool correctedInside = value >= correctedThreshold && value <= upperBoundary;
    legacyMask[index] = legacyInside ? uint8{1} : uint8{0};
    correctedMask[index] = correctedInside ? uint8{1} : uint8{0};
    legacyForeground += static_cast<usize>(legacyInside);
    correctedForeground += static_cast<usize>(correctedInside);
    changedPixels += static_cast<usize>(legacyInside != correctedInside);
  }
  REQUIRE(allFinite);
  REQUIRE(minimum == -1146.0F);
  REQUIRE(maximum == 32767.0F);
  REQUIRE(legacyForeground == 99487);
  REQUIRE(correctedForeground == 99328);
  REQUIRE(changedPixels == 159);

  MD5 legacyHash;
  legacyHash.update(legacyMask.data(), static_cast<MD5::size_type>(legacyMask.size()));
  legacyHash.finalize();
  REQUIRE(legacyHash.hexdigest() == "e475b27bd0dd66ede330c4eab93c17e9"); // Active reference to the legacy segmentation.
  MD5 correctedHash;
  correctedHash.update(correctedMask.data(), static_cast<MD5::size_type>(correctedMask.size()));
  correctedHash.finalize();
  REQUIRE(correctedHash.hexdigest() == "63d4c611a5633ba010f1857401b13150");

  const ThresholdMaximumConnectedComponentsImageFilter filter;
  const auto preflight = filter.preflight(dataStructure, ThresholdArguments(inputPath, {.upper_boundary = 65536.0}));
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto result = filter.execute(dataStructure, ThresholdArguments(inputPath, {.upper_boundary = 65536.0}));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().empty());
  RequireThresholdMask(dataStructure, inputPath, correctedMask);
  REQUIRE(ip_golden::ComputeMd5Hash(dataStructure, inputPath.replaceName("Output")) == "63d4c611a5633ba010f1857401b13150");
  // Independent flood-fill evidence gives 3715 legacy versus 3712 corrected components. The retained search
  // can select fewer components after the arithmetic fix; this regression is not an ITK-parity or optimum claim.
}

TEST_CASE("NXImageProcessing::ThresholdMaximumConnectedComponentsImageFilter: resident threshold and downstream components",
          "[NXImageProcessing][ImageFilterIntegration][ThresholdMaximumConnectedComponentsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  image_integration::CheckThresholdComponents(IDataStore::StoreType::InMemory);
}
