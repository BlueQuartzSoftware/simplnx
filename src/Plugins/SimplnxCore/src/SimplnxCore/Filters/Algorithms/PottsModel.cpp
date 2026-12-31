#include "PottsModel.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Utilities/DataGroupUtilities.hpp"
#include "simplnx/Utilities/MaskCompareUtilities.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <random>
#include <vector>

using namespace nx::core;

namespace
{
constexpr float64 k_BoltzmannConstant = 1.38064852e-23;
constexpr int32 k_NoEligibleCellsError = -72005;

using NeighborhoodType = std::vector<std::array<int8, 3>>;

/**
 * @class SpinLattice
 * @brief Manages neighborhood queries and spin-flip acceptance for one Potts-model lattice.
 */
class SpinLattice
{
public:
  /**
   * @brief Constructs a spin lattice that shares the execution random generator.
   * @param imageGeometry Image geometry that defines the lattice dimensions.
   * @param temperature Simulation temperature in kelvin.
   * @param periodicBoundaries Whether each boundary wraps to its opposite boundary.
   * @param featureIds Spin values that the lattice modifies in place.
   * @param mask Optional mask that restricts valid neighbors.
   * @param generator Random generator shared with site selection.
   */
  SpinLattice(const ImageGeom& imageGeometry, float64 temperature, bool periodicBoundaries, DataArray<int32>& featureIds, const mask_compare_utilities::MaskCompare* mask, std::mt19937_64& generator)
  : m_KT(k_BoltzmannConstant * temperature)
  , m_PeriodicBoundaries(periodicBoundaries)
  , m_FeatureIds(featureIds)
  , m_Mask(mask)
  , m_Generator(generator)
  {
    determineDimensionality(imageGeometry);
    generateNeighborhood();
    m_Neighbors.reserve(m_Neighborhood.size());
  }

  /**
   * @brief Attempts one spin flip at the specified cell.
   * @param index Flat cell index.
   * @return The donor cell index when the flip is accepted.
   */
  std::optional<usize> attemptFlip(usize index)
  {
    const int32 spin = m_FeatureIds[index];
    queryValidNeighbors(index);

    const auto sameSpinCount = std::count_if(m_Neighbors.cbegin(), m_Neighbors.cend(), [this, spin](usize neighborIndex) { return spin == m_FeatureIds[neighborIndex]; });
    if(sameSpinCount == m_Neighbors.size())
    {
      return std::nullopt;
    }

    std::uniform_int_distribution<usize> neighborDistribution(0, m_Neighbors.size() - 1);
    const usize randomNeighbor = m_Neighbors[neighborDistribution(m_Generator)];
    const int32 candidate = m_FeatureIds[randomNeighbor];
    if(candidate == 0 || spin == candidate)
    {
      return std::nullopt;
    }

    float64 deltaEnergy = 0.0;
    for(const usize neighborIndex : m_Neighbors)
    {
      const int32 neighborSpin = m_FeatureIds[neighborIndex];
      const float64 candidateMismatch = neighborSpin != candidate ? 1.0 : 0.0;
      const float64 currentMismatch = neighborSpin != spin ? 1.0 : 0.0;
      deltaEnergy += candidateMismatch - currentMismatch;
    }
    deltaEnergy *= 0.5;

    if(deltaEnergy <= 0.0 || m_AcceptanceDistribution(m_Generator) < std::exp(-deltaEnergy / m_KT))
    {
      m_FeatureIds[index] = candidate;
      m_TotalFlips++;
      return randomNeighbor;
    }
    return std::nullopt;
  }

  usize totalFlips() const
  {
    return m_TotalFlips;
  }

private:
  void determineDimensionality(const ImageGeom& imageGeometry)
  {
    m_Dimensions = imageGeometry.getDimensions().toArray();
    // The remap preserves the flattened index and places the singleton axis last.
    if(m_Dimensions[0] == 1)
    {
      m_Dimensions[0] = m_Dimensions[1];
      m_Dimensions[1] = m_Dimensions[2];
      m_Dimensions[2] = 1;
    }
    else if(m_Dimensions[1] == 1)
    {
      m_Dimensions[1] = m_Dimensions[2];
      m_Dimensions[2] = 1;
    }
  }

  void generateNeighborhood()
  {
    if(m_Dimensions[2] == 1)
    {
      m_Neighborhood = {{{1, 0, 0}}, {{-1, 0, 0}}, {{0, 1, 0}}, {{0, -1, 0}}, {{1, 1, 0}}, {{-1, 1, 0}}, {{1, -1, 0}}, {{-1, -1, 0}}};
      return;
    }

    m_Neighborhood = {{{1, 0, 0}},   {{-1, 0, 0}}, {{0, 1, 0}},  {{0, -1, 0}},  {{0, 0, 1}},   {{0, 0, -1}},  {{1, 1, 0}},   {{-1, 1, 0}},  {{1, -1, 0}},
                      {{-1, -1, 0}}, {{1, 0, 1}},  {{1, 0, -1}}, {{-1, 0, 1}},  {{-1, 0, -1}}, {{0, 1, 1}},   {{0, 1, -1}},  {{0, -1, 1}},  {{0, -1, -1}},
                      {{1, 1, 1}},   {{1, 1, -1}}, {{1, -1, 1}}, {{1, -1, -1}}, {{-1, 1, 1}},  {{-1, 1, -1}}, {{-1, -1, 1}}, {{-1, -1, -1}}};
  }

  void queryValidNeighbors(usize index)
  {
    m_Neighbors.clear();

    const usize x = index % m_Dimensions[0];
    const usize y = (index / m_Dimensions[0]) % m_Dimensions[1];
    const usize z = index / (m_Dimensions[0] * m_Dimensions[1]);

    for(const auto& neighbor : m_Neighborhood)
    {
      if(m_PeriodicBoundaries)
      {
        const usize modifiedX = (x + m_Dimensions[0] + neighbor[0]) % m_Dimensions[0];
        const usize modifiedY = (y + m_Dimensions[1] + neighbor[1]) % m_Dimensions[1];
        const usize modifiedZ = (z + m_Dimensions[2] + neighbor[2]) % m_Dimensions[2];
        appendNeighborIfSelected(neighborIndex(modifiedX, modifiedY, modifiedZ));
        continue;
      }

      const int64 modifiedX = static_cast<int64>(x) + neighbor[0];
      const int64 modifiedY = static_cast<int64>(y) + neighbor[1];
      const int64 modifiedZ = static_cast<int64>(z) + neighbor[2];
      if(modifiedX >= 0 && modifiedX < static_cast<int64>(m_Dimensions[0]) && modifiedY >= 0 && modifiedY < static_cast<int64>(m_Dimensions[1]) && modifiedZ >= 0 &&
         modifiedZ < static_cast<int64>(m_Dimensions[2]))
      {
        appendNeighborIfSelected(neighborIndex(static_cast<usize>(modifiedX), static_cast<usize>(modifiedY), static_cast<usize>(modifiedZ)));
      }
    }
  }

  void appendNeighborIfSelected(usize neighborIndex)
  {
    if(m_Mask == nullptr || m_Mask->isTrue(neighborIndex))
    {
      m_Neighbors.push_back(neighborIndex);
    }
  }

  usize neighborIndex(usize x, usize y, usize z) const
  {
    return z * m_Dimensions[1] * m_Dimensions[0] + y * m_Dimensions[0] + x;
  }

  float64 m_KT = 0.0;
  bool m_PeriodicBoundaries = false;
  DataArray<int32>& m_FeatureIds;
  const mask_compare_utilities::MaskCompare* m_Mask = nullptr;
  std::mt19937_64& m_Generator;
  std::uniform_real_distribution<float64> m_AcceptanceDistribution{0.0, 1.0};
  NeighborhoodType m_Neighborhood;
  std::vector<usize> m_Neighbors;
  std::array<usize, 3> m_Dimensions = {};
  usize m_TotalFlips = 0;
};
} // namespace

//------------------------------------------------------------------------------
PottsModel::PottsModel(DataStructure& dataStructure, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel, const PottsModelInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(messageHandler)
{
}

//------------------------------------------------------------------------------
Result<> PottsModel::operator()()
{
  auto& featureIds = m_DataStructure.getDataRefAs<DataArray<int32>>(m_InputValues->feature_ids_array_path);
  const usize totalCells = featureIds.getNumberOfTuples();

  std::unique_ptr<mask_compare_utilities::MaskCompare> mask;
  if(m_InputValues->use_mask)
  {
    mask = mask_compare_utilities::InstantiateMaskCompare(m_DataStructure, m_InputValues->mask_array_path);
  }

  auto excludedArrayPaths = m_InputValues->ignored_data_array_paths;
  excludedArrayPaths.push_back(m_InputValues->feature_ids_array_path);
  if(m_InputValues->use_mask)
  {
    excludedArrayPaths.push_back(m_InputValues->mask_array_path);
  }

  std::vector<IDataArray*> propagatedArrays;
  const auto cellArrayPaths = GetAllChildDataPaths(m_DataStructure, m_InputValues->feature_ids_array_path.getParent(), DataObject::Type::DataArray, excludedArrayPaths);
  if(cellArrayPaths.has_value())
  {
    propagatedArrays.reserve(cellArrayPaths->size());
    for(const DataPath& cellArrayPath : *cellArrayPaths)
    {
      propagatedArrays.push_back(m_DataStructure.getDataAs<IDataArray>(cellArrayPath));
    }
  }

  const usize attemptsPerIteration = mask == nullptr ? totalCells : mask->countTrueValues();
  usize eligibleCellCount = 0;
  for(usize cellIndex = 0; cellIndex < totalCells; cellIndex++)
  {
    if(featureIds[cellIndex] != 0 && (mask == nullptr || mask->isTrue(cellIndex)))
    {
      eligibleCellCount++;
    }
  }

  if(eligibleCellCount == 0)
  {
    const std::string maskDescription = mask == nullptr ? "without a mask" : fmt::format("with the mask at path '{}'", m_InputValues->mask_array_path.toString());
    return MakeErrorResult(k_NoEligibleCellsError, fmt::format("The 'Feature IDs' array at path '{}' has no nonzero cells that are eligible for selection {}.",
                                                               m_InputValues->feature_ids_array_path.toString(), maskDescription));
  }

  const DataPath imageGeometryPath = m_InputValues->feature_ids_array_path.getParent().getParent();
  const auto& imageGeometry = m_DataStructure.getDataRefAs<ImageGeom>(imageGeometryPath);
  std::mt19937_64 generator(m_InputValues->seed_value);
  std::uniform_int_distribution<usize> siteDistribution(0, totalCells - 1);
  SpinLattice lattice(imageGeometry, m_InputValues->temperature, m_InputValues->periodic_boundaries, featureIds, mask.get(), generator);

  const usize iterationCount = static_cast<usize>(m_InputValues->iterations);
  const usize maxTotalProgress = attemptsPerIteration > std::numeric_limits<usize>::max() / iterationCount ? std::numeric_limits<usize>::max() : iterationCount * attemptsPerIteration;
  ThrottledMessageHandler progressThrottle(m_MessageHandler);
  progressThrottle.reset(maxTotalProgress, "Coarsening");
  // The minimum batch reduces progress-reporting overhead on typical volumes. The percentage term keeps one-percent granularity on large volumes.
  const usize progressBatchSize = std::max<usize>(1024, attemptsPerIteration / 100);

  for(int32 iteration = 0; iteration < m_InputValues->iterations; iteration++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }

    progressThrottle.trySendMessage(fmt::format("Iteration {} of {}, {} total flips so far", iteration + 1, m_InputValues->iterations, lattice.totalFlips()));
    usize pendingProgress = 0;

    for(usize attemptIndex = 0; attemptIndex < attemptsPerIteration; attemptIndex++)
    {
      usize currentCell = 0;
      do
      {
        currentCell = siteDistribution(generator);
      } while(featureIds[currentCell] == 0 || (mask != nullptr && !mask->isTrue(currentCell)));

      const std::optional<usize> donorCell = lattice.attemptFlip(currentCell);
      if(donorCell.has_value())
      {
        for(IDataArray* propagatedArrayPtr : propagatedArrays)
        {
          propagatedArrayPtr->copyTuple(*donorCell, currentCell);
        }
      }

      pendingProgress++;
      if(pendingProgress == progressBatchSize)
      {
        progressThrottle.incrementPercent(pendingProgress);
        pendingProgress = 0;
        if(m_ShouldCancel)
        {
          return {};
        }
      }
    }

    if(pendingProgress != 0)
    {
      progressThrottle.incrementPercent(pendingProgress);
    }
  }

  return {};
}
