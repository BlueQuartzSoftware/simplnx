#include "ItkGoldenTestUtils.hpp"
#include "ReconstructionFilterTestUtils.hpp"

#include "NXImageProcessing/Filters/CurvatureFlowImageFilter.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Filter/IParameter.hpp"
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
using CurvFilterType = CurvatureFlowImageFilter;

// Sets the geometry, input, and output keys plus TimeStep and NumberOfIterations on the Arguments. The helper runs
// preflight and execute, and requires that both steps succeed.
void RunCurvatureFlow(IFilter& filter, DataStructure& dataStructure, const DataPath& inputPath, float64 timeStep, uint32 numberOfIterations, const std::string& outputName = "Output")
{
  const DataPath geomPath = inputPath.getParent().getParent();
  Arguments args;
  args.insertOrAssign(CurvFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(CurvFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(CurvFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>(outputName));
  args.insertOrAssign(CurvFilterType::k_TimeStep_Key, std::make_any<float64>(timeStep));
  args.insertOrAssign(CurvFilterType::k_NumberOfIterations_Key, std::make_any<uint32>(numberOfIterations));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
}

// A deterministic non-constant pattern with values in [0, 16], representable in EVERY scalar type (incl. uint8/int8)
// so the full 10-type parity grid can reuse it. Varies along all three axes so the curvature-flow update is non-trivial.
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
// (1) Preflight guards: a multi-component input is rejected; a valid scalar input produces a
//     SameAsInputType output array (unlike GradientMagnitude's fixed float32, CurvatureFlow preserves the input type).
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: preflight guards", "[NXImageProcessing][CurvatureFlowImageFilter]")
{
  unit_test::LoadPlugins();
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
    CurvFilterType filter;
    Arguments args;
    args.insertOrAssign(CurvFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
    args.insertOrAssign(CurvFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(vecPath));
    args.insertOrAssign(CurvFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(CurvFilterType::k_TimeStep_Key, std::make_any<float64>(0.05));
    args.insertOrAssign(CurvFilterType::k_NumberOfIterations_Key, std::make_any<uint32>(5u));
    const auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().front().code == filter_parameter::constants::k_ValidateTupleShapeValue);
  }
  SECTION("scalar input creates a SameAsInputType output")
  {
    DataStructure dataStructure;
    const std::vector<uint8> field = MakeRamp<uint8>(6, 6, 1);
    const DataPath inputPath = rt::BuildImageFromPattern<uint8>(dataStructure, 6, 6, 1, field);
    CurvFilterType filter;
    RunCurvatureFlow(filter, dataStructure, inputPath, 0.05, 5u);
    const DataPath outputPath({"Image Geometry", "CellData", "Output"});
    REQUIRE(dataStructure.getDataRefAs<IDataArray>(outputPath).getDataType() == DataType::uint8);
  }
}

// -----------------------------------------------------------------------------
// ITK-sourced real-image golden -- duplicates ITKCurvatureFlowImageTest.cpp on our ITK-free filter (RA-Float.nrrd ->
// float32, SameAsInput). The durable golden is a committed baseline at a tolerance of 0.0001 via
// ip_golden::CompareImages. The helper pins ForceInCore.
//   defaults: the filter defaults (TimeStep 0.05, NumberOfIterations 5). They agree with the ITK defaults.
//   longer:   TimeStep 0.1, NumberOfIterations 10.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: ITK real-image golden (defaults)", "[NXImageProcessing][ItkGolden][CurvatureFlowImageFilter]")
{
  rt::RunDistanceMapItkGoldenBaseline<CurvatureFlowImageFilter>("RA-Float.nrrd", "BasicFilters_CurvatureFlowImageFilter_defaults.nrrd", /*tolerance=*/0.0001);
}

TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: ITK real-image golden (longer)", "[NXImageProcessing][ItkGolden][CurvatureFlowImageFilter]")
{
  rt::RunDistanceMapItkGoldenBaseline<CurvatureFlowImageFilter>("RA-Float.nrrd", "BasicFilters_CurvatureFlowImageFilter_longer.nrrd", /*tolerance=*/0.0001, [](Arguments& args) {
    args.insertOrAssign(CurvatureFlowImageFilter::k_TimeStep_Key, std::make_any<float64>(0.1));
    args.insertOrAssign(CurvatureFlowImageFilter::k_NumberOfIterations_Key, std::make_any<uint32>(10u));
  });
}

// -----------------------------------------------------------------------------
// (2) NumberOfIterations == 0 is a no-op: the driver's `for(iter=0; iter<numberOfIterations; ...)` loop never runs, and
//     the final output = cast<T>(accum = cast<Real>(input)) is a lossless float32 round-trip -> output == input EXACTLY.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: zero iterations is a no-op", "[NXImageProcessing][CurvatureFlowImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  constexpr usize k_Dx = 8;
  constexpr usize k_Dy = 8;
  constexpr usize k_Dz = 8;
  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<float32>(dataStructure, k_Dx, k_Dy, k_Dz, MakeRamp<float32>(k_Dx, k_Dy, k_Dz));
  CurvFilterType filter;
  RunCurvatureFlow(filter, dataStructure, inputPath, /*timeStep=*/0.05, /*numberOfIterations=*/0u);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  rt::RequireExact<float32>(dataStructure.getDataRefAs<IDataArray>(outputPath), dataStructure.getDataRefAs<IDataArray>(inputPath));
}
