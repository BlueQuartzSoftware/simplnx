#include "MapPointCloudToRegularGridFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/MapPointCloudToRegularGrid.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Filter/Actions/DeleteDataAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <algorithm>
#include <cmath>

namespace nx::core
{
namespace
{
const std::string k_MaskName = "temp_mask";

constexpr nx::core::StringLiteralType k_SilentMode = "Silent";
constexpr nx::core::StringLiteralType k_WarningMode = "Warning with Count";
constexpr nx::core::StringLiteralType k_ErrorMode = "Error at First Instance";
const nx::core::ChoicesParameter::ChoicesType k_OutOfBoundsHandlingChoices = {k_SilentMode, k_WarningMode, k_ErrorMode};
const nx::core::ChoicesParameter::ValueType k_SilentModeIndex = 0;

constexpr int64 k_BadGridDimensions = -2601;
constexpr int64 k_InvalidVertexGeometry = -2602;
constexpr int64 k_IncompatibleMaskVoxelArrays = -2603;
constexpr int64 k_MaskSelectedArrayInvalid = -2604;
constexpr int64 k_MaskCompareInvalid = -2605;
constexpr int64 k_InvalidImageGeometry = -2606;

/**
 * @brief Configures an automatic ImageGeom from selected vertex positions.
 * @param dataStructure Provides the source VertexGeom and created ImageGeom.
 * @param filterArgs Supplies the geometry, grid, and mask selections.
 * @return Error if an enabled BoolArray has no DataStore, or success.
 * @pre Preflight created both geometries and validated their paths.
 * @pre An enabled mask identifies a BoolArray.
 *
 * The helper derives spacing and origin from selected vertex bounds. It uses
 * the enabled mask so excluded vertices do not enlarge the grid.
 */
Result<> CreateRegularGrid(DataStructure& dataStructure, const Arguments& filterArgs)
{
  const auto samplingGridType = filterArgs.value<uint64>(MapPointCloudToRegularGridFilter::k_SamplingGridType_Key);

  if(samplingGridType == 1)
  {
    return {};
  }

  const auto vertexGeomPath = filterArgs.value<DataPath>(MapPointCloudToRegularGridFilter::k_SelectedVertexGeometryPath_Key);
  const auto newImageGeomPath = filterArgs.value<DataPath>(MapPointCloudToRegularGridFilter::k_CreatedImageGeometryPath_Key);
  const auto useMask = filterArgs.value<bool>(MapPointCloudToRegularGridFilter::k_UseMask_Key);
  const auto maskArrayPath = filterArgs.value<DataPath>(MapPointCloudToRegularGridFilter::k_InputMaskPath_Key);

  const auto* pointCloudPtr = dataStructure.getDataAs<VertexGeom>(vertexGeomPath);
  auto* imagePtr = dataStructure.getDataAs<ImageGeom>(newImageGeomPath);

  usize numVerts = pointCloudPtr->getNumberOfVertices();
  const auto& vertex = pointCloudPtr->getVertices()->getDataStoreRef();

  const auto* maskPtr = useMask ? dataStructure.getDataAs<BoolArrayType>(maskArrayPath)->getDataStore() : nullptr;
  if(useMask && maskPtr == nullptr)
  {
    return MakeErrorResult(k_MaskSelectedArrayInvalid, fmt::format("Use Mask was selected but the mask array at path '{}' could not be found or is not a BoolArray.", maskArrayPath.toString()));
  }

  // The selected vertex bounds define the extent of the created regular grid.
  std::vector<float32> meshMaxExtents;
  std::vector<float32> meshMinExtents;
  for(size_t i = 0; i < 3; i++)
  {
    meshMaxExtents.push_back(std::numeric_limits<float32>::lowest());
    meshMinExtents.push_back(std::numeric_limits<float32>::max());
  }

  for(int64_t i = 0; i < numVerts; i++)
  {
    if(!useMask || maskPtr->getValue(i))
    {
      meshMaxExtents[0] = std::max(vertex[3 * i], meshMaxExtents[0]);
      meshMaxExtents[1] = std::max(vertex[3 * i + 1], meshMaxExtents[1]);
      meshMaxExtents[2] = std::max(vertex[3 * i + 2], meshMaxExtents[2]);
      meshMinExtents[0] = std::min(vertex[3 * i], meshMinExtents[0]);
      meshMinExtents[1] = std::min(vertex[3 * i + 1], meshMinExtents[1]);
      meshMinExtents[2] = std::min(vertex[3 * i + 2], meshMinExtents[2]);
    }
  }

  SizeVec3Type iDims = imagePtr->getDimensions();

  std::vector<float32> iRes(3, 0.0f);
  std::vector<float32> iOrigin(3, 0.0f);

  if(iDims[0] > 1)
  {
    iRes[0] = (meshMaxExtents[0] - meshMinExtents[0]) / (static_cast<float32>(iDims[0]));
    if(iRes[0] == 0.0f)
    {
      iRes[0] = 1.0f;
      iDims[0] = 1;
    }
    else
    {
      iDims[0] += 1;
    }
    iOrigin[0] = meshMinExtents[0] - (iRes[0] / 2.0f);
  }
  else
  {
    iRes[0] = 1.25f * (meshMaxExtents[0] - meshMinExtents[0]) / (static_cast<float32>(iDims[0]));
    if(iRes[0] == 0.0f)
    {
      iRes[0] = 1.0f;
      iOrigin[0] = -0.5f;
    }
    else
    {
      iOrigin[0] = meshMinExtents[0] - (iRes[0] * 0.1f);
    }
  }

  if(iDims[1] > 1)
  {
    iRes[1] = (meshMaxExtents[1] - meshMinExtents[1]) / (static_cast<float32>(iDims[1]));
    if(iRes[1] == 0.0f)
    {
      iRes[1] = 1.0f;
      iDims[1] = 1;
    }
    else
    {
      iDims[1] += 1;
    }
    iOrigin[1] = meshMinExtents[1] - (iRes[1] / 2.0f);
  }
  else
  {
    iRes[1] = 1.25f * (meshMaxExtents[1] - meshMinExtents[1]) / (static_cast<float32>(iDims[1]));
    if(iRes[1] == 0.0f)
    {
      iRes[1] = 1.0f;
      iOrigin[1] = -0.5f;
    }
    else
    {
      iOrigin[1] = meshMinExtents[1] - (iRes[1] * 0.1f);
    }
  }

  if(iDims[2] > 1)
  {
    iRes[2] = (meshMaxExtents[2] - meshMinExtents[2]) / (static_cast<float32>(iDims[2]));
    if(iRes[2] == 0.0f)
    {
      iRes[2] = 1.0f;
      iDims[2] = 1;
    }
    else
    {
      iDims[2] += 1;
    }
    iOrigin[2] = meshMinExtents[2] - (iRes[2] / 2.0f);
  }
  else
  {
    iRes[2] = 1.25f * (meshMaxExtents[2] - meshMinExtents[2]) / (static_cast<float32>(iDims[2]));
    if(iRes[2] == 0.0f)
    {
      iRes[2] = 1.0f;
      iOrigin[2] = -0.5f;
    }
    else
    {
      iOrigin[2] = meshMinExtents[2] - (iRes[2] * 0.1f);
    }
  }

  imagePtr->setDimensions(iDims);
  if(auto result = imagePtr->setSpacing(iRes[0], iRes[1], iRes[2]); result.invalid())
  {
    return result;
  }
  if(auto result = imagePtr->setOrigin(iOrigin[0], iOrigin[1], iOrigin[2]); result.invalid())
  {
    return result;
  }
  Result<> resizeResult = imagePtr->getCellData()->resizeTuples({iDims[2], iDims[1], iDims[0]});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }

  return {};
}
} // namespace

//------------------------------------------------------------------------------
std::string MapPointCloudToRegularGridFilter::name() const
{
  return FilterTraits<MapPointCloudToRegularGridFilter>::name;
}

//------------------------------------------------------------------------------
std::string MapPointCloudToRegularGridFilter::className() const
{
  return FilterTraits<MapPointCloudToRegularGridFilter>::className;
}

//------------------------------------------------------------------------------
Uuid MapPointCloudToRegularGridFilter::uuid() const
{
  return FilterTraits<MapPointCloudToRegularGridFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string MapPointCloudToRegularGridFilter::humanName() const
{
  return "Map Point Cloud to Regular Grid";
}

//------------------------------------------------------------------------------
std::vector<std::string> MapPointCloudToRegularGridFilter::defaultTags() const
{
  return {className(), "Alignment", "Point Cloud", "Grid", "Sampling", "Geometry"};
}

//------------------------------------------------------------------------------
Parameters MapPointCloudToRegularGridFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Sampling Grid Selection"});
  params.insertLinkableParameter(std::make_unique<ChoicesParameter>(k_SamplingGridType_Key, "Sampling Grid Type", "Specifies how data is saved or accessed", 0,
                                                                    std::vector<std::string>{"Manual", "Use Existing Image Geometry"}));
  params.insert(std::make_unique<VectorInt32ParameterType>(k_GridDimensions_Key, "Grid Dimensions", "Target grid size", std::vector<int32>{0, 0, 0}, std::vector<std::string>{"X", "Y", "Z"}));
  params.insert(std::make_unique<DataGroupCreationParameter>(k_CreatedImageGeometryPath_Key, "Created Image Geometry", "Path to create the Image Geometry", DataPath()));
  params.insert(std::make_unique<GeometrySelectionParameter>(k_SelectedImageGeometryPath_Key, "Existing Image Geometry", "Path to the existing Image Geometry", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image}));
  params.insert(std::make_unique<ChoicesParameter>(k_OutOfBoundsHandlingType_Key, "Out of Bounds Handling",
                                                   "Specifies how data outside the image bounds is handled, see documentation for specification", k_SilentModeIndex, k_OutOfBoundsHandlingChoices));
  params.insert(std::make_unique<UInt64ParameterType>(k_OutOfBoundsValue_Key, "Out of Bounds Value",
                                                      "The value to be put in voxel indices slots, occurs when the vertex geometry's coordinate point falls outside the image geometry's bounds",
                                                      std::numeric_limits<UInt64ParameterType::ValueType>::max()));

  params.insertSeparator(Parameters::Separator{"Input Vertex Geometry"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_SelectedVertexGeometryPath_Key, "Vertex Geometry", "Path to the target Vertex Geometry", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Vertex}));

  params.insertSeparator(Parameters::Separator{"Optional Data Mask"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseMask_Key, "Use Mask Array", "Specifies whether or not to use a mask array", false));
  params.insert(std::make_unique<ArraySelectionParameter>(k_InputMaskPath_Key, "Mask", "DataPath to the boolean/uint8 mask array. Values that are true will mark that cell/point as usable.",
                                                          DataPath(), GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::boolean, DataType::uint8},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Output Data Object(s)"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_VoxelIndicesName_Key, "Created Voxel Indices", "Path to the created Voxel Indices array", "Voxel Indices"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_CellDataName_Key, "Created Cell Data Name", "The name of the cell data attribute matrix to be created within the created Image Geometry",
                                                          ImageGeom::k_CellAttributeMatrixName));

  params.linkParameters(k_UseMask_Key, k_InputMaskPath_Key, std::make_any<bool>(true));
  params.linkParameters(k_SamplingGridType_Key, k_GridDimensions_Key, std::make_any<ChoicesParameter::ValueType>(0));
  params.linkParameters(k_SamplingGridType_Key, k_CreatedImageGeometryPath_Key, std::make_any<ChoicesParameter::ValueType>(0));
  params.linkParameters(k_SamplingGridType_Key, k_CellDataName_Key, std::make_any<ChoicesParameter::ValueType>(0));

  params.linkParameters(k_SamplingGridType_Key, k_SelectedImageGeometryPath_Key, std::make_any<ChoicesParameter::ValueType>(1));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType MapPointCloudToRegularGridFilter::parametersVersion() const
{
  // Version 2 adds two parameters with backward-compatible defaults. It also
  // accepts more mask types, so no argument migration is necessary.
  return 2;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType MapPointCloudToRegularGridFilter::clone() const
{
  return std::make_unique<MapPointCloudToRegularGridFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult MapPointCloudToRegularGridFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                         const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto samplingGridType = filterArgs.value<uint64>(k_SamplingGridType_Key);
  auto vertexGeomPath = filterArgs.value<DataPath>(k_SelectedVertexGeometryPath_Key);
  auto useMask = filterArgs.value<bool>(k_UseMask_Key);
  auto voxelIndicesName = filterArgs.value<std::string>(k_VoxelIndicesName_Key);

  OutputActions actions;
  const auto& vertexGeom = dataStructure.getDataRefAs<VertexGeom>(vertexGeomPath);

  if(samplingGridType == 0)
  {
    auto newImageGeomPath = filterArgs.value<DataPath>(k_CreatedImageGeometryPath_Key);
    auto cellDataName = filterArgs.value<DataObjectNameParameter::ValueType>(k_CellDataName_Key);
    auto gridDimensions = filterArgs.value<std::vector<int32>>(k_GridDimensions_Key);

    if(gridDimensions[0] <= 0 || gridDimensions[1] <= 0 || gridDimensions[2] <= 0)
    {
      return MakePreflightErrorResult(k_BadGridDimensions, fmt::format("All grid dimensions must be positive.\n "
                                                                       "Current grid dimensions:\n x = {}\n y = {}\n z = {}\n",
                                                                       gridDimensions[0], gridDimensions[1], gridDimensions[2]));
    }

    CreateImageGeometryAction::DimensionType dims = {static_cast<usize>(gridDimensions[0]), static_cast<usize>(gridDimensions[1]), static_cast<usize>(gridDimensions[2])};
    CreateImageGeometryAction::OriginType origin = {0, 0, 0};
    CreateImageGeometryAction::SpacingType spacing = {1, 1, 1};
    auto imageAction = std::make_unique<CreateImageGeometryAction>(newImageGeomPath, dims, origin, spacing, cellDataName, vertexGeom.getUnits());
    actions.appendAction(std::move(imageAction));
  }

  const AttributeMatrix* vertexDataPtr = vertexGeom.getVertexAttributeMatrix();
  if(vertexDataPtr == nullptr)
  {
    return MakePreflightErrorResult(k_InvalidVertexGeometry, fmt::format("Could not find the vertex data attribute matrix in the given vertex geometry at path '{}'", vertexGeomPath.toString()));
  }
  const DataPath vertexDataPath = vertexGeomPath.createChildPath(vertexDataPtr->getName());
  const DataPath voxelIndicesPath = vertexDataPath.createChildPath(voxelIndicesName);

  if(useMask)
  {
    auto maskArrayPath = filterArgs.value<DataPath>(k_InputMaskPath_Key);
    const auto numMaskTuples = dataStructure.getDataRefAs<IDataArray>(maskArrayPath).getNumberOfTuples();
    const auto numVoxelTuples = vertexDataPtr->getNumberOfTuples();
    if(numMaskTuples.has_value() && numVoxelTuples.has_value() && numMaskTuples->value != numVoxelTuples->value)
    {
      return MakePreflightErrorResult(k_IncompatibleMaskVoxelArrays,
                                      fmt::format("The voxel indices array created in attribute matrix '{}' and the mask array at path '{}' have mismatching number of tuples.",
                                                  vertexDataPath.toString(), maskArrayPath.toString()));
    }
  }
  else
  {
    DataPath tempPath = DataPath({k_MaskName});
    {
      auto createAction = std::make_unique<CreateArrayAction>(DataType::boolean, vertexDataPtr->getShape(), std::vector<usize>{1}, tempPath, "", "true");
      actions.appendAction(std::move(createAction));
    }

    actions.appendDeferredAction(std::make_unique<DeleteDataAction>(tempPath));
  }

  auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::uint64, vertexDataPtr->getShape(), std::vector<usize>{1}, voxelIndicesPath);
  actions.appendAction(std::move(createArrayAction));

  return {.output_actions = {std::move(actions)}};
}

//------------------------------------------------------------------------------
Result<> MapPointCloudToRegularGridFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                       const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  MapPointCloudToRegularGridInputValues inputValues;

  auto samplingGridType = filterArgs.value<ChoicesParameter::ValueType>(k_SamplingGridType_Key);
  if(samplingGridType == 0)
  {
    messageHandler.sendInfoMessage("Creating Regular Grid");
    auto result = CreateRegularGrid(dataStructure, filterArgs);
    if(result.invalid())
    {
      return result;
    }
    inputValues.image_geom_path = filterArgs.value<DataPath>(k_CreatedImageGeometryPath_Key);
  }
  else if(samplingGridType == 1)
  {
    inputValues.image_geom_path = filterArgs.value<DataPath>(k_SelectedImageGeometryPath_Key);
  }

  inputValues.use_mask = filterArgs.value<bool>(k_UseMask_Key);
  inputValues.mask_array_path = filterArgs.value<DataPath>(k_InputMaskPath_Key);
  if(!inputValues.use_mask)
  {
    inputValues.mask_array_path = DataPath({k_MaskName});
  }

  inputValues.vertex_geom_path = filterArgs.value<DataPath>(k_SelectedVertexGeometryPath_Key);
  const auto& vertexGeom = dataStructure.getDataRefAs<VertexGeom>(inputValues.vertex_geom_path);
  const AttributeMatrix* vertexDataPtr = vertexGeom.getVertexAttributeMatrix();
  const DataPath vertexDataPath = inputValues.vertex_geom_path.createChildPath(vertexDataPtr->getName());
  inputValues.voxel_indices_path = vertexDataPath.createChildPath(filterArgs.value<std::string>(k_VoxelIndicesName_Key));

  inputValues.out_of_bounds_handling = filterArgs.value<ChoicesParameter::ValueType>(k_OutOfBoundsHandlingType_Key);
  inputValues.out_of_bounds_value = filterArgs.value<uint64>(k_OutOfBoundsValue_Key);

  return MapPointCloudToRegularGrid(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_SamplingGridTypeKey = "SamplingGridType";
constexpr StringLiteralType k_GridDimensionsKey = "GridDimensions";
constexpr StringLiteralType k_ImageDataContainerPathKey = "ImageDataContainerPath";
constexpr StringLiteralType k_DataContainerNameKey = "DataContainerName";
constexpr StringLiteralType k_UseMaskKey = "UseMask";
constexpr StringLiteralType k_MaskArrayPathKey = "MaskArrayPath";
constexpr StringLiteralType k_VoxelIndicesArrayPathKey = "VoxelIndicesArrayPath";
constexpr StringLiteralType k_CreatedImageDataContainerNameKey = "CreatedImageDataContainerName";
} // namespace simpl
} // namespace

Result<Arguments> MapPointCloudToRegularGridFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = MapPointCloudToRegularGridFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedChoicesFilterParameterConverter>(args, json, simpl::k_SamplingGridTypeKey, k_SamplingGridType_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::IntVec3FilterParameterConverterType>(args, json, simpl::k_GridDimensionsKey, k_GridDimensions_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_ImageDataContainerPathKey, k_SelectedImageGeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_DataContainerNameKey, k_SelectedVertexGeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedBooleanFilterParameterConverter>(args, json, simpl::k_UseMaskKey, k_UseMask_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_MaskArrayPathKey, k_InputMaskPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArrayCreationToDataObjectNameFilterParameterConverter>(args, json, simpl::k_VoxelIndicesArrayPathKey, k_VoxelIndicesName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DCPathBuilderFilterParameterConverter>(args, json, simpl::k_CreatedImageDataContainerNameKey, k_CreatedImageGeometryPath_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
