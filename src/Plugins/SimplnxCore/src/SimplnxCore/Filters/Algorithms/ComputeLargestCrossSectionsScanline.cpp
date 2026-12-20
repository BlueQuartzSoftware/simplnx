#include "ComputeLargestCrossSectionsScanline.hpp"

#include "ComputeLargestCrossSections.hpp"

#include "simplnx/Common/Extent.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"

#include <algorithm>
#include <nonstd/span.hpp>

#include <memory>
#include <vector>

using namespace nx::core;

// -----------------------------------------------------------------------------
ComputeLargestCrossSectionsScanline::ComputeLargestCrossSectionsScanline(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                                         const ComputeLargestCrossSectionsInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
Result<> ComputeLargestCrossSectionsScanline::operator()()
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
  std::vector<float32> largestCrossSections(numFeatures, 0.0f);
  Result<> outputReadResult = largestCrossSectStore.copyIntoBuffer(0, nonstd::span<float32>(largestCrossSections.data(), numFeatures));
  if(outputReadResult.invalid())
  {
    return outputReadResult;
  }

  const usize xCells = imageGeom.getNumXCells();
  const usize yCells = imageGeom.getNumYCells();
  const usize zCells = imageGeom.getNumZCells();
  const FloatVec3Type spacing = imageGeom.getSpacing();

  usize numPlanes = 0;
  usize planeCellCount = 0;
  float32 areaScalar = 0.0f;

  if(m_InputValues->plane == 0)
  {
    numPlanes = zCells;
    planeCellCount = xCells * yCells;
    areaScalar = spacing[0] * spacing[1];
  }
  if(m_InputValues->plane == 1)
  {
    numPlanes = yCells;
    planeCellCount = xCells * zCells;
    areaScalar = spacing[0] * spacing[2];
  }
  if(m_InputValues->plane == 2)
  {
    numPlanes = xCells;
    planeCellCount = yCells * zCells;
    areaScalar = spacing[1] * spacing[2];
  }

  auto contiguousPlane = std::make_unique<int32[]>(m_InputValues->plane == 0 ? planeCellCount : 0);

  for(usize planeIndex = 0; planeIndex < numPlanes; planeIndex++)
  {
    if(m_ShouldCancel)
    {
      return largestCrossSectStore.copyFromBuffer(0, nonstd::span<const float32>(largestCrossSections.data(), numFeatures));
    }

    std::ranges::fill(featureCounts, 0.0f);

    nonstd::span<const int32> planeFeatureIds;
    std::vector<int32> stridedPlane;
    if(m_InputValues->plane == 0)
    {
      Result<> inputReadResult = featureIdsStore.copyIntoBuffer(planeIndex * planeCellCount, nonstd::span<int32>(contiguousPlane.get(), planeCellCount));
      if(inputReadResult.invalid())
      {
        return inputReadResult;
      }
      planeFeatureIds = nonstd::span<const int32>(contiguousPlane.get(), planeCellCount);
    }
    else
    {
      // Feature Id tuple axes are [Z, Y, X]. Extent reads collect one
      // noncontiguous cross-section without per-cell OOC access or rescanning.
      const Extent planeExtent = m_InputValues->plane == 1 ? Extent({0, planeIndex, 0}, {zCells - 1, planeIndex, xCells - 1}) : Extent({0, 0, planeIndex}, {zCells - 1, yCells - 1, planeIndex});
      Result<std::vector<int32>> readResult = featureIdsStore.readExtent(planeExtent);
      if(readResult.invalid())
      {
        return ConvertResult(std::move(readResult));
      }
      stridedPlane = std::move(readResult.value());
      planeFeatureIds = nonstd::span<const int32>(stridedPlane.data(), stridedPlane.size());
    }

    for(const int32 featureId : planeFeatureIds)
    {
      featureCounts[static_cast<usize>(featureId)]++;
    }

    for(usize featureId = 1; featureId < numFeatures; featureId++)
    {
      const float32 area = featureCounts[featureId] * areaScalar;
      largestCrossSections[featureId] = std::max(area, largestCrossSections[featureId]);
    }
  }
  return largestCrossSectStore.copyFromBuffer(0, nonstd::span<const float32>(largestCrossSections.data(), numFeatures));
}
