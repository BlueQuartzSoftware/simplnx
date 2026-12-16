#include "Output.hpp"

#include "simplnx/Common/StaleFileError.hpp"

using namespace nx::core;

namespace nx::core
{
Result<> OutputActions::ApplyActions(nonstd::span<const AnyDataActionType> actions, DataStructure& dataStructure, IDataAction::Mode mode)
{
  std::vector<Error> errors;
  std::vector<Warning> warnings;
  for(const auto& action : actions)
  {
    Result<> actionResult;
    try
    {
      actionResult = action->apply(dataStructure, mode);
    } catch(const StaleFileError& error)
    {
      // Copies read their sources inside actions, so a replaced source can surface here as well as in executeImpl().
      actionResult = MakeErrorResult(error.code(), error.what());
    }
    if(!ExtractResult(std::move(actionResult), errors, warnings))
    {
      break;
    }
  }
  Result<> result = errors.empty() ? Result<>{} : Result<>{nonstd::make_unexpected(std::move(errors))};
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
  Result<> deferredActionsResult = applyDeferred(dataStructure, mode);
  return MergeResults(std::move(regularActionsResult), std::move(deferredActionsResult));
}
} // namespace nx::core
