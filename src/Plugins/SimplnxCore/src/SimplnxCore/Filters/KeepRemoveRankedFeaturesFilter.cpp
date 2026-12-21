#include "KeepRemoveRankedFeaturesFilter.hpp"

#include "SimplnxCore/Filters/Algorithms/KeepRemoveRankedFeatures.hpp"

#include "simplnx/Common/DataTypeUtilities.hpp"
#include "simplnx/Common/TypeTraits.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/DataGroupUtilities.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"

#include <cmath>
#include <functional>
#include <numeric>

using namespace nx::core;

namespace
{
constexpr int32 k_NotEnoughFeatures = -78101;
constexpr int32 k_PercentOutOfRange = -78102;
constexpr int32 k_ZeroNumFeatures = -78103;
constexpr int32 k_TupleCountMismatch = -78104;
constexpr int32 k_NumFeaturesClamped = -78120;
constexpr int32 k_PercentRoundedToZero = -78121;
constexpr int32 k_NothingFlagged = -78123;
constexpr int32 k_EverythingFlagged = -78124;
} // namespace

namespace nx::core
{
//------------------------------------------------------------------------------
std::string KeepRemoveRankedFeaturesFilter::name() const
{
  return FilterTraits<KeepRemoveRankedFeaturesFilter>::name.str();
}

//------------------------------------------------------------------------------
std::string KeepRemoveRankedFeaturesFilter::className() const
{
  return FilterTraits<KeepRemoveRankedFeaturesFilter>::className;
}

//------------------------------------------------------------------------------
Uuid KeepRemoveRankedFeaturesFilter::uuid() const
{
  return FilterTraits<KeepRemoveRankedFeaturesFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string KeepRemoveRankedFeaturesFilter::humanName() const
{
  return "Keep/Remove Ranked Features";
}

//------------------------------------------------------------------------------
std::vector<std::string> KeepRemoveRankedFeaturesFilter::defaultTags() const
{
  return {className(), "Processing", "Cleanup", "Threshold", "Rank", "Percentile", "Feature Removal"};
}

//------------------------------------------------------------------------------
Parameters KeepRemoveRankedFeaturesFilter::parameters() const
{
  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Parameter(s)"});
  params.insert(std::make_unique<ChoicesParameter>(k_Operation_Key, "Operation", "Whether the ranked Features are the ones to [0] keep or the ones to [1] remove", to_underlying(RankOperation::Keep),
                                                   ChoicesParameter::ChoicesType{"Keep Selected Features", "Remove Selected Features"}));
  params.insert(std::make_unique<ChoicesParameter>(k_RankFrom_Key, "Rank From", "Whether to rank from the [0] largest or [1] smallest value of the ranking array",
                                                   to_underlying(RankDirection::Largest), ChoicesParameter::ChoicesType{"Largest", "Smallest"}));
  params.insertLinkableParameter(std::make_unique<ChoicesParameter>(
      k_Criterion_Key, "Selection Criterion", "How many Features to select: [0] an exact count, [1] a percentage of the Feature count, or [2] a percentage of the summed ranking value",
      to_underlying(RankCriterion::FeatureCount), ChoicesParameter::ChoicesType{"Feature Count", "Percent of Feature Count", "Percent of Summed Value"}));
  params.insert(std::make_unique<NumberParameter<uint64>>(k_NumFeatures_Key, "Number of Features", "The exact number of Features to select", 10ULL));
  params.insert(std::make_unique<NumberParameter<float64>>(k_Percent_Key, "Percent", "The percentage to select, in the range (0, 100]", 10.0));
  params.insert(std::make_unique<BoolParameter>(k_FillRemovedFeatures_Key, "Fill-in Removed Features", "Whether or not to fill in the gaps left by the removed Features", false));

  params.insertSeparator(Parameters::Separator{"Input Geometry"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_SelectedImageGeometryPath_Key, "Selected Image Geometry", "The target geometry", DataPath{},
                                                             GeometrySelectionParameter::AllowedTypeSetType{IGeometry::Type::Image}));

  params.insertSeparator(Parameters::Separator{"Input Cell Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_CellFeatureIdsArrayPath_Key, "Cell Feature Ids", "Specifies to which Feature each Cell belongs.", DataPath({"Cell Data", "FeatureIds"}),
                                                          GetDataArrayOnlyTypes(), ArraySelectionParameter::AllowedDataTypesType{DataType::int32},
                                                          ArraySelectionParameter::AllowedComponentShapesType{{1}}));

  params.insertSeparator(Parameters::Separator{"Input Feature Data"});
  params.insert(std::make_unique<ArraySelectionParameter>(k_RankingArrayPath_Key, "Feature Ranking Array", "The scalar Feature level array used to rank the Features", DataPath{},
                                                          GetDataArrayOnlyTypes(), nx::core::GetAllNumericTypes(), ArraySelectionParameter::AllowedComponentShapesType{{1}}));
  params.insert(std::make_unique<MultiArraySelectionParameter>(k_IgnoredDataArrayPaths_Key, "Attribute Arrays to Ignore", "The list of arrays to ignore when removing Features",
                                                               MultiArraySelectionParameter::ValueType{}, MultiArraySelectionParameter::AllowedArrayTypesType{IArray::ArrayType::DataArray},
                                                               nx::core::GetAllDataTypes()));

  // Associate the Linkable Parameter(s) to the children parameters that they control
  params.linkParameters(k_Criterion_Key, k_NumFeatures_Key, std::make_any<uint64>(to_underlying(RankCriterion::FeatureCount)));
  params.linkParameters(k_Criterion_Key, k_Percent_Key, std::make_any<uint64>(to_underlying(RankCriterion::PercentOfCount)));
  params.linkParameters(k_Criterion_Key, k_Percent_Key, std::make_any<uint64>(to_underlying(RankCriterion::PercentOfSum)));

  return params;
}

//------------------------------------------------------------------------------
IFilter::VersionType KeepRemoveRankedFeaturesFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType KeepRemoveRankedFeaturesFilter::clone() const
{
  return std::make_unique<KeepRemoveRankedFeaturesFilter>();
}

//------------------------------------------------------------------------------
IFilter::PreflightResult KeepRemoveRankedFeaturesFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                       const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto pFeatureIdsArrayPathValue = filterArgs.value<DataPath>(k_CellFeatureIdsArrayPath_Key);
  auto pRankingArrayPathValue = filterArgs.value<DataPath>(k_RankingArrayPath_Key);
  auto pOperationValue = filterArgs.value<ChoicesParameter::ValueType>(k_Operation_Key);
  auto pCriterionValue = filterArgs.value<ChoicesParameter::ValueType>(k_Criterion_Key);
  auto pNumFeaturesValue = filterArgs.value<uint64>(k_NumFeatures_Key);
  auto pPercentValue = filterArgs.value<float64>(k_Percent_Key);
  auto imageGeometryPath = filterArgs.value<DataPath>(k_SelectedImageGeometryPath_Key);
  auto fillRemovedFeatures = filterArgs.value<bool>(k_FillRemovedFeatures_Key);
  auto ignoredDataArrayPaths = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_IgnoredDataArrayPaths_Key);

  auto featureIdsResult = ValidateArrayInGeometryCellData(dataStructure, imageGeometryPath, pFeatureIdsArrayPathValue, -78125, "Cell Feature Ids");
  if(featureIdsResult.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(std::move(featureIdsResult), {})};
  }

  if(fillRemovedFeatures)
  {
    auto ignoredArraysResult = ValidateArraysInGeometryCellData(dataStructure, imageGeometryPath, ignoredDataArrayPaths, -78126, "Attribute Arrays to Ignore");
    if(ignoredArraysResult.invalid())
    {
      return {.output_actions = ConvertResultTo<OutputActions>(std::move(ignoredArraysResult), {})};
    }
  }

  auto featureAttributeMatrixResult =
      ValidateFeatureAttributeMatrixInGeometry(dataStructure, imageGeometryPath, pRankingArrayPathValue.getParent(), -78127, "Feature Ranking Array", pRankingArrayPathValue);
  if(featureAttributeMatrixResult.invalid())
  {
    return {.output_actions = ConvertResultTo<OutputActions>(std::move(featureAttributeMatrixResult), {})};
  }

  // The Cell Attribute Matrix can have more than one DataPath. Use the geometry's Cell Attribute Matrix path for Feature Ids.
  const auto cellDataPath = dataStructure.getDataRefAs<ImageGeom>(imageGeometryPath).getCellDataPath();
  pFeatureIdsArrayPathValue = MapToGeometryCellDataPath(cellDataPath, pFeatureIdsArrayPathValue);

  nx::core::Result<OutputActions> resultOutputActions;

  const DataPath featureAttributeMatrixPath = pRankingArrayPathValue.getParent();
  const auto* featureAmPtr = dataStructure.getDataAs<AttributeMatrix>(featureAttributeMatrixPath);
  const auto& rankingArray = dataStructure.getDataRefAs<IDataArray>(pRankingArrayPathValue);
  const auto numTuples = rankingArray.getNumberOfTuples();
  if(numTuples.has_value() && numTuples->value < 2)
  {
    return {.output_actions = MakeErrorResult<OutputActions>(
                k_NotEnoughFeatures, fmt::format("The Feature Attribute Matrix at path '{}' holds {} tuple(s), but at least 2 are required. Tuple 0 is the unused dummy feature, so there "
                                                 "must be at least one real Feature to rank.",
                                                 featureAttributeMatrixPath.toString(), numTuples->value))};
  }
  const auto amTupleCount = featureAmPtr->getNumberOfTuples();
  if(numTuples.has_value() && amTupleCount.has_value() && numTuples->value != amTupleCount->value)
  {
    return {.output_actions =
                MakeErrorResult<OutputActions>(k_TupleCountMismatch, fmt::format("The Feature Ranking Array at path '{}' has {} tuples but its parent Attribute Matrix '{}' has {}. They must match.",
                                                                                 pRankingArrayPathValue.toString(), numTuples->value, featureAttributeMatrixPath.toString(), amTupleCount->value))};
  }

  if(pCriterionValue == to_underlying(RankCriterion::FeatureCount) && pNumFeaturesValue == 0)
  {
    return {.output_actions = MakeErrorResult<OutputActions>(k_ZeroNumFeatures, "'Number of Features' is 0, which would select no Features. Enter a value of 1 or greater.")};
  }
  if(pCriterionValue != to_underlying(RankCriterion::FeatureCount) && (pPercentValue <= 0.0 || pPercentValue > 100.0))
  {
    return {.output_actions = MakeErrorResult<OutputActions>(k_PercentOutOfRange, fmt::format("'Percent' is {}, which is outside the allowed range (0, 100].", pPercentValue))};
  }
  bool shapeMayChange = true;
  if(numTuples.has_value())
  {
    const usize numFeatures = numTuples->value - 1;
    // Resolve the selected count wherever it is knowable without reading the data, so the user sees
    // the real cut at preflight rather than discovering it at execute.
    usize resolvedCount = 0;
    bool countIsResolvable = true;

    if(pCriterionValue == to_underlying(RankCriterion::FeatureCount))
    {
      resolvedCount = static_cast<usize>(pNumFeaturesValue);
      if(resolvedCount > numFeatures)
      {
        resultOutputActions.m_warnings.push_back(
            Warning{.code = k_NumFeaturesClamped,
                    .message = fmt::format("'Number of Features' is {}, but only {} Features exist. Clamping the selection to {}.", pNumFeaturesValue, numFeatures, numFeatures)});
        resolvedCount = numFeatures;
      }
    }
    else
    {
      if(pCriterionValue == to_underlying(RankCriterion::PercentOfCount))
      {
        resolvedCount = static_cast<usize>(std::llround(pPercentValue / 100.0 * static_cast<float64>(numFeatures)));
        if(resolvedCount == 0)
        {
          resultOutputActions.m_warnings.push_back(
              Warning{.code = k_PercentRoundedToZero, .message = fmt::format("{}% of {} Features rounds to 0. Selecting 1 Feature instead.", pPercentValue, numFeatures)});
          resolvedCount = 1;
        }
      }
      else
      {
        // Percent of Summed Value depends on the actual values, so it cannot be resolved here.
        countIsResolvable = false;
      }
    }

    if(countIsResolvable)
    {
      // One uniform degenerate check covers every bad combination of operation, direction and criterion.
      const bool keep = (pOperationValue == to_underlying(RankOperation::Keep));
      const usize flaggedCount = keep ? numFeatures - resolvedCount : resolvedCount;
      if(flaggedCount == 0)
      {
        // Compaction writes a flat shape even when all rows survive. Children can have the same count with different dimensions.
        const TupleShapeType flatShape({numTuples->value});
        shapeMayChange = featureAmPtr->getShape().compareShape(flatShape) != ShapeComparison::Equal;
        for(const auto& [id, child] : *featureAmPtr)
        {
          const auto* arrayPtr = dynamic_cast<const IArray*>(child.get());
          if(arrayPtr != nullptr && arrayPtr->getTupleShape().compareShape(flatShape) != ShapeComparison::Equal)
          {
            shapeMayChange = true;
            break;
          }
        }
        resultOutputActions.m_warnings.push_back(
            Warning{.code = k_NothingFlagged, .message = fmt::format("The current settings leave all {} Features surviving, so no Features will be removed.", numFeatures)});
      }
      else if(flaggedCount == numFeatures)
      {
        resultOutputActions.m_warnings.push_back(
            Warning{.code = k_EverythingFlagged,
                    .message = fmt::format("The current settings flag all {} Features for removal, which would leave nothing behind. This filter will fail during execute.", numFeatures)});
      }
    }
  }
  if(shapeMayChange)
  {
    // Only the post-filter preview changes. Ranking still needs the original rows during execution.
    resultOutputActions.value().appendExecutionDependentPath(featureAttributeMatrixPath);
  }
  nx::core::AppendDataObjectModifications(dataStructure, resultOutputActions.value().modified_actions, cellDataPath, {});
  nx::core::AppendDataObjectModifications(dataStructure, resultOutputActions.value().modified_actions, pRankingArrayPathValue.getParent(), {});

  std::vector<PreflightValue> preflightUpdatedValues;
  nx::core::AppendStaleFeatureArraysPreflightValue(dataStructure, featureAttributeMatrixPath, pFeatureIdsArrayPathValue, preflightUpdatedValues);

  // This section will warn the user about the removal of NeighborLists
  auto result = nx::core::NeighborListRemovalPreflightCode(dataStructure, pFeatureIdsArrayPathValue, pRankingArrayPathValue, resultOutputActions);
  if(result.output_actions.invalid())
  {
    return result;
  }

  return {.output_actions = std::move(resultOutputActions), .output_values = std::move(preflightUpdatedValues)};
}

//------------------------------------------------------------------------------
Result<> KeepRemoveRankedFeaturesFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                     const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  KeepRemoveRankedFeaturesInputValues inputValues;

  inputValues.operation = filterArgs.value<ChoicesParameter::ValueType>(k_Operation_Key);
  inputValues.rank_from = filterArgs.value<ChoicesParameter::ValueType>(k_RankFrom_Key);
  inputValues.criterion = filterArgs.value<ChoicesParameter::ValueType>(k_Criterion_Key);
  inputValues.num_features = filterArgs.value<uint64>(k_NumFeatures_Key);
  inputValues.percent = filterArgs.value<float64>(k_Percent_Key);
  inputValues.fill_removed_features = filterArgs.value<bool>(k_FillRemovedFeatures_Key);
  inputValues.image_geometry_path = filterArgs.value<DataPath>(k_SelectedImageGeometryPath_Key);
  inputValues.feature_ids_array_path = filterArgs.value<DataPath>(k_CellFeatureIdsArrayPath_Key);
  inputValues.ranking_array_path = filterArgs.value<DataPath>(k_RankingArrayPath_Key);
  inputValues.ignored_data_array_paths = filterArgs.value<MultiArraySelectionParameter::ValueType>(k_IgnoredDataArrayPaths_Key);

  // The algorithm compares DataPaths and finds the Cell arrays through the parent of Feature Ids. Use the geometry's Cell Attribute Matrix path for Feature Ids and each ignored array.
  const auto cellDataPath = dataStructure.getDataRefAs<ImageGeom>(inputValues.image_geometry_path).getCellDataPath();
  inputValues.feature_ids_array_path = MapToGeometryCellDataPath(cellDataPath, inputValues.feature_ids_array_path);
  inputValues.ignored_data_array_paths = MapToGeometryCellDataPath(cellDataPath, inputValues.ignored_data_array_paths);

  return KeepRemoveRankedFeatures(dataStructure, messageHandler, shouldCancel, &inputValues)();
}
} // namespace nx::core
