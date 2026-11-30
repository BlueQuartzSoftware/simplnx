#include "ApproximatePointCloudHullFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/ApproximatePointCloudHull.hpp"

#include "simplnx/Filter/Actions/CreateVertexGeometryAction.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <cmath>

namespace nx::core
{

//------------------------------------------------------------------------------
std::string ApproximatePointCloudHullFilter::name() const
{
  return FilterTraits<ApproximatePointCloudHullFilter>::name;
}

//------------------------------------------------------------------------------
std::string ApproximatePointCloudHullFilter::className() const
{
  return FilterTraits<ApproximatePointCloudHullFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ApproximatePointCloudHullFilter::uuid() const
{
  return FilterTraits<ApproximatePointCloudHullFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ApproximatePointCloudHullFilter::humanName() const
{
  return "Approximate Point Cloud Hull";
}

//------------------------------------------------------------------------------
std::vector<std::string> ApproximatePointCloudHullFilter::defaultTags() const
{
  return {className(), "Point Cloud", "Grid", "Vertex Geometry", "Geometry", "Hull"};
}

//------------------------------------------------------------------------------
Parameters ApproximatePointCloudHullFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_GridResolution_Key, "Grid Resolution", "Geometry resolution", std::vector<float32>{0, 0, 0}, std::vector<std::string>{"X", "Y", "Z"}));
  params.insert(std::make_unique<UInt64ParameterType>(k_MinEmptyNeighbors_Key, "Minimum Number of Empty Neighbors", "Minimum number of empty neighbors", 0));

  params.insertSeparator(Parameters::Separator{"Input Vertex Geometry"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_VertexGeomPath_Key, "Vertex Geometry", "Path to the target Vertex geometry", DataPath(),
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Vertex}));

  params.insertSeparator(Parameters::Separator{"Output Vertex Geometry"});
  params.insert(std::make_unique<DataGroupCreationParameter>(k_HullVertexGeomPath_Key, "Hull Vertex Geometry", "Path to create the hull Vertex geometry", DataPath{}));
  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ApproximatePointCloudHullFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ApproximatePointCloudHullFilter::clone() const
{
  return std::make_unique<ApproximatePointCloudHullFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ApproximatePointCloudHullFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                        const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto gridResolution = filterArgs.value<std::vector<float32>>(k_GridResolution_Key);
  auto vertexGeomPath = filterArgs.value<DataPath>(k_VertexGeomPath_Key);
  auto hullVertexGeomPath = filterArgs.value<DataPath>(k_HullVertexGeomPath_Key);

  if(gridResolution[0] <= 0.0f || gridResolution[1] <= 0.0f || gridResolution[2] <= 0.0f)
  {
    std::string ss = fmt::format("Grid resolutions must be greater than zero. Current values: X={}, Y={}, Z={}", gridResolution[0], gridResolution[1], gridResolution[2]);
    return {.output_actions = MakeErrorResult<OutputActions>(-11001, ss)};
  }

  const auto* vertexGeomPtr = dataStructure.getDataAs<VertexGeom>(vertexGeomPath);

  usize numVertices = vertexGeomPtr->getNumberOfVertices();
  auto action = std::make_unique<CreateVertexGeometryAction>(hullVertexGeomPath, numVertices, INodeGeometry0D::k_VertexAttributeMatrixName, VertexGeom::k_SharedVertexListName);

  OutputActions actions;
  actions.appendAction(std::move(action));

  return {.output_actions = {std::move(actions)}};
}

//------------------------------------------------------------------------------
Result<> ApproximatePointCloudHullFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                      const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ApproximatePointCloudHullInputValues inputValues;
  inputValues.grid_resolution = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_GridResolution_Key);
  inputValues.input_vertex_geometry_path = filterArgs.value<GeometrySelectionParameter::ValueType>(k_VertexGeomPath_Key);
  inputValues.min_empty_neighbors = filterArgs.value<UInt64ParameterType::ValueType>(k_MinEmptyNeighbors_Key);
  inputValues.output_vertex_geometry_path = filterArgs.value<DataGroupCreationParameter::ValueType>(k_HullVertexGeomPath_Key);

  return ApproximatePointCloudHull(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_GridResolutionKey = "GridResolution";
constexpr StringLiteralType k_NumberOfEmptyNeighborsKey = "NumberOfEmptyNeighbors";
constexpr StringLiteralType k_VertexDataContainerNameKey = "VertexDataContainerName";
constexpr StringLiteralType k_HullDataContainerNameKey = "HullDataContainerName";
} // namespace simpl
} // namespace

Result<Arguments> ApproximatePointCloudHullFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ApproximatePointCloudHullFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatVec3FilterParameterConverterType>(args, json, simpl::k_GridResolutionKey, k_GridResolution_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::IntFilterParameterConverter<uint64>>(args, json, simpl::k_NumberOfEmptyNeighborsKey, k_MinEmptyNeighbors_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_VertexDataContainerNameKey, k_VertexGeomPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::StringToDataPathFilterParameterConverter>(args, json, simpl::k_HullDataContainerNameKey, k_HullVertexGeomPath_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
