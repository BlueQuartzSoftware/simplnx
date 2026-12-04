#pragma once

#include "simplnx/Common/Range.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/IDataStore.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageTransferResult.hpp"
#include "simplnx/Utilities/ImageProcessing/StreamingStatistics.hpp"
#include "simplnx/Utilities/ImageProcessing/WorkingMemory.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"

#include <fmt/format.h>
#include <nonstd/span.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <ranges>
#include <type_traits>
#include <utility>
#include <vector>

namespace nx::core::image_processing
{
/** @brief The starting class objective overflowed or underflowed. */
inline constexpr int32 k_OtsuInvalidClassVariance = -28950;
/** @brief Valley weighting made the starting objective unusable. */
inline constexpr int32 k_OtsuInvalidInitialValleyObjective = -28951;
/** @brief A candidate class objective overflowed or underflowed. */
inline constexpr int32 k_OtsuInvalidCandidateObjective = -28952;
/** @brief Valley weighting made a candidate objective unusable. */
inline constexpr int32 k_OtsuInvalidCandidateValleyObjective = -28953;
/** @brief The threshold count cannot partition the supplied bins. */
inline constexpr int32 k_OtsuInvalidThresholdCount = -28901;
/** @brief The requested bin count exceeds a working container capacity. */
inline constexpr int32 k_OtsuBinAllocationTooLarge = -28904;
/** @brief The threshold search received no contributing samples. */
inline constexpr int32 k_OtsuEmptyHistogram = -28905;
/** @brief The threshold search received inconsistent histogram geometry. */
inline constexpr int32 k_OtsuInvalidHistogram = -28906;
/** @brief The bin width or its reciprocal cannot represent the selected range. */
inline constexpr int32 k_OtsuInvalidBinWidth = -28956;
/** @brief Adjacent bin boundaries or centers coincide at the selected precision. */
inline constexpr int32 k_OtsuCollapsedBins = -28957;
/** @brief A finite sample has an unusable bin coordinate. */
inline constexpr int32 k_OtsuInvalidBinCoordinate = -28958;

/**
 * @struct Histogram
 * @brief Stores uniform bin counts, the input bounds and the bin width in input units.
 */
struct Histogram
{
  std::vector<usize> counts;
  float64 min = 0.0;
  float64 max = 0.0;
  float64 bin_width = 0.0;
};

/**
 * @struct HistogramScanOptions
 * @brief Controls the transfer size for the generic bulk histogram scan.
 */
struct HistogramScanOptions
{
  static constexpr usize k_DefaultTargetBytes = 64ULL * 1024ULL * 1024ULL;
  usize target_bytes = k_DefaultTargetBytes;
};

namespace detail
{
template <class T>
struct HistogramScanBuffer
{
  CacheMemoryBudgetManager::WorkingMemoryReservation reservation;
  usize values = 0;
};

template <class T>
HistogramScanBuffer<T> ReserveHistogramScanBuffer(const AbstractDataStore<T>& store, usize totalValues, const HistogramScanOptions& options)
{
  usize usefulBytes = 0;
  if(totalValues > std::numeric_limits<usize>::max() / sizeof(T))
  {
    usefulBytes = std::numeric_limits<usize>::max();
  }
  else
  {
    usefulBytes = totalValues * sizeof(T);
  }
  if(store.getStoreType() != IDataStore::StoreType::OutOfCore)
  {
    const usize bytes = options.target_bytes == HistogramScanOptions::k_DefaultTargetBytes ? HistogramScanOptions::k_DefaultTargetBytes : options.target_bytes;
    return {{}, std::max<usize>(1, std::min(totalValues, bytes / sizeof(T)))};
  }
  const uint64 preferredBytes =
      options.target_bytes == HistogramScanOptions::k_DefaultTargetBytes ? ResolveWorkingMemoryFractionBytes(usefulBytes, 1, 4, HistogramScanOptions::k_DefaultTargetBytes) : options.target_bytes;
  auto reservation = ReserveWorkingMemory(preferredBytes, usefulBytes);
  const usize grantedBytes = static_cast<usize>(std::min<uint64>(reservation.sizeBytes(), std::numeric_limits<usize>::max()));
  return {std::move(reservation), std::max<usize>(1, std::min(totalValues, grantedBytes / sizeof(T)))};
}

inline Histogram InitializeHistogram(usize numBins, float64 min, float64 max)
{
  Histogram histogram;
  histogram.min = min;
  histogram.max = max;
  histogram.counts.assign(numBins, 0);
  return histogram;
}

template <class T>
using UnsignedIntegralType = std::make_unsigned_t<T>;

template <class T>
constexpr UnsignedIntegralType<T> IntegralMonotonicKey(T value) noexcept
{
  using KeyType = UnsignedIntegralType<T>;
  KeyType key = static_cast<KeyType>(value);
  if constexpr(std::is_signed_v<T>)
  {
    constexpr KeyType k_SignBit = KeyType{1} << (std::numeric_limits<KeyType>::digits - 1);
    key ^= k_SignBit;
  }
  return key;
}

inline Result<float64> ConfigureHistogramBins(Histogram& histogram, bool constant, bool checkBoundaries, const std::atomic_bool& shouldCancel)
{
  if(constant)
  {
    histogram.bin_width = 0.0;
    return {};
  }
  const float64 range = histogram.max - histogram.min;
  const float64 numBins = static_cast<float64>(histogram.counts.size());
  if(!std::isfinite(range) || range <= 0.0)
  {
    return MakeErrorResult<float64>(k_OtsuInvalidBinWidth, fmt::format("Histogram endpoints [{}, {}] give a Float64 range of {} for {} bins. Rescale the input to give a finite positive range.",
                                                                       histogram.min, histogram.max, range, histogram.counts.size()));
  }
  // ITK widens the upper edge by one hundredth of a bin to include the maximum sample.
  const float64 upper = histogram.max + (range / (numBins * 100.0));
  if(!std::isfinite(upper) || upper <= histogram.min)
  {
    return MakeErrorResult<float64>(k_OtsuInvalidBinWidth,
                                    fmt::format("Histogram endpoints [{}, {}] give an unusable upper edge of {} for {} bins. Rescale the input to keep the extended upper edge finite.", histogram.min,
                                                histogram.max, upper, histogram.counts.size()));
  }
  histogram.bin_width = (upper - histogram.min) / numBins;
  if(!std::isfinite(histogram.bin_width) || histogram.bin_width <= 0.0)
  {
    return MakeErrorResult<float64>(k_OtsuInvalidBinWidth, fmt::format("Histogram endpoints [{}, {}] give a bin width of {} for {} bins. Rescale the input to give a finite positive bin width.",
                                                                       histogram.min, histogram.max, histogram.bin_width, histogram.counts.size()));
  }
  const float64 inverseBinWidth = 1.0 / histogram.bin_width;
  if(!std::isfinite(inverseBinWidth))
  {
    return MakeErrorResult<float64>(k_OtsuInvalidBinWidth,
                                    fmt::format("The reciprocal of histogram bin width {} is not finite for endpoints [{}, {}] and {} bins. Rescale the input or use fewer bins.", histogram.bin_width,
                                                histogram.min, histogram.max, histogram.counts.size()));
  }
  if(!checkBoundaries)
  {
    return {{inverseBinWidth}};
  }
  float64 previousBoundary = histogram.min;
  float64 previousMeasurement = histogram.min;
  for(usize bin = 0; bin < histogram.counts.size(); ++bin)
  {
    if((bin % 65536) == 0 && shouldCancel)
    {
      return {};
    }
    const float64 boundary = histogram.min + ((static_cast<float64>(bin) + 1.0) * histogram.bin_width);
    const float64 measurement = histogram.min + ((static_cast<float64>(bin) + 0.5) * histogram.bin_width);
    if(!std::isfinite(boundary) || !std::isfinite(measurement) || boundary <= previousBoundary || (bin != 0 && measurement <= previousMeasurement))
    {
      return MakeErrorResult<float64>(k_OtsuCollapsedBins, "Otsu histogram boundaries or measurements collapse at the selected precision. Rescale the finite input or use fewer histogram bins.");
    }
    previousBoundary = boundary;
    previousMeasurement = measurement;
  }
  return {{inverseBinWidth}};
}

inline Result<float64> ConfigureOtsuBinsAndGetInverseWidth(Histogram& histogram, bool nativeConstant, const std::atomic_bool& shouldCancel)
{
  return ConfigureHistogramBins(histogram, nativeConstant, true, shouldCancel);
}

template <class T, class BoundT>
[[nodiscard]] bool TryAccumulateHistogramValue(Histogram& histogram, float64 inverseBinWidth, T value, BoundT minValue, BoundT maxValue, usize frequency = 1)
{
  usize bin = 0;
  if(value >= maxValue && minValue != maxValue)
  {
    bin = histogram.counts.size() - 1;
  }
  else if(value > minValue && minValue != maxValue)
  {
    const auto sample = static_cast<float64>(value);
    const float64 coordinate = (sample - histogram.min) * inverseBinWidth;
    if(!std::isfinite(coordinate) || coordinate < 0.0)
    {
      return false;
    }

    const usize lastBin = histogram.counts.size() - 1;
    // Keep the fast estimate. Compare against the actual half-open edges to correct rounding at a boundary.
    bin = coordinate >= static_cast<float64>(lastBin) ? lastBin : static_cast<usize>(coordinate);
    const auto atOrAboveEdge = [&](usize index) { return sample >= histogram.min + static_cast<float64>(index) * histogram.bin_width; };
    // A native integral sample can round to the histogram minimum even when it exceeds the native bound.
    // Keep that sample in the first bin if several edges also round to the minimum.
    if((bin != 0 && !atOrAboveEdge(bin)) || (bin < lastBin && atOrAboveEdge(bin + 1) && sample > histogram.min))
    {
      const auto interiorEdges = std::views::iota(usize{1}, histogram.counts.size());
      bin = static_cast<usize>(std::ranges::partition_point(interiorEdges, atOrAboveEdge) - interiorEdges.begin());
    }
  }
  histogram.counts[bin] += frequency;
  return true;
}

inline Result<> MakeOtsuBinCoordinateError()
{
  return MakeErrorResult(k_OtsuInvalidBinCoordinate, "A selected finite value has an unusable histogram coordinate. Rescale the input before binning.");
}

template <class T, class MaskT>
Result<> AccumulateOtsuBatch(Histogram& histogram, T minValue, T maxValue, float64 inverseBinWidth, nonstd::span<const T> values, nonstd::span<const MaskT> maskValues,
                             const std::atomic_bool& shouldCancel)
{
  for(usize i = 0; i < values.size(); ++i)
  {
    if((i % 65536) == 0 && shouldCancel)
    {
      return {};
    }
    if((!maskValues.empty() && !maskValues[i]) || !std::isfinite(static_cast<float64>(values[i])))
    {
      continue;
    }
    if(!TryAccumulateHistogramValue(histogram, inverseBinWidth, values[i], minValue, maxValue))
    {
      return MakeOtsuBinCoordinateError();
    }
  }
  return {};
}
inline constexpr usize k_OtsuRangeBlockValues = 262144;

template <class T, class MaskT>
ArrayMinMax<T> ReduceOtsuFloatingBlock(nonstd::span<const T> values, nonstd::span<const MaskT> maskValues, const std::atomic_bool& shouldCancel)
{
  ArrayMinMax<T> summary;
  for(usize index = 0; index < values.size(); ++index)
  {
    if((index % 65536) == 0 && shouldCancel)
    {
      return summary;
    }
    if(!maskValues.empty() && !maskValues[index])
    {
      continue;
    }
    const T value = values[index];
    if(std::isfinite(value))
    {
      summary.addValue(value);
    }
  }
  return summary;
}

template <class T, class MaskT>
ArrayMinMax<T> ReduceOtsuFloatingRange(nonstd::span<const T> values, nonstd::span<const MaskT> maskValues, const std::atomic_bool& shouldCancel)
{
  if(values.size() <= k_OtsuRangeBlockValues)
  {
    return ReduceOtsuFloatingBlock(values, maskValues, shouldCancel);
  }
  // The caller caps each resident view/owned batch. This table never has one entry per full-image block.
  const usize blockCount = 1 + ((values.size() - 1) / k_OtsuRangeBlockValues);
  std::vector<ArrayMinMax<T>> summaries(blockCount);
  ParallelDataAlgorithm algorithm;
  algorithm.setRange(0, blockCount);
  algorithm.execute([&](const Range& range) {
    for(usize block = range.min(); block < range.max(); ++block)
    {
      if(shouldCancel)
      {
        return;
      }
      const usize start = block * k_OtsuRangeBlockValues;
      const usize count = std::min(k_OtsuRangeBlockValues, values.size() - start);
      summaries[block] = ReduceOtsuFloatingBlock(values.subspan(start, count), maskValues.empty() ? nonstd::span<const MaskT>{} : maskValues.subspan(start, count), shouldCancel);
    }
  });
  ArrayMinMax<T> summary;
  for(const auto& block : summaries)
  {
    if(shouldCancel)
    {
      return {};
    }
    summary.merge(block);
  }
  return summary;
}

inline constexpr usize k_HistogramRingSize = 65536;

template <class T>
struct HistogramFrequencyEntry
{
  T value{};
  usize count = 0;
};

// The ring is optional. Keep a complete transfer payload ahead of it in the working-memory budget.
template <class T>
class CompactHistogramFrequencies
{
public:
  CompactHistogramFrequencies(bool external, bool payloadGranted)
  {
    if constexpr(std::is_integral_v<T>)
    {
      constexpr usize k_Bytes = k_HistogramRingSize * sizeof(HistogramFrequencyEntry<T>);
      if(external)
      {
        if(!payloadGranted || ResolvePreferredWorkingMemoryBytes(k_Bytes) < k_Bytes)
        {
          return;
        }
        m_Reservation = CacheMemoryBudgetManager::Instance().tryReserveWorkingMemoryWithoutEviction(k_Bytes);
        if(m_Reservation.sizeBytes() != k_Bytes)
        {
          return;
        }
      }
      m_Entries.resize(k_HistogramRingSize);
    }
  }

  void addValue(T value, const ArrayMinMax<T>& bounds)
  {
    if(m_Entries.empty())
    {
      return;
    }
    using KeyType = UnsignedIntegralType<T>;
    constexpr KeyType k_Mask = static_cast<KeyType>(k_HistogramRingSize - 1);
    if(IntegralMonotonicKey(bounds.max) - IntegralMonotonicKey(bounds.min) > k_Mask)
    {
      std::vector<HistogramFrequencyEntry<T>>{}.swap(m_Entries);
      m_Reservation = {};
      return;
    }
    // With a span smaller than the ring, two different values cannot have the same low bits.
    auto& entry = m_Entries[static_cast<usize>(IntegralMonotonicKey(value) & k_Mask)];
    entry.value = value;
    ++entry.count;
  }

  bool available() const noexcept
  {
    return !m_Entries.empty();
  }

  Result<> fillBins(Histogram& histogram, float64 inverseWidth, const ArrayMinMax<T>& bounds, const std::atomic_bool& shouldCancel) const
  {
    for(const auto& entry : m_Entries)
    {
      if(shouldCancel)
      {
        return {};
      }
      if(entry.count != 0 && !TryAccumulateHistogramValue(histogram, inverseWidth, entry.value, bounds.min, bounds.max, entry.count))
      {
        return MakeOtsuBinCoordinateError();
      }
    }
    return {};
  }

private:
  CacheMemoryBudgetManager::WorkingMemoryReservation m_Reservation;
  std::vector<HistogramFrequencyEntry<T>> m_Entries;
};

template <class T, class MaskT, class ScanT>
Result<> BuildNativeHistogram(Histogram& histogram, usize& sampleCount, const std::atomic_bool& shouldCancel, bool external, bool payloadGranted, bool checkBoundaries, const ScanT& scan)
{
  ArrayMinMax<T> bounds;
  CompactHistogramFrequencies<T> frequencies(external, payloadGranted);
  Result<> status = scan([&](nonstd::span<const T> values, nonstd::span<const MaskT> mask) -> Result<> {
    if constexpr(std::is_floating_point_v<T>)
    {
      bounds.merge(ReduceOtsuFloatingRange(values, mask, shouldCancel));
    }
    else
    {
      for(usize index = 0; index < values.size(); ++index)
      {
        if((index % 65536) == 0 && shouldCancel)
        {
          return {};
        }
        if(mask.empty() || mask[index])
        {
          bounds.addValue(values[index]);
          frequencies.addValue(values[index], bounds);
        }
      }
    }
    return {};
  });
  sampleCount = bounds.count;
  if(status.invalid() || shouldCancel || sampleCount == 0)
  {
    return status;
  }
  histogram.min = static_cast<float64>(bounds.min);
  histogram.max = static_cast<float64>(bounds.max);
  // The generic integral API uses its Float64 limits. Otsu distinguishes a native constant from precision loss.
  const bool constant = checkBoundaries ? bounds.min == bounds.max : histogram.min == histogram.max;
  if(checkBoundaries && !constant && histogram.min == histogram.max)
  {
    AccumulateTransferResult(
        status, MakeErrorResult(k_OtsuInvalidBinWidth,
                                fmt::format("Distinct native histogram endpoints [{}, {}] both convert to Float64 {} for {} bins. Shift the input values toward zero before conversion to Float64.",
                                            bounds.min, bounds.max, histogram.min, histogram.counts.size())));
    return status;
  }
  auto widthResult = checkBoundaries ? ConfigureOtsuBinsAndGetInverseWidth(histogram, constant, shouldCancel) : ConfigureHistogramBins(histogram, constant, false, shouldCancel);
  if(widthResult.invalid())
  {
    AccumulateTransferResult(status, ConvertResult(std::move(widthResult)));
    return status;
  }
  const float64 inverseWidth = widthResult.value();
  AccumulateTransferResult(status, ConvertResult(std::move(widthResult)));
  if(shouldCancel)
  {
    return status;
  }
  if(constant)
  {
    histogram.counts.front() = sampleCount;
    return status;
  }
  if(frequencies.available())
  {
    AccumulateTransferResult(status, frequencies.fillBins(histogram, inverseWidth, bounds, shouldCancel));
  }
  else
  {
    AccumulateTransferResult(
        status, scan([&](nonstd::span<const T> values, nonstd::span<const MaskT> mask) { return AccumulateOtsuBatch(histogram, bounds.min, bounds.max, inverseWidth, values, mask, shouldCancel); }));
  }
  return status;
}

// The generic histogram API observes each bulk read, including reads on derived resident stores.
template <class T, class VisitorT>
Result<> ScanHistogramValues(const AbstractDataStore<T>& store, usize batchValues, const std::atomic_bool& shouldCancel, const VisitorT& visitor)
{
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-c-arrays,modernize-avoid-c-arrays) -- Bulk reads require contiguous bool storage when T is bool. std::vector<bool> packs its elements.
  auto buffer = std::make_unique_for_overwrite<T[]>(batchValues);
  Result<> status;
  for(usize start = 0; start < store.getSize();)
  {
    if(shouldCancel)
    {
      break;
    }
    const usize count = std::min(batchValues, store.getSize() - start);
    AccumulateTransferResult(status, store.copyIntoBuffer(start, nonstd::span<T>(buffer.get(), count)));
    if(status.invalid() || shouldCancel)
    {
      break;
    }
    AccumulateTransferResult(status, visitor(nonstd::span<const T>(buffer.get(), count), nonstd::span<const uint8>{}));
    if(status.invalid())
    {
      break;
    }
    start += count;
  }
  return status;
}
} // namespace detail

/**
 * @brief Bins every value of @p store into @p numBins uniform bins over [min, max].
 *
 * Values are clamped into range, so @p max lands in the last bin. The byte-capped buffer keeps memory
 * bounded.
 * @tparam T Numeric store value type.
 * @param store Source of the samples.
 * @param numBins Number of uniform bins.
 * @param min Lower limit in input units.
 * @param max Upper limit in input units.
 * @param shouldCancel Requests cancellation between blocks.
 * @param options Transfer size preference.
 * @return Histogram or a transfer or numeric error. Cancellation can return partial counts.
 *
 * The serial bulk I/O, cancel checks, and transfer-error propagation mirror StreamingStatistics.hpp.
 */
template <class T>
Result<Histogram> ComputeHistogram(const AbstractDataStore<T>& store, usize numBins, float64 min, float64 max, const std::atomic_bool& shouldCancel, const HistogramScanOptions& options = {})
{
  if(numBins > std::vector<usize>{}.max_size())
  {
    return MakeErrorResult<Histogram>(k_OtsuBinAllocationTooLarge, "Histogram bin storage exceeds the addressable allocation size. Reduce the bin count.");
  }
  Histogram histogram = detail::InitializeHistogram(numBins, min, max);
  const usize total = store.getSize();
  if(numBins == 0 || total == 0 || shouldCancel)
  {
    return {{std::move(histogram)}};
  }
  const bool constant = !(max > min);
  auto widthResult = detail::ConfigureHistogramBins(histogram, constant, false, shouldCancel);
  if(widthResult.invalid())
  {
    return ConvertInvalidResult<Histogram>(std::move(widthResult));
  }
  if(constant)
  {
    histogram.counts.front() = total;
    return {{std::move(histogram)}};
  }
  const auto plan = detail::ReserveHistogramScanBuffer<T>(store, total, options);
  auto status = detail::ScanHistogramValues(store, plan.values, shouldCancel, [&](nonstd::span<const T> values, nonstd::span<const uint8>) -> Result<> {
    for(usize index = 0; index < values.size(); ++index)
    {
      if((index % 65536) == 0 && shouldCancel)
      {
        return {};
      }
      const float64 value = static_cast<float64>(values[index]);
      if(std::isfinite(value) && !detail::TryAccumulateHistogramValue(histogram, widthResult.value(), value, min, max))
      {
        return detail::MakeOtsuBinCoordinateError();
      }
    }
    return {};
  });
  return ConvertResultTo(std::move(status), std::move(histogram));
}

/**
 * @brief Bins an integer store while finding its native range.
 * @tparam T Non-Boolean integer type.
 * @param store Source of the samples.
 * @param numBins Number of uniform bins.
 * @param shouldCancel Requests cancellation between blocks.
 * @param options Transfer size preference.
 * @return Histogram or a transfer or numeric error. Cancellation can return partial counts.
 *
 * A frequency ring saves one read pass for spans up to 65,535 when the budget covers the ring and the transfer buffer.
 * A wider range or a smaller grant uses a second bounded pass for nonconstant data.
 */
template <class T>
Result<Histogram> ComputeIntegralHistogram(const AbstractDataStore<T>& store, usize numBins, const std::atomic_bool& shouldCancel, const HistogramScanOptions& options = {})
{
  static_assert(std::is_integral_v<T> && !std::is_same_v<T, bool>, "ComputeIntegralHistogram requires a non-boolean integral type");
  if(numBins > std::vector<usize>{}.max_size())
  {
    return MakeErrorResult<Histogram>(k_OtsuBinAllocationTooLarge, "Histogram bin storage exceeds the addressable allocation size. Reduce the bin count.");
  }
  Histogram histogram = detail::InitializeHistogram(numBins, 0.0, 0.0);
  const usize total = store.getSize();
  if(numBins == 0 || total == 0 || shouldCancel)
  {
    return {{std::move(histogram)}};
  }
  const auto plan = detail::ReserveHistogramScanBuffer<T>(store, total, options);
  auto scan = [&](const auto& visitor) { return detail::ScanHistogramValues(store, plan.values, shouldCancel, visitor); };
  const bool external = store.getStoreType() == IDataStore::StoreType::OutOfCore;
  usize sampleCount = 0;
  auto status = detail::BuildNativeHistogram<T, uint8>(histogram, sampleCount, shouldCancel, external, plan.reservation.sizeBytes() >= sizeof(T), false, scan);
  return ConvertResultTo(std::move(status), std::move(histogram));
}

namespace detail
{
/**
 * @brief Bit-exact port of itk::Math::FloatAlmostEqual<double> (itkMath.h / itkMathDetail.h, ITK v5.4.4).
 *        Used to reproduce ITK's tie-breaking in the multi-Otsu search so the same bins are selected.
 *        The default @p maxUlps here is 1 to match the OtsuMultipleThresholdsCalculator call site.
 */
inline bool FloatAlmostEqual(float64 x1, float64 x2, int64 maxUlps = 1)
{
  // Close-to-zero guard (ITK default maxAbsoluteDifference = 0.1 * epsilon).
  constexpr float64 k_MaxAbsoluteDifference = 0.1 * std::numeric_limits<float64>::epsilon();
  const float64 absDifference = std::abs(x1 - x2);
  if(absDifference <= k_MaxAbsoluteDifference)
  {
    return true;
  }
  if(std::signbit(x1) != std::signbit(x2))
  {
    return false;
  }
  // Signed-magnitude -> monotonic ULP ordering (itk::Math::Detail::FloatIEEE<double>::AsULP).
  auto asULP = [](float64 f) -> int64 {
    uint64 u = 0;
    std::memcpy(&u, &f, sizeof(u));
    const bool sign = (u >> 63) != 0;
    const uint64 signMask = ~(~static_cast<uint64>(0) >> 1); // 0x8000000000000000
    int64 asInt = 0;
    std::memcpy(&asInt, &u, sizeof(asInt));
    return sign ? static_cast<int64>(signMask - u) : asInt;
  };
  int64 ulps = asULP(x1) - asULP(x2);
  if(ulps < 0)
  {
    ulps = -ulps;
  }
  return ulps <= maxUlps;
}

struct OtsuClassStatistics
{
  std::vector<float64> mean;
  std::vector<float64> frequency;
};

inline bool OtsuObjectiveIsUsable(float64 globalMean, const OtsuClassStatistics& classes, float64 objective, bool allowZero = false)
{
  const auto& [classMean, classFrequency] = classes;
  if(!std::isfinite(globalMean) || !std::isfinite(objective) || objective < 0.0)
  {
    return false;
  }
  bool hasNonzeroTerm = false;
  for(usize j = 0; j < classMean.size(); ++j)
  {
    const float64 mean = classMean[j];
    const float64 square = mean * mean;
    if(!std::isfinite(mean) || !std::isfinite(classFrequency[j]) || classFrequency[j] < 0.0 || (classFrequency[j] > 0.0 && (!std::isfinite(square) || (mean != 0.0 && square == 0.0))))
    {
      return false;
    }
    hasNonzeroTerm = hasNonzeroTerm || (classFrequency[j] > 0.0 && square > 0.0);
  }
  return allowZero || objective != 0.0 || !hasNonzeroTerm;
}

inline Result<std::vector<float64>> ComputeOtsuThresholds(const Histogram& histogram, usize numThresholds, bool valleyEmphasis, bool returnBinMidpoint, const std::atomic_bool& shouldCancel)
{
  const usize numBins = histogram.counts.size();
  std::vector<float64> thresholds;
  if(shouldCancel)
  {
    return {};
  }
  if(numThresholds == 0 || numThresholds >= numBins)
  {
    return MakeErrorResult<std::vector<float64>>(k_OtsuInvalidThresholdCount, "Otsu requires a positive threshold count smaller than the number of bins. Adjust the threshold or bin count.");
  }
  if(numThresholds + 1 > std::vector<float64>{}.max_size())
  {
    return MakeErrorResult<std::vector<float64>>(k_OtsuBinAllocationTooLarge, "Otsu class storage exceeds the addressable allocation size. Reduce the threshold count.");
  }
  float64 totalCount = 0.0;
  for(usize bin = 0; bin < numBins; ++bin)
  {
    if((bin % 65536) == 0 && shouldCancel)
    {
      return {};
    }
    totalCount += static_cast<float64>(histogram.counts[bin]);
  }
  if(totalCount <= 0.0)
  {
    return MakeErrorResult<std::vector<float64>>(k_OtsuEmptyHistogram, "Otsu requires at least one histogram sample. Supply a histogram with selected finite values.");
  }
  if(!std::isfinite(histogram.min) || !std::isfinite(histogram.max) || !std::isfinite(histogram.bin_width) || histogram.max < histogram.min || histogram.bin_width < 0.0 ||
     (histogram.bin_width == 0.0 && histogram.min != histogram.max))
  {
    return MakeErrorResult<std::vector<float64>>(k_OtsuInvalidHistogram,
                                                 "Otsu requires finite ordered bounds and a positive bin width for a nonconstant range. Rebuild the histogram from selected finite values.");
  }
  if(histogram.bin_width == 0.0)
  {
    return {{std::vector<float64>(numThresholds, histogram.min)}};
  }

  // Per-bin measurement value == bin midpoint (ITK Histogram::GetMeasurementVector(bin)[0]).
  auto measurement = [&](usize bin) -> float64 { return histogram.min + ((static_cast<float64>(bin) + 0.5) * histogram.bin_width); };
  auto frequency = [&](usize bin) -> float64 { return static_cast<float64>(histogram.counts[bin]); };

  const usize numberOfClasses = numThresholds + 1;

  // --- Global mean (ITK: sum of measurement*frequency over all bins, normalized by total frequency) ---
  float64 globalMean = 0.0;
  for(usize b = 0; b < numBins; ++b)
  {
    if((b % 65536) == 0 && shouldCancel)
    {
      return {};
    }
    globalMean += measurement(b) * frequency(b);
  }
  globalMean /= totalCount;

  // --- Initialize thresholds to the lowest configuration [0, 1, ..., numThresholds-1] ---
  std::vector<usize> thresholdIndexes(numThresholds);
  for(usize j = 0; j < numThresholds; ++j)
  {
    if((j % 65536) == 0 && shouldCancel)
    {
      return {};
    }
    thresholdIndexes[j] = j;
  }
  std::vector<usize> maxVarThresholdIndexes = thresholdIndexes;

  // --- Frequency of the initial classes ---
  OtsuClassStatistics classes;
  auto& classFrequency = classes.frequency;
  classFrequency.resize(numberOfClasses);
  float64 freqSum = 0.0;
  for(usize j = 0; j < numberOfClasses - 1; ++j)
  {
    if((j % 65536) == 0 && shouldCancel)
    {
      return {};
    }
    classFrequency[j] = frequency(thresholdIndexes[j]);
    freqSum += classFrequency[j];
  }
  classFrequency[numberOfClasses - 1] = totalCount - freqSum;

  std::vector<float64> probabilities;
  if(valleyEmphasis)
  {
    if(numBins > probabilities.max_size())
    {
      return MakeErrorResult<std::vector<float64>>(k_OtsuBinAllocationTooLarge, "Otsu valley probabilities exceed the addressable allocation size. Reduce the bin count or disable Valley Emphasis.");
    }
    probabilities.resize(numBins);
    for(usize bin = 0; bin < numBins; ++bin)
    {
      if((bin % 65536) == 0 && shouldCancel)
      {
        return {};
      }
      probabilities[bin] = frequency(bin) / totalCount;
    }
  }

  // --- Mean of the initial classes ---
  auto& classMean = classes.mean;
  classMean.resize(numberOfClasses);
  float64 meanSum = 0.0;
  for(usize j = 0; j < numberOfClasses - 1; ++j)
  {
    if((j % 65536) == 0 && shouldCancel)
    {
      return {};
    }
    classMean[j] = (classFrequency[j] > 0.0) ? measurement(thresholdIndexes[j]) : 0.0;
    meanSum += classMean[j] * classFrequency[j];
  }
  classMean[numberOfClasses - 1] = (classFrequency[numberOfClasses - 1] > 0.0) ? (globalMean * totalCount - meanSum) / classFrequency[numberOfClasses - 1] : 0.0;

  // --- Between-class variance of the initial configuration ---
  float64 maxVarBetween = 0.0;
  for(usize j = 0; j < numberOfClasses; ++j)
  {
    if((j % 65536) == 0 && shouldCancel)
    {
      return {};
    }
    maxVarBetween += classFrequency[j] * (classMean[j] * classMean[j]);
  }
  maxVarBetween /= totalCount;

  if(!OtsuObjectiveIsUsable(globalMean, classes, maxVarBetween))
  {
    return MakeErrorResult<std::vector<float64>>(k_OtsuInvalidClassVariance,
                                                 "Otsu class means or variance overflowed or collapsed through underflow. Rescale the selected finite input before thresholding.");
  }

  // Valley emphasis weighting of the initial configuration. NOTE: this deliberately reproduces the ITK
  // quirk where the initial factor is assigned (=) per threshold rather than accumulated (+=); only the
  // last threshold's PDF survives. The in-loop factor below uses the correct accumulation.
  if(valleyEmphasis)
  {
    float64 valleyEmphasisFactor = 0.0;
    for(usize j = 0; j < numberOfClasses - 1; ++j)
    {
      valleyEmphasisFactor = probabilities[thresholdIndexes[j]];
    }
    valleyEmphasisFactor = 1.0 - valleyEmphasisFactor;
    maxVarBetween = maxVarBetween * valleyEmphasisFactor;
    if(!OtsuObjectiveIsUsable(globalMean, classes, maxVarBetween, valleyEmphasisFactor == 0.0))
    {
      return MakeErrorResult<std::vector<float64>>(k_OtsuInvalidInitialValleyObjective,
                                                   "Otsu valley-weighted initial objective is not finite or usable. Rescale the selected finite input or disable Valley Emphasis.");
    }
  }

  // --- IncrementThresholds: advance the odometer-style threshold configuration by one step. ---
  // Returns false when the search space is exhausted. Mutates thresholdIndexes/classMean/classFrequency.
  auto incrementThresholds = [&]() -> bool {
    // From the upper threshold down.
    for(int64 j = static_cast<int64>(numThresholds) - 1; j >= 0; --j)
    {
      const usize uj = static_cast<usize>(j);
      // Highest index this threshold may occupy (ITK: numBins - 2 - (numThresholds-1-j)); use signed math to
      // avoid unsigned underflow on tiny histograms.
      const int64 upperLimit = static_cast<int64>(numBins) - 2 - (static_cast<int64>(numThresholds) - 1 - j);
      if(static_cast<int64>(thresholdIndexes[uj]) < upperLimit)
      {
        ++thresholdIndexes[uj];

        const float64 meanOld = classMean[uj];
        const float64 freqOld = classFrequency[uj];

        classFrequency[uj] += frequency(thresholdIndexes[uj]);
        if(classFrequency[uj] > 0.0)
        {
          classMean[uj] = (meanOld * freqOld + measurement(thresholdIndexes[uj]) * frequency(thresholdIndexes[uj])) / classFrequency[uj];
        }
        else
        {
          classMean[uj] = 0.0;
        }

        // Reset higher thresholds adjacent to their predecessor and recompute their class mean/frequency.
        for(usize k = uj + 1; k < numThresholds; ++k)
        {
          thresholdIndexes[k] = thresholdIndexes[k - 1] + 1;
          classFrequency[k] = frequency(thresholdIndexes[k]);
          classMean[k] = (classFrequency[k] > 0.0) ? measurement(thresholdIndexes[k]) : 0.0;
        }

        // Recompute the highest class as the remainder.
        classFrequency[numberOfClasses - 1] = totalCount;
        classMean[numberOfClasses - 1] = globalMean * totalCount;
        for(usize k = 0; k < numberOfClasses - 1; ++k)
        {
          classFrequency[numberOfClasses - 1] -= classFrequency[k];
          classMean[numberOfClasses - 1] -= classMean[k] * classFrequency[k];
        }
        if(classFrequency[numberOfClasses - 1] > 0.0)
        {
          classMean[numberOfClasses - 1] /= classFrequency[numberOfClasses - 1];
        }
        else
        {
          classMean[numberOfClasses - 1] = 0.0;
        }

        return true; // Incremented.
      }
      if(j == 0)
      {
        return false; // The last threshold configuration is complete.
      }
    }
    return true;
  };

  // --- Explore every configuration; keep the one with maximum (valley-weighted) between-class variance. ---
  while(incrementThresholds())
  {
    if(shouldCancel)
    {
      return {};
    }
    float64 varBetween = 0.0;
    for(usize j = 0; j < numberOfClasses; ++j)
    {
      // Liao/Chen/Chung simplification of the between-class variance: sum_k omega_k * mu_k^2 (the constant
      // -mu_T^2 term is dropped since we only need the argmax).
      varBetween += classFrequency[j] * (classMean[j] * classMean[j]);
    }
    varBetween /= totalCount;
    if(!OtsuObjectiveIsUsable(globalMean, classes, varBetween))
    {
      return MakeErrorResult<std::vector<float64>>(k_OtsuInvalidCandidateObjective,
                                                   "Otsu candidate class means or variance overflowed or collapsed through underflow. Rescale the selected finite input before thresholding.");
    }

    if(valleyEmphasis)
    {
      float64 valleyEmphasisFactor = 0.0;
      for(usize j = 0; j < numberOfClasses - 1; ++j)
      {
        valleyEmphasisFactor += probabilities[thresholdIndexes[j]];
      }
      valleyEmphasisFactor = 1.0 - valleyEmphasisFactor;
      varBetween = varBetween * valleyEmphasisFactor;
      if(!OtsuObjectiveIsUsable(globalMean, classes, varBetween, valleyEmphasisFactor == 0.0))
      {
        return MakeErrorResult<std::vector<float64>>(k_OtsuInvalidCandidateValleyObjective,
                                                     "Otsu valley-weighted candidate objective is not finite or usable. Rescale the selected finite input or disable Valley Emphasis.");
      }
    }

    if(varBetween > maxVarBetween && !detail::FloatAlmostEqual(maxVarBetween, varBetween, 1))
    {
      maxVarBetween = varBetween;
      maxVarThresholdIndexes = thresholdIndexes;
    }
  }

  // --- Convert the selected bins to threshold values in input-intensity units. ---
  thresholds.resize(numThresholds);
  for(usize t = 0; t < numThresholds; ++t)
  {
    if((t % 65536) == 0 && shouldCancel)
    {
      return {};
    }
    const float64 offset = returnBinMidpoint ? 0.5 : 1.0;
    thresholds[t] = histogram.min + (static_cast<float64>(maxVarThresholdIndexes[t]) + offset) * histogram.bin_width;
  }
  return {{std::move(thresholds)}};
}
} // namespace detail

/**
 * @brief Fits multiple Otsu thresholds using bin midpoints as measurements, as in ITK v5.4.4.
 * @param histogram Binned counts and their intensity range.
 * @param numThresholds Number of thresholds to fit.
 * @param valleyEmphasis Give more weight to thresholds in bins with fewer samples.
 * @param returnBinMidpoint Return each selected bin's midpoint instead of its upper edge.
 * @return `numThresholds` values in input-intensity units. Returns an empty vector for zero thresholds,
 * insufficient bins, a histogram with no samples, or unusable numeric data.
 */
inline std::vector<float64> OtsuMultipleThresholds(const Histogram& histogram, usize numThresholds, bool valleyEmphasis, bool returnBinMidpoint)
{
  const std::atomic_bool shouldCancel{false};
  auto result = detail::ComputeOtsuThresholds(histogram, numThresholds, valleyEmphasis, returnBinMidpoint, shouldCancel);
  if(result.invalid())
  {
    return {};
  }
  return std::move(result.value());
}
} // namespace nx::core::image_processing
