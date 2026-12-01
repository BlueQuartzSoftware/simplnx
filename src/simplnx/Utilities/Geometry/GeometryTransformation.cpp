#include "simplnx/Utilities/Geometry/GeometryTransformation.hpp"
#include "simplnx/Utilities/GeometryUtilities.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/BaseGroup.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry0D.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry1D.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry2D.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry3D.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/INeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateAttributeMatrixAction.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Filter/Actions/DeleteDataAction.hpp"
#include "simplnx/Filter/Actions/RenameDataAction.hpp"
#include "simplnx/Filter/Actions/UpdateImageGeomAction.hpp"
#include "simplnx/Filter/Output.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/DataGroupUtilities.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/GeometryHelpers.hpp"
#include "simplnx/Utilities/ImageRotationUtilities.hpp"
#include "simplnx/Utilities/ParallelAlgorithmUtilities.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"
#include "simplnx/Utilities/ParallelTaskAlgorithm.hpp"
#include "simplnx/Utilities/SamplingUtils.hpp"

#include <fmt/format.h>

#include <cassert>
#include <optional>
#include <sstream>

using namespace nx::core;

namespace
{
constexpr int32 k_TranslationLength = -86000;
constexpr int32 k_ScaleLength = -86001;
constexpr int32 k_TranslationFinite = -86002;
constexpr int32 k_NodeScaleFinite = -86003;
constexpr int32 k_ImageScalePositive = -86004;
constexpr int32 k_TranslationResultWarning = -86005;
constexpr int32 k_ScaleResultWarning = -86006;
const std::string k_UnknownPrecomputedMatrixDescription = "Precomputed transformation matrix unknown during preflight.";

Result<> ValidateTransformationParameters(const DataStructure& dataStructure, const ApplyTransformationToGeometryInputValues& inputValues)
{
  if(inputValues.transformation_selection == detail::k_RotationIdx)
  {
    return image_rotation_utilities::ValidateRotationAxisAngle(inputValues.rotation, "Rotation");
  }
  if(inputValues.transformation_selection == detail::k_TranslationIdx)
  {
    if(inputValues.translation.size() != 3)
    {
      return MakeErrorResult(k_TranslationLength, fmt::format("Parameter 'Translation' must contain 3 XYZ values, but contains {}.", inputValues.translation.size()));
    }
    return geometry_utilities::ValidateFiniteVector(inputValues.translation, "Translation", k_TranslationFinite);
  }
  if(inputValues.transformation_selection == detail::k_ScaleIdx)
  {
    if(inputValues.scale.size() != 3)
    {
      return MakeErrorResult(k_ScaleLength, fmt::format("Parameter 'Scale' must contain 3 XYZ values, but contains {}.", inputValues.scale.size()));
    }
    if(dataStructure.getDataAs<ImageGeom>(inputValues.selected_geometry_path) != nullptr)
    {
      return geometry_utilities::ValidatePositiveFiniteVector(inputValues.scale, "Scale", k_ImageScalePositive);
    }
    return geometry_utilities::ValidateFiniteVector(inputValues.scale, "Scale", k_NodeScaleFinite);
  }
  return {};
}

// Detach only the Feature AM's links. Shared arrays remain available under their other parents.
void ClearFeatureAttributeMatrix(DataStructure& dataStructure, const DataPath& path)
{
  auto& featureAm = dataStructure.getDataRefAs<AttributeMatrix>(path);
  const auto names = featureAm.getDataMap().getNames();
  for(const auto& name : names)
  {
    featureAm.remove(name);
  }
}

// Deferred clearing keeps transformation inputs available until execution consumes them.
class ClearFeatureAttributeMatrixAction : public IDataAction
{
public:
  explicit ClearFeatureAttributeMatrixAction(DataPath path)
  : m_Path(std::move(path))
  {
  }
  ~ClearFeatureAttributeMatrixAction() noexcept override = default;
  ClearFeatureAttributeMatrixAction(const ClearFeatureAttributeMatrixAction&) = delete;
  ClearFeatureAttributeMatrixAction(ClearFeatureAttributeMatrixAction&&) noexcept = delete;
  ClearFeatureAttributeMatrixAction& operator=(const ClearFeatureAttributeMatrixAction&) = delete;
  ClearFeatureAttributeMatrixAction& operator=(ClearFeatureAttributeMatrixAction&&) noexcept = delete;

  Result<> apply(DataStructure& dataStructure, Mode /*mode*/) const override
  {
    ClearFeatureAttributeMatrix(dataStructure, m_Path);
    return {};
  }
  UniquePointerType clone() const override
  {
    return std::make_unique<ClearFeatureAttributeMatrixAction>(m_Path);
  }

private:
  DataPath m_Path;
};

bool ResamplesImageGeometry(const ApplyTransformationToGeometryInputValues& inputValues)
{
  return inputValues.transformation_selection != detail::k_NoTransformIdx && inputValues.transformation_selection != detail::k_TranslationIdx &&
         inputValues.transformation_selection != detail::k_ScaleIdx;
}

void AppendRetainedAttributeMatricesWarning(const DataStructure& dataStructure, const DataPath& geometryPath, const AttributeMatrix* clearedMatrix, Result<OutputActions>& resultOutputActions)
{
  const auto childPaths = GetAllChildDataPaths(dataStructure, geometryPath);
  if(!childPaths.has_value())
  {
    return;
  }

  std::vector<DataPath> excludedPaths;
  const auto excludeMatrix = [&excludedPaths](const AttributeMatrix* matrix) {
    if(matrix != nullptr)
    {
      const auto paths = matrix->getDataPaths();
      if(!paths.empty())
      {
        excludedPaths.push_back(paths.front());
      }
    }
  };
  excludeMatrix(clearedMatrix);
  const auto* geometryPtr = dataStructure.getDataAs<IGeometry>(geometryPath);
  if(const auto* gridPtr = dynamic_cast<const IGridGeometry*>(geometryPtr); gridPtr != nullptr)
  {
    excludeMatrix(gridPtr->getCellData());
  }
  if(const auto* nodesPtr = dynamic_cast<const INodeGeometry0D*>(geometryPtr); nodesPtr != nullptr)
  {
    excludeMatrix(nodesPtr->getVertexAttributeMatrix());
  }
  if(const auto* edgesPtr = dynamic_cast<const INodeGeometry1D*>(geometryPtr); edgesPtr != nullptr)
  {
    excludeMatrix(edgesPtr->getEdgeAttributeMatrix());
  }
  if(const auto* facesPtr = dynamic_cast<const INodeGeometry2D*>(geometryPtr); facesPtr != nullptr)
  {
    excludeMatrix(facesPtr->getFaceAttributeMatrix());
  }
  if(const auto* polyhedraPtr = dynamic_cast<const INodeGeometry3D*>(geometryPtr); polyhedraPtr != nullptr)
  {
    excludeMatrix(polyhedraPtr->getPolyhedraAttributeMatrix());
  }
  AppendUnchangedAttributeMatricesWarning(dataStructure, childPaths.value(), excludedPaths, "transformed geometry", resultOutputActions, true);
}
} // namespace

// -----------------------------------------------------------------------------
IFilter::PreflightResult nx::core::PreflightGeometryTransformation(const DataStructure& dataStructure, const ApplyTransformationToGeometryInputValues& inputValues)
{
  auto validation = ValidateTransformationParameters(dataStructure, inputValues);
  if(validation.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(validation))};
  }
  const auto pTransformationMatrixTypeValue = inputValues.transformation_selection;
  const auto& tableData = inputValues.manual_matrix_table_data;
  const DataPath& pComputedTransformationMatrixPath = inputValues.computed_transformation_matrix;
  const DataPath& pSelectedGeometryPathValue = inputValues.selected_geometry_path;
  const DataPath& pCellAttributeMatrixPath = inputValues.cell_attribute_matrix_path;
  const bool pTranslateGeometryToGlobalOrigin = inputValues.translate_geometry_to_global_origin;
  const bool saveTransform = inputValues.save_transform_matrix;
  const DataPath& transformMatrixDataPath = inputValues.transform_matrix_path;

  if(pTransformationMatrixTypeValue == detail::k_PrecomputedTransformationMatrixIdx)
  {
    const auto* precomputedMatrixPtr = dataStructure.getDataAs<Float32ArrayType>(pComputedTransformationMatrixPath);
    if(nullptr == precomputedMatrixPtr)
    {
      return {.output_actions = MakeErrorResult<OutputActions>(
                  -82010, fmt::format("Precomputed transformation matrix must have a valid path. Invalid path given: '{}'", pComputedTransformationMatrixPath.toString()))};
    }
    const auto totalElements = precomputedMatrixPtr->getNumberOfTuples() * precomputedMatrixPtr->getNumberOfComponents();
    if(totalElements != 16)
    {
      return {.output_actions = MakeErrorResult<OutputActions>(
                  -82019, fmt::format("Precomputed transformation matrix at path '{}' has {} total elements ({} tuples * {} components), but it MUST have 16 total elements.",
                                      pComputedTransformationMatrixPath.toString(), totalElements, precomputedMatrixPtr->getNumberOfTuples(), precomputedMatrixPtr->getNumberOfComponents()))};
    }
  }

  Result<OutputActions> resultOutputActions;

  std::vector<IFilter::PreflightValue> preflightUpdatedValues;

  const ShapeType cDims = {4, 4};

  // Reset the final Transformation Matrix to all Zeros before we fill it with what the user has entered.
  image_rotation_utilities::Matrix4fRType transformationMatrix;
  std::string transformationMatrixDesc;
  transformationMatrix.setIdentity();

  // if ImageGeom was selected to be transformed: This should work because if we didn't pass
  // the earlier test, we should not have gotten to here.
  const auto* imageGeomPtr = dataStructure.getDataAs<ImageGeom>(pSelectedGeometryPathValue);
  const AttributeMatrix* sourceFeatureAmPtr = nullptr;
  const bool clearFeatureAttributeMatrix = inputValues.clear_feature_attribute_matrix;
  const bool renumberFeatures = clearFeatureAttributeMatrix && inputValues.renumber_features;
  const bool replacesImageGeometry = imageGeomPtr != nullptr && ResamplesImageGeometry(inputValues);
  if(clearFeatureAttributeMatrix)
  {
    const auto& geometry = dataStructure.getDataRefAs<IGeometry>(pSelectedGeometryPathValue);
    const auto& featureAmPath = inputValues.feature_attribute_matrix_path;
    sourceFeatureAmPtr = dataStructure.getDataAs<AttributeMatrix>(featureAmPath);
    if(sourceFeatureAmPtr == nullptr || !geometry.contains(sourceFeatureAmPtr))
    {
      return IFilter::MakePreflightErrorResult(-67451, fmt::format("The Feature Attribute Matrix '{}' must be a direct child of the selected {} '{}'. Select an Attribute Matrix that is a direct "
                                                                   "child of the geometry, or turn off 'Clear Feature Attribute Matrix'.",
                                                                   featureAmPath.toString(), imageGeomPtr != nullptr ? "Image Geometry" : "Geometry", pSelectedGeometryPathValue.toString()));
    }

    if(saveTransform && dataStructure.getData(transformMatrixDataPath.getParent()) == sourceFeatureAmPtr)
    {
      return IFilter::MakePreflightErrorResult(
          -67456,
          fmt::format(
              "Transform matrix output '{}' is inside the Feature Attribute Matrix '{}' that will be cleared. Save the matrix under a different parent, or turn off 'Clear Feature Attribute Matrix'.",
              transformMatrixDataPath.toString(), featureAmPath.toString()));
    }

    // Each registered element AM has its own element count, including lower-dimensional node data.
    std::vector<std::pair<const AttributeMatrix*, usize>> elementMatrices;
    if(const auto* gridPtr = dynamic_cast<const IGridGeometry*>(&geometry); gridPtr != nullptr)
    {
      elementMatrices.emplace_back(gridPtr->getCellData(), gridPtr->getNumberOfCells());
    }
    if(const auto* nodesPtr = dynamic_cast<const INodeGeometry0D*>(&geometry); nodesPtr != nullptr)
    {
      elementMatrices.emplace_back(nodesPtr->getVertexAttributeMatrix(), nodesPtr->getNumberOfVertices());
    }
    if(const auto* edgesPtr = dynamic_cast<const INodeGeometry1D*>(&geometry); edgesPtr != nullptr)
    {
      elementMatrices.emplace_back(edgesPtr->getEdgeAttributeMatrix(), edgesPtr->getNumberOfEdges());
    }
    if(const auto* facesPtr = dynamic_cast<const INodeGeometry2D*>(&geometry); facesPtr != nullptr)
    {
      elementMatrices.emplace_back(facesPtr->getFaceAttributeMatrix(), facesPtr->getNumberOfFaces());
    }
    if(const auto* cellsPtr = dynamic_cast<const INodeGeometry3D*>(&geometry); cellsPtr != nullptr)
    {
      elementMatrices.emplace_back(cellsPtr->getPolyhedraAttributeMatrix(), cellsPtr->getNumberOfPolyhedra());
    }
    for(const auto& [elementAm, count] : elementMatrices)
    {
      if(elementAm == sourceFeatureAmPtr)
      {
        return IFilter::MakePreflightErrorResult(
            -67452,
            fmt::format("The Feature Attribute Matrix '{}' is the {} Attribute Matrix of '{}'. Select the Attribute Matrix that holds Feature data, or turn off 'Clear Feature Attribute Matrix'.",
                        featureAmPath.toString(), imageGeomPtr != nullptr ? "Cell" : "Vertex, Edge, Face, or Polyhedron", pSelectedGeometryPathValue.toString()));
      }
    }
    auto elementDataResult = ValidateFeatureAttributeMatrixNotElementData(dataStructure, featureAmPath);
    if(elementDataResult.invalid())
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(elementDataResult))};
    }
    if(renumberFeatures)
    {
      const auto& featureIdsPath = inputValues.feature_ids_path;
      const auto* idsAmPtr = dataStructure.getDataAs<AttributeMatrix>(featureIdsPath.getParent());
      // Feature Ids must label elements, so they must be in a registered element AM of the geometry.
      std::optional<usize> elementCount;
      for(const auto& [elementAm, count] : elementMatrices)
      {
        if(idsAmPtr != nullptr && elementAm == idsAmPtr)
        {
          elementCount = count;
          break;
        }
      }
      bool validLocation = elementCount.has_value();
      if(imageGeomPtr != nullptr)
      {
        // Execution resamples the geometry's registered Cell AM. The selected AM must identify that same object.
        validLocation = validLocation && idsAmPtr == dataStructure.getDataAs<AttributeMatrix>(pCellAttributeMatrixPath);
      }
      if(!validLocation)
      {
        return IFilter::MakePreflightErrorResult(
            -67453, fmt::format("**Feature Ids** DataArray '{}' must be in {} of the selected geometry '{}'. Select an array from that Attribute Matrix.", featureIdsPath.toString(),
                                imageGeomPtr != nullptr ? "the selected Cell Attribute Matrix" : "a Vertex, Edge, Face, or Polyhedron Attribute Matrix", pSelectedGeometryPathValue.toString()));
      }
      const auto* featureIdsPtr = dataStructure.getDataAs<Int32ArrayType>(featureIdsPath);
      if(featureIdsPtr == nullptr || featureIdsPtr->getNumberOfComponents() != 1)
      {
        return {.output_actions = MakeErrorResult<OutputActions>(
                    -67455, fmt::format("Feature Ids '{}' must be a single-component int32 DataArray. Select a single-component int32 DataArray from the element Attribute Matrix.",
                                        featureIdsPath.toString()))};
      }
      const auto& featureIds = *featureIdsPtr;
      if(featureIds.getNumberOfTuples() != *elementCount)
      {
        return IFilter::MakePreflightErrorResult(
            -67454, fmt::format("**Feature Ids** DataArray '{}' has {} tuples, but the selected geometry '{}' has {} elements. Select an array with one tuple per element.", featureIdsPath.toString(),
                                featureIds.getNumberOfTuples(), pSelectedGeometryPathValue.toString(), *elementCount));
      }
    }

    std::string clearedList;
    for(const auto& [identifier, object] : *sourceFeatureAmPtr)
    {
      const auto childPath = featureAmPath.createChildPath(object->getName());
      clearedList += "\n" + childPath.toString();
    }
    if(!replacesImageGeometry)
    {
      resultOutputActions.value().appendDeferredAction(std::make_unique<ClearFeatureAttributeMatrixAction>(featureAmPath));
    }
    std::string message = replacesImageGeometry ? fmt::format("The Feature Attribute Matrix '{}' is recreated in the transformed geometry with no arrays.", featureAmPath.toString()) :
                                                  fmt::format("The Feature Attribute Matrix '{}' is cleared in place and keeps its tuple shape.", featureAmPath.toString());
    if(!clearedList.empty())
    {
      message += fmt::format(" Its values describe the original geometry and are not retained. Recompute any of the following Data Arrays:\n{}", clearedList);
    }
    if(renumberFeatures)
    {
      message += "\n\nFeature Ids are renumbered.\nThe Attribute Matrix is resized to the number of features remaining after the transformation.";
      if(!replacesImageGeometry)
      {
        MarkDataPathModified(dataStructure, resultOutputActions, featureAmPath);
        MarkDataPathModified(dataStructure, resultOutputActions, inputValues.feature_ids_path);
      }
    }
    preflightUpdatedValues.push_back({"Cleared Feature Data", std::move(message)});
  }
  else
  {
    preflightUpdatedValues.push_back({"Feature Data Not Cleared", "Feature Attribute Matrices keep their values. For a replacement geometry, these matrices are copied unchanged. Their values "
                                                                  "describe the original geometry and can be invalid for the transformed geometry."});
  }
  if(imageGeomPtr != nullptr)
  {
    auto origin = imageGeomPtr->getOrigin();
    const image_rotation_utilities::Matrix4fRType translationToGlobalOriginMat = image_rotation_utilities::GenerateTranslationTransformationMatrix({-origin[0], -origin[1], -origin[2]});
    const image_rotation_utilities::Matrix4fRType translationFromGlobalOriginMat = image_rotation_utilities::GenerateTranslationTransformationMatrix({origin[0], origin[1], origin[2]});

    switch(pTransformationMatrixTypeValue)
    {
    case detail::k_NoTransformIdx: // No-Op
    {
      resultOutputActions.warnings().push_back(Warning{.code = 82001,
                                                       .message = clearFeatureAttributeMatrix ? "No spatial transformation has been selected. Feature Attribute Matrix options still apply." :
                                                                                                "No transformation has been selected. This filter will NOT modify any data."});
      transformationMatrixDesc = "No transformation matrix selected.";
      break;
    }
    case detail::k_PrecomputedTransformationMatrixIdx: // Transformation matrix from array
    {
      transformationMatrixDesc = k_UnknownPrecomputedMatrixDescription;
      break;
    }
    case detail::k_ManualTransformationMatrixIdx: // Manual transformation matrix
    {
      const usize numTableRows = tableData.size();
      const usize numTableCols = tableData[0].size();
      if(numTableRows != 4)
      {
        return {.output_actions = MakeErrorResult<OutputActions>(-82002, "Manually entered transformation matrix must have exactly 4 rows")};
      }
      if(numTableCols != 4)
      {
        return {.output_actions = MakeErrorResult<OutputActions>(-82006, "Manually entered transformation matrix must have exactly 4 columns")};
      }
      transformationMatrix = image_rotation_utilities::GenerateManualTransformationMatrix(tableData);
      if(pTranslateGeometryToGlobalOrigin)
      {
        transformationMatrix = translationFromGlobalOriginMat * transformationMatrix * translationToGlobalOriginMat;
      }
      transformationMatrixDesc = image_rotation_utilities::GenerateTransformationMatrixDescription(transformationMatrix);
      break;
    }
    case detail::k_RotationIdx: // Rotation via axis-angle
    {
      auto pRotationValue = inputValues.rotation;
      transformationMatrix = image_rotation_utilities::GenerateRotationTransformationMatrix(pRotationValue);
      if(pTranslateGeometryToGlobalOrigin)
      {
        transformationMatrix = translationFromGlobalOriginMat * transformationMatrix * translationToGlobalOriginMat;
      }
      transformationMatrixDesc = image_rotation_utilities::GenerateTransformationMatrixDescription(transformationMatrix);
      break;
    }
    case detail::k_TranslationIdx: // Translation
    {
      auto pTranslationValue = inputValues.translation;
      transformationMatrix = image_rotation_utilities::GenerateTranslationTransformationMatrix(pTranslationValue);
      if(pTranslateGeometryToGlobalOrigin)
      {
        transformationMatrix = translationFromGlobalOriginMat * transformationMatrix * translationToGlobalOriginMat;
      }
      transformationMatrixDesc = image_rotation_utilities::GenerateTransformationMatrixDescription(transformationMatrix);
      break;
    }
    case detail::k_ScaleIdx: // Scale
    {
      auto pScaleValue = inputValues.scale;
      transformationMatrix = image_rotation_utilities::GenerateScaleTransformationMatrix(pScaleValue);
      if(pTranslateGeometryToGlobalOrigin)
      {
        transformationMatrix = translationFromGlobalOriginMat * transformationMatrix * translationToGlobalOriginMat;
      }
      transformationMatrixDesc = image_rotation_utilities::GenerateTransformationMatrixDescription(transformationMatrix);
      break;
    }
    default: // The ChoicesParameter rejects any other index.
      break;
    }

    preflightUpdatedValues.push_back({"Generated Transformation Matrix", transformationMatrixDesc});

    std::stringstream errorMessage;
    errorMessage << "You have selected to transform an 'Image Geometry', please correct the following issues:\n";
    bool imageGeomInterpolationError = false;

    auto pInterpolationTypeValue = inputValues.interpolation_selection;
    if(pInterpolationTypeValue == detail::k_NoInterpolationIdx)
    {
      errorMessage << "* Select either 'Nearest Neighbor Resampling' or 'Linear Interpolation' from the 'Image Geometry Resampling/Interpolation' parameter section.\n";
      imageGeomInterpolationError = true;
    }

    const auto* srcCellAttrMatrixPtr = dataStructure.getDataAs<AttributeMatrix>(pCellAttributeMatrixPath);
    if(nullptr == srcCellAttrMatrixPtr)
    {
      errorMessage << "* Select the Image Geometry's cell level Attribute Matrix. This will contain all the data that will be interpolated onto the new Image Geometry.";
      imageGeomInterpolationError = true;
    }
    if(imageGeomInterpolationError)
    {
      return {.output_actions = MakeErrorResult<OutputActions>(-82006, errorMessage.str())};
    }

    std::vector<std::string> selectedCellArrayNames = srcCellAttrMatrixPtr->getDataMap().getNames();

    // No Transform keeps every cell array in place, so nothing is dropped from Linear interpolation.
    if(pInterpolationTypeValue == detail::k_LinearInterpolationIdx && pTransformationMatrixTypeValue != detail::k_NoTransformIdx)
    {
      // Remove all the DataArrays from the src Cell AttributeMatrix and substitute with just what the user wants to interpolate on.
      selectedCellArrayNames.clear();
      for(const auto& arrayName : srcCellAttrMatrixPtr->getDataMap().getNames())
      {
        const DataPath dataArrayPath = pCellAttributeMatrixPath.createChildPath(arrayName);
        const auto* strArrayPtr = dataStructure.getDataAs<StringArray>(dataArrayPath);
        if(nullptr != strArrayPtr)
        {
          resultOutputActions.warnings().push_back(Warning{
              .code = 82009, .message = fmt::format("DataArray '{}' will be deleted from final transformed geometry. Cannot perform interpolation on String Arrays", dataArrayPath.toString())});
          continue;
        }

        const auto* boolArrayPtr = dataStructure.getDataAs<BoolArrayType>(dataArrayPath);
        if(nullptr != boolArrayPtr)
        {
          resultOutputActions.warnings().push_back(
              Warning{.code = 82010, .message = fmt::format("DataArray '{}' will be deleted from final transformed geometry. Cannot perform interpolation on Bool Arrays", dataArrayPath.toString())});
          continue;
        }

        const auto* neighborListPtr = dataStructure.getDataAs<INeighborList>(dataArrayPath);
        if(nullptr != neighborListPtr)
        {
          resultOutputActions.warnings().push_back(Warning{
              .code = 82011, .message = fmt::format("DataArray '{}' will be deleted from final transformed geometry. Cannot perform interpolation on NeighborList Arrays", dataArrayPath.toString())});
          continue;
        }
        selectedCellArrayNames.emplace_back(arrayName);
      }
    }

    if(pTransformationMatrixTypeValue == detail::k_NoTransformIdx)
    {
      // Keep cell values in place so optional renumbering sees the original Feature Ids.
    }
    else if(pTransformationMatrixTypeValue == detail::k_TranslationIdx)
    {
      // If the user is purely doing a translation then just adjust the origin and be done.
      auto pTranslationValue = inputValues.translation;
      FloatVec3Type originVec = imageGeomPtr->getOrigin();
      originVec = {originVec[0] + pTranslationValue[0], originVec[1] + pTranslationValue[1], originVec[2] + pTranslationValue[2]};
      for(usize axis = 0; axis < 3; ++axis)
      {
        if(!std::isfinite(originVec[axis]))
        {
          resultOutputActions.warnings().push_back(
              {k_TranslationResultWarning, fmt::format("Parameter 'Translation' {} value {} with origin {} produces result {}. Execution requires a finite origin.", "XYZ"[axis],
                                                       pTranslationValue[axis], imageGeomPtr -> getOrigin()[axis], originVec[axis])});
          break;
        }
      }
      resultOutputActions.value().appendAction(std::make_unique<UpdateImageGeomAction>(originVec, std::nullopt, pSelectedGeometryPathValue));
    }
    else if(pTransformationMatrixTypeValue == detail::k_ScaleIdx)
    {
      // If the user is purely doing a scaling then just adjust the spacing and origin and be done.
      auto pScaleValue = inputValues.scale;
      FloatVec3Type spacingVec = imageGeomPtr->getSpacing();
      spacingVec = {spacingVec[0] * pScaleValue[0], spacingVec[1] * pScaleValue[1], spacingVec[2] * pScaleValue[2]};
      auto minMaxCoords = image_rotation_utilities::DetermineMinMaxCoords(*imageGeomPtr, transformationMatrix);
      std::vector<float32> originVec = {minMaxCoords[0], minMaxCoords[2], minMaxCoords[4]};
      for(usize axis = 0; axis < 3; ++axis)
      {
        if(!std::isfinite(spacingVec[axis]) || !(spacingVec[axis] > 0) || !std::isfinite(originVec[axis]))
        {
          resultOutputActions.warnings().push_back(
              {k_ScaleResultWarning,
               fmt::format("Parameter 'Scale' {} value {} with spacing {} and origin {} produces spacing {} and origin {}. Execution requires positive finite spacing and finite origin.", "XYZ"[axis],
                           pScaleValue[axis], imageGeomPtr -> getSpacing()[axis], imageGeomPtr -> getOrigin()[axis], spacingVec[axis], originVec[axis])});
          break;
        }
      }
      resultOutputActions.value().appendAction(std::make_unique<UpdateImageGeomAction>(originVec, spacingVec, pSelectedGeometryPathValue));
    }
    else // We are Rotating or manual transformation or precomputed. we need to create a brand new Image Geometry
    {
      auto rotateArgs = image_rotation_utilities::CreateRotationArgs(*imageGeomPtr, transformationMatrix);

      auto srcImagePath = inputValues.selected_geometry_path;
      DataPath destImagePath = srcImagePath;
      const bool pRemoveOriginalGeometry = inputValues.remove_original_geometry;
      const auto& selectedImageGeom = *imageGeomPtr; // dataStructure.getDataRefAs<ImageGeom>(srcImagePath);

      const std::vector<usize> dims = {static_cast<usize>(rotateArgs.output_dims[0]), static_cast<usize>(rotateArgs.output_dims[1]), static_cast<usize>(rotateArgs.output_dims[2])};
      const std::vector<float32> spacing = {rotateArgs.output_spacing[0], rotateArgs.output_spacing[1], rotateArgs.output_spacing[2]};
      auto originVec = selectedImageGeom.getOrigin().toContainer<std::vector<float32>>();
      originVec[0] = rotateArgs.output_x_min;
      originVec[1] = rotateArgs.output_y_min;
      originVec[2] = rotateArgs.output_z_min;

      if(pRemoveOriginalGeometry)
      {
        // Create an Image Geometry name with a "." as a prefix to the original Image Geometry Name
        std::vector<std::string> tempPathVector = srcImagePath.getPathVector();
        tempPathVector.back() = "." + tempPathVector.back();
        destImagePath = DataPath({tempPathVector});
      }

      // DataArray tuple dimensions use ZYX order, opposite Image Geometry XYZ order.
      std::vector<usize> const dataArrayShape = {dims[2], dims[1], dims[0]};

      std::vector<DataPath> ignorePaths; // already copied over so skip these when collecting child paths to finish copying over later

      {
        const AttributeMatrix* selectedCellDataPtr = selectedImageGeom.getCellData();
        if(selectedCellDataPtr == nullptr)
        {
          return {.output_actions = MakeErrorResult<OutputActions>(-5581, fmt::format("'{}' must have cell data attribute matrix", srcImagePath.toString()))};
        }
        const std::string cellDataName = selectedCellDataPtr->getName();
        ignorePaths.push_back(srcImagePath.createChildPath(cellDataName)); // This prevents a later copy attempt.
        // Create the new Image Geometry
        resultOutputActions.value().appendAction(std::make_unique<CreateImageGeometryAction>(destImagePath, dims, originVec, spacing, cellDataName));

        // Create a DataPath object that points to the Cell AttributeMatrix in the new ImageGeometry
        const DataPath targetCellAttrMatrix = destImagePath.createChildPath(cellDataName);

        // Create the DataArrays in the target Cell Attribute Matrix, based on the interpolation type
        for(const auto& cellArrayName : selectedCellArrayNames)
        {
          const DataPath srcCellArrayDataPath = srcImagePath.createChildPath(cellDataName).createChildPath(cellArrayName);
          const auto& srcArray = dataStructure.getDataRefAs<IDataArray>(srcCellArrayDataPath);
          const ShapeType componentShape = srcArray.getIDataStoreRef().getComponentShape();
          resultOutputActions.value().appendAction(
              std::make_unique<CreateArrayAction>(srcArray.getDataType(), dataArrayShape, componentShape, targetCellAttrMatrix.createChildPath(srcArray.getName())));
        }

        // Store the preflight updated value(s) into the preflightUpdatedValues vector using
        // the appropriate methods.
        // These values should have been updated during the preflightImpl(...) method
        const auto* srcImageGeomPtr = dataStructure.getDataAs<ImageGeom>(srcImagePath);

        preflightUpdatedValues.push_back({"Input Geometry Info", nx::core::geometry_helpers::description::GenerateGeometryInfo(srcImageGeomPtr->getDimensions(), srcImageGeomPtr->getSpacing(),
                                                                                                                               srcImageGeomPtr->getOrigin(), srcImageGeomPtr->getUnits())});

        if(pTransformationMatrixTypeValue == detail::k_PrecomputedTransformationMatrixIdx)
        {
          preflightUpdatedValues.push_back({"Transformed Image Geometry Info", k_UnknownPrecomputedMatrixDescription});
        }
        else
        {
          preflightUpdatedValues.push_back(
              {"Transformed Image Geometry Info", nx::core::geometry_helpers::description::GenerateGeometryInfo(dims, CreateImageGeometryAction::SpacingType{spacing[0], spacing[1], spacing[2]},
                                                                                                                originVec, srcImageGeomPtr->getUnits())});
        }
      }

      const auto excludedPath = clearFeatureAttributeMatrix ? inputValues.feature_attribute_matrix_path : DataPath{};
      if(clearFeatureAttributeMatrix)
      {
        ignorePaths.push_back(srcImagePath.createChildPath(sourceFeatureAmPtr->getName()));
        const auto destFeatureAmPath = destImagePath.createChildPath(sourceFeatureAmPtr->getName());
        resultOutputActions.value().appendAction(std::make_unique<CreateAttributeMatrixAction>(destFeatureAmPath, sourceFeatureAmPtr->getShape()));
      }

      // copy over the rest of the data from the src Image Geometry into the Target Image Geometry
      auto childPaths = GetAllChildDataPaths(dataStructure, srcImagePath, DataObject::Type::DataObject, ignorePaths);
      if(childPaths.has_value())
      {
        AppendUnchangedAttributeMatricesWarning(dataStructure, childPaths.value(), ignorePaths, "transformed geometry", resultOutputActions);
        for(const auto& childPath : childPaths.value())
        {
          // The child path comes from the selected Image Geometry.
          const auto rebasedChildPath = childPath.rebase(srcImagePath, destImagePath);
          assert(rebasedChildPath.has_value());
          // NOLINTNEXTLINE(bugprone-unchecked-optional-access) -- Traversal constructs this descendant below srcImagePath.
          const DataPath& copiedChildPath = rebasedChildPath.value();
          AppendCopyDataObjectAction(dataStructure, resultOutputActions.value(), childPath, copiedChildPath, excludedPath);
        }
      }

      if(pRemoveOriginalGeometry)
      {
        // After the execute function has been done, delete the original image geometry
        resultOutputActions.value().appendDeferredAction(std::make_unique<DeleteDataAction>(srcImagePath));
        // Rename the target Image Geometry (the one that just got created) to the original image geometry's name
        resultOutputActions.value().appendDeferredAction(std::make_unique<RenameDataAction>(destImagePath, srcImagePath.getTargetName()));
      }
    }
  }
  else
  {
    // An image geometry was not chosen, so throw a warning communicating to the user that the cell attribute matrix will not be used
    if(!pCellAttributeMatrixPath.getTargetName().empty())
    {
      auto warning = Warning{.code = -5555,
                             .message = fmt::format("The selected geometry is not an 'Image Geometry'. NO interpolation is performed on the data. The 'Cell Attribute Matrix' DataPath can be empty.",
                                                    pCellAttributeMatrixPath.getTargetName())};
      resultOutputActions.warnings().push_back(warning);
    }

    // For non-ImageGeom geometries, vertex data is modified in place
    nx::core::AppendDataObjectModifications(dataStructure, resultOutputActions.value().modified_actions, pSelectedGeometryPathValue, {});
  }

  if(!replacesImageGeometry && (pTransformationMatrixTypeValue != detail::k_NoTransformIdx || renumberFeatures))
  {
    AppendRetainedAttributeMatricesWarning(dataStructure, pSelectedGeometryPathValue, sourceFeatureAmPtr, resultOutputActions);
  }

  // Are we saving the transform matrix
  if(saveTransform)
  {
    if(transformMatrixDataPath.empty())
    {
      return {.output_actions = MakeErrorResult<OutputActions>(
                  -5588, fmt::format("The DataPath for the saved Transformation Matrix is empty. Please select or set a DataPath to save the transformation matrix into."))};
    }
    resultOutputActions.value().appendAction(std::make_unique<CreateArrayAction>(DataType::float32, std::vector<usize>{4, 4}, std::vector<usize>{1}, transformMatrixDataPath));
  }
  // Return both the resultOutputActions and the preflightUpdatedValues via std::move()
  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

// -----------------------------------------------------------------------------
ApplyTransformationToGeometry::ApplyTransformationToGeometry(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                             ApplyTransformationToGeometryInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
const std::atomic_bool& ApplyTransformationToGeometry::getCancel()
{
  return m_ShouldCancel;
}

// -----------------------------------------------------------------------------
Result<> ApplyTransformationToGeometry::applyImageGeometryTransformation()
{
  // Preflight actions apply translation through the Image Geometry origin.
  if(m_InputValues->transformation_selection == detail::k_TranslationIdx)
  {
    return {};
  }

  // Preflight actions apply scale through the Image Geometry origin and spacing.
  if(m_InputValues->transformation_selection == detail::k_ScaleIdx)
  {
    return {};
  }

  DataPath destImagePath;
  if(m_InputValues->remove_original_geometry)
  {
    // Create an Image Geometry name with a "." as a prefix to the original Image Geometry Name
    std::vector<std::string> tempPathVector = m_InputValues->selected_geometry_path.getPathVector();
    tempPathVector.back() = "." + tempPathVector.back();
    destImagePath = DataPath({tempPathVector});
  }

  auto& srcImageGeom = m_DataStructure.getDataRefAs<ImageGeom>(m_InputValues->selected_geometry_path);
  auto& destImageGeom = m_DataStructure.getDataRefAs<ImageGeom>(destImagePath);

  const auto rotateArgs = image_rotation_utilities::CreateRotationArgs(srcImageGeom, m_TransformationMatrix);

  auto selectedCellDataChildren = GetAllChildArrayDataPaths(m_DataStructure, srcImageGeom.getCellDataPath());
  auto selectedCellArrays = selectedCellDataChildren.has_value() ? selectedCellDataChildren.value() : std::vector<DataPath>{};

  image_rotation_utilities::FilterProgressCallback filterProgressCallback(m_MessageHandler, m_ShouldCancel);

  // Resident image arrays can resample in independent tasks.
  ParallelTaskAlgorithm taskRunner;

  const DataPath srcCelLDataAMPath = srcImageGeom.getCellDataPath();
  const auto& srcCellDataAM = srcImageGeom.getCellDataRef();
  filterProgressCallback.resetProgress(srcCellDataAM.getSize() * static_cast<usize>(rotateArgs.output_dims[2]), "Interpolating Cell Arrays");

  const DataPath destCellDataAMPath = destImageGeom.getCellDataPath();

  if(m_InputValues->transformation_selection == detail::k_PrecomputedTransformationMatrixIdx)
  {
    // Adjust the destination because the transformation matrix was unavailable during preflight.
    auto& destCellDataAM = destImageGeom.getCellDataRef();
    const std::vector<usize> dims = {static_cast<usize>(rotateArgs.output_dims[0]), static_cast<usize>(rotateArgs.output_dims[1]), static_cast<usize>(rotateArgs.output_dims[2])};
    const std::vector<float32> spacing = {rotateArgs.output_spacing[0], rotateArgs.output_spacing[1], rotateArgs.output_spacing[2]};
    auto origin = srcImageGeom.getOrigin().toContainer<std::vector<float32>>();
    origin[0] = rotateArgs.output_x_min;
    origin[1] = rotateArgs.output_y_min;
    origin[2] = rotateArgs.output_z_min;

    // DataArray tuple dimensions use ZYX order, opposite Image Geometry XYZ order.
    std::vector<usize> const dataArrayShape = {dims[2], dims[1], dims[0]};
    destImageGeom.setDimensions(dims);
    if(auto result = destImageGeom.setOrigin(origin); result.invalid())
    {
      return result;
    }
    if(auto result = destImageGeom.setSpacing(spacing); result.invalid())
    {
      return result;
    }
    Result<> resizeResult = destCellDataAM.resizeTuples(dataArrayShape);
    if(resizeResult.invalid())
    {
      return resizeResult;
    }
  }

  // OOC transformations use bounded source pages inside ImageRotationUtilities.
  // Run arrays serially so their page caches and output slices do not multiply
  // resident memory by the number of cell arrays being transformed.
  bool usesOutOfCoreStore = false;
  for(const auto& [dataId, srcDataObject] : srcCellDataAM)
  {
    const auto* srcDataArrayPtr = m_DataStructure.getDataAs<IDataArray>(srcCelLDataAMPath.createChildPath(srcDataObject->getName()));
    const auto* destDataArrayPtr = m_DataStructure.getDataAs<IDataArray>(destCellDataAMPath.createChildPath(srcDataObject->getName()));
    usesOutOfCoreStore = usesOutOfCoreStore || IsOutOfCore(*srcDataArrayPtr) || IsOutOfCore(*destDataArrayPtr);
  }
  const bool useOutOfCoreAlgorithm = !ForceInCoreAlgorithm() && (usesOutOfCoreStore || ForceOocAlgorithm());
  RecordAlgorithmPathExecution(useOutOfCoreAlgorithm ? AlgorithmPath::OutOfCore : AlgorithmPath::InCore, usesOutOfCoreStore);
  taskRunner.setParallelizationEnabled(!useOutOfCoreAlgorithm);

  for(const auto& [dataId, srcDataObject] : srcCellDataAM)
  {
    if(m_ShouldCancel)
    {
      return {};
    }

    const auto* srcDataArrayPtr = m_DataStructure.getDataAs<IDataArray>(srcCelLDataAMPath.createChildPath(srcDataObject->getName()));
    auto* destDataArrayPtr = m_DataStructure.getDataAs<IDataArray>(destCellDataAMPath.createChildPath(srcDataObject->getName()));

    const bool sampleFeatureIds =
        m_InputValues->clear_feature_attribute_matrix && m_InputValues->renumber_features && srcDataObject->getId() == m_DataStructure.getData(m_InputValues->feature_ids_path)->getId();
    if(sampleFeatureIds || m_InputValues->interpolation_selection == detail::k_NearestNeighborInterpolationIdx)
    {
      filterProgressCallback.sendThreadSafeStatusMessage(fmt::format("Applying Transform || Nearest Neighbor Interpolation {}", srcDataObject->getName()));

      ExecuteParallelFunction<image_rotation_utilities::RotateImageGeometryWithNearestNeighbor>(srcDataArrayPtr->getDataType(), taskRunner, srcDataArrayPtr, destDataArrayPtr, rotateArgs,
                                                                                                m_TransformationMatrix, false, &filterProgressCallback);
    }
    else if(m_InputValues->interpolation_selection == detail::k_LinearInterpolationIdx)
    {
      filterProgressCallback.sendThreadSafeStatusMessage(fmt::format("Applying Transform || Trilinear Interpolation {}", srcDataObject->getName()));

      ExecuteParallelFunction<image_rotation_utilities::RotateImageGeometryWithTrilinearInterpolation, NoBooleanType>(srcDataArrayPtr->getDataType(), taskRunner, srcDataArrayPtr, destDataArrayPtr,
                                                                                                                      rotateArgs, m_TransformationMatrix, &filterProgressCallback);
    }

    if(getCancel())
    {
      break;
    }
  }

  taskRunner.wait();

  // Surface any error/warning a parallel resample task reported through the shared callback.
  return filterProgressCallback.takeResult();
}

// -----------------------------------------------------------------------------
Result<> ApplyTransformationToGeometry::applyNodeGeometryTransformation()
{
  auto& nodeGeometry0D = m_DataStructure.getDataRefAs<INodeGeometry0D>(m_InputValues->selected_geometry_path);

  IGeometry::SharedVertexListType& vertexList = nodeGeometry0D.getVerticesRef();

  image_rotation_utilities::FilterProgressCallback filterProgressCallback(m_MessageHandler, m_ShouldCancel);
  filterProgressCallback.resetProgress(vertexList.getNumberOfTuples(), "Transforming nodes");

  // Node geometry uses direct disjoint vertex ranges. Generic DataArray and DataStore concurrent access is not guaranteed.
  ParallelDataAlgorithm dataAlg;
  dataAlg.setRange(0, vertexList.getNumberOfTuples());
  dataAlg.execute(image_rotation_utilities::ApplyTransformationToNodeGeometry(vertexList, m_TransformationMatrix, &filterProgressCallback));

  return {};
}

// -----------------------------------------------------------------------------
Result<> ApplyTransformationToGeometry::operator()()
{
  if(!m_InputValues->remove_original_geometry)
  {
    return MakeErrorResult(-84500, fmt::format("Keeping the original geometry is not supported."));
  }

  switch(m_InputValues->transformation_selection)
  {
  case detail::k_NoTransformIdx: // No-Op
  {
    return {};
  }
  case detail::k_PrecomputedTransformationMatrixIdx: // Transformation matrix from array
  {
    const auto& precomputed = m_DataStructure.getDataAsUnsafe<Float32ArrayType>(m_InputValues->computed_transformation_matrix)->getDataStoreRef();
    m_TransformationMatrix = image_rotation_utilities::CopyPrecomputedToTransformationMatrix(precomputed);
    break;
  }
  case detail::k_ManualTransformationMatrixIdx: // Manual transformation matrix
  {
    m_TransformationMatrix = image_rotation_utilities::GenerateManualTransformationMatrix(m_InputValues->manual_matrix_table_data);
    break;
  }
  case detail::k_RotationIdx: // Rotation via axis-angle
  {
    m_TransformationMatrix = image_rotation_utilities::GenerateRotationTransformationMatrix(m_InputValues->rotation);
    break;
  }
  case detail::k_TranslationIdx: // Translation
  {
    m_TransformationMatrix = image_rotation_utilities::GenerateTranslationTransformationMatrix(m_InputValues->translation);
    break;
  }
  case detail::k_ScaleIdx: // Scale
  {
    m_TransformationMatrix = image_rotation_utilities::GenerateScaleTransformationMatrix(m_InputValues->scale);
    break;
  }
  default: // The ChoicesParameter rejects any other index.
    break;
  }

  auto* imageGeometryPtr = m_DataStructure.getDataAs<ImageGeom>(m_InputValues->selected_geometry_path);
  auto* nodeGeometry0DPtr = m_DataStructure.getDataAs<INodeGeometry0D>(m_InputValues->selected_geometry_path);
  if(m_InputValues->translate_geometry_to_global_origin)
  {
    auto boundingBox = (imageGeometryPtr != nullptr) ? imageGeometryPtr->getBoundingBoxf() : nodeGeometry0DPtr->getBoundingBox();
    FloatVec3Type minPoint = boundingBox.getMinPoint();
    const image_rotation_utilities::Matrix4fRType translationToGlobalOriginMat = image_rotation_utilities::GenerateTranslationTransformationMatrix({-minPoint[0], -minPoint[1], -minPoint[2]});
    const image_rotation_utilities::Matrix4fRType translationFromGlobalOriginMat = image_rotation_utilities::GenerateTranslationTransformationMatrix({minPoint[0], minPoint[1], minPoint[2]});
    m_TransformationMatrix = translationFromGlobalOriginMat * m_TransformationMatrix * translationToGlobalOriginMat;
  }

  // Store the matrix in row-major order with columns changing fastest.
  if(m_InputValues->save_transform_matrix)
  {
    auto& transformMatrix = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->transform_matrix_path);
    usize index = 0;
    for(usize row = 0; row < 4; row++)
    {
      for(usize col = 0; col < 4; col++)
      {
        transformMatrix[index++] = m_TransformationMatrix(row, col);
      }
    }
  }

  if(imageGeometryPtr == nullptr)
  {
    return applyNodeGeometryTransformation();
  }
  return applyImageGeometryTransformation();
}

Result<> nx::core::ApplyGeometryTransformation(DataStructure& dataStructure, const ApplyTransformationToGeometryInputValues& inputValues, const IFilter::MessageHandler& messageHandler,
                                               const std::atomic_bool& shouldCancel)
{
  ApplyTransformationToGeometryInputValues resolvedValues = inputValues;
  const bool renumberFeatures = inputValues.clear_feature_attribute_matrix && inputValues.renumber_features;
  if(renumberFeatures)
  {
    // Validate the source before resampling can discard cells with invalid IDs.
    const auto& featureIds = dataStructure.getDataRefAs<Int32ArrayType>(inputValues.feature_ids_path);
    auto validation = ValidateFeatureIdsToFeatureAttributeMatrixIndexing(dataStructure, inputValues.feature_attribute_matrix_path, featureIds, false, messageHandler, &shouldCancel);
    if(validation.invalid() || shouldCancel)
    {
      return validation;
    }
  }
  auto result = ApplyTransformationToGeometry(dataStructure, messageHandler, shouldCancel, &resolvedValues)();
  if(result.invalid() || shouldCancel)
  {
    return result;
  }
  const auto* imageGeomPtr = dataStructure.getDataAs<ImageGeom>(inputValues.selected_geometry_path);
  const bool resamplesImage = imageGeomPtr != nullptr && ResamplesImageGeometry(inputValues);
  if(!renumberFeatures)
  {
    if(inputValues.clear_feature_attribute_matrix && !resamplesImage)
    {
      ClearFeatureAttributeMatrix(dataStructure, inputValues.feature_attribute_matrix_path);
    }
    return result;
  }

  if(resamplesImage)
  {
    // Renumber before deferred actions delete the source and rename the replacement geometry.
    auto pathVector = inputValues.selected_geometry_path.getPathVector();
    pathVector.back() = "." + pathVector.back();
    const DataPath destImagePath(pathVector);
    const auto destFeatureAmPath = destImagePath.createChildPath(inputValues.feature_attribute_matrix_path.getTargetName());
    const auto destFeatureIdsPath = destImagePath.createChildPath(imageGeomPtr->getCellData()->getName()).createChildPath(inputValues.feature_ids_path.getTargetName());
    return MergeResults(std::move(result), sampling::RenumberFeatures(dataStructure, destFeatureAmPath, inputValues.feature_ids_path, destFeatureIdsPath, messageHandler, shouldCancel));
  }

  const auto& featureAmPath = inputValues.feature_attribute_matrix_path;
  const auto& featureIdsPath = inputValues.feature_ids_path;
  std::vector<bool> activeObjects;
  auto scanResult = sampling::FindActiveFeatures(dataStructure, featureAmPath, featureIdsPath, featureIdsPath, activeObjects, shouldCancel);
  result = MergeResults(std::move(result), std::move(scanResult));
  if(result.invalid() || shouldCancel)
  {
    return result;
  }

  auto& featureIds = dataStructure.getDataRefAs<Int32ArrayType>(featureIdsPath).getDataStoreRef();
  ClearFeatureAttributeMatrix(dataStructure, featureAmPath);
  // A store write can still fail after the clear, leaving the Feature Ids partly rewritten.
  return MergeResults(std::move(result), RemoveInactiveObjects(dataStructure, featureAmPath, activeObjects, featureIds, activeObjects.size(), messageHandler, shouldCancel));
}
