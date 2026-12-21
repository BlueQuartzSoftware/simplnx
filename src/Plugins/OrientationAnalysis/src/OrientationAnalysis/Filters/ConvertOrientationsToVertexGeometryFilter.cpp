#include "ConvertOrientationsToVertexGeometryFilter.hpp"

#include "OrientationAnalysis/Filters/Algorithms/ConvertOrientationsToVertexGeometry.hpp"

#include <EbsdLib/Core/EbsdDataArray.hpp>
#include <EbsdLib/OrientationMath/OrientationConverter.hpp>

#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/Filter/Actions/CopyDataObjectAction.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateVertexGeometryAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ConvertOrientationsToVertexGeometryFilter::name() const
{
  return FilterTraits<ConvertOrientationsToVertexGeometryFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ConvertOrientationsToVertexGeometryFilter::className() const
{
  return FilterTraits<ConvertOrientationsToVertexGeometryFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ConvertOrientationsToVertexGeometryFilter::uuid() const
{
  return FilterTraits<ConvertOrientationsToVertexGeometryFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ConvertOrientationsToVertexGeometryFilter::humanName() const
{
  return "Convert Orientations To Rodrigues Geometry";
}

//------------------------------------------------------------------------------
std::vector<std::string> ConvertOrientationsToVertexGeometryFilter::defaultTags() const
{
  return {className(), "rodrigues", "orientation", "quaternion", "quat", "stereographic", "euler", "axis", "angle", "homochoric", "cubochoric", "Vertex", "Fundamental Zone"};
}

//------------------------------------------------------------------------------
Parameters ConvertOrientationsToVertexGeometryFilter::parameters() const
{
  Parameters params;

  using OrientationConverterType = ebsdlib::OrientationConverter<EbsdDataArray<float32>, float32>;

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<ChoicesParameter>(k_InputType_Key, "Input Orientation Type", "Specifies the incoming orientation representation enumeration index", 0,
                                                   OrientationConverterType::GetOrientationTypeStrings<ChoicesParameter::ChoicesType>()));
  params.insert(std::make_unique<ArraySelectionParameter>(k_InputOrientationArrayPath_Key, "Input Orientations", "The complete path to the incoming orientation representation data array", DataPath{},
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::float32, DataType::float64},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{3}, {4}, {9}}));

  params.insert(std::make_unique<MultiArraySelectionParameter>(k_CopyVertexPaths_Key, "Copy Vertex Arrays",
                                                               "Paths to vertex-related DataArrays that should be copied to the output rodrigues vertex geometry", std::vector<DataPath>{},
                                                               MultiArraySelectionParameter::AllowedArrayTypesType{IArray::ArrayType::DataArray}, GetAllDataTypes()));

  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_ConvertToFundamentalZone_Key, "Convert To Fundamental Zone", "Convert the orientations to the fundamental zone.", false));

  params.insert(std::make_unique<ArraySelectionParameter>(k_CellPhasesArrayPath_Key, "Input Phases", "The phases of the data. The data should be the indices into the Crystal Structures Data Array.",
                                                          DataPath{}, GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_CrystalStructuresArrayPath_Key, "Crystal Structures", "Enumeration representing the crystal structure for each Ensemble",
                                                          DataPath({"Ensemble Data", "CrystalStructures"}), GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::uint32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Output Vertex Geometry"});
  params.insert(
      std::make_unique<DataGroupCreationParameter>(k_VertexGeometryPath_Key, "Output Vertex Geometry", "The complete path to the vertex geometry that will be created", DataPath({"Vertex Geometry"})));
  params.insert(std::make_unique<DataObjectNameParameter>(k_VertexAttrMatrixName_Key, "Output Vertex Attribute Matrix Name", "The name of the vertex attribute matrix that will be created",
                                                          VertexGeom::k_VertexAttributeMatrixName));
  params.insert(std::make_unique<DataObjectNameParameter>(k_SharedVertexListName_Key, "Output Shared Vertex List Name", "The name of the shared vertex list that will be created",
                                                          VertexGeom::k_SharedVertexListName));

  params.linkParameters(k_ConvertToFundamentalZone_Key, k_CellPhasesArrayPath_Key, true);
  params.linkParameters(k_ConvertToFundamentalZone_Key, k_CrystalStructuresArrayPath_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ConvertOrientationsToVertexGeometryFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ConvertOrientationsToVertexGeometryFilter::clone() const
{
  return std::make_unique<ConvertOrientationsToVertexGeometryFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ConvertOrientationsToVertexGeometryFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                                  const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto inputRepType = static_cast<ebsdlib::orientations::Type>(filterArgs.value<ChoicesParameter::ValueType>(k_InputType_Key));
  auto inputOrientationsArrayPath = filterArgs.value<ArraySelectionParameter::ValueType>(k_InputOrientationArrayPath_Key);
  auto sourceDataPaths = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_CopyVertexPaths_Key);
  auto convertToFundamentalZone = filterArgs.value<BoolParameter::ValueType>(k_ConvertToFundamentalZone_Key);
  auto cellPhasesArrayPath = filterArgs.value<ArraySelectionParameter::ValueType>(k_CellPhasesArrayPath_Key);
  auto crystalStructuresArrayPath = filterArgs.value<ArraySelectionParameter::ValueType>(k_CrystalStructuresArrayPath_Key);
  auto outputVertexGeometryPath = filterArgs.value<DataGroupCreationParameter::ValueType>(k_VertexGeometryPath_Key);
  auto outputVertexAttrMatrixName = filterArgs.value<DataObjectNameParameter::ValueType>(k_VertexAttrMatrixName_Key);
  auto outputSharedVertexListName = filterArgs.value<DataObjectNameParameter::ValueType>(k_SharedVertexListName_Key);

  nx::core::Result<OutputActions> resultOutputActions;

  const auto& inputOrientationsArray = dataStructure.getDataRefAs<IDataArray>(inputOrientationsArrayPath);

  const usize inputComponentCount = inputOrientationsArray.getNumberOfComponents();

  using OrientationConverterType = ebsdlib::OrientationConverter<EbsdDataArray<float32>, float32>;
  auto representationNames = OrientationConverterType::GetOrientationTypeStrings<std::vector<std::string>>();
  auto representationElementCount = OrientationConverterType::GetComponentCounts<std::vector<usize>>();
  if(inputComponentCount != representationElementCount[static_cast<usize>(inputRepType)])
  {
    std::stringstream message;
    message << "Number of components for input array is not correct for input representation type. " << representationNames[static_cast<usize>(inputRepType)] << " should have "
            << representationElementCount[static_cast<usize>(inputRepType)] << " components but the selected input array has " << inputComponentCount;
    return {.output_actions = MakeErrorResult<OutputActions>(-1003, message.str())};
  }

  if(convertToFundamentalZone)
  {
    const auto& phaseData = dataStructure.getDataRefAs<Int32ArrayType>(cellPhasesArrayPath);
    const auto phaseDataCount = phaseData.getNumberOfTuples();
    const auto inputOrientationsArrayCount = inputOrientationsArray.getNumberOfTuples();
    if(phaseDataCount.has_value() && inputOrientationsArrayCount.has_value() && phaseDataCount->value != inputOrientationsArrayCount->value)
    {
      return {.output_actions = MakeErrorResult<OutputActions>(
                  -49001, fmt::format("Orientation and Phase Arrays must have the same number of tuples. '{} != {}'", inputOrientationsArrayCount->value, phaseDataCount->value))};
    }
  }

  auto vertexCount = ResolveTupleCount(inputOrientationsArray.getNumberOfTuples(), inputOrientationsArray.getName());
  if(vertexCount.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(vertexCount))};
  }
  // Create the Vertex Geometry
  {
    auto createVertexGeometryAction =
        std::make_unique<CreateVertexGeometryAction>(outputVertexGeometryPath, vertexCount.value(), outputVertexAttrMatrixName, outputSharedVertexListName, IGeometry::LengthUnit::Unspecified);
    resultOutputActions.value().appendAction(std::move(createVertexGeometryAction));
  }
  DataPath vertexAttrMatrixPath = outputVertexGeometryPath.createChildPath(outputVertexAttrMatrixName);
  for(const auto& sourceDataPath : sourceDataPaths)
  {
    const auto& sourceDataArray = dataStructure.getDataRefAs<IDataArray>(sourceDataPath);
    DataType type = sourceDataArray.getDataType();
    DataPath destinationDataPath = vertexAttrMatrixPath.createChildPath(sourceDataArray.getName());
    auto numTuples = sourceDataArray.getNumberOfTuples();
    auto components = sourceDataArray.getComponentShape();
    if(numTuples.has_value() && numTuples->value != vertexCount.value())
    {
      return {.output_actions =
                  MakeErrorResult<OutputActions>(-1004, fmt::format("Array at path {} only has {} tuples, but it MUST have {} tuples to be copied into output vertex attribute matrix at path {}!",
                                                                    sourceDataPath.toString(), numTuples->value, vertexCount.value(), vertexAttrMatrixPath.toString()))};
    }

    // We are using the CreateArrayAction here instead of the CopyArrayAction because the
    // CopyArrayAction will have the destination DataArray have the same tuple shape
    // as the source array, but in this case we don't want that. So we use the CreateArrayAction
    // instead and manually update the tuple shape later one.
    auto action = std::make_unique<CreateArrayAction>(type, TupleShapeType({vertexCount.value()}), components, destinationDataPath);
    resultOutputActions.value().appendAction(std::move(action));
  }

  // Return both the resultOutputActions and the preflightUpdatedValues via std::move()
  return {.output_actions = std::move(resultOutputActions)};
}

//------------------------------------------------------------------------------
Result<> ConvertOrientationsToVertexGeometryFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                                const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ConvertOrientationsToVertexGeometryInputValues inputValues;

  inputValues.input_orientation_type = static_cast<ebsdlib::orientations::Type>(filterArgs.value<ChoicesParameter::ValueType>(k_InputType_Key));
  inputValues.input_orientation_array_path = filterArgs.value<ArraySelectionParameter::ValueType>(k_InputOrientationArrayPath_Key);
  inputValues.data_path_copy_sources = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_CopyVertexPaths_Key);
  inputValues.convert_to_fundamental_zone = filterArgs.value<BoolParameter::ValueType>(k_ConvertToFundamentalZone_Key);
  inputValues.cell_phases_array_path = filterArgs.value<ArraySelectionParameter::ValueType>(k_CellPhasesArrayPath_Key);
  inputValues.crystal_structures_array_path = filterArgs.value<ArraySelectionParameter::ValueType>(k_CrystalStructuresArrayPath_Key);
  inputValues.output_vertex_geometry_path = filterArgs.value<DataGroupCreationParameter::ValueType>(k_VertexGeometryPath_Key);
  inputValues.output_vertex_attr_matrix_name = filterArgs.value<DataObjectNameParameter::ValueType>(k_VertexAttrMatrixName_Key);
  inputValues.output_shared_vertex_list_name = filterArgs.value<DataObjectNameParameter::ValueType>(k_SharedVertexListName_Key);

  return ConvertOrientationsToVertexGeometry(dataStructure, messageHandler, shouldCancel, &inputValues)();
}
} // namespace nx::core
