#include "ReadAngDataFilter.hpp"

#include "Algorithms/EbsdStepMetadata.hpp"
#include "simplnx/Utilities/ImageIO/ReaderGeometryOverrides.hpp"

#include "OrientationAnalysis/Filters/Algorithms/ReadAngData.hpp"
#include "OrientationAnalysis/utilities/EbsdReaderUtilities.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateAttributeMatrixAction.hpp"
#include "simplnx/Filter/Actions/CreateDataGroupAction.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Filter/Actions/CreateStringArrayAction.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <EbsdLib/IO/TSL/AngFields.h>
#include <EbsdLib/IO/TSL/AngPhase.h>
#include <EbsdLib/IO/TSL/AngReader.h>
#include <EbsdLib/LaueOps/LaueOps.h>

#include <algorithm>
#include <filesystem>

namespace fs = std::filesystem;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ReadAngDataFilter::name() const
{
  return FilterTraits<ReadAngDataFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ReadAngDataFilter::className() const
{
  return FilterTraits<ReadAngDataFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ReadAngDataFilter::uuid() const
{
  return FilterTraits<ReadAngDataFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ReadAngDataFilter::humanName() const
{
  return "Read EDAX EBSD Data (.ang)";
}

//------------------------------------------------------------------------------
std::vector<std::string> ReadAngDataFilter::defaultTags() const
{
  return {className(), "IO", "Input", "Read", "Import", "EDAX", "ANG", "EBSD"};
}

//------------------------------------------------------------------------------
Parameters ReadAngDataFilter::parameters() const
{
  Parameters params;
  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<FileSystemPathParameter>(k_InputFile_Key, "Input File", "The input .ang file path", fs::path("input.ang"), FileSystemPathParameter::ExtensionsType{".ang"},
                                                          FileSystemPathParameter::PathType::InputFile));
  params.insertSeparator(Parameters::Separator{"Geometry Metadata Overrides"});
  image_io::InsertGeometryOverrideParameters(params);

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
IFilter::VersionType ReadAngDataFilter::parametersVersion() const
{
  // Version 2: Added Set Origin and Set Spacing.
  return 2;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ReadAngDataFilter::clone() const
{
  return std::make_unique<ReadAngDataFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ReadAngDataFilter::preflightImpl(const DataStructure& /*dataStructure*/, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                          const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pInputFileValue = filterArgs.value<FileSystemPathParameter::ValueType>(k_InputFile_Key);
  auto pImageGeometryPath = filterArgs.value<DataPath>(k_CreatedImageGeometryPath_Key);
  auto pCellAttributeMatrixNameValue = filterArgs.value<std::string>(k_CellAttributeMatrixName_Key);
  auto pCellEnsembleAttributeMatrixNameValue = filterArgs.value<std::string>(k_CellEnsembleAttributeMatrixName_Key);

  PreflightResult preflightResult;
  std::vector<PreflightValue> preflightUpdatedValues;

  ebsdlib::AngReader reader;
  const auto xStep = ebsd_step_metadata::Observe<ebsdlib::AngHeaderEntry<float32>>(reader, ebsdlib::Ang::XStep);
  const auto yStep = ebsd_step_metadata::Observe<ebsdlib::AngHeaderEntry<float32>>(reader, ebsdlib::Ang::YStep);
  reader.setFileName(pInputFileValue.string());
  int32_t err = reader.readHeaderOnly();
  if(err < 0)
  {
    return {.output_actions = MakeErrorResult<OutputActions>(reader.getErrorCode(), reader.getErrorMessage())};
  }
  if(reader.getGrid().empty())
  {
    return {.output_actions = MakeErrorResult<OutputActions>(-19501, fmt::format("Input file '{}' is missing the GRID header key.", pInputFileValue.string()))};
  }

  if(auto headerResult = ebsd_reader_utilities::ValidateHeaderGrid(reader, false); headerResult.invalid())
  {
    return MakePreflightErrorResult(headerResult.errors().front().code, headerResult.errors().front().message);
  }

  CreateImageGeometryAction::DimensionType imageGeomDims = {static_cast<size_t>(reader.getXDimension()), static_cast<size_t>(reader.getYDimension()), static_cast<size_t>(1)};
  TupleShapeType tupleDims({imageGeomDims[2], imageGeomDims[1], imageGeomDims[0]});

  CreateImageGeometryAction::SpacingType spacing = {xStep->storedOr(0.0F), yStep->storedOr(0.0F), 1.0F};
  CreateImageGeometryAction::OriginType origin = {0.0F, 0.0F, 0.0F};
  if(auto geometryResult = image_io::GeometryOverrides::FromArguments(filterArgs).apply(pInputFileValue, origin, spacing); geometryResult.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(geometryResult))};
  }

  ebsd_reader_utilities::GeneratePreflightScanInformation<ebsdlib::AngReader>(reader, preflightUpdatedValues, FloatVec3Type(spacing));
  if(auto phaseResult = ebsd_reader_utilities::GeneratePreflightPhaseInformation<ebsdlib::AngReader>(reader, preflightUpdatedValues); phaseResult.invalid())
  {
    return MakePreflightErrorResult(phaseResult.errors().front().code, phaseResult.errors().front().message);
  }

  // Define a custom class that generates the changes to the DataStructure.
  auto createImageGeometryAction = std::make_unique<CreateImageGeometryAction>(pImageGeometryPath, CreateImageGeometryAction::DimensionType({imageGeomDims[0], imageGeomDims[1], imageGeomDims[2]}),
                                                                               origin, spacing, pCellAttributeMatrixNameValue, IGeometry::LengthUnit::Micrometer);

  // Assign the createImageGeometryAction to the Result<OutputActions>::actions vector via a push_back
  nx::core::Result<OutputActions> resultOutputActions;
  resultOutputActions.value().appendAction(std::move(createImageGeometryAction));

  DataPath cellAttributeMatrixPath = pImageGeometryPath.createChildPath(pCellAttributeMatrixNameValue);

  ebsdlib::AngFields angFeatures;
  auto names = angFeatures.getFilterFeatures<std::vector<std::string>>();
  std::vector<size_t> cDims = {1ULL};

  for(const auto& name : names)
  {
    if(reader.getPointerType(name) == ebsdlib::NumericTypes::Type::Int32)
    {
      DataPath dataArrayPath = cellAttributeMatrixPath.createChildPath(name);
      auto action = std::make_unique<CreateArrayAction>(nx::core::DataType::int32, tupleDims, cDims, dataArrayPath);
      resultOutputActions.value().appendAction(std::move(action));
    }
    else if(reader.getPointerType(name) == ebsdlib::NumericTypes::Type::Float)
    {
      DataPath dataArrayPath = cellAttributeMatrixPath.createChildPath(name);
      auto action = std::make_unique<CreateArrayAction>(nx::core::DataType::float32, tupleDims, cDims, dataArrayPath);
      resultOutputActions.value().appendAction(std::move(action));
    }
  }

  // Create the Cell Phases Array
  {
    cDims[0] = 1;
    DataPath dataArrayPath = cellAttributeMatrixPath.createChildPath(ebsdlib::AngFile::Phases);
    auto action = std::make_unique<CreateArrayAction>(nx::core::DataType::int32, tupleDims, cDims, dataArrayPath);
    resultOutputActions.value().appendAction(std::move(action));
  }

  // Create the Cell Euler Angles Array
  {
    cDims[0] = 3;
    DataPath dataArrayPath = cellAttributeMatrixPath.createChildPath(ebsdlib::AngFile::EulerAngles);
    auto action = std::make_unique<CreateArrayAction>(nx::core::DataType::float32, tupleDims, cDims, dataArrayPath);
    resultOutputActions.value().appendAction(std::move(action));
  }

  // Slot 0 is reserved for the invalid phase.
  // Size ensemble arrays from the largest phase index because phase indices can have gaps.
  std::vector<std::shared_ptr<ebsdlib::AngPhase>> angPhases = reader.getPhaseVector();
  size_t maxPhaseIndex = 0;
  for(const std::shared_ptr<ebsdlib::AngPhase>& angPhase : angPhases)
  {
    maxPhaseIndex = std::max(maxPhaseIndex, static_cast<size_t>(std::max(angPhase->getPhaseIndex(), 0)));
  }
  tupleDims = TupleShapeType({std::max(maxPhaseIndex, angPhases.size()) + 1});
  DataPath ensembleAttributeMatrixPath = pImageGeometryPath.createChildPath(pCellEnsembleAttributeMatrixNameValue);
  {
    auto createAttributeMatrixAction = std::make_unique<CreateAttributeMatrixAction>(ensembleAttributeMatrixPath, tupleDims);
    resultOutputActions.value().appendAction(std::move(createAttributeMatrixAction));
  }

  // Create the Crystal Structures Array
  {
    cDims[0] = 1;
    DataPath dataArrayPath = ensembleAttributeMatrixPath.createChildPath(ebsdlib::AngFile::CrystalStructures);
    auto action = std::make_unique<CreateArrayAction>(nx::core::DataType::uint32, tupleDims, cDims, dataArrayPath);
    resultOutputActions.value().appendAction(std::move(action));
  }
  // Create the Lattice Constants Array
  {
    cDims[0] = 6;
    DataPath dataArrayPath = ensembleAttributeMatrixPath.createChildPath(ebsdlib::AngFile::LatticeConstants);
    auto action = std::make_unique<CreateArrayAction>(nx::core::DataType::float32, tupleDims, cDims, dataArrayPath);
    resultOutputActions.value().appendAction(std::move(action));
  }
  // Create the Material Names Array
  {
    DataPath dataArrayPath = ensembleAttributeMatrixPath.createChildPath(ebsdlib::AngFile::MaterialName);
    auto action = std::make_unique<CreateStringArrayAction>(tupleDims, dataArrayPath);
    resultOutputActions.value().appendAction(std::move(action));
  }

  if(reader.getGrid() == "HexGrid")
  {
    return {.output_actions = MakeErrorResult<OutputActions>(-19500, "Ang file has HexGrid. AngReader ONLY knows how to read SquareGrid"), .output_values = std::move(preflightUpdatedValues)};
  }

  // Return both the resultOutputActions and the preflightUpdatedValues via std::move()
  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ReadAngDataFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                        const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ReadAngDataInputValues inputValues;
  inputValues.spacing_override = image_io::GeometryOverrides::FromArguments(filterArgs).spacing;

  inputValues.input_file = filterArgs.value<FileSystemPathParameter::ValueType>(k_InputFile_Key);
  inputValues.data_container_name = filterArgs.value<DataPath>(k_CreatedImageGeometryPath_Key);
  inputValues.cell_attribute_matrix_name = filterArgs.value<std::string>(k_CellAttributeMatrixName_Key);
  inputValues.cell_ensemble_attribute_matrix_name = filterArgs.value<std::string>(k_CellEnsembleAttributeMatrixName_Key);

  ReadAngData readAngData(dataStructure, messageHandler, shouldCancel, &inputValues);
  return readAngData();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_InputFileKey = "InputFile";
constexpr StringLiteralType k_DataContainerNameKey = "DataContainerName";
constexpr StringLiteralType k_CellAttributeMatrixNameKey = "CellAttributeMatrixName";
constexpr StringLiteralType k_CellEnsembleAttributeMatrixNameKey = "CellEnsembleAttributeMatrixName";
} // namespace simpl
} // namespace

Result<Arguments> ReadAngDataFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ReadAngDataFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::InputFileFilterParameterConverter>(args, json, simpl::k_InputFileKey, k_InputFile_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DCPathBuilderFilterParameterConverter>(args, json, simpl::k_DataContainerNameKey, k_CreatedImageGeometryPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_CellAttributeMatrixNameKey, k_CellAttributeMatrixName_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_CellEnsembleAttributeMatrixNameKey, k_CellEnsembleAttributeMatrixName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
