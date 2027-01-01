#include "RequireMinimumSizeFeatures.hpp"

#include "FillBadVoxels.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/DataGroupUtilities.hpp"

#include <nonstd/span.hpp>

#include <algorithm>
#include <memory>
#include <optional>

using namespace nx::core;

namespace
{
constexpr int32 k_PhaseNotAvailable = -5564;
// One marking and renumbering transfer contains at most 65,536 Feature IDs.
constexpr usize k_ChunkTuples = 65536;
} // namespace

RequireMinimumSizeFeatures::RequireMinimumSizeFeatures(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                       RequireMinimumSizeFeaturesInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

Result<> RequireMinimumSizeFeatures::operator()()
{
  auto& featureIds = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_ids_path);
  // Nonnegative Feature Ids index the per-feature state. Negative Feature Ids are skipped and stay unassigned.
  Result<> validateResult = ValidateFeatureIdsToFeatureAttributeMatrixIndexing(m_DataStructure, m_InputValues->feature_num_cells_path, featureIds, true, m_MessageHandler, &m_ShouldCancel);
  if(validateResult.invalid())
  {
    return validateResult;
  }
  if(m_ShouldCancel)
  {
    return {};
  }

  auto& featureIdsStoreRef = featureIds.getDataStoreRef();
  auto& featureNumCellsStoreRef = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_num_cells_path).getDataStoreRef();

  // Fail early when the selected phase has no feature. The feature scan occurs
  // before cell data changes.
  auto* featurePhasesPtr = m_InputValues->apply_single_phase ? m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->feature_phases_path)->getDataStore() : nullptr;
  if(m_InputValues->apply_single_phase && featurePhasesPtr != nullptr)
  {
    auto numFeaturesResult = ResolveTupleCount(featurePhasesPtr->getNumberOfTuples(), "feature phases");
    if(numFeaturesResult.invalid())
    {
      return ConvertResult(std::move(numFeaturesResult));
    }
    const usize numFeatures = numFeaturesResult.value();
    bool unavailablePhase = true;
    for(usize i = 0; i < numFeatures; i++)
    {
      if(featurePhasesPtr->getValue(i) == m_InputValues->phase_number)
      {
        unavailablePhase = false;
        break;
      }
    }

    if(unavailablePhase)
    {
      std::string ss =
          fmt::format("The phase number {} is not available in the supplied Feature phases array with path {}", m_InputValues->phase_number, m_InputValues->feature_phases_path.toString());
      return MakeErrorResult(k_PhaseNotAvailable, ss);
    }
  }

  Error errorReturn = {.code = 0, .message = ""};
  Result<std::vector<bool>> activeObjectsResult = removeSmallFeatures(featureIdsStoreRef, featureNumCellsStoreRef, featurePhasesPtr, m_InputValues->phase_number, m_InputValues->apply_single_phase,
                                                                      m_InputValues->min_allowed_features_size, errorReturn);
  if(activeObjectsResult.invalid())
  {
    return ConvertResult(std::move(activeObjectsResult));
  }
  std::vector<bool> activeObjects = std::move(activeObjectsResult.value());

  if(errorReturn.code < 0)
  {
    return {nonstd::make_unexpected(std::vector<Error>{errorReturn})};
  }
  if(m_ShouldCancel)
  {
    return {};
  }

  auto& imageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->input_image_geometry_path);
  Result<> assignResult = assignBadVoxels(imageGeom.getDimensions());
  if(assignResult.invalid())
  {
    return assignResult;
  }

  if(m_ShouldCancel)
  {
    return {};
  }
  DataPath cellFeatureGroupPath = m_InputValues->feature_num_cells_path.getParent();
  auto currentFeatureCountResult = ResolveTupleCount(featureNumCellsStoreRef.getNumberOfTuples(), "feature cell counts");
  if(currentFeatureCountResult.invalid())
  {
    return ConvertResult(std::move(currentFeatureCountResult));
  }
  const usize currentFeatureCount = currentFeatureCountResult.value();

  int32 count = 0;
  for(const auto& value : activeObjects)
  {
    if(value)
    {
      count++;
    }
  }
  std::string message = fmt::format("Feature Count Changed: Previous: {} New: {}", currentFeatureCount, count);
  m_MessageHandler.sendInfoMessage(message);

  // Cell IDs already use the shared compaction map. Skip another cell pass and compact only the feature-level arrays.
  Result<> removeResult = nx::core::RemoveInactiveObjects(m_DataStructure, cellFeatureGroupPath, activeObjects, featureIdsStoreRef, currentFeatureCount, m_MessageHandler, m_ShouldCancel,
                                                          /*cellFeatureIdsRenumbered=*/true);
  if(removeResult.invalid())
  {
    return removeResult;
  }
  // RemoveInactiveObjects reports a cancelled compaction as success. No work follows this
  // call, so a cancelled and a completed run both leave through the empty valid Result below.

  return {};
}

Result<> RequireMinimumSizeFeatures::assignBadVoxels(const SizeVec3Type& dimensions)
{
  return FillBadVoxels(m_DataStructure, m_InputValues->feature_ids_path, dimensions, {}, std::nullopt, m_MessageHandler, m_ShouldCancel);
}

Result<std::vector<bool>> RequireMinimumSizeFeatures::removeSmallFeatures(Int32AbstractDataStoreType& featureIdsStoreRef, const Int32AbstractDataStoreType& featureNumCellsStoreRef,
                                                                          const Int32AbstractDataStoreType* featurePhases, int32 phaseNumber, bool applyToSinglePhase, int64 minAllowedFeatureSize,
                                                                          Error& errorReturn)
{
  const IFilter::MessageHandler& messageHandler = m_MessageHandler;
  messageHandler.sendInfoMessage(fmt::format("Removing small features...."));

  usize totalPoints = RequireTupleCount(featureIdsStoreRef.getNumberOfTuples());

  bool good = false;

  usize totalFeatures = RequireTupleCount(featureNumCellsStoreRef.getNumberOfTuples());

  std::vector<bool> activeObjects(totalFeatures, true);

  for(usize i = 1; i < totalFeatures; i++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    if(!applyToSinglePhase)
    {
      if(featureNumCellsStoreRef.getValue(i) >= minAllowedFeatureSize)
      {
        good = true;
      }
      else
      {
        activeObjects[i] = false;
      }
    }
    else
    {
      if(featureNumCellsStoreRef.getValue(i) >= minAllowedFeatureSize || featurePhases->getValue(i) != phaseNumber)
      {
        good = true;
      }
      else
      {
        activeObjects[i] = false;
      }
    }
  }
  if(!good)
  {
    errorReturn = Error{.code = -1, .message = "The minimum size is larger than the largest Feature.  All Features would be removed"};
    return {std::move(activeObjects)};
  }

  // Use the same stable mapping that later compacts feature arrays.
  const FeatureRenumbering renumbering = ComputeFeatureRenumbering(activeObjects);
  const std::vector<size_t>& newNames = renumbering.new_names;

  // Fuse marking and renumbering because both operations require the same cell read. Write only chunks that change.
  auto featureIdBuf = std::make_unique<int32[]>(k_ChunkTuples);
  for(usize offset = 0; offset < totalPoints; offset += k_ChunkTuples)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    const usize count = std::min(k_ChunkTuples, totalPoints - offset);
    Result<> ioResult = featureIdsStoreRef.copyIntoBuffer(offset, nonstd::span<int32>(featureIdBuf.get(), count));
    if(ioResult.invalid())
    {
      return ConvertInvalidResult<std::vector<bool>>(std::move(ioResult));
    }

    bool modified = false;
    for(usize i = 0; i < count; i++)
    {
      const int32 oldId = featureIdBuf[i];
      // operator()() validated that each nonnegative ID indexes activeObjects.
      const int32 newId = (oldId >= 0 && activeObjects[oldId]) ? static_cast<int32>(newNames[oldId]) : -1;
      if(newId != oldId)
      {
        featureIdBuf[i] = newId;
        modified = true;
      }
    }
    if(modified)
    {
      ioResult = featureIdsStoreRef.copyFromBuffer(offset, nonstd::span<const int32>(featureIdBuf.get(), count));
      if(ioResult.invalid())
      {
        return ConvertInvalidResult<std::vector<bool>>(std::move(ioResult));
      }
    }
  }
  return {std::move(activeObjects)};
}
