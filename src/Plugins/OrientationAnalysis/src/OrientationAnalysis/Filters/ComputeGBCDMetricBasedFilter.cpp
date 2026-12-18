#include "ComputeGBCDMetricBasedFilter.hpp"

#include "OrientationAnalysis/Filters/Algorithms/ComputeGBCDMetricBased.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <algorithm>
#include <filesystem>
namespace fs = std::filesystem;

using namespace nx::core;

namespace
{
constexpr int32 k_FeatureTupleCountMismatch = -7239;
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ComputeGBCDMetricBasedFilter::name() const
{
  return FilterTraits<ComputeGBCDMetricBasedFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ComputeGBCDMetricBasedFilter::className() const
{
  return FilterTraits<ComputeGBCDMetricBasedFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ComputeGBCDMetricBasedFilter::uuid() const
{
  return FilterTraits<ComputeGBCDMetricBasedFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ComputeGBCDMetricBasedFilter::humanName() const
{
  return "Compute GBCD (Metric-Based Approach)";
}

//------------------------------------------------------------------------------
std::vector<std::string> ComputeGBCDMetricBasedFilter::defaultTags() const
{
  return {className(), "Statistics", "Crystallography"};
}

//------------------------------------------------------------------------------
Parameters ComputeGBCDMetricBasedFilter::parameters() const
{
  Parameters params;

  std::vector<std::string> choices;
  // NOLINTNEXTLINE(readability-qualified-auto) This is an iterator. It is a pointer only with some standard libraries.
  for(auto kResolutionChoicePtr : ComputeGBCDMetricBased::k_ResolutionChoices)
  {
    std::string misorResStr = string_utilities::Number(static_cast<int>(kResolutionChoicePtr[0])) + " degrees for Misorientations; ";
    std::string planeResStr = string_utilities::Number(static_cast<int>(kResolutionChoicePtr[1])) + " degrees for Plane Inclinations";
    choices.push_back(misorResStr + planeResStr);
  }

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<Int32ParameterType>(k_PhaseOfInterest_Key, "Phase of Interest",
                                                     "Index of the Ensemble for which to compute GBCD; boundaries having grains of this phase on both its sides will only be taken into account", 1));
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_MisorientationRotation_Key, "Fixed Misorientation",
                                                             "Axis-angle representation of the misorientation of interest. Angle value should be in degrees.",
                                                             std::vector<float32>{1.0F, 1.0F, 1.0F, 17.9F}, std::vector<std::string>{"x", "y", "z", "w"}));
  params.insert(std::make_unique<ChoicesParameter>(k_ChosenLimitDists_Key, "Limiting Distances",
                                                   "The max angles from within which boundary segments are selected for the misorientations and plane inclinations", 2, choices));
  params.insert(std::make_unique<Int32ParameterType>(k_NumSamplPts_Key, "Number of Sampling Points (on a Hemisphere)", "The approximate number of sampling directions", 3000,
                                                     Int32ParameterType::BoundsType::Between(1, 20000)));
  params.insert(std::make_unique<BoolParameter>(k_ExcludeTripleLines_Key, "Exclude Triangles Directly Neighboring Triple Lines", "If checked, only interiors of Faces are included in GBCD", false));
  params.insert(std::make_unique<BoolParameter>(k_SaveRelativeErr_Key, "Save Relative Errors Instead of Their Absolute Values",
                                                "Whether or not to save the distribution errors as relative (if exceeds 100%, then rounded down) or absolute", false));
  params.insert(std::make_unique<GeometrySelectionParameter>(k_TriangleGeometryPath_Key, "Triangle Geometry", "The complete path to the triangle geometry", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Triangle}));
  params.insertSeparator(Parameters::Separator{"Input Triangle Geometry Vertex Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_NodeTypesArrayPath_Key, "Node Types", "Specifies the type of node in the Geometry", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::int8}, ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insertSeparator(Parameters::Separator{"Input Triangle Geometry Face Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_SurfaceMeshFaceLabelsArrayPath_Key, "Face Labels", "Specifies which Features are on either side of each Face", DataPath{},
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{2}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_SurfaceMeshFaceNormalsArrayPath_Key, "Face Normals", "Specifies the normal of each Face", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::float64}, ArraySelectionParameter::AllowedComponentShapesType{{3}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_SurfaceMeshFaceAreasArrayPath_Key, "Face Areas", "Specifies the area of each Face", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::float64}, ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insertSeparator(Parameters::Separator{"Input Triangle Geometry Face Feature Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_SurfaceMeshFeatureFaceLabelsArrayPath_Key, "Feature Face Labels",
                                                          "Specifies which original Features are on either side of each boundary Feature", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::int32}, ArraySelectionParameter::AllowedComponentShapesType{{2}}));
  params.insertSeparator(Parameters::Separator{"Input Feature Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_FeatureEulerAnglesArrayPath_Key, "Average Euler Angles", "Three angles defining the orientation of the Feature in Bunge convention (Z-X-Z)",
                                                          DataPath{}, GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::float32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{3}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_FeaturePhasesArrayPath_Key, "Phases", "Specifies to which phase each Feature belongs", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::int32}, ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insertSeparator(Parameters::Separator{"Input Ensemble Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_CrystalStructuresArrayPath_Key, "Crystal Structures", "Enumeration representing the crystal structure for each Ensemble", DataPath{},
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::uint32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insertSeparator(Parameters::Separator{"Output Parameters"});
  params.insert(std::make_unique<FileSystemPathParameter>(k_DistOutputFile_Key, "Output Distribution File", "The output distribution file path (extension .dat, GMT format)",
                                                          fs::path("distribution.dat"), FileSystemPathParameter::ExtensionsType{".dat"}, FileSystemPathParameter::PathType::OutputFile));
  params.insert(std::make_unique<FileSystemPathParameter>(k_ErrOutputFile_Key, "Output Distribution Errors File", "The output distribution errors file path (extension .dat, GMT format)",
                                                          fs::path("distribution_errors.dat"), FileSystemPathParameter::ExtensionsType{".dat"}, FileSystemPathParameter::PathType::OutputFile));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ComputeGBCDMetricBasedFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ComputeGBCDMetricBasedFilter::clone() const
{
  return std::make_unique<ComputeGBCDMetricBasedFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ComputeGBCDMetricBasedFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                     const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  // The Feature-level inputs are read with the same Feature index, so they must have the same tuple count.
  if(const auto tupleCountResult = dataStructure.validateNumberOfTuples({filterArgs.value<DataPath>(k_FeatureEulerAnglesArrayPath_Key), filterArgs.value<DataPath>(k_FeaturePhasesArrayPath_Key)});
     !tupleCountResult)
  {
    return MakePreflightErrorResult(k_FeatureTupleCountMismatch, fmt::format("The Feature-level input arrays must have the same number of tuples:\n{}", tupleCountResult.error()));
  }

  auto pPhaseOfInterestValue = filterArgs.value<int32>(k_PhaseOfInterest_Key);
  auto pMisorientationRotationValue = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_MisorientationRotation_Key);
  auto pNumSamplePtsValue = filterArgs.value<int32>(k_NumSamplPts_Key);
  auto pDistOutputFileValue = filterArgs.value<FileSystemPathParameter::ValueType>(k_DistOutputFile_Key);
  auto pErrOutputFileValue = filterArgs.value<FileSystemPathParameter::ValueType>(k_ErrOutputFile_Key);
  auto pNodeTypesArrayPathValue = filterArgs.value<DataPath>(k_NodeTypesArrayPath_Key);
  auto pSurfaceMeshFaceLabelsArrayPathValue = filterArgs.value<DataPath>(k_SurfaceMeshFaceLabelsArrayPath_Key);
  auto pSurfaceMeshFaceNormalsArrayPathValue = filterArgs.value<DataPath>(k_SurfaceMeshFaceNormalsArrayPath_Key);
  auto pSurfaceMeshFaceAreasArrayPathValue = filterArgs.value<DataPath>(k_SurfaceMeshFaceAreasArrayPath_Key);
  auto pSurfaceMeshFeatureFaceLabelsArrayPathValue = filterArgs.value<DataPath>(k_SurfaceMeshFeatureFaceLabelsArrayPath_Key);
  auto pFeatureEulerAnglesArrayPathValue = filterArgs.value<DataPath>(k_FeatureEulerAnglesArrayPath_Key);
  auto pFeaturePhasesArrayPathValue = filterArgs.value<DataPath>(k_FeaturePhasesArrayPath_Key);
  auto pCrystalStructuresArrayPathValue = filterArgs.value<DataPath>(k_CrystalStructuresArrayPath_Key);
  auto pTriangleGeometryPath = filterArgs.value<DataPath>(k_TriangleGeometryPath_Key);

  PreflightResult preflightResult;
  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  if(Result<> rotationResult = ComputeGBCDMetricBased::ValidateMisorientationRotation(pMisorientationRotationValue); rotationResult.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(std::move(rotationResult), {})};
  }

  // Set some reasonable value, but allow user to use more if they know what they're doing
  if(pNumSamplePtsValue > 5000)
  {
    resultOutputActions.warnings().push_back({.code = -7233, .message = "The number of sampling points is greater than 5000, but it is unlikely that many are needed"});
  }

  if(pDistOutputFileValue == pErrOutputFileValue)
  {
    return MakePreflightErrorResult(-7234, "The output files must be different");
  }

  if(pPhaseOfInterestValue <= 0)
  {
    return MakePreflightErrorResult(-7235, fmt::format("The phase of interest ({}) must be greater than 0", pPhaseOfInterestValue));
  }

  const auto numEnsembles = static_cast<int>(dataStructure.getDataRefAs<UInt32ArrayType>(pCrystalStructuresArrayPathValue).getNumberOfTuples());
  if(pPhaseOfInterestValue >= numEnsembles)
  {
    return MakePreflightErrorResult(-7236, fmt::format("The phase of interest index ({}) is larger than the number of Ensembles ({})", pPhaseOfInterestValue, numEnsembles));
  }

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ComputeGBCDMetricBasedFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                   const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ComputeGBCDMetricBasedInputValues inputValues;

  inputValues.phase_of_interest = filterArgs.value<int32>(k_PhaseOfInterest_Key);
  inputValues.misorientation_rotation = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_MisorientationRotation_Key);
  inputValues.chosen_limit_dists = filterArgs.value<ChoicesParameter::ValueType>(k_ChosenLimitDists_Key);
  inputValues.num_sampl_pts = filterArgs.value<int32>(k_NumSamplPts_Key);
  inputValues.exclude_triple_lines = filterArgs.value<bool>(k_ExcludeTripleLines_Key);
  inputValues.dist_output_file = filterArgs.value<FileSystemPathParameter::ValueType>(k_DistOutputFile_Key);
  inputValues.err_output_file = filterArgs.value<FileSystemPathParameter::ValueType>(k_ErrOutputFile_Key);
  inputValues.save_relative_err = filterArgs.value<bool>(k_SaveRelativeErr_Key);
  inputValues.node_types_array_path = filterArgs.value<DataPath>(k_NodeTypesArrayPath_Key);
  inputValues.surface_mesh_face_labels_array_path = filterArgs.value<DataPath>(k_SurfaceMeshFaceLabelsArrayPath_Key);
  inputValues.surface_mesh_face_normals_array_path = filterArgs.value<DataPath>(k_SurfaceMeshFaceNormalsArrayPath_Key);
  inputValues.surface_mesh_face_areas_array_path = filterArgs.value<DataPath>(k_SurfaceMeshFaceAreasArrayPath_Key);
  inputValues.surface_mesh_feature_face_labels_array_path = filterArgs.value<DataPath>(k_SurfaceMeshFeatureFaceLabelsArrayPath_Key);
  inputValues.feature_euler_angles_array_path = filterArgs.value<DataPath>(k_FeatureEulerAnglesArrayPath_Key);
  inputValues.feature_phases_array_path = filterArgs.value<DataPath>(k_FeaturePhasesArrayPath_Key);
  inputValues.crystal_structures_array_path = filterArgs.value<DataPath>(k_CrystalStructuresArrayPath_Key);
  inputValues.triangle_geometry_path = filterArgs.value<DataPath>(k_TriangleGeometryPath_Key);

  return ComputeGBCDMetricBased(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_PhaseOfInterestKey = "PhaseOfInterest";
constexpr StringLiteralType k_MisorientationRotationKey = "MisorientationRotation";
constexpr StringLiteralType k_ChosenLimitDistsKey = "ChosenLimitDists";
constexpr StringLiteralType k_NumSamplPtsKey = "NumSamplPts";
constexpr StringLiteralType k_ExcludeTripleLinesKey = "ExcludeTripleLines";
constexpr StringLiteralType k_DistOutputFileKey = "DistOutputFile";
constexpr StringLiteralType k_ErrOutputFileKey = "ErrOutputFile";
constexpr StringLiteralType k_SaveRelativeErrKey = "SaveRelativeErr";
constexpr StringLiteralType k_NodeTypesArrayPathKey = "NodeTypesArrayPath";
constexpr StringLiteralType k_SurfaceMeshFaceLabelsArrayPathKey = "SurfaceMeshFaceLabelsArrayPath";
constexpr StringLiteralType k_SurfaceMeshFaceNormalsArrayPathKey = "SurfaceMeshFaceNormalsArrayPath";
constexpr StringLiteralType k_SurfaceMeshFaceAreasArrayPathKey = "SurfaceMeshFaceAreasArrayPath";
constexpr StringLiteralType k_SurfaceMeshFeatureFaceLabelsArrayPathKey = "SurfaceMeshFeatureFaceLabelsArrayPath";
constexpr StringLiteralType k_FeatureEulerAnglesArrayPathKey = "FeatureEulerAnglesArrayPath";
constexpr StringLiteralType k_FeaturePhasesArrayPathKey = "FeaturePhasesArrayPath";
constexpr StringLiteralType k_CrystalStructuresArrayPathKey = "CrystalStructuresArrayPath";
} // namespace simpl

struct MisorientationRotationConverter
{
  using ValueType = VectorFloat32ParameterType::ValueType;

  static Result<ValueType> Convert(const nlohmann::json& json)
  {
    auto result = simpl_conversion::AxisAngleFilterParameterConverter<float32>::Convert(json);
    if(result.valid())
    {
      // The legacy converter places the angle first. Fixed Misorientation stores it after the three axis components.
      auto& rotation = result.value();
      std::ranges::rotate(rotation, rotation.begin() + 1);
    }
    return result;
  }
};
} // namespace

Result<Arguments> ComputeGBCDMetricBasedFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ComputeGBCDMetricBasedFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::IntFilterParameterConverter<int32>>(args, json, simpl::k_PhaseOfInterestKey, k_PhaseOfInterest_Key));
  results.push_back(simpl_conversion::ConvertParameter<MisorientationRotationConverter>(args, json, simpl::k_MisorientationRotationKey, k_MisorientationRotation_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::ChoiceFilterParameterConverter>(args, json, simpl::k_ChosenLimitDistsKey, k_ChosenLimitDists_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::IntFilterParameterConverter<int32>>(args, json, simpl::k_NumSamplPtsKey, k_NumSamplPts_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::BooleanFilterParameterConverter>(args, json, simpl::k_ExcludeTripleLinesKey, k_ExcludeTripleLines_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::OutputFileFilterParameterConverter>(args, json, simpl::k_DistOutputFileKey, k_DistOutputFile_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::OutputFileFilterParameterConverter>(args, json, simpl::k_ErrOutputFileKey, k_ErrOutputFile_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::BooleanFilterParameterConverter>(args, json, simpl::k_SaveRelativeErrKey, k_SaveRelativeErr_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_NodeTypesArrayPathKey, k_TriangleGeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_NodeTypesArrayPathKey, k_NodeTypesArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SurfaceMeshFaceLabelsArrayPathKey, k_SurfaceMeshFaceLabelsArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SurfaceMeshFaceNormalsArrayPathKey, k_SurfaceMeshFaceNormalsArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SurfaceMeshFaceAreasArrayPathKey, k_SurfaceMeshFaceAreasArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SurfaceMeshFeatureFaceLabelsArrayPathKey,
                                                                                                                     k_SurfaceMeshFeatureFaceLabelsArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_FeatureEulerAnglesArrayPathKey, k_FeatureEulerAnglesArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_FeaturePhasesArrayPathKey, k_FeaturePhasesArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_CrystalStructuresArrayPathKey, k_CrystalStructuresArrayPath_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
