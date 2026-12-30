#include "ComputeFeatureNeighborsFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/ComputeFeatureNeighbors.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateNeighborListAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/AttributeMatrixSelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <memory>

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ComputeFeatureNeighborsFilter::name() const
{
  return FilterTraits<ComputeFeatureNeighborsFilter>::name;
}

//------------------------------------------------------------------------------
std::string ComputeFeatureNeighborsFilter::className() const
{
  return FilterTraits<ComputeFeatureNeighborsFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ComputeFeatureNeighborsFilter::uuid() const
{
  return FilterTraits<ComputeFeatureNeighborsFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ComputeFeatureNeighborsFilter::humanName() const
{
  return "Compute Feature Neighbors";
}

//------------------------------------------------------------------------------
std::vector<std::string> ComputeFeatureNeighborsFilter::defaultTags() const
{
  return {className(), "Statistics", "Neighbors", "Features", "Find"};
}

//------------------------------------------------------------------------------
Parameters ComputeFeatureNeighborsFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});

  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_StoreBoundary_Key, "Store Boundary Cells Array", "Whether to store the boundary Cells array", false));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_StoreSurface_Key, "Store Surface Features Array", "Whether to store the surface Features array", false));

  params.insertSeparator(Parameters::Separator{"Input Data Objects"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_SelectedImageGeometryPath_Key, "Image Geometry", "The geometry in which to identify feature neighbors", DataPath({"DataContainer"}),
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_FeatureIdsPath_Key, "Cell Feature Ids", "Specifies to which feature each cell belongs.", DataPath({"Cell Data", "FeatureIds"}),
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insertSeparator(Parameters::Separator{"Input Feature Data"});
  params.insert(std::make_unique<AttributeMatrixSelectionParameter>(k_CellFeaturesPath_Key, "Feature Attribute Matrix", "Feature Attribute Matrix of the selected Feature Ids",
                                                                    DataPath({"DataContainer", "Cell Feature Data"})));

  params.insertSeparator(Parameters::Separator{"Output Cell Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(
      k_BoundaryCellsName_Key, "Boundary Cells",
      "The number of neighboring Cells of a given Cell that belong to a different Feature than itself. Values will range from 0 to 6. Only created if Store Boundary Cells Array is checked",
      "BoundaryCells"));
  params.insertSeparator(Parameters::Separator{"Output Feature Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_NumNeighborsName_Key, "Number of Neighbors", "Number of contiguous neighboring Features for a given Feature", "NumNeighbors"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_NeighborListName_Key, "Neighbor List", "List of the contiguous neighboring Features for a given Feature", "NeighborList"));
  params.insert(
      std::make_unique<DataObjectNameParameter>(k_SharedSurfaceAreaName_Key, "Shared Surface Area List",
                                                "List of the boundary shared with each of the contiguous neighboring Features for a given Feature: the area for a 3D image, the edge length for a 2D "
                                                "image and 1.0 for each contact for a 1D image",
                                                "SharedSurfaceAreaList"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_SurfaceFeaturesName_Key, "Surface Features",
                                                          "The name of the surface features data array. Flag equal to 1 if the Feature touches an outer surface of the sample and equal to 0 if it "
                                                          "does not. Only created if Store Surface Features Array is checked",
                                                          "SurfaceFeatures"));

  params.linkParameters(k_StoreBoundary_Key, k_BoundaryCellsName_Key, std::make_any<bool>(true));
  params.linkParameters(k_StoreSurface_Key, k_SurfaceFeaturesName_Key, std::make_any<bool>(true));
  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ComputeFeatureNeighborsFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ComputeFeatureNeighborsFilter::clone() const
{
  return std::make_unique<ComputeFeatureNeighborsFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ComputeFeatureNeighborsFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                      const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto storeBoundaryCells = filterArgs.value<bool>(k_StoreBoundary_Key);
  auto storeSurfaceFeatures = filterArgs.value<bool>(k_StoreSurface_Key);
  auto imageGeomPath = filterArgs.value<DataPath>(k_SelectedImageGeometryPath_Key);
  auto featureIdsPath = filterArgs.value<DataPath>(k_FeatureIdsPath_Key);
  auto boundaryCellsName = filterArgs.value<std::string>(k_BoundaryCellsName_Key);
  auto numNeighborsName = filterArgs.value<std::string>(k_NumNeighborsName_Key);
  auto neighborListName = filterArgs.value<std::string>(k_NeighborListName_Key);
  auto sharedSurfaceAreaName = filterArgs.value<std::string>(k_SharedSurfaceAreaName_Key);
  auto surfaceFeaturesName = filterArgs.value<std::string>(k_SurfaceFeaturesName_Key);
  auto featureAttrMatrixPath = filterArgs.value<DataPath>(k_CellFeaturesPath_Key);

  auto tupleCountResult = ValidateCellTupleCount(dataStructure, imageGeomPath, {featureIdsPath}, -24501);
  if(tupleCountResult.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(std::move(tupleCountResult), {})};
  }

  DataPath boundaryCellsPath = featureIdsPath.replaceName(boundaryCellsName);
  DataPath numNeighborsPath = featureAttrMatrixPath.createChildPath(numNeighborsName);
  DataPath neighborListPath = featureAttrMatrixPath.createChildPath(neighborListName);
  DataPath sharedSurfaceAreaPath = featureAttrMatrixPath.createChildPath(sharedSurfaceAreaName);
  DataPath surfaceFeaturesPath = featureAttrMatrixPath.createChildPath(surfaceFeaturesName);

  OutputActions actions;

  const auto& featureIdsArray = dataStructure.getDataRefAs<Int32ArrayType>(featureIdsPath);
  ShapeType tupleShape = featureIdsArray.getIDataStore()->getTupleShape();

  const ShapeType cDims{1};

  if(storeBoundaryCells)
  {
    auto action = std::make_unique<CreateArrayAction>(DataType::int8, tupleShape, cDims, boundaryCellsPath);
    actions.appendAction(std::move(action));
  }

  // Feature output uses the feature AttributeMatrix tuple shape.
  const auto& featureAttrMatrix = dataStructure.getDataRefAs<AttributeMatrix>(featureAttrMatrixPath);
  tupleShape = featureAttrMatrix.getShape();

  {
    auto action = std::make_unique<CreateArrayAction>(DataType::int32, tupleShape, cDims, numNeighborsPath);
    actions.appendAction(std::move(action));
  }
  {
    auto action = std::make_unique<CreateNeighborListAction>(DataType::int32, tupleShape, neighborListPath);
    actions.appendAction(std::move(action));
  }
  {
    auto action = std::make_unique<CreateNeighborListAction>(DataType::float32, tupleShape, sharedSurfaceAreaPath);
    actions.appendAction(std::move(action));
  }
  if(storeSurfaceFeatures)
  {
    auto action = std::make_unique<CreateArrayAction>(DataType::boolean, tupleShape, cDims, surfaceFeaturesPath, "", "false");
    actions.appendAction(std::move(action));
  }

  return {.output_actions = {std::move(actions)}};
}

//------------------------------------------------------------------------------
Result<> ComputeFeatureNeighborsFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                    const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ComputeFeatureNeighborsInputValues inputValues;

  inputValues.store_boundary_cells = filterArgs.value<BoolParameter::ValueType>(k_StoreBoundary_Key);
  inputValues.store_surface_features = filterArgs.value<BoolParameter::ValueType>(k_StoreSurface_Key);

  inputValues.input_image_geometry_path = filterArgs.value<GeometrySelectionParameter::ValueType>(k_SelectedImageGeometryPath_Key);

  inputValues.feature_ids_path = filterArgs.value<ArraySelectionParameter::ValueType>(k_FeatureIdsPath_Key);
  inputValues.boundary_cells_path = inputValues.feature_ids_path.replaceName(filterArgs.value<DataObjectNameParameter::ValueType>(k_BoundaryCellsName_Key));

  inputValues.cell_feature_array_path = filterArgs.value<AttributeMatrixSelectionParameter::ValueType>(k_CellFeaturesPath_Key);
  inputValues.number_of_neighbors_path = inputValues.cell_feature_array_path.createChildPath(filterArgs.value<DataObjectNameParameter::ValueType>(k_NumNeighborsName_Key));
  inputValues.neighbor_list_path = inputValues.cell_feature_array_path.createChildPath(filterArgs.value<DataObjectNameParameter::ValueType>(k_NeighborListName_Key));
  inputValues.shared_surface_area_list_path = inputValues.cell_feature_array_path.createChildPath(filterArgs.value<DataObjectNameParameter::ValueType>(k_SharedSurfaceAreaName_Key));
  inputValues.surface_features_path = inputValues.cell_feature_array_path.createChildPath(filterArgs.value<DataObjectNameParameter::ValueType>(k_SurfaceFeaturesName_Key));

  return ComputeFeatureNeighbors(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_StoreBoundaryCellsKey = "StoreBoundaryCells";
constexpr StringLiteralType k_StoreSurfaceFeaturesKey = "StoreSurfaceFeatures";
constexpr StringLiteralType k_FeatureIdsArrayPathKey = "FeatureIdsArrayPath";
constexpr StringLiteralType k_CellFeatureAttributeMatrixPathKey = "CellFeatureAttributeMatrixPath";
constexpr StringLiteralType k_BoundaryCellsArrayNameKey = "BoundaryCellsArrayName";
constexpr StringLiteralType k_NumNeighborsArrayNameKey = "NumNeighborsArrayName";
constexpr StringLiteralType k_NeighborListArrayNameKey = "NeighborListArrayName";
constexpr StringLiteralType k_SharedSurfaceAreaListArrayNameKey = "SharedSurfaceAreaListArrayName";
constexpr StringLiteralType k_SurfaceFeaturesArrayNameKey = "SurfaceFeaturesArrayName";
} // namespace simpl
} // namespace

Result<Arguments> ComputeFeatureNeighborsFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ComputeFeatureNeighborsFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedBooleanFilterParameterConverter>(args, json, simpl::k_StoreBoundaryCellsKey, k_StoreBoundary_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedBooleanFilterParameterConverter>(args, json, simpl::k_StoreSurfaceFeaturesKey, k_StoreSurface_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_FeatureIdsArrayPathKey, k_SelectedImageGeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_FeatureIdsArrayPathKey, k_FeatureIdsPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixSelectionFilterParameterConverter>(args, json, simpl::k_CellFeatureAttributeMatrixPathKey, k_CellFeaturesPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_BoundaryCellsArrayNameKey, k_BoundaryCellsName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_NumNeighborsArrayNameKey, k_NumNeighborsName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_NeighborListArrayNameKey, k_NeighborListName_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_SharedSurfaceAreaListArrayNameKey, k_SharedSurfaceAreaName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_SurfaceFeaturesArrayNameKey, k_SurfaceFeaturesName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
