#include "ItkGoldenTestUtils.hpp"
#include "ReconstructionFilterTestUtils.hpp"

#include "NXImageProcessing/Filters/LaplacianRecursiveGaussianImageFilter.hpp"

#include "UnaryFilterTestUtils.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"
#include "simplnx/Utilities/ImageProcessing/RecursiveGaussianEngine.hpp"

#include <catch2/catch.hpp>

#include <cmath>
#include <limits>
#include <string>
#include <type_traits>
#include <vector>

using namespace nx::core;
namespace rt = recon_test;

namespace
{
using LaplacianFilterType = LaplacianRecursiveGaussianImageFilter;

// Sets the geometry, input, and output keys plus the scalar sigma and the normalize flag on the Arguments. The helper
// runs preflight and execute, and requires that both steps succeed.
void RunLaplacian(IFilter& filter, DataStructure& dataStructure, const DataPath& inputPath, float64 sigma, bool normalize, const std::string& outputName = "Output")
{
  const DataPath geomPath = inputPath.getParent().getParent();
  Arguments args;
  args.insertOrAssign(LaplacianFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(LaplacianFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(LaplacianFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>(outputName));
  args.insertOrAssign(LaplacianFilterType::k_Sigma_Key, std::make_any<float64>(sigma));
  args.insertOrAssign(LaplacianFilterType::k_NormalizeAcrossScale_Key, std::make_any<bool>(normalize));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
}

// A deterministic non-constant pattern with values in [0, 16], representable in EVERY scalar type (incl. uint8/int8) so
// the full 10-type parity grid can reuse it. Varies along all three axes so the Laplacian is non-trivial.
template <class T>
std::vector<T> MakeRamp(usize dx, usize dy, usize dz)
{
  std::vector<T> v(dx * dy * dz);
  for(usize z = 0; z < dz; ++z)
  {
    for(usize y = 0; y < dy; ++y)
    {
      for(usize x = 0; x < dx; ++x)
      {
        v[rt::FlatIndex(x, y, z, dx, dy)] = static_cast<T>((3 * x + 2 * y + z) % 17);
      }
    }
  }
  return v;
}
} // namespace

TEST_CASE("NXImageProcessing::LaplacianRecursiveGaussianImageFilter: resident state requires a complete dataset-scaled reservation",
          "[NXImageProcessing][LaplacianRecursiveGaussianImageFilter][WorkingMemory]")
{
  constexpr usize k_DimX = 512;
  constexpr usize k_DimY = 512;
  constexpr usize k_DimZ = 32;
  constexpr usize k_ValueCount = k_DimX * k_DimY * k_DimZ;
  constexpr uint64 k_MiB = 1024ULL * 1024ULL;
  const SizeVec3Type dims{k_DimX, k_DimY, k_DimZ};

  auto float32Result = image_processing::detail::CalculateLaplacianRecursiveGaussianResidentWorkingMemoryBytes<float32>(dims);
  SIMPLNX_RESULT_REQUIRE_VALID(float32Result);
  REQUIRE(float32Result.value() == k_ValueCount * (sizeof(float32) + 2 * sizeof(float32)));
  REQUIRE(float32Result.value() == 96 * k_MiB);
  auto float64Result = image_processing::detail::CalculateLaplacianRecursiveGaussianResidentWorkingMemoryBytes<float64>(dims);
  SIMPLNX_RESULT_REQUIRE_VALID(float64Result);
  REQUIRE(float64Result.value() == 128 * k_MiB);
  auto overflowResult = image_processing::detail::CalculateLaplacianRecursiveGaussianResidentWorkingMemoryBytes<float64>(SizeVec3Type{std::numeric_limits<usize>::max(), 2, 2});
  SIMPLNX_RESULT_REQUIRE_INVALID(overflowResult);

  REQUIRE(image_processing::detail::ShouldUseLaplacianRecursiveGaussianResidentState(dims));
  REQUIRE_FALSE(image_processing::detail::ShouldUseLaplacianRecursiveGaussianResidentState(SizeVec3Type{k_DimX, k_DimY, 1}));

  // Cache budgets of at most 1 GiB avoid the machine-dependent upper cap.
  auto& manager = CacheMemoryBudgetManager::Instance();
  const uint64 previousBudget = manager.budgetBytes();
  manager.clear();
  REQUIRE_FALSE(manager.setBudgetBytes(256 * k_MiB));
  {
    auto allocationResult = image_processing::detail::ReserveLaplacianRecursiveGaussianResidentWorkingMemory<float32>(dims);
    SIMPLNX_RESULT_REQUIRE_VALID(allocationResult);
    REQUIRE_FALSE(allocationResult.value().holdsCompleteState());
    REQUIRE(allocationResult.value().reservation.sizeBytes() == 64 * k_MiB);
  }
  REQUIRE(manager.reservedWorkingMemoryBytes() == 0);

  REQUIRE_FALSE(manager.setBudgetBytes(512 * k_MiB));
  {
    auto allocationResult = image_processing::detail::ReserveLaplacianRecursiveGaussianResidentWorkingMemory<float32>(dims);
    SIMPLNX_RESULT_REQUIRE_VALID(allocationResult);
    REQUIRE(allocationResult.value().holdsCompleteState());
    REQUIRE(allocationResult.value().reservation.sizeBytes() == float32Result.value());
  }
  REQUIRE(manager.reservedWorkingMemoryBytes() == 0);
  manager.setBudgetBytes(previousBudget);
}

// -----------------------------------------------------------------------------
// (1) Preflight rejections: a too-small image (fewer than 4 pixels along a filtered axis) and a non-positive sigma.
//     All scalar types are allowed, so there is no unsigned-rejection case.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::LaplacianRecursiveGaussianImageFilter: preflight rejections", "[NXImageProcessing][LaplacianRecursiveGaussianImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  SECTION("too-few-pixels rejected")
  {
    DataStructure dataStructure;
    const std::vector<int16> field(3 * 8 * 8, int16{1}); // X = 3 < 4
    const DataPath inputPath = rt::BuildImageFromPattern<int16>(dataStructure, 3, 8, 8, field);
    LaplacianFilterType filter;
    const DataPath geomPath = inputPath.getParent().getParent();
    Arguments args;
    args.insertOrAssign(LaplacianFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
    args.insertOrAssign(LaplacianFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(LaplacianFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(LaplacianFilterType::k_Sigma_Key, std::make_any<float64>(1.0));
    args.insertOrAssign(LaplacianFilterType::k_NormalizeAcrossScale_Key, std::make_any<bool>(false));
    const auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors().front().code == nx::core::image_processing::k_RecursiveGaussianTooFewPixels);
  }
  // The "too-few-pixels" arm above trips via X == 3. ValidateSeparableImageDims separately rejects a genuinely 3D image
  // (Z > 1) whose Z < 4 (`zIs2D || dims[2] >= 4`, zIs2D == (dims[2]==1)); a Z of 2 or 3 (NOT treated as 2D) hits that
  // arm, while Z == 1 is accepted as a 2D image. All other params here are valid so the dims check is the only failure.
  SECTION("3D image with Z==2 rejected (too few Z pixels)")
  {
    DataStructure dataStructure;
    const std::vector<int16> field(8 * 8 * 2, int16{1}); // Z == 2 (> 1, so not 2D) and < 4
    const DataPath inputPath = rt::BuildImageFromPattern<int16>(dataStructure, 8, 8, 2, field);
    LaplacianFilterType filter;
    Arguments args;
    args.insertOrAssign(LaplacianFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(inputPath.getParent().getParent()));
    args.insertOrAssign(LaplacianFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(LaplacianFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(LaplacianFilterType::k_Sigma_Key, std::make_any<float64>(1.0));
    args.insertOrAssign(LaplacianFilterType::k_NormalizeAcrossScale_Key, std::make_any<bool>(false));
    const auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors().front().code == nx::core::image_processing::k_RecursiveGaussianTooFewPixels);
  }
  SECTION("3D image with Z==3 rejected (too few Z pixels)")
  {
    DataStructure dataStructure;
    const std::vector<int16> field(8 * 8 * 3, int16{1}); // Z == 3 (> 1, so not 2D) and < 4
    const DataPath inputPath = rt::BuildImageFromPattern<int16>(dataStructure, 8, 8, 3, field);
    LaplacianFilterType filter;
    Arguments args;
    args.insertOrAssign(LaplacianFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(inputPath.getParent().getParent()));
    args.insertOrAssign(LaplacianFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(LaplacianFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(LaplacianFilterType::k_Sigma_Key, std::make_any<float64>(1.0));
    args.insertOrAssign(LaplacianFilterType::k_NormalizeAcrossScale_Key, std::make_any<bool>(false));
    const auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors().front().code == nx::core::image_processing::k_RecursiveGaussianTooFewPixels);
  }
  SECTION("Z==1 accepted as a 2D image")
  {
    DataStructure dataStructure;
    const std::vector<int16> field(8 * 8 * 1, int16{1}); // Z == 1 -> treated as 2D, so Z is not required to be >= 4
    const DataPath inputPath = rt::BuildImageFromPattern<int16>(dataStructure, 8, 8, 1, field);
    LaplacianFilterType filter;
    Arguments args;
    args.insertOrAssign(LaplacianFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(inputPath.getParent().getParent()));
    args.insertOrAssign(LaplacianFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(LaplacianFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(LaplacianFilterType::k_Sigma_Key, std::make_any<float64>(1.0));
    args.insertOrAssign(LaplacianFilterType::k_NormalizeAcrossScale_Key, std::make_any<bool>(false));
    const auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  }
  SECTION("non-positive sigma rejected")
  {
    DataStructure dataStructure;
    const std::vector<int16> field(8 * 8 * 8, int16{1}); // valid dims + type; only sigma is invalid
    const DataPath inputPath = rt::BuildImageFromPattern<int16>(dataStructure, 8, 8, 8, field);
    LaplacianFilterType filter;
    const DataPath geomPath = inputPath.getParent().getParent();
    Arguments args;
    args.insertOrAssign(LaplacianFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
    args.insertOrAssign(LaplacianFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(LaplacianFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(LaplacianFilterType::k_Sigma_Key, std::make_any<float64>(0.0));
    args.insertOrAssign(LaplacianFilterType::k_NormalizeAcrossScale_Key, std::make_any<bool>(false));
    const auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors().front().code == nx::core::image_processing::k_RecursiveGaussianNonPositiveSigma);
  }
}

// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::LaplacianRecursiveGaussianImageFilter: fused plane path matches direct path", "[NXImageProcessing][LaplacianRecursiveGaussianImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);
  const usize dimZ = GENERATE(1ULL, 8ULL);
  const FloatVec3Type spacing{0.6f, 1.4f, 2.2f};
  const std::vector<float64> field = MakeRamp<float64>(12, 11, dimZ);
  const DataPath outputPath({"Image Geometry", "CellData", "Output"});

  DataStructure directDs;
  const DataPath directInput = rt::BuildImageFromPattern<float64>(directDs, 12, 11, dimZ, field);
  REQUIRE(directDs.getDataRefAs<ImageGeom>(directInput.getParent().getParent()).setSpacing(spacing).valid());
  {
    const ForceInCoreAlgorithmGuard guard;
    ResetAlgorithmPathExecutionCounts();
    LaplacianFilterType filter;
    RunLaplacian(filter, directDs, directInput, 1.75, true);
    const AlgorithmPathExecutionCounts counts = GetAlgorithmPathExecutionCounts();
    REQUIRE(counts.in_core_on_in_memory_store == 1);
    REQUIRE(counts.out_of_core == 0);
  }

  DataStructure fusedDs;
  const DataPath fusedInput = rt::BuildImageFromPattern<float64>(fusedDs, 12, 11, dimZ, field);
  REQUIRE(fusedDs.getDataRefAs<ImageGeom>(fusedInput.getParent().getParent()).setSpacing(spacing).valid());
  {
    const ForceOocAlgorithmGuard guard(true);
    ResetAlgorithmPathExecutionCounts();
    LaplacianFilterType filter;
    RunLaplacian(filter, fusedDs, fusedInput, 1.75, true);
    const AlgorithmPathExecutionCounts counts = GetAlgorithmPathExecutionCounts();
    REQUIRE(counts.out_of_core_on_in_memory_store == 1);
    REQUIRE(counts.in_core == 0);
  }

  rt::RequireExactFloat32(directDs.getDataRefAs<IDataArray>(outputPath), fusedDs.getDataRefAs<IDataArray>(outputPath));
}

// (2) FromSIMPLJson: the scalar Sigma double, the NormalizeAcrossScale bool, and the geometry/array/name DataPaths.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::LaplacianRecursiveGaussianImageFilter: FromSIMPLJson", "[NXImageProcessing][LaplacianRecursiveGaussianImageFilter]")
{
  const nlohmann::json json = {
      {"Sigma", 2.5},
      {"NormalizeAcrossScale", true},
      {"SelectedCellArrayPath", {{"Data Container Name", "ImageDC"}, {"Attribute Matrix Name", "CellAM"}, {"Data Array Name", "InArray"}}},
      {"NewCellArrayName", "LaplacianOut"},
  };
  const Result<Arguments> result = LaplacianRecursiveGaussianImageFilter::FromSIMPLJson(json);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  const Arguments& args = result.value();
  REQUIRE(args.value<float64>(LaplacianFilterType::k_Sigma_Key) == 2.5);
  REQUIRE(args.value<bool>(LaplacianFilterType::k_NormalizeAcrossScale_Key) == true);
  REQUIRE(args.value<DataPath>(LaplacianFilterType::k_InputImageGeomPath_Key) == DataPath({"ImageDC"}));
  REQUIRE(args.value<DataPath>(LaplacianFilterType::k_InputImageDataPath_Key) == DataPath({"ImageDC", "CellAM", "InArray"}));
  REQUIRE(args.value<std::string>(LaplacianFilterType::k_OutputImageArrayName_Key) == "LaplacianOut");
}

// -----------------------------------------------------------------------------
// ITK-sourced real-image golden -- "default" case. Duplicates ITKLaplacianRecursiveGaussianImageTest.cpp on our
// ITK-free filter: the test reads RA-Float.nrrd (float32) and runs our filter with the ITK case's parameters (all
// defaults; Sigma 1.0, NormalizeAcrossScale false). The durable golden compares the output with the committed baseline
// at a tolerance of 0.0001 via ip_golden::CompareImages. The output is a fixed float32 (AlwaysFloat32Type). The helper pins
// ForceInCore.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::LaplacianRecursiveGaussianImageFilter: ITK real-image golden (default)", "[NXImageProcessing][ItkGolden][LaplacianRecursiveGaussianImageFilter]")
{
  rt::RunDistanceMapItkGoldenBaseline<LaplacianRecursiveGaussianImageFilter>("RA-Float.nrrd", "BasicFilters_LaplacianRecursiveGaussianImageFilter_default.nrrd", /*tolerance=*/0.0001);
}

TEST_CASE("NXImageProcessing::LaplacianRecursiveGaussianImageFilter: preflight rejects a non-scalar input", "[NXImageProcessing][LaplacianRecursiveGaussianImageFilter]")
{
  ip_test::RequirePreflightRejectsNonScalarInput<LaplacianRecursiveGaussianImageFilter, float32>();
}
