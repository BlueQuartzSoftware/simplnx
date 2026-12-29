#include "ComputeVectorColorsFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/ComputeVectorColors.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"

#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"

#include "simplnx/Parameters/DataObjectNameParameter.hpp"

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ComputeVectorColorsFilter::name() const
{
  return FilterTraits<ComputeVectorColorsFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string ComputeVectorColorsFilter::className() const
{
  return FilterTraits<ComputeVectorColorsFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ComputeVectorColorsFilter::uuid() const
{
  return FilterTraits<ComputeVectorColorsFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ComputeVectorColorsFilter::humanName() const
{
  return "Generate Vector Colors";
}

//------------------------------------------------------------------------------
std::vector<std::string> ComputeVectorColorsFilter::defaultTags() const
{
  return {className(), "Generic", "Coloring", "Find"};
}

//------------------------------------------------------------------------------
Parameters ComputeVectorColorsFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Optional Data Mask"});
  params.insertLinkableParameter(
      std::make_unique<BoolParameter>(k_UseMask_Key, "Apply to Good Voxels Only (Bad Voxels Will Be Black)", "Whether or not to assign colors to bad voxels or leave them black", false));
  params.insert(std::make_unique<ArraySelectionParameter>(k_MaskArrayPath_Key, "Mask Array", "Used to define Elements as good or bad ", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::boolean, DataType::uint8}, ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Input Data Objects"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_VectorsArrayPath_Key, "Vector Attribute Array", "Vectors the colors will represent", DataPath{}, GetDataArrayOnlyTypes(),
                                                          ArraySelectionParameter::AllowedDataTypesType{DataType::float32}, ArraySelectionParameter::AllowedComponentShapesType{{3}}));

  params.insertSeparator(Parameters::Separator{"Output Element Data Object"});
  params.insert(std::make_unique<DataObjectNameParameter>(k_CellVectorColorsArrayName_Key, "Vector Colors", "RGB colors", "Vector Colors Array"));

  params.linkParameters(k_UseMask_Key, k_MaskArrayPath_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ComputeVectorColorsFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ComputeVectorColorsFilter::clone() const
{
  return std::make_unique<ComputeVectorColorsFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ComputeVectorColorsFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                  const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pVectorsArrayPathValue = filterArgs.value<DataPath>(k_VectorsArrayPath_Key);
  auto pCellVectorColorsArrayNameValue = filterArgs.value<std::string>(k_CellVectorColorsArrayName_Key);

  if(filterArgs.value<bool>(k_UseMask_Key))
  {
    constexpr int32 k_MaskTupleCountMismatch = -54701;
    auto tupleResult =
        ValidateSameTupleCount(dataStructure, {{"Vector Attribute Array", pVectorsArrayPathValue}, {"Mask Array", filterArgs.value<DataPath>(k_MaskArrayPath_Key)}}, k_MaskTupleCountMismatch);
    if(tupleResult.invalid())
    {
      return {.output_actions = ConvertResultTo<OutputActions>(std::move(tupleResult), {})};
    }
  }

  PreflightResult preflightResult;
  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  std::vector<usize> vectorsTupShape = dataStructure.getDataAs<Float32ArrayType>(pVectorsArrayPathValue)->getTupleShape();
  {
    auto action = std::make_unique<CreateArrayAction>(DataType::uint8, vectorsTupShape, std::vector<usize>{3}, pVectorsArrayPathValue.replaceName(pCellVectorColorsArrayNameValue));
    resultOutputActions.value().appendAction(std::move(action));
  }

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> ComputeVectorColorsFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ComputeVectorColorsInputValues inputValues;

  inputValues.use_mask = filterArgs.value<bool>(k_UseMask_Key);
  inputValues.vectors_array_path = filterArgs.value<DataPath>(k_VectorsArrayPath_Key);
  inputValues.mask_array_path = filterArgs.value<DataPath>(k_MaskArrayPath_Key);
  inputValues.cell_vector_colors_array_path = inputValues.vectors_array_path.replaceName(filterArgs.value<std::string>(k_CellVectorColorsArrayName_Key));

  return ComputeVectorColors(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

namespace
{
namespace simpl
{
constexpr StringLiteralType k_UseGoodVoxelsKey = "UseGoodVoxels";
constexpr StringLiteralType k_VectorsArrayPathKey = "VectorsArrayPath";
constexpr StringLiteralType k_GoodVoxelsArrayPathKey = "GoodVoxelsArrayPath";
constexpr StringLiteralType k_CellVectorColorsArrayNameKey = "CellVectorColorsArrayName";
} // namespace simpl
} // namespace

Result<Arguments> ComputeVectorColorsFilter::FromSIMPLJson(const nlohmann::json& json)
{
  Arguments args = ComputeVectorColorsFilter().getDefaultArguments();

  std::vector<Result<>> results;

  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::LinkedBooleanFilterParameterConverter>(args, json, simpl::k_UseGoodVoxelsKey, k_UseMask_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_VectorsArrayPathKey, k_VectorsArrayPath_Key));
  results.push_back(simpl_conversion::ConvertParameter<simpl_conversion::DataArraySelectionFilterParameterConverter>(args, json, simpl::k_GoodVoxelsArrayPathKey, k_MaskArrayPath_Key));
  results.push_back(
      simpl_conversion::ConvertParameter<simpl_conversion::LinkedPathCreationFilterParameterConverter>(args, json, simpl::k_CellVectorColorsArrayNameKey, k_CellVectorColorsArrayName_Key));

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
