#include "NXImageProcessing/utils/ImageFilterExecutors.hpp"

#include "NXImageProcessing/utils/SmoothingRecursiveGaussian2D.hpp"
#include "NXImageProcessing/utils/TerminalConversionDiagnostics.hpp"

#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/DiscreteGaussianEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/GradientMagnitudeEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingFilterUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/RecursiveGaussianEngine.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <fmt/format.h>
#include <memory>
#include <new>
#include <nonstd/span.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace nx::core::image_processing
{
namespace detail
{
Result<> ValidateSmoothingGaussianAxisSigma(float64 sigma, std::string_view axisName, const DataPath& imageGeomPath)
{
  constexpr int32 k_SmoothingGaussianInvalidSigma = -23630;
  if(!std::isfinite(sigma) || sigma <= 0)
  {
    return MakeErrorResult(
        k_SmoothingGaussianInvalidSigma,
        fmt::format("Smoothing Recursive Gaussian received Sigma {} for active axis {} of Image Geometry '{}'. Set Sigma to a finite positive value.", sigma, axisName, imageGeomPath.toString()));
  }
  return {};
}

namespace
{
/**
 * @brief Opens Gaussian scratch and appends the provider diagnostics in operation order.
 * @tparam T Value or checkpoint record type.
 * @param count Scratch store capacity.
 * @param batch Maximum records in one transfer.
 * @param shouldCancel Cancellation flag shared with the scratch store.
 * @param name Scratch role for a creation failure.
 * @param accumulated Diagnostics from this and earlier setup operations.
 * @return The opened scratch store, or null on failure.
 */
template <class T>
std::unique_ptr<GaussianTemporaryStore<T>> OpenGaussianScratch(usize count, usize batch, const std::atomic_bool& shouldCancel, std::string_view name, Result<>& accumulated)
{
  auto result = CreateGaussianTemporaryStore<T>(count, batch, shouldCancel);
  auto storePtr = result.valid() ? std::move(result.value()) : nullptr;
  AccumulateTransferResult(accumulated, WithRecursiveGaussianContext(ConvertResult(std::move(result)), "creation", name));
  return storePtr;
}

/**
 * @brief Checks controls that depend on the final geometry before starting the cascade.
 * @details Preflight validates the three-entry Sigma vector and the X and Y components.
 * @param sigma Sigma components in X, Y, Z order.
 * @param spacing Spacings on the final image geometry.
 * @param dims Final dimensions that determine whether to use Z.
 * @param imageGeomPath Geometry to identify in a diagnostic.
 * @return The first invalid active-axis control or coefficient set.
 */
Result<> ValidateSmoothingGaussianGeometry(const std::vector<float64>& sigma, const FloatVec3Type& spacing, const SizeVec3Type& dims, const DataPath& imageGeomPath)
{
  constexpr int32 k_SmoothingGaussianInvalidSpacing = -23631;
  constexpr int32 k_SmoothingGaussianInvalidScale = -23632;
  constexpr int32 k_SmoothingGaussianInvalidCoefficients = -23633;
  constexpr std::array<std::string_view, 3> k_AxisNames{"X", "Y", "Z"};
  const usize axisCount = dims[2] > 1 ? 3 : 2;
  for(usize axis = 0; axis < axisCount; ++axis)
  {
    if(axis == 2)
    {
      auto result = ValidateSmoothingGaussianAxisSigma(sigma[axis], k_AxisNames[axis], imageGeomPath);
      if(result.invalid())
      {
        return result;
      }
    }
    if(!(spacing[axis] > 1.0e-8))
    {
      return MakeErrorResult(k_SmoothingGaussianInvalidSpacing,
                             fmt::format("Smoothing Recursive Gaussian received spacing {} for active axis {} of Image Geometry '{}'. Use spacing greater than 1e-8.", spacing[axis], k_AxisNames[axis],
                                         imageGeomPath.toString()));
    }
    const float64 scale = sigma[axis] / static_cast<float64>(spacing[axis]);
    if(!std::isfinite(scale) || scale <= 0)
    {
      return MakeErrorResult(
          k_SmoothingGaussianInvalidScale,
          fmt::format("Smoothing Recursive Gaussian formed effective scale {} on active axis {} of Image Geometry '{}' (Sigma {}, spacing {}). Choose values whose ratio is finite and positive.",
                      scale, k_AxisNames[axis], imageGeomPath.toString(), sigma[axis], spacing[axis]));
    }
    const auto c = ComputeRecursiveGaussianCoefficients(sigma[axis], spacing[axis], 0, false);
    const std::array<float64, 20> values{c.n0, c.n1, c.n2, c.n3, c.d1, c.d2, c.d3, c.d4, c.m1, c.m2, c.m3, c.m4, c.bn1, c.bn2, c.bn3, c.bn4, c.bm1, c.bm2, c.bm3, c.bm4};
    if(!std::ranges::all_of(values, [](float64 value) { return std::isfinite(value); }))
    {
      return MakeErrorResult(k_SmoothingGaussianInvalidCoefficients, fmt::format("Smoothing Recursive Gaussian formed nonfinite coefficients on active axis {} of Image Geometry '{}' (Sigma {}, "
                                                                                 "spacing {}, effective scale {}). Choose different Sigma or spacing values.",
                                                                                 k_AxisNames[axis], imageGeomPath.toString(), sigma[axis], spacing[axis], scale));
    }
  }
  return {};
}

/**
 * @brief 3-D out-of-core route for GradientMagnitudeRecursiveGaussian. All three axis cascades below read and write
 *        @p rawAccumulator, not @p accumulator: every Set/Accumulate call and the dim-2 terminal sink (which fuses
 *        the final square root) target the raw scratch, so the real output store is touched only once, at the very
 *        end, when the finished values are streamed into it via MaterializeGaussianTemporaryStore. @p AccStoreT is a
 *        template parameter (rather than a fixed GaussianTemporaryStore<float32>) so the working-data-format route
 *        can pass @p accumulator itself as @p rawAccumulator -- in that case AccStoreT is AbstractDataStore<float32>,
 *        the compile-time check below skips the redundant final copy, and behavior is identical to writing directly
 *        into @p accumulator throughout.
 */
template <class T, class WorkStoreT, class AccStoreT>
Result<> ApplyGradientMagnitudeRecursiveGaussian3D(const AbstractDataStore<T>& input, AbstractDataStore<float32>& accumulator, AccStoreT& rawAccumulator, WorkStoreT& work, const SizeVec3Type& dims,
                                                   const FloatVec3Type& spacing, float64 sigma, bool normalizeAcrossScale, const std::atomic_bool& shouldCancel,
                                                   const IFilter::MessageHandler& messageHandler)
{
  Result<> accumulated;
  for(uint32 dim = 0; dim < 3; ++dim)
  {
    if(shouldCancel)
    {
      return accumulated;
    }
    std::vector<float32> accumulatorPlane(dim == 2 ? dims[0] * dims[1] : 0);
    auto terminalSink = [&](usize planeOffset, nonstd::span<float32> filteredPlane) -> Result<> {
      const double derivativeSpacing = static_cast<double>(spacing[dim]);
      if(dim == 0)
      {
        for(float32& value : filteredPlane)
        {
          const double derivative = static_cast<double>(value) / derivativeSpacing;
          value = static_cast<float32>(derivative * derivative);
        }
        return rawAccumulator.copyFromBuffer(planeOffset, nonstd::span<const float32>(filteredPlane.data(), filteredPlane.size()));
      }
      Result<> transfer = rawAccumulator.copyIntoBuffer(planeOffset, nonstd::span<float32>(accumulatorPlane.data(), filteredPlane.size()));
      if(transfer.invalid() || shouldCancel)
      {
        return transfer;
      }
      for(usize index = 0; index < filteredPlane.size(); ++index)
      {
        const double derivative = static_cast<double>(filteredPlane[index]) / derivativeSpacing;
        accumulatorPlane[index] = static_cast<float32>(static_cast<double>(accumulatorPlane[index]) + derivative * derivative);
        if(dim == 2)
        {
          accumulatorPlane[index] = static_cast<float32>(std::sqrt(static_cast<double>(accumulatorPlane[index])));
        }
      }
      AccumulateTransferResult(transfer, rawAccumulator.copyFromBuffer(planeOffset, nonstd::span<const float32>(accumulatorPlane.data(), filteredPlane.size())));
      return transfer;
    };

    if(dim < 2)
    {
      const uint32 otherAxis = dim == 0 ? 1u : 0u;
      const RecursiveGaussianPlaneAxis derivative{.axis = dim, .sigma = sigma, .spacing = static_cast<double>(spacing[dim]), .order = 1, .normalize_across_scale = normalizeAcrossScale};
      const RecursiveGaussianPlaneAxis smoothing{.axis = otherAxis, .sigma = sigma, .spacing = static_cast<double>(spacing[otherAxis]), .order = 0, .normalize_across_scale = normalizeAcrossScale};
      auto workSink = [&](usize planeOffset, nonstd::span<float32> filteredPlane) { return work.copyFromBuffer(planeOffset, nonstd::span<const float32>(filteredPlane.data(), filteredPlane.size())); };
      if(AccumulateTransferResult(accumulated, RecursiveGaussianXYPlaneCascadeToSink<T>(input, dims, derivative, smoothing, shouldCancel, messageHandler, workSink));
         accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
      if(AccumulateTransferResult(accumulated, RecursiveGaussianAxisPass<float32>(work, work, dims, 2, sigma, static_cast<double>(spacing[2]), 0, normalizeAcrossScale, shouldCancel, messageHandler));
         accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
      if(dim == 0)
      {
        if(AccumulateTransferResult(accumulated, SetSquaredOverSpacing(rawAccumulator, work, static_cast<double>(spacing[dim]), shouldCancel)); accumulated.invalid() || shouldCancel)
        {
          return accumulated;
        }
      }
      else if(AccumulateTransferResult(accumulated, AccumulateSquaredOverSpacing(rawAccumulator, work, static_cast<double>(spacing[dim]), shouldCancel)); accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
      continue;
    }

    if(AccumulateTransferResult(accumulated, RecursiveGaussianAxisPass<T>(input, work, dims, 2, sigma, static_cast<double>(spacing[2]), 1, normalizeAcrossScale, shouldCancel, messageHandler));
       accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    const RecursiveGaussianPlaneAxis smoothX{.axis = 0, .sigma = sigma, .spacing = static_cast<double>(spacing[0]), .order = 0, .normalize_across_scale = normalizeAcrossScale};
    const RecursiveGaussianPlaneAxis smoothY{.axis = 1, .sigma = sigma, .spacing = static_cast<double>(spacing[1]), .order = 0, .normalize_across_scale = normalizeAcrossScale};
    if(AccumulateTransferResult(accumulated, RecursiveGaussianXYPlaneCascadeToSink<float32>(work, dims, smoothX, smoothY, shouldCancel, messageHandler, terminalSink));
       accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
  }
  if constexpr(!std::is_same_v<AccStoreT, AbstractDataStore<float32>>)
  {
    AccumulateTransferResult(accumulated, MaterializeGaussianTemporaryStore(accumulator, rawAccumulator, shouldCancel));
    return accumulated;
  }
  return accumulated;
}

/**
 * @brief 3-D out-of-core route for LaplacianRecursiveGaussian. All three axis cascades below read and write
 *        @p rawAccumulator, not @p accumulator: every Set/Accumulate call and the dim-2 terminal sink target the raw
 *        scratch, so the real output store is touched only once, at the very end, when the finished sum of scaled
 *        second derivatives is streamed into it via MaterializeGaussianTemporaryStore. @p AccStoreT is a template
 *        parameter (rather than a fixed GaussianTemporaryStore<float32>) so the working-data-format route can pass
 *        @p accumulator itself as @p rawAccumulator -- in that case AccStoreT is AbstractDataStore<float32>, the
 *        compile-time check below skips the redundant final copy, and behavior is identical to writing directly
 *        into @p accumulator throughout.
 */
template <class T, class WorkStoreT, class AccStoreT>
Result<> ApplyLaplacianRecursiveGaussian3D(const AbstractDataStore<T>& input, AbstractDataStore<float32>& accumulator, AccStoreT& rawAccumulator, WorkStoreT& work, const SizeVec3Type& dims,
                                           const FloatVec3Type& spacing, float64 sigma, bool normalizeAcrossScale, const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler)
{
  Result<> accumulated;
  for(uint32 dim = 0; dim < 3; ++dim)
  {
    if(shouldCancel)
    {
      return accumulated;
    }
    const double derivativeSpacing = static_cast<double>(spacing[dim]);
    const double invSpacingSq = 1.0 / (derivativeSpacing * derivativeSpacing);
    std::vector<float32> accumulatorPlane(dim == 2 ? dims[0] * dims[1] : 0);
    auto terminalSink = [&](usize planeOffset, nonstd::span<float32> filteredPlane) -> Result<> {
      if(dim == 0)
      {
        for(float32& value : filteredPlane)
        {
          value = static_cast<float32>(static_cast<double>(value) * invSpacingSq);
        }
        return rawAccumulator.copyFromBuffer(planeOffset, nonstd::span<const float32>(filteredPlane.data(), filteredPlane.size()));
      }
      Result<> transfer = rawAccumulator.copyIntoBuffer(planeOffset, nonstd::span<float32>(accumulatorPlane.data(), filteredPlane.size()));
      if(transfer.invalid() || shouldCancel)
      {
        return transfer;
      }
      for(usize index = 0; index < filteredPlane.size(); ++index)
      {
        accumulatorPlane[index] = static_cast<float32>(static_cast<double>(accumulatorPlane[index]) + static_cast<double>(filteredPlane[index]) * invSpacingSq);
      }
      AccumulateTransferResult(transfer, rawAccumulator.copyFromBuffer(planeOffset, nonstd::span<const float32>(accumulatorPlane.data(), filteredPlane.size())));
      return transfer;
    };

    if(dim < 2)
    {
      const uint32 otherAxis = dim == 0 ? 1u : 0u;
      const RecursiveGaussianPlaneAxis derivative{.axis = dim, .sigma = sigma, .spacing = static_cast<double>(spacing[dim]), .order = 2, .normalize_across_scale = normalizeAcrossScale};
      const RecursiveGaussianPlaneAxis smoothing{.axis = otherAxis, .sigma = sigma, .spacing = static_cast<double>(spacing[otherAxis]), .order = 0, .normalize_across_scale = normalizeAcrossScale};
      auto workSink = [&](usize planeOffset, nonstd::span<float32> filteredPlane) { return work.copyFromBuffer(planeOffset, nonstd::span<const float32>(filteredPlane.data(), filteredPlane.size())); };
      if(AccumulateTransferResult(accumulated, RecursiveGaussianXYPlaneCascadeToSink<T>(input, dims, derivative, smoothing, shouldCancel, messageHandler, workSink));
         accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
      if(AccumulateTransferResult(accumulated, RecursiveGaussianAxisPass<float32>(work, work, dims, 2, sigma, static_cast<double>(spacing[2]), 0, normalizeAcrossScale, shouldCancel, messageHandler));
         accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
      if(dim == 0)
      {
        if(AccumulateTransferResult(accumulated, SetScaledDerivative(rawAccumulator, work, invSpacingSq, shouldCancel)); accumulated.invalid() || shouldCancel)
        {
          return accumulated;
        }
      }
      else if(AccumulateTransferResult(accumulated, AccumulateScaledDerivative(rawAccumulator, work, invSpacingSq, shouldCancel)); accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
      continue;
    }

    if(AccumulateTransferResult(accumulated, RecursiveGaussianAxisPass<T>(input, work, dims, 2, sigma, static_cast<double>(spacing[2]), 2, normalizeAcrossScale, shouldCancel, messageHandler));
       accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    const RecursiveGaussianPlaneAxis smoothX{.axis = 0, .sigma = sigma, .spacing = static_cast<double>(spacing[0]), .order = 0, .normalize_across_scale = normalizeAcrossScale};
    const RecursiveGaussianPlaneAxis smoothY{.axis = 1, .sigma = sigma, .spacing = static_cast<double>(spacing[1]), .order = 0, .normalize_across_scale = normalizeAcrossScale};
    if(AccumulateTransferResult(accumulated, RecursiveGaussianXYPlaneCascadeToSink<float32>(work, dims, smoothX, smoothY, shouldCancel, messageHandler, terminalSink));
       accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
  }
  if constexpr(!std::is_same_v<AccStoreT, AbstractDataStore<float32>>)
  {
    AccumulateTransferResult(accumulated, MaterializeGaussianTemporaryStore(accumulator, rawAccumulator, shouldCancel));
    return accumulated;
  }
  return accumulated;
}

/**
 * @brief Publishes one complete final plane, retaining Float32 output directly.
 * @tparam T Output scalar type.
 * @param output Destination image store.
 * @param offset Flat position of the plane.
 * @param plane Final Float32 values from the fused passes.
 * @param converted Reusable buffer for a different destination type.
 * @param state Counts of all inspected final values.
 * @param shouldCancel Request to stop between conversion blocks.
 * @param outputName Destination array and type for a write error.
 * @return Write diagnostics, or a valid result for a rejected plane counted in state.
 */
template <class T>
Result<> WriteSmoothingGaussianPlane(AbstractDataStore<T>& output, usize offset, nonstd::span<float32> plane, std::vector<T>& converted, TerminalConversionState& state,
                                     const std::atomic_bool& shouldCancel, std::string_view outputName)
{
  if constexpr(std::is_same_v<T, float32>)
  {
    return WithRecursiveGaussianContext(output.copyFromBuffer(offset, nonstd::span<const float32>(plane.data(), plane.size())), "write", outputName);
  }
  else
  {
    converted.resize(plane.size());
    if(!ConvertTerminalImageBuffer<T>(nonstd::span<const float32>(plane.data(), plane.size()), nonstd::span<T>(converted.data(), converted.size()), offset, state, shouldCancel))
    {
      return {};
    }
    return WithRecursiveGaussianContext(output.copyFromBuffer(offset, nonstd::span<const T>(converted.data(), converted.size())), "write", outputName);
  }
}

template <class T, class WorkStoreT>
Result<> ApplySmoothingRecursiveGaussian3D(const AbstractDataStore<T>& input, AbstractDataStore<T>& output, WorkStoreT& work, const SizeVec3Type& dims, const FloatVec3Type& spacing,
                                           const std::vector<float64>& sigma, bool normalizeAcrossScale, const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler,
                                           std::string_view inputName, std::string_view outputName)
{
  detail::TerminalConversionState conversionState(output.getSize());
  RecursiveGaussianPassOptions options;
  options.checked_smoothing = true;
  Result<> accumulated =
      RecursiveGaussianAxisPass<T>(input, work, dims, 2, sigma[2], static_cast<double>(spacing[2]), 0, normalizeAcrossScale, shouldCancel, messageHandler, options, inputName, "work scratch");
  if(accumulated.invalid() || shouldCancel)
  {
    return accumulated;
  }
  std::vector<T> outputPlane;
  auto outputSink = [&](usize planeOffset, nonstd::span<float32> filteredPlane) -> Result<> {
    return WriteSmoothingGaussianPlane(output, planeOffset, filteredPlane, outputPlane, conversionState, shouldCancel, outputName);
  };
  const RecursiveGaussianPlaneAxis first{
      .axis = 0, .sigma = sigma[0], .spacing = static_cast<double>(spacing[0]), .order = 0, .normalize_across_scale = normalizeAcrossScale, .checked_smoothing = true};
  const RecursiveGaussianPlaneAxis second{
      .axis = 1, .sigma = sigma[1], .spacing = static_cast<double>(spacing[1]), .order = 0, .normalize_across_scale = normalizeAcrossScale, .checked_smoothing = true};
  AccumulateTransferResult(accumulated, RecursiveGaussianXYPlaneCascadeToSink<float32>(work, dims, first, second, shouldCancel, messageHandler, outputSink, "work scratch"));
  return detail::ReportSmoothingGaussianConversion<T>(conversionState, std::move(accumulated));
}

template <class T, class WorkStoreT, class ContributionStoreT, class CheckpointStoreT>
Result<> ApplyGradientMagnitudeRecursiveGaussian2D(const AbstractDataStore<T>& input, AbstractDataStore<float32>& accumulator, WorkStoreT& work, ContributionStoreT& contribution,
                                                   CheckpointStoreT& checkpoints, const SizeVec3Type& dims, const FloatVec3Type& spacing, float64 sigma, bool normalizeAcrossScale,
                                                   const detail::RecursiveGaussian2DBufferPlan& plan, const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler)
{
  Result<> accumulated;
  {
    auto terminalSink = [&](usize yBegin, usize xBegin, usize rowCount, usize columnCount, nonstd::span<float32> filtered) -> Result<> {
      const double derivativeSpacing = static_cast<double>(spacing[0]);
      for(float32& value : filtered)
      {
        const double derivative = static_cast<double>(value) / derivativeSpacing;
        value = static_cast<float32>(derivative * derivative);
      }
      return image_processing::WriteRecursiveGaussian2DBlock<float32>(contribution, dims[0], yBegin, xBegin, rowCount, columnCount, nonstd::span<const float32>(filtered.data(), filtered.size()),
                                                                      shouldCancel);
    };
    const RecursiveGaussianPlaneAxis derivative{.axis = 0, .sigma = sigma, .spacing = static_cast<double>(spacing[0]), .order = 1, .normalize_across_scale = normalizeAcrossScale};
    const RecursiveGaussianPlaneAxis smoothing{.axis = 1, .sigma = sigma, .spacing = static_cast<double>(spacing[1]), .order = 0, .normalize_across_scale = normalizeAcrossScale};
    if(AccumulateTransferResult(accumulated, RecursiveGaussian2DXYCascadeToSink<T>(input, work, checkpoints, dims, derivative, smoothing, plan, shouldCancel, messageHandler, terminalSink));
       accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
  }

  {
    auto terminalSink = [&](usize yBegin, usize xBegin, usize rowCount, usize columnCount, nonstd::span<float32> filtered, nonstd::span<float32> reusable) -> Result<> {
      const double derivativeSpacing = static_cast<double>(spacing[1]);
      Result<> transfer = detail::ReadRecursiveGaussian2DBlock<float32>(contribution, dims[0], yBegin, rowCount, xBegin, columnCount, reusable, shouldCancel);
      if(transfer.invalid() || shouldCancel)
      {
        return transfer;
      }
      for(usize index = 0; index < filtered.size(); ++index)
      {
        const double derivative = static_cast<double>(filtered[index]) / derivativeSpacing;
        reusable[index] = static_cast<float32>(static_cast<double>(reusable[index]) + derivative * derivative);
        reusable[index] = static_cast<float32>(std::sqrt(static_cast<double>(reusable[index])));
      }
      AccumulateTransferResult(transfer, image_processing::WriteRecursiveGaussian2DBlock<float32>(accumulator, dims[0], yBegin, xBegin, rowCount, columnCount,
                                                                                                  nonstd::span<const float32>(reusable.data(), reusable.size()), shouldCancel));
      return transfer;
    };
    const RecursiveGaussianPlaneAxis derivative{.axis = 1, .sigma = sigma, .spacing = static_cast<double>(spacing[1]), .order = 1, .normalize_across_scale = normalizeAcrossScale};
    const RecursiveGaussianPlaneAxis smoothing{.axis = 0, .sigma = sigma, .spacing = static_cast<double>(spacing[0]), .order = 0, .normalize_across_scale = normalizeAcrossScale};
    if(AccumulateTransferResult(accumulated, RecursiveGaussian2DYXCascadeToSink<T>(input, work, checkpoints, dims, derivative, smoothing, plan, shouldCancel, messageHandler, terminalSink));
       accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
  }
  return accumulated;
}

template <class T, class WorkStoreT, class ContributionStoreT, class CheckpointStoreT>
Result<> ApplyLaplacianRecursiveGaussian2D(const AbstractDataStore<T>& input, AbstractDataStore<float32>& accumulator, WorkStoreT& work, ContributionStoreT& contribution,
                                           CheckpointStoreT& checkpoints, const SizeVec3Type& dims, const FloatVec3Type& spacing, float64 sigma, bool normalizeAcrossScale,
                                           const detail::RecursiveGaussian2DBufferPlan& plan, const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler)
{
  Result<> accumulated;
  {
    auto terminalSink = [&](usize yBegin, usize xBegin, usize rowCount, usize columnCount, nonstd::span<float32> filtered) -> Result<> {
      const double spacingValue = static_cast<double>(spacing[0]);
      const double invSpacingSq = 1.0 / (spacingValue * spacingValue);
      for(float32& value : filtered)
      {
        value = static_cast<float32>(static_cast<double>(value) * invSpacingSq);
      }
      return image_processing::WriteRecursiveGaussian2DBlock<float32>(contribution, dims[0], yBegin, xBegin, rowCount, columnCount, nonstd::span<const float32>(filtered.data(), filtered.size()),
                                                                      shouldCancel);
    };
    const RecursiveGaussianPlaneAxis derivative{.axis = 0, .sigma = sigma, .spacing = static_cast<double>(spacing[0]), .order = 2, .normalize_across_scale = normalizeAcrossScale};
    const RecursiveGaussianPlaneAxis smoothing{.axis = 1, .sigma = sigma, .spacing = static_cast<double>(spacing[1]), .order = 0, .normalize_across_scale = normalizeAcrossScale};
    if(AccumulateTransferResult(accumulated, RecursiveGaussian2DXYCascadeToSink<T>(input, work, checkpoints, dims, derivative, smoothing, plan, shouldCancel, messageHandler, terminalSink));
       accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
  }

  {
    auto terminalSink = [&](usize yBegin, usize xBegin, usize rowCount, usize columnCount, nonstd::span<float32> filtered, nonstd::span<float32> reusable) -> Result<> {
      const double spacingValue = static_cast<double>(spacing[1]);
      const double invSpacingSq = 1.0 / (spacingValue * spacingValue);
      Result<> transfer = detail::ReadRecursiveGaussian2DBlock<float32>(contribution, dims[0], yBegin, rowCount, xBegin, columnCount, reusable, shouldCancel);
      if(transfer.invalid() || shouldCancel)
      {
        return transfer;
      }
      for(usize index = 0; index < filtered.size(); ++index)
      {
        reusable[index] = static_cast<float32>(static_cast<double>(reusable[index]) + static_cast<double>(filtered[index]) * invSpacingSq);
      }
      AccumulateTransferResult(transfer, image_processing::WriteRecursiveGaussian2DBlock<float32>(accumulator, dims[0], yBegin, xBegin, rowCount, columnCount,
                                                                                                  nonstd::span<const float32>(reusable.data(), reusable.size()), shouldCancel));
      return transfer;
    };
    const RecursiveGaussianPlaneAxis derivative{.axis = 1, .sigma = sigma, .spacing = static_cast<double>(spacing[1]), .order = 2, .normalize_across_scale = normalizeAcrossScale};
    const RecursiveGaussianPlaneAxis smoothing{.axis = 0, .sigma = sigma, .spacing = static_cast<double>(spacing[0]), .order = 0, .normalize_across_scale = normalizeAcrossScale};
    if(AccumulateTransferResult(accumulated, RecursiveGaussian2DYXCascadeToSink<T>(input, work, checkpoints, dims, derivative, smoothing, plan, shouldCancel, messageHandler, terminalSink));
       accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
  }
  return accumulated;
}

/// @brief Dispatched execute body for the GradientMagnitudeRecursiveGaussian filter.
/// Input is a T-typed scalar image and output is a fixed float32 gradient-magnitude image. For each filtered axis, it
/// differentiates along that axis, smooths along every other axis, and accumulates the squared, spacing-scaled result.
/// Actual OOC endpoints use raw fixed-record float32 scratch; forced plane-cascade tests over resident endpoints retain a
/// format-matched DataStore. Output doubles as the accumulator. This preserves ITK's double-coefficient IIR and float32
/// inter-pass behavior.
struct GradientMagnitudeRecursiveGaussianExecuteFn
{
  DataStructure& data_structure;
  const DataPath& input_array_path;
  const DataPath& output_array_path;
  SizeVec3Type dims;
  FloatVec3Type spacing;
  float64 sigma;
  bool normalize_across_scale;
  const std::atomic_bool& should_cancel;
  const IFilter::MessageHandler& message_handler;

  template <class T>
  Result<> operator()() const
  {
    Result<> accumulated;
    const auto& inArray = data_structure.getDataRefAs<DataArray<T>>(input_array_path);
    auto& outArray = data_structure.getDataRefAs<DataArray<float32>>(output_array_path);
    const AbstractDataStore<T>& inStore = inArray.getDataStoreRef();
    AbstractDataStore<float32>& acc = outArray.getDataStoreRef(); // output doubles as the accumulator

    const bool usesOutOfCoreStore = inStore.getStoreType() == IDataStore::StoreType::OutOfCore || acc.getStoreType() == IDataStore::StoreType::OutOfCore;
    const bool usePlaneCascade = !ForceInCoreAlgorithm() && (usesOutOfCoreStore || ForceOocAlgorithm());
    RecordAlgorithmPathExecution(usePlaneCascade ? AlgorithmPath::OutOfCore : AlgorithmPath::InCore, usesOutOfCoreStore);

    const uint32 effDim = (dims[2] > 1) ? 3u : 2u;
    const detail::RecursiveGaussianStoragePlan storagePlan = detail::SelectRecursiveGaussianStoragePlan(inStore.getStoreType(), inStore.getDataFormat(), acc.getStoreType(), acc.getDataFormat());
    if(usePlaneCascade && effDim == 2 && storagePlan.use_temporary_record_store)
    {
      detail::RecursiveGaussian2DBufferPlan plan =
          detail::BuildRecursiveGaussian2DBufferPlan(dims[0], dims[1], RecursiveGaussianPassOptions::k_Default2DResidentLimit, std::max<usize>(20, sizeof(T) + 16));
      if(plan.valid && plan.core_cols != dims[0])
      {
        plan = detail::BuildRecursiveGaussian2DBufferPlan(dims[0], dims[1], RecursiveGaussianPassOptions::k_Default2DResidentLimit, std::max<usize>(24, sizeof(T) + 20));
      }
      plan = detail::AlignRecursiveGaussian2DBufferPlanToChunks(plan, dims[0], dims[1], acc.getChunkShape());
      if(plan.overflow || !plan.valid)
      {
        return MakeErrorResult(-23620, fmt::format("Gradient magnitude recursive Gaussian could not build a bounded 2D plan for dimensions {} x {}.", dims[0], dims[1]));
      }
      usize checkpointCount = 0;
      usize workBatchValues = 0;
      if(!detail::RecursiveGaussianCheckedMultiply(plan.block_count, plan.core_cols, checkpointCount) || !detail::RecursiveGaussianCheckedMultiply(plan.block_rows, plan.core_cols, workBatchValues))
      {
        return MakeErrorResult(-23620, fmt::format("Gradient magnitude recursive Gaussian bounded 2D scratch dimensions overflow for {} x {}.", dims[0], dims[1]));
      }
      checkpointCount = std::max(checkpointCount, detail::RecursiveGaussian2DXBlockCount(dims[0], plan.core_cols));
      auto checkpointsPtr = OpenGaussianScratch<detail::RecursiveGaussian2DCheckpoint>(checkpointCount, plan.core_cols, should_cancel, "checkpoint scratch", accumulated);
      if(accumulated.invalid() || should_cancel)
      {
        return accumulated;
      }
      auto workPtr = OpenGaussianScratch<float32>(inStore.getSize(), workBatchValues, should_cancel, "work scratch", accumulated);
      if(accumulated.invalid() || should_cancel)
      {
        return accumulated;
      }
      auto contributionPtr = OpenGaussianScratch<float32>(inStore.getSize(), workBatchValues, should_cancel, "contribution scratch", accumulated);
      if(accumulated.invalid() || should_cancel)
      {
        return accumulated;
      }

      AccumulateTransferResult(accumulated, ApplyGradientMagnitudeRecursiveGaussian2D<T>(inStore, acc, *workPtr, *contributionPtr, *checkpointsPtr, dims, spacing, sigma, normalize_across_scale, plan,
                                                                                         should_cancel, message_handler));
      return accumulated;
    }
    if(usePlaneCascade && effDim == 3)
    {
      if(storagePlan.use_temporary_record_store)
      {
        auto workPtr = OpenGaussianScratch<float32>(inStore.getSize(), dims[0] * dims[1], should_cancel, "work scratch", accumulated);
        if(accumulated.invalid() || should_cancel)
        {
          return accumulated;
        }

        // Raw (non-deflate-backed) full-volume accumulator scratch, created the same way as `workPtr`: every axis
        // cascade's Set/Accumulate below targets this instead of the real deflate-backed output store, so the
        // running gradient-magnitude sum never inflates/deflates against `acc`. Only the finished, square-rooted
        // result is streamed into `acc` once, at the end of ApplyGradientMagnitudeRecursiveGaussian3D.
        auto rawAccumulatorPtr = OpenGaussianScratch<float32>(inStore.getSize(), dims[0] * dims[1], should_cancel, "accumulator scratch", accumulated);
        if(accumulated.invalid() || should_cancel)
        {
          return accumulated;
        }

        AccumulateTransferResult(
            accumulated, ApplyGradientMagnitudeRecursiveGaussian3D<T>(inStore, acc, *rawAccumulatorPtr, *workPtr, dims, spacing, sigma, normalize_across_scale, should_cancel, message_handler));
        return accumulated;
      }
      auto work = data_store_utilities::CreateDataStoreWithFormat<float32>(storagePlan.working_data_format, inArray.getTupleShape(), std::vector<usize>{1}, IDataAction::Mode::Execute);
      AccumulateTransferResult(accumulated, ApplyGradientMagnitudeRecursiveGaussian3D<T>(inStore, acc, acc, *work, dims, spacing, sigma, normalize_across_scale, should_cancel, message_handler));
      return accumulated;
    }
    if(usePlaneCascade)
    {
      std::vector<float32> accumulatorPlane(dims[0] * dims[1]);
      for(uint32 dim = 0; dim < 2; ++dim)
      {
        if(should_cancel)
        {
          return accumulated;
        }

        auto terminalSink = [&](usize planeOffset, nonstd::span<float32> filteredPlane) -> Result<> {
          const double derivativeSpacing = static_cast<double>(spacing[dim]);
          if(dim == 0)
          {
            for(float32& value : filteredPlane)
            {
              const double derivative = static_cast<double>(value) / derivativeSpacing;
              value = static_cast<float32>(derivative * derivative);
            }
            return acc.copyFromBuffer(planeOffset, nonstd::span<const float32>(filteredPlane.data(), filteredPlane.size()));
          }

          Result<> transfer = acc.copyIntoBuffer(planeOffset, nonstd::span<float32>(accumulatorPlane.data(), filteredPlane.size()));
          if(transfer.invalid() || should_cancel)
          {
            return transfer;
          }
          for(usize i = 0; i < filteredPlane.size(); ++i)
          {
            const double derivative = static_cast<double>(filteredPlane[i]) / derivativeSpacing;
            accumulatorPlane[i] = static_cast<float32>(static_cast<double>(accumulatorPlane[i]) + derivative * derivative);
            if(dim == 1)
            {
              accumulatorPlane[i] = static_cast<float32>(std::sqrt(static_cast<double>(accumulatorPlane[i])));
            }
          }
          AccumulateTransferResult(transfer, acc.copyFromBuffer(planeOffset, nonstd::span<const float32>(accumulatorPlane.data(), filteredPlane.size())));
          return transfer;
        };

        const uint32 otherAxis = dim == 0 ? 1u : 0u;
        const RecursiveGaussianPlaneAxis derivative{.axis = dim, .sigma = sigma, .spacing = static_cast<double>(spacing[dim]), .order = 1, .normalize_across_scale = normalize_across_scale};
        const RecursiveGaussianPlaneAxis smoothing{.axis = otherAxis, .sigma = sigma, .spacing = static_cast<double>(spacing[otherAxis]), .order = 0, .normalize_across_scale = normalize_across_scale};
        if(AccumulateTransferResult(accumulated, RecursiveGaussianXYPlaneCascadeToSink<T>(inStore, dims, derivative, smoothing, should_cancel, message_handler, terminalSink));
           accumulated.invalid() || should_cancel)
        {
          return accumulated;
        }
      }
      return accumulated;
    }

    const std::string format = detail::SelectRecursiveGaussianWorkingDataFormat(inStore.getStoreType(), inStore.getDataFormat(), acc.getStoreType(), acc.getDataFormat());
    const std::vector<usize> tupleShape = inArray.getTupleShape();
    auto workPtr = data_store_utilities::CreateDataStoreWithFormat<float32>(format, tupleShape, std::vector<usize>{1}, IDataAction::Mode::Execute);
    AbstractDataStore<float32>& work = *workPtr;

    for(uint32 dim = 0; dim < effDim; ++dim)
    {
      if(should_cancel)
      {
        return accumulated;
      }
      // order-1 derivative along `dim` (reads raw input T)
      if(AccumulateTransferResult(
             accumulated, RecursiveGaussianAxisPass<T>(inStore, work, dims, dim, sigma, static_cast<double>(spacing[dim]), /*order=*/1, normalize_across_scale, should_cancel, message_handler));
         accumulated.invalid() || should_cancel)
      {
        return accumulated;
      }
      // order-0 smoothing along every other axis, in increasing order
      for(uint32 a = 0; a < effDim; ++a)
      {
        if(a == dim)
        {
          continue;
        }
        if(AccumulateTransferResult(
               accumulated, RecursiveGaussianAxisPass<float32>(work, work, dims, a, sigma, static_cast<double>(spacing[a]), /*order=*/0, normalize_across_scale, should_cancel, message_handler));
           accumulated.invalid() || should_cancel)
        {
          return accumulated;
        }
      }
      // dim 0 OVERWRITES acc (no prior fill needed); later dims accumulate. effDim >= 2 always, so dim 0 always runs and
      // fully writes acc. Set-then-Accumulate is bit-identical to the old Fill(0)+Accumulate for every dim.
      if(dim == 0)
      {
        if(AccumulateTransferResult(accumulated, SetSquaredOverSpacing(acc, work, static_cast<double>(spacing[dim]), should_cancel)); accumulated.invalid() || should_cancel)
        {
          return accumulated;
        }
      }
      else
      {
        if(AccumulateTransferResult(accumulated, AccumulateSquaredOverSpacing(acc, work, static_cast<double>(spacing[dim]), should_cancel)); accumulated.invalid() || should_cancel)
        {
          return accumulated;
        }
      }
    }
    AccumulateTransferResult(accumulated, SqrtStoreInPlace(acc, should_cancel));
    return accumulated;
  }
};

/**
 * @brief Dispatched execute body for the (ITK-free) GradientMagnitude filter. Input is the T-typed (any scalar)
 *        image; output is a FIXED float32 gradient-magnitude image, computed by the single-pass central-difference
 *        streaming engine (@ref ApplyGradientMagnitude) rather than the separable recursive-Gaussian engine used by
 *        @ref GradientMagnitudeRecursiveGaussianExecuteFn above. Matches the legacy ITK GradientMagnitudeImageFilter.
 */
struct GradientMagnitudeExecuteFn
{
  DataStructure& data_structure;
  const DataPath& input_array_path;
  const DataPath& output_array_path;
  SizeVec3Type dims;
  FloatVec3Type spacing;
  bool use_image_spacing;
  const std::atomic_bool& should_cancel;
  const IFilter::MessageHandler& message_handler;

  template <class T>
  Result<> operator()() const
  {
    const auto& inArray = data_structure.getDataRefAs<DataArray<T>>(input_array_path);
    auto& outArray = data_structure.getDataRefAs<DataArray<float32>>(output_array_path);
    return ApplyGradientMagnitude<T>(inArray.getDataStoreRef(), outArray.getDataStoreRef(), dims, use_image_spacing, spacing, should_cancel, message_handler);
  }
};

template <class T>
Result<> ApplyLaplacianRecursiveGaussianResident(const AbstractDataStore<T>& input, AbstractDataStore<float32>& accumulator, AbstractDataStore<float32>& work, const SizeVec3Type& dims,
                                                 const FloatVec3Type& spacing, float64 sigma, bool normalizeAcrossScale, const std::atomic_bool& shouldCancel,
                                                 const IFilter::MessageHandler& messageHandler)
{
  Result<> accumulated;
  const uint32 effectiveDimensions = dims[2] > 1 ? 3u : 2u;
  for(uint32 dim = 0; dim < effectiveDimensions; ++dim)
  {
    if(shouldCancel)
    {
      return accumulated;
    }
    if(AccumulateTransferResult(accumulated,
                                RecursiveGaussianAxisPass<T>(input, work, dims, dim, sigma, static_cast<double>(spacing[dim]), /*order=*/2, normalizeAcrossScale, shouldCancel, messageHandler));
       accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
    for(uint32 axis = 0; axis < effectiveDimensions; ++axis)
    {
      if(axis == dim)
      {
        continue;
      }
      if(AccumulateTransferResult(
             accumulated, RecursiveGaussianAxisPass<float32>(work, work, dims, axis, sigma, static_cast<double>(spacing[axis]), /*order=*/0, normalizeAcrossScale, shouldCancel, messageHandler));
         accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
    }
    const double derivativeSpacing = static_cast<double>(spacing[dim]);
    const double inverseSpacingSquared = 1.0 / (derivativeSpacing * derivativeSpacing);
    if(dim == 0)
    {
      if(AccumulateTransferResult(accumulated, SetScaledDerivative(accumulator, work, inverseSpacingSquared, shouldCancel)); accumulated.invalid() || shouldCancel)
      {
        return accumulated;
      }
    }
    else if(AccumulateTransferResult(accumulated, AccumulateScaledDerivative(accumulator, work, inverseSpacingSquared, shouldCancel)); accumulated.invalid() || shouldCancel)
    {
      return accumulated;
    }
  }
  return accumulated;
}

/// @brief Dispatched execute body for the LaplacianRecursiveGaussian filter.
/// Input is a T-typed scalar image and output is a fixed float32 Laplacian image. For each filtered axis, it computes the
/// second derivative, smooths along every other axis, and accumulates the spacing-scaled derivative without squaring or
/// a final square root. Actual OOC endpoints use raw fixed-record float32 scratch; forced plane-cascade tests over
/// resident endpoints retain a format-matched DataStore. Output doubles as the accumulator. This preserves ITK's
/// double-coefficient IIR and float32 inter-pass behavior.
struct LaplacianRecursiveGaussianExecuteFn
{
  DataStructure& data_structure;
  const DataPath& input_array_path;
  const DataPath& output_array_path;
  SizeVec3Type dims;
  FloatVec3Type spacing;
  float64 sigma;
  bool normalize_across_scale;
  const std::atomic_bool& should_cancel;
  const IFilter::MessageHandler& message_handler;

  template <class T>
  Result<> operator()() const
  {
    Result<> accumulated;
    const auto& inArray = data_structure.getDataRefAs<DataArray<T>>(input_array_path);
    auto& outArray = data_structure.getDataRefAs<DataArray<float32>>(output_array_path);
    const AbstractDataStore<T>& inStore = inArray.getDataStoreRef();
    AbstractDataStore<float32>& acc = outArray.getDataStoreRef(); // output doubles as the accumulator

    const bool usesOutOfCoreStore = inStore.getStoreType() == IDataStore::StoreType::OutOfCore || acc.getStoreType() == IDataStore::StoreType::OutOfCore;
    const bool usePlaneCascade = !ForceInCoreAlgorithm() && (usesOutOfCoreStore || ForceOocAlgorithm());
    RecordAlgorithmPathExecution(usePlaneCascade ? AlgorithmPath::OutOfCore : AlgorithmPath::InCore, usesOutOfCoreStore);

    const uint32 effDim = (dims[2] > 1) ? 3u : 2u;
    if(usesOutOfCoreStore && !ForceInCoreAlgorithm() && detail::ShouldUseLaplacianRecursiveGaussianResidentState(dims))
    {
      auto allocationResult = detail::ReserveLaplacianRecursiveGaussianResidentWorkingMemory<T>(dims);
      if(allocationResult.invalid())
      {
        return ConvertResult(std::move(allocationResult));
      }
      auto allocation = std::move(allocationResult.value());
      AccumulateTransferResult(accumulated, ConvertResult(std::move(allocationResult)));
      if(allocation.holdsCompleteState())
      {
        try
        {
          DataStore<T> residentInput(ShapeType{dims[2], dims[1], dims[0]}, ShapeType{1}, std::nullopt);
          DataStore<float32> residentAccumulator(ShapeType{dims[2], dims[1], dims[0]}, ShapeType{1}, std::nullopt);
          DataStore<float32> residentWork(ShapeType{dims[2], dims[1], dims[0]}, ShapeType{1}, std::nullopt);
          if(AccumulateTransferResult(accumulated, inStore.copyIntoBuffer(0, residentInput.createSpan())); accumulated.invalid() || should_cancel)
          {
            return accumulated;
          }
          if(AccumulateTransferResult(
                 accumulated, ApplyLaplacianRecursiveGaussianResident(residentInput, residentAccumulator, residentWork, dims, spacing, sigma, normalize_across_scale, should_cancel, message_handler));
             accumulated.invalid() || should_cancel)
          {
            return accumulated;
          }
          const auto outputSpan = residentAccumulator.createSpan();
          AccumulateTransferResult(accumulated, acc.copyFromBuffer(0, nonstd::span<const float32>(outputSpan.data(), outputSpan.size())));
          return accumulated;
        } catch(const std::bad_alloc&)
        {
          // Release the complete-state reservation before entering the raw-record plane-cascade fallback.
        }
      }
    }
    const detail::RecursiveGaussianStoragePlan storagePlan = detail::SelectRecursiveGaussianStoragePlan(inStore.getStoreType(), inStore.getDataFormat(), acc.getStoreType(), acc.getDataFormat());
    if(usePlaneCascade && effDim == 2 && storagePlan.use_temporary_record_store)
    {
      detail::RecursiveGaussian2DBufferPlan plan =
          detail::BuildRecursiveGaussian2DBufferPlan(dims[0], dims[1], RecursiveGaussianPassOptions::k_Default2DResidentLimit, std::max<usize>(20, sizeof(T) + 16));
      if(plan.valid && plan.core_cols != dims[0])
      {
        plan = detail::BuildRecursiveGaussian2DBufferPlan(dims[0], dims[1], RecursiveGaussianPassOptions::k_Default2DResidentLimit, std::max<usize>(24, sizeof(T) + 20));
      }
      plan = detail::AlignRecursiveGaussian2DBufferPlanToChunks(plan, dims[0], dims[1], acc.getChunkShape());
      if(plan.overflow || !plan.valid)
      {
        return MakeErrorResult(-23621, fmt::format("Laplacian recursive Gaussian could not build a bounded 2D plan for dimensions {} x {}.", dims[0], dims[1]));
      }
      usize checkpointCount = 0;
      usize workBatchValues = 0;
      if(!detail::RecursiveGaussianCheckedMultiply(plan.block_count, plan.core_cols, checkpointCount) || !detail::RecursiveGaussianCheckedMultiply(plan.block_rows, plan.core_cols, workBatchValues))
      {
        return MakeErrorResult(-23621, fmt::format("Laplacian recursive Gaussian bounded 2D scratch dimensions overflow for {} x {}.", dims[0], dims[1]));
      }
      checkpointCount = std::max(checkpointCount, detail::RecursiveGaussian2DXBlockCount(dims[0], plan.core_cols));
      auto checkpointsPtr = OpenGaussianScratch<detail::RecursiveGaussian2DCheckpoint>(checkpointCount, plan.core_cols, should_cancel, "checkpoint scratch", accumulated);
      if(accumulated.invalid() || should_cancel)
      {
        return accumulated;
      }
      auto workPtr = OpenGaussianScratch<float32>(inStore.getSize(), workBatchValues, should_cancel, "work scratch", accumulated);
      if(accumulated.invalid() || should_cancel)
      {
        return accumulated;
      }
      auto contributionPtr = OpenGaussianScratch<float32>(inStore.getSize(), workBatchValues, should_cancel, "contribution scratch", accumulated);
      if(accumulated.invalid() || should_cancel)
      {
        return accumulated;
      }

      AccumulateTransferResult(accumulated, ApplyLaplacianRecursiveGaussian2D<T>(inStore, acc, *workPtr, *contributionPtr, *checkpointsPtr, dims, spacing, sigma, normalize_across_scale, plan,
                                                                                 should_cancel, message_handler));
      return accumulated;
    }
    if(usePlaneCascade && effDim == 3)
    {
      if(storagePlan.use_temporary_record_store)
      {
        auto workPtr = OpenGaussianScratch<float32>(inStore.getSize(), dims[0] * dims[1], should_cancel, "work scratch", accumulated);
        if(accumulated.invalid() || should_cancel)
        {
          return accumulated;
        }

        // Raw (non-deflate-backed) full-volume accumulator scratch, created the same way as `workPtr`: every axis
        // cascade's Set/Accumulate below targets this instead of the real deflate-backed output store, so the
        // running Laplacian sum never inflates/deflates against `acc`. Only the finished result is streamed into
        // `acc` once, at the end of ApplyLaplacianRecursiveGaussian3D.
        auto rawAccumulatorPtr = OpenGaussianScratch<float32>(inStore.getSize(), dims[0] * dims[1], should_cancel, "accumulator scratch", accumulated);
        if(accumulated.invalid() || should_cancel)
        {
          return accumulated;
        }

        AccumulateTransferResult(accumulated,
                                 ApplyLaplacianRecursiveGaussian3D<T>(inStore, acc, *rawAccumulatorPtr, *workPtr, dims, spacing, sigma, normalize_across_scale, should_cancel, message_handler));
        return accumulated;
      }
      auto work = data_store_utilities::CreateDataStoreWithFormat<float32>(storagePlan.working_data_format, inArray.getTupleShape(), std::vector<usize>{1}, IDataAction::Mode::Execute);
      AccumulateTransferResult(accumulated, ApplyLaplacianRecursiveGaussian3D<T>(inStore, acc, acc, *work, dims, spacing, sigma, normalize_across_scale, should_cancel, message_handler));
      return accumulated;
    }
    if(usePlaneCascade)
    {
      std::vector<float32> accumulatorPlane(dims[0] * dims[1]);
      for(uint32 dim = 0; dim < 2; ++dim)
      {
        if(should_cancel)
        {
          return accumulated;
        }
        const double derivativeSpacing = static_cast<double>(spacing[dim]);
        const double invSpacingSq = 1.0 / (derivativeSpacing * derivativeSpacing);
        auto terminalSink = [&](usize planeOffset, nonstd::span<float32> filteredPlane) -> Result<> {
          if(dim == 0)
          {
            for(float32& value : filteredPlane)
            {
              value = static_cast<float32>(static_cast<double>(value) * invSpacingSq);
            }
            return acc.copyFromBuffer(planeOffset, nonstd::span<const float32>(filteredPlane.data(), filteredPlane.size()));
          }

          Result<> transfer = acc.copyIntoBuffer(planeOffset, nonstd::span<float32>(accumulatorPlane.data(), filteredPlane.size()));
          if(transfer.invalid() || should_cancel)
          {
            return transfer;
          }
          for(usize i = 0; i < filteredPlane.size(); ++i)
          {
            accumulatorPlane[i] = static_cast<float32>(static_cast<double>(accumulatorPlane[i]) + static_cast<double>(filteredPlane[i]) * invSpacingSq);
          }
          AccumulateTransferResult(transfer, acc.copyFromBuffer(planeOffset, nonstd::span<const float32>(accumulatorPlane.data(), filteredPlane.size())));
          return transfer;
        };

        const uint32 otherAxis = dim == 0 ? 1u : 0u;
        const RecursiveGaussianPlaneAxis derivative{.axis = dim, .sigma = sigma, .spacing = static_cast<double>(spacing[dim]), .order = 2, .normalize_across_scale = normalize_across_scale};
        const RecursiveGaussianPlaneAxis smoothing{.axis = otherAxis, .sigma = sigma, .spacing = static_cast<double>(spacing[otherAxis]), .order = 0, .normalize_across_scale = normalize_across_scale};
        if(AccumulateTransferResult(accumulated, RecursiveGaussianXYPlaneCascadeToSink<T>(inStore, dims, derivative, smoothing, should_cancel, message_handler, terminalSink));
           accumulated.invalid() || should_cancel)
        {
          return accumulated;
        }
      }
      return accumulated;
    }

    const std::string format = detail::SelectRecursiveGaussianWorkingDataFormat(inStore.getStoreType(), inStore.getDataFormat(), acc.getStoreType(), acc.getDataFormat());
    auto work = data_store_utilities::CreateDataStoreWithFormat<float32>(format, inArray.getTupleShape(), std::vector<usize>{1}, IDataAction::Mode::Execute);
    AccumulateTransferResult(accumulated, ApplyLaplacianRecursiveGaussianResident(inStore, acc, *work, dims, spacing, sigma, normalize_across_scale, should_cancel, message_handler));
    return accumulated;
  }
};

/// @brief Dispatched execute body for the SmoothingRecursiveGaussian filter.
/// Input and output share the same signed scalar type T. The cascade applies one order-0 pass per active axis in ITK's
/// last-axis-first order. Actual OOC endpoints use raw fixed-record float32 scratch; forced plane-cascade tests over
/// resident endpoints retain a format-matched DataStore. Later passes run float32 in place before the result is cast back
/// to T, preserving ITK's double-coefficient IIR and float32 inter-pass behavior.
struct SmoothingRecursiveGaussianExecuteFn
{
  DataStructure& data_structure;
  const DataPath& input_array_path;
  const DataPath& output_array_path;
  SizeVec3Type dims;
  FloatVec3Type spacing;
  std::vector<float64> sigma; // per-axis (x,y,z)
  bool normalize_across_scale;
  const std::atomic_bool& should_cancel;
  const IFilter::MessageHandler& message_handler;

  template <class T>
  Result<> operator()() const
  {
    // Output is SameAsInput (type T). Inter-pass values use ITK's float32 InternalRealType. The first pass reads the raw T
    // input; later passes run float32 in place.
    const auto& inArray = data_structure.getDataRefAs<DataArray<T>>(input_array_path);
    auto& outArray = data_structure.getDataRefAs<DataArray<T>>(output_array_path);
    const AbstractDataStore<T>& inStore = inArray.getDataStoreRef();
    AbstractDataStore<T>& outStore = outArray.getDataStoreRef();

    const std::string inputName = fmt::format("input array '{}'", input_array_path.toString());
    const std::string outputName = fmt::format("output array '{}' ({})", output_array_path.toString(), DataTypeToString(outArray.getDataType()).view());
    Result<> accumulated;
    const bool usesOutOfCoreStore = inStore.getStoreType() == IDataStore::StoreType::OutOfCore || outStore.getStoreType() == IDataStore::StoreType::OutOfCore;
    const bool usePlaneCascade = !ForceInCoreAlgorithm() && (usesOutOfCoreStore || ForceOocAlgorithm());
    RecordAlgorithmPathExecution(usePlaneCascade ? AlgorithmPath::OutOfCore : AlgorithmPath::InCore, usesOutOfCoreStore);

    const uint32 effDim = (dims[2] > 1) ? 3u : 2u;
    const detail::RecursiveGaussianStoragePlan storagePlan =
        detail::SelectRecursiveGaussianStoragePlan(inStore.getStoreType(), inStore.getDataFormat(), outStore.getStoreType(), outStore.getDataFormat());
    if(usePlaneCascade && effDim == 2 && storagePlan.use_temporary_record_store)
    {
      constexpr usize k_BlockBytesPerValue = std::is_same_v<T, float32> ? sizeof(T) + 16 : 2 * sizeof(T) + 16;
      detail::RecursiveGaussian2DBufferPlan plan = detail::BuildRecursiveGaussian2DBufferPlan(dims[0], dims[1], RecursiveGaussianPassOptions::k_Default2DResidentLimit, k_BlockBytesPerValue);
      if(plan.valid && plan.core_cols != dims[0])
      {
        plan = detail::BuildRecursiveGaussian2DBufferPlan(dims[0], dims[1], RecursiveGaussianPassOptions::k_Default2DResidentLimit, k_BlockBytesPerValue + sizeof(float32));
      }
      plan = detail::AlignRecursiveGaussian2DBufferPlanToChunks(plan, dims[0], dims[1], outStore.getChunkShape());
      if(plan.overflow || !plan.valid)
      {
        return MakeErrorResult(-23622, fmt::format("Smoothing recursive Gaussian could not build a bounded 2D plan for dimensions {} x {}.", dims[0], dims[1]));
      }
      usize checkpointCount = 0;
      usize workBatchValues = 0;
      if(!detail::RecursiveGaussianCheckedMultiply(plan.block_count, plan.core_cols, checkpointCount) || !detail::RecursiveGaussianCheckedMultiply(plan.block_rows, plan.core_cols, workBatchValues))
      {
        return MakeErrorResult(-23622, fmt::format("Smoothing recursive Gaussian bounded 2D checkpoint dimensions overflow for {} x {}.", dims[0], dims[1]));
      }
      checkpointCount = std::max(checkpointCount, detail::RecursiveGaussian2DXBlockCount(dims[0], plan.core_cols));
      auto checkpointsPtr = OpenGaussianScratch<detail::RecursiveGaussian2DCheckpoint>(checkpointCount, plan.core_cols, should_cancel, "checkpoint scratch", accumulated);
      if(accumulated.invalid() || should_cancel)
      {
        return accumulated;
      }
      auto workPtr = OpenGaussianScratch<float32>(inStore.getSize(), workBatchValues, should_cancel, "work scratch", accumulated);
      if(accumulated.invalid() || should_cancel)
      {
        return accumulated;
      }

      AccumulateTransferResult(accumulated, ApplySmoothingRecursiveGaussian2D<T>(inStore, outStore, *workPtr, *checkpointsPtr, dims, spacing, sigma, normalize_across_scale, plan, should_cancel,
                                                                                 message_handler, inputName, outputName));
      return accumulated;
    }
    if(usePlaneCascade && effDim == 3)
    {
      if(storagePlan.use_temporary_record_store)
      {
        auto workPtr = OpenGaussianScratch<float32>(inStore.getSize(), dims[0] * dims[1], should_cancel, "work scratch", accumulated);
        if(accumulated.invalid() || should_cancel)
        {
          return accumulated;
        }

        AccumulateTransferResult(
            accumulated, ApplySmoothingRecursiveGaussian3D<T>(inStore, outStore, *workPtr, dims, spacing, sigma, normalize_across_scale, should_cancel, message_handler, inputName, outputName));
        return accumulated;
      }
      auto work = data_store_utilities::CreateDataStoreWithFormat<float32>(storagePlan.working_data_format, inArray.getTupleShape(), std::vector<usize>{1}, IDataAction::Mode::Execute);
      AccumulateTransferResult(accumulated,
                               ApplySmoothingRecursiveGaussian3D<T>(inStore, outStore, *work, dims, spacing, sigma, normalize_across_scale, should_cancel, message_handler, inputName, outputName));
      return accumulated;
    }
    if(usePlaneCascade)
    {
      std::vector<T> outputPlane;
      detail::TerminalConversionState conversionState(outStore.getSize());
      auto outputSink = [&](usize planeOffset, nonstd::span<float32> filteredPlane) -> Result<> {
        return WriteSmoothingGaussianPlane(outStore, planeOffset, filteredPlane, outputPlane, conversionState, should_cancel, outputName);
      };

      const RecursiveGaussianPlaneAxis first{
          .axis = 1, .sigma = sigma[1], .spacing = static_cast<double>(spacing[1]), .order = 0, .normalize_across_scale = normalize_across_scale, .checked_smoothing = true};
      const RecursiveGaussianPlaneAxis second{
          .axis = 0, .sigma = sigma[0], .spacing = static_cast<double>(spacing[0]), .order = 0, .normalize_across_scale = normalize_across_scale, .checked_smoothing = true};
      Result<> result = RecursiveGaussianXYPlaneCascadeToSink<T>(inStore, dims, first, second, should_cancel, message_handler, outputSink, inputName);
      return detail::ReportSmoothingGaussianConversion<T>(conversionState, std::move(result));
    }

    const std::string format = detail::SelectRecursiveGaussianWorkingDataFormat(inStore.getStoreType(), inStore.getDataFormat(), outStore.getStoreType(), outStore.getDataFormat());
    const std::vector<usize> tupleShape = inArray.getTupleShape();
    auto workPtr = data_store_utilities::CreateDataStoreWithFormat<float32>(format, tupleShape, std::vector<usize>{1}, IDataAction::Mode::Execute);
    AbstractDataStore<float32>& work = *workPtr;

    // ITK order is Y,X for a plane and Z,X,Y for a volume. Each completed pass materializes Float32.
    RecursiveGaussianPassOptions options;
    options.checked_smoothing = true;
    const uint32 firstAxis = effDim - 1;
    AccumulateTransferResult(accumulated, RecursiveGaussianAxisPass<T>(inStore, work, dims, firstAxis, sigma[firstAxis], spacing[firstAxis], 0, normalize_across_scale, should_cancel, message_handler,
                                                                       options, inputName, "work scratch"));
    for(uint32 axis = 0; axis < firstAxis && accumulated.valid() && !should_cancel; ++axis)
    {
      AccumulateTransferResult(accumulated, RecursiveGaussianAxisPass<float32>(work, work, dims, axis, sigma[axis], spacing[axis], 0, normalize_across_scale, should_cancel, message_handler, options,
                                                                               "work scratch", "work scratch"));
    }
    if(accumulated.invalid() || should_cancel)
    {
      return accumulated;
    }
    AccumulateTransferResult(accumulated, CastFloat32StoreTo<T>(work, outStore, should_cancel, detail::ReportSmoothingGaussianConversion<T>, {}, "work scratch", outputName));
    return accumulated;
  }
};

/**
 * @brief Dispatched execute body for the (ITK-free) DiscreteGaussian filter. Input is the T-typed (any scalar) image;
 *        output is SameAsInputType (type T). The full separable FIR cascade (verbatim GaussianOperator kernel per axis,
 *        descending axis order, T-typed intermediates with per-pass static_cast<T>, ZeroFluxNeumann boundary) lives in
 *        the streaming engine @ref ApplyDiscreteGaussian, which this functor simply dispatches to. Matches the legacy
 *        ITK DiscreteGaussianImageFilter.
 */
struct DiscreteGaussianExecuteFn
{
  DataStructure& data_structure;
  const DataPath& input_array_path;
  const DataPath& output_array_path;
  SizeVec3Type dims;
  FloatVec3Type spacing;
  std::vector<float64> variance;      // per-axis (x,y,z)
  std::vector<float64> maximum_error; // per-axis (x,y,z)
  uint32 maximum_kernel_width;
  bool use_image_spacing;
  const std::atomic_bool& should_cancel;
  const IFilter::MessageHandler& message_handler;

  template <class T>
  Result<> operator()() const
  {
    const auto& inArray = data_structure.getDataRefAs<DataArray<T>>(input_array_path);
    auto& outArray = data_structure.getDataRefAs<DataArray<T>>(output_array_path);
    return ApplyDiscreteGaussian<T>(inArray.getDataStoreRef(), outArray.getDataStoreRef(), dims, variance, maximum_kernel_width, maximum_error, use_image_spacing, spacing, should_cancel,
                                    message_handler);
  }
};

} // namespace
} // namespace detail

// -----------------------------------------------------------------------------
Result<> ExecuteGradientMagnitudeRecursiveGaussianImageFilter(DataStructure& dataStructure, const DataPath& imageGeomPath, const DataPath& inputArrayPath, const DataPath& outputArrayPath,
                                                              float64 sigma, bool normalizeAcrossScale, const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler)
{
  using TypeSetPolicyType = AllNumeric;
  const auto& inputArray = dataStructure.getDataRefAs<IDataArray>(inputArrayPath);
  const DataType inputType = inputArray.getDataType();
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(imageGeomPath);
  const SizeVec3Type dims = imageGeom.getDimensions();
  const FloatVec3Type spacing = imageGeom.getSpacing();
  detail::GradientMagnitudeRecursiveGaussianExecuteFn executeFn{.data_structure = dataStructure,
                                                                .input_array_path = inputArrayPath,
                                                                .output_array_path = outputArrayPath,
                                                                .dims = dims,
                                                                .spacing = spacing,
                                                                .sigma = sigma,
                                                                .normalize_across_scale = normalizeAcrossScale,
                                                                .should_cancel = shouldCancel,
                                                                .message_handler = messageHandler};
  return TypeSetPolicyType::Dispatch(inputType, executeFn);
}

// -----------------------------------------------------------------------------
Result<> ExecuteGradientMagnitudeImageFilter(DataStructure& dataStructure, const DataPath& imageGeomPath, const DataPath& inputArrayPath, const DataPath& outputArrayPath, bool useImageSpacing,
                                             const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler)
{
  using TypeSetPolicyType = AllNumeric;
  const auto& inputArray = dataStructure.getDataRefAs<IDataArray>(inputArrayPath);
  const DataType inputType = inputArray.getDataType();
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(imageGeomPath);
  const SizeVec3Type dims = imageGeom.getDimensions();
  const FloatVec3Type spacing = imageGeom.getSpacing();
  detail::GradientMagnitudeExecuteFn executeFn{.data_structure = dataStructure,
                                               .input_array_path = inputArrayPath,
                                               .output_array_path = outputArrayPath,
                                               .dims = dims,
                                               .spacing = spacing,
                                               .use_image_spacing = useImageSpacing,
                                               .should_cancel = shouldCancel,
                                               .message_handler = messageHandler};
  return TypeSetPolicyType::Dispatch(inputType, executeFn);
}

// -----------------------------------------------------------------------------
Result<> ExecuteLaplacianRecursiveGaussianImageFilter(DataStructure& dataStructure, const DataPath& imageGeomPath, const DataPath& inputArrayPath, const DataPath& outputArrayPath, float64 sigma,
                                                      bool normalizeAcrossScale, const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler)
{
  using TypeSetPolicyType = AllNumeric;
  const auto& inputArray = dataStructure.getDataRefAs<IDataArray>(inputArrayPath);
  const DataType inputType = inputArray.getDataType();
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(imageGeomPath);
  const SizeVec3Type dims = imageGeom.getDimensions();
  const FloatVec3Type spacing = imageGeom.getSpacing();
  detail::LaplacianRecursiveGaussianExecuteFn executeFn{.data_structure = dataStructure,
                                                        .input_array_path = inputArrayPath,
                                                        .output_array_path = outputArrayPath,
                                                        .dims = dims,
                                                        .spacing = spacing,
                                                        .sigma = sigma,
                                                        .normalize_across_scale = normalizeAcrossScale,
                                                        .should_cancel = shouldCancel,
                                                        .message_handler = messageHandler};
  return TypeSetPolicyType::Dispatch(inputType, executeFn);
}

// -----------------------------------------------------------------------------
Result<> ExecuteSmoothingRecursiveGaussianImageFilter(DataStructure& dataStructure, const DataPath& imageGeomPath, const DataPath& inputArrayPath, const DataPath& outputArrayPath,
                                                      const std::vector<float64>& sigma, bool normalizeAcrossScale, const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler)
{
  using TypeSetPolicyType = SignedScalar;
  const auto& inputArray = dataStructure.getDataRefAs<IDataArray>(inputArrayPath);
  const DataType inputType = inputArray.getDataType();
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(imageGeomPath);
  const SizeVec3Type dims = imageGeom.getDimensions();
  const FloatVec3Type spacing = imageGeom.getSpacing();
  if(auto check = detail::ValidateSmoothingGaussianGeometry(sigma, spacing, dims, imageGeomPath); check.invalid())
  {
    return check;
  }
  detail::SmoothingRecursiveGaussianExecuteFn executeFn{.data_structure = dataStructure,
                                                        .input_array_path = inputArrayPath,
                                                        .output_array_path = outputArrayPath,
                                                        .dims = dims,
                                                        .spacing = spacing,
                                                        .sigma = sigma,
                                                        .normalize_across_scale = normalizeAcrossScale,
                                                        .should_cancel = shouldCancel,
                                                        .message_handler = messageHandler};
  auto result = TypeSetPolicyType::Dispatch(inputType, executeFn);
  if(result.invalid())
  {
    for(auto& error : result.errors())
    {
      if(error.code == k_SmoothingGaussianNonFiniteIntegerOutput)
      {
        error.message += fmt::format(" Output array '{}'.", outputArrayPath.toString());
      }
    }
  }
  for(auto& warning : result.warnings())
  {
    if(warning.code == k_SmoothingGaussianClippedIntegerOutput)
    {
      warning.message += fmt::format(" Output array '{}'.", outputArrayPath.toString());
    }
  }
  return result;
}

// -----------------------------------------------------------------------------
Result<> ExecuteDiscreteGaussianImageFilter(DataStructure& dataStructure, const DataPath& imageGeomPath, const DataPath& inputArrayPath, const DataPath& outputArrayPath,
                                            const std::vector<float64>& variance, uint32 maximumKernelWidth, const std::vector<float64>& maximumError, bool useImageSpacing,
                                            const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler)
{
  using TypeSetPolicyType = AllNumeric;
  const auto& inputArray = dataStructure.getDataRefAs<IDataArray>(inputArrayPath);
  const DataType inputType = inputArray.getDataType();
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(imageGeomPath);
  const SizeVec3Type dims = imageGeom.getDimensions();
  const FloatVec3Type spacing = imageGeom.getSpacing();
  detail::DiscreteGaussianExecuteFn executeFn{.data_structure = dataStructure,
                                              .input_array_path = inputArrayPath,
                                              .output_array_path = outputArrayPath,
                                              .dims = dims,
                                              .spacing = spacing,
                                              .variance = variance,
                                              .maximum_error = maximumError,
                                              .maximum_kernel_width = maximumKernelWidth,
                                              .use_image_spacing = useImageSpacing,
                                              .should_cancel = shouldCancel,
                                              .message_handler = messageHandler};
  return TypeSetPolicyType::Dispatch(inputType, executeFn);
}

} // namespace nx::core::image_processing
