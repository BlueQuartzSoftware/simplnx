#include "ComputeIPFColorsFilter.hpp"

#include "OrientationAnalysis/Filters/Algorithms/ComputeIPFColors.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include <EbsdLib/Core/EbsdLibConstants.h>

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ComputeIPFColorsFilter::name() const
{
  return FilterTraits<ComputeIPFColorsFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ComputeIPFColorsFilter::className() const
{
  return FilterTraits<ComputeIPFColorsFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ComputeIPFColorsFilter::uuid() const
{
  return FilterTraits<ComputeIPFColorsFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ComputeIPFColorsFilter::humanName() const
{
  return "Compute IPF Colors";
}

//------------------------------------------------------------------------------
std::vector<std::string> ComputeIPFColorsFilter::defaultTags() const
{
  return {className(), "Processing", "Crystallography", "Inverse Pole Figure", "Colors", "Generate"};
}

//------------------------------------------------------------------------------
Parameters ComputeIPFColorsFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<VectorFloat32ParameterType>(k_ReferenceDir_Key, "Reference Direction", "The reference axis with respect to compute the IPF colors",
                                                             std::vector<float32>{0.0F, 0.0F, 1.0F}, std::vector<std::string>(3)));
  params.insert(std::make_unique<ChoicesParameter>(k_ColorKey_Key, "Color Key",
                                                   "Which IPF color scheme to use:\n"
                                                   "  TSL: Legacy primary-corner SST coloring (EDAX/OIM Analysis default).\n"
                                                   "  PUCM: Perceptually-uniform color map (Patala / MTEX-style).\n"
                                                   "  Nolze-Hielscher: MTEX HSV-style coloring.",
                                                   0, ChoicesParameter::ChoicesType{"TSL", "PUCM", "Nolze-Hielscher"}));

  params.insertSeparator(Parameters::Separator{"Optional Data Mask"});
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_UseMask_Key, "Use Mask Array", "Whether to assign a black color to 'bad' Elements", false));
  params.insert(std::make_unique<ArraySelectionParameter>(k_MaskArrayPath_Key, "Mask Array", "Path to the data array used to define Elements as good or bad.", DataPath(), GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::boolean, DataType::uint8}, ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  // Associate the Linkable Parameter(s) to the children parameters that they control
  params.linkParameters(k_UseMask_Key, k_MaskArrayPath_Key, true);

  params.insertSeparator(Parameters::Separator{"Input Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_CellEulerAnglesArrayPath_Key, "Euler Angles", "Three angles defining the orientation of the Element in Bunge convention (Z-X-Z)",
                                                          DataPath{}, GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::float32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{3}}));
  params.insert(std::make_unique<ArraySelectionParameter>(k_CellPhasesArrayPath_Key, "Phases", "Specifies to which Ensemble each cell belongs", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::int32}, ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insertSeparator(Parameters::Separator{"Input Ensemble Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_CrystalStructuresArrayPath_Key, "Crystal Structures", "Enumeration representing the crystal structure for each Ensemble",
                                                          DataPath({"Ensemble Data", "CrystalStructures"}), GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::uint32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Output Data"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_CellIPFColorsArrayName_Key, "IPF Colors",
                                                          "The name of the array containing the RGB colors encoded as RGB unsigned chars (x3) for each Element", "IPFColors"));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ComputeIPFColorsFilter::parametersVersion() const
{
  return 2;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ComputeIPFColorsFilter::clone() const
{
  return std::make_unique<ComputeIPFColorsFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ComputeIPFColorsFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                               const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{

  auto pReferenceDirValue = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_ReferenceDir_Key);
  auto pUseMaskValue = filterArgs.value<bool>(k_UseMask_Key);
  auto pCellEulerAnglesArrayPathValue = filterArgs.value<DataPath>(k_CellEulerAnglesArrayPath_Key);
  auto pCellPhasesArrayPathValue = filterArgs.value<DataPath>(k_CellPhasesArrayPath_Key);
  auto pMaskArrayPathValue = filterArgs.value<DataPath>(k_MaskArrayPath_Key);
  auto pCrystalStructuresArrayPathValue = filterArgs.value<DataPath>(k_CrystalStructuresArrayPath_Key);
  auto pCellIPFColorsArrayNameValue = pCellEulerAnglesArrayPathValue.replaceName(filterArgs.value<std::string>(k_CellIPFColorsArrayName_Key));

  std::vector<DataPath> dataPaths;

  dataPaths.push_back(pCellEulerAnglesArrayPathValue);
  dataPaths.push_back(pCellPhasesArrayPathValue);

  if(pUseMaskValue)
  {
    dataPaths.push_back(pMaskArrayPathValue);
  }

  auto tupleValidityCheck = dataStructure.validateNumberOfTuples(dataPaths);
  if(tupleValidityCheck.invalid())
  {
    return {.output_actions = MakeErrorResult<OutputActions>(
                -651, fmt::format("The following DataArrays all must have equal number of tuples but this was not satisfied.\n{}", tupleValidityCheck.errors().front().message))};
  }

  // Get the number of tuples
  const auto& eulersArray = dataStructure.getDataRefAs<Float32ArrayType>(pCellEulerAnglesArrayPathValue);

  // Create output DataStructure Items
  auto createIpfColorsAction = std::make_unique<CreateArrayAction>(DataType::uint8, eulersArray.getIDataStore()->getTupleShape(), std::vector<usize>{3}, pCellIPFColorsArrayNameValue);

  OutputActions actions;
  actions.appendAction(std::move(createIpfColorsAction));

  return {.output_actions = {std::move(actions)}};
}

//------------------------------------------------------------------------------
Result<> ComputeIPFColorsFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                             const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ComputeIPFColorsInputValues inputValues;

  inputValues.reference_direction = filterArgs.value<VectorFloat32ParameterType::ValueType>(k_ReferenceDir_Key);
  inputValues.use_mask = filterArgs.value<bool>(k_UseMask_Key);
  inputValues.cell_euler_angles_array_path = filterArgs.value<DataPath>(k_CellEulerAnglesArrayPath_Key);
  inputValues.cell_phases_array_path = filterArgs.value<DataPath>(k_CellPhasesArrayPath_Key);
  inputValues.mask_array_path = filterArgs.value<DataPath>(k_MaskArrayPath_Key);
  inputValues.crystal_structures_array_path = filterArgs.value<DataPath>(k_CrystalStructuresArrayPath_Key);
  inputValues.cell_ipf_colors_array_path = inputValues.cell_euler_angles_array_path.replaceName(filterArgs.value<std::string>(k_CellIPFColorsArrayName_Key));

  const auto colorKeyChoice = filterArgs.value<ChoicesParameter::ValueType>(k_ColorKey_Key);
  switch(colorKeyChoice)
  {
  case 0:
    inputValues.color_key = ebsdlib::ColorKeyKind::TSL;
    break;
  case 1:
    inputValues.color_key = ebsdlib::ColorKeyKind::PUCM;
    break;
  case 2:
    inputValues.color_key = ebsdlib::ColorKeyKind::NolzeHielscher;
    break;
  default:
    return MakeErrorResult(-23510, fmt::format("Invalid Color Key choice: {}. Valid range is [0, 2].", colorKeyChoice));
  }

  // Let the Algorithm instance do the work
  return ComputeIPFColors(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_ReferenceDirKey = "ReferenceDir";
constexpr StringLiteralType k_UseGoodVoxelsKey = "UseGoodVoxels";
constexpr StringLiteralType k_CellEulerAnglesArrayPathKey = "CellEulerAnglesArrayPath";
constexpr StringLiteralType k_CellPhasesArrayPathKey = "CellPhasesArrayPath";
constexpr StringLiteralType k_GoodVoxelsArrayPathKey = "GoodVoxelsArrayPath";
constexpr StringLiteralType k_CrystalStructuresArrayPathKey = "CrystalStructuresArrayPath";
constexpr StringLiteralType k_CellIPFColorsArrayNameKey = "CellIPFColorsArrayName";
} // namespace simpl
} // namespace

Result<Arguments> ComputeIPFColorsFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ComputeIPFColorsFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::FloatVec3FilterParameterConverterType>(args, json, simpl::k_ReferenceDirKey, k_ReferenceDir_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedBooleanFilterParameterConverter>(args, json, simpl::k_UseGoodVoxelsKey, k_UseMask_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_CellEulerAnglesArrayPathKey, k_CellEulerAnglesArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_CellPhasesArrayPathKey, k_CellPhasesArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_GoodVoxelsArrayPathKey, k_MaskArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_CrystalStructuresArrayPathKey, k_CrystalStructuresArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_CellIPFColorsArrayNameKey, k_CellIPFColorsArrayName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
