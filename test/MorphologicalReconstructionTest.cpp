#include "simplnx/Common/Types.hpp"
#include "simplnx/Utilities/ImageProcessing/MorphologicalReconstructionEngine.hpp"

#include <catch2/catch.hpp>

#include <limits>

using namespace nx::core;

TEST_CASE("Image reconstruction: preserve native integer marker offsets", "[simplnx][MorphologicalReconstruction]")
{
  constexpr int64 k_Intensity = int64{1} << 54;
  // NOLINTBEGIN(bugprone-chained-comparison) Catch2 comparison decomposition.
  REQUIRE(image_processing::detail::SubtractExactIntegerReconstructionHeight(k_Intensity, 1) == k_Intensity - 1);
  REQUIRE(image_processing::detail::AddExactIntegerReconstructionHeight(k_Intensity, 1) == k_Intensity + 1);
  REQUIRE(image_processing::detail::SubtractExactIntegerReconstructionHeight(std::numeric_limits<int64>::lowest(), 1) == std::numeric_limits<int64>::lowest());
  REQUIRE(image_processing::detail::AddExactIntegerReconstructionHeight(std::numeric_limits<uint64>::max(), 1) == std::numeric_limits<uint64>::max());
  // NOLINTEND(bugprone-chained-comparison)
}
