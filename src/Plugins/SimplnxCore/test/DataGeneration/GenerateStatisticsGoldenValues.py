#!/usr/bin/env python3
"""Prints the golden whole-array statistics of ComputeArrayStatisticsTest.cpp as C++ tables.

The expected values come from Python's ``statistics`` module on exact rational inputs, independent of the C++
engines. Each input value converts exactly to a ``fractions.Fraction``. The script computes the sum with ``sum()``
and the mean, median and population standard deviation with ``statistics.mean``, ``statistics.median`` and
``statistics.pstdev``. Standardized values are ``(value - mean) / pstdev`` in exact arithmetic. Every exact result
is rounded once to Float32. ``statistics.pstdev`` returns a Float64 square root, which is then rounded to Float32.

Two kinds of cases are printed:

* Named cases: hand-picked inputs that exercise exact integer sums, values far from zero, nearly constant and
  constant arrays, and the histogram engine.
* Generated cases: the synthetic inputs of ``MakeWholeArrayInput()`` and the mask patterns of
  ``IsSelectedByTestMask()`` in the test, reproduced here bit for bit, for every type, tuple count and mask that
  the test checks against a golden mean or deviation.

The inputs are fixed, so the output does not change between runs. To regenerate the tables, run this script with
the Python 3 standard library only and replace the lines between the BEGIN and END markers in
``ComputeArrayStatisticsTest.cpp`` with its output:

    python3 GenerateStatisticsGoldenValues.py > tables.txt
"""

import math
import statistics
import struct
from fractions import Fraction

MASK64 = (1 << 64) - 1
INT64_MIN = -(1 << 63)
INT64_MAX = (1 << 63) - 1


def round_to_float32(value):
    """Rounds an exact Fraction once to the nearest Float32, ties to even. Returns a Python float."""
    if value == 0:
        return 0.0
    sign = -1.0 if value < 0 else 1.0
    magnitude = abs(value)
    # Find the exponent that puts the 24-bit significand in [2^23, 2^24).
    exponent = magnitude.numerator.bit_length() - magnitude.denominator.bit_length() - 24
    while magnitude >= Fraction(1 << 24) * Fraction(2) ** exponent:
        exponent += 1
    while magnitude < Fraction(1 << 23) * Fraction(2) ** exponent:
        exponent -= 1
    exponent = max(exponent, -149)  # Subnormal Float32 values share the smallest exponent.
    scaled = magnitude / Fraction(2) ** exponent
    significand = scaled.numerator // scaled.denominator
    remainder = scaled - significand
    if remainder > Fraction(1, 2) or (remainder == Fraction(1, 2) and significand % 2 == 1):
        significand += 1
    if significand == 1 << 24:
        significand >>= 1
        exponent += 1
    if exponent + 23 > 127:
        return sign * math.inf
    return sign * math.ldexp(significand, exponent)


def float32_literal(value):
    """Formats a Float32 value as a C++ literal. Nine significant digits identify every Float32 value."""
    if math.isnan(value):
        return "k_GoldenNaN"
    if math.isinf(value):
        return "k_GoldenInfinity" if value > 0 else "-k_GoldenInfinity"
    text = "%.9g" % value
    if struct.unpack("f", struct.pack("f", float(text)))[0] != value:
        raise ValueError(f"{text} does not read back as the Float32 value {value!r}")
    if "." not in text and "e" not in text:
        text += ".0"
    return text + "F"


def value_literal(value, cpp_type):
    """Formats one input value as a C++ literal of cpp_type."""
    if cpp_type == "bool":
        return "true" if value else "false"
    if cpp_type in ("float32", "float64"):
        text = repr(float(value))
        return text + ("F" if cpp_type == "float32" else "")
    if cpp_type == "int64":
        if value == INT64_MIN:
            return "std::numeric_limits<int64>::min()"
        return f"{value}LL"
    if cpp_type == "uint64":
        return f"{value}ULL"
    if cpp_type == "uint32":
        return f"{value}U"
    return str(value)


def golden(values):
    """Returns the exact statistics of the values as Float32: summation, mean, median and deviation."""
    exact = [Fraction(value) for value in values]
    mean = statistics.mean(exact)
    deviation = statistics.pstdev(exact)
    return {
        "summation": round_to_float32(sum(exact)),
        "mean": round_to_float32(mean),
        "median": round_to_float32(Fraction(statistics.median(exact))),
        "deviation": round_to_float32(Fraction(deviation)),
        "standardized": [round_to_float32((value - mean) / Fraction(deviation)) if deviation != 0 else math.nan for value in exact],
    }


def golden_struct(result):
    return "{" + ", ".join(float32_literal(result[key]) for key in ("summation", "mean", "median", "deviation")) + "}"


# Nearly constant Int64: every value equals the base except one, which is larger by 1. A first guess of the mean
# computed as mean64 - c is off by several units of the values here, which a deviation of about 0.003 cannot absorb.
NEARLY_CONSTANT_BASE = 5839918917489059118
NEARLY_CONSTANT_COUNT = 100003
NEARLY_CONSTANT_INDEX = NEARLY_CONSTANT_COUNT // 2

CONSTANT_INT32_VALUE = 2000000001
CONSTANT_INT32_COUNT = 1000
CONSTANT_FLOAT64_VALUE = 1.0 / 3.0
CONSTANT_FLOAT64_COUNT = 100003

# (identifier, C++ type, values, print standardized values, description)
NAMED_CASES = [
    ("Int64PastPositive2To64", "int64", [INT64_MAX, INT64_MAX - 4, INT64_MAX - 8, 12], False, "Int64 sum past +2^64"),
    ("Int64PastNegative2To64", "int64", [INT64_MIN, INT64_MIN + 7, INT64_MIN + 3, -4], False, "Int64 sum past -2^64"),
    ("Int64SmallNegativeSum", "int64", [-3, 1, 1], False, "Int64 small negative sum"),
    ("Int64Extremes", "int64", [INT64_MIN, INT64_MAX], False, "Int64 extremes"),
    ("Int32Above2To24", "int32", [16777216, 16777217], True, "Int32 values above 2^24, where Float32 loses the odd value"),
    ("Int32ClusterAbove2To24", "int32", [16777216 + offset for offset in (0, 7, 1, 4, 3)], True, "Int32 cluster above 2^24"),
    ("UInt32Near4e9", "uint32", [4000000000 + offset for offset in (0, 1, 1, 7, 3)], False, "UInt32 values near 4e9"),
    ("Int64Above2To53", "int64", [(1 << 53) + offset for offset in range(4)], True, "Int64 cluster above 2^53"),
    ("Int64Timestamps", "int64", [1798000000123456789 + offset for offset in range(8)], False, "Int64 nanosecond timestamps 1 ns apart"),
    ("UInt64Near2To63", "uint64", [(1 << 63) + offset for offset in (0, 5, 2, 3, 1)], False, "UInt64 values near 2^63"),
    ("Float64Above2To53", "float64", [float((1 << 53) + offset) for offset in (0, 2, 4, 6)], False, "Float64 cluster above 2^53"),
    ("Int16Negative", "int16", [-300, -7, 0, 12, 250], True, "Int16 with negative values on the histogram engine"),
    ("Int16TiedModes", "int16", [-300, 7, -300, 12, 7, -32768, 32767], False, "Int16 with two tied modes"),
    ("Int8EvenCount", "int8", [-128, -5, -4, 127, -5, -4], False, "Int8 with an even count"),
    ("UInt8EveryValueIsAMode", "uint8", [9, 3, 255, 0], False, "UInt8 where every value is a mode"),
    ("BoolEvenCount", "bool", [True, False, False, True], False, "Boolean with an even count"),
    ("BoolOddCount", "bool", [True, False, True], False, "Boolean with an odd count"),
]

TYPE_ENUMS = {
    "bool": "boolean",
    "int8": "int8",
    "uint8": "uint8",
    "int16": "int16",
    "uint16": "uint16",
    "int32": "int32",
    "uint32": "uint32",
    "int64": "int64",
    "uint64": "uint64",
    "float32": "float32",
    "float64": "float64",
}
INTEGER_RANGES = {"int8": (-128, 127), "uint8": (0, 255), "int16": (-32768, 32767), "uint16": (0, 65535)}


def mix_index(index):
    """MixIndex() of the test: a 64-bit mix of a tuple index."""
    value = (index + 0x9E3779B97F4A7C15) & MASK64
    value = ((value ^ (value >> 30)) * 0xBF58476D1CE4E5B9) & MASK64
    value = ((value ^ (value >> 27)) * 0x94D049BB133111EB) & MASK64
    return value ^ (value >> 31)


def to_float32(value):
    return struct.unpack("f", struct.pack("f", value))[0]


def make_whole_array_input(cpp_type, count):
    """MakeWholeArrayInput() of the test."""
    values = []
    for index in range(count):
        mixed = mix_index(index)
        if cpp_type == "bool":
            values.append(mixed % 7 < 3)
        elif cpp_type in INTEGER_RANGES:
            low, high = INTEGER_RANGES[cpp_type]
            values.append(low + (mixed % 97) * (high - low) // 96)
        elif cpp_type == "int32":
            values.append(mixed % 2000000000 - 1000000000)
        elif cpp_type == "uint32":
            values.append(4000000000 + mixed % 290000000)
        elif cpp_type == "int64":
            values.append(mixed % 2000000000000000 - 1000000000000000)
        elif cpp_type == "uint64":
            values.append(mixed % 1000000000000000)
        else:
            value = float(mixed % 2000001 - 900000) / 7.0
            values.append(to_float32(value) if cpp_type == "float32" else value)
    return values


def is_selected(mask, index):
    """IsSelectedByTestMask() of the test."""
    if mask == "None":
        return True
    if mask == "Bool":
        return index % 3 != 1
    return index % 5 < 3  # UInt8


GENERATED_TYPES = ["bool", "int8", "uint8", "int16", "uint16", "int32", "uint32", "int64", "uint64", "float32", "float64"]
GENERATED_CASES = [(cpp_type, count, mask) for cpp_type in GENERATED_TYPES for count in (1, 7, 1000, 4099) for mask in ("None", "Bool", "UInt8")]
GENERATED_CASES += [("bool", 200003, "None"), ("uint16", 200003, "Bool"), ("uint16", 200003, "UInt8"), ("int32", 200003, "None"), ("int32", 200003, "Bool")]


def main():
    print("// BEGIN GENERATED BY GenerateStatisticsGoldenValues.py")
    print("// clang-format off")
    for identifier, cpp_type, values, with_standardized, description in NAMED_CASES:
        result = golden(values)
        print(f"// {description}.")
        print(f"constexpr std::array<{cpp_type}, {len(values)}> k_Golden{identifier}Values = {{{', '.join(value_literal(value, cpp_type) for value in values)}}};")
        print(f"constexpr StatisticsGolden k_Golden{identifier} = {golden_struct(result)};")
        if with_standardized:
            print(f"constexpr std::array<float32, {len(values)}> k_Golden{identifier}Standardized = {{{', '.join(float32_literal(value) for value in result['standardized'])}}};")

    nearly_constant = [NEARLY_CONSTANT_BASE] * NEARLY_CONSTANT_COUNT
    nearly_constant[NEARLY_CONSTANT_INDEX] += 1
    print("// Nearly constant Int64: every value equals the base except the one at the index, which is larger by 1.")
    print(f"constexpr int64 k_GoldenNearlyConstantBase = {NEARLY_CONSTANT_BASE}LL;")
    print(f"constexpr usize k_GoldenNearlyConstantCount = {NEARLY_CONSTANT_COUNT};")
    print(f"constexpr usize k_GoldenNearlyConstantIndex = {NEARLY_CONSTANT_INDEX};")
    print(f"constexpr StatisticsGolden k_GoldenNearlyConstant = {golden_struct(golden(nearly_constant))};")

    print("// Constant Int32 and Float64 arrays: deviation 0, so every standardized value is NaN.")
    print(f"constexpr int32 k_GoldenConstantInt32Value = {CONSTANT_INT32_VALUE};")
    print(f"constexpr usize k_GoldenConstantInt32Count = {CONSTANT_INT32_COUNT};")
    print(f"constexpr StatisticsGolden k_GoldenConstantInt32 = {golden_struct(golden([CONSTANT_INT32_VALUE] * CONSTANT_INT32_COUNT))};")
    print(f"constexpr float64 k_GoldenConstantFloat64Value = {CONSTANT_FLOAT64_VALUE!r};")
    print(f"constexpr usize k_GoldenConstantFloat64Count = {CONSTANT_FLOAT64_COUNT};")
    print(f"constexpr StatisticsGolden k_GoldenConstantFloat64 = {golden_struct(golden([CONSTANT_FLOAT64_VALUE] * CONSTANT_FLOAT64_COUNT))};")

    print("// Mean and deviation of the selected values of MakeWholeArrayInput() under each test mask.")
    print(f"constexpr std::array<GeneratedStatisticsGolden, {len(GENERATED_CASES)}> k_GeneratedStatisticsGoldens = {{{{")
    for cpp_type, count, mask in GENERATED_CASES:
        values = make_whole_array_input(cpp_type, count)
        selected = [Fraction(value) for index, value in enumerate(values) if is_selected(mask, index)]
        mean = round_to_float32(statistics.mean(selected))
        deviation = round_to_float32(Fraction(statistics.pstdev(selected)))
        print(f"    {{DataType::{TYPE_ENUMS[cpp_type]}, {count}, WholeArrayMask::{mask}, {float32_literal(mean)}, {float32_literal(deviation)}}},")
    print("}};")
    print("// clang-format on")
    print("// END GENERATED BY GenerateStatisticsGoldenValues.py")


if __name__ == "__main__":
    main()
