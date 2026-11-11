#include "PartitionGeometryFilter.hpp"

#include "simplnx/Common/Array.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataObject.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry0D.hpp"
#include "simplnx/DataStructure/Geometry/RectGridGeom.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateAttributeMatrixAction.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/AttributeMatrixSelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/GeometryUtilities.hpp"

#include <fmt/format.h>

#include <any>
#include <atomic>
#include <limits>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using namespace nx::core;

namespace
{
constexpr int32 k_NegativePartitionCount = -86150;
constexpr int32 k_PartitionCountProduct = -86152;
/**
 * @brief Checks only active requested counts before conversion and output actions.
 * @param mode Selects creation or an existing partition grid.
 * @param counts Gives signed XYZ partition counts.
 * @pre counts has three components in a mode that creates a grid.
 * @return Representable dimensions or an axis/product error; existing-grid mode ignores counts.
 */
Result<SizeVec3Type> ValidatePartitionCounts(ChoicesParameter::ValueType mode, nonstd::span<const int32> counts)
{
  if(mode == static_cast<ChoicesParameter::ValueType>(PartitionGeometryFilter::PartitioningMode::ExistingPartitionGrid))
  {
    return {SizeVec3Type{0, 0, 0}};
  }
  SizeVec3Type dimensions;
  usize product = 1;
  for(usize axis = 0; axis < 3; ++axis)
  {
    if(counts[axis] <= 0)
    {
      return MakeErrorResult<SizeVec3Type>(counts[axis] < 0 ? k_NegativePartitionCount : -3012 - static_cast<int32>(axis),
                                       counts[axis] < 0 ? fmt::format("Number Of Cells Per Axis {} value {} must be at least 1.", "XYZ"[axis], counts[axis]) :
                                                          fmt::format("Number Of Cells Per Axis: The {} dimension ({}) must be greater than 0.", "XYZ"[axis], counts[axis]));
    }
    dimensions[axis] = static_cast<usize>(counts[axis]);
  }
  for(usize axis = 0; axis < 3; ++axis)
  {
    if(dimensions[axis] > std::numeric_limits<usize>::max() / product)
    {
      return MakeErrorResult<SizeVec3Type>(k_PartitionCountProduct, fmt::format("Number Of Cells Per Axis tuple product cannot fit usize: X={}, Y={}, Z={}.", counts[0], counts[1], counts[2]));
    }
    product *= dimensions[axis];
  }
  return {dimensions};
}

constexpr int32 k_CellLengthDomain = -86014;
constexpr int32 k_GridOriginDomain = -86015;
constexpr std::array<int32, 3> k_NegativeCellLength = {-3003, -3004, -3005};

// -----------------------------------------------------------------------------
Result<> ValidateAdvancedParameters(const FloatVec3Type& cellLength, const FloatVec3Type& gridOrigin)
{
  for(usize axis = 0; axis < 3; ++axis)
  {
    if(cellLength[axis] < 0)
    {
      return MakeErrorResult(k_NegativeCellLength[axis], fmt::format("Parameter 'Cell Length' {} value {} cannot be negative.", "XYZ"[axis], cellLength[axis]));
    }
  }
  auto validation = geometry_utilities::ValidatePositiveFiniteVector(nonstd::span<const float32>(cellLength.data(), 3), "Cell Length", k_CellLengthDomain);
  if(validation.invalid())
  {
    return validation;
  }
  return geometry_utilities::ValidateFiniteVector(nonstd::span<const float32>(gridOrigin.data(), 3), "Partition Grid Origin", k_GridOriginDomain);
}

const std::string k_BasicMode("Basic (0)");
const std::string k_AdvancedMode("Advanced (1)");
const std::string k_BoundingBoxMode("Bounding Box (2)");
const std::string k_ExistingSchemeMode("Existing Partition Grid (3)");

const ChoicesParameter::ChoicesType k_Choices = {k_BasicMode, k_AdvancedMode, k_BoundingBoxMode, k_ExistingSchemeMode};

const ChoicesParameter::ValueType k_BasicModeIndex = 0;
const ChoicesParameter::ValueType k_AdvancedModeIndex = 1;
const ChoicesParameter::ValueType k_BoundingBoxModeIndex = 2;
const ChoicesParameter::ValueType k_ExistingSchemeModeIndex = 3;

/**
 * @brief Checks the selected tuple count against vertex metadata without reading coordinate values.
 * @param geometry Supplies the vertex count.
 * @param geometryPath Selected geometry path, including linked selections.
 * @param tupleCount Number of tuples in the selected data.
 * @param dataPath Selected data path, including linked selections.
 * @return Error -3043 if the counts differ; otherwise, a valid result.
 */
Result<> ValidateVertexTupleCount(const INodeGeometry0D& geometry, const DataPath& geometryPath, usize tupleCount, const DataPath& dataPath)
{
  const usize vertexCount = geometry.getVerticesRef().getNumberOfTuples();
  if(tupleCount != vertexCount)
  {
    return MakeErrorResult(-3043, fmt::format("The selected data '{}' has {} tuples, but the selected node geometry '{}' has {} vertices. Select data with one tuple per geometry vertex.",
                                              dataPath.toString(), tupleCount, geometryPath.toString(), vertexCount));
  }
  return {};
}

/**
 * @brief Generates the display text that describes the input geometry,
 * shown as a preflight updated value in the user interface.
 * @param dims The dimensions of the input geometry
 * @param origin The origin of the input geometry
 * @param spacing The spacing of the input geometry
 * @param lengthUnits The length units of the input geometry
 * @return The text description of the current input geometry.
 */
std::string GenerateInputGeometryDisplayText(const SizeVec3Type& dims, const FloatVec3Type& origin, const FloatVec3Type& spacing, const IGeometry::LengthUnit& lengthUnits)
{
  std::string lengthUnitStr = IGeometry::LengthUnitToString(lengthUnits);
  if(lengthUnits == IGeometry::LengthUnit::Unspecified)
  {
    lengthUnitStr.append(" Units");
  }
  const float32 xRangeMax = origin[0] + (static_cast<float32>(dims[0]) * spacing[0]);
  const float32 xDelta = static_cast<float32>(dims[0]) * spacing[0];
  const float32 yRangeMax = origin[1] + (static_cast<float32>(dims[1]) * spacing[1]);
  const float32 yDelta = static_cast<float32>(dims[1]) * spacing[1];
  const float32 zRangeMax = origin[2] + (static_cast<float32>(dims[2]) * spacing[2]);
  const float32 zDelta = static_cast<float32>(dims[2]) * spacing[2];

  std::string desc = fmt::format("X Range: {0} to {1} [{4}] (Delta: {2} [{4}]) 0-{3} Voxels\n", origin[0], xRangeMax, xDelta, dims[0] - 1, lengthUnitStr);
  desc.append(fmt::format("Y Range: {0} to {1} [{4}] (Delta: {2} [{4}]) 0-{3} Voxels\n", origin[1], yRangeMax, yDelta, dims[1] - 1, lengthUnitStr));
  desc.append(fmt::format("Z Range: {0} to {1} [{4}] (Delta: {2} [{4}]) 0-{3} Voxels\n", origin[2], zRangeMax, zDelta, dims[2] - 1, lengthUnitStr));
  return desc;
}

/**
 * @brief Generates the display text that describes the partitioning scheme
 * geometry, shown as a preflight updated value in the user interface.
 * @param psDims The dimensions of the partitioning scheme geometry
 * @param psOrigin The origin of the partitioning scheme geometry
 * @param psSpacing The spacing of the partitioning scheme geometry
 * @param lengthUnits The length units of the partitioning scheme geometry
 * @param iGeom The input geometry, used to determine if the
 * partitioning scheme geometry fits the input geometry or not.
 * @return The text description of the partitioning scheme geometry.
 */
std::string GeneratePartitioningSchemeDisplayText(const SizeVec3Type& psDims, const FloatVec3Type& psOrigin, const FloatVec3Type& psSpacing, const IGeometry::LengthUnit& lengthUnits,
                                                  const IGeometry& iGeom)
{
  const float32 xRangeMax = (psOrigin[0] + (static_cast<float32>(psDims[0]) * psSpacing[0]));
  const float32 xDelta = static_cast<float32>(psDims[0]) * psSpacing[0];
  const float32 yRangeMax = (psOrigin[1] + (static_cast<float32>(psDims[1]) * psSpacing[1]));
  const float32 yDelta = static_cast<float32>(psDims[1]) * psSpacing[1];
  const float32 zRangeMax = (psOrigin[2] + (static_cast<float32>(psDims[2]) * psSpacing[2]));
  const float32 zDelta = static_cast<float32>(psDims[2]) * psSpacing[2];

  std::string lengthUnitStr = IGeometry::LengthUnitToString(lengthUnits);
  if(lengthUnits == IGeometry::LengthUnit::Unspecified)
  {
    lengthUnitStr.append(" Units");
  }

  std::string desc = fmt::format("X Partition Bounds: {0} to {1} [{3}].   Delta: {2} [{3}].\n", psOrigin[0], xRangeMax, xDelta, lengthUnitStr);
  desc.append(fmt::format("Y Partition Bounds: {0} to {1} [{3}].   Delta: {2} [{3}].\n", psOrigin[1], yRangeMax, yDelta, lengthUnitStr));
  desc.append(fmt::format("Z Partition Bounds: {0} to {1} [{3}].   Delta: {2} [{3}].\n", psOrigin[2], zRangeMax, zDelta, lengthUnitStr));

  if(iGeom.getGeomType() == IGeometry::Type::Image)
  {
    const auto& geometry = dynamic_cast<const ImageGeom&>(iGeom);

    SizeVec3Type dims = geometry.getDimensions();
    FloatVec3Type origin = geometry.getOrigin();
    FloatVec3Type spacing = geometry.getSpacing();

    const float32 gxRangeMax = origin[0] + (static_cast<float32>(dims[0]) * spacing[0]);
    const float32 gyRangeMax = origin[1] + (static_cast<float32>(dims[1]) * spacing[1]);
    const float32 gzRangeMax = origin[2] + (static_cast<float32>(dims[2]) * spacing[2]);

    if(origin[0] < psOrigin[0] || origin[1] < psOrigin[1] || origin[2] < psOrigin[2] || gxRangeMax > xRangeMax || gyRangeMax > yRangeMax || gzRangeMax > zRangeMax)
    {
      desc.append("Geometry size DOES NOT fit within the partitioning space!");
    }
    else
    {
      desc.append("Geometry size fits within partitioning space.");
    }
  }

  return desc;
}

/**
 * @brief Generates the partitioning scheme information (dimensions, origin, spacing, units)
 * that the filter will use to create the partitioning scheme image geometry.
 * @tparam Geom Supplies the selected geometry metadata type.
 * @param dataStructure Contains an existing partition grid when selected.
 * @param geometry The input geometry
 * @param filterArgs The arguments from the filter, some filter variables are needed.
 * @return Returns a result that either contains a PSGeomInfo object with the data inside,
 * or an error describing what went wrong during the generation process.
 */
template <typename Geom>
Result<PartitionGeometry::PSGeomInfo> GeneratePartitioningSchemeInfo(const Geom& geometry, const DataStructure& dataStructure, const Arguments& filterArgs)
{
  auto pPartitioningModeValue = filterArgs.value<ChoicesParameter::ValueType>(PartitionGeometryFilter::k_PartitioningMode_Key);
  auto pNumberOfCellsPerAxisValue = filterArgs.value<VectorInt32ParameterType::ValueType>(PartitionGeometryFilter::k_NumberOfCellsPerAxis_Key);

  PartitionGeometry::PSGeomInfo psGeomMetadata;

  switch(static_cast<PartitionGeometryFilter::PartitioningMode>(pPartitioningModeValue))
  {
  case PartitionGeometryFilter::PartitioningMode::Basic: {
    const SizeVec3Type numOfPartitionsPerAxisValue = {static_cast<usize>(pNumberOfCellsPerAxisValue[0]), static_cast<usize>(pNumberOfCellsPerAxisValue[1]),
                                                  static_cast<usize>(pNumberOfCellsPerAxisValue[2])};
    psGeomMetadata.geometry_dims = numOfPartitionsPerAxisValue;
    psGeomMetadata.geometry_units = geometry.getUnits();

    Result<FloatVec3Type> originResult;
    if constexpr(std::is_same_v<Geom, RectGridGeom>)
    {
      const auto isPlaceholder = [](const Float32ArrayType* bounds) { return bounds != nullptr && bounds->getStoreType() == IDataStore::StoreType::Empty; };
      if(isPlaceholder(geometry.getXBounds()) || isPlaceholder(geometry.getYBounds()) || isPlaceholder(geometry.getZBounds()))
      {
        break;
      }
      originResult = geometry.getOrigin();
    }
    else if constexpr(std::is_same_v<Geom, ImageGeom>)
    {
      originResult = {geometry.getOrigin()};
    }
    else
    {
      const auto* verticesPtr = geometry.getVertices();
      if(verticesPtr == nullptr || verticesPtr->getStoreType() == IDataStore::StoreType::Empty)
      {
        break;
      }
      const auto bounds = geometry_utilities::GetPaddedNodePartitionBounds(geometry);
      if(bounds.isValid())
      {
        psGeomMetadata.geometry_origin = FloatVec3Type(bounds.getMinPoint());
        psGeomMetadata.geometry_spacing = geometry_utilities::CalculatePartitionLengthsOfBoundingBox(bounds, numOfPartitionsPerAxisValue).value();
      }
      break;
    }

    Result<FloatVec3Type> pLengthResult = geometry_utilities::CalculatePartitionLengthsByPartitionCount(geometry, numOfPartitionsPerAxisValue);
    if(originResult.valid() && pLengthResult.valid())
    {
      psGeomMetadata.geometry_origin = originResult.value();
      psGeomMetadata.geometry_spacing = pLengthResult.value();
    }
    break;
  }
  case PartitionGeometryFilter::PartitioningMode::Advanced: {
    auto pPartitioningSchemeOriginValue = filterArgs.value<VectorFloat32ParameterType::ValueType>(PartitionGeometryFilter::k_PartitionGridOrigin_Key);
    auto pCellLengthValue = filterArgs.value<VectorFloat32ParameterType::ValueType>(PartitionGeometryFilter::k_CellLength_Key);

    psGeomMetadata.geometry_dims = {static_cast<usize>(pNumberOfCellsPerAxisValue[0]), static_cast<usize>(pNumberOfCellsPerAxisValue[1]), static_cast<usize>(pNumberOfCellsPerAxisValue[2])};
    psGeomMetadata.geometry_origin = pPartitioningSchemeOriginValue;
    psGeomMetadata.geometry_spacing = pCellLengthValue;
    psGeomMetadata.geometry_units = geometry.getUnits();
    break;
  }
  case PartitionGeometryFilter::PartitioningMode::BoundingBox: {
    const SizeVec3Type numOfPartitionsPerAxisValue = {static_cast<usize>(pNumberOfCellsPerAxisValue[0]), static_cast<usize>(pNumberOfCellsPerAxisValue[1]),
                                                  static_cast<usize>(pNumberOfCellsPerAxisValue[2])};

    auto pMinGridCoordValue = filterArgs.value<VectorFloat32ParameterType::ValueType>(PartitionGeometryFilter::k_MinGridCoord_Key);
    auto pMaxGridCoordValue = filterArgs.value<VectorFloat32ParameterType::ValueType>(PartitionGeometryFilter::k_MaxGridCoord_Key);

    psGeomMetadata.geometry_dims = numOfPartitionsPerAxisValue;
    psGeomMetadata.geometry_origin = pMinGridCoordValue;
    const FloatVec3Type llCoord(pMinGridCoordValue[0], pMinGridCoordValue[1], pMinGridCoordValue[2]);
    const FloatVec3Type urCoord(pMaxGridCoordValue[0], pMaxGridCoordValue[1], pMaxGridCoordValue[2]);

    Result<FloatVec3Type> result = geometry_utilities::CalculatePartitionLengthsOfBoundingBox({llCoord, urCoord}, numOfPartitionsPerAxisValue);
    if(result.valid())
    {
      psGeomMetadata.geometry_spacing = result.value();
    }

    psGeomMetadata.geometry_units = geometry.getUnits();
    break;
  }
  case PartitionGeometryFilter::PartitioningMode::ExistingPartitionGrid: {
    auto pExistingPartitioningSchemePathValue = filterArgs.value<DataPath>(PartitionGeometryFilter::k_ExistingPartitionGridPath_Key);
    const auto& psGeom = dataStructure.getDataRefAs<ImageGeom>(pExistingPartitioningSchemePathValue);
    psGeomMetadata.geometry_dims = psGeom.getDimensions();
    psGeomMetadata.geometry_origin = psGeom.getOrigin();
    psGeomMetadata.geometry_spacing = psGeom.getSpacing();
    psGeomMetadata.geometry_units = psGeom.getUnits();
    break;
  }
  }

  return {psGeomMetadata};
}
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string PartitionGeometryFilter::name() const
{
  return FilterTraits<PartitionGeometryFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string PartitionGeometryFilter::className() const
{
  return FilterTraits<PartitionGeometryFilter>::className;
}

//------------------------------------------------------------------------------
Uuid PartitionGeometryFilter::uuid() const
{
  return FilterTraits<PartitionGeometryFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string PartitionGeometryFilter::humanName() const
{
  return "Partition Geometry";
}

//------------------------------------------------------------------------------
std::vector<std::string> PartitionGeometryFilter::defaultTags() const
{
  return {className(), "Processing", "Segmentation"};
}

//------------------------------------------------------------------------------
Parameters PartitionGeometryFilter::parameters() const
{
  Parameters params;

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Geometry Parameters"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_InputGeometryToPartition_Key, "Input Geometry to Partition", "The input geometry that will be partitioned", DataPath{},
                                                             IGeometry::GetAllGeomTypes()));
  params.insert(std::make_unique<AttributeMatrixSelectionParameter>(k_InputGeometryCellAttributeMatrixPath_Key, "Input Geometry Cell Attribute Matrix ",
                                                                    "The attribute matrix that represents the cell data for the geometry.(Vertex=>Node Geometry, Cell=>Image/Rectilinear)",
                                                                    DataPath{}));

  params.insertSeparator(Parameters::Separator{"Output Partition Grid Parameters"});
  params.insertLinkableParameter(std::make_unique<ChoicesParameter>(k_PartitioningMode_Key, "Select the partitioning mode",
                                                                    "Mode can be 'Basic (0)', 'Advanced (1)', 'Bounding Box (2)', 'Existing Partition Grid (3)'", 0, ::k_Choices));
  params.insert(std::make_unique<Int32ParameterType>(k_StartingFeatureID_Key, "Starting Feature ID", "The value to start the partition grid's feature ids at.", 1));
  params.insert(std::make_unique<Int32ParameterType>(k_OutOfBoundsFeatureID_Key, "Out-Of-Bounds Feature ID",
                                                     "The value used as the feature id for voxels/nodes that are outside the bounds of the partition grid.", 0));
  params.insert(std::make_unique<VectorInt32ParameterType>(k_NumberOfCellsPerAxis_Key, "Number Of Cells Per Axis", "The number of cells along each axis of the partition grid",
                                                           std::vector<int32>({5, 5, 5}), std::vector<std::string>({"X", "Y", "Z"})));
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_PartitionGridOrigin_Key, "Partition Grid Origin", "The origin of the generated partition geometry",
                                                             std::vector<float32>({0.0F, 0.0F, 0.0F}), std::vector<std::string>({"X", "Y", "Z"})));
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_CellLength_Key, "Cell Length (Physical Units)",
                                                             "The length in physical units for each cell in the partition grid. The physical units are automatically set by the input geometry.",
                                                             std::vector<float32>({1.0F, 1.0F, 1.0F}), std::vector<std::string>({"X", "Y", "Z"})));
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_MinGridCoord_Key, "Minimum Grid Coordinate", "Minimum grid coordinate used to create the partition grid",
                                                             std::vector<float32>({0.0F, 0.0F, 0.0F}), std::vector<std::string>({"X", "Y", "Z"})));
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_MaxGridCoord_Key, "Maximum Grid Coordinate", "Maximum grid coordinate used to create the partition grid",
                                                             std::vector<float32>({10.0F, 10.0F, 10.0F}), std::vector<std::string>({"X", "Y", "Z"})));
  params.insert(std::make_unique<GeometrySelectionParameter>(k_ExistingPartitionGridPath_Key, "Existing Partition Grid",
                                                             "This is an existing Image Geometry that defines the partition grid that will be used.", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image}));
  params.insertLinkableParameter(
      std::make_unique<BoolParameter>(k_UseVertexMask_Key, "Use Vertex Mask (Node Geometries Only)",
                                      "Feature ID values will only be placed on vertices that have a 'true' mask value. All others will have the Out-Of-Bounds Feature ID value used instead", false));
  params.insert(std::make_unique<ArraySelectionParameter>(k_VertexMaskPath_Key, "Vertex Mask", "The complete path to the vertex mask array.", DataPath{},
                                                          ArraySelectionParameter::AllowedTypeSetType{DataType::boolean}, ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Output Geometry Data Objects"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_FeatureAttrMatrixName_Key, "Partition Attribute Matrix",
                                                          "The name of the feature attribute matrix that will be created as a child of the input geometry.", "Partition Data"));
  params.insert(
      std::make_unique<DataObjectNameParameter>(k_PartitionIdsArrayName_Key, "Partition Ids", "The name of the partition ids output array stored in the input cell attribute matrix", "Partition Ids"));

  params.insertSeparator(Parameters::Separator{"Output Partition Grid Data Objects"});
  params.insert(std::make_unique<DataGroupCreationParameter>(k_PartitionGridGeometry_Key, "Partition Grid Geometry", "The complete path to the created partition grid geometry",
                                                             DataPath({"Partition Grid Geometry"})));
  params.insert(std::make_unique<DataObjectNameParameter>(k_PartitionGridCellAMName_Key, "Cell Attribute Matrix",
                                                          "The name of the cell attribute matrix that will contain the partition grid's cell data arrays.", "Cell Data"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_PartitionGridFeatureIDsName_Key, "Cell Feature Ids",
                                                          "The name of the feature ids array that will contain the feature ids of the generated partition grid.", "Feature Ids"));

  // Associate the Linkable Parameter(s) to the children parameters that they control
  params.linkParameters(k_PartitioningMode_Key, k_StartingFeatureID_Key, std::make_any<ChoicesParameter::ValueType>(k_BasicModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_StartingFeatureID_Key, std::make_any<ChoicesParameter::ValueType>(k_AdvancedModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_StartingFeatureID_Key, std::make_any<ChoicesParameter::ValueType>(k_BoundingBoxModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_StartingFeatureID_Key, std::make_any<ChoicesParameter::ValueType>(k_ExistingSchemeModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_OutOfBoundsFeatureID_Key, std::make_any<ChoicesParameter::ValueType>(k_AdvancedModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_OutOfBoundsFeatureID_Key, std::make_any<ChoicesParameter::ValueType>(k_BoundingBoxModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_OutOfBoundsFeatureID_Key, std::make_any<ChoicesParameter::ValueType>(k_ExistingSchemeModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_NumberOfCellsPerAxis_Key, std::make_any<ChoicesParameter::ValueType>(k_BasicModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_NumberOfCellsPerAxis_Key, std::make_any<ChoicesParameter::ValueType>(k_AdvancedModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_NumberOfCellsPerAxis_Key, std::make_any<ChoicesParameter::ValueType>(k_BoundingBoxModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_PartitionGridOrigin_Key, std::make_any<ChoicesParameter::ValueType>(k_AdvancedModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_CellLength_Key, std::make_any<ChoicesParameter::ValueType>(k_AdvancedModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_MinGridCoord_Key, std::make_any<ChoicesParameter::ValueType>(k_BoundingBoxModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_MaxGridCoord_Key, std::make_any<ChoicesParameter::ValueType>(k_BoundingBoxModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_ExistingPartitionGridPath_Key, std::make_any<ChoicesParameter::ValueType>(k_ExistingSchemeModeIndex));
  params.linkParameters(k_UseVertexMask_Key, k_VertexMaskPath_Key, std::make_any<BoolParameter::ValueType>(true));
  params.linkParameters(k_PartitioningMode_Key, k_PartitionGridGeometry_Key, std::make_any<ChoicesParameter::ValueType>(k_BasicModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_PartitionGridGeometry_Key, std::make_any<ChoicesParameter::ValueType>(k_AdvancedModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_PartitionGridGeometry_Key, std::make_any<ChoicesParameter::ValueType>(k_BoundingBoxModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_PartitionGridCellAMName_Key, std::make_any<ChoicesParameter::ValueType>(k_BasicModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_PartitionGridCellAMName_Key, std::make_any<ChoicesParameter::ValueType>(k_AdvancedModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_PartitionGridCellAMName_Key, std::make_any<ChoicesParameter::ValueType>(k_BoundingBoxModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_PartitionGridFeatureIDsName_Key, std::make_any<ChoicesParameter::ValueType>(k_BasicModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_PartitionGridFeatureIDsName_Key, std::make_any<ChoicesParameter::ValueType>(k_AdvancedModeIndex));
  params.linkParameters(k_PartitioningMode_Key, k_PartitionGridFeatureIDsName_Key, std::make_any<ChoicesParameter::ValueType>(k_BoundingBoxModeIndex));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType PartitionGeometryFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType PartitionGeometryFilter::clone() const
{
  return std::make_unique<PartitionGeometryFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult PartitionGeometryFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pPartitioningModeValue = filterArgs.value<ChoicesParameter::ValueType>(k_PartitioningMode_Key);
  auto pNumberOfCellsPerAxisValue = filterArgs.value<VectorInt32ParameterType::ValueType>(k_NumberOfCellsPerAxis_Key);
  auto pPartitionGridOriginValue = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_PartitionGridOrigin_Key);
  auto pCellLengthValue = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_CellLength_Key);
  auto pMinGridCoordValue = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_MinGridCoord_Key);
  auto pMaxGridCoordValue = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_MaxGridCoord_Key);
  auto pInputGeomCellAMPathValue = filterArgs.value<DataPath>(k_InputGeometryCellAttributeMatrixPath_Key);
  auto pFeatureAttrMatrixNameValue = filterArgs.value<std::string>(k_FeatureAttrMatrixName_Key);
  auto pPartitionGridGeomValue = filterArgs.value<DataPath>(k_PartitionGridGeometry_Key);
  auto pPartitionGridCellAMNameValue = filterArgs.value<std::string>(k_PartitionGridCellAMName_Key);
  auto pPartitionGridFeatureIDsNameValue = filterArgs.value<std::string>(k_PartitionGridFeatureIDsName_Key);
  auto pInputGeometryToPartitionValue = filterArgs.value<DataPath>(k_InputGeometryToPartition_Key);
  auto pPartitionIdsArrayNameValue = filterArgs.value<std::string>(k_PartitionIdsArrayName_Key);
  auto pUseVertexMask = filterArgs.value<bool>(k_UseVertexMask_Key);

  auto counts = ValidatePartitionCounts(pPartitioningModeValue, pNumberOfCellsPerAxisValue);
  if(counts.invalid())
  {
    return {ConvertInvalidResult<OutputActions>(std::move(counts))};
  }
  if(pPartitioningModeValue != k_ExistingSchemeModeIndex)
  {
    const auto& dimensions = counts.value();
    auto idRange = detail::CheckPartitionIdRange(dimensions[0] * dimensions[1] * dimensions[2], filterArgs.value<int32>(k_StartingFeatureID_Key));
    if(idRange.invalid())
    {
      return {ConvertInvalidResult<OutputActions>(std::move(idRange))};
    }
  }

  const auto& attrMatrix = dataStructure.getDataRefAs<AttributeMatrix>(pInputGeomCellAMPathValue);
  const auto& iGeom = dataStructure.getDataRefAs<IGeometry>({pInputGeometryToPartitionValue});
  if(pPartitioningModeValue == k_AdvancedModeIndex)
  {
    auto validation = ValidateAdvancedParameters(pCellLengthValue, pPartitionGridOriginValue);
    if(validation.invalid())
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(validation))};
    }
  }

  if(iGeom.getGeomType() == IGeometry::Type::Image && pPartitioningModeValue == k_ExistingSchemeModeIndex)
  {
    const auto& geometry = dataStructure.getDataRefAs<ImageGeom>(pInputGeometryToPartitionValue);
    auto result = ValidateCellTupleCount(geometry, pInputGeometryToPartitionValue, attrMatrix.getNumberOfTuples(), pInputGeomCellAMPathValue, -3045);
    if(result.invalid())
    {
      return {.output_actions = ConvertResultTo<OutputActions>(std::move(result), {})};
    }
  }
  std::string inputGeometryInformation;
  Result<PartitionGeometry::PSGeomInfo> psInfo;
  switch(iGeom.getGeomType())
  {
  case IGeometry::Type::Image: {
    const auto& geometry = dataStructure.getDataRefAs<ImageGeom>({pInputGeometryToPartitionValue});
    Result<> result = dataCheckPartitioningMode<ImageGeom>(dataStructure, filterArgs, geometry);
    if(result.invalid())
    {
      return {.output_actions = ConvertResultTo<OutputActions>(std::move(result), {})};
    }
    psInfo = GeneratePartitioningSchemeInfo(geometry, dataStructure, filterArgs);
    inputGeometryInformation = GenerateInputGeometryDisplayText(geometry.getDimensions(), geometry.getOrigin(), geometry.getSpacing(), geometry.getUnits());
    break;
  }
  case IGeometry::Type::RectGrid: {
    const auto& geometry = dataStructure.getDataRefAs<RectGridGeom>({pInputGeometryToPartitionValue});
    auto cellTupleResult = ValidateCellTupleCount(geometry, pInputGeometryToPartitionValue, attrMatrix.getNumberOfTuples(), pInputGeomCellAMPathValue, -3010);
    if(cellTupleResult.invalid())
    {
      return {.output_actions = ConvertResultTo<OutputActions>(std::move(cellTupleResult), {})};
    }
    psInfo = GeneratePartitioningSchemeInfo(geometry, dataStructure, filterArgs);
    inputGeometryInformation = "Rectilinear grid geometry space unknown during preflight.";
    break;
  }
  case IGeometry::Type::Vertex: {
    psInfo = GenerateNodeBasedPsInfo(dataStructure, filterArgs, pInputGeometryToPartitionValue, pInputGeomCellAMPathValue);
    if(psInfo.invalid())
    {
      return {.output_actions = ConvertResultTo<OutputActions>(ConvertResult(std::move(psInfo)), {})};
    }
    inputGeometryInformation = "Vertex geometry space unknown during preflight.";
    break;
  }
  case IGeometry::Type::Edge: {
    psInfo = GenerateNodeBasedPsInfo(dataStructure, filterArgs, pInputGeometryToPartitionValue, pInputGeomCellAMPathValue);
    if(psInfo.invalid())
    {
      return {.output_actions = ConvertResultTo<OutputActions>(ConvertResult(std::move(psInfo)), {})};
    }
    inputGeometryInformation = "Edge geometry space unknown during preflight.";
    break;
  }
  case IGeometry::Type::Triangle: {
    psInfo = GenerateNodeBasedPsInfo(dataStructure, filterArgs, pInputGeometryToPartitionValue, pInputGeomCellAMPathValue);
    if(psInfo.invalid())
    {
      return {.output_actions = ConvertResultTo<OutputActions>(ConvertResult(std::move(psInfo)), {})};
    }
    inputGeometryInformation = "Triangle geometry space unknown during preflight.";
    break;
  }
  case IGeometry::Type::Quad: {
    psInfo = GenerateNodeBasedPsInfo(dataStructure, filterArgs, pInputGeometryToPartitionValue, pInputGeomCellAMPathValue);
    if(psInfo.invalid())
    {
      return {.output_actions = ConvertResultTo<OutputActions>(ConvertResult(std::move(psInfo)), {})};
    }
    inputGeometryInformation = "Quad geometry space unknown during preflight.";
    break;
  }
  case IGeometry::Type::Tetrahedral: {
    psInfo = GenerateNodeBasedPsInfo(dataStructure, filterArgs, pInputGeometryToPartitionValue, pInputGeomCellAMPathValue);
    if(psInfo.invalid())
    {
      return {.output_actions = ConvertResultTo<OutputActions>(ConvertResult(std::move(psInfo)), {})};
    }
    inputGeometryInformation = "Tetrahedral geometry space unknown during preflight.";
    break;
  }
  case IGeometry::Type::Hexahedral: {
    psInfo = GenerateNodeBasedPsInfo(dataStructure, filterArgs, pInputGeometryToPartitionValue, pInputGeomCellAMPathValue);
    if(psInfo.invalid())
    {
      return {.output_actions = ConvertResultTo<OutputActions>(ConvertResult(std::move(psInfo)), {})};
    }
    inputGeometryInformation = "Hexahedral geometry space unknown during preflight.";
    break;
  }
  }

  if(psInfo.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(ConvertResult(std::move(psInfo)), {})};
  }

  const auto startingFeatureId = filterArgs.value<int32>(k_StartingFeatureID_Key);
  if(startingFeatureId < 0)
  {
    return {.output_actions =
                MakeErrorResult<OutputActions>(-3046, fmt::format("Starting Feature ID ({}) must be non-negative so partition IDs can index the feature Attribute Matrix.", startingFeatureId))};
  }

  nx::core::Result<OutputActions> resultOutputActions;

  DataPath dap = pInputGeomCellAMPathValue.createChildPath(pPartitionIdsArrayNameValue);
  auto action = std::make_unique<CreateArrayAction>(DataType::int32, attrMatrix.getShape(), std::vector<usize>{1}, dap);
  resultOutputActions.value().appendAction(std::move(action));

  dap = pInputGeomCellAMPathValue.getParent();
  dap = dap.createChildPath(pFeatureAttrMatrixNameValue);
  const auto& partitionDims = psInfo.value().geometry_dims;
  const usize featureTupleCount = partitionDims[0] * partitionDims[1] * partitionDims[2] + static_cast<usize>(startingFeatureId);
  resultOutputActions.value().appendAction(std::make_unique<CreateAttributeMatrixAction>(dap, ShapeType{featureTupleCount}));

  std::string partitioningSchemeInformation;

  auto psMetadata = psInfo.value();
  const std::vector<usize> psDims = {psMetadata.geometry_dims[0], psMetadata.geometry_dims[1], psMetadata.geometry_dims[2]};
  std::vector<float32> psOrigin;
  std::vector<float32> psSpacing;
  if(!psMetadata.geometry_origin.has_value() || !psMetadata.geometry_spacing.has_value())
  {
    psOrigin = {0.0, 0.0, 0.0};
    psSpacing = {1.0F, 1.0F, 1.0F};
    partitioningSchemeInformation = "Input geometry space unknown during preflight.";
  }
  else
  {
    psOrigin = {(*psMetadata.geometry_origin)[0], (*psMetadata.geometry_origin)[1], (*psMetadata.geometry_origin)[2]};
    psSpacing = {(*psMetadata.geometry_spacing)[0], (*psMetadata.geometry_spacing)[1], (*psMetadata.geometry_spacing)[2]};
    partitioningSchemeInformation = GeneratePartitioningSchemeDisplayText(psDims, psOrigin, psSpacing, psMetadata.geometry_units, iGeom);
  }

  if(static_cast<PartitionGeometryFilter::PartitioningMode>(pPartitioningModeValue) != PartitionGeometryFilter::PartitioningMode::ExistingPartitionGrid)
  {
    auto createImageGeometryAction = std::make_unique<CreateImageGeometryAction>(pPartitionGridGeomValue, psDims, psOrigin, psSpacing, pPartitionGridCellAMNameValue);
    resultOutputActions.value().appendAction(std::move(createImageGeometryAction));

    dap = pPartitionGridGeomValue;
    dap = dap.createChildPath(pPartitionGridCellAMNameValue).createChildPath(pPartitionGridFeatureIDsNameValue);
    action =
        std::make_unique<CreateArrayAction>(DataType::int32, std::vector<usize>{psMetadata.geometry_dims[2], psMetadata.geometry_dims[1], psMetadata.geometry_dims[0]}, std::vector<usize>{1}, dap);
    resultOutputActions.value().appendAction(std::move(action));
  }

  std::vector<PreflightValue> preflightUpdatedValues;
  preflightUpdatedValues.push_back({"Partition Grid Information", partitioningSchemeInformation});
  preflightUpdatedValues.push_back({"Input Geometry Information", inputGeometryInformation});

  if(pUseVertexMask && (iGeom.getGeomType() == IGeometry::Type::Image || iGeom.getGeomType() == IGeometry::Type::RectGrid))
  {
    return {.output_actions =
                MakeErrorResult<OutputActions>(-3019, fmt::format("{}: The input geometry is {}, which is not vertex-based.  Vertex mask cannot be used.", humanName(), iGeom.getTypeName()))};
  }

  if(pUseVertexMask)
  {
    const auto maskPath = filterArgs.value<DataPath>(k_VertexMaskPath_Key);
    // ArraySelectionParameter also accepts StringArray and NeighborList for Boolean selections.
    // Keep the local type check until the parameter validates supported array kinds.
    // TODO(#1833): Revisit this guard after the shared fix preserves generic array support.
    if(dataStructure.getDataAs<BoolArrayType>(maskPath) == nullptr)
    {
      const auto& selectedObject = dataStructure.getDataRefAs<DataObject>(maskPath);
      return MakePreflightErrorResult(-3044, fmt::format("The selected Vertex Mask object '{}' has type '{}', but a scalar Boolean DataArray is required. Select a scalar Boolean DataArray.",
                                                         maskPath.toString(), selectedObject.getTypeName()));
    }
  }

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

// -----------------------------------------------------------------------------
Result<PartitionGeometry::PSGeomInfo> PartitionGeometryFilter::GenerateNodeBasedPsInfo(const DataStructure& dataStructure, const Arguments& filterArgs, const DataPath& geometryToPartitionPath,
                                                                                       const DataPath& attrMatrixPath)
{
  const auto& geometry = dataStructure.getDataRefAs<INodeGeometry0D>({geometryToPartitionPath});
  const auto& attrMatrix = dataStructure.getDataRefAs<AttributeMatrix>(attrMatrixPath);
  auto vertexTupleResult = ValidateVertexTupleCount(geometry, geometryToPartitionPath, attrMatrix.getNumberOfTuples(), attrMatrixPath);
  if(vertexTupleResult.invalid())
  {
    return {ConvertResultTo<PartitionGeometry::PSGeomInfo>(std::move(vertexTupleResult), {})};
  }
  if(geometry.getVerticesRef().getStoreType() != IDataStore::StoreType::Empty)
  {
    auto dimensionalityResult = DataCheckDimensionality(geometry);
    if(dimensionalityResult.invalid())
    {
      return {ConvertResultTo<PartitionGeometry::PSGeomInfo>(std::move(dimensionalityResult), {})};
    }
  }
  return GeneratePartitioningSchemeInfo(geometry, dataStructure, filterArgs);
}

// -----------------------------------------------------------------------------
Result<> PartitionGeometryFilter::DataCheckDimensionality(const INodeGeometry0D& geometry)
{
  Result<bool> yzPlaneResult = geometry.isYZPlane();
  if(yzPlaneResult.valid() && yzPlaneResult.value())
  {
    return MakeErrorResult(-3040, "Unable to create a partitioning scheme with a X dimension size of 0.  Vertices are in an YZ plane.  Use the Advanced or Bounding Box "
                                  "partitioning modes to manually create a partitioning scheme.");
  }

  Result<bool> xzPlaneResult = geometry.isXZPlane();
  if(xzPlaneResult.valid() && xzPlaneResult.value())
  {
    return MakeErrorResult(-3041, "Unable to create a partitioning scheme with a Y dimension size of 0.  Vertices are in an XZ plane.  Use the Advanced or Bounding Box "
                                  "partitioning modes to manually create a partitioning scheme.");
  }

  Result<bool> xyPlaneResult = geometry.isXYPlane();
  if(xyPlaneResult.valid() && xyPlaneResult.value())
  {
    return MakeErrorResult(-3042, "Unable to create a partitioning scheme with a Z dimension size of 0.  Vertices are in an XY plane.  Use the Advanced or Bounding Box "
                                  "partitioning modes to manually create a partitioning scheme.");
  }

  return {};
}

// -----------------------------------------------------------------------------
template <typename GeomType>
Result<> PartitionGeometryFilter::dataCheckPartitioningMode(const DataStructure& dataStructure, const Arguments& filterArgs, const GeomType& geometryToPartition) const
{
  auto pPartitioningModeValue = filterArgs.value<ChoicesParameter::ValueType>(k_PartitioningMode_Key);
  auto partitioningMode = static_cast<PartitioningMode>(pPartitioningModeValue);

  auto pMinGridCoordValue = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_MinGridCoord_Key);
  auto pMaxGridCoordValue = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_MaxGridCoord_Key);

  auto pInputGeomCellAMPathValue = filterArgs.value<DataPath>(k_InputGeometryCellAttributeMatrixPath_Key);
  const auto& attrMatrix = dataStructure.getDataRefAs<AttributeMatrix>({pInputGeomCellAMPathValue});
  const auto geometryToPartitionPath = filterArgs.value<DataPath>(k_InputGeometryToPartition_Key);

  switch(partitioningMode)
  {
  case PartitioningMode::Basic:
    return dataCheckBasicMode<GeomType>(geometryToPartition, attrMatrix, geometryToPartitionPath, pInputGeomCellAMPathValue);
  case PartitioningMode::Advanced:
    return dataCheckAdvancedMode<GeomType>(geometryToPartition, attrMatrix, geometryToPartitionPath, pInputGeomCellAMPathValue);
  case PartitioningMode::BoundingBox:
    return dataCheckBoundingBoxMode<GeomType>(pMinGridCoordValue, pMaxGridCoordValue, geometryToPartition, attrMatrix, geometryToPartitionPath, pInputGeomCellAMPathValue);
  case PartitioningMode::ExistingPartitionGrid:
    return DataCheckExistingGeometryMode();
  }

  return {};
}

// -----------------------------------------------------------------------------
template <typename GeomType>
Result<> PartitionGeometryFilter::dataCheckBasicMode(const GeomType& geometryToPartition, const AttributeMatrix& attrMatrix, const DataPath& geometryToPartitionPath,
                                                     const DataPath& attrMatrixPath) const
{
  Result<> result = dataCheckPartitioningScheme<GeomType>(geometryToPartition, attrMatrix, geometryToPartitionPath, attrMatrixPath);
  if(result.invalid())
  {
    return result;
  }

  return {};
}

// -----------------------------------------------------------------------------
template <typename GeomType>
Result<> PartitionGeometryFilter::dataCheckAdvancedMode(const GeomType& geometryToPartition, const AttributeMatrix& attrMatrix, const DataPath& geometryToPartitionPath,
                                                        const DataPath& attrMatrixPath) const
{
  Result<> result = dataCheckPartitioningScheme<GeomType>(geometryToPartition, attrMatrix, geometryToPartitionPath, attrMatrixPath);
  if(result.invalid())
  {
    return result;
  }

  return {};
}

// -----------------------------------------------------------------------------
template <typename GeomType>
Result<> PartitionGeometryFilter::dataCheckBoundingBoxMode(const FloatVec3Type& llCoord, const FloatVec3Type& urCoord, const GeomType& geometryToPartition, const AttributeMatrix& attrMatrix,
                                                           const DataPath& geometryToPartitionPath, const DataPath& attrMatrixPath) const
{
  if(llCoord.getX() > urCoord.getX())
  {
    return MakeErrorResult(-3006, fmt::format("{}: Lower Left Coordinate - X value ({}) is larger than the upper right coordinate X value ({}).", humanName(), llCoord.getX(), urCoord.getX()));
  }

  if(llCoord.getY() > urCoord.getY())
  {
    return MakeErrorResult(-3007, fmt::format("{}: Lower Left Coordinate - Y value ({}) is larger than the upper right coordinate Y value ({}).", humanName(), llCoord.getY(), urCoord.getY()));
  }

  if(llCoord.getZ() > urCoord.getZ())
  {
    return MakeErrorResult(-3008, fmt::format("{}: Lower Left Coordinate - Z value ({}) is larger than the upper right coordinate Z value ({}).", humanName(), llCoord.getZ(), urCoord.getZ()));
  }

  Result<> result = dataCheckPartitioningScheme<GeomType>(geometryToPartition, attrMatrix, geometryToPartitionPath, attrMatrixPath);
  if(result.invalid())
  {
    return result;
  }

  return {};
}

// -----------------------------------------------------------------------------
Result<> PartitionGeometryFilter::DataCheckExistingGeometryMode()
{
  // Nothing to do!
  return {};
}

// -----------------------------------------------------------------------------
template <typename GeomType>
Result<> PartitionGeometryFilter::dataCheckPartitioningScheme(const GeomType& geometryToPartition, const AttributeMatrix& attrMatrix, const DataPath& geometryToPartitionPath,
                                                              const DataPath& attrMatrixPath) const
{
  if constexpr(std::is_same_v<GeomType, ImageGeom> || std::is_same_v<GeomType, RectGridGeom>)
  {
    return ValidateCellTupleCount(geometryToPartition, geometryToPartitionPath, attrMatrix.getNumberOfTuples(), attrMatrixPath, -3009);
  }
  else
  {
    return validateVertexTupleCount(geometryToPartition, geometryToPartitionPath, attrMatrix.getNumberOfTuples(), attrMatrixPath);
  }
}

//------------------------------------------------------------------------------
Result<> PartitionGeometryFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                              const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{

  PartitionGeometryInputValues inputValues;

  inputValues.partitioning_mode = filterArgs.value<ChoicesParameter::ValueType>(k_PartitioningMode_Key);
  inputValues.starting_feature_id = filterArgs.value<int32>(k_StartingFeatureID_Key);
  inputValues.out_of_bounds_feature_id = filterArgs.value<int32>(k_OutOfBoundsFeatureID_Key);
  inputValues.number_of_cells_per_axis = filterArgs.value<VectorInt32ParameterType::ValueType>(k_NumberOfCellsPerAxis_Key);
  inputValues.partition_grid_origin = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_PartitionGridOrigin_Key);
  inputValues.cell_length = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_CellLength_Key);
  inputValues.min_grid_coord = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_MinGridCoord_Key);
  inputValues.max_grid_coord = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_MaxGridCoord_Key);
  inputValues.input_geom_cell_am_path = filterArgs.value<AttributeMatrixSelectionParameter::ValueType>(k_InputGeometryCellAttributeMatrixPath_Key);
  inputValues.partition_grid_geom_path = filterArgs.value<DataGroupCreationParameter::ValueType>(k_PartitionGridGeometry_Key);
  inputValues.partition_grid_cell_am_name = filterArgs.value<DataObjectNameParameter::ValueType>(k_PartitionGridCellAMName_Key);
  inputValues.partition_grid_feature_i_ds_array_name = filterArgs.value<DataObjectNameParameter::ValueType>(k_PartitionGridFeatureIDsName_Key);
  inputValues.input_geometry_to_partition = filterArgs.value<DataPath>(k_InputGeometryToPartition_Key);
  inputValues.partition_ids_array_name = filterArgs.value<DataObjectNameParameter::ValueType>(k_PartitionIdsArrayName_Key);
  inputValues.existing_partition_grid_path = filterArgs.value<DataPath>(k_ExistingPartitionGridPath_Key);
  inputValues.use_vertex_mask = filterArgs.value<bool>(k_UseVertexMask_Key);
  inputValues.vertex_mask_path = filterArgs.value<DataPath>(k_VertexMaskPath_Key);
  inputValues.feature_attr_matrix_name = filterArgs.value<DataObjectNameParameter::ValueType>(k_FeatureAttrMatrixName_Key);

  return PartitionGeometry(dataStructure, messageHandler, shouldCancel, &inputValues)();
}
} // namespace nx::core
