#include "ImportH5ObjectPathsAction.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/StringLiteralFormatting.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/BaseGroup.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataObject.hpp"
#include "simplnx/DataStructure/EmptyDataStore.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"
#include "simplnx/DataStructure/Geometry/IGridGeometry.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry0D.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry1D.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry2D.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry3D.hpp"
#include "simplnx/DataStructure/Geometry/RectGridGeom.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/DataStructure/INeighborList.hpp"
#include "simplnx/DataStructure/IO/HDF5/RectGridGeomIO.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Utilities/ArrayCreationUtilities.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/Parsing/DREAM3D/Dream3dIO.hpp"
#include "simplnx/Utilities/Parsing/DREAM3D/Dream3dIOInternal.hpp"
#include "simplnx/Utilities/Parsing/DREAM3D/Dream3dPreflightCache.hpp"
#include "simplnx/Utilities/StoreCopyUtilities.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstdio>

#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <set>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

using namespace nx::core;
namespace fs = std::filesystem;

namespace
{
/**
 * @struct PlacementPlan
 * @brief Records each selected path's source owner and reserved destination ID.
 */
struct PlacementPlan
{
  DataPath path;
  std::shared_ptr<DataObject> source_ptr;
  DataObject::IdType source_id = 0;
  DataObject::IdType assigned_id = 0;
  bool extra_placement = false;
};

/**
 * @struct PlacementPathLess
 * @brief Orders path components so all descendants of one path form a contiguous range.
 */
struct PlacementPathLess
{
  bool operator()(const DataPath& left, const DataPath& right) const
  {
    const auto commonLength = std::min(left.getLength(), right.getLength());
    for(usize component = 0; component < commonLength; ++component)
    {
      if(left[component] != right[component])
      {
        return left[component] < right[component];
      }
    }
    return left.getLength() < right.getLength();
  }
};

bool IsStrictDescendant(const DataPath& candidate, const DataPath& parent)
{
  if(candidate.getLength() <= parent.getLength())
  {
    return false;
  }
  for(usize component = 0; component < parent.getLength(); ++component)
  {
    if(candidate[component] != parent[component])
    {
      return false;
    }
  }
  return true;
}

/**
 * @class GeometryReferenceRemapper
 * @brief Maps geometry references through selected placement paths without reading array values.
 *
 * The finalized placement vector must outlive this index and remain unchanged.
 */
class GeometryReferenceRemapper
{
public:
  /**
   * @brief Indexes the complete selection after all placement IDs are assigned.
   * @param placements Supplies stable entries that must outlive this index.
   */
  explicit GeometryReferenceRemapper(const std::vector<PlacementPlan>& placements)
  {
    m_PlacementsBySourceId.reserve(placements.size());
    for(const auto& placement : placements)
    {
      m_PlacementsByPath.emplace(placement.path, &placement);
      m_PlacementsBySourceId[placement.source_id].push_back(&placement);
    }
    for(auto& sourceEntry : m_PlacementsBySourceId)
    {
      auto& candidates = sourceEntry.second;
      std::ranges::sort(candidates, PlacementPathLess{}, &PlacementPlan::path);
    }
  }

  ~GeometryReferenceRemapper() noexcept = default;

  GeometryReferenceRemapper(const GeometryReferenceRemapper&) = delete;
  GeometryReferenceRemapper(GeometryReferenceRemapper&&) = delete;
  GeometryReferenceRemapper& operator=(const GeometryReferenceRemapper&) = delete;
  GeometryReferenceRemapper& operator=(GeometryReferenceRemapper&&) = delete;

  /**
   * @brief Selects a local dependency without changing the external or ambiguous-reference policy.
   * @param geometryPath Identifies the exact geometry placement.
   * @param sourceId Supplies a retained reference after source-wide ID reassignment.
   * @return The direct-child or unique descendant ID, or the unchanged reference when neither rule selects a target.
   */
  DataObject::OptionalIdType mapReference(const DataPath& geometryPath, DataObject::OptionalIdType sourceId) const
  {
    if(!sourceId.has_value())
    {
      return sourceId;
    }
    const auto candidates = m_PlacementsBySourceId.find(*sourceId);
    if(candidates == m_PlacementsBySourceId.end())
    {
      return sourceId;
    }
    const auto direct = m_PlacementsByPath.find(geometryPath.createChildPath(candidates->second.front()->source_ptr->getName()));
    if(direct != m_PlacementsByPath.end() && direct->second->source_id == *sourceId)
    {
      return direct->second->assigned_id;
    }
    const auto& sourcePlacements = candidates->second;
    auto first = std::ranges::lower_bound(sourcePlacements, geometryPath, PlacementPathLess{}, &PlacementPlan::path);
    if(first != sourcePlacements.end() && (*first)->path == geometryPath)
    {
      ++first;
    }
    if(first == sourcePlacements.end() || !IsStrictDescendant((*first)->path, geometryPath))
    {
      // A selected external target can be shared when this geometry has no selected local copy.
      return sourceId;
    }
    // Component ordering keeps descendants contiguous, so two candidates establish ambiguity without a scan.
    const auto second = std::next(first);
    if(second != sourcePlacements.end() && IsStrictDescendant((*second)->path, geometryPath))
    {
      // An ID does not identify a preferred alias. Keep the canonical reference when local paths are ambiguous.
      return sourceId;
    }
    return (*first)->assigned_id;
  }

private:
  std::map<DataPath, const PlacementPlan*, PlacementPathLess> m_PlacementsByPath;
  std::unordered_map<DataObject::IdType, std::vector<const PlacementPlan*>> m_PlacementsBySourceId;
};

/**
 * @struct PlanImportedArrayStoreFunctor
 * @brief Replaces an imported array store with a resolver-planned placeholder.
 */
struct PlanImportedArrayStoreFunctor
{
  /**
   * @brief Resolves and installs one imported array's storage plan.
   * @tparam T Specifies the array value type.
   * @param destination Provides the resolver and the context it judges.
   * @param targetPath Identifies where the array will live.
   * @param dataArray Receives the planned store.
   * @param allowPopulated Permits only eager values from the legacy Statistics contract.
   * @return Resolution or store-replacement failures.
   *
   * All selected shells are present before policy runs. Ordinary arrays remain placeholders; legacy Statistics values receive an independent selected-format copy.
   */
  template <typename T>
  Result<> operator()(DataStructure& destination, const DataPath& targetPath, IDataArray* dataArray, bool allowPopulated) const
  {
    auto* typedArrayPtr = dynamic_cast<DataArray<T>*>(dataArray);
    if(typedArrayPtr == nullptr || typedArrayPtr->getIDataStore() == nullptr)
    {
      return MakeErrorResult(-6207, fmt::format("Cannot plan imported numeric array '{}': its typed array or store is unavailable.", targetPath.toString()));
    }
    const IDataStore* sourceStorePtr = typedArrayPtr->getIDataStore();
    if(sourceStorePtr->getStoreType() != IDataStore::StoreType::Empty && !allowPopulated)
    {
      return MakeErrorResult(-6208, fmt::format("Cannot plan imported numeric array '{}': ordinary source values were materialized before destination planning.", targetPath.toString()));
    }

    Result<std::string> formatResult;
    try
    {
      const uint64 logicalBytes = CalculateStoreCopyBytes(typedArrayPtr->getTupleShape().copyDimensions(), typedArrayPtr->getComponentShape(), sizeof(T));
      formatResult = ResolveNumericStorageFormat(destination, targetPath, GetDataType<T>(), logicalBytes, "");
    } catch(const std::bad_alloc&)
    {
      throw;
    } catch(const std::exception& error)
    {
      return MakeErrorResult(-6207, fmt::format("Cannot size imported numeric array '{}': {}", targetPath.toString(), error.what()));
    }
    if(formatResult.invalid())
    {
      return ConvertResult(std::move(formatResult));
    }
    const std::string selectedFormat = formatResult.value();
    auto warnings = std::move(formatResult.warnings());

    Result<> replaceResult;
    if(sourceStorePtr->getStoreType() == IDataStore::StoreType::Empty)
    {
      auto plannedResult = EmptyDataStore<T>::Create(typedArrayPtr->getTupleShape().copyDimensions(), typedArrayPtr->getComponentShape(), selectedFormat);
      if(plannedResult.invalid())
      {
        auto result = ConvertResult(std::move(plannedResult));
        result.warnings().insert(result.warnings().begin(), std::make_move_iterator(warnings.begin()), std::make_move_iterator(warnings.end()));
        return result;
      }
      warnings.insert(warnings.end(), std::make_move_iterator(plannedResult.warnings().begin()), std::make_move_iterator(plannedResult.warnings().end()));
      replaceResult = typedArrayPtr->setDataStore(std::shared_ptr<EmptyDataStore<T>>(std::move(plannedResult.value())));
    }
    else
    {
      try
      {
        std::shared_ptr<IDataStore> freshBase(sourceStorePtr->deepCopy(selectedFormat));
        auto freshStore = std::dynamic_pointer_cast<AbstractDataStore<T>>(freshBase);
        if(freshStore == nullptr)
        {
          throw std::runtime_error("the selected factory returned an incompatible numeric store");
        }
        replaceResult = typedArrayPtr->setDataStore(std::move(freshStore));
      } catch(const std::bad_alloc&)
      {
        throw;
      } catch(const std::exception& error)
      {
        auto result = MakeErrorResult(
            -6208, fmt::format("Cannot copy imported numeric array '{}' into selected format '{}': {}", targetPath.toString(), selectedFormat.empty() ? "in-memory" : selectedFormat, error.what()));
        result.warnings() = std::move(warnings);
        return result;
      }
    }
    replaceResult.warnings().insert(replaceResult.warnings().begin(), std::make_move_iterator(warnings.begin()), std::make_move_iterator(warnings.end()));
    return replaceResult;
  }
};

Result<> ApplyPreflightStoragePlan(DataStructure& dataStructure, const DataPath& targetPath, IDataArray& dataArray, bool allowPopulated)
{
  return ExecuteDataFunction(PlanImportedArrayStoreFunctor{}, dataArray.getDataType(), dataStructure, targetPath, &dataArray, allowPopulated);
}

/**
 * @brief Applies one ID transformation to every serialized geometry reference.
 * @tparam Transform Maps an optional source ID to its retained or replacement ID.
 * @param geometry Receives the transformed references.
 * @param transform Preserves, clears, or replaces each reference without reading array values.
 */
template <typename Transform>
void TransformGeometryReferences(IGeometry& geometry, const Transform& transform)
{
  geometry.setElementSizesId(transform(geometry.getElementSizesId()));
  if(auto* gridPtr = dynamic_cast<IGridGeometry*>(&geometry); gridPtr != nullptr)
  {
    gridPtr->setCellData(transform(gridPtr->getCellDataId()));
  }
  if(auto* nodePtr = dynamic_cast<INodeGeometry0D*>(&geometry); nodePtr != nullptr)
  {
    nodePtr->setVertexListId(transform(nodePtr->getVertexListId()));
    nodePtr->setVertexDataId(transform(nodePtr->getVertexAttributeMatrixId()));
  }
  if(auto* nodePtr = dynamic_cast<INodeGeometry1D*>(&geometry); nodePtr != nullptr)
  {
    nodePtr->setEdgeListId(transform(nodePtr->getEdgeListId()));
    nodePtr->setEdgeDataId(transform(nodePtr->getEdgeAttributeMatrixId()));
    nodePtr->setElementContainingVertId(transform(nodePtr->getElementContainingVertId()));
    nodePtr->setElementNeighborsId(transform(nodePtr->getElementNeighborsId()));
    nodePtr->setElementCentroidsId(transform(nodePtr->getElementCentroidsId()));
  }
  if(auto* nodePtr = dynamic_cast<INodeGeometry2D*>(&geometry); nodePtr != nullptr)
  {
    nodePtr->setFaceListId(transform(nodePtr->getFaceListId()));
    nodePtr->setFaceDataId(transform(nodePtr->getFaceAttributeMatrixId()));
    nodePtr->setUnsharedEdgesId(transform(nodePtr->getUnsharedEdgesId()));
  }
  if(auto* nodePtr = dynamic_cast<INodeGeometry3D*>(&geometry); nodePtr != nullptr)
  {
    nodePtr->setPolyhedronListId(transform(nodePtr->getPolyhedronListId()));
    nodePtr->setPolyhedraDataId(transform(nodePtr->getPolyhedraAttributeMatrixId()));
    nodePtr->setUnsharedFacedId(transform(nodePtr->getUnsharedFacesId()));
  }
  if(auto* rectGridPtr = dynamic_cast<RectGridGeom*>(&geometry); rectGridPtr != nullptr)
  {
    // Remap the stored references. Execute validates bounds after materialization.
    rectGridPtr->setXBoundsId(transform(rectGridPtr->getXBoundsId()));
    rectGridPtr->setYBoundsId(transform(rectGridPtr->getYBoundsId()));
    rectGridPtr->setZBoundsId(transform(rectGridPtr->getZBoundsId()));
  }
}

/**
 * @brief Clears geometry references to objects outside the exact import selection.
 * @param sourceStructure Owns the imported object copies.
 * @param paths Specifies the objects that the action inserts.
 *
 * Metadata and selected loaders can retain unselected objects. Their IDs must not survive renumbering as geometry references.
 */
void ClearExcludedGeometryReferences(DataStructure& sourceStructure, const std::vector<DataPath>& paths)
{
  std::unordered_set<DataObject::IdType> selectedIds;
  selectedIds.reserve(paths.size());
  for(const auto& path : paths)
  {
    if(const auto* objectPtr = sourceStructure.getData(path); objectPtr != nullptr)
    {
      selectedIds.insert(objectPtr->getId());
    }
  }

  const auto selectedReference = [&selectedIds](DataObject::OptionalIdType id) { return id.has_value() && selectedIds.find(*id) == selectedIds.end() ? DataObject::OptionalIdType{} : id; };
  for(const auto& path : paths)
  {
    auto* geometryPtr = sourceStructure.getDataAs<IGeometry>(path);
    if(geometryPtr == nullptr)
    {
      continue;
    }
    TransformGeometryReferences(*geometryPtr, selectedReference);
  }
}
} // namespace

namespace nx::core
{
struct ImportH5ObjectPathsAction::TestState
{
  TestState() = default;
  ~TestState() noexcept = default;
  TestState(const TestState&) = delete;
  TestState(TestState&&) = delete;
  TestState& operator=(const TestState&) = delete;
  TestState& operator=(TestState&&) = delete;

#if defined(SIMPLNX_BUILD_TESTS) && SIMPLNX_BUILD_TESTS
  DataStructure::ImportPublicationTestControl control;
#endif
};

ImportH5ObjectPathsAction::ImportH5ObjectPathsAction(fs::path importFile, PathsType paths, bool useDefaultGeometryValues)
: IDataCreationAction(DataPath{})
, m_H5FilePath(std::move(importFile))
, m_Paths(std::move(paths))
, m_UseDefaultGeometryValues(useDefaultGeometryValues)
{
  std::ranges::sort(m_Paths, [](const DataPath& a, const DataPath& b) { return a.getLength() < b.getLength(); });
}

ImportH5ObjectPathsAction::~ImportH5ObjectPathsAction() noexcept = default;

Result<> ImportH5ObjectPathsAction::apply(DataStructure& dataStructure, Mode mode) const
{
  auto metadata = dream3d::Dream3dPreflightCache::Instance().fetchSelectableMetadata(m_H5FilePath);
  if(metadata.invalid())
  {
    return ConvertResult(std::move(metadata));
  }
  const bool legacy = metadata.value().file_version == dream3d::k_LegacyFileVersion;
  auto validation = metadata.value().applyImageMetadata(m_H5FilePath, m_Paths, m_UseDefaultGeometryValues);
  DataStructure sourceStructure = std::move(metadata.value().data_structure);
  Result<> importResult = MergeResults(ConvertResult(std::move(metadata)), std::move(validation));
  if(importResult.invalid() || m_Paths.empty())
  {
    return importResult;
  }
  std::set<DataPath> selectedPaths;
  for(const auto& path : m_Paths)
  {
    if(dataStructure.containsData(path))
    {
      return MergeResults(std::move(importResult), MakeErrorResult(-6203, fmt::format("Cannot import '{}' from '{}': the destination path already exists. Rename it or exclude this path.",
                                                                                      path.toString(), m_H5FilePath.string())));
    }
    if(sourceStructure.containsData(path) && !selectedPaths.insert(path).second)
    {
      return MergeResults(std::move(importResult),
                          MakeErrorResult(-6203, fmt::format("Cannot import '{}' from '{}': the same path is selected more than once.", path.toString(), m_H5FilePath.string())));
    }
  }
  if(selectedPaths.empty())
  {
    return importResult;
  }
  ClearExcludedGeometryReferences(sourceStructure, m_Paths);
  const DataStructure::ImportPublicationCheckpoint checkpoint(dataStructure);
  const auto savedNextId = checkpoint.nextId();
  const auto startId = std::max(savedNextId, DataObject::IdType{1});
  constexpr auto k_MaximumId = std::numeric_limits<DataObject::IdType>::max();
  const auto sourceCount = sourceStructure.getLiveObjectCount();
  if(sourceCount > k_MaximumId - startId)
  {
    return MergeResults(std::move(importResult), MakeErrorResult(-6213, fmt::format("Cannot import '{}': source identifiers starting at {} exceed the maximum next identifier {}.",
                                                                                    m_H5FilePath.string(), startId, k_MaximumId)));
  }
  DataObject::IdType extraPlacementCount = 0;
  std::unordered_set<const DataObject*> countedSources;
  for(const auto& path : selectedPaths)
  {
    const auto* objectPtr = sourceStructure.getData(path);
    if(objectPtr == nullptr)
    {
      continue;
    }
    if(!countedSources.insert(objectPtr).second)
    {
      if(extraPlacementCount == k_MaximumId - startId - sourceCount)
      {
        return MergeResults(
            std::move(importResult),
            MakeErrorResult(-6213, fmt::format("Cannot import '{}': additional placement count {} does not fit after {} source identifiers starting at {} (maximum next identifier {}).",
                                               m_H5FilePath.string(), extraPlacementCount + 1, sourceCount, startId, k_MaximumId)));
      }
      ++extraPlacementCount;
    }
  }
  sourceStructure.resetIds(startId);
  const auto sourceNextId = sourceStructure.getNextId();

  std::vector<PlacementPlan> placements;
  placements.reserve(selectedPaths.size());
  {
    const auto occupiedIds = dataStructure.getOccupiedObjectIds();

    auto sortedPaths = m_Paths;
    std::ranges::sort(sortedPaths, [](const DataPath& a, const DataPath& b) { return a.getLength() < b.getLength(); });
    std::unordered_set<const DataObject*> plannedSources;
    std::set<DataObject::IdType> assignedIds;
    auto nextCloneId = sourceNextId;
    // Extra copies use IDs beyond every source object, including source objects staged later or omitted from this selection.
    for(const auto& path : sortedPaths)
    {
      auto sourceObject = sourceStructure.getSharedData(path);
      if(sourceObject == nullptr)
      {
        continue;
      }
      const auto sourceId = sourceObject->getId();
      if(sourceStructure.getData(path) != sourceObject.get())
      {
        return MergeResults(std::move(importResult), MakeErrorResult(-6213, fmt::format("Cannot import '{}' from '{}': its source path and identifier {} do not name the same object.", path.toString(),
                                                                                        m_H5FilePath.string(), sourceId)));
      }
      if(sourceId < startId || sourceId >= sourceNextId || sourceId == k_MaximumId || occupiedIds.contains(sourceId))
      {
        return MergeResults(std::move(importResult),
                            MakeErrorResult(-6213, fmt::format("Cannot import '{}' from '{}': source identifier {} conflicts with the destination or its checked source range.", path.toString(),
                                                               m_H5FilePath.string(), sourceId)));
      }
      const bool extraPlacement = !plannedSources.insert(sourceObject.get()).second;
      auto assignedId = sourceId;
      if(extraPlacement)
      {
        if(nextCloneId == k_MaximumId)
        {
          return MergeResults(std::move(importResult), MakeErrorResult(-6213, fmt::format("Cannot copy placement '{}' from '{}': identifier {} leaves no representable next identifier.",
                                                                                          path.toString(), m_H5FilePath.string(), nextCloneId)));
        }
        assignedId = nextCloneId++;
      }
      if(occupiedIds.contains(assignedId) || !assignedIds.insert(assignedId).second)
      {
        return MergeResults(std::move(importResult), MakeErrorResult(-6213, fmt::format("Cannot import '{}' from '{}': identifier {} conflicts with an existing or selected object.", path.toString(),
                                                                                        m_H5FilePath.string(), assignedId)));
      }
      placements.push_back({.path = path, .source_ptr = std::move(sourceObject), .source_id = sourceId, .assigned_id = assignedId, .extra_placement = extraPlacement});
    }
  }

  const GeometryReferenceRemapper referenceRemapper(placements);

  DataStructure preparedStructure = dataStructure;
  if(extraPlacementCount != 0)
  {
    preparedStructure.setNextId(sourceNextId);
  }
  std::unordered_map<const DataObject*, std::shared_ptr<DataObject>> firstStagedCopies;
  std::vector<DataPath> preparedPaths;
  preparedPaths.reserve(placements.size());
  for(const auto& placement : placements)
  {
    const auto& path = placement.path;
    if(preparedStructure.containsData(path))
    {
      return MergeResults(std::move(importResult), MakeErrorResult(-6203, fmt::format("Cannot import '{}' from '{}': the destination path already exists. Rename it or exclude this path.",
                                                                                      path.toString(), m_H5FilePath.string())));
    }
    auto* collisionPtr = preparedStructure.getData(placement.source_id);
    if(placement.extra_placement)
    {
      const auto first = firstStagedCopies.find(placement.source_ptr.get());
      if(first == firstStagedCopies.end() || collisionPtr != first->second.get() || first->second->getId() != placement.source_id || preparedStructure.getNextId() != placement.assigned_id)
      {
        return MergeResults(std::move(importResult),
                            MakeErrorResult(-6213, fmt::format("Cannot stage alias '{}' from '{}': source identifier {} or prepared next identifier {} does not match planned clone {}.",
                                                               path.toString(), m_H5FilePath.string(), placement.source_id, preparedStructure.getNextId(), placement.assigned_id)));
      }
    }
    else if(collisionPtr != nullptr)
    {
      return MergeResults(std::move(importResult), MakeErrorResult(-6213, fmt::format("Cannot stage '{}' from '{}': source identifier {} already belongs to another prepared object.", path.toString(),
                                                                                      m_H5FilePath.string(), placement.source_id)));
    }
    auto shell = DataStructure::MakeImportPublicationCopy(*placement.source_ptr);
    if(shell == nullptr)
    {
      return MergeResults(std::move(importResult), MakeErrorResult(-6202, fmt::format("Cannot prepare an independent copy of '{}' from '{}'.", path.toString(), m_H5FilePath.string())));
    }
    if(shell->getId() != placement.source_id || shell.get() == collisionPtr)
    {
      return MergeResults(std::move(importResult),
                          MakeErrorResult(-6213, fmt::format("Cannot stage '{}' from '{}': detached copy identifier {} must equal source identifier {} and its owner must be independent.",
                                                             path.toString(), m_H5FilePath.string(), shell->getId(), placement.source_id)));
    }
    if(auto* geometryPtr = dynamic_cast<IGeometry*>(shell.get()); geometryPtr != nullptr)
    {
      TransformGeometryReferences(*geometryPtr, [&](DataObject::OptionalIdType referenceId) { return referenceRemapper.mapReference(path, referenceId); });
    }
    // Only an exact known first copy can trigger insert's one-ID assignment in this unpublished structure.
    if(!preparedStructure.insert(shell, path.getParent()))
    {
      return MergeResults(std::move(importResult), MakeErrorResult(-6202, fmt::format("Cannot stage '{}' from '{}': parent '{}' is missing or rejects the object.", path.toString(),
                                                                                      m_H5FilePath.string(), path.getParent().toString())));
    }
    if(shell->getId() != placement.assigned_id || preparedStructure.getData(path) != shell.get() || preparedStructure.getData(placement.assigned_id) != shell.get())
    {
      return MergeResults(std::move(importResult), MakeErrorResult(-6213, fmt::format("Cannot stage '{}' from '{}': assigned identifier {} or its lookups do not match planned identifier {}.",
                                                                                      path.toString(), m_H5FilePath.string(), shell->getId(), placement.assigned_id)));
    }
    if(!placement.extra_placement)
    {
      firstStagedCopies.emplace(placement.source_ptr.get(), shell);
    }
    preparedPaths.push_back(path);
  }

  std::vector<DataPath> importedLeafPaths;
  importedLeafPaths.reserve(preparedPaths.size());
  // Policy sees all selected shells and the original destination context before ordinary values are read.
  for(const auto& path : preparedPaths)
  {
    auto* objectPtr = preparedStructure.getData(path);
    if(auto* arrayPtr = dynamic_cast<IDataArray*>(objectPtr); arrayPtr != nullptr)
    {
      const bool eagerStatistics = legacy && path.getLength() >= 2 && path[1] == "Statistics";
      auto planResult = ApplyPreflightStoragePlan(preparedStructure, path, *arrayPtr, eagerStatistics);
      if(planResult.invalid())
      {
        return MergeResults(std::move(importResult), std::move(planResult));
      }
      auto& warnings = planResult.warnings();
      importResult.warnings().insert(importResult.warnings().end(), std::make_move_iterator(warnings.begin()), std::make_move_iterator(warnings.end()));
      importedLeafPaths.push_back(path);
    }
    else if(dynamic_cast<INeighborList*>(objectPtr) != nullptr || dynamic_cast<StringArray*>(objectPtr) != nullptr)
    {
      importedLeafPaths.push_back(path);
    }
  }
  if(mode == Mode::Execute && !importedLeafPaths.empty())
  {
    auto fileReader = hdf5::H5FileIO::ReadFile(m_H5FilePath);
    if(!fileReader.isValid())
    {
      return MergeResults(std::move(importResult), MakeErrorResult(-6206, fmt::format("Cannot open '{}' to materialize the selected import.", m_H5FilePath.string())));
    }
    importResult = MergeResults(std::move(importResult), dream3d::detail::MaterializeImportedPaths(preparedStructure, fileReader, importedLeafPaths));
    if(importResult.invalid())
    {
      return importResult;
    }
  }

  importResult = MergeResults(std::move(importResult), hdf5::RectGridGeomIO::ValidateImportedBounds(preparedStructure, m_H5FilePath, preparedPaths));
  if(importResult.invalid())
  {
    return importResult;
  }

#if defined(SIMPLNX_BUILD_TESTS) && SIMPLNX_BUILD_TESTS
  auto publicationResult = m_TestState == nullptr ? dataStructure.publishImportedObjects(preparedStructure, preparedPaths, m_H5FilePath, checkpoint) :
                                                    m_TestState->control.publish(dataStructure, preparedStructure, preparedPaths, m_H5FilePath, checkpoint);
#else
  auto publicationResult = dataStructure.publishImportedObjects(preparedStructure, preparedPaths, m_H5FilePath, checkpoint);
#endif
  // Publication produces no warnings. Transfer prior warnings without allocating after destination mutation.
  publicationResult.warnings().swap(importResult.warnings());
  return publicationResult;
}

#if defined(SIMPLNX_BUILD_TESTS) && SIMPLNX_BUILD_TESTS
void ImportH5ObjectPathsAction::setPublicationFaultForTesting(PublicationFaultType fault, bool refuseCleanup) const
{
  m_TestState = std::make_shared<TestState>();
  m_TestState->control.setFault(fault, refuseCleanup);
}

bool ImportH5ObjectPathsAction::publicationFaultConsumedForTesting() const
{
  return m_TestState != nullptr && m_TestState->control.publicationFaultConsumed();
}

bool ImportH5ObjectPathsAction::cleanupFaultConsumedForTesting() const
{
  return m_TestState != nullptr && m_TestState->control.cleanupFaultConsumed();
}

std::shared_ptr<DataObject> ImportH5ObjectPathsAction::retainedOwnerForTesting() const
{
  return m_TestState == nullptr ? nullptr : m_TestState->control.retainedOwner();
}

Result<> ImportH5ObjectPathsAction::cleanupFailedImportForTesting(DataStructure& destination) const
{
  if(m_TestState == nullptr)
  {
    return MakeErrorResult(-6215, "The selected import has no retained rollback records for this destination.");
  }
  return m_TestState->control.cleanup(destination);
}

#endif

IDataAction::UniquePointerType ImportH5ObjectPathsAction::clone() const
{
  return std::make_unique<ImportH5ObjectPathsAction>(m_H5FilePath, m_Paths, m_UseDefaultGeometryValues);
}

std::vector<DataPath> ImportH5ObjectPathsAction::getAllCreatedPaths() const
{
  return m_Paths;
}

} // namespace nx::core
