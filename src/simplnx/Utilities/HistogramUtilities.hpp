#pragma once

#include "simplnx/simplnx_export.hpp"

#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/Utilities/MaskCompareUtilities.hpp"

#include <algorithm>
#include <atomic>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <tuple>
#include <vector>

namespace nx::core::histogram_utilities
{
namespace serial
{
/**
 * @brief Returns the lower-bound offset in a row of paired histogram ranges.
 * @param bin Zero-based histogram bin index.
 * @pre The row contains two elements per bin and bin is a valid index in the row.
 */
constexpr usize BinRangeIndex(usize bin)
{
  return bin * 2;
}
} // namespace serial

namespace concurrent
{
template <typename T>
using FeatureHasDataStatsType = std::tuple<std::vector<uint64>, std::vector<T>, std::vector<T>, std::vector<float32>, std::vector<std::map<T, uint64>>>;

template <typename T>
FeatureHasDataStatsType<T> CalculateFeatureHasDataStats(const AbstractDataStore<T>& inputDataStore, const AbstractDataStore<int32>& featureIdsStore, usize startFeatureId, usize endFeatureId,
                                                        const std::unique_ptr<mask_compare_utilities::MaskCompare>& mask, const std::function<void(usize)>& reportProgress,
                                                        const std::atomic_bool& shouldCancel)
{
  const usize numTuples = featureIdsStore.getNumberOfTuples();
  const usize numCurrentFeatures = endFeatureId - startFeatureId;

  std::vector<uint64> length(numCurrentFeatures, 0);
  std::vector<T> min(numCurrentFeatures, std::numeric_limits<T>::max());
  std::vector<T> max(numCurrentFeatures, std::numeric_limits<T>::min());
  std::vector<float32> summation(numCurrentFeatures, 0);
  std::vector<std::map<T, uint64>> modalMaps(numCurrentFeatures);
  constexpr usize k_ProgressChunkSize = 4096;

  for(usize chunkStart = 0; chunkStart < numTuples; chunkStart += k_ProgressChunkSize)
  {
    if(shouldCancel)
    {
      return {};
    }
    const usize chunkEnd = std::min(chunkStart + k_ProgressChunkSize, numTuples);
    for(usize i = chunkStart; i < chunkEnd; ++i)
    {
      if(mask != nullptr && !mask->isTrue(i))
      {
        continue;
      }
      for(usize j = 0; j < numCurrentFeatures; j++)
      {
        if(featureIdsStore[i] != static_cast<int32>(startFeatureId + j))
        {
          continue;
        }

        ++length[j];

        if(inputDataStore[i] < min[j])
        {
          min[j] = inputDataStore[i];
        }

        if(inputDataStore[i] > max[j])
        {
          max[j] = inputDataStore[i];
        }

        summation[j] = summation[j] + inputDataStore[i];

        modalMaps[j][inputDataStore[i]]++;
      }
    }
    if(reportProgress)
    {
      reportProgress(chunkEnd - chunkStart);
    }
  }

  return {std::make_tuple(length, min, max, summation, modalMaps)};
}
} // namespace concurrent
} // namespace nx::core::histogram_utilities
