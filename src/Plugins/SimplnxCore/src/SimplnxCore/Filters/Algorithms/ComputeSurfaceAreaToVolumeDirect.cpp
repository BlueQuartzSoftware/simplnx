#include "ComputeSurfaceAreaToVolumeDirect.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "ComputeSurfaceAreaToVolume.hpp"

#include "simplnx/Common/Constants.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/NeighborUtilities.hpp"

#include <fmt/format.h>

using namespace nx::core;

ComputeSurfaceAreaToVolumeDirect::ComputeSurfaceAreaToVolumeDirect(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                                   const ComputeSurfaceAreaToVolumeInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

Result<> ComputeSurfaceAreaToVolumeDirect::operator()()
{
  auto* featureIdsArrayPtr = m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->feature_ids_array_path);
  const auto& featureIdsStoreRef = featureIdsArrayPtr->getDataStoreRef();
  const auto& numCells = m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->num_cells_array_path)->getDataStoreRef();
  auto& surfaceAreaVolumeRatio = m_DataStructure.getDataAs<Float32ArrayType>(m_InputValues->surface_area_volume_ratio_array_name)->getDataStoreRef();

  const auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->input_image_geometry);

  auto validateNumFeatResult = ValidateFeatureIdsToFeatureAttributeMatrixIndexing(m_DataStructure, m_InputValues->num_cells_array_path.getParent(), *featureIdsArrayPtr, false, m_MessageHandler);
  if(validateNumFeatResult.invalid())
  {
    return validateNumFeatResult;
  }
  const usize numFeatures = numCells.getNumberOfTuples();
  SizeVec3Type dims = imageGeom.getDimensions();
  FloatVec3Type spacing = imageGeom.getSpacing();

  auto xPoints = static_cast<int64>(dims[0]);
  auto yPoints = static_cast<int64>(dims[1]);
  auto zPoints = static_cast<int64>(dims[2]);

  // A 3D image uses face areas and cell volume. A 2D image uses edge lengths and cell area, without the flat spacing.
  const std::array<bool, 3> activeAxes = imageGeom.getActiveAxes();
  const bool is2DImage = std::ranges::count(activeAxes, true) == 2;
  const float64 cellMeasure = imageGeom.getCellMeasure();
  const auto [xBoundaryMeasure, yBoundaryMeasure, zBoundaryMeasure] = ComputeSharedBoundaryMeasures(activeAxes, {spacing[0], spacing[1], spacing[2]});

  // Multiple cells contribute to one feature, so accumulation stays local until
  // the cell scan is complete.
  std::vector<float64> featureBoundary(numFeatures, 0.0);

  // Flat offsets avoid repeated coordinate-to-index conversion for in-memory
  // six-neighbor reads.
  std::array<int64, 6> neighborOffset = {0, 0, 0, 0, 0, 0};
  neighborOffset[0] = -xPoints * yPoints; // -Z
  neighborOffset[1] = -xPoints;           // -Y
  neighborOffset[2] = -1;                 // -X
  neighborOffset[3] = 1;                  // +X
  neighborOffset[4] = xPoints;            // +Y
  neighborOffset[5] = xPoints * yPoints;  // +Z

  for(int64 zIdx = 0; zIdx < zPoints; zIdx++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    int64 zStride = zIdx * xPoints * yPoints;
    for(int64 yIdx = 0; yIdx < yPoints; yIdx++)
    {
      int64 yStride = yIdx * xPoints;
      for(int64 xIdx = 0; xIdx < xPoints; xIdx++)
      {
        float64 onSurface = 0.0;
        int32 currentFeatureId = featureIdsStoreRef[zStride + yStride + xIdx];
        // Feature 0 is the background tuple.
        if(currentFeatureId < 1)
        {
          continue;
        }

        for(int32 neighborOffsetIndex = 0; neighborOffsetIndex < 6; neighborOffsetIndex++)
        {
          if(neighborOffsetIndex == 0 && zIdx == 0)
          {
            continue;
          }
          if(neighborOffsetIndex == 5 && zIdx == (zPoints - 1))
          {
            continue;
          }
          if(neighborOffsetIndex == 1 && yIdx == 0)
          {
            continue;
          }
          if(neighborOffsetIndex == 4 && yIdx == (yPoints - 1))
          {
            continue;
          }
          if(neighborOffsetIndex == 2 && xIdx == 0)
          {
            continue;
          }
          if(neighborOffsetIndex == 3 && xIdx == (xPoints - 1))
          {
            continue;
          }

          int64 neighborIndex = zStride + yStride + xIdx + neighborOffset[neighborOffsetIndex];

          if(featureIdsStoreRef[neighborIndex] != currentFeatureId)
          {
            if(neighborOffsetIndex == 0 || neighborOffsetIndex == 5)
            {
              onSurface += zBoundaryMeasure;
            }
            if(neighborOffsetIndex == 1 || neighborOffsetIndex == 4)
            {
              onSurface += yBoundaryMeasure;
            }
            if(neighborOffsetIndex == 2 || neighborOffsetIndex == 3)
            {
              onSurface += xBoundaryMeasure;
            }
          }
        }
        featureBoundary[currentFeatureId] += onSurface;
      }
    }
  }

  for(usize i = 1; i < numFeatures; i++)
  {
    const float64 featureSize = cellMeasure * numCells[i];
    surfaceAreaVolumeRatio[i] = static_cast<float32>(featureBoundary[i] / featureSize);
  }

  if(m_InputValues->calculate_sphericity)
  {
    m_MessageHandler.sendMessage(IFilter::Message::Type::Info, fmt::format("Computing Sphericity"));

    const float64 thirdRootPi = std::cbrt(nx::core::constants::k_PiD);

    auto& sphericity = m_DataStructure.getDataAs<Float32ArrayType>(m_InputValues->sphericity_array_name)->getDataStoreRef();
    // The value is one for a sphere (3D) or a circle (2D) and decreases as the boundary becomes less compact.
    for(usize i = 1; i < numFeatures; i++)
    {
      const float64 featureSize = cellMeasure * numCells[i];
      const float64 sphericityValue = is2DImage ? ComputeCircularity(featureSize, featureBoundary[i]) : (thirdRootPi * std::pow((6.0 * featureSize), 2.0 / 3.0)) / featureBoundary[i];
      sphericity[i] = static_cast<float32>(sphericityValue);
    }
  }

  return {};
}
