#include "ComputeAvgOrientationsFilter.hpp"
#include "OrientationAnalysis/Filters/Algorithms/ComputeAvgOrientations.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/AttributeMatrixSelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"

#include "simplnx/Utilities/SIMPLConversion.hpp"

#include "simplnx/Parameters/DataObjectNameParameter.hpp"

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ComputeAvgOrientationsFilter::name() const
{
  return FilterTraits<ComputeAvgOrientationsFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ComputeAvgOrientationsFilter::className() const
{
  return FilterTraits<ComputeAvgOrientationsFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ComputeAvgOrientationsFilter::uuid() const
{
  return FilterTraits<ComputeAvgOrientationsFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ComputeAvgOrientationsFilter::humanName() const
{
  return "Compute Feature Average Orientations";
}

//------------------------------------------------------------------------------
std::vector<std::string> ComputeAvgOrientationsFilter::defaultTags() const
{
  return {className(), "Statistics", "Crystallography", "Find"};
}

//------------------------------------------------------------------------------
Parameters ComputeAvgOrientationsFilter::parameters() const
{
  Parameters params;

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseRodriguesAverage_Key, "Compute Rodrigues Average", "The original algorithm.", true));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseVonMisesFisher_Key, "Compute von Mises-Fisher Average", "The von Mises Fisher average algorithm.", false));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseWatson_Key, "Compute Watson Average", "The Watson average algorithm.", false));

  params.insertSeparator(Parameters::Separator{"Input Cell Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_CellFeatureIdsArrayPath_Key, "Cell Feature Ids", "Specifies to which feature each cell belongs.", DataPath({"Cell Data", "FeatureIds"}),
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_CellPhasesArrayPath_Key, "Cell Phases", "Specifies to which Ensemble each Cell belongs", DataPath({"Cell Data", "Phases"}),
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_CellQuatsArrayPath_Key, "Cell Quaternions", "Specifies the orientation of the Cell in quaternion representation",
                                                          DataPath({"Cell Data", "Quats"}), GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::float32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{4}}));
  params.insertSeparator(Parameters::Separator{"Input Ensemble Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_CrystalStructuresArrayPath_Key, "Crystal Structures", "Enumeration representing the crystal structure for each Ensemble",
                                                          DataPath({"Cell Ensemble Data", "CrystalStructures"}), GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{nx::core::DataType::uint32}, ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insertSeparator(Parameters::Separator{"Input Feature Data"});
  params.insert(std::make_unique<AttributeMatrixSelectionParameter>(k_CellFeatureAttributeMatrixPath_Key, "Feature Attribute Matrix", "The path to the cell feature attribute matrix",
                                                                    DataPath({"Cell Feature Data"})));
  params.insertSeparator(Parameters::Separator{"Output Feature Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_RodriguesQuatsArrayName_Key, "Average Rodrigues Quaternions",
                                                          "The name of the array specifying the average orientation based on the average Rodrigues vector of the Feature in quaternion representation",
                                                          "AvgQuats"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_RodriguesAvgEulerArrayName_Key, "Average Rodrigues Euler Angles",
                                                          "The name of the array specifying the orientation based on the average Rodrigues vector of each Feature in Bunge convention (Z-X-Z)",
                                                          "AvgEulerAngles"));

  params.insert(std::make_unique<DataObjectNameParameter>(
      k_VonMisesFisherAvgQuatsArrayName_Key, "Average von Mises-Fisher Quaternions",
      "The name of the array specifying the average orientation based on the von Mises-Fisher sampling of each Feature in quaternion representation", "vMF Avg Quats"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_VonMisesFisherAvgEulerArrayName_Key, "Average von Mises-Fisher Euler Angles",
                                                          "The name of the array specifying the average orientation based on the von Mises-Fisher sampling of each Feature in Bunge convention (Z-X-Z)",
                                                          "vMF Avg EulerAngles"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_VonMisesFisherKappaArrayName_Key, "von Mises-Fisher Kappa Values",
                                                          "The name of the array specifying the kappa values from the von Mises-Fisher sampling of each Feature", "vMF Kappas"));

  params.insert(std::make_unique<DataObjectNameParameter>(k_WatsonAvgQuatsArrayName_Key, "Average Watson Quaternions",
                                                          "The name of the array specifying the average orientation based on the Watson sampling of each Feature in quaternion representation",
                                                          "Watson Avg Quats"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_WatsonAvgEulerArrayName_Key, "Average Watson Angles",
                                                          "The name of the array specifying the average orientation based on the Watson sampling of each Feature in Bunge convention (Z-X-Z)",
                                                          "Watson Avg EulerAngles"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_WatsonKappaArrayName_Key, "Watson Kappa Values",
                                                          "The name of the array specifying the kappa values from the Watson sampling of each Feature", "Watson Kappas"));

  params.linkParameters(k_UseRodriguesAverage_Key, k_RodriguesAvgEulerArrayName_Key, true);
  params.linkParameters(k_UseRodriguesAverage_Key, k_RodriguesQuatsArrayName_Key, true);

  params.linkParameters(k_UseVonMisesFisher_Key, k_VonMisesFisherAvgQuatsArrayName_Key, true);
  params.linkParameters(k_UseVonMisesFisher_Key, k_VonMisesFisherAvgEulerArrayName_Key, true);
  params.linkParameters(k_UseVonMisesFisher_Key, k_VonMisesFisherKappaArrayName_Key, true);

  params.linkParameters(k_UseWatson_Key, k_WatsonAvgQuatsArrayName_Key, true);
  params.linkParameters(k_UseWatson_Key, k_WatsonAvgEulerArrayName_Key, true);
  params.linkParameters(k_UseWatson_Key, k_WatsonKappaArrayName_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ComputeAvgOrientationsFilter::parametersVersion() const
{
  // Version 2 adds von Mises-Fisher and Watson averages.
  // It also adds an option to omit Euler and quaternion outputs from the original algorithm.
  return 2;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ComputeAvgOrientationsFilter::clone() const
{
  return std::make_unique<ComputeAvgOrientationsFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ComputeAvgOrientationsFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                     const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pCellFeatureIdsArrayPathValue = filterArgs.value<DataPath>(k_CellFeatureIdsArrayPath_Key);
  auto pCellPhasesArrayPathValue = filterArgs.value<DataPath>(k_CellPhasesArrayPath_Key);
  auto pCellQuatsArrayPathValue = filterArgs.value<DataPath>(k_CellQuatsArrayPath_Key);
  auto pCrystalStructuresArrayPathValue = filterArgs.value<DataPath>(k_CrystalStructuresArrayPath_Key);
  auto pCellFeatureAttributeMatrixPathValue = filterArgs.value<DataPath>(k_CellFeatureAttributeMatrixPath_Key);

  auto pUseRodriguesAverageKey = filterArgs.value<bool>(k_UseRodriguesAverage_Key);
  auto pAvgQuatsArrayPathValue = pCellFeatureAttributeMatrixPathValue.createChildPath(filterArgs.value<std::string>(k_RodriguesQuatsArrayName_Key));
  auto pAvgEulerAnglesArrayPathValue = pCellFeatureAttributeMatrixPathValue.createChildPath(filterArgs.value<std::string>(k_RodriguesAvgEulerArrayName_Key));

  auto pUseVonMisesFisher = filterArgs.value<bool>(k_UseVonMisesFisher_Key);
  auto pVMFQuatsArrayPathValue = pCellFeatureAttributeMatrixPathValue.createChildPath(filterArgs.value<std::string>(k_VonMisesFisherAvgQuatsArrayName_Key));
  auto pVMFEulerAnglesArrayPathValue = pCellFeatureAttributeMatrixPathValue.createChildPath(filterArgs.value<std::string>(k_VonMisesFisherAvgEulerArrayName_Key));
  auto pVMFKappaArrayPathValue = pCellFeatureAttributeMatrixPathValue.createChildPath(filterArgs.value<std::string>(k_VonMisesFisherKappaArrayName_Key));

  auto pUseWatson = filterArgs.value<bool>(k_UseWatson_Key);
  auto pWatsonQuatsArrayPathValue = pCellFeatureAttributeMatrixPathValue.createChildPath(filterArgs.value<std::string>(k_WatsonAvgQuatsArrayName_Key));
  auto pWatsonEulerAnglesArrayPathValue = pCellFeatureAttributeMatrixPathValue.createChildPath(filterArgs.value<std::string>(k_WatsonAvgEulerArrayName_Key));
  auto pWatsonKappaArrayPathValue = pCellFeatureAttributeMatrixPathValue.createChildPath(filterArgs.value<std::string>(k_WatsonKappaArrayName_Key));

  // Require at least one averaging method before execution.
  if(!pUseRodriguesAverageKey && !pUseVonMisesFisher && !pUseWatson)
  {
    return {.output_actions = MakeErrorResult<OutputActions>(
                -54673, "No averaging method is enabled. Enable at least one of: 'Compute Rodrigues Average', 'Compute von Mises-Fisher Average', 'Compute Watson Average'.")};
  }

  Result<OutputActions> resultOutputActions;

  std::vector<DataPath> dataPaths;

  dataPaths.push_back(pCellQuatsArrayPathValue);
  dataPaths.push_back(pCellPhasesArrayPathValue);
  dataPaths.push_back(pCellFeatureIdsArrayPathValue);

  // Make sure all the arrays have the same number of Tuples
  auto tupleValidityCheck = dataStructure.validateNumberOfTuples(dataPaths);
  if(tupleValidityCheck.invalid())
  {
    return {.output_actions = MakeErrorResult<OutputActions>(
                -651, fmt::format("The following DataArrays all must have equal number of tuples but this was not satisfied.\n{}", tupleValidityCheck.errors().front().message))};
  }

  const auto& cellFeatAttMatrix = dataStructure.getDataRefAs<AttributeMatrix>(pCellFeatureAttributeMatrixPathValue);

  // Create output DataStructure Items
  auto tupleShape = cellFeatAttMatrix.getShape();
  if(pUseRodriguesAverageKey)
  {
    {
      auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::float32, tupleShape, std::vector<usize>{4}, pAvgQuatsArrayPathValue);
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
    {
      auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::float32, tupleShape, std::vector<usize>{3}, pAvgEulerAnglesArrayPathValue);
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
  }

  if(pUseVonMisesFisher)
  {
    {
      auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::float32, tupleShape, std::vector<usize>{4}, pVMFQuatsArrayPathValue);
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
    {
      auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::float32, tupleShape, std::vector<usize>{3}, pVMFEulerAnglesArrayPathValue);
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
    {
      auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::float32, tupleShape, std::vector<usize>{1}, pVMFKappaArrayPathValue);
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
  }

  if(pUseWatson)
  {
    {
      auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::float32, tupleShape, std::vector<usize>{4}, pWatsonQuatsArrayPathValue);
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
    {
      auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::float32, tupleShape, std::vector<usize>{3}, pWatsonEulerAnglesArrayPathValue);
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
    {
      auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::float32, tupleShape, std::vector<usize>{1}, pWatsonKappaArrayPathValue);
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
  }

  // Return both the resultOutputActions and the preflightUpdatedValues via std::move()
  return {.output_actions = resultOutputActions};
}

//------------------------------------------------------------------------------
Result<> ComputeAvgOrientationsFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                   const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ComputeAvgOrientationsInputValues inputValues;

  inputValues.cell_feature_ids_array_path = filterArgs.value<DataPath>(k_CellFeatureIdsArrayPath_Key);
  inputValues.cell_phases_array_path = filterArgs.value<DataPath>(k_CellPhasesArrayPath_Key);
  inputValues.cell_quats_array_path = filterArgs.value<DataPath>(k_CellQuatsArrayPath_Key);
  inputValues.crystal_structures_array_path = filterArgs.value<DataPath>(k_CrystalStructuresArrayPath_Key);
  auto pCellFeatureAttributeMatrixPathValue = filterArgs.value<DataPath>(k_CellFeatureAttributeMatrixPath_Key);

  inputValues.use_rodrigues_average = filterArgs.value<bool>(k_UseRodriguesAverage_Key);
  inputValues.avg_quats_array_path = pCellFeatureAttributeMatrixPathValue.createChildPath(filterArgs.value<std::string>(k_RodriguesQuatsArrayName_Key));
  inputValues.avg_euler_angles_array_path = pCellFeatureAttributeMatrixPathValue.createChildPath(filterArgs.value<std::string>(k_RodriguesAvgEulerArrayName_Key));

  inputValues.use_von_mises_average = filterArgs.value<bool>(k_UseVonMisesFisher_Key);
  inputValues.vmf_quats_array_path = pCellFeatureAttributeMatrixPathValue.createChildPath(filterArgs.value<std::string>(k_VonMisesFisherAvgQuatsArrayName_Key));
  inputValues.vmf_euler_angles_array_path = pCellFeatureAttributeMatrixPathValue.createChildPath(filterArgs.value<std::string>(k_VonMisesFisherAvgEulerArrayName_Key));
  inputValues.vmf_kappa_array_path = pCellFeatureAttributeMatrixPathValue.createChildPath(filterArgs.value<std::string>(k_VonMisesFisherKappaArrayName_Key));

  inputValues.use_watson_average = filterArgs.value<bool>(k_UseWatson_Key);
  inputValues.watson_quats_array_path = pCellFeatureAttributeMatrixPathValue.createChildPath(filterArgs.value<std::string>(k_WatsonAvgQuatsArrayName_Key));
  inputValues.watson_euler_angles_array_path = pCellFeatureAttributeMatrixPathValue.createChildPath(filterArgs.value<std::string>(k_WatsonAvgEulerArrayName_Key));
  inputValues.watson_kappa_array_path = pCellFeatureAttributeMatrixPathValue.createChildPath(filterArgs.value<std::string>(k_WatsonKappaArrayName_Key));

  inputValues.random_seed = 43514;

  // Let the Algorithm instance do the work
  return ComputeAvgOrientations(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_FeatureIdsArrayPathKey = "FeatureIdsArrayPath";
constexpr StringLiteralType k_CellPhasesArrayPathKey = "CellPhasesArrayPath";
constexpr StringLiteralType k_QuatsArrayPathKey = "QuatsArrayPath";
constexpr StringLiteralType k_CrystalStructuresArrayPathKey = "CrystalStructuresArrayPath";
constexpr StringLiteralType k_AvgQuatsArrayPathKey = "AvgQuatsArrayPath";
constexpr StringLiteralType k_AvgEulerAnglesArrayPathKey = "AvgEulerAnglesArrayPath";
} // namespace simpl
} // namespace

Result<Arguments> ComputeAvgOrientationsFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ComputeAvgOrientationsFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_FeatureIdsArrayPathKey, k_CellFeatureIdsArrayPath_Key));
  // The feature attribute matrix must come from the created feature arrays (e.g. AvgQuatsArrayPath -> "CellFeatureData"),
  // not from FeatureIdsArrayPath, which lives in the cell attribute matrix (e.g. "CellData").
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixSelectionFilterParameterConverter>(args, json, simpl::k_AvgQuatsArrayPathKey, k_CellFeatureAttributeMatrixPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_CellPhasesArrayPathKey, k_CellPhasesArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_QuatsArrayPathKey, k_CellQuatsArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_CrystalStructuresArrayPathKey, k_CrystalStructuresArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArrayCreationToDataObjectNameFilterParameterConverter>(args, json, simpl::k_AvgQuatsArrayPathKey, k_RodriguesQuatsArrayName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArrayCreationToDataObjectNameFilterParameterConverter>(args, json, simpl::k_AvgEulerAnglesArrayPathKey,
                                                                                                                                    k_RodriguesAvgEulerArrayName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
