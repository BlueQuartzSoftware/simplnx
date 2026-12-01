#include "ItkGoldenTestUtils.hpp"
#include "ReconstructionFilterTestUtils.hpp"

#include "NXImageProcessing/Filters/MinMaxCurvatureFlowImageFilter.hpp"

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
using MinMaxFilterType = MinMaxCurvatureFlowImageFilter;

// Sets the geometry, input, and output keys plus TimeStep, NumberOfIterations, and StencilRadius on the Arguments.
// The helper runs preflight and execute, and requires that both steps succeed.
void RunMinMaxCurvatureFlow(IFilter& filter, DataStructure& dataStructure, const DataPath& inputPath, float64 timeStep, uint32 numberOfIterations, int32 stencilRadius,
                            const std::string& outputName = "Output")
{
  const DataPath geomPath = inputPath.getParent().getParent();
  Arguments args;
  args.insertOrAssign(MinMaxFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(MinMaxFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(MinMaxFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>(outputName));
  args.insertOrAssign(MinMaxFilterType::k_TimeStep_Key, std::make_any<float64>(timeStep));
  args.insertOrAssign(MinMaxFilterType::k_NumberOfIterations_Key, std::make_any<uint32>(numberOfIterations));
  args.insertOrAssign(MinMaxFilterType::k_StencilRadius_Key, std::make_any<int32>(stencilRadius));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
}

// A deterministic non-constant pattern with values in [0, 16], varying along all three axes so the curvature-flow
// update (and the min/max stencil gate) is non-trivial.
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
// (1) Preflight guards: an INTEGER input is rejected (FloatingScalar admits only float32/float64, unlike
//     CurvatureFlow's AllNumeric); a multi-component input is rejected (requireScalar); a valid float input
//     produces a SameAsInput output array.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::MinMaxCurvatureFlowImageFilter: preflight guards", "[NXImageProcessing][MinMaxCurvatureFlowImageFilter]")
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
    MinMaxFilterType filter;
    Arguments args;
    args.insertOrAssign(MinMaxFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(inputPath.getParent().getParent()));
    args.insertOrAssign(MinMaxFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(MinMaxFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(MinMaxFilterType::k_TimeStep_Key, std::make_any<float64>(0.05));
    args.insertOrAssign(MinMaxFilterType::k_NumberOfIterations_Key, std::make_any<uint32>(5u));
    args.insertOrAssign(MinMaxFilterType::k_StencilRadius_Key, std::make_any<int32>(2));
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
    MinMaxFilterType filter;
    Arguments args;
    args.insertOrAssign(MinMaxFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
    args.insertOrAssign(MinMaxFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(vecPath));
    args.insertOrAssign(MinMaxFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(MinMaxFilterType::k_TimeStep_Key, std::make_any<float64>(0.05));
    args.insertOrAssign(MinMaxFilterType::k_NumberOfIterations_Key, std::make_any<uint32>(5u));
    args.insertOrAssign(MinMaxFilterType::k_StencilRadius_Key, std::make_any<int32>(2));
    const auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().front().code == nx::core::image_processing::k_NonScalarInput);
  }
  SECTION("scalar float input creates a SameAsInputType output")
  {
    DataStructure dataStructure;
    const std::vector<float32> field = MakeRamp<float32>(6, 6, 1);
    const DataPath inputPath = rt::BuildImageFromPattern<float32>(dataStructure, 6, 6, 1, field);
    MinMaxFilterType filter;
    RunMinMaxCurvatureFlow(filter, dataStructure, inputPath, 0.05, 5u, 2);
    const DataPath outputPath({"Image Geometry", "CellData", "Output"});
    REQUIRE(dataStructure.getDataRefAs<IDataArray>(outputPath).getDataType() == DataType::float32);
  }
}

// -----------------------------------------------------------------------------
// ITK-sourced real-image golden -- duplicates ITKMinMaxCurvatureFlowImageTest.cpp on our ITK-free filter
// (RA-Float.nrrd -> float32, SameAsInput). The durable golden compares the output with the committed baseline at a
// tolerance of 0.01 via ip_golden::CompareImages. The helper pins ForceInCore.
//   defaults: the filter defaults (TimeStep 0.05, NumberOfIterations 5, StencilRadius 2). They agree with the ITK
//             defaults.
//   longer:   TimeStep 0.1, NumberOfIterations 10 (StencilRadius stays at default 2).
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::MinMaxCurvatureFlowImageFilter: ITK real-image golden (defaults)", "[NXImageProcessing][ItkGolden][MinMaxCurvatureFlowImageFilter]")
{
  rt::RunDistanceMapItkGoldenBaseline<MinMaxCurvatureFlowImageFilter>("RA-Float.nrrd", "BasicFilters_MinMaxCurvatureFlowImageFilter_defaults.nrrd", /*tolerance=*/0.01);
}

TEST_CASE("NXImageProcessing::MinMaxCurvatureFlowImageFilter: ITK real-image golden (longer)", "[NXImageProcessing][ItkGolden][MinMaxCurvatureFlowImageFilter]")
{
  rt::RunDistanceMapItkGoldenBaseline<MinMaxCurvatureFlowImageFilter>("RA-Float.nrrd", "BasicFilters_MinMaxCurvatureFlowImageFilter_longer.nrrd", /*tolerance=*/0.01, [](Arguments& args) {
    args.insertOrAssign(MinMaxCurvatureFlowImageFilter::k_TimeStep_Key, std::make_any<float64>(0.1));
    args.insertOrAssign(MinMaxCurvatureFlowImageFilter::k_NumberOfIterations_Key, std::make_any<uint32>(10u));
  });
}

// -----------------------------------------------------------------------------
// (2) A StencilRadius of 0 (or negative) is CLAMPED to 1 at execute (MinMaxCurvatureFlowImageFilter.cpp: `(stencilRadius
//     > 1) ? stencilRadius : 1`, matching itkMinMaxCurvatureFlowFunction::SetStencilRadius). So a run at radius 0 must
//     produce BYTE-IDENTICAL output to a run at radius 1 (both clamp to 1). The test uses a non-constant ramp, so the
//     radius changes the result, and it compares the two runs directly.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::MinMaxCurvatureFlowImageFilter: StencilRadius 0 clamps to 1", "[NXImageProcessing][MinMaxCurvatureFlowImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  constexpr usize k_Dx = 12;
  constexpr usize k_Dy = 12;
  constexpr usize k_Dz = 12;
  const std::vector<float32> field = MakeRamp<float32>(k_Dx, k_Dy, k_Dz);

  DataStructure ds0;
  const DataPath input0 = rt::BuildImageFromPattern<float32>(ds0, k_Dx, k_Dy, k_Dz, field);
  MinMaxFilterType filter0;
  RunMinMaxCurvatureFlow(filter0, ds0, input0, /*timeStep=*/0.05, /*numberOfIterations=*/5u, /*stencilRadius=*/0);

  DataStructure ds1;
  const DataPath input1 = rt::BuildImageFromPattern<float32>(ds1, k_Dx, k_Dy, k_Dz, field);
  MinMaxFilterType filter1;
  RunMinMaxCurvatureFlow(filter1, ds1, input1, /*timeStep=*/0.05, /*numberOfIterations=*/5u, /*stencilRadius=*/1);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  rt::RequireExact<float32>(ds0.getDataRefAs<IDataArray>(outputPath), ds1.getDataRefAs<IDataArray>(outputPath));
}

// -----------------------------------------------------------------------------
// (3) A spatially-constant (uniform) image is an IDENTITY: every base curvature-flow update is 0 (magSqr==0 early
//     return), so MinMaxCurvatureFlowFn's `if(update == 0.0) return 0.0` short-circuits before any threshold/stencil
//     work, and accum never changes -> output == input EXACTLY.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::MinMaxCurvatureFlowImageFilter: constant image is identity", "[NXImageProcessing][MinMaxCurvatureFlowImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  constexpr usize k_Dx = 8;
  constexpr usize k_Dy = 8;
  constexpr usize k_Dz = 8;
  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<float32>(dataStructure, k_Dx, k_Dy, k_Dz, std::vector<float32>(k_Dx * k_Dy * k_Dz, 7.0f));
  MinMaxFilterType filter;
  RunMinMaxCurvatureFlow(filter, dataStructure, inputPath, /*timeStep=*/0.05, /*numberOfIterations=*/5u, /*stencilRadius=*/2);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  rt::RequireExact<float32>(dataStructure.getDataRefAs<IDataArray>(outputPath), dataStructure.getDataRefAs<IDataArray>(inputPath));
}

// -----------------------------------------------------------------------------
// (4) NumberOfIterations == 0 is a no-op: the driver's `for(iter=0; iter<numberOfIterations; ...)` loop never runs, and
//     the final output = cast<T>(accum = cast<Real>(input)) is a lossless float32 round-trip -> output == input EXACTLY.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::MinMaxCurvatureFlowImageFilter: zero iterations is a no-op", "[NXImageProcessing][MinMaxCurvatureFlowImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  constexpr usize k_Dx = 8;
  constexpr usize k_Dy = 8;
  constexpr usize k_Dz = 8;
  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<float32>(dataStructure, k_Dx, k_Dy, k_Dz, MakeRamp<float32>(k_Dx, k_Dy, k_Dz));
  MinMaxFilterType filter;
  RunMinMaxCurvatureFlow(filter, dataStructure, inputPath, /*timeStep=*/0.05, /*numberOfIterations=*/0u, /*stencilRadius=*/2);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  rt::RequireExact<float32>(dataStructure.getDataRefAs<IDataArray>(outputPath), dataStructure.getDataRefAs<IDataArray>(inputPath));
}
