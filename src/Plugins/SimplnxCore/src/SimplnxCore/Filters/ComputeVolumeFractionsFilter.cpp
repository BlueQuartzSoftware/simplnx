#include "ComputeVolumeFractionsFilter.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/AttributeMatrixSelectionParameter.hpp"

#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include "simplnx/Parameters/DataObjectNameParameter.hpp"

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ComputeVolumeFractionsFilter::name() const
{
  return FilterTraits<ComputeVolumeFractionsFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ComputeVolumeFractionsFilter::className() const
{
  return FilterTraits<ComputeVolumeFractionsFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ComputeVolumeFractionsFilter::uuid() const
{
  return FilterTraits<ComputeVolumeFractionsFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ComputeVolumeFractionsFilter::humanName() const
{
  return "Compute Volume Fractions of Ensembles";
}

//------------------------------------------------------------------------------
std::vector<std::string> ComputeVolumeFractionsFilter::defaultTags() const
{
  return {className(), "Statistics", "Morphological", "Find"};
}

//------------------------------------------------------------------------------
Parameters ComputeVolumeFractionsFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Cell Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_CellPhasesArrayPath_Key, "Cell Phases", "Array specifying which Ensemble each Cell belong",
                                                          DataPath({"DataContainer", "Cell Data", "Phases"}), GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insertSeparator(Parameters::Separator{"Input Ensemble Data"});
  params.insert(std::make_unique<AttributeMatrixSelectionParameter>(k_CellEnsembleAttributeMatrixPath_Key, "Cell Ensemble Attribute Matrix",
                                                                    "The path to the cell ensemble attribute matrix where the output volume fractions array will be stored",
                                                                    DataPath({"DataContainer", "Cell Ensemble Data"})));
  params.insertSeparator(Parameters::Separator{"Output Ensemble Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_VolFractionsArrayName_Key, "Volume Fractions", "Fraction of volume that belongs to each Ensemble", "Volume Fractions"));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ComputeVolumeFractionsFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ComputeVolumeFractionsFilter::clone() const
{
  return std::make_unique<ComputeVolumeFractionsFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ComputeVolumeFractionsFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                     const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pCellEnsembleAttributeMatrixPathValue = filterArgs.value<DataPath>(k_CellEnsembleAttributeMatrixPath_Key);
  auto pVolFractionsArrayNameValue = filterArgs.value<std::string>(k_VolFractionsArrayName_Key);

  const DataPath volFractionsArrayPath = pCellEnsembleAttributeMatrixPathValue.createChildPath(pVolFractionsArrayNameValue);

  PreflightResult preflightResult;
  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  const auto& cellEnsembleData = dataStructure.getDataRefAs<AttributeMatrix>(pCellEnsembleAttributeMatrixPathValue);

  auto createArrayAction = std::make_unique<CreateArrayAction>(DataType::float32, cellEnsembleData.getShape(), std::vector<usize>{1}, volFractionsArrayPath);
  resultOutputActions.value().appendAction(std::move(createArrayAction));

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ComputeVolumeFractionsFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                   const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  auto pCellEnsembleAttributeMatrixPathValue = filterArgs.value<DataPath>(k_CellEnsembleAttributeMatrixPath_Key);
  auto pVolFractionsArrayNameValue = filterArgs.value<std::string>(k_VolFractionsArrayName_Key);

  const auto& cellPhasesArray = dataStructure.getDataRefAs<Int32ArrayType>(filterArgs.value<DataPath>(k_CellPhasesArrayPath_Key));
  // Every Cell Phase indexes the per-ensemble counts, so each one must be a tuple of the Ensemble Attribute Matrix.
  Result<> validateResult = ValidateFeatureIdsToFeatureAttributeMatrixIndexing(dataStructure, pCellEnsembleAttributeMatrixPathValue, cellPhasesArray, false, messageHandler, &shouldCancel);
  if(validateResult.invalid())
  {
    return validateResult;
  }
  if(shouldCancel)
  {
    return {};
  }

  const auto& cellPhases = cellPhasesArray.getDataStoreRef();
  auto& volFractions = dataStructure.getDataAs<Float32ArrayType>(pCellEnsembleAttributeMatrixPathValue.createChildPath(pVolFractionsArrayNameValue))->getDataStoreRef();

  const bool usesOutOfCoreStore = cellPhases.getStoreType() == IDataStore::StoreType::OutOfCore || volFractions.getStoreType() == IDataStore::StoreType::OutOfCore;
  const bool useOutOfCoreAlgorithm = !ForceInCoreAlgorithm() && (ForceOocAlgorithm() || usesOutOfCoreStore);
  RecordAlgorithmPathExecution(useOutOfCoreAlgorithm ? AlgorithmPath::OutOfCore : AlgorithmPath::InCore, usesOutOfCoreStore);

  auto totalPointsResult = ResolveTupleCount(cellPhases.getNumberOfTuples(), "cell phases");
  if(totalPointsResult.invalid())
  {
    return ConvertResult(std::move(totalPointsResult));
  }
  const usize totalPoints = totalPointsResult.value();
  auto totalEnsemblesResult = ResolveTupleCount(volFractions.getNumberOfTuples(), "volume fractions");
  if(totalEnsemblesResult.invalid())
  {
    return ConvertResult(std::move(totalEnsemblesResult));
  }
  const usize totalEnsembles = totalEnsemblesResult.value();

  // Ensemble counts are output-scale state. Cell phases are streamed because a
  // resident copy would grow with the image volume and add no reuse.
  std::vector<usize> ensembleElements(totalEnsembles, 0);
  constexpr usize k_CellPhaseChunkSize = 65536;
  std::vector<int32> phaseBuffer(std::min(k_CellPhaseChunkSize, totalPoints));
  // Read phases sequentially. The ensemble count remains bounded by the output
  // AttributeMatrix, not the number of cells.
  for(usize offset = 0; offset < totalPoints; offset += k_CellPhaseChunkSize)
  {
    if(shouldCancel)
    {
      return {};
    }
    const usize count = std::min(k_CellPhaseChunkSize, totalPoints - offset);
    auto readResult = cellPhases.copyIntoBuffer(offset, nonstd::span<int32>(phaseBuffer.data(), count));
    if(readResult.invalid())
    {
      return readResult;
    }
    for(usize index = 0; index < count; index++)
    {
      ensembleElements[phaseBuffer[index]]++;
    }
  }
  // Convert and write the small ensemble result once after the complete cell scan.
  std::vector<float32> volumeFractionBuffer(totalEnsembles);
  for(usize index = 0; index < totalEnsembles; index++)
  {
    volumeFractionBuffer[index] = static_cast<float32>(ensembleElements[index]) / static_cast<float32>(totalPoints);
  }
  if(shouldCancel)
  {
    return {};
  }
  auto writeResult = volFractions.copyFromBuffer(0, nonstd::span<const float32>(volumeFractionBuffer.data(), volumeFractionBuffer.size()));
  if(writeResult.invalid())
  {
    return writeResult;
  }

  return {};
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_CellPhasesArrayPathKey = "CellPhasesArrayPath";
constexpr StringLiteralType k_VolFractionsArrayPathKey = "VolFractionsArrayPath";
} // namespace simpl
} // namespace

Result<Arguments> ComputeVolumeFractionsFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ComputeVolumeFractionsFilter().getDefaultArguments();

  std::vector<Result<>> results;

  // Cell Ensemble attribute matrix parameter is not applicable in NX

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_CellPhasesArrayPathKey, k_CellPhasesArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::AttributeMatrixSelectionFilterParameterConverter>(args, json, simpl::k_VolFractionsArrayPathKey, k_CellEnsembleAttributeMatrixPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArrayCreationToDataObjectNameFilterParameterConverter>(args, json, simpl::k_VolFractionsArrayPathKey, k_VolFractionsArrayName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
