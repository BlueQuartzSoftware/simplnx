#include "MorphologyFilterTestUtils.hpp"
#include "UnaryFilterTestUtils.hpp"
#include "simplnx/Filter/IParameter.hpp"

#include "NXImageProcessing/Filters/GrayscaleErodeImageFilter.hpp"

#include <memory>

using namespace nx::core;

// -----------------------------------------------------------------------------
// (1) Computed-expected: an independent skip-OOB min oracle over MakeStructuringElement(...):
//     - Annulus: the filter rasterizes the real thickness-1 shell.
//     - Box r{2,1,0}: a zero-radius axis on a 3D image. The oracle documents the correct result.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::GrayscaleErodeImageFilter: Computed-expected (Annulus + Box zero-radius)", "[NXImageProcessing][GrayscaleErodeImageFilter]")
{
  using morph_test::KernelType;
  auto build = [](DataStructure& dataStructure, usize dx, usize dy, usize dz) { return morph_test::BuildMorphologyImage<float32>(dataStructure, dx, dy, dz); };
  const auto setParams = morph_test::DefaultKernelParamSetter<GrayscaleErodeImageFilter>();
  constexpr auto k_Erode = image_processing::MorphOp::Erode;

  SECTION("Annulus 3D r{1,1,1}")
  {
    morph_test::RunMorphologyComputedExpected<GrayscaleErodeImageFilter, float32>(build, 12, 12, 12, KernelType::Annulus, {1, 1, 1}, k_Erode, setParams);
  }
  SECTION("Annulus 3D r{2,2,2}")
  {
    morph_test::RunMorphologyComputedExpected<GrayscaleErodeImageFilter, float32>(build, 12, 12, 12, KernelType::Annulus, {2, 2, 2}, k_Erode, setParams);
  }
  SECTION("Annulus 3D asymmetric r{3,1,2}")
  {
    morph_test::RunMorphologyComputedExpected<GrayscaleErodeImageFilter, float32>(build, 12, 12, 12, KernelType::Annulus, {3, 1, 2}, k_Erode, setParams);
  }
  SECTION("Annulus 2D Z=1 r{2,2,0}")
  {
    morph_test::RunMorphologyComputedExpected<GrayscaleErodeImageFilter, float32>(build, 20, 16, 1, KernelType::Annulus, {2, 2, 0}, k_Erode, setParams);
  }
  SECTION("Box 3D zero-radius r{2,1,0} (legacy anchor path broken)")
  {
    morph_test::RunMorphologyComputedExpected<GrayscaleErodeImageFilter, float32>(build, 12, 12, 12, KernelType::Box, {2, 1, 0}, k_Erode, setParams);
  }
}

// -----------------------------------------------------------------------------
// (1b) Degenerate empty structuring element (Annulus r{0,0,0}) must pass the input through unchanged. First
//      user-reachable exercise of the engine's offsets.empty() passthrough branch.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::GrayscaleErodeImageFilter: Empty-SE passthrough (Annulus r{0,0,0})", "[NXImageProcessing][GrayscaleErodeImageFilter]")
{
  morph_test::RunMorphologyEmptySEPassthrough<GrayscaleErodeImageFilter, float32>(
      [](DataStructure& dataStructure, usize dx, usize dy, usize dz) { return morph_test::BuildMorphologyImage<float32>(dataStructure, dx, dy, dz); }, 12, 12, 12,
      morph_test::DefaultKernelParamSetter<GrayscaleErodeImageFilter>());
}

// -----------------------------------------------------------------------------
// (2) Both-algorithm-paths computed-expected on a ramp (value == flat index) with a Box structuring element. The
//     morphology façade routes through ApplyMorphology's DispatchAlgorithm, so the AlgorithmTestScope runs the
//     filter under BOTH the in-core moving-histogram Direct path and the out-of-core Scanline path on in-memory
//     stores (selected by SIMPLNX_TEST_ALGORITHM_PATH). The test asserts the mathematical property of a Box
//     erosion of a strictly-increasing ramp directly: the min over the (clamped) box neighborhood is attained
//     at the -radius corner. (D^3 - 1 < 2^24, so float32 represents every index exactly.) Real-disk out-of-core
//     coverage is retired to the generic SimplnxOoc store tests.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::GrayscaleErodeImageFilter: Ramp computed-expected (both algorithm paths)", "[NXImageProcessing][GrayscaleErodeImageFilter]")
{
  unit_test::LoadPlugins();
  // Test both algorithm paths on in-memory stores; controlled by CMake SIMPLNX_TEST_ALGORITHM_PATH.
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  constexpr usize k_D = 32;
  constexpr int64 k_Rx = 2;
  constexpr int64 k_Ry = 1;
  constexpr int64 k_Rz = 1;

  DataStructure dataStructure;
  const DataPath inputPath = ip_test::BuildRampImage<float32>(dataStructure, k_D, 0.0, 1.0);
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(inputPath));

  GrayscaleErodeImageFilter filter;
  Arguments args;
  args.insertOrAssign(GrayscaleErodeImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(GrayscaleErodeImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(GrayscaleErodeImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  args.insertOrAssign(GrayscaleErodeImageFilter::k_KernelType_Key, std::make_any<ChoicesParameter::ValueType>(static_cast<ChoicesParameter::ValueType>(morph_test::KernelType::Box)));
  args.insertOrAssign(GrayscaleErodeImageFilter::k_KernelRadius_Key,
                      std::make_any<VectorUInt32ParameterType::ValueType>(std::vector<uint32>{static_cast<uint32>(k_Rx), static_cast<uint32>(k_Ry), static_cast<uint32>(k_Rz)}));

  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  auto& outArray = dataStructure.getDataRefAs<DataArray<float32>>(outputPath);
  scope.requireExpectedStore(outArray);
  const auto& outStore = outArray.getDataStoreRef();
  const usize numSlots = k_D * k_D * k_D;
  REQUIRE(outStore.getSize() == numSlots);

  // Erode (min) over a Box neighborhood of a ramp (value == flat index): the min flat index in the clamped
  // box is at the -radius corner clamped to the image bounds.
  auto expectedForSlot = [&](usize s) -> float32 {
    const int64 x = static_cast<int64>(s % k_D);
    const int64 y = static_cast<int64>((s / k_D) % k_D);
    const int64 z = static_cast<int64>(s / (k_D * k_D));
    const int64 cx = std::max<int64>(x - k_Rx, 0);
    const int64 cy = std::max<int64>(y - k_Ry, 0);
    const int64 cz = std::max<int64>(z - k_Rz, 0);
    return static_cast<float32>(cz * static_cast<int64>(k_D) * static_cast<int64>(k_D) + cy * static_cast<int64>(k_D) + cx);
  };

  // Stream the output in bounded chunks (avoids per-element OOC access and per-voxel Catch2 assertions).
  constexpr usize k_ChunkValues = 65536;
  auto buffer = std::make_unique<float32[]>(k_ChunkValues);
  bool allMatch = true;
  usize badSlot = 0;
  float32 badGot = 0.0f;
  float32 badExp = 0.0f;
  for(usize start = 0; start < numSlots && allMatch; start += k_ChunkValues)
  {
    const usize count = std::min(k_ChunkValues, numSlots - start);
    Result<> copyResult = outStore.copyIntoBuffer(start, nonstd::span<float32>(buffer.get(), count));
    SIMPLNX_RESULT_REQUIRE_VALID(copyResult);
    for(usize i = 0; i < count; ++i)
    {
      if(buffer[i] != expectedForSlot(start + i))
      {
        allMatch = false;
        badSlot = start + i;
        badGot = buffer[i];
        badExp = expectedForSlot(start + i);
        break;
      }
    }
  }
  if(!allMatch)
  {
    UNSCOPED_INFO("slot=" << badSlot << " got=" << badGot << " expected=" << badExp);
  }
  REQUIRE(allMatch);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

// -----------------------------------------------------------------------------
// ITK-sourced real-image md5 golden -- duplicates ITKGrayscaleErodeImageTest.cpp(GrayscaleErode): STAPLE1.png
// (uint8), Ball radius {1,1,1}. The test compares our output md5 with the committed hash.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::GrayscaleErodeImageFilter: ITK real-image golden (GrayscaleErode)", "[NXImageProcessing][ItkGolden][GrayscaleErodeImageFilter]")
{
  morph_test::RunMorphologyMd5ItkGolden<GrayscaleErodeImageFilter>("STAPLE1.png", "cb0f49738a99f3467b575bc95a0ace44", static_cast<uint64>(morph_test::KernelType::Ball), {1, 1, 1},
                                                                   morph_test::DefaultKernelParamSetter<GrayscaleErodeImageFilter>());
}

// -----------------------------------------------------------------------------
// The input selection requires a scalar component shape.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::GrayscaleErodeImageFilter: Preflight rejects non-scalar (multi-component) input", "[NXImageProcessing][GrayscaleErodeImageFilter]")
{
  morph_test::RequirePreflightRejectsNonScalar<GrayscaleErodeImageFilter, float32>(filter_parameter::constants::k_ValidateTupleShapeValue,
                                                                                   morph_test::DefaultKernelParamSetter<GrayscaleErodeImageFilter>());
}

TEST_CASE("NXImageProcessing::GrayscaleErodeImageFilter: Kernel Radius representability", "[NXImageProcessing][GrayscaleErodeImageFilter]")
{
  morph_test::RequireKernelRadiusPreflight<GrayscaleErodeImageFilter>();
}

TEST_CASE("NXImageProcessing::GrayscaleErodeImageFilter: Ordinary Kernel Radius control", "[NXImageProcessing][GrayscaleErodeImageFilter]")
{
  morph_test::RequireOrdinaryKernelRadius<GrayscaleErodeImageFilter>({0, 0, 0});
}
