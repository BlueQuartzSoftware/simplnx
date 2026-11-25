#include "MorphologyFilterTestUtils.hpp"

#include "ReconstructionFilterTestUtils.hpp"

#include "NXImageProcessing/Filters/OpeningByReconstructionImageFilter.hpp"

#include "UnaryFilterTestUtils.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"
#include "simplnx/Utilities/ImageProcessing/StructuringElement.hpp"

#include <array>
#include <memory>
#include <vector>

using namespace nx::core;
namespace rt = recon_test;

namespace
{
rt::ReconParamSetterType BallSetter(bool preserveIntensities)
{
  return rt::SEReconParamSetter<OpeningByReconstructionImageFilter>(static_cast<ChoicesParameter::ValueType>(image_processing::KernelType::Ball), {1, 1, 1}, preserveIntensities);
}
} // namespace

// -----------------------------------------------------------------------------
// (2) Hand-computed behavior on a small 2D image: opening by reconstruction removes a bright structure smaller
//     than the structuring element (an isolated 1-voxel dot) but restores a bright structure larger than it (a
//     5x5 square) to its original value. A plain opening would round the square's corners; reconstruction
//     regrows it exactly.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::OpeningByReconstructionImageFilter: hand-computed remove-dot vs restore-square", "[NXImageProcessing][OpeningByReconstructionImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  constexpr usize k_Dx = 11;
  constexpr usize k_Dy = 11;
  constexpr usize k_Dz = 1;
  constexpr int32 k_Background = 0;
  constexpr int32 k_Bright = 100;

  std::vector<int32> pattern(k_Dx * k_Dy * k_Dz, k_Background);
  // A 5x5 bright square (interior) -- larger than a radius-1 Ball, so its interior survives erosion and is regrown.
  for(usize y = 3; y <= 7; ++y)
  {
    for(usize x = 3; x <= 7; ++x)
    {
      pattern[rt::FlatIndex(x, y, 0, k_Dx, k_Dy)] = k_Bright;
    }
  }
  // An isolated 1-voxel bright dot -- smaller than the structuring element, so erosion removes it with no seed to
  // reconstruct from.
  pattern[rt::FlatIndex(9, 1, 0, k_Dx, k_Dy)] = k_Bright;

  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<int32>(dataStructure, k_Dx, k_Dy, k_Dz, pattern);

  OpeningByReconstructionImageFilter filter;
  rt::RunReconstructionFilter<OpeningByReconstructionImageFilter>(filter, dataStructure, inputPath, BallSetter(/*preserveIntensities=*/false), /*fullyConnected=*/false, /*height=*/0.0);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  const auto& outStore = dataStructure.getDataRefAs<DataArray<int32>>(outputPath).getDataStoreRef();

  REQUIRE(outStore.getValue(rt::FlatIndex(9, 1, 0, k_Dx, k_Dy)) == k_Background); // isolated dot removed
  REQUIRE(outStore.getValue(rt::FlatIndex(5, 5, 0, k_Dx, k_Dy)) == k_Bright);     // square center preserved
  REQUIRE(outStore.getValue(rt::FlatIndex(3, 3, 0, k_Dx, k_Dy)) == k_Bright);     // square corner regrown (a plain opening would round it off)
  REQUIRE(outStore.getValue(rt::FlatIndex(9, 9, 0, k_Dx, k_Dy)) == k_Background); // untouched background
}

// -----------------------------------------------------------------------------
// (2b) Both-algorithm-paths correctness on the hand-computed remove-dot/restore-square image. Opening by
//      reconstruction routes its erode + geodesic reconstruction through ApplyMorphology's and
//      ApplyMorphologicalReconstruction's DispatchAlgorithm, so AlgorithmTestScope runs the filter under BOTH the
//      in-core and out-of-core algorithm paths on in-memory stores (selected by SIMPLNX_TEST_ALGORITHM_PATH). The
//      hand-derived expectations (isolated dot removed, square restored exactly) are asserted directly -- an
//      independent oracle, not the new filter's own in-core run.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::OpeningByReconstructionImageFilter: hand-computed remove-dot vs restore-square (both algorithm paths)", "[NXImageProcessing][OpeningByReconstructionImageFilter]")
{
  unit_test::LoadPlugins();
  // Test both algorithm paths on in-memory stores; controlled by CMake SIMPLNX_TEST_ALGORITHM_PATH.
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  constexpr usize k_Dx = 11;
  constexpr usize k_Dy = 11;
  constexpr usize k_Dz = 1;
  constexpr int32 k_Background = 0;
  constexpr int32 k_Bright = 100;
  std::vector<int32> pattern(k_Dx * k_Dy * k_Dz, k_Background);
  for(usize y = 3; y <= 7; ++y)
  {
    for(usize x = 3; x <= 7; ++x)
    {
      pattern[rt::FlatIndex(x, y, 0, k_Dx, k_Dy)] = k_Bright; // 5x5 bright square -- larger than the SE, regrown exactly
    }
  }
  pattern[rt::FlatIndex(9, 1, 0, k_Dx, k_Dy)] = k_Bright; // isolated 1-voxel dot -- smaller than the SE, removed

  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<int32>(dataStructure, k_Dx, k_Dy, k_Dz, pattern);
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(inputPath));

  OpeningByReconstructionImageFilter filter;
  Arguments args;
  args.insertOrAssign(OpeningByReconstructionImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(inputPath.getParent().getParent()));
  args.insertOrAssign(OpeningByReconstructionImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(OpeningByReconstructionImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  BallSetter(/*preserveIntensities=*/false)(args, /*fullyConnected=*/false, /*height=*/0.0);

  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  auto& outArray = dataStructure.getDataRefAs<DataArray<int32>>(outputPath);
  scope.requireExpectedStore(outArray);
  const auto& outStore = outArray.getDataStoreRef();
  REQUIRE(outStore.getValue(rt::FlatIndex(9, 1, 0, k_Dx, k_Dy)) == k_Background); // isolated dot removed
  REQUIRE(outStore.getValue(rt::FlatIndex(5, 5, 0, k_Dx, k_Dy)) == k_Bright);     // square center preserved
  REQUIRE(outStore.getValue(rt::FlatIndex(3, 3, 0, k_Dx, k_Dy)) == k_Bright);     // square corner regrown
  REQUIRE(outStore.getValue(rt::FlatIndex(9, 9, 0, k_Dx, k_Dy)) == k_Background); // untouched background
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::OpeningByReconstructionImageFilter: FromSIMPLJson", "[NXImageProcessing][OpeningByReconstructionImageFilter]")
{
  const nlohmann::json json = {{"KernelType", 2},
                               {"KernelRadius", {{"x", 2}, {"y", 3}, {"z", 4}}},
                               {"FullyConnected", true},
                               {"PreserveIntensities", true},
                               {"SelectedCellArrayPath", {{"Data Container Name", "Image Geometry"}, {"Attribute Matrix Name", "CellData"}, {"Data Array Name", "Input"}}},
                               {"NewCellArrayName", "Opened"}};

  Result<Arguments> result = OpeningByReconstructionImageFilter::FromSIMPLJson(json);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  const Arguments& args = result.value();
  REQUIRE(args.value<uint64>(OpeningByReconstructionImageFilter::k_KernelType_Key) == 2);
  REQUIRE(args.value<std::vector<uint32>>(OpeningByReconstructionImageFilter::k_KernelRadius_Key) == std::vector<uint32>{2, 3, 4});
  REQUIRE(args.value<bool>(OpeningByReconstructionImageFilter::k_FullyConnected_Key) == true);
  REQUIRE(args.value<bool>(OpeningByReconstructionImageFilter::k_PreserveIntensities_Key) == true);
  REQUIRE(args.value<DataPath>(OpeningByReconstructionImageFilter::k_InputImageGeomPath_Key) == DataPath({"Image Geometry"}));
  REQUIRE(args.value<DataPath>(OpeningByReconstructionImageFilter::k_InputImageDataPath_Key) == DataPath({"Image Geometry", "CellData", "Input"}));
  REQUIRE(args.value<std::string>(OpeningByReconstructionImageFilter::k_OutputImageArrayName_Key) == "Opened");
}

// -----------------------------------------------------------------------------
// ITK-sourced real-image md5 golden -- duplicates ITKOpeningByReconstructionImageTest.cpp(OpeningByReconstruction):
// STAPLE1.png (uint8), Ball radius {1,1,1} (FullyConnected + PreserveIntensities at ITK defaults). (B) live-ITK
// bit-exact + (A) md5-validity-first. The committed hash 095f00a6... is the identity-output hash (this
// opening-by-reconstruction leaves STAPLE1 unchanged), so it reproduces exactly if the reader is byte-correct.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::OpeningByReconstructionImageFilter: ITK real-image golden (OpeningByReconstruction)", "[NXImageProcessing][ItkGolden][OpeningByReconstructionImageFilter]")
{
  rt::RunReconstructionMd5ItkGolden<OpeningByReconstructionImageFilter>("STAPLE1.png", "095f00a68a84df4396914fa758f34dcc", [](Arguments& args) {
    args.insertOrAssign(OpeningByReconstructionImageFilter::k_KernelType_Key, std::make_any<ChoicesParameter::ValueType>(static_cast<ChoicesParameter::ValueType>(image_processing::KernelType::Ball)));
    args.insertOrAssign(OpeningByReconstructionImageFilter::k_KernelRadius_Key, std::make_any<std::vector<uint32>>(std::vector<uint32>{1, 1, 1}));
  });
}

TEST_CASE("NXImageProcessing::OpeningByReconstructionImageFilter: Kernel Radius representability", "[NXImageProcessing][OpeningByReconstructionImageFilter]")
{
  morph_test::RequireKernelRadiusPreflight<OpeningByReconstructionImageFilter>();
}

TEST_CASE("NXImageProcessing::OpeningByReconstructionImageFilter: Ordinary Kernel Radius control", "[NXImageProcessing][OpeningByReconstructionImageFilter]")
{
  morph_test::RequireOrdinaryKernelRadius<OpeningByReconstructionImageFilter>({0, 0, 0});
}

// -----------------------------------------------------------------------------
// 2D image (Z = 1) with an Annulus that has only Z offsets: the kernel is empty in the plane, so the filter copies
// the input with Preserve Intensities on or off.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::OpeningByReconstructionImageFilter: 2D out-of-plane Annulus passthrough", "[NXImageProcessing][OpeningByReconstructionImageFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  const uint32 radiusZ = GENERATE(1, 2);
  const bool preserveIntensities = GENERATE(false, true);
  const bool fullyConnected = GENERATE(false, true);
  CAPTURE(radiusZ, preserveIntensities, fullyConnected);
  rt::RequireZOnlyAnnulus2DPassthrough<OpeningByReconstructionImageFilter>(scope, radiusZ, preserveIntensities, fullyConnected);
}

TEST_CASE("NXImageProcessing::OpeningByReconstructionImageFilter: preflight rejects a non-scalar input", "[NXImageProcessing][OpeningByReconstructionImageFilter]")
{
  ip_test::RequirePreflightRejectsNonScalarInput<OpeningByReconstructionImageFilter, float32>();
}
