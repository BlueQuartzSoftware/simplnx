#pragma once

#include "simplnx/Common/Types.hpp"

namespace nx::core::read_stl_file_detail
{
/**
 * @brief Returns the largest triangle count whose arrays each fit within the byte limit.
 * @param byteLimit Maximum bytes addressable in one array.
 * @return Number of triangles that fit before merging duplicate vertices.
 */
constexpr usize MaxTriangleCount(usize byteLimit)
{
  // The three XYZ vertices per triangle need more bytes than any other array.
  return byteLimit / (9 * sizeof(float32));
}

/**
 * @brief First face slot and coordinate slot for a triangle.
 * @pre The triangle index is less than a count accepted by MaxTriangleCount().
 */
struct TriangleOffsets
{
  /**
   * @brief Calculates the first face and coordinate slots for a triangle.
   * @param triangleIndex Zero-based triangle index.
   */
  constexpr explicit TriangleOffsets(usize triangleIndex)
  : face(triangleIndex * 3)
  , coordinate(triangleIndex * 9)
  {
  }

  usize face;
  usize coordinate;
};
} // namespace nx::core::read_stl_file_detail
