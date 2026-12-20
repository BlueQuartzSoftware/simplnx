#include "ComputeFeatureClustering.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/Utilities/MaskCompareUtilities.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <algorithm>
#include <limits>
#include <random>

using namespace nx::core;

namespace
{
/**
 * @brief Creates a normalized random-reference distance distribution.
 * @param minDistance Identifies the first RDF distance.
 * @param maxDistance Identifies the last RDF distance.
 * @param numBins Identifies the requested RDF bin count.
 * @param boxDims Supplies physical ImageGeom dimensions.
 * @param boxRes Supplies ImageGeom spacing.
 * @param userSeedValue Seeds the reference distribution.
 * @return Normalized random-reference bin frequencies.
 *
 * The fixed 1,000-point sample gives reproducible normalization from userSeedValue.
 * This reference calculation does not inspect cancellation.
 */
std::vector<float32> GenerateRandomDistribution(float32 minDistance, float32 maxDistance, int32 numBins, const std::array<float32, 3>& boxDims, const std::array<float32, 3>& boxRes,
                                                uint64 userSeedValue)
{
  std::vector<float32> freq(numBins, 0);
  std::vector<float32> randomCentroids;
  std::vector<std::vector<float32>> distanceList;
  constexpr usize k_LargeNumber = 1000;
  constexpr usize k_NumDistances = k_LargeNumber * (k_LargeNumber - 1);

  // Random positions use physical ImageGeom dimensions and spacing.
  const auto xPoints = static_cast<usize>(boxDims[0] / boxRes[0]);
  const auto yPoints = static_cast<usize>(boxDims[1] / boxRes[1]);
  const auto zPoints = static_cast<usize>(boxDims[2] / boxRes[2]);

  const usize totalPoints = xPoints * yPoints * zPoints;

  const float32 stepSize = (maxDistance - minDistance) / static_cast<float32>(numBins);
  const float32 maxBoxDistance = sqrtf((boxDims[0] * boxDims[0]) + (boxDims[1] * boxDims[1]) + (boxDims[2] * boxDims[2]));
  const auto currentNumBins = static_cast<usize>(ceil((maxBoxDistance - minDistance) / stepSize));

  freq.resize(static_cast<usize>(currentNumBins + 1));

  std::mt19937_64 generator(userSeedValue);
  std::uniform_real_distribution<double> distribution(0.0, 1.0);

  randomCentroids.resize(k_LargeNumber * 3);

  for(usize i = 0; i < k_LargeNumber; i++)
  {
    const auto featureOwnerIdx = static_cast<usize>(distribution(generator) * static_cast<float64>(totalPoints));

    const usize column = featureOwnerIdx % xPoints;
    const usize row = (featureOwnerIdx / xPoints) % yPoints;
    const usize plane = featureOwnerIdx / (xPoints * yPoints);

    const auto xc = static_cast<float32>(static_cast<float32>(column) * boxRes[0]);
    const auto yc = static_cast<float32>(static_cast<float32>(row) * boxRes[1]);
    const auto zc = static_cast<float32>(static_cast<float32>(plane) * boxRes[2]);

    randomCentroids[3 * i] = xc;
    randomCentroids[3 * i + 1] = yc;
    randomCentroids[3 * i + 2] = zc;
  }

  distanceList.resize(k_LargeNumber);

  for(usize i = 0; i < k_LargeNumber; i++)
  {
    const float32 x = randomCentroids[3 * i];
    const float32 y = randomCentroids[3 * i + 1];
    const float32 z = randomCentroids[3 * i + 2];

    for(usize j = i + 1; j < k_LargeNumber; j++)
    {

      const float32 xn = randomCentroids[3 * j];
      const float32 yn = randomCentroids[3 * j + 1];
      const float32 zn = randomCentroids[3 * j + 2];

      float32 r = sqrtf((x - xn) * (x - xn) + (y - yn) * (y - yn) + (z - zn) * (z - zn));

      distanceList[i].push_back(r);
      distanceList[j].push_back(r);
    }
  }

  for(usize i = 0; i < k_LargeNumber; i++)
  {
    for(const auto distance : distanceList[i])
    {
      if(distance < minDistance)
      {
        freq[0]++;
      }
      else
      {
        const auto bin = static_cast<usize>((distance - minDistance) / stepSize);
        freq[bin + 1]++;
      }
    }
  }

  for(usize i = 0; i < currentNumBins + 1; i++)
  {
    freq[i] /= k_NumDistances;
  }

  return freq;
}
} // namespace

ComputeFeatureClustering::ComputeFeatureClustering(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                   ComputeFeatureClusteringInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

const std::atomic_bool& ComputeFeatureClustering::getCancel()
{
  return m_ShouldCancel;
}

usize ComputeFeatureClustering::RdfCacheIndex(usize numberOfBins, usize ensemble, usize bin)
{
  return numberOfBins * ensemble + bin;
}

Result<> ComputeFeatureClustering::operator()()
{
  const auto& imageGeometry = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->image_geometry_path);
  const auto& featurePhasesStoreRef = m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->feature_phases_array_path)->getDataStoreRef();
  const auto& centroidsStoreRef = m_DataStructure.getDataAs<Float32ArrayType>(m_InputValues->centroids_array_path)->getDataStoreRef();

  // Local feature arrays remove store access from the quadratic distance loop.
  const usize numPhases = featurePhasesStoreRef.getSize();
  std::vector<int32> featurePhasesCache(numPhases);
  Result<> ioResult = featurePhasesStoreRef.copyIntoBuffer(0, nonstd::span<int32>(featurePhasesCache.data(), numPhases));
  if(ioResult.invalid())
  {
    return ioResult;
  }

  const usize numCentroidValues = centroidsStoreRef.getSize();
  std::vector<float32> centroidsCache(numCentroidValues);
  ioResult = centroidsStoreRef.copyIntoBuffer(0, nonstd::span<float32>(centroidsCache.data(), numCentroidValues));
  if(ioResult.invalid())
  {
    return ioResult;
  }

  auto& clusteringList = m_DataStructure.getDataRefAs<NeighborList<float32>>(m_InputValues->clustering_list_array_name);
  auto& rdfStore = m_DataStructure.getDataAs<Float32ArrayType>(m_InputValues->rdf_array_name)->getDataStoreRef();
  auto& minMaxDistancesStore = m_DataStructure.getDataAs<Float32ArrayType>(m_InputValues->max_min_array_name)->getDataStoreRef();

  // A local RDF cache avoids a DataStore operation for each pair distance.
  const usize rdfSize = rdfStore.getSize();
  std::vector<float32> rdfCache(rdfSize, 0.0f);
  std::unique_ptr<mask_compare_utilities::MaskCompare> maskCompare;
  if(m_InputValues->remove_biased_features)
  {
    try
    {
      maskCompare = mask_compare_utilities::InstantiateMaskCompare(m_DataStructure, m_InputValues->biased_features_array_path);
    } catch(const std::out_of_range& exception)
    {
      // A direct caller can bypass preflight. This guard reports an invalid mask path or type.
      std::string message = fmt::format("Mask Array DataPath does not exist or is not of the correct type (Bool | UInt8) {}", m_InputValues->biased_features_array_path.toString());
      return MakeErrorResult(-54070, message);
    }
  }

  float32 x = 0.0f;
  float32 y = 0.0f;
  float32 z = 0.0f;
  float32 xn = 0.0f;
  float32 yn = 0.0f;
  float32 zn = 0.0f;
  float32 r = 0.0f;

  int32 bin = 0;
  int32 ensemble = 0;
  int32 totalPptFeatures = 0;
  float32 min = std::numeric_limits<float32>::max();
  float32 max = 0.0f;

  std::vector<std::vector<float32>> clusters;
  std::vector<float32> oldCount(m_InputValues->number_of_bins);
  std::vector<float32> randomRDF;

  const usize totalFeatures = numPhases;

  SizeVec3Type dims = imageGeometry.getDimensions();
  FloatVec3Type spacing = imageGeometry.getSpacing();

  const float32 sizeX = static_cast<float32>(dims[0]) * spacing[0];
  const float32 sizeY = static_cast<float32>(dims[1]) * spacing[1];
  const float32 sizeZ = static_cast<float32>(dims[2]) * spacing[2];

  // The random reference uses the physical ImageGeom extent and spacing.
  const std::array<float32, 3> boxDims = {sizeX, sizeY, sizeZ};
  const std::array<float32, 3> boxRes = {spacing[0], spacing[1], spacing[2]};

  for(usize i = 1; i < totalFeatures; i++)
  {
    if(featurePhasesCache[i] == m_InputValues->phase_number)
    {
      totalPptFeatures++;
    }
  }

  clusters.resize(totalFeatures);

  ThrottledMessageHandler progressThrottle(m_MessageHandler);
  progressThrottle.reset(totalPptFeatures, "Computing Feature Clustering");
  usize completedFeatures = 0;
  for(usize i = 1; i < totalFeatures; i++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    if(featurePhasesCache[i] == m_InputValues->phase_number)
    {
      x = centroidsCache[3 * i];
      y = centroidsCache[3 * i + 1];
      z = centroidsCache[3 * i + 2];

      for(usize j = i + 1; j < totalFeatures; j++)
      {
        if(featurePhasesCache[i] == featurePhasesCache[j])
        {
          xn = centroidsCache[3 * j];
          yn = centroidsCache[3 * j + 1];
          zn = centroidsCache[3 * j + 2];

          r = sqrtf((x - xn) * (x - xn) + (y - yn) * (y - yn) + (z - zn) * (z - zn));

          clusters[i].push_back(r);
          clusters[j].push_back(r);
        }
      }
      progressThrottle.updateCount(++completedFeatures);
    }
  }

  for(usize i = 1; i < totalFeatures; i++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    if(featurePhasesCache[i] == m_InputValues->phase_number)
    {
      for(auto value : clusters[i])
      {
        max = std::max(value, max);
        min = std::min(value, min);
      }
    }
  }

  // Each distance is binned by its offset from min in steps of (max - min) / number_of_bins. Without two distinct
  // pair distances that step is zero or does not exist, so the RDF of the phase is undefined and every bin is NaN.
  if(!(max > min))
  {
    constexpr float32 k_Undefined = std::numeric_limits<float32>::quiet_NaN();
    if(totalPptFeatures < 2)
    {
      // No feature pair means no distance, so the phase has no minimum or maximum distance either.
      min = k_Undefined;
      max = k_Undefined;
    }
    minMaxDistancesStore[static_cast<usize>(m_InputValues->phase_number) * 2] = max;
    minMaxDistancesStore[(static_cast<usize>(m_InputValues->phase_number) * 2) + 1] = min;

    const auto numberOfBins = static_cast<usize>(m_InputValues->number_of_bins);
    for(usize i = 0; i < numberOfBins; i++)
    {
      rdfCache[RdfCacheIndex(numberOfBins, static_cast<usize>(m_InputValues->phase_number), i)] = k_Undefined;
    }
    ioResult = rdfStore.copyFromBuffer(0, nonstd::span<const float32>(rdfCache.data(), rdfSize));
    if(ioResult.invalid())
    {
      return ioResult;
    }
    clusteringList.setLists(clusters);
    return {};
  }

  const float32 stepSize = (max - min) / static_cast<float32>(m_InputValues->number_of_bins);

  minMaxDistancesStore[(static_cast<usize>(m_InputValues->phase_number) * 2)] = max;
  minMaxDistancesStore[(m_InputValues->phase_number * 2) + 1] = min;

  if(m_InputValues->remove_biased_features && maskCompare != nullptr)
  {
    for(usize i = 1; i < totalFeatures; i++)
    {
      if(m_ShouldCancel)
      {
        return {};
      }
      if(featurePhasesCache[i] == m_InputValues->phase_number)
      {
        if(maskCompare->isTrue(i))
        {
          continue;
        }

        for(usize j = 0; j < clusters[i].size(); j++)
        {
          ensemble = featurePhasesCache[i];
          bin = static_cast<int32>((clusters[i][j] - min) / stepSize);
          if(bin >= m_InputValues->number_of_bins)
          {
            bin = m_InputValues->number_of_bins - 1;
          }
          rdfCache[RdfCacheIndex(static_cast<usize>(m_InputValues->number_of_bins), static_cast<usize>(ensemble), static_cast<usize>(bin))]++;
        }
      }
    }
  }
  else
  {
    for(usize i = 1; i < totalFeatures; i++)
    {
      if(m_ShouldCancel)
      {
        return {};
      }
      if(featurePhasesCache[i] == m_InputValues->phase_number)
      {
        for(usize j = 0; j < clusters[i].size(); j++)
        {
          ensemble = featurePhasesCache[i];
          bin = static_cast<int32>((clusters[i][j] - min) / stepSize);
          if(bin >= m_InputValues->number_of_bins)
          {
            bin = m_InputValues->number_of_bins - 1;
          }
          rdfCache[RdfCacheIndex(static_cast<usize>(m_InputValues->number_of_bins), static_cast<usize>(ensemble), static_cast<usize>(bin))]++;
        }
      }
    }
  }

  randomRDF = GenerateRandomDistribution(min, max, m_InputValues->number_of_bins, boxDims, boxRes, m_InputValues->seed_value);

  // Scale the random reference to the selected phase pair count.
  const float32 normFactor = static_cast<float32>(totalPptFeatures * (totalPptFeatures - 1));
  std::ranges::transform(randomRDF, randomRDF.begin(), [normFactor](float32 value) { return value * normFactor; });

  for(usize i = 0; i < m_InputValues->number_of_bins; i++)
  {
    const usize cacheIndex = RdfCacheIndex(static_cast<usize>(m_InputValues->number_of_bins), static_cast<usize>(m_InputValues->phase_number), i);
    oldCount[i] = rdfCache[cacheIndex];
    rdfCache[cacheIndex] = oldCount[i] / randomRDF[i + 1];
  }

  // Publish the RDF after all bins are normalized.
  ioResult = rdfStore.copyFromBuffer(0, nonstd::span<const float32>(rdfCache.data(), rdfSize));
  if(ioResult.invalid())
  {
    return ioResult;
  }

  clusteringList.setLists(clusters);

  // for(usize i = 1; i < totalFeatures; i++)
  //{
  //   // Set the vector for each list into the Clustering Object
  //   NeighborList<float32>::SharedVectorType sharedClusterLst(new std::vector<float32>);
  //   sharedClusterLst->assign(clusters[i].begin(), clusters[i].end());
  //   clusteringList.setList(static_cast<int>(i), sharedClusterLst);
  // }
  return {};
}
