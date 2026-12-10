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

#if 0
template <typename T>
Eigen::Matrix<T, 3, 3, Eigen::RowMajor> OrientationMatrixToGMatrix(const ebsdlib::OrientationMatrix<T>& oMatrix)
{
  if(oMatrix.size() != 9)
  {
    throw std::out_of_range("Orientation matrix has invalid size.");
  }
  Eigen::Matrix<T, 3, 3, Eigen::RowMajor> g1;
  g1(0, 0) = oMatrix[0];
  g1(0, 1) = oMatrix[1];
  g1(0, 2) = oMatrix[2];
  g1(1, 0) = oMatrix[3];
  g1(1, 1) = oMatrix[4];
  g1(1, 2) = oMatrix[5];
  g1(2, 0) = oMatrix[6];
  g1(2, 1) = oMatrix[7];
  g1(2, 2) = oMatrix[8];
  return g1;
}

template <typename T>
Eigen::Matrix<T, 3, 3, Eigen::RowMajor> OrientationMatrixToGMatrixTranspose(const ebsdlib::OrientationMatrix<T>& oMatrix)
{
  if(oMatrix.size() != 9)
  {
    throw std::out_of_range("Orientation matrix has invalid size.");
  }
  Eigen::Matrix<T, 3, 3, Eigen::RowMajor> g1t;
  g1t(0, 0) = oMatrix[0];
  g1t(0, 1) = oMatrix[3];
  g1t(0, 2) = oMatrix[6];
  g1t(1, 0) = oMatrix[1];
  g1t(1, 1) = oMatrix[4];
  g1t(1, 2) = oMatrix[7];
  g1t(2, 0) = oMatrix[2];
  g1t(2, 1) = oMatrix[5];
  g1t(2, 2) = oMatrix[8];
  return g1t;
}

template <typename T>
Eigen::Matrix<T, 3, 3, Eigen::RowMajor> EbsdLibMatrixToEigenMatrix(const ebsdlib::Matrix3X3<T>& ebsdMatrix)
{
  Eigen::Matrix<T, 3, 3, Eigen::RowMajor> eigenMatrix;
  eigenMatrix(0, 0) = ebsdMatrix[0];
  eigenMatrix(0, 1) = ebsdMatrix[1];
  eigenMatrix(0, 2) = ebsdMatrix[2];
  eigenMatrix(1, 0) = ebsdMatrix[3];
  eigenMatrix(1, 1) = ebsdMatrix[4];
  eigenMatrix(1, 2) = ebsdMatrix[5];
  eigenMatrix(2, 0) = ebsdMatrix[6];
  eigenMatrix(2, 1) = ebsdMatrix[7];
  eigenMatrix(2, 2) = ebsdMatrix[8];
  return eigenMatrix;
}


template <typename T>
Eigen::Matrix<T, 3, 3, Eigen::RowMajor> GMatrixToEigenMatrix(const T g[3][3])
{
  Eigen::Matrix<T, 3, 3, Eigen::RowMajor> eigenMatrix;
  eigenMatrix(0, 0) = g[0][0];
  eigenMatrix(0, 1) = g[0][1];
  eigenMatrix(0, 2) = g[0][2];
  eigenMatrix(1, 0) = g[1][0];
  eigenMatrix(1, 1) = g[1][1];
  eigenMatrix(1, 2) = g[1][2];
  eigenMatrix(2, 0) = g[2][0];
  eigenMatrix(2, 1) = g[2][1];
  eigenMatrix(2, 2) = g[2][2];
  return eigenMatrix;
}

template <typename T>
Eigen::Matrix<T, 3, 3, Eigen::RowMajor> GMatrixToEigenMatrixTranspose(const T oMatrix[3][3])
{
  Eigen::Matrix<T, 3, 3, Eigen::RowMajor> g1t;
  g1t(0, 0) = oMatrix[0];
  g1t(0, 1) = oMatrix[3];
  g1t(0, 2) = oMatrix[6];
  g1t(1, 0) = oMatrix[1];
  g1t(1, 1) = oMatrix[4];
  g1t(1, 2) = oMatrix[7];
  g1t(2, 0) = oMatrix[2];
  g1t(2, 1) = oMatrix[5];
  g1t(2, 2) = oMatrix[8];
  return g1t;
}
#endif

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
