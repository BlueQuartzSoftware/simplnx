#include "ComputeLargestCrossSectionsDirect.hpp"

#include "ComputeLargestCrossSections.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"

#include <tbb/combinable.h>

#include <algorithm>
#include <array>
#include <vector>

using namespace nx::core;

namespace
{
/**
 * @brief Counts Feature Id values in one strided plane.
 * @tparam FeatureIdsT Specifies the indexed Feature Id store type.
 * @param featureCounts Receives counts for each Feature Id.
 * @param featureIds Provides the flat Feature Id values.
 * @param planeOffset Identifies the first value in the plane.
 * @param firstDimension Specifies the first plane dimension.
 * @param secondDimension Specifies the second plane dimension.
 * @param firstStride Specifies the flat step along the first dimension.
 * @param secondStride Specifies the flat step along the second dimension.
 *
 * The caller selects strides for the requested image plane. Feature 0 is
 * counted here and excluded when maximum areas are updated.
 */
template <class FeatureIdsT>
void CountPlane(std::vector<float32>& featureCounts, const FeatureIdsT& featureIds, usize planeOffset, usize firstDimension, usize secondDimension, usize firstStride, usize secondStride)
{
  for(usize firstIndex = 0; firstIndex < firstDimension; firstIndex++)
  {
    const usize firstOffset = firstIndex * firstStride;
    for(usize secondIndex = 0; secondIndex < secondDimension; secondIndex++)
    {
      const usize point = planeOffset + firstOffset + (secondIndex * secondStride);
      featureCounts[static_cast<usize>(featureIds[point])]++;
    }
  }
}

/**
 * @brief Updates maximum feature areas from one plane.
 * @param featureCounts Provides counts for each Feature Id.
 * @param numFeatures Specifies the number of feature tuples.
 * @param areaScalar Converts a cell count to physical area.
 * @param largestCrossSections Receives maximum areas.
 *
 * Feature 0 is the background tuple and remains unchanged.
 */
void UpdateLargestCrossSections(const float32* featureCounts, usize numFeatures, float32 areaScalar, float32* largestCrossSections)
{
  for(usize featureId = 1; featureId < numFeatures; featureId++)
  {
    const float32 area = featureCounts[featureId] * areaScalar;
    largestCrossSections[featureId] = std::max(area, largestCrossSections[featureId]);
  }
}

/**
 * @struct XzCrossSectionScratch
 * @brief Holds one XZ worker's counts and local maxima.
 *
 * Each worker owns one instance. The serial reduction combines maxima after
 * parallel reads finish.
 */
struct XzCrossSectionScratch
{
  /**
   * @brief Creates zeroed counts and copies the starting maxima.
   * @param numFeatures Specifies the number of feature tuples.
   * @param initialLargestCrossSections Provides the output values before work.
   */
  XzCrossSectionScratch(usize numFeatures, const std::vector<float32>& initialLargestCrossSections)
  : feature_counts(numFeatures, 0.0f)
  , largest_cross_sections(initialLargestCrossSections)
  {
  }

  std::vector<float32> feature_counts;
  std::vector<float32> largest_cross_sections;
};

using XzCrossSectionThreadScratchType = tbb::combinable<XzCrossSectionScratch>;

/**
 * @class ComputeXzCrossSectionsImpl
 * @brief Counts independent XZ planes with worker-local scratch.
 *
 * Workers read an immutable raw pointer. The serial reduction updates shared
 * maxima after workers finish and prevents concurrent write races.
 */
class ComputeXzCrossSectionsImpl
{
public:
  /**
   * @brief Creates an XZ-plane worker.
   * @param featureIds Points to the contiguous Feature Id values.
   * @param xCells Specifies the X dimension.
   * @param zCells Specifies the Z dimension.
   * @param sliceSize Specifies the number of cells in one XY slice.
   * @param numFeatures Specifies the number of feature tuples.
   * @param areaScalar Converts a cell count to physical area.
   * @param threadScratch Provides one scratch instance per worker.
   * @param shouldCancel Stops later rows when true.
   */
  ComputeXzCrossSectionsImpl(const int32* featureIds, usize xCells, usize zCells, usize sliceSize, usize numFeatures, float32 areaScalar, XzCrossSectionThreadScratchType& threadScratch,
                             const std::atomic_bool& shouldCancel)
  : m_FeatureIds(featureIds)
  , m_XCells(xCells)
  , m_ZCells(zCells)
  , m_SliceSize(sliceSize)
  , m_NumFeatures(numFeatures)
  , m_AreaScalar(areaScalar)
  , m_ThreadScratch(threadScratch)
  , m_ShouldCancel(shouldCancel)
  {
  }

  /**
   * @brief Counts XZ planes for a range of Y indexes.
   * @param range Specifies the half-open Y-index range.
   *
   * The worker checks cancellation before each Y plane.
   */
  void operator()(const Range& range) const
  {
    XzCrossSectionScratch& scratch = m_ThreadScratch.local();
    for(usize yIndex = range.min(); yIndex < range.max(); yIndex++)
    {
      if(m_ShouldCancel)
      {
        return;
      }
      std::ranges::fill(scratch.feature_counts, 0.0f);

      for(usize zIndex = 0; zIndex < m_ZCells; zIndex++)
      {
        const int32* rowFeatureIdsPtr = m_FeatureIds + (zIndex * m_SliceSize) + (yIndex * m_XCells);
        for(usize xIndex = 0; xIndex < m_XCells; xIndex++)
        {
          scratch.feature_counts[static_cast<usize>(rowFeatureIdsPtr[xIndex])]++;
        }
      }
      UpdateLargestCrossSections(scratch.feature_counts.data(), m_NumFeatures, m_AreaScalar, scratch.largest_cross_sections.data());
    }
  }

private:
  const int32* m_FeatureIds = nullptr;
  usize m_XCells = 0;
  usize m_ZCells = 0;
  usize m_SliceSize = 0;
  usize m_NumFeatures = 0;
  float32 m_AreaScalar = 0.0f;
  XzCrossSectionThreadScratchType& m_ThreadScratch;
  const std::atomic_bool& m_ShouldCancel;
};
} // namespace

// -----------------------------------------------------------------------------
ComputeLargestCrossSectionsDirect::ComputeLargestCrossSectionsDirect(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                                     const ComputeLargestCrossSectionsInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
Result<> ComputeLargestCrossSectionsDirect::operator()()
{
  const auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->image_geometry_path);
  const auto& featureIds = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_ids_array_path);
  const auto& featureIdsStore = featureIds.getDataStoreRef();
  auto& largestCrossSectStore = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->largest_cross_sections_array_path).getDataStoreRef();
  auto numFeaturesResult = ResolveTupleCount(largestCrossSectStore.getNumberOfTuples(), "largest cross section");
  if(numFeaturesResult.invalid())
  {
    return ConvertResult(std::move(numFeaturesResult));
  }
  const usize numFeatures = numFeaturesResult.value();

  auto validateNumFeatResult = ValidateFeatureIdsToFeatureAttributeMatrixIndexing(m_DataStructure, m_InputValues->largest_cross_sections_array_path, featureIds, false, m_MessageHandler);
  if(validateNumFeatResult.invalid())
  {
    return validateNumFeatResult;
  }

  std::vector<float32> featureCounts(numFeatures, 0.0f);

  usize numPlanes = 0;
  usize firstDimension = 0;
  usize secondDimension = 0;
  usize planeStride = 0;
  usize firstStride = 0;
  usize secondStride = 0;
  float32 areaScalar = 0.0f;
  const usize xCells = imageGeom.getNumXCells();
  const usize yCells = imageGeom.getNumYCells();
  const usize zCells = imageGeom.getNumZCells();
  const FloatVec3Type spacing = imageGeom.getSpacing();

  if(m_InputValues->plane == 0)
  {
    numPlanes = zCells;
    firstDimension = xCells;
    secondDimension = yCells;
    planeStride = firstDimension * secondDimension;
    firstStride = 1;
    secondStride = xCells;
    areaScalar = spacing[0] * spacing[1];
  }
  if(m_InputValues->plane == 1)
  {
    numPlanes = yCells;
    firstDimension = xCells;
    secondDimension = zCells;
    planeStride = xCells;
    firstStride = 1;
    secondStride = xCells * yCells;
    areaScalar = spacing[0] * spacing[2];
  }
  if(m_InputValues->plane == 2)
  {
    numPlanes = xCells;
    firstDimension = yCells;
    secondDimension = zCells;
    planeStride = 1;
    firstStride = xCells;
    secondStride = xCells * yCells;
    areaScalar = spacing[1] * spacing[2];
  }

  m_MessageHandler.sendMessage(IFilter::Message::Type::Info, fmt::format("Computing Cross Section for {} planes", numPlanes));

  const auto* inMemoryFeatureIdsPtr = dynamic_cast<const Int32DataStoreType*>(&featureIdsStore);
  auto* inMemoryLargestCrossSectionsPtr = dynamic_cast<Float32DataStoreType*>(&largestCrossSectStore);
  if(inMemoryFeatureIdsPtr != nullptr && inMemoryLargestCrossSectionsPtr != nullptr)
  {
    const int32* featureIdsDataPtr = inMemoryFeatureIdsPtr->data();
    float32* largestCrossSectionsDataPtr = inMemoryLargestCrossSectionsPtr->data();
    const usize sliceSize = xCells * yCells;

    if(m_InputValues->plane == 0)
    {
      for(usize zIndex = 0; zIndex < zCells; zIndex++)
      {
        if(m_ShouldCancel)
        {
          return {};
        }
        std::ranges::fill(featureCounts, 0.0f);

        const int32* planeFeatureIdsPtr = featureIdsDataPtr + (zIndex * sliceSize);
        for(usize planeIndex = 0; planeIndex < sliceSize; planeIndex++)
        {
          featureCounts[static_cast<usize>(planeFeatureIdsPtr[planeIndex])]++;
        }
        UpdateLargestCrossSections(featureCounts.data(), numFeatures, areaScalar, largestCrossSectionsDataPtr);
      }
      return {};
    }

    if(m_InputValues->plane == 1)
    {
      // Workers use only the stable in-memory backing pointer and thread-local
      // feature vectors; output remains untouched until the serial reduction.
      const std::vector<float32> initialLargestCrossSections(largestCrossSectionsDataPtr, largestCrossSectionsDataPtr + numFeatures);
      XzCrossSectionThreadScratchType threadScratch([numFeatures, &initialLargestCrossSections] { return XzCrossSectionScratch(numFeatures, initialLargestCrossSections); });
      ParallelDataAlgorithm parallelAlgorithm;
      parallelAlgorithm.setRange(0, yCells);
      parallelAlgorithm.execute(ComputeXzCrossSectionsImpl(featureIdsDataPtr, xCells, zCells, sliceSize, numFeatures, areaScalar, threadScratch, m_ShouldCancel));
      if(m_ShouldCancel)
      {
        return {};
      }
      threadScratch.combine_each([&](const XzCrossSectionScratch& scratch) {
        for(usize featureId = 1; featureId < numFeatures; featureId++)
        {
          largestCrossSectionsDataPtr[featureId] = std::max(scratch.largest_cross_sections[featureId], largestCrossSectionsDataPtr[featureId]);
        }
      });
      return {};
    }

    if(m_InputValues->plane == 2)
    {
      // Limit per-block counts to keep YZ scratch bounded for many features.
      constexpr usize k_MaxXPlaneBlockSize = 16;
      constexpr usize k_TargetFeatureCountEntries = 65536;
      const usize xPlaneBlockSize = std::min({xCells, k_MaxXPlaneBlockSize, std::max<usize>(1, k_TargetFeatureCountEntries / std::max<usize>(1, numFeatures))});
      featureCounts.resize(xPlaneBlockSize * numFeatures);

      for(usize xBlockStart = 0; xBlockStart < xCells; xBlockStart += xPlaneBlockSize)
      {
        if(m_ShouldCancel)
        {
          return {};
        }
        const usize activeXPlanes = std::min(xPlaneBlockSize, xCells - xBlockStart);
        std::fill_n(featureCounts.begin(), activeXPlanes * numFeatures, 0.0f);
        std::array<float32*, k_MaxXPlaneBlockSize> planeFeatureCounts = {};
        for(usize localX = 0; localX < activeXPlanes; localX++)
        {
          planeFeatureCounts[localX] = featureCounts.data() + (localX * numFeatures);
        }

        for(usize zIndex = 0; zIndex < zCells; zIndex++)
        {
          const int32* rowFeatureIdsPtr = featureIdsDataPtr + (zIndex * sliceSize) + xBlockStart;
          for(usize yIndex = 0; yIndex < yCells; yIndex++)
          {
            for(usize localX = 0; localX < activeXPlanes; localX++)
            {
              planeFeatureCounts[localX][static_cast<usize>(rowFeatureIdsPtr[localX])]++;
            }
            rowFeatureIdsPtr += xCells;
          }
        }

        for(usize localX = 0; localX < activeXPlanes; localX++)
        {
          UpdateLargestCrossSections(featureCounts.data() + (localX * numFeatures), numFeatures, areaScalar, largestCrossSectionsDataPtr);
        }
      }
      return {};
    }
  }

  for(usize planeIndex = 0; planeIndex < numPlanes; planeIndex++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    std::ranges::fill(featureCounts, 0.0f);

    const usize planeOffset = planeIndex * planeStride;
    CountPlane(featureCounts, featureIdsStore, planeOffset, firstDimension, secondDimension, firstStride, secondStride);

    for(usize featureId = 1; featureId < numFeatures; featureId++)
    {
      const float32 area = featureCounts[featureId] * areaScalar;
      if(area > largestCrossSectStore[featureId])
      {
        largestCrossSectStore[featureId] = area;
      }
    }
  }
  return {};
}
