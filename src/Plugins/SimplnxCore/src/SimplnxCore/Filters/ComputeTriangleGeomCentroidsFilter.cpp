#include "ComputeTriangleGeomCentroidsFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/ComputeTriangleGeomCentroids.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/AttributeMatrixSelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ComputeTriangleGeomCentroidsFilter::name() const
{
  return FilterTraits<ComputeTriangleGeomCentroidsFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ComputeTriangleGeomCentroidsFilter::className() const
{
  return FilterTraits<ComputeTriangleGeomCentroidsFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ComputeTriangleGeomCentroidsFilter::uuid() const
{
  return FilterTraits<ComputeTriangleGeomCentroidsFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ComputeTriangleGeomCentroidsFilter::humanName() const
{
  return "Compute Feature Centroids from Triangle Geometry";
}

//------------------------------------------------------------------------------
std::vector<std::string> ComputeTriangleGeomCentroidsFilter::defaultTags() const
{
  return {className(), "Generic", "Morphological", "SurfaceMesh", "Statistics", "Triangle", "Find", "Generate", "Calculate", "Determine"};
}

//------------------------------------------------------------------------------
Parameters ComputeTriangleGeomCentroidsFilter::parameters() const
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
  params.insertSeparator(Parameters::Separator{"Output Face Feature Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_CentroidsArrayName_Key, "Calculated Centroids", "Centroid values created in the Face Feature Data", "Centroids"));

  params.insert(std::make_unique<BoolParameter>(k_IsPeriodic_Key, "Is Periodic", "Should segment features wrap around the image data", false));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ComputeTriangleGeomCentroidsFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ComputeTriangleGeomCentroidsFilter::clone() const
{
  return std::make_unique<ComputeTriangleGeomCentroidsFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ComputeTriangleGeomCentroidsFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                           const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pFaceLabelsArrayPath = filterArgs.value<DataPath>(k_FaceLabelsArrayPath_Key);
  auto pFeatureAttributeMatrixPath = filterArgs.value<DataPath>(k_FeatureAttributeMatrixPath_Key);
  auto pTriangleGeometryPath = filterArgs.value<DataPath>(k_TriGeometryDataPath_Key);

  const auto& triangleGeom = dataStructure.getDataRefAs<TriangleGeom>(pTriangleGeometryPath);
  const auto& faceLabels = dataStructure.getDataRefAs<Int32ArrayType>(pFaceLabelsArrayPath);
  if(faceLabels.getNumberOfTuples() == 0)
  {
    return MakePreflightErrorResult(-12903, fmt::format("Face Labels array '{}' has 0 tuples. At least 1 face label tuple is required to compute feature centroids. Select a nonempty triangle mesh.",
                                                        pFaceLabelsArrayPath.toString()));
  }
  if(triangleGeom.getNumberOfFaces() == 0 || !CheckArraysHaveSameTupleCount(dataStructure, {pFaceLabelsArrayPath, triangleGeom.getFaces()->getDataPaths().front()}))
  {
    return MakePreflightErrorResult(-12902, fmt::format("Face Labels array '{}' has {} tuples, but Triangle Geometry '{}' has {} faces. Select an array with one tuple per face.",
                                                        pFaceLabelsArrayPath.toString(), faceLabels.getNumberOfTuples(), pTriangleGeometryPath.toString(), triangleGeom.getNumberOfFaces()));
  }

  PreflightResult preflightResult;

  nx::core::Result<OutputActions> resultOutputActions;

  // Ensure the Face Feature Attribute Matrix is really an AttributeMatrix
  const auto* featureAttrMatrixPtr = dataStructure.getDataAs<AttributeMatrix>(pFeatureAttributeMatrixPath);
  if(featureAttrMatrixPtr == nullptr)
  {
    return IFilter::MakePreflightErrorResult(
        -12901, fmt::format("Feature AttributeMatrix does not exist at path '{}' or the path does not point to an AttributeMatrix.", pFeatureAttributeMatrixPath.toString()));
  }

  // Create the Centroids Output Array
  {
    auto createdArrayName = filterArgs.value<DataObjectNameParameter::ValueType>(k_CentroidsArrayName_Key);
    DataPath createdArrayPath = pFeatureAttributeMatrixPath.createChildPath(createdArrayName);
    auto createArrayAction = std::make_unique<CreateArrayAction>(nx::core::DataType::float32, featureAttrMatrixPtr->getShape(), std::vector<usize>{3}, createdArrayPath);
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }

  // No preflight updated values are generated in this filter
  std::vector<PreflightValue> preflightUpdatedValues;

  // Return both the resultOutputActions and the preflightUpdatedValues via std::move()
  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ComputeTriangleGeomCentroidsFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                         const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ComputeTriangleGeomCentroidsInputValues inputValues;
  inputValues.triangle_geometry_path = filterArgs.value<DataPath>(k_TriGeometryDataPath_Key);
  inputValues.face_labels_array_path = filterArgs.value<DataPath>(k_FaceLabelsArrayPath_Key);
  inputValues.feature_attribute_matrix_path = filterArgs.value<DataPath>(k_FeatureAttributeMatrixPath_Key);
  inputValues.is_periodic = filterArgs.value<bool>(k_IsPeriodic_Key);

  auto volumesArrayNameValue = filterArgs.value<DataObjectNameParameter::ValueType>(k_CentroidsArrayName_Key);
  inputValues.centroids_array_path = inputValues.feature_attribute_matrix_path.createChildPath(volumesArrayNameValue);

  return ComputeTriangleGeomCentroids(dataStructure, messageHandler, shouldCancel, &inputValues)();
}
} // namespace nx::core
