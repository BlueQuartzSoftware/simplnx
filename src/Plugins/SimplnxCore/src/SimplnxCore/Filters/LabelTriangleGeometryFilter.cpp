#include "LabelTriangleGeometryFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/LabelTriangleGeometry.hpp"

#include "simplnx/Common/TupleShapeType.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateAttributeMatrixAction.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <array>

using namespace nx::core;

namespace
{
constexpr int32 k_RegionCountMismatch = -34511;
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string LabelTriangleGeometryFilter::name() const
{
  return FilterTraits<LabelTriangleGeometryFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string LabelTriangleGeometryFilter::className() const
{
  return FilterTraits<LabelTriangleGeometryFilter>::className;
}

//------------------------------------------------------------------------------
Uuid LabelTriangleGeometryFilter::uuid() const
{
  return FilterTraits<LabelTriangleGeometryFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string LabelTriangleGeometryFilter::humanName() const
{
  return "Label CAD Geometry";
}

//------------------------------------------------------------------------------
std::vector<std::string> LabelTriangleGeometryFilter::defaultTags() const
{
  return {"Surface Meshing", "Mapping"};
}

//------------------------------------------------------------------------------
Parameters LabelTriangleGeometryFilter::parameters() const
{
  Parameters params;

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Data Objects"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_TriangleGeomPath_Key, "Triangle Geometry", "The CAD Geometry to be labeled (TriangleGeom)", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{GeometrySelectionParameter::AllowedType::Triangle}));

  params.insertSeparator(Parameters::Separator{"Output Data Object(s)"});
  params.insert(std::make_unique<ArrayCreationParameter>(k_CreatedRegionIdsPath_Key, "Region Ids", "The triangle id array for indexing into triangle groupings", DataPath({"Region Ids"})));

  params.insert(std::make_unique<DataObjectNameParameter>(k_TriangleAttributeMatrixName_Key, "Cell Feature Attribute Matrix Name",
                                                          "The name of the Cell Feature Attribute Matrix that will hold information arrays about each group; created in the CAD geometry",
                                                          "Cell Feature AM"));
  params.insert(std::make_unique<DataObjectNameParameter>(k_NumTrianglesName_Key, "Number of Triangles Array Name",
                                                          "The name of array created in the new AM that stores the number of triangles per group", "NumTriangles"));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType LabelTriangleGeometryFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType LabelTriangleGeometryFilter::clone() const
{
  return std::make_unique<LabelTriangleGeometryFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult LabelTriangleGeometryFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                    const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pTriangleGeomPathValue = filterArgs.value<DataPath>(k_TriangleGeomPath_Key);
  auto regionIdsPath = filterArgs.value<DataPath>(k_CreatedRegionIdsPath_Key);
  auto pTriangleAMNameValue = filterArgs.value<std::string>(k_TriangleAttributeMatrixName_Key);
  auto pNumTrianglesNameValue = filterArgs.value<std::string>(k_NumTrianglesName_Key);

  const auto& geometry = dataStructure.getDataRefAs<TriangleGeom>(pTriangleGeomPathValue);
  const auto faceShape = geometry.getFacesRef().getTupleShape();
  const auto* destinationPtr = dataStructure.getDataAs<AttributeMatrix>(regionIdsPath.getParent());
  if(destinationPtr != nullptr)
  {
    const auto* faceDataPtr = geometry.getFaceAttributeMatrix();
    const auto faceCount = faceShape.getNumberOfTuples();
    const auto matrixCount = faceDataPtr != nullptr ? faceDataPtr->getNumberOfTuples() : std::nullopt;
    const auto destinationCount = destinationPtr->getNumberOfTuples();
    if(CompareTupleCounts(std::array{faceCount, matrixCount, destinationCount}) == ShapeComparison::Different)
    {
      return MakePreflightErrorResult(k_RegionCountMismatch,
                                      fmt::format("The destination matrix '{}' has {} tuples. Triangle Geometry '{}' requires {}. Select a destination with one row per triangle.",
                                                  regionIdsPath.getParent().toString(), FormatTupleCount(destinationCount), pTriangleGeomPathValue.toString(),
                                                  FormatTupleCount(faceCount.has_value() ? faceCount : matrixCount)));
    }
  }

  Result<OutputActions> resultOutputActions;
  const auto& regionShape = destinationPtr != nullptr ? destinationPtr->getShape() : faceShape;
  resultOutputActions.value().appendAction(std::make_unique<CreateArrayAction>(DataType::int32, regionShape, ShapeType{1}, regionIdsPath));

  DataPath triAMPath = pTriangleGeomPathValue.createChildPath(pTriangleAMNameValue);
  const auto tDims = TupleShapeType::ExecutionDependent();
  {
    auto createAMAction = std::make_unique<CreateAttributeMatrixAction>(triAMPath, tDims);
    resultOutputActions.value().appendAction(std::move(createAMAction));
  }

  {
    DataPath numTrianglesPath = triAMPath.createChildPath(pNumTrianglesNameValue);
    auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::uint64, tDims, std::vector<usize>{1}, numTrianglesPath);
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }

  return {.output_actions = std::move(resultOutputActions)};
}

//------------------------------------------------------------------------------
Result<> LabelTriangleGeometryFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                  const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  LabelTriangleGeometryInputValues inputValues;

  inputValues.triangle_geom_path = filterArgs.value<DataPath>(k_TriangleGeomPath_Key);
  inputValues.region_ids_path = filterArgs.value<DataPath>(k_CreatedRegionIdsPath_Key);
  inputValues.triangle_am_path = inputValues.triangle_geom_path.createChildPath(filterArgs.value<std::string>(k_TriangleAttributeMatrixName_Key));
  inputValues.num_triangles_path = inputValues.triangle_am_path.createChildPath(filterArgs.value<std::string>(k_NumTrianglesName_Key));

  return LabelTriangleGeometry(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_CADDataContainerPathKey = "CADDataContainerPath";
constexpr StringLiteralType k_RegionIdArrayNameKey = "RegionIdArrayName";
constexpr StringLiteralType k_RegionIdArrayPathKey = "RegionIdArrayPath";
constexpr StringLiteralType k_TriangleAttributeMatrixNameKey = "TriangleAttributeMatrixName";
constexpr StringLiteralType k_NumTrianglesArrayNameKey = "NumTrianglesArrayName";
} // namespace simpl
} // namespace

Result<Arguments> LabelTriangleGeometryFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = LabelTriangleGeometryFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionToGeometrySelectionFilterParameterConverter>(args, json, simpl::k_CADDataContainerPathKey, k_TriangleGeomPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArrayCreationFilterParameterConverter>(args, json, simpl::k_RegionIdArrayPathKey, k_CreatedRegionIdsPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_TriangleAttributeMatrixNameKey, k_TriangleAttributeMatrixName_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_NumTrianglesArrayNameKey, k_NumTrianglesName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
