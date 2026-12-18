#include "M3CSurfaceMeshingFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/M3CSurfaceMeshing.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateGeometry2DAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/Meshing/TriangleUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <fmt/format.h>
#include <limits>

using namespace nx::core;

namespace nx::core
{
namespace
{
constexpr int32 k_PaddedExtentOverflow = -90562;
constexpr int32 k_PaddedCellCountOverflow = -90549;
constexpr int32 k_PaddedRowTooWide = -90550;
constexpr int32 k_SiteCountOverflow = -90563;
constexpr int32 k_CandidateNodeCountOverflow = -90551;
} // namespace

//------------------------------------------------------------------------------
std::string M3CSurfaceMeshingFilter::name() const
{
  return FilterTraits<M3CSurfaceMeshingFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string M3CSurfaceMeshingFilter::className() const
{
  return FilterTraits<M3CSurfaceMeshingFilter>::className;
}

//------------------------------------------------------------------------------
Uuid M3CSurfaceMeshingFilter::uuid() const
{
  return FilterTraits<M3CSurfaceMeshingFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string M3CSurfaceMeshingFilter::humanName() const
{
  return "Create Surface Mesh (M3C Multi-Material Marching Cubes)";
}

//------------------------------------------------------------------------------
std::vector<std::string> M3CSurfaceMeshingFilter::defaultTags() const
{
  return {className(), "Surface Meshing", "Generation", "Create", "Triangle", "Geometry", "M3C", "Marching Cubes"};
}

//------------------------------------------------------------------------------
Parameters M3CSurfaceMeshingFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<BoolParameter>(k_RepairTriangleWinding_Key, "Attempt to Make Windings Consistent",
                                                "If true, runs a winding-consistency repair pass after meshing. The M3C per-triangle winding heuristic does not "
                                                "guarantee globally consistent normals, so this is recommended.",
                                                true));
  params.insert(std::make_unique<ChoicesParameter>(k_BoundingBoxSkinMode_Key, "Bounding Box Skin",
                                                   "Controls how triangles are generated on the outer wall of the bounding box. 'Off' generates the "
                                                   "wall as normal. 'Background-Backed Walls Only' omits wall faces where the wall borders the "
                                                   "background (Feature Id 0); faces where the wall caps a real Feature ARE still generated, so "
                                                   "Features flush with the box stay closed.",
                                                   bounding_box_skin_mode::k_Off, ChoicesParameter::ChoicesType{"Off", "Background-Backed Walls Only"}));
  params.insert(std::make_unique<BoolParameter>(k_SharpBoundingBoxEdges_Key, "Sharp Bounding Box Edges",
                                                "M3C places mesh vertices on cell edges, so on its own it bevels the edges and corners of the bounding box by half a cell (a 45 "
                                                "degree chamfer). If true, the wall vertices along each box edge are moved onto the edge and merged, and the chamfer "
                                                "triangles are removed, so the six walls meet at sharp edges and corners as a finite element model expects.",
                                                true));

  params.insertSeparator(Parameters::Separator{"Input Data Objects"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_GridGeometryDataPath_Key, "Image Geometry", "The complete path to the Image Geometry from which to create a Triangle Geometry",
                                                             DataPath{}, GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_FeatureIdsArrayPath_Key, "Cell Feature Ids", "Specifies to which feature each cell belongs.", DataPath({"Cell Data", "FeatureIds"}),
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insert(std::make_unique<MultiArraySelectionParameter>(
      k_SelectedDataArrayPaths_Key, "Cell Attribute Arrays to Transfer", "The Cell Attribute Arrays to transfer to the created Triangle Geometry (one value per side of each face)",
      MultiArraySelectionParameter::ValueType{}, MultiArraySelectionParameter::AllowedArrayTypesType{IArray::ArrayType::DataArray}, nx::core::GetAllDataTypes()));

  params.insertSeparator(Parameters::Separator{"Input Feature Data"});
  params.insert(std::make_unique<MultiArraySelectionParameter>(
      k_SelectedFeatureDataArrayPaths_Key, "Feature Attribute Arrays to Transfer", "The Feature Attribute Arrays to transfer to the created Triangle Geometry (one value per side of each face)",
      MultiArraySelectionParameter::ValueType{}, MultiArraySelectionParameter::AllowedArrayTypesType{IArray::ArrayType::DataArray}, nx::core::GetAllDataTypes()));

  params.insertSeparator(Parameters::Separator{"Output Triangle Geometry"});
  params.insert(
      std::make_unique<DataGroupCreationParameter>(k_CreatedTriangleGeometryPath_Key, "Created Triangle Geometry", "The name of the created Triangle Geometry", DataPath({"TriangleDataContainer"})));

  params.insertSeparator(Parameters::Separator{"Output Vertex Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_VertexDataGroupName_Key, "Vertex Data [AttributeMatrix]",
                                                          "The name of the AttributeMatrix where the Vertex Data of the Triangle Geometry will be created",
                                                          INodeGeometry0D::k_VertexAttributeMatrixName));
  params.insert(std::make_unique<DataObjectNameParameter>(k_NodeTypesArrayName_Key, "Node Type", "The name of the Array specifying the type of node in the Triangle Geometry", "NodeTypes"));

  params.insertSeparator(Parameters::Separator{"Output Face Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_FaceDataGroupName_Key, "Face Data [AttributeMatrix]",
                                                          "The name of the AttributeMatrix where the Face Data of the Triangle Geometry will be created", INodeGeometry2D::k_FaceAttributeMatrixName));
  params.insert(std::make_unique<DataObjectNameParameter>(k_FaceLabelsArrayName_Key, "Face Labels",
                                                          "The name of the Array specifying which Features are on either side of each Face in the Triangle Geometry", "FaceLabels"));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType M3CSurfaceMeshingFilter::parametersVersion() const
{
  return 3;
  // Version 1 -> 2
  // Change 1:
  // Added - k_BoundingBoxSkinMode_Key = "bounding_box_skin_mode_index";
  // Solution - set the value to 0 (BoundingBoxSkinMode::k_Off, preserves prior behavior);
  //
  // Version 2 -> 3
  // Change 1:
  // Added - k_SharpBoundingBoxEdges_Key = "sharp_bounding_box_edges";
  // Solution - missing values take the parameter default (true). Note that this deliberately CHANGES the
  //            output of older pipelines: the bounding box edges are now sharp instead of chamfered.
  //
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType M3CSurfaceMeshingFilter::clone() const
{
  return std::make_unique<M3CSurfaceMeshingFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult M3CSurfaceMeshingFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pFeatureIdsArrayPath = filterArgs.value<DataPath>(k_FeatureIdsArrayPath_Key);
  auto pSelectedDataArrayPaths = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_SelectedDataArrayPaths_Key);
  auto pFeatureDataPaths = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_SelectedFeatureDataArrayPaths_Key);
  auto pTriangleGeometryPath = filterArgs.value<DataPath>(k_CreatedTriangleGeometryPath_Key);
  auto pVertexGroupDataName = filterArgs.value<std::string>(k_VertexDataGroupName_Key);
  auto pNodeTypesName = filterArgs.value<std::string>(k_NodeTypesArrayName_Key);
  auto pFaceGroupDataName = filterArgs.value<std::string>(k_FaceDataGroupName_Key);
  auto pFaceLabelsName = filterArgs.value<std::string>(k_FaceLabelsArrayName_Key);
  auto pGridGeometryPath = filterArgs.value<DataPath>(k_GridGeometryDataPath_Key);

  // All sweeps add one ghost cell on each face and assign seven candidate nodes per padded site.
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(pGridGeometryPath);
  const auto dims = imageGeom.getDimensions();
  const auto gridError = [&](int32 code, const std::string& reason) {
    return MakePreflightErrorResult(
        code, fmt::format("Image Geometry '{}' has dimensions {}. {} Reduce the image dimensions.", pGridGeometryPath.toString(), string_utilities::FormatDimensions3D(dims), reason));
  };
  constexpr usize k_MaxExtent = std::numeric_limits<usize>::max() - 2;
  if(dims[0] > k_MaxExtent || dims[1] > k_MaxExtent || dims[2] > k_MaxExtent)
  {
    return gridError(k_PaddedExtentOverflow, fmt::format("To leave room for padding, M3C accepts at most {} cells per axis.", k_MaxExtent));
  }
  const usize x = dims[0] + 2;
  const usize y = dims[1] + 2;
  const usize z = dims[2] + 2;
  constexpr usize k_MaxCells = std::numeric_limits<usize>::max();
  if(x > k_MaxCells / y || x * y > k_MaxCells / z)
  {
    return gridError(k_PaddedCellCountOverflow, fmt::format("The grid exceeds the limit of {} padded cells.", k_MaxCells));
  }
  constexpr usize k_MaxRowWidth = std::numeric_limits<int32>::max();
  if(x > k_MaxRowWidth)
  {
    return gridError(k_PaddedRowTooWide, fmt::format("The padded X dimension is {} cells. M3C supports at most {} cells per padded row.", x, k_MaxRowWidth));
  }
  const usize numSites = x * y * z;
  constexpr usize k_MaxIndex = std::numeric_limits<int64>::max();
  if(numSites > k_MaxIndex)
  {
    return gridError(k_SiteCountOverflow, fmt::format("The grid has {} padded sites. M3C supports at most {} padded sites.", numSites, k_MaxIndex));
  }
  if(numSites > k_MaxIndex / 7)
  {
    return gridError(k_CandidateNodeCountOverflow, fmt::format("With seven nodes per site, {} padded sites exceed the limit of {} candidate nodes.", numSites, k_MaxIndex));
  }

  std::vector<DataPath> cellArrayPaths = {pFeatureIdsArrayPath};
  for(const auto& path : pSelectedDataArrayPaths)
  {
    cellArrayPaths.emplace_back(path);
  }

  if(auto result = ValidateCellTupleCount(dataStructure, pGridGeometryPath, cellArrayPaths, -90201); result.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(std::move(result), {})};
  }

  const DataPath pFaceGroupDataPath = pTriangleGeometryPath.createChildPath(pFaceGroupDataName);

  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  // The number of vertices and faces is not known until execute; create empty and resize in the algorithm.
  constexpr usize k_NumElements = 0;

  // Create the Triangle Geometry
  {
    auto createTriangleGeometryAction = std::make_unique<CreateTriangleGeometryActionType>(pTriangleGeometryPath, k_NumElements, k_NumElements, pVertexGroupDataName, pFaceGroupDataName,
                                                                                           TriangleGeom::k_SharedVertexListName, TriangleGeom::k_SharedFacesListName, imageGeom.getUnits());
    resultOutputActions.value().appendAction(std::move(createTriangleGeometryAction));
  }
  // NodeTypes (int8, 1 component) on the vertex AttributeMatrix
  {
    auto createArrayAction = std::make_unique<CreateArrayAction>(nx::core::DataType::int8, std::vector<usize>{k_NumElements}, std::vector<usize>{1},
                                                                 pTriangleGeometryPath.createChildPath(pVertexGroupDataName).createChildPath(pNodeTypesName));
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }
  // FaceLabels (int32, 2 components) on the face AttributeMatrix
  {
    auto createArrayAction = std::make_unique<CreateArrayAction>(nx::core::DataType::int32, std::vector<usize>{k_NumElements}, std::vector<usize>{2},
                                                                 pTriangleGeometryPath.createChildPath(pFaceGroupDataName).createChildPath(pFaceLabelsName));
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }

  // For each Cell/Feature array to transfer, create a matching face array with the component shape
  // doubled (a value for each of the two features on either side of every triangle face).
  for(const auto& selectedDataPath : pSelectedDataArrayPaths)
  {
    const auto& iDataArray = dataStructure.getDataRefAs<IDataArray>(selectedDataPath);
    auto compShape = iDataArray.getComponentShape();
    compShape.insert(compShape.begin(), 2);
    auto createArrayAction =
        std::make_unique<CreateArrayAction>(iDataArray.getDataType(), std::vector<usize>{k_NumElements}, compShape, pFaceGroupDataPath.createChildPath(selectedDataPath.getTargetName()));
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }
  for(const auto& selectedDataPath : pFeatureDataPaths)
  {
    const auto& iDataArray = dataStructure.getDataRefAs<IDataArray>(selectedDataPath);
    auto compShape = iDataArray.getComponentShape();
    compShape.insert(compShape.begin(), 2);
    auto createArrayAction =
        std::make_unique<CreateArrayAction>(iDataArray.getDataType(), std::vector<usize>{k_NumElements}, compShape, pFaceGroupDataPath.createChildPath(selectedDataPath.getTargetName()));
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> M3CSurfaceMeshingFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                              const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  M3CSurfaceMeshingInputValues inputValues;

  inputValues.repair_triangle_winding = filterArgs.value<bool>(k_RepairTriangleWinding_Key);
  inputValues.bounding_box_skin_mode = filterArgs.value<ChoicesParameter::ValueType>(k_BoundingBoxSkinMode_Key);
  inputValues.sharp_bounding_box_edges = filterArgs.value<bool>(k_SharpBoundingBoxEdges_Key);
  inputValues.grid_geom_data_path = filterArgs.value<DataPath>(k_GridGeometryDataPath_Key);
  inputValues.feature_ids_array_path = filterArgs.value<DataPath>(k_FeatureIdsArrayPath_Key);
  inputValues.selected_cell_data_array_paths = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_SelectedDataArrayPaths_Key);
  inputValues.selected_feature_data_array_paths = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_SelectedFeatureDataArrayPaths_Key);
  inputValues.triangle_geometry_path = filterArgs.value<DataPath>(k_CreatedTriangleGeometryPath_Key);
  inputValues.vertex_group_data_path = inputValues.triangle_geometry_path.createChildPath(filterArgs.value<std::string>(k_VertexDataGroupName_Key));
  inputValues.node_types_data_path = inputValues.vertex_group_data_path.createChildPath(filterArgs.value<std::string>(k_NodeTypesArrayName_Key));
  inputValues.face_group_data_path = inputValues.triangle_geometry_path.createChildPath(filterArgs.value<std::string>(k_FaceDataGroupName_Key));
  inputValues.face_labels_data_path = inputValues.face_group_data_path.createChildPath(filterArgs.value<std::string>(k_FaceLabelsArrayName_Key));

  // The transferred face arrays are created under the face AttributeMatrix, keyed by source name, in
  // the same order the algorithm sets up its transfer functions (all cell arrays, then all feature arrays).
  MultiArraySelectionParameter::ValueType createdDataPaths;
  for(const auto& selectedDataPath : inputValues.selected_cell_data_array_paths)
  {
    createdDataPaths.push_back(inputValues.face_group_data_path.createChildPath(selectedDataPath.getTargetName()));
  }
  for(const auto& selectedDataPath : inputValues.selected_feature_data_array_paths)
  {
    createdDataPaths.push_back(inputValues.face_group_data_path.createChildPath(selectedDataPath.getTargetName()));
  }
  inputValues.created_data_array_paths = createdDataPaths;

  return M3CSurfaceMeshing(dataStructure, &inputValues, shouldCancel, messageHandler)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_FeatureIdsArrayPathKey = "FeatureIdsArrayPath";
constexpr StringLiteralType k_SurfaceDataContainerNameKey = "SurfaceDataContainerName";
constexpr StringLiteralType k_VertexAttributeMatrixNameKey = "VertexAttributeMatrixName";
constexpr StringLiteralType k_SurfaceMeshNodeTypesArrayNameKey = "SurfaceMeshNodeTypesArrayName";
constexpr StringLiteralType k_FaceAttributeMatrixNameKey = "FaceAttributeMatrixName";
constexpr StringLiteralType k_FaceLabelsArrayNameKey = "FaceLabelsArrayName";
} // namespace simpl
} // namespace

Result<Arguments> M3CSurfaceMeshingFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = M3CSurfaceMeshingFilter().getDefaultArguments();

  std::vector<Result<>> results;

  // The legacy M3CSliceBySlice took the FeatureIds path; use its container as the input geometry.
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_FeatureIdsArrayPathKey, k_GridGeometryDataPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_FeatureIdsArrayPathKey, k_FeatureIdsArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DCPathBuilderFilterParameterConverter>(args, json, simpl::k_SurfaceDataContainerNameKey, k_CreatedTriangleGeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_VertexAttributeMatrixNameKey, k_VertexDataGroupName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_SurfaceMeshNodeTypesArrayNameKey, k_NodeTypesArrayName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_FaceAttributeMatrixNameKey, k_FaceDataGroupName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_FaceLabelsArrayNameKey, k_FaceLabelsArrayName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
