#include "EbsdToH5EbsdFilter.hpp"

#include "OrientationAnalysis/utilities/EbsdReaderUtilities.hpp"

#include "OrientationAnalysis/Filters/Algorithms/EbsdToH5Ebsd.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Parameters/GeneratedFileListParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <filesystem>
#include <sstream>

namespace fs = std::filesystem;

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string EbsdToH5EbsdFilter::name() const
{
  return FilterTraits<EbsdToH5EbsdFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string EbsdToH5EbsdFilter::className() const
{
  return FilterTraits<EbsdToH5EbsdFilter>::className;
}

//------------------------------------------------------------------------------
Uuid EbsdToH5EbsdFilter::uuid() const
{
  return FilterTraits<EbsdToH5EbsdFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string EbsdToH5EbsdFilter::humanName() const
{
  return "Import Orientation File(s) to H5EBSD";
}

//------------------------------------------------------------------------------
std::vector<std::string> EbsdToH5EbsdFilter::defaultTags() const
{
  return {className(), "IO", "Input", "Read", "Import", "Ebsd", "EDAX", "Oxford", "Convert"};
}

//------------------------------------------------------------------------------
Parameters EbsdToH5EbsdFilter::parameters() const
{
  Parameters params;
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<Float32ParameterType>(k_ZSpacing_Key, "Z Spacing (Microns)", "The spacing between each slice of data", 1.0F));
  params.insert(std::make_unique<ChoicesParameter>(k_StackingOrder_Key, "Stacking Order", "The order the files should be placed into the ", ebsd_to_h5_ebsd_input_constants::k_LowToHigh,
                                                   ebsd_to_h5_ebsd_input_constants::k_StackingChoices));
  params.insert(std::make_unique<ChoicesParameter>(k_ReferenceFrame_Key, "Reference Frame Options",
                                                   "The reference frame transformation. 0=EDAX(.ang), 1=Oxford(.ctf), 2=No/Unknown Transformation, 3=HEDM-IceNine",
                                                   ebsd_to_h5_ebsd_input_constants::k_Edax, ebsd_to_h5_ebsd_input_constants::k_TransformChoices));

  params.insertSeparator(Parameters::Separator{"Output File"});
  params.insert(std::make_unique<FileSystemPathParameter>(k_OutputPath_Key, "Output H5Ebsd File", "The path to the generated .h5ebsd file", fs::path(""),
                                                          FileSystemPathParameter::ExtensionsType{".h5ebsd"}, FileSystemPathParameter::PathType::OutputFile, true));

  params.insertSeparator(Parameters::Separator{"Input Data Files"});
  params.insert(std::make_unique<GeneratedFileListParameter>(k_InputFileListInfo_Key, "Input File List",
                                                             "The values that are used to generate the input file list. See GeneratedFileListParameter for more information.",
                                                             GeneratedFileListParameter::ValueType{}));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType EbsdToH5EbsdFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType EbsdToH5EbsdFilter::clone() const
{
  return std::make_unique<EbsdToH5EbsdFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult EbsdToH5EbsdFilter::preflightImpl(const DataStructure& /*dataStructure*/, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                           const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto generatedFileListInfo = filterArgs.value<GeneratedFileListParameter::ValueType>(k_InputFileListInfo_Key);
  auto referenceFrame = filterArgs.value<ChoicesParameter::ValueType>(k_ReferenceFrame_Key);

  PreflightResult preflightResult;

  nx::core::Result<OutputActions> resultOutputActions;

  std::vector<PreflightValue> preflightUpdatedValues;

  std::string lowerExtension = ebsd_reader_utilities::NormalizedExtension(fs::path("input" + generatedFileListInfo.file_extension));

  if(lowerExtension != ".ang" && lowerExtension != ".ctf")
  {
    return {MakePreflightErrorResult(-60800, fmt::format("Only .ang and .ctf files are supported. Got '{}'", generatedFileListInfo.file_extension))};
  }

  generatedFileListInfo.ordering = nx::core::file_path_generator::Ordering::LowToHigh;
  std::vector<std::string> fileList = generatedFileListInfo.generate();
  if(fileList.empty())
  {
    return {MakePreflightErrorResult(ebsd_to_h5_ebsd_input_constants::k_EmptyFileList, "Generated file list is empty.")};
  }

  // Store the preflight updated value(s) into the preflightUpdatedValues vector using
  std::stringstream description;
  switch(referenceFrame)
  {
  case ebsd_to_h5_ebsd_input_constants::k_Edax:
    description << "Manufacturer: " << "Edax - TSL" << "\n"
                << "Sample Reference Transformation: " << "180 @ <010>" << "\n"
                << "Euler Transformation: " << "90 @ <001>" << "\n";
    break;

  case ebsd_to_h5_ebsd_input_constants::k_Oxford:
    description << "Manufacturer: " << "Oxford - HKL" << "\n"
                << "Sample Reference Transformation: " << "180 @ <010>" << "\n"
                << "Euler Transformation: " << "0 @ <001>" << "\n";
    break;

  case ebsd_to_h5_ebsd_input_constants::k_Hedm:
    description << "Manufacturer: " << "HEDM - IceNine" << "\n"
                << "Sample Reference Transformation: " << "0 @ <001>" << "\n"
                << "Euler Transformation: " << "0 @ <001>" << "\n";
    break;

  default:
    description << "Manufacturer: " << "Unknown" << "\n"
                << "Sample Reference Transformation: " << "0 @ <001>" << "\n"
                << "Euler Transformation: " << "0 @ <001>" << "\n";
    break;
  }

  // Store the preflight updated value(s) into the preflightUpdatedValues vector using
  preflightUpdatedValues.push_back({"Reference Type Notes", description.str()});

  // Return both the resultOutputActions and the preflightUpdatedValues via std::move()
  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> EbsdToH5EbsdFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                         const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  EbsdToH5EbsdInputValues inputValues;

  inputValues.z_spacing = filterArgs.value<Float32ParameterType::ValueType>(k_ZSpacing_Key);
  inputValues.stacking_order = filterArgs.value<ChoicesParameter::ValueType>(k_StackingOrder_Key);
  inputValues.reference_frame = filterArgs.value<ChoicesParameter::ValueType>(k_ReferenceFrame_Key);
  inputValues.output_path = filterArgs.value<FileSystemPathParameter::ValueType>(k_OutputPath_Key);
  inputValues.input_file_list_info = filterArgs.value<GeneratedFileListParameter::ValueType>(k_InputFileListInfo_Key);
  // ALWAYS use LowToHigh (no matter what the user happened to click in the UI). We need
  // the list ordered from low to high to be correct. The Stacking Order is a piece of
  // meta-data that is stored in the HDF5 file and used when reading the .h5ebsd file
  inputValues.input_file_list_info.ordering = nx::core::file_path_generator::Ordering::LowToHigh;

  return EbsdToH5Ebsd(dataStructure, messageHandler, shouldCancel, &inputValues)();
}
} // namespace nx::core
