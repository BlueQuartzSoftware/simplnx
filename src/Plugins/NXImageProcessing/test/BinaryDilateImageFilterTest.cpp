#include "MorphologyFilterTestUtils.hpp"

#include "NXImageProcessing/Filters/BinaryDilateImageFilter.hpp"

#include "simplnx/Filter/IParameter.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>

using namespace nx::core;

// -----------------------------------------------------------------------------
// (1) Binary-input contract: the façade emits a strictly {fg, bg} image and therefore REJECTS a non-binary
//     input at execute. BuildMorphologyImage fills values in [0,199], so with fg=1/bg=0 many voxels are neither
//     foreground nor background: preflight passes (fg/bg are in range) but execute must fail with the
//     k_NonBinaryInput safeguard code. MorphologyEngineTest covers Annulus and zero-radius kernel correctness
//     across all four kernels.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryDilateImageFilter: Rejects non-binary input at execute", "[NXImageProcessing][BinaryDilateImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  DataStructure dataStructure;
  const DataPath inputPath = morph_test::BuildMorphologyImage<uint8>(dataStructure, 8, 8, 8); // values in [0,199] -> NOT binary
  constexpr uint8 k_Fg = 1;
  constexpr uint8 k_Bg = 0;
  const AbstractDataStore<uint8>* inputStorePtr = nullptr;
  REQUIRE_NOTHROW(inputStorePtr = &dataStructure.getDataRefAs<DataArray<uint8>>(inputPath).getDataStoreRef());
  REQUIRE(inputStorePtr != nullptr);
  usize expectedIndex = 0;
  uint8 expectedValue = 0;
  for(usize i = 0; i < inputStorePtr->getSize(); ++i)
  {
    const uint8 value = inputStorePtr->getValue(i);
    if(value != k_Bg && value != k_Fg)
    {
      expectedIndex = i;
      expectedValue = value;
      break;
    }
  }

  BinaryDilateImageFilter filter;
  Arguments args;
  args.insertOrAssign(BinaryDilateImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(BinaryDilateImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(BinaryDilateImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  args.insertOrAssign(BinaryDilateImageFilter::k_KernelType_Key, std::make_any<ChoicesParameter::ValueType>(static_cast<ChoicesParameter::ValueType>(morph_test::KernelType::Ball)));
  args.insertOrAssign(BinaryDilateImageFilter::k_KernelRadius_Key, std::make_any<VectorUInt32ParameterType::ValueType>(std::vector<uint32>{1, 1, 1}));
  args.insertOrAssign(BinaryDilateImageFilter::k_ForegroundValue_Key, std::make_any<float64>(static_cast<float64>(k_Fg)));
  args.insertOrAssign(BinaryDilateImageFilter::k_BackgroundValue_Key, std::make_any<float64>(static_cast<float64>(k_Bg)));
  args.insertOrAssign(BinaryDilateImageFilter::k_BoundaryToForeground_Key, std::make_any<bool>(false));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions); // fg/bg are in range -> preflight is clean
  auto executeResult = filter.execute(dataStructure, args);
  REQUIRE(executeResult.result.invalid()); // non-binary input rejected at execute
  REQUIRE_FALSE(executeResult.result.errors().empty());
  REQUIRE(executeResult.result.errors()[0].code == image_processing::k_NonBinaryInput);
  const std::string expectedMessage =
      fmt::format("Binary morphology requires a binary image containing only the foreground ({}) or background ({}) value, but input array '{}' contains the value {} at index {}. Threshold or "
                  "relabel the input first.",
                  static_cast<int64>(k_Fg), static_cast<int64>(k_Bg), inputPath.toString(), static_cast<int64>(expectedValue), expectedIndex);
  REQUIRE(executeResult.result.errors()[0].message == expectedMessage);
}

// -----------------------------------------------------------------------------
// (1b) Degenerate empty structuring element (Annulus r{0,0,0}) on a binary input must pass the input through
//      unchanged (the passthrough copies the input verbatim), exercising the binary engine's offsets.empty()
//      branch at the filter level.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryDilateImageFilter: Empty-SE passthrough (Annulus r{0,0,0})", "[NXImageProcessing][BinaryDilateImageFilter]")
{
  const auto buildBinary = [](DataStructure& dataStructure, usize dx, usize dy, usize dz) { return morph_test::BuildBinaryLabelImage<uint8>(dataStructure, dx, dy, dz, uint8{41}, uint8{0}); };
  morph_test::RunMorphologyEmptySEPassthrough<BinaryDilateImageFilter, uint8>(buildBinary, 12, 12, 12, morph_test::BinaryKernelParamSetter<BinaryDilateImageFilter>(41.0, 0.0, false));
}

// -----------------------------------------------------------------------------
// (2) Both-algorithm-paths computed-expected. The binary morphology façade routes through ApplyBinaryMorphology's
//     DispatchAlgorithm, so the AlgorithmTestScope runs the filter under BOTH the in-core moving fg-count Direct
//     path and the out-of-core Scanline path on in-memory stores (selected by SIMPLNX_TEST_ALGORITHM_PATH). The
//     test compares the output with the independent fgCount oracle computed over the actual input. Real-disk
//     out-of-core coverage is retired to the generic SimplnxOoc store tests.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryDilateImageFilter: Computed-expected (both algorithm paths)", "[NXImageProcessing][BinaryDilateImageFilter]")
{
  unit_test::LoadPlugins();
  // Test both algorithm paths on in-memory stores; controlled by CMake SIMPLNX_TEST_ALGORITHM_PATH.
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  constexpr usize k_D = 32;
  constexpr uint8 k_Fg = 1;
  constexpr uint8 k_Bg = 0;
  constexpr bool k_B2f = false;
  const std::array<int32, 3> radius = {2, 1, 1};
  const auto kernelType = morph_test::KernelType::Box;

  DataStructure dataStructure;
  const DataPath inputPath = morph_test::BuildBinaryPatternImage<uint8>(dataStructure, k_D, k_Fg, k_Bg);
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(inputPath));

  BinaryDilateImageFilter filter;
  Arguments args;
  args.insertOrAssign(BinaryDilateImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(BinaryDilateImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(BinaryDilateImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  args.insertOrAssign(BinaryDilateImageFilter::k_KernelType_Key, std::make_any<ChoicesParameter::ValueType>(static_cast<ChoicesParameter::ValueType>(kernelType)));
  args.insertOrAssign(BinaryDilateImageFilter::k_KernelRadius_Key,
                      std::make_any<VectorUInt32ParameterType::ValueType>(std::vector<uint32>{static_cast<uint32>(radius[0]), static_cast<uint32>(radius[1]), static_cast<uint32>(radius[2])}));
  args.insertOrAssign(BinaryDilateImageFilter::k_ForegroundValue_Key, std::make_any<float64>(static_cast<float64>(k_Fg)));
  args.insertOrAssign(BinaryDilateImageFilter::k_BackgroundValue_Key, std::make_any<float64>(static_cast<float64>(k_Bg)));
  args.insertOrAssign(BinaryDilateImageFilter::k_BoundaryToForeground_Key, std::make_any<bool>(k_B2f));

  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  auto& outArray = dataStructure.getDataRefAs<DataArray<uint8>>(outputPath);
  scope.requireExpectedStore(outArray);
  const auto& outStore = outArray.getDataStoreRef();
  const usize numSlots = k_D * k_D * k_D;
  REQUIRE(outStore.getSize() == numSlots);

  // Stream the ACTUAL input into memory (bulk) and compute the independent fgCount oracle over it -- structurally
  // independent of the engine's slab streaming / moving accumulator.
  constexpr usize k_ChunkValues = 65536;
  std::vector<uint8> input(numSlots);
  const auto& inStore = dataStructure.getDataRefAs<DataArray<uint8>>(inputPath).getDataStoreRef();
  for(usize start = 0; start < numSlots; start += k_ChunkValues)
  {
    const usize count = std::min(k_ChunkValues, numSlots - start);
    Result<> r = inStore.copyIntoBuffer(start, nonstd::span<uint8>(input.data() + start, count));
    SIMPLNX_RESULT_REQUIRE_VALID(r);
  }
  const morph_test::StructuringElement se = morph_test::MakeStructuringElement(kernelType, radius);
  const std::vector<uint8> expected = morph_test::BinaryMorphologyFgOracle<uint8>(input, k_D, k_D, k_D, se, image_processing::MorphOp::Dilate, k_Fg, k_Bg, k_B2f);

  // Stream the output in bounded chunks and compare (avoids per-element OOC access and per-voxel assertions).
  auto buffer = std::make_unique<uint8[]>(k_ChunkValues);
  bool allMatch = true;
  usize badSlot = 0;
  for(usize start = 0; start < numSlots && allMatch; start += k_ChunkValues)
  {
    const usize count = std::min(k_ChunkValues, numSlots - start);
    Result<> copyResult = outStore.copyIntoBuffer(start, nonstd::span<uint8>(buffer.get(), count));
    SIMPLNX_RESULT_REQUIRE_VALID(copyResult);
    for(usize i = 0; i < count; ++i)
    {
      if(buffer[i] != expected[start + i])
      {
        allMatch = false;
        badSlot = start + i;
        break;
      }
    }
  }
  if(!allMatch)
  {
    UNSCOPED_INFO("slot=" << badSlot << " got=" << static_cast<int>(buffer[badSlot % k_ChunkValues]) << " expected=" << static_cast<int>(expected[badSlot]));
  }
  REQUIRE(allMatch);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

// -----------------------------------------------------------------------------
// (3) Preflight guard: the Float64 foreground/background parameters are cast to the (integer) input element
//     type; a non-finite or out-of-range value would be an undefined conversion, so the filter must reject it
//     at preflight. In-range integer values must still preflight cleanly.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryDilateImageFilter: Preflight rejects non-finite / out-of-range fg/bg for integer input", "[NXImageProcessing][BinaryDilateImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  DataStructure dataStructure;
  const DataPath inputPath = morph_test::BuildMorphologyImage<uint8>(dataStructure, 8, 8, 8); // uint8 input, range [0, 255]

  const auto makeArgs = [&](float64 fg, float64 bg) {
    Arguments args;
    args.insertOrAssign(BinaryDilateImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
    args.insertOrAssign(BinaryDilateImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(BinaryDilateImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(BinaryDilateImageFilter::k_KernelType_Key, std::make_any<ChoicesParameter::ValueType>(static_cast<ChoicesParameter::ValueType>(morph_test::KernelType::Ball)));
    args.insertOrAssign(BinaryDilateImageFilter::k_KernelRadius_Key, std::make_any<VectorUInt32ParameterType::ValueType>(std::vector<uint32>{1, 1, 1}));
    args.insertOrAssign(BinaryDilateImageFilter::k_ForegroundValue_Key, std::make_any<float64>(fg));
    args.insertOrAssign(BinaryDilateImageFilter::k_BackgroundValue_Key, std::make_any<float64>(bg));
    args.insertOrAssign(BinaryDilateImageFilter::k_BoundaryToForeground_Key, std::make_any<bool>(false));
    return args;
  };

  BinaryDilateImageFilter filter;

  // Foreground out of uint8 range (255 max) -> undefined cast -> preflight error.
  REQUIRE_FALSE(filter.preflight(dataStructure, makeArgs(99999.0, 0.0)).output_actions.valid());
  // Background out of range on the negative side -> preflight error.
  REQUIRE_FALSE(filter.preflight(dataStructure, makeArgs(1.0, -5.0)).output_actions.valid());
  // Non-finite (NaN) foreground -> preflight error.
  REQUIRE_FALSE(filter.preflight(dataStructure, makeArgs(std::numeric_limits<float64>::quiet_NaN(), 0.0)).output_actions.valid());
  // Non-finite (Inf) background -> preflight error.
  REQUIRE_FALSE(filter.preflight(dataStructure, makeArgs(1.0, std::numeric_limits<float64>::infinity())).output_actions.valid());
  // In-range integer values still preflight cleanly.
  auto preflightResult = filter.preflight(dataStructure, makeArgs(5.0, 0.0));
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
}

// -----------------------------------------------------------------------------
// (4) ITK-sourced real-image md5 golden. The ITK BinaryDilate test uses STAPLE1.png, but STAPLE1 is a 195-value
//     grayscale image (verified). This filter requires a strictly-{foreground, background} input and rejects
//     STAPLE1 at execute (k_NonBinaryInput), so STAPLE1 has no faithful analogue here (see the "Rejects
//     non-binary input at execute" test above). WhiteDots.png IS strictly binary (verified: only values {0, 255}),
//     so it satisfies the binary-input contract with fg=255/bg=0. Ball radius {1,1,1}, BoundaryToForeground=false
//     (the dilation default). The test compares our output md5 with the committed hash.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryDilateImageFilter: ITK real-image golden (WhiteDots)", "[NXImageProcessing][ItkGolden][BinaryDilateImageFilter]")
{
  morph_test::RunMorphologyMd5ItkGolden<BinaryDilateImageFilter>("WhiteDots.png", "dedb03952abb8a3a5f198c8c1a32a1d4", static_cast<uint64>(morph_test::KernelType::Ball), {1, 1, 1},
                                                                 morph_test::BinaryKernelParamSetter<BinaryDilateImageFilter>(255.0, 0.0, /*boundaryToForeground=*/false));
}

// -----------------------------------------------------------------------------
// The input selection requires a scalar component shape.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryDilateImageFilter: Preflight rejects non-scalar (multi-component) input", "[NXImageProcessing][BinaryDilateImageFilter]")
{
  morph_test::RequirePreflightRejectsNonScalar<BinaryDilateImageFilter, uint8>(filter_parameter::constants::k_ValidateTupleShapeValue,
                                                                               morph_test::BinaryKernelParamSetter<BinaryDilateImageFilter>(1.0, 0.0, /*boundaryToForeground=*/false));
}

TEST_CASE("NXImageProcessing::BinaryDilateImageFilter: Kernel Radius representability", "[NXImageProcessing][BinaryDilateImageFilter]")
{
  morph_test::RequireKernelRadiusPreflight<BinaryDilateImageFilter>();
}

TEST_CASE("NXImageProcessing::BinaryDilateImageFilter: Ordinary Kernel Radius control", "[NXImageProcessing][BinaryDilateImageFilter]")
{
  morph_test::RequireOrdinaryKernelRadius<BinaryDilateImageFilter>({5, 5, 5});
}
