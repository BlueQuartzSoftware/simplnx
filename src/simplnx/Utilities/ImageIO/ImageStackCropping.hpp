#pragma once

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Parameters/CropGeometryParameter.hpp"
#include "simplnx/Utilities/ImageIO/ImageIOEnums.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageGeometryCrop.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>

namespace nx::core
{

/**
 * @brief Converts a physical Z minimum to a slice index, clamping below-origin values to zero.
 * @param zMinPhys Physical minimum of a validated, overlapping crop range.
 * @param originZ Z origin before cropping.
 * @param spacingZ Positive Z spacing before cropping.
 * @return Index of the first retained slice.
 */
inline usize ComputePhysicalZMinimumIndex(float64 zMinPhys, float64 originZ, float64 spacingZ)
{
  return zMinPhys >= originZ ? static_cast<usize>(std::floor((zMinPhys - originZ) / spacingZ)) : 0;
}

/**
 * @brief Computes the Z dimension an image stack has once its Z cropping is applied.
 *
 * Voxel bounds are inclusive slice indices. Physical bounds use the full-stack origin and spacing before cropping.
 * Enabled overrides apply only in Preprocessed mode. Otherwise, the helper uses origin 0 and spacing 1. The
 * templated containers preserve each filter's origin and spacing values without narrowing. The calculations use
 * float64.
 *
 * @tparam VectorT Container of the origin and spacing components, indexable and at least 3 long
 * @param croppingOptions Cropping configuration taken from the filter's arguments
 * @param zDim Uncropped Z dimension, normally the number of input files
 * @param origin Image origin override
 * @param spacing Image spacing override
 * @param shouldChangeOrigin Whether the filter was asked to override the origin
 * @param shouldChangeSpacing Whether the filter was asked to override the spacing
 * @param originSpacingProcessing Whether overrides apply before or after cropping
 * @return Cropped Z dimension and bounds-clamping warnings, or crop-validation errors.
 */
template <class VectorT>
Result<usize> ComputeCroppedZDimension(const CropGeometryParameter::CropValues& croppingOptions, usize zDim, const VectorT& origin, const VectorT& spacing, bool shouldChangeOrigin,
                                       bool shouldChangeSpacing, OriginSpacingProcessing originSpacingProcessing)
{
  if(!croppingOptions.crop_z)
  {
    return {zDim};
  }

  if(croppingOptions.type == CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume)
  {
    // Voxel-based Z cropping: zBoundVoxels are inclusive indices
    const auto zMin = static_cast<usize>(croppingOptions.z_bound_voxels[0]);
    const auto zMax = static_cast<usize>(croppingOptions.z_bound_voxels[1]);
    if(zMax >= zMin)
    {
      zDim = zMax - zMin + 1;
    }
    return {zDim};
  }

  if(croppingOptions.type == CropGeometryParameter::CropValues::TypeEnum::PhysicalSubvolume)
  {
    const float64 zMinPhys = croppingOptions.z_bound_physical[0];
    const float64 zMaxPhys = croppingOptions.z_bound_physical[1];
    if(std::isnan(zMinPhys) || std::isnan(zMaxPhys))
    {
      return MakeErrorResult<usize>(-23526,
                                    fmt::format("Invalid Z cropping range: the physical Z bounds [{} to {}] contain a NaN value. Set both Z crop values to finite numbers.", zMinPhys, zMaxPhys));
    }

    const float64 originZ = (shouldChangeOrigin && originSpacingProcessing == OriginSpacingProcessing::Preprocessed) ? origin[2] : 0;
    const float64 spacingZ = (shouldChangeSpacing && originSpacingProcessing == OriginSpacingProcessing::Preprocessed) ? spacing[2] : 1;

    if(zMaxPhys < zMinPhys)
    {
      return MakeErrorResult<usize>(-23520, "Invalid Z cropping range: the maximum physical Z value is smaller than the minimum. Please ensure the start Z is less than or equal to the end Z.");
    }

    if(!(spacingZ > 0))
    {
      return MakeErrorResult<usize>(-23521, fmt::format("Invalid Z spacing ({}). The Z spacing must be greater than zero to apply physical cropping.", spacingZ));
    }

    const float64 upperBoundZ = static_cast<float64>(zDim) * spacingZ + originZ;
    if(zMinPhys > upperBoundZ)
    {
      return MakeErrorResult<usize>(-23522,
                                    fmt::format("The minimum Z cropping value ({}) is outside the image bounds. Valid Z range is [{} to {}] in physical units.", zMinPhys, originZ, upperBoundZ));
    }

    if(zMaxPhys < originZ)
    {
      return MakeErrorResult<usize>(-23523,
                                    fmt::format("The maximum Z cropping value ({}) is outside the image bounds. Valid Z range is [{} to {}] in physical units.", zMaxPhys, originZ, upperBoundZ));
    }

    const auto zMinIndex = ComputePhysicalZMinimumIndex(zMinPhys, originZ, spacingZ);
    if(zMinIndex >= zDim)
    {
      return MakeErrorResult<usize>(
          -23524, fmt::format("The minimum Z cropping value ({}) converts to slice index {} which is outside the valid slice index range [0 to {}].", zMinPhys, zMinIndex, (zDim > 0 ? zDim - 1 : 0)));
    }

    const auto zMaxIndex = zMaxPhys < upperBoundZ ? std::min(static_cast<usize>(std::floor((zMaxPhys - originZ) / spacingZ)), zDim - 1) : zDim - 1;
    Result<usize> result{zMaxIndex - zMinIndex + 1};
    if(zMinPhys < originZ)
    {
      result.warnings().push_back(
          {k_CropMinimumClamped, fmt::format("The Z minimum crop value {} is less than the Z minimum bounds value of {}. The filter will use the minimum bounds value instead.", zMinPhys, originZ)});
    }
    if(zMaxPhys > upperBoundZ)
    {
      result.warnings().push_back(
          {k_CropMaximumClamped,
           fmt::format("The Z maximum crop value {} is greater than the Z maximum bounds value of {}. The filter will use the maximum bounds value instead.", zMaxPhys, upperBoundZ)});
    }
    return result;
  }

  return {zDim};
}

} // namespace nx::core
