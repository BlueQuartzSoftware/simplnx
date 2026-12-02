#include "LaplacianSmoothingFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/LaplacianSmoothing.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataPathSelectionParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string LaplacianSmoothingFilter::name() const
{
  return FilterTraits<LaplacianSmoothingFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string LaplacianSmoothingFilter::className() const
{
  return FilterTraits<LaplacianSmoothingFilter>::className;
}

//------------------------------------------------------------------------------
Uuid LaplacianSmoothingFilter::uuid() const
{
  return FilterTraits<LaplacianSmoothingFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string LaplacianSmoothingFilter::humanName() const
{
  return "Laplacian Smoothing";
}

//------------------------------------------------------------------------------
std::vector<std::string> LaplacianSmoothingFilter::defaultTags() const
{
  return {className(), "Surface Meshing", "Smoothing", "Triangle Geometry"};
}

//------------------------------------------------------------------------------
Parameters LaplacianSmoothingFilter::parameters() const
{
  Parameters params;
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});

  params.insert(std::make_unique<Int32ParameterType>(
      k_IterationSteps_Key, "Iteration Steps",
      "Number of iteration steps to perform. More steps causes more smoothing but will also cause the volume to shrink more. Increasing this number too high may cause collapse of points!", 25));
  params.insert(std::make_unique<Float32ParameterType>(k_Lambda_Key, "Default Lambda",
                                                       "Value of λ to apply to general internal nodes that are not triple lines, quadruple points or on the surface of the volume", 0.2F));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseTaubinSmoothing_Key, "Use Taubin Smoothing", "Use Taubin's Lambda-Mu algorithm.", false));
  params.insert(std::make_unique<Float32ParameterType>(k_MuFactor_Key, "Mu Factor",
                                                       "A value that is multiplied by Lambda the result of which is the mu in Taubin's paper. The value should be a negative value.", 0.2F));
  params.insert(std::make_unique<Float32ParameterType>(k_TripleLineLambda_Key, "Triple Line Lambda", "Value of λ to apply to nodes designated as triple line nodes.", 0.1f));
  params.insert(std::make_unique<Float32ParameterType>(k_QuadPointLambda_Key, "Quadruple Points Lambda", "Value of λ to apply to nodes designated as quadruple points.", 0.1f));
  params.insert(std::make_unique<Float32ParameterType>(k_SurfacePointLambda_Key, "Outer Points Lambda", "The value of λ to apply to nodes that lie on the outer surface of the volume", 0.0f));
  params.insert(std::make_unique<Float32ParameterType>(k_SurfaceTripleLineLambda_Key, "Outer Triple Line Lambda", "Value of λ for triple lines that lie on the outer surface of the volume", 0.0f));
  params.insert(
      std::make_unique<Float32ParameterType>(k_SurfaceQuadPointLambda_Key, "Outer Quadruple Points Lambda", "Value of λ for the quadruple Points that lie on the outer surface of the volume.", 0.0f));

  params.insertSeparator(Parameters::Separator{"Input Triangle Geometry"});
  // Create the parameter descriptors that are needed for this filter
  params.insert(std::make_unique<GeometrySelectionParameter>(
      k_TriangleGeometryDataPath_Key, "Node Geometry", "The complete path to the surface mesh Geometry for which to apply Laplacian smoothing", DataPath{},
      GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Edge, IGeometry::Type::Triangle, IGeometry::Type::Quad, IGeometry::Type::Tetrahedral, IGeometry::Type::Hexahedral}));
  params.insertSeparator(Parameters::Separator{"Input Cell Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_SurfaceMeshNodeTypeArrayPath_Key, "Node Type", "The complete path to the array specifying the type of node in the Geometry", DataPath{},
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int8},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  // Associate the Linkable Parameter(s) to the children parameters that they control
  params.linkParameters(k_UseTaubinSmoothing_Key, k_MuFactor_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType LaplacianSmoothingFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType LaplacianSmoothingFilter::clone() const
{
  return std::make_unique<LaplacianSmoothingFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult LaplacianSmoothingFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                 const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pTriangleGeomPath = filterArgs.value<DataPath>(k_TriangleGeometryDataPath_Key);

  nx::core::Result<OutputActions> resultOutputActions;

  // Inform users that the geometry vertex coordinates are going to be modified in place
  nx::core::AppendDataObjectModifications(dataStructure, resultOutputActions.value().modified_actions, pTriangleGeomPath, {});

  return {.output_actions = std::move(resultOutputActions)};
}

//------------------------------------------------------------------------------
Result<> LaplacianSmoothingFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                               const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  nx::core::LaplacianSmoothingInputValues inputValues;

  inputValues.p_triangle_geometry_data_path = filterArgs.value<DataPath>(k_TriangleGeometryDataPath_Key);
  inputValues.p_iteration_steps = filterArgs.value<int32>(k_IterationSteps_Key);
  inputValues.p_lambda = filterArgs.value<float32>(k_Lambda_Key);
  inputValues.p_use_taubin_smoothing = filterArgs.value<bool>(k_UseTaubinSmoothing_Key);
  inputValues.p_mu_factor = filterArgs.value<float32>(k_MuFactor_Key);
  inputValues.p_triple_line_lambda = filterArgs.value<float32>(k_TripleLineLambda_Key);
  inputValues.p_quad_point_lambda = filterArgs.value<float32>(k_QuadPointLambda_Key);
  inputValues.p_surface_point_lambda = filterArgs.value<float32>(k_SurfacePointLambda_Key);
  inputValues.p_surface_triple_line_lambda = filterArgs.value<float32>(k_SurfaceTripleLineLambda_Key);
  inputValues.p_surface_quad_point_lambda = filterArgs.value<float32>(k_SurfaceQuadPointLambda_Key);
  inputValues.p_surface_mesh_node_type_array_path = filterArgs.value<DataPath>(k_SurfaceMeshNodeTypeArrayPath_Key);

  // Let the Algorithm instance do the work
  return LaplacianSmoothing(dataStructure, &inputValues, shouldCancel, messageHandler)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_IterationStepsKey = "IterationSteps";
constexpr StringLiteralType k_LambdaKey = "Lambda";
constexpr StringLiteralType k_UseTaubinSmoothingKey = "UseTaubinSmoothing";
constexpr StringLiteralType k_MuFactorKey = "MuFactor";
constexpr StringLiteralType k_TripleLineLambdaKey = "TripleLineLambda";
constexpr StringLiteralType k_QuadPointLambdaKey = "QuadPointLambda";
constexpr StringLiteralType k_SurfacePointLambdaKey = "SurfacePointLambda";
constexpr StringLiteralType k_SurfaceTripleLineLambdaKey = "SurfaceTripleLineLambda";
constexpr StringLiteralType k_SurfaceQuadPointLambdaKey = "SurfaceQuadPointLambda";
constexpr StringLiteralType k_SurfaceMeshNodeTypeArrayPathKey = "SurfaceMeshNodeTypeArrayPath";
constexpr StringLiteralType k_SurfaceMeshFaceLabelsArrayPathKey = "SurfaceMeshFaceLabelsArrayPath";
} // namespace simpl
} // namespace

Result<Arguments> LaplacianSmoothingFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = LaplacianSmoothingFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::IntFilterParameterConverter<int32>>(args, json, simpl::k_IterationStepsKey, k_IterationSteps_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatFilterParameterConverter<float32>>(args, json, simpl::k_LambdaKey, k_Lambda_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedBooleanFilterParameterConverter>(args, json, simpl::k_UseTaubinSmoothingKey, k_UseTaubinSmoothing_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatFilterParameterConverter<float32>>(args, json, simpl::k_MuFactorKey, k_MuFactor_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatFilterParameterConverter<float32>>(args, json, simpl::k_TripleLineLambdaKey, k_TripleLineLambda_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatFilterParameterConverter<float32>>(args, json, simpl::k_QuadPointLambdaKey, k_QuadPointLambda_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatFilterParameterConverter<float32>>(args, json, simpl::k_SurfacePointLambdaKey, k_SurfacePointLambda_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatFilterParameterConverter<float32>>(args, json, simpl::k_SurfaceTripleLineLambdaKey, k_SurfaceTripleLineLambda_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatFilterParameterConverter<float32>>(args, json, simpl::k_SurfaceQuadPointLambdaKey, k_SurfaceQuadPointLambda_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionToGeometrySelectionFilterParameterConverter>(args, json, simpl::k_SurfaceMeshFaceLabelsArrayPathKey,
                                                                                                                                        k_TriangleGeometryDataPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SurfaceMeshNodeTypeArrayPathKey, k_SurfaceMeshNodeTypeArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SurfaceMeshFaceLabelsArrayPathKey, k_SurfaceMeshFaceLabelsArrayPath_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
