#include "PipelineFilter.hpp"
#include <algorithm>
#include <fmt/format.h>
#include <utility>

#include "simplnx/Core/Application.hpp"
#include "simplnx/Filter/FilterList.hpp"
#include "simplnx/Pipeline/LegacySimplFilterUuid.hpp"
#include "simplnx/Pipeline/Messaging/FilterPreflightMessage.hpp"
#include "simplnx/Pipeline/Messaging/OutputRenamedMessage.hpp"

#include <nlohmann/json.hpp>

#include <memory>
#include <sstream>

using namespace nx::core;

namespace
{
constexpr StringLiteralType k_ArgsKey = "args";
constexpr StringLiteralType k_FilterKey = "filter";
constexpr StringLiteralType k_FilterNameKey = "name";
constexpr StringLiteralType k_FilterUuidKey = "uuid";
constexpr StringLiteralType k_FilterCommentsKey = "comments";
constexpr StringLiteralType k_UnknownFilterValue = "UnknownFilter";

constexpr StringLiteralType k_SIMPLFilterUuidKey = "Filter_Uuid";
constexpr StringLiteralType k_SIMPLFilterHumanNameKey = "Filter_Human_Label";
constexpr StringLiteralType k_SIMPLFilterClassNameKey = "Filter_Name";

std::string GetSIMPLFilterDisplayName(const nlohmann::json& json, std::string_view uuid)
{
  const auto humanNameIter = json.find(k_SIMPLFilterHumanNameKey.view());
  if(humanNameIter != json.end() && humanNameIter->is_string())
  {
    std::string humanName = humanNameIter->get<std::string>();
    if(!humanName.empty())
    {
      return humanName;
    }
  }
  return std::string(uuid);
}

nlohmann::json CreateFilterJson(std::string_view uuid, std::string_view name, nlohmann::json argsArray, std::string_view comments)
{
  nlohmann::json json;

  auto filterObjectJson = nlohmann::json::object();

  filterObjectJson[k_FilterUuidKey] = uuid;
  filterObjectJson[k_FilterNameKey] = name;

  nlohmann::json argsJsonArray = std::move(argsArray);

  json[k_FilterKey] = std::move(filterObjectJson);
  json[k_ArgsKey] = std::move(argsJsonArray);
  json[k_FilterCommentsKey] = comments;

  return json;
}

std::optional<AbstractPlugin::SIMPLData> FindComplexConversionFromSIMPL(const Uuid& uuid, const FilterList& filterList)
{
  auto plugins = filterList.getLoadedPlugins();
  for(const auto* pluginPtr : plugins)
  {
    auto filterMap = pluginPtr->getSimplToSimplnxMap();
    if(filterMap.contains(uuid))
    {
      return filterMap.at(uuid);
    }
  }
  return {};
}

std::optional<Uuid> FindFilterReplacement(const Uuid& oldUuid, const FilterList& filterList)
{
  // First match wins; plugin replacement maps are assumed disjoint (no two plugins map the same old
  // filter UUID). getLoadedPlugins() is unordered, so overlapping maps would resolve nondeterministically.
  for(const auto* pluginPtr : filterList.getLoadedPlugins())
  {
    const auto replacements = pluginPtr->getFilterReplacementMap();
    const auto it = replacements.find(oldUuid);
    if(it != replacements.end())
    {
      return it->second;
    }
  }
  return {};
}
} // namespace

std::unique_ptr<PipelineFilter> PipelineFilter::Create(const FilterHandle& handle, const Arguments& args, FilterList* filterList)
{
  // Use current Application FilterList if one is not provided.
  if(filterList == nullptr)
  {
    filterList = Application::Instance()->getFilterList();
  }

  auto filter = filterList->createFilter(handle);
  if(filter == nullptr)
  {
    return nullptr;
  }
  return std::make_unique<PipelineFilter>(std::move(filter), args);
}

PipelineFilter::PipelineFilter(IFilter::UniquePointerType&& filter, Arguments args)
: m_Filter(std::move(filter))
, m_Arguments(std::move(args))
{
}

PipelineFilter::~PipelineFilter() noexcept = default;

std::string PipelineFilter::getName() const
{
  if(m_Filter == nullptr)
  {
    return "Filter not Found";
  }

  return m_Filter->humanName();
}

IFilter* PipelineFilter::getFilter() const
{
  return m_Filter.get();
}

Parameters PipelineFilter::getParameters() const
{
  if(m_Filter == nullptr)
  {
    return {};
  }

  return m_Filter->parameters();
}

Arguments PipelineFilter::getArguments() const
{
  if(m_Filter == nullptr)
  {
    return {};
  }

  return m_Arguments;
}

void PipelineFilter::setArguments(const Arguments& args)
{
  m_Arguments = args;
}

const std::string& PipelineFilter::getComments() const
{
  return m_Comments;
}

void PipelineFilter::setComments(const std::string& comments)
{
  m_Comments = comments;
}

// -----------------------------------------------------------------------------
bool PipelineFilter::preflight(DataStructure& dataStructure, const std::atomic_bool& shouldCancel)
{
  RenamedPathsType renamedPaths;
  return preflight(dataStructure, renamedPaths, shouldCancel, true);
}

bool PipelineFilter::preflight(DataStructure& dataStructure, RenamedPathsType& renamedPaths, const std::atomic_bool& shouldCancel, bool allowRenaming)
{
  sendFilterRunStateMessage(getIndex(), RunState::Preflighting);

  std::vector<DataPath> oldCreatedPaths = m_CreatedPaths;

  IFilter::MessageHandler messageHandler{[this](const IFilter::Message& message) { this->notifyFilterMessage(message); }};

  clearFaultState();
  if(m_Filter == nullptr)
  {
    m_Errors.push_back(Error{.code = -10, .message = "This filter is just a placeholder! The original filter could not be found. See the filter comments for more details."});
    setHasErrors();
    setPreflightStructure(dataStructure, false);
    sendFilterFaultMessage(getIndex(), getFaultState());
    sendFilterFaultDetailMessage(getIndex(), m_Warnings, m_Errors);
    return false;
  }

  IFilter::PreflightResult result = m_Filter->preflight(dataStructure, getArguments(), messageHandler, shouldCancel, getPipelineExecutionContext());
  m_Warnings = std::move(result.output_actions.warnings());
  setHasWarnings(!m_Warnings.empty());
  m_PreflightValues = std::move(result.output_values);

  if(result.output_actions.invalid())
  {
    m_Errors = std::move(result.output_actions.errors());
    setHasErrors();
    setPreflightStructure(dataStructure, false);
    sendFilterFaultMessage(getIndex(), getFaultState());
    sendFilterFaultDetailMessage(getIndex(), m_Warnings, m_Errors);
    return false;
  }

  m_Errors.clear();

  Result<> actionsResult = result.output_actions.value().applyAll(dataStructure, IDataAction::Mode::Preflight);

  for(auto&& warning : actionsResult.warnings())
  {
    m_Warnings.push_back(std::move(warning));
  }
  setHasWarnings(!m_Warnings.empty());
  if(actionsResult.invalid())
  {
    m_Errors = std::move(actionsResult.errors());
    setPreflightStructure(dataStructure, false);
    setHasErrors();
    sendFilterFaultMessage(getIndex(), getFaultState());
    sendFilterFaultDetailMessage(getIndex(), m_Warnings, m_Errors);
    return false;
  }

  std::vector<DataPath> newCreatedPaths;
  std::vector<DataPath> newModifiedPaths;
  for(const auto& action : result.output_actions.value().actions)
  {
    if(const auto* creationActionPtr = dynamic_cast<const IDataCreationAction*>(action.get()); creationActionPtr != nullptr)
    {
      auto allCreatedPaths = creationActionPtr->getAllCreatedPaths();
      newCreatedPaths.insert(newCreatedPaths.end(), allCreatedPaths.begin(), allCreatedPaths.end());
    }
  }

  for(const auto& action : result.output_actions.value().deferred_actions)
  {
    if(const auto* creationActionPtr = dynamic_cast<const IDataCreationAction*>(action.get()); creationActionPtr != nullptr)
    {
      auto allCreatedPaths = creationActionPtr->getAllCreatedPaths();
      newCreatedPaths.insert(newCreatedPaths.end(), allCreatedPaths.begin(), allCreatedPaths.end());
    }
  }

  // Do not clear the created paths unless the preflight succeeded
  m_CreatedPaths = newCreatedPaths;
  m_DataModifiedActions = result.output_actions.value().modified_actions;

  setPreflightStructure(dataStructure);
  sendFilterFaultMessage(getIndex(), getFaultState());
  if(!m_Warnings.empty() || !m_Errors.empty())
  {
    sendFilterFaultDetailMessage(getIndex(), m_Warnings, m_Errors);
  }

  if(allowRenaming)
  {
    renamedPaths = checkForRenamedPaths(oldCreatedPaths);
    notifyRenamedPaths(renamedPaths);
  }

  sendFilterRunStateMessage(getIndex(), RunState::Idle);
  return true;
}

// -----------------------------------------------------------------------------
bool PipelineFilter::execute(DataStructure& dataStructure, const std::atomic_bool& shouldCancel)
{
  setHasCompletionErrors(false);
  this->sendFilterRunStateMessage(getIndex(), nx::core::RunState::Executing);
  this->sendFilterUpdateMessage(getIndex(), "Begin");

  m_Warnings.clear();
  m_Errors.clear();
  clearFaultState();

  IFilter::MessageHandler messageHandler{[this](const IFilter::Message& message) { this->notifyFilterMessage(message); }};

  if(m_Filter == nullptr)
  {
    m_Errors.push_back(Error{.code = -11, .message = "This filter is just a placeholder! The original filter could not be found. See the filter comments for more details."});
  }

  IFilter::ExecuteResult result;
  if(m_Filter != nullptr)
  {
    result = m_Filter->execute(dataStructure, getArguments(), this, messageHandler, shouldCancel, getPipelineExecutionContext());
    m_Warnings = result.result.warnings();
    m_PreflightValues = std::move(result.output_values);
    if(result.result.invalid())
    {
      m_Errors = result.result.errors();
    }
  }
  else
  {
    m_Errors.push_back(Error{.code = -11, .message = "This filter is just a placeholder! The original filter could not be found. See the filter comments for more details."});
  }

  auto completionResult = endExecutionChecked(dataStructure);
  setHasCompletionErrors(completionResult.invalid());
  for(auto& warning : completionResult.warnings())
  {
    m_Warnings.push_back(std::move(warning));
  }
  if(completionResult.invalid())
  {
    if(completionResult.errors().empty())
    {
      completionResult.errors().push_back({.code = -6071, .message = fmt::format("Node '{}' checked completion failed without an error diagnostic.", getName())});
    }
    for(auto& error : completionResult.errors())
    {
      m_Errors.push_back(std::move(error));
    }
  }
  const bool succeeded = result.result.valid() && completionResult.valid() && m_Filter != nullptr;
  setHasWarnings(!m_Warnings.empty());
  setHasErrors(!succeeded);

  if(!m_Warnings.empty() || !m_Errors.empty())
  {
    sendFilterFaultDetailMessage(getIndex(), m_Warnings, m_Errors);
  }
  sendFilterFaultMessage(getIndex(), getFaultState());
  this->sendFilterRunStateMessage(getIndex(), nx::core::RunState::Idle);
  this->sendFilterUpdateMessage(getIndex(), "End");

  return succeeded;
}

std::vector<DataPath> PipelineFilter::getCreatedPaths() const
{
  return m_CreatedPaths;
}

std::vector<DataObjectModification> PipelineFilter::getDataObjectModificationNotifications() const
{
  return m_DataModifiedActions;
}

namespace
{
/**
 * @brief Checks if one path could be a rename of another path.
 * Returns false if the lengths do not match or more than one segment has a different name.
 * @param path1
 * @param path2
 * @return bool
 */
bool CheckIfRename(const DataPath& path1, const DataPath& path2)
{
  if(path1.getLength() != path2.getLength())
  {
    return false;
  }

  usize count = path1.getLength();
  usize numDifferences = 0;
  for(size_t i = 0; i < count; i++)
  {
    if(path1[i] != path2[i])
    {
      numDifferences++;
    }
  }

  return numDifferences == 1;
}

/**
 * @brief Finds and returns the overlap between two collections of DataPaths.
 * @param group1
 * @param group2
 * @return std::vector<DataPath>
 */
std::vector<DataPath> GetOverlap(const std::vector<DataPath>& group1, const std::vector<DataPath>& group2)
{
  std::vector<DataPath> overlap;
  std::ranges::set_intersection(group1, group2, std::inserter(overlap, overlap.begin()), std::less<>{});
  return overlap;
}

/**
 * @brief Removes the overlap between two groups of DataPaths
 * @param group1
 * @param group2
 */
void RemoveOverlap(std::vector<DataPath>& group1, std::vector<DataPath>& group2)
{
  auto overlap = GetOverlap(group1, group2);
  for(const auto& value : overlap)
  {
    std::erase(group1, value);
    std::erase(group2, value);
  }
}

/**
 * @brief Finds and returns all detected rename paths between two collections of created DataPaths.
 * @param oldCreatedPaths
 * @param newCreatedPaths
 * @return PipelineFilter::RenamedPaths
 */
PipelineFilter::RenamedPathsType FindAllRenamePaths(const std::vector<DataPath>& oldCreatedPaths, const std::vector<DataPath>& newCreatedPaths)
{
  PipelineFilter::RenamedPathsType renamedPairs;
  std::vector<DataPath> remainingPaths = oldCreatedPaths;
  for(const auto& createdPath : newCreatedPaths)
  {
    for(const auto& oldPath : remainingPaths)
    {
      if(CheckIfRename(createdPath, oldPath))
      {
        renamedPairs.emplace_back(createdPath, oldPath);
      }
    }
  }
  return renamedPairs;
}

/**
 * @brief Takes a collection of possible renamed paths and returns a collection
 * of pairs that can be determined with a reasonable degree of certainty.
 *
 * Rename pairs that could have been between multiple sets of DataPaths are rejected.
 * @param renamedPairs
 * @return PipelineFilter::RenamedPaths
 */
PipelineFilter::RenamedPathsType GetConfirmedRenamePaths(const PipelineFilter::RenamedPathsType& renamedPairs)
{
  std::vector<DataPath> rejectedFirstPaths;
  std::vector<DataPath> rejectedSecondPaths;

  // Find rejected RenamedPaths
  auto size = renamedPairs.size();
  for(usize i = 0; i + 1 < size; i++)
  {
    const auto& pair1 = renamedPairs[i];

    for(usize j = i; j < size; j++)
    {
      const auto& pair2 = renamedPairs[j];

      // Check for repeated paths
      if(pair1.first == pair2.first)
      {
        rejectedFirstPaths.push_back(pair1.first);
      }
      if(pair1.second == pair2.second)
      {
        rejectedSecondPaths.push_back(pair1.second);
      }
    }
  }

  PipelineFilter::RenamedPathsType confirmed;
  for(const auto& renamedPair : renamedPairs)
  {
    if(std::ranges::find(rejectedFirstPaths, renamedPair.first) != rejectedFirstPaths.end())
    {
      continue;
    }
    if(std::ranges::find(rejectedSecondPaths, renamedPair.second) != rejectedSecondPaths.end())
    {
      continue;
    }
    confirmed.push_back(renamedPair);
  }

  return confirmed;
}
} // namespace

PipelineFilter::RenamedPathsType PipelineFilter::checkForRenamedPaths(std::vector<DataPath> oldCreatedPaths) const
{
  // If created path sizes do not match, the values cannot be compared
  if(oldCreatedPaths.size() != m_CreatedPaths.size())
  {
    return {};
  }

  // Create a copy of the created paths to edit in removeOverlap(...)
  std::vector<DataPath> newCreatedPaths = m_CreatedPaths;

  RemoveOverlap(oldCreatedPaths, newCreatedPaths);
  auto renamedPairs = FindAllRenamePaths(oldCreatedPaths, newCreatedPaths);
  renamedPairs = GetConfirmedRenamePaths(renamedPairs);

  return renamedPairs;
}

std::vector<nx::core::Warning> PipelineFilter::getWarnings() const
{
  return m_Warnings;
}

std::vector<nx::core::Error> PipelineFilter::getErrors() const
{
  return m_Errors;
}

const std::vector<IFilter::PreflightValue>& PipelineFilter::getPreflightValues() const
{
  return m_PreflightValues;
}

std::unique_ptr<AbstractPipelineNode> PipelineFilter::deepCopy() const
{
  auto pipelineFilterPtr = m_Filter == nullptr ? std::make_unique<PipelineFilter>(nullptr, m_Arguments) : std::make_unique<PipelineFilter>(m_Filter->clone(), m_Arguments);
  pipelineFilterPtr->setComments(getComments());
  pipelineFilterPtr->setDisabled(isDisabled());
  return pipelineFilterPtr;
}

void PipelineFilter::notifyFilterMessage(const IFilter::Message& message)
{
  switch(message.type)
  {
  case IFilter::Message::Type::Info:
  case IFilter::Message::Type::Debug:
    sendFilterUpdateMessage(getIndex(), message.message);
    break;
  case IFilter::Message::Type::Progress:
    sendFilterProgressMessage(getIndex(), message.progress, message.message);
    break;
  case IFilter::Message::Type::Warning:
    // The text is forwarded as well as the fault state, otherwise the reason for the warning is
    // lost and observers only learn that *something* went wrong.
    sendFilterUpdateMessage(getIndex(), message.message);
    sendFilterFaultMessage(getIndex(), nx::core::FaultState::Warnings);
    break;
  case IFilter::Message::Type::Error:
    sendFilterUpdateMessage(getIndex(), message.message);
    sendFilterFaultMessage(getIndex(), nx::core::FaultState::Errors);
    break;
  }
}

void PipelineFilter::notifyRenamedPaths(const RenamedPathsType& renamedPathPairs)
{
  for(const auto& renamedPath : renamedPathPairs)
  {
    notify(std::make_shared<OutputRenamedMessage>(this, renamedPath));
  }
}

nlohmann::json PipelineFilter::toJsonImpl() const
{
  if(m_Filter == nullptr)
  {
    return CreateFilterJson("", k_UnknownFilterValue, nlohmann::json{}, m_Comments);
  }
  return CreateFilterJson(m_Filter->uuid().str(), m_Filter->name(), m_Filter->toJson(m_Arguments), m_Comments);
}

Result<std::unique_ptr<PipelineFilter>> PipelineFilter::FromJson(const nlohmann::json& json)
{
  return FromJson(json, *Application::Instance()->getFilterList());
}

Result<std::unique_ptr<PipelineFilter>> PipelineFilter::FromJson(const nlohmann::json& json, const FilterList& filterList)
{
  if(!json.contains(k_FilterKey.view()))
  {
    return MakeErrorResult<std::unique_ptr<PipelineFilter>>(-1, fmt::format("JSON does not contain key '{}'", k_FilterKey.view()));
  }

  const auto& filterObject = json[k_FilterKey];

  if(!filterObject.contains(k_FilterUuidKey.view()))
  {
    return MakeErrorResult<std::unique_ptr<PipelineFilter>>(-2, fmt::format("Filter JSON does not contain key '{}'", k_FilterUuidKey.view()));
  }

  const auto& filterNameObject = filterObject[k_FilterNameKey];
  if(!filterNameObject.is_string())
  {
    return MakeErrorResult<std::unique_ptr<PipelineFilter>>(-7, "'name' json value is not a string");
  }

  const auto& uuidObject = filterObject[k_FilterUuidKey];
  if(!uuidObject.is_string())
  {
    return MakeErrorResult<std::unique_ptr<PipelineFilter>>(-3, "UUID value is not a string");
  }

  const bool isDisabled = ReadDisabledState(json);
  std::string comments;
  if(json.contains(k_FilterCommentsKey.view()))
  {
    comments = json[k_FilterCommentsKey];
  }
  auto filterName = filterNameObject.get<std::string>();

  if(filterName == k_UnknownFilterValue)
  {
    auto pipelineFilter = std::make_unique<PipelineFilter>(nullptr);
    pipelineFilter->setDisabled(isDisabled);
    pipelineFilter->setComments(comments);
    Result<std::unique_ptr<PipelineFilter>> result{std::move(pipelineFilter)};
    return result;
  }

  auto uuidString = uuidObject.get<std::string>();
  std::optional<Uuid> uuid = Uuid::FromString(uuidString);
  if(!uuid.has_value())
  {
    return MakeErrorResult<std::unique_ptr<PipelineFilter>>(-4, fmt::format("'{}' is not a valid UUID", uuidString));
  }
  IFilter::UniquePointerType filter = filterList.createFilter(*uuid);
  if(filter == nullptr)
  {
    if(std::optional<Uuid> replacement = FindFilterReplacement(*uuid, filterList); replacement.has_value())
    {
      filter = filterList.createFilter(*replacement);
    }
  }
  if(filter == nullptr)
  {
    return MakeErrorResult<std::unique_ptr<PipelineFilter>>(-5, fmt::format("Failed to create filter '{}' from UUID '{}'", filterName, uuidString));
  }

  if(!json.contains(k_ArgsKey.view()))
  {
    return MakeErrorResult<std::unique_ptr<PipelineFilter>>(-6, fmt::format("JSON does not contain key '{}'", k_ArgsKey.view()));
  }

  const auto& argsJson = json[k_ArgsKey];
  auto argsResult = filter->fromJson(argsJson);

  if(argsResult.invalid())
  {
    Result<std::unique_ptr<PipelineFilter>> result{nonstd::make_unexpected(std::move(argsResult.errors()))};
    result.warnings() = std::move(argsResult.warnings());
    return result;
  }

  auto pipelineFilter = std::make_unique<PipelineFilter>(std::move(filter), std::move(argsResult.value()));
  pipelineFilter->setDisabled(isDisabled);
  pipelineFilter->setComments(comments);
  Result<std::unique_ptr<PipelineFilter>> result{std::move(pipelineFilter)};
  result.warnings() = std::move(argsResult.warnings());
  return result;
}

namespace
{
bool IsDataPath(const std::any& value)
{
  return value.type() == typeid(DataPath);
}

bool AttemptRenamePath(DataPath& path, const AbstractPipelineNode::RenamedPathsType& renamedPaths)
{
  bool pathChanged = false;
  for(const auto& renamedPath : renamedPaths)
  {
    if(path.attemptRename(renamedPath.second, renamedPath.first))
    {
      pathChanged = true;
    }
  }

  return pathChanged;
}
} // namespace

void PipelineFilter::renamePathArgs(const RenamedPathsType& renamedPaths)
{
  for(const auto& arg : m_Arguments)
  {
    const std::any& argValue = arg.second;
    if(IsDataPath(argValue))
    {
      auto argPath = std::any_cast<DataPath>(argValue);
      if(AttemptRenamePath(argPath, renamedPaths))
      {
        m_Arguments.insertOrAssign(arg.first, std::make_any<DataPath>(argPath));
      }
    }
  }
}

std::string PipelineFilter::CreateErrorComments(const nx::core::ErrorCollectionType& errors, const std::string& prefix)
{
  if(errors.empty())
  {
    return "";
  }

  std::string output;
  for(const auto& error : errors)
  {
    output += prefix + error.message + "\n";
  }
  return output;
}

Result<std::unique_ptr<PipelineFilter>> PipelineFilter::FromSIMPLJson(const nlohmann::json& json, const FilterList& filterList)
{
  std::string uuidString;
  // First check if the json contains the legacy's filter UUID
  if(!json.contains(k_SIMPLFilterUuidKey))
  {
    // NO UUID Present. Let's try looking up by filter name from the legacy list
    // This can happen for DREAM3D 6.4.x pipelines.
    auto filterClassName = json.value(k_SIMPLFilterClassNameKey.view(), "NO NAME");
    // Check the value for the filterClassName that was returned.
    if(nx::core::k_LegacySimplFilterUuidMap.contains(filterClassName))
    {
      uuidString = nx::core::k_LegacySimplFilterUuidMap.at(filterClassName);
    }
    else
    {
      // Everything has failed at this point. Return an error result.
      return MakeErrorResult<std::unique_ptr<PipelineFilter>>(
          -1, fmt::format("The pipeline file contained an entry for a SIMPL filter with name '{}', but the json that describes that filter did not include "
                          "an entry with a key of '{}'.\nPlease open the pipeline file in DREAM3D-NX version 6.5 or 6.6 and re-save the pipeline and then try to reimport the pipeline file.",
                          filterClassName, k_SIMPLFilterUuidKey.view()));
    }
  }
  else
  {
    uuidString = json[k_SIMPLFilterUuidKey].get<std::string>();
  }

  std::optional<Uuid> filterUuid = Uuid::FromString(uuidString);

  if(!filterUuid.has_value())
  {
    return MakeErrorResult<std::unique_ptr<PipelineFilter>>(-2, fmt::format("Unable to parse uuid '{}'", uuidString));
  }

  const std::string filterDisplayName = GetSIMPLFilterDisplayName(json, uuidString);

  std::optional<AbstractPlugin::SIMPLData> simplData = FindComplexConversionFromSIMPL(*filterUuid, filterList);

  if(!simplData.has_value())
  {
    std::string filterName = fmt::format("with uuid {}", uuidString);
    if(json.contains(k_SIMPLFilterHumanNameKey))
    {
      filterName = fmt::format("{} with uuid {}", json[k_SIMPLFilterHumanNameKey].get<std::string>(), uuidString);
    }
    return MakeErrorResult<std::unique_ptr<PipelineFilter>>(-3, fmt::format("Unable to find conversion data for filter '{}'", filterName));
  }

  IFilter::UniquePointerType filter = filterList.createFilter(simplData->simplnx_uuid);

  if(!simplData->convert_json)
  {
    return MakeErrorResult<std::unique_ptr<PipelineFilter>>(-4, fmt::format("Conversion function for filter '{}' is null", filterDisplayName));
  }

  Result<Arguments> argumentsResult;
  try
  {
    argumentsResult = simplData->convert_json(json);
  } catch(const nlohmann::json::exception& exception)
  {
    return MakeErrorResult<std::unique_ptr<PipelineFilter>>(
        -5, fmt::format("Failed to convert legacy parameters for filter '{}'. The converter threw a JSON exception: {}", filterDisplayName, exception.what()));
  } catch(const std::exception& exception)
  {
    return MakeErrorResult<std::unique_ptr<PipelineFilter>>(
        -6, fmt::format("Failed to convert legacy parameters for filter '{}'. The converter threw an exception: {}", filterDisplayName, exception.what()));
  }

  if(argumentsResult.invalid())
  {
    for(auto& error : argumentsResult.errors())
    {
      error.message = fmt::format("Failed to convert legacy parameters for filter '{}': {}", filterDisplayName, error.message);
    }
    return ConvertInvalidResult<std::unique_ptr<PipelineFilter>>(std::move(argumentsResult));
  }

  const auto filterName = filter->name();
  auto pipelineFilter = std::make_unique<PipelineFilter>(std::move(filter));
  std::stringstream exceptionMessageStream;
  // Validate each converted value against the corresponding simplnx parameter type.
  for(const auto& [parameterName, parameter] : pipelineFilter->getFilter()->parameters())
  {
    IParameter::AcceptedTypesType acceptedTypes = parameter->acceptedTypes();
    auto iter = std::ranges::find(acceptedTypes, std::type_index(argumentsResult.value().at(parameterName).type()));
    if(iter == acceptedTypes.cend())
    {
      exceptionMessageStream << fmt::format("SIMPL Json conversion error.\n  Filter: '{}'\n  Parameter Key: '{}'\nThe mapping from SIMPL Parameter type to SIMPLNX Parameter type is incorrect. This "
                                            "usually indicates an incorrect conversion in the filter's 'FromSIMPLJson()' method.\n",
                                            filterName, parameterName);
    }
  }
  std::string exceptionMessage = exceptionMessageStream.str();
  if(!exceptionMessage.empty())
  {
    throw std::runtime_error(exceptionMessage);
  }
  pipelineFilter->setArguments(std::move(argumentsResult.value()));

  return {std::move(pipelineFilter), std::move(argumentsResult.warnings())};
}

AbstractPipelineFilter::FilterType PipelineFilter::getFilterType() const
{
  return FilterType::Filter;
}
