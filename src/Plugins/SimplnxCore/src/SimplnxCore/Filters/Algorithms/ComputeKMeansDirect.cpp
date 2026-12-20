#include "ComputeKMeansDirect.hpp"

#include "ComputeKMeans.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Utilities/ClusteringUtilities.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/MaskCompareUtilities.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <random>

using namespace nx::core;

namespace
{
/**
 * @class AllTrueMaskCompare
 * @brief Represents an all-selected mask without a synthetic array.
 *
 * The adapter reports the real tuple count. setValue() discards writes because
 * K-Means uses the mask only for selection.
 */
class AllTrueMaskCompare final : public mask_compare_utilities::MaskCompare
{
public:
  explicit AllTrueMaskCompare(usize tupleCount)
  : m_TupleCount(tupleCount)
  {
  }

  bool bothTrue(usize /*indexA*/, usize /*indexB*/) const override
  {
    return true;
  }
  bool bothFalse(usize /*indexA*/, usize /*indexB*/) const override
  {
    return false;
  }
  bool isTrue(usize /*index*/) const override
  {
    return true;
  }
  void setValue(usize /*index*/, bool /*val*/) override
  {
  }
  usize getNumberOfTuples() const override
  {
    return m_TupleCount;
  }
  usize getNumberOfComponents() const override
  {
    return 1;
  }
  usize countTrueValues() const override
  {
    return m_TupleCount;
  }

private:
  usize m_TupleCount = 0;
};

/**
 * @class ComputeKMeansTemplate
 * @brief Performs typed Lloyd iterations with direct element access.
 * @tparam T Input value type.
 */
template <typename T>
class ComputeKMeansTemplate
{
public:
  ComputeKMeansTemplate(ComputeKMeansDirect* filter, const IDataArray* inputIDataArray, IDataArray* meansIDataArray, const std::unique_ptr<mask_compare_utilities::MaskCompare>& maskDataArray,
                        usize numClusters, Int32AbstractDataStoreType& fIds, cluster_utilities::DistanceMetric distMetric, std::mt19937_64::result_type seed)
  : m_Filter(filter)
  , m_InputArray(inputIDataArray->template getIDataStoreRefAs<AbstractDataStoreTType>())
  , m_Means(meansIDataArray->template getIDataStoreRefAs<AbstractDataStore<float64>>())
  , m_Mask(maskDataArray)
  , m_NumClusters(numClusters)
  , m_FeatureIds(fIds)
  , m_DistMetric(distMetric)
  , m_Seed(seed)
  {
  }
  ~ComputeKMeansTemplate() = default;

  ComputeKMeansTemplate(const ComputeKMeansTemplate&) = delete;
  ComputeKMeansTemplate(ComputeKMeansTemplate&&) noexcept = delete;
  ComputeKMeansTemplate& operator=(const ComputeKMeansTemplate&) = delete;
  ComputeKMeansTemplate& operator=(ComputeKMeansTemplate&&) noexcept = delete;

  // -----------------------------------------------------------------------------
  /**
   * @brief Initializes centroids and runs assignment and mean phases.
   *
   * Initial centroids are sampled uniformly with replacement from selected tuples.
   * Convergence checks every component of each centroid.
   *
   * Cancellation can stop an inner phase after it changes part of an output.
   */
  void operator()()
  {
    usize numTuples = RequireTupleCount(m_InputArray.getNumberOfTuples());
    int32 numCompDims = m_InputArray.getNumberOfComponents();

    std::mt19937_64 gen(m_Seed);
    std::uniform_int_distribution<usize> dist(0, numTuples - 1);

    std::vector<usize> clusterIdxs(m_NumClusters);

    usize clusterChoices = 0;
    while(clusterChoices < m_NumClusters)
    {
      if(m_Filter->getCancel())
      {
        return;
      }
      const usize index = dist(gen);
      if(m_Mask->isTrue(index))
      {
        clusterIdxs[clusterChoices] = index;
        clusterChoices++;
      }
    }

    for(usize i = 0; i < m_NumClusters; i++)
    {
      for(int32 j = 0; j < numCompDims; j++)
      {
        m_Means[numCompDims * (i + 1) + j] = m_InputArray[numCompDims * clusterIdxs[i] + j];
      }
    }

    const usize meansSize = (m_NumClusters + 1) * numCompDims;
    std::vector<float64> oldMeans(meansSize);
    std::vector<float64> differences(m_NumClusters);
    usize iteration = 1;
    usize updateCheck = 0;
    while(updateCheck != m_NumClusters)
    {
      if(m_Filter->getCancel())
      {
        return;
      }
      findClusters(numTuples, numCompDims);

      for(usize i = numCompDims; i < meansSize; i++)
      {
        oldMeans[i] = m_Means[i];
      }

      findMeans(numTuples, numCompDims);

      updateCheck = 0;
      for(usize i = 0; i < m_NumClusters; i++)
      {
        bool same = true;
        float64 shift = 0.0;
        for(int32 k = 0; k < numCompDims; k++)
        {
          const usize v = numCompDims * (i + 1) + k;
          const float64 difference = oldMeans[v] - m_Means[v];
          shift += difference;
          same = same && closeEnough<float64>(difference, 0.0);
        }
        differences[i] = shift;
        updateCheck += same ? 1 : 0;
      }

      float64 sum = std::accumulate(std::begin(differences), std::end(differences), 0.0);
      m_Filter->updateProgress(fmt::format("Clustering Data || Iteration {} || Total Mean Shift: {}", iteration, sum));
      iteration++;
    }
  }

private:
  using AbstractDataStoreTType = AbstractDataStore<T>;
  ComputeKMeansDirect* m_Filter;
  const AbstractDataStoreTType& m_InputArray;
  AbstractDataStore<float64>& m_Means;
  const std::unique_ptr<mask_compare_utilities::MaskCompare>& m_Mask;
  usize m_NumClusters;
  Int32AbstractDataStoreType& m_FeatureIds;
  cluster_utilities::DistanceMetric m_DistMetric;
  std::mt19937_64::result_type m_Seed;

  // -----------------------------------------------------------------------------
  /**
   * @brief Tests whether two values differ by less than epsilon.
   * @tparam K Compared value type.
   * @param a First value.
   * @param b Second value.
   * @param epsilon Exclusive difference limit.
   * @return True when the absolute difference is less than epsilon.
   */
  template <typename K>
  bool closeEnough(const K& a, const K& b, const K& epsilon = std::numeric_limits<K>::epsilon())
  {
    return (epsilon > fabs(a - b));
  }

  // -----------------------------------------------------------------------------
  /**
   * @brief Assigns each selected tuple to its nearest centroid.
   * @param tuples Number of input tuples.
   * @param dims Number of components in each tuple.
   *
   * Direct element access is efficient for resident data. Cancellation leaves
   * earlier assignments in FeatureIds.
   */
  void findClusters(usize tuples, int32 dims)
  {
    for(usize i = 0; i < tuples; i++)
    {
      if(m_Filter->getCancel())
      {
        return;
      }
      if(m_Mask->isTrue(i))
      {
        float64 minDist = std::numeric_limits<float64>::max();
        for(int32 j = 0; j < m_NumClusters; j++)
        {
          float64 dist = cluster_utilities::GetDistance(m_InputArray, (dims * i), m_Means, (dims * (j + 1)), dims, m_DistMetric);
          if(dist < minDist)
          {
            minDist = dist;
            m_FeatureIds[i] = j + 1;
          }
        }
      }
    }
  }

  // -----------------------------------------------------------------------------
  /**
   * @brief Recomputes arithmetic means with direct element access.
   * @param tuples Number of input tuples.
   * @param dims Number of components in each tuple.
   *
   * All tuples contribute to their current assignment. Masked tuples normally
   * remain in reserved bucket zero. The function rescans input once for each
   * component to preserve the original direct DataStore accumulation path.
   * Cancellation can leave a partially recomputed means array.
   */
  void findMeans(usize tuples, int32 dims)
  {
    std::vector<usize> counts(m_NumClusters + 1, 0);

    for(usize i = 0; i <= m_NumClusters; i++)
    {
      for(usize j = 0; j < dims; j++)
      {
        m_Means[dims * i + j] = 0.0;
      }
    }

    for(usize i = 0; i < dims; i++)
    {
      for(usize j = 0; j < tuples; j++)
      {
        int32 feature = m_FeatureIds[j];
        m_Means[static_cast<usize>(dims) * feature + i] += static_cast<float64>(m_InputArray[dims * j + i]);
        counts[feature] += 1;
      }
      for(usize j = 0; j <= m_NumClusters; j++)
      {
        if(counts[j] == 0)
        {
          m_Means[dims * j + i] = 0.0;
        }
        else
        {
          m_Means[dims * j + i] /= static_cast<float64>(counts[j]);
        }
      }
      std::ranges::fill(counts, 0);
    }
  }
};
} // namespace

// -----------------------------------------------------------------------------
ComputeKMeansDirect::ComputeKMeansDirect(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, const ComputeKMeansInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
void ComputeKMeansDirect::updateProgress(const std::string& message)
{
  m_MessageHandler.sendMessage(IFilter::Message::Type::Info, message);
}

// -----------------------------------------------------------------------------
const std::atomic_bool& ComputeKMeansDirect::getCancel()
{
  return m_ShouldCancel;
}

// -----------------------------------------------------------------------------
Result<> ComputeKMeansDirect::operator()()
{
  if(m_InputValues->init_clusters == 0)
  {
    return MakeErrorResult(-54061, fmt::format("Number of Clusters ({}) for array '{}' must be greater than zero.", m_InputValues->init_clusters, m_InputValues->clustering_array_path.toString()));
  }

  auto* clusteringArrayPtr = m_DataStructure.getDataAs<IDataArray>(m_InputValues->clustering_array_path);

  auto clusteringCount = ResolveTupleCount(clusteringArrayPtr->getNumberOfTuples(), clusteringArrayPtr->getName());
  if(clusteringCount.invalid())
  {
    return ConvertResult(std::move(clusteringCount));
  }
  std::unique_ptr<mask_compare_utilities::MaskCompare> maskCompare;
  if(m_InputValues->use_mask)
  {
    try
    {
      maskCompare = mask_compare_utilities::InstantiateMaskCompare(m_DataStructure, m_InputValues->mask_array_path);
    } catch(const std::exception&)
    {
      return MakeErrorResult(-54060, fmt::format("Mask Array DataPath does not exist or is not of the correct type (Bool | UInt8) {}", m_InputValues->mask_array_path.toString()));
    }
  }
  else
  {
    maskCompare = std::make_unique<AllTrueMaskCompare>(clusteringCount.value());
  }

  if(maskCompare->countTrueValues() == 0)
  {
    return MakeErrorResult(-54063, "Compute K Means cannot initialize clusters because the mask contains no selected tuples.");
  }

  RunTemplateClass<ComputeKMeansTemplate, types::NoBooleanType>(
      clusteringArrayPtr->getDataType(), this, clusteringArrayPtr, m_DataStructure.getDataAs<IDataArray>(m_InputValues->means_array_path), maskCompare, m_InputValues->init_clusters,
      m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->feature_ids_array_path)->getDataStoreRef(), m_InputValues->distance_metric, m_InputValues->seed);

  return {};
}
