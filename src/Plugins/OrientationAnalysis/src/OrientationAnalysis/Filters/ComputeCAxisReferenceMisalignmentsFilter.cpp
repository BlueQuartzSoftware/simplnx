#include "ComputeCAxisReferenceMisalignmentsFilter.hpp"

#include "OrientationAnalysis/Filters/Algorithms/ComputeCAxisReferenceMisalignments.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"

#include <fmt/format.h>

#include <cmath>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace nx::core;

namespace
{
/**
 * @brief Builds the algorithm inputs from the filter arguments, so preflight and execute read the same paths.
 * @param filterArgs Filter arguments.
 * @return Input values, including the output path beside the quaternion array.
 */
ComputeCAxisReferenceMisalignmentsInputValues CreateInputValues(const Arguments& filterArgs)
{
  ComputeCAxisReferenceMisalignmentsInputValues inputValues;
  inputValues.reference_direction = filterArgs.value<VectorFloat32ParameterType::ValueType>(ComputeCAxisReferenceMisalignmentsFilter::k_ReferenceDir_Key);
  inputValues.use_mask = filterArgs.value<bool>(ComputeCAxisReferenceMisalignmentsFilter::k_UseMask_Key);
  inputValues.quats_array_path = filterArgs.value<DataPath>(ComputeCAxisReferenceMisalignmentsFilter::k_QuatsArrayPath_Key);
  inputValues.phases_array_path = filterArgs.value<DataPath>(ComputeCAxisReferenceMisalignmentsFilter::k_PhasesArrayPath_Key);
  inputValues.mask_array_path = filterArgs.value<DataPath>(ComputeCAxisReferenceMisalignmentsFilter::k_MaskArrayPath_Key);
  inputValues.crystal_structures_array_path = filterArgs.value<DataPath>(ComputeCAxisReferenceMisalignmentsFilter::k_CrystalStructuresArrayPath_Key);
  inputValues.output_array_path = inputValues.quats_array_path.replaceName(filterArgs.value<std::string>(ComputeCAxisReferenceMisalignmentsFilter::k_CAxisReferenceMisalignmentsArrayName_Key));
  return inputValues;
}

/**
 * @brief Checks that a sibling input has the tuple count of the quaternion array.
 * @param dataStructure Holds both arrays.
 * @param array Sibling input.
 * @param path Path of the sibling input.
 * @param label User-facing name of the sibling input, for the message.
 * @param quatsPath Path of the quaternion array.
 * @param quatsTupleCount Tuple count of the quaternion array.
 * @return An error naming both paths and both counts, or a valid result.
 */
Result<> ValidateTupleCount(const DataStructure& dataStructure, const IDataArray& array, const DataPath& path, std::string_view label, const DataPath& quatsPath, TupleCountType quatsTupleCount)
{
  if(CheckArraysHaveSameTupleCount(dataStructure, {quatsPath, path}) == ShapeComparison::Different)
  {
    return MakeErrorResult(ComputeCAxisReferenceMisalignmentsFilter::k_TupleCountMismatchError,
                           fmt::format("{} array '{}' has {} tuples, but Input Quaternions array '{}' has {} tuples. Select arrays with one tuple per quaternion.", label, path.toString(),
                                       FormatTupleCount(array.getNumberOfTuples()), quatsPath.toString(), FormatTupleCount(quatsTupleCount)));
  }
  return {};
}

/**
 * @brief Checks that the reference direction is not near zero. VectorParameter guarantees three finite components.
 * @param referenceDirection Three finite sample-frame components.
 * @return k_InvalidReferenceDirectionError for a near-zero norm, or a valid result.
 */
Result<> ValidateReferenceDirection(const std::vector<float32>& referenceDirection)
{
  const float64 norm = std::hypot(static_cast<float64>(referenceDirection[0]), static_cast<float64>(referenceDirection[1]), static_cast<float64>(referenceDirection[2]));
  if(norm <= ComputeCAxisReferenceMisalignmentsFilter::k_MinReferenceDirectionNorm)
  {
    return MakeErrorResult(ComputeCAxisReferenceMisalignmentsFilter::k_InvalidReferenceDirectionError,
                           fmt::format("Reference Direction [{}, {}, {}] must have length greater than {}. Enter a nonzero sample-frame direction, such as [0, 0, 1].", referenceDirection[0],
                                       referenceDirection[1], referenceDirection[2], ComputeCAxisReferenceMisalignmentsFilter::k_MinReferenceDirectionNorm));
  }
  return {};
}

/**
 * @brief Makes the input checks that the parameters cannot make.
 *
 * Checks that the reference direction is not near zero.
 * Phases and the enabled mask must have one tuple per quaternion.
 * The parameters already check existence, array kinds, element types and component shapes.
 * @param dataStructure Holds the selected arrays.
 * @param inputValues Identifies the arrays and the reference direction. output_array_path is not read.
 * @return The error of the first failed check, or a valid result.
 */
Result<> ValidateInputs(const DataStructure& dataStructure, const ComputeCAxisReferenceMisalignmentsInputValues& inputValues)
{
  if(auto result = ValidateReferenceDirection(inputValues.reference_direction); result.invalid())
  {
    return result;
  }

  const DataPath& quatsPathRef = inputValues.quats_array_path;
  const auto quatsTupleCount = dataStructure.getDataRefAs<IDataArray>(quatsPathRef).getNumberOfTuples();

  const DataPath& phasesPathRef = inputValues.phases_array_path;
  if(auto result = ValidateTupleCount(dataStructure, dataStructure.getDataRefAs<IDataArray>(phasesPathRef), phasesPathRef, "Phases", quatsPathRef, quatsTupleCount); result.invalid())
  {
    return result;
  }

  if(inputValues.use_mask)
  {
    const DataPath& maskPathRef = inputValues.mask_array_path;
    if(!quatsTupleCount.has_value())
    {
      auto comparison = dataStructure.validateNumberOfTuples({phasesPathRef, maskPathRef});
      if(comparison.invalid())
      {
        return MakeErrorResult(ComputeCAxisReferenceMisalignmentsFilter::k_TupleCountMismatchError, comparison.errors().front().message);
      }
    }
    return ValidateTupleCount(dataStructure, dataStructure.getDataRefAs<IDataArray>(maskPathRef), maskPathRef, "Mask", quatsPathRef, quatsTupleCount);
  }
  return {};
}
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ComputeCAxisReferenceMisalignmentsFilter::name() const
{
  return FilterTraits<ComputeCAxisReferenceMisalignmentsFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ComputeCAxisReferenceMisalignmentsFilter::className() const
{
  return FilterTraits<ComputeCAxisReferenceMisalignmentsFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ComputeCAxisReferenceMisalignmentsFilter::uuid() const
{
  return FilterTraits<ComputeCAxisReferenceMisalignmentsFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ComputeCAxisReferenceMisalignmentsFilter::humanName() const
{
  return "Compute C-Axis Reference Misalignments";
}

//------------------------------------------------------------------------------
std::vector<std::string> ComputeCAxisReferenceMisalignmentsFilter::defaultTags() const
{
  return {className(), "Statistics", "Crystallography", "C-Axis", "Misalignment", "Hexagonal"};
}

//------------------------------------------------------------------------------
Parameters ComputeCAxisReferenceMisalignmentsFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_ReferenceDir_Key, "Reference Direction", "Sample-frame direction to compare with the crystal c-axis. Must be finite and nonzero.",
                                                             std::vector<float32>{0.0F, 0.0F, 1.0F}, std::vector<std::string>{"X", "Y", "Z"}));

  params.insertSeparator(Parameters::Separator{"Optional Data Mask"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseMask_Key, "Use Mask Array", "Whether to assign NaN to tuples where the mask is false or zero", false));
  params.insert(std::make_unique<ArraySelectionParameter>(k_MaskArrayPath_Key, "Mask Array", "Boolean or uint8 array. True or nonzero tuples are included.", DataPath(), GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::boolean, DataType::uint8}, ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  // Associate the Linkable Parameter(s) to the children parameters that they control
  params.linkParameters(k_UseMask_Key, k_MaskArrayPath_Key, true);

  params.insertSeparator(Parameters::Separator{"Input Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_QuatsArrayPath_Key, "Input Quaternions (<x, y, z>, w)",
                                                          "Quaternions in (<x, y, z>, w) order. Select cell Quats, feature AvgQuats, or another quaternion array.", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::float32}, ArraySelectionParameter::AllowedComponentShapesType{{4}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_PhasesArrayPath_Key, "Phases", "Ensemble index for each quaternion tuple. Must have the same tuple count as Input Quaternions.", DataPath{},
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insertSeparator(Parameters::Separator{"Input Ensemble Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_CrystalStructuresArrayPath_Key, "Crystal Structures", "Enumeration representing the crystal structure for each Ensemble",
                                                          DataPath({"Ensemble Data", "CrystalStructures"}), GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::uint32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Output Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_CAxisReferenceMisalignmentsArrayName_Key, "C-Axis Reference Misalignments",
                                                          "Output angles in degrees, in [0, 90]. Created beside Input Quaternions.", "CAxisReferenceMisalignments"));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ComputeCAxisReferenceMisalignmentsFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ComputeCAxisReferenceMisalignmentsFilter::clone() const
{
  return std::make_unique<ComputeCAxisReferenceMisalignmentsFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ComputeCAxisReferenceMisalignmentsFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                                 const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  const ComputeCAxisReferenceMisalignmentsInputValues inputValues = CreateInputValues(filterArgs);
  if(auto result = ValidateInputs(dataStructure, inputValues); result.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(std::move(result), {})};
  }
  std::vector<std::pair<std::string_view, DataPath>> inputPaths = {
      {"Input Quaternions", inputValues.quats_array_path}, {"Phases", inputValues.phases_array_path}, {"Crystal Structures", inputValues.crystal_structures_array_path}};
  if(inputValues.use_mask)
  {
    inputPaths.emplace_back("Mask", inputValues.mask_array_path);
  }
  for(const auto& inputRef : inputPaths)
  {
    if(inputValues.output_array_path == inputRef.second)
    {
      return {.output_actions = MakeErrorResult<OutputActions>(k_OutputPathCollisionError,
                                                               fmt::format("The output array path '{}' is the path of the selected {} array. Change the C-Axis Reference Misalignments name '{}' to a "
                                                                           "name that no input array uses.",
                                                                           inputValues.output_array_path.toString(), inputRef.first, inputValues.output_array_path.getTargetName()))};
    }
  }
  const auto& quatsRef = dataStructure.getDataRefAs<Float32ArrayType>(inputValues.quats_array_path);
  OutputActions actions;
  actions.appendAction(std::make_unique<CreateArrayAction>(DataType::float32, quatsRef.getIDataStoreRef().getTupleShape(), ShapeType{1}, inputValues.output_array_path));
  return {.output_actions = {std::move(actions)}};
}

//------------------------------------------------------------------------------
Result<> ComputeCAxisReferenceMisalignmentsFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                               const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  const ComputeCAxisReferenceMisalignmentsInputValues inputValues = CreateInputValues(filterArgs);
  return ComputeCAxisReferenceMisalignments(dataStructure, messageHandler, shouldCancel, &inputValues)();
}
} // namespace nx::core
