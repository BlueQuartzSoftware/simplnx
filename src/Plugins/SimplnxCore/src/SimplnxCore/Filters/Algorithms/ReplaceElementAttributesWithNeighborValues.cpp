/**
 * @file ReplaceElementAttributesWithNeighborValues.cpp
 * @brief Implements slice-buffered threshold replacement.
 */

#include "ReplaceElementAttributesWithNeighborValues.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/NeighborUtilities.hpp"
#include "simplnx/Utilities/SliceBufferedTransfer.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <atomic>

using namespace nx::core;

namespace
{
constexpr int32 k_GreaterThanIndex = 1;
constexpr int32 k_NoDonorError = -15002;

/**
 * @class IComparisonFunctor
 * @brief Defines threshold and candidate comparisons.
 * @tparam T Specifies the comparison-array value type.
 */
template <typename T>
class IComparisonFunctor
{
public:
  IComparisonFunctor() = default;
  /**
   * @brief Destroys a comparison strategy through the base interface.
   */
  virtual ~IComparisonFunctor() = default;

  IComparisonFunctor(const IComparisonFunctor&) = delete;
  IComparisonFunctor(IComparisonFunctor&&) = delete;
  IComparisonFunctor& operator=(const IComparisonFunctor&) = delete;
  IComparisonFunctor& operator=(IComparisonFunctor&&) = delete;

  /**
   * @brief Tests whether a value fails a threshold.
   * @param left Value to test.
   * @param right Threshold value.
   * @return True if left requires replacement.
   */
  [[nodiscard]] virtual bool compare(T left, T right) const = 0;
  /**
   * @brief Tests whether a neighbor passes a threshold.
   * @param left Neighbor value.
   * @param right Threshold value.
   * @return True if left can supply a replacement.
   */
  [[nodiscard]] virtual bool compare1(T left, T right) const = 0;
  /**
   * @brief Compares a candidate with the current best value.
   * @param left Candidate value.
   * @param right Current best value.
   * @return True if left must replace right.
   */
  [[nodiscard]] virtual bool compare2(T left, T right) const = 0;
};

/**
 * @class LessThanComparison
 * @brief Targets voxels below the threshold; prefers neighbors with higher values.
 * @tparam T Specifies the comparison-array value type.
 */
template <typename T>
class LessThanComparison : public IComparisonFunctor<T>
{
public:
  LessThanComparison() = default;
  ~LessThanComparison() override = default;

  LessThanComparison(const LessThanComparison&) = delete;
  LessThanComparison(LessThanComparison&&) = delete;
  LessThanComparison& operator=(const LessThanComparison&) = delete;
  LessThanComparison& operator=(LessThanComparison&&) = delete;

  [[nodiscard]] bool compare(T left, T right) const override
  {
    return left < right;
  }
  [[nodiscard]] bool compare1(T left, T right) const override
  {
    return left >= right;
  }
  [[nodiscard]] bool compare2(T left, T right) const override
  {
    return left > right;
  }
};

/**
 * @class GreaterThanComparison
 * @brief Targets voxels above the threshold; prefers neighbors with lower values.
 * @tparam T Specifies the comparison-array value type.
 */
template <typename T>
class GreaterThanComparison : public IComparisonFunctor<T>
{
public:
  GreaterThanComparison() = default;
  ~GreaterThanComparison() override = default;
  GreaterThanComparison(const GreaterThanComparison&) = delete;
  GreaterThanComparison(GreaterThanComparison&&) = delete;
  GreaterThanComparison& operator=(const GreaterThanComparison&) = delete;
  GreaterThanComparison& operator=(GreaterThanComparison&&) = delete;

  [[nodiscard]] bool compare(T left, T right) const override
  {
    return left > right;
  }
  [[nodiscard]] bool compare1(T left, T right) const override
  {
    return left <= right;
  }
  [[nodiscard]] bool compare2(T left, T right) const override
  {
    return left < right;
  }
};

/**
 * @struct ExecuteTemplate
 * @brief Implements typed replacement with a comparison-slice window.
 */
struct ExecuteTemplate
{
  /**
   * @brief Retains a passing neighbor when it is the better candidate.
   * @tparam T Specifies the comparison-array value type.
   * @param comparator Defines failed, passing, and better comparisons.
   * @param neighborValue Candidate value.
   * @param ThresholdValue Threshold converted to T by the comparator call.
   * @param best Receives the best candidate value.
   * @param bestNeighbor Receives the selected global source index.
   * @param i Identifies the destination in the current slice.
   * @param neighborPoint Identifies the candidate in the complete volume.
   */
  template <typename T>
  void compareValues(std::shared_ptr<IComparisonFunctor<T>>& comparator, T neighborValue, float32 ThresholdValue, T& best, std::vector<int64>& bestNeighbor, usize i, int64 neighborPoint) const
  {
    if(comparator->compare1(neighborValue, ThresholdValue) && comparator->compare2(neighborValue, best))
    {
      best = neighborValue;
      bestNeighbor[i] = neighborPoint;
    }
  }

  /**
   * @brief Replaces failed tuples through one or more Z-ordered passes.
   * @tparam T Specifies the comparison-array value type.
   * @param imageGeom Supplies dimensions and the cell AttributeMatrix.
   * @param inputIDataArray Supplies scalar values that select replacements.
   * @param inputArrayPath Identifies the selected comparison array in diagnostics.
   * @param comparisonAlgorithm Zero selects less-than. One selects greater-than.
   * @param ThresholdValue Threshold converted to T for comparisons.
   * @param loopUntilDone True to repeat while failed values have replacement sources.
   * @param shouldCancel Signals cancellation between complete passes.
   * @param messageHandler Receives progress messages.
   *
   * @return The first bulk-I/O error, or an error when loop mode cannot replace remaining failed cells.
   *
   * Each sibling array commits one destination slice at a time. A stalled pass
   * returns an error without rolling back tuples copied in earlier passes.
   */
  template <typename T>
  Result<> operator()(const ImageGeom& imageGeom, IDataArray* inputIDataArray, const DataPath& inputArrayPath, int32 comparisonAlgorithm, float32 ThresholdValue, bool loopUntilDone,
                      const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler)
  {
    const auto& inputStore = inputIDataArray->template getIDataStoreRefAs<AbstractDataStore<T>>();

    auto totalPointsResult = ResolveTupleCount(inputStore.getNumberOfTuples(), "input");
    if(totalPointsResult.invalid())
    {
      return ConvertResult(std::move(totalPointsResult));
    }
    const usize totalPoints = totalPointsResult.value();

    Vec3 udims = imageGeom.getDimensions();
    std::array<int64, 3> dims = {
        static_cast<int64>(udims[0]),
        static_cast<int64>(udims[1]),
        static_cast<int64>(udims[2]),
    };

    // Precompute face-neighbor offsets and their deterministic tie order.
    constexpr FaceNeighborType k_NumFaceNeighbors = VoxelNeighbors<Image3DType>::k_FaceNeighborCount;
    const std::array<int64, k_NumFaceNeighbors> neighborVoxelIndexOffsets = InitializeFaceNeighborOffsets(dims);
    constexpr std::array<FaceNeighborType, k_NumFaceNeighbors> k_FaceNeighborInternalIdx = InitializeFaceNeighborInternalIdx();

    usize count = 0;
    bool keepGoing = true;

    // Select the comparison strategy.
    std::shared_ptr<IComparisonFunctor<T>> comparator = std::make_shared<LessThanComparison<T>>();
    if(comparisonAlgorithm == k_GreaterThanIndex)
    {
      comparator = std::make_shared<GreaterThanComparison<T>>();
    }

    // All cell IDataArray siblings receive the selected source tuple.
    const AttributeMatrix* attrMatrixPtr = imageGeom.getCellData();

    const usize sliceSize = static_cast<usize>(dims[0]) * static_cast<usize>(dims[1]);
    const usize dimZ = static_cast<usize>(dims[2]);

    // Slice-sized marks avoid a volume-sized source map.
    std::vector<int64> sliceBestNeighbor(sliceSize, -1);

    // Slots zero, one, and two contain Z-1, Z, and Z+1 comparison values.
    // Raw arrays also provide contiguous storage for bool.
    std::array<std::unique_ptr<T[]>, 3> inputSlices;
    for(auto& is : inputSlices)
    {
      is = std::make_unique<T[]>(sliceSize);
    }

    auto readInputSlice = [&](int64 z, usize slot) {
      const usize zOffset = static_cast<usize>(z) * sliceSize;
      return inputStore.copyIntoBuffer(zOffset, nonstd::span<T>(inputSlices[slot].get(), sliceSize));
    };

    // Map each face direction to its comparison-buffer slot.
    constexpr std::array<usize, 6> k_NeighborSlot = {0, 1, 1, 1, 1, 2};

    ThrottledMessageHandler progressThrottle(messageHandler);
    while(keepGoing)
    {
      keepGoing = false;
      count = 0;
      usize replacementCount = 0;
      if(shouldCancel)
      {
        return {};
      }

      // A new pass reads the comparison array after prior tuple transfers.
      Result<> ioResult = readInputSlice(0, 1);
      if(ioResult.invalid())
      {
        return ioResult;
      }
      if(dims[2] > 1)
      {
        ioResult = readInputSlice(1, 2);
        if(ioResult.invalid())
        {
          return ioResult;
        }
      }

      progressThrottle.reset(totalPoints, "Replacing Element Attributes");

      for(int64 zIdx = 0; zIdx < dims[2]; zIdx++)
      {
        // Advance the comparison window without copying a slice.
        if(zIdx > 0)
        {
          std::swap(inputSlices[0], inputSlices[1]);
          std::swap(inputSlices[1], inputSlices[2]);
          if(zIdx + 1 < dims[2])
          {
            ioResult = readInputSlice(zIdx + 1, 2);
            if(ioResult.invalid())
            {
              return ioResult;
            }
          }
        }

        for(int64 yIdx = 0; yIdx < dims[1]; yIdx++)
        {
          for(int64 xIdx = 0; xIdx < dims[0]; xIdx++)
          {
            const int64 voxelIndex = zIdx * static_cast<int64>(sliceSize) + yIdx * dims[0] + xIdx;
            const usize inSlice = static_cast<usize>(yIdx * dims[0] + xIdx);

            if(comparator->compare(inputSlices[1][inSlice], ThresholdValue))
            {
              count++;
              T best = inputSlices[1][inSlice];

              const std::array<bool, k_NumFaceNeighbors> isValidFaceNeighbor = ComputeValidFaceNeighbors(xIdx, yIdx, zIdx, dims);

              // Map each face direction to its in-slice position.
              const std::array<usize, 6> neighborInSlice = {
                  inSlice,                                         // -Z
                  static_cast<usize>((yIdx - 1) * dims[0] + xIdx), // -Y
                  static_cast<usize>(yIdx * dims[0] + (xIdx - 1)), // -X
                  static_cast<usize>(yIdx * dims[0] + (xIdx + 1)), // +X
                  static_cast<usize>((yIdx + 1) * dims[0] + xIdx), // +Y
                  inSlice                                          // +Z
              };

              // Equal candidates keep the first face in the fixed direction order.
              for(const auto& faceIndex : k_FaceNeighborInternalIdx)
              {
                if(!isValidFaceNeighbor[faceIndex])
                {
                  continue;
                }

                const int64 neighborPoint = voxelIndex + neighborVoxelIndexOffsets[faceIndex];
                const T neighborValue = inputSlices[k_NeighborSlot[faceIndex]][neighborInSlice[faceIndex]];
                compareValues<T>(comparator, neighborValue, ThresholdValue, best, sliceBestNeighbor, inSlice, neighborPoint);
              }
              if(sliceBestNeighbor[inSlice] != -1)
              {
                replacementCount++;
              }
            }
          }
        }

        // Immediate transfer limits mark memory to one destination slice. A
        // source in Z-1 can already contain data copied earlier in this pass.
        for(const auto& [dataId, dataObject] : *attrMatrixPtr)
        {
          auto* dataArrayPtr = dynamic_cast<IDataArray*>(dataObject.get());
          if(dataArrayPtr == nullptr)
          {
            continue;
          }
          Result<> transferResult = SliceBufferedTransferOneZ(*dataArrayPtr, sliceBestNeighbor, sliceSize, static_cast<usize>(zIdx), dimZ);
          if(transferResult.invalid())
          {
            return transferResult;
          }
        }

        // Reuse the mark buffer for the next destination slice.
        std::ranges::fill(sliceBestNeighbor, -1);
        progressThrottle.updatePercent((zIdx + 1) * sliceSize);
      }

      if(shouldCancel)
      {
        return {};
      }

      // count records failed values, including values without a passing source.
      if(loopUntilDone && count > 0)
      {
        if(replacementCount == 0)
        {
          return MakeErrorResult(k_NoDonorError, fmt::format("Comparison array '{}' still has {} cells that fail Threshold Value {}. No passing face neighbor can replace these cells. "
                                                             "Adjust Threshold Value or disable Loop Until Gone. Tuples copied in earlier passes remain changed.",
                                                             inputArrayPath.toString(), count, ThresholdValue));
        }
        keepGoing = true;
      }
    }
    return {};
  }
};

} // namespace

ReplaceElementAttributesWithNeighborValues::ReplaceElementAttributesWithNeighborValues(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                                                       ReplaceElementAttributesWithNeighborValuesInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

const std::atomic_bool& ReplaceElementAttributesWithNeighborValues::getCancel() const
{
  return m_ShouldCancel;
}

Result<> ReplaceElementAttributesWithNeighborValues::operator()()
{
  auto* srcIDataArrayPtr = m_DataStructure.getDataAs<IDataArray>(m_InputValues->input_array_path);
  const auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->selected_image_geometry_path);

  return ExecuteDataFunction(ExecuteTemplate{}, srcIDataArrayPtr->getDataType(), imageGeom, srcIDataArrayPtr, m_InputValues->input_array_path, m_InputValues->selected_comparison,
                             m_InputValues->min_confidence, m_InputValues->loop, m_ShouldCancel, m_MessageHandler);
}
