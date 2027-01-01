#include "ComputeBoundaryElementFractions.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"

#include <nonstd/span.hpp>

#include <algorithm>
#include <memory>
#include <vector>

using namespace nx::core;

namespace
{
/// Limits cell-level bulk I/O to 64K tuples while keeping both synchronized input buffers bounded.
constexpr usize k_ChunkTuples = 65536;
} // namespace

ComputeBoundaryElementFractions::ComputeBoundaryElementFractions(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                                 ComputeBoundaryElementFractionsInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

Result<> ComputeBoundaryElementFractions::operator()()
{
  auto& featureIds = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_ids_array_path);
  auto& boundaryCells = m_DataStructure.getDataRefAs<Int8ArrayType>(m_InputValues->boundary_cells_array_path);
  auto& boundaryCellFractions = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->feature_data_attribute_matrix_path.createChildPath(m_InputValues->boundary_cell_fractions_array_name));

  // Every Feature Id indexes the per-feature counts, so each one must be a tuple of the Feature Attribute Matrix.
  Result<> validateResult =
      ValidateFeatureIdsToFeatureAttributeMatrixIndexing(m_DataStructure, m_InputValues->feature_data_attribute_matrix_path, featureIds, false, m_MessageHandler, &m_ShouldCancel);
  if(validateResult.invalid())
  {
    return validateResult;
  }
  if(m_ShouldCancel)
  {
    return {};
  }

  const auto& featureIdsStore = featureIds.getDataStoreRef();
  const auto& boundaryCellsStore = boundaryCells.getDataStoreRef();
  auto& boundaryCellFractionsStore = boundaryCellFractions.getDataStoreRef();

  auto totalPointsResult = ResolveTupleCount(featureIds.getNumberOfTuples(), featureIds.getName());
  if(totalPointsResult.invalid())
  {
    return ConvertResult(std::move(totalPointsResult));
  }
  const usize totalPoints = totalPointsResult.value();
  auto numFeaturesResult = ResolveTupleCount(boundaryCellFractions.getNumberOfTuples(), boundaryCellFractions.getName());
  if(numFeaturesResult.invalid())
  {
    return ConvertResult(std::move(numFeaturesResult));
  }
  const usize numFeatures = numFeaturesResult.value();

  std::vector<float32> surfVoxCounts(numFeatures, 0);
  std::vector<float32> voxCounts(numFeatures, 0);
  auto featureIdsBuffer = std::make_unique<int32[]>(k_ChunkTuples);
  auto boundaryCellsBuffer = std::make_unique<int8[]>(k_ChunkTuples);

  for(usize offset = 0; offset < totalPoints; offset += k_ChunkTuples)
  {
    if(m_ShouldCancel)
    {
      return {};
    }

    const usize count = std::min(k_ChunkTuples, totalPoints - offset);
    Result<> result = featureIdsStore.copyIntoBuffer(offset, nonstd::span<int32>(featureIdsBuffer.get(), count));
    if(result.invalid())
    {
      return result;
    }
    result = boundaryCellsStore.copyIntoBuffer(offset, nonstd::span<int8>(boundaryCellsBuffer.get(), count));
    if(result.invalid())
    {
      return result;
    }

    for(usize index = 0; index < count; index++)
    {
      const int32 gnum = featureIdsBuffer[index];
      voxCounts[gnum]++;
      if(boundaryCellsBuffer[index] > 0)
      {
        surfVoxCounts[gnum]++;
      }
    }
  }

  std::vector<float32> boundaryFractions(numFeatures);
  auto result = boundaryCellFractionsStore.copyIntoBuffer(0, nonstd::span<float32>(boundaryFractions.data(), numFeatures));
  if(result.invalid())
  {
    return result;
  }
  for(usize i = 1; i < numFeatures; i++)
  {
    // An unused positive feature produces NaN. Feature zero remains unchanged.
    boundaryFractions[i] = surfVoxCounts[i] / voxCounts[i];
  }
  return boundaryCellFractionsStore.copyFromBuffer(0, nonstd::span<const float32>(boundaryFractions.data(), numFeatures));
}
