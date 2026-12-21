#include "SplitDataArrayByTupleFilter.hpp"

#include <algorithm>
#include <limits>
#include <optional>
#include <ranges>

#include "SimplnxCore/Filters/Algorithms/SplitDataArrayByTuple.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateAttributeMatrixAction.hpp"
#include "simplnx/Filter/Actions/CreateDataGroupAction.hpp"
#include "simplnx/Filter/Actions/CreateNeighborListAction.hpp"
#include "simplnx/Filter/Actions/CreateStringArrayAction.hpp"
#include "simplnx/Filter/Actions/DeleteDataAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/AttributeMatrixSelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/DynamicTableParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

using namespace nx::core;

namespace
{
struct ConvertHexGridToSquareGridFilterCache
{
  std::vector<DataPath> output_array_paths;
};

// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables) Unsynchronized per-instance header cache pending replacement in #1876.
std::atomic_int32_t SInstanceId = 0;
std::map<int32, ConvertHexGridToSquareGridFilterCache> SHeaderCache;
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

constexpr usize k_MaxDisplayPaths = 5; // (must be >= 3 to show ellipsis)

std::vector<std::string> DataPathsToStrings(const std::vector<DataPath>& dataPaths)
{
  std::vector<std::string> dataPathsStrs;
  std::ranges::transform(dataPaths, std::back_inserter(dataPathsStrs), [](const DataPath& dp) { return dp.toString(); });
  return dataPathsStrs;
}

template <typename T>
std::string ValuesToString(const std::vector<T>& values, const std::string& token = " x ")
{
  std::vector<std::string> shapeStrs;
  std::transform(values.cbegin(), values.cend(), std::back_inserter(shapeStrs), [](T val) { return std::to_string(val); });
  std::vector<std::string_view> shapeStrViews(shapeStrs.begin(), shapeStrs.end());
  return string_utilities::Join(shapeStrViews, token);
}

std::string ValuesToString(const TupleShapeType& shape)
{
  return shape.getNumberOfTuples().has_value() ? ValuesToString(shape.requireDimensions()) : "Execution-dependent";
}

std::vector<std::string> CreateDisplayPaths(const std::vector<std::string>& paths, const std::vector<TupleShapeType>& tupleShapes)
{
  std::vector<std::string> displayPaths;
  const usize totalPaths = paths.size();
  if(totalPaths > k_MaxDisplayPaths && k_MaxDisplayPaths >= 3)
  {
    const usize headCount = (k_MaxDisplayPaths - 1) / 2;
    const usize tailCount = k_MaxDisplayPaths - headCount - 1;
    displayPaths.reserve(k_MaxDisplayPaths);
    for(usize i = 0; i < headCount; ++i)
    {
      displayPaths.push_back(fmt::format("{} ({})", paths[i], ValuesToString(tupleShapes[i])));
    }
    displayPaths.emplace_back("...");
    for(usize i = totalPaths - tailCount; i < totalPaths; ++i)
    {
      displayPaths.push_back(fmt::format("{} ({})", paths[i], ValuesToString(tupleShapes[i])));
    }
  }
  else
  {
    for(usize i = 0; i < paths.size(); ++i)
    {
      displayPaths.push_back(fmt::format("{} ({})", paths[i], ValuesToString(tupleShapes[i])));
    }
  }

  return displayPaths;
}

Result<usize> CommonMultiplier(const std::vector<usize>& dividend, const std::vector<usize>& divisor, usize dim)
{
  // 1) Basic sanity
  if(dividend.empty() || divisor.empty())
  {
    return MakeErrorResult<usize>(-1000, fmt::format("The input array tuple shape ({}) or the selected tuple shape ({}) is empty.", ValuesToString(dividend), ValuesToString(divisor)));
  }
  if(dividend.size() != divisor.size())
  {
    return MakeErrorResult<usize>(-1002, fmt::format("The selected tuple shape and the input array tuple shape must have the same number of dimensions. "
                                                     "The selected tuple shape has {} and the input array tuple shape has {}.",
                                                     divisor.size(), dividend.size()));
  }
  if(dim >= dividend.size())
  {
    return MakeErrorResult<usize>(-1003, fmt::format("Dimension {} out of range [0, {})", dim, dividend.size()));
  }

  for(usize i = 0; i < dividend.size(); ++i)
  {
    if(i == dim)
    {
      continue;
    }
    if(dividend[i] != divisor[i])
    {
      return MakeErrorResult<usize>(-1004, fmt::format("This filter splits tuples along a single dimension only, so all other dimensions must remain unchanged.\n"
                                                       "Input tuple shape    = {}\n"
                                                       "Requested tuple shape = {}\n"
                                                       "Chosen Split Dimension = {}\n"
                                                       "Mismatch at dimension {}: got {} but expected {}.",
                                                       ValuesToString(dividend), ValuesToString(divisor), dim, i, dividend[i], divisor[i]));
    }
  }

  const auto d = divisor[dim];
  if(d == 0)
  {
    return MakeErrorResult<usize>(-1005, fmt::format("The selected tuple shape has the value 0 at dimension {}. All values must be 1 or more.", dim));
  }

  const auto v = dividend[dim];
  if(v % d != 0)
  {
    return MakeErrorResult<usize>(-1006,
                                  fmt::format("The input array tuple shape has the value {} at dimension {}. This value cannot be divided evenly by the selected tuple shape value {}.", v, dim, d));
  }

  return {v / d};
}

Result<> PreflightDataGroupOutput(SplitDataArrayByTuple::OutputContainer outputContainer, const DataPath& inputArrayPath, const DataPath& newDataGroupPath, const DataPath& existingDataGroupPath,
                                  const TupleShapeType& inputArrayTupleShape, const std::vector<std::vector<float64>>& splitDimensionCounts, usize splitDimension,
                                  std::vector<TupleShapeType>& splitArrayTupleShapes, std::vector<DataPath>& arrayPaths, std::vector<IFilter::PreflightValue>& preflightUpdatedValues)
{
  splitArrayTupleShapes.reserve(splitDimensionCounts.size());
  const auto inputDims = inputArrayTupleShape.dimensions();
  std::vector<usize> splitDimensionCountsUSize;
  splitDimensionCountsUSize.reserve(splitDimensionCounts.size());

  usize splitCountsTotal = 0;
  for(usize i = 0; i < splitDimensionCounts.size(); ++i)
  {
    const auto& row = splitDimensionCounts[i];
    if(row.size() > 1)
    {
      return MakeErrorResult(
          to_underlying(SplitDataArrayByTuple::ErrorCodes::MultiDimensionalSplitCount),
          fmt::format("Split Array {} contains a multi-dimensional split dimension count ({}).  The split dimension count should be a single dimension.", i, ValuesToString(row, "x")));
    }

    auto dimensions = ConvertDimensions(row, fmt::format("Split Array {} tuple", i), ZeroDimensionPolicy::Reject, LegacyDimensionCheck::NonPositive,
                                        to_underlying(SplitDataArrayByTuple::ErrorCodes::SplitCountLessThanZero));
    if(dimensions.invalid())
    {
      return ConvertResult(std::move(dimensions));
    }
    const usize splitCount = dimensions.value()[0];
    splitDimensionCountsUSize.push_back(splitCount);
  }

  for(usize index = 0; index < splitDimensionCountsUSize.size(); ++index)
  {
    const usize splitCount = splitDimensionCountsUSize[index];
    if(splitCount > std::numeric_limits<usize>::max() - splitCountsTotal)
    {
      return MakeErrorResult(dimension_conversion::k_SplitSumOverflow,
                             fmt::format("Split count {} at row {} plus preceding count {} exceeds {}. Use split counts whose sum equals the input extent {}.", splitCount, index, splitCountsTotal,
                                         std::numeric_limits<usize>::max(), inputDims.has_value() ? std::to_string((*inputDims)[splitDimension]) : "Execution-dependent"));
    }
    splitCountsTotal += splitCount;
  }

  if(inputDims.has_value() && splitCountsTotal != (*inputDims)[splitDimension])
  {
    return MakeErrorResult(to_underlying(SplitDataArrayByTuple::ErrorCodes::SplitCountSumNotEqual),
                           fmt::format("The sum of your Split Dimension Counts ({} = {}) does not equal the input array's tuple count for dimension {} ({}).",
                                       ValuesToString(splitDimensionCountsUSize, "+"), splitCountsTotal, splitDimension, (*inputDims)[splitDimension]));
  }

  arrayPaths.reserve(splitDimensionCountsUSize.size());
  for(usize i = 0; i < splitDimensionCountsUSize.size(); i++)
  {
    if(inputDims.has_value())
    {
      auto outputDims = inputArrayTupleShape.copyDimensions();
      outputDims[splitDimension] = splitDimensionCountsUSize[i];
      splitArrayTupleShapes.emplace_back(outputDims);
    }
    else
    {
      splitArrayTupleShapes.push_back(TupleShapeType::ExecutionDependent());
    }
    std::string arrayName = inputArrayPath.getTargetName() + "_" + string_utilities::GenerateIndexString(static_cast<int32>(i) + 1, static_cast<int32>(splitDimensionCountsUSize.size()));
    if(outputContainer == SplitDataArrayByTuple::OutputContainer::NewDataGroup)
    {
      arrayPaths.push_back(newDataGroupPath.createChildPath(arrayName));
    }
    else
    {
      arrayPaths.push_back(existingDataGroupPath.createChildPath(arrayName));
    }
  }

  // Output array paths to preflight updated values
  auto arrayPathsStrs = DataPathsToStrings(arrayPaths);
  std::vector<std::string> displayPaths = CreateDisplayPaths(arrayPathsStrs, splitArrayTupleShapes);
  std::vector<std::string_view> displayPathsViews(displayPaths.begin(), displayPaths.end());
  preflightUpdatedValues.push_back({fmt::format("Created Split Arrays ({}): ", displayPaths.size()), fmt::format("{}", string_utilities::Join(displayPathsViews, "\n"))});
  return {};
}

Result<> PreflightAttrMatrixOutput(SplitDataArrayByTuple::OutputContainer outputContainer, const DataPath& inputArrayPath, const DataPath& newAttrMatrixPath, const DataPath& existingAttrMatrixPath,
                                   const TupleShapeType& inputArrayTupleShape, const std::vector<float64>& newAttrMatrixTupleShape, usize splitDimension, const DataStructure& dataStructure,
                                   std::vector<DataPath>& arrayPaths, std::vector<TupleShapeType>& tupleShapes, std::vector<IFilter::PreflightValue>& preflightUpdatedValues)
{
  auto tupleShape = TupleShapeType::ExecutionDependent();
  if(outputContainer == SplitDataArrayByTuple::OutputContainer::NewAttrMatrix)
  {
    auto dimensions = ConvertDimensions(newAttrMatrixTupleShape, "Attribute matrix tuple", ZeroDimensionPolicy::Reject, LegacyDimensionCheck::NonPositive,
                                        to_underlying(SplitDataArrayByTuple::ErrorCodes::AttrMatrixTupleShapeNegative));
    if(dimensions.invalid())
    {
      return ConvertResult(std::move(dimensions));
    }
    auto target = TupleShapeType::Create(dimensions.value(), newAttrMatrixPath.toString());
    if(target.invalid())
    {
      return ConvertResult(std::move(target));
    }
    tupleShape = std::move(target.value());
  }
  else
  {
    const auto& existingAttrMatrix = dataStructure.getDataRefAs<AttributeMatrix>(existingAttrMatrixPath);
    tupleShape = existingAttrMatrix.getShape();
  }

  // The number of output paths depends on the ratio of the two known extents.
  if(!inputArrayTupleShape.getNumberOfTuples().has_value() || !tupleShape.getNumberOfTuples().has_value())
  {
    return MakeErrorResult(to_underlying(SplitDataArrayByTuple::ErrorCodes::AttrMatrixTupleShapeNoCommonMultiplier),
                           fmt::format("Cannot determine how many arrays to create from '{}' until the input and destination tuple shapes are known. Select New Data Group or Existing Data Group and "
                                       "enter Split Dimension Counts to specify the outputs during preflight.",
                                       inputArrayPath.toString()));
  }
  auto result = CommonMultiplier(inputArrayTupleShape.requireDimensions(), tupleShape.requireDimensions(), splitDimension);
  if(result.invalid())
  {
    return MakeErrorResult(to_underlying(SplitDataArrayByTuple::ErrorCodes::AttrMatrixTupleShapeNoCommonMultiplier),
                           fmt::format("The selected tuple shape ({0}) cannot cleanly split the input array '{1}' tuple shape ({2}) along dimension {3}.\n\n"
                                       "{4}",
                                       ValuesToString(tupleShape), inputArrayPath.toString(), ValuesToString(inputArrayTupleShape), splitDimension, result.errors()[0].message));
  }
  const usize numOfAttrMatrixSplitArrays = result.value();
  if(numOfAttrMatrixSplitArrays == 0)
  {
    return MakeErrorResult(to_underlying(SplitDataArrayByTuple::ErrorCodes::EmptySplitDimension),
                           fmt::format("Input array '{}' has extent 0 on split dimension {}. Check the input shape and split dimension.", inputArrayPath.toString(), splitDimension));
  }
  if(numOfAttrMatrixSplitArrays > static_cast<usize>(std::numeric_limits<int32>::max()))
  {
    return MakeErrorResult(to_underlying(SplitDataArrayByTuple::ErrorCodes::AttrMatrixTupleShapeNoCommonMultiplier),
                           fmt::format("Splitting '{}' would produce {} arrays. Choose dimensions that produce between 1 and {} arrays.", inputArrayPath.toString(), numOfAttrMatrixSplitArrays,
                                       std::numeric_limits<int32>::max()));
  }

  arrayPaths.reserve(numOfAttrMatrixSplitArrays);
  tupleShapes.reserve(numOfAttrMatrixSplitArrays);
  for(usize i = 0; i < numOfAttrMatrixSplitArrays; i++)
  {
    std::string arrayName = inputArrayPath.getTargetName() + "_" + string_utilities::GenerateIndexString(static_cast<int32>(i) + 1, static_cast<int32>(numOfAttrMatrixSplitArrays));
    if(outputContainer == SplitDataArrayByTuple::OutputContainer::NewAttrMatrix)
    {
      arrayPaths.push_back(newAttrMatrixPath.createChildPath(arrayName));
    }
    else
    {
      arrayPaths.push_back(existingAttrMatrixPath.createChildPath(arrayName));
    }
  }

  tupleShapes = std::vector<TupleShapeType>(numOfAttrMatrixSplitArrays, tupleShape);

  // Output array paths to preflight updated values
  auto arrayPathsStrs = DataPathsToStrings(arrayPaths);
  std::vector<std::string> displayPaths = CreateDisplayPaths(arrayPathsStrs, tupleShapes);
  std::vector<std::string_view> displayPathsViews(displayPaths.begin(), displayPaths.end());
  preflightUpdatedValues.push_back({fmt::format("Created Split Arrays ({}): ", displayPaths.size()), fmt::format("{}", string_utilities::Join(displayPathsViews, "\n"))});
  return {};
}
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
SplitDataArrayByTupleFilter::SplitDataArrayByTupleFilter()
: m_InstanceId(SInstanceId.fetch_add(1))
{
  SHeaderCache[m_InstanceId] = {};
}

//------------------------------------------------------------------------------
SplitDataArrayByTupleFilter::~SplitDataArrayByTupleFilter() noexcept
{
  SHeaderCache.erase(m_InstanceId);
}

//------------------------------------------------------------------------------
std::string SplitDataArrayByTupleFilter::name() const
{
  return FilterTraits<SplitDataArrayByTupleFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string SplitDataArrayByTupleFilter::className() const
{
  return FilterTraits<SplitDataArrayByTupleFilter>::className;
}

//------------------------------------------------------------------------------
Uuid SplitDataArrayByTupleFilter::uuid() const
{
  return FilterTraits<SplitDataArrayByTupleFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string SplitDataArrayByTupleFilter::humanName() const
{
  return "Split Data Array (By Tuple)";
}

//------------------------------------------------------------------------------
std::vector<std::string> SplitDataArrayByTupleFilter::defaultTags() const
{
  return {className(), "Core", "Split", "Data", "Tuple"};
}

//------------------------------------------------------------------------------
Parameters SplitDataArrayByTupleFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_DataArrayPath_Key, "Data Array", "The data array to split by tuples.", DataPath{}, GetAllArrayTypes(), GetAllDataTypes()));
  params.insertLinkableParameter(std::make_unique<ChoicesParameter>(k_OutputContainer, "Output Container", "Set the output container where the output split arrays will be stored.",
                                                                    static_cast<ChoicesParameter::ValueType>(SplitDataArrayByTuple::OutputContainer::NewDataGroup),
                                                                    ChoicesParameter::ChoicesType{"New Data Group", "Existing Data Group", "New Attribute Matrix", "Existing Attribute Matrix"}));
  params.insert(std::make_unique<BoolParameter>(k_DeleteOriginal_Key, "Remove Original Array", "Whether or not to remove the original data array after splitting", false));

  params.insert(std::make_unique<NumberParameter<uint64>>(k_SplitDimension_Key, "Split Dimension", "The tuple shape dimension to split the arrays from the input data array.", 0));
  {
    DynamicTableInfo tableInfo;
    tableInfo.setRowsInfo(DynamicTableInfo::DynamicVectorInfo(2, "Split Data Array {}"));
    tableInfo.setColsInfo(DynamicTableInfo::StaticVectorInfo({"Split Dimension Count"}));
    params.insert(std::make_unique<DynamicTableParameter>(k_SplitDimensionCounts_Key, "Split Arrays: Split Dimension Counts",
                                                          "How many tuples each output array should contain along the split "
                                                          "dimension only.\n\n"
                                                          "• Enter one value per row; each row becomes a new split array.\n"
                                                          "• The sum of all rows **must equal** the number of tuples in the "
                                                          "input array’s split dimension.\n\n"
                                                          "Example: If the input array’s tuple shape is `(100 × 200 × 300)` and the "
                                                          "filter is splitting along the **first** dimension (100), then Split Dimension Counts "
                                                          "of `60 | 25 | 15` creates three output arrays whose tuple shapes are "
                                                          "`(60 × 200 × 300)`, `(25 × 200 × 300)`, and `(15 × 200 × 300)` "
                                                          "respectively.",
                                                          tableInfo));
  }

  params.insertSeparator(Parameters::Separator{"Output Parameter(s)"});
  params.insert(std::make_unique<DataGroupCreationParameter>(k_NewDataGroupPath, "New Data Group", "The path to the newly created data group where the output split arrays will be stored.",
                                                             DataPath({"Split Arrays"})));
  params.insert(std::make_unique<DataGroupSelectionParameter>(k_ExistingDataGroupPath, "Existing Data Group", "The path to the existing data group where the output split arrays will be stored.",
                                                              DataPath{}, DataGroupSelectionParameter::AllowedTypeSetType{BaseGroup::GroupType::DataGroup}));
  params.insert(std::make_unique<DataGroupCreationParameter>(k_NewAttributeMatrixPath, "New Attribute Matrix",
                                                             "The path to the newly created attribute matrix where the output split arrays will be stored.", DataPath({"Split Arrays"})));
  params.insert(std::make_unique<AttributeMatrixSelectionParameter>(k_ExistingAttributeMatrixPath, "Existing Attribute Matrix",
                                                                    "The path to the existing attribute matrix where the output split arrays will be stored.", DataPath()));
  {
    DynamicTableInfo tableInfo;
    tableInfo.setRowsInfo(DynamicTableInfo::StaticVectorInfo(1));
    tableInfo.setColsInfo(DynamicTableInfo::DynamicVectorInfo(1, "Tuple Dim {}"));
    params.insert(std::make_unique<DynamicTableParameter>(k_AttrMatrixTupleShape_Key, "Output Attribute Matrix Tuple Shape", "The tuple shape for the output attribute matrix.", tableInfo));
  }

  params.linkParameters(k_OutputContainer, k_NewDataGroupPath, static_cast<ChoicesParameter::ValueType>(SplitDataArrayByTuple::OutputContainer::NewDataGroup));
  params.linkParameters(k_OutputContainer, k_SplitDimensionCounts_Key, static_cast<ChoicesParameter::ValueType>(SplitDataArrayByTuple::OutputContainer::NewDataGroup));
  params.linkParameters(k_OutputContainer, k_ExistingDataGroupPath, static_cast<ChoicesParameter::ValueType>(SplitDataArrayByTuple::OutputContainer::ExistingDataGroup));
  params.linkParameters(k_OutputContainer, k_SplitDimensionCounts_Key, static_cast<ChoicesParameter::ValueType>(SplitDataArrayByTuple::OutputContainer::ExistingDataGroup));
  params.linkParameters(k_OutputContainer, k_NewAttributeMatrixPath, static_cast<ChoicesParameter::ValueType>(SplitDataArrayByTuple::OutputContainer::NewAttrMatrix));
  params.linkParameters(k_OutputContainer, k_AttrMatrixTupleShape_Key, static_cast<ChoicesParameter::ValueType>(SplitDataArrayByTuple::OutputContainer::NewAttrMatrix));
  params.linkParameters(k_OutputContainer, k_ExistingAttributeMatrixPath, static_cast<ChoicesParameter::ValueType>(SplitDataArrayByTuple::OutputContainer::ExistingAttrMatrix));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType SplitDataArrayByTupleFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType SplitDataArrayByTupleFilter::clone() const
{
  return std::make_unique<SplitDataArrayByTupleFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult SplitDataArrayByTupleFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                    const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pInputArrayPath = filterArgs.value<ArraySelectionParameter::ValueType>(k_DataArrayPath_Key);
  auto pRemoveOriginal = filterArgs.value<bool>(k_DeleteOriginal_Key);
  auto pSplitDimension = filterArgs.value<NumberParameter<uint64>::ValueType>(k_SplitDimension_Key);
  auto pSplitDimensionCounts = filterArgs.value<DynamicTableParameter::ValueType>(k_SplitDimensionCounts_Key);
  auto pOutputContainer = static_cast<SplitDataArrayByTuple::OutputContainer>(filterArgs.value<ChoicesParameter::ValueType>(k_OutputContainer));
  auto pNewDataGroupPath = filterArgs.value<DataGroupCreationParameter::ValueType>(k_NewDataGroupPath);
  auto pExistingDataGroupPath = filterArgs.value<DataGroupSelectionParameter::ValueType>(k_ExistingDataGroupPath);
  auto pNewAttrMatrixPath = filterArgs.value<DataGroupCreationParameter::ValueType>(k_NewAttributeMatrixPath);
  auto pExistingAttrMatrixPath = filterArgs.value<AttributeMatrixSelectionParameter::ValueType>(k_ExistingAttributeMatrixPath);
  auto pNewAttrMatrixTupleShape = filterArgs.value<DynamicTableParameter::ValueType>(k_AttrMatrixTupleShape_Key);

  PreflightResult preflightResult;
  nx::core::Result<OutputActions> resultOutputActions;
  std::vector<PreflightValue> preflightUpdatedValues;

  const auto& inputArray = dataStructure.getDataRefAs<IArray>(pInputArrayPath);

  const auto inputTupleShape = inputArray.getTupleShape();
  const auto inputDims = inputTupleShape.dimensions();
  // Output input array's tuple shape to preflight updated values
  std::vector<std::string> displayPaths = CreateDisplayPaths({pInputArrayPath.toString()}, {inputTupleShape});
  std::vector<std::string_view> displayPathsViews(displayPaths.begin(), displayPaths.end());
  preflightUpdatedValues.push_back({"Input Array", string_utilities::Join(displayPathsViews, "\n")});

  std::vector<DataPath> arrayPaths;
  std::vector<TupleShapeType> tupleShapes;

  if(inputDims.has_value() && pSplitDimension >= inputDims->size())
  {
    return {.output_actions = MakeErrorResult<OutputActions>(
                to_underlying(SplitDataArrayByTuple::ErrorCodes::SplitDimOutOfRange),
                fmt::format("The chosen Split Dimension ({}) is not a dimension of the input array '{}', which has tuple shape ({}). {}", pSplitDimension, pInputArrayPath.toString(),
                            ValuesToString(inputTupleShape),
                            inputDims->empty() ? "Select an input array with at least one tuple dimension." : fmt::format("Enter a Split Dimension from 0 to {}.", inputDims->size() - 1))),
            .output_values = preflightUpdatedValues};
  }

  auto splitDimension = static_cast<usize>(pSplitDimension);

  if(pOutputContainer == SplitDataArrayByTuple::OutputContainer::NewDataGroup || pOutputContainer == SplitDataArrayByTuple::OutputContainer::ExistingDataGroup)
  {
    // Outputting to data group
    auto result = PreflightDataGroupOutput(pOutputContainer, pInputArrayPath, pNewDataGroupPath, pExistingDataGroupPath, inputTupleShape, pSplitDimensionCounts, splitDimension, tupleShapes,
                                           arrayPaths, preflightUpdatedValues);
    if(result.invalid())
    {
      return {.output_actions = ConvertResultTo<OutputActions>(std::move(result), {}), .output_values = preflightUpdatedValues};
    }

    if(pOutputContainer == SplitDataArrayByTuple::OutputContainer::NewDataGroup)
    {
      resultOutputActions.value().appendAction(std::make_unique<CreateDataGroupAction>(pNewDataGroupPath));
    }
  }
  else
  {
    // Outputting to attribute matrix
    auto result = PreflightAttrMatrixOutput(pOutputContainer, pInputArrayPath, pNewAttrMatrixPath, pExistingAttrMatrixPath, inputTupleShape, pNewAttrMatrixTupleShape[0], splitDimension, dataStructure,
                                            arrayPaths, tupleShapes, preflightUpdatedValues);
    if(result.invalid())
    {
      return {.output_actions = ConvertResultTo<OutputActions>(std::move(result), {}), .output_values = preflightUpdatedValues};
    }

    if(pOutputContainer == SplitDataArrayByTuple::OutputContainer::NewAttrMatrix)
    {
      resultOutputActions.value().appendAction(std::make_unique<CreateAttributeMatrixAction>(pNewAttrMatrixPath, tupleShapes[0]));
    }
  }

  // Create the split arrays
  const auto arrayType = inputArray.getArrayType();
  for(usize i = 0; i < arrayPaths.size(); ++i)
  {
    if(arrayType == IArray::ArrayType::DataArray)
    {
      const auto* iInputDataArrayPtr = dynamic_cast<const IDataArray*>(&inputArray);
      ShapeType cDims = iInputDataArrayPtr->getComponentShape();
      resultOutputActions.value().appendAction(std::make_unique<CreateArrayAction>(iInputDataArrayPtr->getDataType(), tupleShapes[i], cDims, arrayPaths[i]));
    }
    else if(arrayType == IArray::ArrayType::NeighborListArray)
    {
      const auto* iInputNeighborListPtr = dynamic_cast<const INeighborList*>(&inputArray);
      resultOutputActions.value().appendAction(std::make_unique<CreateNeighborListAction>(iInputNeighborListPtr->getDataType(), tupleShapes[i], arrayPaths[i]));
    }
    else
    {
      resultOutputActions.value().appendAction(std::make_unique<CreateStringArrayAction>(tupleShapes[i], arrayPaths[i]));
    }
  }

  // Remove the original input array
  if(pRemoveOriginal)
  {
    resultOutputActions.value().appendDeferredAction(std::make_unique<DeleteDataAction>(pInputArrayPath, DeleteDataAction::DeleteType::JustObject));
  }

  SHeaderCache[m_InstanceId].output_array_paths = arrayPaths;

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> SplitDataArrayByTupleFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                  const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  SplitDataArrayByTupleInputValues inputValues;
  inputValues.input_array_path = filterArgs.value<ArraySelectionParameter::ValueType>(k_DataArrayPath_Key);
  inputValues.output_array_paths = SHeaderCache[m_InstanceId].output_array_paths;
  inputValues.split_dimension = filterArgs.value<NumberParameter<uint64>::ValueType>(k_SplitDimension_Key);
  return SplitDataArrayByTuple(dataStructure, messageHandler, shouldCancel, &inputValues)();
}
} // namespace nx::core
