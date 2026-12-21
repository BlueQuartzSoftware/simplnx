#include "SimplnxCore/Filters/Algorithms/ComputeArrayHistogramByFeature.hpp"
#include "SimplnxCore/Filters/ComputeArrayHistogramByFeatureFilter.hpp"
#include "SimplnxCore/Filters/ComputeArrayHistogramFilter.hpp"

#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/Parameters/NumberBounds.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/UnitTest/HistogramFixtures.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"
#include <cmath>
#include <nlohmann/json.hpp>
#include <type_traits>

#include <algorithm>
#include <catch2/catch.hpp>

#include <any>
#include <array>
#include <atomic>
#include <limits>
#include <nonstd/span.hpp>
#include <numeric>
#include <optional>
#include <vector>

using namespace nx::core;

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
class FailingReadDataStore : public DataStore<T>
{
public:
  FailingReadDataStore(const ShapeType& tupleShape, const ShapeType& componentShape, std::optional<T> initValue, int32 errorCode)
  : DataStore<T>(tupleShape, componentShape, initValue)
  , m_ErrorCode(errorCode)
  {
  }

  Result<> copyIntoBuffer(usize /*unused*/, nonstd::span<T> /*unused*/) const override
  {
    return MakeErrorResult(m_ErrorCode, "Injected histogram bulk-read failure");
  }

private:
  int32 m_ErrorCode = 0;
};

template <typename T>
class FailingWriteDataStore : public DataStore<T>
{
public:
  FailingWriteDataStore(const ShapeType& tupleShape, const ShapeType& componentShape, std::optional<T> initValue, int32 errorCode)
  : DataStore<T>(tupleShape, componentShape, initValue)
  , m_ErrorCode(errorCode)
  {
  }

  Result<> copyFromBuffer(usize /*unused*/, nonstd::span<const T> /*unused*/) override
  {
    return MakeErrorResult(m_ErrorCode, "Injected histogram bulk-write failure");
  }

private:
  int32 m_ErrorCode = 0;
};

template <typename T>
class CancelAfterReadDataStore : public DataStore<T>
{
public:
  CancelAfterReadDataStore(const ShapeType& tupleShape, const ShapeType& componentShape, std::optional<T> initValue, std::atomic_bool& shouldCancel)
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

template <typename T>
void FillArray(DataArray<T>& data, const std::vector<T>& values)
{
  int32 count = 0;
  for(T value : values)
  {
    data.getDataStore()->setValue(count, value);
    count++;
  }
}

using FeatureFilterType = ComputeArrayHistogramByFeatureFilter;
using BoundsType = std::optional<std::pair<float64, float64>>;
namespace fixtures = nx::core::unit_test::histogram;

template <class T>
DataArray<T>* AddValues(DataStructure& data, const std::string& name, const std::vector<T>& values, usize components = 1)
{
  auto* arrayPtr = DataArray<T>::template CreateWithStore<DataStore<T>>(data, name, {values.size() / components}, {components});
  REQUIRE(arrayPtr != nullptr);
  FillArray(*arrayPtr, values);
  return arrayPtr;
}

template <class Filter>
Arguments HistogramArgs(const Filter& filter, int32 bins, BoundsType bounds, bool modes = true)
{
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(Filter::k_SelectedArrayPaths_Key, MultiArraySelectionParameter::ValueType{DataPath({"Values"})});
  args.insertOrAssign(Filter::k_NewDataGroupPath_Key, DataPath({"Histograms"}));
  args.insertOrAssign(Filter::k_NumberOfBins_Key, bins);
  args.insertOrAssign(Filter::k_CalculateModalBinRanges_Key, modes);
  args.insertOrAssign(Filter::k_UserDefinedRange_Key, bounds.has_value());
  // The disabled limits deliberately have the wrong order.
  args.insertOrAssign(Filter::k_MinRange_Key, bounds ? bounds->first : 1.0);
  args.insertOrAssign(Filter::k_MaxRange_Key, bounds ? bounds->second : 0.0);
  if constexpr(std::is_same_v<Filter, FeatureFilterType>)
  {
    args.insertOrAssign(Filter::k_CellFeatureIdsArrayPath_Key, DataPath({"Ids"}));
  }
  return args;
}

struct ExpectedRow
{
  std::vector<uint64> counts;
  std::vector<float64> edges;
  std::vector<float64> modes;
};

void CheckRow(const DataStructure& data, usize rows, usize id, const ExpectedRow& row, bool modes = true, bool whole = false, const std::string& parent = "Histograms",
              const std::string& name = "Values")
{
  CAPTURE(id);
  const DataPath output({parent, "\"" + name + "\" Histogram"});
  const auto* countsPtr = data.getDataAs<UInt64ArrayType>(output.createChildPath("Bin Counts"));
  const auto* rangesPtr = data.getDataAs<Float64ArrayType>(output.createChildPath("Bin Ranges"));
  const auto* winnersPtr = data.getDataAs<UInt64ArrayType>(output.createChildPath("Most Populated Bin"));
  const auto* modalPtr = data.getDataAs<NeighborList<float64>>(output.createChildPath("Modal Bin Ranges"));
  REQUIRE(countsPtr != nullptr);
  REQUIRE(rangesPtr != nullptr);
  REQUIRE(winnersPtr != nullptr);
  const usize bins = row.counts.size();
  REQUIRE(countsPtr->getNumberOfTuples() == (whole ? bins : rows));
  REQUIRE(countsPtr->getNumberOfComponents() == (whole ? 1 : bins));
  REQUIRE(rangesPtr->getNumberOfTuples() == (whole ? bins : rows));
  REQUIRE(rangesPtr->getNumberOfComponents() == (whole ? 2 : 2 * bins));
  REQUIRE(winnersPtr->getNumberOfTuples() == rows);
  REQUIRE(winnersPtr->getNumberOfComponents() == 2);
  if(modes)
  {
    REQUIRE(modalPtr != nullptr);
    REQUIRE(modalPtr->getNumberOfTuples() == rows);
  }
  else
  {
    REQUIRE_FALSE(data.containsData(output.createChildPath("Modal Bin Ranges")));
  }
  if(rows == 0)
  {
    return;
  }
  REQUIRE(id < rows);
  REQUIRE(row.edges.size() == bins + 1);
  for(usize i = 0; i < bins; ++i)
  {
    CAPTURE(i);
    const usize index = id * bins + i;
    CHECK((*countsPtr)[index] == row.counts[i]);
    for(usize j = 0; j < 2; ++j)
    {
      const float64 value = (*rangesPtr)[2 * index + j];
      const float64 expected = row.edges[i + j];
      CHECK((std::isnan(expected) ? std::isnan(value) : value == expected));
    }
  }
  const auto winner = std::ranges::max_element(row.counts);
  CHECK((*winnersPtr)[2 * id] == static_cast<uint64>(winner - row.counts.begin()));
  CHECK((*winnersPtr)[2 * id + 1] == *winner);
  if(modes)
  {
    CHECK(modalPtr->getList(static_cast<int32>(id)) == row.modes);
  }
}

// Each fixture gives a hand-binned oracle for both a positive feature and its independent whole-array projection.
template <class T>
void CheckFeature(unit_test::AlgorithmTestScope& scope, const std::vector<T>& values, const ExpectedRow& expected, BoundsType bounds = std::nullopt)
{
  const int32 bins = static_cast<int32>(expected.counts.size());
  DataStructure data;
  AddValues(data, "Values", values);
  AddValues(data, "Ids", std::vector<int32>(values.size(), 1));
  const FeatureFilterType filter;
  auto result = scope.executeFilter(filter, data, HistogramArgs(filter, bins, bounds));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  CheckRow(data, 2, 1, expected);
  CheckRow(data, 2, 0, {.counts = std::vector<uint64>(expected.counts.size()), .edges = bounds ? expected.edges : std::vector<float64>(expected.edges.size(), fixtures::k_Nan), .modes = {}});
  DataStructure projection;
  AddValues(projection, "Values", values);
  const ComputeArrayHistogramFilter whole;
  auto projected = scope.executeFilter(whole, projection, HistogramArgs(whole, bins, bounds));
  SIMPLNX_RESULT_REQUIRE_VALID(projected.result);
  CheckRow(projection, 1, 0, expected, true, true);
}

template <class T>
void RunSparseTypeOracle(unit_test::AlgorithmTestScope& scope)
{
  DataStructure data;
  AddValues<T>(data, "Values", {0, 1, 2, 3, 0, 1, 2, 3});
  AddValues<int32>(data, "Ids", {1, 1, 2, 2, 4, 4, -1, -1});
  const FeatureFilterType filter;
  for(const bool custom : {false, true})
  {
    const std::vector<float64> edges = {0, 1, 2, 3, 4};
    auto args = HistogramArgs(filter, 4, custom ? BoundsType{{0, 4}} : std::nullopt, false);
    if(custom)
    {
      args.insertOrAssign(FeatureFilterType::k_CreateNewDataGroup_Key, false);
      args.insertOrAssign(FeatureFilterType::k_DataGroupPath_Key, DataPath({"Custom"}));
      REQUIRE(DataGroup::Create(data, "Custom") != nullptr);
    }
    auto result = scope.executeFilter(filter, data, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    for(usize id = 0; id < 5; ++id)
    {
      const bool empty = id == 0 || id == 3;
      const float64 lo = id == 2 ? 2 : 0;
      const std::vector<float64> automatic = empty ? std::vector<float64>(5, fixtures::k_Nan) : std::vector<float64>{lo, lo + 0.25, lo + 0.5, lo + 0.75, lo + 1};
      std::vector<uint64> counts;
      if(empty)
      {
        counts.resize(4);
      }
      else if(!custom)
      {
        counts = {1, 0, 0, 1};
      }
      else if(id == 2)
      {
        counts = {0, 0, 1, 1};
      }
      else
      {
        counts = {1, 1, 0, 0};
      }
      CheckRow(data, 5, id, {.counts = counts, .edges = custom ? edges : automatic, .modes = {}}, false, false, custom ? "Custom" : "Histograms");
    }
  }
}
} // namespace

TEST_CASE("SimplnxCore::ComputeArrayHistogramByFeature: Native feature and whole-array projections", "[SimplnxCore][ComputeArrayHistogramByFeature]")
{
  using namespace fixtures;
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  CheckFeature<uint8>(scope, {k_Bytes.begin(), k_Bytes.end()}, {.counts = {2, 2}, .edges = {0, 127.5, 255}, .modes = {0, 127.5, 0, 127.5, 127.5, 255, 127.5, 255}});
  CheckFeature<uint8>(scope, {0, 255}, {.counts = {1, 1}, .edges = {0, 127.5, 255}, .modes = {0, 127.5, 127.5, 255}});
  CheckFeature<int8>(scope, {-128, 127}, {.counts = {1, 1}, .edges = {-128, -0.5, 127}, .modes = {-128, -0.5, -0.5, 127}});
  CheckFeature<uint16>(scope, {0, 65535}, {.counts = {1, 1}, .edges = {0, 32767.5, 65535}, .modes = {0, 32767.5, 32767.5, 65535}});
  CheckFeature<uint8>(scope, {k_CroppedBytes.begin(), k_CroppedBytes.end()}, {.counts = {1, 1}, .edges = {200, 225, 250}, .modes = {200, 225, 225, 250}}, {{200, 250}});
  std::vector<uint64> fine(1000);
  fine[900] = 1;
  std::vector<float64> hundredths(1001);
  for(usize i = 0; i < hundredths.size(); ++i)
  {
    hundredths[i] = static_cast<float64>(i) / 100;
  }
  CheckFeature<uint8>(scope, {k_FineBytes.begin(), k_FineBytes.end()}, {.counts = fine, .edges = hundredths, .modes = {9, 9.01}}, {{0, 10}});
  CheckFeature<float32>(scope, {k_NanFirst.begin(), k_NanFirst.end()}, {.counts = {1, 2}, .edges = {1, 2, 3}, .modes = {1, 2, 2, 3, 2, 3}});
  CheckFeature<float32>(scope, {k_NanSecond.begin(), k_NanSecond.end()}, {.counts = {1, 2}, .edges = {1, 2, 3}, .modes = {1, 2, 2, 3, 2, 3}});
  CheckFeature<float32>(scope, {k_Nan, k_Inf, -k_Inf}, {.counts = {0, 0}, .edges = {k_Nan, k_Nan, k_Nan}, .modes = {}});
  CheckFeature<float32>(scope, {k_Nan, k_Inf, -k_Inf}, {.counts = {0, 0}, .edges = {0, 1, 2}, .modes = {}}, {{0, 2}});
  CheckFeature<float32>(scope, {k_LargeFloats.begin(), k_LargeFloats.end()}, {.counts = {1, 2}, .edges = {0, 0x1p23, 0x1p24}, .modes = {0, 0x1p23, 0x1p23, 0x1p24, 0x1p23, 0x1p24}});
  CheckFeature<float32>(scope, {6, 6, k_Nan, k_Inf, -k_Inf}, {.counts = {0, 0, 0, 2}, .edges = {0, 2, 4, 6, 8}, .modes = {6, 8}}, {{0, 8}});
  CheckFeature<int32>(scope, {k_Fractional.begin(), k_Fractional.end()}, {.counts = {1, 2}, .edges = {-0.5, 1, 2.5}, .modes = {-0.5, 1, 1, 2.5, 1, 2.5}}, {{-0.5, 2.5}});
  CheckFeature<int32>(scope, {-1, -1, 0, 1, 2, 2}, {.counts = {1, 1}, .edges = {0, 1, 2}, .modes = {}}, {{0, 2}});
  CheckFeature<int32>(scope, {0, 5, 5, 7}, {.counts = {1, 0, 2, 1}, .edges = {0, 2, 4, 6, 8}, .modes = {4, 6}}, {{0, 8}});
  CheckFeature<int32>(scope, {0, 7, 7, 5}, {.counts = {1, 0, 1, 2}, .edges = {0, 2, 4, 6, 8}, .modes = {6, 8}}, {{0, 8}});
  CheckFeature<int32>(scope, {2, 1, 2, 1}, {.counts = {2, 2}, .edges = {0, 2, 4}, .modes = {0, 2, 2, 4}}, {{0, 4}});
  CheckFeature<float64>(scope, {k_Tenths.begin(), k_Tenths.end()},
                        {.counts = {k_TenthCounts.begin(), k_TenthCounts.end()}, .edges = {0, 0.1, 0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8, 0.9, 1}, .modes = {k_TenthModes.begin(), k_TenthModes.end()}},
                        {{0, 1}});
  CheckFeature<float64>(scope, {k_Repeated.begin(), k_Repeated.end()}, {.counts = {2, 0, 1, 1}, .edges = {k_RepeatedEdges.begin(), k_RepeatedEdges.end()}, .modes = {0, 0}});
  CheckFeature<float64>(scope, {k_Unit, 2 * k_Unit, 2 * k_Unit}, {.counts = {1, 2}, .edges = {0, 2 * k_Unit, 3 * k_Unit}, .modes = {2 * k_Unit, 3 * k_Unit}}, {{0, 3 * k_Unit}});
  CheckFeature<uint64>(scope, {k_Adjacent.begin(), k_Adjacent.end()}, {.counts = {1, 1, 2}, .edges = {k_AdjacentEdges.begin(), k_AdjacentEdges.end()}, .modes = std::vector<float64>(8, 0x1p64)});
  CheckFeature<uint64>(scope, {0, k_Max / 2, k_Max / 2 + 1, k_Max}, {.counts = {2, 2}, .edges = {0, 0x1p63, 0x1p64}, .modes = {0, 0x1p63, 0, 0x1p63, 0x1p63, 0x1p64, 0x1p63, 0x1p64}}, {{0, 0x1p64}});
  std::vector<float64> rounded(17);
  // 17i/16 rounds to i through the even tie at i=8, then to i+1.
  for(usize i = 0; i < rounded.size(); ++i)
  {
    rounded[i] = static_cast<float64>(k_Base + i + (i > 8 ? 1 : 0));
  }
  CheckFeature<uint64>(scope, {k_Rounded.begin(), k_Rounded.end()},
                       {.counts = {1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}, .edges = rounded, .modes = {rounded[0], rounded[1], rounded[1], rounded[2], rounded[15], rounded[16]}});
  for(bool custom : {false, true})
  {
    std::vector<float64> edges(26);
    std::iota(edges.begin(), edges.end(), 0.0);
    std::vector<uint64> counts(25);
    counts[0] = 1;
    counts[7] = 2;
    counts[24] = custom ? 0 : 1;
    CheckFeature<float64>(scope, {k_Sevens.begin(), k_Sevens.end()}, {.counts = counts, .edges = edges, .modes = {7, 8}}, custom ? BoundsType{{0, 25}} : std::nullopt);
    CheckFeature<float64>(
        scope, {k_Overflow.begin(), k_Overflow.end()},
        {.counts = {1, 0, 2, custom ? 0ULL : 1ULL}, .edges = {k_Low, 0x1.ffffffffffffap+1021, k_OverflowMode[0], k_OverflowMode[1], k_High}, .modes = {k_OverflowMode.begin(), k_OverflowMode.end()}},
        custom ? BoundsType{{k_Low, k_High}} : std::nullopt);
  }
}

TEST_CASE("SimplnxCore::ComputeArrayHistogramByFeature: Masked vector tuples and sparse rows", "[SimplnxCore][ComputeArrayHistogramByFeature]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const bool bytes = GENERATE(true, false);
  const bool crossing = GENERATE(true, false);
  const bool modes = GENERATE(true, false);
  CAPTURE(scenario, bytes, crossing, modes);
  unit_test::AlgorithmTestScope scope(scenario);
  const usize components = crossing ? 3 : 2;
  const usize offset = crossing ? 65535 / 3 : 2;
  const usize size = offset + 3;
  std::vector<int32> ids(size, 0);
  ids[1] = -1;
  ids[offset] = 1;
  ids[offset + 1] = 1;
  ids.back() = 4;
  std::vector<float32> values(size * components, 99);
  // In the three-component case, tuple 21845 straddles scalar offset 65536.
  values[offset * components] = 0;
  values[offset * components + 1] = 1;
  values[(offset + 1) * components] = 2;
  values[(offset + 1) * components + 1] = 3;
  if(crossing)
  {
    values[offset * components + 2] = fixtures::k_Nan;
    values[(offset + 1) * components + 2] = fixtures::k_Inf;
  }
  DataStructure data;
  AddValues(data, "Values", values, components);
  AddValues(data, "Ids", ids);
  if(bytes)
  {
    AddValues(data, "Mask", std::vector<uint8>(size, 255))->setValue(size - 1, 0);
  }
  else
  {
    AddValues(data, "Mask", std::vector<bool>(size, true))->setValue(size - 1, false);
  }
  const FeatureFilterType filter;
  auto args = HistogramArgs(filter, 2, std::nullopt, modes);
  args.insertOrAssign(FeatureFilterType::k_UseMask_Key, true);
  args.insertOrAssign(FeatureFilterType::k_MaskArrayPath_Key, DataPath({"Mask"}));
  auto result = scope.executeFilter(filter, data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  CheckRow(data, 5, 1, {.counts = {2, 2}, .edges = {0, 1.5, 3}, .modes = {0, 1.5, 0, 1.5, 1.5, 3, 1.5, 3}}, modes);
  for(usize id : {0, 2, 3, 4})
  {
    CheckRow(data, 5, id, {.counts = {0, 0}, .edges = std::vector<float64>(3, fixtures::k_Nan), .modes = {}}, modes);
  }
  unit_test::CheckArraysInheritTupleDims(data);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogramByFeature: Different feature domains and constant data", "[SimplnxCore][ComputeArrayHistogramByFeature]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const bool modes = GENERATE(true, false);
  CAPTURE(scenario, modes);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure data;
  AddValues<float32>(data, "Values", {-3, 0x1p25F, -1, 0x1p26F, -2, 0x1p25F, 0x1p26F});
  AddValues<int32>(data, "Ids", {1, 2, 1, 3, 1, 2, 3});
  const FeatureFilterType filter;
  auto result = scope.executeFilter(filter, data, HistogramArgs(filter, 2, std::nullopt, modes));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  CheckRow(data, 4, 1, {.counts = {1, 2}, .edges = {-3, -2, -1}, .modes = {-3, -2, -2, -1, -2, -1}}, modes);
  CheckRow(data, 4, 2, {.counts = {2, 0}, .edges = {0x1p25, 0x1p25, 0x1p25}, .modes = {0x1p25, 0x1p25}}, modes);
  CheckRow(data, 4, 3, {.counts = {2, 0}, .edges = {0x1p26, 0x1p26, 0x1p26}, .modes = {0x1p26, 0x1p26}}, modes);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogramByFeature: Every tied value retains its pair across sorted runs", "[SimplnxCore][ComputeArrayHistogramByFeature]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  std::vector<int32> values(65539);
  std::iota(values.begin(), values.end(), 0);
  std::ranges::reverse(values);
  std::vector<float64> pairs(values.size() * 2, 0);
  for(usize i = 1; i < pairs.size(); i += 2)
  {
    pairs[i] = 65539;
  }
  CheckFeature<int32>(scope, values, {.counts = {65539}, .edges = {0, 65539}, .modes = pairs}, {{0, 65539}});
}

TEST_CASE("SimplnxCore::ComputeArrayHistogramByFeature: Zero and negative FeatureIds", "[SimplnxCore][ComputeArrayHistogramByFeature]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  const FeatureFilterType filter;
  for(const auto& ids : std::vector<std::vector<int32>>{{}, {-1, -2, -3}, {0, -1}})
  {
    DataStructure data;
    AddValues(data, "Ids", ids);
    AddValues(data, "Values", std::vector<int32>(ids.size(), 1));
    auto result = scope.executeFilter(filter, data, HistogramArgs(filter, 2, {{0, 4}}));
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    CheckRow(data, ids.size() == 2 ? 1 : 0, 0, {.counts = {0, 0}, .edges = {0, 2, 4}, .modes = {}});
  }
}

TEST_CASE("SimplnxCore::ComputeArrayHistogramByFeature: Rejects unrepresentable row count before resizing", "[SimplnxCore][ComputeArrayHistogramByFeature]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure data;
  AddValues<int32>(data, "Ids", {std::numeric_limits<int32>::max()});
  AddValues<int32>(data, "Values", {0});
  const FeatureFilterType filter;
  auto result = scope.executeFilter(filter, data, HistogramArgs(filter, 2, std::nullopt));
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().front().code == -23815);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogramByFeature: Preflight checks active limits and distinct output paths", "[SimplnxCore][ComputeArrayHistogramByFeature]")
{
  DataStructure data;
  AddValues<int32>(data, "Ids", {1});
  AddValues<int32>(data, "Values", {0});
  const FeatureFilterType filter;
  for(const auto maximum : {6.0, 7.0})
  {
    auto result = filter.preflight(data, HistogramArgs(filter, 2, {{7, maximum}}));
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    CHECK(result.output_actions.errors().front().code == -23814);
  }
  auto args = HistogramArgs(filter, 2, {{0, 8}});
  args.insertOrAssign(FeatureFilterType::k_HistoBinRangeName_Key, std::string("Bin Counts"));
  auto result = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  CHECK(result.output_actions.errors().front().code == -23816);

  args.insertOrAssign(FeatureFilterType::k_HistoBinRangeName_Key, std::string("Bin Ranges"));
  args.insertOrAssign(FeatureFilterType::k_HistoModalBinRangesName_Key, std::string("Invalid/Name"));
  result = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  CHECK(result.output_actions.errors().front().code == filter_parameter::constants::k_ValidateInvalidDataObjectName);

  args.insertOrAssign(FeatureFilterType::k_HistoModalBinRangesName_Key, std::string("Bin Counts"));
  result = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  CHECK(result.output_actions.errors().front().code == -23816);

  args.insertOrAssign(FeatureFilterType::k_CalculateModalBinRanges_Key, false);
  result = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogramByFeature: Reports out-of-range counts per input array", "[SimplnxCore][ComputeArrayHistogramByFeature]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure;
  const auto createArray = [&](const std::string& name, const std::vector<int32>& values) {
    auto* arrayPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, name, {values.size()}, {1});
    REQUIRE(arrayPtr != nullptr);
    FillArray(*arrayPtr, values);
    return DataPath({name});
  };
  const DataPath featureIds = createArray("FeatureIds", {1, 1, 1});
  const MultiArraySelectionParameter::ValueType inputs = {createArray("First", {0, 2, 3}), createArray("Second", {0, 1, 2}), createArray("Third", {0, 1, 1})};

  ComputeArrayHistogramByFeatureFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeArrayHistogramByFeatureFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(featureIds));
  args.insertOrAssign(ComputeArrayHistogramByFeatureFilter::k_SelectedArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(inputs));
  args.insertOrAssign(ComputeArrayHistogramByFeatureFilter::k_NewDataGroupPath_Key, std::make_any<DataPath>(DataPath({"Histograms"})));
  args.insertOrAssign(ComputeArrayHistogramByFeatureFilter::k_UserDefinedRange_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayHistogramByFeatureFilter::k_MinRange_Key, std::make_any<float64>(0.0));
  args.insertOrAssign(ComputeArrayHistogramByFeatureFilter::k_MaxRange_Key, std::make_any<float64>(2.0));
  args.insertOrAssign(ComputeArrayHistogramByFeatureFilter::k_NumberOfBins_Key, std::make_any<int32>(2));

  args.insertOrAssign(FeatureFilterType::k_CalculateModalBinRanges_Key, true);
  std::vector<std::string> overflowMessages;
  const IFilter::MessageHandler handler{[&](const IFilter::Message& message) {
    if(message.type == IFilter::Message::Type::Info && message.message.find("not categorized into bin") != std::string::npos)
    {
      overflowMessages.push_back(message.message);
    }
  }};
  const auto result = scope.executeFilter(filter, dataStructure, args, nullptr, handler);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  CheckRow(dataStructure, 2, 1, {.counts = {1, 0}, .edges = {0, 1, 2}, .modes = {0, 1}}, true, false, "Histograms", "First");
  CheckRow(dataStructure, 2, 1, {.counts = {1, 1}, .edges = {0, 1, 2}, .modes = {0, 1, 1, 2}}, true, false, "Histograms", "Second");
  CheckRow(dataStructure, 2, 1, {.counts = {1, 2}, .edges = {0, 1, 2}, .modes = {1, 2}}, true, false, "Histograms", "Third");
  for(const auto* namePtr : {"First", "Second", "Third"})
  {
    CheckRow(dataStructure, 2, 0, {.counts = {0, 0}, .edges = {0, 1, 2}, .modes = {}}, true, false, "Histograms", namePtr);
  }
  REQUIRE(overflowMessages.size() == 2);
  CHECK_THAT(overflowMessages[0], Catch::Matchers::StartsWith("2 ") && Catch::Matchers::EndsWith(" First"));
  CHECK_THAT(overflowMessages[1], Catch::Matchers::StartsWith("1 ") && Catch::Matchers::EndsWith(" Second"));
}

TEST_CASE("SimplnxCore::ComputeArrayHistogramByFeature: Rejects invalid output shapes before execution", "[SimplnxCore][ComputeArrayHistogramByFeature]")
{

  DataStructure dataStructure;
  auto* dataGroupPtr = DataGroup::Create(dataStructure, "Input");
  REQUIRE(dataGroupPtr != nullptr);
  auto* inputPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Values", {4}, {1}, dataGroupPtr->getId());
  auto* featureIdsPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "FeatureIds", {3}, {1}, dataGroupPtr->getId());
  auto* maskPtr = BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, "Mask", {3}, {1}, dataGroupPtr->getId());
  REQUIRE(inputPtr != nullptr);
  REQUIRE(featureIdsPtr != nullptr);
  REQUIRE(maskPtr != nullptr);

  ComputeArrayHistogramByFeatureFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeArrayHistogramByFeatureFilter::k_SelectedArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>({DataPath({"Input", "Values"})}));
  args.insertOrAssign(ComputeArrayHistogramByFeatureFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Input", "FeatureIds"})));
  args.insertOrAssign(ComputeArrayHistogramByFeatureFilter::k_NewDataGroupPath_Key, std::make_any<DataPath>(DataPath({"Histograms"})));

  SECTION("Number of bins must be positive")
  {
    args.insertOrAssign(FeatureFilterType::k_CellFeatureIdsArrayPath_Key, DataPath({"Input", "Values"}));
    args.insertOrAssign(ComputeArrayHistogramByFeatureFilter::k_NumberOfBins_Key, std::make_any<int32>(0));
    const auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors().size() == 1);
    CHECK(preflightResult.output_actions.errors().front().code == k_NumberBelowLowerBound);
  }

  SECTION("FeatureIds and selected input must have compatible tuple counts")
  {
    const auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  }

  SECTION("Mask and selected input must have compatible tuple counts")
  {
    args.insertOrAssign(ComputeArrayHistogramByFeatureFilter::k_UseMask_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayHistogramByFeatureFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Input", "Mask"})));
    auto* matchingFeatureIdsPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "MatchingFeatureIds", {4}, {1}, dataGroupPtr->getId());
    REQUIRE(matchingFeatureIdsPtr != nullptr);
    args.insertOrAssign(ComputeArrayHistogramByFeatureFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Input", "MatchingFeatureIds"})));
    const auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  }
}

TEST_CASE("SimplnxCore::ComputeArrayHistogramByFeature: Rejects Boolean input arrays", "[SimplnxCore][ComputeArrayHistogramByFeature]")
{
  const bool modalRanges = GENERATE(false, true);
  CAPTURE(modalRanges);
  DataStructure dataStructure;
  const auto* groupPtr = DataGroup::Create(dataStructure, "Input");
  REQUIRE(groupPtr != nullptr);
  const DataPath arrayPath({"Input", "Values"});
  const DataPath featureIdsPath({"Input", "FeatureIds"});
  REQUIRE(BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, "Values", {2}, {1}, groupPtr->getId()) != nullptr);
  REQUIRE(Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "FeatureIds", {2}, {1}, groupPtr->getId()) != nullptr);

  const ComputeArrayHistogramByFeatureFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeArrayHistogramByFeatureFilter::k_SelectedArrayPaths_Key, MultiArraySelectionParameter::ValueType{arrayPath});
  args.insertOrAssign(ComputeArrayHistogramByFeatureFilter::k_CellFeatureIdsArrayPath_Key, featureIdsPath);
  args.insertOrAssign(ComputeArrayHistogramByFeatureFilter::k_NewDataGroupPath_Key, DataPath({"Histograms"}));
  args.insertOrAssign(ComputeArrayHistogramByFeatureFilter::k_CalculateModalBinRanges_Key, modalRanges);
  const auto result = filter.preflight(dataStructure, args);

  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  const auto& error = result.output_actions.errors().front();
  CHECK(error.code == filter_parameter::constants::k_ValidateAllowedTypeError);
  CHECK(error.message.find(arrayPath.toString()) != std::string::npos);
  CHECK(error.message.find("has element type 'boolean'") != std::string::npos);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogramByFeature: Numeric-type sparse full and custom range parity", "[SimplnxCore][ComputeArrayHistogramByFeature]")
{

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  RunSparseTypeOracle<int8>(scope);
  RunSparseTypeOracle<uint8>(scope);
  RunSparseTypeOracle<int16>(scope);
  RunSparseTypeOracle<uint16>(scope);
  RunSparseTypeOracle<int32>(scope);
  RunSparseTypeOracle<uint32>(scope);
  RunSparseTypeOracle<int64>(scope);
  RunSparseTypeOracle<uint64>(scope);
  RunSparseTypeOracle<float32>(scope);
  RunSparseTypeOracle<float64>(scope);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogramByFeature: entry cancellation preserves facade outputs", "[SimplnxCore][ComputeArrayHistogramByFeature]")
{
  DataStructure dataStructure;
  auto* inputGroupPtr = DataGroup::Create(dataStructure, "Input");
  auto* outputGroupPtr = DataGroup::Create(dataStructure, "Output");
  REQUIRE(inputGroupPtr != nullptr);
  REQUIRE(outputGroupPtr != nullptr);
  auto* valuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Values", {1}, {1}, inputGroupPtr->getId());
  auto* idsPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "FeatureIds", {1}, {1}, inputGroupPtr->getId());
  auto* rangesPtr = Float64ArrayType::CreateWithStore<DataStore<float64>>(dataStructure, "Ranges", {1}, {4}, outputGroupPtr->getId());
  auto* countsPtr = UInt64ArrayType::CreateWithStore<DataStore<uint64>>(dataStructure, "Counts", {1}, {2}, outputGroupPtr->getId());
  auto* mostPtr = UInt64ArrayType::CreateWithStore<DataStore<uint64>>(dataStructure, "Most", {1}, {2}, outputGroupPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  REQUIRE(idsPtr != nullptr);
  REQUIRE(rangesPtr != nullptr);
  REQUIRE(countsPtr != nullptr);
  REQUIRE(mostPtr != nullptr);
  rangesPtr->fill(11);
  countsPtr->fill(12);
  mostPtr->fill(13);
  std::atomic_bool shouldCancel = true;
  ComputeArrayHistogramByFeatureInputValues inputValues;
  inputValues.number_of_bins = 2;
  inputValues.selected_array_paths = {DataPath({"Input", "Values"})};
  inputValues.feature_ids_array_path = DataPath({"Input", "FeatureIds"});
  inputValues.created_bin_range_data_paths = {DataPath({"Output", "Ranges"})};
  inputValues.created_histogram_counts_data_paths = {DataPath({"Output", "Counts"})};
  inputValues.created_bin_most_populated_data_paths = {DataPath({"Output", "Most"})};
  const auto executeResult = ComputeArrayHistogramByFeature(dataStructure, {}, shouldCancel, &inputValues)();
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult);
  std::array<float64, 4> rangeValues = {};
  std::array<uint64, 2> countValues = {};
  std::array<uint64, 2> mostValues = {};
  auto rangesReadResult = rangesPtr->getDataStoreRef().copyIntoBuffer(0, nonstd::span<float64>(rangeValues.data(), rangeValues.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(rangesReadResult);
  auto countsReadResult = countsPtr->getDataStoreRef().copyIntoBuffer(0, nonstd::span<uint64>(countValues.data(), countValues.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(countsReadResult);
  auto mostReadResult = mostPtr->getDataStoreRef().copyIntoBuffer(0, nonstd::span<uint64>(mostValues.data(), mostValues.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(mostReadResult);
  REQUIRE(rangeValues == std::array<float64, 4>{11, 11, 11, 11});
  REQUIRE(countValues == std::array<uint64, 2>{12, 12});
  REQUIRE(mostValues == std::array<uint64, 2>{13, 13});
}

TEST_CASE("SimplnxCore::ComputeArrayHistogramByFeature: Scanline propagates bulk store failures", "[SimplnxCore][ComputeArrayHistogramByFeature]")
{

  const auto scanlineScenario = SelectScanlineInMemoryScenario();
  if(!scanlineScenario.has_value())
  {
    SUCCEED("The scanline transfer contract is omitted by the InCoreOnly selection.");
    return;
  }
  constexpr int32 k_ReadError = -923801;
  constexpr int32 k_WriteError = -923802;

  SECTION("input bulk read")
  {
    DataStructure dataStructure;
    auto* inputGroupPtr = DataGroup::Create(dataStructure, "Input");
    auto* outputGroupPtr = DataGroup::Create(dataStructure, "Output");
    REQUIRE(inputGroupPtr != nullptr);
    REQUIRE(outputGroupPtr != nullptr);
    auto inputStore = std::make_shared<FailingReadDataStore<int32>>(ShapeType{4}, ShapeType{1}, std::optional<int32>{1}, k_ReadError);
    auto featureStore = std::make_shared<DataStore<int32>>(ShapeType{4}, ShapeType{1}, std::optional<int32>{0});
    auto* valuesPtr = Int32ArrayType::Create(dataStructure, "Values", inputStore, inputGroupPtr->getId());
    auto* idsPtr = Int32ArrayType::Create(dataStructure, "FeatureIds", featureStore, inputGroupPtr->getId());
    auto* rangesPtr = Float64ArrayType::CreateWithStore<DataStore<float64>>(dataStructure, "Ranges", {1}, {4}, outputGroupPtr->getId());
    auto* countsPtr = UInt64ArrayType::CreateWithStore<DataStore<uint64>>(dataStructure, "Counts", {1}, {2}, outputGroupPtr->getId());
    auto* mostPtr = UInt64ArrayType::CreateWithStore<DataStore<uint64>>(dataStructure, "Most", {1}, {2}, outputGroupPtr->getId());
    REQUIRE(valuesPtr != nullptr);
    REQUIRE(idsPtr != nullptr);
    REQUIRE(rangesPtr != nullptr);
    REQUIRE(countsPtr != nullptr);
    REQUIRE(mostPtr != nullptr);

    ComputeArrayHistogramByFeatureInputValues inputValues;
    inputValues.user_defined_range = true;
    inputValues.number_of_bins = 2;
    inputValues.min_range = 0.0;
    inputValues.max_range = 2.0;
    inputValues.selected_array_paths = {DataPath({"Input", "Values"})};
    inputValues.feature_ids_array_path = DataPath({"Input", "FeatureIds"});
    inputValues.created_bin_range_data_paths = {DataPath({"Output", "Ranges"})};
    inputValues.created_histogram_counts_data_paths = {DataPath({"Output", "Counts"})};
    inputValues.created_bin_most_populated_data_paths = {DataPath({"Output", "Most"})};
    const std::atomic_bool shouldCancel = false;
    unit_test::AlgorithmTestScope scope(*scanlineScenario);
    const auto executeResult = scope.execute([&] { return ComputeArrayHistogramByFeature(dataStructure, {}, shouldCancel, &inputValues)(); });
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult);
    REQUIRE(executeResult.errors().front().code == k_ReadError);
  }

  SECTION("numeric output bulk write")
  {
    DataStructure dataStructure;
    auto* inputGroupPtr = DataGroup::Create(dataStructure, "Input");
    auto* outputGroupPtr = DataGroup::Create(dataStructure, "Output");
    REQUIRE(inputGroupPtr != nullptr);
    REQUIRE(outputGroupPtr != nullptr);
    auto inputStore = std::make_shared<DataStore<int32>>(ShapeType{4}, ShapeType{1}, std::optional<int32>{1});
    auto featureStore = std::make_shared<DataStore<int32>>(ShapeType{4}, ShapeType{1}, std::optional<int32>{0});
    auto countStore = std::make_shared<FailingWriteDataStore<uint64>>(ShapeType{1}, ShapeType{2}, std::optional<uint64>{0}, k_WriteError);
    auto* valuesPtr = Int32ArrayType::Create(dataStructure, "Values", inputStore, inputGroupPtr->getId());
    auto* idsPtr = Int32ArrayType::Create(dataStructure, "FeatureIds", featureStore, inputGroupPtr->getId());
    auto* rangesPtr = Float64ArrayType::CreateWithStore<DataStore<float64>>(dataStructure, "Ranges", {1}, {4}, outputGroupPtr->getId());
    auto* countsPtr = UInt64ArrayType::Create(dataStructure, "Counts", countStore, outputGroupPtr->getId());
    auto* mostPtr = UInt64ArrayType::CreateWithStore<DataStore<uint64>>(dataStructure, "Most", {1}, {2}, outputGroupPtr->getId());
    REQUIRE(valuesPtr != nullptr);
    REQUIRE(idsPtr != nullptr);
    REQUIRE(rangesPtr != nullptr);
    REQUIRE(countsPtr != nullptr);
    REQUIRE(mostPtr != nullptr);

    ComputeArrayHistogramByFeatureInputValues inputValues;
    inputValues.user_defined_range = true;
    inputValues.number_of_bins = 2;
    inputValues.min_range = 0.0;
    inputValues.max_range = 2.0;
    inputValues.selected_array_paths = {DataPath({"Input", "Values"})};
    inputValues.feature_ids_array_path = DataPath({"Input", "FeatureIds"});
    inputValues.created_bin_range_data_paths = {DataPath({"Output", "Ranges"})};
    inputValues.created_histogram_counts_data_paths = {DataPath({"Output", "Counts"})};
    inputValues.created_bin_most_populated_data_paths = {DataPath({"Output", "Most"})};
    const std::atomic_bool shouldCancel = false;
    unit_test::AlgorithmTestScope scope(*scanlineScenario);
    const auto executeResult = scope.execute([&] { return ComputeArrayHistogramByFeature(dataStructure, {}, shouldCancel, &inputValues)(); });
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult);
    REQUIRE(executeResult.errors().front().code == k_WriteError);
  }
}

TEST_CASE("SimplnxCore::ComputeArrayHistogramByFeature: mid-scan cancellation preserves unwritten outputs", "[SimplnxCore][ComputeArrayHistogramByFeature]")
{

  const auto scanlineScenario = SelectScanlineInMemoryScenario();
  if(!scanlineScenario.has_value())
  {
    SUCCEED("The scanline transfer contract is omitted by the InCoreOnly selection.");
    return;
  }
  constexpr usize k_TupleCount = 65537;
  std::atomic_bool shouldCancel = false;
  DataStructure dataStructure;
  auto* inputGroupPtr = DataGroup::Create(dataStructure, "Input");
  auto* outputGroupPtr = DataGroup::Create(dataStructure, "Output");
  REQUIRE(inputGroupPtr != nullptr);
  REQUIRE(outputGroupPtr != nullptr);
  auto inputStore = std::make_shared<CancelAfterReadDataStore<int32>>(ShapeType{k_TupleCount}, ShapeType{1}, std::optional<int32>{1}, shouldCancel);
  auto featureStore = std::make_shared<DataStore<int32>>(ShapeType{k_TupleCount}, ShapeType{1}, std::optional<int32>{0});
  auto* valuesPtr = Int32ArrayType::Create(dataStructure, "Values", inputStore, inputGroupPtr->getId());
  auto* idsPtr = Int32ArrayType::Create(dataStructure, "FeatureIds", featureStore, inputGroupPtr->getId());
  auto* rangesPtr = Float64ArrayType::CreateWithStore<DataStore<float64>>(dataStructure, "Ranges", {1}, {4}, outputGroupPtr->getId());
  auto* countsPtr = UInt64ArrayType::CreateWithStore<DataStore<uint64>>(dataStructure, "Counts", {1}, {2}, outputGroupPtr->getId());
  auto* mostPtr = UInt64ArrayType::CreateWithStore<DataStore<uint64>>(dataStructure, "Most", {1}, {2}, outputGroupPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  REQUIRE(idsPtr != nullptr);
  REQUIRE(rangesPtr != nullptr);
  REQUIRE(countsPtr != nullptr);
  REQUIRE(mostPtr != nullptr);
  rangesPtr->fill(21);
  countsPtr->fill(22);
  mostPtr->fill(23);

  ComputeArrayHistogramByFeatureInputValues inputValues;
  inputValues.user_defined_range = true;
  inputValues.number_of_bins = 2;
  inputValues.min_range = 0.0;
  inputValues.max_range = 2.0;
  inputValues.selected_array_paths = {DataPath({"Input", "Values"})};
  inputValues.feature_ids_array_path = DataPath({"Input", "FeatureIds"});
  inputValues.created_bin_range_data_paths = {DataPath({"Output", "Ranges"})};
  inputValues.created_histogram_counts_data_paths = {DataPath({"Output", "Counts"})};
  inputValues.created_bin_most_populated_data_paths = {DataPath({"Output", "Most"})};
  unit_test::AlgorithmTestScope scope(*scanlineScenario);
  const auto executeResult = scope.execute([&] { return ComputeArrayHistogramByFeature(dataStructure, {}, shouldCancel, &inputValues)(); });
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult);
  REQUIRE(shouldCancel.load());
  std::array<float64, 4> rangeValues = {};
  std::array<uint64, 2> countValues = {};
  std::array<uint64, 2> mostValues = {};
  auto rangesReadResult = rangesPtr->getDataStoreRef().copyIntoBuffer(0, nonstd::span<float64>(rangeValues.data(), rangeValues.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(rangesReadResult);
  auto countsReadResult = countsPtr->getDataStoreRef().copyIntoBuffer(0, nonstd::span<uint64>(countValues.data(), countValues.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(countsReadResult);
  auto mostReadResult = mostPtr->getDataStoreRef().copyIntoBuffer(0, nonstd::span<uint64>(mostValues.data(), mostValues.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(mostReadResult);
  REQUIRE(rangeValues == std::array<float64, 4>{21, 21, 21, 21});
  REQUIRE(countValues == std::array<uint64, 2>{22, 22});
  REQUIRE(mostValues == std::array<uint64, 2>{23, 23});
}

TEST_CASE("SimplnxCore::ComputeArrayHistogramByFeature: Limited working memory across uneven runs", "[SimplnxCore][ComputeArrayHistogramByFeature]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const bool enough = GENERATE(false, true);
  CAPTURE(scenario, enough);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure data;
  AddValues<int32>(data, "Values", {1, 0, 0, 1, 0});
  AddValues<int32>(data, "Ids", {1, 1, 1, 1, 1});
  const FeatureFilterType filter;
  auto& manager = CacheMemoryBudgetManager::Instance();
  const uint64 original = manager.budgetBytes();
  const auto restore = MakeScopeGuard([&]() noexcept { manager.setBudgetBytes(original); });
  // 64 KiB fixed, two bins (48 bytes), three wide edges plus native cuts
  // (42), two one-record cursors (16), one mode and copy (32).
  constexpr uint64 k_Minimum = 65536 + 48 + 42 + 16 + 32;
  manager.setBudgetBytes(4 * (enough ? k_Minimum : k_Minimum - 1));
  auto result = scope.executeFilter(filter, data, HistogramArgs(filter, 2, std::nullopt));
  CHECK(manager.reservedWorkingMemoryBytes() == 0);
  if(enough)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    CheckRow(data, 2, 1, {.counts = {3, 2}, .edges = {0, 0.5, 1}, .modes = {0, 0.5}});
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
    REQUIRE(result.result.errors().front().code == -23821);
  }
}

TEST_CASE("SimplnxCore::ComputeArrayHistogramByFeature: Load a version one pipeline node", "[SimplnxCore][ComputeArrayHistogramByFeature]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  // The original filter used these UUID and parameter keys. Omitted names take their saved defaults.
  const auto node = PipelineFilter::FromJson(nlohmann::json::parse(R"json({
    "filter":{"name":"ComputeArrayHistogramByFeatureFilter","uuid":"79b51978-bb85-4a6b-ad7a-8f771ad88506"},
    "args":{"parameters_version":1,"number_of_bins":2,"selected_array_paths":["Values"],
      "cell_feature_ids_array_path":"Ids","new_data_group_path":"Histograms","calculate_modal_bin_ranges":true}
  })json"));
  SIMPLNX_RESULT_REQUIRE_VALID(node);
  REQUIRE(node.value()->getFilter() != nullptr);
  DataStructure data;
  AddValues<uint8>(data, "Values", {0, 255});
  AddValues<int32>(data, "Ids", {1, 1});
  auto result = scope.executeFilter(*node.value()->getFilter(), data, node.value()->getArguments());
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  CheckRow(data, 2, 1, {.counts = {1, 1}, .edges = {0, 127.5, 255}, .modes = {0, 127.5, 127.5, 255}});
}

TEST_CASE("SimplnxCore::ComputeArrayHistogramByFeature: A larger grant cannot displace tied modes", "[SimplnxCore][ComputeArrayHistogramByFeature]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const uint64 workingBytes = GENERATE(65755, 65756);
  CAPTURE(scenario, workingBytes);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure data;
  AddValues<int32>(data, "Values", {0, 1, 2});
  AddValues<int32>(data, "Ids", {1, 1, 1});
  const FeatureFilterType filter;
  auto& manager = CacheMemoryBudgetManager::Instance();
  const uint64 original = manager.budgetBytes();
  const auto restore = MakeScopeGuard([&]() noexcept { manager.setBudgetBytes(original); });
  manager.setBudgetBytes(4 * workingBytes);
  auto result = scope.executeFilter(filter, data, HistogramArgs(filter, 2, std::nullopt));
  CHECK(manager.reservedWorkingMemoryBytes() == 0);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  CheckRow(data, 2, 1, {.counts = {1, 2}, .edges = {0, 1, 2}, .modes = {0, 1, 1, 2, 1, 2}});
}

TEST_CASE("SimplnxCore::ComputeArrayHistogramByFeature: Signed byte custom domain shared across rows", "[SimplnxCore][ComputeArrayHistogramByFeature]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const bool modes = GENERATE(false, true);
  CAPTURE(scenario, modes);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure data;
  AddValues<int8>(data, "Values", {-128, -1, 0, 126, 127});
  AddValues<int32>(data, "Ids", {1, 2, 1, 2, 2});
  const FeatureFilterType filter;
  auto result = scope.executeFilter(filter, data, HistogramArgs(filter, 256, {{-129, 127}}, modes));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  std::vector<float64> edges(257);
  std::iota(edges.begin(), edges.end(), -129.0);
  std::vector<uint64> first(256);
  std::vector<uint64> second(256);
  first[1] = 1;
  first[129] = 1;
  second[128] = 1;
  second[255] = 1;
  CheckRow(data, 3, 1, {.counts = first, .edges = edges, .modes = {-128, -127, 0, 1}}, modes);
  CheckRow(data, 3, 2, {.counts = second, .edges = edges, .modes = {-1, 0, 126, 127}}, modes);
}
