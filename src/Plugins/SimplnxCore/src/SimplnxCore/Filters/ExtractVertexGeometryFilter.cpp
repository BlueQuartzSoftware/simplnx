#include "ExtractVertexGeometryFilter.hpp"
#include <simplnx/Utilities/SIMPLConversion.hpp>

#include "SimplnxCore/Filters/Algorithms/ExtractVertexGeometry.hpp"

#include "simplnx/DataStructure/Geometry/IGridGeometry.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateVertexGeometryAction.hpp"
#include "simplnx/Filter/Actions/DeleteDataAction.hpp"
#include "simplnx/Filter/Actions/MoveDataAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"

using namespace nx::core;
namespace
{
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ExtractVertexGeometryFilter::name() const
{
  return FilterTraits<ExtractVertexGeometryFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ExtractVertexGeometryFilter::className() const
{
  return FilterTraits<ExtractVertexGeometryFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ExtractVertexGeometryFilter::uuid() const
{
  return FilterTraits<ExtractVertexGeometryFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ExtractVertexGeometryFilter::humanName() const
{
  return "Extract Vertex Geometry";
}

//------------------------------------------------------------------------------
std::vector<std::string> ExtractVertexGeometryFilter::defaultTags() const
{
  return {className(), "Core", "Geometry", "Conversion", "Image", "Generate", "Create", "Vertex"};
}

//------------------------------------------------------------------------------
Parameters ExtractVertexGeometryFilter::parameters() const
{
  Parameters params;
  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Image or RectilinearGrid Geometry"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_InputGeometryPath_Key, "Input Geometry", "The input Image/RectilinearGrid Geometry to convert", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image, IGeometry::Type::RectGrid}));

  params.insertSeparator(Parameters::Separator{"Optional Data Mask"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseMask_Key, "Use Mask Array", "Specifies whether or not to use a mask array when extracting cell centers.", false));
  params.insert(std::make_unique<ArraySelectionParameter>(k_MaskArrayPath_Key, "Mask Array", "DataPath to the boolean mask array. Values that are true will mark that cell/point as usable.",
                                                          DataPath{}, GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::boolean, DataType::uint8},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Cell Arrays to Move/Copy"});
  params.insert(std::make_unique<ChoicesParameter>(k_ArrayHandling_Key, "Array Handling", "[0] Copy or [1] Move input data arrays", to_underlying(ArrayHandlingType::Move),
                                                   ChoicesParameter::ChoicesType{"Copy Attribute Arrays", "Move Attribute Arrays"}));

  params.insert(std::make_unique<MultiArraySelectionParameter>(k_IncludedDataArrayPaths_Key, "Included Attribute Arrays", "The arrays to copy/move to the vertex array",
                                                               MultiArraySelectionParameter::ValueType{}, MultiArraySelectionParameter::AllowedArrayTypesType{IArray::ArrayType::DataArray},
                                                               nx::core::GetAllDataTypes()));

  params.insertSeparator(Parameters::Separator{"Output Vertex Geometry"});
  params.insert(
      std::make_unique<DataGroupCreationParameter>(k_VertexGeometryPath_Key, "Output Vertex Geometry", "The complete path to the vertex geometry that will be created", DataPath({"Vertex Geometry"})));
  params.insert(std::make_unique<DataObjectNameParameter>(k_VertexAttrMatrixName_Key, "Output Vertex Attribute Matrix Name", "The name of the vertex attribute matrix that will be created",
                                                          VertexGeom::k_VertexAttributeMatrixName));
  params.insert(std::make_unique<DataObjectNameParameter>(k_SharedVertexListName_Key, "Output Shared Vertex List Name", "The name of the shared vertex list that will be created",
                                                          VertexGeom::k_SharedVertexListName));

  // Associate the Linkable Parameter(s) to the children parameters that they control
  params.linkParameters(k_UseMask_Key, k_MaskArrayPath_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ExtractVertexGeometryFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ExtractVertexGeometryFilter::clone() const
{
  return std::make_unique<ExtractVertexGeometryFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ExtractVertexGeometryFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                    const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pArrayHandlingValue = filterArgs.value<ChoicesParameter::ValueType>(k_ArrayHandling_Key);
  auto pUseGoodVoxelsValue = filterArgs.value<bool>(k_UseMask_Key);
  auto pMaskArrayPathValue = filterArgs.value<DataPath>(k_MaskArrayPath_Key);
  auto pInputGeometryPathValue = filterArgs.value<DataPath>(k_InputGeometryPath_Key);
  auto pIncludedDataArrayPathsValue = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_IncludedDataArrayPaths_Key);
  auto pVertexGeometryPathValue = filterArgs.value<DataPath>(k_VertexGeometryPath_Key);
  auto pVertexAttrMatrixNameValue = filterArgs.value<std::string>(k_VertexAttrMatrixName_Key);
  auto pSharedVertexListNameValue = filterArgs.value<std::string>(k_SharedVertexListName_Key);

  nx::core::Result<OutputActions> resultOutputActions;

  const auto& geometry = dataStructure.getDataRefAs<IGridGeometry>({pInputGeometryPathValue});
  SizeVec3Type dims = geometry.getDimensions();
  usize geomElementCount = dims[0] * dims[1] * dims[2];

  // Create the Vertex Geometry
  auto createVertexGeometryAction =
      std::make_unique<CreateVertexGeometryAction>(pVertexGeometryPathValue, geomElementCount, pVertexAttrMatrixNameValue, pSharedVertexListNameValue, geometry.getUnits());
  resultOutputActions.value().appendAction(std::move(createVertexGeometryAction));

  std::vector<DataPath> dataPaths = pIncludedDataArrayPathsValue;

  // Validate the GoodVoxels/Mask Array combination
  if(pUseGoodVoxelsValue)
  {
    dataPaths.push_back(pMaskArrayPathValue);
  }

  // Validate the number of tuples for each of the DataArrays that are to be moved/copied
  std::vector<NamedArrayPath> tupleCountArrays;
  tupleCountArrays.reserve(pIncludedDataArrayPathsValue.size() + 1);
  for(const auto& includedPath : pIncludedDataArrayPathsValue)
  {
    tupleCountArrays.emplace_back("Included Attribute Arrays", includedPath);
  }
  if(pUseGoodVoxelsValue)
  {
    tupleCountArrays.emplace_back("Mask Array", pMaskArrayPathValue);
  }
  if(auto tupleResult = ValidateSameTupleCount(dataStructure, tupleCountArrays, -651); tupleResult.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(std::move(tupleResult), {})};
  }

  // Validate the number of tuples in the arrays (if any) and the number of tuples in the input grid geometry (which is also the same
  // as the output Vertex Geometry
  if(!dataPaths.empty())
  {
    const auto& dataArray = dataStructure.getDataRefAs<IDataArray>(dataPaths.front());
    if(dataArray.getNumberOfTuples() != geomElementCount)
    {
      return {.output_actions = MakeErrorResult<OutputActions>(-2006, fmt::format("The selected DataArrays do not have the correct number of tuples. The Input Geometry ({}) has {} tuples but the "
                                                                                  " selected DataArrays have {} tuples.)",
                                                                                  pInputGeometryPathValue.toString(), geomElementCount, dataArray.getNumberOfTuples()))};
    }
  }

  // Create appropriate actions to either copy or move the data
  const DataPath vertexAttrMatrixPath = pVertexGeometryPathValue.createChildPath(pVertexAttrMatrixNameValue);
  for(const DataPath& dataPath : pIncludedDataArrayPathsValue)
  {
    const auto& dataArray = dataStructure.getDataRefAs<IDataArray>(dataPath);

    DataPath newDataPath = vertexAttrMatrixPath.createChildPath(dataPath.getTargetName());
    auto createArrayAction = std::make_unique<CreateArrayAction>(dataArray.getDataType(), std::vector<usize>{dataArray.getNumberOfTuples()}, dataArray.getComponentShape(), newDataPath);
    resultOutputActions.value().appendAction(std::move(createArrayAction));

    if(pArrayHandlingValue == to_underlying(ArrayHandlingType::Move))
    {
      auto deleteDataAction = std::make_unique<DeleteDataAction>(dataPath);
      resultOutputActions.value().appendDeferredAction(std::move(deleteDataAction));
    }
  }

  //  PreflightResult preflightResult;
  //
  std::vector<PreflightValue> preflightUpdatedValues;

  // Return both the resultOutputActions and the preflightUpdatedValues via std::move()
  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ExtractVertexGeometryFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                  const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ExtractVertexGeometryInputValues inputValues;
  inputValues.array_handling = filterArgs.value<ChoicesParameter::ValueType>(k_ArrayHandling_Key);
  inputValues.use_mask = filterArgs.value<bool>(k_UseMask_Key);
  inputValues.mask_array_path = filterArgs.value<DataPath>(k_MaskArrayPath_Key);
  inputValues.input_geometry_path = filterArgs.value<DataPath>(k_InputGeometryPath_Key);
  inputValues.included_data_array_paths = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_IncludedDataArrayPaths_Key);
  inputValues.vertex_geometry_path = filterArgs.value<DataPath>(k_VertexGeometryPath_Key);
  inputValues.vertex_attr_matrix_name = filterArgs.value<std::string>(k_VertexAttrMatrixName_Key);
  inputValues.shared_vertex_list_name = filterArgs.value<std::string>(k_SharedVertexListName_Key);

  return ExtractVertexGeometry(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_IncludedDataArrayPathsKey = "IncludedDataArrayPaths";
constexpr StringLiteralType k_SelectedDataContainerNameKey = "SelectedDataContainerName";
constexpr StringLiteralType k_VertexDataContainerNameKey = "VertexDataContainerName";
constexpr StringLiteralType k_MaskArrayPathKey = "MaskArrayPath";
constexpr StringLiteralType k_UseMaskKey = "UseMask";
} // namespace simpl
} // namespace

Result<Arguments> ExtractVertexGeometryFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ExtractVertexGeometryFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::MultiDataArraySelectionFilterParameterConverter>(args, json, simpl::k_IncludedDataArrayPathsKey, k_IncludedDataArrayPaths_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DCPathBuilderFilterParameterConverter>(args, json, simpl::k_SelectedDataContainerNameKey, k_InputGeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DCPathBuilderFilterParameterConverter>(args, json, simpl::k_VertexDataContainerNameKey, k_VertexGeometryPath_Key));
  Result<> useMaskResult = simpl_conversion::ConvertParameter<simpl_conversion::BooleanFilterParameterConverter>(args, json, simpl::k_UseMaskKey, k_UseMask_Key);
  if(useMaskResult.valid())
  {
    // This parameter does not appear in 6.5, thus we only include it in the output if it's valid
    results.push_back(std::move(useMaskResult));
  }
  Result<> maskResult = simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_MaskArrayPathKey, k_MaskArrayPath_Key);
  if(maskResult.valid())
  {
    // This parameter does not appear in 6.5, thus we only include it in the output if it's valid
    results.push_back(std::move(maskResult));
  }

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
