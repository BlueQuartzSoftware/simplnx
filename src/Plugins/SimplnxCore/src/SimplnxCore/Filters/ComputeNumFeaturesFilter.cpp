#include "ComputeNumFeaturesFilter.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/AttributeMatrixSelectionParameter.hpp"

#include "simplnx/Utilities/SIMPLConversion.hpp"

#include "simplnx/Parameters/DataObjectNameParameter.hpp"

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ComputeNumFeaturesFilter::name() const
{
  return FilterTraits<ComputeNumFeaturesFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ComputeNumFeaturesFilter::className() const
{
  return FilterTraits<ComputeNumFeaturesFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ComputeNumFeaturesFilter::uuid() const
{
  return FilterTraits<ComputeNumFeaturesFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ComputeNumFeaturesFilter::humanName() const
{
  return "Compute Number of Features";
}

//------------------------------------------------------------------------------
std::vector<std::string> ComputeNumFeaturesFilter::defaultTags() const
{
  return {className(), "Statistics", "Morphological", "Find", "Generate", "Calculate", "Determine"};
}

//------------------------------------------------------------------------------
Parameters ComputeNumFeaturesFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Feature Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_FeaturePhasesArrayPath_Key, "Feature Phases", "Array specifying which Ensemble each Feature belongs",
                                                          DataPath({"DataContainer", "Feature Data", "Phases"}), GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::int32}, ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Input Ensemble Data"});
  params.insert(std::make_unique<AttributeMatrixSelectionParameter>(k_EnsembleAttributeMatrixPath_Key, "Ensemble Attribute Matrix",
                                                                    "The path to the ensemble attribute matrix where the number of features array will be stored",
                                                                    DataPath({"DataContainer", "Ensemble Data"})));

  params.insertSeparator(Parameters::Separator{"Output Ensemble Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_NumFeaturesArrayName_Key, "Number of Features", "The number of Features that belong to each Ensemble", "Number of Features"));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ComputeNumFeaturesFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ComputeNumFeaturesFilter::clone() const
{
  return std::make_unique<ComputeNumFeaturesFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ComputeNumFeaturesFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                 const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pFeaturePhasesArrayPathValue = filterArgs.value<DataPath>(k_FeaturePhasesArrayPath_Key);
  auto pEnsembleDataPathValue = filterArgs.value<DataPath>(k_EnsembleAttributeMatrixPath_Key);
  auto pNumFeaturesArrayPathValue = pEnsembleDataPathValue.createChildPath(filterArgs.value<std::string>(k_NumFeaturesArrayName_Key));

  PreflightResult preflightResult;
  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  const auto& cellEnsembleData = dataStructure.getDataRefAs<AttributeMatrix>(pEnsembleDataPathValue);

  auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::int32, cellEnsembleData.getShape(), std::vector<usize>{1}, pNumFeaturesArrayPathValue);
  resultOutputActions.value().appendAction(std::move(createArrayAction));

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ComputeNumFeaturesFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& /*messageHandler*/,
                                               const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pFeaturePhasesArrayPathValue = filterArgs.value<DataPath>(k_FeaturePhasesArrayPath_Key);
  auto pEnsembleDataPathValue = filterArgs.value<DataPath>(k_EnsembleAttributeMatrixPath_Key);
  auto pNumFeaturesArrayPathValue = pEnsembleDataPathValue.createChildPath(filterArgs.value<std::string>(k_NumFeaturesArrayName_Key));

  const auto& featurePhasesStore = dataStructure.getDataAs<Int32ArrayType>(pFeaturePhasesArrayPathValue)->getDataStoreRef();
  auto& numFeaturesStore = dataStructure.getDataAs<Int32ArrayType>(pNumFeaturesArrayPathValue)->getDataStoreRef();

  auto ensembleTupleCountResult = ResolveTupleCount(numFeaturesStore.getNumberOfTuples(), "feature counts");
  if(ensembleTupleCountResult.invalid())
  {
    return ConvertResult(std::move(ensembleTupleCountResult));
  }
  const usize ensembleTupleCount = ensembleTupleCountResult.value();
  auto featurePhasesStoreTuplesResult = ResolveTupleCount(featurePhasesStore.getNumberOfTuples(), "feature phases");
  if(featurePhasesStoreTuplesResult.invalid())
  {
    return ConvertResult(std::move(featurePhasesStoreTuplesResult));
  }
  const usize featurePhasesStoreTuples = featurePhasesStoreTuplesResult.value();
  for(usize index = 1; index < featurePhasesStoreTuples; index++)
  {
    const int32 phase = featurePhasesStore[index];
    if(phase < 0 || static_cast<usize>(phase) >= ensembleTupleCount)
    {
      return MakeErrorResult(-9740,
                             fmt::format("**Feature Phases** DataArray '{}' has value {} at tuple index {}, which is not a valid Ensemble index. The **Ensemble Attribute Matrix** has Ensemble tuple "
                                         "count {}. Each value must be a valid Ensemble index.",
                                         pFeaturePhasesArrayPathValue.toString(), phase, index, ensembleTupleCount));
    }
  }

  for(usize index = 1; index < featurePhasesStoreTuples; index++)
  {
    numFeaturesStore[featurePhasesStore[index]].inc();
  }
  return {};
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_FeaturePhasesArrayPathKey = "FeaturePhasesArrayPath";
constexpr StringLiteralType k_NumFeaturesArrayPathKey = "NumFeaturesArrayPath";
} // namespace simpl
} // namespace

Result<Arguments> ComputeNumFeaturesFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ComputeNumFeaturesFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_FeaturePhasesArrayPathKey, k_FeaturePhasesArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixSelectionFilterParameterConverter>(args, json, simpl::k_NumFeaturesArrayPathKey, k_EnsembleAttributeMatrixPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArrayCreationToDataObjectNameFilterParameterConverter>(args, json, simpl::k_NumFeaturesArrayPathKey, k_NumFeaturesArrayName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
