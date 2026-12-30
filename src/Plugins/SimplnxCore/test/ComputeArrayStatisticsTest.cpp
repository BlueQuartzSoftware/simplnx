#include "SimplnxCore/Filters/Algorithms/ComputeArrayStatistics.hpp"
#include "SimplnxCore/Filters/ComputeArrayStatisticsFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/IO/Generic/DataIOCollection.hpp"
#include "simplnx/DataStructure/ListStore.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <catch2/catch.hpp>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <nonstd/span.hpp>
#include <optional>
#include <random>
#include <system_error>
#include <thread>
#include <vector>

#ifdef SIMPLNX_ENABLE_MULTICORE
#include <tbb/global_control.h>
#endif

using namespace nx::core;
using namespace nx::core::constants;
namespace fs = std::filesystem;

namespace
{
std::optional<unit_test::AlgorithmTestScenario> SelectScanlineInMemoryScenario()
{
  const auto scenarios = unit_test::SelectAlgorithmTestScenariosForInMemoryStores();
  const auto iter = std::ranges::find(scenarios, unit_test::AlgorithmTestScenario::OutOfCoreAlgorithmOnInMemoryStore);
  if(iter == scenarios.cend())
  {
    return std::nullopt;
  }
  return *iter;
}

template <typename T>
class StatisticsFailingReadDataStore : public DataStore<T>
{
public:
  StatisticsFailingReadDataStore(const ShapeType& tupleShape, const ShapeType& componentShape, std::optional<T> initValue, int32 errorCode)
  : DataStore<T>(tupleShape, componentShape, initValue)
  , m_ErrorCode(errorCode)
  {
  }

  Result<> copyIntoBuffer(usize /*unused*/, nonstd::span<T> /*unused*/) const override
  {
    return MakeErrorResult(m_ErrorCode, "Injected statistics bulk-read failure");
  }

private:
  int32 m_ErrorCode = 0;
};

template <typename T>
class StatisticsFailingWriteDataStore : public DataStore<T>
{
public:
  StatisticsFailingWriteDataStore(const ShapeType& tupleShape, const ShapeType& componentShape, std::optional<T> initValue, int32 errorCode)
  : DataStore<T>(tupleShape, componentShape, initValue)
  , m_ErrorCode(errorCode)
  {
  }

  Result<> copyFromBuffer(usize /*unused*/, nonstd::span<const T> /*unused*/) override
  {
    return MakeErrorResult(m_ErrorCode, "Injected statistics bulk-write failure");
  }

private:
  int32 m_ErrorCode = 0;
};

template <typename T>
class StatisticsCancelAfterReadDataStore : public DataStore<T>
{
public:
  StatisticsCancelAfterReadDataStore(const ShapeType& tupleShape, const ShapeType& componentShape, std::optional<T> initValue, std::atomic_bool& shouldCancel)
  : DataStore<T>(tupleShape, componentShape, initValue)
  , m_ShouldCancel(shouldCancel)
  {
  }

  Result<> copyIntoBuffer(usize startIndex, nonstd::span<T> buffer) const override
  {
    Result<> result = DataStore<T>::copyIntoBuffer(startIndex, buffer);
    if(result.valid() && !m_DidCancel)
    {
      m_DidCancel = true;
      m_ShouldCancel.store(true);
    }
    return result;
  }

private:
  std::atomic_bool& m_ShouldCancel;
  mutable bool m_DidCancel = false;
};

/**
 * @class StatisticsCancelAfterReadsDataStore
 * @brief Sets the cancellation flag after a chosen number of successful bulk reads, and counts every bulk read.
 */
template <typename T>
class StatisticsCancelAfterReadsDataStore : public DataStore<T>
{
public:
  StatisticsCancelAfterReadsDataStore(const ShapeType& tupleShape, const ShapeType& componentShape, std::optional<T> initValue, std::atomic_bool& shouldCancel, usize cancelAfterReads)
  : DataStore<T>(tupleShape, componentShape, initValue)
  , m_ShouldCancel(shouldCancel)
  , m_CancelAfterReads(cancelAfterReads)
  {
  }

  Result<> copyIntoBuffer(usize startIndex, nonstd::span<T> buffer) const override
  {
    Result<> result = DataStore<T>::copyIntoBuffer(startIndex, buffer);
    ++m_ReadCount;
    if(result.valid() && m_ReadCount == m_CancelAfterReads)
    {
      m_ShouldCancel.store(true);
    }
    return result;
  }

  usize readCount() const
  {
    return m_ReadCount;
  }

private:
  std::atomic_bool& m_ShouldCancel;
  usize m_CancelAfterReads = 0;
  mutable usize m_ReadCount = 0;
};

template <typename T>
class StatisticsCancelAfterWriteDataStore : public DataStore<T>
{
public:
  StatisticsCancelAfterWriteDataStore(const ShapeType& tupleShape, const ShapeType& componentShape, std::optional<T> initValue, std::atomic_bool& shouldCancel)
  : DataStore<T>(tupleShape, componentShape, initValue)
  , m_ShouldCancel(shouldCancel)
  {
  }

  Result<> copyFromBuffer(usize startIndex, nonstd::span<const T> buffer) override
  {
    Result<> result = DataStore<T>::copyFromBuffer(startIndex, buffer);
    if(result.valid() && !m_DidCancel)
    {
      m_DidCancel = true;
      m_ShouldCancel.store(true);
    }
    return result;
  }

private:
  std::atomic_bool& m_ShouldCancel;
  bool m_DidCancel = false;
};

ComputeArrayStatisticsInputValues CreateMinimalStatisticsInputValues(const DataPath& inputPath, const DataPath& destinationPath)
{
  ComputeArrayStatisticsInputValues inputValues{};
  inputValues.range_type = to_underlying(ComputeArrayStatistics::FeatureIdRangeControls::None);
  inputValues.range = {0, -1};
  inputValues.selected_array_path = inputPath;
  inputValues.destination_attribute_matrix = destinationPath;
  inputValues.feature_has_data_array_name = destinationPath.createChildPath("FeatureHasData");
  inputValues.length_array_name = destinationPath.createChildPath("Length");
  inputValues.minimum_array_name = destinationPath.createChildPath("Minimum");
  inputValues.maximum_array_name = destinationPath.createChildPath("Maximum");
  inputValues.mean_array_name = destinationPath.createChildPath("Mean");
  inputValues.median_array_name = destinationPath.createChildPath("Median");
  inputValues.mode_array_name = destinationPath.createChildPath("Mode");
  inputValues.std_deviation_array_name = destinationPath.createChildPath("StandardDeviation");
  inputValues.summation_array_name = destinationPath.createChildPath("Summation");
  inputValues.standardized_array_name = inputPath.replaceName("Standardized");
  inputValues.num_unique_values_name = destinationPath.createChildPath("NumUniqueValues");
  inputValues.feature_id_map_array_path = destinationPath.createChildPath("FeatureIdMap");
  return inputValues;
}

/**
 * @class ScanSeamScope
 * @brief Applies small page and block sizes to the whole-array statistics engines and restores the production sizes.
 *
 * Small sizes let a test array of a few thousand tuples span many pages, end in a partial page, and hold several
 * blocks in each page. The constructor also clears the parallel dispatch witness.
 */
class ScanSeamScope
{
public:
  ScanSeamScope(usize pageBytes, usize blockTuples)
  {
    SetComputeArrayStatisticsPageBytesForTesting(pageBytes);
    SetComputeArrayStatisticsBlockTuplesForTesting(blockTuples);
    ResetComputeArrayStatisticsScanWitnessForTesting();
  }

  ~ScanSeamScope()
  {
    SetComputeArrayStatisticsPageBytesForTesting(0);
    SetComputeArrayStatisticsBlockTuplesForTesting(0);
    ResetComputeArrayStatisticsScanWitnessForTesting();
  }

  ScanSeamScope(const ScanSeamScope&) = delete;
  ScanSeamScope(ScanSeamScope&&) = delete;
  ScanSeamScope& operator=(const ScanSeamScope&) = delete;
  ScanSeamScope& operator=(ScanSeamScope&&) = delete;
};

constexpr usize k_SeamPageBytes = 1024; // Page budget for the small-array engine tests.
constexpr usize k_SeamBlockTuples = 64; // Block size for the small-array engine tests.

template <typename T>
bool VectorContains(const std::vector<T>& vector, T value)
{
  return (std::find(vector.begin(), vector.end(), value) != vector.end());
}

Arguments CreateAllStatisticsArguments(const DataPath& inputPath, const DataPath& destinationPath, const std::optional<DataPath>& featureIdsPath = {}, const std::optional<DataPath>& maskPath = {},
                                       ChoicesParameter::ValueType rangeType = 0, std::vector<int32> range = {0, -1})
{
  ComputeArrayStatisticsFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindLength_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMin_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMax_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMean_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMedian_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMode_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindStdDeviation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindSummation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindUniqueValues_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_StandardizeData_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(destinationPath));
  if(featureIdsPath.has_value())
  {
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_ComputeByIndex_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(*featureIdsPath));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_RangeType_Key, std::make_any<ChoicesParameter::ValueType>(rangeType));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_Range_Key, std::make_any<std::vector<int32>>(std::move(range)));
  }
  if(maskPath.has_value())
  {
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_UseMask_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(*maskPath));
  }
  return args;
}

template <typename T>
void RunCompactNumericStatistics(unit_test::AlgorithmTestScope& scope)
{
  DataStructure dataStructure;
  auto* valuesPtr = DataArray<T>::template CreateWithStore<DataStore<T>>(dataStructure, "Values", {4}, {1});
  REQUIRE(valuesPtr != nullptr);
  const std::array<T, 4> input = {static_cast<T>(1), static_cast<T>(2), static_cast<T>(2), static_cast<T>(5)};
  auto valuesWriteResult = valuesPtr->getDataStoreRef().copyFromBuffer(0, input);
  SIMPLNX_RESULT_REQUIRE_VALID(valuesWriteResult);
  ComputeArrayStatisticsFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindLength_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMin_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMax_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMean_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMedian_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindStdDeviation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindSummation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindUniqueValues_Key, std::make_any<bool>(true));
  if constexpr(std::is_integral_v<T> && !std::is_same_v<T, bool>)
  {
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMode_Key, std::make_any<bool>(true));
  }
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Values"})));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Statistics"})));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt64ArrayType>(DataPath({"Statistics", "Length"})));
  REQUIRE(dataStructure.getDataRefAs<UInt64ArrayType>(DataPath({"Statistics", "Length"}))[0] == 4);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<DataArray<T>>(DataPath({"Statistics", "Minimum"})));
  REQUIRE(dataStructure.getDataRefAs<DataArray<T>>(DataPath({"Statistics", "Minimum"}))[0] == static_cast<T>(1));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<DataArray<T>>(DataPath({"Statistics", "Maximum"})));
  REQUIRE(dataStructure.getDataRefAs<DataArray<T>>(DataPath({"Statistics", "Maximum"}))[0] == static_cast<T>(5));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Summation"})));
  REQUIRE(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Summation"}))[0] == Approx(10.0F));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Mean"})));
  REQUIRE(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Mean"}))[0] == Approx(2.5F));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Median"})));
  REQUIRE(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Median"}))[0] == Approx(2.0F));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "StandardDeviation"})));
  REQUIRE(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "StandardDeviation"}))[0] == Approx(1.5F));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Statistics", "NumUniqueValues"})));
  REQUIRE(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Statistics", "NumUniqueValues"}))[0] == 3);
  if constexpr(std::is_integral_v<T> && !std::is_same_v<T, bool>)
  {
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<NeighborList<T>>(DataPath({"Statistics", "Mode"})));
    REQUIRE(dataStructure.getDataRefAs<NeighborList<T>>(DataPath({"Statistics", "Mode"})).getList(0) == std::vector<T>{static_cast<T>(2)});
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

template <>
void RunCompactNumericStatistics<bool>(unit_test::AlgorithmTestScope& scope)
{
  DataStructure dataStructure;
  auto* valuesPtr = BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, "Values", {4}, {1});
  REQUIRE(valuesPtr != nullptr);
  const std::array<bool, 4> input = {false, true, true, true};
  auto valuesWriteResult = valuesPtr->getDataStoreRef().copyFromBuffer(0, input);
  SIMPLNX_RESULT_REQUIRE_VALID(valuesWriteResult);
  ComputeArrayStatisticsFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindLength_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMin_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMax_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMean_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMedian_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindStdDeviation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindSummation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindUniqueValues_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Values"})));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Statistics"})));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt64ArrayType>(DataPath({"Statistics", "Length"})));
  REQUIRE(dataStructure.getDataRefAs<UInt64ArrayType>(DataPath({"Statistics", "Length"}))[0] == 4);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<BoolArrayType>(DataPath({"Statistics", "Minimum"})));
  REQUIRE_FALSE(dataStructure.getDataRefAs<BoolArrayType>(DataPath({"Statistics", "Minimum"}))[0]);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<BoolArrayType>(DataPath({"Statistics", "Maximum"})));
  REQUIRE(dataStructure.getDataRefAs<BoolArrayType>(DataPath({"Statistics", "Maximum"}))[0]);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Summation"})));
  REQUIRE(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Summation"}))[0] == 3.0F);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Mean"})));
  REQUIRE(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Mean"}))[0] == 0.75F);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Median"})));
  REQUIRE(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Median"}))[0] == 1.0F);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "StandardDeviation"})));
  REQUIRE(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "StandardDeviation"}))[0] == Approx(0.4330127F));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Statistics", "NumUniqueValues"})));
  REQUIRE(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Statistics", "NumUniqueValues"}))[0] == 2);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

struct StatisticsParityResult
{
  std::vector<uint64> length;
  std::vector<int32> minimum;
  std::vector<int32> maximum;
  std::vector<float32> mean;
  std::vector<float32> median;
  std::vector<float32> standard_deviation;
  std::vector<float32> summation;
  std::vector<int32> unique;
  std::vector<uint8> feature_has_data;
  std::vector<std::vector<int32>> modes;
  std::vector<float32> standardized;
};

StatisticsParityResult RunStatisticsParityCase(unit_test::AlgorithmTestScope& scope, bool computeByIndex, int32 maskKind)
{
  DataStructure dataStructure;
  auto* inputGroupPtr = DataGroup::Create(dataStructure, "Input");
  REQUIRE(inputGroupPtr != nullptr);
  constexpr usize k_TupleCount = 8;
  auto* valuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Values", {k_TupleCount}, {1}, inputGroupPtr->getId());
  auto* featureIdsPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "FeatureIds", {k_TupleCount}, {1}, inputGroupPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  REQUIRE(featureIdsPtr != nullptr);
  const std::array<int32, k_TupleCount> input = {4, 1, 4, 2, 8, 2, 6, 1};
  const std::array<int32, k_TupleCount> ids = {0, 0, 1, 1, 2, 2, 4, 4};
  const std::array<bool, k_TupleCount> boolMaskValues = {true, true, true, false, true, true, false, true};
  const std::array<uint8, k_TupleCount> uint8MaskValues = {1, 1, 1, 0, 1, 1, 0, 1};
  auto valuesWriteResult = valuesPtr->getDataStoreRef().copyFromBuffer(0, input);
  SIMPLNX_RESULT_REQUIRE_VALID(valuesWriteResult);
  auto featureIdsWriteResult = featureIdsPtr->getDataStoreRef().copyFromBuffer(0, ids);
  SIMPLNX_RESULT_REQUIRE_VALID(featureIdsWriteResult);
  std::optional<DataPath> maskPath;
  if(maskKind == 1)
  {
    auto* maskPtr = BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, "Mask", {k_TupleCount}, {1}, inputGroupPtr->getId());
    REQUIRE(maskPtr != nullptr);
    auto maskWriteResult = maskPtr->getDataStoreRef().copyFromBuffer(0, boolMaskValues);
    SIMPLNX_RESULT_REQUIRE_VALID(maskWriteResult);
    maskPath = DataPath({"Input", "Mask"});
  }
  else if(maskKind == 2)
  {
    auto* maskPtr = UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Mask", {k_TupleCount}, {1}, inputGroupPtr->getId());
    REQUIRE(maskPtr != nullptr);
    auto maskWriteResult = maskPtr->getDataStoreRef().copyFromBuffer(0, uint8MaskValues);
    SIMPLNX_RESULT_REQUIRE_VALID(maskWriteResult);
    maskPath = DataPath({"Input", "Mask"});
  }

  ComputeArrayStatisticsFilter filter;
  Arguments args =
      CreateAllStatisticsArguments(DataPath({"Input", "Values"}), DataPath({"Statistics"}), computeByIndex ? std::optional<DataPath>{DataPath({"Input", "FeatureIds"})} : std::nullopt, maskPath);
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const DataPath statisticsPath({"Statistics"});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt64ArrayType>(statisticsPath.createChildPath("Length")));
  const usize groupCount = dataStructure.getDataRefAs<UInt64ArrayType>(statisticsPath.createChildPath("Length")).getNumberOfTuples();
  StatisticsParityResult result;
  result.length.resize(groupCount);
  result.minimum.resize(groupCount);
  result.maximum.resize(groupCount);
  result.mean.resize(groupCount);
  result.median.resize(groupCount);
  result.standard_deviation.resize(groupCount);
  result.summation.resize(groupCount);
  result.unique.resize(groupCount);
  result.modes.resize(groupCount);
  result.standardized.resize(k_TupleCount);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt64ArrayType>(statisticsPath.createChildPath("Length")));
  auto lengthReadResult = dataStructure.getDataRefAs<UInt64ArrayType>(statisticsPath.createChildPath("Length")).getDataStoreRef().copyIntoBuffer(0, result.length);
  SIMPLNX_RESULT_REQUIRE_VALID(lengthReadResult);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(statisticsPath.createChildPath("Minimum")));
  auto minimumReadResult = dataStructure.getDataRefAs<Int32ArrayType>(statisticsPath.createChildPath("Minimum")).getDataStoreRef().copyIntoBuffer(0, result.minimum);
  SIMPLNX_RESULT_REQUIRE_VALID(minimumReadResult);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(statisticsPath.createChildPath("Maximum")));
  auto maximumReadResult = dataStructure.getDataRefAs<Int32ArrayType>(statisticsPath.createChildPath("Maximum")).getDataStoreRef().copyIntoBuffer(0, result.maximum);
  SIMPLNX_RESULT_REQUIRE_VALID(maximumReadResult);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(statisticsPath.createChildPath("Mean")));
  auto meanReadResult = dataStructure.getDataRefAs<Float32ArrayType>(statisticsPath.createChildPath("Mean")).getDataStoreRef().copyIntoBuffer(0, result.mean);
  SIMPLNX_RESULT_REQUIRE_VALID(meanReadResult);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(statisticsPath.createChildPath("Median")));
  auto medianReadResult = dataStructure.getDataRefAs<Float32ArrayType>(statisticsPath.createChildPath("Median")).getDataStoreRef().copyIntoBuffer(0, result.median);
  SIMPLNX_RESULT_REQUIRE_VALID(medianReadResult);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(statisticsPath.createChildPath("StandardDeviation")));
  auto standardDeviationReadResult = dataStructure.getDataRefAs<Float32ArrayType>(statisticsPath.createChildPath("StandardDeviation")).getDataStoreRef().copyIntoBuffer(0, result.standard_deviation);
  SIMPLNX_RESULT_REQUIRE_VALID(standardDeviationReadResult);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(statisticsPath.createChildPath("Summation")));
  auto summationReadResult = dataStructure.getDataRefAs<Float32ArrayType>(statisticsPath.createChildPath("Summation")).getDataStoreRef().copyIntoBuffer(0, result.summation);
  SIMPLNX_RESULT_REQUIRE_VALID(summationReadResult);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(statisticsPath.createChildPath("NumUniqueValues")));
  auto numUniqueValuesReadResult = dataStructure.getDataRefAs<Int32ArrayType>(statisticsPath.createChildPath("NumUniqueValues")).getDataStoreRef().copyIntoBuffer(0, result.unique);
  SIMPLNX_RESULT_REQUIRE_VALID(numUniqueValuesReadResult);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Input", "Standardized"})));
  auto standardizedReadResult = dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Input", "Standardized"})).getDataStoreRef().copyIntoBuffer(0, result.standardized);
  SIMPLNX_RESULT_REQUIRE_VALID(standardizedReadResult);
  if(computeByIndex)
  {
    result.feature_has_data.resize(groupCount);
    auto featureHasData = std::make_unique<bool[]>(groupCount);
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<BoolArrayType>(statisticsPath.createChildPath("FeatureHasData")));
    auto featureHasDataReadResult =
        dataStructure.getDataRefAs<BoolArrayType>(statisticsPath.createChildPath("FeatureHasData")).getDataStoreRef().copyIntoBuffer(0, nonstd::span<bool>(featureHasData.get(), groupCount));
    SIMPLNX_RESULT_REQUIRE_VALID(featureHasDataReadResult);
    for(usize group = 0; group < groupCount; ++group)
    {
      result.feature_has_data[group] = featureHasData[group] ? 1 : 0;
    }
  }
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<NeighborList<int32>>(statisticsPath.createChildPath("Mode")));
  const auto& mode = dataStructure.getDataRefAs<NeighborList<int32>>(statisticsPath.createChildPath("Mode"));
  for(usize group = 0; group < groupCount; ++group)
  {
    result.modes[group] = mode.getList(static_cast<int32>(group));
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
  return result;
}
} // namespace

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: Large integer median across grouping modes", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  using FilterType = ComputeArrayStatisticsFilter;
  using RangeType = ComputeArrayStatistics::FeatureIdRangeControls;
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const auto [grouped, range] = GENERATE(table<bool, RangeType>({{false, RangeType::None}, {true, RangeType::None}, {true, RangeType::ShrinkToFit}}));
  CAPTURE(scenario, grouped, range);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure;
  auto* valuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Values", {2}, {1});
  REQUIRE(valuesPtr != nullptr);
  // A median alone must not add the two values in Int32. Standard deviation requires the mean even if it is not an output.
  const bool withDeviation = GENERATE(false, true);
  CAPTURE(withDeviation);
  (*valuesPtr)[0] = withDeviation ? 2 : 2000000000;
  (*valuesPtr)[1] = withDeviation ? 5 : 2000000000;
  FilterType filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(FilterType::k_FindLength_Key, std::make_any<bool>(true));
  args.insertOrAssign(FilterType::k_FindMedian_Key, std::make_any<bool>(true));
  args.insertOrAssign(FilterType::k_FindStdDeviation_Key, std::make_any<bool>(withDeviation));
  args.insertOrAssign(FilterType::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Values"})));
  args.insertOrAssign(FilterType::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Statistics"})));
  if(grouped)
  {
    auto* idsPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Ids", {2}, {1});
    REQUIRE(idsPtr != nullptr);
    idsPtr->fill(1);
    args.insertOrAssign(FilterType::k_ComputeByIndex_Key, std::make_any<bool>(true));
    args.insertOrAssign(FilterType::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Ids"})));
    args.insertOrAssign(FilterType::k_RangeType_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(range)));
  }

  const auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto* mediansPtr = dataStructure.getDataAs<Float32ArrayType>(DataPath({"Statistics", "Median"}));
  REQUIRE(mediansPtr != nullptr);
  const usize index = grouped && range == RangeType::None ? 1 : 0;
  REQUIRE(mediansPtr->getNumberOfTuples() == index + 1);
  CHECK((*mediansPtr)[index] == (withDeviation ? 3.5F : 2000000000.0F));
  if(withDeviation)
  {
    const auto* deviationsPtr = dataStructure.getDataAs<Float32ArrayType>(DataPath({"Statistics", "StandardDeviation"}));
    REQUIRE(deviationsPtr != nullptr);
    REQUIRE(deviationsPtr->getNumberOfTuples() == index + 1);
    CHECK((*deviationsPtr)[index] == 1.5F);
  }
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: Direct and Scanline mask grouping parity", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  unit_test::LoadPlugins();
  const bool computeByIndex = GENERATE(false, true);
  const int32 maskKind = GENERATE(0, 1, 2);
  CAPTURE(computeByIndex, maskKind);
  StatisticsParityResult expected;
  bool hasExpectedResult = false;
  const auto requireFloatParity = [](const std::vector<float32>& actual, const std::vector<float32>& expectedValues) {
    REQUIRE(actual.size() == expectedValues.size());
    for(usize index = 0; index < actual.size(); ++index)
    {
      if(std::isnan(expectedValues[index]))
      {
        REQUIRE(std::isnan(actual[index]));
      }
      else
      {
        REQUIRE(actual[index] == Approx(expectedValues[index]).margin(1.0E-5F));
      }
    }
  };
  const auto scenarios = unit_test::SelectAlgorithmTestScenariosForInMemoryStores();
  for(const auto scenario : scenarios)
  {
    CAPTURE(scenario);
    unit_test::AlgorithmTestScope scope(scenario);
    const auto actual = RunStatisticsParityCase(scope, computeByIndex, maskKind);
    // Reduce the eight known input values independently. This reference uses
    // sorted small vectors and population variance, without production helpers.
    const std::array<int32, 8> input = {4, 1, 4, 2, 8, 2, 6, 1};
    const std::array<usize, 8> groups = {0, 0, 1, 1, 2, 2, 4, 4};
    const usize groupCount = computeByIndex ? 5 : 1;
    REQUIRE(actual.length.size() == groupCount);
    REQUIRE(actual.minimum.size() == groupCount);
    REQUIRE(actual.maximum.size() == groupCount);
    REQUIRE(actual.mean.size() == groupCount);
    REQUIRE(actual.median.size() == groupCount);
    REQUIRE(actual.standard_deviation.size() == groupCount);
    REQUIRE(actual.summation.size() == groupCount);
    REQUIRE(actual.unique.size() == groupCount);
    REQUIRE(actual.modes.size() == groupCount);
    REQUIRE(actual.standardized.size() == input.size());
    for(usize groupIdx = 0; groupIdx < groupCount; ++groupIdx)
    {
      CAPTURE(groupIdx);
      std::vector<int32> selected;
      for(usize tupleIdx = 0; tupleIdx < input.size(); ++tupleIdx)
      {
        if((maskKind == 0 || (tupleIdx != 3 && tupleIdx != 6)) && (!computeByIndex || groups[tupleIdx] == groupIdx))
        {
          selected.push_back(input[tupleIdx]);
        }
      }
      CHECK(actual.length[groupIdx] == selected.size());
      if(computeByIndex)
      {
        REQUIRE(actual.feature_has_data.size() == groupCount);
        CHECK(actual.feature_has_data[groupIdx] == (selected.empty() ? 0 : 1));
      }
      if(selected.empty())
      {
        CHECK(actual.minimum[groupIdx] == std::numeric_limits<int32>::max());
        CHECK(actual.maximum[groupIdx] == std::numeric_limits<int32>::min());
        CHECK(actual.mean[groupIdx] == 0.0F);
        CHECK(actual.median[groupIdx] == 0.0F);
        CHECK(actual.standard_deviation[groupIdx] == 0.0F);
        CHECK(actual.summation[groupIdx] == 0.0F);
        CHECK(actual.unique[groupIdx] == 0);
        CHECK(actual.modes[groupIdx].empty());
        continue;
      }
      std::ranges::sort(selected);
      float64 sum = 0.0;
      for(const int32 value : selected)
      {
        sum += value;
      }
      const float64 mean = sum / static_cast<float64>(selected.size());
      float64 variance = 0.0;
      for(const int32 value : selected)
      {
        variance += (value - mean) * (value - mean);
      }
      const float64 deviation = std::sqrt(variance / static_cast<float64>(selected.size()));
      CHECK(actual.minimum[groupIdx] == selected.front());
      CHECK(actual.maximum[groupIdx] == selected.back());
      CHECK(actual.summation[groupIdx] == Approx(sum));
      CHECK(actual.mean[groupIdx] == Approx(mean));
      CHECK(actual.standard_deviation[groupIdx] == Approx(deviation).margin(1.0E-5));
      CHECK(actual.median[groupIdx] == Approx((selected[(selected.size() - 1) / 2] + selected[selected.size() / 2]) / 2.0));
      std::vector<int32> modes;
      usize maxFrequency = 0;
      int32 uniqueCount = 0;
      for(usize index = 0; index < selected.size();)
      {
        const usize next = static_cast<usize>(std::upper_bound(selected.begin() + static_cast<std::ptrdiff_t>(index), selected.end(), selected[index]) - selected.begin());
        const usize frequency = next - index;
        if(frequency > maxFrequency)
        {
          modes.clear();
          maxFrequency = frequency;
        }
        if(frequency == maxFrequency)
        {
          modes.push_back(selected[index]);
        }
        ++uniqueCount;
        index = next;
      }
      CHECK(actual.unique[groupIdx] == uniqueCount);
      CHECK(actual.modes[groupIdx] == modes);
      for(usize tupleIdx = 0; tupleIdx < input.size(); ++tupleIdx)
      {
        if(computeByIndex && groups[tupleIdx] != groupIdx)
        {
          continue;
        }
        if(maskKind != 0 && (tupleIdx == 3 || tupleIdx == 6))
        {
          CHECK(actual.standardized[tupleIdx] == 0.0F);
        }
        else if(deviation == 0.0)
        {
          CHECK(std::isnan(actual.standardized[tupleIdx]));
        }
        else
        {
          CHECK(actual.standardized[tupleIdx] == Approx((input[tupleIdx] - mean) / deviation).margin(1.0E-5));
        }
      }
    }
    if(hasExpectedResult)
    {
      REQUIRE(actual.length == expected.length);
      REQUIRE(actual.minimum == expected.minimum);
      REQUIRE(actual.maximum == expected.maximum);
      REQUIRE(actual.unique == expected.unique);
      REQUIRE(actual.feature_has_data == expected.feature_has_data);
      REQUIRE(actual.modes == expected.modes);
      requireFloatParity(actual.mean, expected.mean);
      requireFloatParity(actual.median, expected.median);
      requireFloatParity(actual.standard_deviation, expected.standard_deviation);
      requireFloatParity(actual.summation, expected.summation);
      requireFloatParity(actual.standardized, expected.standardized);
    }
    else
    {
      expected = actual;
      hasExpectedResult = true;
    }
  }
}
TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: Scanline propagates bulk store failures", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  unit_test::LoadPlugins();
  const auto scanlineScenario = SelectScanlineInMemoryScenario();
  if(!scanlineScenario.has_value())
  {
    SUCCEED("The scanline transfer contract is omitted by the InCoreOnly selection.");
    return;
  }
  constexpr int32 k_ReadError = -923901;
  constexpr int32 k_WriteError = -923902;

  SECTION("input bulk read")
  {
    DataStructure dataStructure;
    auto* inputGroupPtr = DataGroup::Create(dataStructure, "Input");
    auto* outputPtr = AttributeMatrix::Create(dataStructure, "Statistics", {1});
    REQUIRE(inputGroupPtr != nullptr);
    REQUIRE(outputPtr != nullptr);
    auto inputStore = std::make_shared<StatisticsFailingReadDataStore<int32>>(ShapeType{4}, ShapeType{1}, std::optional<int32>{1}, k_ReadError);
    auto* valuesPtr = Int32ArrayType::Create(dataStructure, "Values", inputStore, inputGroupPtr->getId());
    auto* lengthPtr = UInt64ArrayType::CreateWithStore<DataStore<uint64>>(dataStructure, "Length", {1}, {1}, outputPtr->getId());
    REQUIRE(valuesPtr != nullptr);
    REQUIRE(lengthPtr != nullptr);

    ComputeArrayStatisticsInputValues inputValues = CreateMinimalStatisticsInputValues(DataPath({"Input", "Values"}), DataPath({"Statistics"}));
    inputValues.find_length = true;
    const std::atomic_bool shouldCancel = false;
    unit_test::AlgorithmTestScope scope(*scanlineScenario);
    const auto executeResult = scope.execute([&] { return ComputeArrayStatistics(dataStructure, {}, shouldCancel, &inputValues)(); });
    REQUIRE(executeResult.invalid());
    REQUIRE(executeResult.errors().front().code == k_ReadError);
  }

  SECTION("numeric output bulk write")
  {
    DataStructure dataStructure;
    auto* inputGroupPtr = DataGroup::Create(dataStructure, "Input");
    auto* outputPtr = AttributeMatrix::Create(dataStructure, "Statistics", {1});
    REQUIRE(inputGroupPtr != nullptr);
    REQUIRE(outputPtr != nullptr);
    auto* valuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Values", {4}, {1}, inputGroupPtr->getId());
    auto lengthStore = std::make_shared<StatisticsFailingWriteDataStore<uint64>>(ShapeType{1}, ShapeType{1}, std::optional<uint64>{0}, k_WriteError);
    auto* lengthPtr = UInt64ArrayType::Create(dataStructure, "Length", lengthStore, outputPtr->getId());
    REQUIRE(valuesPtr != nullptr);
    REQUIRE(lengthPtr != nullptr);
    const std::array<int32, 4> input = {1, 2, 3, 4};
    auto valuesWriteResult = valuesPtr->getDataStoreRef().copyFromBuffer(0, input);
    SIMPLNX_RESULT_REQUIRE_VALID(valuesWriteResult);

    ComputeArrayStatisticsInputValues inputValues = CreateMinimalStatisticsInputValues(DataPath({"Input", "Values"}), DataPath({"Statistics"}));
    inputValues.find_length = true;
    const std::atomic_bool shouldCancel = false;
    unit_test::AlgorithmTestScope scope(*scanlineScenario);
    const auto executeResult = scope.execute([&] { return ComputeArrayStatistics(dataStructure, {}, shouldCancel, &inputValues)(); });
    REQUIRE(executeResult.invalid());
    REQUIRE(executeResult.errors().front().code == k_WriteError);
  }
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: a damaged out-of-core backing file surfaces as a filter error", "[SimplnxCore][ComputeArrayStatisticsFilter][.OocStoreContract]")
{
  unit_test::LoadPlugins();
  auto& ioCollection = data_store_utilities::GetIOCollection();
  if(!ioCollection.hasDataStoreCreationFunction("HDF5-OOC"))
  {
    return;
  }

  unit_test::PreferencesSentinel preferences(DataStorageMode::ForceOutOfCore, 1);
  constexpr usize k_TupleCount = (64ULL * 1024ULL * 1024ULL) / sizeof(int32);
  const DataPath inputPath({"DamagedInput"});
  const DataPath statisticsPath({"Statistics"});

  DataStructure dataStructure;
  auto inputStore = data_store_utilities::CreateDataStore<int32>(dataStructure, inputPath, {k_TupleCount}, {1});
  REQUIRE(inputStore != nullptr);
  auto* inputArrayPtr = Int32ArrayType::Create(dataStructure, inputPath.getTargetName(), inputStore);
  REQUIRE(inputArrayPtr != nullptr);
  REQUIRE(inputArrayPtr->getIDataStoreRef().getStoreType() == IDataStore::StoreType::OutOfCore);

  const auto recoveryMetadata = inputArrayPtr->getDataStoreRef().getRecoveryMetadata();
  const auto backingPathIter = recoveryMetadata.find("OocBackingFilePath");
  REQUIRE(backingPathIter != recoveryMetadata.cend());
  const fs::path backingPath = backingPathIter->second;
  REQUIRE(fs::exists(backingPath));

  const auto finalized = ioCollection.finalizeStores(dataStructure);
  SIMPLNX_RESULT_REQUIRE_VALID(finalized);
  ioCollection.shutdownManagers();
  std::error_code resizeError;
  fs::resize_file(backingPath, 1024, resizeError);
  INFO("Could not truncate the out-of-core backing file '" << backingPath.string() << "': " << resizeError.message());
  REQUIRE_FALSE(resizeError);

  ComputeArrayStatisticsFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindLength_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(statisticsPath));

  const auto executeResult = filter.execute(dataStructure, args);
  REQUIRE(executeResult.result.invalid());
  REQUIRE_FALSE(executeResult.result.errors().empty());
  const std::string expectedMessage = "bulk read failed for array '" + inputPath.toString() + "'";
  const bool identifiesBulkReadFailure = std::any_of(executeResult.result.errors().cbegin(), executeResult.result.errors().cend(),
                                                     [&expectedMessage](const Error& error) { return error.code == -6032 && error.message.find(expectedMessage) != std::string::npos; });
  REQUIRE(identifiesBulkReadFailure);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: entry and mid-pass cancellation preserve unwritten outputs", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  unit_test::LoadPlugins();
  const auto scanlineScenario = SelectScanlineInMemoryScenario();
  if(!scanlineScenario.has_value())
  {
    SUCCEED("The scanline transfer contract is omitted by the InCoreOnly selection.");
    return;
  }

  SECTION("entry cancellation")
  {
    DataStructure dataStructure;
    auto* inputGroupPtr = DataGroup::Create(dataStructure, "Input");
    auto* outputPtr = AttributeMatrix::Create(dataStructure, "Statistics", {1});
    REQUIRE(inputGroupPtr != nullptr);
    REQUIRE(outputPtr != nullptr);
    auto* valuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Values", {4}, {1}, inputGroupPtr->getId());
    auto* lengthPtr = UInt64ArrayType::CreateWithStore<DataStore<uint64>>(dataStructure, "Length", {1}, {1}, outputPtr->getId());
    REQUIRE(valuesPtr != nullptr);
    REQUIRE(lengthPtr != nullptr);
    lengthPtr->fill(91);
    const std::atomic_bool shouldCancel = true;
    ComputeArrayStatisticsInputValues inputValues = CreateMinimalStatisticsInputValues(DataPath({"Input", "Values"}), DataPath({"Statistics"}));
    inputValues.find_length = true;
    const auto executeResult = ComputeArrayStatistics(dataStructure, {}, shouldCancel, &inputValues)();
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult);
    REQUIRE((*lengthPtr)[0] == 91);
  }

  SECTION("mid-pass cancellation")
  {
    constexpr usize k_TupleCount = 65537;
    // Small pages split the input into many pages, so the first page read cancels a pass that has more pages to read.
    const ScanSeamScope seams(k_SeamPageBytes, k_SeamBlockTuples);
    std::atomic_bool shouldCancel = false;
    DataStructure dataStructure;
    auto* inputGroupPtr = DataGroup::Create(dataStructure, "Input");
    auto* outputPtr = AttributeMatrix::Create(dataStructure, "Statistics", {1});
    REQUIRE(inputGroupPtr != nullptr);
    REQUIRE(outputPtr != nullptr);
    auto inputStore = std::make_shared<StatisticsCancelAfterReadDataStore<int32>>(ShapeType{k_TupleCount}, ShapeType{1}, std::optional<int32>{1}, shouldCancel);
    auto* valuesPtr = Int32ArrayType::Create(dataStructure, "Values", inputStore, inputGroupPtr->getId());
    auto* lengthPtr = UInt64ArrayType::CreateWithStore<DataStore<uint64>>(dataStructure, "Length", {1}, {1}, outputPtr->getId());
    REQUIRE(valuesPtr != nullptr);
    REQUIRE(lengthPtr != nullptr);
    lengthPtr->fill(92);
    ComputeArrayStatisticsInputValues inputValues = CreateMinimalStatisticsInputValues(DataPath({"Input", "Values"}), DataPath({"Statistics"}));
    inputValues.find_length = true;
    unit_test::AlgorithmTestScope scope(*scanlineScenario);
    const auto executeResult = scope.execute([&] { return ComputeArrayStatistics(dataStructure, {}, shouldCancel, &inputValues)(); });
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult);
    REQUIRE(shouldCancel.load());
    REQUIRE((*lengthPtr)[0] == 92);
  }

  SECTION("between output writes")
  {
    std::atomic_bool shouldCancel = false;
    DataStructure dataStructure;
    auto* inputGroupPtr = DataGroup::Create(dataStructure, "Input");
    auto* outputPtr = AttributeMatrix::Create(dataStructure, "Statistics", {1});
    REQUIRE(inputGroupPtr != nullptr);
    REQUIRE(outputPtr != nullptr);
    auto* valuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Values", {4}, {1}, inputGroupPtr->getId());
    auto lengthStore = std::make_shared<StatisticsCancelAfterWriteDataStore<uint64>>(ShapeType{1}, ShapeType{1}, std::optional<uint64>{0}, shouldCancel);
    auto* lengthPtr = UInt64ArrayType::Create(dataStructure, "Length", lengthStore, outputPtr->getId());
    auto* minimumPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Minimum", {1}, {1}, outputPtr->getId());
    REQUIRE(valuesPtr != nullptr);
    REQUIRE(lengthPtr != nullptr);
    REQUIRE(minimumPtr != nullptr);
    const std::array<int32, 4> input = {4, 3, 2, 1};
    auto valuesWriteResult = valuesPtr->getDataStoreRef().copyFromBuffer(0, input);
    SIMPLNX_RESULT_REQUIRE_VALID(valuesWriteResult);
    minimumPtr->fill(93);
    ComputeArrayStatisticsInputValues inputValues = CreateMinimalStatisticsInputValues(DataPath({"Input", "Values"}), DataPath({"Statistics"}));
    inputValues.find_length = true;
    inputValues.find_min = true;
    unit_test::AlgorithmTestScope scope(*scanlineScenario);
    const auto executeResult = scope.execute([&] { return ComputeArrayStatistics(dataStructure, {}, shouldCancel, &inputValues)(); });
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult);
    REQUIRE(shouldCancel.load());
    REQUIRE((*lengthPtr)[0] == 4);
    REQUIRE((*minimumPtr)[0] == 93);
  }
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: Unique-only without Length", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure;
  auto* groupPtr = DataGroup::Create(dataStructure, "Input");
  REQUIRE(groupPtr != nullptr);
  auto* valuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Values", {5}, {1}, groupPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  const std::array<int32, 5> input = {4, 4, 2, 7, 2};
  auto valuesWriteResult = valuesPtr->getDataStoreRef().copyFromBuffer(0, nonstd::span<const int32>(input.data(), input.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(valuesWriteResult);
  scope.requireExpectedStore(*valuesPtr);
  ComputeArrayStatisticsFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindUniqueValues_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindLength_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Input", "Values"})));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Statistics"})));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Statistics", "NumUniqueValues"})));
  const auto& unique = dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Statistics", "NumUniqueValues"}));
  REQUIRE(unique.getDataStoreRef()[0] == 3);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: bounded exact fallback without external sort", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  unit_test::LoadPlugins();
  const auto scanlineScenario = SelectScanlineInMemoryScenario();
  if(!scanlineScenario.has_value())
  {
    SUCCEED("The scanline transfer contract is omitted by the InCoreOnly selection.");
    return;
  }
  if(data_store_utilities::GetIOCollection().hasExternalSortCapability())
  {
    SUCCEED("An external-sort provider is registered; the no-provider fallback does not apply.");
    return;
  }
  unit_test::AlgorithmTestScope scope(*scanlineScenario);
  DataStructure dataStructure;
  auto* groupPtr = DataGroup::Create(dataStructure, "Input");
  REQUIRE(groupPtr != nullptr);
  auto* valuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Values", {6}, {1}, groupPtr->getId());
  auto* maskPtr = BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, "Mask", {6}, {1}, groupPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  REQUIRE(maskPtr != nullptr);
  const std::array<int32, 6> input = {5, 1, 5, 3, 3, 9};
  const std::array<bool, 6> maskValues = {true, true, true, true, true, true};
  auto valuesWriteResult = valuesPtr->getDataStoreRef().copyFromBuffer(0, input);
  SIMPLNX_RESULT_REQUIRE_VALID(valuesWriteResult);
  auto maskWriteResult = maskPtr->getDataStoreRef().copyFromBuffer(0, maskValues);
  SIMPLNX_RESULT_REQUIRE_VALID(maskWriteResult);

  ComputeArrayStatisticsFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindLength_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMin_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMax_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMean_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMedian_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMode_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindStdDeviation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindSummation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindUniqueValues_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_UseMask_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Input", "Values"})));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Input", "Mask"})));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Statistics"})));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  REQUIRE(dataStructure.getDataRefAs<UInt64ArrayType>(DataPath({"Statistics", "Length"}))[0] == 6);
  REQUIRE(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Statistics", "Minimum"}))[0] == 1);
  REQUIRE(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Statistics", "Maximum"}))[0] == 9);
  REQUIRE(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Mean"}))[0] == Approx(26.0F / 6.0F));
  REQUIRE(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Median"}))[0] == 4.0F);
  REQUIRE(dataStructure.getDataRefAs<NeighborList<int32>>(DataPath({"Statistics", "Mode"})).getList(0) == std::vector<int32>{3, 5});
  REQUIRE(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Summation"}))[0] == 26.0F);
  REQUIRE(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Statistics", "NumUniqueValues"}))[0] == 4);

  constexpr usize k_UniqueCount = 257;
  DataStructure uniqueData;
  auto* uniqueInputGroupPtr = DataGroup::Create(uniqueData, "Input");
  REQUIRE(uniqueInputGroupPtr != nullptr);
  auto* uniqueInputPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(uniqueData, "Values", {k_UniqueCount}, {1}, uniqueInputGroupPtr->getId());
  REQUIRE(uniqueInputPtr != nullptr);
  std::array<int32, k_UniqueCount> descending = {};
  std::vector<int32> expectedModes(k_UniqueCount);
  for(usize index = 0; index < k_UniqueCount; ++index)
  {
    descending[index] = static_cast<int32>(k_UniqueCount - index - 1);
    expectedModes[index] = static_cast<int32>(index);
  }
  auto uniqueInputWriteResult = uniqueInputPtr->getDataStoreRef().copyFromBuffer(0, descending);
  SIMPLNX_RESULT_REQUIRE_VALID(uniqueInputWriteResult);
  Arguments uniqueArgs = filter.getDefaultArguments();
  uniqueArgs.insertOrAssign(ComputeArrayStatisticsFilter::k_FindLength_Key, std::make_any<bool>(true));
  uniqueArgs.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMedian_Key, std::make_any<bool>(true));
  uniqueArgs.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMode_Key, std::make_any<bool>(true));
  uniqueArgs.insertOrAssign(ComputeArrayStatisticsFilter::k_FindUniqueValues_Key, std::make_any<bool>(true));
  uniqueArgs.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Input", "Values"})));
  uniqueArgs.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Statistics"})));
  auto uniquePreflight = filter.preflight(uniqueData, uniqueArgs);
  SIMPLNX_RESULT_REQUIRE_VALID(uniquePreflight.output_actions);
  auto uniqueResult = scope.executeFilter(filter, uniqueData, uniqueArgs);
  SIMPLNX_RESULT_REQUIRE_VALID(uniqueResult.result);
  REQUIRE(uniqueData.getDataRefAs<UInt64ArrayType>(DataPath({"Statistics", "Length"}))[0] == k_UniqueCount);
  REQUIRE(uniqueData.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Median"}))[0] == 128.0F);
  REQUIRE(uniqueData.getDataRefAs<Int32ArrayType>(DataPath({"Statistics", "NumUniqueValues"}))[0] == k_UniqueCount);
  REQUIRE(uniqueData.getDataRefAs<NeighborList<int32>>(DataPath({"Statistics", "Mode"})).getList(0) == expectedModes);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: sparse negative range and empty selection semantics", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  SECTION("ShrinkToFit preserves negative and sparse FeatureIds")
  {
    DataStructure dataStructure;
    auto* groupPtr = DataGroup::Create(dataStructure, "Input");
    REQUIRE(groupPtr != nullptr);
    auto* valuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Values", {5}, {1}, groupPtr->getId());
    auto* featureIdsPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "FeatureIds", {5}, {1}, groupPtr->getId());
    auto* maskPtr = UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Mask", {5}, {1}, groupPtr->getId());
    REQUIRE(valuesPtr != nullptr);
    REQUIRE(featureIdsPtr != nullptr);
    REQUIRE(maskPtr != nullptr);
    const std::array<int32, 5> input = {10, 20, 30, 40, 50};
    const std::array<int32, 5> ids = {-2, 0, 3, 3, -2};
    const std::array<uint8, 5> maskValues = {1, 1, 1, 0, 1};
    auto valuesWriteResult = valuesPtr->getDataStoreRef().copyFromBuffer(0, input);
    SIMPLNX_RESULT_REQUIRE_VALID(valuesWriteResult);
    auto featureIdsWriteResult = featureIdsPtr->getDataStoreRef().copyFromBuffer(0, ids);
    SIMPLNX_RESULT_REQUIRE_VALID(featureIdsWriteResult);
    auto maskWriteResult = maskPtr->getDataStoreRef().copyFromBuffer(0, maskValues);
    SIMPLNX_RESULT_REQUIRE_VALID(maskWriteResult);

    ComputeArrayStatisticsFilter filter;
    Arguments args = CreateAllStatisticsArguments(DataPath({"Input", "Values"}), DataPath({"Statistics"}), DataPath({"Input", "FeatureIds"}), DataPath({"Input", "Mask"}),
                                                  to_underlying(ComputeArrayStatistics::FeatureIdRangeControls::ShrinkToFit));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    const std::array<int32, 6> expectedMapping = {-2, -1, 0, 1, 2, 3};
    const std::array<uint64, 6> expectedLength = {2, 0, 1, 0, 0, 1};
    const std::array<bool, 6> expectedHasData = {true, false, true, false, false, true};
    std::array<int32, 6> actualMapping = {};
    std::array<uint64, 6> actualLength = {};
    std::array<bool, 6> actualHasData = {};
    auto reducedFeatureIdsIndicesReadResult = dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Statistics", "Reduced Feature Ids Indices"})).getDataStoreRef().copyIntoBuffer(0, actualMapping);
    SIMPLNX_RESULT_REQUIRE_VALID(reducedFeatureIdsIndicesReadResult);
    auto lengthReadResult = dataStructure.getDataRefAs<UInt64ArrayType>(DataPath({"Statistics", "Length"})).getDataStoreRef().copyIntoBuffer(0, actualLength);
    SIMPLNX_RESULT_REQUIRE_VALID(lengthReadResult);
    auto featureHasDataReadResult = dataStructure.getDataRefAs<BoolArrayType>(DataPath({"Statistics", "FeatureHasData"})).getDataStoreRef().copyIntoBuffer(0, actualHasData);
    SIMPLNX_RESULT_REQUIRE_VALID(featureHasDataReadResult);
    REQUIRE(actualMapping == expectedMapping);
    REQUIRE(actualLength == expectedLength);
    REQUIRE(actualHasData == expectedHasData);
    REQUIRE(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Median"}))[0] == 30.0F);
    REQUIRE(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Statistics", "NumUniqueValues"}))[0] == 2);
    REQUIRE(dataStructure.getDataRefAs<NeighborList<int32>>(DataPath({"Statistics", "Mode"})).getList(0) == std::vector<int32>{10, 50});
    const auto& standardized = dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Input", "Standardized"}));
    REQUIRE(standardized[0] == Approx(-1.0F));
    REQUIRE(std::isnan(standardized[1]));
    REQUIRE(std::isnan(standardized[2]));
    REQUIRE(standardized[3] == 0.0F);
    REQUIRE(standardized[4] == Approx(1.0F));
  }

  SECTION("all-negative None range is a valid zero-group result")
  {
    DataStructure dataStructure;
    auto* groupPtr = DataGroup::Create(dataStructure, "Input");
    REQUIRE(groupPtr != nullptr);
    auto* valuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Values", {3}, {1}, groupPtr->getId());
    auto* featureIdsPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "FeatureIds", {3}, {1}, groupPtr->getId());
    REQUIRE(valuesPtr != nullptr);
    REQUIRE(featureIdsPtr != nullptr);
    const std::array<int32, 3> input = {10, 20, 30};
    const std::array<int32, 3> ids = {-3, -2, -1};
    auto valuesWriteResult = valuesPtr->getDataStoreRef().copyFromBuffer(0, input);
    SIMPLNX_RESULT_REQUIRE_VALID(valuesWriteResult);
    auto featureIdsWriteResult = featureIdsPtr->getDataStoreRef().copyFromBuffer(0, ids);
    SIMPLNX_RESULT_REQUIRE_VALID(featureIdsWriteResult);
    ComputeArrayStatisticsFilter filter;
    Arguments args = filter.getDefaultArguments();
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindLength_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindUniqueValues_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_ComputeByIndex_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Input", "Values"})));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Input", "FeatureIds"})));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Statistics"})));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    REQUIRE(dataStructure.getDataRefAs<AttributeMatrix>(DataPath({"Statistics"})).getNumberOfTuples() == 0);
    REQUIRE(dataStructure.getDataRefAs<UInt64ArrayType>(DataPath({"Statistics", "Length"})).getNumberOfTuples() == 0);
  }

  SECTION("all-false UInt8 mask produces initialized global outputs")
  {
    DataStructure dataStructure;
    auto* groupPtr = DataGroup::Create(dataStructure, "Input");
    REQUIRE(groupPtr != nullptr);
    auto* valuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Values", {4}, {1}, groupPtr->getId());
    auto* maskPtr = UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Mask", {4}, {1}, groupPtr->getId());
    REQUIRE(valuesPtr != nullptr);
    REQUIRE(maskPtr != nullptr);
    const std::array<int32, 4> input = {1, 2, 3, 4};
    const std::array<uint8, 4> maskValues = {0, 0, 0, 0};
    auto valuesWriteResult = valuesPtr->getDataStoreRef().copyFromBuffer(0, input);
    SIMPLNX_RESULT_REQUIRE_VALID(valuesWriteResult);
    auto maskWriteResult = maskPtr->getDataStoreRef().copyFromBuffer(0, maskValues);
    SIMPLNX_RESULT_REQUIRE_VALID(maskWriteResult);
    ComputeArrayStatisticsFilter filter;
    Arguments args = CreateAllStatisticsArguments(DataPath({"Input", "Values"}), DataPath({"Statistics"}), {}, DataPath({"Input", "Mask"}));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    REQUIRE(dataStructure.getDataRefAs<UInt64ArrayType>(DataPath({"Statistics", "Length"}))[0] == 0);
    REQUIRE(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Statistics", "Minimum"}))[0] == 0);
    REQUIRE(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Statistics", "Maximum"}))[0] == 0);
    REQUIRE(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Mean"}))[0] == 0.0F);
    REQUIRE(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Median"}))[0] == 0.0F);
    REQUIRE(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "StandardDeviation"}))[0] == 0.0F);
    REQUIRE(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Summation"}))[0] == 0.0F);
    REQUIRE(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Statistics", "NumUniqueValues"}))[0] == 0);
    REQUIRE(dataStructure.getDataRefAs<NeighborList<int32>>(DataPath({"Statistics", "Mode"})).getList(0).empty());
    std::array<float32, 4> standardized = {};
    auto standardizedReadResult = dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Input", "Standardized"})).getDataStoreRef().copyIntoBuffer(0, standardized);
    SIMPLNX_RESULT_REQUIRE_VALID(standardizedReadResult);
    REQUIRE(standardized == std::array<float32, 4>{0, 0, 0, 0});
  }
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: per-feature NaN sorts last as one value", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const ChoicesParameter::ValueType rangeType = GENERATE(to_underlying(ComputeArrayStatistics::FeatureIdRangeControls::None), to_underlying(ComputeArrayStatistics::FeatureIdRangeControls::IgnoreZero),
                                                         to_underlying(ComputeArrayStatistics::FeatureIdRangeControls::ShrinkToFit));
  CAPTURE(scenario, rangeType);
  unit_test::AlgorithmTestScope scope(scenario);

  constexpr float32 k_NaN = std::numeric_limits<float32>::quiet_NaN();
  // Feature 1 holds {1, NaN, 3, 2}; feature 2 holds {NaN, 5, NaN, 4, 6}.
  const std::array<float32, 9> input = {1.0F, k_NaN, 3.0F, 2.0F, k_NaN, 5.0F, k_NaN, 4.0F, 6.0F};
  const std::array<int32, 9> ids = {1, 1, 1, 1, 2, 2, 2, 2, 2};
  DataStructure dataStructure;
  auto* groupPtr = DataGroup::Create(dataStructure, "Input");
  REQUIRE(groupPtr != nullptr);
  auto* valuesPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "Values", {input.size()}, {1}, groupPtr->getId());
  auto* featureIdsPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "FeatureIds", {ids.size()}, {1}, groupPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  REQUIRE(featureIdsPtr != nullptr);
  auto valuesWriteResult = valuesPtr->getDataStoreRef().copyFromBuffer(0, input);
  SIMPLNX_RESULT_REQUIRE_VALID(valuesWriteResult);
  auto featureIdsWriteResult = featureIdsPtr->getDataStoreRef().copyFromBuffer(0, ids);
  SIMPLNX_RESULT_REQUIRE_VALID(featureIdsWriteResult);

  ComputeArrayStatisticsFilter filter;
  Arguments args = CreateAllStatisticsArguments(DataPath({"Input", "Values"}), DataPath({"Statistics"}), DataPath({"Input", "FeatureIds"}), {}, rangeType);
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMode_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_StandardizeData_Key, std::make_any<bool>(false));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // With None the output rows start at feature 0, which has no values; the other range types start at feature 1.
  const usize first = rangeType == to_underlying(ComputeArrayStatistics::FeatureIdRangeControls::None) ? 1 : 0;
  const auto& length = dataStructure.getDataRefAs<UInt64ArrayType>(DataPath({"Statistics", "Length"}));
  const auto& minimum = dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Minimum"}));
  const auto& maximum = dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Maximum"}));
  const auto& mean = dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Mean"}));
  const auto& median = dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Median"}));
  const auto& uniqueCount = dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Statistics", "NumUniqueValues"}));
  REQUIRE(length.getNumberOfTuples() == first + 2);

  // NaN counts as a selected value, sorts after every number and forms one distinct value.
  CHECK(length[first] == 4);
  CHECK(minimum[first] == 1.0F);
  CHECK(maximum[first] == 3.0F);
  CHECK(std::isnan(mean[first]));
  CHECK(median[first] == 2.5F);
  CHECK(uniqueCount[first] == 4);

  // Sorted {4, 5, 6, NaN, NaN}: the middle value of five is 6.
  CHECK(length[first + 1] == 5);
  CHECK(minimum[first + 1] == 4.0F);
  CHECK(maximum[first + 1] == 6.0F);
  CHECK(std::isnan(mean[first + 1]));
  CHECK(median[first + 1] == 6.0F);
  CHECK(uniqueCount[first + 1] == 4);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: Scanline range and degenerate edges", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  unit_test::LoadPlugins();
  const auto scanlineScenario = SelectScanlineInMemoryScenario();
  if(!scanlineScenario.has_value())
  {
    SUCCEED("The scanline transfer contract is omitted by the InCoreOnly selection.");
    return;
  }

  SECTION("zero tuples")
  {
    DataStructure dataStructure;
    auto* inputGroupPtr = DataGroup::Create(dataStructure, "Input");
    REQUIRE(inputGroupPtr != nullptr);
    auto* valuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Values", {0}, {1}, inputGroupPtr->getId());
    REQUIRE(valuesPtr != nullptr);
    ComputeArrayStatisticsFilter filter;
    Arguments args = CreateAllStatisticsArguments(DataPath({"Input", "Values"}), DataPath({"Statistics"}));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    unit_test::AlgorithmTestScope scope(*scanlineScenario);
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    REQUIRE(dataStructure.getDataRefAs<UInt64ArrayType>(DataPath({"Statistics", "Length"}))[0] == 0);
    REQUIRE(dataStructure.getDataRefAs<NeighborList<int32>>(DataPath({"Statistics", "Mode"})).getList(0).empty());
    REQUIRE(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Input", "Standardized"})).getNumberOfTuples() == 0);
  }

  SECTION("Custom and padded maximum minus one use the observed maximum")
  {
    const auto runRange = [&scanlineScenario](ComputeArrayStatistics::FeatureIdRangeControls rangeType, std::vector<int32> range) {
      DataStructure dataStructure;
      auto* inputGroupPtr = DataGroup::Create(dataStructure, "Input");
      REQUIRE(inputGroupPtr != nullptr);
      auto* valuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Values", {4}, {1}, inputGroupPtr->getId());
      auto* featureIdsPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "FeatureIds", {4}, {1}, inputGroupPtr->getId());
      REQUIRE(valuesPtr != nullptr);
      REQUIRE(featureIdsPtr != nullptr);
      const std::array<int32, 4> input = {2, 5, 5, 9};
      const std::array<int32, 4> ids = {2, 5, 5, 9};
      auto valuesWriteResult = valuesPtr->getDataStoreRef().copyFromBuffer(0, input);
      SIMPLNX_RESULT_REQUIRE_VALID(valuesWriteResult);
      auto featureIdsWriteResult = featureIdsPtr->getDataStoreRef().copyFromBuffer(0, ids);
      SIMPLNX_RESULT_REQUIRE_VALID(featureIdsWriteResult);
      ComputeArrayStatisticsFilter filter;
      Arguments args = filter.getDefaultArguments();
      args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindLength_Key, std::make_any<bool>(true));
      args.insertOrAssign(ComputeArrayStatisticsFilter::k_ComputeByIndex_Key, std::make_any<bool>(true));
      args.insertOrAssign(ComputeArrayStatisticsFilter::k_RangeType_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(rangeType)));
      args.insertOrAssign(ComputeArrayStatisticsFilter::k_Range_Key, std::make_any<std::vector<int32>>(std::move(range)));
      args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Input", "Values"})));
      args.insertOrAssign(ComputeArrayStatisticsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Input", "FeatureIds"})));
      args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Statistics"})));
      auto preflightResult = filter.preflight(dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
      unit_test::AlgorithmTestScope scope(*scanlineScenario);
      auto executeResult = scope.executeFilter(filter, dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
      const auto& mapping = dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Statistics", "Reduced Feature Ids Indices"}));
      const auto& length = dataStructure.getDataRefAs<UInt64ArrayType>(DataPath({"Statistics", "Length"}));
      std::vector<int32> mappingValues(mapping.getNumberOfTuples());
      std::vector<uint64> lengthValues(length.getNumberOfTuples());
      auto mappingReadResult = mapping.getDataStoreRef().copyIntoBuffer(0, mappingValues);
      SIMPLNX_RESULT_REQUIRE_VALID(mappingReadResult);
      auto lengthReadResult = length.getDataStoreRef().copyIntoBuffer(0, lengthValues);
      SIMPLNX_RESULT_REQUIRE_VALID(lengthReadResult);
      return std::make_pair(std::move(mappingValues), std::move(lengthValues));
    };

    const auto custom = runRange(ComputeArrayStatistics::FeatureIdRangeControls::CustomRange, {3, -1});
    REQUIRE(custom.first == std::vector<int32>{3, 4, 5, 6, 7, 8, 9});
    REQUIRE(custom.second == std::vector<uint64>{0, 0, 2, 0, 0, 0, 1});
    const auto padded = runRange(ComputeArrayStatistics::FeatureIdRangeControls::PaddedCustomRange, {1, -1});
    REQUIRE(padded.first == std::vector<int32>{1, 2, 3, 4, 5, 6, 7, 8, 9});
    REQUIRE(padded.second == std::vector<uint64>{0, 1, 0, 0, 2, 0, 0, 0, 1});
  }

  SECTION("range errors and FeatureId span overflow")
  {
    const auto runInvalidRange = [](const std::array<int32, 2>& ids, ComputeArrayStatistics::FeatureIdRangeControls rangeType, std::vector<int32> range) {
      DataStructure dataStructure;
      auto* inputGroupPtr = DataGroup::Create(dataStructure, "Input");
      REQUIRE(inputGroupPtr != nullptr);
      auto* valuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Values", {2}, {1}, inputGroupPtr->getId());
      auto* featureIdsPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "FeatureIds", {2}, {1}, inputGroupPtr->getId());
      REQUIRE(valuesPtr != nullptr);
      REQUIRE(featureIdsPtr != nullptr);
      const std::array<int32, 2> input = {1, 2};
      auto valuesWriteResult = valuesPtr->getDataStoreRef().copyFromBuffer(0, input);
      SIMPLNX_RESULT_REQUIRE_VALID(valuesWriteResult);
      auto featureIdsWriteResult = featureIdsPtr->getDataStoreRef().copyFromBuffer(0, ids);
      SIMPLNX_RESULT_REQUIRE_VALID(featureIdsWriteResult);
      ComputeArrayStatisticsFilter filter;
      Arguments args = filter.getDefaultArguments();
      args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindLength_Key, std::make_any<bool>(true));
      args.insertOrAssign(ComputeArrayStatisticsFilter::k_ComputeByIndex_Key, std::make_any<bool>(true));
      args.insertOrAssign(ComputeArrayStatisticsFilter::k_RangeType_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(rangeType)));
      args.insertOrAssign(ComputeArrayStatisticsFilter::k_Range_Key, std::make_any<std::vector<int32>>(std::move(range)));
      args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Input", "Values"})));
      args.insertOrAssign(ComputeArrayStatisticsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Input", "FeatureIds"})));
      args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Statistics"})));
      auto preflightResult = filter.preflight(dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
      auto executeResult = filter.execute(dataStructure, args);
      REQUIRE(executeResult.result.invalid());
      return executeResult.result.errors().front().code;
    };

    REQUIRE(runInvalidRange({2, 9}, ComputeArrayStatistics::FeatureIdRangeControls::CustomRange, {10, 12}) == -506671);
    REQUIRE(runInvalidRange({std::numeric_limits<int32>::min(), std::numeric_limits<int32>::max()}, ComputeArrayStatistics::FeatureIdRangeControls::ShrinkToFit, {0, -1}) == -57300);
  }

  SECTION("constant values and numeric extremes")
  {
    DataStructure constantData;
    auto* inputGroupPtr = DataGroup::Create(constantData, "Input");
    REQUIRE(inputGroupPtr != nullptr);
    auto* valuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(constantData, "Values", {3}, {1}, inputGroupPtr->getId());
    REQUIRE(valuesPtr != nullptr);
    const std::array<int32, 3> input = {7, 7, 7};
    auto valuesWriteResult = valuesPtr->getDataStoreRef().copyFromBuffer(0, input);
    SIMPLNX_RESULT_REQUIRE_VALID(valuesWriteResult);
    ComputeArrayStatisticsFilter filter;
    Arguments args = CreateAllStatisticsArguments(DataPath({"Input", "Values"}), DataPath({"Statistics"}));
    auto preflightResult = filter.preflight(constantData, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    unit_test::AlgorithmTestScope constantScope(*scanlineScenario);
    auto executeResult = constantScope.executeFilter(filter, constantData, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    REQUIRE(constantData.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "StandardDeviation"}))[0] == 0.0F);
    REQUIRE(constantData.getDataRefAs<NeighborList<int32>>(DataPath({"Statistics", "Mode"})).getList(0) == std::vector<int32>{7});
    const auto& standardized = constantData.getDataRefAs<Float32ArrayType>(DataPath({"Input", "Standardized"}));
    REQUIRE(std::isnan(standardized[0]));
    REQUIRE(std::isnan(standardized[1]));
    REQUIRE(std::isnan(standardized[2]));

    DataStructure extremeData;
    auto* extremeInputGroupPtr = DataGroup::Create(extremeData, "Input");
    REQUIRE(extremeInputGroupPtr != nullptr);
    auto* extremesPtr = Int64ArrayType::CreateWithStore<DataStore<int64>>(extremeData, "Values", {2}, {1}, extremeInputGroupPtr->getId());
    REQUIRE(extremesPtr != nullptr);
    const std::array<int64, 2> extremeInput = {std::numeric_limits<int64>::lowest(), std::numeric_limits<int64>::max()};
    auto extremesWriteResult = extremesPtr->getDataStoreRef().copyFromBuffer(0, extremeInput);
    SIMPLNX_RESULT_REQUIRE_VALID(extremesWriteResult);
    Arguments extremeArgs = filter.getDefaultArguments();
    extremeArgs.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMin_Key, std::make_any<bool>(true));
    extremeArgs.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMax_Key, std::make_any<bool>(true));
    extremeArgs.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Input", "Values"})));
    extremeArgs.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Statistics"})));
    auto extremePreflight = filter.preflight(extremeData, extremeArgs);
    SIMPLNX_RESULT_REQUIRE_VALID(extremePreflight.output_actions);
    unit_test::AlgorithmTestScope extremeScope(*scanlineScenario);
    auto extremeResult = extremeScope.executeFilter(filter, extremeData, extremeArgs);
    SIMPLNX_RESULT_REQUIRE_VALID(extremeResult.result);
    REQUIRE(extremeData.getDataRefAs<Int64ArrayType>(DataPath({"Statistics", "Minimum"}))[0] == std::numeric_limits<int64>::lowest());
    REQUIRE(extremeData.getDataRefAs<Int64ArrayType>(DataPath({"Statistics", "Maximum"}))[0] == std::numeric_limits<int64>::max());
  }
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: every supported scalar type", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  RunCompactNumericStatistics<int8>(scope);
  RunCompactNumericStatistics<uint8>(scope);
  RunCompactNumericStatistics<int16>(scope);
  RunCompactNumericStatistics<uint16>(scope);
  RunCompactNumericStatistics<int32>(scope);
  RunCompactNumericStatistics<uint32>(scope);
  RunCompactNumericStatistics<int64>(scope);
  RunCompactNumericStatistics<uint64>(scope);
  RunCompactNumericStatistics<float32>(scope);
  RunCompactNumericStatistics<float64>(scope);
  RunCompactNumericStatistics<bool>(scope);
}

namespace
{

/**
 * @enum WholeArrayMask
 * @brief Selects the mask array of one whole-array test case.
 */
enum class WholeArrayMask
{
  None,
  Bool,
  UInt8,
  AllMasked
};

/**
 * @brief Returns whether tuple index is selected by a test mask pattern.
 */
bool IsSelectedByTestMask(WholeArrayMask maskKind, usize index)
{
  switch(maskKind)
  {
  case WholeArrayMask::None:
    return true;
  case WholeArrayMask::Bool:
    return index % 3 != 1;
  case WholeArrayMask::UInt8:
    return index % 5 < 3;
  case WholeArrayMask::AllMasked:
    return false;
  }
  return true;
}

/**
 * @brief Returns the number of pages that a whole-array reduction pass reads with the test seams.
 * @param tupleCount Input tuples.
 * @param bytesPerTuple Value bytes plus mask bytes for one tuple.
 */
usize ExpectedReductionPages(usize tupleCount, usize bytesPerTuple)
{
  const usize pageTuples = std::max(k_SeamBlockTuples, (k_SeamPageBytes / bytesPerTuple / k_SeamBlockTuples) * k_SeamBlockTuples);
  return (tupleCount + pageTuples - 1) / pageTuples;
}

/**
 * @brief Deterministic 64-bit mix of a tuple index for synthetic input.
 */
uint64 MixIndex(usize index)
{
  uint64 value = static_cast<uint64>(index) + 0x9E3779B97F4A7C15ULL;
  value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
  value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
  return value ^ (value >> 31);
}

/**
 * @brief Creates synthetic input with ties, negative values for signed types, and large magnitudes for wide types.
 */
template <typename T>
std::vector<T> MakeWholeArrayInput(usize tupleCount)
{
  std::vector<T> values(tupleCount);
  for(usize index = 0; index < tupleCount; ++index)
  {
    const uint64 mixed = MixIndex(index);
    if constexpr(std::is_same_v<T, bool>)
    {
      values[index] = (mixed % 7) < 3;
    }
    else if constexpr(std::is_integral_v<T> && sizeof(T) <= 2)
    {
      // 97 levels from the lowest to the highest value give ties, negative values for signed types, and both extremes.
      const int64 level = static_cast<int64>(mixed % 97);
      // NOLINTNEXTLINE(bugprone-signed-char-misuse): int8 is numeric data here, so sign extension is intended.
      const int64 low = static_cast<int64>(std::numeric_limits<T>::min());
      const int64 high = static_cast<int64>(std::numeric_limits<T>::max());
      values[index] = static_cast<T>(low + level * (high - low) / 96);
    }
    else if constexpr(std::is_same_v<T, int32>)
    {
      values[index] = static_cast<T>(static_cast<int64>(mixed % 2000000000ULL) - 1000000000LL);
    }
    else if constexpr(std::is_same_v<T, uint32>)
    {
      // Values near 4e9 are where the Float32 mean quantization is visible.
      values[index] = static_cast<T>(4000000000ULL + mixed % 290000000ULL);
    }
    else if constexpr(std::is_same_v<T, int64>)
    {
      values[index] = static_cast<T>(static_cast<int64>(mixed % 2000000000000000ULL) - 1000000000000000LL);
    }
    else if constexpr(std::is_same_v<T, uint64>)
    {
      values[index] = static_cast<T>(mixed % 1000000000000000ULL);
    }
    else
    {
      values[index] = static_cast<T>(static_cast<float64>(static_cast<int64>(mixed % 2000001ULL) - 900000) / 7.0);
    }
  }
  return values;
}

/**
 * @struct WholeArrayResult
 * @brief Whole-array statistics read back from one filter execution.
 */
template <typename T>
struct WholeArrayResult
{
  uint64 length = 0;
  T minimum = {};
  T maximum = {};
  float32 mean = 0.0F;
  float32 median = 0.0F;
  float32 standard_deviation = 0.0F;
  float32 summation = 0.0F;
  int32 unique = 0;
  std::vector<T> modes;
  std::vector<float32> standardized;
};

/**
 * @struct StatisticsGolden
 * @brief Expected Float32 whole-array statistics of one input from GenerateStatisticsGoldenValues.py.
 */
struct StatisticsGolden
{
  float32 summation = 0.0F;
  float32 mean = 0.0F;
  float32 median = 0.0F;
  float32 standard_deviation = 0.0F;
};

/**
 * @struct GeneratedStatisticsGolden
 * @brief Expected mean and deviation of the selected values of MakeWholeArrayInput() under one test mask.
 */
struct GeneratedStatisticsGolden
{
  DataType type = DataType::int8;
  usize tuple_count = 0;
  WholeArrayMask mask = WholeArrayMask::None;
  float32 mean = 0.0F;
  float32 standard_deviation = 0.0F;
};

constexpr float32 k_GoldenNaN = std::numeric_limits<float32>::quiet_NaN();
constexpr float32 k_GoldenInfinity = std::numeric_limits<float32>::infinity();

// The golden values come from Python's statistics module on exact rational inputs, rounded once to Float32, through
// src/Plugins/SimplnxCore/test/DataGeneration/GenerateStatisticsGoldenValues.py. The script replicates
// MakeWholeArrayInput() and IsSelectedByTestMask(). To regenerate, run it with Python 3 and replace the lines from
// BEGIN to END with its output.
// BEGIN GENERATED BY GenerateStatisticsGoldenValues.py
// clang-format off
// Int64 sum past +2^64.
constexpr std::array<int64, 4> k_GoldenInt64PastPositive2To64Values = {9223372036854775807LL, 9223372036854775803LL, 9223372036854775799LL, 12LL};
constexpr StatisticsGolden k_GoldenInt64PastPositive2To64 = {.summation = 2.76701161e+19F, .mean = 6.91752903e+18F, .median = 9.22337204e+18F, .standard_deviation = 3.99383717e+18F};
// Int64 sum past -2^64.
constexpr std::array<int64, 4> k_GoldenInt64PastNegative2To64Values = {std::numeric_limits<int64>::min(), -9223372036854775801LL, -9223372036854775805LL, -4LL};
constexpr StatisticsGolden k_GoldenInt64PastNegative2To64 = {.summation = -2.76701161e+19F, .mean = -6.91752903e+18F, .median = -9.22337204e+18F, .standard_deviation = 3.99383717e+18F};
// Int64 small negative sum.
constexpr std::array<int64, 3> k_GoldenInt64SmallNegativeSumValues = {-3LL, 1LL, 1LL};
constexpr StatisticsGolden k_GoldenInt64SmallNegativeSum = {.summation = -1.0F, .mean = -0.333333343F, .median = 1.0F, .standard_deviation = 1.88561809F};
// Int64 extremes.
constexpr std::array<int64, 2> k_GoldenInt64ExtremesValues = {std::numeric_limits<int64>::min(), 9223372036854775807LL};
constexpr StatisticsGolden k_GoldenInt64Extremes = {.summation = -1.0F, .mean = -0.5F, .median = -0.5F, .standard_deviation = 9.22337204e+18F};
// Int32 values above 2^24, where Float32 loses the odd value.
constexpr std::array<int32, 2> k_GoldenInt32Above2To24Values = {16777216, 16777217};
constexpr StatisticsGolden k_GoldenInt32Above2To24 = {.summation = 33554432.0F, .mean = 16777216.0F, .median = 16777216.0F, .standard_deviation = 0.5F};
constexpr std::array<float32, 2> k_GoldenInt32Above2To24Standardized = {-1.0F, 1.0F};
// Int32 cluster above 2^24.
constexpr std::array<int32, 5> k_GoldenInt32ClusterAbove2To24Values = {16777216, 16777223, 16777217, 16777220, 16777219};
constexpr StatisticsGolden k_GoldenInt32ClusterAbove2To24 = {.summation = 83886096.0F, .mean = 16777220.0F, .median = 16777220.0F, .standard_deviation = 2.44948983F};
constexpr std::array<float32, 5> k_GoldenInt32ClusterAbove2To24Standardized = {-1.22474492F, 1.63299322F, -0.816496611F, 0.408248305F, 0.0F};
// UInt32 values near 4e9.
constexpr std::array<uint32, 5> k_GoldenUInt32Near4e9Values = {4000000000U, 4000000001U, 4000000001U, 4000000007U, 4000000003U};
constexpr StatisticsGolden k_GoldenUInt32Near4e9 = {.summation = 2e+10F, .mean = 4e+09F, .median = 4e+09F, .standard_deviation = 2.49799919F};
// Int64 cluster above 2^53.
constexpr std::array<int64, 4> k_GoldenInt64Above2To53Values = {9007199254740992LL, 9007199254740993LL, 9007199254740994LL, 9007199254740995LL};
constexpr StatisticsGolden k_GoldenInt64Above2To53 = {.summation = 3.6028797e+16F, .mean = 9.00719925e+15F, .median = 9.00719925e+15F, .standard_deviation = 1.11803401F};
constexpr std::array<float32, 4> k_GoldenInt64Above2To53Standardized = {-1.34164083F, -0.44721359F, 0.44721359F, 1.34164083F};
// Int64 nanosecond timestamps 1 ns apart.
constexpr std::array<int64, 8> k_GoldenInt64TimestampsValues = {1798000000123456789LL, 1798000000123456790LL, 1798000000123456791LL, 1798000000123456792LL, 1798000000123456793LL, 1798000000123456794LL, 1798000000123456795LL, 1798000000123456796LL};
constexpr StatisticsGolden k_GoldenInt64Timestamps = {.summation = 1.43840002e+19F, .mean = 1.79800003e+18F, .median = 1.79800003e+18F, .standard_deviation = 2.2912879F};
// UInt64 values near 2^63.
constexpr std::array<uint64, 5> k_GoldenUInt64Near2To63Values = {9223372036854775808ULL, 9223372036854775813ULL, 9223372036854775810ULL, 9223372036854775811ULL, 9223372036854775809ULL};
constexpr StatisticsGolden k_GoldenUInt64Near2To63 = {.summation = 4.61168602e+19F, .mean = 9.22337204e+18F, .median = 9.22337204e+18F, .standard_deviation = 1.72046506F};
// Float64 cluster above 2^53.
constexpr std::array<float64, 4> k_GoldenFloat64Above2To53Values = {9007199254740992.0, 9007199254740994.0, 9007199254740996.0, 9007199254740998.0};
constexpr StatisticsGolden k_GoldenFloat64Above2To53 = {.summation = 3.6028797e+16F, .mean = 9.00719925e+15F, .median = 9.00719925e+15F, .standard_deviation = 2.23606801F};
// Int16 with negative values on the histogram engine.
constexpr std::array<int16, 5> k_GoldenInt16NegativeValues = {-300, -7, 0, 12, 250};
constexpr StatisticsGolden k_GoldenInt16Negative = {.summation = -45.0F, .mean = -9.0F, .median = 0.0F, .standard_deviation = 174.521057F};
constexpr std::array<float32, 5> k_GoldenInt16NegativeStandardized = {-1.66742051F, 0.0114599355F, 0.0515697077F, 0.12032932F, 1.4840616F};
// Int16 with two tied modes.
constexpr std::array<int16, 7> k_GoldenInt16TiedModesValues = {-300, 7, -300, 12, 7, -32768, 32767};
constexpr StatisticsGolden k_GoldenInt16TiedModes = {.summation = -575.0F, .mean = -82.1428604F, .median = 7.0F, .standard_deviation = 17515.5078F};
// Int8 with an even count.
constexpr std::array<int8, 6> k_GoldenInt8EvenCountValues = {-128, -5, -4, 127, -5, -4};
constexpr StatisticsGolden k_GoldenInt8EvenCount = {.summation = -19.0F, .mean = -3.16666675F, .median = -4.5F, .standard_deviation = 73.6374359F};
// UInt8 where every value is a mode.
constexpr std::array<uint8, 4> k_GoldenUInt8EveryValueIsAModeValues = {9, 3, 255, 0};
constexpr StatisticsGolden k_GoldenUInt8EveryValueIsAMode = {.summation = 267.0F, .mean = 66.75F, .median = 6.0F, .standard_deviation = 108.734482F};
// Boolean with an even count.
constexpr std::array<bool, 4> k_GoldenBoolEvenCountValues = {true, false, false, true};
constexpr StatisticsGolden k_GoldenBoolEvenCount = {.summation = 2.0F, .mean = 0.5F, .median = 0.5F, .standard_deviation = 0.5F};
// Boolean with an odd count.
constexpr std::array<bool, 3> k_GoldenBoolOddCountValues = {true, false, true};
constexpr StatisticsGolden k_GoldenBoolOddCount = {.summation = 2.0F, .mean = 0.666666687F, .median = 1.0F, .standard_deviation = 0.471404523F};
// Nearly constant Int64: every value equals the base except the one at the index, which is larger by 1.
constexpr int64 k_GoldenNearlyConstantBase = 5839918917489059118LL;
constexpr usize k_GoldenNearlyConstantCount = 100003;
constexpr usize k_GoldenNearlyConstantIndex = 50001;
constexpr StatisticsGolden k_GoldenNearlyConstant = {.summation = 5.84009398e+23F, .mean = 5.83991912e+18F, .median = 5.83991912e+18F, .standard_deviation = 0.00316221453F};
// Constant Int32 and Float64 arrays: deviation 0, so every standardized value is NaN.
constexpr int32 k_GoldenConstantInt32Value = 2000000001;
constexpr usize k_GoldenConstantInt32Count = 1000;
constexpr StatisticsGolden k_GoldenConstantInt32 = {.summation = 1.99999999e+12F, .mean = 2e+09F, .median = 2e+09F, .standard_deviation = 0.0F};
constexpr float64 k_GoldenConstantFloat64Value = 0.3333333333333333;
constexpr usize k_GoldenConstantFloat64Count = 100003;
constexpr StatisticsGolden k_GoldenConstantFloat64 = {.summation = 33334.332F, .mean = 0.333333343F, .median = 0.333333343F, .standard_deviation = 0.0F};
// Mean and deviation of the selected values of MakeWholeArrayInput() under each test mask.
constexpr std::array<GeneratedStatisticsGolden, 137> k_GeneratedStatisticsGoldens = {{
    {.type = DataType::boolean, .tuple_count = 1, .mask = WholeArrayMask::None, .mean = 1.0F, .standard_deviation = 0.0F},
    {.type = DataType::boolean, .tuple_count = 1, .mask = WholeArrayMask::Bool, .mean = 1.0F, .standard_deviation = 0.0F},
    {.type = DataType::boolean, .tuple_count = 1, .mask = WholeArrayMask::UInt8, .mean = 1.0F, .standard_deviation = 0.0F},
    {.type = DataType::boolean, .tuple_count = 7, .mask = WholeArrayMask::None, .mean = 0.428571433F, .standard_deviation = 0.494871646F},
    {.type = DataType::boolean, .tuple_count = 7, .mask = WholeArrayMask::Bool, .mean = 0.400000006F, .standard_deviation = 0.489897937F},
    {.type = DataType::boolean, .tuple_count = 7, .mask = WholeArrayMask::UInt8, .mean = 0.400000006F, .standard_deviation = 0.489897937F},
    // NOLINTNEXTLINE(modernize-use-std-numbers) Generated statistical mean, not the mathematical constant log10(e).
    {.type = DataType::boolean, .tuple_count = 1000, .mask = WholeArrayMask::None, .mean = 0.433999985F, .standard_deviation = 0.49562487F},
    // NOLINTNEXTLINE(modernize-use-std-numbers) Generated statistical mean, not the mathematical constant log10(e).
    {.type = DataType::boolean, .tuple_count = 1000, .mask = WholeArrayMask::Bool, .mean = 0.434782594F, .standard_deviation = 0.495728433F},
    {.type = DataType::boolean, .tuple_count = 1000, .mask = WholeArrayMask::UInt8, .mean = 0.423333347F, .standard_deviation = 0.494087249F},
    {.type = DataType::boolean, .tuple_count = 4099, .mask = WholeArrayMask::None, .mean = 0.422786057F, .standard_deviation = 0.494002044F},
    {.type = DataType::boolean, .tuple_count = 4099, .mask = WholeArrayMask::Bool, .mean = 0.420051217F, .standard_deviation = 0.493566811F},
    {.type = DataType::boolean, .tuple_count = 4099, .mask = WholeArrayMask::UInt8, .mean = 0.411382109F, .standard_deviation = 0.492084205F},
    {.type = DataType::int8, .tuple_count = 1, .mask = WholeArrayMask::None, .mean = 2.0F, .standard_deviation = 0.0F},
    {.type = DataType::int8, .tuple_count = 1, .mask = WholeArrayMask::Bool, .mean = 2.0F, .standard_deviation = 0.0F},
    {.type = DataType::int8, .tuple_count = 1, .mask = WholeArrayMask::UInt8, .mean = 2.0F, .standard_deviation = 0.0F},
    {.type = DataType::int8, .tuple_count = 7, .mask = WholeArrayMask::None, .mean = 13.0F, .standard_deviation = 76.2046127F},
    {.type = DataType::int8, .tuple_count = 7, .mask = WholeArrayMask::Bool, .mean = 8.60000038F, .standard_deviation = 73.7417145F},
    {.type = DataType::int8, .tuple_count = 7, .mask = WholeArrayMask::UInt8, .mean = -5.80000019F, .standard_deviation = 77.9933319F},
    {.type = DataType::int8, .tuple_count = 1000, .mask = WholeArrayMask::None, .mean = 0.225999996F, .standard_deviation = 73.7974167F},
    {.type = DataType::int8, .tuple_count = 1000, .mask = WholeArrayMask::Bool, .mean = -0.0659670159F, .standard_deviation = 73.9369583F},
    {.type = DataType::int8, .tuple_count = 1000, .mask = WholeArrayMask::UInt8, .mean = 1.16833329F, .standard_deviation = 73.6189041F},
    {.type = DataType::int8, .tuple_count = 4099, .mask = WholeArrayMask::None, .mean = 0.0483044647F, .standard_deviation = 74.9376907F},
    {.type = DataType::int8, .tuple_count = 4099, .mask = WholeArrayMask::Bool, .mean = 0.218807176F, .standard_deviation = 74.4523163F},
    {.type = DataType::int8, .tuple_count = 4099, .mask = WholeArrayMask::UInt8, .mean = -0.97235775F, .standard_deviation = 74.3604813F},
    {.type = DataType::uint8, .tuple_count = 1, .mask = WholeArrayMask::None, .mean = 130.0F, .standard_deviation = 0.0F},
    {.type = DataType::uint8, .tuple_count = 1, .mask = WholeArrayMask::Bool, .mean = 130.0F, .standard_deviation = 0.0F},
    {.type = DataType::uint8, .tuple_count = 1, .mask = WholeArrayMask::UInt8, .mean = 130.0F, .standard_deviation = 0.0F},
    {.type = DataType::uint8, .tuple_count = 7, .mask = WholeArrayMask::None, .mean = 141.0F, .standard_deviation = 76.2046127F},
    {.type = DataType::uint8, .tuple_count = 7, .mask = WholeArrayMask::Bool, .mean = 136.600006F, .standard_deviation = 73.7417145F},
    {.type = DataType::uint8, .tuple_count = 7, .mask = WholeArrayMask::UInt8, .mean = 122.199997F, .standard_deviation = 77.9933319F},
    {.type = DataType::uint8, .tuple_count = 1000, .mask = WholeArrayMask::None, .mean = 128.225998F, .standard_deviation = 73.7974167F},
    {.type = DataType::uint8, .tuple_count = 1000, .mask = WholeArrayMask::Bool, .mean = 127.934036F, .standard_deviation = 73.9369583F},
    {.type = DataType::uint8, .tuple_count = 1000, .mask = WholeArrayMask::UInt8, .mean = 129.168335F, .standard_deviation = 73.6189041F},
    {.type = DataType::uint8, .tuple_count = 4099, .mask = WholeArrayMask::None, .mean = 128.048309F, .standard_deviation = 74.9376907F},
    {.type = DataType::uint8, .tuple_count = 4099, .mask = WholeArrayMask::Bool, .mean = 128.218811F, .standard_deviation = 74.4523163F},
    {.type = DataType::uint8, .tuple_count = 4099, .mask = WholeArrayMask::UInt8, .mean = 127.027641F, .standard_deviation = 74.3604813F},
    {.type = DataType::int16, .tuple_count = 1, .mask = WholeArrayMask::None, .mean = 682.0F, .standard_deviation = 0.0F},
    {.type = DataType::int16, .tuple_count = 1, .mask = WholeArrayMask::Bool, .mean = 682.0F, .standard_deviation = 0.0F},
    {.type = DataType::int16, .tuple_count = 1, .mask = WholeArrayMask::UInt8, .mean = 682.0F, .standard_deviation = 0.0F},
    {.type = DataType::int16, .tuple_count = 7, .mask = WholeArrayMask::None, .mean = 3607.28564F, .standard_deviation = 19540.6855F},
    {.type = DataType::int16, .tuple_count = 7, .mask = WholeArrayMask::Bool, .mean = 2456.6001F, .standard_deviation = 18882.1035F},
    {.type = DataType::int16, .tuple_count = 7, .mask = WholeArrayMask::UInt8, .mean = -1229.80005F, .standard_deviation = 19970.2891F},
    {.type = DataType::int16, .tuple_count = 1000, .mask = WholeArrayMask::None, .mean = 306.226013F, .standard_deviation = 18962.7168F},
    {.type = DataType::int16, .tuple_count = 1000, .mask = WholeArrayMask::Bool, .mean = 231.358322F, .standard_deviation = 18996.2168F},
    {.type = DataType::int16, .tuple_count = 1000, .mask = WholeArrayMask::UInt8, .mean = 549.70166F, .standard_deviation = 18913.9863F},
    {.type = DataType::int16, .tuple_count = 4099, .mask = WholeArrayMask::None, .mean = 264.483521F, .standard_deviation = 19252.8418F},
    {.type = DataType::int16, .tuple_count = 4099, .mask = WholeArrayMask::Bool, .mean = 308.744232F, .standard_deviation = 19128.457F},
    {.type = DataType::int16, .tuple_count = 4099, .mask = WholeArrayMask::UInt8, .mean = 2.89756107F, .standard_deviation = 19103.6348F},
    {.type = DataType::uint16, .tuple_count = 1, .mask = WholeArrayMask::None, .mean = 33450.0F, .standard_deviation = 0.0F},
    {.type = DataType::uint16, .tuple_count = 1, .mask = WholeArrayMask::Bool, .mean = 33450.0F, .standard_deviation = 0.0F},
    {.type = DataType::uint16, .tuple_count = 1, .mask = WholeArrayMask::UInt8, .mean = 33450.0F, .standard_deviation = 0.0F},
    {.type = DataType::uint16, .tuple_count = 7, .mask = WholeArrayMask::None, .mean = 36375.2852F, .standard_deviation = 19540.6855F},
    {.type = DataType::uint16, .tuple_count = 7, .mask = WholeArrayMask::Bool, .mean = 35224.6016F, .standard_deviation = 18882.1035F},
    {.type = DataType::uint16, .tuple_count = 7, .mask = WholeArrayMask::UInt8, .mean = 31538.1992F, .standard_deviation = 19970.2891F},
    {.type = DataType::uint16, .tuple_count = 1000, .mask = WholeArrayMask::None, .mean = 33074.2266F, .standard_deviation = 18962.7168F},
    {.type = DataType::uint16, .tuple_count = 1000, .mask = WholeArrayMask::Bool, .mean = 32999.3594F, .standard_deviation = 18996.2168F},
    {.type = DataType::uint16, .tuple_count = 1000, .mask = WholeArrayMask::UInt8, .mean = 33317.7031F, .standard_deviation = 18913.9863F},
    {.type = DataType::uint16, .tuple_count = 4099, .mask = WholeArrayMask::None, .mean = 33032.4844F, .standard_deviation = 19252.8418F},
    {.type = DataType::uint16, .tuple_count = 4099, .mask = WholeArrayMask::Bool, .mean = 33076.7461F, .standard_deviation = 19128.457F},
    {.type = DataType::uint16, .tuple_count = 4099, .mask = WholeArrayMask::UInt8, .mean = 32770.8984F, .standard_deviation = 19103.6348F},
    {.type = DataType::int32, .tuple_count = 1, .mask = WholeArrayMask::None, .mean = -341392480.0F, .standard_deviation = 0.0F},
    {.type = DataType::int32, .tuple_count = 1, .mask = WholeArrayMask::Bool, .mean = -341392480.0F, .standard_deviation = 0.0F},
    {.type = DataType::int32, .tuple_count = 1, .mask = WholeArrayMask::UInt8, .mean = -341392480.0F, .standard_deviation = 0.0F},
    {.type = DataType::int32, .tuple_count = 7, .mask = WholeArrayMask::None, .mean = 1712907.25F, .standard_deviation = 459956192.0F},
    {.type = DataType::int32, .tuple_count = 7, .mask = WholeArrayMask::Bool, .mean = -48687220.0F, .standard_deviation = 533999072.0F},
    {.type = DataType::int32, .tuple_count = 7, .mask = WholeArrayMask::UInt8, .mean = -9150536.0F, .standard_deviation = 543604352.0F},
    {.type = DataType::int32, .tuple_count = 1000, .mask = WholeArrayMask::None, .mean = 24489880.0F, .standard_deviation = 577042176.0F},
    {.type = DataType::int32, .tuple_count = 1000, .mask = WholeArrayMask::Bool, .mean = 19347286.0F, .standard_deviation = 577915136.0F},
    {.type = DataType::int32, .tuple_count = 1000, .mask = WholeArrayMask::UInt8, .mean = 17605096.0F, .standard_deviation = 580701760.0F},
    {.type = DataType::int32, .tuple_count = 4099, .mask = WholeArrayMask::None, .mean = 22515360.0F, .standard_deviation = 573091712.0F},
    {.type = DataType::int32, .tuple_count = 4099, .mask = WholeArrayMask::Bool, .mean = 22117342.0F, .standard_deviation = 573594752.0F},
    {.type = DataType::int32, .tuple_count = 4099, .mask = WholeArrayMask::UInt8, .mean = 25861906.0F, .standard_deviation = 576373824.0F},
    {.type = DataType::uint32, .tuple_count = 1, .mask = WholeArrayMask::None, .mean = 4.19860762e+09F, .standard_deviation = 0.0F},
    {.type = DataType::uint32, .tuple_count = 1, .mask = WholeArrayMask::Bool, .mean = 4.19860762e+09F, .standard_deviation = 0.0F},
    {.type = DataType::uint32, .tuple_count = 1, .mask = WholeArrayMask::UInt8, .mean = 4.19860762e+09F, .standard_deviation = 0.0F},
    {.type = DataType::uint32, .tuple_count = 7, .mask = WholeArrayMask::None, .mean = 4.1931415e+09F, .standard_deviation = 53394324.0F},
    {.type = DataType::uint32, .tuple_count = 7, .mask = WholeArrayMask::Bool, .mean = 4.17731277e+09F, .standard_deviation = 49117048.0F},
    {.type = DataType::uint32, .tuple_count = 7, .mask = WholeArrayMask::UInt8, .mean = 4.17884954e+09F, .standard_deviation = 49394696.0F},
    {.type = DataType::uint32, .tuple_count = 1000, .mask = WholeArrayMask::None, .mean = 4.1448e+09F, .standard_deviation = 83956408.0F},
    {.type = DataType::uint32, .tuple_count = 1000, .mask = WholeArrayMask::Bool, .mean = 4.14321536e+09F, .standard_deviation = 85337680.0F},
    {.type = DataType::uint32, .tuple_count = 1000, .mask = WholeArrayMask::UInt8, .mean = 4.14387174e+09F, .standard_deviation = 82750104.0F},
    {.type = DataType::uint32, .tuple_count = 4099, .mask = WholeArrayMask::None, .mean = 4.14366208e+09F, .standard_deviation = 83613848.0F},
    {.type = DataType::uint32, .tuple_count = 4099, .mask = WholeArrayMask::Bool, .mean = 4.14420659e+09F, .standard_deviation = 84225320.0F},
    {.type = DataType::uint32, .tuple_count = 4099, .mask = WholeArrayMask::UInt8, .mean = 4.14228454e+09F, .standard_deviation = 82932960.0F},
    {.type = DataType::int64, .tuple_count = 1, .mask = WholeArrayMask::None, .mean = -7.91583344e+14F, .standard_deviation = 0.0F},
    {.type = DataType::int64, .tuple_count = 1, .mask = WholeArrayMask::Bool, .mean = -7.91583344e+14F, .standard_deviation = 0.0F},
    {.type = DataType::int64, .tuple_count = 1, .mask = WholeArrayMask::UInt8, .mean = -7.91583344e+14F, .standard_deviation = 0.0F},
    {.type = DataType::int64, .tuple_count = 7, .mask = WholeArrayMask::None, .mean = -6.83884287e+13F, .standard_deviation = 4.07239941e+14F},
    {.type = DataType::int64, .tuple_count = 7, .mask = WholeArrayMask::Bool, .mean = -1.30029447e+14F, .standard_deviation = 4.60493341e+14F},
    {.type = DataType::int64, .tuple_count = 7, .mask = WholeArrayMask::UInt8, .mean = -4.46386101e+13F, .standard_deviation = 4.76932697e+14F},
    {.type = DataType::int64, .tuple_count = 1000, .mask = WholeArrayMask::None, .mean = 2.4737326e+12F, .standard_deviation = 5.90708864e+14F},
    {.type = DataType::int64, .tuple_count = 1000, .mask = WholeArrayMask::Bool, .mean = 1.87514204e+13F, .standard_deviation = 5.84447607e+14F},
    {.type = DataType::int64, .tuple_count = 1000, .mask = WholeArrayMask::UInt8, .mean = -2.91385246e+12F, .standard_deviation = 5.83710282e+14F},
    {.type = DataType::int64, .tuple_count = 4099, .mask = WholeArrayMask::None, .mean = -1.33627629e+12F, .standard_deviation = 5.77429295e+14F},
    {.type = DataType::int64, .tuple_count = 4099, .mask = WholeArrayMask::Bool, .mean = -3.96002394e+11F, .standard_deviation = 5.77573512e+14F},
    {.type = DataType::int64, .tuple_count = 4099, .mask = WholeArrayMask::UInt8, .mean = 3.37153491e+12F, .standard_deviation = 5.76116041e+14F},
    {.type = DataType::uint64, .tuple_count = 1, .mask = WholeArrayMask::None, .mean = 2.0841666e+14F, .standard_deviation = 0.0F},
    {.type = DataType::uint64, .tuple_count = 1, .mask = WholeArrayMask::Bool, .mean = 2.0841666e+14F, .standard_deviation = 0.0F},
    {.type = DataType::uint64, .tuple_count = 1, .mask = WholeArrayMask::UInt8, .mean = 2.0841666e+14F, .standard_deviation = 0.0F},
    {.type = DataType::uint64, .tuple_count = 7, .mask = WholeArrayMask::None, .mean = 5.03040159e+14F, .standard_deviation = 2.80409254e+14F},
    {.type = DataType::uint64, .tuple_count = 7, .mask = WholeArrayMask::Bool, .mean = 4.69970555e+14F, .standard_deviation = 2.27354748e+14F},
    {.type = DataType::uint64, .tuple_count = 7, .mask = WholeArrayMask::UInt8, .mean = 3.553614e+14F, .standard_deviation = 1.76086361e+14F},
    {.type = DataType::uint64, .tuple_count = 1000, .mask = WholeArrayMask::None, .mean = 4.94473746e+14F, .standard_deviation = 2.89443517e+14F},
    {.type = DataType::uint64, .tuple_count = 1000, .mask = WholeArrayMask::Bool, .mean = 5.07507059e+14F, .standard_deviation = 2.89842009e+14F},
    {.type = DataType::uint64, .tuple_count = 1000, .mask = WholeArrayMask::UInt8, .mean = 4.9708616e+14F, .standard_deviation = 2.91883864e+14F},
    {.type = DataType::uint64, .tuple_count = 4099, .mask = WholeArrayMask::None, .mean = 4.95126279e+14F, .standard_deviation = 2.87999636e+14F},
    {.type = DataType::uint64, .tuple_count = 4099, .mask = WholeArrayMask::Bool, .mean = 4.99055134e+14F, .standard_deviation = 2.8832394e+14F},
    {.type = DataType::uint64, .tuple_count = 4099, .mask = WholeArrayMask::UInt8, .mean = 4.98899979e+14F, .standard_deviation = 2.88816519e+14F},
    {.type = DataType::float32, .tuple_count = 1, .mask = WholeArrayMask::None, .mean = -61034.8555F, .standard_deviation = 0.0F},
    {.type = DataType::float32, .tuple_count = 1, .mask = WholeArrayMask::Bool, .mean = -61034.8555F, .standard_deviation = 0.0F},
    {.type = DataType::float32, .tuple_count = 1, .mask = WholeArrayMask::UInt8, .mean = -61034.8555F, .standard_deviation = 0.0F},
    {.type = DataType::float32, .tuple_count = 7, .mask = WholeArrayMask::None, .mean = 3489.18335F, .standard_deviation = 77122.4766F},
    {.type = DataType::float32, .tuple_count = 7, .mask = WholeArrayMask::Bool, .mean = -9825.34375F, .standard_deviation = 87424.2422F},
    {.type = DataType::float32, .tuple_count = 7, .mask = WholeArrayMask::UInt8, .mean = -1370.51489F, .standard_deviation = 90638.0469F},
    {.type = DataType::float32, .tuple_count = 1000, .mask = WholeArrayMask::None, .mean = 10691.876F, .standard_deviation = 84793.0547F},
    {.type = DataType::float32, .tuple_count = 1000, .mask = WholeArrayMask::Bool, .mean = 11291.0215F, .standard_deviation = 84673.6719F},
    {.type = DataType::float32, .tuple_count = 1000, .mask = WholeArrayMask::UInt8, .mean = 12846.1758F, .standard_deviation = 84588.3672F},
    {.type = DataType::float32, .tuple_count = 4099, .mask = WholeArrayMask::None, .mean = 12438.4717F, .standard_deviation = 83262.8359F},
    {.type = DataType::float32, .tuple_count = 4099, .mask = WholeArrayMask::Bool, .mean = 12555.8662F, .standard_deviation = 83336.8047F},
    {.type = DataType::float32, .tuple_count = 4099, .mask = WholeArrayMask::UInt8, .mean = 11588.7568F, .standard_deviation = 83303.8203F},
    {.type = DataType::float64, .tuple_count = 1, .mask = WholeArrayMask::None, .mean = -61034.8555F, .standard_deviation = 0.0F},
    {.type = DataType::float64, .tuple_count = 1, .mask = WholeArrayMask::Bool, .mean = -61034.8555F, .standard_deviation = 0.0F},
    {.type = DataType::float64, .tuple_count = 1, .mask = WholeArrayMask::UInt8, .mean = -61034.8555F, .standard_deviation = 0.0F},
    {.type = DataType::float64, .tuple_count = 7, .mask = WholeArrayMask::None, .mean = 3489.18359F, .standard_deviation = 77122.4844F},
    {.type = DataType::float64, .tuple_count = 7, .mask = WholeArrayMask::Bool, .mean = -9825.34277F, .standard_deviation = 87424.25F},
    {.type = DataType::float64, .tuple_count = 7, .mask = WholeArrayMask::UInt8, .mean = -1370.51428F, .standard_deviation = 90638.0469F},
    {.type = DataType::float64, .tuple_count = 1000, .mask = WholeArrayMask::None, .mean = 10691.876F, .standard_deviation = 84793.0547F},
    {.type = DataType::float64, .tuple_count = 1000, .mask = WholeArrayMask::Bool, .mean = 11291.0215F, .standard_deviation = 84673.6719F},
    {.type = DataType::float64, .tuple_count = 1000, .mask = WholeArrayMask::UInt8, .mean = 12846.1758F, .standard_deviation = 84588.3672F},
    {.type = DataType::float64, .tuple_count = 4099, .mask = WholeArrayMask::None, .mean = 12438.4717F, .standard_deviation = 83262.8359F},
    {.type = DataType::float64, .tuple_count = 4099, .mask = WholeArrayMask::Bool, .mean = 12555.8662F, .standard_deviation = 83336.8047F},
    {.type = DataType::float64, .tuple_count = 4099, .mask = WholeArrayMask::UInt8, .mean = 11588.7568F, .standard_deviation = 83303.8203F},
    {.type = DataType::boolean, .tuple_count = 200003, .mask = WholeArrayMask::None, .mean = 0.427273601F, .standard_deviation = 0.49468258F},
    {.type = DataType::uint16, .tuple_count = 200003, .mask = WholeArrayMask::Bool, .mean = 32829.7383F, .standard_deviation = 19073.0215F},
    {.type = DataType::uint16, .tuple_count = 200003, .mask = WholeArrayMask::UInt8, .mean = 32811.4453F, .standard_deviation = 19087.3457F},
    {.type = DataType::int32, .tuple_count = 200003, .mask = WholeArrayMask::None, .mean = 78616.4766F, .standard_deviation = 576418304.0F},
    {.type = DataType::int32, .tuple_count = 200003, .mask = WholeArrayMask::Bool, .mean = 1288596.75F, .standard_deviation = 575798720.0F},
}};
// clang-format on
// END GENERATED BY GenerateStatisticsGoldenValues.py

/**
 * @brief Returns the golden mean and deviation of MakeWholeArrayInput<T>(tupleCount) under a test mask.
 * @pre The mask selects at least one tuple.
 */
template <typename T>
GeneratedStatisticsGolden FindGeneratedGolden(usize tupleCount, WholeArrayMask maskKind)
{
  const auto iterPtr = std::ranges::find_if(k_GeneratedStatisticsGoldens, [tupleCount, maskKind](const GeneratedStatisticsGolden& golden) {
    return golden.type == GetDataType<T>() && golden.tuple_count == tupleCount && golden.mask == maskKind;
  });
  REQUIRE(iterPtr != k_GeneratedStatisticsGoldens.cend());
  return *iterPtr;
}

/**
 * @brief Returns the golden mean of MakeWholeArrayInput<T>(tupleCount) under a test mask, or 0 for an empty selection.
 */
template <typename T>
float32 GeneratedGoldenMean(usize tupleCount, WholeArrayMask maskKind)
{
  return maskKind == WholeArrayMask::AllMasked ? 0.0F : FindGeneratedGolden<T>(tupleCount, maskKind).mean;
}

/**
 * @brief Returns true when two Float32 values are both NaN, or differ by at most one unit in the last place.
 */
bool WithinOneFloat32Ulp(float32 actual, float32 expected)
{
  if(std::isnan(actual) || std::isnan(expected))
  {
    return std::isnan(actual) && std::isnan(expected);
  }
  return actual == expected || actual == std::nextafter(expected, std::numeric_limits<float32>::infinity()) || actual == std::nextafter(expected, -std::numeric_limits<float32>::infinity());
}

/**
 * @brief Writes test values to a store through one bulk write.
 */
template <typename T>
void WriteTestValues(AbstractDataStore<T>& store, const std::vector<T>& values)
{
  auto buffer = std::make_unique<T[]>(values.size());
  std::copy(values.cbegin(), values.cend(), buffer.get());
  auto writeResult = store.copyFromBuffer(0, nonstd::span<const T>(buffer.get(), values.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
}

/**
 * @enum BoolBytes
 * @brief Selects the byte that a test Boolean store holds for each true value.
 */
enum class BoolBytes
{
  Canonical,   ///< Byte 1 for each true value.
  NonCanonical ///< A nonzero byte from {1, 2, 127, 128, 255} for each true value, as h5py, MATLAB, or legacy writers can store.
};

/**
 * @brief Writes Boolean test values to a store through one bulk write.
 * @param store Destination store.
 * @param values Canonical values that the oracles use.
 * @param boolBytes Byte that the store holds for each true value.
 *
 * Non-canonical bytes go into the bool buffer through memcpy, so no bool conversion changes them. The test then
 * reads the store back and requires the same bytes. Thus the engines under test receive non-canonical bytes.
 */
void WriteBoolTestValues(AbstractDataStore<bool>& store, const std::vector<bool>& values, BoolBytes boolBytes)
{
  if(boolBytes == BoolBytes::Canonical)
  {
    WriteTestValues(store, values);
    return;
  }
  static_assert(sizeof(bool) == 1, "The non-canonical byte pattern requires one-byte bool objects.");
  constexpr std::array<uint8, 5> k_TrueBytes = {1, 2, 127, 128, 255};
  std::vector<uint8> bytes(values.size());
  for(usize index = 0; index < values.size(); ++index)
  {
    bytes[index] = values[index] ? k_TrueBytes[index % k_TrueBytes.size()] : 0;
  }
  auto buffer = std::make_unique<bool[]>(bytes.size());
  std::memcpy(buffer.get(), bytes.data(), bytes.size());
  auto writeResult = store.copyFromBuffer(0, nonstd::span<const bool>(buffer.get(), bytes.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);

  auto readBack = std::make_unique<bool[]>(bytes.size());
  auto readResult = store.copyIntoBuffer(0, nonstd::span<bool>(readBack.get(), bytes.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(readResult);
  REQUIRE(std::memcmp(readBack.get(), bytes.data(), bytes.size()) == 0);
}

/**
 * @brief Creates one array with an in-memory store, or with the out-of-core store that the ForceOutOfCore preference selects.
 * @pre With preferenceStore, the caller set the ForceOutOfCore storage preference.
 */
template <typename T>
DataArray<T>* CreateWholeArrayInput(DataStructure& dataStructure, const std::string& name, usize tupleCount, bool preferenceStore, DataObject::IdType parentId)
{
  if(!preferenceStore)
  {
    return DataArray<T>::template CreateWithStore<DataStore<T>>(dataStructure, name, {tupleCount}, {1}, parentId);
  }
  auto store = data_store_utilities::CreateDataStore<T>(dataStructure, DataPath({"Input", name}), {tupleCount}, {1});
  REQUIRE(store != nullptr);
  REQUIRE(store->getStoreType() == IDataStore::StoreType::OutOfCore);
  return DataArray<T>::Create(dataStructure, name, store, parentId);
}

/**
 * @brief Runs the filter on one ungrouped input and reads back every whole-array output.
 * @param execute Runs the filter; it receives the filter, the DataStructure, and the arguments.
 * @param values Input values.
 * @param maskKind Mask pattern, if any.
 * @param orderStatistics Enable the selected order outputs.
 * @param requests Median, unique count and mode switches, in that order.
 * @param preferenceStores True to create input stores through the storage preferences instead of as in-memory stores.
 * @param boolBytes Byte that Boolean input and Boolean mask stores hold for each true value.
 */
template <typename T, typename ExecuteT>
WholeArrayResult<T> RunWholeArrayCase(const ExecuteT& execute, const std::vector<T>& values, WholeArrayMask maskKind, bool orderStatistics, bool preferenceStores = false,
                                      BoolBytes boolBytes = BoolBytes::Canonical, std::array<bool, 3> requests = {true, true, true})
{
  DataStructure dataStructure;
  auto* inputGroupPtr = DataGroup::Create(dataStructure, "Input");
  REQUIRE(inputGroupPtr != nullptr);
  auto* inputArrayPtr = CreateWholeArrayInput<T>(dataStructure, "Values", values.size(), preferenceStores, inputGroupPtr->getId());
  REQUIRE(inputArrayPtr != nullptr);
  if constexpr(std::is_same_v<T, bool>)
  {
    WriteBoolTestValues(inputArrayPtr->getDataStoreRef(), values, boolBytes);
  }
  else
  {
    WriteTestValues(inputArrayPtr->getDataStoreRef(), values);
  }
  std::optional<DataPath> maskPath;
  if(maskKind == WholeArrayMask::Bool)
  {
    auto* maskPtr = CreateWholeArrayInput<bool>(dataStructure, "Mask", values.size(), preferenceStores, inputGroupPtr->getId());
    REQUIRE(maskPtr != nullptr);
    std::vector<bool> maskValues(values.size());
    for(usize index = 0; index < values.size(); ++index)
    {
      maskValues[index] = IsSelectedByTestMask(maskKind, index);
    }
    WriteBoolTestValues(maskPtr->getDataStoreRef(), maskValues, boolBytes);
    maskPath = DataPath({"Input", "Mask"});
  }
  else if(maskKind == WholeArrayMask::UInt8 || maskKind == WholeArrayMask::AllMasked)
  {
    auto* maskPtr = CreateWholeArrayInput<uint8>(dataStructure, "Mask", values.size(), preferenceStores, inputGroupPtr->getId());
    REQUIRE(maskPtr != nullptr);
    std::vector<uint8> maskValues(values.size());
    for(usize index = 0; index < values.size(); ++index)
    {
      // Nonzero values other than 1 must also select a tuple.
      maskValues[index] = IsSelectedByTestMask(maskKind, index) ? static_cast<uint8>(1 + index % 3) : 0;
    }
    WriteTestValues(maskPtr->getDataStoreRef(), maskValues);
    maskPath = DataPath({"Input", "Mask"});
  }

  ComputeArrayStatisticsFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindLength_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMin_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMax_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMean_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindStdDeviation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindSummation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_StandardizeData_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMedian_Key, std::make_any<bool>(orderStatistics && requests[0]));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindUniqueValues_Key, std::make_any<bool>(orderStatistics && requests[1]));
  constexpr bool k_SupportsMode = std::is_integral_v<T> && !std::is_same_v<T, bool>;
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMode_Key, std::make_any<bool>(orderStatistics && requests[2] && k_SupportsMode));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Input", "Values"})));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Statistics"})));
  if(maskPath.has_value())
  {
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_UseMask_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(*maskPath));
  }
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = execute(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const DataPath statisticsPath({"Statistics"});
  WholeArrayResult<T> result;
  REQUIRE_NOTHROW(result.length = dataStructure.getDataRefAs<UInt64ArrayType>(statisticsPath.createChildPath("Length"))[0]);
  REQUIRE_NOTHROW(result.minimum = dataStructure.getDataRefAs<DataArray<T>>(statisticsPath.createChildPath("Minimum"))[0]);
  REQUIRE_NOTHROW(result.maximum = dataStructure.getDataRefAs<DataArray<T>>(statisticsPath.createChildPath("Maximum"))[0]);
  REQUIRE_NOTHROW(result.mean = dataStructure.getDataRefAs<Float32ArrayType>(statisticsPath.createChildPath("Mean"))[0]);
  REQUIRE_NOTHROW(result.standard_deviation = dataStructure.getDataRefAs<Float32ArrayType>(statisticsPath.createChildPath("StandardDeviation"))[0]);
  REQUIRE_NOTHROW(result.summation = dataStructure.getDataRefAs<Float32ArrayType>(statisticsPath.createChildPath("Summation"))[0]);
  if(orderStatistics && requests[0])
  {
    REQUIRE_NOTHROW(result.median = dataStructure.getDataRefAs<Float32ArrayType>(statisticsPath.createChildPath("Median"))[0]);
  }
  if(orderStatistics && requests[1])
  {
    REQUIRE_NOTHROW(result.unique = dataStructure.getDataRefAs<Int32ArrayType>(statisticsPath.createChildPath("NumUniqueValues"))[0]);
  }
  if constexpr(k_SupportsMode)
  {
    if(orderStatistics && requests[2])
    {
      REQUIRE_NOTHROW(result.modes = dataStructure.getDataRefAs<NeighborList<T>>(statisticsPath.createChildPath("Mode")).getList(0));
    }
  }
  if(preferenceStores)
  {
    const auto* outputPtr = dataStructure.getDataAs<Float32ArrayType>(DataPath({"Input", "Standardized"}));
    REQUIRE(outputPtr != nullptr);
    REQUIRE(outputPtr->getDataStoreRef().getStoreType() == IDataStore::StoreType::OutOfCore);
  }
  result.standardized.resize(values.size());
  Result<> standardizedReadResult;
  REQUIRE_NOTHROW(standardizedReadResult = dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Input", "Standardized"})).getDataStoreRef().copyIntoBuffer(0, result.standardized));
  SIMPLNX_RESULT_REQUIRE_VALID(standardizedReadResult);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
  return result;
}

/**
 * @struct ElementOrderReference
 * @brief Whole-array counts, extrema, sums and order statistics computed in element order.
 *
 * Min and max use strict comparisons against the max() and lowest() sentinels, so NaN is ignored and the first
 * of equal values is kept. The sum uses Int64, UInt64, or Float64 in element order. The mean and the deviation
 * come from the golden tables and from ComputeFloat64Reference() instead.
 */
template <typename T>
struct ElementOrderReference
{
  uint64 length = 0;
  T minimum = {};
  T maximum = {};
  float32 summation = 0.0F;
  float32 median = 0.0F;
  int32 unique = 0;
  std::vector<T> modes;
  float64 absolute_sum = 0.0; ///< Sum of |x| over the selected values, for the summation regrouping bound.
};

template <typename T>
ElementOrderReference<T> ComputeElementOrderReference(const std::vector<T>& values, WholeArrayMask maskKind)
{
  using SumType = std::conditional_t<std::is_integral_v<T>, std::conditional_t<std::is_signed_v<T>, int64, uint64>, float64>;
  std::vector<T> selected;
  for(usize index = 0; index < values.size(); ++index)
  {
    if(IsSelectedByTestMask(maskKind, index))
    {
      selected.push_back(values[index]);
    }
  }
  ElementOrderReference<T> oracle;
  oracle.length = selected.size();
  if(selected.empty())
  {
    return oracle;
  }
  T minimum = std::numeric_limits<T>::max();
  T maximum = std::numeric_limits<T>::lowest();
  SumType sum = 0;
  for(const T value : selected)
  {
    if(value < minimum)
    {
      minimum = value;
    }
    if(value > maximum)
    {
      maximum = value;
    }
    sum += static_cast<SumType>(value);
    oracle.absolute_sum += std::fabs(static_cast<float64>(value));
  }
  oracle.minimum = minimum;
  oracle.maximum = maximum;
  oracle.summation = static_cast<float32>(sum);

  if constexpr(std::is_integral_v<T>)
  {
    std::sort(selected.begin(), selected.end());
    const T lower = selected[(selected.size() - 1) / 2];
    const T upper = selected[selected.size() / 2];
    oracle.median = selected.size() % 2 == 1 ? static_cast<float32>(upper) : static_cast<float32>((lower + upper) * 0.5F);
    usize maximumRun = 0;
    for(usize index = 0; index < selected.size();)
    {
      usize next = index;
      while(next < selected.size() && selected[next] == selected[index])
      {
        ++next;
      }
      const usize run = next - index;
      if(run > maximumRun)
      {
        maximumRun = run;
        oracle.modes.clear();
      }
      if(run == maximumRun)
      {
        oracle.modes.push_back(selected[index]);
      }
      ++oracle.unique;
      index = next;
    }
  }
  return oracle;
}

/**
 * @brief Compares two Float32 results that may differ by regrouped Float64 summation and one Float32 rounding.
 * @param actual Result under test.
 * @param expected Oracle result.
 * @param absoluteBound Largest Float64 difference that regrouped summation can produce before the Float32 cast.
 * @return True for equal NaN state and a difference within the bound plus two Float32 units in the last place.
 */
bool WithinRegroupedTolerance(float32 actual, float32 expected, float64 absoluteBound)
{
  if(std::isnan(expected) || std::isnan(actual))
  {
    return std::isnan(expected) && std::isnan(actual);
  }
  if(std::isinf(expected) || std::isinf(actual))
  {
    return actual == expected;
  }
  const float64 unitInLastPlace = std::fabs(static_cast<float64>(expected)) * static_cast<float64>(std::numeric_limits<float32>::epsilon());
  return std::fabs(static_cast<float64>(actual) - static_cast<float64>(expected)) <= absoluteBound + 2.0 * unitInLastPlace;
}

/**
 * @struct Float64Reference
 * @brief Plain Float64 mean and population deviation of the selected values.
 */
struct Float64Reference
{
  float64 mean = 0.0;
  float64 standard_deviation = 0.0;
};

/**
 * @brief Computes the mean, then the sum of squared differences from it, in Float64 and element order.
 *
 * The formula has no shift and no correction term, so it shares nothing with the engines. The generated test values
 * are small enough for it to be accurate. An empty selection gives 0 for both.
 */
template <typename T>
Float64Reference ComputeFloat64Reference(const std::vector<T>& values, WholeArrayMask maskKind)
{
  Float64Reference reference;
  float64 sum = 0.0;
  usize count = 0;
  for(usize index = 0; index < values.size(); ++index)
  {
    if(IsSelectedByTestMask(maskKind, index))
    {
      sum += static_cast<float64>(values[index]);
      ++count;
    }
  }
  if(count == 0)
  {
    return reference;
  }
  reference.mean = sum / static_cast<float64>(count);
  float64 sumOfSquares = 0.0;
  for(usize index = 0; index < values.size(); ++index)
  {
    if(IsSelectedByTestMask(maskKind, index))
    {
      const float64 difference = static_cast<float64>(values[index]) - reference.mean;
      sumOfSquares += difference * difference;
    }
  }
  reference.standard_deviation = std::sqrt(sumOfSquares / static_cast<float64>(count));
  return reference;
}

/**
 * @brief Checks the deviation and the standardized output against the plain Float64 reference within one Float32 ULP.
 *
 * Unselected tuples keep the value 0 that the created output array starts with.
 */
template <typename T>
void RequireDeviationMatchesFloat64Reference(const std::vector<T>& values, WholeArrayMask maskKind, const WholeArrayResult<T>& actual)
{
  const Float64Reference reference = ComputeFloat64Reference(values, maskKind);
  CHECK(WithinOneFloat32Ulp(actual.standard_deviation, static_cast<float32>(reference.standard_deviation)));
  REQUIRE(actual.standardized.size() == values.size());
  for(usize index = 0; index < values.size(); ++index)
  {
    const float32 expected = IsSelectedByTestMask(maskKind, index) ? static_cast<float32>((static_cast<float64>(values[index]) - reference.mean) / reference.standard_deviation) : 0.0F;
    CAPTURE(index, expected, actual.standardized[index]);
    CHECK(WithinOneFloat32Ulp(actual.standardized[index], expected));
  }
}

/**
 * @brief Compares results of the histogram engine with the oracles.
 * @param expectedMean Golden mean of the selected values.
 */
template <typename T>
void RequireHistogramResultMatchesOracle(const std::vector<T>& values, WholeArrayMask maskKind, const WholeArrayResult<T>& actual, float32 expectedMean)
{
  const ElementOrderReference<T> expected = ComputeElementOrderReference(values, maskKind);
  REQUIRE(actual.length == expected.length);
  REQUIRE(actual.minimum == expected.minimum);
  REQUIRE(actual.maximum == expected.maximum);
  REQUIRE(actual.summation == expected.summation);
  REQUIRE(WithinOneFloat32Ulp(actual.mean, expectedMean));
  REQUIRE(actual.median == expected.median);
  REQUIRE(actual.unique == expected.unique);
  if constexpr(!std::is_same_v<T, bool>)
  {
    REQUIRE(actual.modes == expected.modes);
  }
  RequireDeviationMatchesFloat64Reference(values, maskKind, actual);
}

/**
 * @brief Compares results of the two-pass engine with the oracles.
 * @param expectedMean Golden mean of the selected values.
 *
 * Integer extrema and sums are exact. Float sums may differ by regrouped Float64 summation, which is bounded by
 * n * eps * sum(|x|) before the Float32 cast.
 */
template <typename T>
void RequireTwoPassResultMatchesOracle(const std::vector<T>& values, WholeArrayMask maskKind, const WholeArrayResult<T>& actual, float32 expectedMean)
{
  const ElementOrderReference<T> expected = ComputeElementOrderReference(values, maskKind);
  REQUIRE(actual.length == expected.length);
  REQUIRE(actual.minimum == expected.minimum);
  REQUIRE(actual.maximum == expected.maximum);
  if constexpr(std::is_integral_v<T>)
  {
    REQUIRE(actual.summation == expected.summation);
  }
  else
  {
    const float64 sumBound = static_cast<float64>(expected.length) * std::numeric_limits<float64>::epsilon() * expected.absolute_sum;
    CHECK(WithinRegroupedTolerance(actual.summation, expected.summation, sumBound));
  }
  REQUIRE(WithinOneFloat32Ulp(actual.mean, expectedMean));
  RequireDeviationMatchesFloat64Reference(values, maskKind, actual);
}

/**
 * @brief Runs every length and mask case of the histogram engine for one type on the scanline path.
 */
template <typename T>
void RunHistogramOracleCases(unit_test::AlgorithmTestScenario scanlineScenario)
{
  // One tuple, one partial page, several pages with a partial last page, and a larger multi-page case.
  for(const usize tupleCount : {usize{1}, usize{7}, usize{1000}, usize{4099}})
  {
    for(const WholeArrayMask maskKind : {WholeArrayMask::None, WholeArrayMask::Bool, WholeArrayMask::UInt8, WholeArrayMask::AllMasked})
    {
      CAPTURE(std::string(DataTypeToString(GetDataType<T>()).view()), tupleCount, static_cast<int32>(maskKind));
      const std::vector<T> values = MakeWholeArrayInput<T>(tupleCount);
      const ScanSeamScope seams(k_SeamPageBytes, k_SeamBlockTuples);
      unit_test::AlgorithmTestScope scope(scanlineScenario);
      const auto execute = [&scope](ComputeArrayStatisticsFilter& filter, DataStructure& dataStructure, const Arguments& args) { return scope.executeFilter(filter, dataStructure, args); };
      const WholeArrayResult<T> actual = RunWholeArrayCase<T>(execute, values, maskKind, true);
      RequireHistogramResultMatchesOracle(values, maskKind, actual, GeneratedGoldenMean<T>(tupleCount, maskKind));

      usize maskBytes = 0;
      if(maskKind != WholeArrayMask::None)
      {
        maskBytes = maskKind == WholeArrayMask::Bool ? sizeof(bool) : sizeof(uint8);
      }
      const ComputeArrayStatisticsScanWitness witness = GetComputeArrayStatisticsScanWitnessForTesting();
      REQUIRE(witness.histogram_pages == ExpectedReductionPages(tupleCount, sizeof(T) + maskBytes));
      REQUIRE(witness.moment_pages == 0);
      REQUIRE(witness.deviation_pages == 0);
      REQUIRE(witness.standardize_pages > 0);
    }
  }
}

/**
 * @brief Runs every length and mask case of the two-pass engine for one type on the scanline path.
 */
template <typename T>
void RunTwoPassOracleCases(unit_test::AlgorithmTestScenario scanlineScenario)
{
  for(const usize tupleCount : {usize{1}, usize{7}, usize{1000}, usize{4099}})
  {
    for(const WholeArrayMask maskKind : {WholeArrayMask::None, WholeArrayMask::Bool, WholeArrayMask::UInt8, WholeArrayMask::AllMasked})
    {
      CAPTURE(std::string(DataTypeToString(GetDataType<T>()).view()), tupleCount, static_cast<int32>(maskKind));
      const std::vector<T> values = MakeWholeArrayInput<T>(tupleCount);
      const ScanSeamScope seams(k_SeamPageBytes, k_SeamBlockTuples);
      unit_test::AlgorithmTestScope scope(scanlineScenario);
      const auto execute = [&scope](ComputeArrayStatisticsFilter& filter, DataStructure& dataStructure, const Arguments& args) { return scope.executeFilter(filter, dataStructure, args); };
      const WholeArrayResult<T> actual = RunWholeArrayCase<T>(execute, values, maskKind, false);
      RequireTwoPassResultMatchesOracle(values, maskKind, actual, GeneratedGoldenMean<T>(tupleCount, maskKind));

      usize maskBytes = 0;
      if(maskKind != WholeArrayMask::None)
      {
        maskBytes = maskKind == WholeArrayMask::Bool ? sizeof(bool) : sizeof(uint8);
      }
      const usize expectedPages = ExpectedReductionPages(tupleCount, sizeof(T) + maskBytes);
      const ComputeArrayStatisticsScanWitness witness = GetComputeArrayStatisticsScanWitnessForTesting();
      REQUIRE(witness.histogram_pages == 0);
      REQUIRE(witness.moment_pages == expectedPages);
      // The deviation pass runs only when a tuple is selected.
      REQUIRE(witness.deviation_pages == (maskKind == WholeArrayMask::AllMasked ? 0 : expectedPages));
      REQUIRE(witness.standardize_pages > 0);
    }
  }
}

/**
 * @brief Returns true when two values have identical bits.
 */
template <typename T>
bool SameBits(T left, T right)
{
  using BytesType = std::array<std::byte, sizeof(T)>;
  return std::bit_cast<BytesType>(left) == std::bit_cast<BytesType>(right);
}

/**
 * @brief Requires bit-identical whole-array results.
 */
template <typename T>
void RequireBitIdentical(const WholeArrayResult<T>& left, const WholeArrayResult<T>& right)
{
  REQUIRE(left.length == right.length);
  REQUIRE(SameBits(left.minimum, right.minimum));
  REQUIRE(SameBits(left.maximum, right.maximum));
  REQUIRE(SameBits(left.mean, right.mean));
  REQUIRE(SameBits(left.median, right.median));
  REQUIRE(SameBits(left.standard_deviation, right.standard_deviation));
  REQUIRE(SameBits(left.summation, right.summation));
  REQUIRE(left.unique == right.unique);
  REQUIRE(left.modes == right.modes);
  REQUIRE(left.standardized.size() == right.standardized.size());
  REQUIRE((left.standardized.empty() || std::memcmp(left.standardized.data(), right.standardized.data(), left.standardized.size() * sizeof(float32)) == 0));
}

/**
 * @brief Runs one scanline whole-array case with the given page budget and optional TBB thread limit.
 * @param threadLimit Maximum TBB parallelism, or 0 for the default.
 */
template <typename T>
WholeArrayResult<T> RunScanlineWithLimits(unit_test::AlgorithmTestScenario scanlineScenario, const std::vector<T>& values, bool orderStatistics, usize pageBytes, usize threadLimit)
{
#ifdef SIMPLNX_ENABLE_MULTICORE
  std::optional<tbb::global_control> parallelismLimit;
  if(threadLimit != 0)
  {
    parallelismLimit.emplace(tbb::global_control::max_allowed_parallelism, threadLimit);
  }
#endif
  const ScanSeamScope seams(pageBytes, k_SeamBlockTuples);
  unit_test::AlgorithmTestScope scope(scanlineScenario);
  const auto execute = [&scope](ComputeArrayStatisticsFilter& filter, DataStructure& dataStructure, const Arguments& args) { return scope.executeFilter(filter, dataStructure, args); };
  auto result = RunWholeArrayCase<T>(execute, values, WholeArrayMask::Bool, orderStatistics);
  REQUIRE(GetComputeArrayStatisticsScanWitnessForTesting().has_statistics);
  return result;
}

/**
 * @brief Requires that every nonzero Boolean byte counts as one true value in each whole-array engine.
 * @param execute Runs the filter; it receives the filter, the DataStructure, and the arguments.
 * @param tupleCount Input tuples.
 * @param preferenceStores True to create the input and mask stores through the storage preferences.
 *
 * The oracles use the canonical values. The stores hold the bytes {1, 2, 127, 128, 255} for true values. A
 * non-canonical byte that reaches an engine as a bool object gives a counter index past the Boolean histogram,
 * or adds a selection weight larger than one.
 */
template <typename ExecuteT>
void RequireNonCanonicalBoolBytesCountOnce(const ExecuteT& execute, usize tupleCount, bool preferenceStores)
{
  {
    INFO("Boolean input on the histogram engine");
    const std::vector<bool> values = MakeWholeArrayInput<bool>(tupleCount);
    const uint64 trueCount = static_cast<uint64>(std::count(values.cbegin(), values.cend(), true));
    REQUIRE(trueCount > 0);
    REQUIRE(trueCount < tupleCount);
    const auto actual = RunWholeArrayCase<bool>(execute, values, WholeArrayMask::None, true, preferenceStores, BoolBytes::NonCanonical);
    REQUIRE(actual.length == tupleCount);
    REQUIRE(actual.summation == static_cast<float32>(trueCount));
    REQUIRE(actual.mean == static_cast<float32>(trueCount) / static_cast<float32>(tupleCount));
    REQUIRE(actual.minimum == false);
    REQUIRE(actual.maximum == true);
    REQUIRE(actual.unique == 2);
    RequireHistogramResultMatchesOracle(values, WholeArrayMask::None, actual, GeneratedGoldenMean<bool>(tupleCount, WholeArrayMask::None));
  }
  {
    INFO("UInt16 input with a Boolean mask on the histogram engine");
    const std::vector<uint16> values = MakeWholeArrayInput<uint16>(tupleCount);
    const auto actual = RunWholeArrayCase<uint16>(execute, values, WholeArrayMask::Bool, true, preferenceStores, BoolBytes::NonCanonical);
    const ElementOrderReference<uint16> expected = ComputeElementOrderReference(values, WholeArrayMask::Bool);
    REQUIRE(actual.length == expected.length);
    REQUIRE(actual.summation == expected.summation);
    RequireHistogramResultMatchesOracle(values, WholeArrayMask::Bool, actual, GeneratedGoldenMean<uint16>(tupleCount, WholeArrayMask::Bool));
  }
  {
    INFO("Int32 input with a Boolean mask on the two-pass engine");
    const std::vector<int32> values = MakeWholeArrayInput<int32>(tupleCount);
    const auto actual = RunWholeArrayCase<int32>(execute, values, WholeArrayMask::Bool, false, preferenceStores, BoolBytes::NonCanonical);
    RequireTwoPassResultMatchesOracle(values, WholeArrayMask::Bool, actual, GeneratedGoldenMean<int32>(tupleCount, WholeArrayMask::Bool));
  }
  {
    INFO("Int32 input with a Boolean mask on the sorted exact path");
    const std::vector<int32> values = MakeWholeArrayInput<int32>(tupleCount);
    const auto actual = RunWholeArrayCase<int32>(execute, values, WholeArrayMask::Bool, true, preferenceStores, BoolBytes::NonCanonical);
    const ElementOrderReference<int32> expected = ComputeElementOrderReference(values, WholeArrayMask::Bool);
    const GeneratedStatisticsGolden golden = FindGeneratedGolden<int32>(tupleCount, WholeArrayMask::Bool);
    REQUIRE(actual.length == expected.length);
    REQUIRE(actual.minimum == expected.minimum);
    REQUIRE(actual.maximum == expected.maximum);
    REQUIRE(actual.summation == expected.summation);
    REQUIRE(WithinOneFloat32Ulp(actual.mean, golden.mean));
    REQUIRE(actual.median == expected.median);
    REQUIRE(actual.unique == expected.unique);
    REQUIRE(actual.modes == expected.modes);
    REQUIRE(WithinOneFloat32Ulp(actual.standard_deviation, golden.standard_deviation));
    RequireDeviationMatchesFloat64Reference(values, WholeArrayMask::Bool, actual);
  }
}
} // namespace

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: whole-array histogram engine matches the scanline oracle", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  Application::GetOrCreateInstance();
  const auto scanlineScenario = SelectScanlineInMemoryScenario();
  if(!scanlineScenario.has_value())
  {
    SUCCEED("The scanline engine contract is omitted by the InCoreOnly selection.");
    return;
  }
  RunHistogramOracleCases<bool>(*scanlineScenario);
  RunHistogramOracleCases<int8>(*scanlineScenario);
  RunHistogramOracleCases<uint8>(*scanlineScenario);
  RunHistogramOracleCases<int16>(*scanlineScenario);
  RunHistogramOracleCases<uint16>(*scanlineScenario);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: whole-array histogram order statistics", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  Application::GetOrCreateInstance();
  const auto scanlineScenario = SelectScanlineInMemoryScenario();
  if(!scanlineScenario.has_value())
  {
    SUCCEED("The scanline engine contract is omitted by the InCoreOnly selection.");
    return;
  }
  const ScanSeamScope seams(k_SeamPageBytes, k_SeamBlockTuples);
  unit_test::AlgorithmTestScope scope(*scanlineScenario);
  const auto execute = [&scope](ComputeArrayStatisticsFilter& filter, DataStructure& dataStructure, const Arguments& args) { return scope.executeFilter(filter, dataStructure, args); };

  SECTION("signed values with two tied modes and an odd length")
  {
    const std::vector<int16> values = {-300, 7, -300, 12, 7, -32768, 32767};
    const auto actual = RunWholeArrayCase<int16>(execute, values, WholeArrayMask::None, true);
    REQUIRE(actual.minimum == -32768);
    REQUIRE(actual.maximum == 32767);
    REQUIRE(actual.median == 7.0F);
    REQUIRE(actual.unique == 5);
    REQUIRE(actual.modes == std::vector<int16>{-300, 7});
    RequireHistogramResultMatchesOracle(values, WholeArrayMask::None, actual, k_GoldenInt16TiedModes.mean);
  }

  SECTION("negative int8 values with an even length average the middle pair")
  {
    const std::vector<int8> values = {-128, -5, -4, 127, -5, -4};
    const auto actual = RunWholeArrayCase<int8>(execute, values, WholeArrayMask::None, true);
    REQUIRE(actual.median == -4.5F);
    REQUIRE(actual.modes == std::vector<int8>{-5, -4});
    REQUIRE(actual.unique == 4);
    RequireHistogramResultMatchesOracle(values, WholeArrayMask::None, actual, k_GoldenInt8EvenCount.mean);
  }

  SECTION("every value is a mode")
  {
    const std::vector<uint8> values = {9, 3, 255, 0};
    const auto actual = RunWholeArrayCase<uint8>(execute, values, WholeArrayMask::None, true);
    REQUIRE(actual.median == 6.0F);
    REQUIRE(actual.modes == std::vector<uint8>{0, 3, 9, 255});
    RequireHistogramResultMatchesOracle(values, WholeArrayMask::None, actual, k_GoldenUInt8EveryValueIsAMode.mean);
  }

  SECTION("Boolean median with even and odd lengths")
  {
    const std::vector<bool> evenValues = {true, false, false, true};
    const auto even = RunWholeArrayCase<bool>(execute, evenValues, WholeArrayMask::None, true);
    REQUIRE(even.median == 0.5F);
    REQUIRE(even.unique == 2);
    RequireHistogramResultMatchesOracle(evenValues, WholeArrayMask::None, even, k_GoldenBoolEvenCount.mean);
    const std::vector<bool> oddValues = {true, false, true};
    const auto odd = RunWholeArrayCase<bool>(execute, oddValues, WholeArrayMask::None, true);
    REQUIRE(odd.median == 1.0F);
    RequireHistogramResultMatchesOracle(oddValues, WholeArrayMask::None, odd, k_GoldenBoolOddCount.mean);
  }

  SECTION("all-masked input has no mode entries and zero extrema")
  {
    const std::vector<uint16> values = {4, 5, 6};
    const auto actual = RunWholeArrayCase<uint16>(execute, values, WholeArrayMask::AllMasked, true);
    REQUIRE(actual.length == 0);
    REQUIRE(actual.minimum == 0);
    REQUIRE(actual.maximum == 0);
    REQUIRE(actual.mean == 0.0F);
    REQUIRE(actual.median == 0.0F);
    REQUIRE(actual.standard_deviation == 0.0F);
    REQUIRE(actual.unique == 0);
    REQUIRE(actual.modes.empty());
    REQUIRE(actual.standardized == std::vector<float32>{0.0F, 0.0F, 0.0F});
  }

  SECTION("one tuple")
  {
    const std::vector<int16> values = {-17};
    const auto actual = RunWholeArrayCase<int16>(execute, values, WholeArrayMask::None, true);
    REQUIRE(actual.length == 1);
    REQUIRE(actual.minimum == -17);
    REQUIRE(actual.maximum == -17);
    REQUIRE(actual.mean == -17.0F);
    REQUIRE(actual.median == -17.0F);
    REQUIRE(actual.standard_deviation == 0.0F);
    REQUIRE(actual.modes == std::vector<int16>{-17});
    REQUIRE(std::isnan(actual.standardized[0]));
  }
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: whole-array two-pass engine matches the scanline oracle", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  Application::GetOrCreateInstance();
  const auto scanlineScenario = SelectScanlineInMemoryScenario();
  if(!scanlineScenario.has_value())
  {
    SUCCEED("The scanline engine contract is omitted by the InCoreOnly selection.");
    return;
  }
  RunTwoPassOracleCases<int32>(*scanlineScenario);
  RunTwoPassOracleCases<uint32>(*scanlineScenario);
  RunTwoPassOracleCases<int64>(*scanlineScenario);
  RunTwoPassOracleCases<uint64>(*scanlineScenario);
  RunTwoPassOracleCases<float32>(*scanlineScenario);
  RunTwoPassOracleCases<float64>(*scanlineScenario);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: Float32 mode is rejected before execution", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  Application::GetOrCreateInstance();
  DataStructure data;
  REQUIRE(Float32ArrayType::CreateWithStore<DataStore<float32>>(data, "Values", {4}, {1}) != nullptr);
  ComputeArrayStatisticsFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Values"})));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Statistics"})));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMode_Key, std::make_any<bool>(true));
  auto preflight = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflight.output_actions);
  REQUIRE(preflight.output_actions.errors().front().code == -57211);
}

TEMPLATE_TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: exact outputs preserve the block moments", "[SimplnxCore][ComputeArrayStatisticsFilter]", int32, uint32, int64, uint64, float32, float64)
{
  Application::GetOrCreateInstance();
  using T = TestType;
  const ScanSeamScope seams(k_SeamPageBytes, k_SeamBlockTuples);
  // Each seven-element set has median 3 and two modes, 3 and 5.
  std::vector<T> values;
  for(usize i = 0; i < 20; ++i)
  {
    values.insert(values.end(), {5, 1, 3, 3, 5, 7, 0});
  }
  std::optional<WholeArrayResult<T>> reference;
  for(const auto scenario : unit_test::SelectAlgorithmTestScenariosForInMemoryStores())
  {
    unit_test::AlgorithmTestScope scope(scenario);
    const auto execute = [&scope](auto& filter, auto& data, const auto& args) { return scope.executeFilter(filter, data, args); };
    for(const bool median : {false, true})
    {
      for(const bool unique : {false, true})
      {
        for(const bool mode : {false, true})
        {
          if(mode && std::is_floating_point_v<T>)
          {
            continue;
          }
          CAPTURE(scenario, median, unique, mode);
          ResetComputeArrayStatisticsScanWitnessForTesting();
          auto result = RunWholeArrayCase<T>(execute, values, WholeArrayMask::None, true, false, BoolBytes::Canonical, {median, unique, mode});
          REQUIRE(result.median == (median ? 3.0F : 0.0F));
          REQUIRE(result.unique == (unique ? 5 : 0));
          REQUIRE(result.modes == (mode ? std::vector<T>{3, 5} : std::vector<T>{}));
          const auto witness = GetComputeArrayStatisticsScanWitnessForTesting();
          REQUIRE(witness.moment_pages > 0);
          REQUIRE(witness.deviation_pages == witness.moment_pages);
          REQUIRE(witness.standardize_pages > 0);
          result.median = 0;
          result.unique = 0;
          result.modes.clear();
          if(!reference)
          {
            reference = result;
          }
          RequireBitIdentical(*reference, result);
        }
      }
    }
  }
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: fixed block cancellation and resident zero grant", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  Application::GetOrCreateInstance();
  constexpr usize k_Block = usize{1024} * 1024 / sizeof(float32);
  std::vector<float32> values(k_Block + 2, 0);
  values[k_Block - 1] = 0x1p60F;
  values[k_Block] = -0x1p60F;
  values[k_Block + 1] = 1;
  auto& budget = CacheMemoryBudgetManager::Instance();
  std::optional<WholeArrayResult<float32>> reference;
  for(const auto scenario : unit_test::SelectAlgorithmTestScenariosForInMemoryStores())
  {
    unit_test::AlgorithmTestScope scope(scenario);
    const auto execute = [&scope](auto& filter, auto& data, const auto& args) { return scope.executeFilter(filter, data, args); };
    for(bool constrained : {false, true})
    {
      auto pressure = budget.reserveWorkingMemory(constrained ? budget.maximumWorkingMemoryBytes() : 0);
      if(constrained)
      {
        REQUIRE(budget.maximumWorkingMemoryBytes() == budget.reservedWorkingMemoryBytes());
      }
      const auto result = RunWholeArrayCase<float32>(execute, values, WholeArrayMask::None, true);
      // In the second block -2^60 + 1 rounds to -2^60. The two block sums cancel exactly.
      REQUIRE(result.summation == 0);
      REQUIRE(result.mean == 0);
      REQUIRE(result.median == 0);
      REQUIRE(result.unique == 4);
      if(!reference)
      {
        reference = result;
      }
      RequireBitIdentical(*reference, result);
    }
  }
}

TEMPLATE_TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: median ranks distinguish signed zeros but unique count does not", "[SimplnxCore][ComputeArrayStatisticsFilter]", float32, float64)
{
  Application::GetOrCreateInstance();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  const auto execute = [&scope](auto& filter, auto& data, const auto& args) { return scope.executeFilter(filter, data, args); };
  for(const bool positiveMajority : {false, true})
  {
    const TestType majority = positiveMajority ? 0.0F : -0.0F;
    const std::vector<TestType> values = {1, -majority, -1, majority, majority};
    const auto combined = RunWholeArrayCase<TestType>(execute, values, WholeArrayMask::None, true);
    const auto medianOnly = RunWholeArrayCase<TestType>(execute, values, WholeArrayMask::None, true, false, BoolBytes::Canonical, {true, false, false});
    CHECK(combined.unique == 3);
    CHECK(SameBits(combined.median, static_cast<float32>(majority)));
    CHECK(SameBits(medianOnly.median, combined.median));
  }
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: nonfinite data stays bitwise repeatable", "[SimplnxCore][ComputeArrayStatisticsFilter][.OocStoreContract]")
{
  unit_test::LoadPlugins();
  const auto infinity = std::numeric_limits<float32>::infinity();
  // Place distinct NaN representations across the middle ranks without prescribing a result.
  std::vector<float32> values(513, std::bit_cast<float32>(uint32{0xffc00001}));
  std::fill_n(values.begin(), 254, std::bit_cast<float32>(uint32{0x7fc00002}));
  values[0] = -0.0F;
  values[1] = infinity;
  values[257] = 0.0F;
  values[258] = -infinity;
  std::optional<WholeArrayResult<float32>> reference;
  for(const bool serial : {true, false})
  {
#ifdef SIMPLNX_ENABLE_MULTICORE
    std::optional<tbb::global_control> threads;
    if(serial)
    {
      threads.emplace(tbb::global_control::max_allowed_parallelism, 1);
    }
#endif
    for(const usize bytes : {k_SeamPageBytes, 4 * k_SeamPageBytes})
    {
      const ScanSeamScope seams(bytes, k_SeamBlockTuples);
      for(bool disk : {false, true})
      {
        const unit_test::PreferencesSentinel preferences(disk ? DataStorageMode::ForceOutOfCore : DataStorageMode::ForceInCore, 1);
        const auto execute = [disk](auto& filter, auto& data, const auto& args) {
          ResetAlgorithmPathExecutionCounts();
          auto result = filter.execute(data, args);
          const auto counts = GetAlgorithmPathExecutionCounts();
          REQUIRE((disk ? counts.out_of_core_on_out_of_core_store : counts.in_core_on_in_memory_store) == 1);
          return result;
        };
        auto result = RunWholeArrayCase<float32>(execute, values, WholeArrayMask::None, true, disk);
        const auto medianOnly = RunWholeArrayCase<float32>(execute, values, WholeArrayMask::None, true, disk, BoolBytes::Canonical, {true, false, false});
        REQUIRE(SameBits(medianOnly.median, result.median));
        if(!reference)
        {
          reference = result;
        }
        RequireBitIdentical(*reference, result);
      }
    }
  }
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: whole-array engines do not depend on the thread count or page size", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  Application::GetOrCreateInstance();
  const auto scanlineScenario = SelectScanlineInMemoryScenario();
  if(!scanlineScenario.has_value())
  {
    SUCCEED("The scanline engine contract is omitted by the InCoreOnly selection.");
    return;
  }
#ifdef SIMPLNX_ENABLE_MULTICORE
  // One thread against the default limit, which permits every core of the machine.
  constexpr usize k_SerialLimit = 1;
#else
  constexpr usize k_SerialLimit = 0;
#endif
  const auto compareType = [&scanlineScenario](auto typeTag, bool orderStatistics) {
    using T = decltype(typeTag);
    CAPTURE(std::string(DataTypeToString(GetDataType<T>()).view()));
    // This count leaves at least four blocks in the last page for both page budgets.
    const std::vector<T> values = MakeWholeArrayInput<T>(20480);
    // Include the standardized output so every phase can dispatch at least four blocks per full page.
    constexpr usize k_PageBytes = 4 * k_SeamBlockTuples * (sizeof(T) + sizeof(bool) + sizeof(float32));
    const WholeArrayResult<T> serial = RunScanlineWithLimits<T>(*scanlineScenario, values, orderStatistics, k_PageBytes, k_SerialLimit);
    const WholeArrayResult<T> parallel = RunScanlineWithLimits<T>(*scanlineScenario, values, orderStatistics, k_PageBytes, 0);
    RequireBitIdentical(serial, parallel);
    // A four-times larger page keeps the same global block grid.
    const WholeArrayResult<T> largerPages = RunScanlineWithLimits<T>(*scanlineScenario, values, orderStatistics, 4 * k_PageBytes, 0);
    RequireBitIdentical(serial, largerPages);
  };
  compareType(uint16{}, true);
  compareType(int8{}, true);
  compareType(int32{}, false);
  compareType(uint64{}, false);
  compareType(float32{}, false);
  compareType(float64{}, false);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: grants bound disk pages and histogram slots", "[SimplnxCore][ComputeArrayStatisticsFilter][.OocStoreContract]")
{
  unit_test::LoadPlugins();
  if(!data_store_utilities::GetIOCollection().hasDataStoreCreationFunction("HDF5-OOC"))
  {
    return;
  }
  constexpr usize k_Block = 64;
  constexpr usize k_Count = 3 * k_Block + 7;
  const ScanSeamScope seams(4096, k_Block);
  auto& budget = CacheMemoryBudgetManager::Instance();
  const auto initial = budget.reservedWorkingMemoryBytes();
  const auto compare = [&]<typename T>(const std::vector<T>& input, usize available) {
    std::optional<WholeArrayResult<T>> reference;
    for(const auto scenario : unit_test::SelectAlgorithmTestScenariosForInMemoryStores())
    {
      unit_test::AlgorithmTestScope scope(scenario);
      const auto execute = [&scope](auto& filter, auto& data, const auto& args) { return scope.executeFilter(filter, data, args); };
      auto actual = RunWholeArrayCase<T>(execute, input, WholeArrayMask::UInt8, true);
      if(!reference)
      {
        reference = actual;
      }
      RequireBitIdentical(*reference, actual);
    }
    const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceOutOfCore, 1);
    const auto execute = [&](auto& filter, auto& data, const auto& args) {
      const auto pressure = budget.reserveWorkingMemory(budget.maximumWorkingMemoryBytes() - initial - available);
      const auto before = budget.reservedWorkingMemoryBytes();
      ResetComputeArrayStatisticsScanWitnessForTesting();
      uint64 highest = 0;
      const IFilter::MessageHandler handler{[&](const IFilter::Message& message) {
        if(message.progress >= 0)
        {
          highest = std::max(highest, budget.reservedWorkingMemoryBytes() - before);
        }
      }};
      auto result = filter.execute(data, args, nullptr, handler);
      CHECK(highest == available);
      CHECK(budget.reservedWorkingMemoryBytes() == before);
      return result;
    };
    auto actual = RunWholeArrayCase<T>(execute, input, WholeArrayMask::UInt8, true, true);
    RequireBitIdentical(*reference, actual);
    const auto witness = GetComputeArrayStatisticsScanWitnessForTesting();
    if constexpr(std::is_same_v<T, uint16>)
    {
      CHECK(witness.histogram_slots == 1);
      CHECK(witness.histogram_pages == 4);
    }
    else
    {
      CHECK(witness.moment_pages == 4);
      CHECK(witness.deviation_pages == 4);
      CHECK(witness.standardize_pages == 4);
    }
    CHECK(budget.reservedWorkingMemoryBytes() == initial);
  };
  // One worker histogram, its merged copy, space for all tied modes and one masked input block.
  compare(MakeWholeArrayInput<uint16>(k_Count), 65536 * (2 * sizeof(uint64) + sizeof(uint16)) + k_Block * 3);
  // A grant for one masked Float32 output block cannot fit two input blocks plus their partials.
  compare(MakeWholeArrayInput<float32>(k_Count), k_Block * 9);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: small grants run every phase on fallback pieces", "[SimplnxCore][ComputeArrayStatisticsFilter][.OocStoreContract]")
{
  unit_test::LoadPlugins();
  if(!data_store_utilities::GetIOCollection().hasDataStoreCreationFunction("HDF5-OOC"))
  {
    SUCCEED("No out-of-core store format is registered.");
    return;
  }
  auto& budget = CacheMemoryBudgetManager::Instance();
  const auto initial = budget.reservedWorkingMemoryBytes();
  // Runs one array in memory, then on disk with no free working memory and with one byte less than the smallest
  // phase minimum. Every phase then falls back to its fixed piece, gives the same outputs and reserves nothing.
  const auto compare = [&]<typename T>(const std::vector<T>& input, WholeArrayMask maskKind, uint64 smallestMinimum, usize standardizeTupleBytes) {
    CAPTURE(std::string(DataTypeToString(GetDataType<T>()).view()), input.size());
    std::optional<WholeArrayResult<T>> reference;
    for(const auto scenario : unit_test::SelectAlgorithmTestScenariosForInMemoryStores())
    {
      unit_test::AlgorithmTestScope scope(scenario);
      const auto execute = [&scope](auto& filter, auto& data, const auto& args) { return scope.executeFilter(filter, data, args); };
      auto actual = RunWholeArrayCase<T>(execute, input, maskKind, true);
      if(!reference)
      {
        reference = actual;
      }
      RequireBitIdentical(*reference, actual);
    }
    const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceOutOfCore, 1);
    for(const uint64 available : {uint64{0}, smallestMinimum - 1})
    {
      CAPTURE(available);
      const auto execute = [&](auto& filter, auto& data, const auto& args) {
        const auto pressure = budget.reserveWorkingMemory(budget.maximumWorkingMemoryBytes() - initial - available);
        const auto before = budget.reservedWorkingMemoryBytes();
        ResetComputeArrayStatisticsScanWitnessForTesting();
        uint64 highest = 0;
        const IFilter::MessageHandler handler{[&](const IFilter::Message& message) {
          if(message.progress >= 0)
          {
            highest = std::max(highest, budget.reservedWorkingMemoryBytes() - before);
          }
        }};
        auto result = filter.execute(data, args, nullptr, handler);
        // A grant below the minimum must be released, not kept.
        CHECK(highest == 0);
        CHECK(budget.reservedWorkingMemoryBytes() == before);
        return result;
      };
      const auto actual = RunWholeArrayCase<T>(execute, input, maskKind, true, true);
      RequireBitIdentical(*reference, actual);
      const auto witness = GetComputeArrayStatisticsScanWitnessForTesting();
      CHECK(witness.largest_standardize_piece > 0);
      CHECK(witness.largest_standardize_piece <= usize{1024} * 1024 / standardizeTupleBytes);
      CHECK(budget.reservedWorkingMemoryBytes() == initial);
    }
  };
  // The minimums follow PlanReductionPages() with the production block of 1 MiB of input values.
  {
    // UInt8: the histogram phase has the smallest minimum, two histograms of 256 counters, 256 mode bytes and one
    // block of 300,000 values. The Standardize fallback piece of 209,715 tuples is smaller than that block.
    constexpr usize k_Count = 300000;
    compare(MakeWholeArrayInput<uint8>(k_Count), WholeArrayMask::None, usize{2} * 256 * sizeof(uint64) + 256 + k_Count, sizeof(uint8) + sizeof(float32));
  }
  {
    // UInt16 with a mask on disk: two histograms of 65,536 counters, the mode bytes and one masked block of
    // 524,288 tuples, 2.625 MiB, the largest fallback of the statistics engines.
    constexpr usize k_Block = usize{1024} * 1024 / sizeof(uint16);
    compare(MakeWholeArrayInput<uint16>(600000), WholeArrayMask::UInt8, usize{2} * 65536 * sizeof(uint64) + 65536 * sizeof(uint16) + k_Block * (sizeof(uint16) + sizeof(uint8)),
            sizeof(uint16) + sizeof(uint8) + sizeof(float32));
  }
  {
    // Int64 with a mask, order statistics over several order pages, deviation and Standardize. The moments phase
    // needs one masked block and one block partial: count, minimum, maximum and a two-word sum, 40 bytes. The order
    // pass needs one page of 65,536 tuples, with sort records when an external sort is available.
    constexpr usize k_Block = usize{1024} * 1024 / sizeof(int64);
    const uint64 moments = k_Block * (sizeof(int64) + sizeof(uint8)) + 40;
    const uint64 recordBytes = data_store_utilities::GetIOCollection().hasExternalSortCapability() ? sizeof(int32) + sizeof(int64) + sizeof(uint64) : 0;
    const uint64 order = 65536 * (sizeof(int64) + sizeof(uint8) + recordBytes);
    compare(MakeWholeArrayInput<int64>(200003), WholeArrayMask::UInt8, std::min(moments, order), sizeof(int64) + sizeof(uint8) + sizeof(float32));
  }
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: an out-of-core standardized output reserves its pieces", "[SimplnxCore][ComputeArrayStatisticsFilter][.OocStoreContract]")
{
  unit_test::LoadPlugins();
  if(!data_store_utilities::GetIOCollection().hasDataStoreCreationFunction("HDF5-OOC"))
  {
    SUCCEED("No out-of-core store format is registered.");
    return;
  }
  constexpr usize k_Block = 64;
  constexpr usize k_Count = 3 * k_Block + 7;
  // A 4096-byte page fits 12 blocks of 5 logical bytes per tuple, so one page holds all four blocks.
  constexpr usize k_PlannedPageTuples = 4 * k_Block;
  const ScanSeamScope seams(4096, k_Block);
  auto& budget = CacheMemoryBudgetManager::Instance();
  const auto initial = budget.reservedWorkingMemoryBytes();
  // The input stays an in-memory DataStore. Only the outputs follow the out-of-core preference.
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceOutOfCore, 1);
  uint64 highest = 0;
  const auto execute = [&](auto& filter, auto& data, const auto& args) {
    const auto before = budget.reservedWorkingMemoryBytes();
    const IFilter::MessageHandler handler{[&](const IFilter::Message& message) {
      if(message.progress >= 0)
      {
        highest = std::max(highest, budget.reservedWorkingMemoryBytes() - before);
      }
    }};
    auto result = filter.execute(data, args, nullptr, handler);
    const auto& input = data.template getDataRefAs<UInt8ArrayType>(DataPath({"Input", "Values"}));
    const auto& output = data.template getDataRefAs<Float32ArrayType>(DataPath({"Input", "Standardized"}));
    CHECK(input.getDataStoreRef().getStoreType() == IDataStore::StoreType::InMemory);
    CHECK(output.getDataStoreRef().getStoreType() == IDataStore::StoreType::OutOfCore);
    return result;
  };
  RunWholeArrayCase<uint8>(execute, MakeWholeArrayInput<uint8>(k_Count), WholeArrayMask::None, true);
  // The resident input reserves nothing in the reduction phases. Standardize reserves its output page.
  CHECK(highest == k_PlannedPageTuples * sizeof(float32));
  CHECK(GetComputeArrayStatisticsScanWitnessForTesting().standardize_pages == 1);
  CHECK(budget.reservedWorkingMemoryBytes() == initial);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: progress follows completed pages on the caller", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  Application::GetOrCreateInstance();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const usize count = GENERATE(31, 513);
  CAPTURE(scenario, count);
  const ScanSeamScope seams(k_SeamPageBytes, k_SeamBlockTuples);
  unit_test::AlgorithmTestScope scope(scenario);
  const auto caller = std::this_thread::get_id();
  bool callerOnly = true;
  std::vector<IFilter::Message> messages;
  const IFilter::MessageHandler handler{[&](const IFilter::Message& message) {
    if(message.progress >= 0)
    {
      callerOnly &= std::this_thread::get_id() == caller;
      messages.push_back(message);
    }
  }};
  const auto execute = [&](auto& filter, auto& data, const auto& args) { return scope.executeFilter(filter, data, args, nullptr, handler); };
  const auto requirePhase = [&](const std::string& phase) {
    int32 last = -1;
    for(const auto& message : messages)
    {
      if(message.message.starts_with(phase))
      {
        CHECK(message.progress > last);
        last = message.progress;
      }
    }
    CHECK(last == 100);
  };
  SECTION("Histogram")
  {
    RunWholeArrayCase<uint16>(execute, MakeWholeArrayInput<uint16>(count), WholeArrayMask::UInt8, true);
    requirePhase("Counting histogram values");
  }
  SECTION("Moments and order statistics")
  {
    RunWholeArrayCase<float32>(execute, MakeWholeArrayInput<float32>(count), WholeArrayMask::None, true);
    requirePhase("Computing moments");
    requirePhase("Computing deviation");
    requirePhase("Scanning order statistics");
  }
  requirePhase("Standardizing values");
  CHECK(callerOnly);
}

namespace
{
// Without a resident dispatch scope the probe reports disk backing so each read can inspect the grant.
void CheckInterruptedScan(bool fail, unit_test::AlgorithmTestScope* scopePtr)
{
  const ScanSeamScope seams(256, 64);
  struct ReadProbe : DataStore<float32>
  {
    using DataStore<float32>::DataStore;
    IDataStore::StoreType storage = IDataStore::StoreType::InMemory;
    mutable usize reads = 0;
    mutable uint64 reserved = 0;
    IDataStore::StoreType getStoreType() const override
    {
      return storage;
    }

    Result<> copyIntoBuffer(usize offset, nonstd::span<float32> buffer) const override
    {
      reserved = CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes();
      if(++reads == 2)
      {
        return MakeErrorResult(-923970, "Injected second statistics page failure");
      }
      return DataStore<float32>::copyIntoBuffer(offset, buffer);
    }
  };
  DataStructure data;
  auto store = std::make_shared<ReadProbe>(256, 3.0F);
  if(scopePtr == nullptr)
  {
    store->storage = IDataStore::StoreType::OutOfCore;
  }
  REQUIRE(Float32ArrayType::Create(data, "Values", store) != nullptr);
  auto* groupPtr = AttributeMatrix::Create(data, "Statistics", {1});
  REQUIRE(groupPtr != nullptr);
  auto* lengthPtr = UInt64ArrayType::CreateWithStore<DataStore<uint64>>(data, "Length", {1}, {1}, groupPtr->getId());
  REQUIRE(lengthPtr != nullptr);
  lengthPtr->fill(99);
  auto input = CreateMinimalStatisticsInputValues(DataPath({"Values"}), DataPath({"Statistics"}));
  input.find_length = true;
  std::atomic_bool cancel = false;
  std::vector<int32> completed;
  const IFilter::MessageHandler handler{[&](const IFilter::Message& message) {
    if(message.progress >= 0)
    {
      completed.push_back(message.progress);
      cancel = !fail;
    }
  }};
  auto& budget = CacheMemoryBudgetManager::Instance();
  const auto before = budget.reservedWorkingMemoryBytes();
  const auto run = [&] { return ComputeArrayStatistics(data, handler, cancel, &input)(); };
  Result<> result;
  if(scopePtr != nullptr)
  {
    result = scopePtr->execute(run);
    CHECK(store->reserved == before);
  }
  else
  {
    ResetAlgorithmPathExecutionCounts();
    result = run();
    CHECK(GetAlgorithmPathExecutionCounts().out_of_core_on_out_of_core_store == 1);
    CHECK(store->reserved > before);
  }
  CHECK(budget.reservedWorkingMemoryBytes() == before);
  if(fail)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -923970);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    CHECK(cancel.load());
  }
  CHECK(store->reads == (fail ? 2 : 1));
  CHECK(completed == std::vector<int32>{25});
  CHECK((*lengthPtr)[0] == 99);
}

} // namespace

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: progress cancellation and failed pages stop work", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  Application::GetOrCreateInstance();
  const bool fail = GENERATE(false, true);
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  CheckInterruptedScan(fail, &scope);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: disk scratch is released on read failure or cancellation", "[SimplnxCore][ComputeArrayStatisticsFilter][.OocStoreContract]")
{
  Application::GetOrCreateInstance();
  CheckInterruptedScan(GENERATE(false, true), nullptr);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: whole-array engines on genuine out-of-core stores", "[SimplnxCore][ComputeArrayStatisticsFilter][.OocStoreContract]")
{
  unit_test::LoadPlugins();
  if(!data_store_utilities::GetIOCollection().hasDataStoreCreationFunction("HDF5-OOC"))
  {
    SUCCEED("No out-of-core store format is registered.");
    return;
  }
  unit_test::PreferencesSentinel preferences(DataStorageMode::ForceOutOfCore, 1);
  const auto execute = [](ComputeArrayStatisticsFilter& filter, DataStructure& dataStructure, const Arguments& args) { return filter.execute(dataStructure, args); };
  // Several KiB pages over a 200000-tuple input read many chunk-sized pieces with a partial last page.
  constexpr usize k_TupleCount = 200003;
  constexpr usize k_PageBytes = usize{64} * 1024;
  constexpr usize k_BlockTuples = 1024;

  SECTION("uint16 histogram engine")
  {
    const std::vector<uint16> values = MakeWholeArrayInput<uint16>(k_TupleCount);
    const ScanSeamScope seams(k_PageBytes, k_BlockTuples);
    const auto actual = RunWholeArrayCase<uint16>(execute, values, WholeArrayMask::UInt8, true, true);
    RequireHistogramResultMatchesOracle(values, WholeArrayMask::UInt8, actual, GeneratedGoldenMean<uint16>(k_TupleCount, WholeArrayMask::UInt8));
    const ComputeArrayStatisticsScanWitness witness = GetComputeArrayStatisticsScanWitnessForTesting();
    REQUIRE(witness.histogram_pages > 1);
    REQUIRE(witness.standardize_pages > 1);
  }

  SECTION("Wide integer mode ties agree with resident ordering")
  {
    const std::vector<int32> values{3, -4, 3, 0, -4};
    const auto disk = RunWholeArrayCase<int32>(execute, values, WholeArrayMask::None, true, true);
    REQUIRE(disk.modes == std::vector<int32>{-4, 3});
    const unit_test::PreferencesSentinel resident(DataStorageMode::ForceInCore, 1);
    RequireBitIdentical(disk, RunWholeArrayCase<int32>(execute, values, WholeArrayMask::None, true));
  }

  SECTION("int32 two-pass engine")
  {
    const std::vector<int32> values = MakeWholeArrayInput<int32>(k_TupleCount);
    const ScanSeamScope seams(k_PageBytes, k_BlockTuples);
    const auto actual = RunWholeArrayCase<int32>(execute, values, WholeArrayMask::None, false, true);
    RequireTwoPassResultMatchesOracle(values, WholeArrayMask::None, actual, GeneratedGoldenMean<int32>(k_TupleCount, WholeArrayMask::None));
    const ComputeArrayStatisticsScanWitness witness = GetComputeArrayStatisticsScanWitnessForTesting();
    REQUIRE(witness.moment_pages > 1);
    REQUIRE(witness.deviation_pages == witness.moment_pages);
    REQUIRE(witness.standardize_pages > 1);
  }
}

namespace
{
/**
 * @brief Places the values at the tuples that the Boolean test mask selects and the largest value of T at the others.
 *
 * A masked run of the result selects exactly the values, so it has the same expected statistics. An engine that
 * read an unselected tuple would see the decoy.
 */
template <typename T>
std::vector<T> InterleaveWithUnselectedDecoys(const std::vector<T>& values)
{
  std::vector<T> input;
  for(usize next = 0; next < values.size();)
  {
    if(IsSelectedByTestMask(WholeArrayMask::Bool, input.size()))
    {
      input.push_back(values[next]);
      ++next;
    }
    else
    {
      input.push_back(std::numeric_limits<T>::max());
    }
  }
  return input;
}

/**
 * @brief Runs one golden case without and with a mask and checks the whole-array outputs within one Float32 ULP.
 * @param execute Runs the filter; it receives the filter, the DataStructure, and the arguments.
 * @param values Input values.
 * @param expected Golden statistics.
 * @param standardized Golden standardized value of each input value, or empty to check only the NaN rule.
 * @param preferenceStores True to create the input and mask stores through the storage preferences.
 *
 * A golden deviation of 0 requires a NaN standardized value for every selected tuple.
 */
template <typename T, typename ExecuteT>
void RequireGoldenCase(const ExecuteT& execute, const std::vector<T>& values, const StatisticsGolden& expected, nonstd::span<const float32> standardized, bool preferenceStores)
{
  for(const WholeArrayMask maskKind : {WholeArrayMask::None, WholeArrayMask::Bool})
  {
    CAPTURE(std::string(DataTypeToString(GetDataType<T>()).view()), values.size(), static_cast<int32>(maskKind));
    const std::vector<T> input = maskKind == WholeArrayMask::None ? values : InterleaveWithUnselectedDecoys(values);
    const WholeArrayResult<T> actual = RunWholeArrayCase<T>(execute, input, maskKind, true, preferenceStores);
    REQUIRE(actual.length == values.size());
    CHECK(actual.minimum == *std::min_element(values.cbegin(), values.cend()));
    CHECK(actual.maximum == *std::max_element(values.cbegin(), values.cend()));
    CHECK(WithinOneFloat32Ulp(actual.summation, expected.summation));
    CHECK(WithinOneFloat32Ulp(actual.mean, expected.mean));
    CHECK(WithinOneFloat32Ulp(actual.median, expected.median));
    CHECK(WithinOneFloat32Ulp(actual.standard_deviation, expected.standard_deviation));
    REQUIRE(actual.standardized.size() == input.size());
    usize next = 0;
    usize mismatches = 0;
    for(usize index = 0; index < input.size(); ++index)
    {
      if(!IsSelectedByTestMask(maskKind, index))
      {
        mismatches += actual.standardized[index] == 0.0F ? 0 : 1;
        continue;
      }
      if(!standardized.empty())
      {
        mismatches += WithinOneFloat32Ulp(actual.standardized[index], standardized[next]) ? 0 : 1;
      }
      else if(expected.standard_deviation == 0.0F)
      {
        mismatches += std::isnan(actual.standardized[index]) ? 0 : 1;
      }
      ++next;
    }
    CHECK(mismatches == 0);
  }
}

template <typename T, usize N>
std::vector<T> ToVector(const std::array<T, N>& values)
{
  return std::vector<T>(values.cbegin(), values.cend());
}

/**
 * @brief Runs every golden case of the whole-array engines.
 * @param execute Runs the filter; it receives the filter, the DataStructure, and the arguments.
 * @param preferenceStores True to create the input and mask stores through the storage preferences.
 */
template <typename ExecuteT>
void RequireGoldenCases(const ExecuteT& execute, bool preferenceStores)
{
  // Exact integer sums past +-2^64, a small negative sum and the 64-bit extremes.
  RequireGoldenCase(execute, ToVector(k_GoldenInt64PastPositive2To64Values), k_GoldenInt64PastPositive2To64, {}, preferenceStores);
  RequireGoldenCase(execute, ToVector(k_GoldenInt64PastNegative2To64Values), k_GoldenInt64PastNegative2To64, {}, preferenceStores);
  RequireGoldenCase(execute, ToVector(k_GoldenInt64SmallNegativeSumValues), k_GoldenInt64SmallNegativeSum, {}, preferenceStores);
  RequireGoldenCase(execute, ToVector(k_GoldenInt64ExtremesValues), k_GoldenInt64Extremes, {}, preferenceStores);
  // Values far from zero and close together, where Float32 or a Float64 mean loses the differences.
  RequireGoldenCase(execute, ToVector(k_GoldenInt32Above2To24Values), k_GoldenInt32Above2To24, k_GoldenInt32Above2To24Standardized, preferenceStores);
  RequireGoldenCase(execute, ToVector(k_GoldenInt32ClusterAbove2To24Values), k_GoldenInt32ClusterAbove2To24, k_GoldenInt32ClusterAbove2To24Standardized, preferenceStores);
  RequireGoldenCase(execute, ToVector(k_GoldenUInt32Near4e9Values), k_GoldenUInt32Near4e9, {}, preferenceStores);
  RequireGoldenCase(execute, ToVector(k_GoldenInt64Above2To53Values), k_GoldenInt64Above2To53, k_GoldenInt64Above2To53Standardized, preferenceStores);
  RequireGoldenCase(execute, ToVector(k_GoldenInt64TimestampsValues), k_GoldenInt64Timestamps, {}, preferenceStores);
  RequireGoldenCase(execute, ToVector(k_GoldenUInt64Near2To63Values), k_GoldenUInt64Near2To63, {}, preferenceStores);
  RequireGoldenCase(execute, ToVector(k_GoldenFloat64Above2To53Values), k_GoldenFloat64Above2To53, {}, preferenceStores);
  // The histogram engine with negative values, even and odd counts.
  RequireGoldenCase(execute, ToVector(k_GoldenInt16NegativeValues), k_GoldenInt16Negative, k_GoldenInt16NegativeStandardized, preferenceStores);
  RequireGoldenCase(execute, ToVector(k_GoldenInt16TiedModesValues), k_GoldenInt16TiedModes, {}, preferenceStores);
  RequireGoldenCase(execute, ToVector(k_GoldenInt8EvenCountValues), k_GoldenInt8EvenCount, {}, preferenceStores);
  RequireGoldenCase(execute, ToVector(k_GoldenUInt8EveryValueIsAModeValues), k_GoldenUInt8EveryValueIsAMode, {}, preferenceStores);
  RequireGoldenCase(execute, ToVector(k_GoldenBoolEvenCountValues), k_GoldenBoolEvenCount, {}, preferenceStores);
  RequireGoldenCase(execute, ToVector(k_GoldenBoolOddCountValues), k_GoldenBoolOddCount, {}, preferenceStores);
  // A nearly constant array, where a first guess of the mean from the rounded mean cancels the deviation.
  std::vector<int64> nearlyConstant(k_GoldenNearlyConstantCount, k_GoldenNearlyConstantBase);
  nearlyConstant[k_GoldenNearlyConstantIndex] += 1;
  RequireGoldenCase(execute, nearlyConstant, k_GoldenNearlyConstant, {}, preferenceStores);
  // Constant arrays: the deviation is exactly 0, so every standardized value is NaN.
  RequireGoldenCase(execute, std::vector<int32>(k_GoldenConstantInt32Count, k_GoldenConstantInt32Value), k_GoldenConstantInt32, {}, preferenceStores);
  RequireGoldenCase(execute, std::vector<float64>(k_GoldenConstantFloat64Count, k_GoldenConstantFloat64Value), k_GoldenConstantFloat64, {}, preferenceStores);
}

/**
 * @brief Checks nonfinite input of the two-pass engine against the documented rules.
 *
 * These expectations are written by hand from the filter documentation, because exact rational arithmetic has no
 * NaN or infinity. Minimum and Maximum skip NaN, Median orders NaN last, and a selected NaN or an infinity that meets
 * its own negative makes the deviation NaN. Values more than about 1e154 apart overflow the squares to +inf.
 */
template <typename T, typename ExecuteT>
void RequireNonfiniteDeviation(const ExecuteT& execute, bool preferenceStores)
{
  constexpr T k_NaN = std::numeric_limits<T>::quiet_NaN();
  constexpr T k_Infinity = std::numeric_limits<T>::infinity();
  {
    const auto actual = RunWholeArrayCase<T>(execute, {1, 2, k_NaN}, WholeArrayMask::None, true, preferenceStores);
    CHECK(actual.minimum == 1);
    CHECK(actual.maximum == 2);
    CHECK(actual.median == 2.0F);
    CHECK(std::isnan(actual.summation));
    CHECK(std::isnan(actual.mean));
    CHECK(std::isnan(actual.standard_deviation));
    CHECK(std::ranges::all_of(actual.standardized, [](float32 value) { return std::isnan(value); }));
  }
  {
    const auto actual = RunWholeArrayCase<T>(execute, {1, 2, k_Infinity}, WholeArrayMask::None, true, preferenceStores);
    CHECK(actual.summation == k_GoldenInfinity);
    CHECK(actual.mean == k_GoldenInfinity);
    CHECK(actual.median == 2.0F);
    CHECK(std::isnan(actual.standard_deviation));
    CHECK(std::ranges::all_of(actual.standardized, [](float32 value) { return std::isnan(value); }));
  }
  if constexpr(std::is_same_v<T, float64>)
  {
    const auto actual = RunWholeArrayCase<T>(execute, {-1.0e300, 1.0e300}, WholeArrayMask::None, true, preferenceStores);
    CHECK(actual.summation == 0.0F);
    CHECK(actual.mean == 0.0F);
    CHECK(actual.standard_deviation == k_GoldenInfinity);
  }
}
} // namespace

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: whole-array statistics match the Python golden values", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  Application::GetOrCreateInstance();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  const auto execute = [&scope](ComputeArrayStatisticsFilter& filter, DataStructure& dataStructure, const Arguments& args) { return scope.executeFilter(filter, dataStructure, args); };
  RequireGoldenCases(execute, false);
  RequireNonfiniteDeviation<float32>(execute, false);
  RequireNonfiniteDeviation<float64>(execute, false);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: whole-array statistics match the Python golden values on genuine out-of-core stores",
          "[SimplnxCore][ComputeArrayStatisticsFilter][.OocStoreContract]")
{
  unit_test::LoadPlugins();
  if(!data_store_utilities::GetIOCollection().hasDataStoreCreationFunction("HDF5-OOC"))
  {
    SUCCEED("No out-of-core store format is registered.");
    return;
  }
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceOutOfCore, 1);
  const auto execute = [](ComputeArrayStatisticsFilter& filter, DataStructure& dataStructure, const Arguments& args) { return filter.execute(dataStructure, args); };
  RequireGoldenCases(execute, true);
  RequireNonfiniteDeviation<float32>(execute, true);
  RequireNonfiniteDeviation<float64>(execute, true);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: resident median selection averages the 64-bit extremes", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  Application::GetOrCreateInstance();
  const auto scenarios = unit_test::SelectAlgorithmTestScenariosForInMemoryStores();
  if(std::ranges::find(scenarios, unit_test::AlgorithmTestScenario::InCoreAlgorithmOnInMemoryStore) == scenarios.cend())
  {
    SUCCEED("The resident selection is omitted by the OutOfCoreOnly selection.");
    return;
  }
  // Median alone selects the middle values without sorting; the other order statistics take the sorted path.
  unit_test::AlgorithmTestScope scope(unit_test::AlgorithmTestScenario::InCoreAlgorithmOnInMemoryStore);
  const auto execute = [&scope](auto& filter, auto& data, const auto& args) { return scope.executeFilter(filter, data, args); };
  const auto actual =
      RunWholeArrayCase<int64>(execute, {std::numeric_limits<int64>::min(), std::numeric_limits<int64>::max()}, WholeArrayMask::None, true, false, BoolBytes::Canonical, {true, false, false});
  REQUIRE(actual.median == -0.5F);
}

TEMPLATE_TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: integer results do not depend on blocks, pages, threads or value order", "[SimplnxCore][ComputeArrayStatisticsFilter]", int64, uint64)
{
  Application::GetOrCreateInstance();
  using T = TestType;
  // Full-range values make the exact sum cross multiples of 2^64 many times, in a different place for each block size.
  // A pool of 61 distinct values keeps the repeated scans of the bounded order statistics short.
  std::mt19937_64 engine(20261223);
  std::array<T, 61> pool = {};
  for(T& value : pool)
  {
    value = static_cast<T>(engine());
  }
  std::vector<T> values(20011);
  for(T& value : values)
  {
    value = pool[engine() % pool.size()];
  }
  std::vector<T> shuffled = values;
  std::shuffle(shuffled.begin(), shuffled.end(), engine);
  struct Layout
  {
    usize page_bytes = 0;
    usize block_tuples = 0;
    usize threads = 0;
    bool shuffled = false;
  };
  // A page or block size of 0 selects the production size. A thread limit of 0 permits every core.
  const std::array<Layout, 6> layouts = {{{k_SeamPageBytes, k_SeamBlockTuples, 0, false},
                                          {k_SeamPageBytes, k_SeamBlockTuples, 1, false},
                                          {4 * k_SeamPageBytes, 100, 0, false},
                                          {k_SeamPageBytes, 7, 0, false},
                                          {0, 0, 0, false},
                                          {k_SeamPageBytes, k_SeamBlockTuples, 0, true}}};
  for(const auto scenario : unit_test::SelectAlgorithmTestScenariosForInMemoryStores())
  {
    unit_test::AlgorithmTestScope scope(scenario);
    const auto execute = [&scope](auto& filter, auto& data, const auto& args) { return scope.executeFilter(filter, data, args); };
    std::optional<WholeArrayResult<T>> reference;
    for(const Layout& layout : layouts)
    {
      CAPTURE(scenario, layout.page_bytes, layout.block_tuples, layout.threads, layout.shuffled);
#ifdef SIMPLNX_ENABLE_MULTICORE
      std::optional<tbb::global_control> parallelismLimit;
      if(layout.threads != 0)
      {
        parallelismLimit.emplace(tbb::global_control::max_allowed_parallelism, layout.threads);
      }
#endif
      const ScanSeamScope seams(layout.page_bytes, layout.block_tuples);
      const auto actual = RunWholeArrayCase<T>(execute, layout.shuffled ? shuffled : values, WholeArrayMask::None, true);
      if(!reference)
      {
        reference = actual;
      }
      CHECK(actual.length == reference->length);
      CHECK(actual.minimum == reference->minimum);
      CHECK(actual.maximum == reference->maximum);
      CHECK(SameBits(actual.summation, reference->summation));
      CHECK(SameBits(actual.mean, reference->mean));
      CHECK(SameBits(actual.median, reference->median));
      CHECK(actual.unique == reference->unique);
    }
  }
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: whole-array engines count non-canonical Boolean bytes once", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  Application::GetOrCreateInstance();
  const auto scanlineScenario = SelectScanlineInMemoryScenario();
  if(!scanlineScenario.has_value())
  {
    SUCCEED("The scanline engine contract is omitted by the InCoreOnly selection.");
    return;
  }
  const ScanSeamScope seams(k_SeamPageBytes, k_SeamBlockTuples);
  unit_test::AlgorithmTestScope scope(*scanlineScenario);
  const auto execute = [&scope](ComputeArrayStatisticsFilter& filter, DataStructure& dataStructure, const Arguments& args) { return scope.executeFilter(filter, dataStructure, args); };
  RequireNonCanonicalBoolBytesCountOnce(execute, 4099, false);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: whole-array engines count non-canonical Boolean bytes once on genuine out-of-core stores",
          "[SimplnxCore][ComputeArrayStatisticsFilter][.OocStoreContract]")
{
  unit_test::LoadPlugins();
  if(!data_store_utilities::GetIOCollection().hasDataStoreCreationFunction("HDF5-OOC"))
  {
    SUCCEED("No out-of-core store format is registered.");
    return;
  }
  unit_test::PreferencesSentinel preferences(DataStorageMode::ForceOutOfCore, 1);
  const ScanSeamScope seams(usize{64} * 1024, 1024);
  const auto execute = [](ComputeArrayStatisticsFilter& filter, DataStructure& dataStructure, const Arguments& args) { return filter.execute(dataStructure, args); };
  RequireNonCanonicalBoolBytesCountOnce(execute, 200003, true);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: whole-array masked Standardize keeps the current value of unselected tuples", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  Application::GetOrCreateInstance();
  const auto scanlineScenario = SelectScanlineInMemoryScenario();
  if(!scanlineScenario.has_value())
  {
    SUCCEED("The scanline engine contract is omitted by the InCoreOnly selection.");
    return;
  }
  // The filter creates a zero-filled output, so a zero-filled piece buffer could hide a missing read-back.
  // The algorithm runs directly on an output that holds a nonzero sentinel instead.
  constexpr float32 k_Sentinel = 42.0F;
  constexpr usize k_TupleCount = 4099;
  const auto runType = [&scanlineScenario, k_Sentinel](auto typeTag, WholeArrayMask maskKind) {
    using T = decltype(typeTag);
    CAPTURE(std::string(DataTypeToString(GetDataType<T>()).view()), static_cast<int32>(maskKind));
    const std::vector<T> values = MakeWholeArrayInput<T>(k_TupleCount);
    DataStructure dataStructure;
    auto* inputGroupPtr = DataGroup::Create(dataStructure, "Input");
    auto* outputPtr = AttributeMatrix::Create(dataStructure, "Statistics", {1});
    REQUIRE(inputGroupPtr != nullptr);
    REQUIRE(outputPtr != nullptr);
    auto* inputPtr = DataArray<T>::template CreateWithStore<DataStore<T>>(dataStructure, "Values", {k_TupleCount}, {1}, inputGroupPtr->getId());
    auto* meanPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "Mean", {1}, {1}, outputPtr->getId());
    auto* deviationPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "StandardDeviation", {1}, {1}, outputPtr->getId());
    auto* standardizedPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "Standardized", {k_TupleCount}, {1}, inputGroupPtr->getId());
    REQUIRE(inputPtr != nullptr);
    REQUIRE(meanPtr != nullptr);
    REQUIRE(deviationPtr != nullptr);
    REQUIRE(standardizedPtr != nullptr);
    WriteTestValues(inputPtr->getDataStoreRef(), values);
    standardizedPtr->fill(k_Sentinel);
    if(maskKind == WholeArrayMask::Bool)
    {
      auto* maskPtr = BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, "Mask", {k_TupleCount}, {1}, inputGroupPtr->getId());
      REQUIRE(maskPtr != nullptr);
      std::vector<bool> maskValues(k_TupleCount);
      for(usize index = 0; index < k_TupleCount; ++index)
      {
        maskValues[index] = IsSelectedByTestMask(maskKind, index);
      }
      WriteTestValues(maskPtr->getDataStoreRef(), maskValues);
    }
    else
    {
      auto* maskPtr = UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Mask", {k_TupleCount}, {1}, inputGroupPtr->getId());
      REQUIRE(maskPtr != nullptr);
      std::vector<uint8> maskValues(k_TupleCount);
      for(usize index = 0; index < k_TupleCount; ++index)
      {
        maskValues[index] = IsSelectedByTestMask(maskKind, index) ? 1 : 0;
      }
      WriteTestValues(maskPtr->getDataStoreRef(), maskValues);
    }

    ComputeArrayStatisticsInputValues inputValues = CreateMinimalStatisticsInputValues(DataPath({"Input", "Values"}), DataPath({"Statistics"}));
    inputValues.find_mean = true;
    inputValues.find_std_deviation = true;
    inputValues.standardize_data = true;
    inputValues.use_mask = true;
    inputValues.mask_array_path = DataPath({"Input", "Mask"});
    const std::atomic_bool shouldCancel = false;
    const ScanSeamScope seams(k_SeamPageBytes, k_SeamBlockTuples);
    unit_test::AlgorithmTestScope scope(*scanlineScenario);
    const auto executeResult = scope.execute([&] { return ComputeArrayStatistics(dataStructure, {}, shouldCancel, &inputValues)(); });
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult);
    // Several pieces make the piece buffer hold values of an earlier piece.
    REQUIRE(GetComputeArrayStatisticsScanWitnessForTesting().standardize_pages > 1);

    const float32 actualMean = (*meanPtr)[0];
    const float32 actualDeviation = (*deviationPtr)[0];
    const Float64Reference reference = ComputeFloat64Reference(values, maskKind);
    REQUIRE(WithinOneFloat32Ulp(actualMean, FindGeneratedGolden<T>(k_TupleCount, maskKind).mean));
    REQUIRE(WithinOneFloat32Ulp(actualDeviation, static_cast<float32>(reference.standard_deviation)));
    std::vector<float32> actual(k_TupleCount);
    auto readResult = standardizedPtr->getDataStoreRef().copyIntoBuffer(0, nonstd::span<float32>(actual.data(), actual.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(readResult);
    usize unselectedCount = 0;
    for(usize index = 0; index < k_TupleCount; ++index)
    {
      if(IsSelectedByTestMask(maskKind, index))
      {
        CAPTURE(index);
        REQUIRE(WithinOneFloat32Ulp(actual[index], static_cast<float32>((static_cast<float64>(values[index]) - reference.mean) / reference.standard_deviation)));
      }
      else
      {
        REQUIRE(actual[index] == k_Sentinel);
        ++unselectedCount;
      }
    }
    REQUIRE(unselectedCount > 0);
  };
  runType(uint16{}, WholeArrayMask::Bool);
  runType(uint16{}, WholeArrayMask::UInt8);
  runType(int32{}, WholeArrayMask::Bool);
  runType(float32{}, WholeArrayMask::UInt8);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: whole-array deviation-pass cancellation preserves unwritten outputs", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  Application::GetOrCreateInstance();
  const auto scanlineScenario = SelectScanlineInMemoryScenario();
  if(!scanlineScenario.has_value())
  {
    SUCCEED("The scanline transfer contract is omitted by the InCoreOnly selection.");
    return;
  }
  constexpr usize k_TupleCount = 4099;
  const usize pagesPerPass = ExpectedReductionPages(k_TupleCount, sizeof(int32));
  std::atomic_bool shouldCancel = false;
  DataStructure dataStructure;
  auto* inputGroupPtr = DataGroup::Create(dataStructure, "Input");
  auto* outputPtr = AttributeMatrix::Create(dataStructure, "Statistics", {1});
  REQUIRE(inputGroupPtr != nullptr);
  REQUIRE(outputPtr != nullptr);
  // The first read of the deviation pass sets the cancellation flag.
  auto inputStore = std::make_shared<StatisticsCancelAfterReadsDataStore<int32>>(ShapeType{k_TupleCount}, ShapeType{1}, std::optional<int32>{3}, shouldCancel, pagesPerPass + 1);
  auto* valuesPtr = Int32ArrayType::Create(dataStructure, "Values", inputStore, inputGroupPtr->getId());
  auto* lengthPtr = UInt64ArrayType::CreateWithStore<DataStore<uint64>>(dataStructure, "Length", {1}, {1}, outputPtr->getId());
  auto* deviationPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "StandardDeviation", {1}, {1}, outputPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  REQUIRE(lengthPtr != nullptr);
  REQUIRE(deviationPtr != nullptr);
  lengthPtr->fill(94);
  deviationPtr->fill(95.0F);
  ComputeArrayStatisticsInputValues inputValues = CreateMinimalStatisticsInputValues(DataPath({"Input", "Values"}), DataPath({"Statistics"}));
  inputValues.find_length = true;
  inputValues.find_std_deviation = true;
  const ScanSeamScope seams(k_SeamPageBytes, k_SeamBlockTuples);
  unit_test::AlgorithmTestScope scope(*scanlineScenario);
  const auto executeResult = scope.execute([&] { return ComputeArrayStatistics(dataStructure, {}, shouldCancel, &inputValues)(); });
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult);
  REQUIRE(shouldCancel.load());
  REQUIRE(inputStore->readCount() == pagesPerPass + 1);
  const ComputeArrayStatisticsScanWitness witness = GetComputeArrayStatisticsScanWitnessForTesting();
  REQUIRE(witness.moment_pages == pagesPerPass);
  REQUIRE(witness.deviation_pages == 0);
  REQUIRE_FALSE(witness.has_statistics);
  REQUIRE((*lengthPtr)[0] == 94);
  REQUIRE((*deviationPtr)[0] == 95.0F);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: Test Algorithm", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope algorithmTestScope(scenario);

  DataStructure dataStructure;
  DataGroup* topLevelGroupPtr = DataGroup::Create(dataStructure, "TestData");
  DataPath statsDataPath({"TestData", "Statistics"});
  DataPath inputArrayPath({"TestData", "InputArray"});
  Int32ArrayType* testInputArrayPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "InputArray", {11}, {1}, topLevelGroupPtr->getId());
  auto& testInputDataStore = testInputArrayPtr->getDataStoreRef();
  testInputDataStore[0] = 1;
  testInputDataStore[1] = 20;
  testInputDataStore[2] = 13;
  testInputDataStore[3] = 45;
  testInputDataStore[4] = 5;
  testInputDataStore[5] = 16;
  testInputDataStore[6] = 73;
  testInputDataStore[7] = 22;
  testInputDataStore[8] = 9;
  testInputDataStore[9] = 10;
  testInputDataStore[10] = 1;
  BoolArrayType* maskArrayPtr = BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, "Mask", {11}, {1}, topLevelGroupPtr->getId());
  auto& maskDataStore = maskArrayPtr->getDataStoreRef();
  maskDataStore[0] = true;
  maskDataStore[1] = true;
  maskDataStore[2] = false;
  maskDataStore[3] = true;
  maskDataStore[4] = true;
  maskDataStore[5] = true;
  maskDataStore[6] = false;
  maskDataStore[7] = true;
  maskDataStore[8] = true;
  maskDataStore[9] = true;
  maskDataStore[10] = true;

  const std::string length = "Length";
  const std::string min = "Minimum";
  const std::string max = "Maximum";
  const std::string mean = "Mean";
  const std::string median = "Median";
  const std::string mode = "Mode";
  const std::string std = "Standard Deviation";
  const std::string sum = "Summation";
  const std::string standardization = "Standardization";
  const std::string numUniqueValues = "NumUniqueValues";

  // Execute the configured filter.
  {
    ComputeArrayStatisticsFilter filter;
    Arguments args;
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindLength_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMin_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMax_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMean_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMedian_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMode_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindStdDeviation_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindSummation_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindUniqueValues_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_UseMask_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_ComputeByIndex_Key, std::make_any<bool>(false));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_StandardizeData_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(inputArrayPath));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>());
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"TestData", "Mask"})));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(statsDataPath));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_LengthArrayName_Key, std::make_any<std::string>(length));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MinimumArrayName_Key, std::make_any<std::string>(min));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MaximumArrayName_Key, std::make_any<std::string>(max));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MeanArrayName_Key, std::make_any<std::string>(mean));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MedianArrayName_Key, std::make_any<std::string>(median));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_ModeArrayName_Key, std::make_any<std::string>(mode));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_StdDeviationArrayName_Key, std::make_any<std::string>(std));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_SummationArrayName_Key, std::make_any<std::string>(sum));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_StandardizedArrayName_Key, std::make_any<std::string>(standardization));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_NumUniqueValuesName_Key, std::make_any<std::string>(numUniqueValues));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = algorithmTestScope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  {
    auto* amPtr = dataStructure.getDataAs<AttributeMatrix>(statsDataPath);
    REQUIRE(amPtr != nullptr);
    auto* lengthArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(statsDataPath.createChildPath(length));
    REQUIRE(lengthArrayPtr != nullptr);
    auto* minArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(min));
    REQUIRE(minArrayPtr != nullptr);
    auto* maxArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(max));
    REQUIRE(maxArrayPtr != nullptr);
    auto* meanArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(mean));
    REQUIRE(meanArrayPtr != nullptr);
    auto* medianArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(median));
    REQUIRE(medianArrayPtr != nullptr);
    auto* modeArrayPtr = dataStructure.getDataAs<NeighborList<int32>>(statsDataPath.createChildPath(mode));
    REQUIRE(modeArrayPtr != nullptr);
    auto* stdArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(std));
    REQUIRE(stdArrayPtr != nullptr);
    auto* sumArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(sum));
    REQUIRE(sumArrayPtr != nullptr);
    auto* standardizeArrayPtr = dataStructure.getDataAs<Float32ArrayType>(inputArrayPath.replaceName(standardization));
    REQUIRE(standardizeArrayPtr != nullptr);
    REQUIRE(standardizeArrayPtr->getNumberOfTuples() == 11);
    auto* numUniqueValuesArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(numUniqueValues));
    REQUIRE(numUniqueValuesArrayPtr != nullptr);

    auto lengthVal = (*lengthArrayPtr)[0];
    auto minVal = (*minArrayPtr)[0];
    auto maxVal = (*maxArrayPtr)[0];
    auto meanVal = (*meanArrayPtr)[0];
    auto medianVal = (*medianArrayPtr)[0];
    auto modeVals = (*modeArrayPtr).getList(0);
    auto stdVal = (*stdArrayPtr)[0];
    stdVal = std::ceil(stdVal * 100.0f) / 100.0f; // round value to 2 decimal places
    auto sumVal = (*sumArrayPtr)[0];
    auto numUnique = (*numUniqueValuesArrayPtr)[0];

    REQUIRE(lengthVal == 9);
    REQUIRE(minVal == 1);
    REQUIRE(maxVal == 45);
    REQUIRE(modeVals.size() == 1);
    REQUIRE(modeVals[0] == 1);
    REQUIRE(std::fabs(meanVal - 14.3333f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal - 10.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stdVal - 13.02f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(sumVal - 129.0f) < unit_test::k_Epsilon);
    REQUIRE(numUnique == 8);

    const auto& standardizeDataStore = standardizeArrayPtr->getDataStoreRef();
    auto stand0 = std::ceil(standardizeDataStore[0] * 100.0f) / 100.0f;
    auto stand1 = std::ceil(standardizeDataStore[1] * 100.0f) / 100.0f;
    auto stand2 = standardizeDataStore[2]; //
    auto stand3 = std::ceil(standardizeDataStore[3] * 100.0f) / 100.0f;
    auto stand4 = std::ceil(standardizeDataStore[4] * 100.0f) / 100.0f;
    auto stand5 = std::ceil(standardizeDataStore[5] * 100.0f) / 100.0f;
    auto stand6 = standardizeDataStore[6]; //
    auto stand7 = std::ceil(standardizeDataStore[7] * 100.0f) / 100.0f;
    auto stand8 = std::ceil(standardizeDataStore[8] * 100.0f) / 100.0f;
    auto stand9 = std::ceil(standardizeDataStore[9] * 100.0f) / 100.0f;
    REQUIRE(std::fabs(stand0 - -1.01999f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand1 - 0.43999f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand2 - 0.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand3 - 2.35999f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand4 - -0.70999f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand5 - 0.12999f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand6 - 0.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand7 - .58999f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand8 - -.4f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand9 - -.33f) < unit_test::k_Epsilon);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: Test Algorithm By Index", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope algorithmTestScope(scenario);

  DataStructure dataStructure;
  DataGroup* topLevelGroupPtr = DataGroup::Create(dataStructure, "TestData");
  DataPath statsDataPath({"TestData", "Statistics"});
  DataPath inputArrayPath({"TestData", "InputArray"});
  Int32ArrayType* testInputArrayPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "InputArray", {12}, {1}, topLevelGroupPtr->getId());
  auto& testInputDataStore = testInputArrayPtr->getDataStoreRef();
  testInputDataStore[0] = 1;
  testInputDataStore[1] = 20;
  testInputDataStore[2] = 13;
  testInputDataStore[3] = 20;
  testInputDataStore[4] = 5;
  testInputDataStore[5] = 16;
  testInputDataStore[6] = 73;
  testInputDataStore[7] = 22;
  testInputDataStore[8] = 22;
  testInputDataStore[9] = 10;
  testInputDataStore[10] = 10;
  testInputDataStore[11] = 22;
  BoolArrayType* maskArrayPtr = BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, "Mask", {12}, {1}, topLevelGroupPtr->getId());
  auto& maskDataStore = maskArrayPtr->getDataStoreRef();
  maskDataStore[0] = true;
  maskDataStore[1] = true;
  maskDataStore[2] = false;
  maskDataStore[3] = true;
  maskDataStore[4] = true;
  maskDataStore[5] = true;
  maskDataStore[6] = true;
  maskDataStore[7] = false;
  maskDataStore[8] = true;
  maskDataStore[9] = true;
  maskDataStore[10] = true;
  maskDataStore[11] = true;
  Int32ArrayType* testFeatIdsArrayPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "FeatureIds", {12}, {1}, topLevelGroupPtr->getId());
  auto& testFeatIdsDataStore = testFeatIdsArrayPtr->getDataStoreRef();
  testFeatIdsDataStore[0] = 0;
  testFeatIdsDataStore[1] = 1;
  testFeatIdsDataStore[2] = 1;
  testFeatIdsDataStore[3] = 1;
  testFeatIdsDataStore[4] = 1;
  testFeatIdsDataStore[5] = 1;
  testFeatIdsDataStore[6] = 0;
  testFeatIdsDataStore[7] = 2;
  testFeatIdsDataStore[8] = 2;
  testFeatIdsDataStore[9] = 2;
  testFeatIdsDataStore[10] = 2;
  testFeatIdsDataStore[11] = 2;

  const std::string length = "Length";
  const std::string min = "Minimum";
  const std::string max = "Maximum";
  const std::string mean = "Mean";
  const std::string median = "Median";
  const std::string mode = "Mode";
  const std::string std = "Standard Deviation";
  const std::string sum = "Summation";
  const std::string standardization = "Standardization";
  const std::string numUniqueValues = "NumUniqueValues";

  // Execute the configured filter.
  {
    ComputeArrayStatisticsFilter filter;
    Arguments args;
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindLength_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMin_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMax_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMean_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMedian_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMode_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindStdDeviation_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindSummation_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindUniqueValues_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_UseMask_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_ComputeByIndex_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_StandardizeData_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(inputArrayPath));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"TestData", "FeatureIds"})));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"TestData", "Mask"})));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(statsDataPath));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_LengthArrayName_Key, std::make_any<std::string>(length));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MinimumArrayName_Key, std::make_any<std::string>(min));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MaximumArrayName_Key, std::make_any<std::string>(max));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MeanArrayName_Key, std::make_any<std::string>(mean));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MedianArrayName_Key, std::make_any<std::string>(median));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_ModeArrayName_Key, std::make_any<std::string>(mode));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_StdDeviationArrayName_Key, std::make_any<std::string>(std));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_SummationArrayName_Key, std::make_any<std::string>(sum));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_StandardizedArrayName_Key, std::make_any<std::string>(standardization));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_NumUniqueValuesName_Key, std::make_any<std::string>(numUniqueValues));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = algorithmTestScope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  {
    auto* amPtr = dataStructure.getDataAs<AttributeMatrix>(statsDataPath);
    REQUIRE(amPtr != nullptr);
    auto* lengthArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(statsDataPath.createChildPath(length));
    REQUIRE(lengthArrayPtr != nullptr);
    REQUIRE(lengthArrayPtr->getNumberOfTuples() == 3);
    auto* minArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(min));
    REQUIRE(minArrayPtr != nullptr);
    REQUIRE(minArrayPtr->getNumberOfTuples() == 3);
    auto* maxArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(max));
    REQUIRE(maxArrayPtr != nullptr);
    REQUIRE(maxArrayPtr->getNumberOfTuples() == 3);
    auto* meanArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(mean));
    REQUIRE(meanArrayPtr != nullptr);
    REQUIRE(meanArrayPtr->getNumberOfTuples() == 3);
    auto* medianArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(median));
    REQUIRE(medianArrayPtr != nullptr);
    REQUIRE(medianArrayPtr->getNumberOfTuples() == 3);
    auto* modeArrayPtr = dataStructure.getDataAs<NeighborList<int32>>(statsDataPath.createChildPath(mode));
    REQUIRE(modeArrayPtr != nullptr);
    REQUIRE(modeArrayPtr->getNumberOfLists() == 3);
    auto* stdArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(std));
    REQUIRE(stdArrayPtr != nullptr);
    REQUIRE(stdArrayPtr->getNumberOfTuples() == 3);
    auto* sumArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(sum));
    REQUIRE(sumArrayPtr != nullptr);
    REQUIRE(sumArrayPtr->getNumberOfTuples() == 3);
    auto* standardizeArrayPtr = dataStructure.getDataAs<Float32ArrayType>(inputArrayPath.replaceName(standardization));
    REQUIRE(standardizeArrayPtr != nullptr);
    REQUIRE(standardizeArrayPtr->getNumberOfTuples() == 12);
    auto* numUniqueValuesArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(numUniqueValues));
    REQUIRE(numUniqueValuesArrayPtr != nullptr);
    REQUIRE(numUniqueValuesArrayPtr->getNumberOfTuples() == 3);

    auto lengthVal1 = (*lengthArrayPtr)[0];
    auto lengthVal2 = (*lengthArrayPtr)[1];
    auto lengthVal3 = (*lengthArrayPtr)[2];
    auto minVal1 = (*minArrayPtr)[0];
    auto minVal2 = (*minArrayPtr)[1];
    auto minVal3 = (*minArrayPtr)[2];
    auto maxVal1 = (*maxArrayPtr)[0];
    auto maxVal2 = (*maxArrayPtr)[1];
    auto maxVal3 = (*maxArrayPtr)[2];
    auto meanVal1 = (*meanArrayPtr)[0];
    auto meanVal2 = (*meanArrayPtr)[1];
    auto meanVal3 = (*meanArrayPtr)[2];
    auto medianVal1 = (*medianArrayPtr)[0];
    auto medianVal2 = (*medianArrayPtr)[1];
    auto medianVal3 = (*medianArrayPtr)[2];
    auto modes0 = (*modeArrayPtr).getList(0);
    auto modes1 = (*modeArrayPtr).getList(1);
    auto modes2 = (*modeArrayPtr).getList(2);
    auto stdVal1 = (*stdArrayPtr)[0];
    auto stdVal2 = (*stdArrayPtr)[1];
    auto stdVal3 = (*stdArrayPtr)[2];
    auto sumVal1 = (*sumArrayPtr)[0];
    auto sumVal2 = (*sumArrayPtr)[1];
    auto sumVal3 = (*sumArrayPtr)[2];
    auto numUnique1 = (*numUniqueValuesArrayPtr)[0];
    auto numUnique2 = (*numUniqueValuesArrayPtr)[1];
    auto numUnique3 = (*numUniqueValuesArrayPtr)[2];

    REQUIRE(lengthVal1 == 2);
    REQUIRE(minVal1 == 1);
    REQUIRE(maxVal1 == 73);
    REQUIRE(std::fabs(meanVal1 - 37.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal1 - 37.0f) < unit_test::k_Epsilon);
    REQUIRE(modes0.size() == 2);
    REQUIRE(VectorContains(modes0, 1) == true);
    REQUIRE(VectorContains(modes0, 73) == true);
    REQUIRE(std::fabs(stdVal1 - 36.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(sumVal1 - 74.0f) < unit_test::k_Epsilon);
    REQUIRE(numUnique1 == 2);
    REQUIRE(lengthVal2 == 4);
    REQUIRE(minVal2 == 5);
    REQUIRE(maxVal2 == 20);
    REQUIRE(std::fabs(meanVal2 - 15.25f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal2 - 18.0f) < unit_test::k_Epsilon);
    REQUIRE(modes1.size() == 1);
    REQUIRE(VectorContains(modes1, 20) == true);
    REQUIRE(std::fabs(stdVal2 - 6.139014) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(sumVal2 - 61.0f) < unit_test::k_Epsilon);
    REQUIRE(numUnique2 == 3);
    REQUIRE(lengthVal3 == 4);
    REQUIRE(minVal3 == 10);
    REQUIRE(maxVal3 == 22);
    REQUIRE(std::fabs(meanVal3 - 16.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal3 - 16.0f) < unit_test::k_Epsilon);
    REQUIRE(modes2.size() == 2);
    REQUIRE(VectorContains(modes2, 10) == true);
    REQUIRE(VectorContains(modes2, 22) == true);
    REQUIRE(std::fabs(stdVal3 - 6.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(sumVal3 - 64.0f) < unit_test::k_Epsilon);
    REQUIRE(numUnique3 == 2);

    const auto& standardizeDataStore = standardizeArrayPtr->getDataStoreRef();
    auto stand0 = standardizeDataStore[0];
    auto stand1 = standardizeDataStore[1];
    auto stand2 = standardizeDataStore[2];
    auto stand3 = standardizeDataStore[3];
    auto stand4 = standardizeDataStore[4];
    auto stand5 = standardizeDataStore[5];
    auto stand6 = standardizeDataStore[6];
    auto stand7 = standardizeDataStore[7];
    auto stand8 = standardizeDataStore[8];
    auto stand9 = standardizeDataStore[9];

    REQUIRE(std::fabs(stand0 - -1.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand1 - 0.773739f) < unit_test::k_Epsilon);
    REQUIRE(stand2 == 0.0f);
    REQUIRE(std::fabs(stand3 - 0.773739f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand4 - -1.669649f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand5 - 0.122169f) < unit_test::k_Epsilon);
    REQUIRE(stand6 == 1.0f);
    REQUIRE(std::fabs(stand7 - 0.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand8 - 1.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand9 - -1.0f) < unit_test::k_Epsilon);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: Test Algorithm By Index - Ignore 0", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope algorithmTestScope(scenario);

  DataStructure dataStructure;
  DataGroup* topLevelGroupPtr = DataGroup::Create(dataStructure, "TestData");
  DataPath statsDataPath({"TestData", "Statistics"});
  DataPath inputArrayPath({"TestData", "InputArray"});
  Int32ArrayType* testInputArrayPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "InputArray", {12}, {1}, topLevelGroupPtr->getId());
  auto& testInputDataStore = testInputArrayPtr->getDataStoreRef();
  testInputDataStore[0] = 1;
  testInputDataStore[1] = 20;
  testInputDataStore[2] = 13;
  testInputDataStore[3] = 20;
  testInputDataStore[4] = 5;
  testInputDataStore[5] = 16;
  testInputDataStore[6] = 73;
  testInputDataStore[7] = 22;
  testInputDataStore[8] = 22;
  testInputDataStore[9] = 10;
  testInputDataStore[10] = 10;
  testInputDataStore[11] = 22;
  BoolArrayType* maskArrayPtr = BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, "Mask", {12}, {1}, topLevelGroupPtr->getId());
  auto& maskDataStore = maskArrayPtr->getDataStoreRef();
  maskDataStore[0] = true;
  maskDataStore[1] = true;
  maskDataStore[2] = false;
  maskDataStore[3] = true;
  maskDataStore[4] = true;
  maskDataStore[5] = true;
  maskDataStore[6] = true;
  maskDataStore[7] = false;
  maskDataStore[8] = true;
  maskDataStore[9] = true;
  maskDataStore[10] = true;
  maskDataStore[11] = true;
  Int32ArrayType* testFeatIdsArrayPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "FeatureIds", {12}, {1}, topLevelGroupPtr->getId());
  auto& testFeatIdsDataStore = testFeatIdsArrayPtr->getDataStoreRef();
  testFeatIdsDataStore[0] = 0;
  testFeatIdsDataStore[1] = 1;
  testFeatIdsDataStore[2] = 1;
  testFeatIdsDataStore[3] = 1;
  testFeatIdsDataStore[4] = 1;
  testFeatIdsDataStore[5] = 1;
  testFeatIdsDataStore[6] = 0;
  testFeatIdsDataStore[7] = 2;
  testFeatIdsDataStore[8] = 2;
  testFeatIdsDataStore[9] = 2;
  testFeatIdsDataStore[10] = 2;
  testFeatIdsDataStore[11] = 2;

  const std::string length = "Length";
  const std::string min = "Minimum";
  const std::string max = "Maximum";
  const std::string mean = "Mean";
  const std::string median = "Median";
  const std::string mode = "Mode";
  const std::string std = "Standard Deviation";
  const std::string sum = "Summation";
  const std::string standardization = "Standardization";
  const std::string numUniqueValues = "NumUniqueValues";
  const std::string featureIdMapping = "FeatureIdMapping";

  // Execute the configured filter.
  {
    ComputeArrayStatisticsFilter filter;
    Arguments args;

    args.insertOrAssign(ComputeArrayStatisticsFilter::k_RangeType_Key, std::make_any<ChoicesParameter::ValueType>(1ULL)); // Ignore feature 0
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FeatureIdsIndexingName_Key, std::make_any<std::string>(featureIdMapping));

    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindLength_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMin_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMax_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMean_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMedian_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMode_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindStdDeviation_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindSummation_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindUniqueValues_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_UseMask_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_ComputeByIndex_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_StandardizeData_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(inputArrayPath));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"TestData", "FeatureIds"})));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"TestData", "Mask"})));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(statsDataPath));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_LengthArrayName_Key, std::make_any<std::string>(length));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MinimumArrayName_Key, std::make_any<std::string>(min));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MaximumArrayName_Key, std::make_any<std::string>(max));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MeanArrayName_Key, std::make_any<std::string>(mean));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MedianArrayName_Key, std::make_any<std::string>(median));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_ModeArrayName_Key, std::make_any<std::string>(mode));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_StdDeviationArrayName_Key, std::make_any<std::string>(std));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_SummationArrayName_Key, std::make_any<std::string>(sum));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_StandardizedArrayName_Key, std::make_any<std::string>(standardization));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_NumUniqueValuesName_Key, std::make_any<std::string>(numUniqueValues));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = algorithmTestScope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  {
    auto* amPtr = dataStructure.getDataAs<AttributeMatrix>(statsDataPath);
    REQUIRE(amPtr != nullptr);
    auto* lengthArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(statsDataPath.createChildPath(length));
    REQUIRE(lengthArrayPtr != nullptr);
    REQUIRE(lengthArrayPtr->getNumberOfTuples() == 2);
    auto* minArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(min));
    REQUIRE(minArrayPtr != nullptr);
    REQUIRE(minArrayPtr->getNumberOfTuples() == 2);
    auto* maxArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(max));
    REQUIRE(maxArrayPtr != nullptr);
    REQUIRE(maxArrayPtr->getNumberOfTuples() == 2);
    auto* meanArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(mean));
    REQUIRE(meanArrayPtr != nullptr);
    REQUIRE(meanArrayPtr->getNumberOfTuples() == 2);
    auto* medianArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(median));
    REQUIRE(medianArrayPtr != nullptr);
    REQUIRE(medianArrayPtr->getNumberOfTuples() == 2);
    auto* modeArrayPtr = dataStructure.getDataAs<NeighborList<int32>>(statsDataPath.createChildPath(mode));
    REQUIRE(modeArrayPtr != nullptr);
    REQUIRE(modeArrayPtr->getNumberOfLists() == 2);
    auto* stdArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(std));
    REQUIRE(stdArrayPtr != nullptr);
    REQUIRE(stdArrayPtr->getNumberOfTuples() == 2);
    auto* sumArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(sum));
    REQUIRE(sumArrayPtr != nullptr);
    REQUIRE(sumArrayPtr->getNumberOfTuples() == 2);
    auto* standardizeArrayPtr = dataStructure.getDataAs<Float32ArrayType>(inputArrayPath.replaceName(standardization));
    REQUIRE(standardizeArrayPtr != nullptr);
    REQUIRE(standardizeArrayPtr->getNumberOfTuples() == 12);
    auto* numUniqueValuesArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(numUniqueValues));
    REQUIRE(numUniqueValuesArrayPtr != nullptr);
    REQUIRE(numUniqueValuesArrayPtr->getNumberOfTuples() == 2);
    auto* featureIdMappingArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(featureIdMapping));
    REQUIRE(featureIdMappingArrayPtr != nullptr);
    REQUIRE(featureIdMappingArrayPtr->getNumberOfTuples() == 2);

    auto lengthVal1 = (*lengthArrayPtr)[0];
    auto lengthVal2 = (*lengthArrayPtr)[1];
    auto minVal1 = (*minArrayPtr)[0];
    auto minVal2 = (*minArrayPtr)[1];
    auto maxVal1 = (*maxArrayPtr)[0];
    auto maxVal2 = (*maxArrayPtr)[1];
    auto meanVal1 = (*meanArrayPtr)[0];
    auto meanVal2 = (*meanArrayPtr)[1];
    auto medianVal1 = (*medianArrayPtr)[0];
    auto medianVal2 = (*medianArrayPtr)[1];
    auto modes1 = (*modeArrayPtr).getList(0);
    auto modes2 = (*modeArrayPtr).getList(1);
    auto stdVal1 = (*stdArrayPtr)[0];
    auto stdVal2 = (*stdArrayPtr)[1];
    auto sumVal1 = (*sumArrayPtr)[0];
    auto sumVal2 = (*sumArrayPtr)[1];
    auto numUnique1 = (*numUniqueValuesArrayPtr)[0];
    auto numUnique2 = (*numUniqueValuesArrayPtr)[1];
    auto mapping1 = (*featureIdMappingArrayPtr)[0];
    auto mapping2 = (*featureIdMappingArrayPtr)[1];

    REQUIRE(mapping1 == 1);
    REQUIRE(lengthVal1 == 4);
    REQUIRE(minVal1 == 5);
    REQUIRE(maxVal1 == 20);
    REQUIRE(std::fabs(meanVal1 - 15.25f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal1 - 18.0f) < unit_test::k_Epsilon);
    REQUIRE(modes1.size() == 1);
    REQUIRE(VectorContains(modes1, 20) == true);
    REQUIRE(std::fabs(stdVal1 - 6.139014) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(sumVal1 - 61.0f) < unit_test::k_Epsilon);
    REQUIRE(numUnique1 == 3);
    REQUIRE(mapping2 == 2);
    REQUIRE(lengthVal2 == 4);
    REQUIRE(minVal2 == 10);
    REQUIRE(maxVal2 == 22);
    REQUIRE(std::fabs(meanVal2 - 16.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal2 - 16.0f) < unit_test::k_Epsilon);
    REQUIRE(modes2.size() == 2);
    REQUIRE(VectorContains(modes2, 10) == true);
    REQUIRE(VectorContains(modes2, 22) == true);
    REQUIRE(std::fabs(stdVal2 - 6.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(sumVal2 - 64.0f) < unit_test::k_Epsilon);
    REQUIRE(numUnique2 == 2);

    const auto& standardizeDataStore = standardizeArrayPtr->getDataStoreRef();
    auto stand0 = standardizeDataStore[0];
    auto stand1 = standardizeDataStore[1];
    auto stand2 = standardizeDataStore[2];
    auto stand3 = standardizeDataStore[3];
    auto stand4 = standardizeDataStore[4];
    auto stand5 = standardizeDataStore[5];
    auto stand6 = standardizeDataStore[6];
    auto stand7 = standardizeDataStore[7];
    auto stand8 = standardizeDataStore[8];
    auto stand9 = standardizeDataStore[9];

    REQUIRE(std::fabs(stand0 - 0.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand1 - 0.773739f) < unit_test::k_Epsilon);
    REQUIRE(stand2 == 0.0f);
    REQUIRE(std::fabs(stand3 - 0.773739f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand4 - -1.669649f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand5 - 0.122169f) < unit_test::k_Epsilon);
    REQUIRE(stand6 == 0.0f);
    REQUIRE(std::fabs(stand7 - 0.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand8 - 1.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand9 - -1.0f) < unit_test::k_Epsilon);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: Test Algorithm By Index - Shrink to Fit", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope algorithmTestScope(scenario);

  DataStructure dataStructure;
  DataGroup* topLevelGroupPtr = DataGroup::Create(dataStructure, "TestData");
  DataPath statsDataPath({"TestData", "Statistics"});
  DataPath inputArrayPath({"TestData", "InputArray"});
  Int32ArrayType* testInputArrayPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "InputArray", {12}, {1}, topLevelGroupPtr->getId());
  auto& testInputDataStore = testInputArrayPtr->getDataStoreRef();
  testInputDataStore[0] = 1;
  testInputDataStore[1] = 20;
  testInputDataStore[2] = 13;
  testInputDataStore[3] = 20;
  testInputDataStore[4] = 5;
  testInputDataStore[5] = 16;
  testInputDataStore[6] = 73;
  testInputDataStore[7] = 22;
  testInputDataStore[8] = 22;
  testInputDataStore[9] = 10;
  testInputDataStore[10] = 10;
  testInputDataStore[11] = 22;
  BoolArrayType* maskArrayPtr = BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, "Mask", {12}, {1}, topLevelGroupPtr->getId());
  auto& maskDataStore = maskArrayPtr->getDataStoreRef();
  maskDataStore[0] = true;
  maskDataStore[1] = true;
  maskDataStore[2] = false;
  maskDataStore[3] = true;
  maskDataStore[4] = true;
  maskDataStore[5] = true;
  maskDataStore[6] = true;
  maskDataStore[7] = false;
  maskDataStore[8] = true;
  maskDataStore[9] = true;
  maskDataStore[10] = true;
  maskDataStore[11] = true;
  Int32ArrayType* testFeatIdsArrayPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "FeatureIds", {12}, {1}, topLevelGroupPtr->getId());
  auto& testFeatIdsDataStore = testFeatIdsArrayPtr->getDataStoreRef();
  testFeatIdsDataStore[0] = 0;
  testFeatIdsDataStore[1] = 1;
  testFeatIdsDataStore[2] = 1;
  testFeatIdsDataStore[3] = 1;
  testFeatIdsDataStore[4] = 1;
  testFeatIdsDataStore[5] = 1;
  testFeatIdsDataStore[6] = 0;
  testFeatIdsDataStore[7] = 2;
  testFeatIdsDataStore[8] = 2;
  testFeatIdsDataStore[9] = 2;
  testFeatIdsDataStore[10] = 2;
  testFeatIdsDataStore[11] = 2;

  const std::string length = "Length";
  const std::string min = "Minimum";
  const std::string max = "Maximum";
  const std::string mean = "Mean";
  const std::string median = "Median";
  const std::string mode = "Mode";
  const std::string std = "Standard Deviation";
  const std::string sum = "Summation";
  const std::string standardization = "Standardization";
  const std::string numUniqueValues = "NumUniqueValues";
  const std::string featureIdMapping = "FeatureIdMapping";

  // Execute the configured filter.
  {
    ComputeArrayStatisticsFilter filter;
    Arguments args;

    args.insertOrAssign(ComputeArrayStatisticsFilter::k_RangeType_Key, std::make_any<ChoicesParameter::ValueType>(2ULL)); // Shrink To Fit
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FeatureIdsIndexingName_Key, std::make_any<std::string>(featureIdMapping));

    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindLength_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMin_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMax_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMean_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMedian_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMode_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindStdDeviation_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindSummation_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindUniqueValues_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_UseMask_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_ComputeByIndex_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_StandardizeData_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(inputArrayPath));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"TestData", "FeatureIds"})));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"TestData", "Mask"})));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(statsDataPath));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_LengthArrayName_Key, std::make_any<std::string>(length));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MinimumArrayName_Key, std::make_any<std::string>(min));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MaximumArrayName_Key, std::make_any<std::string>(max));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MeanArrayName_Key, std::make_any<std::string>(mean));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MedianArrayName_Key, std::make_any<std::string>(median));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_ModeArrayName_Key, std::make_any<std::string>(mode));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_StdDeviationArrayName_Key, std::make_any<std::string>(std));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_SummationArrayName_Key, std::make_any<std::string>(sum));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_StandardizedArrayName_Key, std::make_any<std::string>(standardization));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_NumUniqueValuesName_Key, std::make_any<std::string>(numUniqueValues));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = algorithmTestScope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  {
    auto* amPtr = dataStructure.getDataAs<AttributeMatrix>(statsDataPath);
    REQUIRE(amPtr != nullptr);
    auto* lengthArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(statsDataPath.createChildPath(length));
    REQUIRE(lengthArrayPtr != nullptr);
    REQUIRE(lengthArrayPtr->getNumberOfTuples() == 3);
    auto* minArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(min));
    REQUIRE(minArrayPtr != nullptr);
    REQUIRE(minArrayPtr->getNumberOfTuples() == 3);
    auto* maxArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(max));
    REQUIRE(maxArrayPtr != nullptr);
    REQUIRE(maxArrayPtr->getNumberOfTuples() == 3);
    auto* meanArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(mean));
    REQUIRE(meanArrayPtr != nullptr);
    REQUIRE(meanArrayPtr->getNumberOfTuples() == 3);
    auto* medianArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(median));
    REQUIRE(medianArrayPtr != nullptr);
    REQUIRE(medianArrayPtr->getNumberOfTuples() == 3);
    auto* modeArrayPtr = dataStructure.getDataAs<NeighborList<int32>>(statsDataPath.createChildPath(mode));
    REQUIRE(modeArrayPtr != nullptr);
    REQUIRE(modeArrayPtr->getNumberOfLists() == 3);
    auto* stdArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(std));
    REQUIRE(stdArrayPtr != nullptr);
    REQUIRE(stdArrayPtr->getNumberOfTuples() == 3);
    auto* sumArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(sum));
    REQUIRE(sumArrayPtr != nullptr);
    REQUIRE(sumArrayPtr->getNumberOfTuples() == 3);
    auto* standardizeArrayPtr = dataStructure.getDataAs<Float32ArrayType>(inputArrayPath.replaceName(standardization));
    REQUIRE(standardizeArrayPtr != nullptr);
    REQUIRE(standardizeArrayPtr->getNumberOfTuples() == 12);
    auto* numUniqueValuesArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(numUniqueValues));
    REQUIRE(numUniqueValuesArrayPtr != nullptr);
    REQUIRE(numUniqueValuesArrayPtr->getNumberOfTuples() == 3);
    auto* featureIdMappingArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(featureIdMapping));
    REQUIRE(featureIdMappingArrayPtr != nullptr);
    REQUIRE(featureIdMappingArrayPtr->getNumberOfTuples() == 3);

    auto lengthVal1 = (*lengthArrayPtr)[0];
    auto lengthVal2 = (*lengthArrayPtr)[1];
    auto lengthVal3 = (*lengthArrayPtr)[2];
    auto minVal1 = (*minArrayPtr)[0];
    auto minVal2 = (*minArrayPtr)[1];
    auto minVal3 = (*minArrayPtr)[2];
    auto maxVal1 = (*maxArrayPtr)[0];
    auto maxVal2 = (*maxArrayPtr)[1];
    auto maxVal3 = (*maxArrayPtr)[2];
    auto meanVal1 = (*meanArrayPtr)[0];
    auto meanVal2 = (*meanArrayPtr)[1];
    auto meanVal3 = (*meanArrayPtr)[2];
    auto medianVal1 = (*medianArrayPtr)[0];
    auto medianVal2 = (*medianArrayPtr)[1];
    auto medianVal3 = (*medianArrayPtr)[2];
    auto modes0 = (*modeArrayPtr).getList(0);
    auto modes1 = (*modeArrayPtr).getList(1);
    auto modes2 = (*modeArrayPtr).getList(2);
    auto stdVal1 = (*stdArrayPtr)[0];
    auto stdVal2 = (*stdArrayPtr)[1];
    auto stdVal3 = (*stdArrayPtr)[2];
    auto sumVal1 = (*sumArrayPtr)[0];
    auto sumVal2 = (*sumArrayPtr)[1];
    auto sumVal3 = (*sumArrayPtr)[2];
    auto numUnique1 = (*numUniqueValuesArrayPtr)[0];
    auto numUnique2 = (*numUniqueValuesArrayPtr)[1];
    auto numUnique3 = (*numUniqueValuesArrayPtr)[2];
    auto mapping1 = (*featureIdMappingArrayPtr)[0];
    auto mapping2 = (*featureIdMappingArrayPtr)[1];
    auto mapping3 = (*featureIdMappingArrayPtr)[2];

    REQUIRE(mapping1 == 0);
    REQUIRE(lengthVal1 == 2);
    REQUIRE(minVal1 == 1);
    REQUIRE(maxVal1 == 73);
    REQUIRE(std::fabs(meanVal1 - 37.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal1 - 37.0f) < unit_test::k_Epsilon);
    REQUIRE(modes0.size() == 2);
    REQUIRE(VectorContains(modes0, 1) == true);
    REQUIRE(VectorContains(modes0, 73) == true);
    REQUIRE(std::fabs(stdVal1 - 36.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(sumVal1 - 74.0f) < unit_test::k_Epsilon);
    REQUIRE(numUnique1 == 2);
    REQUIRE(mapping2 == 1);
    REQUIRE(lengthVal2 == 4);
    REQUIRE(minVal2 == 5);
    REQUIRE(maxVal2 == 20);
    REQUIRE(std::fabs(meanVal2 - 15.25f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal2 - 18.0f) < unit_test::k_Epsilon);
    REQUIRE(modes1.size() == 1);
    REQUIRE(VectorContains(modes1, 20) == true);
    REQUIRE(std::fabs(stdVal2 - 6.139014) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(sumVal2 - 61.0f) < unit_test::k_Epsilon);
    REQUIRE(numUnique2 == 3);
    REQUIRE(mapping3 == 2);
    REQUIRE(lengthVal3 == 4);
    REQUIRE(minVal3 == 10);
    REQUIRE(maxVal3 == 22);
    REQUIRE(std::fabs(meanVal3 - 16.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal3 - 16.0f) < unit_test::k_Epsilon);
    REQUIRE(modes2.size() == 2);
    REQUIRE(VectorContains(modes2, 10) == true);
    REQUIRE(VectorContains(modes2, 22) == true);
    REQUIRE(std::fabs(stdVal3 - 6.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(sumVal3 - 64.0f) < unit_test::k_Epsilon);
    REQUIRE(numUnique3 == 2);

    const auto& standardizeDataStore = standardizeArrayPtr->getDataStoreRef();
    auto stand0 = standardizeDataStore[0];
    auto stand1 = standardizeDataStore[1];
    auto stand2 = standardizeDataStore[2];
    auto stand3 = standardizeDataStore[3];
    auto stand4 = standardizeDataStore[4];
    auto stand5 = standardizeDataStore[5];
    auto stand6 = standardizeDataStore[6];
    auto stand7 = standardizeDataStore[7];
    auto stand8 = standardizeDataStore[8];
    auto stand9 = standardizeDataStore[9];

    REQUIRE(std::fabs(stand0 - -1.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand1 - 0.773739f) < unit_test::k_Epsilon);
    REQUIRE(stand2 == 0.0f);
    REQUIRE(std::fabs(stand3 - 0.773739f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand4 - -1.669649f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand5 - 0.122169f) < unit_test::k_Epsilon);
    REQUIRE(stand6 == 1.0f);
    REQUIRE(std::fabs(stand7 - 0.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand8 - 1.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand9 - -1.0f) < unit_test::k_Epsilon);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: Test Algorithm By Index - Padded Custom Range", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope algorithmTestScope(scenario);

  DataStructure dataStructure;
  DataGroup* topLevelGroupPtr = DataGroup::Create(dataStructure, "TestData");
  DataPath statsDataPath({"TestData", "Statistics"});
  DataPath inputArrayPath({"TestData", "InputArray"});
  Int32ArrayType* testInputArrayPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "InputArray", {12}, {1}, topLevelGroupPtr->getId());
  auto& testInputDataStore = testInputArrayPtr->getDataStoreRef();
  testInputDataStore[0] = 1;
  testInputDataStore[1] = 20;
  testInputDataStore[2] = 13;
  testInputDataStore[3] = 20;
  testInputDataStore[4] = 5;
  testInputDataStore[5] = 16;
  testInputDataStore[6] = 73;
  testInputDataStore[7] = 22;
  testInputDataStore[8] = 22;
  testInputDataStore[9] = 10;
  testInputDataStore[10] = 10;
  testInputDataStore[11] = 22;
  BoolArrayType* maskArrayPtr = BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, "Mask", {12}, {1}, topLevelGroupPtr->getId());
  auto& maskDataStore = maskArrayPtr->getDataStoreRef();
  maskDataStore[0] = true;
  maskDataStore[1] = true;
  maskDataStore[2] = false;
  maskDataStore[3] = true;
  maskDataStore[4] = true;
  maskDataStore[5] = true;
  maskDataStore[6] = true;
  maskDataStore[7] = false;
  maskDataStore[8] = true;
  maskDataStore[9] = true;
  maskDataStore[10] = true;
  maskDataStore[11] = true;
  Int32ArrayType* testFeatIdsArrayPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "FeatureIds", {12}, {1}, topLevelGroupPtr->getId());
  auto& testFeatIdsDataStore = testFeatIdsArrayPtr->getDataStoreRef();
  testFeatIdsDataStore[0] = 0;
  testFeatIdsDataStore[1] = 1;
  testFeatIdsDataStore[2] = 1;
  testFeatIdsDataStore[3] = 1;
  testFeatIdsDataStore[4] = 1;
  testFeatIdsDataStore[5] = 1;
  testFeatIdsDataStore[6] = 0;
  testFeatIdsDataStore[7] = 2;
  testFeatIdsDataStore[8] = 2;
  testFeatIdsDataStore[9] = 2;
  testFeatIdsDataStore[10] = 2;
  testFeatIdsDataStore[11] = 2;

  const std::string length = "Length";
  const std::string min = "Minimum";
  const std::string max = "Maximum";
  const std::string mean = "Mean";
  const std::string median = "Median";
  const std::string mode = "Mode";
  const std::string std = "Standard Deviation";
  const std::string sum = "Summation";
  const std::string standardization = "Standardization";
  const std::string numUniqueValues = "NumUniqueValues";
  const std::string featureIdMapping = "FeatureIdMapping";
  const std::string featureHasData = "FeatureHasData";

  // Execute the configured filter.
  {
    ComputeArrayStatisticsFilter filter;
    Arguments args;

    args.insertOrAssign(ComputeArrayStatisticsFilter::k_RangeType_Key, std::make_any<ChoicesParameter::ValueType>(3ULL)); // Padded Custom Range
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FeatureIdsIndexingName_Key, std::make_any<std::string>(featureIdMapping));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FeatureHasDataArrayName_Key, std::make_any<std::string>(featureHasData));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_Range_Key, std::make_any<VectorInt32ParameterType::ValueType>({1, 4}));

    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindLength_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMin_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMax_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMean_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMedian_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMode_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindStdDeviation_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindSummation_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindUniqueValues_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_UseMask_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_ComputeByIndex_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_StandardizeData_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(inputArrayPath));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"TestData", "FeatureIds"})));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"TestData", "Mask"})));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(statsDataPath));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_LengthArrayName_Key, std::make_any<std::string>(length));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MinimumArrayName_Key, std::make_any<std::string>(min));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MaximumArrayName_Key, std::make_any<std::string>(max));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MeanArrayName_Key, std::make_any<std::string>(mean));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MedianArrayName_Key, std::make_any<std::string>(median));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_ModeArrayName_Key, std::make_any<std::string>(mode));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_StdDeviationArrayName_Key, std::make_any<std::string>(std));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_SummationArrayName_Key, std::make_any<std::string>(sum));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_StandardizedArrayName_Key, std::make_any<std::string>(standardization));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_NumUniqueValuesName_Key, std::make_any<std::string>(numUniqueValues));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = algorithmTestScope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  {
    auto* amPtr = dataStructure.getDataAs<AttributeMatrix>(statsDataPath);
    REQUIRE(amPtr != nullptr);
    auto* lengthArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(statsDataPath.createChildPath(length));
    REQUIRE(lengthArrayPtr != nullptr);
    REQUIRE(lengthArrayPtr->getNumberOfTuples() == 4);
    auto* minArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(min));
    REQUIRE(minArrayPtr != nullptr);
    REQUIRE(minArrayPtr->getNumberOfTuples() == 4);
    auto* maxArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(max));
    REQUIRE(maxArrayPtr != nullptr);
    REQUIRE(maxArrayPtr->getNumberOfTuples() == 4);
    auto* meanArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(mean));
    REQUIRE(meanArrayPtr != nullptr);
    REQUIRE(meanArrayPtr->getNumberOfTuples() == 4);
    auto* medianArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(median));
    REQUIRE(medianArrayPtr != nullptr);
    REQUIRE(medianArrayPtr->getNumberOfTuples() == 4);
    auto* modeArrayPtr = dataStructure.getDataAs<NeighborList<int32>>(statsDataPath.createChildPath(mode));
    REQUIRE(modeArrayPtr != nullptr);
    REQUIRE(modeArrayPtr->getNumberOfLists() == 4);
    auto* stdArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(std));
    REQUIRE(stdArrayPtr != nullptr);
    REQUIRE(stdArrayPtr->getNumberOfTuples() == 4);
    auto* sumArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(sum));
    REQUIRE(sumArrayPtr != nullptr);
    REQUIRE(sumArrayPtr->getNumberOfTuples() == 4);
    auto* standardizeArrayPtr = dataStructure.getDataAs<Float32ArrayType>(inputArrayPath.replaceName(standardization));
    REQUIRE(standardizeArrayPtr != nullptr);
    REQUIRE(standardizeArrayPtr->getNumberOfTuples() == 12);
    auto* numUniqueValuesArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(numUniqueValues));
    REQUIRE(numUniqueValuesArrayPtr != nullptr);
    REQUIRE(numUniqueValuesArrayPtr->getNumberOfTuples() == 4);
    auto* featureIdMappingArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(featureIdMapping));
    REQUIRE(featureIdMappingArrayPtr != nullptr);
    REQUIRE(featureIdMappingArrayPtr->getNumberOfTuples() == 4);
    auto* featureHasDataArrayPtr = dataStructure.getDataAs<BoolArrayType>(statsDataPath.createChildPath(featureHasData));
    REQUIRE(featureHasDataArrayPtr != nullptr);
    REQUIRE(featureHasDataArrayPtr->getNumberOfTuples() == 4);

    auto lengthVal1 = (*lengthArrayPtr)[0];
    auto lengthVal2 = (*lengthArrayPtr)[1];
    auto minVal1 = (*minArrayPtr)[0];
    auto minVal2 = (*minArrayPtr)[1];
    auto maxVal1 = (*maxArrayPtr)[0];
    auto maxVal2 = (*maxArrayPtr)[1];
    auto meanVal1 = (*meanArrayPtr)[0];
    auto meanVal2 = (*meanArrayPtr)[1];
    auto medianVal1 = (*medianArrayPtr)[0];
    auto medianVal2 = (*medianArrayPtr)[1];
    auto modes1 = (*modeArrayPtr).getList(0);
    auto modes2 = (*modeArrayPtr).getList(1);
    auto stdVal1 = (*stdArrayPtr)[0];
    auto stdVal2 = (*stdArrayPtr)[1];
    auto sumVal1 = (*sumArrayPtr)[0];
    auto sumVal2 = (*sumArrayPtr)[1];
    auto numUnique1 = (*numUniqueValuesArrayPtr)[0];
    auto numUnique2 = (*numUniqueValuesArrayPtr)[1];
    auto mapping1 = (*featureIdMappingArrayPtr)[0];
    auto mapping2 = (*featureIdMappingArrayPtr)[1];
    auto mapping3 = (*featureIdMappingArrayPtr)[2];
    auto mapping4 = (*featureIdMappingArrayPtr)[3];
    auto featureHasData1 = (*featureHasDataArrayPtr)[0];
    auto featureHasData2 = (*featureHasDataArrayPtr)[1];
    auto featureHasData3 = (*featureHasDataArrayPtr)[2];
    auto featureHasData4 = (*featureHasDataArrayPtr)[3];

    REQUIRE(mapping1 == 1);
    REQUIRE(lengthVal1 == 4);
    REQUIRE(minVal1 == 5);
    REQUIRE(maxVal1 == 20);
    REQUIRE(std::fabs(meanVal1 - 15.25f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal1 - 18.0f) < unit_test::k_Epsilon);
    REQUIRE(modes1.size() == 1);
    REQUIRE(VectorContains(modes1, 20) == true);
    REQUIRE(std::fabs(stdVal1 - 6.139014) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(sumVal1 - 61.0f) < unit_test::k_Epsilon);
    REQUIRE(numUnique1 == 3);
    REQUIRE(mapping2 == 2);
    REQUIRE(lengthVal2 == 4);
    REQUIRE(minVal2 == 10);
    REQUIRE(maxVal2 == 22);
    REQUIRE(std::fabs(meanVal2 - 16.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal2 - 16.0f) < unit_test::k_Epsilon);
    REQUIRE(modes2.size() == 2);
    REQUIRE(VectorContains(modes2, 10) == true);
    REQUIRE(VectorContains(modes2, 22) == true);
    REQUIRE(std::fabs(stdVal2 - 6.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(sumVal2 - 64.0f) < unit_test::k_Epsilon);
    REQUIRE(numUnique2 == 2);
    REQUIRE(mapping3 == 3);
    REQUIRE(mapping4 == 4);
    REQUIRE(featureHasData1);
    REQUIRE(featureHasData2);
    REQUIRE(!featureHasData3);
    REQUIRE(!featureHasData4);

    const auto& standardizeDataStore = standardizeArrayPtr->getDataStoreRef();
    auto stand0 = standardizeDataStore[0];
    auto stand1 = standardizeDataStore[1];
    auto stand2 = standardizeDataStore[2];
    auto stand3 = standardizeDataStore[3];
    auto stand4 = standardizeDataStore[4];
    auto stand5 = standardizeDataStore[5];
    auto stand6 = standardizeDataStore[6];
    auto stand7 = standardizeDataStore[7];
    auto stand8 = standardizeDataStore[8];
    auto stand9 = standardizeDataStore[9];

    REQUIRE(std::fabs(stand0 - 0.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand1 - 0.773739f) < unit_test::k_Epsilon);
    REQUIRE(stand2 == 0.0f);
    REQUIRE(std::fabs(stand3 - 0.773739f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand4 - -1.669649f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand5 - 0.122169f) < unit_test::k_Epsilon);
    REQUIRE(stand6 == 0.0f);
    REQUIRE(std::fabs(stand7 - 0.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand8 - 1.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand9 - -1.0f) < unit_test::k_Epsilon);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: Test Algorithm By Index - Custom Range", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope algorithmTestScope(scenario);

  DataStructure dataStructure;
  DataGroup* topLevelGroupPtr = DataGroup::Create(dataStructure, "TestData");
  DataPath statsDataPath({"TestData", "Statistics"});
  DataPath inputArrayPath({"TestData", "InputArray"});
  Int32ArrayType* testInputArrayPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "InputArray", {12}, {1}, topLevelGroupPtr->getId());
  auto& testInputDataStore = testInputArrayPtr->getDataStoreRef();
  testInputDataStore[0] = 1;
  testInputDataStore[1] = 20;
  testInputDataStore[2] = 13;
  testInputDataStore[3] = 20;
  testInputDataStore[4] = 5;
  testInputDataStore[5] = 16;
  testInputDataStore[6] = 73;
  testInputDataStore[7] = 22;
  testInputDataStore[8] = 22;
  testInputDataStore[9] = 10;
  testInputDataStore[10] = 10;
  testInputDataStore[11] = 22;
  BoolArrayType* maskArrayPtr = BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, "Mask", {12}, {1}, topLevelGroupPtr->getId());
  auto& maskDataStore = maskArrayPtr->getDataStoreRef();
  maskDataStore[0] = true;
  maskDataStore[1] = true;
  maskDataStore[2] = false;
  maskDataStore[3] = true;
  maskDataStore[4] = true;
  maskDataStore[5] = true;
  maskDataStore[6] = true;
  maskDataStore[7] = false;
  maskDataStore[8] = true;
  maskDataStore[9] = true;
  maskDataStore[10] = true;
  maskDataStore[11] = true;
  Int32ArrayType* testFeatIdsArrayPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "FeatureIds", {12}, {1}, topLevelGroupPtr->getId());
  auto& testFeatIdsDataStore = testFeatIdsArrayPtr->getDataStoreRef();
  testFeatIdsDataStore[0] = 0;
  testFeatIdsDataStore[1] = 1;
  testFeatIdsDataStore[2] = 1;
  testFeatIdsDataStore[3] = 1;
  testFeatIdsDataStore[4] = 1;
  testFeatIdsDataStore[5] = 1;
  testFeatIdsDataStore[6] = 0;
  testFeatIdsDataStore[7] = 2;
  testFeatIdsDataStore[8] = 2;
  testFeatIdsDataStore[9] = 2;
  testFeatIdsDataStore[10] = 2;
  testFeatIdsDataStore[11] = 2;

  const std::string length = "Length";
  const std::string min = "Minimum";
  const std::string max = "Maximum";
  const std::string mean = "Mean";
  const std::string median = "Median";
  const std::string mode = "Mode";
  const std::string std = "Standard Deviation";
  const std::string sum = "Summation";
  const std::string standardization = "Standardization";
  const std::string numUniqueValues = "NumUniqueValues";
  const std::string featureIdMapping = "FeatureIdMapping";

  // Execute the configured filter.
  {
    ComputeArrayStatisticsFilter filter;
    Arguments args;

    args.insertOrAssign(ComputeArrayStatisticsFilter::k_RangeType_Key, std::make_any<ChoicesParameter::ValueType>(4ULL)); // Custom Range
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FeatureIdsIndexingName_Key, std::make_any<std::string>(featureIdMapping));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_Range_Key, std::make_any<VectorInt32ParameterType::ValueType>({2, 4}));

    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindLength_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMin_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMax_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMean_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMedian_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMode_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindStdDeviation_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindSummation_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindUniqueValues_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_UseMask_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_ComputeByIndex_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_StandardizeData_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(inputArrayPath));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"TestData", "FeatureIds"})));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"TestData", "Mask"})));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(statsDataPath));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_LengthArrayName_Key, std::make_any<std::string>(length));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MinimumArrayName_Key, std::make_any<std::string>(min));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MaximumArrayName_Key, std::make_any<std::string>(max));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MeanArrayName_Key, std::make_any<std::string>(mean));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_MedianArrayName_Key, std::make_any<std::string>(median));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_ModeArrayName_Key, std::make_any<std::string>(mode));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_StdDeviationArrayName_Key, std::make_any<std::string>(std));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_SummationArrayName_Key, std::make_any<std::string>(sum));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_StandardizedArrayName_Key, std::make_any<std::string>(standardization));
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_NumUniqueValuesName_Key, std::make_any<std::string>(numUniqueValues));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = algorithmTestScope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  {
    auto* amPtr = dataStructure.getDataAs<AttributeMatrix>(statsDataPath);
    REQUIRE(amPtr != nullptr);
    auto* lengthArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(statsDataPath.createChildPath(length));
    REQUIRE(lengthArrayPtr != nullptr);
    REQUIRE(lengthArrayPtr->getNumberOfTuples() == 1);
    auto* minArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(min));
    REQUIRE(minArrayPtr != nullptr);
    REQUIRE(minArrayPtr->getNumberOfTuples() == 1);
    auto* maxArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(max));
    REQUIRE(maxArrayPtr != nullptr);
    REQUIRE(maxArrayPtr->getNumberOfTuples() == 1);
    auto* meanArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(mean));
    REQUIRE(meanArrayPtr != nullptr);
    REQUIRE(meanArrayPtr->getNumberOfTuples() == 1);
    auto* medianArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(median));
    REQUIRE(medianArrayPtr != nullptr);
    REQUIRE(medianArrayPtr->getNumberOfTuples() == 1);
    auto* modeArrayPtr = dataStructure.getDataAs<NeighborList<int32>>(statsDataPath.createChildPath(mode));
    REQUIRE(modeArrayPtr != nullptr);
    REQUIRE(modeArrayPtr->getNumberOfLists() == 1);
    auto* stdArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(std));
    REQUIRE(stdArrayPtr != nullptr);
    REQUIRE(stdArrayPtr->getNumberOfTuples() == 1);
    auto* sumArrayPtr = dataStructure.getDataAs<Float32ArrayType>(statsDataPath.createChildPath(sum));
    REQUIRE(sumArrayPtr != nullptr);
    REQUIRE(sumArrayPtr->getNumberOfTuples() == 1);
    auto* standardizeArrayPtr = dataStructure.getDataAs<Float32ArrayType>(inputArrayPath.replaceName(standardization));
    REQUIRE(standardizeArrayPtr != nullptr);
    REQUIRE(standardizeArrayPtr->getNumberOfTuples() == 12);
    auto* numUniqueValuesArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(numUniqueValues));
    REQUIRE(numUniqueValuesArrayPtr != nullptr);
    REQUIRE(numUniqueValuesArrayPtr->getNumberOfTuples() == 1);
    auto* featureIdMappingArrayPtr = dataStructure.getDataAs<Int32ArrayType>(statsDataPath.createChildPath(featureIdMapping));
    REQUIRE(featureIdMappingArrayPtr != nullptr);
    REQUIRE(featureIdMappingArrayPtr->getNumberOfTuples() == 1);

    auto lengthVal1 = (*lengthArrayPtr)[0];
    auto minVal1 = (*minArrayPtr)[0];
    auto maxVal1 = (*maxArrayPtr)[0];
    auto meanVal1 = (*meanArrayPtr)[0];
    auto medianVal1 = (*medianArrayPtr)[0];
    auto modes1 = (*modeArrayPtr).getList(0);
    auto stdVal1 = (*stdArrayPtr)[0];
    auto sumVal1 = (*sumArrayPtr)[0];
    auto numUnique1 = (*numUniqueValuesArrayPtr)[0];
    auto mapping1 = (*featureIdMappingArrayPtr)[0];

    REQUIRE(mapping1 == 2);
    REQUIRE(lengthVal1 == 4);
    REQUIRE(minVal1 == 10);
    REQUIRE(maxVal1 == 22);
    REQUIRE(std::fabs(meanVal1 - 16.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal1 - 16.0f) < unit_test::k_Epsilon);
    REQUIRE(modes1.size() == 2);
    REQUIRE(VectorContains(modes1, 10) == true);
    REQUIRE(VectorContains(modes1, 22) == true);
    REQUIRE(std::fabs(stdVal1 - 6.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(sumVal1 - 64.0f) < unit_test::k_Epsilon);
    REQUIRE(numUnique1 == 2);

    const auto& standardizeDataStore = standardizeArrayPtr->getDataStoreRef();
    auto stand0 = standardizeDataStore[0];
    auto stand1 = standardizeDataStore[1];
    auto stand2 = standardizeDataStore[2];
    auto stand3 = standardizeDataStore[3];
    auto stand4 = standardizeDataStore[4];
    auto stand5 = standardizeDataStore[5];
    auto stand6 = standardizeDataStore[6];
    auto stand7 = standardizeDataStore[7];
    auto stand8 = standardizeDataStore[8];
    auto stand9 = standardizeDataStore[9];

    REQUIRE(stand0 == 0.0f);
    REQUIRE(stand1 == 0.0f);
    REQUIRE(stand2 == 0.0f);
    REQUIRE(stand3 == 0.0f);
    REQUIRE(stand4 == 0.0f);
    REQUIRE(stand5 == 0.0f);
    REQUIRE(stand6 == 0.0f);
    REQUIRE(stand7 == 0.0f);
    REQUIRE(std::fabs(stand8 - 1.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stand9 - -1.0f) < unit_test::k_Epsilon);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: SIMPL Backwards Compatibility", "[SimplnxCore][ComputeArrayStatisticsFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ComputeArrayStatisticsFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ComputeArrayStatisticsFilter>::uuid);
  CHECK(args.value<bool>(ComputeArrayStatisticsFilter::k_FindLength_Key) == true);
  CHECK(args.value<bool>(ComputeArrayStatisticsFilter::k_FindMin_Key) == true);
  CHECK(args.value<bool>(ComputeArrayStatisticsFilter::k_FindMax_Key) == true);
  CHECK(args.value<bool>(ComputeArrayStatisticsFilter::k_FindMean_Key) == true);
  CHECK(args.value<bool>(ComputeArrayStatisticsFilter::k_FindMedian_Key) == true);
  CHECK(args.value<bool>(ComputeArrayStatisticsFilter::k_FindStdDeviation_Key) == true);
  CHECK(args.value<bool>(ComputeArrayStatisticsFilter::k_FindSummation_Key) == true);
  CHECK(args.value<bool>(ComputeArrayStatisticsFilter::k_UseMask_Key) == true);
  CHECK(args.value<bool>(ComputeArrayStatisticsFilter::k_ComputeByIndex_Key) == true);
  CHECK(args.value<bool>(ComputeArrayStatisticsFilter::k_StandardizeData_Key) == true);
  CHECK(args.value<DataPath>(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeArrayStatisticsFilter::k_CellFeatureIdsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeArrayStatisticsFilter::k_MaskArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key) == DataPath({"DataContainer", "CellData"}));
  CHECK(args.value<std::string>(ComputeArrayStatisticsFilter::k_LengthArrayName_Key) == "TestName");
  CHECK(args.value<std::string>(ComputeArrayStatisticsFilter::k_MinimumArrayName_Key) == "TestName");
  CHECK(args.value<std::string>(ComputeArrayStatisticsFilter::k_MaximumArrayName_Key) == "TestName");
  CHECK(args.value<std::string>(ComputeArrayStatisticsFilter::k_MeanArrayName_Key) == "TestName");
  CHECK(args.value<std::string>(ComputeArrayStatisticsFilter::k_MedianArrayName_Key) == "TestName");
  CHECK(args.value<std::string>(ComputeArrayStatisticsFilter::k_StdDeviationArrayName_Key) == "TestName");
  CHECK(args.value<std::string>(ComputeArrayStatisticsFilter::k_SummationArrayName_Key) == "TestName");
  CHECK(args.value<std::string>(ComputeArrayStatisticsFilter::k_StandardizedArrayName_Key) == "TestName");
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: Boolean group statistics use the selected population", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  const bool useMask = GENERATE(false, true);
  const bool findMean = GENERATE(false, true);
  CAPTURE(scenario, useMask, findMean);
  DataStructure dataStructure;
  const usize count = useMask ? 5 : 3;
  auto* valuesPtr = BoolArrayType::Create(dataStructure, "Values", data_store_utilities::CreateDataStore<bool>(dataStructure, DataPath({"Values"}), {count}, {1}));
  auto* idsPtr = Int32ArrayType::Create(dataStructure, "Ids", data_store_utilities::CreateDataStore<int32>(dataStructure, DataPath({"Ids"}), {count}, {1}));
  auto* maskPtr = BoolArrayType::Create(dataStructure, "Mask", data_store_utilities::CreateDataStore<bool>(dataStructure, DataPath({"Mask"}), {count}, {1}));
  REQUIRE(valuesPtr != nullptr);
  REQUIRE(idsPtr != nullptr);
  REQUIRE(maskPtr != nullptr);
  const std::array<bool, 5> input = {true, true, false, true, false};
  for(usize i = 0; i < count; ++i)
  {
    (*valuesPtr)[i] = input[i];
    (*idsPtr)[i] = 1;
    (*maskPtr)[i] = i < 3;
  }
  ComputeArrayStatisticsFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Values"})));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Statistics"})));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_ComputeByIndex_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Ids"})));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMean_Key, std::make_any<bool>(findMean));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindStdDeviation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_StandardizeData_Key, std::make_any<bool>(findMean));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_UseMask_Key, std::make_any<bool>(useMask));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Mask"})));
  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  if(findMean)
  {
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Standardized"})));
    dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Standardized"})).fill(12345.0F);
    auto inputValues = CreateMinimalStatisticsInputValues(DataPath({"Values"}), DataPath({"Statistics"}));
    inputValues.compute_by_index = true;
    inputValues.feature_ids_array_path = DataPath({"Ids"});
    inputValues.use_mask = useMask;
    inputValues.mask_array_path = DataPath({"Mask"});
    inputValues.find_mean = true;
    inputValues.find_std_deviation = true;
    inputValues.standardize_data = true;
    const std::atomic_bool shouldCancel = false;
    auto seededResult = scope.execute([&] { return ComputeArrayStatistics(dataStructure, {}, shouldCancel, &inputValues)(); });
    SIMPLNX_RESULT_REQUIRE_VALID(seededResult);
  }
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "StandardDeviation"})));
  // Two trues among three selected tuples give p=2/3 and sqrt(p*(1-p))=sqrt(2)/3.
  CHECK(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "StandardDeviation"}))[1] == Approx(0.4714045208F));
  if(findMean)
  {
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Mean"})));
    CHECK(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Mean"}))[1] == Approx(0.6666666667F));
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Standardized"})));
    const auto& standardized = dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Standardized"}));
    // (1-p)/sqrt(p*(1-p))=1/sqrt(2), and -p/sqrt(p*(1-p))=-sqrt(2).
    CHECK(standardized[0] == Approx(0.7071067812F));
    CHECK(standardized[1] == Approx(0.7071067812F));
    CHECK(standardized[2] == Approx(-1.4142135624F));
    for(usize i = 3; i < count; ++i)
    {
      CHECK(standardized[i] == 12345.0F);
    }
  }
  for(usize i = 0; i < count; ++i)
  {
    CHECK((*valuesPtr)[i] == input[i]);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: Constant Boolean groups retain unguarded standardization", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  const bool useMask = GENERATE(false, true);
  CAPTURE(scenario, useMask);
  DataStructure dataStructure;
  auto* valuesPtr = BoolArrayType::Create(dataStructure, "Values", data_store_utilities::CreateDataStore<bool>(dataStructure, DataPath({"Values"}), {6}, {1}));
  auto* idsPtr = Int32ArrayType::Create(dataStructure, "Ids", data_store_utilities::CreateDataStore<int32>(dataStructure, DataPath({"Ids"}), {6}, {1}));
  auto* maskPtr = BoolArrayType::Create(dataStructure, "Mask", data_store_utilities::CreateDataStore<bool>(dataStructure, DataPath({"Mask"}), {6}, {1}));
  REQUIRE(valuesPtr != nullptr);
  REQUIRE(idsPtr != nullptr);
  REQUIRE(maskPtr != nullptr);
  const std::array<bool, 6> input = {true, false, false, true, true, false};
  const std::array<int32, 6> featureIds = {1, 2, 2, 3, 3, 2};
  auto valueResult = valuesPtr->getDataStoreRef().copyFromBuffer(0, input);
  SIMPLNX_RESULT_REQUIRE_VALID(valueResult);
  auto idResult = idsPtr->getDataStoreRef().copyFromBuffer(0, featureIds);
  SIMPLNX_RESULT_REQUIRE_VALID(idResult);
  maskPtr->fill(true);
  (*maskPtr)[5] = false;
  ComputeArrayStatisticsFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Values"})));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Statistics"})));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_ComputeByIndex_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Ids"})));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMean_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindStdDeviation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_StandardizeData_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_UseMask_Key, std::make_any<bool>(useMask));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Mask"})));
  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  {
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Standardized"})));
    dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Standardized"})).fill(12345.0F);
    auto inputValues = CreateMinimalStatisticsInputValues(DataPath({"Values"}), DataPath({"Statistics"}));
    inputValues.compute_by_index = true;
    inputValues.feature_ids_array_path = DataPath({"Ids"});
    inputValues.use_mask = useMask;
    inputValues.mask_array_path = DataPath({"Mask"});
    inputValues.find_mean = true;
    inputValues.find_std_deviation = true;
    inputValues.standardize_data = true;
    const std::atomic_bool shouldCancel = false;
    auto seededResult = scope.execute([&] { return ComputeArrayStatistics(dataStructure, {}, shouldCancel, &inputValues)(); });
    SIMPLNX_RESULT_REQUIRE_VALID(seededResult);
  }
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Mean"})));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "StandardDeviation"})));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Standardized"})));
  const auto& mean = dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Mean"}));
  const auto& deviation = dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "StandardDeviation"}));
  const auto& standardized = dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Standardized"}));
  // Constant groups have p=1 or p=0, zero deviation, and standardized values 0/0=NaN.
  CHECK(mean[1] == 1.0F);
  CHECK(mean[2] == 0.0F);
  CHECK(mean[3] == 1.0F);
  for(usize group = 1; group <= 3; ++group)
  {
    CHECK(deviation[group] == 0.0F);
  }
  for(usize i = 0; i < 6; ++i)
  {
    CHECK((*valuesPtr)[i] == input[i]);
    if(useMask && i == 5)
    {
      CHECK(standardized[i] == 12345.0F);
    }
    else
    {
      CHECK(std::isnan(standardized[i]));
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: Boolean counts remain exact beyond float32 integers", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  const bool grouped = GENERATE(false, true);
  CAPTURE(scenario, grouped);
  // 2^24+2 trues give the exactly representable sum 16777218, above float32's consecutive-integer range.
  constexpr usize k_TrueCount = 16777218;
  const usize count = k_TrueCount + (grouped ? 0 : 1);
  DataStructure dataStructure;
  auto* valuesPtr = BoolArrayType::Create(dataStructure, "Values", data_store_utilities::CreateDataStore<bool>(dataStructure, DataPath({"Values"}), {count}, {1}));
  REQUIRE(valuesPtr != nullptr);
  valuesPtr->fill(true);
  ComputeArrayStatisticsFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Values"})));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Statistics"})));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindMean_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindStdDeviation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_FindSummation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayStatisticsFilter::k_ComputeByIndex_Key, std::make_any<bool>(grouped));
  if(grouped)
  {
    auto* idsPtr = Int32ArrayType::Create(dataStructure, "Ids", data_store_utilities::CreateDataStore<int32>(dataStructure, DataPath({"Ids"}), {count}, {1}));
    REQUIRE(idsPtr != nullptr);
    idsPtr->fill(1);
    args.insertOrAssign(ComputeArrayStatisticsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Ids"})));
  }
  else
  {
    (*valuesPtr)[count - 1] = false;
  }
  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Mean"})));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Summation"})));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "StandardDeviation"})));
  const usize group = grouped ? 1 : 0;
  CHECK(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Summation"}))[group] == 16777218.0F);
  // The ungrouped fraction 16777218/16777219 rounds to the float32 immediately below 1.
  CHECK(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "Mean"}))[group] == (grouped ? 1.0F : 0.9999999403953552F));
  if(grouped)
  {
    CHECK(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Statistics", "StandardDeviation"}))[group] == 0.0F);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: scanline output diagnostics", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  const auto scenario = SelectScanlineInMemoryScenario();
  if(!scenario.has_value())
  {
    return;
  }
  // The filter creates the outputs. Exercise the algorithm with a missing or malformed destination after allocation.
  DataStructure dataStructure;
  auto* destinationPtr = AttributeMatrix::Create(dataStructure, "Statistics", {1});
  REQUIRE(destinationPtr != nullptr);
  auto values = CreateMinimalStatisticsInputValues(DataPath({"Values"}), DataPath({"Statistics"}));
  auto* inputPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "Values", {2}, {1});
  REQUIRE(inputPtr != nullptr);
  inputPtr->fill(1);
  int32 expected = 0;
  SECTION("Missing numeric output")
  {
    values.find_length = true;
    expected = -57305;
  }
  SECTION("Numeric output with two components")
  {
    values.find_length = true;
    REQUIRE(unit_test::CreateTestDataArray<uint64>(dataStructure, "Length", {1}, {2}, destinationPtr->getId()) != nullptr);
    expected = -57306;
  }
  SECTION("Missing feature flags")
  {
    values.find_length = true;
    values.compute_by_index = true;
    values.feature_ids_array_path = values.selected_array_path;
    expected = -563502;
  }
  SECTION("Missing mode list")
  {
    values.find_mode = true;
    expected = -57321;
  }
  SECTION("Missing standardized values")
  {
    values.find_mean = true;
    values.find_std_deviation = true;
    values.standardize_data = true;
    expected = -57322;
  }
  const std::atomic_bool shouldCancel = false;
  unit_test::AlgorithmTestScope scope(*scenario);
  const auto result = scope.execute([&] { return ComputeArrayStatistics(dataStructure, {}, shouldCancel, &values)(); });
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().front().code == expected);
}

TEST_CASE("SimplnxCore::ComputeArrayStatisticsFilter: mode requires integer input", "[SimplnxCore][ComputeArrayStatisticsFilter]")
{
  DataStructure dataStructure;
  REQUIRE(unit_test::CreateTestDataArray<bool>(dataStructure, "Values", {2}, {1}) != nullptr);
  const auto args = CreateAllStatisticsArguments(DataPath({"Values"}), DataPath({"Statistics"}));
  const auto result = ComputeArrayStatisticsFilter().preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().front().code == -57211);
}
