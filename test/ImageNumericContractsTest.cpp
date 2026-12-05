#include "simplnx/Common/Types.hpp"
#include "simplnx/Utilities/ImageProcessing/TerminalImageConversion.hpp"

#include <catch2/catch.hpp>

#include <nonstd/span.hpp>

#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <type_traits>

using namespace nx::core;

TEST_CASE("Image terminal conversion: Float32 overflow rounds at the half-ULP boundary", "[simplnx][ImageNumericContracts]")
{
  const float64 sign = GENERATE(-1.0, 1.0);
  const float32 maximum = std::numeric_limits<float32>::max();
  const float64 finiteLimit = maximum;
  const float64 lastSpacing = finiteLimit - std::nextafter(maximum, 0.0F);
  const float64 midpoint = finiteLimit + (lastSpacing / 2);
  const float64 infinity = std::numeric_limits<float64>::infinity();

  for(const float64 magnitude : std::array{std::nextafter(finiteLimit, 0.0), finiteLimit, std::nextafter(finiteLimit, infinity), std::nextafter(midpoint, 0.0)})
  {
    REQUIRE(image_processing::NarrowFloatingImageValue<float32>(sign * magnitude) == static_cast<float32>(sign) * maximum);
  }
  for(const float64 magnitude : std::array{midpoint, std::nextafter(midpoint, infinity), infinity})
  {
    const float32 result = image_processing::NarrowFloatingImageValue<float32>(sign * magnitude);
    REQUIRE(std::isinf(result));
    REQUIRE(std::signbit(result) == (sign < 0));
  }
  REQUIRE(image_processing::NarrowFloatingImageValue<float64>(sign * midpoint) == sign * midpoint);
}

TEST_CASE("Image terminal conversion: floating outputs preserve special values", "[simplnx][ImageNumericContracts]")
{
  REQUIRE(std::isnan(image_processing::NarrowFloatingImageValue<float32>(std::numeric_limits<float64>::quiet_NaN())));
  REQUIRE_FALSE(std::signbit(image_processing::NarrowFloatingImageValue<float32>(0.0)));
  REQUIRE(std::signbit(image_processing::NarrowFloatingImageValue<float32>(-0.0)));
  REQUIRE(image_processing::NarrowFloatingImageValue<float32>(static_cast<float64>(std::numeric_limits<float32>::denorm_min())) == std::numeric_limits<float32>::denorm_min());

  REQUIRE(image_processing::NarrowFloatingImageValue<float64>(std::numeric_limits<float64>::denorm_min()) == std::numeric_limits<float64>::denorm_min());
  REQUIRE(std::signbit(image_processing::NarrowFloatingImageValue<float64>(-0.0)));
}

TEMPLATE_TEST_CASE("Image terminal conversion: exact integer bounds", "[simplnx][ImageNumericContracts]", int8, uint8, int16, uint16, int32, uint32, int64, uint64)
{
  using image_processing::ConvertTerminalImageValue;
  using image_processing::TerminalImageConversionStatus;
  using image_processing::detail::SaturateCastFromDouble;
  TestType output = 7;
  REQUIRE((ConvertTerminalImageValue(93.75, output) == TerminalImageConversionStatus::Valid));
  REQUIRE((output == TestType{93}));
  REQUIRE((SaturateCastFromDouble<TestType>(93.75) == TestType{93}));
  REQUIRE((ConvertTerminalImageValue(-0.5, output) == TerminalImageConversionStatus::Valid));
  REQUIRE((output == TestType{0}));
  const float64 upper = std::ldexp(1.0, std::numeric_limits<TestType>::digits);
  REQUIRE((ConvertTerminalImageValue(upper, output) == TerminalImageConversionStatus::Clipped));
  REQUIRE((output == std::numeric_limits<TestType>::max()));
  REQUIRE((SaturateCastFromDouble<TestType>(upper) == std::numeric_limits<TestType>::max()));
  const float64 previous = std::nextafter(upper, 0.0);
  REQUIRE((ConvertTerminalImageValue(previous, output) == TerminalImageConversionStatus::Valid));
  if constexpr(std::numeric_limits<TestType>::digits <= std::numeric_limits<float64>::digits)
  {
    REQUIRE((output == std::numeric_limits<TestType>::max()));
  }
  else
  {
    // Immediately below 2^63 and 2^64 the binary64 spacing is 1024 and 2048 respectively.
    constexpr TestType k_DifferenceFromMaximum = std::is_signed_v<TestType> ? 1023 : 2047;
    REQUIRE((output == std::numeric_limits<TestType>::max() - k_DifferenceFromMaximum));
  }
  if constexpr(std::numeric_limits<TestType>::digits <= 32)
  {
    REQUIRE((ConvertTerminalImageValue(static_cast<float64>(std::numeric_limits<TestType>::max()) + 0.5, output) == TerminalImageConversionStatus::Valid));
    REQUIRE((output == std::numeric_limits<TestType>::max()));
  }
  if constexpr(std::is_signed_v<TestType>)
  {
    REQUIRE((ConvertTerminalImageValue(-upper, output) == TerminalImageConversionStatus::Valid));
    REQUIRE((output == std::numeric_limits<TestType>::lowest()));
    REQUIRE((ConvertTerminalImageValue(std::nextafter(-upper - 1.0, -std::numeric_limits<float64>::infinity()), output) == TerminalImageConversionStatus::Clipped));
    REQUIRE((output == std::numeric_limits<TestType>::lowest()));
    REQUIRE((ConvertTerminalImageValue(-1.5, output) == TerminalImageConversionStatus::Valid));
    REQUIRE((output == TestType{-1}));
  }
  else
  {
    REQUIRE((ConvertTerminalImageValue(0.0, output) == TerminalImageConversionStatus::Valid));
    REQUIRE((output == TestType{0}));
    REQUIRE((ConvertTerminalImageValue(-1.5, output) == TerminalImageConversionStatus::Clipped));
    REQUIRE((output == TestType{0}));
  }
  REQUIRE((SaturateCastFromDouble<TestType>(std::numeric_limits<float64>::quiet_NaN()) == TestType{0}));
  REQUIRE((SaturateCastFromDouble<TestType>(std::numeric_limits<float64>::infinity()) == std::numeric_limits<TestType>::max()));
  REQUIRE((SaturateCastFromDouble<TestType>(-std::numeric_limits<float64>::infinity()) == std::numeric_limits<TestType>::lowest()));
  for(const float64 value : {std::numeric_limits<float64>::quiet_NaN(), std::numeric_limits<float64>::infinity(), -std::numeric_limits<float64>::infinity()})
  {
    output = 7;
    REQUIRE((ConvertTerminalImageValue(value, output) == TerminalImageConversionStatus::NonFinite));
    REQUIRE((output == TestType{7}));
  }
}

TEST_CASE("Image terminal conversion: a single rejection reports its image index", "[simplnx][ImageNumericContracts]")
{
  const bool tile = GENERATE(false, true);
  const std::array<float64, 6> input{1, 2, 256, std::numeric_limits<float64>::quiet_NaN(), 5, 6};
  std::array<uint8, 6> output{};
  const std::atomic_bool cancelled = false;
  image_processing::detail::TerminalConversionState state(input.size());
  REQUIRE_FALSE((image_processing::detail::ConvertTerminalImageBuffer<uint8, float64>(input, output, 13, state, cancelled, tile ? 2 : 0, tile ? 8 : 0)));
  REQUIRE((state.nonFiniteCount() == 1));
  REQUIRE((state.nonFiniteIndex() == (tile ? 22 : 16)));
  REQUIRE((state.clippedCount() == 1));
  REQUIRE_FALSE(state.partial());
}

TEST_CASE("Image terminal conversion: reports the lowest rejected resident index", "[simplnx][ImageNumericContracts]")
{
  const std::array<float32, 3> earlier{1, std::numeric_limits<float32>::infinity(), 3};
  const std::array<float32, 2> later{4, std::numeric_limits<float32>::quiet_NaN()};
  std::array<int32, 5> output{71, 72, 73, 74, 75};
  const std::atomic_bool cancelled = false;
  image_processing::detail::TerminalConversionState state(output.size());
  auto destination = nonstd::span<int32>(output);
  image_processing::detail::ConvertResidentTerminalImageBuffer<int32, float32>(later, destination.subspan(3), 3, state, cancelled);
  image_processing::detail::ConvertResidentTerminalImageBuffer<int32, float32>(earlier, destination.first(3), 0, state, cancelled);
  REQUIRE((output == std::array<int32, 5>{1, 72, 3, 4, 75}));
  REQUIRE((state.nonFiniteCount() == 2));
  REQUIRE((state.nonFiniteIndex() == 1));
  REQUIRE_FALSE(state.partial());
}
