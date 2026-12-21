#include "ReadGrainMapper3DFilter.hpp"

#include "OrientationAnalysis/Filters/Algorithms/ReadGrainMapper3D.hpp"
#include "OrientationAnalysis/utilities/EbsdReaderUtilities.hpp"
#include "OrientationAnalysis/utilities/GrainMapper3DUtilities.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateAttributeMatrixAction.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Filter/Actions/CreateStringArrayAction.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"

#include <EbsdLib/LaueOps/LaueOps.h>

#include <filesystem>

namespace fs = std::filesystem;

using namespace nx::core;
using namespace grain_mapper_3d_utilities;

namespace
{

} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ReadGrainMapper3DFilter::name() const
{
  return FilterTraits<ReadGrainMapper3DFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ReadGrainMapper3DFilter::className() const
{
  return FilterTraits<ReadGrainMapper3DFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ReadGrainMapper3DFilter::uuid() const
{
  return FilterTraits<ReadGrainMapper3DFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ReadGrainMapper3DFilter::humanName() const
{
  return "Read GrainMapper3D File";
}

//------------------------------------------------------------------------------
std::vector<std::string> ReadGrainMapper3DFilter::defaultTags() const
{
  return {className(), "Reader", "XNovo", "GrainMapper", "HDF5"};
}

//------------------------------------------------------------------------------
Parameters ReadGrainMapper3DFilter::parameters() const
{
  Parameters params;
  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});

  params.insert(std::make_unique<FileSystemPathParameter>(k_InputFile_Key, "Input File", "The input .hdf5 file path", fs::path("input.h5"), FileSystemPathParameter::ExtensionsType{".h5"},
                                                          FileSystemPathParameter::PathType::InputFile));

  params.insert(
      std::make_unique<BoolParameter>(k_ConvertPhaseToInt32_Key, "Create Compatible Phase Data", "Native Phases data value is uint8. Convert to Int32 for better filter compatibility", true));
  params.insert(std::make_unique<BoolParameter>(k_ConvertOrientationData_Key, "Create Compatible Orientation Data",
                                                "Orientation data such as Quaternions and Rodrigues vectors will be converted to be DREAM3D-NX compatible", true));
  params.insert(std::make_unique<BoolParameter>(k_ConvertIPFColorData_Key, "Create Compatible IPFColor Data", "If the IPF Color data is float32, it will be converted to uint8", true));

  params.insertSeparator(Parameters::Separator{"LabDCT Data"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_ReadLabDCT_Key, "Read LabDCT Data", "Read the LabDCT Data", true));
  params.insert(std::make_unique<DataGroupCreationParameter>(k_CreatedDCTImageGeometryPath_Key, "Image Geometry", "The path to the created Image Geometry", DataPath({"LabDCT"})));
  params.insert(std::make_unique<DataObjectNameParameter>(k_CellAttributeMatrixName_Key, "Cell Attribute Matrix", "The name of the cell data attribute matrix for the created Image Geometry",
                                                          ImageGeom::k_CellAttributeMatrixName));
  params.insert(std::make_unique<DataObjectNameParameter>(k_CellEnsembleAttributeMatrixName_Key, "Ensemble Attribute Matrix", "The Attribute Matrix where the phase information is stored.",
                                                          "Cell Ensemble Data"));

  params.insertSeparator(Parameters::Separator{"AbsorptionCT Data"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_ReadAbsorptionCT_Key, "Read AbsorptionCT Data", "Read the AbsorptionCT data", true));
  params.insert(std::make_unique<DataGroupCreationParameter>(k_CreatedAbsorptionGeometryPath_Key, "Image Geometry", "The path to the created Image Geometry", DataPath({"AbsorptionCT"})));
  params.insert(std::make_unique<DataObjectNameParameter>(k_CellAbsorptionAttributeMatrixName_Key, "Cell Attribute Matrix", "The name of the cell data attribute matrix for the created Image Geometry",
                                                          ImageGeom::k_CellAttributeMatrixName));

  // Associate the Linkable Parameter(s) to the children parameters that they control
  params.linkParameters(k_ReadLabDCT_Key, k_CreatedDCTImageGeometryPath_Key, true);
  params.linkParameters(k_ReadLabDCT_Key, k_CellAttributeMatrixName_Key, true);
  params.linkParameters(k_ReadLabDCT_Key, k_CellEnsembleAttributeMatrixName_Key, true);

  params.linkParameters(k_ReadAbsorptionCT_Key, k_CreatedAbsorptionGeometryPath_Key, true);
  params.linkParameters(k_ReadAbsorptionCT_Key, k_CellAbsorptionAttributeMatrixName_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ReadGrainMapper3DFilter::clone() const
{
  return std::make_unique<ReadGrainMapper3DFilter>();
}

//------------------------------------------------------------------------------
IFilter::VersionType ReadGrainMapper3DFilter::parametersVersion() const
{
  // Version 1: initial filter
  // Version 2: Added k_ConvertIPFColorData_Key with a default of true
  return 2;
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ReadGrainMapper3DFilter::preflightImpl(const DataStructure& /*dataStructure*/, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pInputFileValue = filterArgs.value<FileSystemPathParameter::ValueType>(k_InputFile_Key);
  auto pConvertPhaseData = filterArgs.value<bool>(k_ConvertPhaseToInt32_Key);
  auto pConvertOrientationData = filterArgs.value<bool>(k_ConvertOrientationData_Key);
  auto pConvertIPFColorData = filterArgs.value<bool>(k_ConvertIPFColorData_Key);

  auto pReadLabDCT = filterArgs.value<bool>(k_ReadLabDCT_Key);
  auto pLabDCTImageGeometryPath = filterArgs.value<DataPath>(k_CreatedDCTImageGeometryPath_Key);
  auto pLabDCTCellAttributeMatrixNameValue = filterArgs.value<std::string>(k_CellAttributeMatrixName_Key);
  auto pCellEnsembleAttributeMatrixNameValue = filterArgs.value<std::string>(k_CellEnsembleAttributeMatrixName_Key);

  auto pReadAbsorptionCT = filterArgs.value<bool>(k_ReadAbsorptionCT_Key);
  auto pAbsorptionCTImageGeometryPath = filterArgs.value<DataPath>(k_CreatedAbsorptionGeometryPath_Key);
  auto pAbsorptionCTCellAttributeMatrixNameValue = filterArgs.value<std::string>(k_CellAbsorptionAttributeMatrixName_Key);

  PreflightResult preflightResult;
  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  GrainMapperReader reader(pInputFileValue.string(), pReadLabDCT, pReadAbsorptionCT);
  Result<> result = reader.readHeaderOnly();
  if(result.invalid())
  {
    auto badResult = MakePreflightErrorResult(result.errors().front().code, result.errors().front().message);
    return badResult;
  }

  result = ValidateSpaceGroups(reader.getPhaseVector(), pInputFileValue.string());
  if(result.invalid())
  {
    return MakePreflightErrorResult(result.errors().front().code, result.errors().front().message);
  }

  if(!pReadLabDCT && !pReadAbsorptionCT)
  {
    resultOutputActions.warnings().push_back({-65432, "WARNING: No data is being read by this filter because both Read DCT and Read Absorption are both FALSE."});
  }

  // **************************************************************************
  // LAB DCT DATA SECTION
  if(pReadLabDCT)
  {
    // create the DCT Image Geometry and it's attribute matrices
    const std::vector<usize> dims = reader.getLabDCTDimensions();
    {
      CreateImageGeometryAction::SpacingType spacing = reader.getLabDCTSpacing();
      std::vector<float> origin = reader.getLabDCTOrigin();

      auto createDataGroupAction = std::make_unique<CreateImageGeometryAction>(pLabDCTImageGeometryPath, dims, origin, spacing, pLabDCTCellAttributeMatrixNameValue, IGeometry::LengthUnit::Millimeter);
      resultOutputActions.value().appendAction(std::move(createDataGroupAction));
    }

    // Reverse the DCT Image Dimensions
    auto tupleDimsResult = TupleShapeType::Create({dims[2], dims[1], dims[0]}, pLabDCTImageGeometryPath.toString());
    if(tupleDimsResult.invalid())
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(tupleDimsResult))};
    }
    const auto& tupleDims = tupleDimsResult.value();

    // Get the available Data sets
    DataPath cellAMPath = pLabDCTImageGeometryPath.createChildPath(pLabDCTCellAttributeMatrixNameValue);

    auto nameToDataTypeMap = reader.getNameToDataTypeMap();
    auto nameToCompDimMap = GrainMapperReader::GetNameToCompDimMap();
    auto availableDataSets = reader.getDctDatasetNames();
    for(const auto& dataSetName : availableDataSets)
    {
      const auto dataTypeIter = nameToDataTypeMap.find(dataSetName);
      if(pConvertPhaseData && dataSetName == grain_mapper_3d_utilities::constants::k_PhaseIdName)
      {
        resultOutputActions.value().appendAction(
            std::make_unique<CreateArrayAction>(DataType::int32, tupleDims, std::vector<usize>{nameToCompDimMap[dataSetName]}, cellAMPath.createChildPath(dataSetName)));
      }
      else if(pConvertOrientationData && dataSetName == grain_mapper_3d_utilities::constants::k_RodriguesName)
      {
        resultOutputActions.value().appendAction(std::make_unique<CreateArrayAction>(nameToDataTypeMap[dataSetName], tupleDims, std::vector<usize>{4}, cellAMPath.createChildPath(dataSetName)));
      }
      else if(pConvertIPFColorData && IsIpfColorDataset(dataSetName) && dataTypeIter != nameToDataTypeMap.end() && dataTypeIter->second == DataType::float32)
      {
        resultOutputActions.value().appendAction(
            std::make_unique<CreateArrayAction>(DataType::uint8, tupleDims, std::vector<usize>{nameToCompDimMap[dataSetName]}, cellAMPath.createChildPath(dataSetName)));
      }
      else
      {
        resultOutputActions.value().appendAction(
            std::make_unique<CreateArrayAction>(nameToDataTypeMap[dataSetName], tupleDims, std::vector<usize>{nameToCompDimMap[dataSetName]}, cellAMPath.createChildPath(dataSetName)));
      }
    }

    // read the DCT phase information
    DataPath cellEnsembleAMPath = pLabDCTImageGeometryPath.createChildPath(pCellEnsembleAttributeMatrixNameValue);

    ebsd_reader_utilities::GeneratePreflightScanInformation<GrainMapperReader>(reader, preflightUpdatedValues);
    if(auto phaseResult = ebsd_reader_utilities::GeneratePreflightPhaseInformation<GrainMapperReader>(reader, preflightUpdatedValues); phaseResult.invalid())
    {
      return MakePreflightErrorResult(phaseResult.errors().front().code, phaseResult.errors().front().message);
    }

    auto phases = reader.getPhaseVector();
    const TupleShapeType ensembleTupleDims({phases.size() + 1});
    {
      auto createAttributeMatrixAction = std::make_unique<CreateAttributeMatrixAction>(cellEnsembleAMPath, ensembleTupleDims);
      resultOutputActions.value().appendAction(std::move(createAttributeMatrixAction));
    }

    // create the cell ensemble arrays
    {
      auto createArrayAction =
          std::make_unique<CreateArrayAction>(DataType::uint32, ensembleTupleDims, std::vector<usize>{1}, cellEnsembleAMPath.createChildPath(gm_3d_constants::k_CrystalStructures));
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
    {
      auto createArrayAction =
          std::make_unique<CreateArrayAction>(DataType::float32, ensembleTupleDims, std::vector<usize>{6}, cellEnsembleAMPath.createChildPath(gm_3d_constants::k_LatticeConstants));
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
    {
      auto createArrayAction = std::make_unique<CreateStringArrayAction>(ensembleTupleDims, cellEnsembleAMPath.createChildPath(gm_3d_constants::k_MaterialName));
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
    {
      auto createArrayAction = std::make_unique<CreateStringArrayAction>(ensembleTupleDims, cellEnsembleAMPath.createChildPath(gm_3d_constants::k_UniversalHermannMauguin));
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
  }

  // **************************************************************************
  // ABSORPTION DCT DATA SECTION
  if(pReadAbsorptionCT)
  {
    // create the ABSORPTION Image Geometry and it's attribute matrices
    const std::vector<usize> dims = reader.getAbsorptionCTDimensions();
    {
      CreateImageGeometryAction::SpacingType spacing = reader.getAbsorptionCTSpacing();
      std::vector<float> origin = reader.getAbsorptionCTOrigin();

      auto createDataGroupAction =
          std::make_unique<CreateImageGeometryAction>(pAbsorptionCTImageGeometryPath, dims, origin, spacing, pAbsorptionCTCellAttributeMatrixNameValue, IGeometry::LengthUnit::Millimeter);
      resultOutputActions.value().appendAction(std::move(createDataGroupAction));
    }

    // Reverse the ABSORPTION Image Dimensions
    auto tupleDimsResult = TupleShapeType::Create({dims[2], dims[1], dims[0]}, pAbsorptionCTImageGeometryPath.toString());
    if(tupleDimsResult.invalid())
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(tupleDimsResult))};
    }
    const auto& tupleDims = tupleDimsResult.value();
    // Create the 'Data' data array
    resultOutputActions.value().appendAction(std::make_unique<CreateArrayAction>(
        DataType::uint16, tupleDims, std::vector<usize>{1ULL},
        pAbsorptionCTImageGeometryPath.createChildPath(pAbsorptionCTCellAttributeMatrixNameValue).createChildPath(grain_mapper_3d_utilities::constants::k_DataGroupName)));
  }

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ReadGrainMapper3DFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                              const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ReadGrainMapper3DInputValues inputValues;

  inputValues.input_file = filterArgs.value<FileSystemPathParameter::ValueType>(k_InputFile_Key);

  inputValues.read_dct_data = filterArgs.value<bool>(k_ReadLabDCT_Key);
  inputValues.dct_image_geometry_path = filterArgs.value<DataPath>(k_CreatedDCTImageGeometryPath_Key);
  inputValues.dct_cell_attribute_matrix_name = filterArgs.value<std::string>(k_CellAttributeMatrixName_Key);
  inputValues.dct_cell_ensemble_attribute_matrix_name = filterArgs.value<std::string>(k_CellEnsembleAttributeMatrixName_Key);
  inputValues.convert_phase_data = filterArgs.value<bool>(k_ConvertPhaseToInt32_Key);
  inputValues.convert_orientation_data = filterArgs.value<bool>(k_ConvertOrientationData_Key);
  inputValues.convert_ipf_colors = filterArgs.value<bool>(k_ConvertIPFColorData_Key);

  inputValues.read_absorption_data = filterArgs.value<bool>(k_ReadAbsorptionCT_Key);
  inputValues.absorption_image_geometry_path = filterArgs.value<DataPath>(k_CreatedAbsorptionGeometryPath_Key);
  inputValues.absorption_cell_attribute_matrix_name = filterArgs.value<std::string>(k_CellAbsorptionAttributeMatrixName_Key);

  return ReadGrainMapper3D(dataStructure, messageHandler, shouldCancel, &inputValues)();
}
} // namespace nx::core
