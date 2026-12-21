#pragma once

#include "simplnx/Common/Range.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/IDataStore.hpp"
#include "simplnx/DataStructure/IDataStoreWritePreparation.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"
#include "simplnx/Utilities/ImageProcessing/HistogramEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageTransferResult.hpp"
#include "simplnx/Utilities/ImageProcessing/PointwiseEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/StreamingStatistics.hpp"
#include "simplnx/Utilities/ImageProcessing/WorkingMemory.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <fmt/format.h>
#include <nonstd/span.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

namespace nx::core::image_processing
{
/** @brief Otsu needs at least two bins to separate two classes. */
inline constexpr int32 k_OtsuTooFewBins = -28900;
/** @brief The label destination must match the scalar input. */
inline constexpr int32 k_OtsuInvalidOutputShape = -28902;
/** @brief Each input tuple must contain a single value. */
inline constexpr int32 k_OtsuNonScalarStore = -28910;
/** @brief The mask and the image must have one tuple for each matching pixel. */
inline constexpr int32 k_OtsuMaskTupleMismatch = -28908;

/**
 * @struct OtsuImageOptions
 * @brief Holds Otsu controls for fixed uint8 output labels.
 */
struct OtsuImageOptions
{
  uint32 number_of_bins = 128;
  uint8 number_of_thresholds = 1;
  uint8 label_offset = 0;
  uint8 excluded_label = 255;
  bool valley_emphasis = false;
  bool return_bin_midpoint = false;
};

/**
 * @struct OtsuHistogramResult
 * @brief Holds the selected histogram and sample counts. Excluded samples are absent from every count.
 */
struct OtsuHistogramResult
{
  Histogram histogram_data;
  usize finite_count = 0;
};

namespace detail
{
inline constexpr usize k_OtsuMaximumBatchBytes = 64ULL * 1024ULL * 1024ULL;

struct OtsuBufferPlan
{
  CacheMemoryBudgetManager::WorkingMemoryReservation reservation;
  usize values = 1;
};

struct OtsuBufferRequirements
{
  usize total_values = 0;
  usize bytes_per_value = 1;
  bool uses_external_store = false;
};

inline OtsuBufferPlan ReserveOtsuBuffers(const OtsuBufferRequirements& requirements)
{
  const auto& [total, bytesPerValue, usesExternalStore] = requirements;
  OtsuBufferPlan plan;
  const usize usefulBytes = total > std::numeric_limits<usize>::max() / bytesPerValue ? std::numeric_limits<usize>::max() : total * bytesPerValue;
  usize bytes = static_cast<usize>(std::min<uint64>({ResolvePreferredWorkingMemoryBytes(k_OtsuMaximumBatchBytes), k_OtsuMaximumBatchBytes, usefulBytes}));
  if(usesExternalStore)
  {
    plan.reservation = ReserveWorkingMemory(bytes, bytes);
    bytes = static_cast<usize>(std::min<uint64>(plan.reservation.sizeBytes(), std::numeric_limits<usize>::max()));
  }
  // One tuple is the bounded fallback when the aggregate grant cannot hold a complete tuple.
  plan.values = std::max<usize>(1, std::min(total, bytes / bytesPerValue));
  plan.reservation.shrinkTo(plan.values * bytesPerValue);
  return plan;
}

template <class T, class MaskT, class VisitorT>
Result<> VisitOtsuValues(const AbstractDataStore<T>& input, const AbstractDataStore<MaskT>* maskPtr, const std::atomic_bool& shouldCancel, usize batchValues, const VisitorT& visitor)
{
  Result<> status;
  const usize total = input.getSize();
  const auto* inputPtr = dynamic_cast<const DataStore<T>*>(&input);
  const auto* residentMaskPtr = maskPtr == nullptr ? nullptr : dynamic_cast<const DataStore<MaskT>*>(maskPtr);
  const bool direct = input.getStoreType() == IDataStore::StoreType::InMemory && inputPtr != nullptr &&
                      (maskPtr == nullptr || (maskPtr->getStoreType() == IDataStore::StoreType::InMemory && residentMaskPtr != nullptr));
  if(direct)
  {
    const auto values = inputPtr->createSpan();
    const auto maskValues = residentMaskPtr == nullptr ? nonstd::span<const MaskT>{} : residentMaskPtr->createSpan();
    for(usize start = 0; start < total;)
    {
      if(shouldCancel)
      {
        return status;
      }
      const usize count = std::min(batchValues, total - start);
      AccumulateTransferResult(status, visitor(values.subspan(start, count), maskPtr == nullptr ? nonstd::span<const MaskT>{} : maskValues.subspan(start, count)));
      if(status.invalid())
      {
        return status;
      }
      start += count;
    }
    return status;
  }

  std::vector<T> values(batchValues);
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays) -- Bulk mask reads require contiguous bool storage when MaskT is bool. std::vector<bool> packs its elements.
  auto maskValuesPtr = maskPtr == nullptr ? nullptr : std::make_unique_for_overwrite<MaskT[]>(batchValues);
  for(usize start = 0; start < total;)
  {
    if(shouldCancel)
    {
      return status;
    }
    const usize count = std::min(batchValues, total - start);
    if(maskPtr != nullptr)
    {
      AccumulateTransferResult(status, maskPtr->copyIntoBuffer(start, nonstd::span<MaskT>(maskValuesPtr.get(), count)));
      if(status.invalid())
      {
        return status;
      }
    }
    if(shouldCancel)
    {
      return status;
    }
    AccumulateTransferResult(status, input.copyIntoBuffer(start, nonstd::span<T>(values.data(), count)));
    if(status.invalid())
    {
      return status;
    }
    if(shouldCancel)
    {
      return status;
    }
    AccumulateTransferResult(status, visitor(nonstd::span<const T>(values.data(), count), maskPtr == nullptr ? nonstd::span<const MaskT>{} : nonstd::span<const MaskT>(maskValuesPtr.get(), count)));
    if(status.invalid())
    {
      return status;
    }
    start += count;
  }
  return status;
}

} // namespace detail

namespace detail
{
template <bool ValidateInputs, class T, class MaskT>
Result<OtsuHistogramResult> ComputeOtsuHistogramImpl(const AbstractDataStore<T>& input, const AbstractDataStore<MaskT>* maskPtr, const OtsuImageOptions& options, const std::atomic_bool& shouldCancel)
{
  static_assert(!std::is_same_v<T, bool> && (std::is_integral_v<T> || std::is_floating_point_v<T>));
  static_assert(std::is_same_v<MaskT, bool> || std::is_same_v<MaskT, uint8>);
  if constexpr(ValidateInputs)
  {
    if(options.number_of_bins < 2)
    {
      return MakeErrorResult<OtsuHistogramResult>(k_OtsuTooFewBins, fmt::format("Otsu histogram bin count is {}. Set Number Of Histogram Bins to at least 2.", options.number_of_bins));
    }
    if(input.getNumberOfComponents() != 1)
    {
      return MakeErrorResult<OtsuHistogramResult>(k_OtsuNonScalarStore, fmt::format("Otsu input has {} components per tuple. Select a scalar input array.", input.getNumberOfComponents()));
    }
    if(maskPtr != nullptr && maskPtr->getNumberOfComponents() != 1)
    {
      return MakeErrorResult<OtsuHistogramResult>(k_OtsuNonScalarStore, fmt::format("Otsu mask has {} components per tuple. Select a scalar mask array.", maskPtr->getNumberOfComponents()));
    }
    if(maskPtr != nullptr && RequireTupleCount(maskPtr->getNumberOfTuples()) != RequireTupleCount(input.getNumberOfTuples()))
    {
      return MakeErrorResult<OtsuHistogramResult>(k_OtsuMaskTupleMismatch, fmt::format("Mask has {} tuples and input has {}. Select a scalar mask with one value per input tuple.",
                                                                                       RequireTupleCount(maskPtr->getNumberOfTuples()), RequireTupleCount(input.getNumberOfTuples())));
    }
  }
  if(shouldCancel)
  {
    return {};
  }
  OtsuHistogramResult result;
  result.histogram_data.counts.assign(options.number_of_bins, 0);
  if(input.getSize() == 0)
  {
    return {{std::move(result)}};
  }
  const bool external = input.getStoreType() == IDataStore::StoreType::OutOfCore || (maskPtr != nullptr && maskPtr->getStoreType() == IDataStore::StoreType::OutOfCore);
  const usize bytesPerValue = sizeof(T) + (maskPtr == nullptr ? 0 : sizeof(MaskT));
  const auto plan = detail::ReserveOtsuBuffers({.total_values = input.getSize(), .bytes_per_value = bytesPerValue, .uses_external_store = external});
  auto scan = [&](const auto& visitor) { return detail::VisitOtsuValues(input, maskPtr, shouldCancel, plan.values, visitor); };
  auto status = detail::BuildNativeHistogram<T, MaskT>(result.histogram_data, result.finite_count, shouldCancel, external, plan.reservation.sizeBytes() >= bytesPerValue, scan);
  return ConvertResultTo(std::move(status), std::move(result));
}

} // namespace detail

/**
 * @brief Builds a histogram of the finite samples selected by the mask.
 * @tparam T Numeric input value type.
 * @tparam MaskT Boolean or uint8 selection-mask type.
 * @param input Scalar source values.
 * @param maskPtr Optional scalar mask with the input tuple count, paired in flat order. Null selects every input value.
 * @param options Histogram bin count.
 * @param shouldCancel Requests cancellation during scans and histogram construction.
 * @return Histogram and number of contributing samples, or an input, numeric, or transfer error.
 * A valid cancellation result can be incomplete. The caller must check shouldCancel before use.
 *
 * Mask selection precedes nonfinite and range checks. Compact native integer ranges can retain exact frequencies in a fixed ring.
 * The ring uses capacity left after the input and mask buffers. A scan without usable ring frequencies uses a second bounded pass for nonconstant input.
 */
template <class T, class MaskT = uint8>
Result<OtsuHistogramResult> ComputeOtsuHistogram(const AbstractDataStore<T>& input, const AbstractDataStore<MaskT>* maskPtr, const OtsuImageOptions& options, const std::atomic_bool& shouldCancel)
{
  return detail::ComputeOtsuHistogramImpl<true>(input, maskPtr, options, shouldCancel);
}
/**
 * @brief Fits finite Otsu thresholds and checks each objective during the cancellable search.
 * @param histogram Selected histogram with usable bounds, bin width, and counts.
 * @param options Threshold count, Valley Emphasis, and bin-midpoint selection.
 * @param shouldCancel Requests cancellation during threshold search.
 * @return Ordered threshold values, or a configuration or numeric error. Cancellation can return a valid empty vector.
 * The caller must check shouldCancel before classification.
 *
 * A true constant uses repeated thresholds at that constant. Finite tie and Valley Emphasis rules remain unchanged.
 */
inline Result<std::vector<float64>> ComputeCheckedOtsuThresholds(const Histogram& histogram, const OtsuImageOptions& options, const std::atomic_bool& shouldCancel)
{
  return detail::ComputeOtsuThresholds<true>(histogram, options.number_of_thresholds, options.valley_emphasis, options.return_bin_midpoint, shouldCancel);
}

/**
 * @brief Classifies a selected value. A finite value equal to a threshold stays in the lower class.
 * @tparam T Numeric input value type.
 * @param value Native value to classify.
 * @param thresholds Finite thresholds in ascending order, or an empty vector when no samples contributed.
 * @param options Class offset, threshold count, and excluded label. The offset plus the threshold count must not exceed 255.
 * @return The label of the class. The caller applies mask exclusions. A nonfinite input has no defined scientific class.
 * @pre The caller has validated the class interval. An empty threshold vector selects the lowest class.
 */
template <class T>
uint8 ClassifyOtsuValue(T value, const std::vector<float64>& thresholds, const OtsuImageOptions& options)
{
  // Strict comparison puts a tie in the lower class. The sorted thresholds are partitioned for each input, including NaN.
  const auto firstUncrossed = std::ranges::partition_point(thresholds, [value](float64 threshold) { return threshold < static_cast<float64>(value); });
  const usize index = static_cast<usize>(firstUncrossed - thresholds.begin());
  return static_cast<uint8>(static_cast<usize>(options.label_offset) + index);
}

namespace detail
{
template <bool ValidateInputs, class T, class MaskT>
Result<> ApplyOtsuImageImpl(const AbstractDataStore<T>& input, AbstractDataStore<uint8>& output, const AbstractDataStore<MaskT>* maskPtr, const OtsuImageOptions& options,
                            const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler)
{
  if constexpr(ValidateInputs)
  {
    if(input.getSize() != output.getSize() || output.getNumberOfComponents() != 1)
    {
      return MakeErrorResult(
          k_OtsuInvalidOutputShape,
          fmt::format("Otsu input tuple count is {} and component count is {}. Output tuple count is {} and component count is {}. Supply a scalar output with the input tuple count.",
                      RequireTupleCount(input.getNumberOfTuples()), input.getNumberOfComponents(), RequireTupleCount(output.getNumberOfTuples()), output.getNumberOfComponents()));
    }
  }
  auto histogramResult = ComputeOtsuHistogramImpl<ValidateInputs>(input, maskPtr, options, shouldCancel);
  if(histogramResult.invalid())
  {
    return ConvertResult(std::move(histogramResult));
  }
  if(shouldCancel || input.getSize() == 0)
  {
    return ConvertResult(std::move(histogramResult));
  }
  Result<> result;
  result.warnings() = std::move(histogramResult.warnings());
  Result<std::vector<float64>> thresholdsResult;
  if(histogramResult.value().finite_count != 0)
  {
    thresholdsResult = ComputeOtsuThresholds<ValidateInputs>(histogramResult.value().histogram_data, options.number_of_thresholds, options.valley_emphasis, options.return_bin_midpoint, shouldCancel);
  }
  if(thresholdsResult.invalid())
  {
    return MergeResults(std::move(result), ConvertResult(std::move(thresholdsResult)));
  }
  auto thresholds = std::move(thresholdsResult.value());
  AccumulateTransferResult(result, ConvertResult(std::move(thresholdsResult)));
  if(shouldCancel)
  {
    return result;
  }
  if(maskPtr == nullptr)
  {
    AccumulateTransferResult(result, ApplyPointwise<T, uint8>(input, output, [&](T value) { return ClassifyOtsuValue(value, thresholds, options); }, shouldCancel, messageHandler));
  }
  else
  {
    // First-write setup can need a working-memory grant of its own. Complete it before staging the masked label batches.
    auto preparation = PrepareStoreForWrite(output);
    if(preparation.invalid())
    {
      return MergeResults(std::move(result), std::move(preparation));
    }
    AccumulateTransferResult(result, std::move(preparation));
    if(shouldCancel)
    {
      return result;
    }
    const bool external =
        input.getStoreType() == IDataStore::StoreType::OutOfCore || maskPtr->getStoreType() == IDataStore::StoreType::OutOfCore || output.getStoreType() == IDataStore::StoreType::OutOfCore;
    auto plan = detail::ReserveOtsuBuffers({.total_values = input.getSize(), .bytes_per_value = sizeof(T) + sizeof(MaskT) + sizeof(uint8), .uses_external_store = external});
    std::vector<uint8> labels(plan.values);
    messageHandler.sendInfoMessage("Applying masked Otsu labels in bounded batches");
    ThrottledMessageHandler progress(messageHandler);
    progress.reset(1 + ((input.getSize() - 1) / plan.values), "Applying masked Otsu labels");
    usize offset = 0;
    const auto classifyAndWrite = [&](nonstd::span<const T> values, nonstd::span<const MaskT> mask) -> Result<> {
      ParallelDataAlgorithm algorithm;
      algorithm.setRange(0, values.size());
      algorithm.execute([&](const Range& range) {
        for(usize i = range.min(); i < range.max(); ++i)
        {
          if((i % 65536) == 0 && shouldCancel)
          {
            return;
          }
          labels[i] = mask[i] ? ClassifyOtsuValue(values[i], thresholds, options) : options.excluded_label;
        }
      });
      if(shouldCancel)
      {
        return {};
      }
      auto write = output.copyFromBuffer(offset, nonstd::span<const uint8>(labels.data(), values.size()));
      if(write.valid())
      {
        offset += values.size();
        progress.incrementPercent(1, 1);
      }
      return write;
    };
    AccumulateTransferResult(result, detail::VisitOtsuValues(input, maskPtr, shouldCancel, plan.values, classifyAndWrite));
  }
  return result;
}

} // namespace detail

/**
 * @brief Fits an Otsu histogram and writes selected classes and an excluded label.
 * @tparam T Numeric input value type.
 * @tparam MaskT Boolean or uint8 selection-mask type.
 * @param input Scalar source image.
 * @param output Scalar uint8 destination with the input value count.
 * @param maskPtr Optional scalar mask with the input tuple count, paired in flat order. Null selects every value.
 * @param options Histogram and class-label controls.
 * @param shouldCancel Requests cancellation during scans, search, and output work.
 * @param messageHandler Receives output-phase progress messages.
 * @return Collected transfer diagnostics or a validation or numeric error.
 * Cancellation retains the valid engine-result convention.
 *
 * @pre The class labels fit in uint8, the threshold count is positive and less than the bin count, and Excluded Label is distinct when used.
 *
 * Only selected finite values contribute to the histogram. Masked labeling uses bounded buffers.
 * A failure or cancellation during labeling can leave some output values written.
 */
template <class T, class MaskT = uint8>
Result<> ApplyOtsuImage(const AbstractDataStore<T>& input, AbstractDataStore<uint8>& output, const AbstractDataStore<MaskT>* maskPtr, const OtsuImageOptions& options,
                        const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler)
{
  return detail::ApplyOtsuImageImpl<true>(input, output, maskPtr, options, shouldCancel, messageHandler);
}
} // namespace nx::core::image_processing
