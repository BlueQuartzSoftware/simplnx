#pragma once

#include "OrientationAnalysis/OrientationAnalysis_export.hpp"

#include "simplnx/Common/Types.hpp"

#include <EbsdLib/Core/EbsdLibConstants.h>
#include <EbsdLib/Orientation/OrientationMatrix.hpp>

#include <Eigen/Dense>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>

namespace nx::core::orientation_utilities
{
/**
 * @brief Returns the number of spiral directions generated before selecting a hemisphere.
 * @param hemisphereCount Requested number of sampling points on a hemisphere.
 * @return Twice the requested count, exact for the entire Int32 parameter range.
 */
constexpr int64 WholeSphereSampleCount(int32 hemisphereCount)
{
  return 2 * static_cast<int64>(hemisphereCount);
}

/**
 *
 * @param crystalStructureType
 * @return
 */
std::string CrystalStructureEnumToString(uint32_t crystalStructureType);

using Matrix3fRType = Eigen::Matrix<float, 3, 3, Eigen::RowMajor>;
using Matrix3dRType = Eigen::Matrix<double, 3, 3, Eigen::RowMajor>;

/**
 * @brief Converts ordered principal-axis rows to Euler angles in radians.
 * @param frame Specifies an orthonormal frame in row-major order.
 * @return Euler angles of a proper rotation with the same ordered axis lines.
 * @details If the determinant is negative, the conversion negates the third row.
 */
ORIENTATIONANALYSIS_EXPORT std::array<float64, 3> PrincipalAxisFrameToEuler(Matrix3dRType frame);

using Matrix1dRType = Eigen::Matrix<double, 3, 1, Eigen::RowMajor>;
using Matrix1fRType = Eigen::Matrix<float, 3, 1, Eigen::RowMajor>;

/**
 * @brief Normalizes an axis or direction that a parameter gives.
 *
 * The components are divided by the largest absolute component before the length is computed, so a finite direction
 * does not overflow or underflow during normalization.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 * @return The unit vector, or std::nullopt when a component is NaN or infinite or every component is 0.
 */
inline std::optional<std::array<double, 3>> NormalizeDirection(double x, double y, double z)
{
  if(!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
  {
    return std::nullopt;
  }
  const double largest = std::max({std::abs(x), std::abs(y), std::abs(z)});
  if(largest == 0.0)
  {
    return std::nullopt;
  }
  const double scaledX = x / largest;
  const double scaledY = y / largest;
  const double scaledZ = z / largest;
  const double length = std::sqrt(scaledX * scaledX + scaledY * scaledY + scaledZ * scaledZ);
  return std::array<double, 3>{scaledX / length, scaledY / length, scaledZ / length};
}

} // namespace nx::core::orientation_utilities
