#include "PointSampleEdgeGeometryFilter.hpp"

#include "simplnx/DataStructure/Geometry/EdgeGeom.hpp"
#include "simplnx/Filter/Actions/CopyArrayInstanceAction.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateVertexGeometryAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"

#include "SimplnxCore/Filters/Algorithms/PointSampleEdgeGeometry.hpp"

using namespace nx::core;

namespace nx::core
{

//------------------------------------------------------------------------------
std::string PointSampleEdgeGeometryFilter::name() const
{
  return FilterTraits<PointSampleEdgeGeometryFilter>::name;
}

//------------------------------------------------------------------------------
std::string PointSampleEdgeGeometryFilter::className() const
{
  return FilterTraits<PointSampleEdgeGeometryFilter>::className;
}

//------------------------------------------------------------------------------
Uuid PointSampleEdgeGeometryFilter::uuid() const
{
  return FilterTraits<PointSampleEdgeGeometryFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string PointSampleEdgeGeometryFilter::humanName() const
{
  return "Point Sample Edge Geometry";
}

//------------------------------------------------------------------------------
std::vector<std::string> PointSampleEdgeGeometryFilter::defaultTags() const
{
  return {className(), "edge", "vertex", "sampling", "interpolation", "resolution"};
}

//------------------------------------------------------------------------------
Parameters PointSampleEdgeGeometryFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<NumberParameter<float32>>(k_ScanVectorSamplingRes_Key, "Sampling Spacing",
                                                           "Target spacing between sample points along each scan vector, in the input geometry's length unit.", 0.1f,
                                                           Float32ParameterType::BoundsType::Positive()));
  params.insert(std::make_unique<GeometrySelectionParameter>(k_ScanVectorGeometryPath_Key, "Input Edge Geometry", "Path to the Edge geometry along which sampling will occur.", DataPath(),
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Edge}));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(
      k_CalculateCumulativeSampleDistance_Key, "Calculate Cumulative Sample Distance",
      "Determines whether or not to calculate the cumulative distance (the distance from the starting endpoint to the sample vertex's location) for each sample vertex on each edge.", true));

  params.insert(std::make_unique<MultiArraySelectionParameter>(k_SelectedDataArrayPaths_Key, "Edge Attribute Arrays to Transfer",
                                                               "The paths to the Edge Attribute Arrays to transfer to the created Vertex Geometry", MultiArraySelectionParameter::ValueType{},
                                                               MultiArraySelectionParameter::AllowedArrayTypesType{IArray::ArrayType::DataArray}, nx::core::GetAllDataTypes()));

  params.insertSeparator(Parameters::Separator{"Output Parameter(s)"});
  params.insert(std::make_unique<DataGroupCreationParameter>(k_SampledVertexGeometryPath_Key, "Output Vertex Geometry",
                                                             "Location in the data structure where the new Vertex Geometry, containing all points sampled along each scan vector, will be created.",
                                                             DataPath({"Sampled Vertex Geometry"})));
  params.insert(std::make_unique<DataObjectNameParameter>(k_VertexDataGroupName_Key, "Created Vertex Data Attribute Matrix Name", "The name of the created Vertex Attribute Matrix",
                                                          INodeGeometry0D::k_VertexAttributeMatrixName));

  params.insert(std::make_unique<DataObjectNameParameter>(k_EdgeIdsArrayName_Key, "Output Edge Ids Array Name",
                                                          "Name for the array that will hold, for each sampled vertex, the id of the edge that it belongs to.", "Edge Ids"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_CumulativeSampleDistanceArrayName_Key, "Output Cumulative Sample Distance Array Name",
                                                          "Name for the array that will hold, for each sampled vertex, the linear distance from the beginning of its scan vector.",
                                                          "Cumulative Sample Distance"));

  params.linkParameters(k_CalculateCumulativeSampleDistance_Key, k_CumulativeSampleDistanceArrayName_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType PointSampleEdgeGeometryFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType PointSampleEdgeGeometryFilter::clone() const
{
  return std::make_unique<PointSampleEdgeGeometryFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult PointSampleEdgeGeometryFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                      const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pVertexGeometryDataPath = filterArgs.value<DataPath>(k_SampledVertexGeometryPath_Key);
  auto pVertexGroupDataName = filterArgs.value<std::string>(k_VertexDataGroupName_Key);
  DataPath pVertexGroupDataPath = pVertexGeometryDataPath.createChildPath(pVertexGroupDataName);
  auto pSelectedDataArrayPaths = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_SelectedDataArrayPaths_Key);
  auto cumulativeSampleDistArrayName = filterArgs.value<std::string>(k_CumulativeSampleDistanceArrayName_Key);
  auto edgeIdsArrayName = filterArgs.value<std::string>(k_EdgeIdsArrayName_Key);
  auto calculateCumulativeSampleDist = filterArgs.value<bool>(k_CalculateCumulativeSampleDistance_Key);

  nx::core::Result<OutputActions> resultOutputActions = {};

  std::vector<PreflightValue> preflightUpdatedValues;

  const auto tDims = TupleShapeType::ExecutionDependent();
  {
    const auto& edgeGeom = dataStructure.getDataRefAs<EdgeGeom>(filterArgs.value<DataPath>(k_ScanVectorGeometryPath_Key));
    constexpr int32 k_EdgeCountMismatch = -45363;
    auto counts = ValidateMeshTupleCounts(dataStructure, filterArgs.value<DataPath>(k_ScanVectorGeometryPath_Key), edgeGeom.getEdgesRef(), edgeGeom.getEdgeAttributeMatrix(), pSelectedDataArrayPaths,
                                          k_EdgeCountMismatch);
    if(counts.invalid())
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(counts))};
    }
    auto createVertexGeometryAction = std::make_unique<CreateVertexGeometryAction>(pVertexGeometryDataPath, tDims, pVertexGroupDataName, VertexGeom::k_SharedVertexListName, edgeGeom.getUnits());
    resultOutputActions.value().appendAction(std::move(createVertexGeometryAction));
  }

  // Create the output EdgeIds Array
  resultOutputActions.value().appendAction(std::make_unique<CreateArrayAction>(DataType::uint64, tDims, std::vector<usize>{1}, pVertexGroupDataPath.createChildPath(edgeIdsArrayName)));

  // Create all the target DataArray based on the Selected Node Arrays
  for(const auto& selectedDataPath : pSelectedDataArrayPaths)
  {
    DataPath createdDataPath = pVertexGroupDataPath.createChildPath(selectedDataPath.getTargetName());
    const auto& selectedDataArray = dataStructure.getDataRefAs<IDataArray>(selectedDataPath);
    DataType dataType = selectedDataArray.getDataType();
    auto createArrayAction = std::make_unique<CreateArrayAction>(dataType, tDims, selectedDataArray.getComponentShape(), createdDataPath);
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }

  if(calculateCumulativeSampleDist)
  {
    resultOutputActions.value().appendAction(std::make_unique<CreateArrayAction>(DataType::float32, tDims, std::vector<usize>{1}, pVertexGroupDataPath.createChildPath(cumulativeSampleDistArrayName)));
  }

  // Return both the resultOutputActions and the preflightUpdatedValues  LinkGeometryDataFilter via std::move()
  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> PointSampleEdgeGeometryFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                    const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  PointSampleEdgeGeometryInputValues inputs;
  inputs.scan_vector_sampling_res = filterArgs.value<float32>(k_ScanVectorSamplingRes_Key);
  inputs.scan_vector_geometry_path = filterArgs.value<DataPath>(k_ScanVectorGeometryPath_Key);
  inputs.sampled_vertex_geometry_path = filterArgs.value<DataPath>(k_SampledVertexGeometryPath_Key);
  inputs.cumulative_sample_distance_array_name = filterArgs.value<std::string>(k_CumulativeSampleDistanceArrayName_Key);
  inputs.edge_ids_array_name = filterArgs.value<std::string>(k_EdgeIdsArrayName_Key);
  inputs.calculate_cumulative_sample_distance = filterArgs.value<bool>(k_CalculateCumulativeSampleDistance_Key);
  inputs.p_selected_data_array_paths = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_SelectedDataArrayPaths_Key);
  auto pVertexGroupDataName = filterArgs.value<std::string>(k_VertexDataGroupName_Key);
  inputs.p_vertex_group_data_path = inputs.sampled_vertex_geometry_path.createChildPath(pVertexGroupDataName);

  MultiArraySelectionParameter::ValueType createdDataPaths;
  for(const auto& selectedDataPath : inputs.p_selected_data_array_paths)
  {
    createdDataPaths.push_back(inputs.p_vertex_group_data_path.createChildPath(selectedDataPath.getTargetName()));
  }
  inputs.p_created_data_array_paths = createdDataPaths;

  return PointSampleEdgeGeometry(dataStructure, &inputs, messageHandler, shouldCancel)();
}
} // namespace nx::core
