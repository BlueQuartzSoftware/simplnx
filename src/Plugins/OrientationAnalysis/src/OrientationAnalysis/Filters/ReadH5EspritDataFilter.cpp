#include "ReadH5EspritDataFilter.hpp"

#include "OrientationAnalysis/Filters/Algorithms/ReadH5EspritData.hpp"
#include "OrientationAnalysis/Parameters/OEMEbsdScanSelectionParameter.h"
#include "OrientationAnalysis/utilities/EbsdReaderUtilities.hpp"
#include "OrientationAnalysis/utilities/SIMPLConversion.hpp"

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
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"

#include <EbsdLib/IO/BrukerNano/EspritConstants.h>
#include <EbsdLib/IO/BrukerNano/EspritPhase.h>
#include <EbsdLib/IO/BrukerNano/H5EspritFields.h>
#include <EbsdLib/IO/BrukerNano/H5EspritReader.h>
#include <EbsdLib/IO/TSL/AngFields.h>
#include <EbsdLib/LaueOps/LaueOps.h>

#include <filesystem>

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ReadH5EspritDataFilter::name() const
{
  return FilterTraits<ReadH5EspritDataFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ReadH5EspritDataFilter::className() const
{
  return FilterTraits<ReadH5EspritDataFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ReadH5EspritDataFilter::uuid() const
{
  return FilterTraits<ReadH5EspritDataFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ReadH5EspritDataFilter::humanName() const
{
  return "Read Bruker Nano Esprit Data (.h5)";
}

//------------------------------------------------------------------------------
std::vector<std::string> ReadH5EspritDataFilter::defaultTags() const
{
  return {className(), "IO", "Input", "Read", "Import"};
}

//------------------------------------------------------------------------------
Parameters ReadH5EspritDataFilter::parameters() const
{
  Parameters params;
  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<OEMEbsdScanSelectionParameter>(k_SelectedScanNames_Key, "Scan Names", "The name of the scan(s) in the .h5 file. Esprit can store multiple scans in a single file",
                                                                OEMEbsdScanSelectionParameter::ValueType{},
                                                                /* OEMEbsdScanSelectionParameter::AllowedManufacturers{ebsdlib::OEM::Bruker, ebsdlib::OEM::DREAM3D},*/
                                                                OEMEbsdScanSelectionParameter::EbsdReaderType::Esprit, OEMEbsdScanSelectionParameter::ExtensionsType{".h5", ".hdf5"}));
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_Origin_Key, "Origin", "The origin of the volume", std::vector<float32>{0.0F, 0.0F, 0.0F}, std::vector<std::string>{"x", "y", "z"}));
  params.insert(std::make_unique<Float32ParameterType>(k_ZSpacing_Key, "Z Spacing (Microns)", "The spacing in microns between each layer.", 1.0f));
  params.insert(std::make_unique<BoolParameter>(k_DegreesToRadians_Key, "Convert Euler Angles to Radians", "Whether or not to convert the euler angles to radians", true));
  params.insert(std::make_unique<BoolParameter>(k_ReadPatternData_Key, "Import Pattern Data", "Whether or not to import the pattern data", false));
  params.insertSeparator(Parameters::Separator{"Output Image Geometry"});
  params.insert(std::make_unique<DataGroupCreationParameter>(k_CreatedImageGeometryPath_Key, "Image Geometry", "The path to the created Image Geometry", DataPath({ImageGeom::k_TypeName})));
  params.insertSeparator(Parameters::Separator{"Output Cell Attribute Matrix"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_CellAttributeMatrixName_Key, "Cell Attribute Matrix", "The name of the cell data attribute matrix for the created Image Geometry",
                                                          ImageGeom::k_CellAttributeMatrixName));
  params.insertSeparator(Parameters::Separator{"Output Ensemble Attribute Matrix"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_CellEnsembleAttributeMatrixName_Key, "Ensemble Attribute Matrix", "The Attribute Matrix where the phase information is stored.",
                                                          "Cell Ensemble Data"));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ReadH5EspritDataFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ReadH5EspritDataFilter::clone() const
{
  return std::make_unique<ReadH5EspritDataFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ReadH5EspritDataFilter::preflightImpl(const DataStructure& /*dataStructure*/, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                               const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pSelectedScanNamesValue = filterArgs.value<OEMEbsdScanSelectionParameter::ValueType>(k_SelectedScanNames_Key);
  auto pZSpacingValue = filterArgs.value<float32>(k_ZSpacing_Key);
  auto pOriginValue = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_Origin_Key);
  auto pReadPatternDataValue = filterArgs.value<bool>(k_ReadPatternData_Key);
  auto pImageGeometryNameValue = filterArgs.value<DataPath>(k_CreatedImageGeometryPath_Key);
  auto pCellAttributeMatrixNameValue = filterArgs.value<std::string>(k_CellAttributeMatrixName_Key);
  auto pCellEnsembleAttributeMatrixNameValue = filterArgs.value<std::string>(k_CellEnsembleAttributeMatrixName_Key);

  DataPath cellEnsembleAMPath = pImageGeometryNameValue.createChildPath(pCellEnsembleAttributeMatrixNameValue);
  DataPath cellAMPath = pImageGeometryNameValue.createChildPath(pCellAttributeMatrixNameValue);

  PreflightResult preflightResult;
  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  if(pZSpacingValue <= 0)
  {
    return MakePreflightErrorResult(-9680, fmt::format("The Z Spacing field contains a value ({}) that is non-positive.  The Z Spacing field must be set to a positive value.", pZSpacingValue));
  }
  if(pSelectedScanNamesValue.scan_names.empty())
  {
    return MakePreflightErrorResult(-9681, "At least one scan must be chosen.  Please select a scan from the list.");
  }

  // read in the necessary info from the input h5 file
  ebsdlib::H5EspritReader::Pointer reader = ebsdlib::H5EspritReader::New();
  reader->setFileName(pSelectedScanNamesValue.input_file_path.string());
  reader->setReadPatternData(pReadPatternDataValue);
  reader->setHDF5Path(pSelectedScanNamesValue.scan_names.front());
  if(const int err = ebsd_reader_utilities::ReadOemHeader(*reader); err < 0)
  {
    return MakePreflightErrorResult(-9682, fmt::format("An error occurred while reading the header of scan '{}' in '{}'.\n  Error Code: {}\n  Message: {}", pSelectedScanNamesValue.scan_names.front(),
                                                       pSelectedScanNamesValue.input_file_path.string(), err, reader->getErrorMessage()));
  }

  if(auto headerResult = ebsd_reader_utilities::ValidateOemHeader(*reader, pReadPatternDataValue, ebsd_reader_utilities::k_EspritMissingPatternDimensions); headerResult.invalid())
  {
    return MakePreflightErrorResult(headerResult.errors().front().code, headerResult.errors().front().message);
  }

  // Later scans also write ensemble data, so every selected header must pass the same checks.
  for(const auto& scanName : pSelectedScanNamesValue.scan_names)
  {
    if(scanName == pSelectedScanNamesValue.scan_names.front())
    {
      continue;
    }
    auto scanReader = ebsdlib::H5EspritReader::New();
    scanReader->setFileName(pSelectedScanNamesValue.input_file_path.string());
    scanReader->setHDF5Path(scanName);
    scanReader->setReadPatternData(pReadPatternDataValue);
    if(const int err = ebsd_reader_utilities::ReadOemHeader(*scanReader); err < 0)
    {
      return MakePreflightErrorResult(-9682, fmt::format("An error occurred while reading the header of scan '{}' in '{}'.\n  Error Code: {}\n  Message: {}", scanName,
                                                         pSelectedScanNamesValue.input_file_path.string(), err, scanReader->getErrorMessage()));
    }
    if(auto result = ebsd_reader_utilities::ValidateOemHeader(*scanReader, pReadPatternDataValue, ebsd_reader_utilities::k_EspritMissingPatternDimensions); result.invalid())
    {
      return MakePreflightErrorResult(result.errors().front().code, result.errors().front().message);
    }
    if(auto result = ebsd_reader_utilities::ValidateOemScanCompatibility(*reader, *scanReader, pReadPatternDataValue); result.invalid())
    {
      return MakePreflightErrorResult(result.errors().front().code, result.errors().front().message);
    }
    if(pReadPatternDataValue)
    {
      if(auto result = ebsd_reader_utilities::ValidateOemPatternDataset(*scanReader); result.invalid())
      {
        return MakePreflightErrorResult(result.errors().front().code, result.errors().front().message);
      }
    }
  }

  if(pReadPatternDataValue)
  {
    if(auto result = ebsd_reader_utilities::ValidateOemPatternDataset(*reader); result.invalid())
    {
      return MakePreflightErrorResult(result.errors().front().code, result.errors().front().message);
    }
  }

  // Create the Image Geometry and its attribute matrices.
  const CreateImageGeometryAction::DimensionType dims = {static_cast<usize>(reader->getXDimension()), static_cast<usize>(reader->getYDimension()), pSelectedScanNamesValue.scan_names.size()};
  auto tupleDimsResult = TupleShapeType::Create({dims[2], dims[1], dims[0]}, cellAMPath.toString());
  if(tupleDimsResult.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(tupleDimsResult))};
  }
  const auto& tupleDims = tupleDimsResult.value();
  {
    CreateImageGeometryAction::SpacingType spacing = {static_cast<float32>(reader->getXStep()), static_cast<float32>(reader->getYStep()), pZSpacingValue};
    for(float& value : spacing)
    {
      value = (value == 0.0f ? 1.0f : value);
    }
    auto createDataGroupAction = std::make_unique<CreateImageGeometryAction>(pImageGeometryNameValue, dims, pOriginValue, spacing, pCellAttributeMatrixNameValue, IGeometry::LengthUnit::Micrometer);
    resultOutputActions.value().appendAction(std::move(createDataGroupAction));
  }

  ebsd_reader_utilities::GeneratePreflightScanInformation<ebsdlib::H5EspritReader>(*reader, preflightUpdatedValues);
  if(auto phaseResult = ebsd_reader_utilities::GeneratePreflightPhaseInformation<ebsdlib::H5EspritReader>(*reader, preflightUpdatedValues); phaseResult.invalid())
  {
    return MakePreflightErrorResult(phaseResult.errors().front().code, phaseResult.errors().front().message);
  }

  const auto phases = reader->getPhaseVector();
  const TupleShapeType ensembleTupleDims({phases.size() + 1});
  {
    auto createAttributeMatrixAction = std::make_unique<CreateAttributeMatrixAction>(cellEnsembleAMPath, ensembleTupleDims);
    resultOutputActions.value().appendAction(std::move(createAttributeMatrixAction));
  }

  // create the cell ensemble arrays : these arrays are purposely created using the AngFile constant names to match the corresponding Oim import filter!
  {
    auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::uint32, ensembleTupleDims, std::vector<usize>{1}, cellEnsembleAMPath.createChildPath(ebsdlib::AngFile::CrystalStructures));
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }
  {
    auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::float32, ensembleTupleDims, std::vector<usize>{6}, cellEnsembleAMPath.createChildPath(ebsdlib::AngFile::LatticeConstants));
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }
  {
    auto createArrayAction = std::make_unique<CreateStringArrayAction>(ensembleTupleDims, cellEnsembleAMPath.createChildPath(ebsdlib::AngFile::MaterialName));
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }

  // create the cell data arrays
  ebsdlib::H5EspritFields espritFeatures;
  const auto names = espritFeatures.getFilterFeatures<std::vector<std::string>>();
  for(const auto& name : names)
  {
    if(name == ebsdlib::H5Esprit::phi1 || name == ebsdlib::H5Esprit::PHI || name == ebsdlib::H5Esprit::phi2)
    {
      continue;
    }

    if(reader->getPointerType(name) == ebsdlib::NumericTypes::Type::Int32)
    {
      auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::int32, tupleDims, std::vector<usize>{1}, cellAMPath.createChildPath(name));
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
    else if(reader->getPointerType(name) == ebsdlib::NumericTypes::Type::Float)
    {
      auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::float32, tupleDims, std::vector<usize>{1}, cellAMPath.createChildPath(name));
      resultOutputActions.value().appendAction(std::move(createArrayAction));
    }
  }
  {
    auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::float32, tupleDims, std::vector<usize>{3}, cellAMPath.createChildPath(ebsdlib::Esprit::EulerAngles));
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }
  if(pReadPatternDataValue)
  {
    std::array<int32, 2> patternDims = {{0, 0}};
    reader->getPatternDims(patternDims);
    auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::uint8, tupleDims, std::vector<usize>{static_cast<usize>(patternDims[0]), static_cast<usize>(patternDims[1])},
                                                                 cellAMPath.createChildPath(ebsdlib::H5Esprit::RawPatterns));
    resultOutputActions.value().appendAction(std::move(createArrayAction));
  }

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ReadH5EspritDataFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                             const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ReadH5DataInputValues inputValues;
  ReadH5EspritDataInputValues espritInputValues{};

  inputValues.selected_scan_names = filterArgs.value<OEMEbsdScanSelectionParameter::ValueType>(k_SelectedScanNames_Key);
  inputValues.read_pattern_data = filterArgs.value<bool>(k_ReadPatternData_Key);
  inputValues.image_geometry_path = filterArgs.value<DataPath>(k_CreatedImageGeometryPath_Key);
  inputValues.cell_ensemble_attribute_matrix_path = inputValues.image_geometry_path.createChildPath(filterArgs.value<std::string>(k_CellEnsembleAttributeMatrixName_Key));
  inputValues.cell_attribute_matrix_path = inputValues.image_geometry_path.createChildPath(filterArgs.value<std::string>(k_CellAttributeMatrixName_Key));
  espritInputValues.degrees_to_radians = filterArgs.value<bool>(k_DegreesToRadians_Key);

  return ReadH5EspritData(dataStructure, messageHandler, shouldCancel, &inputValues, &espritInputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_InputFileKey = "InputFile";
constexpr StringLiteralType k_SelectedScanNamesKey = "SelectedScanNames";
constexpr StringLiteralType k_ZSpacingKey = "ZSpacing";
constexpr StringLiteralType k_OriginKey = "Origin";
constexpr StringLiteralType k_CombineEulerAnglesKey = "CombineEulerAngles";
constexpr StringLiteralType k_DegreesToRadiansKey = "DegreesToRadians";
constexpr StringLiteralType k_ReadPatternDataKey = "ReadPatternData";
constexpr StringLiteralType k_DataContainerNameKey = "DataContainerName";
constexpr StringLiteralType k_CellAttributeMatrixNameKey = "CellAttributeMatrixName";
constexpr StringLiteralType k_CellEnsembleAttributeMatrixNameKey = "CellEnsembleAttributeMatrixName";
} // namespace simpl
} // namespace

Result<Arguments> ReadH5EspritDataFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ReadH5EspritDataFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(
      simpl_conversion::Convert2Parameters<simpl_conversion::OEMEbsdScanSelectionFilterParameterConverter>(args, json, simpl::k_InputFileKey, simpl::k_SelectedScanNamesKey, k_SelectedScanNames_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatFilterParameterConverter<float32>>(args, json, simpl::k_ZSpacingKey, k_ZSpacing_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatVec3FilterParameterConverterType>(args, json, simpl::k_OriginKey, k_Origin_Key));
  // results.push_back(SIMPLConversion::ConvertParameter<SIMPLConversion::BooleanFilterParameterConverter>(args, json, SIMPL::k_CombineEulerAnglesKey, ));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::BooleanFilterParameterConverter>(args, json, simpl::k_DegreesToRadiansKey, k_DegreesToRadians_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::BooleanFilterParameterConverter>(args, json, simpl::k_ReadPatternDataKey, k_ReadPatternData_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DCPathBuilderFilterParameterConverter>(args, json, simpl::k_DataContainerNameKey, k_CreatedImageGeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_CellAttributeMatrixNameKey, k_CellAttributeMatrixName_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_CellEnsembleAttributeMatrixNameKey, k_CellEnsembleAttributeMatrixName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
