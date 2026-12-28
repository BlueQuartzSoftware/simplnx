#include "ComputeShapesTriangleGeomFilter.hpp"
#include "OrientationAnalysis/Filters/Algorithms/ComputeShapesTriangleGeom.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/IArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/AttributeMatrixSelectionParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ComputeShapesTriangleGeomFilter::name() const
{
  return FilterTraits<ComputeShapesTriangleGeomFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ComputeShapesTriangleGeomFilter::className() const
{
  return FilterTraits<ComputeShapesTriangleGeomFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ComputeShapesTriangleGeomFilter::uuid() const
{
  return FilterTraits<ComputeShapesTriangleGeomFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ComputeShapesTriangleGeomFilter::humanName() const
{
  return "Compute Feature Shapes (Triangle Geometry)";
}

//------------------------------------------------------------------------------
std::vector<std::string> ComputeShapesTriangleGeomFilter::defaultTags() const
{
  return {className(), "Statistics", "Morphological", "Find", "Generate", "Calculate", "Determine", "Omega3", "Axis Length", "Surface Mesh"};
}

//------------------------------------------------------------------------------
Parameters ComputeShapesTriangleGeomFilter::parameters() const
{
  Parameters params;
  // Create the parameter descriptors that are needed for this filter
  params.insert(std::make_unique<GeometrySelectionParameter>(k_TriGeometryDataPath_Key, "Triangle Geometry", "The complete path to the Geometry for which to calculate the normals", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Triangle}));
  params.insertSeparator(Parameters::Separator{"Input Triangle Face Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_FaceLabelsArrayPath_Key, "Face Labels", "The DataPath to the FaceLabels values.", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{nx::core::DataType::int32}, ArraySelectionParameter::AllowedComponentShapesType{{2}}));

  params.insertSeparator(Parameters::Separator{"Input Face Feature Data"});
  params.insert(std::make_unique<AttributeMatrixSelectionParameter>(k_FeatureAttributeMatrixPath_Key, "Face Feature Attribute Matrix",
                                                                    "The DataPath to the AttributeMatrix that holds feature data for the faces",
                                                                    DataPath({"TriangleDataContainer", "Face Feature Data"})));
  params.insert(std::make_unique<ArraySelectionParameter>(k_CentroidsArrayPath_Key, "Face Feature Centroids", "Input DataPath to the **Feature Centroids** for the face data",
                                                          DataPath({"Face Feature Data", "Centroids"}), GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::float32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{3}}));

  params.insertSeparator(Parameters::Separator{"Output Face Feature Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_Omega3sArrayName_Key, "Omega3s", "The name of the DataArray that holds the calculated Omega3 values", "Omega3s"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_AxisLengthsArrayName_Key, "Axis Lengths", "The name of the DataArray that holds the calculated Axis Lengths values", "AxisLengths"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_AxisEulerAnglesArrayName_Key, "Axis Euler Angles", "The name of the DataArray that holds the calculated Axis Euler Angles values",
                                                          "AxisEulerAngles"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_AspectRatiosArrayName_Key, "Aspect Ratios", "The name of the DataArray that holds the calculated Aspect Ratios values", "AspectRatios"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_EulerCharacteristicArrayName_Key, "Euler Characteristic", "The name of the DataArray that holds the calculated Euler Characteristic values",
                                                          "Euler Characteristic"));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ComputeShapesTriangleGeomFilter::parametersVersion() const
{
  return 3;

  // Version 1 -> 2
  // Change 1:
  // Removed input volumes array
  // Version 2 -> 3
  // Added Euler Characteristic output array name
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ComputeShapesTriangleGeomFilter::clone() const
{
  return std::make_unique<ComputeShapesTriangleGeomFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ComputeShapesTriangleGeomFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                        const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pFaceLabelsArrayPathValue = filterArgs.value<DataPath>(k_FaceLabelsArrayPath_Key);
  auto pFeatureAttributeMatrixPath = filterArgs.value<DataPath>(k_FeatureAttributeMatrixPath_Key);
  auto pCentroidsArrayPathValue = filterArgs.value<DataPath>(k_CentroidsArrayPath_Key);

  nx::core::Result<OutputActions> resultOutputActions;

  // Ensure the Face Feature Attribute Matrix is really an AttributeMatrix
  const auto* featureAttrMatrixPtr = dataStructure.getDataAs<AttributeMatrix>(pFeatureAttributeMatrixPath);
  if(featureAttrMatrixPtr == nullptr)
  {
    return IFilter::MakePreflightErrorResult(
        -12901, fmt::format("Feature AttributeMatrix does not exist at path '{}' or the path does not point to an AttributeMatrix.", pFeatureAttributeMatrixPath.toString()));
  }

  const auto centroidCount = dataStructure.getDataRefAs<IArray>(pCentroidsArrayPathValue).getNumberOfTuples();
  const auto featureCount = featureAttrMatrixPtr->getNumberOfTuples();
  if(centroidCount.has_value() && featureCount.has_value() && centroidCount->value != featureCount->value)
  {
    constexpr int32 k_CentroidTupleCountMismatch = -12904;
    return MakePreflightErrorResult(k_CentroidTupleCountMismatch,
                                    fmt::format("The Face Feature Centroids array '{}' has {} tuples, but Feature Attribute Matrix '{}' has {} tuples. Select one centroid per feature.",
                                                pCentroidsArrayPathValue.toString(), centroidCount->value, pFeatureAttributeMatrixPath.toString(), featureCount->value));
  }

  // Create the Omega3s Output Array
  {
    auto createdArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_Omega3sArrayName_Key);
    DataPath createdArrayPath = pFeatureAttributeMatrixPath.createChildPath(createdArrayName);
    auto createArrayAction = std::make_unique<CreateArrayAction>(nx::core::DataType::float32, featureAttrMatrixPtr->getShape(), std::vector<usize>{1}, createdArrayPath);
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }

  // Create the Axis Lengths Output Array
  {
    auto createdArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_AxisLengthsArrayName_Key);
    DataPath createdArrayPath = pFeatureAttributeMatrixPath.createChildPath(createdArrayName);
    auto createArrayAction = std::make_unique<CreateArrayAction>(nx::core::DataType::float32, featureAttrMatrixPtr->getShape(), std::vector<usize>{3}, createdArrayPath);
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }
  // Create the Axis Euler Angles Output Array
  {
    auto createdArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_AxisEulerAnglesArrayName_Key);
    DataPath createdArrayPath = pFeatureAttributeMatrixPath.createChildPath(createdArrayName);
    auto createArrayAction = std::make_unique<CreateArrayAction>(nx::core::DataType::float32, featureAttrMatrixPtr->getShape(), std::vector<usize>{3}, createdArrayPath);
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }
  // Create the Aspect Ratios Output Array
  {
    auto createdArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_AspectRatiosArrayName_Key);
    DataPath createdArrayPath = pFeatureAttributeMatrixPath.createChildPath(createdArrayName);
    auto createArrayAction = std::make_unique<CreateArrayAction>(nx::core::DataType::float32, featureAttrMatrixPtr->getShape(), std::vector<usize>{2}, createdArrayPath);
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }
  // Create the Euler Characteristic Output Array
  {
    auto createdArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_EulerCharacteristicArrayName_Key);
    DataPath createdArrayPath = pFeatureAttributeMatrixPath.createChildPath(createdArrayName);
    auto createArrayAction = std::make_unique<CreateArrayAction>(nx::core::DataType::int32, featureAttrMatrixPtr->getShape(), std::vector<usize>{1}, createdArrayPath);
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }

  // Return both the resultOutputActions via std::move()
  return {.output_actions = std::move(resultOutputActions)};
}

//------------------------------------------------------------------------------
Result<> ComputeShapesTriangleGeomFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                      const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ComputeShapesTriangleGeomInputValues inputValues;
  inputValues.triangle_geometry_path = filterArgs.value<DataPath>(k_TriGeometryDataPath_Key);
  inputValues.face_labels_array_path = filterArgs.value<DataPath>(k_FaceLabelsArrayPath_Key);
  inputValues.feature_attribute_matrix_path = filterArgs.value<DataPath>(k_FeatureAttributeMatrixPath_Key);
  inputValues.centroids_array_path = filterArgs.value<DataPath>(k_CentroidsArrayPath_Key);

  auto omega3sArrayNameValue = filterArgs.value<DataObjectNameParameter::ValueType>(k_Omega3sArrayName_Key);
  auto axisLengthsArrayNameValue = filterArgs.value<DataObjectNameParameter::ValueType>(k_AxisLengthsArrayName_Key);
  auto axisEulerAnglesArrayNameValue = filterArgs.value<DataObjectNameParameter::ValueType>(k_AxisEulerAnglesArrayName_Key);
  auto aspectRatiosArrayNameValue = filterArgs.value<DataObjectNameParameter::ValueType>(k_AspectRatiosArrayName_Key);
  auto eulerCharacteristicArrayNameValue = filterArgs.value<DataObjectNameParameter::ValueType>(k_EulerCharacteristicArrayName_Key);

  inputValues.omega3s_array_path = inputValues.feature_attribute_matrix_path.createChildPath(omega3sArrayNameValue);
  inputValues.axis_lengths_array_path = inputValues.feature_attribute_matrix_path.createChildPath(axisLengthsArrayNameValue);
  inputValues.axis_euler_angles_array_path = inputValues.feature_attribute_matrix_path.createChildPath(axisEulerAnglesArrayNameValue);
  inputValues.aspect_ratios_array_path = inputValues.feature_attribute_matrix_path.createChildPath(aspectRatiosArrayNameValue);
  inputValues.euler_characteristic_path = inputValues.feature_attribute_matrix_path.createChildPath(eulerCharacteristicArrayNameValue);
  return ComputeShapesTriangleGeom(dataStructure, messageHandler, shouldCancel, &inputValues)();
}
} // namespace nx::core
