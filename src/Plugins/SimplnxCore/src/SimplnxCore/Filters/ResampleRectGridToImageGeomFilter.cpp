#include "ResampleRectGridToImageGeomFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/ResampleRectGridToImageGeom.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/RectGridGeom.hpp"
#include "simplnx/DataStructure/INeighborList.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Filter/Actions/CreateNeighborListAction.hpp"
#include "simplnx/Filter/Actions/CreateStringArrayAction.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <array>
#include <limits>

using namespace nx::core;

namespace
{
constexpr std::array<int32, 3> k_ZeroDimensions = {-86156, -86157, -86158};
constexpr std::array<int32, 3> k_NegativeDimensions = {-7362, -7363, -7364};
constexpr int32 k_DimensionProduct = -86174;
/**
 * @brief Checks requested positive dimensions and their product before output actions.
 * @param dimensions Gives signed XYZ counts.
 * @pre dimensions has three components.
 * @return A dimension or tuple-product error, otherwise success.
 */
Result<> ValidateResampleDimensions(nonstd::span<const int32> dimensions)
{
  usize product = 1;
  for(usize axis = 0; axis < 3; ++axis)
  {
    if(dimensions[axis] <= 0)
    {
      return MakeErrorResult(dimensions[axis] < 0 ? k_NegativeDimensions[axis] : k_ZeroDimensions[axis], fmt::format("Dimensions {} value {} must be at least 1.", "XYZ"[axis], dimensions[axis]));
    }
  }
  for(usize axis = 0; axis < 3; ++axis)
  {
    if(static_cast<usize>(dimensions[axis]) > std::numeric_limits<usize>::max() / product)
    {
      return MakeErrorResult(k_DimensionProduct, fmt::format("Dimensions tuple product cannot fit usize: X={}, Y={}, Z={}.", dimensions[0], dimensions[1], dimensions[2]));
    }
    product *= static_cast<usize>(dimensions[axis]);
  }
  return {};
}
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ResampleRectGridToImageGeomFilter::name() const
{
  return FilterTraits<ResampleRectGridToImageGeomFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ResampleRectGridToImageGeomFilter::className() const
{
  return FilterTraits<ResampleRectGridToImageGeomFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ResampleRectGridToImageGeomFilter::uuid() const
{
  return FilterTraits<ResampleRectGridToImageGeomFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ResampleRectGridToImageGeomFilter::humanName() const
{
  return "Resample Rectilinear Grid to Image Geom";
}

//------------------------------------------------------------------------------
std::vector<std::string> ResampleRectGridToImageGeomFilter::defaultTags() const
{
  return {className(), "Unsupported", "Sampling"};
}

//------------------------------------------------------------------------------
Parameters ResampleRectGridToImageGeomFilter::parameters() const
{
  Parameters params;

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Geometry Parameters"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_RectilinearGridPath_Key, "Input Rectilinear Grid", "Path to the RectGrid Geometry to be re-sampled", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::RectGrid}));
  params.insert(std::make_unique<MultiArraySelectionParameter>(
      k_SelectedDataArrayPaths_Key, "Attribute Arrays to Copy", "Rectilinear Grid Cell Data to possibly copy", MultiArraySelectionParameter::ValueType{},
      MultiArraySelectionParameter::AllowedTypeSetType{IArray::ArrayType::DataArray, IArray::ArrayType::StringArray, IArray::ArrayType::NeighborListArray}, GetAllDataTypes()));
  params.insertSeparator(Parameters::Separator{"Output Image Geometry"});
  params.insert(std::make_unique<VectorInt32ParameterType>(k_Dimensions_Key, "Dimensions (Voxels)", "The image geometry voxel dimensions in which to re-sample the rectilinear grid geometry",
                                                           std::vector<int32>{128, 128, 128}, std::vector<std::string>{"x", "y", "z"}));
  params.insert(std::make_unique<DataGroupCreationParameter>(k_ImageGeometryPath_Key, "Created Image Geometry", "Path to the created Image Geometry", DataPath({"Image Geometry"})));
  params.insert(std::make_unique<DataObjectNameParameter>(k_ImageGeomCellAttributeMatrixName_Key, "Cell Attribute Matrix", "The name of the cell data Attribute Matrix created with the Image Geometry",
                                                          ImageGeom::k_CellAttributeMatrixName));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ResampleRectGridToImageGeomFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ResampleRectGridToImageGeomFilter::clone() const
{
  return std::make_unique<ResampleRectGridToImageGeomFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ResampleRectGridToImageGeomFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                          const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pRectilinearGridPathValue = filterArgs.value<DataPath>(k_RectilinearGridPath_Key);
  auto pSelectedDataArrayPathsValue = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_SelectedDataArrayPaths_Key);
  auto pDimensionsValue = filterArgs.value<VectorInt32ParameterType::ValueType>(k_Dimensions_Key);
  auto pImageGeometryPathValue = filterArgs.value<DataPath>(k_ImageGeometryPath_Key);
  auto pImageGeomCellAttributeMatrixNameValue = filterArgs.value<std::string>(k_ImageGeomCellAttributeMatrixName_Key);

  Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  // check for valid inputs
  if(pSelectedDataArrayPathsValue.empty())
  {
    return MakePreflightErrorResult(-7360, "At least one attribute array must be selected");
  }

  auto tupleValidityCheck = dataStructure.validateNumberOfTuples(pSelectedDataArrayPathsValue);
  if(!tupleValidityCheck)
  {
    return {.output_actions =
                MakeErrorResult<OutputActions>(-7361, fmt::format("The following DataArrays all must have equal number of tuples but this was not satisfied.\n{}", tupleValidityCheck.error()))};
  }

  if(auto validation = ValidateResampleDimensions(pDimensionsValue); validation.invalid())
  {
    return {ConvertInvalidResult<OutputActions>(std::move(validation))};
  }

  const std::vector<usize> dims = {static_cast<usize>(pDimensionsValue[0]), static_cast<usize>(pDimensionsValue[1]), static_cast<usize>(pDimensionsValue[2])};
  const ShapeType cellTupleShape = {dims[2], dims[1], dims[0]};

  // Create the re-sampled image geometry - origin & spacing values will be calculated & updated in execute
  {
    auto createDataGroupAction = std::make_unique<CreateImageGeometryAction>(pImageGeometryPathValue, dims, std::vector<float32>{0.0f, 0.0f, 0.0f}, std::vector<float32>{1.0f, 1.0f, 1.0f},
                                                                             pImageGeomCellAttributeMatrixNameValue);
    resultOutputActions.value().appendAction(std::move(createDataGroupAction));
  }

  // create the IArrays for copying over to the re-sampled image geometry
  const auto& rectGridGeom = dataStructure.getDataRefAs<RectGridGeom>(pRectilinearGridPathValue);
  const DataPath srcCellDataPath = pRectilinearGridPathValue.createChildPath(rectGridGeom.getCellData()->getName());
  const DataPath destCellDataPath = pImageGeometryPathValue.createChildPath(pImageGeomCellAttributeMatrixNameValue);
  for(const auto& path : pSelectedDataArrayPathsValue)
  {
    const DataPath destPath = destCellDataPath.createChildPath(path.getTargetName());
    const auto* srcArrayPtr = dataStructure.getDataAs<IArray>(path);

    if(srcCellDataPath != path.getParent())
    {
      const usize numGeomCells = rectGridGeom.getNumberOfCells();
      const usize numArrayElements = srcArrayPtr->getNumberOfTuples() * srcArrayPtr->getNumberOfComponents();
      if(numGeomCells == numArrayElements)
      {
        resultOutputActions.warnings().push_back({-7365, fmt::format("Data Object at path '{}' is not a cell level array but has the same number of elements as the parent geometry and will be copied "
                                                                     "over to the re-sampled image geometry cell level attribute matrix",
                                                                     path.toString())});
      }
      else
      {
        return MakePreflightErrorResult(
            -7365,
            fmt::format(
                "Data Object at path '{}' is not a cell level array and has {} elements. The selected arrays must have the same number of elements as the parent geometry ({}) in order to be copied "
                "over to the re-sampled image geometry",
                path.toString(), numArrayElements, numGeomCells));
      }
    }

    IArray::ArrayType arrayType = srcArrayPtr->getArrayType();
    if(arrayType == IArray::ArrayType::DataArray)
    {
      const auto* srcDataArrayPtr = dataStructure.getDataAs<IDataArray>(path);
      auto createArrayAction = std::make_unique<CreateArrayAction>(srcDataArrayPtr->getDataType(), cellTupleShape, srcDataArrayPtr->getComponentShape(), destPath);
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
    else if(arrayType == IArray::ArrayType::NeighborListArray)
    {
      const auto* srcDataArrayPtr = dataStructure.getDataAs<INeighborList>(path);
      auto createArrayAction = std::make_unique<CreateNeighborListAction>(srcDataArrayPtr->getDataType(), cellTupleShape, destPath);
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
    else if(arrayType == IArray::ArrayType::StringArray)
    {
      auto createArrayAction = std::make_unique<CreateStringArrayAction>(cellTupleShape, destPath);
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
    else
    {
      resultOutputActions.warnings().push_back({-7366, fmt::format("Data Object at path '{}' is not an IArray type and thus cannot be copied over to the re-sampled image geometry", path.toString())});
    }
  }

  // Generate geometry info for preflight updated values
  const SizeVec3Type srcDims = rectGridGeom.getDimensions();
  std::stringstream rectGridGeometryDesc;
  rectGridGeometryDesc << srcDims[0] << " Voxels\n" << srcDims[1] << " Voxels\n" << srcDims[2] << " Voxels\n";
  preflightUpdatedValues.push_back({"Rect Grid Geometry Info", rectGridGeometryDesc.str()});
  std::stringstream createdGeometryDesc;
  createdGeometryDesc << dims[0] << " Voxels\n" << dims[1] << " Voxels\n" << dims[2] << " Voxels\n";
  preflightUpdatedValues.push_back({"Created Image Geometry Info", createdGeometryDesc.str()});

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ResampleRectGridToImageGeomFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                        const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ResampleRectGridToImageGeomInputValues inputValues;

  inputValues.rectilinear_grid_path = filterArgs.value<DataPath>(k_RectilinearGridPath_Key);
  inputValues.selected_data_array_paths = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_SelectedDataArrayPaths_Key);
  inputValues.dimensions = filterArgs.value<VectorInt32ParameterType::ValueType>(k_Dimensions_Key);
  inputValues.image_geometry_path = filterArgs.value<DataPath>(k_ImageGeometryPath_Key);
  inputValues.image_geom_cell_attribute_matrix_name = filterArgs.value<std::string>(k_ImageGeomCellAttributeMatrixName_Key);

  return ResampleRectGridToImageGeom(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_RectilinearGridPathKey = "RectilinearGridPath";
constexpr StringLiteralType k_SelectedDataArrayPathsKey = "SelectedDataArrayPaths";
constexpr StringLiteralType k_DimensionsKey = "Dimensions";
constexpr StringLiteralType k_ImageGeometryPathKey = "ImageGeometryPath";
constexpr StringLiteralType k_ImageGeomCellAttributeMatrixKey = "ImageGeomCellAttributeMatrix";
} // namespace simpl
} // namespace

Result<Arguments> ResampleRectGridToImageGeomFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ResampleRectGridToImageGeomFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_RectilinearGridPathKey, k_RectilinearGridPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::MultiDataArraySelectionFilterParameterConverter>(args, json, simpl::k_SelectedDataArrayPathsKey, k_SelectedDataArrayPaths_Key));
  // Rect Grid Geometry description parameter is not applicable in NX
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::IntVec3FilterParameterConverterType>(args, json, simpl::k_DimensionsKey, k_Dimensions_Key));
  // Created Geometry description is not applicable in NX
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DCPathBuilderFilterParameterConverter>(args, json, simpl::k_ImageGeometryPathKey, k_ImageGeometryPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_ImageGeomCellAttributeMatrixKey, k_ImageGeomCellAttributeMatrixName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
