#include "ReshapeDataArrayFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/ReshapeDataArray.hpp"

#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/DataStructure/INeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateNeighborListAction.hpp"
#include "simplnx/Filter/Actions/CreateStringArrayAction.hpp"
#include "simplnx/Filter/Actions/DeleteDataAction.hpp"
#include "simplnx/Filter/Actions/RenameDataAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/DynamicTableParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"

using namespace nx::core;

namespace nx::core
{
//------------------------------------------------------------------------------
std::string ReshapeDataArrayFilter::name() const
{
  return FilterTraits<ReshapeDataArrayFilter>::name;
}

//------------------------------------------------------------------------------
std::string ReshapeDataArrayFilter::className() const
{
  return FilterTraits<ReshapeDataArrayFilter>::className;
}

//------------------------------------------------------------------------------
Uuid ReshapeDataArrayFilter::uuid() const
{
  return FilterTraits<ReshapeDataArrayFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string ReshapeDataArrayFilter::humanName() const
{
  return "Reshape Data Array";
}

//------------------------------------------------------------------------------
std::vector<std::string> ReshapeDataArrayFilter::defaultTags() const
{
  return {className(), "Create", "Data Structure", "Data Array", "Reshape", "transform", "morph", "adjust", "change", "modify", "resize", "tuple"};
}

//------------------------------------------------------------------------------
Parameters ReshapeDataArrayFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameters"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_InputArrayKey, "Input Array", "The input array that will be reshaped.", DataPath({"Data"}), GetAllArrayTypes(), GetAllDataTypes()));

  {
    DynamicTableInfo tableInfo;
    tableInfo.setRowsInfo(DynamicTableInfo::StaticVectorInfo(1));
    tableInfo.setColsInfo(DynamicTableInfo::DynamicVectorInfo(1, "DIM {}"));

    params.insert(std::make_unique<DynamicTableParameter>(k_TupleDims_Key, "New Tuple Dimensions (Slowest to Fastest Dimensions)",
                                                          "Slowest to Fastest Dimensions. Note this might be opposite displayed by an image geometry.", tableInfo));
  }

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType ReshapeDataArrayFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType ReshapeDataArrayFilter::clone() const
{
  return std::make_unique<ReshapeDataArrayFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult ReshapeDataArrayFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                               const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto inputArrayPath = filterArgs.value<DataPath>(k_InputArrayKey);
  auto tupleDimsData = filterArgs.value<DynamicTableParameter::ValueType>(k_TupleDims_Key);

  nx::core::Result<OutputActions> resultOutputActions;

  auto dimensions = ConvertDimensions(tupleDimsData.at(0), "Tuple", ZeroDimensionPolicy::Reject, LegacyDimensionCheck::Zero, to_underlying(ReshapeDataArray::ErrorCodes::NonPositiveTupleDimValue));
  if(dimensions.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(dimensions))};
  }
  const ShapeType& tDims = dimensions.value();
  auto target = TupleShapeType::Create(tDims, inputArrayPath.toString());
  if(target.invalid())
  {
    return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(target))};
  }

  const auto& inputArray = dataStructure.getDataRefAs<IArray>(inputArrayPath);
  auto inputArrayTupleShape = inputArray.getTupleShape();
  if(inputArrayTupleShape.compareShape(target.value()) == ShapeComparison::Equal)
  {
    return MakePreflightErrorResult(
        to_underlying(ReshapeDataArray::ErrorCodes::TupleShapesEqual),
        fmt::format("The chosen tuple shape [{}] is the same shape as the input array's tuple shape [{}].  Please choose a differing tuple shape.", fmt::join(tDims, ","), fmt::join(tDims, ",")));
  }

  // Reshape the array
  auto inputArrayType = inputArray.getArrayType();
  auto outputArrayPath = inputArrayPath.getParent().createChildPath(fmt::format(".{}", inputArrayPath.getTargetName()));
  if(inputArrayType == IArray::ArrayType::DataArray)
  {
    const auto& inputDataArray = dataStructure.getDataRefAs<IDataArray>(inputArrayPath);
    resultOutputActions.value().appendAction(std::make_unique<CreateArrayAction>(inputDataArray.getDataType(), target.value(), inputDataArray.getComponentShape(), outputArrayPath));
  }
  else if(inputArrayType == IArray::ArrayType::NeighborListArray)
  {
    const auto& inputNeighborList = dataStructure.getDataRefAs<INeighborList>(inputArrayPath);
    resultOutputActions.value().appendAction(std::make_unique<CreateNeighborListAction>(inputNeighborList.getDataType(), target.value(), outputArrayPath));
  }
  else
  {
    resultOutputActions.value().appendAction(std::make_unique<CreateStringArrayAction>(target.value(), outputArrayPath));
  }

  resultOutputActions.value().appendDeferredAction(std::make_unique<DeleteDataAction>(inputArrayPath));
  resultOutputActions.value().appendDeferredAction(std::make_unique<RenameDataAction>(outputArrayPath, inputArrayPath.getTargetName()));

  return {.output_actions = std::move(resultOutputActions)};
}

//------------------------------------------------------------------------------
Result<> ReshapeDataArrayFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                             const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  ReshapeDataArrayInputValues inputValues;
  inputValues.input_array_path = filterArgs.value<DataPath>(k_InputArrayKey);
  inputValues.tuple_dims = filterArgs.value<DynamicTableParameter::ValueType>(k_TupleDims_Key);

  return ReshapeDataArray(dataStructure, messageHandler, shouldCancel, &inputValues)();
}
} // namespace nx::core
