#pragma once

#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"

#include <cmath>
#include <limits>
#include <utility>

namespace nx::core::grid_fusion
{
inline constexpr usize k_InvalidIndex = std::numeric_limits<usize>::max();

/**
 * @brief Splits a sum into its rounded value and residual for lexicographic comparison at a cell face.
 * @param left First addend.
 * @param right Second addend.
 * @return The rounded sum and the rounding error retained by TwoSum.
 */
inline std::pair<float64, float64> SplitSum(float64 left, float64 right)
{
  const float64 sum = left + right;
  const float64 roundedRight = sum - left;
  return {sum, (left - (sum - roundedRight)) + (right - roundedRight)};
}

/**
 * @brief Holds the values that map reference cell centers to sampling cells along one axis.
 */
struct Axis
{
  std::pair<float64, float64> origin_offset;
  float64 reference_spacing;
  float64 sample_spacing;
  usize sample_dim;
  bool identical_lattice;
};

/**
 * @brief Collects the mapping values of one axis from the two geometries.
 * @param reference Geometry whose cell centers are sampled.
 * @param sample Geometry that supplies the values.
 * @param axis Axis index (0 = X, 1 = Y, 2 = Z).
 * @return The mapping values. The origin difference is taken first so that a large common origin cancels.
 */
inline Axis MakeAxis(const ImageGeom& reference, const ImageGeom& sample, usize axis)
{
  const float64 refOrigin = reference.getOrigin()[axis];
  const float64 sampleOrigin = sample.getOrigin()[axis];
  const float64 refSpacing = reference.getSpacing()[axis];
  const float64 sampleSpacing = sample.getSpacing()[axis];
  return {.origin_offset = SplitSum(refOrigin, -sampleOrigin),
          .reference_spacing = refSpacing,
          .sample_spacing = sampleSpacing,
          .sample_dim = sample.getDimensions()[axis],
          .identical_lattice = refOrigin == sampleOrigin && refSpacing == sampleSpacing};
}

/**
 * @brief Determines which side of a sampling cell face contains the reference center.
 * @param refCenterIndex Reference index plus half a cell.
 * @param axis Coordinate mapping for the shared axis.
 * @param face Sampling face index.
 * @return True when the center is strictly below the face, accounting for the residuals of the origin and spacing calculations.
 */
inline bool IsBelowFace(float64 refCenterIndex, const Axis& axis, usize face)
{
  const float64 refStep = refCenterIndex * axis.reference_spacing;
  const auto [center, centerResidual] = SplitSum(axis.origin_offset.first, refStep);
  const auto faceDistance = SplitSum(std::fma(-static_cast<float64>(face), axis.sample_spacing, center), centerResidual);
  const auto correction = SplitSum(-axis.origin_offset.second, -std::fma(refCenterIndex, axis.reference_spacing, -refStep));
  return faceDistance < correction;
}

/**
 * @brief Finds the sampling cell that contains the center of a reference cell.
 * @param axis Mapping values of the axis.
 * @param refIndex Reference cell index on the axis.
 * @return The sampling cell index, or k_InvalidIndex when the center is outside the sampling grid.
 *
 * The sampling grid includes its minimum face and excludes its maximum face. A center on a shared face belongs to the
 * cell with the higher index.
 */
inline usize GetSourceIndex(const Axis& axis, usize refIndex)
{
  if(axis.identical_lattice)
  {
    return refIndex < axis.sample_dim ? refIndex : k_InvalidIndex;
  }
  const float64 refCenterIndex = static_cast<float64>(refIndex) + 0.5;
  const float64 center = std::fma(refCenterIndex, axis.reference_spacing, axis.origin_offset.first);
  const float64 position = (center + axis.origin_offset.second) / axis.sample_spacing;
  const float64 sampleDim = static_cast<float64>(axis.sample_dim);
  constexpr float64 k_Roundoff = 2 * std::numeric_limits<float64>::epsilon();
  if(!std::isfinite(position) || position < 0 || position > sampleDim * (1.0 + k_Roundoff))
  {
    return k_InvalidIndex;
  }
  const usize lower = position < sampleDim ? static_cast<usize>(position) : axis.sample_dim;
  const float64 fraction = position - static_cast<float64>(lower);
  const float64 tolerance = k_Roundoff * position;
  // A rounded multiply-add and division can put a center on the adjacent face. Resolve only that narrow interval.
  if(lower < axis.sample_dim && fraction > tolerance && 1.0 - fraction > tolerance)
  {
    return lower;
  }
  const usize face = fraction >= 0.5 && lower < axis.sample_dim ? lower + 1 : lower;
  if(IsBelowFace(refCenterIndex, axis, face))
  {
    return face == 0 ? k_InvalidIndex : face - 1;
  }
  return face < axis.sample_dim ? face : k_InvalidIndex;
}
} // namespace nx::core::grid_fusion
