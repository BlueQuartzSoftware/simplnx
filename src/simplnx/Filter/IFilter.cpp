#include "IFilter.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/Filter/DataParameter.hpp"
#include "simplnx/Filter/ValueParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <algorithm>
#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <exception>
#include <iterator>
#include <new>
#include <sstream>
#include <vector>

using namespace nx::core;

namespace
{
// Capture IDs once per action list. Paths can change or be reused before completion, and
// resolving each created path by name would repeatedly scan large groups of sibling arrays.
Result<> ApplyExecutionActions(nonstd::span<const AnyDataActionType> actions, DataStructure& dataStructure, std::vector<DataObject::IdType>& outputIds)
{
  if(actions.empty())
  {
    return {};
  }
  const auto previousIds = dataStructure.getAllDataObjectIds();
  auto result = OutputActions::ApplyActions(actions, dataStructure, IDataAction::Mode::Execute);
  if(result.valid())
  {
    std::ranges::set_difference(dataStructure.getAllDataObjectIds(), previousIds, std::back_inserter(outputIds));
  }
  return result;
}

/**
 * @brief Computes the integer percent used to drive a progress bar, clamped to [0, 100]. A zero
 * denominator yields 0 rather than dividing by zero.
 * @param current
 * @param max
 * @return
 */
int32 CalculateProgressBarValue(usize current, usize max)
{
  if(max == 0)
  {
    return 0;
  }
  auto percent = static_cast<int32>(static_cast<float64>(current) / static_cast<float64>(max) * 100.0);
  return std::clamp(percent, 0, 100);
}
/**
 * @brief Appends an optional parenthesised note to rendered progress text.
 * @param text Rendered progress text
 * @param detail Note to append, or empty for none
 * @return The text, with the note appended when one was supplied.
 */
std::string AppendDetail(std::string text, std::string_view detail)
{
  if(detail.empty())
  {
    return text;
  }
  return fmt::format("{} ({})", text, detail);
}
} // namespace

void IFilter::MessageHandler::sendProgressMessage(std::string message, int32 percent) const
{
  sendMessage(Message{.type = Message::Type::Progress, .message = std::move(message), .progress = std::clamp(percent, 0, 100)});
}

void IFilter::MessageHandler::sendProgressCount(std::string label, usize current, usize max, std::string_view detail) const
{
  sendMessage(Message{.type = Message::Type::Progress, .message = AppendDetail(fmt::format("{}: {}/{}", label, current, max), detail), .progress = CalculateProgressBarValue(current, max)});
}

void IFilter::MessageHandler::sendProgressPercent(std::string label, usize current, usize max, int32 decimals, std::string_view detail) const
{
  const float64 percent = (max == 0) ? 0.0 : (static_cast<float64>(current) / static_cast<float64>(max) * 100.0);
  sendMessage(Message{.type = Message::Type::Progress, .message = AppendDetail(fmt::format("{}: {:.{}f}%", label, percent, decimals), detail), .progress = CalculateProgressBarValue(current, max)});
}

namespace
{
/**
 * @brief Moves a Result's diagnostics into aggregate vectors.
 * @tparam T Result value type.
 * @param result Source result.
 * @param errors Receives errors when result is invalid.
 * @param warnings Receives all warnings.
 */
template <class T>
void MoveResult(nx::core::Result<T>& result, std::vector<nx::core::Error>& errors, std::vector<nx::core::Warning>& warnings)
{
  for(auto& warning : result.warnings())
  {
    warnings.push_back(std::move(warning));
  }
  if(!result.valid())
  {
    for(auto& error : result.errors())
    {
      errors.push_back(std::move(error));
    }
  }
}

/**
 * @brief Resolves defaults and constructs filter arguments.
 * @param filterArgs Supplied filter arguments.
 * @param params Filter parameter definitions.
 * @param filter Filter that owns params.
 * @param executionContext Context for parameter construction.
 * @return Constructed arguments and warnings for unknown supplied keys.
 */
std::pair<Arguments, std::vector<Warning>> GetResolvedArgs(const Arguments& filterArgs, const Parameters& params, const IFilter& filter, const ExecutionContext& executionContext)
{
  Arguments resolvedArgs;
  std::vector<Warning> warnings;

  for(const auto& [name, arg] : filterArgs)
  {
    if(!params.contains(name))
    {
      warnings.push_back(Warning{.code = -1,
                                 .message = fmt::format("The list of arguments for Filter '{}' contained the argument key '{}' which is not an accepted argument key. The accepted Keys are:\n{}",
                                                        filter.humanName(), name, fmt::join(params.getKeys(), ", "))});

      continue;
    }
    resolvedArgs.insert(name, arg);
  }

  for(const auto& [name, parameter] : params)
  {
    if(!filterArgs.contains(name))
    {
      resolvedArgs.insert(name, parameter->defaultValue());
    }
  }

  Arguments constructedArgs;
  for(const auto& [name, parameter] : params)
  {
    constructedArgs.insert(name, parameter->construct(resolvedArgs, executionContext));
  }

  return {std::move(constructedArgs), std::move(warnings)};
}

/**
 * @brief Groups parameters and identifies ungrouped parameters.
 * @param params Filter parameter definitions.
 * @return Group-to-child map and ungrouped parameter keys.
 */
std::pair<std::map<std::string, std::vector<std::string>>, std::set<std::string>> GetGroupedParameters(const Parameters& params)
{
  std::set<std::string> ungroupedParameters;
  for(const auto& [name, parameter] : params)
  {
    ungroupedParameters.insert(name);
  }

  std::map<std::string, std::vector<std::string>> groupedParameters;

  std::vector<std::string> groupKeys = params.getGroupKeys();
  for(const auto& groupKey : groupKeys)
  {
    ungroupedParameters.erase(groupKey);
    std::vector<std::string> childKeys = params.getKeysInGroup(groupKey);
    for(const auto& childKey : childKeys)
    {
      ungroupedParameters.erase(childKey);
    }
    groupedParameters.insert({groupKey, std::move(childKeys)});
  }

  return {std::move(groupedParameters), std::move(ungroupedParameters)};
}

/**
 * @brief Validates one constructed filter argument.
 * @param name Parameter key.
 * @param parameter Parameter definition.
 * @param args Constructed arguments.
 * @param data Data structure to validate data selections.
 * @param filter Filter that owns parameter.
 * @return Parameter validation errors or warnings.
 * @throws std::invalid_argument if the argument type is not accepted.
 * @throws std::runtime_error if the parameter category is invalid.
 */
Result<> ValidateParameter(std::string_view name, const AnyParameterType& parameter, const Arguments& args, const DataStructure& data, const IFilter& filter)
{
  const auto& arg = args.at(name);

  IParameter::AcceptedTypesType acceptedTypes = parameter->acceptedTypes();
  if(std::ranges::find(acceptedTypes, arg.type()) == acceptedTypes.cend())
  {
    std::stringstream acceptedTypesStr;
    for(const auto& acceptedType : acceptedTypes)
    {
      acceptedTypesStr << "  " << acceptedType.name() << '\n';
    }
    throw std::invalid_argument(fmt::format("A mismatch between the argument types for a parameter was detected. This can happen if the improper type is specified when creating a parameter "
                                            "argument or if this filter is being called from another filter where the other filter is NOT using the correct parameter type.\n  Filter='{}'\n  "
                                            "Parameter Name:'{}'\n  Argument Name='{}'\n Argument Type: '{}'.\n The accepted types for this parameter are:\n",
                                            filter.humanName(), parameter->humanName(), name, arg.type().name(), acceptedTypesStr.str()));
  }

  switch(parameter->type())
  {
  case IParameter::Type::Value: {
    const auto& valueParameter = dynamic_cast<const ValueParameter&>(parameter.getRef());
    Result result = valueParameter.validate(arg);
    return result;
  }
  case IParameter::Type::Data: {
    const auto& dataStructureParameter = dynamic_cast<const DataParameter&>(parameter.getRef());
    Result result = dataStructureParameter.validate(data, arg);
    return result;
  }
  default:
    throw std::runtime_error("Invalid parameter type");
  }
}
} // namespace

namespace nx::core
{
IFilter::~IFilter() noexcept = default;

IFilter::PreflightResult IFilter::preflight(const DataStructure& data, const Arguments& args, const MessageHandler& messageHandler, const std::atomic_bool& shouldCancel,
                                            const ExecutionContext& executionContext) const
{
  Parameters params = parameters();

  std::vector<Error> errors;

  auto [resolvedArgs, warnings] = GetResolvedArgs(args, params, *this, executionContext);

  auto [groupedParameters, ungroupedParameters] = GetGroupedParameters(params);

  for(const auto& [groupKey, dependentKeys] : groupedParameters)
  {
    const auto& parameter = params.at(groupKey);
    Result<> result = ValidateParameter(groupKey, parameter, resolvedArgs, data, *this);
    if(!ExtractResult(std::move(result), errors, warnings))
    {
      continue;
    }
    // A dependent parameter is valid only after its parent parameter is valid.
    for(const auto& key : dependentKeys)
    {
      const auto& dependentParameter = params.at(key);
      if(!params.isParameterActive(key, resolvedArgs))
      {
        continue;
      }
      Result<> dependentResult = ValidateParameter(key, dependentParameter, resolvedArgs, data, *this);
      if(!ExtractResult(std::move(dependentResult), errors, warnings))
      {
        continue;
      }
    }
  }

  for(const auto& name : ungroupedParameters)
  {
    const auto& parameter = params.at(name);
    Result<> result = ValidateParameter(name, parameter, resolvedArgs, data, *this);

    if(!ExtractResult(std::move(result), errors, warnings))
    {
      continue;
    }
  }

  if(!errors.empty())
  {
    Result<OutputActions> preflightActions;
    preflightActions.expected = nonstd::make_unexpected(std::move(errors));
    preflightActions.warnings() = std::move(warnings);
    return {.output_actions = std::move(preflightActions)};
  }

  PreflightResult implResult = preflightImpl(data, resolvedArgs, messageHandler, shouldCancel, executionContext);
  for(auto&& warning : warnings)
  {
    implResult.output_actions.warnings().push_back(std::move(warning));
  }

  // Preserve a preflight failure when cancellation is observed after preflight returns.
  if(shouldCancel && implResult.output_actions.valid())
  {
    Result<OutputActions> cancellationResult = MakeErrorResult<OutputActions>(-1, "Filter cancelled");
    cancellationResult.warnings() = std::move(implResult.output_actions.warnings());
    return {.output_actions = std::move(cancellationResult), .output_values = std::move(implResult.output_values)};
  }

  return implResult;
}

IFilter::ExecuteResult IFilter::execute(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* pipelineNode, const MessageHandler& messageHandler,
                                        const std::atomic_bool& shouldCancel, const ExecutionContext& executionContext) const
{
  PreflightResult preflightResult = preflight(dataStructure, filterArgs, messageHandler, shouldCancel, executionContext);
  if(preflightResult.output_actions.invalid())
  {
    return ExecuteResult{.result = ConvertResult(std::move(preflightResult.output_actions)), .output_values = std::move(preflightResult.output_values)};
  }

  OutputActions outputActions = std::move(preflightResult.output_actions.value());

  Result<> outputActionsResult = ConvertResult(std::move(preflightResult.output_actions));

  std::vector<DataObject::IdType> outputIds;
  Result<> actionsResult = ApplyExecutionActions(outputActions.actions, dataStructure, outputIds);

  Result<> preflightActionsResult = MergeResults(std::move(outputActionsResult), std::move(actionsResult));

  if(preflightActionsResult.invalid())
  {
    return ExecuteResult{.result = std::move(preflightActionsResult), .output_values = std::move(preflightResult.output_values)};
  }

  Parameters params = parameters();
  // Preflight already reports argument-resolution warnings.
  auto [resolvedArgs, warnings] = GetResolvedArgs(filterArgs, params, *this, executionContext);

  Result<> executeImplResult;
  try
  {
    executeImplResult = executeImpl(dataStructure, resolvedArgs, pipelineNode, messageHandler, shouldCancel, executionContext);
  } catch(const std::bad_alloc&)
  {
    // Convert catchable allocation failures to a pipeline error. Formatting the
    // detailed message can allocate, so a nested fallback protects this handler.
    // Linux heuristic overcommit can invoke the OOM killer without std::bad_alloc.
    // Earlier output arrays can remain uninitialized. The pipeline executor owns
    // rollback after an execution error.
    std::string message;
    try
    {
      message = fmt::format("Filter '{}' ran out of memory while executing. "
                            "Consider enabling out-of-core storage or reducing the data size.",
                            humanName());
    } catch(...)
    {
      message = "A filter ran out of memory while executing.";
    }
    return ExecuteResult{.result = MergeResults(std::move(preflightActionsResult), MakeErrorResult(-272, std::move(message))), .output_values = std::move(preflightResult.output_values)};
  } catch(const std::exception& e)
  {
    // Backstop any other exception that escapes executeImpl. The backstop converts an escaped
    // exception to an error, which keeps the process alive and prevents a false success.
    // Formatting the detailed message allocates and calls back into the filter.
    // A nested fallback protects this handler.
    std::string message;
    try
    {
      message = fmt::format("{}: unhandled exception during execution: {}", name(), e.what());
    } catch(...)
    {
      message = "A filter reported an unhandled exception during execution.";
    }
    executeImplResult = MakeErrorResult(-2, std::move(message));
  } catch(...)
  {
    // Backstop for a throw that does not derive from std::exception, such as an HDF5 C++
    // exception, a third-party library type, or a bare throw. Without this the exception
    // escapes into std::terminate and the user never learns why the pipeline stopped.
    // Formatting the detailed message allocates and calls back into the filter, so a nested
    // fallback protects this handler.
    std::string message;
    try
    {
      message = fmt::format("{}: unhandled non-standard exception during execution", name());
    } catch(...)
    {
      message = "A filter reported an unhandled non-standard exception during execution.";
    }
    executeImplResult = MakeErrorResult(-2, std::move(message));
  }
  // A cancellation must not bury a failure that already happened, so the cancellation
  // error is only reported when execution itself succeeded.
  if(shouldCancel && executeImplResult.valid())
  {
    return ExecuteResult{.result = MergeResults(std::move(preflightActionsResult), MakeErrorResult(-1, "Filter cancelled")), .output_values = std::move(preflightResult.output_values)};
  }

  Result<> preflightActionsExecuteResult = MergeResults(std::move(preflightActionsResult), std::move(executeImplResult));

  if(preflightActionsExecuteResult.invalid())
  {
    return ExecuteResult{.result = std::move(preflightActionsExecuteResult), .output_values = std::move(preflightResult.output_values)};
  }
  Result<> deferredActionsResult = ApplyExecutionActions(outputActions.deferred_actions, dataStructure, outputIds);
  Result<> postDeferredResult = MergeResults(std::move(preflightActionsExecuteResult), std::move(deferredActionsResult));
  if(shouldCancel && postDeferredResult.valid())
  {
    postDeferredResult = MergeResults(std::move(postDeferredResult), MakeErrorResult(-1, "Filter cancelled"));
  }
  if(postDeferredResult.invalid())
  {
    return ExecuteResult{.result = std::move(postDeferredResult), .output_values = std::move(preflightResult.output_values)};
  }

  Result<> geometryValidationResult = dataStructure.validateGeometries();
  Result<> attributeMatrixValidationResult = dataStructure.validateAttributeMatrices();
  Result<> validationResult = MergeResults(std::move(geometryValidationResult), std::move(attributeMatrixValidationResult));
  if(validationResult.valid())
  {
    for(const auto& path : outputActions.execution_dependent_paths)
    {
      const auto* objectPtr = dataStructure.getData(path);
      const auto* matrixPtr = dynamic_cast<const AttributeMatrix*>(objectPtr);
      if(matrixPtr == nullptr && dynamic_cast<const IArray*>(objectPtr) == nullptr)
      {
        validationResult = MakeErrorResult(TupleShapeType::k_InvalidArray, fmt::format("Expected a final array or attribute matrix at '{}'.", path.toString()));
        break;
      }
      outputIds.push_back(objectPtr->getId());
      if(matrixPtr != nullptr)
      {
        for(const auto& [id, child] : matrixPtr->getDataMap())
        {
          outputIds.push_back(id);
        }
      }
    }
    validationResult = MergeResults(std::move(validationResult), dataStructure.validateResolvedTupleShapes(outputIds));
  }

  Result<> finalResult = MergeResults(std::move(postDeferredResult), std::move(validationResult));

  return ExecuteResult{.result = std::move(finalResult), .output_values = std::move(preflightResult.output_values)};
}

nlohmann::json IFilter::toJson(const Arguments& args) const
{
  nlohmann::json json;
  json["parameters_version"] = parametersVersion();
  Parameters params = parameters();
  for(const auto& [name, param] : params)
  {
    try
    {
      nlohmann::json parameterJson;
      if(args.contains(name))
      {
        parameterJson = param->toJson(args.at(name));
      }
      else
      {
        parameterJson = param->toJson(param->defaultValue());
      }
      json[name] = std::move(parameterJson);
    } catch(const std::exception& e)
    {
      throw std::runtime_error(fmt::format("While serializing the filter '{}' to JSON an exception was thrown with message:\n {}", className(), e.what()));
    }
  }
  return json;
}

Result<Arguments> IFilter::fromJson(const nlohmann::json& json) const
{
  Parameters params = parameters();
  Arguments args;
  std::vector<Error> errors;
  std::vector<Warning> warnings;

  std::vector<std::string> paramKeyNotFound;
  std::vector<std::string> jsonKeyNotFound;

  // Missing keys use parameter defaults so older pipelines remain loadable.
  for(const auto& [name, param] : params)
  {
    if(!json.contains(name))
    {
      warnings.push_back(Warning{.code = -5432, .message = fmt::format("Parameter key not found in JSON for filter: '{}'\n    Parameter Key '{}' missing from the JSON", className(), name)});
      args.insert(name, param->defaultValue());
      paramKeyNotFound.push_back(name);
      continue;
    }
    const auto& jsonValue = json[name];
    Result<std::any> jsonResult = param->fromJson(jsonValue);
    MoveResult(jsonResult, errors, warnings);
    if(jsonResult.invalid())
    {
      continue;
    }
    args.insert(name, std::move(jsonResult.value()));
  }

  // Unknown keys become warnings instead of preventing compatible pipeline loads.
  for(const auto& [key, val] : json.items())
  {
    if(key != "parameters_version" && !params.contains(key))
    {
      warnings.push_back(Warning{
          .code = -5433, .message = fmt::format("JSON has parameter key that does not exist in filter '{}' parameter key set.\n    JSON Key '{}' missing from the parameter list", className(), key)});
      jsonKeyNotFound.push_back(key);
    }
  }

  // Suggest closest known parameter keys for unknown JSON keys. The heuristic can
  // produce an unrelated suggestion.
  auto bestMatches = string_utilities::FindBestMatches(jsonKeyNotFound, paramKeyNotFound);
  for(const auto& match : bestMatches)
  {
    if(!std::get<0>(match).empty() && !std::get<1>(match).empty())
    {
      warnings.push_back(
          Warning{.code = -5434,
                  .message = fmt::format("Filter '{}': JSON Parameter Warning\n    JSON Parameter Key '{}' is not an accepted Parameter Key for the filter. Closest match is "
                                         "'{}' with a match distance of {}.\n    Suggested change is '{}' ==> '{}' (This is *ONLY* a suggestion.)\n    You can open the pipeline file in a "
                                         "text editor and make the changes if those changes make sense.",
                                         className(), std::get<0>(match), std::get<1>(match), std::get<2>(match), std::get<0>(match), std::get<1>(match))});
    }
  }

  if(!errors.empty())
  {
    Result<Arguments> result;
    result.expected = nonstd::make_unexpected(std::move(errors));
    return result;
  }

  return {std::move(args), std::move(warnings)};
}

std::vector<std::string> IFilter::defaultTags() const
{
  return {};
}

Arguments IFilter::getDefaultArguments() const
{
  Arguments args;

  for(const auto& [key, param] : parameters())
  {
    args.insertOrAssign(key, param->defaultValue());
  }

  return args;
}
} // namespace nx::core
