#pragma once

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageTransferResult.hpp"
#include "simplnx/Utilities/ImageProcessing/StreamingStatistics.hpp"
#include "simplnx/Utilities/ImageProcessing/WorkingMemory.hpp"

#include <fmt/format.h>
#include <nonstd/span.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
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
/** @brief The threshold search received no contributing samples. */
inline constexpr int32 k_OtsuEmptyHistogram = -28905;
/** @brief The threshold search received inconsistent histogram geometry. */
inline constexpr int32 k_OtsuInvalidHistogram = -28906;
/** @brief The bin width or its reciprocal cannot represent the selected range. */
inline constexpr int32 k_OtsuInvalidBinWidth = -28956;
/** @brief Adjacent bin boundaries or centers coincide at the selected precision. */
inline constexpr int32 k_OtsuCollapsedBins = -28957;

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

namespace detail
{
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

inline Result<float64> ConfigureHistogramBins(Histogram& histogram, bool constant, const std::atomic_bool& shouldCancel)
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

template <class T, class BoundT>
void AccumulateHistogramValue(Histogram& histogram, float64 inverseBinWidth, T value, BoundT minValue, BoundT maxValue, usize frequency = 1)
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
    AccumulateHistogramValue(histogram, inverseBinWidth, values[i], minValue, maxValue);
  }
  return {};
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

  void fillBins(Histogram& histogram, float64 inverseWidth, const ArrayMinMax<T>& bounds, const std::atomic_bool& shouldCancel) const
  {
    for(const auto& entry : m_Entries)
    {
      if(shouldCancel)
      {
        return;
      }
      if(entry.count != 0)
      {
        AccumulateHistogramValue(histogram, inverseWidth, entry.value, bounds.min, bounds.max, entry.count);
      }
    }
  }

private:
  CacheMemoryBudgetManager::WorkingMemoryReservation m_Reservation;
  std::vector<HistogramFrequencyEntry<T>> m_Entries;
};

template <class T, class MaskT, class ScanT>
Result<> BuildNativeHistogram(Histogram& histogram, usize& sampleCount, const std::atomic_bool& shouldCancel, bool external, bool payloadGranted, const ScanT& scan)
{
  ArrayMinMax<T> bounds;
  CompactHistogramFrequencies<T> frequencies(external, payloadGranted);
  Result<> status = scan([&](nonstd::span<const T> values, nonstd::span<const MaskT> mask) -> Result<> {
    for(usize index = 0; index < values.size(); ++index)
    {
      if((index % 65536) == 0 && shouldCancel)
      {
        return {};
      }
      if(!mask.empty() && !mask[index])
      {
        continue;
      }
      const T value = values[index];
      if constexpr(std::is_floating_point_v<T>)
      {
        if(!std::isfinite(value))
        {
          continue;
        }
      }
      bounds.addValue(value);
      if constexpr(std::is_integral_v<T>)
      {
        frequencies.addValue(value, bounds);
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
  const bool constant = bounds.min == bounds.max;
  if(!constant && histogram.min == histogram.max)
  {
    AccumulateTransferResult(
        status, MakeErrorResult(k_OtsuInvalidBinWidth,
                                fmt::format("Distinct native histogram endpoints [{}, {}] both convert to Float64 {} for {} bins. Shift the input values toward zero before conversion to Float64.",
                                            bounds.min, bounds.max, histogram.min, histogram.counts.size())));
    return status;
  }
  auto widthResult = ConfigureHistogramBins(histogram, constant, shouldCancel);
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
    frequencies.fillBins(histogram, inverseWidth, bounds, shouldCancel);
  }
  else
  {
    AccumulateTransferResult(
        status, scan([&](nonstd::span<const T> values, nonstd::span<const MaskT> mask) { return AccumulateOtsuBatch(histogram, bounds.min, bounds.max, inverseWidth, values, mask, shouldCancel); }));
  }
  return status;
}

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

template <bool ValidateInputs>
Result<std::vector<float64>> ComputeOtsuThresholds(const Histogram& histogram, usize numThresholds, bool valleyEmphasis, bool returnBinMidpoint, const std::atomic_bool& shouldCancel)
{
  const usize numBins = histogram.counts.size();
  std::vector<float64> thresholds;
  if(shouldCancel)
  {
    return {};
  }
  if constexpr(ValidateInputs)
  {
    if(numThresholds == 0 || numThresholds >= numBins)
    {
      return MakeErrorResult<std::vector<float64>>(k_OtsuInvalidThresholdCount, "Otsu requires a positive threshold count smaller than the number of bins. Adjust the threshold or bin count.");
    }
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
  if constexpr(ValidateInputs)
  {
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

} // namespace nx::core::image_processing
