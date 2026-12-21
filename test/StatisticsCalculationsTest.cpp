#include "simplnx/Utilities/Math/StatisticsCalculations.hpp"

#include <catch2/catch.hpp>

#include <limits>
#include <vector>

using namespace nx::core;

TEMPLATE_TEST_CASE("simplnx::StatisticsCalculations: Native extrema for signed and unsigned inputs", "[simplnx][StatisticsCalculations]", bool, int8, uint8, int16, uint16, int32, uint32, int64,
                   uint64, float32, float64)
{
  constexpr auto k_Min = std::numeric_limits<TestType>::lowest();
  constexpr auto k_Max = std::numeric_limits<TestType>::max();
  const std::vector<TestType> values{k_Max, TestType{}, k_Min};
  CHECK(statistics_calculations::FindMinMax(values) == std::make_pair(k_Min, k_Max));
  CHECK(statistics_calculations::FindMinMax(std::vector<TestType>{}) == std::make_pair(TestType{}, TestType{}));
}
