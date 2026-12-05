#pragma once

#include "TerminalConversionDiagnostics.hpp"

#include "simplnx/Utilities/ImageProcessing/RecursiveGaussianEngine.hpp"

#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace nx::core::image_processing::detail
{
/**
 * @brief Runs the bounded Y then X smoothing cascade on a plane.
 * @tparam T Input and output scalar type.
 * @tparam WorkStoreT Float32 intermediate store.
 * @tparam CheckpointStoreT Store for recurrence checkpoints.
 * @param input Source image.
 * @param output Same-type destination image.
 * @param work Intermediate Float32 values for a tiled plane.
 * @param checkpoints Recurrence state between blocks.
 * @param dims Image dimensions with one Z plane.
 * @param spacing Final geometry spacing.
 * @param sigma Three-entry Sigma vector with validated active components.
 * @param normalizeAcrossScale Order-zero normalization selection.
 * @param plan Bounded workspace layout.
 * @param shouldCancel Request to stop before publishing another block.
 * @param messageHandler Receives pass progress.
 * @param inputName Input array for a failed read.
 * @param outputName Output array and type for a failed write.
 * @return Transfer diagnostics and the combined terminal conversion report.
 */
template <class T, class WorkStoreT, class CheckpointStoreT>
Result<> ApplySmoothingRecursiveGaussian2D(const AbstractDataStore<T>& input, AbstractDataStore<T>& output, WorkStoreT& work, CheckpointStoreT& checkpoints, const SizeVec3Type& dims,
                                           const FloatVec3Type& spacing, const std::vector<float64>& sigma, bool normalizeAcrossScale, const detail::RecursiveGaussian2DBufferPlan& plan,
                                           const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler, std::string_view inputName = "input array",
                                           std::string_view outputName = "output array")
{
  detail::TerminalConversionState conversionState(output.getSize());
  std::vector<T> outputBuffer;
  auto terminalSink = [&](usize yBegin, usize xBegin, usize rowCount, usize columnCount, nonstd::span<float32> filtered, nonstd::span<float32>) -> Result<> {
    if constexpr(std::is_same_v<T, float32>)
    {
      return detail::WithRecursiveGaussianContext(
          image_processing::WriteRecursiveGaussian2DBlock<float32>(output, dims[0], yBegin, xBegin, rowCount, columnCount, nonstd::span<const float32>(filtered.data(), filtered.size()), shouldCancel),
          "write", outputName);
    }
    else
    {
      outputBuffer.resize(filtered.size());
      if(!detail::ConvertTerminalImageBuffer<T>(nonstd::span<const float32>(filtered.data(), filtered.size()), nonstd::span<T>(outputBuffer.data(), outputBuffer.size()), (yBegin * dims[0]) + xBegin,
                                                conversionState, shouldCancel, columnCount, dims[0]))
      {
        return {};
      }
      return detail::WithRecursiveGaussianContext(
          image_processing::WriteRecursiveGaussian2DBlock<T>(output, dims[0], yBegin, xBegin, rowCount, columnCount, nonstd::span<const T>(outputBuffer.data(), outputBuffer.size()), shouldCancel),
          "write", outputName);
    }
  };
  const RecursiveGaussianPlaneAxis smoothY{
      .axis = 1, .sigma = sigma[1], .spacing = static_cast<double>(spacing[1]), .order = 0, .normalize_across_scale = normalizeAcrossScale, .checked_smoothing = true};
  const RecursiveGaussianPlaneAxis smoothX{
      .axis = 0, .sigma = sigma[0], .spacing = static_cast<double>(spacing[0]), .order = 0, .normalize_across_scale = normalizeAcrossScale, .checked_smoothing = true};
  Result<> result = RecursiveGaussian2DYXCascadeToSink<T>(input, work, checkpoints, dims, smoothY, smoothX, plan, shouldCancel, messageHandler, terminalSink, inputName);
  return detail::ReportSmoothingGaussianConversion<T>(conversionState, std::move(result));
}
} // namespace nx::core::image_processing::detail
