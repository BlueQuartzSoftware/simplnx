#include "Pipeline.hpp"
#include "simplnx/Common/Result.hpp"

#include "simplnx/Core/Application.hpp"
#include "simplnx/Filter/FilterHandle.hpp"
#include "simplnx/Filter/FilterList.hpp"
#include "simplnx/Pipeline/AbstractPipelineFilter.hpp"
#include "simplnx/Pipeline/Messaging/NodeAddedMessage.hpp"
#include "simplnx/Pipeline/Messaging/NodeMovedMessage.hpp"
#include "simplnx/Pipeline/Messaging/NodeRemovedMessage.hpp"
#include "simplnx/Pipeline/Messaging/PipelineNodeMessage.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/Pipeline/PlaceholderFilter.hpp"

#include <algorithm>
#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <exception>
#include <new>

#include <fstream>
#include <stdexcept>
#include <utility>

using namespace nx::core;

namespace
{
constexpr StringLiteralType k_PipelineNameKey = "name";
constexpr StringLiteralType k_PipelineItemsKey = "pipeline";
constexpr StringLiteralType k_PipelineVersionKey = "version";
constexpr uint64 k_PipelineVersion = 1;

constexpr StringLiteralType k_SIMPLPipelineNameKey = "Name";
constexpr StringLiteralType k_SIMPLNumFilterseKey = "Number_Filters";

std::string GenerateSIMPLPipelineStringIndex(int32 index, int32 maxIndex)
{
  std::string numStr = fmt::format("{}", index);

  if(maxIndex >= 10)
  {
    int32 mag = 0;
    int32 max = maxIndex;
    while(max > 0)
    {
      mag++;
      max /= 10;
    }
    std::string formatString = fmt::format("{{:0{}}}", mag);
    numStr = fmt::format(fmt::runtime(formatString), index);
  }
  return numStr;
}

nlohmann::json CreatePipelineJson(std::string_view name, nlohmann::json filterArray)
{
  nlohmann::json jsonObject;
  jsonObject[k_PipelineNameKey] = name;
  jsonObject[k_PipelineVersionKey] = k_PipelineVersion;

  jsonObject[k_PipelineItemsKey] = std::move(filterArray);

  return jsonObject;
}
} // namespace

Pipeline::Pipeline(ExecutionContext executionContext, std::string name, FilterList* filterList)
: m_Name(std::move(name))
, m_FilterList(filterList)
, m_ExecutionContext(std::move(executionContext))
{
}

Pipeline::Pipeline(const std::string& name, FilterList* filterList)
: Pipeline(ExecutionContext(), name, filterList)
{
}

Pipeline::Pipeline(const Pipeline& other)
: m_Name(other.m_Name)
, m_Collection(other.m_Collection)
, m_FilterList(other.m_FilterList)
, m_ExecutionContext(other.m_ExecutionContext)
{
  setDisabled(other.isDisabled());
  resetCollectionParent();
}

Pipeline::Pipeline(Pipeline&& other) noexcept
: m_Name(std::move(other.m_Name))
, m_Collection(std::move(other.m_Collection))
, m_FilterList(other.m_FilterList)
, m_ExecutionContext(std::move(other.m_ExecutionContext))
{
  setDisabled(other.isDisabled());
  resetCollectionParent();
}

Pipeline::~Pipeline() noexcept
{
  for(auto& node : m_Collection)
  {
    node->setParentPipeline(nullptr);
  }
}

Pipeline& Pipeline::operator=(const Pipeline& rhs) noexcept
{
  if(this == &rhs)
  {
    return *this;
  }
  m_Name = rhs.m_Name;
  m_Collection = rhs.m_Collection;
  m_FilterList = rhs.m_FilterList;
  setDisabled(rhs.isDisabled());
  resetCollectionParent();
  return *this;
}

Pipeline& Pipeline::operator=(Pipeline&& rhs) noexcept
{
  m_Name = std::move(rhs.m_Name);
  m_Collection = std::move(rhs.m_Collection);
  m_FilterList = rhs.m_FilterList;
  setDisabled(rhs.isDisabled());
  resetCollectionParent();
  return *this;
}

void Pipeline::resetCollectionParent()
{
  for(auto& node : m_Collection)
  {
    node->setParentPipeline(this);
  }
}

bool Pipeline::hasFilterList() const
{
  return m_FilterList != nullptr;
}

nx::core::FilterList* Pipeline::getFilterList() const
{
  return m_FilterList;
}

void Pipeline::setFilterList(nx::core::FilterList* filterList)
{
  m_FilterList = filterList;
}

FilterList* Pipeline::getActiveFilterList() const
{
  if(hasFilterList())
  {
    return getFilterList();
  }

  return Application::Instance()->getFilterList();
}

AbstractPipelineNode::NodeType Pipeline::getType() const
{
  return NodeType::Pipeline;
}

std::string Pipeline::getName() const
{
  return m_Name;
}

void Pipeline::setName(const std::string& name)
{
  m_Name = name;
}

bool Pipeline::preflight(const std::atomic_bool& shouldCancel, bool allowRenaming)
{
  DataStructure dataStructure;
  return preflight(dataStructure, shouldCancel, allowRenaming);
}

bool Pipeline::preflight(DataStructure& dataStructure, const std::atomic_bool& shouldCancel)
{
  return preflight(dataStructure, shouldCancel, false);
}

bool Pipeline::preflight(DataStructure& dataStructure, const std::atomic_bool& shouldCancel, bool allowRenaming)
{
  RenamedPathsType renamedPaths;
  return preflight(dataStructure, renamedPaths, shouldCancel, allowRenaming);
}

bool Pipeline::execute(const std::atomic_bool& shouldCancel)
{
  DataStructure dataStructure;
  return execute(dataStructure, shouldCancel);
}

bool Pipeline::preflight(DataStructure& dataStructure, RenamedPathsType& renamedPaths, const std::atomic_bool& shouldCancel, bool allowRenaming)
{
  m_MemoryRequired = 0;
  return preflightFrom(0, dataStructure, renamedPaths, shouldCancel, allowRenaming);
}

bool Pipeline::execute(DataStructure& dataStructure, const std::atomic_bool& shouldCancel)
{
  return executeFrom(0, dataStructure, shouldCancel);
}

bool Pipeline::canPreflightFrom(index_type index) const
{
  if(index == 0)
  {
    return true;
  }
  if(index >= size())
  {
    return false;
  }
  return at(index - 1)->isPreflighted() && !hasErrorsBeforeIndex(index);
}

bool Pipeline::preflightFrom(index_type index, DataStructure& dataStructure, const std::atomic_bool& shouldCancel, bool allowRenaming)
{
  RenamedPathsType renamedPaths;
  return preflightFrom(index, dataStructure, renamedPaths, shouldCancel, allowRenaming);
}

bool Pipeline::preflightFrom(index_type index, DataStructure& dataStructure, RenamedPathsType& renamedPaths, const std::atomic_bool& shouldCancel, bool allowRenaming)
{
  if(!canPreflightFrom(index))
  {
    return false;
  }

  sendPipelineRunStateMessage(RunState::Preflighting);
  setHasWarnings(hasWarningsBeforeIndex(index));
  setHasErrors(false);
  bool returnValue = true;
  for(auto iter = begin() + index; iter != end(); iter++)
  {
    // insertAt() rejects null nodes, so the collection holds none.
    auto* nodePtr = &**iter;
    if(auto* filterNodePtr = dynamic_cast<PipelineFilter*>(nodePtr); filterNodePtr != nullptr && allowRenaming)
    {
      filterNodePtr->renamePathArgs(renamedPaths);
    }

    if(nodePtr->isDisabled())
    {
      continue;
    }
    if(shouldCancel)
    {
      sendCancelledMessage();
      break;
    }
    startObservingNode(iter->get());
    PipelineFilter::RenamedPathsType renamedPathsRef;
    bool succeeded = nodePtr->preflight(dataStructure, renamedPathsRef, shouldCancel, allowRenaming);
    stopObservingNode();
    m_MemoryRequired = std::max(m_MemoryRequired, dataStructure.memoryUsage());

    if(allowRenaming)
    {
      renamedPaths.insert(renamedPaths.end(), renamedPathsRef.begin(), renamedPathsRef.end());
    }

    setHasWarnings(nodePtr->hasWarnings());
    setHasWarnings(nodePtr->hasWarnings());
    if(!succeeded)
    {
      setHasErrors(true);
      returnValue = false;
      break;
    }
  }
  sendPipelineFaultMessage(m_FaultState);
  sendPipelineRunStateMessage(RunState::Idle);
  return returnValue;
}

bool Pipeline::preflightFrom(index_type index, const std::atomic_bool& /*shouldCancel*/)
{
  RenamedPathsType renamedPaths;
  return preflightFrom(index, renamedPaths);
}

bool Pipeline::preflightFrom(index_type index, RenamedPathsType& /*renamedPaths*/, const std::atomic_bool& shouldCancel)
{
  if(index == 0)
  {
    return preflight(shouldCancel);
  }
  if(index >= size())
  {
    return false;
  }

  auto* nodePtr = at(index - 1);
  DataStructure dataStructure = nodePtr->getPreflightStructure();
  return preflightFrom(index, dataStructure, shouldCancel);
}

bool Pipeline::canExecuteFrom(index_type index) const
{
  if(index == 0)
  {
    return true;
  }
  if(index >= size())
  {
    return false;
  }
  return !hasErrorsBeforeIndex(index);
}

bool Pipeline::executeFrom(index_type index, DataStructure& dataStructure, const std::atomic_bool& shouldCancel)
{
  if(!canExecuteFrom(index))
  {
    return false;
  }
  setHasCompletionErrors(false);
  bool returnValue = true;
  // Send notification that the pipeline is executing
  sendPipelineRunStateMessage(RunState::Executing);
  size_t currentIndex = 0;
  // Send notifications that all the filters in the pipeline are queued up
  for(auto iter = begin() + index; iter != end(); iter++)
  {
    auto* filterPtr = iter->get();
    if(filterPtr->isEnabled())
    {
      const auto* filterNodePtr = dynamic_cast<const AbstractPipelineFilter*>(filterPtr);
      const std::optional<int32> assignedIndex = filterNodePtr == nullptr ? std::nullopt : filterNodePtr->getAssignedIndex();
      const int32 notificationIndex = assignedIndex.value_or(static_cast<int32>(currentIndex));
      filterPtr->sendFilterRunStateMessage(notificationIndex, RunState::Queued);
      ++currentIndex;
    }
  }

  clearFaultState();
  // Loop over each filter and execute the filter.
  for(auto iter = begin() + index; iter != end(); iter++)
  {
    auto* filterPtr = iter->get();
    if(filterPtr->isDisabled())
    {
      continue;
    }

    bool success = filterPtr->execute(dataStructure, shouldCancel);
    setHasWarnings(hasWarnings() || filterPtr->hasWarnings());
    if(filterPtr->hasCompletionErrors())
    {
      setHasCompletionErrors(true);
      setHasErrors();
      returnValue = false;
    }
    // Execute-stage cancellation keeps its existing outcome; checked completion failure must survive it.
    if(shouldCancel)
    {
      sendCancelledMessage();
      break;
    }

    if(!success || filterPtr->hasCompletionErrors())
    {
      setHasErrors();
      returnValue = false;
      break;
    }
  }

  // checkDataStructureSize(dataStructure);
  ErrorCollectionType snapshotErrors;
  try
  {
    setDataStructure(dataStructure);
  } catch(const std::bad_alloc&)
  {
    snapshotErrors.push_back({.code = -272, .message = fmt::format("Pipeline '{}' final completion snapshot failed because memory allocation failed.", getName())});
  } catch(const std::exception& exception)
  {
    snapshotErrors.push_back({.code = -6071, .message = fmt::format("Pipeline '{}' final completion snapshot failed: {}", getName(), exception.what())});
  } catch(...)
  {
    snapshotErrors.push_back({.code = -6071, .message = fmt::format("Pipeline '{}' final completion snapshot failed with an unknown exception.", getName())});
  }
  if(!snapshotErrors.empty())
  {
    setHasCompletionErrors(true);
    setHasErrors();
    returnValue = false;
    sendFilterFaultDetailMessage(-1, {}, snapshotErrors);
  }

  sendPipelineFaultMessage(m_FaultState);
  sendPipelineRunStateMessage(RunState::Idle);

  return returnValue;
}

bool Pipeline::executeFrom(index_type index, const std::atomic_bool& shouldCancel)
{
  if(index == 0)
  {
    return execute(shouldCancel);
  }
  if(!canExecuteFrom(index))
  {
    return false;
  }

  auto* nodePtr = at(index - 1);
  DataStructure dataStructure = nodePtr->getDataStructure();
  return executeFrom(index, dataStructure, shouldCancel);
}

bool Pipeline::hasWarningsBeforeIndex(index_type index) const
{
  for(usize i = 0; i < index; i++)
  {
    if(m_Collection[i]->hasWarnings())
    {
      return true;
    }
  }
  return false;
}

bool Pipeline::hasErrorsBeforeIndex(index_type index) const
{
  for(usize i = 0; i < index; i++)
  {
    if(m_Collection[i]->hasErrors())
    {
      return true;
    }
  }
  return false;
}

usize Pipeline::size() const
{
  return m_Collection.size();
}

bool Pipeline::isEmpty() const
{
  return size() == 0;
}

AbstractPipelineNode* Pipeline::operator[](index_type index)
{
  return m_Collection[index].get();
}

AbstractPipelineNode* Pipeline::at(index_type index)
{
  if(index >= size())
  {
    return nullptr;
  }

  return m_Collection[index].get();
}

const AbstractPipelineNode* Pipeline::at(index_type index) const
{
  if(index >= size())
  {
    return nullptr;
  }

  return m_Collection[index].get();
}

bool Pipeline::insertAt(index_type index, std::shared_ptr<AbstractPipelineNode> node)
{
  if(index > size())
  {
    return false;
  }
  return insertAt(begin() + index, std::move(node));
}

bool Pipeline::insertAt(index_type index, IFilter::UniquePointerType&& filter, const Arguments& args)
{
  if(filter == nullptr)
  {
    return false;
  }

  return insertAt(index, std::make_shared<PipelineFilter>(std::move(filter), args));
}

bool Pipeline::insertAt(index_type index, const FilterHandle& handle, const Arguments& args)
{
  auto* filterListPtr = getActiveFilterList();
  IFilter::UniquePointerType filter = filterListPtr->createFilter(handle);
  return insertAt(index, std::move(filter), args);
}

bool Pipeline::insertAt(iterator pos, std::shared_ptr<AbstractPipelineNode> node)
{
  if(node == nullptr)
  {
    return false;
  }

  index_type index = pos - begin();
  if(pos == end())
  {
    index = size();
  }
  // Get raw pointer before move
  AbstractPipelineNode* ptrPtr = node.get();
  m_Collection.insert(pos, std::move(node));
  ptrPtr->setParentPipeline(this);
  notify(std::make_shared<NodeAddedMessage>(this, ptrPtr, index));
  return true;
}

bool Pipeline::remove(AbstractPipelineNode* node)
{
  auto iter = find(node);
  return remove(iter);
}

bool Pipeline::remove(iterator iter)
{
  if(iter == end())
  {
    return false;
  }

  index_type index = iter - begin();
  auto* nodePtr = iter->get();
  nodePtr->setParentPipeline(nullptr);
  m_Collection.erase(iter);
  notify(std::make_shared<NodeRemovedMessage>(this, index));
  return true;
}

bool Pipeline::remove(const_iterator iter)
{
  if(iter == end())
  {
    return false;
  }

  index_type index = iter - begin();
  auto* nodePtr = iter->get();
  nodePtr->setParentPipeline(nullptr);
  m_Collection.erase(iter);
  notify(std::make_shared<NodeRemovedMessage>(this, index));
  return true;
}

bool Pipeline::removeAt(index_type pos)
{
  if(pos >= size())
  {
    return false;
  }

  return remove(begin() + pos);
}

bool Pipeline::move(index_type fromIndex, index_type toIndex)
{
  if(fromIndex >= size() || toIndex >= size())
  {
    return false;
  }
  if(fromIndex == toIndex)
  {
    return true;
  }

  auto fromIter = m_Collection.begin() + fromIndex;
  auto toIter = m_Collection.begin() + toIndex;

  if(fromIndex < toIndex)
  {
    std::rotate(fromIter, fromIter + 1, toIter + 1);
  }
  else
  {
    std::rotate(toIter, fromIter, fromIter + 1);
  }

  notify(std::make_shared<NodeMovedMessage>(this, fromIndex, toIndex));
  return true;
}

void Pipeline::clear()
{
  for(auto iter = begin(); iter != end(); iter++)
  {
    remove(iter);
  }
}

bool Pipeline::contains(AbstractPipelineNode* node) const
{
  return find(node) != end();
}

bool Pipeline::contains(IFilter* filter) const
{
  for(const auto& node : *this)
  {
    auto* filterNodePtr = dynamic_cast<PipelineFilter*>(node.get());
    if(filterNodePtr == nullptr)
    {
      continue;
    }
    if(filterNodePtr->getFilter() == filter)
    {
      return true;
    }
  }
  return false;
}

bool Pipeline::contains(const Uuid& id) const
{
  for(const auto& node : *this)
  {
    NodeType nodeType = node->getType();
    switch(nodeType)
    {
    case NodeType::Filter: {
      const auto& filterNode = dynamic_cast<const AbstractPipelineFilter&>(*node);
      if(filterNode.getFilterType() == AbstractPipelineFilter::FilterType::Placeholder)
      {
        continue;
      }
      const auto& pipelineFilter = dynamic_cast<const PipelineFilter&>(filterNode);
      if(id == pipelineFilter.getFilter()->uuid())
      {
        return true;
      }
      break;
    }
    case NodeType::Pipeline: {
      const auto& pipeline = dynamic_cast<const Pipeline&>(*node);
      if(pipeline.contains(id))
      {
        return true;
      }
      break;
    }
    }
  }
  return false;
}

bool Pipeline::containsPlaceholder() const
{
  for(const auto& node : *this)
  {
    NodeType nodeType = node->getType();
    switch(nodeType)
    {
    case NodeType::Filter: {
      const auto& filterNode = dynamic_cast<const AbstractPipelineFilter&>(*node);
      if(filterNode.getFilterType() == AbstractPipelineFilter::FilterType::Placeholder)
      {
        return true;
      }
      break;
    }
    case NodeType::Pipeline: {
      const auto& pipeline = dynamic_cast<const Pipeline&>(*node);
      if(pipeline.containsPlaceholder())
      {
        return true;
      }
      break;
    }
    }
  }
  return false;
}

bool Pipeline::push_front(std::shared_ptr<AbstractPipelineNode> node)
{
  return insertAt(begin(), std::move(node));
}

bool Pipeline::push_front(const FilterHandle& handle, const Arguments& args)
{
  return push_front(PipelineFilter::Create(handle, args, getActiveFilterList()));
}

bool Pipeline::push_front(IFilter::UniquePointerType&& filter, const Arguments& args)
{
  if(filter == nullptr)
  {
    return false;
  }

  auto filterNode = std::make_shared<PipelineFilter>(std::move(filter));
  filterNode->setArguments(args);
  return push_front(filterNode);
}

bool Pipeline::push_back(std::shared_ptr<AbstractPipelineNode> node)
{
  return insertAt(end(), std::move(node));
}

bool Pipeline::push_back(const FilterHandle& handle, const Arguments& args)
{
  return push_back(PipelineFilter::Create(handle, args, getActiveFilterList()));
}

bool Pipeline::push_back(IFilter::UniquePointerType&& filter, const Arguments& args)
{
  if(filter == nullptr)
  {
    return false;
  }

  auto filterNode = std::make_shared<PipelineFilter>(std::move(filter));
  filterNode->setArguments(args);
  return push_back(filterNode);
}

Pipeline::iterator Pipeline::find(AbstractPipelineNode* targetNode)
{
  if(size() == 0)
  {
    return end();
  }

  return std::ranges::find_if(m_Collection, [=](const std::shared_ptr<AbstractPipelineNode>& node) { return node.get() == targetNode; });
}

Pipeline::const_iterator Pipeline::find(const AbstractPipelineNode* targetNode) const
{
  if(size() == 0)
  {
    return end();
  }

  return std::ranges::find_if(m_Collection, [=](const std::shared_ptr<AbstractPipelineNode>& node) { return node.get() == targetNode; });
}

std::unique_ptr<AbstractPipelineNode> Pipeline::deepCopy() const
{
  auto pipelineCopy = std::make_unique<Pipeline>(getName(), m_FilterList);
  pipelineCopy->setDisabled(isDisabled());
  for(const auto& childNode : *this)
  {
    pipelineCopy->push_back(childNode->deepCopy());
  }
  return std::move(pipelineCopy);
}

std::unique_ptr<Pipeline> Pipeline::copySegment(const iterator& startIter, const iterator& endIter)
{
  auto pipelineCopy = std::make_unique<Pipeline>(getName(), m_FilterList);
  pipelineCopy->setDisabled(isDisabled());
  for(auto iter = startIter; iter != endIter; iter++)
  {
    pipelineCopy->push_back(iter->get()->deepCopy());
  }
  return pipelineCopy;
}

std::unique_ptr<Pipeline> Pipeline::copySegment(const const_iterator& startIter, const const_iterator& endIter) const
{
  auto pipelineCopy = std::make_unique<Pipeline>(getName(), m_FilterList);
  pipelineCopy->setDisabled(isDisabled());
  for(auto iter = startIter; iter != endIter; iter++)
  {
    pipelineCopy->push_back(iter->get()->deepCopy());
  }
  // Include the end iterator if it is a valid value
  if(endIter != end())
  {
    pipelineCopy->push_back(endIter->get()->deepCopy());
  }
  return pipelineCopy;
}

Pipeline::iterator Pipeline::begin()
{
  return m_Collection.begin();
}

Pipeline::iterator Pipeline::end()
{
  return m_Collection.end();
}

Pipeline::const_iterator Pipeline::begin() const
{
  return m_Collection.begin();
}

Pipeline::const_iterator Pipeline::end() const
{
  return m_Collection.end();
}

nlohmann::json Pipeline::toJsonImpl() const
{
  auto jsonArray = nlohmann::json::array();
  for(const auto& item : m_Collection)
  {
    jsonArray.push_back(item->toJson());
  }

  return CreatePipelineJson(m_Name, std::move(jsonArray));
}

Result<Pipeline> Pipeline::FromJson(const nlohmann::json& json, bool allowPlaceholderFilters)
{
  return FromJson(json, Application::Instance()->getFilterList(), allowPlaceholderFilters);
}

Result<Pipeline> Pipeline::FromJson(const nlohmann::json& json, FilterList* filterList, bool allowPlaceholderFilters)
{
  if(!json.contains(k_PipelineNameKey.view()))
  {
    return MakeErrorResult<Pipeline>(-1, fmt::format("Pipeline JSON did not contain key '{}'", k_PipelineNameKey.view()));
  }

  if(!json.contains(k_PipelineItemsKey.view()))
  {
    return MakeErrorResult<Pipeline>(-2, fmt::format("Pipeline JSON did not contain key '{}'", k_PipelineItemsKey.view()));
  }

  auto name = json[k_PipelineNameKey].get<std::string>();

  Pipeline pipeline(name, filterList);
  pipeline.setDisabled(ReadDisabledState(json));

  std::vector<nx::core::Warning> warnings;

  for(const auto& item : json[k_PipelineItemsKey])
  {
    Result<std::unique_ptr<PipelineFilter>> filterResult = PipelineFilter::FromJson(item, *filterList);
    for(auto& warning : filterResult.warnings())
    {
      warnings.push_back(std::move(warning));
    }

    if(filterResult.invalid())
    {
      const auto repair = std::find_if(filterResult.errors().begin(), filterResult.errors().end(), [](const Error& error) { return error.code == IFilter::k_RequiresPipelineRepair; });
      if(repair != filterResult.errors().end())
      {
        repair->message = fmt::format("Pipeline '{}', step {}: {}", name, pipeline.size() + 1, repair->message);
      }
      if(!allowPlaceholderFilters || repair != filterResult.errors().end())
      {
        Result<Pipeline> result{nonstd::make_unexpected(std::move(filterResult.errors()))};
        result.warnings() = std::move(warnings);
        return result;
      }
      pipeline.push_back(PlaceholderFilter::Create(item));
    }
    else
    {
      pipeline.push_back(std::move(filterResult.value()));
    }
  }

  Result<Pipeline> result{std::move(pipeline)};
  result.warnings() = std::move(warnings);

  return result;
}

Result<Pipeline> Pipeline::FromFile(const std::filesystem::path& path, bool allowPlaceholderFilters)
{
  auto app = Application::Instance();
  return FromFile(path, app->getFilterList(), allowPlaceholderFilters);
}

Result<Pipeline> Pipeline::FromFile(const std::filesystem::path& path, FilterList* filterList, bool allowPlaceholderFilters)
{
  std::ifstream file(path);

  if(!file.is_open())
  {
    return MakeErrorResult<Pipeline>(-1, fmt::format("Failed to open file '{}'", path.string()));
  }

  nlohmann::json pipelineJson;

  try
  {
    pipelineJson = nlohmann::json::parse(file);
  } catch(const nlohmann::json::parse_error& exception)
  {
    return MakeErrorResult<Pipeline>(-2, exception.what());
  }

  return FromJson(pipelineJson, filterList, allowPlaceholderFilters);
}

void Pipeline::onNotify(AbstractPipelineNode* node, const std::shared_ptr<AbstractPipelineMessage>& msg)
{
  notify(std::make_shared<PipelineNodeMessage>(node, msg));
}

Result<Pipeline> Pipeline::FromSIMPLJson(const nlohmann::json& json, FilterList* filterList)
{
  if(!json.contains(k_SIMPLPipelineBuilderKey))
  {
    return MakeErrorResult<Pipeline>(-1, fmt::format("SIMPL Pipeline does not contain key '{}'", k_SIMPLPipelineBuilderKey.view()));
  }

  const auto& pipelineBuilderObject = json[k_SIMPLPipelineBuilderKey];

  if(!pipelineBuilderObject.contains(k_SIMPLPipelineNameKey))
  {
    return MakeErrorResult<Pipeline>(-2, fmt::format("SIMPL Pipeline does not contain key '{}' under PipelineBuilder", k_SIMPLPipelineNameKey.view()));
  }

  auto name = pipelineBuilderObject[k_SIMPLPipelineNameKey].get<std::string>();

  if(!pipelineBuilderObject.contains(k_SIMPLNumFilterseKey))
  {
    return MakeErrorResult<Pipeline>(-3, fmt::format("SIMPL Pipeline does not contain key '{}' under PipelineBuilder", k_SIMPLNumFilterseKey.view()));
  }

  auto numFilters = pipelineBuilderObject[k_SIMPLNumFilterseKey].get<int32>();

  Pipeline pipeline(name, filterList);
  for(int32 i = 0; i < numFilters; i++)
  {
    std::string filterKey = GenerateSIMPLPipelineStringIndex(i, numFilters - 1);

    if(!json.contains(filterKey))
    {
      return MakeErrorResult<Pipeline>(-4, fmt::format("SIMPL Pipeline does not contain filter key '{}'", filterKey));
    }

    const auto& filterJson = json[filterKey];
    auto filterResult = PipelineFilter::FromSIMPLJson(filterJson, *filterList);

    if(filterResult.invalid())
    {
      auto pipelineFilter = std::make_unique<PipelineFilter>(nullptr);
      pipelineFilter->setComments(PipelineFilter::CreateErrorComments(filterResult.errors(), "Filter conversion error: "));
      pipeline.push_back(std::move(pipelineFilter));
    }
    else
    {
      pipeline.push_back(std::move(filterResult.value()));
    }
  }

  return {std::move(pipeline)};
}

Result<Pipeline> Pipeline::FromSIMPLJson(const nlohmann::json& json)
{
  auto app = Application::Instance();
  return FromSIMPLJson(json, app->getFilterList());
}

Result<Pipeline> Pipeline::FromSIMPLFile(const std::filesystem::path& path, FilterList* filterList)
{
  std::ifstream file(path);

  if(!file.is_open())
  {
    return MakeErrorResult<Pipeline>(-1, fmt::format("Failed to open file '{}'", path.string()));
  }

  nlohmann::json pipelineJson;

  try
  {
    pipelineJson = nlohmann::json::parse(file);
  } catch(const nlohmann::json::parse_error& exception)
  {
    return MakeErrorResult<Pipeline>(-2, exception.what());
  }

  return FromSIMPLJson(pipelineJson, filterList);
}

Result<Pipeline> Pipeline::FromSIMPLFile(const std::filesystem::path& path)
{
  auto app = Application::Instance();
  return FromSIMPLFile(path, app->getFilterList());
}

uint64 Pipeline::checkMemoryRequired()
{
  preflight();
  return m_MemoryRequired;
}

void Pipeline::setExecutionContext(ExecutionContext executionContext)
{
  m_ExecutionContext = std::move(executionContext);
}

ExecutionContext Pipeline::getExecutionContext() const
{
  return m_ExecutionContext;
}
