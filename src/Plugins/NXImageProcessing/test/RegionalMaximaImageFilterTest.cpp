#include "ReconstructionFilterTestUtils.hpp"

#include "NXImageProcessing/Filters/RegionalMaximaImageFilter.hpp"

#include "UnaryFilterTestUtils.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"

#include <array>
#include <limits>
#include <memory>
#include <vector>

using namespace nx::core;
namespace rt = recon_test;

namespace
{
constexpr int32 k_ValueOutOfRange = -8574; // kept in sync with RegionalMaximaImageFilter.cpp

// Build a param-setter that fixes fg/bg + FlatIsMaxima and takes FullyConnected from the grid config.
rt::ReconParamSetterType MaximaSetter(float64 fg, float64 bg, bool flatIsMaxima)
{
  return [fg, bg, flatIsMaxima](Arguments& args, bool fullyConnected, float64 /*height*/) {
    args.insertOrAssign(RegionalMaximaImageFilter::k_ForegroundValue_Key, std::make_any<float64>(fg));
    args.insertOrAssign(RegionalMaximaImageFilter::k_BackgroundValue_Key, std::make_any<float64>(bg));
    args.insertOrAssign(RegionalMaximaImageFilter::k_FullyConnected_Key, std::make_any<bool>(fullyConnected));
    args.insertOrAssign(RegionalMaximaImageFilter::k_FlatIsMaxima_Key, std::make_any<bool>(flatIsMaxima));
  };
}
} // namespace

// -----------------------------------------------------------------------------
// (2) Flat-image special case: a completely flat image has no regional structure, so RegionalMaxima is all
//     foreground when FlatIsMaxima is On and all background when Off. The test checks both FlatIsMaxima values
//     directly.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::RegionalMaximaImageFilter: flat-image special case", "[NXImageProcessing][RegionalMaximaImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);
  const bool flatIsMaxima = GENERATE(false, true);
  CAPTURE(flatIsMaxima);

  constexpr usize k_Dx = 8;
  constexpr usize k_Dy = 8;
  constexpr usize k_Dz = 4;
  const std::vector<uint8> flatImg(k_Dx * k_Dy * k_Dz, uint8{100});

  DataStructure newDs;
  const DataPath newInput = rt::BuildImageFromPattern<uint8>(newDs, k_Dx, k_Dy, k_Dz, flatImg);
  RegionalMaximaImageFilter newFilter;
  rt::RunReconstructionFilter<RegionalMaximaImageFilter>(newFilter, newDs, newInput, MaximaSetter(1.0, 0.0, flatIsMaxima), /*fullyConnected=*/false, /*height=*/0.0);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  const auto& outStore = newDs.getDataRefAs<DataArray<uint32>>(outputPath).getDataStoreRef();
  const uint32 expected = flatIsMaxima ? uint32{1} : uint32{0};
  for(usize i = 0; i < outStore.getSize(); ++i)
  {
    REQUIRE(outStore.getValue(i) == expected);
  }
}

// -----------------------------------------------------------------------------
// (3) Hand-computed: on a small image with a central peak plateau, the peak becomes foreground and the surrounding
//     field becomes background.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::RegionalMaximaImageFilter: hand-computed peak marked", "[NXImageProcessing][RegionalMaximaImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  constexpr usize k_Dx = 5;
  constexpr usize k_Dy = 5;
  constexpr usize k_Dz = 1;
  std::vector<int32> pattern(k_Dx * k_Dy * k_Dz, 10);
  pattern[rt::FlatIndex(2, 2, 0, k_Dx, k_Dy)] = 50;
  pattern[rt::FlatIndex(3, 2, 0, k_Dx, k_Dy)] = 50;
  pattern[rt::FlatIndex(2, 3, 0, k_Dx, k_Dy)] = 50;
  pattern[rt::FlatIndex(3, 3, 0, k_Dx, k_Dy)] = 50;

  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<int32>(dataStructure, k_Dx, k_Dy, k_Dz, pattern);
  RegionalMaximaImageFilter filter;
  rt::RunReconstructionFilter<RegionalMaximaImageFilter>(filter, dataStructure, inputPath, MaximaSetter(1.0, 0.0, true), /*fullyConnected=*/false, /*height=*/0.0);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  const auto& outStore = dataStructure.getDataRefAs<DataArray<uint32>>(outputPath).getDataStoreRef();
  REQUIRE(outStore.getValue(rt::FlatIndex(2, 2, 0, k_Dx, k_Dy)) == 1); // peak -> foreground
  REQUIRE(outStore.getValue(rt::FlatIndex(3, 3, 0, k_Dx, k_Dy)) == 1); // peak -> foreground
  REQUIRE(outStore.getValue(rt::FlatIndex(0, 0, 0, k_Dx, k_Dy)) == 0); // field -> background
}

// -----------------------------------------------------------------------------
// (3b) Both-algorithm-paths coverage: the SAME hand-computed central-peak oracle as test (3), run under BOTH the
//      in-core and out-of-core ALGORITHM paths on in-memory stores (selected by SIMPLNX_TEST_ALGORITHM_PATH) via
//      UnitTest::AlgorithmTestScope. The regional-extrema engine routes through DispatchAlgorithm (a non-flat input
//      skips the flat short-circuit and reaches the valued-extrema flood/sweep), so the scope proves both
//      implementations mark the peak. The hand-computed expected labels are the non-circular oracle.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::RegionalMaximaImageFilter: hand-computed peak marked (both algorithm paths)", "[NXImageProcessing][RegionalMaximaImageFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);

  constexpr usize k_Dx = 5;
  constexpr usize k_Dy = 5;
  constexpr usize k_Dz = 1;
  std::vector<int32> pattern(k_Dx * k_Dy * k_Dz, 10);
  pattern[rt::FlatIndex(2, 2, 0, k_Dx, k_Dy)] = 50;
  pattern[rt::FlatIndex(3, 2, 0, k_Dx, k_Dy)] = 50;
  pattern[rt::FlatIndex(2, 3, 0, k_Dx, k_Dy)] = 50;
  pattern[rt::FlatIndex(3, 3, 0, k_Dx, k_Dy)] = 50;

  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<int32>(dataStructure, k_Dx, k_Dy, k_Dz, pattern);
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(inputPath));

  RegionalMaximaImageFilter filter;
  Arguments args;
  args.insertOrAssign(RegionalMaximaImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(RegionalMaximaImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(RegionalMaximaImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  MaximaSetter(1.0, 0.0, /*flatIsMaxima=*/true)(args, /*fullyConnected=*/false, /*height=*/0.0);

  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  auto& outArray = dataStructure.getDataRefAs<DataArray<uint32>>(outputPath);
  scope.requireExpectedStore(outArray);
  const auto& outStore = outArray.getDataStoreRef();
  REQUIRE(outStore.getValue(rt::FlatIndex(2, 2, 0, k_Dx, k_Dy)) == 1); // peak -> foreground
  REQUIRE(outStore.getValue(rt::FlatIndex(3, 3, 0, k_Dx, k_Dy)) == 1); // peak -> foreground
  REQUIRE(outStore.getValue(rt::FlatIndex(0, 0, 0, k_Dx, k_Dy)) == 0); // field -> background
}

// -----------------------------------------------------------------------------
// (4) Parameter finiteness and conversion of foreground/background values to the uint32 output type.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::RegionalMaximaImageFilter: preflight fg/bg range guard", "[NXImageProcessing][RegionalMaximaImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<uint8>(dataStructure, 8, 8, 8, rt::MakePlateauPattern<uint8>(8, 8, 8));

  auto makeArgs = [&](float64 fg) {
    Arguments args;
    args.insertOrAssign(RegionalMaximaImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
    args.insertOrAssign(RegionalMaximaImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(RegionalMaximaImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(RegionalMaximaImageFilter::k_ForegroundValue_Key, std::make_any<float64>(fg));
    args.insertOrAssign(RegionalMaximaImageFilter::k_BackgroundValue_Key, std::make_any<float64>(0.0));
    args.insertOrAssign(RegionalMaximaImageFilter::k_FullyConnected_Key, std::make_any<bool>(false));
    args.insertOrAssign(RegionalMaximaImageFilter::k_FlatIsMaxima_Key, std::make_any<bool>(true));
    return args;
  };

  RegionalMaximaImageFilter filter;

  SECTION("Nonfinite foreground is rejected during parameter validation")
  {
    const auto result = filter.preflight(dataStructure, makeArgs(std::numeric_limits<float64>::infinity()));
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().front().code == -86200);
  }

  SECTION("Fractional background warns about truncation")
  {
    auto args = makeArgs(1.0);
    args.insertOrAssign(RegionalMaximaImageFilter::k_BackgroundValue_Key, std::make_any<float64>(2.5));
    const auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
    REQUIRE(result.output_actions.warnings().size() == 1);
    REQUIRE(result.output_actions.warnings().front().code == -8575);
  }

  SECTION("valid fg preflights cleanly")
  {
    auto result = filter.preflight(dataStructure, makeArgs(1.0));
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }

  SECTION("out-of-range fg (negative, invalid for the uint32 output) is rejected")
  {
    auto result = filter.preflight(dataStructure, makeArgs(-1.0));
    REQUIRE(result.output_actions.invalid());
    REQUIRE(result.output_actions.errors().front().code == k_ValueOutOfRange);
  }
}

TEST_CASE("NXImageProcessing::RegionalMaximaImageFilter: FromSIMPLJson", "[NXImageProcessing][RegionalMaximaImageFilter]")
{
  const nlohmann::json json = {{"ForegroundValue", 5.0},
                               {"BackgroundValue", 2.0},
                               {"FullyConnected", true},
                               {"FlatIsMaxima", false},
                               {"SelectedCellArrayPath", {{"Data Container Name", "Image Geometry"}, {"Attribute Matrix Name", "CellData"}, {"Data Array Name", "Input"}}},
                               {"NewCellArrayName", "RMax"}};

  Result<Arguments> result = RegionalMaximaImageFilter::FromSIMPLJson(json);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  const Arguments& args = result.value();
  REQUIRE(args.value<float64>(RegionalMaximaImageFilter::k_ForegroundValue_Key) == 5.0);
  REQUIRE(args.value<float64>(RegionalMaximaImageFilter::k_BackgroundValue_Key) == 2.0);
  REQUIRE(args.value<bool>(RegionalMaximaImageFilter::k_FullyConnected_Key) == true);
  REQUIRE(args.value<bool>(RegionalMaximaImageFilter::k_FlatIsMaxima_Key) == false);
  REQUIRE(args.value<DataPath>(RegionalMaximaImageFilter::k_InputImageGeomPath_Key) == DataPath({"Image Geometry"}));
  REQUIRE(args.value<DataPath>(RegionalMaximaImageFilter::k_InputImageDataPath_Key) == DataPath({"Image Geometry", "CellData", "Input"}));
  REQUIRE(args.value<std::string>(RegionalMaximaImageFilter::k_OutputImageArrayName_Key) == "RMax");
}

// -----------------------------------------------------------------------------
// ITK-sourced real-image md5 golden -- duplicates ITKRegionalMaximaImageTest.cpp(defaults): cthead1.png (uint8),
// ITK-default params (fg=1, bg=0, fullyConnected off, flatIsMaxima on -- our defaults match the legacy wrapper's).
// The output is a fixed uint32 label image, so the committed hash is over uint32. (B) live-ITK bit-exact + (A)
// md5-validity-first.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::RegionalMaximaImageFilter: ITK real-image golden (defaults)", "[NXImageProcessing][ItkGolden][RegionalMaximaImageFilter]")
{
  rt::RunReconstructionMd5ItkGolden<RegionalMaximaImageFilter>("cthead1.png", "6839f3d9dc5b95e9513d723a3b7430f2");
}

TEST_CASE("NXImageProcessing::RegionalMaximaImageFilter: preflight rejects a non-scalar input", "[NXImageProcessing][RegionalMaximaImageFilter]")
{
  ip_test::RequirePreflightRejectsNonScalarInput<RegionalMaximaImageFilter, float32>();
}
