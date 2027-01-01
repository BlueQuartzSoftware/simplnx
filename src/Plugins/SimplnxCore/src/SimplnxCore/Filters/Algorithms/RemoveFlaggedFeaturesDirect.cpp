#include "RemoveFlaggedFeaturesDirect.hpp"

#include "RemoveFlaggedFeatures.hpp"
#include "RemoveFlaggedFeaturesCommon.hpp"

#include "SimplnxCore/Filters/ComputeFeatureRectFilter.hpp"
#include "SimplnxCore/Filters/CropImageGeometryFilter.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/DataGroupUtilities.hpp"
#include "simplnx/Utilities/MaskCompareUtilities.hpp"
#include "simplnx/Utilities/NeighborUtilities.hpp"
#include "simplnx/Utilities/ParallelTaskAlgorithm.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <algorithm>
#include <nonstd/span.hpp>

using namespace nx::core;

namespace
{
constexpr int32 k_FeatureIdOutOfRangeError = -45435;
constexpr int32 k_NoFillProgressError = -45436;
constexpr int32 k_TupleCountMismatchError = -45437;
constexpr int32 k_FeatureIdsCannotBeIgnoredWarning = -45438;
constexpr int32 k_EmptyFeatureSkippedWarning = -53905;
constexpr usize k_MaxListedEmptyFeatures = 10;

/**
 * @brief Validates every Feature ID before the algorithm modifies data.
 */
Result<> ValidateFeatureIds(const Int32AbstractDataStoreType& featureIds, usize totalCells, usize totalFeatures, const DataPath& featureIdsPath, const DataPath& flaggedFeaturesPath,
                            const std::atomic_bool& shouldCancel)
{
  auto totalPointsResult = ResolveTupleCount(featureIds.getNumberOfTuples(), "feature IDs");
  if(totalPointsResult.invalid())
  {
    return ConvertResult(std::move(totalPointsResult));
  }
  const usize totalPoints = totalPointsResult.value();
  if(totalPoints != totalCells)
  {
    return MakeErrorResult(
        k_TupleCountMismatchError,
        fmt::format("The Feature IDs array '{}' has {} tuple(s), but the selected Image Geometry has {} cell(s). The array must hold exactly one value per cell. No data was modified.",
                    featureIdsPath.toString(), totalPoints, totalCells));
  }
  for(usize cellIndex = 0; cellIndex < totalPoints; cellIndex++)
  {
    if(shouldCancel)
    {
      return {};
    }
    const int32 featureId = featureIds[cellIndex];
    if(featureId < 0 || static_cast<usize>(featureId) >= totalFeatures)
    {
      return MakeErrorResult(
          k_FeatureIdOutOfRangeError,
          fmt::format("Cell {} of the Feature IDs array '{}' has value {}, but the flagged-features array '{}' has {} tuple(s). Valid Feature IDs are in [0, {}). No data was modified.", cellIndex,
                      featureIdsPath.toString(), featureId, flaggedFeaturesPath.toString(), totalFeatures, totalFeatures));
    }
  }
  return {};
}

/**
 * @brief Selects one majority face-neighbor source for each negative voxel.
 * @param imageGeom Defines voxel dimensions.
 * @param featureIds Provides current Feature IDs.
 * @param storageArray Receives flat source-voxel indexes.
 * @param replacementCount Receives the number of negative voxels that have a non-negative source.
 * @param unresolvedCount Receives the number of negative voxels without a non-negative source.
 * @param shouldCancel Stops before later Z slices when true.
 * @param messageHandler Creates a throttled progress messenger.
 * @return True if any negative Feature ID remains unresolved; false after cancellation or none.
 * @pre Flat voxel indexes fit in int32.
 */
bool IdentifyNeighbors(ImageGeom& imageGeom, Int32AbstractDataStoreType& featureIds, std::vector<int32>& storageArray, usize& replacementCount, usize& unresolvedCount,
                       const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler)
{
  ThrottledMessageHandler progressThrottle(messageHandler);

  SizeVec3Type uDims = imageGeom.getDimensions();

  std::array<int64, 3> dims = {
      static_cast<int64>(uDims[0]),
      static_cast<int64>(uDims[1]),
      static_cast<int64>(uDims[2]),
  };

  constexpr FaceNeighborType k_NumFaceNeighbors = VoxelNeighbors<Image3DType>::k_FaceNeighborCount;
  const std::array<int64, k_NumFaceNeighbors> neighborVoxelIndexOffsets = InitializeFaceNeighborOffsets(dims);
  constexpr std::array<FaceNeighborType, k_NumFaceNeighbors> k_FaceNeighborInternalIdx = InitializeFaceNeighborInternalIdx();

  bool shouldLoop = false;
  replacementCount = 0;
  unresolvedCount = 0;

  auto progressIncrement = dims[2] / 100;
  usize progressCounter = 0;
  int32 featureName = 0;
  int64 kStride = 0;
  int64 jStride = 0;
  for(int64 zIdx = 0; zIdx < dims[2]; zIdx++)
  {
    if(shouldCancel)
    {
      return false;
    }

    if(progressCounter > progressIncrement)
    {
      progressThrottle.updatePercent("Processing Image", zIdx, dims[2]);
      progressCounter = 0;
    }
    progressCounter++;

    kStride = dims[0] * dims[1] * zIdx;
    for(int64 yIdx = 0; yIdx < dims[1]; yIdx++)
    {
      jStride = dims[0] * yIdx;
      for(int64 xIdx = 0; xIdx < dims[0]; xIdx++)
      {
        int64 voxelIndex = kStride + jStride + xIdx;
        featureName = featureIds[voxelIndex];
        if(featureName >= 0)
        {
          continue;
        }
        int32 current = 0;
        int32 most = 0;
        std::array<int32, k_NumFaceNeighbors> numHits = {};
        std::array<int32, k_NumFaceNeighbors> discoveredFeatures = {};
        usize discoveredFeatureCount = 0;
        // Check six face neighbors in the shared NeighborUtilities order.
        const std::array<bool, k_NumFaceNeighbors> isValidFaceNeighbor = ComputeValidFaceNeighbors(xIdx, yIdx, zIdx, dims);
        for(const auto& faceIndex : k_FaceNeighborInternalIdx)
        {
          if(!isValidFaceNeighbor[faceIndex])
          {
            continue;
          }

          int64 neighborPoint = voxelIndex + neighborVoxelIndexOffsets[faceIndex];
          int32 feature = featureIds[neighborPoint];
          if(feature >= 0)
          {
            bool found = false;
            for(usize featIndex = 0; featIndex < discoveredFeatureCount; featIndex++)
            {
              if(discoveredFeatures[featIndex] == feature)
              {
                found = true;
                numHits[featIndex]++;
                current = numHits[featIndex];
                if(current > most)
                {
                  most = current;
                  storageArray[voxelIndex] = static_cast<int32>(neighborPoint);
                }
                break;
              }
            }
            if(!found)
            {
              discoveredFeatures[discoveredFeatureCount] = feature;
              numHits[discoveredFeatureCount] = 1;
              discoveredFeatureCount++;
              if(most < 1)
              {
                most = 1;
                storageArray[voxelIndex] = static_cast<int32>(neighborPoint);
              }
            }
          }
        }
        if(storageArray[voxelIndex] >= 0)
        {
          replacementCount++;
        }
        else
        {
          shouldLoop = true;
          unresolvedCount++;
        }
      }
    }
  }
  return shouldLoop;
}

/**
 * @brief Marks cells that belong to flagged features.
 * @param featureIds Provides and receives cell Feature IDs.
 * @param flaggedFeatures Identifies features selected for removal.
 * @param fillRemovedFeatures Uses -1 marks for later filling when true.
 * @return Active-feature flags, or an empty vector if removal selects all features.
 * @pre Feature IDs are nonnegative and less than the feature-flag tuple count.
 */
std::vector<bool> FlagFeatures(Int32AbstractDataStoreType& featureIds, std::unique_ptr<mask_compare_utilities::MaskCompare>& flaggedFeatures, const bool fillRemovedFeatures)
{
  bool good = false;
  usize totalPoints = RequireTupleCount(featureIds.getNumberOfTuples());
  usize totalFeatures = flaggedFeatures->getNumberOfTuples();
  std::vector<bool> activeObjects(totalFeatures, true);
  for(usize i = 1; i < totalFeatures; i++)
  {
    if(!flaggedFeatures->isTrue(i))
    {
      good = true;
    }
    else
    {
      activeObjects[i] = false;
    }
  }
  if(!good)
  {
    return {};
  }
  for(usize i = 0; i < totalPoints; i++)
  {
    if(activeObjects[featureIds[i]])
    {
      continue;
    }

    if(fillRemovedFeatures)
    {
      featureIds[i] = -1;
    }
    else
    {
      featureIds[i] = 0;
    }
  }
  return activeObjects;
}

/**
 * @brief Copies companion tuples from selected resident source neighbors.
 * @param featureIds Provides current Feature IDs.
 * @param neighbors Provides one flat source index per destination cell.
 * @param voxelArrays Receives source tuples for negative Feature IDs.
 * @param shouldCancel Stops before later destination cells when true.
 */
usize FindVoxelArrays(const Int32AbstractDataStoreType& featureIds, const std::vector<int32>& neighbors, std::vector<std::shared_ptr<IDataArray>>& voxelArrays, const std::atomic_bool& shouldCancel)
{
  const usize totalPoints = RequireTupleCount(featureIds.getNumberOfTuples());
  usize filledCellCount = 0;

  int32 featureName = 0;
  int32 neighbor = 0;
  for(usize j = 0; j < totalPoints; j++)
  {
    if(shouldCancel)
    {
      return filledCellCount;
    }

    featureName = featureIds[j];
    neighbor = neighbors[j];
    if(neighbor >= 0)
    {
      if(featureName < 0 && featureIds[neighbor] >= 0)
      {
        for(const auto& voxelArray : voxelArrays)
        {
          voxelArray->copyTuple(neighbor, j);
        }
        filledCellCount++;
      }
    }
  }
  return filledCellCount;
}

/**
 * @class RunCropImageGeometryImpl
 * @brief Runs one CropImageGeometryFilter task for a flagged feature.
 *
 * The caller executes each task synchronously. This protects DataStructure mutation
 * and keeps borrowed loop-local paths and bounds alive.
 */
} // namespace

RemoveFlaggedFeaturesDirect::RemoveFlaggedFeaturesDirect(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                         const RemoveFlaggedFeaturesInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

Result<> RemoveFlaggedFeaturesDirect::operator()()
{
  auto& featureIds = m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->feature_ids_array_path)->getDataStoreRef();
  auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->image_geometry_path);
  auto function = static_cast<Functionality>(m_InputValues->extract_features);

  std::unique_ptr<mask_compare_utilities::MaskCompare> flaggedFeatures = nullptr;
  try
  {
    flaggedFeatures = mask_compare_utilities::InstantiateMaskCompare(m_DataStructure, m_InputValues->flagged_features_array_path);
  } catch(const std::out_of_range& exception)
  {
    // Normal filter execution validates this path. Direct algorithm callers can
    // still supply a missing or unsupported mask.
    std::string message = fmt::format("Mask Array DataPath does not exist or is not of the correct type (Bool | UInt8) {}", m_InputValues->flagged_features_array_path.toString());
    return MakeErrorResult(-53900, message);
  }

  if(m_ShouldCancel)
  {
    return {};
  }

  const IFilter::MessageHandler& messageHandler = m_MessageHandler;
  Result<> result;

  if(function != Functionality::Extract)
  {
    const usize totalFeatures = flaggedFeatures->getNumberOfTuples();
    if(totalFeatures < 2)
    {
      return MakeErrorResult(-45433, fmt::format("The feature Attribute Matrix '{}' has {} tuple(s). Tuple 0 is unused, so at least 2 tuples are required for a feature to survive removal. No data "
                                                 "was modified.",
                                                 m_InputValues->flagged_features_array_path.getParent().toString(), totalFeatures));
    }
    Result<> validationResult =
        ValidateFeatureIds(featureIds, imageGeom.getNumberOfCells(), totalFeatures, m_InputValues->feature_ids_array_path, m_InputValues->flagged_features_array_path, m_ShouldCancel);
    if(validationResult.invalid())
    {
      return validationResult;
    }
    if(m_ShouldCancel)
    {
      return result;
    }
  }

  // Extract and ExtractThenRemove create one cropped geometry per flagged feature.
  if(function != Functionality::Remove)
  {
    m_MessageHandler.sendMessage(IFilter::ProgressMessageType{IFilter::Message::Type::Info, fmt::format("Beginning Feature Extraction")});

    {
      ComputeFeatureRectFilter filter;
      Arguments args;

      args.insert(ComputeFeatureRectFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(m_InputValues->feature_ids_array_path));
      args.insert(ComputeFeatureRectFilter::k_FeatureDataAttributeMatrixPath_Key, std::make_any<DataPath>(m_InputValues->temp_bounds_path.getParent()));
      args.insert(ComputeFeatureRectFilter::k_FeatureRectArrayName_Key, std::make_any<std::string>(m_InputValues->temp_bounds_path.getTargetName()));

      auto preflightResult = filter.preflight(m_DataStructure, args);
      if(preflightResult.output_actions.invalid())
      {
        return MakeErrorResult(-53901, fmt::format("Preflight of the feature bounding-box computation at '{}' for Feature IDs array '{}' failed: {}", m_InputValues->temp_bounds_path.toString(),
                                                   m_InputValues->feature_ids_array_path.toString(), FirstRemoveFlaggedFeaturesErrorMessage(preflightResult.output_actions.errors())));
      }

      if(m_ShouldCancel)
      {
        return result;
      }

      auto executeResult = filter.execute(m_DataStructure, args);
      if(executeResult.result.invalid())
      {
        m_DataStructure.removeData(m_InputValues->temp_bounds_path);
        return MakeErrorResult(-53902, fmt::format("The feature bounding-box computation at '{}' for Feature IDs array '{}' failed: {}", m_InputValues->temp_bounds_path.toString(),
                                                   m_InputValues->feature_ids_array_path.toString(), FirstRemoveFlaggedFeaturesErrorMessage(executeResult.result.errors())));
      }
    }

    const auto& boundsStore = m_DataStructure.getDataRefAs<UInt32ArrayType>(m_InputValues->temp_bounds_path).getDataStoreRef();
    std::vector<uint32> bounds(boundsStore.getSize());
    Result<> boundsReadResult = boundsStore.copyIntoBuffer(0, nonstd::span<uint32>(bounds.data(), bounds.size()));
    m_DataStructure.removeData(m_InputValues->temp_bounds_path);
    if(boundsReadResult.invalid())
    {
      return MergeResults(std::move(result), std::move(boundsReadResult));
    }

    if(m_ShouldCancel)
    {
      return result;
    }

    // Declared before the runner so the runner's destructor joins every task while the
    // holder is still alive.
    copy_from_array::ParallelTaskResult cropTaskResult;

    ParallelTaskAlgorithm taskRunner;
    // Crop tasks mutate DataStructure and borrow loop-local bounds. Synchronous
    // execution satisfies both thread-safety and lifetime requirements.
    taskRunner.setParallelizationEnabled(false);

    usize maxTuple = flaggedFeatures->getNumberOfTuples();
    std::string paddingWidth = std::to_string(std::to_string(maxTuple).size());
    std::vector<usize> emptyFeatures;
    const usize featureEnd = std::min(maxTuple, bounds.size() / 6);
    ThrottledMessageHandler progressThrottle(m_MessageHandler);
    progressThrottle.reset(featureEnd > 0 ? featureEnd - 1 : 0, "Extracting Features");
    for(usize i = 1; i < maxTuple && 6 * i + 5 < bounds.size(); i++)
    {
      if(m_ShouldCancel)
      {
        return result;
      }

      progressThrottle.updatePercent(i - 1);
      if(!flaggedFeatures->isTrue(i))
      {
        continue;
      }

      usize index = 6 * i;
      std::vector<uint64> minVoxels = {static_cast<uint64>(bounds[index]), static_cast<uint64>(bounds[index + 1]), static_cast<uint64>(bounds[index + 2])};
      std::vector<uint64> maxVoxels = {static_cast<uint64>(bounds[index + 3]), static_cast<uint64>(bounds[index + 4]), static_cast<uint64>(bounds[index + 5])};

      if(minVoxels[0] > maxVoxels[0] || minVoxels[1] > maxVoxels[1] || minVoxels[2] > maxVoxels[2])
      {
        emptyFeatures.push_back(i);
        continue;
      }

      DataPath createdImgGeomPath({fmt::format(fmt::runtime("{}-{:0" + paddingWidth + "d}"), m_InputValues->created_image_geometry_prefix, i)});

      taskRunner.execute(RunCropImageGeometryImpl(m_DataStructure, m_ShouldCancel, m_InputValues->image_geometry_path, minVoxels, maxVoxels, createdImgGeomPath,
                                                  m_InputValues->temp_bounds_path.getParent().getTargetName(), cropTaskResult));

      // Stop scheduling crops once one has failed, so the failure is reported instead of
      // being buried behind later work.
      if(cropTaskResult.shouldAbort())
      {
        break;
      }
    }
    taskRunner.wait();

    if(!emptyFeatures.empty())
    {
      std::string listed;
      for(usize index = 0; index < std::min(emptyFeatures.size(), k_MaxListedEmptyFeatures); index++)
      {
        listed += fmt::format("{}{}", index == 0 ? "" : ", ", emptyFeatures[index]);
      }
      if(emptyFeatures.size() > k_MaxListedEmptyFeatures)
      {
        listed += ", ...";
      }
      result.warnings().push_back(Warning{.code = k_EmptyFeatureSkippedWarning,
                                          .message = fmt::format("{} flagged feature(s) own no cell in the Feature IDs array '{}' and were skipped; no geometry was created for "
                                                                 "them. Feature ID(s): {}",
                                                                 emptyFeatures.size(), m_InputValues->feature_ids_array_path.toString(), listed)});
    }

    Result<> cropResult = cropTaskResult.takeResult();
    if(cropResult.invalid())
    {
      return MergeResults(std::move(result), std::move(cropResult));
    }

    if(m_ShouldCancel)
    {
      return result;
    }

    progressThrottle.updatePercent(featureEnd > 0 ? featureEnd - 1 : 0);
    progressThrottle.flush();
    m_MessageHandler.sendMessage(IFilter::ProgressMessageType{IFilter::Message::Type::Info, fmt::format("All Features Successfully Extracted")});
  }

  if(m_ShouldCancel)
  {
    return result;
  }

  // Remove and ExtractThenRemove modify the source feature data.
  if(function != Functionality::Extract)
  {
    m_MessageHandler.sendMessage(IFilter::ProgressMessageType{IFilter::Message::Type::Info, fmt::format("Beginning Feature Removal")});

    std::vector<int32> neighbors((RequireTupleCount(featureIds.getNumberOfTuples()) * featureIds.getNumberOfComponents()), -1);
    std::vector<bool> activeObjects = FlagFeatures(featureIds, flaggedFeatures, m_InputValues->fill_removed_features);
    if(activeObjects.empty())
    {
      const usize removableFeatureCount = flaggedFeatures->getNumberOfTuples() > 0 ? flaggedFeatures->getNumberOfTuples() - 1 : 0;
      Result<> allFlaggedResult = MakeErrorResult(-45433, fmt::format("All {} feature(s) in '{}' were flagged and would be removed. At least one feature that owns cells must remain.",
                                                                      removableFeatureCount, m_InputValues->flagged_features_array_path.getParent().toString()));
      return MergeResults(std::move(result), std::move(allFlaggedResult));
    }

    if(m_ShouldCancel)
    {
      return result;
    }

    if(m_InputValues->fill_removed_features)
    {
      std::vector<DataPath> ignoredPaths;
      ignoredPaths.reserve(m_InputValues->ignored_data_array_paths.size());
      for(const DataPath& path : m_InputValues->ignored_data_array_paths)
      {
        if(path == m_InputValues->feature_ids_array_path)
        {
          result.warnings().push_back(Warning{.code = k_FeatureIdsCannotBeIgnoredWarning,
                                              .message = fmt::format("The Feature IDs array '{}' was listed among the arrays to ignore. It is the array being filled and "
                                                                     "cannot be ignored, so it was removed from the ignore list.",
                                                                     path.toString())});
          continue;
        }
        ignoredPaths.push_back(path);
      }
      std::vector<std::shared_ptr<IDataArray>> voxelArrays = GenerateDataArrayList(m_DataStructure, m_InputValues->feature_ids_array_path, ignoredPaths);

      bool shouldLoop = false;
      usize count = 0;
      do
      {
        count++;
        m_MessageHandler.sendMessage(IFilter::ProgressMessageType{IFilter::Message::Type::Info, fmt::format("Entering iteration number {}...", count)});
        std::ranges::fill(neighbors, -1);
        usize replacementCount = 0;
        usize unresolvedCount = 0;
        shouldLoop = IdentifyNeighbors(imageGeom, featureIds, neighbors, replacementCount, unresolvedCount, m_ShouldCancel, messageHandler);

        if(m_ShouldCancel)
        {
          return result;
        }

        m_MessageHandler.sendMessage(IFilter::ProgressMessageType{IFilter::Message::Type::Info, fmt::format("Filling {} bad voxels...", unresolvedCount)});
        const usize filledCellCount = FindVoxelArrays(featureIds, neighbors, voxelArrays, m_ShouldCancel);
        if(filledCellCount == 0 && shouldLoop)
        {
          Result<> noProgressResult = MakeErrorResult(
              k_NoFillProgressError,
              fmt::format("Fill iteration {} could not fill any of the {} remaining vacated cell(s) in the Feature IDs array '{}' because none has a non-negative face neighbor. Unflag a feature "
                          "that owns cells, or disable 'Fill-in Removed Features'. The Feature IDs array was modified: removed cells are set to -1.",
                          count, unresolvedCount, m_InputValues->feature_ids_array_path.toString()));
          return MergeResults(std::move(result), std::move(noProgressResult));
        }

      } while(shouldLoop);
    }

    if(m_ShouldCancel)
    {
      return result;
    }

    m_MessageHandler.sendMessage(IFilter::ProgressMessageType{IFilter::Message::Type::Info, fmt::format("Stripping excess inactive objects from model...")});
    DataPath featureGroupPath = m_InputValues->flagged_features_array_path.getParent();
    Result<> removeResult = RemoveInactiveObjects(m_DataStructure, featureGroupPath, activeObjects, featureIds, flaggedFeatures->getNumberOfTuples(), m_MessageHandler, m_ShouldCancel);
    if(removeResult.invalid())
    {
      return MergeResults(std::move(result), std::move(removeResult));
    }
    // RemoveInactiveObjects reports a cancelled compaction as success. No work follows this
    // call, so a cancelled and a completed run both leave through the empty valid Result below.
  }

  return result;
}
