#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include <algorithm>
#include <any>
#include <array>
#include <catch2/catch.hpp>
#include <cmath>
#include <filesystem>
#include <memory>

#include <nonstd/span.hpp>

#include "SimplnxCore/Filters/Algorithms/CreateColorMap.hpp"
#include "SimplnxCore/Filters/Algorithms/CreateColorMapDirect.hpp"
#include "SimplnxCore/Filters/Algorithms/CreateColorMapScanline.hpp"
#include "SimplnxCore/Filters/CreateColorMapFilter.hpp"
#include "SimplnxCore/Filters/ReadTextDataArrayFilter.hpp"

#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/Parameters/DynamicTableParameter.hpp"
#include "simplnx/UnitTest/PendingDataStore.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/ColorTableUtilities.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <limits>

namespace fs = std::filesystem;
using namespace nx::core;

namespace
{
const fs::path k_TestFilesDir = fs::path(nx::core::unit_test::k_DREAM3DDataDir.str()) / "TestFiles" / "generate_color_table_test";
const fs::path k_InputImageFilePath = k_TestFilesDir / "ColorTableTestFile.txt";

const std::string k_BlackBlueWhitePresetName = "Black, Blue and White";
const std::string k_BlackOrangeWhitePresetName = "Black, Orange and White";
const std::string k_BlackBodyRadiationPresetName = "Black-Body Radiation";
const std::string k_BlueToYellowPresetName = "Blue to Yellow";
const std::string k_ColdAndHotPresetName = "Cold and Hot";
const std::string k_GrayscalePresetName = "Grayscale";
const std::string k_HazePresetName = "Haze";
const std::string k_HSVPresetName = "hsv";
const std::string k_JetPresetName = "Jet";
const std::string k_RainbowBlendedBlackPresetName = "Rainbow Blended Black";
const std::string k_RainbowBlendedGreyPresetName = "Rainbow Blended Grey";
const std::string k_RainbowBlendedWhitePresetName = "Rainbow Blended White";
const std::string k_RainbowDesaturatedPresetName = "Rainbow Desaturated";
const std::string k_RainbowPresetName = "Rainbow";
const std::string k_XRayPresetName = "X Ray";

constexpr usize k_BenchmarkDim = 200;
constexpr usize k_BenchmarkSliceTuples = k_BenchmarkDim * k_BenchmarkDim;
constexpr usize k_BenchmarkTotalTuples = k_BenchmarkDim * k_BenchmarkDim * k_BenchmarkDim;
// Samples the preset endpoints, both internal control-point boundaries, and each interval midpoint.
constexpr std::array<uint16, 7> k_BenchmarkInputValues = {0, 166, 333, 500, 666, 833, 1000};
constexpr std::array<std::array<uint8, 3>, 7> k_BenchmarkExpectedColors = {std::array<uint8, 3>{0, 0, 0},      std::array<uint8, 3>{0, 0, 63},    std::array<uint8, 3>{0, 0, 128},
                                                                           std::array<uint8, 3>{0, 64, 191},   std::array<uint8, 3>{0, 128, 255}, std::array<uint8, 3>{127, 191, 255},
                                                                           std::array<uint8, 3>{255, 255, 255}};
const DataPath k_BenchmarkInputPath({"Color Map Input"});
const std::string k_BenchmarkOutputName = "Color Map RGB";
const DataPath k_BenchmarkOutputPath({k_BenchmarkOutputName});

std::array<uint8, 3> ExpectedColorFromRawPreset(float32 sample, const std::vector<float32>& controls)
{
  // The archived inputs span [-1, 1]. Use the original preset positions as the
  // interpolation domain so the test is independent of the normalized bins.
  constexpr usize k_ControlSize = 4;
  const usize last = controls.size() - k_ControlSize;
  const float64 position = std::lerp(static_cast<float64>(controls.front()), static_cast<float64>(controls[last]), (static_cast<float64>(sample) + 1.0) / 2.0);
  usize right = k_ControlSize;
  while(right < last && controls[right] < position)
  {
    right += k_ControlSize;
  }
  const usize left = right - k_ControlSize;
  const float64 leftPosition = controls[left];
  const float64 rightPosition = controls[right];
  const float64 fraction = (position - leftPosition) / (rightPosition - leftPosition);
  std::array<uint8, 3> rgb{};
  for(usize channel = 0; channel < rgb.size(); ++channel)
  {
    const float64 low = controls[left + channel + 1];
    const float64 high = controls[right + channel + 1];
    rgb[channel] = static_cast<uint8>(std::lerp(low, high, fraction) * 255.0);
  }
  return rgb;
}

std::map<std::string, nlohmann::json> ReadPresets()
{
  Result<nlohmann::json> result = color_table_utilities::LoadAllRGBPresets();
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  std::map<std::string, nlohmann::json> presetsMap;
  for(const nlohmann::json& preset : result.value())
  {
    if(color_table_utilities::IsValidPreset(preset))
    {
      presetsMap.insert({preset["Name"].get<std::string>(), preset});
    }
  }

  return presetsMap;
}
} // namespace

TEST_CASE("SimplnxCore::CreateColorMap: unresolved input fails but empty input succeeds", "[SimplnxCore][CreateColorMap][TupleShape]")
{
  const bool pending = GENERATE(false, true);
  const bool direct = GENERATE(false, true);
  CAPTURE(pending, direct);
  DataStructure data;
  if(pending)
  {
    REQUIRE(Float32ArrayType::Create(data, "Signal", std::make_shared<unit_test::PendingDataStore<float32>>()) != nullptr);
  }
  else
  {
    REQUIRE(Float32ArrayType::CreateWithStore<DataStore<float32>>(data, "Signal", {0}, {1}) != nullptr);
  }
  REQUIRE(UInt8ArrayType::CreateWithStore<DataStore<uint8>>(data, "Colors", {0}, {3}) != nullptr);
  CreateColorMapInputValues inputs;
  inputs.preset_name = k_BlackBlueWhitePresetName;
  inputs.selected_data_array_path = DataPath({"Signal"});
  inputs.rgb_array_path = DataPath({"Colors"});
  const auto result = direct ? CreateColorMapDirect(data, {}, false, &inputs)() : CreateColorMapScanline(data, {}, false, &inputs)();
  if(pending)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors().front().code == TupleShapeType::k_UnresolvedCount);
    CHECK(result.errors().front().message.find("Signal") != std::string::npos);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }
}

TEST_CASE("SimplnxCore::CreateColorMapFilter: Valid filter execution")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "generate_color_table_test.tar.gz", "generate_color_table_test");

  DataStructure dataStructure;

  std::map<std::string, nlohmann::json> presetsMap = ReadPresets();

  // Load the image input.
  {
    const ReadTextDataArrayFilter filter;
    Arguments args;

    args.insertOrAssign(ReadTextDataArrayFilter::k_InputFile_Key, std::make_any<fs::path>(k_InputImageFilePath));
    args.insertOrAssign(ReadTextDataArrayFilter::k_ScalarType_Key, std::make_any<NumericType>(NumericType::float32));
    args.insertOrAssign(ReadTextDataArrayFilter::k_NComp_Key, std::make_any<uint64>(1));
    args.insertOrAssign(ReadTextDataArrayFilter::k_NTuples_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{static_cast<double>(37989)}}));
    args.insertOrAssign(ReadTextDataArrayFilter::k_DataArrayPath_Key, std::make_any<DataPath>(DataPath{{constants::k_ConfidenceIndexWithSpaces.str()}}));

    IFilter::ExecuteResult executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  // Apply the selected color preset.
  const CreateColorMapFilter filter;
  Arguments args;

  SECTION(k_BlackBlueWhitePresetName)
  {
    REQUIRE(!presetsMap[k_BlackBlueWhitePresetName].empty());
    args.insertOrAssign(CreateColorMapFilter::k_SelectedPreset_Key, std::make_any<std::string>(k_BlackBlueWhitePresetName));
  }
  SECTION(k_BlackOrangeWhitePresetName)
  {
    REQUIRE(!presetsMap[k_BlackOrangeWhitePresetName].empty());
    args.insertOrAssign(CreateColorMapFilter::k_SelectedPreset_Key, std::make_any<std::string>(k_BlackOrangeWhitePresetName));
  }
  SECTION(k_BlackBodyRadiationPresetName)
  {
    REQUIRE(!presetsMap[k_BlackBodyRadiationPresetName].empty());
    args.insertOrAssign(CreateColorMapFilter::k_SelectedPreset_Key, std::make_any<std::string>(k_BlackBodyRadiationPresetName));
  }
  SECTION(k_BlueToYellowPresetName)
  {
    REQUIRE(!presetsMap[k_BlueToYellowPresetName].empty());
    args.insertOrAssign(CreateColorMapFilter::k_SelectedPreset_Key, std::make_any<std::string>(k_BlueToYellowPresetName));
  }
  SECTION(k_ColdAndHotPresetName)
  {
    REQUIRE(!presetsMap[k_ColdAndHotPresetName].empty());
    args.insertOrAssign(CreateColorMapFilter::k_SelectedPreset_Key, std::make_any<std::string>(k_ColdAndHotPresetName));
  }
  SECTION(k_GrayscalePresetName)
  {
    REQUIRE(!presetsMap[k_GrayscalePresetName].empty());
    args.insertOrAssign(CreateColorMapFilter::k_SelectedPreset_Key, std::make_any<std::string>(k_GrayscalePresetName));
  }
  SECTION(k_HazePresetName)
  {
    REQUIRE(!presetsMap[k_HazePresetName].empty());
    args.insertOrAssign(CreateColorMapFilter::k_SelectedPreset_Key, std::make_any<std::string>(k_HazePresetName));
  }
  SECTION(k_HSVPresetName)
  {
    REQUIRE(!presetsMap[k_HSVPresetName].empty());
    args.insertOrAssign(CreateColorMapFilter::k_SelectedPreset_Key, std::make_any<std::string>(k_HSVPresetName));
  }
  SECTION(k_JetPresetName)
  {
    REQUIRE(!presetsMap[k_JetPresetName].empty());
    args.insertOrAssign(CreateColorMapFilter::k_SelectedPreset_Key, std::make_any<std::string>(k_JetPresetName));
  }
  SECTION(k_RainbowBlendedBlackPresetName)
  {
    REQUIRE(!presetsMap[k_RainbowBlendedBlackPresetName].empty());
    args.insertOrAssign(CreateColorMapFilter::k_SelectedPreset_Key, std::make_any<std::string>(k_RainbowBlendedBlackPresetName));
  }
  SECTION(k_RainbowBlendedGreyPresetName)
  {
    REQUIRE(!presetsMap[k_RainbowBlendedGreyPresetName].empty());
    args.insertOrAssign(CreateColorMapFilter::k_SelectedPreset_Key, std::make_any<std::string>(k_RainbowBlendedGreyPresetName));
  }
  SECTION(k_RainbowBlendedWhitePresetName)
  {
    REQUIRE(!presetsMap[k_RainbowBlendedWhitePresetName].empty());
    args.insertOrAssign(CreateColorMapFilter::k_SelectedPreset_Key, std::make_any<std::string>(k_RainbowBlendedWhitePresetName));
  }
  SECTION(k_RainbowDesaturatedPresetName)
  {
    REQUIRE(!presetsMap[k_RainbowDesaturatedPresetName].empty());
    args.insertOrAssign(CreateColorMapFilter::k_SelectedPreset_Key, std::make_any<std::string>(k_RainbowDesaturatedPresetName));
  }
  SECTION(k_RainbowPresetName)
  {
    REQUIRE(!presetsMap[k_RainbowPresetName].empty());
    args.insertOrAssign(CreateColorMapFilter::k_SelectedPreset_Key, std::make_any<std::string>(k_RainbowPresetName));
  }
  SECTION(k_XRayPresetName)
  {
    REQUIRE(!presetsMap[k_XRayPresetName].empty());
    args.insertOrAssign(CreateColorMapFilter::k_SelectedPreset_Key, std::make_any<std::string>(k_XRayPresetName));
  }

  {
    args.insertOrAssign(CreateColorMapFilter::k_SelectedDataArrayPath_Key, std::make_any<DataPath>(DataPath{{constants::k_ConfidenceIndexWithSpaces.str()}}));
    args.insertOrAssign(CreateColorMapFilter::k_RgbArrayPath_Key, std::make_any<std::string>("CI_RGB"));

    IFilter::ExecuteResult executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

    const auto presetName = args.value<std::string>(CreateColorMapFilter::k_SelectedPreset_Key);
    CAPTURE(presetName);
    const auto controls = presetsMap.at(presetName).at("RGBPoints").get<std::vector<float32>>();
    REQUIRE(controls.size() >= 8);
    REQUIRE(controls.size() % 4 == 0);
    const DataPath inputPath({constants::k_ConfidenceIndexWithSpaces.str()});
    const DataPath resultPath({"CI_RGB"});
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(inputPath));
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt8ArrayType>(resultPath));
    const auto& inputStore = dataStructure.getDataRefAs<Float32ArrayType>(inputPath).getDataStoreRef();
    const auto& resultArray = dataStructure.getDataRefAs<UInt8ArrayType>(resultPath);
    const auto& resultStore = resultArray.getDataStoreRef();
    REQUIRE(resultArray.getNumberOfComponents() == 3);
    REQUIRE(RequireTupleCount(resultArray.getNumberOfTuples()) == RequireTupleCount(inputStore.getNumberOfTuples()));

    float32 minimum = 1.0F;
    float32 maximum = -1.0F;
    for(usize tuple = 0; tuple < RequireTupleCount(inputStore.getNumberOfTuples()); ++tuple)
    {
      const float32 sample = inputStore.getValue(tuple);
      minimum = std::min(minimum, sample);
      maximum = std::max(maximum, sample);
      const auto expected = ExpectedColorFromRawPreset(sample, controls);
      for(usize channel = 0; channel < expected.size(); ++channel)
      {
        REQUIRE(static_cast<int>(resultStore.getComponentValue(tuple, channel)) == static_cast<int>(expected[channel]));
      }
    }
    CHECK(minimum == -1.0F);
    CHECK(maximum == 1.0F);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CreateColorMapFilter: Invalid color preset diagnostics", "[SimplnxCore][CreateColorMapFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const auto [presetName, expectedCode, expectedReason] = GENERATE(table<std::string, int32, std::string>({
      {"Nonexistent Test Preset", -36782, "Unknown color preset"},
      {"KAAMS", -36783, "does not define 'RGBPoints'"},
  }));
  CAPTURE(scenario, presetName);
  unit_test::AlgorithmTestScope scope(scenario);

  DataStructure dataStructure;
  const DataPath inputPath({"Values"});
  const auto* inputPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, inputPath.getTargetName(), {1}, {1});
  REQUIRE(inputPtr != nullptr);
  scope.requireExpectedStore(*inputPtr);

  const CreateColorMapFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(CreateColorMapFilter::k_SelectedDataArrayPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(CreateColorMapFilter::k_RgbArrayPath_Key, std::make_any<std::string>("RGB"));
  args.insertOrAssign(CreateColorMapFilter::k_SelectedPreset_Key, std::make_any<std::string>(presetName));

  const auto result = scope.executeFilter(filter, dataStructure, args).result;
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == 1);
  const auto& errorRef = result.errors().front();
  CHECK(errorRef.code == expectedCode);
  CHECK(errorRef.message.find(presetName) != std::string::npos);
  CHECK(errorRef.message.find(expectedReason) != std::string::npos);
}

TEST_CASE("SimplnxCore::ColorTableUtilities: RGB interpolation helpers", "[SimplnxCore][ColorTableUtilities]")
{
  // Two-color black->white map. Flattened control points: {A, R, G, B} per color.
  const std::vector<float32> twoColor = {0.0F, 0.0F, 0.0F, 0.0F, 1.0F, 1.0F, 1.0F, 1.0F};
  const auto binPoints2 = color_table_utilities::NormalizeBinPoints(twoColor);
  REQUIRE(binPoints2.size() == 2);
  REQUIRE(binPoints2[0] == Approx(0.0F));
  REQUIRE(binPoints2[1] == Approx(1.0F));

  // Midpoint of black->white: 0.5 * 255 == 127.5 -> truncates to 127.
  const std::array<uint8, 3> mid = color_table_utilities::ComputeRgbFromControlPoints(0.5F, binPoints2, twoColor, 2);
  REQUIRE(mid[0] == 127);
  REQUIRE(mid[1] == 127);
  REQUIRE(mid[2] == 127);

  // Three-color map with non-[0,1] A-values -> normalized bin points {0, 0.5, 1}.
  const std::vector<float32> threeColor = {0.0F, 0.0F, 0.0F, 0.0F, 5.0F, 1.0F, 0.0F, 0.0F, 10.0F, 0.0F, 0.0F, 1.0F};
  const auto binPoints3 = color_table_utilities::NormalizeBinPoints(threeColor);
  REQUIRE(binPoints3[1] == Approx(0.5F));
  const std::array<uint8, 3> pureRed = color_table_utilities::ComputeRgbFromControlPoints(0.5F, binPoints3, threeColor, 3);
  REQUIRE(pureRed[0] == 255);
  REQUIRE(pureRed[1] == 0);
  REQUIRE(pureRed[2] == 0);

  // min == max guard: normalized value is 0.0 regardless of value.
  REQUIRE(color_table_utilities::NormalizeValue<int32>(5, 5, 5) == Approx(0.0F));
  REQUIRE(color_table_utilities::NormalizeValue<float32>(2.0F, 0.0F, 4.0F) == Approx(0.5F));

  CHECK(color_table_utilities::NormalizeValue(false, false, true) == 0.0);
  CHECK(color_table_utilities::NormalizeValue(true, false, true) == 1.0);
  CHECK(color_table_utilities::NormalizeValue(true, true, true) == 0.0);

  // Negative-min normalization: differences must be handled without signed-integer overflow.
  REQUIRE(color_table_utilities::NormalizeValue<int32>(-8, -8, 7) == Approx(0.0F));
  REQUIRE(color_table_utilities::NormalizeValue<int32>(7, -8, 7) == Approx(1.0F));
  REQUIRE(color_table_utilities::NormalizeValue<int32>(0, -8, 7) == Approx(8.0F / 15.0F));

  // Full int64 range would overflow a signed subtraction; the hardened helper returns a finite value in [0, 1].
  const float32 fullRange = static_cast<float32>(color_table_utilities::NormalizeValue<int64>(0, std::numeric_limits<int64>::min(), std::numeric_limits<int64>::max()));
  REQUIRE(std::isfinite(fullRange));
  REQUIRE(fullRange >= 0.0F);
  REQUIRE(fullRange <= 1.0F);
  REQUIRE(fullRange == Approx(0.5F));

  // Non-finite guard: NaN inputs deterministically map to the first control color (0.0F).
  REQUIRE(color_table_utilities::NormalizeValue<float32>(std::numeric_limits<float32>::quiet_NaN(), 0.0F, 1.0F) == 0.0F);

  // Degenerate bin points: a single control color must not produce NaN from a 0/0 divide.
  const std::vector<float32> singleColor = {0.5F, 1.0F, 0.0F, 0.0F};
  const auto binPoints1 = color_table_utilities::NormalizeBinPoints(singleColor);
  REQUIRE(binPoints1.size() == 1);
  REQUIRE(binPoints1[0] == Approx(0.0F));
}

TEST_CASE("SimplnxCore::ColorTableUtilities: color map parity samples an exact palette knot", "[SimplnxCore][ColorTableUtilities][WriteImageParity]")
{
  const auto controls = color_table_utilities::ExtractControlPoints("Blue Orange (divergent)");
  SIMPLNX_RESULT_REQUIRE_VALID(controls);
  const auto bins = color_table_utilities::NormalizeBinPoints(controls.value());
  // This ratio meets the authored control point exactly before any narrowing of the bins.
  const auto normalized = color_table_utilities::NormalizeValue(uint32{68595676}, uint32{0}, uint32{136839579});
  const std::array<uint8, 3> expectedColor{255, 255, 248};
  CHECK(color_table_utilities::ComputeRgbFromControlPoints(normalized, bins, controls.value(), bins.size()) == expectedColor);
}

TEST_CASE("SimplnxCore::ColorTableUtilities: color map parity uses the last repeated endpoint", "[SimplnxCore][ColorTableUtilities][WriteImageParity]")
{
  // Black to red, with a second blue control at the final position.
  const std::vector<float32> points{0.0F, 0.0F, 0.0F, 0.0F, 1.0F, 1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 1.0F};
  const auto bins = color_table_utilities::NormalizeBinPoints(points);
  const std::array<uint8, 3> expectedLastColor{0, 0, 255};
  CHECK(color_table_utilities::ComputeRgbFromControlPoints(1.0F, bins, points, 3) == expectedLastColor);
}

TEST_CASE("SimplnxCore::CreateColorMapFilter: SIMPL Backwards Compatibility", "[SimplnxCore][CreateColorMapFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "CreateColorMapFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<CreateColorMapFilter>::uuid);
  CHECK(args.value<std::string>(CreateColorMapFilter::k_SelectedPreset_Key) == "TestName");
  CHECK(args.value<DataPath>(CreateColorMapFilter::k_SelectedDataArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<std::string>(CreateColorMapFilter::k_RgbArrayPath_Key) == "TestName");
}
