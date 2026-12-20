#include "CropVertexGeometryFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/CropVertexGeometry.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateVertexGeometryAction.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

namespace nx::core
{

//------------------------------------------------------------------------------
std::string CropVertexGeometryFilter::name() const
{
  return FilterTraits<CropVertexGeometryFilter>::name;
}

//------------------------------------------------------------------------------
std::string CropVertexGeometryFilter::className() const
{
  return FilterTraits<CropVertexGeometryFilter>::className;
}

//------------------------------------------------------------------------------
Uuid CropVertexGeometryFilter::uuid() const
{
  return FilterTraits<CropVertexGeometryFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string CropVertexGeometryFilter::humanName() const
{
  return "Crop Geometry (Vertex)";
}

//------------------------------------------------------------------------------
std::vector<std::string> CropVertexGeometryFilter::defaultTags() const
{
  return {className(), "Crop", "Vertex Geometry", "Geometry", "Memory Management", "Cut"};
}

//------------------------------------------------------------------------------
Parameters CropVertexGeometryFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_SelectedVertexGeometryPath_Key, "Vertex Geometry to Crop", "DataPath to target VertexGeom", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Vertex}));
  params.insert(std::make_unique<DataGroupCreationParameter>(k_CreatedVertexGeometryPath_Key, "Cropped Vertex Geometry", "Created VertexGeom path", DataPath{}));
  params.insert(
      std::make_unique<DataObjectNameParameter>(k_VertexAttributeMatrixName_Key, "Vertex Data Name", "Name of the vertex data AttributeMatrix", INodeGeometry0D::k_VertexAttributeMatrixName));
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_MinPos_Key, "Min Pos", "Minimum vertex position", std::vector<float32>{0.0f, 0.0f, 0.0f}, std::vector<std::string>{"X", "Y", "Z"}));
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_MaxPos_Key, "Max Pos", "Maximum vertex position", std::vector<float32>{0.0f, 0.0f, 0.0f}, std::vector<std::string>{"X", "Y", "Z"}));
  params.insert(std::make_unique<MultiArraySelectionParameter>(k_TargetArrayPaths_Key, "Vertex Data Arrays to crop", "The complete path to all the vertex data arrays to crop", std::vector<DataPath>(),
                                                               MultiArraySelectionParameter::AllowedArrayTypesType{IArray::ArrayType::DataArray}, nx::core::GetAllDataTypes()));
  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType CropVertexGeometryFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType CropVertexGeometryFilter::clone() const
{
  return std::make_unique<CropVertexGeometryFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult CropVertexGeometryFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                 const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto vertexGeomPath = filterArgs.value<DataPath>(k_SelectedVertexGeometryPath_Key);
  auto croppedGeomPath = filterArgs.value<DataPath>(k_CreatedVertexGeometryPath_Key);
  auto posMin = filterArgs.value<std::vector<float32>>(k_MinPos_Key);
  auto posMax = filterArgs.value<std::vector<float32>>(k_MaxPos_Key);
  auto targetArrays = filterArgs.value<std::vector<DataPath>>(k_TargetArrayPaths_Key);
  auto vertexDataName = filterArgs.value<std::string>(k_VertexAttributeMatrixName_Key);

  auto xMin = posMin[0];
  auto yMin = posMin[1];
  auto zMin = posMin[2];
  auto xMax = posMax[0];
  auto yMax = posMax[1];
  auto zMax = posMax[2];

  const auto& vertexGeom = dataStructure.getDataRefAs<VertexGeom>(vertexGeomPath);

  OutputActions actions;

  {
    std::vector<Error> errors;
    bool xDimError = (xMax == xMin);
    bool yDimError = (yMax == yMin);
    bool zDimError = (zMax == zMin);
    if(xDimError)
    {
      std::string ss = fmt::format("X Max ({}) is equal to X Min ({}). There would be no points remaining in the geometry.", xMax, xMin);
      errors.push_back(Error{.code = -58550, .message = std::move(ss)});
    }
    if(yDimError)
    {
      std::string ss = fmt::format("Y Max ({}) is equal to Y Min ({}). There would be no points remaining in the geometry.", yMax, yMin);
      errors.push_back(Error{.code = -58551, .message = std::move(ss)});
    }
    if(zDimError)
    {
      std::string ss = fmt::format("Z Max ({}) is equal to Z Min ({}). There would be no points remaining in the geometry.", zMax, zMin);
      errors.push_back(Error{.code = -58552, .message = std::move(ss)});
    }
    if(xDimError || yDimError || zDimError)
    {
      return PreflightResult{.output_actions = {nonstd::make_unexpected(errors)}};
    }
  }

  {
    std::vector<Error> errors;
    bool xDimError = (xMax < xMin);
    bool yDimError = (yMax < yMin);
    bool zDimError = (zMax < zMin);
    if(xDimError)
    {
      std::string ss = fmt::format("X Max ({}) less than X Min ({})", xMax, xMin);
      errors.push_back(Error{.code = -58553, .message = std::move(ss)});
    }
    if(yDimError)
    {
      std::string ss = fmt::format("Y Max ({}) less than Y Min ({})", yMax, yMin);
      errors.push_back(Error{.code = -58554, .message = std::move(ss)});
    }
    if(zDimError)
    {
      std::string ss = fmt::format("Z Max ({}) less than Z Min ({})", zMax, zMin);
      errors.push_back(Error{.code = -58555, .message = std::move(ss)});
    }
    if(xDimError || yDimError || zDimError)
    {
      return PreflightResult{.output_actions = {nonstd::make_unexpected(errors)}};
    }
  }

  const auto* vertexAmPtr = vertexGeom.getVertexAttributeMatrix();
  if(vertexAmPtr == nullptr)
  {
    return {.output_actions = MakeErrorResult<OutputActions>(-58556, fmt::format("Could not find vertex data AttributeMatrix in Vertex Geometry at path '{}'.", vertexGeomPath.toString())),
            .output_values = {}};
  }
  auto count = ResolveTupleCount(vertexAmPtr->getNumberOfTuples(), vertexAmPtr->getName());
  if(count.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(count))};
  }
  const usize numTuples = count.value();
  auto action = std::make_unique<CreateVertexGeometryAction>(croppedGeomPath, numTuples, vertexDataName, VertexGeom::k_SharedVertexListName, vertexGeom.getUnits());
  DataPath croppedVertexDataPath = action->getVertexDataPath();
  actions.appendAction(std::move(action));

  for(auto&& targetArrayPath : targetArrays)
  {
    const auto& targetArray = dataStructure.getDataRefAs<IDataArray>(targetArrayPath);

    DataType type = targetArray.getDataType();
    const auto numTuplesToCopy = targetArray.getNumberOfTuples();
    auto cDims = targetArray.getComponentShape();
    auto createArrayAction = std::make_unique<CreateArrayAction>(type, numTuplesToCopy.has_value() ? TupleShapeType({numTuplesToCopy->value}) : TupleShapeType::ExecutionDependent(), cDims,
                                                                 croppedVertexDataPath.createChildPath(targetArrayPath.getTargetName()));
    actions.appendAction(std::move(createArrayAction));
  }

  return {.output_actions = {std::move(actions)}};
}

//------------------------------------------------------------------------------
Result<> CropVertexGeometryFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                               const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  CropVertexGeometryInputValues inputValues;
  inputValues.input_vertex_geometry_path = filterArgs.value<GeometrySelectionParameter::ValueType>(k_SelectedVertexGeometryPath_Key);
  inputValues.output_vertex_geometry_path = filterArgs.value<DataGroupCreationParameter::ValueType>(k_CreatedVertexGeometryPath_Key);
  inputValues.min_pos = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_MinPos_Key);
  inputValues.max_pos = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_MaxPos_Key);
  inputValues.target_array_paths = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_TargetArrayPaths_Key);
  inputValues.vertex_attribute_matrix_name = filterArgs.value<DataObjectNameParameter::ValueType>(k_VertexAttributeMatrixName_Key);

  return CropVertexGeometry(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_DataContainerNameKey = "DataContainerName";
constexpr StringLiteralType k_XMinKey = "XMin";
constexpr StringLiteralType k_YMinKey = "YMin";
constexpr StringLiteralType k_ZMinKey = "ZMin";
constexpr StringLiteralType k_XMaxKey = "XMax";
constexpr StringLiteralType k_YMaxKey = "YMax";
constexpr StringLiteralType k_ZMaxKey = "ZMax";
constexpr StringLiteralType k_CroppedDataContainerNameKey = "CroppedDataContainerName";
} // namespace simpl
} // namespace

Result<Arguments> CropVertexGeometryFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = CropVertexGeometryFilter().getDefaultArguments();

  std::vector<Result<>> results;

  // Convert 3 numeric inputs into Vec3 inputs
  results.push_back(simpl_conversion::Convert3Parameters<simpl_conversion::FloatToVec3FilterParameterConverterType>(args, json, simpl::k_XMinKey, simpl::k_YMinKey, simpl::k_ZMinKey, k_MinPos_Key));
  results.push_back(simpl_conversion::Convert3Parameters<simpl_conversion::FloatToVec3FilterParameterConverterType>(args, json, simpl::k_XMaxKey, simpl::k_YMaxKey, simpl::k_ZMaxKey, k_MaxPos_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataContainerSelectionFilterParameterConverter>(args, json, simpl::k_DataContainerNameKey, k_SelectedVertexGeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DCPathBuilderFilterParameterConverter>(args, json, simpl::k_CroppedDataContainerNameKey, k_CreatedVertexGeometryPath_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
