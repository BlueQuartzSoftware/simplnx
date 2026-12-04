#pragma once

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"
#include "simplnx/Utilities/ImageProcessing/TerminalImageConversionReport.hpp"

#include <fmt/format.h>

#include <utility>

namespace nx::core::image_processing::detail
{
inline constexpr int32 k_CurvatureFlowNonFiniteIntegerOutput = -28802;
inline constexpr int32 k_CurvatureFlowClippedIntegerOutput = -28803;

/**
 * @brief Adds the Curvature Flow error for nonfinite integer output and warning for finite clipping.
 * @param state Counts recorded by the joined conversion workers.
 * @param result Existing execution diagnostics.
 * @return Execution diagnostics with any conversion error and warning.
 */
inline Result<> ReportCurvatureFlowConversion(const TerminalConversionState& state, Result<> result)
{
  return ReportTerminalImageConversion(state, std::move(result), "Curvature Flow", k_CurvatureFlowNonFiniteIntegerOutput, k_CurvatureFlowClippedIntegerOutput,
                                       "Reduce Time Step or use a floating-point input array to retain nonfinite results.",
                                       "The evolution may be unstable. Reduce Time Step and check downstream masks and segmentation for clipping plateaus.");
}

/**
 * @brief Reports the joined clipping and rejection counts for Smoothing Recursive Gaussian.
 * @tparam T Destination scalar type.
 * @param state Counts from the inspected output buffers.
 * @param result Prior execution diagnostics.
 * @return Execution diagnostics with any nonfinite integer error and clipping warning.
 */
template <class T>
Result<> ReportSmoothingGaussianConversion(const TerminalConversionState& state, Result<> result)
{
  if(state.nonFiniteCount() == 0 && state.clippedCount() == 0)
  {
    return result;
  }
  const auto name = fmt::format("Smoothing Recursive Gaussian (output type '{}')", DataTypeToString(GetDataType<T>()).view());
  return ReportTerminalImageConversion(state, std::move(result), name, k_SmoothingGaussianNonFiniteIntegerOutput, k_SmoothingGaussianClippedIntegerOutput,
                                       "Use a floating-point input array to retain nonfinite results.",
                                       "Review the output before thresholding or segmentation. Use a floating-point input to retain these values.");
}
} // namespace nx::core::image_processing::detail
