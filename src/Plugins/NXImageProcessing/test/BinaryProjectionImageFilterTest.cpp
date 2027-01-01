#include "ProjectionFilterTestUtils.hpp"

#include "NXImageProcessing/Filters/BinaryProjectionImageFilter.hpp"

#include "UnaryFilterTestUtils.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <nonstd/span.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

using namespace nx::core;

namespace
{
/**
 * @brief Builds "Image Geometry"/"CellData"/"Input" (dim^3, float32) whose value at (x,y,z) is the Y
 *        coordinate. Because the value is constant along X and Z but varies along Y, a projected column
 *        contains the foreground value only for specific slots (collapse-X / collapse-Z: iff y == fg;
 *        collapse-Y: every column spans all Y values so it always contains fg) -- meaningfully exercising
 *        the fg/bg logic. Filled via bulk copyFromBuffer in bounded chunks so it is fast in-core AND OOC.
 */
template <class T>
DataPath BuildYCoordImage(DataStructure& dataStructure, usize dim)
{
  const ShapeType cellShape = {dim, dim, dim};
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image Geometry");
  imageGeomPtr->setDimensions({dim, dim, dim});
  REQUIRE(imageGeomPtr->setSpacing({1.0f, 1.0f, 1.0f}).valid());
  REQUIRE(imageGeomPtr->setOrigin({0.0f, 0.0f, 0.0f}).valid());

  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", TupleShapeType::FromStorage(cellShape), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);

  const DataPath inputPath({"Image Geometry", "CellData", "Input"});
  auto store = data_store_utilities::CreateDataStore<T>(dataStructure, inputPath, cellShape, {1});
  auto* arrayPtr = DataArray<T>::Create(dataStructure, "Input", store, cellAmPtr->getId());
  auto& ref = arrayPtr->getDataStoreRef();

  const usize total = ref.getSize();
  constexpr usize k_ChunkValues = 65536;
  auto buffer = std::make_unique<T[]>(k_ChunkValues);
  for(usize start = 0; start < total; start += k_ChunkValues)
  {
    const usize count = std::min(k_ChunkValues, total - start);
    for(usize i = 0; i < count; ++i)
    {
      const usize flatIndex = start + i;
      const usize y = (flatIndex / dim) % dim; // value == Y coordinate
      buffer[i] = static_cast<T>(y);
    }
    Result<> writeResult = ref.copyFromBuffer(start, nonstd::span<const T>(buffer.get(), count));
    SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  }
  return inputPath;
}
} // namespace

// -----------------------------------------------------------------------------
// (3) Preflight guard: BinaryReduce casts the Float64 foreground/background parameters to the input element
//     type; for an INTEGER input that conversion is undefined for a non-finite or out-of-range value. The
//     filter must reject such parameters at preflight. In-range integer values (and any value on a float
//     input, exercised elsewhere) must still preflight cleanly.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryProjectionImageFilter: Preflight rejects non-finite / out-of-range fg/bg for integer input", "[NXImageProcessing][BinaryProjectionImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  DataStructure dataStructure;
  const DataPath inputPath = BuildYCoordImage<uint8>(dataStructure, 8); // integer (uint8) input, range [0, 255]

  const auto makeArgs = [&](float64 fg, float64 bg) {
    Arguments args;
    args.insertOrAssign(BinaryProjectionImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
    args.insertOrAssign(BinaryProjectionImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(BinaryProjectionImageFilter::k_ProjectionDimension_Key, std::make_any<uint32>(uint32{0}));
    args.insertOrAssign(BinaryProjectionImageFilter::k_RemoveOriginalGeometry_Key, std::make_any<bool>(false)); // new-geometry: leave the input intact
    args.insertOrAssign(BinaryProjectionImageFilter::k_ForegroundValue_Key, std::make_any<float64>(fg));
    args.insertOrAssign(BinaryProjectionImageFilter::k_BackgroundValue_Key, std::make_any<float64>(bg));
    args.insertOrAssign(BinaryProjectionImageFilter::k_OutputImageGeomName_Key, std::make_any<std::string>("Projected Image"));
    args.insertOrAssign(BinaryProjectionImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    return args;
  };

  BinaryProjectionImageFilter filter;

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
// (4) Fractional-truncation warning (-8352). A fractional but IN-RANGE fg/bg on an integer input is
//     representable (it truncates toward zero), so preflight stays VALID but must carry the truncation warning.
//     The error paths (non-finite / out-of-range) are covered above; this is the surviving warning branch.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryProjectionImageFilter: Fractional in-range fg on integer input -> warning (-8352)", "[NXImageProcessing][BinaryProjectionImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  DataStructure dataStructure;
  const DataPath inputPath = BuildYCoordImage<uint8>(dataStructure, 8); // integer (uint8) input

  BinaryProjectionImageFilter filter;
  Arguments args;
  args.insertOrAssign(BinaryProjectionImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(BinaryProjectionImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(BinaryProjectionImageFilter::k_ProjectionDimension_Key, std::make_any<uint32>(uint32{0}));
  args.insertOrAssign(BinaryProjectionImageFilter::k_RemoveOriginalGeometry_Key, std::make_any<bool>(false));
  args.insertOrAssign(BinaryProjectionImageFilter::k_ForegroundValue_Key, std::make_any<float64>(1.5)); // fractional, in [0, 255]
  args.insertOrAssign(BinaryProjectionImageFilter::k_BackgroundValue_Key, std::make_any<float64>(0.0));
  args.insertOrAssign(BinaryProjectionImageFilter::k_OutputImageGeomName_Key, std::make_any<std::string>("Projected Image"));
  args.insertOrAssign(BinaryProjectionImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  bool hasTruncationWarning = false;
  for(const auto& warning : preflightResult.output_actions.warnings())
  {
    if(warning.code == -8352)
    {
      hasTruncationWarning = true;
    }
  }
  REQUIRE(hasTruncationWarning);
}

// -----------------------------------------------------------------------------
// ITK-sourced real-image golden tests (plan Task 5) -- duplicate each ITKBinaryProjectionImageTest.cpp case on
// OUR ITK-free filter: the output md5 must equal ITK's committed hash. Binary projection emits foreground/background
// cast to the input type (type-preserving), so the hash is bit-exact.
//   - "defaults": 2th_cthead1.mha read through OUR MHA reader; projection dimension 0, defaults fg=1/bg=0.
//   - "another_dimension": WhiteDots.png; projection dimension 1, foreground value 255.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::BinaryProjectionImageFilter: ITK real-image golden (defaults, MHA)", "[NXImageProcessing][ItkGolden][BinaryProjectionImageFilter]")
{
  projection_test::RunProjectionMd5ItkGolden<BinaryProjectionImageFilter>("2th_cthead1.mha", /*projectionDimension=*/0, /*removeOriginalGeometry=*/true, "3fc3603b27bf51df592190227d6cd6ed");
}
TEST_CASE("NXImageProcessing::BinaryProjectionImageFilter: ITK real-image golden (another_dimension)", "[NXImageProcessing][ItkGolden][BinaryProjectionImageFilter]")
{
  const auto setForeground = [](Arguments& args) { args.insertOrAssign(BinaryProjectionImageFilter::k_ForegroundValue_Key, std::make_any<float64>(255.0)); };
  projection_test::RunProjectionMd5ItkGolden<BinaryProjectionImageFilter>("WhiteDots.png", /*projectionDimension=*/1, /*removeOriginalGeometry=*/true, "827f263ef9fb63d05499d14fcef32f60",
                                                                          setForeground);
}

TEST_CASE("NXImageProcessing::BinaryProjectionImageFilter: preflight rejects a non-scalar input", "[NXImageProcessing][BinaryProjectionImageFilter]")
{
  ip_test::RequirePreflightRejectsNonScalarInput<BinaryProjectionImageFilter, float32>();
}
