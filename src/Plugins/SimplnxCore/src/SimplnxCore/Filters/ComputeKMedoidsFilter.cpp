#include "ComputeKMedoidsFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/ComputeKMedoids.hpp"

#include "simplnx/Common/TypeTraits.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateAttributeMatrixAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Utilities/ClusteringUtilities.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"

#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <limits>
#include <random>

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ComputeKMedoidsFilter::name() const
{
  return FilterTraits<ComputeKMedoidsFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ComputeKMedoidsFilter::className() const
{
  return FilterTraits<ComputeKMedoidsFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ComputeKMedoidsFilter::uuid() const
{
  return FilterTraits<ComputeKMedoidsFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ComputeKMedoidsFilter::humanName() const
{
  return "Compute K Medoids";
}

//------------------------------------------------------------------------------
std::vector<std::string> ComputeKMedoidsFilter::defaultTags() const
{
  return {className(), "DREAM3D Review", "Clustering"};
}

//------------------------------------------------------------------------------
Parameters ComputeKMedoidsFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Random Number Seed Parameters"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseSeed_Key, "Use Seed for Random Generation", "When true the user will be able to put in a seed for random generation", false));
  params.insert(std::make_unique<NumberParameter<uint64>>(k_SeedValue_Key, "Seed Value", "The seed fed into the random generator", std::mt19937::default_seed));
  params.insert(std::make_unique<DataObjectNameParameter>(k_SeedArrayName_Key, "Stored Seed Value Array Name", "Name of array holding the seed value", "ComputeKMedoids SeedValue"));

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseMask_Key, "Use Mask Array", "Specifies whether or not to use a mask array", false));
  params.insert(std::make_unique<ArraySelectionParameter>(k_MaskArrayPath_Key, "Mask Array", "DataPath to the boolean or uint8 mask array. Values that are true will mark that cell/point as usable.",
                                                          DataPath{}, GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::boolean, DataType::uint8},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insert(std::make_unique<UInt64ParameterType>(k_InitClusters_Key, "Number of Clusters", "This will be the tuple size for Cluster Attribute Matrix and the values within", 0));
  params.insert(std::make_unique<ChoicesParameter>(
      k_DistanceMetric_Key, "Distance Metric", "Distance Metric type to be used for calculations", to_underlying(cluster_utilities::DistanceMetric::Euclidean),
      ChoicesParameter::ChoicesType{"Euclidean", "Squared Euclidean", "Manhattan", "Cosine", "Pearson", "Squared Pearson"})); // Choice order matches ClusterUtilities::DistanceMetric values.

  params.insertSeparator(Parameters::Separator{"Input Data Objects"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_SelectedArrayPath_Key, "Attribute Array to Cluster", "The array to find the medoids for", DataPath{}, GetDataArrayOnlyTypes(),
                                                          nx::core::GetAllNumericTypes()));

  params.insertSeparator(Parameters::Separator{"Output Data Object(s)"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_FeatureIdsArrayName_Key, "Cluster Ids Array Name", "name of the ids array to be created in Attribute Array to Cluster's parent group",
                                                          "Cluster Ids"));
  params.insert(std::make_unique<DataGroupCreationParameter>(k_FeatureAMPath_Key, "Cluster Attribute Matrix", "name and path of Attribute Matrix to hold Cluster Data", DataPath{}));
  params.insert(std::make_unique<DataObjectNameParameter>(k_MedoidsArrayName_Key, "Cluster Medoids Array Name", "name of the medoids array to be created in Cluster Attribute Matrix", "Medoids"));

  params.linkParameters(k_UseMask_Key, k_MaskArrayPath_Key, true);
  params.linkParameters(k_UseSeed_Key, k_SeedValue_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ComputeKMedoidsFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ComputeKMedoidsFilter::clone() const
{
  return std::make_unique<ComputeKMedoidsFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ComputeKMedoidsFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                              const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pInitClustersValue = filterArgs.value<uint64>(k_InitClusters_Key);
  auto pSelectedArrayPathValue = filterArgs.value<DataPath>(k_SelectedArrayPath_Key);
  auto pFeatureIdsArrayNameValue = filterArgs.value<std::string>(k_FeatureIdsArrayName_Key);
  auto pFeatureAMPathValue = filterArgs.value<DataPath>(k_FeatureAMPath_Key);
  auto pMedoidsArrayNameValue = filterArgs.value<std::string>(k_MedoidsArrayName_Key);
  auto pSeedArrayNameValue = filterArgs.value<std::string>(k_SeedArrayName_Key);

  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  const auto& clusterArray = dataStructure.getDataRefAs<IDataArray>(pSelectedArrayPathValue);
  if(pInitClustersValue == 0 || pInitClustersValue >= static_cast<uint64>(std::numeric_limits<int32>::max()) || pInitClustersValue == std::numeric_limits<uint64>::max())
  {
    return MakePreflightErrorResult(-7585, "The number of initial clusters must be between 1 and INT32_MAX - 1.");
  }
  if(clusterArray.getNumberOfComponents() == 0 || (pInitClustersValue + 1) > std::numeric_limits<usize>::max() ||
     static_cast<usize>(pInitClustersValue + 1) > std::numeric_limits<usize>::max() / clusterArray.getNumberOfComponents())
  {
    return MakePreflightErrorResult(-7586, "The medoids output dimensions overflow the supported address range.");
  }

  if(filterArgs.value<bool>(k_UseMask_Key))
  {
    const auto maskPath = filterArgs.value<DataPath>(k_MaskArrayPath_Key);
    if(CheckArraysHaveSameTupleCount(dataStructure, {pSelectedArrayPathValue, maskPath}) == ShapeComparison::Different)
    {
      const auto& maskArray = dataStructure.getDataRefAs<IArray>(maskPath);
      return MakePreflightErrorResult(
          -7589, fmt::format("**Attribute Array to Cluster** DataArray '{}' has {} tuples, but **Mask Array** DataArray '{}' has {} tuples. Select DataArrays with the same number of tuples.",
                             pSelectedArrayPathValue.toString(), FormatTupleCount(clusterArray.getNumberOfTuples()), maskPath.toString(), FormatTupleCount(maskArray.getNumberOfTuples())));
    }
  }

  {
    auto createAction =
        std::make_unique<CreateArrayAction>(DataType::int32, clusterArray.getTupleShape(), std::vector<usize>{1}, pSelectedArrayPathValue.replaceName(pFeatureIdsArrayNameValue), "", "0");
    resultOutputActions.value().appendAction(std::move(createAction));
  }

  const TupleShapeType tupDims({pInitClustersValue + 1});
  {
    auto createAction = std::make_unique<CreateAttributeMatrixAction>(pFeatureAMPathValue, tupDims);
    resultOutputActions.value().appendAction(std::move(createAction));
  }
  {
    auto createAction = std::make_unique<CreateArrayAction>(clusterArray.getDataType(), tupDims, clusterArray.getComponentShape(), pFeatureAMPathValue.createChildPath(pMedoidsArrayNameValue));
    resultOutputActions.value().appendAction(std::move(createAction));
  }

  {
    auto createAction = std::make_unique<CreateArrayAction>(DataType::uint64, TupleShapeType({1}), std::vector<usize>{1}, DataPath({pSeedArrayNameValue}));
    resultOutputActions.value().appendAction(std::move(createAction));
  }

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ComputeKMedoidsFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                            const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  auto seed = filterArgs.value<std::mt19937_64::result_type>(k_SeedValue_Key);
  if(!filterArgs.value<bool>(k_UseSeed_Key))
  {
    seed = static_cast<std::mt19937_64::result_type>(std::chrono::steady_clock::now().time_since_epoch().count());
  }

  // The seed output records the value used for reproducible clustering.
  dataStructure.getDataRefAs<UInt64ArrayType>(DataPath({filterArgs.value<std::string>(k_SeedArrayName_Key)}))[0] = seed;

  KMedoidsInputValues inputValues;

  inputValues.init_clusters = filterArgs.value<uint64>(k_InitClusters_Key);
  inputValues.distance_metric = static_cast<cluster_utilities::DistanceMetric>(filterArgs.value<ChoicesParameter::ValueType>(k_DistanceMetric_Key));
  inputValues.use_mask = filterArgs.value<bool>(k_UseMask_Key);
  inputValues.mask_array_path = filterArgs.value<DataPath>(k_MaskArrayPath_Key);
  inputValues.medoids_array_path = filterArgs.value<DataPath>(k_FeatureAMPath_Key).createChildPath(filterArgs.value<std::string>(k_MedoidsArrayName_Key));
  inputValues.seed = seed;

  inputValues.clustering_array_path = filterArgs.value<DataPath>(k_SelectedArrayPath_Key);
  inputValues.feature_ids_array_path = inputValues.clustering_array_path.replaceName(filterArgs.value<std::string>(k_FeatureIdsArrayName_Key));

  return ComputeKMedoids(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_InitClustersKey = "InitClusters";
constexpr StringLiteralType k_DistanceMetricKey = "DistanceMetric";
constexpr StringLiteralType k_UseMaskKey = "UseMask";
constexpr StringLiteralType k_UseRandomSeedKey = "UseRandomSeed";
constexpr StringLiteralType k_RandomSeedValueKey = "RandomSeedValue";
constexpr StringLiteralType k_SelectedArrayPathKey = "SelectedArrayPath";
constexpr StringLiteralType k_MaskArrayPathKey = "MaskArrayPath";
constexpr StringLiteralType k_FeatureIdsArrayNameKey = "FeatureIdsArrayName";
constexpr StringLiteralType k_FeatureAttributeMatrixNameKey = "FeatureAttributeMatrixName";
constexpr StringLiteralType k_MedoidsArrayNameKey = "MedoidsArrayName";
} // namespace simpl
} // namespace

Result<Arguments> ComputeKMedoidsFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ComputeKMedoidsFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::IntFilterParameterConverter<uint64>>(args, json, simpl::k_InitClustersKey, k_InitClusters_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::ChoiceFilterParameterConverter>(args, json, simpl::k_DistanceMetricKey, k_DistanceMetric_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedBooleanFilterParameterConverter>(args, json, simpl::k_UseMaskKey, k_UseMask_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedBooleanFilterParameterConverter>(args, json, simpl::k_UseRandomSeedKey, k_UseSeed_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::StringToIntFilterParameterConverter<uint64>>(args, json, simpl::k_RandomSeedValueKey, k_SeedValue_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SelectedArrayPathKey, k_SelectedArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_MaskArrayPathKey, k_MaskArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::StringFilterParameterConverter>(args, json, simpl::k_FeatureIdsArrayNameKey, k_FeatureIdsArrayName_Key));
  results.push_back(simpl_conversion::Convert2Parameters<simpl_conversion::AMPathBuilderFilterParameterConverter>(args, json, simpl::k_SelectedArrayPathKey, simpl::k_FeatureAttributeMatrixNameKey,
                                                                                                                  k_FeatureAMPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::StringFilterParameterConverter>(args, json, simpl::k_MedoidsArrayNameKey, k_MedoidsArrayName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
