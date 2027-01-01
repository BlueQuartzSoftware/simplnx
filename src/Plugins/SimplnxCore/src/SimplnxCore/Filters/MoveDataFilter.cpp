#include "MoveDataFilter.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/BaseGroup.hpp"
#include "simplnx/Filter/Actions/MoveDataAction.hpp"
#include "simplnx/Parameters/AttributeMatrixSelectionParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/MultiPathSelectionParameter.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

namespace nx::core
{
//------------------------------------------------------------------------------
std::string MoveDataFilter::name() const
{
  return FilterTraits<MoveDataFilter>::name;
}

//------------------------------------------------------------------------------
std::string MoveDataFilter::className() const
{
  return FilterTraits<MoveDataFilter>::className;
}

//------------------------------------------------------------------------------
Uuid MoveDataFilter::uuid() const
{
  return FilterTraits<MoveDataFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string MoveDataFilter::humanName() const
{
  return "Move Data";
}

//------------------------------------------------------------------------------
std::vector<std::string> MoveDataFilter::defaultTags() const
{
  return {className(), "Move", "Memory Management", "Data Management", "Data Structure"};
}

//------------------------------------------------------------------------------
Parameters MoveDataFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<MultiPathSelectionParameter>(k_SourceDataPaths_Key, "Data to Move", "The complete paths to the data object(s) to be moved", MultiPathSelectionParameter::ValueType{}));
  params.insert(std::make_unique<DataGroupSelectionParameter>(k_DestinationParentPath_Key, "New Parent", "The complete path to the parent data object to which the data will be moved", DataPath(),
                                                              BaseGroup::GetAllGroupTypes()));
  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType MoveDataFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType MoveDataFilter::clone() const
{
  return std::make_unique<MoveDataFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult MoveDataFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                       const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto dataPaths = filterArgs.value<MultiPathSelectionParameter::ValueType>(k_SourceDataPaths_Key);
  auto newParentPath = filterArgs.value<DataPath>(k_DestinationParentPath_Key);

  Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  // Scope AM check since we fully expect it to be a nullptr
  {
    const auto* possibleAmPtr = dataStructure.getDataAs<AttributeMatrix>(newParentPath);
    if(possibleAmPtr != nullptr)
    {
      for(const auto& path : dataPaths)
      {
        const auto* possibleIArrayPtr = dataStructure.getDataAs<IArray>(path);
        if(possibleIArrayPtr != nullptr)
        {
          if(possibleAmPtr->getShape().compareShape(possibleIArrayPtr->getTupleShape()) == ShapeComparison::Different)
          {
            resultOutputActions.warnings().push_back(Warning{.code = -69250,
                                                             .message = fmt::format("The tuple dimensions of {} [{}] do not match the AttributeMatrix {} tuple dimensions [{}]. This could result in a "
                                                                                    "runtime error if the sizing remains the same at time of this filters execution. Proceed with caution.",
                                                                                    possibleIArrayPtr->getName(), FormatTupleCount(possibleIArrayPtr->getNumberOfTuples()), possibleAmPtr->getName(),
                                                                                    FormatTupleCount(possibleAmPtr->getNumberOfTuples()))});
          }
        }
      }
    }
  }

  for(const auto& dataPath : dataPaths)
  {
    auto moveDataAction = std::make_unique<MoveDataAction>(dataPath, newParentPath);
    resultOutputActions.value().appendAction(std::move(moveDataAction));
  }

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> MoveDataFilter::executeImpl(DataStructure& /*dataStructure*/, const Arguments& /*filterArgs*/, const PipelineFilter* /*pipelineNode*/, const MessageHandler& /*messageHandler*/,
                                     const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  return {};
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_WhatToMoveKey = "WhatToMove";
constexpr StringLiteralType k_AttributeMatrixSourceKey = "AttributeMatrixSource";
constexpr StringLiteralType k_DataContainerDestinationKey = "DataContainerDestination";
constexpr StringLiteralType k_DataArraySourceKey = "DataArraySource";
constexpr StringLiteralType k_AttributeMatrixDestinationKey = "AttributeMatrixDestination";
} // namespace simpl
} // namespace

Result<Arguments> MoveDataFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = MoveDataFilter().getDefaultArguments();

  std::vector<Result<>> results;

  if(json[simpl::k_WhatToMoveKey].get<int32>() == 0)
  {
    results.push_back(
        simpl_conversion::ConvertParameter<simpl_conversion::SingleToMultiDataPathSelectionFilterParameterConverter>(args, json, simpl::k_AttributeMatrixSourceKey, k_SourceDataPaths_Key));
    results.push_back(
        simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_DataContainerDestinationKey, k_DestinationParentPath_Key));
  }
  else
  {
    results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::SingleToMultiDataPathSelectionFilterParameterConverter>(args, json, simpl::k_DataArraySourceKey, k_SourceDataPaths_Key));
    results.push_back(
        simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixSelectionFilterParameterConverter>(args, json, simpl::k_AttributeMatrixDestinationKey, k_DestinationParentPath_Key));
  }

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
