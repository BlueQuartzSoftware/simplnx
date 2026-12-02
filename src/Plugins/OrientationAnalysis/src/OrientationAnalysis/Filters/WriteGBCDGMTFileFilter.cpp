#include "WriteGBCDGMTFileFilter.hpp"

#include "simplnx/Common/AtomicFile.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"

#include "OrientationAnalysis/Filters/Algorithms/WriteGBCDGMTFile.hpp"

#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <fmt/ranges.h>

#include <algorithm>
#include <filesystem>

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string WriteGBCDGMTFileFilter::name() const
{
  return FilterTraits<WriteGBCDGMTFileFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string WriteGBCDGMTFileFilter::className() const
{
  return FilterTraits<WriteGBCDGMTFileFilter>::className;
}

//------------------------------------------------------------------------------
Uuid WriteGBCDGMTFileFilter::uuid() const
{
  return FilterTraits<WriteGBCDGMTFileFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string WriteGBCDGMTFileFilter::humanName() const
{
  return "Write GBCD Pole Figure (GMT 5)";
}

//------------------------------------------------------------------------------
std::vector<std::string> WriteGBCDGMTFileFilter::defaultTags() const
{
  return {className(), "IO", "Output", "Write", "Export"};
}

//------------------------------------------------------------------------------
Parameters WriteGBCDGMTFileFilter::parameters() const
{
  Parameters params;
  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<Int32ParameterType>(k_PhaseOfInterest_Key, "Phase of Interest", "Index of the Ensemble for which to plot the pole figure", 1));
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_MisorientationRotation_Key, "Misorientation Axis-Angle", "Axis-Angle pair values for drawing GBCD",
                                                             std::vector<float32>{60.0F, 1.0F, 1.0F, 1.0F}, std::vector<std::string>{"Angle", "h", "k", "l"}));
  params.insert(std::make_unique<FileSystemPathParameter>(k_OutputFile_Key, "Output GMT File", "The output .dat file path", FileSystemPathParameter::ValueType{},
                                                          FileSystemPathParameter::ExtensionsType{".dat"}, FileSystemPathParameter::PathType::OutputFile, false));
  params.insertSeparator(Parameters::Separator{"Input Triangle Ensemble Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_GBCDArrayPath_Key, "GBCD",
                                                          "5 parameter GBCD data. The 6th component is used internally to track the northern vs. southern hemisphere of the Lambert sphere",
                                                          DataPath({"Face Ensemble Data", "GBCD"}), GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::float64}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_CrystalStructuresArrayPath_Key, "Crystal Structures", "Enumeration representing the crystal structure for each Ensemble",
                                                          DataPath({"Ensemble Data", "CrystalStructures"}), GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::uint32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType WriteGBCDGMTFileFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType WriteGBCDGMTFileFilter::clone() const
{
  return std::make_unique<WriteGBCDGMTFileFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult WriteGBCDGMTFileFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                               const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pPhaseOfInterestValue = filterArgs.value<int32>(k_PhaseOfInterest_Key);
  auto pMisorientationRotationValue = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_MisorientationRotation_Key);
  auto pOutputFileValue = filterArgs.value<FileSystemPathParameter::ValueType>(k_OutputFile_Key);
  auto pGBCDArrayPathValue = filterArgs.value<DataPath>(k_GBCDArrayPath_Key);
  auto pCrystalStructuresArrayPathValue = filterArgs.value<DataPath>(k_CrystalStructuresArrayPath_Key);

  PreflightResult preflightResult;
  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  // Make sure the file name ends with _1 so the GMT scripts work correctly
  std::string fileName = pOutputFileValue.stem().string();
  if(fileName.substr(fileName.size() - 2) == "_1")
  {
    fileName = fileName + "_1.dat";
    pOutputFileValue = pOutputFileValue.parent_path() / fileName;
  }

  if(Result<> axisResult = WriteGBCDGMTFile::ValidateMisorientationAxis(pMisorientationRotationValue); axisResult.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(std::move(axisResult), {})};
  }

  const auto& gbcd = dataStructure.getDataRefAs<Float64ArrayType>(pGBCDArrayPathValue);

  const auto componentShape = gbcd.getComponentShape();
  if(componentShape.size() != 6 || componentShape[5] != 2 || std::ranges::any_of(componentShape, [](usize dimension) { return dimension == 0; }))
  {
    return {.output_actions = MakeErrorResult<OutputActions>(
                -96713, fmt::format("The DataArray '{}' selected for **GBCD** has component shape [{}]. The GBCD DataArray must have 6 component dimensions: 5 positive bin "
                                    "dimensions followed by a final dimension of 2 (hemispheres).",
                                    pGBCDArrayPathValue.toString(), fmt::join(componentShape, ", ")))};
  }

  const auto* crystalStructuresPtr = dataStructure.getDataAs<UInt32ArrayType>(pCrystalStructuresArrayPathValue);
  const usize numCrystalStructures = crystalStructuresPtr != nullptr ? crystalStructuresPtr->getNumberOfTuples() : 0;
  if(Result<> phaseResult = WriteGBCDGMTFile::ValidatePhaseOfInterest(pPhaseOfInterestValue, gbcd.getNumberOfTuples(), numCrystalStructures, pGBCDArrayPathValue, pCrystalStructuresArrayPathValue);
     phaseResult.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(std::move(phaseResult), {})};
  }

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> WriteGBCDGMTFileFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                             const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  auto atomicFileResult = AtomicFile::Create(filterArgs.value<FileSystemPathParameter::ValueType>(k_OutputFile_Key));
  if(atomicFileResult.invalid())
  {
    return ConvertResult(std::move(atomicFileResult));
  }
  AtomicFile atomicFile = std::move(atomicFileResult.value());

  WriteGBCDGMTFileInputValues inputValues;

  inputValues.phase_of_interest = filterArgs.value<int32>(k_PhaseOfInterest_Key);
  inputValues.misorientation_rotation = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_MisorientationRotation_Key);
  inputValues.output_file = atomicFile.tempFilePath();
  inputValues.gbcd_array_path = filterArgs.value<DataPath>(k_GBCDArrayPath_Key);
  inputValues.crystal_structures_array_path = filterArgs.value<DataPath>(k_CrystalStructuresArrayPath_Key);

  auto result = WriteGBCDGMTFile(dataStructure, messageHandler, shouldCancel, &inputValues)();
  if(result.valid())
  {
    if(shouldCancel)
    {
      return MakeErrorResult(-1, "Filter cancelled");
    }
    Result<> commitResult = atomicFile.commit();
    if(commitResult.invalid())
    {
      return commitResult;
    }
  }
  return result;
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_PhaseOfInterestKey = "PhaseOfInterest";
constexpr StringLiteralType k_MisorientationRotationKey = "MisorientationRotation";
constexpr StringLiteralType k_OutputFileKey = "OutputFile";
constexpr StringLiteralType k_GBCDArrayPathKey = "GBCDArrayPath";
constexpr StringLiteralType k_CrystalStructuresArrayPathKey = "CrystalStructuresArrayPath";
} // namespace simpl
} // namespace

Result<Arguments> WriteGBCDGMTFileFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = WriteGBCDGMTFileFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::IntFilterParameterConverter<int32>>(args, json, simpl::k_PhaseOfInterestKey, k_PhaseOfInterest_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::AxisAngleFilterParameterConverter<float32>>(args, json, simpl::k_MisorientationRotationKey, k_MisorientationRotation_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::OutputFileFilterParameterConverter>(args, json, simpl::k_OutputFileKey, k_OutputFile_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_GBCDArrayPathKey, k_GBCDArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_CrystalStructuresArrayPathKey, k_CrystalStructuresArrayPath_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
