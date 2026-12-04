#include "NXImageProcessing/Filters/SmoothingRecursiveGaussianImageFilter.hpp"
#include "GaussianTestUtilities.hpp"
#include "ImageFilterIntegrationTestUtils.hpp"
#include "ItkGoldenTestUtils.hpp"
#include "NXImageProcessing/Filters/GradientMagnitudeImageFilter.hpp"
#include "NXImageProcessing/Filters/GradientMagnitudeRecursiveGaussianImageFilter.hpp"
#include "NXImageProcessing/Filters/LaplacianRecursiveGaussianImageFilter.hpp"
#include "NXImageProcessing/utils/ImageFilterExecutors.hpp"
#include "NXImageProcessing/utils/TerminalConversionDiagnostics.hpp"
#include "ReconstructionFilterTestUtils.hpp"
#include "UnaryFilterTestUtils.hpp"

#include "SimplnxCore/Filters/CreateDataArrayFilter.hpp"
#include "SimplnxCore/Filters/MapPointCloudToRegularGridFilter.hpp"
#include "SimplnxCore/Filters/ResampleRectGridToImageGeomFilter.hpp"

#include "simplnx/Common/Aliases.hpp"
#include "simplnx/Common/Array.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/RectGridGeom.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateVertexGeometryAction.hpp"
#include "simplnx/Filter/Arguments.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Filter/Output.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/UnitTest/AlgorithmTestScope.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"
#include "simplnx/Utilities/ImageProcessing/PointwiseEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/RecursiveGaussianEngine.hpp"

#include <catch2/catch.hpp>
#include <fmt/format.h>
#include <nonstd/span.hpp>

#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

using namespace nx::core;
using gaussian_test::CountSmoothingWarning;
using gaussian_test::SmoothingTransferFaults;
using gaussian_test::SmoothingTransferStore;
namespace rt = recon_test;

namespace
{
using SmoothFilterType = SmoothingRecursiveGaussianImageFilter;
Arguments MakeSmoothingArguments(const DataPath& inputPath, const std::vector<float64>& sigma)
{
  Arguments args;
  args.insertOrAssign(SmoothFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(inputPath.getParent().getParent()));
  args.insertOrAssign(SmoothFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(SmoothFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  args.insertOrAssign(SmoothFilterType::k_Sigma_Key, std::make_any<std::vector<float64>>(sigma));
  args.insertOrAssign(SmoothFilterType::k_NormalizeAcrossScale_Key, std::make_any<bool>(false));
  return args;
}

void RequireSmoothingInput(const DataStructure& dataStructure, const DataPath& inputPath, usize dimZ)
{
  const IDataArray* inputArrayPtr = nullptr;
  REQUIRE_NOTHROW(inputArrayPtr = &dataStructure.getDataRefAs<IDataArray>(inputPath));

  REQUIRE(inputArrayPtr->getDataType() == DataType::float32);

  REQUIRE(inputArrayPtr->getTupleShape() == ShapeType{dimZ, 4, 4});

  REQUIRE(inputArrayPtr->getComponentShape() == ShapeType{1});
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

// NOTE: the tests below use analytic oracles and ITK's committed baseline image. No live ITK filter runs here.

// A centrally-symmetric radial blob (for the symmetry-preservation check).
template <class T>
std::vector<T> MakeRadial(usize dx, usize dy, usize dz)
{
  std::vector<T> f(dx * dy * dz);
  const double cx = (dx - 1) / 2.0;
  const double cy = (dy - 1) / 2.0;
  const double cz = (dz - 1) / 2.0;
  for(usize z = 0; z < dz; ++z)
  {
    for(usize y = 0; y < dy; ++y)
    {
      for(usize x = 0; x < dx; ++x)
      {
        const double r2 = (x - cx) * (x - cx) + (y - cy) * (y - cy) + (z - cz) * (z - cz);
        f[rt::FlatIndex(x, y, z, dx, dy)] = static_cast<T>(100.0 * std::exp(-r2 / 8.0));
      }
    }
  }
  return f;
}

void RunSmooth(IFilter& filter, DataStructure& dataStructure, const DataPath& inputPath, const std::vector<float64>& sigma, bool normalize, const std::string& outputName = "Output")
{
  const DataPath geomPath = inputPath.getParent().getParent();
  Arguments args;
  args.insertOrAssign(SmoothFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(SmoothFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(SmoothFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>(outputName));
  args.insertOrAssign(SmoothFilterType::k_Sigma_Key, std::make_any<std::vector<float64>>(sigma));
  args.insertOrAssign(SmoothFilterType::k_NormalizeAcrossScale_Key, std::make_any<bool>(normalize));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
}

template <class T>
std::vector<T> ReadArray(const DataStructure& dataStructure, const DataPath& path)
{
  const auto& store = dataStructure.getDataRefAs<DataArray<T>>(path).getDataStoreRef();
  std::vector<T> out(store.getSize());
  for(usize i = 0; i < out.size(); ++i)
  {
    out[i] = store.getValue(i);
  }
  return out;
}
} // namespace

// -----------------------------------------------------------------------------
// (1) Smoothing preserves a constant image (all signed types). A normalized (DC-gain-1) Gaussian of a constant is the
//     constant, incl. at the edge-extended boundary. Margin 1.0 tolerates the final float32->int static_cast truncation.
// -----------------------------------------------------------------------------
TEMPLATE_TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: constant image preserved", "[NXImageProcessing][SmoothingRecursiveGaussianImageFilter]", int8, int16, int32, int64,
                   float32, float64)
{
  using T = TestType;
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);
  const usize d = 12;
  const std::vector<T> field(d * d * d, static_cast<T>(20));
  DataStructure dataStructure;
  const DataPath input = rt::BuildImageFromPattern<T>(dataStructure, d, d, d, field);
  SmoothFilterType filter;
  RunSmooth(filter, dataStructure, input, {2.0, 2.0, 2.0}, false);
  const std::vector<T> out = ReadArray<T>(dataStructure, DataPath({"Image Geometry", "CellData", "Output"}));
  for(T v : out)
  {
    REQUIRE(std::abs(static_cast<double>(v) - 20.0) <= 1.0);
  }
}

// -----------------------------------------------------------------------------
// (2) Smoothing preserves central symmetry (float64 radial blob) and reduces the peak (variance reduction).
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: symmetric blob stays symmetric", "[NXImageProcessing][SmoothingRecursiveGaussianImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);
  const usize d = 13; // odd so there is a true center voxel
  const std::vector<float64> field = MakeRadial<float64>(d, d, d);
  DataStructure dataStructure;
  const DataPath input = rt::BuildImageFromPattern<float64>(dataStructure, d, d, d, field);
  SmoothFilterType filter;
  RunSmooth(filter, dataStructure, input, {2.0, 2.0, 2.0}, false);
  const std::vector<float64> out = ReadArray<float64>(dataStructure, DataPath({"Image Geometry", "CellData", "Output"}));

  auto at = [&](usize x, usize y, usize z) { return out[(z * d + y) * d + x]; };
  const usize c = d / 2;
  for(usize y = 0; y < d; ++y)
  {
    for(usize x = 0; x < d; ++x)
    {
      REQUIRE(at(x, y, c) == Approx(at(d - 1 - x, y, c)).margin(1e-3)); // mirror across X (float32 intermediates -> ~1e-3)
      REQUIRE(at(x, y, c) == Approx(at(x, d - 1 - y, c)).margin(1e-3)); // mirror across Y
    }
  }
  REQUIRE(at(c, c, c) < 100.0); // peak reduced by smoothing
  REQUIRE(at(c, c, c) > 0.0);
}

// -----------------------------------------------------------------------------
// (4) Preflight rejects unsigned input (SignedScalar policy) and too-small dims.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: preflight rejections", "[NXImageProcessing][SmoothingRecursiveGaussianImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  SECTION("unsigned input rejected")
  {
    DataStructure dataStructure;
    const std::vector<uint16> field(8 * 8 * 8, uint16{3});
    const DataPath inputPath = rt::BuildImageFromPattern<uint16>(dataStructure, 8, 8, 8, field);
    SmoothFilterType filter;
    const DataPath geomPath = inputPath.getParent().getParent();
    Arguments args;
    args.insertOrAssign(SmoothFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
    args.insertOrAssign(SmoothFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(SmoothFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(SmoothFilterType::k_Sigma_Key, std::make_any<std::vector<float64>>(std::vector<float64>{1.0, 1.0, 1.0}));
    args.insertOrAssign(SmoothFilterType::k_NormalizeAcrossScale_Key, std::make_any<bool>(false));
    const auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  }
  SECTION("too-few-pixels rejected")
  {
    DataStructure dataStructure;
    const std::vector<int16> field(3 * 8 * 8, int16{1}); // X = 3 < 4
    const DataPath inputPath = rt::BuildImageFromPattern<int16>(dataStructure, 3, 8, 8, field);
    SmoothFilterType filter;
    const DataPath geomPath = inputPath.getParent().getParent();
    Arguments args;
    args.insertOrAssign(SmoothFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
    args.insertOrAssign(SmoothFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(SmoothFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(SmoothFilterType::k_Sigma_Key, std::make_any<std::vector<float64>>(std::vector<float64>{1.0, 1.0, 1.0}));
    args.insertOrAssign(SmoothFilterType::k_NormalizeAcrossScale_Key, std::make_any<bool>(false));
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
    SmoothFilterType filter;
    Arguments args;
    args.insertOrAssign(SmoothFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(inputPath.getParent().getParent()));
    args.insertOrAssign(SmoothFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(SmoothFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(SmoothFilterType::k_Sigma_Key, std::make_any<std::vector<float64>>(std::vector<float64>{1.0, 1.0, 1.0}));
    args.insertOrAssign(SmoothFilterType::k_NormalizeAcrossScale_Key, std::make_any<bool>(false));
    const auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors().front().code == nx::core::image_processing::k_RecursiveGaussianTooFewPixels);
  }
  SECTION("3D image with Z==3 rejected (too few Z pixels)")
  {
    DataStructure dataStructure;
    const std::vector<int16> field(8 * 8 * 3, int16{1}); // Z == 3 (> 1, so not 2D) and < 4
    const DataPath inputPath = rt::BuildImageFromPattern<int16>(dataStructure, 8, 8, 3, field);
    SmoothFilterType filter;
    Arguments args;
    args.insertOrAssign(SmoothFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(inputPath.getParent().getParent()));
    args.insertOrAssign(SmoothFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(SmoothFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(SmoothFilterType::k_Sigma_Key, std::make_any<std::vector<float64>>(std::vector<float64>{1.0, 1.0, 1.0}));
    args.insertOrAssign(SmoothFilterType::k_NormalizeAcrossScale_Key, std::make_any<bool>(false));
    const auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors().front().code == nx::core::image_processing::k_RecursiveGaussianTooFewPixels);
  }
  SECTION("Z==1 accepted as a 2D image")
  {
    DataStructure dataStructure;
    const std::vector<int16> field(8 * 8 * 1, int16{1}); // Z == 1 -> treated as 2D, so Z is not required to be >= 4
    const DataPath inputPath = rt::BuildImageFromPattern<int16>(dataStructure, 8, 8, 1, field);
    SmoothFilterType filter;
    Arguments args;
    args.insertOrAssign(SmoothFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(inputPath.getParent().getParent()));
    args.insertOrAssign(SmoothFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(SmoothFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(SmoothFilterType::k_Sigma_Key, std::make_any<std::vector<float64>>(std::vector<float64>{1.0, 1.0, 1.0}));
    args.insertOrAssign(SmoothFilterType::k_NormalizeAcrossScale_Key, std::make_any<bool>(false));
    const auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  }
  SECTION("non-positive sigma rejected")
  {
    DataStructure dataStructure;
    const std::vector<int16> field(8 * 8 * 8, int16{1}); // valid dims + signed type; only sigma is invalid
    const DataPath inputPath = rt::BuildImageFromPattern<int16>(dataStructure, 8, 8, 8, field);
    SmoothFilterType filter;
    const DataPath geomPath = inputPath.getParent().getParent();
    Arguments args;
    args.insertOrAssign(SmoothFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
    args.insertOrAssign(SmoothFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(SmoothFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(SmoothFilterType::k_Sigma_Key, std::make_any<std::vector<float64>>(std::vector<float64>{0.0, 1.0, 1.0}));
    args.insertOrAssign(SmoothFilterType::k_NormalizeAcrossScale_Key, std::make_any<bool>(false));
    const auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors().front().code == -23630);
  }
}

// -----------------------------------------------------------------------------
// (5) FromSIMPLJson: the per-axis Sigma vector (legacy FloatVec3 object shape), the NormalizeAcrossScale bool, and the
//     geometry/array/name DataPaths. Sigma uses DoubleVec3FilterParameterConverter -> std::vector<float64>.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: FromSIMPLJson", "[NXImageProcessing][SmoothingRecursiveGaussianImageFilter]")
{
  const nlohmann::json json = {
      {"Sigma", {{"x", 2.0}, {"y", 3.0}, {"z", 4.0}}},
      {"NormalizeAcrossScale", true},
      {"SelectedCellArrayPath", {{"Data Container Name", "ImageDC"}, {"Attribute Matrix Name", "CellAM"}, {"Data Array Name", "InArray"}}},
      {"NewCellArrayName", "SmoothOut"},
  };
  const Result<Arguments> result = SmoothingRecursiveGaussianImageFilter::FromSIMPLJson(json);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  const Arguments& args = result.value();
  REQUIRE(args.value<VectorFloat64ParameterType::ValueType>(SmoothFilterType::k_Sigma_Key) == std::vector<float64>{2.0, 3.0, 4.0});
  REQUIRE(args.value<bool>(SmoothFilterType::k_NormalizeAcrossScale_Key) == true);
  REQUIRE(args.value<DataPath>(SmoothFilterType::k_InputImageGeomPath_Key) == DataPath({"ImageDC"}));
  REQUIRE(args.value<DataPath>(SmoothFilterType::k_InputImageDataPath_Key) == DataPath({"ImageDC", "CellAM", "InArray"}));
  REQUIRE(args.value<std::string>(SmoothFilterType::k_OutputImageArrayName_Key) == "SmoothOut");
}

// -----------------------------------------------------------------------------
// (6) Anisotropic per-axis sigma: a larger sigma on an axis spreads a central impulse MORE along that axis. This guards
//     the per-axis sigma[axis] indexing in SmoothingRecursiveGaussianExecuteFn's custom "last-axis-first" cascade order
//     -- a symmetric-sigma test cannot catch a sigma/axis swap. Smoothing has no live-ITK oracle, so this is an
//     analytic directional check (the Gz(0) factor cancels, so the X-vs-Y comparison reduces to exp(2/sy^2 - 2/sx^2)).
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: anisotropic sigma spreads along the larger-sigma axis", "[NXImageProcessing][SmoothingRecursiveGaussianImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);
  const usize d = 15;
  std::vector<float64> field(d * d * d, 0.0);
  const usize c = d / 2;
  field[(c * d + c) * d + c] = 1.0; // central impulse
  DataStructure dataStructure;
  const DataPath input = rt::BuildImageFromPattern<float64>(dataStructure, d, d, d, field);
  SmoothFilterType filter;
  RunSmooth(filter, dataStructure, input, {3.0, 1.0, 1.0}, false); // strong blur along X, weak along Y/Z
  const std::vector<float64> out = ReadArray<float64>(dataStructure, DataPath({"Image Geometry", "CellData", "Output"}));
  auto at = [&](usize x, usize y, usize z) { return out[(z * d + y) * d + x]; };
  REQUIRE(at(c + 2, c, c) > at(c, c + 2, c));                       // larger sigma_x -> more spread along X than Y
  REQUIRE(at(c, c + 2, c) == Approx(at(c, c, c + 2)).margin(1e-6)); // sigma_y == sigma_z
  REQUIRE(at(c + 2, c, c) == Approx(at(c - 2, c, c)).margin(1e-6)); // symmetric along X
}

// -----------------------------------------------------------------------------
// (7) Anisotropic spacing: a larger spacing on an axis shrinks that axis's voxel-domain sigma (sigmad = sigma/spacing),
//     so the impulse spreads LESS along the larger-spacing axis. Guards the per-axis spacing[axis] indexing.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: anisotropic spacing scales the per-axis blur", "[NXImageProcessing][SmoothingRecursiveGaussianImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);
  const usize d = 15;
  std::vector<float64> field(d * d * d, 0.0);
  const usize c = d / 2;
  field[(c * d + c) * d + c] = 1.0;
  DataStructure dataStructure;
  const DataPath input = rt::BuildImageFromPattern<float64>(dataStructure, d, d, d, field);
  // Use coarser spacing on the X axis.
  REQUIRE(dataStructure.getDataRefAs<ImageGeom>(input.getParent().getParent()).setSpacing(FloatVec3Type{2.0f, 1.0f, 1.0f}).valid());
  SmoothFilterType filter;
  RunSmooth(filter, dataStructure, input, {2.0, 2.0, 2.0}, false); // isotropic physical sigma -> sigmad_x=1 < sigmad_y=sigmad_z=2
  const std::vector<float64> out = ReadArray<float64>(dataStructure, DataPath({"Image Geometry", "CellData", "Output"}));
  auto at = [&](usize x, usize y, usize z) { return out[(z * d + y) * d + x]; };
  REQUIRE(at(c + 2, c, c) < at(c, c + 2, c));                       // coarser X spacing -> smaller sigmad_x -> less spread along X
  REQUIRE(at(c, c + 2, c) == Approx(at(c, c, c + 2)).margin(1e-6)); // Y and Z share spacing + sigma
}

// -----------------------------------------------------------------------------
// (8) 2D (Z==1) smoothing exercises the effDim==2 cascade path in SmoothingRecursiveGaussianExecuteFn: a constant is
//     preserved and a symmetric blob stays symmetric.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: 2D smoothing preserves a constant and stays symmetric", "[NXImageProcessing][SmoothingRecursiveGaussianImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);
  const usize d = 13;
  SECTION("constant preserved")
  {
    const std::vector<float64> field(d * d * 1, 20.0);
    DataStructure dataStructure;
    const DataPath input = rt::BuildImageFromPattern<float64>(dataStructure, d, d, 1, field);
    SmoothFilterType filter;
    RunSmooth(filter, dataStructure, input, {2.0, 2.0, 2.0}, false);
    const std::vector<float64> out = ReadArray<float64>(dataStructure, DataPath({"Image Geometry", "CellData", "Output"}));
    for(float64 v : out)
    {
      REQUIRE(v == Approx(20.0).margin(1e-4));
    }
  }
  SECTION("symmetric blob stays symmetric")
  {
    const std::vector<float64> field = MakeRadial<float64>(d, d, 1);
    DataStructure dataStructure;
    const DataPath input = rt::BuildImageFromPattern<float64>(dataStructure, d, d, 1, field);
    SmoothFilterType filter;
    RunSmooth(filter, dataStructure, input, {2.0, 2.0, 2.0}, false);
    const std::vector<float64> out = ReadArray<float64>(dataStructure, DataPath({"Image Geometry", "CellData", "Output"}));
    auto at = [&](usize x, usize y) { return out[y * d + x]; };
    for(usize y = 0; y < d; ++y)
    {
      for(usize x = 0; x < d; ++x)
      {
        REQUIRE(at(x, y) == Approx(at(d - 1 - x, y)).margin(1e-3)); // mirror across X
        REQUIRE(at(x, y) == Approx(at(x, d - 1 - y)).margin(1e-3)); // mirror across Y
      }
    }
  }
}

// -----------------------------------------------------------------------------
// (9) NormalizeAcrossScale is a no-op for order-0 smoothing (ITK applies it only to derivative orders 1/2). Pin the
//     documented invariant: normalize on/off produce byte-identical output.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: NormalizeAcrossScale is a no-op for smoothing", "[NXImageProcessing][SmoothingRecursiveGaussianImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);
  const usize d = 12;
  const std::vector<float64> field = MakeRadial<float64>(d, d, d);
  DataStructure dsOff;
  const DataPath inOff = rt::BuildImageFromPattern<float64>(dsOff, d, d, d, field);
  SmoothFilterType fOff;
  RunSmooth(fOff, dsOff, inOff, {2.0, 2.0, 2.0}, false);
  DataStructure dsOn;
  const DataPath inOn = rt::BuildImageFromPattern<float64>(dsOn, d, d, d, field);
  SmoothFilterType fOn;
  RunSmooth(fOn, dsOn, inOn, {2.0, 2.0, 2.0}, true);
  const std::vector<float64> a = ReadArray<float64>(dsOff, DataPath({"Image Geometry", "CellData", "Output"}));
  const std::vector<float64> b = ReadArray<float64>(dsOn, DataPath({"Image Geometry", "CellData", "Output"}));
  REQUIRE(a == b); // byte-identical: order-0 ignores normalizeAcrossScale
}

// -----------------------------------------------------------------------------
TEMPLATE_TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: fused plane path matches direct path", "[NXImageProcessing][SmoothingRecursiveGaussianImageFilter]", int16, float64)
{
  using T = TestType;
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);
  const usize dimZ = GENERATE(1ULL, 8ULL);
  const FloatVec3Type spacing{0.6f, 1.4f, 2.2f};
  const std::vector<T> field = rt::MakeWrappedRamp<T>(12, 11, dimZ);
  const std::vector<float64> sigma{1.25, 2.0, 1.6};
  const DataPath outputPath({"Image Geometry", "CellData", "Output"});

  DataStructure directDs;
  const DataPath directInput = rt::BuildImageFromPattern<T>(directDs, 12, 11, dimZ, field);
  REQUIRE(directDs.getDataRefAs<ImageGeom>(directInput.getParent().getParent()).setSpacing(spacing).valid());
  {
    const ForceInCoreAlgorithmGuard guard;
    ResetAlgorithmPathExecutionCounts();
    SmoothFilterType filter;
    RunSmooth(filter, directDs, directInput, sigma, true);
    const AlgorithmPathExecutionCounts counts = GetAlgorithmPathExecutionCounts();
    REQUIRE(counts.in_core_on_in_memory_store == 1);
    REQUIRE(counts.out_of_core == 0);
  }

  DataStructure fusedDs;
  const DataPath fusedInput = rt::BuildImageFromPattern<T>(fusedDs, 12, 11, dimZ, field);
  REQUIRE(fusedDs.getDataRefAs<ImageGeom>(fusedInput.getParent().getParent()).setSpacing(spacing).valid());
  {
    const ForceOocAlgorithmGuard guard(true);
    ResetAlgorithmPathExecutionCounts();
    SmoothFilterType filter;
    RunSmooth(filter, fusedDs, fusedInput, sigma, true);
    const AlgorithmPathExecutionCounts counts = GetAlgorithmPathExecutionCounts();
    REQUIRE(counts.out_of_core_on_in_memory_store == 1);
    REQUIRE(counts.in_core == 0);
  }

  REQUIRE(ReadArray<T>(directDs, outputPath) == ReadArray<T>(fusedDs, outputPath));
}

// ITK-sourced real-image golden -- "default" case. Duplicates ITKSmoothingRecursiveGaussianImageTest.cpp(default) on
// OUR ITK-free filter: read RA-Float.nrrd (float32), run OUR filter with the ITK case's params (all defaults; per-axis
// Sigma {1,1,1}, NormalizeAcrossScale false), then compare to ITK's committed baseline at tol 0.0001.
//
// The durable golden is the committed baseline image on disk. The (rgb_image) RGB case (VM1111Shrink-RGB.png) is
// SKIPPED (RGB, out of scope).
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: ITK real-image golden (default)", "[NXImageProcessing][ItkGolden][SmoothingRecursiveGaussianImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  const DataPath geom({"Image Geometry"});
  const DataPath cellData = geom.createChildPath("CellData");
  const DataPath input = cellData.createChildPath("Input");
  const DataPath output = cellData.createChildPath("Output");

  // NOTE: bind every side-effecting Result to a named local before SIMPLNX_RESULT_REQUIRE_VALID (that macro double-
  // evaluates its argument; inlining a ds-mutating read/execute would run it twice and the second would fail).
  DataStructure dataStructure;
  const Result<> readInput = ip_golden::ReadInputImage(dataStructure, ip_golden::InputPath("RA-Float.nrrd"), geom, "CellData", "Input");
  SIMPLNX_RESULT_REQUIRE_VALID(readInput);

  Arguments args;
  args.insertOrAssign(SmoothingRecursiveGaussianImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(geom));
  args.insertOrAssign(SmoothingRecursiveGaussianImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(input));
  args.insertOrAssign(SmoothingRecursiveGaussianImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  SmoothingRecursiveGaussianImageFilter filter;
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // DURABLE golden: compare to ITK's committed baseline at the ITK test's tolerance 0.0001.
  const DataPath bGeom({"Baseline Geometry"});
  const DataPath baseline = bGeom.createChildPath("CellData").createChildPath("Baseline");
  const Result<> readBaseline = ip_golden::ReadInputImage(dataStructure, ip_golden::BaselinePath("BasicFilters_SmoothingRecursiveGaussianImageFilter_default.nrrd"), bGeom, "CellData", "Baseline");
  SIMPLNX_RESULT_REQUIRE_VALID(readBaseline);
  const Result<> compareResult = ip_golden::CompareImages(dataStructure, bGeom, baseline, geom, output, 0.0001);
  SIMPLNX_RESULT_REQUIRE_VALID(compareResult);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: preflight rejects a non-scalar input", "[NXImageProcessing][SmoothingRecursiveGaussianImageFilter]")
{
  ip_test::RequirePreflightRejectsNonScalarInput<SmoothingRecursiveGaussianImageFilter, float32>();
}

// NOLINTBEGIN(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while) Catch2 assertions and simplnx result macros.
TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: nonpositive and nonfinite X and Y sigma fail preflight", "[NXImageProcessing][Issue1874][SmoothingRecursiveGaussianImageFilter]")
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const usize dimZ = GENERATE(usize{1}, usize{4});
  const usize axis = GENERATE(usize{0}, usize{1});
  const float64 invalidSigma = GENERATE(0.0, -1.0, std::numeric_limits<float64>::infinity(), -std::numeric_limits<float64>::infinity(), std::numeric_limits<float64>::quiet_NaN());
  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<float32>(dataStructure, 4, 4, dimZ, std::vector<float32>(16 * dimZ, 1.0F));
  RequireSmoothingInput(dataStructure, inputPath, dimZ);
  std::vector<float64> sigma{1.0, 1.0, 1.0};
  sigma.at(axis) = invalidSigma;
  const SmoothFilterType filter;
  const auto preflight = filter.preflight(dataStructure, MakeSmoothingArguments(inputPath, sigma));
  // This deliberately stops at preflight. Invalid coefficients must never reach an unchecked output conversion.

  SIMPLNX_RESULT_REQUIRE_INVALID(preflight.output_actions);
  const auto& error = preflight.output_actions.errors().front();

  REQUIRE(error.code == -23630);
  REQUIRE(error.message.find(inputPath.getParent().getParent().toString()) != std::string::npos);
  REQUIRE(error.message.find(std::string("axis ") + std::string_view{"XYZ"}.at(axis)) != std::string::npos);

  REQUIRE(error.message.find(fmt::format("Sigma {}", invalidSigma)) != std::string::npos);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: sigma vector length is checked by the parameter", "[NXImageProcessing][SmoothingRecursiveGaussianImageFilter]")
{
  const auto appPtr = Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const DataPath input = rt::BuildImageFromPattern<float32>(dataStructure, 4, 4, 1, std::vector<float32>(16, 7.0F));
  const auto result = SmoothFilterType{}.preflight(dataStructure, MakeSmoothingArguments(input, {1.0, 1.0}));
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  REQUIRE(result.output_actions.errors().front().code == -1);
  REQUIRE(result.output_actions.errors().front().message.find("requires size 3. Received size 2") != std::string::npos);
}

TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: final active controls are validated before smoothing", "[NXImageProcessing][SmoothingRecursiveGaussianImageFilter]")
{
  const auto appPtr = Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const usize depth = GENERATE(usize{1}, usize{4});
  const usize axis = GENERATE_COPY(range(usize{0}, depth == 1 ? usize{2} : usize{3}));
  const float32 cutoff = 1e-8F;
  struct AxisCase
  {
    float32 spacing;
    float64 sigma;
    int32 code;
  };
  const std::array<AxisCase, 8> cases{{{.spacing = 1e-9F, .sigma = 1.0, .code = -23631},
                                       {.spacing = std::nextafter(cutoff, 0.0F), .sigma = 1.0, .code = -23631},
                                       {.spacing = cutoff, .sigma = 1.0, .code = -23631},
                                       {.spacing = std::nextafter(cutoff, 1.0F), .sigma = std::nextafter(cutoff, 1.0F), .code = 0},
                                       {.spacing = 0.5F, .sigma = std::numeric_limits<float64>::max(), .code = -23632},
                                       {.spacing = std::numeric_limits<float32>::max(), .sigma = std::numeric_limits<float64>::denorm_min(), .code = -23632},
                                       {.spacing = 1.0F, .sigma = 1.0e20, .code = -23633},
                                       {.spacing = 1.0F, .sigma = std::numeric_limits<float64>::denorm_min(), .code = -23633}}};
  const auto test = GENERATE_COPY(from_range(cases));
  CAPTURE(depth, axis, test.spacing, test.sigma, test.code);
  DataStructure dataStructure;
  const DataPath input = rt::BuildImageFromPattern<float32>(dataStructure, 4, 4, depth, std::vector<float32>(16 * depth, 7.0F));
  const auto geometry = input.getParent().getParent();
  FloatVec3Type spacing{1, 1, 1};
  spacing[axis] = test.spacing;
  const auto setSpacing = dataStructure.getDataRefAs<ImageGeom>(geometry).setSpacing(spacing);
  SIMPLNX_RESULT_REQUIRE_VALID(setSpacing);
  std::vector<float64> sigma{1, 1, 1};
  sigma[axis] = test.sigma;
  const SmoothFilterType filter;
  const Arguments args = MakeSmoothingArguments(input, sigma);
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto result = filter.execute(dataStructure, args);
  if(test.code == 0)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    REQUIRE(ReadArray<float32>(dataStructure, input.replaceName("Output")) == std::vector<float32>(16 * depth, 7.0F));
    return;
  }
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().size() == 1);
  const auto& error = result.result.errors().front();
  REQUIRE(error.code == test.code);
  REQUIRE(error.message.find(geometry.toString()) != std::string::npos);
  REQUIRE(error.message.find(fmt::format("axis {}", std::string_view{"XYZ"}.at(axis))) != std::string::npos);
  REQUIRE(error.message.find(fmt::format("spacing {}", test.spacing)) != std::string::npos);
  if(test.code != -23631)
  {
    REQUIRE(error.message.find(fmt::format("Sigma {}", test.sigma)) != std::string::npos);
    REQUIRE(error.message.find(fmt::format("effective scale {}", test.sigma / static_cast<float64>(test.spacing))) != std::string::npos);
  }
}

TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: a single slice ignores Z control values", "[NXImageProcessing][SmoothingRecursiveGaussianImageFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  const float64 unusedSigma = GENERATE(0.0, -1.0, std::numeric_limits<float64>::quiet_NaN(), std::numeric_limits<float64>::infinity());
  DataStructure dataStructure;
  const auto input = rt::BuildImageFromPattern<float32>(dataStructure, 4, 4, 1, std::vector<float32>(16, 7.0F));
  const auto spacing = dataStructure.getDataRefAs<ImageGeom>(input.getParent().getParent()).setSpacing({1, 1, 1.0e-9F});
  SIMPLNX_RESULT_REQUIRE_VALID(spacing);
  const SmoothFilterType filter;
  const auto args = MakeSmoothingArguments(input, {1, 1, unusedSigma});
  image_integration::Execute(filter, dataStructure, args, scope);
  REQUIRE(image_integration::Read<float32>(dataStructure, input.replaceName("Output"), {1, 4, 4}, scope) == std::vector<float32>(16, 7.0F));
}

TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: mapped point cloud final depth determines Z sigma validation",
          "[NXImageProcessing][Issue1874][SmoothingRecursiveGaussianImageFilter]")
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const bool planar = GENERATE(true, false);
  const float64 invalidZ = GENERATE(0.0, -1.0, std::numeric_limits<float64>::infinity(), -std::numeric_limits<float64>::infinity(), std::numeric_limits<float64>::quiet_NaN());
  CAPTURE(planar, invalidZ);
  const DataPath cloudPath({"Points"});
  const DataPath gridPath({"Grid"});
  const DataPath signalPath = gridPath.createChildPath("Cells").createChildPath("Signal");
  DataStructure dataStructure;
  const CreateVertexGeometryAction createPoints(cloudPath, 4, "Point Data", "Vertices");
  const auto created = createPoints.apply(dataStructure, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  auto* pointsPtr = dataStructure.getDataAs<VertexGeom>(cloudPath);
  REQUIRE(pointsPtr != nullptr);
  pointsPtr->setVertexCoordinate(0, {0.0F, 0.0F, 0.0F});
  pointsPtr->setVertexCoordinate(1, {4.0F, 0.0F, 0.0F});
  pointsPtr->setVertexCoordinate(2, {0.0F, 4.0F, 0.0F});
  pointsPtr->setVertexCoordinate(3, {4.0F, 4.0F, planar ? 0.0F : 4.0F});

  auto map = std::make_unique<MapPointCloudToRegularGridFilter>();
  auto mapArgs = map->getDefaultArguments();
  mapArgs.insertOrAssign(MapPointCloudToRegularGridFilter::k_SelectedVertexGeometryPath_Key, cloudPath);
  mapArgs.insertOrAssign(MapPointCloudToRegularGridFilter::k_CreatedImageGeometryPath_Key, gridPath);
  mapArgs.insertOrAssign(MapPointCloudToRegularGridFilter::k_GridDimensions_Key, std::vector<int32>{4, 4, 4});
  mapArgs.insertOrAssign(MapPointCloudToRegularGridFilter::k_CellDataName_Key, std::string("Cells"));
  auto signal = std::make_unique<CreateDataArrayFilter>();
  auto signalArgs = signal->getDefaultArguments();
  signalArgs.insertOrAssign(CreateDataArrayFilter::k_NumericType_Key, NumericType::float32);
  signalArgs.insertOrAssign(CreateDataArrayFilter::k_DataPath_Key, signalPath);
  signalArgs.insertOrAssign(CreateDataArrayFilter::k_InitializationValue_Key, std::string("7"));
  signalArgs.insertOrAssign(CreateDataArrayFilter::k_AdvancedOptions_Key, false);

  Pipeline pipeline;
  REQUIRE(pipeline.push_back(std::move(map), mapArgs));
  REQUIRE(pipeline.push_back(std::move(signal), signalArgs));
  REQUIRE(pipeline.push_back(std::make_unique<SmoothFilterType>(), MakeSmoothingArguments(signalPath, {1.0, 1.0, invalidZ})));
  const std::atomic_bool shouldCancel{false};
  auto preflightData = dataStructure;
  REQUIRE(pipeline.preflight(preflightData, shouldCancel));
  const auto* provisionalGridPtr = preflightData.getDataAs<ImageGeom>(gridPath);
  REQUIRE(provisionalGridPtr != nullptr);
  REQUIRE(provisionalGridPtr->getDimensions() == SizeVec3Type{4, 4, 4});

  const bool executed = pipeline.execute(dataStructure, shouldCancel);
  const auto* finalGridPtr = dataStructure.getDataAs<ImageGeom>(gridPath);
  REQUIRE(finalGridPtr != nullptr);
  if(planar)
  {
    REQUIRE(executed);
    REQUIRE(finalGridPtr->getDimensions() == SizeVec3Type{5, 5, 1});
    const auto* outputPtr = dataStructure.getDataAs<Float32ArrayType>(signalPath.replaceName("Output"));
    REQUIRE(outputPtr != nullptr);
    REQUIRE(outputPtr->getSize() == 25);
    for(usize i = 0; i < outputPtr->getSize(); ++i)
    {
      REQUIRE((*outputPtr)[i] == Approx(7.0));
    }
  }
  else
  {
    REQUIRE_FALSE(executed);
    REQUIRE(finalGridPtr->getDimensions() == SizeVec3Type{5, 5, 5});
    const auto* gaussianNodePtr = dynamic_cast<const PipelineFilter*>(pipeline.at(2));
    REQUIRE(gaussianNodePtr != nullptr);
    const auto errors = gaussianNodePtr->getErrors();
    REQUIRE(errors.size() == 1);
    REQUIRE(errors.front().code == -23630);
    REQUIRE(errors.front().message.find("axis Z") != std::string::npos);
    REQUIRE(errors.front().message.find(fmt::format("Sigma {}", invalidZ)) != std::string::npos);
    REQUIRE(errors.front().message.find(gridPath.toString()) != std::string::npos);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: pipeline validates spacing after resampling", "[NXImageProcessing][Issue1874][SmoothingRecursiveGaussianImageFilter]")
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  constexpr float32 k_LargeSpacing = 1.0e20F;
  constexpr float32 k_SignalValue = 7.0F;
  const float32 finalSpacing = GENERATE(1e20F, 1.0F, 1.0e-9F);
  const DataPath rectPath({"Rect Grid"});
  const DataPath imagePath({"Resampled Image"});
  const DataPath inputPath = imagePath.createChildPath("Cell Data").createChildPath("Signal");
  const ShapeType cellShape{1, 4, 4};
  const SizeVec3Type dimensions{4, 4, 1};
  DataStructure dataStructure;

  auto* rectGridPtr = RectGridGeom::Create(dataStructure, rectPath.getTargetName());
  REQUIRE(rectGridPtr != nullptr);
  rectGridPtr->setDimensions(dimensions);
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, "Cell Data", cellShape, rectGridPtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  rectGridPtr->setCellData(*cellDataPtr);
  const std::array<std::string, 3> boundNames{"X Bounds", "Y Bounds", "Z Bounds"};
  std::array<Float32ArrayType*, 3> bounds{};
  for(usize axis = 0; axis < bounds.size(); ++axis)
  {
    bounds.at(axis) = Float32ArrayType::Create(dataStructure, boundNames.at(axis), std::make_unique<DataStore<float32>>(dimensions[axis] + 1, 0.0F), rectGridPtr->getId());
    REQUIRE(bounds.at(axis) != nullptr);
    const float32 axisSpacing = axis < 2 ? finalSpacing : 1.0F;
    for(usize index = 0; index <= dimensions[axis]; ++index)
    {
      bounds.at(axis)->setValue(index, static_cast<float32>(index) * axisSpacing);
    }
  }
  const auto boundsResult = rectGridPtr->setBounds(bounds[0], bounds[1], bounds[2]);
  SIMPLNX_RESULT_REQUIRE_VALID(boundsResult);
  REQUIRE(Float32ArrayType::Create(dataStructure, "Signal", std::make_unique<DataStore<float32>>(cellShape, ShapeType{1}, k_SignalValue), cellDataPtr->getId()) != nullptr);

  using ResampleFilterType = ResampleRectGridToImageGeomFilter;
  auto resample = std::make_unique<ResampleFilterType>();
  auto resampleArgs = resample->getDefaultArguments();
  resampleArgs.insertOrAssign(ResampleFilterType::k_RectilinearGridPath_Key, rectPath);
  resampleArgs.insertOrAssign(ResampleFilterType::k_ImageGeometryPath_Key, imagePath);
  resampleArgs.insertOrAssign(ResampleFilterType::k_ImageGeomCellAttributeMatrixName_Key, std::string("Cell Data"));
  resampleArgs.insertOrAssign(ResampleFilterType::k_Dimensions_Key, std::vector<int32>{4, 4, 1});
  resampleArgs.insertOrAssign(ResampleFilterType::k_SelectedDataArrayPaths_Key, std::vector<DataPath>{rectPath.createChildPath("Cell Data").createChildPath("Signal")});

  Pipeline pipeline;
  REQUIRE(pipeline.push_back(std::move(resample), resampleArgs));
  REQUIRE(pipeline.push_back(std::make_unique<SmoothFilterType>(), MakeSmoothingArguments(inputPath, {k_LargeSpacing, k_LargeSpacing, 1.0})));
  const std::atomic_bool shouldCancel{false};
  auto preflightData = dataStructure;
  REQUIRE(pipeline.preflight(preflightData, shouldCancel));
  REQUIRE(preflightData.getDataRefAs<ImageGeom>(imagePath).getSpacing() == FloatVec3Type{1.0F, 1.0F, 1.0F});

  const bool executed = pipeline.execute(dataStructure, shouldCancel);
  REQUIRE(dataStructure.getDataRefAs<ImageGeom>(imagePath).getSpacing() == FloatVec3Type{finalSpacing, finalSpacing, 1.0F});
  if(finalSpacing == k_LargeSpacing)
  {
    REQUIRE(executed);
    const auto& output = dataStructure.getDataRefAs<Float32ArrayType>(inputPath.replaceName("Output"));
    REQUIRE(output.getSize() == 16);
    for(usize index = 0; index < output.getSize(); ++index)
    {
      REQUIRE(output[index] == Approx(k_SignalValue));
    }
  }
  else
  {
    REQUIRE_FALSE(executed);
    const auto* gaussianNodePtr = dynamic_cast<const PipelineFilter*>(pipeline.at(1));
    REQUIRE(gaussianNodePtr != nullptr);
    const auto errors = gaussianNodePtr->getErrors();
    REQUIRE(errors.size() == 1);
    REQUIRE(errors.front().code == (finalSpacing == 1.0F ? -23633 : -23631));
    REQUIRE(errors.front().message.find(imagePath.toString()) != std::string::npos);
    REQUIRE(errors.front().message.find("axis X") != std::string::npos);
  }
}

TEMPLATE_TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: constants retain type shape and selected endpoint behavior",
                   "[NXImageProcessing][Issue1874][SmoothingRecursiveGaussianImageFilter]", int8, int16, int32, int64, float32, float64)
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope algorithmScope(scenario);
  const usize dimZ = GENERATE(usize{1}, usize{4});
  const usize endpoint = GENERATE(usize{0}, usize{1}, usize{2});
  TestType value = TestType{7};
  if constexpr(std::is_integral_v<TestType>)
  {
    if(endpoint == 1)
    {
      value = std::numeric_limits<TestType>::max();
    }
    if(endpoint == 2)
    {
      value = std::numeric_limits<TestType>::lowest();
    }
  }
  else
  {
    // A normalized Gaussian preserves DC. The double recurrence may exceed FLT_MAX
    // by a few double ULPs before each float32 materialization.
    if(endpoint != 0)
    {
      value = endpoint == 1 ? std::numeric_limits<float32>::max() : -std::numeric_limits<float32>::max();
    }
  }
  const bool clips = endpoint == 1 && std::is_integral_v<TestType> && sizeof(TestType) >= sizeof(int32);
  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<TestType>(dataStructure, 4, 4, dimZ, std::vector<TestType>(16 * dimZ, value));
  const SmoothFilterType filter;
  const Arguments args = MakeSmoothingArguments(inputPath, {1.0, 1.0, 1.0});
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  REQUIRE(preflight.output_actions.value().actions.size() == 1);
  const auto* actionPtr = dynamic_cast<const CreateArrayAction*>(preflight.output_actions.value().actions.front().get());
  REQUIRE(actionPtr != nullptr);
  REQUIRE(actionPtr->path() == inputPath.replaceName("Output"));
  REQUIRE(actionPtr->type() == GetDataType<TestType>());
  REQUIRE(actionPtr->dims() == ShapeType{dimZ, 4, 4});
  REQUIRE(actionPtr->componentDims() == ShapeType{1});
  const auto executed = algorithmScope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executed.result);
  REQUIRE(executed.result.warnings().size() == (clips ? 1 : 0));
  REQUIRE(CountSmoothingWarning(executed.result, -23635) == (clips ? 1 : 0));
  if(clips)
  {
    const auto& message = executed.result.warnings().front().message;
    REQUIRE(message.find(fmt::format("clipped {} finite values", 16 * dimZ)) != std::string::npos);
    REQUIRE(message.find(inputPath.replaceName("Output").toString()) != std::string::npos);
    REQUIRE(message.find(DataTypeToString(GetDataType<TestType>()).view()) != std::string::npos);
  }
  const DataPath outputPath = inputPath.replaceName("Output");
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(outputPath));
  const auto& output = dataStructure.getDataRefAs<IDataArray>(outputPath);
  REQUIRE(output.getDataType() == GetDataType<TestType>());
  REQUIRE(output.getTupleShape() == ShapeType{dimZ, 4, 4});
  REQUIRE(output.getComponentShape() == ShapeType{1});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<DataArray<TestType>>(outputPath));
  const auto& values = dataStructure.getDataRefAs<DataArray<TestType>>(outputPath).getDataStoreRef();
  for(usize index = 0; index < values.getSize(); ++index)
  {
    REQUIRE(values.getValue(index) == value);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: float64 output retains float32 interpass precision", "[NXImageProcessing][Issue1874][SmoothingRecursiveGaussianImageFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope algorithmScope(scenario);
  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<float64>(dataStructure, 4, 4, 1, std::vector<float64>(16, 16777216.25));
  const SmoothFilterType filter;
  const auto result = algorithmScope.executeFilter(filter, dataStructure, MakeSmoothingArguments(inputPath, {1.0, 1.0, 0.0}));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const DataPath outputPath = inputPath.replaceName("Output");
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(outputPath));
  REQUIRE(dataStructure.getDataRefAs<IDataArray>(outputPath).getDataType() == DataType::float64);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float64ArrayType>(outputPath));
  const auto& values = dataStructure.getDataRefAs<Float64ArrayType>(outputPath).getDataStoreRef();
  // Unit DC gain preserves the constant until the required Float32 materialization rounds it to 2^24.
  for(usize index = 0; index < values.getSize(); ++index)
  {
    REQUIRE(values.getValue(index) == 16777216.0);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: direct and buffered terminal conversion follow literal expectations",
          "[NXImageProcessing][Issue1874][SmoothingRecursiveGaussianImageFilter]")
{
  const bool buffered = GENERATE(false, true);
  const std::array<float32, 6> input{93.75F, 127.75F, 128.0F, -128.75F, -129.0F, -93.75F};
  const std::array<int8, 6> expected{93, 127, 127, -128, -128, -93};
  const usize fixture = GENERATE(usize{0}, usize{1}, usize{2}, usize{3}, usize{4}, usize{5});
  const DataStore<float32> source(ShapeType{1}, ShapeType{1}, input.at(fixture));
  DataStore<int8> output(ShapeType{1}, ShapeType{1}, int8{0});
  image_processing::detail::PointwiseExecutionOptions options;
  options.force_buffered = buffered;
  options.target_scratch_bytes = 5;
  const std::atomic_bool shouldCancel{false};
  const Result<> result = image_processing::CastFloat32StoreTo<int8>(source, output, shouldCancel, image_processing::detail::ReportSmoothingGaussianConversion<int8>, options);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE(CountSmoothingWarning(result, -23635) == (fixture == 2 || fixture == 4 ? 1 : 0));
  REQUIRE(output.getValue(0) == expected.at(fixture));
}

TEMPLATE_TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: floating terminal values retain nonfinite behavior",
                   "[NXImageProcessing][Issue1874][SmoothingRecursiveGaussianImageFilter]", float32, float64)
{
  const bool buffered = GENERATE(false, true);
  DataStore<float32> source(ShapeType{4}, ShapeType{1}, 93.75F);
  source.setValue(1, std::numeric_limits<float32>::infinity());
  source.setValue(2, -std::numeric_limits<float32>::infinity());
  source.setValue(3, std::numeric_limits<float32>::quiet_NaN());
  DataStore<TestType> output(ShapeType{4}, ShapeType{1}, TestType{0});
  image_processing::detail::PointwiseExecutionOptions options;
  options.force_buffered = buffered;
  options.target_scratch_bytes = 5;
  const std::atomic_bool shouldCancel{false};
  const Result<> result = image_processing::CastFloat32StoreTo<TestType>(source, output, shouldCancel, image_processing::detail::ReportSmoothingGaussianConversion<TestType>, options);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE(result.warnings().empty());
  REQUIRE(output.getValue(0) == TestType{93.75});
  REQUIRE(std::isinf(output.getValue(1)));
  REQUIRE(output.getValue(1) > TestType{0});
  REQUIRE(std::isinf(output.getValue(2)));
  REQUIRE(output.getValue(2) < TestType{0});
  REQUIRE(std::isnan(output.getValue(3)));
}

TEMPLATE_TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: terminal nonfinite integer errors and binary64 boundaries",
                   "[NXImageProcessing][Issue1874][SmoothingRecursiveGaussianImageFilter]", int32, int64)
{
  const bool buffered = GENERATE(false, true);
  const bool nonfinite = GENERATE(false, true);
  const float32 invalidValue = GENERATE(std::numeric_limits<float32>::infinity(), -std::numeric_limits<float32>::infinity(), std::numeric_limits<float32>::quiet_NaN());
  const float32 upper = std::is_same_v<TestType, int32> ? 2147483648.0F : 9223372036854775808.0F;
  DataStore<float32> source(ShapeType{2}, ShapeType{1}, upper);
  source.setValue(1, nonfinite ? invalidValue : -upper);
  DataStore<TestType> output(ShapeType{2}, ShapeType{1}, TestType{0});
  image_processing::detail::PointwiseExecutionOptions options;
  options.force_buffered = buffered;
  options.target_scratch_bytes = 1;
  const std::atomic_bool shouldCancel{false};
  const Result<> result = image_processing::CastFloat32StoreTo<TestType>(source, output, shouldCancel, image_processing::detail::ReportSmoothingGaussianConversion<TestType>, options);
  REQUIRE(CountSmoothingWarning(result, -23635) == 1);
  if(nonfinite)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -23634);
    REQUIRE(result.errors().front().message.find("index 1") != std::string::npos);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(output.getValue(0) == std::numeric_limits<TestType>::max());
    REQUIRE(output.getValue(1) == std::numeric_limits<TestType>::lowest());
  }
}

TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: resident conversion counts sparse results across worker blocks",
          "[NXImageProcessing][Issue1874][SmoothingRecursiveGaussianImageFilter]")
{
  constexpr usize k_ValueCount = 8192;
  constexpr int8 k_Sentinel = -77;
  DataStore<float32> source(ShapeType{k_ValueCount}, ShapeType{1}, 9.0F);
  for(const usize index : {usize{3}, usize{4100}, usize{8120}})
  {
    source.setValue(index, std::numeric_limits<float32>::infinity());
  }
  source.setValue(12, 128.0F);
  source.setValue(6000, -132.0F);
  DataStore<int8> output(ShapeType{k_ValueCount}, ShapeType{1}, k_Sentinel);
  const std::atomic_bool shouldCancel{false};
  const auto result = image_processing::CastFloat32StoreTo<int8>(source, output, shouldCancel, image_processing::detail::ReportSmoothingGaussianConversion<int8>);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == 1);
  REQUIRE(result.errors().front().code == -23634);
  REQUIRE(result.errors().front().message.find("3 nonfinite values") != std::string::npos);
  REQUIRE(result.errors().front().message.find("index") == std::string::npos);
  REQUIRE(result.warnings().size() == 1);
  REQUIRE(result.warnings().front().code == -23635);
  REQUIRE(result.warnings().front().message.find("clipped 2 finite values") != std::string::npos);
  REQUIRE(output.getValue(3) == k_Sentinel);
  REQUIRE(output.getValue(4100) == k_Sentinel);
  REQUIRE(output.getValue(8120) == k_Sentinel);
  REQUIRE(output.getValue(2000) == 9);
  REQUIRE(output.getValue(6000) == -128);
}

TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: sparse nonfinite outputs skip failed batches and preserve successful writes",
          "[NXImageProcessing][Issue1874][SmoothingRecursiveGaussianImageFilter]")
{
  constexpr usize k_ValueCount = 20;
  constexpr int8 k_Sentinel = -77;
  const bool interrupted = GENERATE(false, true);
  SmoothingTransferStore<float32> source(k_ValueCount, 9.0F, {.read_at = interrupted ? usize{5} : usize{0}});
  source.setValue(4, 129.0F);
  source.setValue(5, std::numeric_limits<float32>::quiet_NaN());
  source.setValue(6, std::numeric_limits<float32>::infinity());
  source.setValue(12, -std::numeric_limits<float32>::infinity());
  source.setValue(14, -131.0F);
  SmoothingTransferStore<int8> output(k_ValueCount, k_Sentinel);
  image_processing::detail::PointwiseExecutionOptions options;
  options.force_buffered = true;
  options.target_scratch_bytes = 4 * (sizeof(float32) + sizeof(int8));
  const std::atomic_bool shouldCancel{false};
  const auto result = image_processing::CastFloat32StoreTo<int8>(source, output, shouldCancel, image_processing::detail::ReportSmoothingGaussianConversion<int8>, options);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == (interrupted ? 2 : 1));
  if(interrupted)
  {
    REQUIRE(result.errors().front().code == -23690);
  }
  const auto& error = result.errors().back();
  REQUIRE(error.code == -23634);
  REQUIRE(error.message.find("3 nonfinite values") != std::string::npos);
  REQUIRE(error.message.find("index") == std::string::npos);
  REQUIRE((error.message.find("Partial") != std::string::npos) == interrupted);
  REQUIRE(CountSmoothingWarning(result, -23635) == 1);
  const auto clipped = std::ranges::find(result.warnings(), -23635, &Warning::code);
  REQUIRE(clipped->message.find("clipped 2 finite values") != std::string::npos);
  REQUIRE((clipped->message.find("Partial") != std::string::npos) == interrupted);
  REQUIRE(CountSmoothingWarning(result, -23693) == (interrupted ? 2 : 3));
  for(usize index = 0; index < k_ValueCount; ++index)
  {
    const usize batch = index / 4;
    const bool written = batch == 0 || batch == 2 || (batch == 4 && !interrupted);
    REQUIRE(output.getValue(index) == (written ? 9 : k_Sentinel));
  }
}

TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: clipping warning survives later transfer failure and cancellation",
          "[NXImageProcessing][Issue1874][SmoothingRecursiveGaussianImageFilter]")
{
  const usize outcome = GENERATE(usize{0}, usize{1}, usize{2});
  std::atomic_bool shouldCancel{false};
  const SmoothingTransferStore<float32> source(8, 128.0F, {.read_at = outcome == 0 ? usize{2} : usize{0}});
  SmoothingTransferStore<int8> output(8, int8{0}, {.write_at = outcome == 1 ? usize{2} : usize{0}, .cancel_on_write_ptr = outcome == 2 ? &shouldCancel : nullptr});
  image_processing::detail::PointwiseExecutionOptions options;
  options.force_buffered = true;
  options.target_scratch_bytes = 5;
  const Result<> result = image_processing::CastFloat32StoreTo<int8>(source, output, shouldCancel, image_processing::detail::ReportSmoothingGaussianConversion<int8>, options);
  REQUIRE(CountSmoothingWarning(result, -23635) == 1);
  REQUIRE(result.warnings().size() == (outcome == 1 ? 4 : 3));
  REQUIRE(result.warnings()[0].code == -23692);
  REQUIRE(result.warnings()[1].code == -23693);
  if(outcome == 1)
  {
    REQUIRE(result.warnings()[2].code == -23692);
  }
  REQUIRE(result.warnings().back().code == -23635);
  using RangesType = std::vector<std::pair<usize, usize>>;
  const RangesType first{{0, 1}};
  const RangesType firstTwo{{0, 1}, {1, 1}};
  REQUIRE(source.readRanges() == (outcome == 2 ? first : firstTwo));
  REQUIRE(output.writeRanges() == (outcome == 1 ? firstTwo : first));
  REQUIRE(output.getValue(0) == 127);
  for(usize index = 1; index < output.getSize(); ++index)
  {
    REQUIRE(output.getValue(index) == 0);
  }
  const auto clipped = std::ranges::find(result.warnings(), -23635, &Warning::code);
  REQUIRE(clipped->message.find(outcome == 1 ? "clipped 2 finite values" : "clipped 1 finite value") != std::string::npos);
  REQUIRE(clipped->message.find("Partial") != std::string::npos);
  if(outcome < 2)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == (outcome == 0 ? -23690 : -23691));
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(shouldCancel.load());
  }
}

TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: public cancellation retains the input warning and any transfer failure",
          "[NXImageProcessing][SmoothingRecursiveGaussianImageFilter]")
{
  // A forced plane uses the bulk API even when its input wraps resident data. The read range proves the callback ran.
  unit_test::AlgorithmTestScope scope(unit_test::AlgorithmTestScenario::OutOfCoreAlgorithmOnInMemoryStore);
  const bool failRead = GENERATE(false, true);
  DataStructure dataStructure;
  const DataPath input = rt::BuildImageFromPattern<float32>(dataStructure, 4, 4, 1, std::vector<float32>(16, 7.0F));
  std::atomic_bool shouldCancel{false};
  auto storePtr = std::make_shared<SmoothingTransferStore<float32>>(ShapeType{1, 4, 4}, 7.0F, SmoothingTransferFaults{.read_at = failRead ? usize{1} : usize{0}, .cancel_on_read_ptr = &shouldCancel});
  const auto installed = dataStructure.getDataRefAs<Float32ArrayType>(input).setDataStore(storePtr);
  SIMPLNX_RESULT_REQUIRE_VALID(installed);
  const SmoothFilterType filter;
  const auto args = MakeSmoothingArguments(input, {1.0, 1.0, 1.0});
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto result = scope.executeFilter(filter, dataStructure, args, nullptr, IFilter::MessageHandler{}, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(shouldCancel.load());
  REQUIRE(storePtr->readRanges() == std::vector<std::pair<usize, usize>>{{0, 16}});
  REQUIRE(result.result.errors().size() == 1);
  REQUIRE(result.result.errors().front().code == (failRead ? -23690 : -1));
  REQUIRE(result.result.warnings().size() == 1);
  REQUIRE(result.result.warnings().front().code == -23692);
  if(failRead)
  {
    const auto& message = result.result.errors().front().message;
    REQUIRE(message.find(input.toString()) != std::string::npos);
    REQUIRE(message.find("read") != std::string::npos);
    REQUIRE(message.find(input.replaceName("Output").toString()) == std::string::npos);
  }
}

TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: failing output transfer names the requested destination", "[NXImageProcessing][SmoothingRecursiveGaussianImageFilter]")
{
  unit_test::AlgorithmTestScope scope(unit_test::AlgorithmTestScenario::OutOfCoreAlgorithmOnInMemoryStore);
  DataStructure dataStructure;
  const DataPath input = rt::BuildImageFromPattern<float32>(dataStructure, 4, 4, 1, std::vector<float32>(16, 7.0F));
  const DataPath output = input.replaceName("Blur Output");
  const auto inputStorePtr = std::make_shared<SmoothingTransferStore<float32>>(ShapeType{1, 4, 4}, 7.0F);
  const auto installed = dataStructure.getDataRefAs<Float32ArrayType>(input).setDataStore(inputStorePtr);
  SIMPLNX_RESULT_REQUIRE_VALID(installed);
  const auto outputStorePtr = std::make_shared<SmoothingTransferStore<float32>>(ShapeType{1, 4, 4}, -3.0F, SmoothingTransferFaults{.write_at = 1});
  REQUIRE(Float32ArrayType::Create(dataStructure, output.getTargetName(), outputStorePtr, dataStructure.getDataRefAs<AttributeMatrix>(output.getParent()).getId()) != nullptr);
  const auto result =
      scope.execute([&] { return image_processing::ExecuteSmoothingRecursiveGaussianImageFilter(dataStructure, input.getParent().getParent(), input, output, {1, 1, 1}, false, false, {}); });
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(inputStorePtr->readRanges() == std::vector<std::pair<usize, usize>>{{0, 16}});
  REQUIRE(outputStorePtr->writeRanges() == std::vector<std::pair<usize, usize>>{{0, 16}});
  REQUIRE(result.errors().size() == 1);
  REQUIRE(result.errors().front().code == -23691);
  REQUIRE(result.errors().front().message.find(output.toString()) != std::string::npos);
  REQUIRE(result.errors().front().message.find("writ") != std::string::npos);
  REQUIRE(result.errors().front().message.find(input.toString()) == std::string::npos);
  REQUIRE(result.warnings().size() == 1);
  REQUIRE(result.warnings().front().code == -23692);
  REQUIRE(ReadArray<float32>(dataStructure, output) == std::vector<float32>(16, -3.0F));
}

TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: derivative executors return completed warnings on cancellation",
          "[NXImageProcessing][SmoothingRecursiveGaussianImageFilter][GaussianDerivativeCancellation]")
{
  const bool laplacian = GENERATE(false, true);
  CAPTURE(laplacian);
  const auto appPtr = Application::GetOrCreateInstance();
  REQUIRE(appPtr != nullptr);
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const ForceOocAlgorithmGuard planeRoute(true);
  DataStructure dataStructure;
  const DataPath input = rt::BuildImageFromPattern<float32>(dataStructure, 4, 4, 1, std::vector<float32>(16, 7.0F));
  const DataPath output = input.replaceName("Derivative");
  const CreateArrayAction action(DataType::float32, ShapeType{1, 4, 4}, ShapeType{1}, output);
  const auto created = action.apply(dataStructure, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  std::atomic_bool shouldCancel{false};
  auto inputStorePtr = std::make_shared<SmoothingTransferStore<float32>>(ShapeType{1, 4, 4}, 7.0F, SmoothingTransferFaults{.cancel_on_read_ptr = &shouldCancel});
  const auto attach = dataStructure.getDataRefAs<Float32ArrayType>(input).setDataStore(inputStorePtr);
  SIMPLNX_RESULT_REQUIRE_VALID(attach);
  const auto executePtr = laplacian ? image_processing::ExecuteLaplacianRecursiveGaussianImageFilter : image_processing::ExecuteGradientMagnitudeRecursiveGaussianImageFilter;
  const auto result = executePtr(dataStructure, input.getParent().getParent(), input, output, 1.0, false, shouldCancel, {});
  CHECK(shouldCancel.load());
  CHECK(inputStorePtr->readRanges() == std::vector<std::pair<usize, usize>>{{0, 16}});
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE(result.warnings().size() == 1);
  CHECK(result.warnings().front().code == -23692);
}

TEMPLATE_TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: recursive derivative siblings preserve plane warnings and zero DC response",
                   "[NXImageProcessing][SmoothingRecursiveGaussianImageFilter][RecursiveGaussianEngine]", GradientMagnitudeRecursiveGaussianImageFilter, LaplacianRecursiveGaussianImageFilter)
{
  unit_test::AlgorithmTestScope scope(unit_test::AlgorithmTestScenario::OutOfCoreAlgorithmOnInMemoryStore);
  DataStructure dataStructure;
  const DataPath input = rt::BuildImageFromPattern<float32>(dataStructure, 4, 4, 1, std::vector<float32>(16, 7.0F));
  const auto inputStorePtr = std::make_shared<SmoothingTransferStore<float32>>(ShapeType{1, 4, 4}, 7.0F);
  const auto installed = dataStructure.getDataRefAs<Float32ArrayType>(input).setDataStore(inputStorePtr);
  SIMPLNX_RESULT_REQUIRE_VALID(installed);
  const TestType filter;
  const auto args = image_integration::ImageArguments(filter, input, "Derivative");
  const auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(inputStorePtr->readRanges() == std::vector<std::pair<usize, usize>>{{0, 16}, {0, 16}});
  REQUIRE(result.result.warnings().size() == 2);
  REQUIRE(CountSmoothingWarning(result.result, -23692) == 2);
  for(float32 value : ReadArray<float32>(dataStructure, input.replaceName("Derivative")))
  {
    REQUIRE(value == Approx(0.0F).margin(1e-5));
  }
}

TEST_CASE("NXImageProcessing::SmoothingRecursiveGaussianImageFilter: resident integration feeds quantitative gradient",
          "[NXImageProcessing][ImageFilterIntegration][Issue1874][SmoothingRecursiveGaussianImageFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  const bool step = GENERATE(false, true);
  CAPTURE(step, scenario);
  const auto original = image_integration::MakeSmoothingSignal(step);
  DataStructure dataStructure;
  const auto input = recon_test::BuildImageFromPattern<float32>(dataStructure, 16, 4, 1, original);
  image_integration::SetGeometry(dataStructure);
  REQUIRE(image_integration::Read<float32>(dataStructure, input, {1, 4, 16}, scope) == original);
  const SmoothingRecursiveGaussianImageFilter filter;
  auto args = image_integration::ImageArguments(filter, input, "Smoothed");
  args.insertOrAssign(SmoothingRecursiveGaussianImageFilter::k_Sigma_Key, std::make_any<std::vector<float64>>(std::vector<float64>{1, 1, 1}));
  args.insertOrAssign(SmoothingRecursiveGaussianImageFilter::k_NormalizeAcrossScale_Key, std::make_any<bool>(false));
  image_integration::Execute(filter, dataStructure, args, scope);
  const auto smoothed = input.replaceName("Smoothed");
  const auto values = image_integration::Read<float32>(dataStructure, smoothed, {1, 4, 16}, scope);
  const GradientMagnitudeImageFilter gradient;
  args = image_integration::ImageArguments(gradient, smoothed, "Gradient");
  args.insertOrAssign(GradientMagnitudeImageFilter::k_UseImageSpacing_Key, std::make_any<bool>(true));
  image_integration::Execute(gradient, dataStructure, args, scope);
  const auto edges = image_integration::Read<float32>(dataStructure, input.replaceName("Gradient"), {1, 4, 16}, scope);
  image_integration::CheckSmoothingGradient(step, values, edges);
  REQUIRE(image_integration::Read<float32>(dataStructure, smoothed, {1, 4, 16}, scope) == values);
  REQUIRE(image_integration::Read<float32>(dataStructure, input, {1, 4, 16}, scope) == original);
  image_integration::CheckGeometry(dataStructure, {16, 4, 1});
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

// NOLINTEND(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while)
