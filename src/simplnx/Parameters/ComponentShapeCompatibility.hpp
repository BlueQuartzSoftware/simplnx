#pragma once

#include "simplnx/Common/Aliases.hpp"
#include "simplnx/Common/Types.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>

#include <algorithm>
#include <functional>
#include <numeric>
#include <string>
#include <vector>

namespace nx::core
{
/**
 * @brief Returns the number of components that a component shape describes.
 * @param componentShape The component shape, for example {3} or {4, 4}.
 * @return The product of the dimensions. An empty shape describes one component.
 */
inline usize ComponentCount(const ShapeType& componentShape)
{
  return std::accumulate(componentShape.cbegin(), componentShape.cend(), usize{1}, std::multiplies<>());
}

/**
 * @brief Checks whether an array's component shape is compatible with the shapes that a parameter declares.
 *
 * A declared shape describes the data that a filter expects, for example {4, 4} for a 4x4 matrix. An array is
 * compatible when its component count equals the component count of one declared shape: {16}, {1, 16} and
 * {4, 4} all describe 16 components. Data read from a file often carries a different but equivalent shape,
 * such as {1, 2} for {2} or {3, 1} for {3}. The order of the values in memory is not checked.
 *
 * @param componentShape The component shape of the selected array.
 * @param acceptedShapes The component shapes that the parameter declares. An empty list accepts every shape.
 * @return True when the array's component count matches one of the declared shapes.
 */
inline bool IsComponentShapeCompatible(const ShapeType& componentShape, const std::vector<ShapeType>& acceptedShapes)
{
  if(acceptedShapes.empty())
  {
    return true;
  }
  const usize componentCount = ComponentCount(componentShape);
  return std::ranges::any_of(acceptedShapes, [componentCount](const ShapeType& acceptedShape) { return ComponentCount(acceptedShape) == componentCount; });
}

/**
 * @brief Formats one component shape and its component count, for example "4 x 4 (16 components)".
 * @param componentShape The component shape to format.
 * @return The formatted shape.
 */
inline std::string FormatComponentShape(const ShapeType& componentShape)
{
  const usize componentCount = ComponentCount(componentShape);
  return fmt::format("{} ({} component{})", fmt::join(componentShape, " x "), componentCount, componentCount == 1 ? "" : "s");
}

/**
 * @brief Formats a list of declared component shapes for messages and documentation, for example "3 (3 components) or 4 (4 components)".
 * @param acceptedShapes The component shapes that a parameter declares.
 * @return The formatted shapes joined by " or ". An empty list returns an empty string.
 */
inline std::string FormatComponentShapes(const std::vector<ShapeType>& acceptedShapes)
{
  std::vector<std::string> shapeStrings;
  shapeStrings.reserve(acceptedShapes.size());
  for(const auto& acceptedShape : acceptedShapes)
  {
    shapeStrings.push_back(FormatComponentShape(acceptedShape));
  }
  return fmt::format("{}", fmt::join(shapeStrings, " or "));
}

/**
 * @brief The sentence that messages and documentation append to a list of declared component shapes.
 */
inline constexpr const char* k_ComponentShapeCompatibilityNote = "Any component shape with the same number of components is accepted.";
} // namespace nx::core
