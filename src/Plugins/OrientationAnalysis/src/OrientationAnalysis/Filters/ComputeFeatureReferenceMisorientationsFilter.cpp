#include "ComputeFeatureReferenceMisorientationsFilter.hpp"

#include "OrientationAnalysis/Filters/Algorithms/ComputeFeatureReferenceMisorientations.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/AttributeMatrixSelectionParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ComputeFeatureReferenceMisorientationsFilter::name() const
{
  return FilterTraits<ComputeFeatureReferenceMisorientationsFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ComputeFeatureReferenceMisorientationsFilter::className() const
{
  return FilterTraits<ComputeFeatureReferenceMisorientationsFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ComputeFeatureReferenceMisorientationsFilter::uuid() const
{
  return FilterTraits<ComputeFeatureReferenceMisorientationsFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ComputeFeatureReferenceMisorientationsFilter::humanName() const
{
  return "Compute Feature Reference Misorientations";
}

//------------------------------------------------------------------------------
std::vector<std::string> ComputeFeatureReferenceMisorientationsFilter::defaultTags() const
{
  return {className(), "Statistics", "Crystallography", "Misorientation"};
}

//------------------------------------------------------------------------------
Parameters ComputeFeatureReferenceMisorientationsFilter::parameters() const
{
  Parameters params;

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});

  params.insertLinkableParameter(std::make_unique<ChoicesParameter>(k_ReferenceOrientation_Key, "Reference Orientation", "Specifies the reference orientation to use when comparing to each Cell", 0,
                                                                    ChoicesParameter::ChoicesType{"Average Feature Orientation", "Orientation Farthest from Feature Boundary"}));

  params.insertSeparator(Parameters::Separator{"Input Cell Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_CellFeatureIdsArrayPath_Key, "Cell Feature Ids", "Specifies to which feature each cell belongs.", DataPath({"Cell Data", "FeatureIds"}),
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_CellPhasesArrayPath_Key, "Cell Phases", "Specifies to which Ensemble each Cell belongs", DataPath({"Cell Data", "Phases"}),
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_QuatsArrayPath_Key, "Cell Quaternions", "Specifies the orientation of the Cell in quaternion representation",
                                                          DataPath({"Cell Data", "Quats"}), GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::float32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{4}}));
  params.insert(std::make_unique<ArraySelectionParameter>(
      k_GBEuclideanDistancesArrayPath_Key, "Boundary Euclidean Distances",
      "Distance the Cells are from the boundary of the Feature they belong to. Only required if the reference orientation is selected to be the 'Orientation Farthest from Feature Boundary'",
      DataPath({"Cell Data", "GBEuclideanDistances"}), GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::float32},
      ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Input Feature Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(
      k_AvgQuatsArrayPath_Key, "Average Quaternions",
      "Specifies the average orientation of the Feature in quaternion representation (, w). Only required if the reference orientation is selected to be the average of the Feature",
      DataPath({"Cell Feature Data", "AvgQuats"}), GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::float32},
      ArraySelectionParameter::AllowedComponentShapesType{{4}}));
  params.insert(std::make_unique<AttributeMatrixSelectionParameter>(k_CellFeatureAttributeMatrixPath_Key, "Feature Attribute Matrix", "The path to the cell feature attribute matrix",
                                                                    DataPath({"Cell Feature Data"})));

  params.insertSeparator(Parameters::Separator{"Input Ensemble Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_CrystalStructuresArrayPath_Key, "Crystal Structures", "Enumeration representing the crystal structure for each Ensemble",
                                                          DataPath({"Ensemble Data", "CrystalStructures"}), GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::uint32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Output Cell Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(
      k_CellMisorientationsArrayName_Key, "Cell Reference Misorientations",
      "The name of the array containing the misorientation angle (in degrees) between Cell's orientation and the reference orientation of the Feature that owns that Cell",
      "Feature Reference Misorientations"));

  params.insertSeparator(Parameters::Separator{"Output Feature Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_FeatureAvgMisorientationsArrayName_Key, "Feature Average Misorientations",
                                                          "The name of the array containing the average of the Feature reference misorientation values for all of the Cells that belong to the Feature",
                                                          "Average Reference Misorientations"));

  params.insert(std::make_unique<DataObjectNameParameter>(k_FeatureEuclideanCenterArrayName_Key, "Feature Euclidean Centers",
                                                          "The coordinate of the voxel that is used for the Euclidean based calculation", "Euclidean Centers"));

  // Associate the Linkable Parameter(s) to the children parameters that they control
  params.linkParameters(k_ReferenceOrientation_Key, k_GBEuclideanDistancesArrayPath_Key, static_cast<ChoicesParameter::ValueType>(1));
  params.linkParameters(k_ReferenceOrientation_Key, k_CellFeatureAttributeMatrixPath_Key, static_cast<ChoicesParameter::ValueType>(1));
  params.linkParameters(k_ReferenceOrientation_Key, k_FeatureEuclideanCenterArrayName_Key, static_cast<ChoicesParameter::ValueType>(1));
  params.linkParameters(k_ReferenceOrientation_Key, k_AvgQuatsArrayPath_Key, static_cast<ChoicesParameter::ValueType>(0));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ComputeFeatureReferenceMisorientationsFilter::parametersVersion() const
{
  return 2;
  /* Version 2 Changes
   * Added parameter to save the Euclidean Cell Centers
   */
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ComputeFeatureReferenceMisorientationsFilter::clone() const
{
  return std::make_unique<ComputeFeatureReferenceMisorientationsFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ComputeFeatureReferenceMisorientationsFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                                     const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pReferenceOrientationValue = filterArgs.value<ChoicesParameter::ValueType>(k_ReferenceOrientation_Key);
  auto pFeatureIdsArrayPathValue = filterArgs.value<DataPath>(k_CellFeatureIdsArrayPath_Key);
  auto pCellPhasesArrayPathValue = filterArgs.value<DataPath>(k_CellPhasesArrayPath_Key);
  auto pQuatsArrayPathValue = filterArgs.value<DataPath>(k_QuatsArrayPath_Key);
  auto pGBEuclideanDistancesArrayPathValue = filterArgs.value<DataPath>(k_GBEuclideanDistancesArrayPath_Key);
  auto pAvgQuatsArrayPathValue = filterArgs.value<DataPath>(k_AvgQuatsArrayPath_Key);
  auto pCrystalStructuresArrayPathValue = filterArgs.value<DataPath>(k_CrystalStructuresArrayPath_Key);
  auto pCellFeatAttributeMatrixArrayPathValue = filterArgs.value<DataPath>(k_CellFeatureAttributeMatrixPath_Key);
  auto pFeatureReferenceMisorientationsArrayPathValue = pFeatureIdsArrayPathValue.replaceName(filterArgs.value<std::string>(k_CellMisorientationsArrayName_Key));
  auto pFeatureAvgMisorientationsArrayNameValue = filterArgs.value<std::string>(k_FeatureAvgMisorientationsArrayName_Key);

  auto pFeatureEuclideanArrayNameValue = filterArgs.value<std::string>(k_FeatureEuclideanCenterArrayName_Key);

  PreflightResult preflightResult;

  nx::core::Result<OutputActions> resultOutputActions;

  std::vector<PreflightValue> preflightUpdatedValues;

  // This filter does not return updated preflight values.

  DataPath cellDataGroup = pCellPhasesArrayPathValue.getParent();

  const auto& cellPhases = dataStructure.getDataRefAs<Int32ArrayType>(pCellPhasesArrayPathValue);

  // Create output Feature Reference Misorientations
  {
    auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::float32, cellPhases.getIDataStore()->getTupleShape(), std::vector<usize>{1}, pFeatureReferenceMisorientationsArrayPathValue);
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }

  // Create output Feature Average Misorientations
  {
    DataPath featAvgMisorientationsPath;
    auto tupleShape = TupleShapeType::ExecutionDependent();
    if(pReferenceOrientationValue == 0)
    {
      auto cellFeatPath = pAvgQuatsArrayPathValue.getParent();
      featAvgMisorientationsPath = cellFeatPath.createChildPath(pFeatureAvgMisorientationsArrayNameValue);
      const auto& featureAvgQuats = dataStructure.getDataRefAs<Float32ArrayType>(pAvgQuatsArrayPathValue);
      tupleShape = featureAvgQuats.getIDataStore()->getTupleShape();
    }
    else
    {
      const auto& cellFeatAM = dataStructure.getDataRefAs<AttributeMatrix>(pCellFeatAttributeMatrixArrayPathValue);
      featAvgMisorientationsPath = pCellFeatAttributeMatrixArrayPathValue.createChildPath(pFeatureAvgMisorientationsArrayNameValue);
      tupleShape = cellFeatAM.getShape();

      auto createArrayAction =
          std::make_unique<CreateArrayAction>(DataType::float32, tupleShape, ShapeType{3}, pCellFeatAttributeMatrixArrayPathValue.createChildPath(pFeatureEuclideanArrayNameValue));
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
    {
      auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::float32, tupleShape, ShapeType{1}, featAvgMisorientationsPath);
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
  }
  // Store the preflight updated value(s) into the preflightUpdatedValues vector using
  // the appropriate methods.
  // None found based on the filter parameters

  // Return both the resultOutputActions and the preflightUpdatedValues via std::move()
  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ComputeFeatureReferenceMisorientationsFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/,
                                                                   const MessageHandler& messageHandler, const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ComputeFeatureReferenceMisorientationsInputValues inputValues;
  inputValues.feature_attribute_matrix_path = filterArgs.value<DataPath>(k_CellFeatureAttributeMatrixPath_Key);
  inputValues.reference_orientation = filterArgs.value<ChoicesParameter::ValueType>(k_ReferenceOrientation_Key);
  inputValues.feature_ids_array_path = filterArgs.value<DataPath>(k_CellFeatureIdsArrayPath_Key);
  inputValues.cell_phases_array_path = filterArgs.value<DataPath>(k_CellPhasesArrayPath_Key);
  inputValues.quats_array_path = filterArgs.value<DataPath>(k_QuatsArrayPath_Key);
  inputValues.gb_euclidean_distances_array_path = filterArgs.value<DataPath>(k_GBEuclideanDistancesArrayPath_Key);
  inputValues.avg_quats_array_path = filterArgs.value<DataPath>(k_AvgQuatsArrayPath_Key);
  inputValues.crystal_structures_array_path = filterArgs.value<DataPath>(k_CrystalStructuresArrayPath_Key);
  inputValues.feature_reference_misorientations_array_name = inputValues.feature_ids_array_path.replaceName(filterArgs.value<std::string>(k_CellMisorientationsArrayName_Key));
  auto pCellFeatAttributeMatrixArrayPathValue = filterArgs.value<DataPath>(k_CellFeatureAttributeMatrixPath_Key);
  auto featAvgMisorientationName = filterArgs.value<std::string>(k_FeatureAvgMisorientationsArrayName_Key);
  inputValues.feature_avg_misorientations_array_name = inputValues.reference_orientation == 0 ? inputValues.avg_quats_array_path.replaceName(featAvgMisorientationName) :
                                                                                                pCellFeatAttributeMatrixArrayPathValue.createChildPath(featAvgMisorientationName);
  inputValues.feature_euclidean_centers_path = pCellFeatAttributeMatrixArrayPathValue.createChildPath(filterArgs.value<std::string>(k_FeatureEuclideanCenterArrayName_Key));

  return ComputeFeatureReferenceMisorientations(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_ReferenceOrientationKey = "ReferenceOrientation";
constexpr StringLiteralType k_FeatureIdsArrayPathKey = "FeatureIdsArrayPath";
constexpr StringLiteralType k_CellPhasesArrayPathKey = "CellPhasesArrayPath";
constexpr StringLiteralType k_QuatsArrayPathKey = "QuatsArrayPath";
constexpr StringLiteralType k_GBEuclideanDistancesArrayPathKey = "GBEuclideanDistancesArrayPath";
constexpr StringLiteralType k_AvgQuatsArrayPathKey = "AvgQuatsArrayPath";
constexpr StringLiteralType k_CrystalStructuresArrayPathKey = "CrystalStructuresArrayPath";
constexpr StringLiteralType k_FeatureReferenceMisorientationsArrayNameKey = "FeatureReferenceMisorientationsArrayName";
constexpr StringLiteralType k_FeatureAvgMisorientationsArrayNameKey = "FeatureAvgMisorientationsArrayName";
} // namespace simpl
} // namespace

Result<Arguments> ComputeFeatureReferenceMisorientationsFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ComputeFeatureReferenceMisorientationsFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedChoicesFilterParameterConverter>(args, json, simpl::k_ReferenceOrientationKey, k_ReferenceOrientation_Key));
  results.push_back(
      // The feature attribute matrix comes from the feature-level AvgQuats array (e.g. "CellFeatureData"),
      // not from FeatureIdsArrayPath, which lives in the cell attribute matrix (e.g. "CellData").
      simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixSelectionFilterParameterConverter>(args, json, simpl::k_AvgQuatsArrayPathKey, k_CellFeatureAttributeMatrixPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_FeatureIdsArrayPathKey, k_CellFeatureIdsArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_CellPhasesArrayPathKey, k_CellPhasesArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_QuatsArrayPathKey, k_QuatsArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_GBEuclideanDistancesArrayPathKey, k_GBEuclideanDistancesArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_AvgQuatsArrayPathKey, k_AvgQuatsArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_CrystalStructuresArrayPathKey, k_CrystalStructuresArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_FeatureReferenceMisorientationsArrayNameKey,
                                                                                                                     k_CellMisorientationsArrayName_Key));

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_FeatureAvgMisorientationsArrayNameKey,
                                                                                                                     k_FeatureAvgMisorientationsArrayName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
