#include "DataGroupUtilities.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/BaseGroup.hpp"
#include "simplnx/Filter/Actions/CopyDataObjectExcludingAction.hpp"

#include <algorithm>

#include <nonstd/span.hpp>

#include <memory>

namespace nx::core
{
namespace
{
/**
 * @brief Reported when the requested feature group does not exist in the DataStructure.
 */
constexpr int32 k_MissingFeatureGroupError = -46000;

/**
 * @brief Reported when the supplied active-flag count does not match the feature tuple count.
 */
constexpr int32 k_FeatureTupleCountMismatchError = -46001;

/**
 * @brief Reported when a child path does not start with the prefix it is moved from.
 */
constexpr int32 k_ChildPathOutsidePrefixError = -46002;

bool PathContainsObject(const DataStructure& dataStructure, DataPath path, DataObject::IdType id)
{
  for(; !path.empty(); path = path.getParent())
  {
    if(dataStructure.getId(path) == id)
    {
      return true;
    }
  }
  return false;
}

void AppendCopiedChildPaths(const BaseGroup& source, const DataPath& destination, std::optional<DataObject::IdType> excludedId, std::vector<DataPath>& createdPaths)
{
  for(const auto& [id, child] : source)
  {
    if(child->getId() == excludedId)
    {
      continue;
    }
    auto childPath = destination.createChildPath(child->getName());
    createdPaths.push_back(childPath);
    if(const auto* groupPtr = dynamic_cast<const BaseGroup*>(child.get()); groupPtr != nullptr)
    {
      AppendCopiedChildPaths(*groupPtr, childPath, excludedId, createdPaths);
    }
  }
}
} // namespace

void AppendCopyDataObjectAction(const DataStructure& dataStructure, OutputActions& actions, const DataPath& source, const DataPath& destination, const DataPath& excludedPath)
{
  const auto excludedId = excludedPath.empty() ? std::nullopt : dataStructure.getId(excludedPath);
  if(excludedId.has_value() && PathContainsObject(dataStructure, source, *excludedId))
  {
    return;
  }
  std::vector<DataPath> createdPaths = {destination};
  if(const auto* groupPtr = dataStructure.getDataAs<BaseGroup>(source); groupPtr != nullptr)
  {
    AppendCopiedChildPaths(*groupPtr, destination, excludedId, createdPaths);
    if(excludedId.has_value())
    {
      actions.appendAction(std::make_unique<CopyDataObjectExcludingAction>(source, destination, createdPaths, excludedPath));
      return;
    }
  }
  actions.appendAction(std::make_unique<CopyDataObjectAction>(source, destination, createdPaths));
}

FeatureRenumbering ComputeFeatureRenumbering(const std::vector<bool>& activeObjects)
{
  FeatureRenumbering result;
  result.new_names.assign(activeObjects.size(), 0);
  result.keep_list.reserve(activeObjects.size());

  size_t goodCount = 1;
  for(size_t i = 1; i < activeObjects.size(); i++)
  {
    if(activeObjects[i])
    {
      result.new_names[i] = goodCount;
      goodCount++;
      result.keep_list.push_back(i);
    }
    else
    {
      result.new_names[i] = 0;
      result.any_removed = true;
    }
  }
  return result;
}

Result<> RemoveInactiveObjects(DataStructure& dataStructure, const DataPath& featureDataGroupPath, const std::vector<bool>& activeObjects, Int32AbstractDataStoreType& cellFeatureIds,
                               size_t currentFeatureCount, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel, bool cellFeatureIdsRenumbered)
{
  const auto* featureLevelBaseGroupPtr = dataStructure.getDataAs<const BaseGroup>(featureDataGroupPath);

  if(nullptr == featureLevelBaseGroupPtr)
  {
    return MakeErrorResult(k_MissingFeatureGroupError, fmt::format("Feature group '{}' does not exist or is not a group that can hold feature-level arrays.", featureDataGroupPath.toString()));
  }
  const DataMap& featureDataMap = featureLevelBaseGroupPtr->getDataMap();

  // Only arrays with one tuple for each active flag contain feature-level data
  // that this operation can compact.
  std::vector<std::shared_ptr<IDataArray>> matchingDataArrayPtrs;

  for(const auto& entry : featureDataMap)
  {
    std::shared_ptr<DataObject> dataObject = entry.second;
    std::shared_ptr<IDataArray> dataArray = std::dynamic_pointer_cast<IDataArray>(dataObject);
    if(nullptr != dataArray)
    {
      auto count = ResolveTupleCount(dataArray->getNumberOfTuples(), dataArray->getName());
      if(count.invalid())
      {
        return ConvertResult(std::move(count));
      }
      if(count.value() == activeObjects.size())
      {
        matchingDataArrayPtrs.push_back(dataArray);
      }
    }
  }
  size_t totalTuples = currentFeatureCount;
  if(activeObjects.size() == totalTuples)
  {
    // Use one mapping for the feature arrays and the optional cell-ID pass.
    // A fused caller can apply this mapping before it calls this function.
    const FeatureRenumbering renumbering = ComputeFeatureRenumbering(activeObjects);
    const std::vector<size_t>& newNames = renumbering.new_names;
    const std::vector<size_t>& keepList = renumbering.keep_list;

    std::vector<usize> newShape = {keepList.size() + 1};
    if(renumbering.any_removed)
    {
      usize totalPoints = 0;
      if(!cellFeatureIdsRenumbered)
      {
        auto cellCount = ResolveTupleCount(cellFeatureIds.getNumberOfTuples(), "Cell Feature Ids");
        if(cellCount.invalid())
        {
          return ConvertResult(std::move(cellCount));
        }
        totalPoints = cellCount.value();
      }
      for(const auto& dataArray : matchingDataArrayPtrs)
      {
        if(shouldCancel)
        {
          return {};
        }
        // keepList is ascending. Each source is at or after its destination, so
        // forward in-place copies cannot overwrite an unread source tuple.
        size_t destIdx = 1;
        for(const auto& keepIdx : keepList)
        {
          dataArray->copyTuple(keepIdx, destIdx);
          destIdx++;
        }
        // The AttributeMatrix resize below resizes all child arrays together.
        // Keep this direct-resize alternative disabled to preserve group consistency.
        // dataArray->getIDataStore()->resizeTuples(newShape);
      }

      bool featureIdsChanged = false;
      if(!cellFeatureIdsRenumbered)
      {
        // Fixed-size bulk transfers avoid one disk-backed access for each cell.
        constexpr size_t k_ChunkSize = 65536;
        auto chunkBuf = std::make_unique<int32_t[]>(k_ChunkSize);
        for(size_t offset = 0; offset < totalPoints; offset += k_ChunkSize)
        {
          if(shouldCancel)
          {
            return {};
          }
          size_t count = std::min(k_ChunkSize, totalPoints - offset);
          auto readResult = cellFeatureIds.copyIntoBuffer(offset, nonstd::span<int32_t>(chunkBuf.get(), count));
          if(readResult.invalid())
          {
            return readResult;
          }
          bool chunkModified = false;
          for(size_t i = 0; i < count; i++)
          {
            if(chunkBuf[i] >= 0 && static_cast<size_t>(chunkBuf[i]) < newNames.size())
            {
              chunkBuf[i] = static_cast<int32_t>(newNames[chunkBuf[i]]);
              chunkModified = true;
            }
          }
          if(chunkModified)
          {
            auto writeResult = cellFeatureIds.copyFromBuffer(offset, nonstd::span<const int32_t>(chunkBuf.get(), count));
            if(writeResult.invalid())
            {
              return writeResult;
            }
            featureIdsChanged = true;
          }
        }
      }
      else
      {
        // An upstream cell-ID pass also invalidates feature neighbor lists.
        featureIdsChanged = true;
      }

      if(featureIdsChanged)
      {
        auto result = GetAllChildDataPaths(dataStructure, featureDataGroupPath, DataObject::Type::NeighborList);
        if(result.has_value())
        {
          std::vector<DataPath> neighborListDataPaths = result.value();
          for(const auto& neighborListDataPath : neighborListDataPaths)
          {
            messageHandler.sendInfoMessage(fmt::format("NeighborList '{}' will be removed from the DataStructure.", neighborListDataPath.toString()));
          }
        }
      }
    }

    // Resizing the attribute matrix applies the compacted shape to all children.
    auto* featureAttMatrixPtr = dataStructure.getDataAs<AttributeMatrix>(featureDataGroupPath);
    if(featureAttMatrixPtr != nullptr)
    {
      auto resizeResult = featureAttMatrixPtr->resizeTuples(newShape);
      if(resizeResult.invalid())
      {
        return resizeResult;
      }
    }
  }
  else
  {
    return MakeErrorResult(k_FeatureTupleCountMismatchError,
                           fmt::format("Feature group '{}' holds {} feature tuples, but {} active flags were supplied. The active-flag count must match the feature tuple count.",
                                       featureDataGroupPath.toString(), totalTuples, activeObjects.size()));
  }
  return {};
}

std::vector<std::shared_ptr<IDataArray>> GenerateDataArrayList(const DataStructure& dataStructure, const DataPath& dataArrayPath, const std::vector<DataPath>& ignoredDataPaths)
{
  std::vector<std::shared_ptr<IDataArray>> arrays;
  std::set<std::shared_ptr<IDataArray>> childArrays;
  DataPath parentPath = dataArrayPath.getParent();
  if(parentPath.empty())
  {
    for(const auto& [key, object] : dataStructure.getDataMap())
    {
      if(auto typePtr = std::dynamic_pointer_cast<IDataArray>(object); typePtr != nullptr)
      {
        childArrays.insert(typePtr);
      }
    }
  }
  else
  {
    const auto& parent = dataStructure.getDataRefAs<BaseGroup>(parentPath);
    childArrays = parent.findAllChildrenOfType<IDataArray>();
  }
  for(const auto& childArray : childArrays)
  {
    bool ignore = false;
    DataPath childArrayPath;
    for(const auto& childDataPath : childArray->getDataPaths())
    {
      if(parentPath == childDataPath.getParent())
      {
        childArrayPath = childDataPath;
      }
    }
    for(const auto& ignoredPath : ignoredDataPaths)
    {
      if(childArrayPath == ignoredPath)
      {
        ignore = true;
        break;
      }
    }
    if(!ignore)
    {
      arrays.push_back(childArray);
    }
  }
  return arrays;
}

std::optional<std::vector<DataPath>> GetAllChildDataPaths(const DataStructure& dataStructure, const DataPath& parentGroup, DataObject::Type dataObjectType,
                                                          const std::vector<DataPath>& ignoredDataPaths)
{
  std::vector<DataPath> childDataObjects;
  try
  {
    std::vector<std::string> childrenNames;
    if(parentGroup.empty())
    {
      childrenNames = dataStructure.getDataMap().getNames();
    }
    else
    {
      const auto* baseGroupPtr = dataStructure.getDataAs<BaseGroup>(parentGroup);
      if(baseGroupPtr == nullptr)
      {
        return {};
      }
      childrenNames = baseGroupPtr->getDataMap().getNames();
    }

    for(const auto& childName : childrenNames)
    {
      bool ignore = false;
      DataPath childPath = parentGroup.createChildPath(childName);
      for(const auto& ignoredPath : ignoredDataPaths)
      {
        if(childPath == ignoredPath)
        {
          ignore = true;
          break;
        }
      }
      const DataObject* dataObjectPtr = dataStructure.getData(childPath);
      if(dataObjectPtr != nullptr && !ignore && (dataObjectType == DataObject::Type::DataObject || dataObjectPtr->getDataObjectType() == dataObjectType))
      {
        childDataObjects.push_back(childPath);
      }
    }
  } catch(std::exception& e)
  {
    return {};
  }
  return {childDataObjects};
}

std::optional<std::vector<DataPath>> GetAllChildDataPaths(const DataStructure& dataStructure, const DataPath& parent)
{
  std::vector<DataPath> childDataObjects;
  const DataObject* dataObject1Ptr = dataStructure.getData(parent);
  if(dataObject1Ptr == nullptr || dataObject1Ptr->getDataObjectType() == DataObject::Type::DataArray || dataObject1Ptr->getDataObjectType() == DataObject::Type::DynamicListArray ||
     dataObject1Ptr->getDataObjectType() == DataObject::Type::NeighborList || dataObject1Ptr->getDataObjectType() == DataObject::Type::ScalarData ||
     dataObject1Ptr->getDataObjectType() == DataObject::Type::StringArray)
  {
    return {};
  }
  try
  {
    std::vector<std::string> childrenNames;
    if(parent.empty())
    {
      childrenNames = dataStructure.getDataMap().getNames();
    }
    else
    {
      childrenNames = dataStructure.getDataRefAs<BaseGroup>(parent).getDataMap().getNames();
    }

    for(const auto& childName : childrenNames)
    {
      DataPath childPath = parent.createChildPath(childName);
      childDataObjects.push_back(childPath);
    }
  } catch(std::exception& e)
  {
    return {};
  }
  return {childDataObjects};
}

std::optional<std::vector<DataPath>> GetAllChildArrayDataPaths(const DataStructure& dataStructure, const DataPath& parentGroup, const std::vector<DataPath>& ignoredDataPaths)
{
  return GetAllChildDataPathsOfType<IArray>(dataStructure, parentGroup, ignoredDataPaths);
}

std::optional<std::vector<DataPath>> GetAllChildDataPathsRecursive(const DataStructure& dataStructure, const DataPath& parentGroup, const std::vector<DataPath>& ignoredDataPaths)
{
  std::vector<DataPath> childDataObjects;
  try
  {
    std::vector<std::string> childrenNames;
    if(parentGroup.empty())
    {
      childrenNames = dataStructure.getDataMap().getNames();
    }
    else
    {
      const auto* parentPtr = dataStructure.getDataAs<BaseGroup>(parentGroup);
      if(parentPtr == nullptr)
      {
        return {};
      }
      childrenNames = parentPtr->getDataMap().getNames();
    }

    for(const auto& childName : childrenNames)
    {
      bool ignore = false;
      DataPath childPath = parentGroup.createChildPath(childName);
      for(const auto& ignoredPath : ignoredDataPaths)
      {
        if(childPath == ignoredPath)
        {
          ignore = true;
          break;
        }
      }
      if(!ignore)
      {
        childDataObjects.push_back(childPath);
        auto childPathChildren = GetAllChildDataPathsRecursive(dataStructure, childPath, ignoredDataPaths);
        if(childPathChildren.has_value())
        {
          childDataObjects.insert(childDataObjects.end(), childPathChildren.value().begin(), childPathChildren.value().end());
        }
      }
    }
  } catch(std::exception& e)
  {
    return {};
  }
  return {childDataObjects};
}

std::optional<std::vector<DataPath>> GetAllChildDataPathsRecursive(const DataStructure& dataStructure, const DataPath& parentGroup, DataObject::Type dataObjectType,
                                                                   const std::vector<DataPath>& ignoredDataPaths)
{
  std::vector<DataPath> childDataObjects;
  try
  {
    std::vector<std::string> childrenNames;
    if(parentGroup.empty())
    {
      childrenNames = dataStructure.getDataMap().getNames();
    }
    else
    {
      const auto* parentPtr = dataStructure.getDataAs<BaseGroup>(parentGroup);
      if(parentPtr == nullptr)
      {
        return {};
      }
      childrenNames = parentPtr->getDataMap().getNames();
    }

    for(const auto& childName : childrenNames)
    {
      bool ignore = false;
      DataPath childPath = parentGroup.createChildPath(childName);
      for(const auto& ignoredPath : ignoredDataPaths)
      {
        if(childPath == ignoredPath)
        {
          ignore = true;
          break;
        }
      }
      if(!ignore)
      {
        const DataObject* dataObjectPtr = dataStructure.getData(childPath);
        if(dataObjectPtr != nullptr && (dataObjectType == DataObject::Type::DataObject || dataObjectPtr->getDataObjectType() == dataObjectType))
        {
          childDataObjects.push_back(childPath);
        }
        auto childPathChildren = GetAllChildDataPathsRecursive(dataStructure, childPath, dataObjectType, ignoredDataPaths);
        if(childPathChildren.has_value())
        {
          childDataObjects.insert(childDataObjects.end(), childPathChildren.value().begin(), childPathChildren.value().end());
        }
      }
    }
  } catch(std::exception& e)
  {
    return {};
  }
  return {childDataObjects};
}

bool ContainsDataArrayName(const DataStructure& dataStructure, const DataPath& parentGroup, const std::string& arrayName)
{
  try
  {
    std::vector<std::string> childrenNames;
    if(parentGroup.empty())
    {
      childrenNames = dataStructure.getDataMap().getNames();
    }
    else
    {
      childrenNames = dataStructure.getDataRefAs<BaseGroup>(parentGroup).getDataMap().getNames();
    }

    for(const auto& childName : childrenNames)
    {
      DataPath childPath = parentGroup.createChildPath(childName);
      const DataObject* dataObjectPtr = dataStructure.getData(childPath);
      if(dynamic_cast<const IDataArray*>(dataObjectPtr) != nullptr && childName == arrayName)
      {
        return true;
      }
    }
  } catch(std::exception& e)
  {
    return false;
  }
  return false;
}

// -----------------------------------------------------------------------------
Result<DataPath> RebaseChildDataPath(const DataPath& path, const DataPath& oldPrefix, const DataPath& newPrefix)
{
  std::optional<DataPath> rebasedPath = path.rebase(oldPrefix, newPrefix);
  if(!rebasedPath.has_value())
  {
    return MakeErrorResult<DataPath>(k_ChildPathOutsidePrefixError, fmt::format("The path '{}' does not start with '{}', so it cannot be converted to a path below '{}'.", path.toString(),
                                                                                oldPrefix.toString(), newPrefix.toString()));
  }
  return {std::move(*rebasedPath)};
}

} // namespace nx::core
