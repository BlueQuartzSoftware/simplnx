#include "MorphologyFilterTestUtils.hpp"

#include "ReconstructionFilterTestUtils.hpp"

#include "NXImageProcessing/Filters/BinaryOpeningByReconstructionImageFilter.hpp"

#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"
#include "simplnx/Utilities/ImageProcessing/StructuringElement.hpp"

#include <array>
#include <memory>
#include <vector>

using namespace nx::core;
namespace rt = recon_test;

// -----------------------------------------------------------------------------
// (2) Hand-computed behavior on a small 2D binary image (fg=1, bg=0): binary opening by reconstruction removes a
//     foreground object smaller than the structuring element (an isolated 1-voxel dot) but fully restores a
//     foreground object larger than it (a 5x5 square). A plain binary opening would round the square's corners;
//     reconstruction regrows the whole connected component.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryOpeningByReconstructionImageFilter: hand-computed remove-dot vs restore-square", "[NXImageProcessing][BinaryOpeningByReconstructionImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  constexpr usize k_Dx = 11;
  constexpr usize k_Dy = 11;
  constexpr usize k_Dz = 1;
  constexpr int32 k_Bg = 0;
  constexpr int32 k_Fg = 1;

  std::vector<int32> pattern(k_Dx * k_Dy * k_Dz, k_Bg);
  // A 5x5 foreground square (interior) -- larger than a radius-1 Ball, so it survives erosion and is regrown.
  for(usize y = 3; y <= 7; ++y)
  {
    for(usize x = 3; x <= 7; ++x)
    {
      pattern[rt::FlatIndex(x, y, 0, k_Dx, k_Dy)] = k_Fg;
    }
  }
  // An isolated 1-voxel foreground dot -- smaller than the structuring element, so erosion removes it with no seed.
  pattern[rt::FlatIndex(9, 1, 0, k_Dx, k_Dy)] = k_Fg;

  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<int32>(dataStructure, k_Dx, k_Dy, k_Dz, pattern);

  BinaryOpeningByReconstructionImageFilter filter;
  rt::RunReconstructionFilter<BinaryOpeningByReconstructionImageFilter>(
      filter, dataStructure, inputPath,
      rt::BinaryReconParamSetter<BinaryOpeningByReconstructionImageFilter>(static_cast<ChoicesParameter::ValueType>(image_processing::KernelType::Ball), {1, 1, 1}, 1.0, 0.0),
      /*fullyConnected=*/false, /*height=*/0.0);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  const auto& outStore = dataStructure.getDataRefAs<DataArray<int32>>(outputPath).getDataStoreRef();

  REQUIRE(outStore.getValue(rt::FlatIndex(9, 1, 0, k_Dx, k_Dy)) == k_Bg); // isolated dot removed
  REQUIRE(outStore.getValue(rt::FlatIndex(5, 5, 0, k_Dx, k_Dy)) == k_Fg); // square center preserved
  REQUIRE(outStore.getValue(rt::FlatIndex(3, 3, 0, k_Dx, k_Dy)) == k_Fg); // square corner regrown (a plain opening would round it off)
  REQUIRE(outStore.getValue(rt::FlatIndex(9, 9, 0, k_Dx, k_Dy)) == k_Bg); // untouched background
}

// -----------------------------------------------------------------------------
// (2b) Both-algorithm-paths correctness on the hand-computed remove-dot/restore-square binary image (fg=1, bg=0).
//      Binary opening by reconstruction routes its binary erode + reconstruction-by-dilation through
//      ApplyMorphologicalReconstruction's DispatchAlgorithm, so AlgorithmTestScope runs the filter under BOTH the
//      in-core and out-of-core algorithm paths on in-memory stores (selected by SIMPLNX_TEST_ALGORITHM_PATH). The
//      hand-derived expectations (isolated dot removed, square fully restored) are asserted directly -- an
//      independent oracle, not the new filter's own in-core run.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryOpeningByReconstructionImageFilter: hand-computed remove-dot vs restore-square (both algorithm paths)",
          "[NXImageProcessing][BinaryOpeningByReconstructionImageFilter]")
{
  unit_test::LoadPlugins();
  // Test both algorithm paths on in-memory stores; controlled by CMake SIMPLNX_TEST_ALGORITHM_PATH.
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  constexpr usize k_Dx = 11;
  constexpr usize k_Dy = 11;
  constexpr usize k_Dz = 1;
  constexpr int32 k_Bg = 0;
  constexpr int32 k_Fg = 1;
  std::vector<int32> pattern(k_Dx * k_Dy * k_Dz, k_Bg);
  for(usize y = 3; y <= 7; ++y)
  {
    for(usize x = 3; x <= 7; ++x)
    {
      pattern[rt::FlatIndex(x, y, 0, k_Dx, k_Dy)] = k_Fg; // 5x5 foreground square -- larger than the SE, regrown exactly
    }
  }
  pattern[rt::FlatIndex(9, 1, 0, k_Dx, k_Dy)] = k_Fg; // isolated 1-voxel foreground dot -- smaller than the SE, removed

  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<int32>(dataStructure, k_Dx, k_Dy, k_Dz, pattern);
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(inputPath));

  BinaryOpeningByReconstructionImageFilter filter;
  Arguments args;
  args.insertOrAssign(BinaryOpeningByReconstructionImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(inputPath.getParent().getParent()));
  args.insertOrAssign(BinaryOpeningByReconstructionImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(BinaryOpeningByReconstructionImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  const rt::ReconParamSetterType setter =
      rt::BinaryReconParamSetter<BinaryOpeningByReconstructionImageFilter>(static_cast<ChoicesParameter::ValueType>(image_processing::KernelType::Ball), {1, 1, 1}, 1.0, 0.0);
  setter(args, /*fullyConnected=*/false, /*height=*/0.0);

  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  auto& outArray = dataStructure.getDataRefAs<DataArray<int32>>(outputPath);
  scope.requireExpectedStore(outArray);
  const auto& outStore = outArray.getDataStoreRef();
  REQUIRE(outStore.getValue(rt::FlatIndex(9, 1, 0, k_Dx, k_Dy)) == k_Bg); // isolated dot removed
  REQUIRE(outStore.getValue(rt::FlatIndex(5, 5, 0, k_Dx, k_Dy)) == k_Fg); // square center preserved
  REQUIRE(outStore.getValue(rt::FlatIndex(3, 3, 0, k_Dx, k_Dy)) == k_Fg); // square corner regrown
  REQUIRE(outStore.getValue(rt::FlatIndex(9, 9, 0, k_Dx, k_Dy)) == k_Bg); // untouched background
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

// -----------------------------------------------------------------------------
// (2c) Annulus (center-EXCLUDING) kernel exercises the clamp-to-mask binary-reconstruction path that Ball/Box never
//      reach. With a center-excluding SE the binary erode can mark a fully-enclosed BACKGROUND hole as foreground (a
//      "stray marker" whose value exceeds the mask there), technically violating reconstruction-by-dilation's
//      marker<=mask precondition; the engine's clampToMask intersects the stray marker back to the mask on the first
//      pass (utilities ~1941-1945). The legacy SimpleITK Annulus kernel is EMPTY (a wrapper bug), so live parity is
//      not the oracle here; instead the two GUARANTEED consequences of a correct clamp are asserted directly:
//      opening-by-reconstruction is anti-extensive (output foreground subset of input foreground), and the enclosed
//      background hole stays background (the stray marker did NOT leak into the output). A 7x7 solid foreground block
//      is large enough that interior voxels far from the hole survive the Annulus erode as seeds, so the block's
//      connected component is regrown -- proving the reconstruction still runs, not that it produced an empty image.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryOpeningByReconstructionImageFilter: Annulus clamp-to-mask (enclosed hole stays background)", "[NXImageProcessing][BinaryOpeningByReconstructionImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  constexpr usize k_Dx = 11;
  constexpr usize k_Dy = 11;
  constexpr usize k_Dz = 1;
  constexpr int32 k_Bg = 0;
  constexpr int32 k_Fg = 1;
  std::vector<int32> pattern(k_Dx * k_Dy * k_Dz, k_Bg);
  for(usize y = 2; y <= 8; ++y) // 7x7 solid foreground block (strictly binary: only bg/fg)
  {
    for(usize x = 2; x <= 8; ++x)
    {
      pattern[rt::FlatIndex(x, y, 0, k_Dx, k_Dy)] = k_Fg;
    }
  }
  pattern[rt::FlatIndex(5, 5, 0, k_Dx, k_Dy)] = k_Bg; // single fully-enclosed background hole -> Annulus erode marks it fg (stray marker)

  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<int32>(dataStructure, k_Dx, k_Dy, k_Dz, pattern);

  BinaryOpeningByReconstructionImageFilter filter;
  rt::RunReconstructionFilter<BinaryOpeningByReconstructionImageFilter>(
      filter, dataStructure, inputPath,
      rt::BinaryReconParamSetter<BinaryOpeningByReconstructionImageFilter>(static_cast<ChoicesParameter::ValueType>(image_processing::KernelType::Annulus), {1, 1, 1}, 1.0, 0.0),
      /*fullyConnected=*/false, /*height=*/0.0);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  const auto& outStore = dataStructure.getDataRefAs<DataArray<int32>>(outputPath).getDataStoreRef();

  // The stray-marker hole (clamped back to the mask) must stay background -- the exact behavior the clamp-to-mask
  // branch guarantees.
  REQUIRE(outStore.getValue(rt::FlatIndex(5, 5, 0, k_Dx, k_Dy)) == k_Bg);
  // The surrounding block's connected component is restored (interior seeds survived the Annulus erode), so the
  // reconstruction genuinely ran rather than collapsing to all-background.
  REQUIRE(outStore.getValue(rt::FlatIndex(2, 2, 0, k_Dx, k_Dy)) == k_Fg);
  REQUIRE(outStore.getValue(rt::FlatIndex(3, 3, 0, k_Dx, k_Dy)) == k_Fg);

  // Output is strictly binary AND anti-extensive (every output-foreground voxel was input-foreground). A clamp
  // failure would leak a stray marker into background, violating one of these.
  for(usize i = 0; i < outStore.getSize(); ++i)
  {
    const int32 outValue = outStore.getValue(i);
    INFO("clamp-to-mask index=" << i << " out=" << outValue << " in=" << pattern[i]);
    REQUIRE((outValue == k_Bg || outValue == k_Fg));
    if(outValue == k_Fg)
    {
      REQUIRE(pattern[i] == k_Fg);
    }
  }
}

// -----------------------------------------------------------------------------
// (2d) Preflight type guard: a float32 input is rejected. NOTE: the -8000 k_UnsupportedDataType branch inside
//      PreflightImageFilter<IntegerOnly> is a DEFENSIVE backstop that filter.preflight() never reaches -- the input
//      ArraySelectionParameter admits only integer scalar types (GetIntegerScalarTypes), so the parameter-validation
//      layer rejects a float32 array first (k_Validate_AllowedType_Error). Either way a non-integer input cannot be
//      processed; this test pins that observable contract at the filter level (mirrors RelabelComponent's float-input
//      reject, which uses the same IntegerOnly policy).
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryOpeningByReconstructionImageFilter: preflight rejects float32 input", "[NXImageProcessing][BinaryOpeningByReconstructionImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<float32>(dataStructure, 8, 8, 8, std::vector<float32>(8 * 8 * 8, 1.0f));

  BinaryOpeningByReconstructionImageFilter filter;
  Arguments args;
  args.insertOrAssign(BinaryOpeningByReconstructionImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(BinaryOpeningByReconstructionImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(BinaryOpeningByReconstructionImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  args.insertOrAssign(BinaryOpeningByReconstructionImageFilter::k_ForegroundValue_Key, std::make_any<float64>(1.0));
  args.insertOrAssign(BinaryOpeningByReconstructionImageFilter::k_BackgroundValue_Key, std::make_any<float64>(0.0));
  const auto result = filter.preflight(dataStructure, args);
  REQUIRE(result.output_actions.invalid()); // float32 is not an IntegerOnly type
}

TEST_CASE("NXImageProcessing::BinaryOpeningByReconstructionImageFilter: FromSIMPLJson", "[NXImageProcessing][BinaryOpeningByReconstructionImageFilter]")
{
  const nlohmann::json json = {{"KernelType", 2},
                               {"KernelRadius", {{"x", 2}, {"y", 3}, {"z", 4}}},
                               {"ForegroundValue", 5.0},
                               {"BackgroundValue", 2.0},
                               {"FullyConnected", true},
                               {"SelectedCellArrayPath", {{"Data Container Name", "Image Geometry"}, {"Attribute Matrix Name", "CellData"}, {"Data Array Name", "Input"}}},
                               {"NewCellArrayName", "BinOpen"}};

  Result<Arguments> result = BinaryOpeningByReconstructionImageFilter::FromSIMPLJson(json);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  const Arguments& args = result.value();
  REQUIRE(args.value<uint64>(BinaryOpeningByReconstructionImageFilter::k_KernelType_Key) == 2);
  REQUIRE(args.value<std::vector<uint32>>(BinaryOpeningByReconstructionImageFilter::k_KernelRadius_Key) == std::vector<uint32>{2, 3, 4});
  REQUIRE(args.value<float64>(BinaryOpeningByReconstructionImageFilter::k_ForegroundValue_Key) == 5.0);
  REQUIRE(args.value<float64>(BinaryOpeningByReconstructionImageFilter::k_BackgroundValue_Key) == 2.0);
  REQUIRE(args.value<bool>(BinaryOpeningByReconstructionImageFilter::k_FullyConnected_Key) == true);
  REQUIRE(args.value<DataPath>(BinaryOpeningByReconstructionImageFilter::k_InputImageGeomPath_Key) == DataPath({"Image Geometry"}));
  REQUIRE(args.value<DataPath>(BinaryOpeningByReconstructionImageFilter::k_InputImageDataPath_Key) == DataPath({"Image Geometry", "CellData", "Input"}));
  REQUIRE(args.value<std::string>(BinaryOpeningByReconstructionImageFilter::k_OutputImageArrayName_Key) == "BinOpen");
}

// -----------------------------------------------------------------------------
// Preflight fg/bg range guard: BinaryOpening is the only Tier-H filter with a
// ValidateBinaryFgBgInRange guard. For an integer input it must reject a non-finite
// or out-of-range Foreground/Background Value and warn (not error) on a fractional
// value that will be truncated. Error/warning codes kept in sync with
// BinaryOpeningByReconstructionImageFilter.cpp.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryOpeningByReconstructionImageFilter: preflight fg/bg range guard", "[NXImageProcessing][BinaryOpeningByReconstructionImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  constexpr int32 k_NonFiniteBinaryValue = -8570;
  constexpr int32 k_BinaryValueOutOfRange = -8571;
  constexpr int32 k_BinaryValueTruncated = -8572;
  constexpr int32 k_ForegroundEqualsBackground = -8579;

  // uint8 input so the IntegerOnly + scalar preflight passes; the guard then validates fg/bg against [0, 255].
  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<uint8>(dataStructure, 8, 8, 8, rt::MakePlateauPattern<uint8>(8, 8, 8));

  auto makeArgs = [&](float64 fg, float64 bg) {
    Arguments args;
    args.insertOrAssign(BinaryOpeningByReconstructionImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
    args.insertOrAssign(BinaryOpeningByReconstructionImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(BinaryOpeningByReconstructionImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(BinaryOpeningByReconstructionImageFilter::k_ForegroundValue_Key, std::make_any<float64>(fg));
    args.insertOrAssign(BinaryOpeningByReconstructionImageFilter::k_BackgroundValue_Key, std::make_any<float64>(bg));
    return args;
  };

  BinaryOpeningByReconstructionImageFilter filter;

  SECTION("valid fg/bg preflights cleanly")
  {
    auto result = filter.preflight(dataStructure, makeArgs(1.0, 0.0));
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }

  SECTION("non-finite fg is rejected")
  {
    auto result = filter.preflight(dataStructure, makeArgs(std::numeric_limits<float64>::infinity(), 0.0));
    REQUIRE(result.output_actions.invalid());
    REQUIRE(result.output_actions.errors().front().code == k_NonFiniteBinaryValue);
  }

  SECTION("out-of-range fg (negative, invalid for uint8) is rejected")
  {
    auto result = filter.preflight(dataStructure, makeArgs(-1.0, 0.0));
    REQUIRE(result.output_actions.invalid());
    REQUIRE(result.output_actions.errors().front().code == k_BinaryValueOutOfRange);
  }

  SECTION("out-of-range bg (above uint8 max) is rejected")
  {
    auto result = filter.preflight(dataStructure, makeArgs(1.0, 300.0));
    REQUIRE(result.output_actions.invalid());
    REQUIRE(result.output_actions.errors().front().code == k_BinaryValueOutOfRange);
  }

  SECTION("fractional fg emits a truncation warning but preflights valid")
  {
    auto result = filter.preflight(dataStructure, makeArgs(0.5, 0.0));
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
    REQUIRE(!result.output_actions.warnings().empty());
    REQUIRE(result.output_actions.warnings().front().code == k_BinaryValueTruncated);
  }

  SECTION("fg == bg is rejected")
  {
    auto result = filter.preflight(dataStructure, makeArgs(1.0, 1.0));
    REQUIRE(result.output_actions.invalid());
    REQUIRE(result.output_actions.errors().front().code == k_ForegroundEqualsBackground);
  }
}

// -----------------------------------------------------------------------------
// ITK-sourced real-image golden -- ITKBinaryOpeningByReconstructionImageTest.cpp(BinaryOpeningByReconstruction) runs
// on 2th_cthead1.png with ForegroundValue 200, Ball r{5,1,1}, committed md5 2dff38c9c5d2f516e7435f3e2291d6c1.
//
// CONTRACT DIVERGENCE (documented, NOT a port bug -- the ITK golden is intentionally NOT reproduced here):
// 2th_cthead1.png is a THREE-level thresholding (values {0, 100, 200}); it is not strictly binary. ITK's binary
// morphology binarizes-at-ForegroundValue (every voxel != 200 is silently treated as background, so the 100-valued
// class is folded into background). OUR BinaryOpeningByReconstructionImageFilter enforces a stricter, safer contract:
// it REQUIRES the input to contain only the {foreground, background} pair and errors (-8002) on any third value,
// rather than silently reinterpreting it. So the ITK md5 cannot be reproduced on this input. We instead assert the
// contract explicitly: preflight passes (the third value is only detectable by a data scan at execute) and execute
// rejects the input with the binary-input error. Re-enable an ITK-golden reproduction only if this filter's
// binarize-at-foreground contract is ever changed to match ITK's silent fold-to-background behavior.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryOpeningByReconstructionImageFilter: ITK real-image golden (BinaryOpeningByReconstruction) -- documented contract divergence",
          "[NXImageProcessing][ItkGolden][BinaryOpeningByReconstructionImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  const DataPath geom({"Image Geometry"});
  const DataPath input = geom.createChildPath("CellData").createChildPath("Input");

  DataStructure dataStructure;
  const Result<> readInput = ip_golden::ReadInputImage(dataStructure, ip_golden::InputPath("2th_cthead1.png"), geom, "CellData", "Input");
  SIMPLNX_RESULT_REQUIRE_VALID(readInput);

  Arguments args;
  args.insertOrAssign(BinaryOpeningByReconstructionImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(geom));
  args.insertOrAssign(BinaryOpeningByReconstructionImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(input));
  args.insertOrAssign(BinaryOpeningByReconstructionImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  args.insertOrAssign(BinaryOpeningByReconstructionImageFilter::k_KernelType_Key,
                      std::make_any<ChoicesParameter::ValueType>(static_cast<ChoicesParameter::ValueType>(image_processing::KernelType::Ball)));
  args.insertOrAssign(BinaryOpeningByReconstructionImageFilter::k_KernelRadius_Key, std::make_any<std::vector<uint32>>(std::vector<uint32>{5, 1, 1}));
  args.insertOrAssign(BinaryOpeningByReconstructionImageFilter::k_ForegroundValue_Key, std::make_any<float64>(200.0));

  BinaryOpeningByReconstructionImageFilter filter;
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto executeResult = filter.execute(dataStructure, args);
  REQUIRE(executeResult.result.invalid());                      // non-strictly-binary input (value 100) is rejected
  REQUIRE(executeResult.result.errors().front().code == -8002); // the documented binary-input contract error
}

TEST_CASE("NXImageProcessing::BinaryOpeningByReconstructionImageFilter: Kernel Radius representability", "[NXImageProcessing][BinaryOpeningByReconstructionImageFilter]")
{
  morph_test::RequireKernelRadiusPreflight<BinaryOpeningByReconstructionImageFilter>();
}

TEST_CASE("NXImageProcessing::BinaryOpeningByReconstructionImageFilter: Ordinary Kernel Radius control", "[NXImageProcessing][BinaryOpeningByReconstructionImageFilter]")
{
  morph_test::RequireOrdinaryKernelRadius<BinaryOpeningByReconstructionImageFilter>({0, 0, 0});
}
