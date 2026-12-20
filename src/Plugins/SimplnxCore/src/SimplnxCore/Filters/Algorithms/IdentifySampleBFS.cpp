#include "IdentifySampleBFS.hpp"

#include "IdentifySample.hpp"
#include "IdentifySampleCommon.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/NeighborUtilities.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

using namespace nx::core;

namespace
{
/**
 * @struct IdentifySampleFunctor
 * @brief Resident breadth-first implementation specialized for the effective image dimensionality.
 * @tparam ImageDimsStateT Effective image dimensionality and face topology.
 *
 * It intentionally retains full-volume visited/sample vectors and component
 * queues because those give the lowest overhead for in-memory masks. Dispatch
 * keeps this worker away from disk-backed full-volume execution.
 */
template <detail::ImageDimensionality ImageDimsStateT>
struct IdentifySampleFunctor
{
  /**
   * @brief Retains the largest true component and optionally fills enclosed false components.
   * @tparam T Mask value type.
   * @param imageGeom Supplies dimensions.
   * @param goodVoxelsPtr Mask modified in place.
   * @param fillHoles True to fill false components that do not touch a boundary.
   * @param messageHandler Receives progress messages.
   * @param shouldCancel Signals cancellation between image rows.
   *
   * The search does not check cancellation within a component. The initial seed
   * is not marked when it enters the queue, so a back edge can enqueue it twice.
   */
  template <typename T>
  void operator()(const ImageGeom* imageGeom, IDataArray* goodVoxelsPtr, bool fillHoles, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel)
  {
    constexpr FaceNeighborType k_NeighborCount = VoxelNeighbors<ImageDimsStateT>::k_FaceNeighborCount;

    ThrottledMessageHandler progressThrottle(messageHandler);

    ShapeType cDims = {1};
    auto& goodVoxels = goodVoxelsPtr->template getIDataStoreRefAs<AbstractDataStore<T>>();

    const auto totalPoints = static_cast<int64>(RequireTupleCount(goodVoxelsPtr->getNumberOfTuples()));

    SizeVec3Type udims = imageGeom->getDimensions();

    std::array<int64_t, 3> dims = {
        static_cast<int64_t>(udims[0]),
        static_cast<int64_t>(udims[1]),
        static_cast<int64_t>(udims[2]),
    };

    int64_t neighborPoint = 0;
    const std::array<int64, k_NeighborCount> neighborVoxelIndexOffsets = InitializeFaceNeighborOffsets<ImageDimsStateT>(dims);
    constexpr std::array<FaceNeighborType, k_NeighborCount> k_FaceNeighborInternalIdx = InitializeFaceNeighborInternalIdx<ImageDimsStateT>();

    std::vector<int64> currentVList;
    std::vector<bool> checked(totalPoints, false);
    std::vector<bool> sample(totalPoints, false);
    int64 biggestBlock = 0;

    // Find the largest true component. Equal sizes favor the later component.
    for(int64 zLoopIdx = 0; zLoopIdx < dims[2]; zLoopIdx++)
    {
      const int64 zStride = dims[0] * dims[1] * zLoopIdx;
      for(int64 yLoopIdx = 0; yLoopIdx < dims[1]; yLoopIdx++)
      {
        const int64 yStride = dims[0] * yLoopIdx;
        progressThrottle.updatePercent("Identifying potential samples", zStride + yStride, totalPoints);
        if(shouldCancel)
        {
          return;
        }
        for(int64 xLoopIdx = 0; xLoopIdx < dims[0]; xLoopIdx++)
        {
          int64 voxelIndex = zStride + yStride + xLoopIdx;

          if(!checked[voxelIndex] && goodVoxels.getValue(voxelIndex))
          {
            currentVList.push_back(voxelIndex);
            usize count = 0;
            while(count < currentVList.size())
            {
              int64 index = currentVList[count];
              int64 xIndex = index % dims[0];
              int64 yIndex = (index / dims[0]) % dims[1];
              int64 zIndex = index / (dims[0] * dims[1]);
              const std::array<bool, k_NeighborCount> isValidFaceNeighbor = ComputeValidFaceNeighbors<ImageDimsStateT>(xIndex, yIndex, zIndex, dims);
              for(const auto& faceIndex : k_FaceNeighborInternalIdx)
              {
                if(!isValidFaceNeighbor[faceIndex])
                {
                  continue;
                }
                neighborPoint = index + neighborVoxelIndexOffsets[faceIndex];

                if(!checked[neighborPoint] && goodVoxels.getValue(neighborPoint))
                {
                  currentVList.push_back(neighborPoint);
                  checked[neighborPoint] = true;
                }
              }
              count++;
            }
            if(static_cast<int64>(currentVList.size()) >= biggestBlock)
            {
              biggestBlock = static_cast<int64>(currentVList.size());
              sample.assign(totalPoints, false);
              for(int64 j = 0; j < biggestBlock; j++)
              {
                sample[currentVList[j]] = true;
              }
            }
            currentVList.clear();
          }
        }
      }
    }
    for(int64 i = 0; i < totalPoints; i++)
    {
      if(!sample[i] && goodVoxels.getValue(i))
      {
        goodVoxels.setValue(i, false);
      }
    }
    sample.clear();
    checked.assign(totalPoints, false);

    // Fill false components that do not touch the image boundary.
    if(fillHoles)
    {
      messageHandler.sendInfoMessage("Filling holes in sample...");
      for(int64 zLoopIdx = 0; zLoopIdx < dims[2]; zLoopIdx++)
      {
        const int64 zStride = dims[0] * dims[1] * zLoopIdx;
        for(int64 yLoopIdx = 0; yLoopIdx < dims[1]; yLoopIdx++)
        {
          const int64 yStride = dims[0] * yLoopIdx;
          progressThrottle.updatePercent("Identifying potential samples", zStride + yStride, totalPoints);
          if(shouldCancel)
          {
            return;
          }
          for(int64 xLoopIdx = 0; xLoopIdx < dims[0]; xLoopIdx++)
          {
            int64 voxelIndex = zStride + yStride + xLoopIdx;

            if(!checked[voxelIndex] && !goodVoxels.getValue(voxelIndex))
            {
              // A single-voxel image has no neighbors, so the loop cannot detect a boundary.
              // Initialize true to keep that voxel outside hole filling. This matches the V&V semantics.
              bool touchesBoundary = k_NeighborCount == 0;
              currentVList.push_back(voxelIndex);
              usize count = 0;
              while(count < currentVList.size())
              {
                int64 index = currentVList[count];
                int64 xIndex = index % dims[0];
                int64 yIndex = (index / dims[0]) % dims[1];
                int64 zIndex = index / (dims[0] * dims[1]);
                // Loop over the 6 face neighbors of the voxel
                const std::array<bool, k_NeighborCount> isValidFaceNeighbor = ComputeValidFaceNeighbors<ImageDimsStateT>(xIndex, yIndex, zIndex, dims);
                for(const auto faceIndex : k_FaceNeighborInternalIdx) // ref more expensive than trivial copy for scalar types
                {
                  if(!isValidFaceNeighbor[faceIndex])
                  {
                    touchesBoundary = true;
                    continue;
                  }

                  neighborPoint = index + neighborVoxelIndexOffsets[faceIndex];

                  if(!checked[neighborPoint] && !goodVoxels.getValue(neighborPoint))
                  {
                    currentVList.push_back(neighborPoint);
                    checked[neighborPoint] = true;
                  }
                }
                count++;
              }
              if(!touchesBoundary)
              {
                for(int64_t j : currentVList)
                {
                  goodVoxels.setValue(j, true);
                }
              }
              currentVList.clear();
            }
          }
        }
      }
    }
    checked.clear();
  }
};

/**
 * @brief Selects the correct neighbor topology when one or more image dimensions contain a single cell.
 * @tparam FunctorT Worker template for one dimensionality state.
 * @tparam ArgsT Types of the forwarded worker arguments.
 * @param dataType Runtime mask value type.
 * @param imageGeom Supplies image dimensions.
 * @param args Arguments forwarded to the selected worker.
 *
 * Treating unit dimensions as flat prevents the BFS from inventing duplicate
 * neighbors and preserves the established 3D, 2D, 1D, and single-cell behavior.
 */
template <template <typename> class FunctorT, class... ArgsT>
void ProcessVoxels(const DataType& dataType, const ImageGeom* imageGeom, ArgsT&&... args)
{
  const bool xDimEmpty = imageGeom->getNumXCells() == 1;
  const bool yDimEmpty = imageGeom->getNumYCells() == 1;
  const bool zDimEmpty = imageGeom->getNumZCells() == 1;
  const uint8 emptyDimCount = static_cast<uint8>(xDimEmpty) + static_cast<uint8>(yDimEmpty) + static_cast<uint8>(zDimEmpty);

  // Treat a unit dimension as flat.
  if(emptyDimCount == 0)
  {
    return ExecuteDataFunction(FunctorT<Image3DType>{}, dataType, imageGeom, std::forward<ArgsT>(args)...);
  }
  if(emptyDimCount == 1)
  {
    if(zDimEmpty)
    {
      return ExecuteDataFunction(FunctorT<EmptyZImage2DType>{}, dataType, imageGeom, std::forward<ArgsT>(args)...);
    }
    if(yDimEmpty)
    {
      return ExecuteDataFunction(FunctorT<EmptyYImage2DType>{}, dataType, imageGeom, std::forward<ArgsT>(args)...);
    }
    if(xDimEmpty)
    {
      return ExecuteDataFunction(FunctorT<EmptyXImage2DType>{}, dataType, imageGeom, std::forward<ArgsT>(args)...);
    }
  }
  if(emptyDimCount == 2)
  {
    if(xDimEmpty && yDimEmpty)
    {
      return ExecuteDataFunction(FunctorT<ZImage1DType>{}, dataType, imageGeom, std::forward<ArgsT>(args)...);
    }
    if(xDimEmpty && zDimEmpty)
    {
      return ExecuteDataFunction(FunctorT<YImage1DType>{}, dataType, imageGeom, std::forward<ArgsT>(args)...);
    }
    if(yDimEmpty && zDimEmpty)
    {
      return ExecuteDataFunction(FunctorT<XImage1DType>{}, dataType, imageGeom, std::forward<ArgsT>(args)...);
    }
  }
  if(emptyDimCount == 3)
  {
    return ExecuteDataFunction(FunctorT<SingleVoxelImageType>{}, dataType, imageGeom, std::forward<ArgsT>(args)...);
  }
}
} // namespace

// -----------------------------------------------------------------------------
IdentifySampleBFS::IdentifySampleBFS(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, const IdentifySampleInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
Result<> IdentifySampleBFS::operator()()
{
  auto* inputDataPtr = m_DataStructure.getDataAs<IDataArray>(m_InputValues->mask_array_path);
  const auto* imageGeomPtr = m_DataStructure.getDataAs<ImageGeom>(m_InputValues->input_image_geometry_path);

  if(m_InputValues->slice_by_slice)
  {
    return ExecuteDataFunction(IdentifySampleSliceBySliceFunctor{}, inputDataPtr->getDataType(), imageGeomPtr, inputDataPtr, m_InputValues->fill_holes,
                               static_cast<IdentifySampleSliceBySliceFunctor::Plane>(m_InputValues->slice_by_slice_plane_index), m_MessageHandler, m_ShouldCancel);
  }

  ProcessVoxels<IdentifySampleFunctor>(inputDataPtr->getDataType(), imageGeomPtr, inputDataPtr, m_InputValues->fill_holes, m_MessageHandler, m_ShouldCancel);

  return {};
}
