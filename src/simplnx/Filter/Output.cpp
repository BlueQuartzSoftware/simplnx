#include "Output.hpp"

using namespace nx::core;

namespace nx::core
{
Result<> OutputActions::ApplyActions(nonstd::span<const AnyDataActionType> actions, DataStructure& dataStructure, IDataAction::Mode mode)
{
  std::vector<Error> errors;
  std::vector<Warning> warnings;
  for(const auto& action : actions)
  {
    Result<> actionResult = action->apply(dataStructure, mode);
    if(!ExtractResult(std::move(actionResult), errors, warnings))
    {
      Result<> failure{nonstd::make_unexpected(std::move(errors))};
      failure.warnings() = std::move(warnings);
      return failure;
    }
  }
  Result<> result;
  result.warnings() = std::move(warnings);
  return result;
}

Result<> OutputActions::applyRegular(DataStructure& dataStructure, IDataAction::Mode mode) const
{
  return ApplyActions(actions, dataStructure, mode);
}

Result<> OutputActions::applyDeferred(DataStructure& dataStructure, IDataAction::Mode mode) const
{
  return ApplyActions(deferred_actions, dataStructure, mode);
}

Result<> OutputActions::applyAll(DataStructure& dataStructure, IDataAction::Mode mode) const
{
  Result<> regularActionsResult = applyRegular(dataStructure, mode);
  if(regularActionsResult.invalid())
  {
    return regularActionsResult;
  }
  Result<> result = MergeResults(std::move(regularActionsResult), applyDeferred(dataStructure, mode));
  if(result.valid() && mode == IDataAction::Mode::Preflight && !execution_dependent_paths.empty())
  {
    return MergeResults(std::move(result), dataStructure.markTupleShapesExecutionDependent(execution_dependent_paths));
  }
  return result;
}
} // namespace nx::core
