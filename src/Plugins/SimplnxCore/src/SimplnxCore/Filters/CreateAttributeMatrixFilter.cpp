#include "CreateAttributeMatrixFilter.hpp"

#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/Filter/Actions/CreateAttributeMatrixAction.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DynamicTableParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

namespace nx::core
{
std::string CreateAttributeMatrixFilter::name() const
{
  return FilterTraits<CreateAttributeMatrixFilter>::name;
}

std::string CreateAttributeMatrixFilter::className() const
{
  return FilterTraits<CreateAttributeMatrixFilter>::className;
}

Uuid CreateAttributeMatrixFilter::uuid() const
{
  return FilterTraits<CreateAttributeMatrixFilter>::uuid;
}

std::string CreateAttributeMatrixFilter::humanName() const
{
  return "Create Attribute Matrix";
}

//------------------------------------------------------------------------------
std::vector<std::string> CreateAttributeMatrixFilter::defaultTags() const
{
  return {className(), "Core", "Generation", "AttributeMatrix", "Create"};
}

Parameters CreateAttributeMatrixFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<DataGroupCreationParameter>(k_DataObjectPath, "DataObject Path", "The complete path to the Attribute Matrix being created", DataPath{}));

  DynamicTableInfo tableInfo;
  tableInfo.setRowsInfo(DynamicTableInfo::StaticVectorInfo(1));
  tableInfo.setColsInfo(DynamicTableInfo::DynamicVectorInfo(1, "DIM {}"));
  params.insert(std::make_unique<DynamicTableParameter>(k_TupleDims_Key, "Attribute Matrix Dimensions (Slowest to Fastest Dimensions)", "Slowest to Fastest Dimensions", tableInfo));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType CreateAttributeMatrixFilter::parametersVersion() const
{
  return 1;
}

IFilter::UniquePointerType CreateAttributeMatrixFilter::clone() const
{
  return std::make_unique<CreateAttributeMatrixFilter>();
}

IFilter::PreflightResult CreateAttributeMatrixFilter::preflightImpl(const DataStructure& /*dataStructure*/, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                    const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto dataObjectPath = filterArgs.value<DataPath>(k_DataObjectPath);
  auto tableData = filterArgs.value<DynamicTableParameter::ValueType>(k_TupleDims_Key);

  auto dimensions = ConvertDimensions(tableData.at(0), "Tuple", ZeroDimensionPolicy::Allow);
  if(dimensions.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(dimensions))};
  }
  auto tupleDims = TupleShapeType::Create(dimensions.value(), dataObjectPath.toString());
  if(tupleDims.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(tupleDims))};
  }

  auto action = std::make_unique<CreateAttributeMatrixAction>(dataObjectPath, tupleDims.value());

  OutputActions actions;
  actions.appendAction(std::move(action));

  return {.output_actions = {std::move(actions)}};
}

Result<> CreateAttributeMatrixFilter::executeImpl(DataStructure& /*dataStructure*/, const Arguments& /*filterArgs*/, const PipelineFilter* /*pipelineNode*/, const MessageHandler& /*messageHandler*/,
                                                  const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  return {};
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_TupleDimensionsKey = "TupleDimensions";
constexpr StringLiteralType k_CreatedAttributeMatrixKey = "CreatedAttributeMatrix";
} // namespace simpl
} // namespace

Result<Arguments> CreateAttributeMatrixFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args;

  std::vector<Result<>> results;

  // Attribute matrix type parameter is not applicable in NX
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DynamicTableFilterParameterConverter>(args, json, simpl::k_TupleDimensionsKey, k_TupleDims_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixCreationFilterParameterConverter>(args, json, simpl::k_CreatedAttributeMatrixKey, k_DataObjectPath));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
