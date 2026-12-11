#pragma once

#include <catch2/catch.hpp>

#include <optional>
#include <utility>

namespace nx::core::unit_test
{
/**
 * @brief Requires that the optional holds a value and returns a reference to that value.
 *
 * clang-tidy's bugprone-unchecked-optional-access cannot see that a failed REQUIRE ends the
 * test case, so `REQUIRE(opt.has_value())` followed by `*opt` is reported. Use this helper
 * instead of that pair.
 * @param optional The optional to check.
 * @return The value of the optional.
 */
template <class T>
T& RequireValue(std::optional<T>& optional)
{
  REQUIRE(optional.has_value());
  return *optional; // NOLINT(bugprone-unchecked-optional-access) The REQUIRE above ends the test case when the optional is empty.
}

/**
 * @brief Requires that the optional holds a value and returns a reference to that value.
 * @param optional The optional to check.
 * @return The value of the optional.
 */
template <class T>
const T& RequireValue(const std::optional<T>& optional)
{
  REQUIRE(optional.has_value());
  return *optional; // NOLINT(bugprone-unchecked-optional-access) The REQUIRE above ends the test case when the optional is empty.
}

/**
 * @brief Requires that the temporary optional holds a value and returns that value by move.
 * @param optional The optional to check.
 * @return The value of the optional.
 */
template <class T>
T RequireValue(std::optional<T>&& optional)
{
  REQUIRE(optional.has_value());
  return *std::move(optional); // NOLINT(bugprone-unchecked-optional-access) The REQUIRE above ends the test case when the optional is empty.
}
} // namespace nx::core::unit_test
