#include "ComputeGBCDFilter.hpp"

#include "OrientationAnalysis/Filters/Algorithms/ComputeGBCD.hpp"

#include "simplnx/Common/Constants.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateAttributeMatrixAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <cmath>
#include <limits>

using namespace nx::core;

namespace
{
constexpr int32 k_TooManyBinsPerPhase = -75002;
constexpr int32 k_AzimuthBinCountOverflow = -75003;
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ComputeGBCDFilter::name() const
{
  return FilterTraits<ComputeGBCDFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ComputeGBCDFilter::className() const
{
  return FilterTraits<ComputeGBCDFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ComputeGBCDFilter::uuid() const
{
  return FilterTraits<ComputeGBCDFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ComputeGBCDFilter::humanName() const
{
  return "Compute GBCD";
}

//------------------------------------------------------------------------------
std::vector<std::string> ComputeGBCDFilter::defaultTags() const
{
  return {className(), "Statistics", "Crystallography"};
}

//------------------------------------------------------------------------------
Parameters ComputeGBCDFilter::parameters() const
{
  Parameters params;
  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<Float32ParameterType>(k_GBCDRes_Key, "GBCD Spacing (Degrees)", "Angular spacing in degrees. Smaller values increase the number of bins and memory use.", 9.0F,
                                                       Float32ParameterType::BoundsType::Positive().andAtMost(180.0F)));

  params.insertSeparator(Parameters::Separator{"Input Triangle Geometry"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_SelectedTriangleGeometryPath_Key, "Triangle Geometry", "Path to the triangle geometry for which to calculate the GBCD", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Triangle}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_SurfaceMeshFaceLabelsArrayPath_Key, "Face Labels", "Array specifying which Features are on either side of each Face", DataPath{},
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{2}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_SurfaceMeshFaceNormalsArrayPath_Key, "Face Normals", "Array specifying the normal of each Face", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::float64}, ArraySelectionParameter::AllowedComponentShapesType{{3}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_SurfaceMeshFaceAreasArrayPath_Key, "Face Areas", "Array specifying the area of each Face", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::float64}, ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Input Ensemble Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_CrystalStructuresArrayPath_Key, "Crystal Structures", "Enumeration representing the crystal structure for each Ensemble",
                                                          DataPath({"Ensemble Data", "CrystalStructures"}), GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::uint32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Output Feature Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_FeatureEulerAnglesArrayPath_Key, "Average Euler Angles",
                                                          "Array specifying three angles defining the orientation of the Feature in Bunge convention (Z-X-Z)", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::float32}, ArraySelectionParameter::AllowedComponentShapesType{{3}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_FeaturePhasesArrayPath_Key, "Phases", "Specifies to which phase each Feature belongs", DataPath({"Cell Feature Data", "Phases"}),
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Output Face Ensemble Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_FaceEnsembleAttributeMatrixName_Key, "Face Ensemble Attribute Matrix", "The name of the created face ensemble attribute matrix",
                                                          "Face Ensemble Data"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_GBCDArrayName_Key, "GBCD",
                                                          "5 parameter GBCD data. The 6th component is used internally to track the northern vs. southern hemisphere of the Lambert sphere", "GBCD"));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ComputeGBCDFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ComputeGBCDFilter::clone() const
{
  return std::make_unique<ComputeGBCDFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ComputeGBCDFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                          const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pGBCDResValue = filterArgs.value<float32>(k_GBCDRes_Key);
  auto pTriangleGeometryPathValue = filterArgs.value<DataPath>(k_SelectedTriangleGeometryPath_Key);
  auto pSurfaceMeshFaceLabelsArrayPathValue = filterArgs.value<DataPath>(k_SurfaceMeshFaceLabelsArrayPath_Key);
  auto pSurfaceMeshFaceNormalsArrayPathValue = filterArgs.value<DataPath>(k_SurfaceMeshFaceNormalsArrayPath_Key);
  auto pSurfaceMeshFaceAreasArrayPathValue = filterArgs.value<DataPath>(k_SurfaceMeshFaceAreasArrayPath_Key);
  auto pFeatureEulerAnglesArrayPathValue = filterArgs.value<DataPath>(k_FeatureEulerAnglesArrayPath_Key);
  auto pFeaturePhasesArrayPathValue = filterArgs.value<DataPath>(k_FeaturePhasesArrayPath_Key);
  auto pCrystalStructuresArrayPathValue = filterArgs.value<DataPath>(k_CrystalStructuresArrayPath_Key);
  auto pFaceEnsembleAttributeMatrixNameValue = filterArgs.value<std::string>(k_FaceEnsembleAttributeMatrixName_Key);
  auto pGBCDArrayNameValue = filterArgs.value<std::string>(k_GBCDArrayName_Key);

  DataPath faceEnsembleAttributeMatrixPath = pTriangleGeometryPathValue.createChildPath(pFaceEnsembleAttributeMatrixNameValue);

  // Preserve the original Float32 rounding of the angular and cosine intervals.
  // At 180 degrees the 90-degree interval rounds to one bin.
  const float32 angleStep = static_cast<float32>(pGBCDResValue * constants::k_PiOver180D);
  const float32 cosineStep = static_cast<float32>(angleStep * (2.0 / constants::k_PiD));
  constexpr auto k_MaxBinsPerPhase = std::numeric_limits<int32>::max();
  // Guard the largest ratio before dividing. A very small spacing can round the step to zero.
  if(angleStep < constants::k_2PiF / static_cast<float32>(k_MaxBinsPerPhase))
  {
    return MakePreflightErrorResult(k_AzimuthBinCountOverflow, fmt::format("GBCD Spacing of {} degrees exceeds the limit of {} azimuth bins. Increase the spacing.", pGBCDResValue, k_MaxBinsPerPhase));
  }
  const float64 angleBins = std::round(constants::k_PiOver2F / angleStep);
  const float64 cosineBins = std::round(1.0F / cosineStep);
  const float64 azimuthBins = std::round(constants::k_2PiF / angleStep);
  const float64 normalBins = std::round(std::sqrt(cosineBins * azimuthBins));
  // The square projection has two equal sides. Include both hemispheres before narrowing any count.
  const float64 binsPerPhase = angleBins * cosineBins * angleBins * normalBins * normalBins * 2;
  if(binsPerPhase > k_MaxBinsPerPhase)
  {
    return MakePreflightErrorResult(k_TooManyBinsPerPhase, fmt::format("GBCD Spacing of {} degrees exceeds the limit of {} bins per phase. Increase the spacing.", pGBCDResValue, k_MaxBinsPerPhase));
  }
  const ShapeType componentShape = {static_cast<usize>(angleBins), static_cast<usize>(cosineBins), static_cast<usize>(angleBins), static_cast<usize>(normalBins), static_cast<usize>(normalBins), 2};

  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  // Use the size of the crystal structures to size the face AttributeMatrix
  const auto& crystalStructures = dataStructure.getDataRefAs<UInt32ArrayType>(pCrystalStructuresArrayPathValue);

  ShapeType tupleShape(1, crystalStructures.getNumberOfTuples());
  auto createAttributeMatrixAction = std::make_unique<CreateAttributeMatrixAction>(faceEnsembleAttributeMatrixPath, tupleShape);
  resultOutputActions.value().appendAction(std::move(createAttributeMatrixAction));

  auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::float64, tupleShape, componentShape, faceEnsembleAttributeMatrixPath.createChildPath(pGBCDArrayNameValue));
  resultOutputActions.value().appendAction(std::move(createArrayAction));

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ComputeGBCDFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                        const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ComputeGBCDInputValues inputValues;
  inputValues.gbcd_res = filterArgs.value<float32>(k_GBCDRes_Key);
  inputValues.triangle_geometry_path = filterArgs.value<DataPath>(k_SelectedTriangleGeometryPath_Key);
  inputValues.surface_mesh_face_labels_array_path = filterArgs.value<DataPath>(k_SurfaceMeshFaceLabelsArrayPath_Key);
  inputValues.surface_mesh_face_normals_array_path = filterArgs.value<DataPath>(k_SurfaceMeshFaceNormalsArrayPath_Key);
  inputValues.surface_mesh_face_areas_array_path = filterArgs.value<DataPath>(k_SurfaceMeshFaceAreasArrayPath_Key);
  inputValues.feature_euler_angles_array_path = filterArgs.value<DataPath>(k_FeatureEulerAnglesArrayPath_Key);
  inputValues.feature_phases_array_path = filterArgs.value<DataPath>(k_FeaturePhasesArrayPath_Key);
  inputValues.crystal_structures_array_path = filterArgs.value<DataPath>(k_CrystalStructuresArrayPath_Key);
  inputValues.face_ensemble_attribute_matrix_name = inputValues.triangle_geometry_path.createChildPath(filterArgs.value<std::string>(k_FaceEnsembleAttributeMatrixName_Key));
  inputValues.gbcd_array_name = inputValues.face_ensemble_attribute_matrix_name.createChildPath(filterArgs.value<std::string>(k_GBCDArrayName_Key));

  return ComputeGBCD(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_GBCDResKey = "GBCDRes";
constexpr StringLiteralType k_SurfaceMeshFaceLabelsArrayPathKey = "SurfaceMeshFaceLabelsArrayPath";
constexpr StringLiteralType k_SurfaceMeshFaceNormalsArrayPathKey = "SurfaceMeshFaceNormalsArrayPath";
constexpr StringLiteralType k_SurfaceMeshFaceAreasArrayPathKey = "SurfaceMeshFaceAreasArrayPath";
constexpr StringLiteralType k_FeatureEulerAnglesArrayPathKey = "FeatureEulerAnglesArrayPath";
constexpr StringLiteralType k_FeaturePhasesArrayPathKey = "FeaturePhasesArrayPath";
constexpr StringLiteralType k_CrystalStructuresArrayPathKey = "CrystalStructuresArrayPath";
constexpr StringLiteralType k_FaceEnsembleAttributeMatrixNameKey = "FaceEnsembleAttributeMatrixName";
constexpr StringLiteralType k_GBCDArrayNameKey = "GBCDArrayName";
} // namespace simpl
} // namespace

Result<Arguments> ComputeGBCDFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ComputeGBCDFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatFilterParameterConverter<float32>>(args, json, simpl::k_GBCDResKey, k_GBCDRes_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_SurfaceMeshFaceLabelsArrayPathKey, k_SelectedTriangleGeometryPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SurfaceMeshFaceLabelsArrayPathKey, k_SurfaceMeshFaceLabelsArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SurfaceMeshFaceNormalsArrayPathKey, k_SurfaceMeshFaceNormalsArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SurfaceMeshFaceAreasArrayPathKey, k_SurfaceMeshFaceAreasArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_FeatureEulerAnglesArrayPathKey, k_FeatureEulerAnglesArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_FeaturePhasesArrayPathKey, k_FeaturePhasesArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_CrystalStructuresArrayPathKey, k_CrystalStructuresArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_FaceEnsembleAttributeMatrixNameKey, k_FaceEnsembleAttributeMatrixName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_GBCDArrayNameKey, k_GBCDArrayName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
