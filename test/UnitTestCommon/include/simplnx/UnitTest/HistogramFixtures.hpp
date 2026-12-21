#pragma once

#include "simplnx/Common/Types.hpp"

#include <array>
#include <cmath>
#include <limits>

namespace nx::core::unit_test::histogram
{
// Hand-derived by splitting the native extrema into equal intervals. For the overflow
// case, use float(((4-i)*Fraction(lo) + i*Fraction(hi))/4) with Python's fractions.
inline constexpr std::array<uint8, 4> k_Bytes = {0, 127, 128, 255};
inline constexpr std::array<float64, 4> k_BytePairs = {0, 127.5, 127.5, 255};
inline constexpr std::array<uint64, 2> k_ByteCounts = {2, 2};
inline constexpr std::array<uint8, 2> k_FineBytes = {9, 10};
inline constexpr float32 k_Nan = std::numeric_limits<float32>::quiet_NaN();
inline constexpr float32 k_Inf = std::numeric_limits<float32>::infinity();
inline constexpr std::array<float32, 6> k_NanFirst = {k_Nan, 1, 2, 3, k_Inf, -k_Inf};
inline constexpr std::array<float32, 4> k_NanSecond = {1, k_Nan, 2, 3};
inline constexpr std::array<float64, 3> k_FiniteEdges = {1, 2, 3};
inline constexpr std::array<uint8, 4> k_CroppedBytes = {100, 200, 249, 250};
inline constexpr std::array<float32, 3> k_LargeFloats = {0, 0x1p23F, 0x1p24F};
inline constexpr std::array<float32, 2> k_LargeConstant = {0x1p25F, 0x1p25F};
inline constexpr std::array<float64, 3> k_LargeConstantEdges = {0x1p25, 0x1p25, 0x1p25};
inline constexpr std::array<float64, 4> k_Sevens = {0, 7, 7, 25};
inline constexpr float64 k_Low = -0x1.8p+971;
inline constexpr float64 k_High = 0x1.ffffffffffffep+1023;
inline constexpr std::array<float64, 4> k_Overflow = {k_Low, k_High / 2, k_High / 2, k_High};
inline constexpr std::array<float64, 2> k_OverflowMode = {0x1.ffffffffffffcp+1022, 0x1.7fffffffffffep+1023};

// The exact lower neighbor is on the left of each stored decimal boundary.
inline const std::array<float64, 8> k_Tenths = {std::nextafter(0.3, 0.0), 0.3, 0.3, std::nextafter(0.3, 1.0), std::nextafter(0.6, 0.0), 0.6, 0.6, std::nextafter(0.6, 1.0)};
inline constexpr std::array<usize, 8> k_TenthIndices = {2, 3, 3, 3, 5, 6, 6, 6};
inline constexpr std::array<uint64, 10> k_TenthCounts = {0, 0, 1, 3, 0, 1, 3, 0, 0, 0};
inline constexpr std::array<float64, 4> k_TenthModes = {0.3, 0.4, 0.6, 0.7};
inline constexpr uint64 k_Base = uint64{1} << 52;
inline constexpr std::array<uint64, 3> k_Rounded = {k_Base, k_Base + 1, k_Base + 17};
inline constexpr uint64 k_Max = std::numeric_limits<uint64>::max();
inline constexpr std::array<uint64, 4> k_Adjacent = {k_Max - 3, k_Max - 2, k_Max - 1, k_Max};
// These four consecutive integers all round to the next power of two in Float64.
inline constexpr std::array<float64, 4> k_AdjacentEdges = {0x1p64, 0x1p64, 0x1p64, 0x1p64};
inline constexpr std::array<int32, 5> k_Fractional = {-1, 0, 1, 2, 3};
inline constexpr float64 k_Unit = std::numeric_limits<float64>::denorm_min();
inline constexpr std::array<float64, 4> k_Repeated = {-0.0, 0.0, k_Unit, 2 * k_Unit};
// Half-unit ties round to zero and two units respectively.
inline constexpr std::array<float64, 5> k_RepeatedEdges = {0, 0, k_Unit, 2 * k_Unit, 2 * k_Unit};
} // namespace nx::core::unit_test::histogram
