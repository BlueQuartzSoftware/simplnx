#include "ImageRotationUtilities.hpp"

#include <algorithm>
#include <cmath>

namespace nx::core::image_rotation_utilities
{
//------------------------------------------------------------------------------
FloatVec6Type DetermineMinMaxCoords(const BoundingBox3DfType& imageGeomBoundingBox, const Matrix4fRType& transformationMatrix)
{
  auto min = imageGeomBoundingBox.getMinPoint();
  auto max = imageGeomBoundingBox.getMaxPoint();
  /* clang-format off */
  std::vector<FloatVec3Type> imageGeomCornerCoords = {{min[0], min[1], min[2]},
                                                  {min[0], min[1], max[2]},
                                                  {min[0], max[1], min[2]},
                                                  {min[0], max[1], max[2]},
                                                  {max[0], min[1], min[2]},
                                                  {max[0], min[1], max[2]},
                                                  {max[0], max[1], min[2]},
                                                  {max[0], max[1], max[2]}};

  /* clang-format on */
  FloatVec6Type minMaxValues = {std::numeric_limits<float>::max(),  -std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                                -std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),  -std::numeric_limits<float>::max()};

  for(size_t i = 0; i < 8; i++)
  {
    const Eigen::Vector4f coords(imageGeomCornerCoords[i][0], imageGeomCornerCoords[i][1], imageGeomCornerCoords[i][2], 1.0F);

    Eigen::Vector4f newCoords = transformationMatrix * coords;

    minMaxValues[0] = std::min(newCoords[0], minMaxValues[0]);
    minMaxValues[1] = std::max(newCoords[0], minMaxValues[1]);

    minMaxValues[2] = std::min(newCoords[1], minMaxValues[2]);
    minMaxValues[3] = std::max(newCoords[1], minMaxValues[3]);

    minMaxValues[4] = std::min(newCoords[2], minMaxValues[4]);
    minMaxValues[5] = std::max(newCoords[2], minMaxValues[5]);
  }
  return minMaxValues;
}

//------------------------------------------------------------------------------
FloatVec6Type DetermineMinMaxCoords(const ImageGeom& imageGeometry, const Matrix4fRType& transformationMatrix)
{
  auto origImageGeomBox = imageGeometry.getBoundingBoxf();
  return DetermineMinMaxCoords(origImageGeomBox, transformationMatrix);
}

//------------------------------------------------------------------------------
float DetermineSpacing(const FloatVec3Type& spacing, const Eigen::Vector3f& axisNew)
{
  const float xAngle = std::abs(CosBetweenVectors(k_XAxis, axisNew));
  const float yAngle = std::abs(CosBetweenVectors(k_YAxis, axisNew));
  const float zAngle = std::abs(CosBetweenVectors(k_ZAxis, axisNew));

  const std::array<float, 3> axes = {xAngle, yAngle, zAngle};

  // NOLINTNEXTLINE(readability-qualified-auto) This is an iterator. It is a pointer only with some standard libraries.
  const auto maxElementIterPtr = std::ranges::max_element(axes);

  const size_t index = std::distance(axes.cbegin(), maxElementIterPtr);

  return spacing[index];
}

//------------------------------------------------------------------------------
RotateArgs CreateRotationArgs(const ImageGeom& imageGeom, const Matrix4fRType& transformationMatrix)
{
  const SizeVec3Type origDims = imageGeom.getDimensions();
  const FloatVec3Type spacing = imageGeom.getSpacing();

  const Matrix3fRType rotationMatrix = transformationMatrix.block(0, 0, 3, 3);

  FloatVec6Type minMaxCoords = DetermineMinMaxCoords(imageGeom, transformationMatrix);

  // Normalize each source column to distinguish grid rotations from general transforms.
  // A signed permutation has exactly one unit entry in each column and each row.
  // The filter checks raw entries with tolerance t. Accepted column norms are at least 1-t,
  // so normalized off-axis entries can be as large as t/(1-t).
  constexpr float32 k_RawGridTolerance = 1.0e-4F;
  constexpr float32 k_GridTolerance = k_RawGridTolerance / (1.0F - k_RawGridTolerance);
  bool isGridRotation = true;
  std::array<bool, 3> usedRows = {false, false, false};
  FloatVec3Type gridSpacing;
  for(int32 col = 0; col < 3; ++col)
  {
    const float32 scale = rotationMatrix.col(col).norm();
    if(!std::isfinite(scale) || scale <= 0.0F)
    {
      isGridRotation = false;
      break;
    }
    const Eigen::Vector3f normalized = rotationMatrix.col(col) / scale;
    Eigen::Index sourceRow = 0;
    normalized.cwiseAbs().maxCoeff(&sourceRow);
    if(usedRows[sourceRow] || std::abs(std::abs(normalized[sourceRow]) - 1.0F) > k_GridTolerance)
    {
      isGridRotation = false;
      break;
    }
    usedRows[sourceRow] = true;
    // Preserve the classified source axis and its scale for this output row.
    gridSpacing[sourceRow] = spacing[col] * scale;
    for(int32 row = 0; row < 3; ++row)
    {
      if(row != sourceRow && std::abs(normalized[row]) > k_GridTolerance)
      {
        isGridRotation = false;
      }
    }
  }

  FloatVec3Type outputSpacing;
  if(isGridRotation)
  {
    outputSpacing = gridSpacing;
  }
  else
  {
    // Keep the column-based spacing rule for off-axis rotations and general transforms.
    const Eigen::Vector3f xAxisNew = rotationMatrix * k_XAxis;
    const Eigen::Vector3f yAxisNew = rotationMatrix * k_YAxis;
    const Eigen::Vector3f zAxisNew = rotationMatrix * k_ZAxis;

    FloatVec3Type transformScale = {(rotationMatrix * k_XAxis).norm(), (rotationMatrix * k_YAxis).norm(), (rotationMatrix * k_ZAxis).norm()};

    outputSpacing = {DetermineSpacing(spacing, xAxisNew) * transformScale[0], DetermineSpacing(spacing, yAxisNew) * transformScale[1], DetermineSpacing(spacing, zAxisNew) * transformScale[2]};
  }

  USizeVec3Type outputDims = {static_cast<IGeometry::MeshIndexType>(std::nearbyint((minMaxCoords[1] - minMaxCoords[0]) / outputSpacing[0])),
                              static_cast<IGeometry::MeshIndexType>(std::nearbyint((minMaxCoords[3] - minMaxCoords[2]) / outputSpacing[1])),
                              static_cast<IGeometry::MeshIndexType>(std::nearbyint((minMaxCoords[5] - minMaxCoords[4]) / outputSpacing[2]))};

  if(outputDims[0] == 0)
  {
    outputDims[0] = static_cast<IGeometry::MeshIndexType>(1);
  }
  if(outputDims[1] == 0)
  {
    outputDims[1] = static_cast<IGeometry::MeshIndexType>(1);
  }
  if(outputDims[2] == 0)
  {
    outputDims[2] = static_cast<IGeometry::MeshIndexType>(1);
  }

  RotateArgs params;

  params.original_dims = imageGeom.getDimensions();
  params.original_spacing = imageGeom.getSpacing();
  params.original_origin = imageGeom.getOrigin();

  params.xp = static_cast<int64>(origDims[0]);
  params.x_res = spacing[0];
  params.yp = static_cast<int64>(origDims[1]);
  params.y_res = spacing[1];
  params.zp = static_cast<int64>(origDims[2]);
  params.z_res = spacing[2];

  params.transformed_dims = outputDims;       //{xpNew, ypNew, zpNew};
  params.transformed_spacing = outputSpacing; //{xResNew, yResNew, zResNew};
  params.transformed_origin = {minMaxCoords[0], minMaxCoords[2], minMaxCoords[4]};

  params.output_dims = outputDims;
  params.output_spacing = outputSpacing;

  params.output_x_min = minMaxCoords[0];
  params.output_y_min = minMaxCoords[2];
  params.output_z_min = minMaxCoords[4];

  return params;
}

//------------------------------------------------------------------------------
std::string GenerateTransformationMatrixDescription(const Matrix4fRType& transform)
{
  std::stringstream out;

  out << fmt::format("| {:+f}  {:+f}  {:+f}  {:+f} |", transform(0, 0), transform(0, 1), transform(0, 2), transform(0, 3)) << "\n"
      << fmt::format("| {:+f}  {:+f}  {:+f}  {:+f} |", transform(1, 0), transform(1, 1), transform(1, 2), transform(1, 3)) << "\n"
      << fmt::format("| {:+f}  {:+f}  {:+f}  {:+f} |", transform(2, 0), transform(2, 1), transform(2, 2), transform(2, 3)) << "\n"
      << fmt::format("| {:+f}  {:+f}  {:+f}  {:+f} |", transform(3, 0), transform(3, 1), transform(3, 2), transform(3, 3)) << '\n';

  return out.str();
}

//------------------------------------------------------------------------------
Matrix4fRType CopyPrecomputedToTransformationMatrix(const AbstractDataStore<float32>& precomputed)
{
  Matrix4fRType transformationMatrix;
  transformationMatrix.fill(0.0F);

  for(int64_t rowIndex = 0; rowIndex < 4; rowIndex++)
  {
    for(int64_t colIndex = 0; colIndex < 4; colIndex++)
    {
      transformationMatrix(rowIndex, colIndex) = precomputed[4 * rowIndex + colIndex];
    }
  }
  return transformationMatrix;
}

//------------------------------------------------------------------------------
Matrix4fRType GenerateManualTransformationMatrix(const DynamicTableParameter::ValueType& tableData)
{
  Matrix4fRType transformationMatrix;
  transformationMatrix.fill(0.0F);

  for(int64_t rowIndex = 0; rowIndex < 4; rowIndex++)
  {
    const std::vector<double>& row = tableData[rowIndex];
    for(int64_t colIndex = 0; colIndex < 4; colIndex++)
    {
      transformationMatrix(rowIndex, colIndex) = static_cast<float>(row[colIndex]);
    }
  }
  return transformationMatrix;
}

//------------------------------------------------------------------------------
namespace
{
constexpr int32 k_RotationLength = -86050;
constexpr int32 k_RotationNonfiniteAxis = -86051;
constexpr int32 k_RotationZeroAxis = -86052;
constexpr int32 k_RotationNonfiniteAngle = -86053;
} // namespace

//------------------------------------------------------------------------------
Result<> ValidateRotationAxisAngle(const VectorFloat32ParameterType::ValueType& axisAngle, std::string_view parameterName)
{
  if(axisAngle.size() != 4)
  {
    return MakeErrorResult(k_RotationLength, fmt::format("Parameter '{}' must contain 4 values (XYZ axis and angle), but contains {}.", parameterName, axisAngle.size()));
  }
  for(usize axis = 0; axis < 3; ++axis)
  {
    if(!std::isfinite(axisAngle[axis]))
    {
      return MakeErrorResult(k_RotationNonfiniteAxis, fmt::format("Parameter '{}' {} axis value {} must be finite.", parameterName, "XYZ"[axis], axisAngle[axis]));
    }
  }
  if(axisAngle[0] == 0 && axisAngle[1] == 0 && axisAngle[2] == 0)
  {
    return MakeErrorResult(k_RotationZeroAxis, fmt::format("Parameter '{}' XYZ axis [{}, {}, {}] must be nonzero.", parameterName, axisAngle[0], axisAngle[1], axisAngle[2]));
  }
  if(!std::isfinite(axisAngle[3]))
  {
    return MakeErrorResult(k_RotationNonfiniteAngle, fmt::format("Parameter '{}' angle value {} degrees must be finite.", parameterName, axisAngle[3]));
  }
  return {};
}

//------------------------------------------------------------------------------
Matrix4fRType GenerateRotationTransformationMatrix(const VectorFloat32ParameterType::ValueType& pRotationValue)
{
  Matrix4fRType transformationMatrix;
  if(ValidateRotationAxisAngle(pRotationValue, "Rotation").invalid())
  {
    transformationMatrix.fill(std::numeric_limits<float32>::quiet_NaN());
    return transformationMatrix;
  }
  transformationMatrix.fill(0.0F);

  // Convert Degrees to Radians for the last element
  const float rotAngle = pRotationValue[3] * nx::core::constants::k_PiOver180F;
  // Ensure the axis part is normalized
  // Scaling in float64 avoids squared-norm overflow and subnormal loss.
  std::array<float64, 3> axis = {pRotationValue[0], pRotationValue[1], pRotationValue[2]};
  const float64 largest = std::max({std::abs(axis[0]), std::abs(axis[1]), std::abs(axis[2])});
  for(auto& component : axis)
  {
    component /= largest;
  }
  const float64 norm = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
  const FloatVec3Type normalizedAxis = {static_cast<float32>(axis[0] / norm), static_cast<float32>(axis[1] / norm), static_cast<float32>(axis[2] / norm)};

  const float cosTheta = std::cos(rotAngle);
  const float oneMinusCosTheta = 1 - cosTheta;
  const float sinTheta = std::sin(rotAngle);

  // First Row:
  transformationMatrix(0) = normalizedAxis[0] * normalizedAxis[0] * (oneMinusCosTheta) + cosTheta;
  transformationMatrix(1) = normalizedAxis[1] * normalizedAxis[0] * (oneMinusCosTheta) - (normalizedAxis[2] * sinTheta);
  transformationMatrix(2) = normalizedAxis[2] * normalizedAxis[0] * (oneMinusCosTheta) + (normalizedAxis[1] * sinTheta);
  transformationMatrix(3) = 0.0F;

  // Second Row:
  transformationMatrix(4) = normalizedAxis[0] * normalizedAxis[1] * (oneMinusCosTheta) + (normalizedAxis[2] * sinTheta);
  transformationMatrix(5) = normalizedAxis[1] * normalizedAxis[1] * (oneMinusCosTheta) + cosTheta;
  transformationMatrix(6) = normalizedAxis[2] * normalizedAxis[1] * (oneMinusCosTheta) - (normalizedAxis[0] * sinTheta);
  transformationMatrix(7) = 0.0F;

  // Third Row:
  transformationMatrix(8) = normalizedAxis[0] * normalizedAxis[2] * (oneMinusCosTheta) - (normalizedAxis[1] * sinTheta);
  transformationMatrix(9) = normalizedAxis[1] * normalizedAxis[2] * (oneMinusCosTheta) + (normalizedAxis[0] * sinTheta);
  transformationMatrix(10) = normalizedAxis[2] * normalizedAxis[2] * (oneMinusCosTheta) + cosTheta;
  transformationMatrix(11) = 0.0F;

  // Fourth Row:
  transformationMatrix(12) = 0.0F;
  transformationMatrix(13) = 0.0F;
  transformationMatrix(14) = 0.0F;
  transformationMatrix(15) = 1.0F;
  return transformationMatrix;
}

//------------------------------------------------------------------------------
Matrix4fRType GenerateTranslationTransformationMatrix(const VectorFloat32ParameterType::ValueType& pTranslationValue)
{
  Matrix4fRType transformationMatrix = Matrix4fRType::Identity();
  transformationMatrix(0, 3) = pTranslationValue[0];
  transformationMatrix(1, 3) = pTranslationValue[1];
  transformationMatrix(2, 3) = pTranslationValue[2];
  return transformationMatrix;
}

//------------------------------------------------------------------------------
Matrix4fRType GenerateScaleTransformationMatrix(const VectorFloat32ParameterType::ValueType& pScaleValue)
{
  Matrix4fRType transformationMatrix;
  transformationMatrix.fill(0.0F);
  transformationMatrix(0, 0) = pScaleValue[0];
  transformationMatrix(1, 1) = pScaleValue[1];
  transformationMatrix(2, 2) = pScaleValue[2];
  transformationMatrix(3, 3) = 1.0f;
  return transformationMatrix;
}

namespace
{
template <class T>
constexpr T Square(T value) noexcept
{
  return value * value;
}
} // namespace

/**
 * @brief This function will figure out which octant that the interpolation values should be copied from.
 * @param params
 * @param centerPoint The center point of the target voxel
 * @param coord The coordinate that will be interpolated.
 * @return
 */
size_t FindOctant(const RotateArgs& params, const FloatVec3Type& centerPoint, const Eigen::Array4f& coord)
{
  const float xResHalf = params.x_res * 0.5F;
  const float yResHalf = params.y_res * 0.5F;
  const float zResHalf = params.z_res * 0.5F;

  // Form the 8 corner coords for the voxel
  /* clang-format off */
  std::array<FloatVec3Type, 8> unitSquareCoords = {
  /* P1 */ FloatVec3Type(centerPoint[0]-xResHalf, centerPoint[1]-yResHalf, centerPoint[2]-zResHalf),
  /* P2 */ FloatVec3Type(centerPoint[0]+xResHalf, centerPoint[1]-yResHalf, centerPoint[2]-zResHalf),
  /* P3 */ FloatVec3Type(centerPoint[0]+xResHalf, centerPoint[1]+yResHalf, centerPoint[2]-zResHalf),
  /* P4 */ FloatVec3Type(centerPoint[0]-xResHalf, centerPoint[1]+yResHalf, centerPoint[2]-zResHalf),
  /* P5 */ FloatVec3Type(centerPoint[0]-xResHalf, centerPoint[1]-yResHalf, centerPoint[2]+zResHalf),
  /* P6 */ FloatVec3Type(centerPoint[0]+xResHalf, centerPoint[1]-yResHalf, centerPoint[2]+zResHalf),
  /* P7 */ FloatVec3Type(centerPoint[0]+xResHalf, centerPoint[1]+yResHalf, centerPoint[2]+zResHalf),
  /* P8 */ FloatVec3Type(centerPoint[0]-xResHalf, centerPoint[1]+yResHalf, centerPoint[2]+zResHalf),
  };
  /* clang-format on */

  //  Now figure out which corner the inverse transformed point is closest to
  //  this will give us which octant the point lies.
  float minDistance = std::numeric_limits<float>::max();
  size_t minIndex = 0;
  for(size_t i = 0; i < 8; i++)
  {
    float const distance = Square(unitSquareCoords[i][0] - coord[0]) + Square(unitSquareCoords[i][1] - coord[1]) + Square(unitSquareCoords[i][2] - coord[2]);

    if(distance < minDistance)
    {
      minDistance = distance;
      minIndex = i;
    }
  }

  return minIndex;
}
} // namespace nx::core::image_rotation_utilities
