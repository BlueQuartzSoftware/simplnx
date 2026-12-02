#include "RotateEulerRefFrameFilter.hpp"
#include "OrientationAnalysis/Filters/Algorithms/RotateEulerRefFrame.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"

#include "simplnx/Utilities/SIMPLConversion.hpp"

#include "simplnx/Parameters/VectorParameter.hpp"

#include <cmath>
#include <limits>

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string RotateEulerRefFrameFilter::name() const
{
  return FilterTraits<RotateEulerRefFrameFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string RotateEulerRefFrameFilter::className() const
{
  return FilterTraits<RotateEulerRefFrameFilter>::className;
}

//------------------------------------------------------------------------------
Uuid RotateEulerRefFrameFilter::uuid() const
{
  return FilterTraits<RotateEulerRefFrameFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string RotateEulerRefFrameFilter::humanName() const
{
  return "Rotate Euler Reference Frame";
}

//------------------------------------------------------------------------------
std::vector<std::string> RotateEulerRefFrameFilter::defaultTags() const
{
  return {className(), "Processing", "Conversion", "Euler", "Angles", "ReferenceFrame"};
}

//------------------------------------------------------------------------------
Parameters RotateEulerRefFrameFilter::parameters() const
{
  Parameters params;

  // Create the parameter descriptors that are needed for this filter
  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_RotationAxisAngle_Key, "Rotation Axis-Angle [<ijk>w]", "Axis-Angle in sample reference frame to rotate about.",
                                                             VectorFloat32ParameterType::ValueType{0.0f, 0.0f, 0.0f, 90.0F}, std::vector<std::string>{"i", "j", "k", "w (Deg)"}));

  params.insertSeparator(Parameters::Separator{"Input Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_EulerAnglesArrayPath_Key, "Input Euler Angles", "Three angles defining the orientation of the Cell in Bunge convention (Z-X-Z)", DataPath{},
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::float32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{3}}));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType RotateEulerRefFrameFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType RotateEulerRefFrameFilter::clone() const
{
  return std::make_unique<RotateEulerRefFrameFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult RotateEulerRefFrameFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                  const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pRotationAxisAngleValue = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_RotationAxisAngle_Key);
  auto pCellEulerAnglesArrayPathValue = filterArgs.value<DataPath>(k_EulerAnglesArrayPath_Key);

  nx::core::Result<OutputActions> resultOutputActions;

  std::vector<PreflightValue> preflightUpdatedValues;

  // A zero-length axis cannot be normalized and would silently fill the Euler angles with NaN
  const float32 axisMagnitude =
      std::sqrt(pRotationAxisAngleValue[0] * pRotationAxisAngleValue[0] + pRotationAxisAngleValue[1] * pRotationAxisAngleValue[1] + pRotationAxisAngleValue[2] * pRotationAxisAngleValue[2]);
  if(axisMagnitude < std::numeric_limits<float32>::epsilon())
  {
    return {.output_actions = MakeErrorResult<OutputActions>(-96200, fmt::format("Rotation axis <{}, {}, {}> has zero length. The ijk components must define a non-zero direction.",
                                                                                 pRotationAxisAngleValue[0], pRotationAxisAngleValue[1], pRotationAxisAngleValue[2]))};
  }

  resultOutputActions.value().modified_actions.emplace_back(DataObjectModification{.modified_path = pCellEulerAnglesArrayPathValue,
                                                                                   .modified_type = DataObjectModification::ModifiedType::Modified,
                                                                                   .data_object_type = dataStructure.getData(pCellEulerAnglesArrayPathValue)->getDataObjectType()});

  // Return both the resultOutputActions and the preflightUpdatedValues via std::move()
  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> RotateEulerRefFrameFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  nx::core::RotateEulerRefFrameInputValues inputValues;

  inputValues.euler_angle_data_path = filterArgs.value<DataPath>(k_EulerAnglesArrayPath_Key);
  inputValues.rotation_axis = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_RotationAxisAngle_Key);

  // Let the Algorithm instance do the work
  return RotateEulerRefFrame(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_RotationAngleKey = "RotationAngle";
constexpr StringLiteralType k_RotationAxisKey = "RotationAxis";
constexpr StringLiteralType k_CellEulerAnglesArrayPathKey = "CellEulerAnglesArrayPath";
} // namespace simpl
} // namespace

Result<Arguments> RotateEulerRefFrameFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = RotateEulerRefFrameFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(
      simpl_conversion::Convert2Parameters<simpl_conversion::FloatVec3p1FilterParameterConverterType>(args, json, simpl::k_RotationAxisKey, simpl::k_RotationAngleKey, k_RotationAxisAngle_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_CellEulerAnglesArrayPathKey, k_EulerAnglesArrayPath_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
