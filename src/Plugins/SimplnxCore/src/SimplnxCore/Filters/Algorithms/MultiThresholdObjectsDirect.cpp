#include "MultiThresholdObjectsDirect.hpp"

#include "MultiThresholdObjects.hpp"

#include "simplnx/Common/TypeTraits.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Utilities/ArrayThreshold.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"

#include <algorithm>

using namespace nx::core;

// Direct evaluation holds one cell-count result vector for each active tree
// level. Scanline replaces those vectors with bounded tuple chunks.

namespace
{
/**
 * @brief Merges one child result into its parent result.
 * @tparam MaskT Specifies the mask scalar type.
 * @param current Receives merged parent values.
 * @param next Provides child values.
 * @param unionOperator Selects logical OR or AND.
 * @param trueValue Represents a matching tuple.
 * @param falseValue Represents a nonmatching tuple.
 * @param shouldCancel Stops later entries when true.
 */
template <typename MaskT>
void MergeThresholdResults(std::vector<MaskT>& current, const std::vector<MaskT>& next, IArrayThreshold::UnionOperator unionOperator, MaskT trueValue, MaskT falseValue,
                           const std::atomic_bool& shouldCancel)
{
  for(usize i = 0; i < current.size(); ++i)
  {
    if((i % 4096) == 0 && shouldCancel)
    {
      return;
    }
    if(unionOperator == IArrayThreshold::UnionOperator::Or)
    {
      current[i] = (current[i] == trueValue || next[i] == trueValue) ? trueValue : falseValue;
    }
    else
    {
      current[i] = (current[i] == trueValue && next[i] == trueValue) ? trueValue : falseValue;
    }
  }
}

/**
 * @struct DirectComparisonEvaluator
 * @brief Evaluates one leaf threshold through direct component access.
 * @tparam MaskT Specifies the mask scalar type.
 */
template <typename MaskT>
struct DirectComparisonEvaluator
{
  /**
   * @brief Evaluates one leaf threshold for all tuples.
   * @tparam InputT Specifies the threshold input type.
   * @param threshold Specifies comparison and component.
   * @param inputArray Provides input tuples.
   * @param output Receives mask values.
   * @param trueValue Represents a match.
   * @param falseValue Represents a nonmatch.
   * @param shouldCancel Stops later tuples when true.
   */
  template <typename InputT>
  void operator()(const ArrayThreshold& threshold, const IDataArray& inputArray, std::vector<MaskT>& output, MaskT trueValue, MaskT falseValue, const std::atomic_bool& shouldCancel)
  {
    const auto& inputStore = inputArray.template getIDataStoreRefAs<AbstractDataStore<InputT>>();
    const InputT comparisonValue = static_cast<InputT>(threshold.getComparisonValue());
    const usize inputStoreTuples = RequireTupleCount(inputStore.getNumberOfTuples());
    for(usize tupleIndex = 0; tupleIndex < inputStoreTuples; ++tupleIndex)
    {
      if((tupleIndex % 4096) == 0 && shouldCancel)
      {
        return;
      }
      const InputT value = inputStore.getComponentValue(tupleIndex, threshold.getComponentIndex());
      bool matches = false;
      switch(threshold.getComparisonType())
      {
      case ArrayThreshold::ComparisonType::LessThan:
        matches = value < comparisonValue;
        break;
      case ArrayThreshold::ComparisonType::GreaterThan:
        matches = value > comparisonValue;
        break;
      case ArrayThreshold::ComparisonType::Operator_Equal:
        matches = value == comparisonValue;
        break;
      case ArrayThreshold::ComparisonType::Operator_NotEqual:
        matches = value != comparisonValue;
        break;
      default:
        throw std::runtime_error(fmt::format("MultiThresholdObjects Comparison Operator not understood: '{}'", static_cast<int>(threshold.getComparisonType())));
      }
      output[tupleIndex] = matches ? trueValue : falseValue;
    }
  }
};

/**
 * @brief Recursively evaluates one threshold-tree node.
 * @tparam MaskT Specifies the mask scalar type.
 * @param node Specifies a threshold leaf or set.
 * @param dataStructure Provides threshold input arrays.
 * @param tupleCount Specifies output tuple count.
 * @param output Receives cell-count mask values.
 * @param trueValue Represents a match.
 * @param falseValue Represents a nonmatch.
 * @param shouldCancel Stops later tree work when true.
 */
template <typename MaskT>
void EvaluateDirectNode(const IArrayThreshold& node, const DataStructure& dataStructure, usize tupleCount, std::vector<MaskT>& output, MaskT trueValue, MaskT falseValue,
                        const std::atomic_bool& shouldCancel)
{
  if(shouldCancel)
  {
    return;
  }
  output.assign(tupleCount, falseValue);
  if(const auto* thresholdPtr = dynamic_cast<const ArrayThreshold*>(&node); thresholdPtr != nullptr)
  {
    const auto& inputArray = dataStructure.getDataRefAs<IDataArray>(thresholdPtr->getArrayPath());
    ExecuteDataFunction(DirectComparisonEvaluator<MaskT>{}, inputArray.getDataType(), *thresholdPtr, inputArray, output, trueValue, falseValue, shouldCancel);
  }
  else if(const auto* thresholdSetPtr = dynamic_cast<const ArrayThresholdSet*>(&node); thresholdSetPtr != nullptr)
  {
    bool hasChild = false;
    for(const auto& child : thresholdSetPtr->getArrayThresholds())
    {
      if(shouldCancel)
      {
        return;
      }
      std::vector<MaskT> childResult;
      EvaluateDirectNode(*child, dataStructure, tupleCount, childResult, trueValue, falseValue, shouldCancel);
      if(shouldCancel)
      {
        return;
      }
      if(!hasChild)
      {
        output = std::move(childResult);
        hasChild = true;
      }
      else
      {
        MergeThresholdResults(output, childResult, child->getUnionOperator(), trueValue, falseValue, shouldCancel);
        if(shouldCancel)
        {
          return;
        }
      }
    }
  }
  if(node.isInverted())
  {
    for(usize i = 0; i < output.size(); ++i)
    {
      if((i % 4096) == 0 && shouldCancel)
      {
        return;
      }
      output[i] = (output[i] == trueValue) ? falseValue : trueValue;
    }
  }
}

/**
 * @struct DirectEvaluator
 * @brief Evaluates a complete threshold tree into a resident output mask.
 */
struct DirectEvaluator
{
  /**
   * @brief Evaluates and writes one typed output mask.
   * @tparam MaskT Specifies the output mask type.
   * @param thresholdSet Specifies the root threshold set.
   * @param dataStructure Provides threshold input arrays.
   * @param outputArray Receives mask values.
   * @param trueValue Represents a match.
   * @param falseValue Represents a nonmatch.
   * @param shouldCancel Stops later output tuples when true.
   */
  template <typename MaskT>
  void operator()(const ArrayThresholdSet& thresholdSet, const DataStructure& dataStructure, IDataArray& outputArray, MaskT trueValue, MaskT falseValue, const std::atomic_bool& shouldCancel)
  {
    std::vector<MaskT> result;
    EvaluateDirectNode(thresholdSet, dataStructure, RequireTupleCount(outputArray.getNumberOfTuples()), result, trueValue, falseValue, shouldCancel);
    if(shouldCancel)
    {
      return;
    }
    auto& outputStore = outputArray.template getIDataStoreRefAs<AbstractDataStore<MaskT>>();
    for(usize i = 0; i < result.size(); ++i)
    {
      if((i % 4096) == 0 && shouldCancel)
      {
        return;
      }
      outputStore[i] = result[i];
    }
  }
};
} // namespace

MultiThresholdObjectsDirect::MultiThresholdObjectsDirect(DataStructure& dataStructure, const IFilter::MessageHandler& /*unused*/, const std::atomic_bool& shouldCancel,
                                                         const MultiThresholdObjectsInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
{
}

Result<> MultiThresholdObjectsDirect::operator()()
{
  auto thresholdsObject = m_InputValues->array_thresholds_object;
  auto maskArrayName = m_InputValues->output_data_array_name;
  auto maskArrayType = m_InputValues->created_mask_type;
  auto useCustomTrueValue = m_InputValues->use_custom_true_value;
  auto useCustomFalseValue = m_InputValues->use_custom_false_value;
  auto customTrueValue = m_InputValues->custom_true_value;
  auto customFalseValue = m_InputValues->custom_false_value;

  float64 trueValue = useCustomTrueValue ? customTrueValue : 1.0;
  float64 falseValue = useCustomFalseValue ? customFalseValue : 0.0;

  DataPath maskArrayPath = (*thresholdsObject.getRequiredPaths().begin()).replaceName(maskArrayName);
  if(m_ShouldCancel)
  {
    return {};
  }
  ExecuteDataFunction(DirectEvaluator{}, maskArrayType, thresholdsObject, m_DataStructure, m_DataStructure.getDataRefAs<IDataArray>(maskArrayPath), trueValue, falseValue, m_ShouldCancel);

  return {};
}
