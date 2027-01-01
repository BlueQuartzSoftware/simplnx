#include "ComputeFeatureNeighborsScanline.hpp"

#include "ComputeFeatureNeighbors.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/Utilities/NeighborUtilities.hpp"

#include <algorithm>
#include <nonstd/span.hpp>

using namespace nx::core;

ComputeFeatureNeighborsScanline::ComputeFeatureNeighborsScanline(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                                 const ComputeFeatureNeighborsInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

Result<> ComputeFeatureNeighborsScanline::operator()()
{
  auto& featureIds = m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->feature_ids_path)->getDataStoreRef();
  auto& numNeighbors = m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->number_of_neighbors_path)->getDataStoreRef();

  auto& neighborList = m_DataStructure.getDataRefAs<Int32NeighborListType>(m_InputValues->neighbor_list_path);
  auto& sharedSurfaceAreaList = m_DataStructure.getDataRefAs<Float32NeighborListType>(m_InputValues->shared_surface_area_list_path);

  auto* boundaryCellsStorePtr = m_InputValues->store_boundary_cells ? m_DataStructure.getDataAs<Int8ArrayType>(m_InputValues->boundary_cells_path)->getDataStore() : nullptr;
  auto* surfaceFeaturesPtr = m_InputValues->store_surface_features ? m_DataStructure.getDataAs<BoolArrayType>(m_InputValues->surface_features_path)->getDataStore() : nullptr;

  auto totalFeaturesResult = ResolveTupleCount(numNeighbors.getNumberOfTuples(), "neighbor counts");
  if(totalFeaturesResult.invalid())
  {
    return ConvertResult(std::move(totalFeaturesResult));
  }
  const usize totalFeatures = totalFeaturesResult.value();

  auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->input_image_geometry_path);
  SizeVec3Type uDims = imageGeom.getDimensions();

  const int64 dimX = static_cast<int64>(uDims[0]);
  const int64 dimY = static_cast<int64>(uDims[1]);
  const int64 dimZ = static_cast<int64>(uDims[2]);
  const usize sliceSize = static_cast<usize>(dimX) * static_cast<usize>(dimY);

  FloatVec3Type spacing32 = imageGeom.getSpacing();
  std::array<float64, 3> spacing64 = {static_cast<float64>(spacing32[0]), static_cast<float64>(spacing32[1]), static_cast<float64>(spacing32[2])};

  // Each face orientation uses its physical ImageGeom area.
  const std::array<float64, VoxelNeighbors<Image3DType>::k_FaceNeighborCount> precomputedFaceAreas = ComputeFaceSurfaceAreas<Image3DType>(spacing64);

  // Map keys accumulate every shared face under the neighboring Feature ID.
  std::vector<std::map<usize, float64>> neighborSurfaceAreas(totalFeatures);

  // The loop tracks the maximum ID to avoid a second full-volume scan and guards feature output indexing.
  int32 observedMaxFeatureId = 0;

  // Three slices resolve Z neighbors without random Feature ID store access.
  std::vector<int32> prevSlice(sliceSize);
  std::vector<int32> curSlice(sliceSize);
  std::vector<int32> nextSlice(sliceSize);
  std::vector<int8> boundaryCellsSlice;
  if(boundaryCellsStorePtr != nullptr)
  {
    boundaryCellsSlice.resize(sliceSize, 0);
  }

  Result<> ioResult = featureIds.copyIntoBuffer(0, nonstd::span<int32>(curSlice.data(), sliceSize));
  if(ioResult.invalid())
  {
    return ioResult;
  }
  if(dimZ > 1)
  {
    ioResult = featureIds.copyIntoBuffer(sliceSize, nonstd::span<int32>(nextSlice.data(), sliceSize));
    if(ioResult.invalid())
    {
      return ioResult;
    }
  }

  for(int64 z = 0; z < dimZ; z++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }

    if(boundaryCellsStorePtr != nullptr)
    {
      std::ranges::fill(boundaryCellsSlice, static_cast<int8>(0));
    }

    for(int64 y = 0; y < dimY; y++)
    {
      const usize yStride = static_cast<usize>(y) * static_cast<usize>(dimX);

      for(int64 x = 0; x < dimX; x++)
      {
        const usize localIndex = yStride + static_cast<usize>(x);
        int8 numDiffNeighbors = 0;
        const int32 feature = curSlice[localIndex];

        observedMaxFeatureId = std::max(feature, observedMaxFeatureId);

        if(feature > 0 && static_cast<usize>(feature) < totalFeatures)
        {
          // A feature is on the surface at a non-degenerate geometry face. A single voxel is surface.
          if(surfaceFeaturesPtr != nullptr)
          {
            bool isBoundary = (dimX == 1 && dimY == 1 && dimZ == 1);
            if(dimX > 1 && (x == 0 || x == dimX - 1))
            {
              isBoundary = true;
            }
            if(dimY > 1 && (y == 0 || y == dimY - 1))
            {
              isBoundary = true;
            }
            if(dimZ > 1 && (z == 0 || z == dimZ - 1))
            {
              isBoundary = true;
            }
            if(isBoundary)
            {
              surfaceFeaturesPtr->setValue(feature, true);
            }
          }

          if(z > 0)
          {
            const int32 neighborFeature = prevSlice[localIndex];
            if(neighborFeature != feature && neighborFeature > 0)
            {
              numDiffNeighbors++;
              neighborSurfaceAreas[feature][neighborFeature] += precomputedFaceAreas[VoxelNeighbors<Image3DType>::k_NegativeZNeighbor];
            }
          }

          if(y > 0)
          {
            const int32 neighborFeature = curSlice[localIndex - static_cast<usize>(dimX)];
            if(neighborFeature != feature && neighborFeature > 0)
            {
              numDiffNeighbors++;
              neighborSurfaceAreas[feature][neighborFeature] += precomputedFaceAreas[VoxelNeighbors<Image3DType>::k_NegativeYNeighbor];
            }
          }

          if(x > 0)
          {
            const int32 neighborFeature = curSlice[localIndex - 1];
            if(neighborFeature != feature && neighborFeature > 0)
            {
              numDiffNeighbors++;
              neighborSurfaceAreas[feature][neighborFeature] += precomputedFaceAreas[VoxelNeighbors<Image3DType>::k_NegativeXNeighbor];
            }
          }

          if(x < dimX - 1)
          {
            const int32 neighborFeature = curSlice[localIndex + 1];
            if(neighborFeature != feature && neighborFeature > 0)
            {
              numDiffNeighbors++;
              neighborSurfaceAreas[feature][neighborFeature] += precomputedFaceAreas[VoxelNeighbors<Image3DType>::k_PositiveXNeighbor];
            }
          }

          if(y < dimY - 1)
          {
            const int32 neighborFeature = curSlice[localIndex + static_cast<usize>(dimX)];
            if(neighborFeature != feature && neighborFeature > 0)
            {
              numDiffNeighbors++;
              neighborSurfaceAreas[feature][neighborFeature] += precomputedFaceAreas[VoxelNeighbors<Image3DType>::k_PositiveYNeighbor];
            }
          }

          if(z < dimZ - 1)
          {
            const int32 neighborFeature = nextSlice[localIndex];
            if(neighborFeature != feature && neighborFeature > 0)
            {
              numDiffNeighbors++;
              neighborSurfaceAreas[feature][neighborFeature] += precomputedFaceAreas[VoxelNeighbors<Image3DType>::k_PositiveZNeighbor];
            }
          }
        }

        if(boundaryCellsStorePtr != nullptr)
        {
          boundaryCellsSlice[localIndex] = numDiffNeighbors;
        }
      }
    }

    if(boundaryCellsStorePtr != nullptr)
    {
      ioResult = boundaryCellsStorePtr->copyFromBuffer(static_cast<usize>(z) * sliceSize, nonstd::span<const int8>(boundaryCellsSlice.data(), sliceSize));
      if(ioResult.invalid())
      {
        return ioResult;
      }
    }

    // Swaps rotate owned slice buffers in O(1) before z+2 is read.
    std::swap(prevSlice, curSlice);
    std::swap(curSlice, nextSlice);
    if(z + 2 < dimZ)
    {
      ioResult = featureIds.copyIntoBuffer(static_cast<usize>(z + 2) * sliceSize, nonstd::span<int32>(nextSlice.data(), sliceSize));
      if(ioResult.invalid())
      {
        return ioResult;
      }
    }
  }

  if(static_cast<usize>(observedMaxFeatureId) >= totalFeatures)
  {
    return MakeErrorResult(-24500, fmt::format("Data Array {} has a maximum value of {} which is greater than the number of features from array {} which has {}. "
                                               "Did you select the incorrect array for the 'FeatureIds' array?",
                                               m_InputValues->feature_ids_path.getTargetName(), observedMaxFeatureId, m_InputValues->number_of_neighbors_path.getTargetName(), totalFeatures));
  }

  // Map order keeps neighbor lists sorted by Feature ID.
  for(usize featureIdx = 1; featureIdx < totalFeatures; featureIdx++)
  {
    const usize neighborCount = neighborSurfaceAreas[featureIdx].size();
    numNeighbors.setValue(featureIdx, static_cast<int32>(neighborCount));

    auto sharedNeiLst = std::make_shared<NeighborList<int32>::VectorType>();
    sharedNeiLst->reserve(neighborCount);
    auto sharedSAL = std::make_shared<NeighborList<float32>::VectorType>();
    sharedSAL->reserve(neighborCount);
    for(const auto& [featureId, surfaceArea] : neighborSurfaceAreas[featureIdx])
    {
      sharedNeiLst->push_back(static_cast<int32>(featureId));
      sharedSAL->push_back(static_cast<float32>(surfaceArea));
    }
    neighborList.setList(static_cast<int32>(featureIdx), sharedNeiLst);
    sharedSurfaceAreaList.setList(static_cast<int32>(featureIdx), sharedSAL);
  }

  return {};
}
