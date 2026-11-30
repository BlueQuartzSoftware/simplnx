#include "MorphologyFilterTestUtils.hpp"

#include "NXImageProcessing/Filters/BinaryMorphologicalClosingImageFilter.hpp"

#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <memory>

using namespace nx::core;

namespace
{
using ClosingFilterType = BinaryMorphologicalClosingImageFilter;

// Kernel + Foreground + Safe Border param setter for Binary Morphological Closing. Closing has no user
// Background Value (it derives its internal background from the foreground).
morph_test::KernelParamSetterType ClosingKernelParamSetter(float64 foreground, bool safeBorder)
{
  return [foreground, safeBorder](Arguments& args, uint64 kernelType, const std::vector<uint32>& radius) {
    args.insertOrAssign(ClosingFilterType::k_KernelType_Key, std::make_any<ChoicesParameter::ValueType>(static_cast<ChoicesParameter::ValueType>(kernelType)));
    args.insertOrAssign(ClosingFilterType::k_KernelRadius_Key, std::make_any<VectorUInt32ParameterType::ValueType>(radius));
    args.insertOrAssign(ClosingFilterType::k_ForegroundValue_Key, std::make_any<float64>(foreground));
    args.insertOrAssign(ClosingFilterType::k_SafeBorder_Key, std::make_any<bool>(safeBorder));
  };
}
} // namespace

// -----------------------------------------------------------------------------
// (1) Computed-expected: an independent oracle composed from the fg-count SE-gather passes
//     (closing == erode(dilate(in))). The test drives Safe Border == FALSE so the non-padded oracle applies; the
//     ITK real-image golden below covers the padded Safe Border == true convention. It validates Annulus (the
//     filter rasterizes the real thickness-1 shell) and the (Box, 3D r{2,1,0}) cell, which has a zero-radius
//     axis on a 3D image.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryMorphologicalClosingImageFilter: Computed-expected (safeBorder=false, Annulus + Box zero-radius)", "[NXImageProcessing][BinaryMorphologicalClosingImageFilter]")
{
  using morph_test::BinaryCompositeKind;
  using morph_test::KernelType;
  const auto build410 = [](DataStructure& dataStructure, usize dx, usize dy, usize dz) { return morph_test::BuildBinaryLabelImage<uint8>(dataStructure, dx, dy, dz, uint8{41}, uint8{0}); };
  const auto setParams41 = ClosingKernelParamSetter(41.0, /*safeBorder=*/false);
  constexpr auto k_Closing = BinaryCompositeKind::Closing;

  SECTION("Annulus 3D r{1,1,1}")
  {
    morph_test::RunBinaryMorphologyCompositeComputedExpected<ClosingFilterType, uint8>(build410, 12, 12, 12, KernelType::Annulus, {1, 1, 1}, k_Closing, uint8{41}, uint8{0}, setParams41);
  }
  SECTION("Annulus 3D asymmetric r{3,1,2}")
  {
    morph_test::RunBinaryMorphologyCompositeComputedExpected<ClosingFilterType, uint8>(build410, 12, 12, 12, KernelType::Annulus, {3, 1, 2}, k_Closing, uint8{41}, uint8{0}, setParams41);
  }
  SECTION("Annulus 2D Z=1 r{2,2,0}")
  {
    morph_test::RunBinaryMorphologyCompositeComputedExpected<ClosingFilterType, uint8>(build410, 20, 16, 1, KernelType::Annulus, {2, 2, 0}, k_Closing, uint8{41}, uint8{0}, setParams41);
  }
  SECTION("Box 3D zero-radius r{2,1,0} (legacy anchor path broken)")
  {
    morph_test::RunBinaryMorphologyCompositeComputedExpected<ClosingFilterType, uint8>(build410, 12, 12, 12, KernelType::Box, {2, 1, 0}, k_Closing, uint8{41}, uint8{0}, setParams41);
  }
}

// -----------------------------------------------------------------------------
// (2) Binary-input contract: the façade emits a strictly {fg, internal-bg} image and REJECTS a non-binary input
//     at execute. BuildMorphologyImage fills values in [0,199], so with fg=1 (internal bg=0) many voxels are
//     neither foreground nor background: preflight passes but execute must fail with the k_NonBinaryInput
//     safeguard code (the composite runs the safeguard exactly once on the original input).
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryMorphologicalClosingImageFilter: Rejects non-binary input at execute", "[NXImageProcessing][BinaryMorphologicalClosingImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  DataStructure dataStructure;
  const DataPath inputPath = morph_test::BuildMorphologyImage<uint8>(dataStructure, 8, 8, 8); // values in [0,199] -> NOT binary

  ClosingFilterType filter;
  Arguments args;
  args.insertOrAssign(ClosingFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(ClosingFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(ClosingFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  args.insertOrAssign(ClosingFilterType::k_KernelType_Key, std::make_any<ChoicesParameter::ValueType>(static_cast<ChoicesParameter::ValueType>(morph_test::KernelType::Ball)));
  args.insertOrAssign(ClosingFilterType::k_KernelRadius_Key, std::make_any<VectorUInt32ParameterType::ValueType>(std::vector<uint32>{1, 1, 1}));
  args.insertOrAssign(ClosingFilterType::k_ForegroundValue_Key, std::make_any<float64>(1.0));
  args.insertOrAssign(ClosingFilterType::k_SafeBorder_Key, std::make_any<bool>(true));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions); // fg is in range -> preflight is clean
  auto executeResult = filter.execute(dataStructure, args);
  REQUIRE(executeResult.result.invalid()); // non-binary input rejected at execute
  REQUIRE_FALSE(executeResult.result.errors().empty());
  REQUIRE(executeResult.result.errors()[0].code == image_processing::k_NonBinaryInput);
}

// -----------------------------------------------------------------------------
// (3) Both-algorithm-paths computed-expected (Safe Border == false). The binary composite routes through
//     ApplyBinaryMorphology's DispatchAlgorithm, so the AlgorithmTestScope runs the filter under BOTH the in-core
//     moving fg-count Direct path and the out-of-core Scanline path on in-memory stores (selected by
//     SIMPLNX_TEST_ALGORITHM_PATH). The test compares the output with the independent composite fg-count oracle
//     computed over the actual input. Real-disk out-of-core coverage is retired to the generic SimplnxOoc store
//     tests.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryMorphologicalClosingImageFilter: Computed-expected (safeBorder=false, both algorithm paths)", "[NXImageProcessing][BinaryMorphologicalClosingImageFilter]")
{
  unit_test::LoadPlugins();
  // Test both algorithm paths on in-memory stores; controlled by CMake SIMPLNX_TEST_ALGORITHM_PATH.
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  constexpr usize k_D = 32;
  constexpr uint8 k_Fg = 1;
  constexpr uint8 k_Bg = 0; // internal background for a non-zero foreground
  const std::array<int32, 3> radius = {2, 1, 1};
  const auto kernelType = morph_test::KernelType::Box;

  DataStructure dataStructure;
  const DataPath inputPath = morph_test::BuildBinaryPatternImage<uint8>(dataStructure, k_D, k_Fg, k_Bg);
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(inputPath));

  ClosingFilterType filter;
  Arguments args;
  args.insertOrAssign(ClosingFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(ClosingFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(ClosingFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  args.insertOrAssign(ClosingFilterType::k_KernelType_Key, std::make_any<ChoicesParameter::ValueType>(static_cast<ChoicesParameter::ValueType>(kernelType)));
  args.insertOrAssign(ClosingFilterType::k_KernelRadius_Key,
                      std::make_any<VectorUInt32ParameterType::ValueType>(std::vector<uint32>{static_cast<uint32>(radius[0]), static_cast<uint32>(radius[1]), static_cast<uint32>(radius[2])}));
  args.insertOrAssign(ClosingFilterType::k_ForegroundValue_Key, std::make_any<float64>(static_cast<float64>(k_Fg)));
  args.insertOrAssign(ClosingFilterType::k_SafeBorder_Key, std::make_any<bool>(false));

  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  auto& outArray = dataStructure.getDataRefAs<DataArray<uint8>>(outputPath);
  scope.requireExpectedStore(outArray);
  const auto& outStore = outArray.getDataStoreRef();
  const usize numSlots = k_D * k_D * k_D;
  REQUIRE(outStore.getSize() == numSlots);

  // Stream the ACTUAL input into memory (bulk) and compute the independent composite fg-count oracle over it.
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
  const std::vector<uint8> expected = morph_test::BinaryMorphologyCompositeFgOracle<uint8>(input, k_D, k_D, k_D, se, morph_test::BinaryCompositeKind::Closing, k_Fg, k_Bg);

  // Stream the output in bounded chunks and compare.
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
// (4) Preflight guard: the Float64 Foreground Value is cast to the (integer) input element type; a non-finite or
//     out-of-range value would be an undefined conversion, so the filter must reject it at preflight. In-range
//     integer values must still preflight cleanly.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryMorphologicalClosingImageFilter: Preflight rejects non-finite / out-of-range foreground", "[NXImageProcessing][BinaryMorphologicalClosingImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  DataStructure dataStructure;
  const DataPath inputPath = morph_test::BuildMorphologyImage<uint8>(dataStructure, 8, 8, 8); // uint8 input, range [0, 255]

  const auto makeArgs = [&](float64 fg) {
    Arguments args;
    args.insertOrAssign(ClosingFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
    args.insertOrAssign(ClosingFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(ClosingFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(ClosingFilterType::k_KernelType_Key, std::make_any<ChoicesParameter::ValueType>(static_cast<ChoicesParameter::ValueType>(morph_test::KernelType::Ball)));
    args.insertOrAssign(ClosingFilterType::k_KernelRadius_Key, std::make_any<VectorUInt32ParameterType::ValueType>(std::vector<uint32>{1, 1, 1}));
    args.insertOrAssign(ClosingFilterType::k_ForegroundValue_Key, std::make_any<float64>(fg));
    args.insertOrAssign(ClosingFilterType::k_SafeBorder_Key, std::make_any<bool>(true));
    return args;
  };

  ClosingFilterType filter;

  REQUIRE_FALSE(filter.preflight(dataStructure, makeArgs(99999.0)).output_actions.valid());                                   // fg out of uint8 range
  REQUIRE_FALSE(filter.preflight(dataStructure, makeArgs(-5.0)).output_actions.valid());                                      // fg negative out of range
  REQUIRE_FALSE(filter.preflight(dataStructure, makeArgs(std::numeric_limits<float64>::quiet_NaN())).output_actions.valid()); // NaN fg
  auto preflightResult = filter.preflight(dataStructure, makeArgs(1.0));
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions); // in-range integer preflights cleanly
}

// -----------------------------------------------------------------------------
// (5) ITK-sourced real-image md5 golden -- duplicates ITKBinaryMorphologicalClosingImageTest.cpp
//     (BinaryMorphologicalClosingWithBorder): WhiteDots.png (uint8), Ball radius {5,5,5}, Safe Border FALSE,
//     Foreground 255. WhiteDots.png is a STRICTLY binary image (verified: only values {0, 255}), so it satisfies
//     this filter's strictly-{foreground, internal-background} input contract (fg=255 -> internal bg=0, which is the
//     WhiteDots background). The test compares our output md5 with the committed hash.
//
//     NOTE (contract divergence, intentionally NOT ported): the ITK "BinaryMorphologicalClosing" default case uses
//     STAPLE1.png, which is a 195-value grayscale image (verified), not a binary image. ITK's binary morphology
//     binarizes at foreground==255 and PRESERVES every other pixel's original grayscale value (its committed hash
//     095f00a68a84df4396914fa758f34dcc is the unchanged-STAPLE1 identity hash), whereas this filter requires a
//     strictly-binary input and rejects STAPLE1 at execute (k_NonBinaryInput). That case therefore has no faithful
//     analogue here and is deliberately omitted (see the "Rejects non-binary input at execute" test above).
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryMorphologicalClosingImageFilter: ITK real-image golden (WhiteDots WithBorder)", "[NXImageProcessing][ItkGolden][BinaryMorphologicalClosingImageFilter]")
{
  morph_test::RunMorphologyMd5ItkGolden<ClosingFilterType>("WhiteDots.png", "506d365dd92db16c2ade264fca46890c", static_cast<uint64>(morph_test::KernelType::Ball), {5, 5, 5},
                                                           ClosingKernelParamSetter(255.0, /*safeBorder=*/false));
}

// -----------------------------------------------------------------------------
// Preflight rejects a NON-SCALAR (multi-component) input. The filter's own getNumberOfComponents() != 1 guard
// (k_NonScalarInput == -8490) fires before the shared PreflightImageFilter, so a 3-component input is rejected.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryMorphologicalClosingImageFilter: Preflight rejects non-scalar (multi-component) input", "[NXImageProcessing][BinaryMorphologicalClosingImageFilter]")
{
  morph_test::RequirePreflightRejectsNonScalar<ClosingFilterType, uint8>(-8490, ClosingKernelParamSetter(1.0, /*safeBorder=*/true));
}

TEST_CASE("NXImageProcessing::BinaryMorphologicalClosingImageFilter: Kernel Radius representability", "[NXImageProcessing][BinaryMorphologicalClosingImageFilter]")
{
  morph_test::RequireKernelRadiusPreflight<BinaryMorphologicalClosingImageFilter>();
}

TEST_CASE("NXImageProcessing::BinaryMorphologicalClosingImageFilter: Ordinary Kernel Radius control", "[NXImageProcessing][BinaryMorphologicalClosingImageFilter]")
{
  morph_test::RequireOrdinaryKernelRadius<BinaryMorphologicalClosingImageFilter>({5, 5, 5});
}

TEST_CASE("NXImageProcessing::BinaryMorphologicalClosingImageFilter: Kernel Radius layout preflight", "[NXImageProcessing][BinaryMorphologicalClosingImageFilter]")
{
  morph_test::RequireKernelRadiusLayoutPreflight<BinaryMorphologicalClosingImageFilter>();
}
