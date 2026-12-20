#include "CopyDataObjectFilter.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/BaseGroup.hpp"
#include "simplnx/Filter/Actions/CopyDataObjectAction.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/MultiPathSelectionParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Utilities/DataGroupUtilities.hpp"

#include "simplnx/Utilities/SIMPLConversion.hpp"

namespace nx::core
{

//------------------------------------------------------------------------------
std::string CopyDataObjectFilter::name() const
{
  return FilterTraits<CopyDataObjectFilter>::name;
}

//------------------------------------------------------------------------------
std::string CopyDataObjectFilter::className() const
{
  return FilterTraits<CopyDataObjectFilter>::className;
}

//------------------------------------------------------------------------------
Uuid CopyDataObjectFilter::uuid() const
{
  return FilterTraits<CopyDataObjectFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string CopyDataObjectFilter::humanName() const
{
  return "Copy Data Object";
}

//------------------------------------------------------------------------------
std::vector<std::string> CopyDataObjectFilter::defaultTags() const
{
  return {className(), "Copy", "Data Management", "Memory Management", "Data Structure", "Duplicate"};
}

//------------------------------------------------------------------------------
Parameters CopyDataObjectFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseNewParent_Key, "Copy to New Parent", "Copy all the DataObjects to a different Group", false));
  params.insert(std::make_unique<DataGroupSelectionParameter>(k_NewPath_Key, "New Parent Destination", "DataPath to parent Group in which to store the copied DataObject(s)", DataPath{},
                                                              BaseGroup::GetAllGroupTypes()));
  params.insert(std::make_unique<StringParameter>(k_NewPathSuffix_Key, "Copied Object(s) Suffix", "Suffix string to be appended to each copied DataObject. Can be blank.", "_COPY"));

  params.insertSeparator(Parameters::Separator{"Input Data Objects"});
  params.insert(std::make_unique<MultiPathSelectionParameter>(k_DataPath_Key, "Objects to copy", "A list of DataPaths to the DataObjects to be copied", MultiPathSelectionParameter::ValueType{}));

  params.linkParameters(k_UseNewParent_Key, k_NewPath_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType CopyDataObjectFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType CopyDataObjectFilter::clone() const
{
  return std::make_unique<CopyDataObjectFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult CopyDataObjectFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                             const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto dataArrayPaths = filterArgs.value<MultiPathSelectionParameter::ValueType>(k_DataPath_Key);
  auto useNewParent = filterArgs.value<bool>(k_UseNewParent_Key);
  auto suffix = filterArgs.value<std::string>(k_NewPathSuffix_Key);

  if(!useNewParent && suffix.empty())
  {
    return {.output_actions = MakeErrorResult<OutputActions>(-27360, "Copied Object(s) have the same parent as original data but the suffix is empty."), .output_values = {}};
  }

  Result<OutputActions> resultOutputActions;

  for(const auto& dataArrayPath : dataArrayPaths)
  {
    DataPath parentPath = dataArrayPath.getParent();
    if(useNewParent)
    {
      parentPath = filterArgs.value<DataPath>(k_NewPath_Key);
      // Scope AM check since we fully expect it to be a nullptr
      {
        const auto* possibleAmPtr = dataStructure.getDataAs<AttributeMatrix>(parentPath);
        if(possibleAmPtr != nullptr)
        {
          for(const auto& path : dataArrayPaths)
          {
            const auto* possibleIArrayPtr = dataStructure.getDataAs<IArray>(path);
            if(possibleIArrayPtr != nullptr)
            {
              if(possibleAmPtr->getShape().compareShape(possibleIArrayPtr->getTupleShape()) == ShapeComparison::Different)
              {
                resultOutputActions.warnings().push_back(Warning{
                    .code = -27361,
                    .message = fmt::format("The tuple dimensions of {} [{}] do not match the AttributeMatrix {} tuple dimensions [{}]. This could result in a runtime error if the sizing remains "
                                           "the same at time of this filters execution. Proceed with caution.",
                                           possibleIArrayPtr->getName(), FormatTupleCount(possibleIArrayPtr->getNumberOfTuples()), possibleAmPtr->getName(),
                                           FormatTupleCount(possibleAmPtr->getNumberOfTuples()))});
              }
            }
          }
        }
      }
    }
    std::string newTargetName = dataArrayPath.getTargetName() + suffix;
    DataPath newDataPath = parentPath.createChildPath(newTargetName);

    std::vector<DataPath> allCreatedPaths = {newDataPath};
    if(dataStructure.getDataAs<BaseGroup>(dataArrayPath) != nullptr)
    {
      const auto pathsToBeCopied = GetAllChildDataPathsRecursive(dataStructure, dataArrayPath);
      if(pathsToBeCopied.has_value())
      {
        for(const auto& sourcePath : pathsToBeCopied.value())
        {
          Result<DataPath> createdPathResult = RebaseChildDataPath(sourcePath, dataArrayPath, newDataPath);
          if(createdPathResult.invalid())
          {
            return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(createdPathResult))};
          }
          allCreatedPaths.push_back(std::move(createdPathResult.value()));
        }
      }
    }
    auto action = std::make_unique<CopyDataObjectAction>(dataArrayPath, newDataPath, allCreatedPaths);
    resultOutputActions.value().appendAction(std::move(action));
  }

  return {.output_actions = std::move(resultOutputActions)};
}

//------------------------------------------------------------------------------
Result<> CopyDataObjectFilter::executeImpl(DataStructure& /*dataStructure*/, const Arguments& /*filterArgs*/, const PipelineFilter* /*pipelineNode*/, const MessageHandler& /*messageHandler*/,
                                           const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  return {};
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_ObjectToCopyKey = "ObjectToCopy";
constexpr StringLiteralType k_DataContainerToCopyKey = "DataContainerToCopy";
constexpr StringLiteralType k_AttributeMatrixToCopyKey = "AttributeMatrixToCopy";
constexpr StringLiteralType k_AttributeArrayToCopyKey = "AttributeArrayToCopy";
constexpr StringLiteralType k_CopiedObjectNameKey = "CopiedObjectName";
} // namespace simpl
} // namespace

Result<Arguments> CopyDataObjectFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = CopyDataObjectFilter().getDefaultArguments();

  std::vector<Result<>> results;

  switch(json[simpl::k_ObjectToCopyKey].get<int32>())
  {
  case 0:
    results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::SingleToMultiDataPathSelectionFilterParameterConverter>(args, json, simpl::k_DataContainerToCopyKey, k_DataPath_Key));
    break;
  case 1:
    results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::SingleToMultiDataPathSelectionFilterParameterConverter>(args, json, simpl::k_AttributeMatrixToCopyKey, k_DataPath_Key));
    break;
  case 2:
    results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::SingleToMultiDataPathSelectionFilterParameterConverter>(args, json, simpl::k_AttributeArrayToCopyKey, k_DataPath_Key));
    break;
  default:
    return MakeErrorResult<Arguments>(-2456, "Invalid DataObject type to copy");
  }

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::StringFilterParameterConverter>(args, json, simpl::k_CopiedObjectNameKey, k_NewPathSuffix_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
