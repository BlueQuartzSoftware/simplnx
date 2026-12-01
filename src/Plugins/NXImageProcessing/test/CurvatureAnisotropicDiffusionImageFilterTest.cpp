#include "ItkGoldenTestUtils.hpp"
#include "ReconstructionFilterTestUtils.hpp"

#include "NXImageProcessing/Filters/CurvatureAnisotropicDiffusionImageFilter.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"

#include <catch2/catch.hpp>

#include <string>
#include <vector>

using namespace nx::core;
namespace rt = recon_test;

namespace
{
using CurvatureAnisoFilterType = CurvatureAnisotropicDiffusionImageFilter;

// Sets the standard geom/input/output keys + TimeStep/ConductanceParameter/ConductanceScalingUpdateInterval/
// NumberOfIterations on a shared Arguments, runs preflight + execute, and requires both succeed.
void RunCurvatureAniso(IFilter& filter, DataStructure& dataStructure, const DataPath& inputPath, float64 timeStep, float64 conductanceParameter, uint32 conductanceScalingUpdateInterval,
                       uint32 numberOfIterations, const std::string& outputName = "Output")
{
  const DataPath geomPath = inputPath.getParent().getParent();
  Arguments args;
  args.insertOrAssign(CurvatureAnisoFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(CurvatureAnisoFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(CurvatureAnisoFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>(outputName));
  args.insertOrAssign(CurvatureAnisoFilterType::k_TimeStep_Key, std::make_any<float64>(timeStep));
  args.insertOrAssign(CurvatureAnisoFilterType::k_ConductanceParameter_Key, std::make_any<float64>(conductanceParameter));
  args.insertOrAssign(CurvatureAnisoFilterType::k_ConductanceScalingUpdateInterval_Key, std::make_any<uint32>(conductanceScalingUpdateInterval));
  args.insertOrAssign(CurvatureAnisoFilterType::k_NumberOfIterations_Key, std::make_any<uint32>(numberOfIterations));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
}

// A deterministic non-constant pattern with values in [0, 16], varying along all three axes so the gradient (and
// the conductance term it feeds) is non-trivial.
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

// -----------------------------------------------------------------------------
// (3) Preflight guards: an INTEGER input is rejected (FloatingScalar admits only float32/float64, unlike
//     CurvatureFlow's AllNumeric); a multi-component input is rejected (requireScalar); a valid float input
//     produces a SameAsInput output array; and a TimeStep exceeding the CFL stability bound is VALID but carries a
//     warning (matching ITK's own non-fatal InitializeIteration check).
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::CurvatureAnisotropicDiffusionImageFilter: preflight guards", "[NXImageProcessing][CurvatureAnisotropicDiffusionImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  SECTION("integer input rejected")
  {
    // Rejected by the ArraySelectionParameter's own allowed-type check (GetFloatingScalarTypes() in parameters())
    // BEFORE preflightImpl/PreflightImageFilter ever runs -- so this asserts rejection, not a specific error code
    // (unlike the multi-component case below, which int32 with 1 component sails past that parameter check and is
    // rejected inside PreflightImageFilter itself, where the code IS stable).
    DataStructure dataStructure;
    const std::vector<int32> field = MakeRamp<int32>(6, 6, 1);
    const DataPath inputPath = rt::BuildImageFromPattern<int32>(dataStructure, 6, 6, 1, field);
    CurvatureAnisoFilterType filter;
    Arguments args;
    args.insertOrAssign(CurvatureAnisoFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(inputPath.getParent().getParent()));
    args.insertOrAssign(CurvatureAnisoFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(CurvatureAnisoFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(CurvatureAnisoFilterType::k_TimeStep_Key, std::make_any<float64>(0.0625));
    args.insertOrAssign(CurvatureAnisoFilterType::k_ConductanceParameter_Key, std::make_any<float64>(3.0));
    args.insertOrAssign(CurvatureAnisoFilterType::k_ConductanceScalingUpdateInterval_Key, std::make_any<uint32>(1u));
    args.insertOrAssign(CurvatureAnisoFilterType::k_NumberOfIterations_Key, std::make_any<uint32>(5u));
    const auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  }
  SECTION("multi-component rejected")
  {
    DataStructure dataStructure;
    const DataPath scalarPath = rt::BuildImageFromPattern<float32>(dataStructure, 6, 6, 1, std::vector<float32>(36, 0.0f));
    const DataPath vecPath({"Image Geometry", "CellData", "Vec"});
    auto vecStore = data_store_utilities::CreateDataStore<float32>(dataStructure, vecPath, {1, 6, 6}, {3});
    const auto& cellAM = dataStructure.getDataRefAs<AttributeMatrix>(DataPath({"Image Geometry", "CellData"}));
    DataArray<float32>::Create(dataStructure, "Vec", vecStore, cellAM.getId());
    const DataPath geomPath = vecPath.getParent().getParent();
    CurvatureAnisoFilterType filter;
    Arguments args;
    args.insertOrAssign(CurvatureAnisoFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
    args.insertOrAssign(CurvatureAnisoFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(vecPath));
    args.insertOrAssign(CurvatureAnisoFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(CurvatureAnisoFilterType::k_TimeStep_Key, std::make_any<float64>(0.0625));
    args.insertOrAssign(CurvatureAnisoFilterType::k_ConductanceParameter_Key, std::make_any<float64>(3.0));
    args.insertOrAssign(CurvatureAnisoFilterType::k_ConductanceScalingUpdateInterval_Key, std::make_any<uint32>(1u));
    args.insertOrAssign(CurvatureAnisoFilterType::k_NumberOfIterations_Key, std::make_any<uint32>(5u));
    const auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().front().code == nx::core::image_processing::k_NonScalarInput);
  }
  SECTION("scalar float input creates a SameAsInputType output")
  {
    DataStructure dataStructure;
    const std::vector<float32> field = MakeRamp<float32>(6, 6, 1);
    const DataPath inputPath = rt::BuildImageFromPattern<float32>(dataStructure, 6, 6, 1, field);
    CurvatureAnisoFilterType filter;
    RunCurvatureAniso(filter, dataStructure, inputPath, 0.0625, 3.0, 1u, 5u);
    const DataPath outputPath({"Image Geometry", "CellData", "Output"});
    REQUIRE(dataStructure.getDataRefAs<IDataArray>(outputPath).getDataType() == DataType::float32);
  }
  SECTION("over-large TimeStep is VALID but carries a stability warning")
  {
    // effDim==2 (Z==1), unit spacing -> stable bound = 1/2^3 = 0.125. 0.5 is well above that.
    DataStructure dataStructure;
    const std::vector<float32> field = MakeRamp<float32>(6, 6, 1);
    const DataPath inputPath = rt::BuildImageFromPattern<float32>(dataStructure, 6, 6, 1, field);
    CurvatureAnisoFilterType filter;
    Arguments args;
    args.insertOrAssign(CurvatureAnisoFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(inputPath.getParent().getParent()));
    args.insertOrAssign(CurvatureAnisoFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(CurvatureAnisoFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(CurvatureAnisoFilterType::k_TimeStep_Key, std::make_any<float64>(0.5));
    args.insertOrAssign(CurvatureAnisoFilterType::k_ConductanceParameter_Key, std::make_any<float64>(3.0));
    args.insertOrAssign(CurvatureAnisoFilterType::k_ConductanceScalingUpdateInterval_Key, std::make_any<uint32>(1u));
    args.insertOrAssign(CurvatureAnisoFilterType::k_NumberOfIterations_Key, std::make_any<uint32>(5u));
    const auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
    REQUIRE_FALSE(result.output_actions.warnings().empty());
    REQUIRE(result.output_actions.warnings().front().code == nx::core::image_processing::k_AnisotropicDiffusionUnstableTimeStep);
  }
}

namespace
{
// -----------------------------------------------------------------------------
// Shared body for the two ITK-sourced real-image golden cases below. Mirrors
// ITKImageProcessing/test/ITKCurvatureAnisotropicDiffusionImageTest.cpp exactly: read RA-Float.nrrd (float32) through
// OUR ITK-free reader, run OUR filter with the ITK case's params (defaults, or defaults + NumberOfIterations=10 for
// the "longer" case), then apply the plan's two golden oracles:
//   (A) DURABLE golden -- compare our output to ITK's committed baseline .nrrd (read through the SAME reader) at the
//       ITK test's tolerance 0.1 via ip_golden::CompareImages (permanent, survives ITK removal).
// The whole case is pinned ForceInCore. All unset params (ConductanceParameter, ConductanceScalingUpdateInterval,
// and -- for the defaults case -- NumberOfIterations) resolve to the filter's defaults.
// -----------------------------------------------------------------------------
void RunCurvatureAnisoItkGolden(float64 timeStep, std::optional<uint32> numberOfIterations, const std::string& baselineFile)
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  const DataPath geom({"Image Geometry"});
  const DataPath cellData = geom.createChildPath("CellData");
  const DataPath input = cellData.createChildPath("Input");
  const DataPath output = cellData.createChildPath("Output");

  // --- read input through OUR ITK-free reader ---
  DataStructure dataStructure;
  const auto readInput = ip_golden::ReadInputImage(dataStructure, ip_golden::InputPath("RA-Float.nrrd"), geom, "CellData", "Input");
  SIMPLNX_RESULT_REQUIRE_VALID(readInput);

  // --- run OUR filter with the ITK case's params ---
  Arguments args;
  args.insertOrAssign(CurvatureAnisotropicDiffusionImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(geom));
  args.insertOrAssign(CurvatureAnisotropicDiffusionImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(input));
  args.insertOrAssign(CurvatureAnisotropicDiffusionImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  args.insertOrAssign(CurvatureAnisotropicDiffusionImageFilter::k_TimeStep_Key, std::make_any<float64>(timeStep));
  if(numberOfIterations.has_value())
  {
    args.insertOrAssign(CurvatureAnisotropicDiffusionImageFilter::k_NumberOfIterations_Key, std::make_any<uint32>(*numberOfIterations));
  }
  CurvatureAnisotropicDiffusionImageFilter filter;
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // --- (A) DURABLE golden: compare to ITK's committed baseline at tol 0.1 (SameAsInput output is owned by 'geom') ---
  const DataPath bGeom({"Baseline Geometry"});
  const auto readBaseline = ip_golden::ReadInputImage(dataStructure, ip_golden::BaselinePath(baselineFile), bGeom, "CellData", "Baseline");
  SIMPLNX_RESULT_REQUIRE_VALID(readBaseline);
  const DataPath baseline = bGeom.createChildPath("CellData").createChildPath("Baseline");
  const auto compareResult = ip_golden::CompareImages(dataStructure, bGeom, baseline, geom, output, 0.1);
  SIMPLNX_RESULT_REQUIRE_VALID(compareResult);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace

// -----------------------------------------------------------------------------
// (5) ITK-sourced real-image golden -- "defaults" case: RA-Float.nrrd, TimeStep 0.01, all else default. Duplicates
//     ITKCurvatureAnisotropicDiffusionImageTest.cpp(defaults) on OUR ITK-free filter: (A) baseline @0.1.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::CurvatureAnisotropicDiffusionImageFilter: ITK real-image golden (defaults)", "[NXImageProcessing][ItkGolden][CurvatureAnisotropicDiffusionImageFilter]")
{
  RunCurvatureAnisoItkGolden(/*timeStep=*/0.01, /*numberOfIterations=*/std::nullopt, "BasicFilters_CurvatureAnisotropicDiffusionImageFilter_defaults.nrrd");
}

// -----------------------------------------------------------------------------
// (6) ITK-sourced real-image golden -- "longer" case: RA-Float.nrrd, TimeStep 0.01, NumberOfIterations 10. Duplicates
//     ITKCurvatureAnisotropicDiffusionImageTest.cpp(longer).
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::CurvatureAnisotropicDiffusionImageFilter: ITK real-image golden (longer)", "[NXImageProcessing][ItkGolden][CurvatureAnisotropicDiffusionImageFilter]")
{
  RunCurvatureAnisoItkGolden(/*timeStep=*/0.01, /*numberOfIterations=*/10u, "BasicFilters_CurvatureAnisotropicDiffusionImageFilter_longer.nrrd");
}

// -----------------------------------------------------------------------------
// (7) A spatially-constant (uniform) image is an IDENTITY: its average squared gradient magnitude is 0, so the global
//     reduction sets m_K = 0, and CurvatureAnisoFn's `if(m_K != 0.0)` conductance branch is skipped (Cx == Cxd == 0);
//     speed is 0 at every voxel, propagationGradient is 0, the returned update is 0, and accum never changes ->
//     output == input EXACTLY.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::CurvatureAnisotropicDiffusionImageFilter: constant image is identity", "[NXImageProcessing][CurvatureAnisotropicDiffusionImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  constexpr usize k_Dx = 8;
  constexpr usize k_Dy = 8;
  constexpr usize k_Dz = 8;
  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<float32>(dataStructure, k_Dx, k_Dy, k_Dz, std::vector<float32>(k_Dx * k_Dy * k_Dz, 7.0f));
  CurvatureAnisoFilterType filter;
  RunCurvatureAniso(filter, dataStructure, inputPath, /*timeStep=*/0.0625, /*conductanceParameter=*/3.0, /*conductanceScalingUpdateInterval=*/1u, /*numberOfIterations=*/5u);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  rt::RequireExact<float32>(dataStructure.getDataRefAs<IDataArray>(outputPath), dataStructure.getDataRefAs<IDataArray>(inputPath));
}

// -----------------------------------------------------------------------------
// (8) The CFL stability WARNING for a genuinely 3D image (effDim == 3): the existing preflight-guards test only trips
//     the effDim==2 (Z==1) arm, so the ImageDimension==3 stable-bound branch of AppendUnstableTimeStepWarning was never
//     asserted. A 6x6x6 image at unit spacing has stable bound 1/2^(3+1) = 0.0625; TimeStep 0.5 is well above it, so
//     preflight stays VALID but carries the shared unstable-time-step warning, whose message names ImageDimension=3.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::CurvatureAnisotropicDiffusionImageFilter: over-large TimeStep warns (3D, ImageDimension=3)", "[NXImageProcessing][CurvatureAnisotropicDiffusionImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  constexpr usize k_Dx = 6;
  constexpr usize k_Dy = 6;
  constexpr usize k_Dz = 6;
  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<float32>(dataStructure, k_Dx, k_Dy, k_Dz, MakeRamp<float32>(k_Dx, k_Dy, k_Dz));
  CurvatureAnisoFilterType filter;
  Arguments args;
  args.insertOrAssign(CurvatureAnisoFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(inputPath.getParent().getParent()));
  args.insertOrAssign(CurvatureAnisoFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(CurvatureAnisoFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  args.insertOrAssign(CurvatureAnisoFilterType::k_TimeStep_Key, std::make_any<float64>(0.5));
  args.insertOrAssign(CurvatureAnisoFilterType::k_ConductanceParameter_Key, std::make_any<float64>(3.0));
  args.insertOrAssign(CurvatureAnisoFilterType::k_ConductanceScalingUpdateInterval_Key, std::make_any<uint32>(1u));
  args.insertOrAssign(CurvatureAnisoFilterType::k_NumberOfIterations_Key, std::make_any<uint32>(5u));
  const auto result = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  REQUIRE_FALSE(result.output_actions.warnings().empty());
  REQUIRE(result.output_actions.warnings().front().code == nx::core::image_processing::k_AnisotropicDiffusionUnstableTimeStep);
  REQUIRE(result.output_actions.warnings().front().message.find("ImageDimension=3") != std::string::npos);
}

// -----------------------------------------------------------------------------
// (9) ConductanceScalingUpdateInterval == 0 is legal and must run cleanly (no modulo-by-zero). UpdateGlobalConductance
//     guards the cadence test with `fn.interval != 0 && (iter % fn.interval) != 0`, so interval 0 is treated as "update
//     every iteration" rather than performing `iter % 0`. RunCurvatureAniso REQUIREs both preflight and execute VALID.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::CurvatureAnisotropicDiffusionImageFilter: zero conductance update interval runs cleanly", "[NXImageProcessing][CurvatureAnisotropicDiffusionImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  constexpr usize k_Dx = 8;
  constexpr usize k_Dy = 8;
  constexpr usize k_Dz = 8;
  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<float32>(dataStructure, k_Dx, k_Dy, k_Dz, MakeRamp<float32>(k_Dx, k_Dy, k_Dz));
  CurvatureAnisoFilterType filter;
  RunCurvatureAniso(filter, dataStructure, inputPath, /*timeStep=*/0.0625, /*conductanceParameter=*/3.0, /*conductanceScalingUpdateInterval=*/0u, /*numberOfIterations=*/5u);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  REQUIRE(dataStructure.getDataRefAs<IDataArray>(outputPath).getDataType() == DataType::float32);
}

// -----------------------------------------------------------------------------
// (10) NumberOfIterations == 0 is a no-op: the driver loop never runs, so the output = cast<T>(accum = cast<Real>(input))
//      is a lossless float32 round-trip -> output == input EXACTLY.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::CurvatureAnisotropicDiffusionImageFilter: zero iterations is a no-op", "[NXImageProcessing][CurvatureAnisotropicDiffusionImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  constexpr usize k_Dx = 8;
  constexpr usize k_Dy = 8;
  constexpr usize k_Dz = 8;
  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<float32>(dataStructure, k_Dx, k_Dy, k_Dz, MakeRamp<float32>(k_Dx, k_Dy, k_Dz));
  CurvatureAnisoFilterType filter;
  RunCurvatureAniso(filter, dataStructure, inputPath, /*timeStep=*/0.0625, /*conductanceParameter=*/3.0, /*conductanceScalingUpdateInterval=*/1u, /*numberOfIterations=*/0u);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  rt::RequireExact<float32>(dataStructure.getDataRefAs<IDataArray>(outputPath), dataStructure.getDataRefAs<IDataArray>(inputPath));
}
