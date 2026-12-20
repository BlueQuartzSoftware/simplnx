#include "CreateGeometryFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/CreateGeometry.hpp"

#include "simplnx/Common/TypeTraits.hpp"
#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"
#include "simplnx/Filter/Actions/CreateGeometry1DAction.hpp"
#include "simplnx/Filter/Actions/CreateGeometry2DAction.hpp"
#include "simplnx/Filter/Actions/CreateGeometry3DAction.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Filter/Actions/CreateRectGridGeometryAction.hpp"
#include "simplnx/Filter/Actions/CreateVertexGeometryAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/DataObjectUtilities.hpp"
#include "simplnx/Utilities/GeometryUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <sstream>
#include <string>

using namespace std::string_literals;

using namespace nx::core;

namespace
{
constexpr int32 k_DimensionsProduct = -86154;
} // namespace

namespace nx::core
{

//------------------------------------------------------------------------------
std::string CreateGeometryFilter::name() const
{
  return FilterTraits<CreateGeometryFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string CreateGeometryFilter::className() const
{
  return FilterTraits<CreateGeometryFilter>::className;
}

//------------------------------------------------------------------------------
Uuid CreateGeometryFilter::uuid() const
{
  return FilterTraits<CreateGeometryFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string CreateGeometryFilter::humanName() const
{
  return "Create Geometry";
}

//------------------------------------------------------------------------------
std::vector<std::string> CreateGeometryFilter::defaultTags() const
{
  return {className(), "Core", "Generation", "Geometry", "Create Geometry"};
}

//------------------------------------------------------------------------------
Parameters CreateGeometryFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insertLinkableParameter(std::make_unique<ChoicesParameter>(k_GeometryType_Key, "Geometry Type", "The type of Geometry to create", 0, GetAllGeometryTypesAsStrings()));
  params.insert(std::make_unique<ChoicesParameter>(k_LengthUnitType_Key, "Length Unit", "The length unit to be used in the geometry", to_underlying(IGeometry::LengthUnit::Millimeter),
                                                   IGeometry::GetAllLengthUnitStrings()));
  params.insert(std::make_unique<BoolParameter>(k_WarningsAsErrors_Key, "Treat Geometry Warnings as Errors", "Whether run time warnings for Geometries should be treated as errors", false));
  params.insert(std::make_unique<ChoicesParameter>(k_ArrayHandling_Key, "Array Handling",
                                                   "Determines if the arrays that make up the geometry primitives should be Moved or Copied to the created Geometry object.",
                                                   to_underlying(ArrayHandlingType::Move), ChoicesParameter::ChoicesType{"Copy Attribute Arrays", "Move Attribute Arrays" /*, "Reference Array"*/}));

  params.insert(std::make_unique<VectorUInt64ParameterType>(k_Dimensions_Key, "Dimensions", "The number of cells in each of the X, Y, Z directions", std::vector<uint64_t>{20ULL, 60ULL, 200ULL},
                                                            std::vector<std::string>{"X"s, "Y"s, "Z"s}, VectorUInt64ParameterType::BoundsType::AtLeast(1)));
  params.insert(
      std::make_unique<VectorFloat32ParameterType>(k_Origin_Key, "Origin", "The origin of each of the axes in X, Y, Z order", std::vector<float32>(3), std::vector<std::string>{"X"s, "Y"s, "Z"s}));
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_Spacing_Key, "Spacing", "The length scale of each voxel/pixel", std::vector<float32>{1.0F, 1.0F, 1.0F},
                                                             std::vector<std::string>{"X"s, "Y"s, "Z"s}, VectorFloat32ParameterType::BoundsType::Positive()));

  params.insert(std::make_unique<ArraySelectionParameter>(k_XBoundsPath_Key, "X Bounds", "The spatial locations of the planes along the x direction", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::float32}, ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_YBoundsPath_Key, "Y Bounds", "The spatial locations of the planes along the y direction", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::float32}, ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_ZBoundsPath_Key, "Z Bounds", "The spatial locations of the planes along the z direction", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::float32}, ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insert(std::make_unique<ArraySelectionParameter>(k_VertexListPath_Key, "Shared Vertex List", "The complete path to the data array defining the point coordinates for the geometry", DataPath{},
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::float32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{3}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_EdgeListPath_Key, "Edge List", "The complete path to the data array defining the edges for the geometry", DataPath{},
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::uint64},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{2}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_TriangleListPath_Key, "Triangle List", "The complete path to the data array defining the (triangular) faces for the geometry", DataPath{},
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::uint64},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{3}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_QuadrilateralListPath_Key, "Quadrilateral List", "The complete path to the data array defining the (quad) faces for the geometry",
                                                          DataPath{}, GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::uint64},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{4}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_TetrahedralListPath_Key, "Tetrahedral List", "The complete path to the data array defining the tetrahedral elements for the geometry",
                                                          DataPath{}, GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::uint64},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{4}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_HexahedralListPath_Key, "Hexahedral List", "The complete path to the data array defining the hexahedral elements for the geometry",
                                                          DataPath{}, GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::uint64},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{8}}));

  params.insertSeparator(Parameters::Separator{"Output Data Object(s)"});
  params.insert(std::make_unique<DataGroupCreationParameter>(k_GeometryPath_Key, "Geometry Name", "The complete path to the geometry to be created", DataPath({"Geometry"})));
  params.insert(std::make_unique<DataObjectNameParameter>(k_VertexAttributeMatrixName_Key, "Vertex Attribute Matrix", "The name of the vertex attribute matrix to be created with the geometry",
                                                          INodeGeometry0D::k_VertexAttributeMatrixName));
  params.insert(std::make_unique<DataObjectNameParameter>(k_EdgeAttributeMatrixName_Key, "Edge Attribute Matrix", "The name of the edge attribute matrix to be created with the geometry",
                                                          INodeGeometry1D::k_EdgeAttributeMatrixName));
  params.insert(std::make_unique<DataObjectNameParameter>(k_FaceAttributeMatrixName_Key, "Face Attribute Matrix", "The name of the face attribute matrix to be created with the geometry",
                                                          INodeGeometry2D::k_FaceAttributeMatrixName));
  params.insert(std::make_unique<DataObjectNameParameter>(k_CellAttributeMatrixName_Key, "Cell Attribute Matrix", "The name of the cell attribute matrix to be created with the geometry",
                                                          IGridGeometry::k_CellAttributeMatrixName));

  // setup linked parameters
  // image
  params.linkParameters(k_GeometryType_Key, k_Dimensions_Key, std::make_any<ChoicesParameter::ValueType>(0));
  params.linkParameters(k_GeometryType_Key, k_Origin_Key, std::make_any<ChoicesParameter::ValueType>(0));
  params.linkParameters(k_GeometryType_Key, k_Spacing_Key, std::make_any<ChoicesParameter::ValueType>(0));
  params.linkParameters(k_GeometryType_Key, k_CellAttributeMatrixName_Key, std::make_any<ChoicesParameter::ValueType>(0));
  // rect grid
  params.linkParameters(k_GeometryType_Key, k_XBoundsPath_Key, std::make_any<ChoicesParameter::ValueType>(1));
  params.linkParameters(k_GeometryType_Key, k_YBoundsPath_Key, std::make_any<ChoicesParameter::ValueType>(1));
  params.linkParameters(k_GeometryType_Key, k_ZBoundsPath_Key, std::make_any<ChoicesParameter::ValueType>(1));
  params.linkParameters(k_GeometryType_Key, k_CellAttributeMatrixName_Key, std::make_any<ChoicesParameter::ValueType>(1));
  // vertex
  params.linkParameters(k_GeometryType_Key, k_VertexListPath_Key, std::make_any<ChoicesParameter::ValueType>(2));
  params.linkParameters(k_GeometryType_Key, k_VertexAttributeMatrixName_Key, std::make_any<ChoicesParameter::ValueType>(2));
  // edge
  params.linkParameters(k_GeometryType_Key, k_VertexListPath_Key, std::make_any<ChoicesParameter::ValueType>(3));
  params.linkParameters(k_GeometryType_Key, k_EdgeListPath_Key, std::make_any<ChoicesParameter::ValueType>(3));
  params.linkParameters(k_GeometryType_Key, k_VertexAttributeMatrixName_Key, std::make_any<ChoicesParameter::ValueType>(3));
  params.linkParameters(k_GeometryType_Key, k_EdgeAttributeMatrixName_Key, std::make_any<ChoicesParameter::ValueType>(3));
  // triangle
  params.linkParameters(k_GeometryType_Key, k_VertexListPath_Key, std::make_any<ChoicesParameter::ValueType>(4));
  params.linkParameters(k_GeometryType_Key, k_TriangleListPath_Key, std::make_any<ChoicesParameter::ValueType>(4));
  params.linkParameters(k_GeometryType_Key, k_VertexAttributeMatrixName_Key, std::make_any<ChoicesParameter::ValueType>(4));
  params.linkParameters(k_GeometryType_Key, k_FaceAttributeMatrixName_Key, std::make_any<ChoicesParameter::ValueType>(4));
  // quad
  params.linkParameters(k_GeometryType_Key, k_VertexListPath_Key, std::make_any<ChoicesParameter::ValueType>(5));
  params.linkParameters(k_GeometryType_Key, k_QuadrilateralListPath_Key, std::make_any<ChoicesParameter::ValueType>(5));
  params.linkParameters(k_GeometryType_Key, k_VertexAttributeMatrixName_Key, std::make_any<ChoicesParameter::ValueType>(5));
  params.linkParameters(k_GeometryType_Key, k_FaceAttributeMatrixName_Key, std::make_any<ChoicesParameter::ValueType>(5));
  // tet
  params.linkParameters(k_GeometryType_Key, k_VertexListPath_Key, std::make_any<ChoicesParameter::ValueType>(6));
  params.linkParameters(k_GeometryType_Key, k_TetrahedralListPath_Key, std::make_any<ChoicesParameter::ValueType>(6));
  params.linkParameters(k_GeometryType_Key, k_VertexAttributeMatrixName_Key, std::make_any<ChoicesParameter::ValueType>(6));
  params.linkParameters(k_GeometryType_Key, k_CellAttributeMatrixName_Key, std::make_any<ChoicesParameter::ValueType>(6));
  // hex
  params.linkParameters(k_GeometryType_Key, k_VertexListPath_Key, std::make_any<ChoicesParameter::ValueType>(7));
  params.linkParameters(k_GeometryType_Key, k_HexahedralListPath_Key, std::make_any<ChoicesParameter::ValueType>(7));
  params.linkParameters(k_GeometryType_Key, k_VertexAttributeMatrixName_Key, std::make_any<ChoicesParameter::ValueType>(7));
  params.linkParameters(k_GeometryType_Key, k_CellAttributeMatrixName_Key, std::make_any<ChoicesParameter::ValueType>(7));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType CreateGeometryFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType CreateGeometryFilter::clone() const
{
  return std::make_unique<CreateGeometryFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult CreateGeometryFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                             const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pGeometryPath = filterArgs.value<DataPath>(k_GeometryPath_Key);
  auto pGeometryType = filterArgs.value<ChoicesParameter::ValueType>(k_GeometryType_Key);
  auto pArrayHandling = filterArgs.value<ChoicesParameter::ValueType>(k_ArrayHandling_Key);

  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  // collect arguments common to multiple geometry types all at once
  DataPath pVertexListPath;
  std::string pVertexAMName;
  std::string pFaceAMName;
  std::string pCellAMName;
  if(pGeometryType == k_VertexGeometry || pGeometryType == k_EdgeGeometry || pGeometryType == k_TriangleGeometry || pGeometryType == k_QuadGeometry || pGeometryType == k_TetGeometry ||
     pGeometryType == k_HexGeometry)
  {
    pVertexListPath = filterArgs.value<DataPath>(k_VertexListPath_Key);
    pVertexAMName = filterArgs.value<std::string>(k_VertexAttributeMatrixName_Key);
  }
  if(pGeometryType == k_TriangleGeometry || pGeometryType == k_QuadGeometry)
  {
    pFaceAMName = filterArgs.value<std::string>(k_FaceAttributeMatrixName_Key);
  }
  if(pGeometryType == k_ImageGeometry || pGeometryType == k_RectGridGeometry || pGeometryType == k_TetGeometry || pGeometryType == k_HexGeometry)
  {
    pCellAMName = filterArgs.value<std::string>(k_CellAttributeMatrixName_Key);
  }

  // create geometry actions & deferred delete data actions if move arrays option selected
  if(pGeometryType == k_ImageGeometry) // ImageGeom
  {
    auto pDimensionsValue = filterArgs.value<VectorUInt64ParameterType::ValueType>(k_Dimensions_Key);
    auto pOriginValue = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_Origin_Key);
    auto pSpacingValue = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_Spacing_Key);
    auto dimensionValidation = geometry_utilities::ValidateImageDimensionProduct(pDimensionsValue, "Dimensions", k_DimensionsProduct);
    if(dimensionValidation.invalid())
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(dimensionValidation))};
    }
    std::stringstream ss;
    ss << "Extents:\n"
       << "X Extent: 0 to " << pDimensionsValue[0] - 1 << " (dimension: " << pDimensionsValue[0] << ")\n"
       << "Y Extent: 0 to " << pDimensionsValue[1] - 1 << " (dimension: " << pDimensionsValue[1] << ")\n"
       << "Z Extent: 0 to " << pDimensionsValue[2] - 1 << " (dimension: " << pDimensionsValue[2] << ")\n"
       << "Bounds:\n"
       << "X Range: " << pOriginValue[0] << " to " << (pOriginValue[0] + static_cast<float>(pDimensionsValue[0]) * pSpacingValue[0])
       << " (delta: " << (static_cast<float>(pDimensionsValue[0]) * pSpacingValue[0]) << ")\n"
       << "Y Range: " << (pOriginValue[1]) << " to " << (pOriginValue[1] + static_cast<float>(pDimensionsValue[1]) * pSpacingValue[1])
       << " (delta: " << (static_cast<float>(pDimensionsValue[1]) * pSpacingValue[1]) << ")\n"
       << "Z Range: " << (pOriginValue[2]) << " to " << (pOriginValue[2] + static_cast<float>(pDimensionsValue[2]) * pSpacingValue[2])
       << " (delta: " << (static_cast<float>(pDimensionsValue[2]) * pSpacingValue[2]) << ")\n";
    std::string boxDimensions = ss.str();

    auto createImageGeometryAction =
        std::make_unique<CreateImageGeometryAction>(pGeometryPath, CreateImageGeometryAction::DimensionType({pDimensionsValue[0], pDimensionsValue[1], pDimensionsValue[2]}), pOriginValue,
                                                    pSpacingValue, pCellAMName, IGeometry::GetLengthUnitFromChoiceIndex(filterArgs.value<ChoicesParameter::ValueType>(k_LengthUnitType_Key)));

    resultOutputActions.value().appendAction(std::move(createImageGeometryAction));
    preflightUpdatedValues.push_back({"BoxDimensions", boxDimensions});
  }
  if(pGeometryType == k_RectGridGeometry) // RectGridGeom
  {
    auto pXBoundsPath = filterArgs.value<DataPath>(k_XBoundsPath_Key);
    auto pYBoundsPath = filterArgs.value<DataPath>(k_YBoundsPath_Key);
    auto pZBoundsPath = filterArgs.value<DataPath>(k_ZBoundsPath_Key);
    const auto& xBounds = dataStructure.getDataRefAs<Float32ArrayType>(pXBoundsPath);
    const auto& yBounds = dataStructure.getDataRefAs<Float32ArrayType>(pYBoundsPath);
    const auto& zBounds = dataStructure.getDataRefAs<Float32ArrayType>(pZBoundsPath);
    const auto xTuples = xBounds.getNumberOfTuples();
    const auto yTuples = yBounds.getNumberOfTuples();
    const auto zTuples = zBounds.getNumberOfTuples();
    if((xTuples.has_value() && xTuples->value < 2) || (yTuples.has_value() && yTuples->value < 2) || (zTuples.has_value() && zTuples->value < 2))
    {
      return {.output_actions = {nonstd::make_unexpected(std::vector<Error>{
                  Error{.code = -9844,
                        .message = fmt::format("One of the bounds arrays has a size less than two; all sizes must be at least two\nX Bounds Size: {}\nY Bounds Size: {}\nZ Bounds Size: {}\n",
                                               FormatTupleCount(xTuples), FormatTupleCount(yTuples), FormatTupleCount(zTuples))}})}};
    }

    auto createRectGridGeometryAction = std::make_unique<CreateRectGridGeometryAction>(pGeometryPath, pXBoundsPath, pYBoundsPath, pZBoundsPath, pCellAMName, ArrayHandlingType{pArrayHandling});
    resultOutputActions.value().appendAction(std::move(createRectGridGeometryAction));
  }
  if(pGeometryType == k_VertexGeometry) // VertexGeom
  {
    auto createVertexGeomAction = std::make_unique<CreateVertexGeometryAction>(pGeometryPath, pVertexListPath, pVertexAMName, ArrayHandlingType{pArrayHandling});
    resultOutputActions.value().appendAction(std::move(createVertexGeomAction));
  }
  if(pGeometryType == k_EdgeGeometry) // EdgeGeom
  {
    auto pEdgeListPath = filterArgs.value<DataPath>(k_EdgeListPath_Key);
    auto pEdgeAMName = filterArgs.value<std::string>(k_EdgeAttributeMatrixName_Key);

    auto createEdgeGeomAction = std::make_unique<CreateEdgeGeometryActionType>(pGeometryPath, pVertexListPath, pEdgeListPath, pVertexAMName, pEdgeAMName, ArrayHandlingType{pArrayHandling});
    resultOutputActions.value().appendAction(std::move(createEdgeGeomAction));
  }
  if(pGeometryType == k_TriangleGeometry) // TriangleGeom
  {
    auto pTriangleListPath = filterArgs.value<DataPath>(k_TriangleListPath_Key);

    auto createTriangleGeomAction =
        std::make_unique<CreateTriangleGeometryActionType>(pGeometryPath, pVertexListPath, pTriangleListPath, pVertexAMName, pFaceAMName, ArrayHandlingType{pArrayHandling});
    resultOutputActions.value().appendAction(std::move(createTriangleGeomAction));
  }
  if(pGeometryType == k_QuadGeometry) // QuadGeom
  {
    auto pQuadListPath = filterArgs.value<DataPath>(k_QuadrilateralListPath_Key);

    auto createQuadGeomAction = std::make_unique<CreateQuadGeometryActionType>(pGeometryPath, pVertexListPath, pQuadListPath, pVertexAMName, pFaceAMName, ArrayHandlingType{pArrayHandling});
    resultOutputActions.value().appendAction(std::move(createQuadGeomAction));
  }
  if(pGeometryType == k_TetGeometry) // TetrahedralGeom
  {
    auto pTetListPath = filterArgs.value<DataPath>(k_TetrahedralListPath_Key);

    auto createTetGeomAction = std::make_unique<CreateTetrahedralGeometryActionType>(pGeometryPath, pVertexListPath, pTetListPath, pVertexAMName, pCellAMName, ArrayHandlingType{pArrayHandling});
    resultOutputActions.value().appendAction(std::move(createTetGeomAction));
  }
  if(pGeometryType == k_HexGeometry) // HexahedralGeom
  {
    auto pHexListPath = filterArgs.value<DataPath>(k_HexahedralListPath_Key);

    auto createHexGeomAction = std::make_unique<CreateHexahedralGeometryActionType>(pGeometryPath, pVertexListPath, pHexListPath, pVertexAMName, pCellAMName, ArrayHandlingType{pArrayHandling});
    resultOutputActions.value().appendAction(std::move(createHexGeomAction));
  }

  // Return both the resultOutputActions and the preflightUpdatedValues via std::move()
  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> CreateGeometryFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                           const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  CreateGeometryInputValues inputValues;
  inputValues.geometry_type_index = filterArgs.value<ChoicesParameter::ValueType>(k_GeometryType_Key);
  inputValues.length_unit_index = filterArgs.value<ChoicesParameter::ValueType>(k_LengthUnitType_Key);
  inputValues.output_geometry_path = filterArgs.value<DataPath>(k_GeometryPath_Key);
  inputValues.warnings_as_errors = filterArgs.value<bool>(k_WarningsAsErrors_Key);
  inputValues.array_handling_index = filterArgs.value<ChoicesParameter::ValueType>(k_ArrayHandling_Key);
  inputValues.dimensions = filterArgs.value<VectorUInt64ParameterType::ValueType>(k_Dimensions_Key);
  inputValues.origin = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_Origin_Key);
  inputValues.spacing = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_Spacing_Key);
  inputValues.x_bounds_path = filterArgs.value<DataPath>(k_XBoundsPath_Key);
  inputValues.y_bounds_path = filterArgs.value<DataPath>(k_YBoundsPath_Key);
  inputValues.z_bounds_path = filterArgs.value<DataPath>(k_ZBoundsPath_Key);
  inputValues.vertex_list_path = filterArgs.value<DataPath>(k_VertexListPath_Key);
  inputValues.edge_list_path = filterArgs.value<DataPath>(k_EdgeListPath_Key);
  inputValues.triangle_list_path = filterArgs.value<DataPath>(k_TriangleListPath_Key);
  inputValues.quadrilateral_list_path = filterArgs.value<DataPath>(k_QuadrilateralListPath_Key);
  inputValues.tetrahedral_list_path = filterArgs.value<DataPath>(k_TetrahedralListPath_Key);
  inputValues.hexahedral_list_path = filterArgs.value<DataPath>(k_HexahedralListPath_Key);
  inputValues.vertex_attribute_matrix_name = filterArgs.value<std::string>(k_VertexAttributeMatrixName_Key);
  inputValues.edge_attribute_matrix_name = filterArgs.value<std::string>(k_EdgeAttributeMatrixName_Key);
  inputValues.face_attribute_matrix_name = filterArgs.value<std::string>(k_FaceAttributeMatrixName_Key);
  inputValues.cell_attribute_matrix_name = filterArgs.value<std::string>(k_CellAttributeMatrixName_Key);

  return CreateGeometry(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_GeometryTypeKey = "GeometryType";
constexpr StringLiteralType k_DataContainerNameKey = "DataContainerName";
constexpr StringLiteralType k_SharedVertexListArrayPath0Key = "SharedVertexListArrayPath0";
constexpr StringLiteralType k_SharedVertexListArrayPath1Key = "SharedVertexListArrayPath1";
constexpr StringLiteralType k_SharedVertexListArrayPath2Key = "SharedVertexListArrayPath2";
constexpr StringLiteralType k_SharedVertexListArrayPath3Key = "SharedVertexListArrayPath3";
constexpr StringLiteralType k_SharedVertexListArrayPath4Key = "SharedVertexListArrayPath4";
constexpr StringLiteralType k_SharedVertexListArrayPath5Key = "SharedVertexListArrayPath5";
constexpr StringLiteralType k_SharedEdgeListArrayPathKey = "SharedEdgeListArrayPath";
constexpr StringLiteralType k_SharedTriListArrayPathKey = "SharedTriListArrayPath";
constexpr StringLiteralType k_SharedQuadListArrayPathKey = "SharedQuadListArrayPath";
constexpr StringLiteralType k_SharedTetListArrayPathKey = "SharedTetListArrayPath";
constexpr StringLiteralType k_SharedHexListArrayPathKey = "SharedHexListArrayPath";
constexpr StringLiteralType k_XBoundsArrayPathKey = "XBoundsArrayPath";
constexpr StringLiteralType k_YBoundsArrayPathKey = "YBoundsArrayPath";
constexpr StringLiteralType k_ZBoundsArrayPathKey = "ZBoundsArrayPath";
constexpr StringLiteralType k_DimensionsKey = "Dimensions";
constexpr StringLiteralType k_OriginKey = "Origin";
constexpr StringLiteralType k_SpacingKey = "Spacing";
constexpr StringLiteralType k_ResolutionKey = "Resolution";
constexpr StringLiteralType k_ImageCellAttributeMatrixNameKey = "ImageCellAttributeMatrixName";
constexpr StringLiteralType k_RectGridCellAttributeMatrixNameKey = "RectGridCellAttributeMatrixName";
constexpr StringLiteralType k_VertexAttributeMatrixName0Key = "VertexAttributeMatrixName0";
constexpr StringLiteralType k_VertexAttributeMatrixName1Key = "VertexAttributeMatrixName1";
constexpr StringLiteralType k_VertexAttributeMatrixName2Key = "VertexAttributeMatrixName2";
constexpr StringLiteralType k_VertexAttributeMatrixName3Key = "VertexAttributeMatrixName3";
constexpr StringLiteralType k_VertexAttributeMatrixName4Key = "VertexAttributeMatrixName4";
constexpr StringLiteralType k_VertexAttributeMatrixName5Key = "VertexAttributeMatrixName5";
constexpr StringLiteralType k_EdgeAttributeMatrixNameKey = "EdgeAttributeMatrixName";
constexpr StringLiteralType k_FaceAttributeMatrixName0Key = "FaceAttributeMatrixName0";
constexpr StringLiteralType k_FaceAttributeMatrixName1Key = "FaceAttributeMatrixName1";
constexpr StringLiteralType k_TetCellAttributeMatrixNameKey = "TetCellAttributeMatrixName";
constexpr StringLiteralType k_HexCellAttributeMatrixNameKey = "HexCellAttributeMatrixName";
constexpr StringLiteralType k_TreatWarningsAsErrorsKey = "TreatWarningsAsErrors";
constexpr StringLiteralType k_ArrayHandlingKey = "ArrayHandling";
} // namespace simpl
} // namespace

Result<Arguments> CreateGeometryFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = CreateGeometryFilter().getDefaultArguments();
  std::vector<Result<>> results;

  // This section is done this way so that we can get access to the geometry
  // type and convert other parameters based on the geometry type
  auto result = simpl_conversion::ChoiceFilterParameterConverter::Convert(json[simpl::k_GeometryTypeKey]);
  if(result.valid())
  {
    auto geometryType = static_cast<IGeometry::Type>(result.value());
    switch(geometryType)
    {
    case IGeometry::Type::Vertex: {
      results.push_back(
          simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixNameFilterParameterConverter>(args, json, simpl::k_VertexAttributeMatrixName0Key, k_VertexAttributeMatrixName_Key));
      results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SharedVertexListArrayPath0Key, k_VertexListPath_Key));
      break;
    }
    case IGeometry::Type::Edge: {
      results.push_back(
          simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixNameFilterParameterConverter>(args, json, simpl::k_VertexAttributeMatrixName1Key, k_VertexAttributeMatrixName_Key));
      results.push_back(
          simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixNameFilterParameterConverter>(args, json, simpl::k_EdgeAttributeMatrixNameKey, k_CellAttributeMatrixName_Key));
      results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SharedVertexListArrayPath1Key, k_VertexListPath_Key));
      break;
    }
    case IGeometry::Type::Triangle: {
      results.push_back(
          simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixNameFilterParameterConverter>(args, json, simpl::k_VertexAttributeMatrixName2Key, k_VertexAttributeMatrixName_Key));
      results.push_back(
          simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixNameFilterParameterConverter>(args, json, simpl::k_FaceAttributeMatrixName0Key, k_FaceAttributeMatrixName_Key));
      results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SharedVertexListArrayPath2Key, k_VertexListPath_Key));
      break;
    }
    case IGeometry::Type::Quad: {

      results.push_back(
          simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixNameFilterParameterConverter>(args, json, simpl::k_VertexAttributeMatrixName3Key, k_VertexAttributeMatrixName_Key));
      results.push_back(
          simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixNameFilterParameterConverter>(args, json, simpl::k_FaceAttributeMatrixName1Key, k_FaceAttributeMatrixName_Key));
      results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SharedVertexListArrayPath3Key, k_VertexListPath_Key));
      break;
    }
    case IGeometry::Type::Tetrahedral: {
      results.push_back(
          simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixNameFilterParameterConverter>(args, json, simpl::k_VertexAttributeMatrixName4Key, k_VertexAttributeMatrixName_Key));
      results.push_back(
          simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixNameFilterParameterConverter>(args, json, simpl::k_TetCellAttributeMatrixNameKey, k_CellAttributeMatrixName_Key));
      results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SharedVertexListArrayPath4Key, k_VertexListPath_Key));
      break;
    }
    case IGeometry::Type::Hexahedral: {
      results.push_back(
          simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixNameFilterParameterConverter>(args, json, simpl::k_VertexAttributeMatrixName5Key, k_VertexAttributeMatrixName_Key));
      results.push_back(
          simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixNameFilterParameterConverter>(args, json, simpl::k_HexCellAttributeMatrixNameKey, k_CellAttributeMatrixName_Key));
      results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SharedVertexListArrayPath5Key, k_VertexListPath_Key));
      break;
    }
    case IGeometry::Type::Image: {
      results.push_back(
          simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixNameFilterParameterConverter>(args, json, simpl::k_ImageCellAttributeMatrixNameKey, k_CellAttributeMatrixName_Key));
      break;
    }
    case IGeometry::Type::RectGrid: {
      results.push_back(
          simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixNameFilterParameterConverter>(args, json, simpl::k_RectGridCellAttributeMatrixNameKey, k_CellAttributeMatrixName_Key));
      break;
    }
    default: {
      break;
    }
    }

    // Insert the geometry type value into args
    args.insertOrAssign(k_GeometryType_Key, std::make_any<typename simpl_conversion::ChoiceFilterParameterConverter::ValueType>(result.value()));
  }

  // Push the geometry type conversion result
  results.push_back(ConvertResult(std::move(result)));

  // Continue converting all the other parameters...

  // Length Unit parameter is not applicable in NX
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::BooleanFilterParameterConverter>(args, json, simpl::k_TreatWarningsAsErrorsKey, k_WarningsAsErrors_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::ChoiceFilterParameterConverter>(args, json, simpl::k_ArrayHandlingKey, k_ArrayHandling_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::Vec3FilterParameterConverter<uint64>>(args, json, simpl::k_DimensionsKey, k_Dimensions_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::Vec3FilterParameterConverter<float32>>(args, json, simpl::k_OriginKey, k_Origin_Key));
  Result<> spacingResult = simpl_conversion::ConvertParameter<simpl_conversion::Vec3FilterParameterConverter<float32>>(args, json, simpl::k_SpacingKey, k_Spacing_Key);
  if(spacingResult.invalid())
  {
    // 6.5 key for spacing was named resolution
    results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatVec3FilterParameterConverterType>(args, json, simpl::k_ResolutionKey, k_Spacing_Key));
  }
  else
  {
    results.push_back(std::move(spacingResult));
  }
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_XBoundsArrayPathKey, k_XBoundsPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_YBoundsArrayPathKey, k_YBoundsPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_ZBoundsArrayPathKey, k_ZBoundsPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SharedEdgeListArrayPathKey, k_EdgeListPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SharedTriListArrayPathKey, k_TriangleListPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SharedQuadListArrayPathKey, k_QuadrilateralListPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SharedTetListArrayPathKey, k_TetrahedralListPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SharedHexListArrayPathKey, k_HexahedralListPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionToGeometrySelectionFilterParameterConverter>(args, json, simpl::k_DataContainerNameKey, k_GeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixNameFilterParameterConverter>(args, json, simpl::k_EdgeAttributeMatrixNameKey, k_EdgeAttributeMatrixName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
