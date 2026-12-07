#include "simplnx/Utilities/ImageProcessing/HistogramEngine.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/Utilities/ImageProcessing/OtsuImageEngine.hpp"

#include <catch2/catch.hpp>

#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <vector>

using namespace nx::core;
using namespace nx::core::image_processing;

TEST_CASE("Histogram binning uses half-open interior edges", "[NXImageProcessing][HistogramEngine]")
{
  // Width 501 exercises a rounded reciprocal. The shifted range exercises a subtraction that rounds up to an edge.
  const bool shifted = GENERATE(false, true);
  const float64 minimum = shifted ? -1.0 : 0.0;
  const float64 maximum = shifted ? 8.0 : 2500.0;
  const float64 width = shifted ? 2.0 : 501.0;
  const float64 firstEdge = shifted ? 1.0 : 501.0;
  const usize sampleIndex = GENERATE(0, 1, 2);
  const std::array samples{std::nextafter(firstEdge, minimum), firstEdge, std::nextafter(firstEdge, maximum)};
  const std::array<usize, 3> expectedBins{0, 1, 1};
  Histogram histogram{.counts = std::vector<usize>(5), .min = minimum, .max = maximum, .bin_width = width};

  nx::core::image_processing::detail::AccumulateHistogramValue(histogram, 1.0 / width, samples[sampleIndex], minimum, maximum);
  auto expected = std::vector<usize>(5);
  expected[expectedBins[sampleIndex]] = 1;
  REQUIRE(histogram.counts == expected);
}

namespace
{
template <class T>
void RequireHistogramCounts(const std::vector<T>& values, const std::vector<usize>& expected)
{
  DataStore<T> input({values.size()}, {1}, T{});
  for(usize index = 0; index < values.size(); ++index)
  {
    input.setValue(index, values[index]);
  }

  const OtsuImageOptions options{.number_of_bins = static_cast<uint32>(expected.size())};
  const std::atomic_bool shouldCancel{false};
  const auto result = ComputeOtsuHistogram(input, static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel);
  REQUIRE(result.valid());
  REQUIRE(result.value().finite_count == values.size());
  REQUIRE(result.value().histogram_data.counts == expected);
}
} // namespace

TEST_CASE("NXImageProcessing::HistogramEngine: counts and Otsu bimodal", "[NXImageProcessing][HistogramEngine]")
{
  RequireHistogramCounts<float32>({0, 1, 2, 3, 4, 5, 6, 7, 8, 9}, std::vector<usize>(10, 1));

  const Histogram histogram{.counts = {50, 50, 0, 0, 0, 0, 0, 0, 50, 50}, .min = 0.0, .max = 9.0, .bin_width = 1.0};
  const std::atomic_bool shouldCancel{false};
  const auto result = ComputeCheckedOtsuThresholds(histogram, {}, shouldCancel);
  REQUIRE(result.valid());
  REQUIRE(result.value().size() == 1);
  REQUIRE(result.value().front() >= 1.0);
  REQUIRE(result.value().front() <= 8.0);
}

TEST_CASE("NXImageProcessing::HistogramEngine: Otsu trimodal, two thresholds", "[NXImageProcessing][HistogramEngine]")
{
  const Histogram histogram{.counts = {0, 50, 50, 0, 0, 0, 0, 0, 0, 50, 50, 0, 0, 0, 0, 0, 0, 50, 50, 0}, .min = 0.0, .max = 20.0, .bin_width = 1.0};
  const OtsuImageOptions options{.number_of_thresholds = 2};
  const std::atomic_bool shouldCancel{false};
  const auto result = ComputeCheckedOtsuThresholds(histogram, options, shouldCancel);
  REQUIRE(result.valid());
  REQUIRE(result.value().size() == 2);
  REQUIRE(result.value()[0] > 2.0);
  REQUIRE(result.value()[0] < 9.5);
  REQUIRE(result.value()[1] > 10.0);
  REQUIRE(result.value()[1] < 17.5);
  REQUIRE(result.value()[0] < result.value()[1]);
}

TEST_CASE("NXImageProcessing::HistogramEngine: Otsu bin midpoint and valley emphasis", "[NXImageProcessing][HistogramEngine]")
{
  const Histogram histogram{.counts = {50, 50, 0, 0, 0, 0, 0, 0, 50, 50}, .min = 0.0, .max = 9.0, .bin_width = 1.0};
  const std::atomic_bool shouldCancel{false};
  SECTION("bin midpoint changes the threshold by half a bin")
  {
    const auto upperEdge = ComputeCheckedOtsuThresholds(histogram, {}, shouldCancel);
    const auto midpoint = ComputeCheckedOtsuThresholds(histogram, {.return_bin_midpoint = true}, shouldCancel);
    REQUIRE(upperEdge.valid());
    REQUIRE(midpoint.valid());
    REQUIRE(upperEdge.value().size() == 1);
    REQUIRE(midpoint.value().size() == 1);
    REQUIRE(upperEdge.value().front() == Approx(midpoint.value().front() + 0.5 * histogram.bin_width));
  }

  SECTION("valley emphasis finds a threshold between the modes")
  {
    const auto result = ComputeCheckedOtsuThresholds(histogram, {.valley_emphasis = true}, shouldCancel);
    REQUIRE(result.valid());
    REQUIRE(result.value().size() == 1);
    REQUIRE(result.value().front() >= 1.0);
    REQUIRE(result.value().front() <= 8.0);
  }
}

TEST_CASE("NXImageProcessing::HistogramEngine: compact and wider integral spans preserve exact counts", "[NXImageProcessing][HistogramEngine]")
{
  SECTION("signed span of 65535")
  {
    RequireHistogramCounts<int64>({-32768, -32767, -1, 0, 1, 32766, 32767}, {5, 2});
  }
  SECTION("signed span of 65536")
  {
    RequireHistogramCounts<int32>({-32768, -1, 0, 1, 32768}, {4, 1});
  }
  SECTION("unsigned compact span near the largest value")
  {
    constexpr uint64 k_Max = std::numeric_limits<uint64>::max();
    RequireHistogramCounts<uint64>({k_Max - 65535, k_Max - 61440, k_Max - 32768, k_Max - 1, k_Max}, {2, 3});
  }
  SECTION("signed compact span near the smallest value")
  {
    constexpr int64 k_Min = std::numeric_limits<int64>::lowest();
    RequireHistogramCounts<int64>({k_Min, k_Min + 1, k_Min + 4096, k_Min + 32768, k_Min + 65535}, {3, 2});
  }
}
