#include "ConvertHexGridToSquareGridFilter.hpp"

#include "OrientationAnalysis/utilities/EbsdReaderUtilities.hpp"

#include "OrientationAnalysis/Filters/Algorithms/ConvertHexGridToSquareGrid.hpp"

#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Parameters/GeneratedFileListParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"

#include <EbsdLib/IO/HKL/CtfConstants.h>
#include <EbsdLib/IO/TSL/AngConstants.h>
#include <EbsdLib/IO/TSL/AngReader.h>

#include <filesystem>
#include <sstream>

namespace fs = std::filesystem;
using namespace nx::core;

namespace
{
struct ConvertHexGridToSquareGridFilterCache
{
  fs::path working_path;
  std::string preflight_return_string;
  fs::file_time_type last_write;
};

// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables) Unsynchronized per-instance header cache pending replacement in #1876.
std::atomic_int32_t SInstanceId = 0;
std::map<int32, ConvertHexGridToSquareGridFilterCache> SHeaderCache;
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
ConvertHexGridToSquareGridFilter::ConvertHexGridToSquareGridFilter()
: m_InstanceId(SInstanceId.fetch_add(1))
{
  SHeaderCache[m_InstanceId] = {};
}

//------------------------------------------------------------------------------
ConvertHexGridToSquareGridFilter::~ConvertHexGridToSquareGridFilter() noexcept
{
  SHeaderCache.erase(m_InstanceId);
}

//------------------------------------------------------------------------------
std::string ConvertHexGridToSquareGridFilter::name() const
{
  return FilterTraits<ConvertHexGridToSquareGridFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ConvertHexGridToSquareGridFilter::className() const
{
  return FilterTraits<ConvertHexGridToSquareGridFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ConvertHexGridToSquareGridFilter::uuid() const
{
  return FilterTraits<ConvertHexGridToSquareGridFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ConvertHexGridToSquareGridFilter::humanName() const
{
  return "Convert EDAX Hex Grid to Square Grid (.ang)";
}

//------------------------------------------------------------------------------
std::vector<std::string> ConvertHexGridToSquareGridFilter::defaultTags() const
{
  return {className(), "Processing", "Conversion"};
}

//------------------------------------------------------------------------------
Parameters ConvertHexGridToSquareGridFilter::parameters() const
{
  Parameters params;

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_MultipleFiles_Key, "Convert Multiple Files", "True=Convert a list of files, False, just convert a single file", false));
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_Spacing_Key, "Spacing", "Specifies the new spacing values", std::vector<float32>{1.0f, 1.0f}, std::vector<std::string>{"X", "Y"}));
  params.insert(std::make_unique<FileSystemPathParameter>(k_InputPath_Key, "Input File", "Path to the single file to convert", fs::path("input.ang"), FileSystemPathParameter::ExtensionsType{".ang"},
                                                          FileSystemPathParameter::PathType::InputFile, false));
  params.insert(std::make_unique<GeneratedFileListParameter>(k_GeneratedFileList_Key, "Generated File List",
                                                             "The values that are used to generate the input file list. See GeneratedFileListParameter for more information.",
                                                             GeneratedFileListParameter::ValueType{}));

  params.insertSeparator(Parameters::Separator{"Output File"});
  params.insert(std::make_unique<FileSystemPathParameter>(k_OutputPath_Key, "Output Directory", "The path to store the converted file. Should NOT be in the same directory.", fs::path(""),
                                                          FileSystemPathParameter::ExtensionsType{}, FileSystemPathParameter::PathType::OutputDir, true));
  params.insert(std::make_unique<StringParameter>(k_OutputPrefix_Key, "Output Prefix", "A string to prepend the name of each converted file", "Sqr_"));

  // Link Parameters
  params.linkParameters(k_MultipleFiles_Key, k_GeneratedFileList_Key, true);
  params.linkParameters(k_MultipleFiles_Key, k_InputPath_Key, false);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ConvertHexGridToSquareGridFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ConvertHexGridToSquareGridFilter::clone() const
{
  return std::make_unique<ConvertHexGridToSquareGridFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ConvertHexGridToSquareGridFilter::preflightImpl(const DataStructure& /*dataStructure*/, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                         const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pUseMultipleFilesValue = filterArgs.value<bool>(k_MultipleFiles_Key);
  auto pInputFileListInfoValue = filterArgs.value<GeneratedFileListParameter::ValueType>(k_GeneratedFileList_Key);
  auto pInputSingleFile = filterArgs.value<FileSystemPathParameter::ValueType>(k_InputPath_Key);

  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  FileSystemPathParameter::ValueType inputPath = pInputSingleFile;

  if(pUseMultipleFilesValue)
  {
    std::vector<std::string> files = pInputFileListInfoValue.generate();

    if(files.empty())
    {
      return MakePreflightErrorResult(-44600, "GeneratedFileList must not be empty");
    }

    inputPath = fs::path(files[0]);
  }

  if(ebsd_reader_utilities::NormalizedExtension(inputPath) == ("." + ebsdlib::Ctf::FileExt))
  {
    return MakePreflightErrorResult(-44601, "Ctf files are not on a hexagonal grid and do not need to be converted");
  }
  if(!ConvertHexGridToSquareGrid::IsAngFile(inputPath))
  {
    return MakePreflightErrorResult(
        -44602, fmt::format("The file '{}' has the extension '{}'. This filter reads only TSL .ang files. The extension can use any letter case, for example .ang or .ANG. Select an .ang file.",
                            inputPath.string(), inputPath.extension().string()));
  }

  if(!fs::exists(inputPath))
  {
    return MakePreflightErrorResult(-44603, "Please select a valid file path to run");
  }

  const auto outputDirectory = filterArgs.value<FileSystemPathParameter::ValueType>(k_OutputPath_Key);
  const auto prefix = filterArgs.value<std::string>(k_OutputPrefix_Key);
  const auto inputFiles = pUseMultipleFilesValue ? pInputFileListInfoValue.generate() : std::vector<std::string>{inputPath.string()};
  for(const auto& file : inputFiles)
  {
    const fs::path source(file);
    auto pathResult = ebsd_reader_utilities::ValidateHexOutputPath(source, outputDirectory / (prefix + source.filename().string()));
    if(pathResult.invalid())
    {
      return {.output_actions = ConvertResultTo<OutputActions>(std::move(pathResult), {})};
    }
  }

  if(!fs::exists(SHeaderCache[m_InstanceId].working_path) || SHeaderCache[m_InstanceId].working_path != inputPath ||
     fs::last_write_time(SHeaderCache[m_InstanceId].working_path) != SHeaderCache[m_InstanceId].last_write || SHeaderCache[m_InstanceId].preflight_return_string.empty())
  {
    SHeaderCache[m_InstanceId].working_path = inputPath;
    SHeaderCache[m_InstanceId].last_write = fs::last_write_time(inputPath);
    ebsdlib::AngReader reader;
    reader.setFileName(inputPath.string());
    reader.setReadHexGrid(true);
    int32 err = reader.readFile();
    if(err < 0 && err != -600)
    {
      return MakePreflightErrorResult(reader.getErrorCode(), reader.getErrorMessage());
    }
    if(err == -600)
    {
      nx::core::Warning warning;
      warning.code = reader.getErrorCode();
      warning.message = reader.getErrorMessage();
      resultOutputActions.m_warnings.emplace_back(std::move(warning));
    }

    std::stringstream preflightString;
    preflightString << "Hex Grid X Spacing: " << reader.getXStep() << "\n"
                    << "Hex Grid Y Spacing: " << reader.getYStep();
    SHeaderCache[m_InstanceId].preflight_return_string = preflightString.str();
  }

  preflightUpdatedValues.emplace_back(PreflightValue{.name = "Suggested Spacing", .value = SHeaderCache[m_InstanceId].preflight_return_string});

  // Return both the resultOutputActions and the preflightUpdatedValues via std::move()
  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ConvertHexGridToSquareGridFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                       const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ConvertHexGridToSquareGridInputValues inputValues;

  inputValues.multi_file = filterArgs.value<bool>(k_MultipleFiles_Key);
  inputValues.xy_spacing = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_Spacing_Key);
  inputValues.output_path = filterArgs.value<FileSystemPathParameter::ValueType>(k_OutputPath_Key);
  inputValues.output_file_prefix = filterArgs.value<std::string>(k_OutputPrefix_Key);
  inputValues.input_file_list_info = filterArgs.value<GeneratedFileListParameter::ValueType>(k_GeneratedFileList_Key);
  if(inputValues.multi_file)
  {
    inputValues.input_path = fs::path(inputValues.input_file_list_info.input_path);
  }
  else
  {
    inputValues.input_path = filterArgs.value<FileSystemPathParameter::ValueType>(k_InputPath_Key);
  }

  return ConvertHexGridToSquareGrid(dataStructure, messageHandler, shouldCancel, &inputValues)();
}
} // namespace nx::core
