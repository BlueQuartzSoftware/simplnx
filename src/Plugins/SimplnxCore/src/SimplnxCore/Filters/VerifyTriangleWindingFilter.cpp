#include "VerifyTriangleWindingFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/VerifyTriangleWinding.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/DeleteDataAction.hpp"
#include "simplnx/Filter/Actions/RenameDataAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"

#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <array>

using namespace nx::core;

namespace
{
Result<DataPath> FindParentGeometry(const DataPath& path, const DataStructure& dataStructure)
{
  const auto* maybeTriGeomPtr = dataStructure.getDataAs<TriangleGeom>(path);
  if(maybeTriGeomPtr != nullptr)
  {
    return {path};
  }

  const DataPath parentPath = path.getParent();
  if(parentPath.empty())
  {
    return {{nonstd::make_unexpected(ErrorCollectionType{Error{.code = -25740, .message = "Unable to find a Triangle Geometry on the supplied path"}})}};
  }

  return FindParentGeometry(parentPath, dataStructure);
}

constexpr int32 k_LabelCountMismatch = -25744;
constexpr int32 k_NormalsMatrixMismatch = -25745;
constexpr StringLiteralType k_TempName = "__INTERNAL_!_TEMP_!_PATH__";
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string VerifyTriangleWindingFilter::name() const
{
  return FilterTraits<VerifyTriangleWindingFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string VerifyTriangleWindingFilter::className() const
{
  return FilterTraits<VerifyTriangleWindingFilter>::className;
}

//------------------------------------------------------------------------------
Uuid VerifyTriangleWindingFilter::uuid() const
{
  return FilterTraits<VerifyTriangleWindingFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string VerifyTriangleWindingFilter::humanName() const
{
  return "Verify Triangle Winding";
}

//------------------------------------------------------------------------------
std::vector<std::string> VerifyTriangleWindingFilter::defaultTags() const
{
  return {className(), "Surface Meshing", "Connectivity Arrangement"};
}

//------------------------------------------------------------------------------
Parameters VerifyTriangleWindingFilter::parameters() const
{
  Parameters params;

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Face Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(
      k_LabelsPath_Key, "Face labels or Region Ids Array", "The path to the face labels or region ids array, **MUST** reside in target surface mesh (Triangle Geom)", DataPath{},
      GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32}, ArraySelectionParameter::AllowedComponentShapesType{{1}, {2}}));

  params.insertSeparator(Parameters::Separator{"Optional"});
  params.insertLinkableParameter(
      std::make_unique<BoolParameter>(k_RepairNormals_Key, "Repair Triangle Normals", "If enabled, the triangle normals will be recomputed if the triangle normals exist", true));
  params.insert(std::make_unique<ArraySelectionParameter>(k_TriangleNormalsPath_Key, "Triangle Normals Array", "The path to the triangle normals array", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::float64}, ArraySelectionParameter::AllowedComponentShapesType{{3}}));

  params.linkParameters(k_RepairNormals_Key, k_TriangleNormalsPath_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType VerifyTriangleWindingFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType VerifyTriangleWindingFilter::clone() const
{
  return std::make_unique<VerifyTriangleWindingFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult VerifyTriangleWindingFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                    const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pLabelsPath = filterArgs.value<ArraySelectionParameter::ValueType>(k_LabelsPath_Key);
  Result<DataPath> targetGeomResult = ::FindParentGeometry(pLabelsPath, dataStructure);
  if(targetGeomResult.invalid())
  {
    return MakePreflightErrorResult(-25741, fmt::format("Error trying to locate parent TriangleGeometry on path {}", pLabelsPath.toString()));
  }

  // Labels select the mesh indirectly, so GeometrySelectionParameter has not validated its lists.
  const auto& geometry = dataStructure.getDataRefAs<TriangleGeom>(targetGeomResult.value());
  auto meshResult = geometry.validate();
  if(meshResult.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(meshResult))};
  }
  const auto& faces = geometry.getFacesRef();
  const auto* faceDataPtr = geometry.getFaceAttributeMatrix();
  auto labelsResult = ValidateMeshTupleCount(dataStructure, targetGeomResult.value(), faces, faceDataPtr, pLabelsPath, k_LabelCountMismatch);
  if(labelsResult.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(labelsResult))};
  }

  if(filterArgs.value<BoolParameter::ValueType>(k_RepairNormals_Key))
  {
    Result<OutputActions> resultOutputActions;
    const auto pNormalsArrayPath = filterArgs.value<ArraySelectionParameter::ValueType>(k_TriangleNormalsPath_Key);
    const auto& existingNormals = dataStructure.getDataRefAs<Float64ArrayType>(pNormalsArrayPath);
    const auto faceCount = faces.getNumberOfTuples();
    const auto associatedCount = faceDataPtr != nullptr ? faceDataPtr->getNumberOfTuples() : std::nullopt;
    bool hasMatrix = false;
    for(const auto parentId : existingNormals.getParentIds())
    {
      const auto* matrixPtr = dataStructure.getDataAs<AttributeMatrix>(parentId);
      if(matrixPtr == nullptr)
      {
        continue;
      }
      hasMatrix = true;
      const auto matrixCount = matrixPtr->getNumberOfTuples();
      if(CompareTupleCounts(std::array{faceCount, associatedCount, matrixCount}) == ShapeComparison::Different)
      {
        return MakePreflightErrorResult(k_NormalsMatrixMismatch, fmt::format("Normals '{}' belong to matrix '{}' with {} rows. Geometry '{}' requires {}. Select a matrix with one row per face.",
                                                                             pNormalsArrayPath.toString(), matrixPtr->getName(), FormatTupleCount(matrixCount), targetGeomResult.value().toString(),
                                                                             FormatTupleCount(faceCount.has_value() ? faceCount : associatedCount)));
      }
    }

    // Never rename the selected array on an undecidable comparison. A matrix owns its children's shapes.
    const auto comparison = CompareTupleCounts(std::array{faceCount, existingNormals.getNumberOfTuples()});
    const bool pendingInput = !geometry.getVerticesRef().getNumberOfTuples().has_value() || !dataStructure.getDataRefAs<Int32ArrayType>(pLabelsPath).getNumberOfTuples().has_value();
    if(comparison == ShapeComparison::Undetermined || (comparison == ShapeComparison::Different && pendingInput))
    {
      if(!hasMatrix)
      {
        resultOutputActions.value().appendExecutionDependentPath(pNormalsArrayPath);
      }
    }
    else if(comparison == ShapeComparison::Different)
    {
      resultOutputActions.value().appendAction(std::make_unique<RenameDataAction>(pNormalsArrayPath, ::k_TempName));
      resultOutputActions.value().appendAction(std::make_unique<CreateArrayAction>(DataType::float64, faces.getTupleShape(), ShapeType{3}, pNormalsArrayPath));
      resultOutputActions.value().appendDeferredAction(std::make_unique<DeleteDataAction>(pNormalsArrayPath.getParent().createChildPath(::k_TempName)));
    }

    resultOutputActions.value().appendDataObjectModificationNotification(pNormalsArrayPath, DataObjectModification::ModifiedType::Modified);
    return {.output_actions = std::move(resultOutputActions)};
  }

  return {};
}

//------------------------------------------------------------------------------
Result<> VerifyTriangleWindingFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                  const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  VerifyTriangleWindingInputValues inputValues;

  inputValues.labels_path = filterArgs.value<ArraySelectionParameter::ValueType>(k_LabelsPath_Key);

  Result<DataPath> targetGeomResult = ::FindParentGeometry(inputValues.labels_path, dataStructure);
  if(targetGeomResult.invalid())
  {
    return ConvertResult(std::move(targetGeomResult));
  }
  inputValues.target_geometry_path = targetGeomResult.value();
  inputValues.repair_normals = filterArgs.value<BoolParameter::ValueType>(k_RepairNormals_Key);
  inputValues.triangle_normals_path = filterArgs.value<ArraySelectionParameter::ValueType>(k_TriangleNormalsPath_Key);

  return VerifyTriangleWinding(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_SurfaceMeshFaceLabelsPathKey = "SurfaceMeshFaceLabelsArrayPath";
} // namespace simpl
} // namespace

Result<Arguments> VerifyTriangleWindingFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = VerifyTriangleWindingFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_SurfaceMeshFaceLabelsPathKey, k_LabelsPath_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
