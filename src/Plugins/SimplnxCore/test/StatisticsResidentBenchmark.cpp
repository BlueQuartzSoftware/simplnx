#include "SimplnxCore/Filters/ComputeArrayStatisticsFilter.hpp"

#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"

#include <algorithm>
#include <bit>
#include <catch2/catch.hpp>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <string_view>
#include <vector>

#if defined(__APPLE__)
#include <sys/resource.h>
#endif

using namespace nx::core;

namespace
{
template <typename T>
void MeasureResidentStatistics(std::string_view request)
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 1);
  constexpr usize k_Count = 64000000;
  const bool order = request == "Order" || request == "MedianUnique";
  const bool median = order || request == "Median";
  const bool unique = order || request == "Unique";
  const bool mode = (request == "Order" && std::is_integral_v<T>) || request == "Mode";
  const bool masked = request == "Masked";
  const bool standardize = masked || request == "Standardize";

  DataStructure data;
  auto input = std::make_shared<DataStore<T>>(ShapeType{k_Count}, ShapeType{1}, std::nullopt);
  REQUIRE(DataArray<T>::Create(data, "Values", input) != nullptr);
  REQUIRE(input->getStoreType() == IDataStore::StoreType::InMemory);
  const auto values = input->createSpan();
  if(masked)
  {
    auto mask = std::make_shared<DataStore<uint8>>(ShapeType{k_Count}, ShapeType{1}, std::nullopt);
    REQUIRE(UInt8ArrayType::Create(data, "Mask", mask) != nullptr);
    const auto selection = mask->createSpan();
    for(usize i = 0; i < k_Count; ++i)
    {
      selection[i] = static_cast<uint8>(i % 4 != 0);
    }
  }

  // Xorshift32 supplies 16-bit integers and 24-bit binary fractions.
  // Insert two equally frequent peaks in the wide integer distribution.
  uint32 seed = 1924;
  uint64 fingerprint = 0;
  float64 sum = 0;
  float64 squares = 0;
  T low = std::numeric_limits<T>::max();
  T high = std::numeric_limits<T>::lowest();
  for(usize i = 0; i < k_Count; ++i)
  {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    auto& value = values[i];
    if constexpr(std::is_same_v<T, float32>)
    {
      value = static_cast<float32>(seed >> 8) / 256.0F;
    }
    else if constexpr(std::is_same_v<T, int32>)
    {
      value = i % 8 < 2 ? -1 - static_cast<int32>(i % 8) : static_cast<int32>(seed >> 16);
    }
    else
    {
      value = static_cast<uint16>(seed >> 16);
    }
    fingerprint = fingerprint * 31 + std::bit_cast<uint32>(static_cast<float32>(value));
    if(!masked || i % 4 != 0)
    {
      low = std::min(low, value);
      high = std::max(high, value);
      sum += value;
      squares += static_cast<float64>(value) * value;
    }
  }

  using FilterType = ComputeArrayStatisticsFilter;
  FilterType filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(FilterType::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Values"})));
  args.insertOrAssign(FilterType::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Statistics"})));
  args.insertOrAssign(FilterType::k_FindLength_Key, std::make_any<bool>(true));
  args.insertOrAssign(FilterType::k_FindMin_Key, std::make_any<bool>(true));
  args.insertOrAssign(FilterType::k_FindMax_Key, std::make_any<bool>(true));
  args.insertOrAssign(FilterType::k_FindMean_Key, std::make_any<bool>(true));
  args.insertOrAssign(FilterType::k_FindStdDeviation_Key, std::make_any<bool>(true));
  args.insertOrAssign(FilterType::k_FindSummation_Key, std::make_any<bool>(true));
  args.insertOrAssign(FilterType::k_FindMode_Key, std::make_any<bool>(mode));
  args.insertOrAssign(FilterType::k_FindMedian_Key, std::make_any<bool>(median));
  args.insertOrAssign(FilterType::k_FindUniqueValues_Key, std::make_any<bool>(unique));
  args.insertOrAssign(FilterType::k_StandardizeData_Key, std::make_any<bool>(standardize));
  args.insertOrAssign(FilterType::k_UseMask_Key, std::make_any<bool>(masked));
  args.insertOrAssign(FilterType::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Mask"})));

  ResetAlgorithmPathExecutionCounts();
  const auto start = std::chrono::steady_clock::now();
  auto result = filter.execute(data, args);
  const float64 seconds = std::chrono::duration<float64>(std::chrono::steady_clock::now() - start).count();
  uint64 peak = 0;
#if defined(__APPLE__)
  rusage usage{};
  REQUIRE(getrusage(RUSAGE_SELF, &usage) == 0);
  peak = usage.ru_maxrss;
#endif
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(GetAlgorithmPathExecutionCounts().in_core_on_in_memory_store > 0);
  auto scalar = [&]<typename U>(const std::string& name) {
    const auto* arrayPtr = data.getDataAs<DataArray<U>>(DataPath({"Statistics", name}));
    REQUIRE(arrayPtr != nullptr);
    REQUIRE(arrayPtr->getNumberOfTuples() == 1);
    REQUIRE(arrayPtr->getDataStoreRef().getStoreType() == IDataStore::StoreType::InMemory);
    return arrayPtr->getDataStoreRef().getValue(0);
  };
  const usize count = masked ? k_Count * 3 / 4 : k_Count;
  REQUIRE(scalar.template operator()<uint64>("Length") == count);
  REQUIRE(scalar.template operator()<T>("Minimum") == low);
  REQUIRE(scalar.template operator()<T>("Maximum") == high);
  const auto actualSum = scalar.template operator()<float32>("Summation");
  const auto mean = scalar.template operator()<float32>("Mean");
  const auto deviation = scalar.template operator()<float32>("StandardDeviation");
  REQUIRE(actualSum == Approx(sum).epsilon(1e-6));
  REQUIRE(mean == Approx(sum / count).epsilon(1e-6));
  REQUIRE(deviation == Approx(std::sqrt(squares / count - std::pow(sum / count, 2))).epsilon(1e-6));
  if(standardize)
  {
    const auto* outputPtr = data.getDataAs<Float32ArrayType>(DataPath({"Standardized"}));
    REQUIRE(outputPtr != nullptr);
    REQUIRE(outputPtr->getNumberOfTuples() == k_Count);
    REQUIRE(outputPtr->getDataStoreRef().getStoreType() == IDataStore::StoreType::InMemory);
    // A Float64 reference with a small tolerance accepts any correct rounding of the standardized value.
    const float64 referenceMean = sum / static_cast<float64>(count);
    const float64 referenceDeviation = std::sqrt(squares / static_cast<float64>(count) - referenceMean * referenceMean);
    for(usize i = 0; i < k_Count; ++i)
    {
      const bool unselected = masked && i % 4 == 0;
      const float64 expected = unselected ? 0.0 : (static_cast<float64>(values[i]) - referenceMean) / referenceDeviation;
      const float64 actual = (*outputPtr)[i];
      if(unselected ? actual != 0.0 : std::abs(actual - expected) > 1e-5 * std::max(1.0, std::abs(expected)))
      {
        FAIL("Incorrect standardized value at " << i);
      }
    }
  }
  if(median || unique || mode)
  {
    std::vector<T> sorted(values.begin(), values.end());
    std::sort(sorted.begin(), sorted.end());
    if(median)
    {
      REQUIRE(scalar.template operator()<float32>("Median") == 0.5F * (sorted[k_Count / 2 - 1] + sorted[k_Count / 2]));
    }
    if(mode)
    {
      const auto* modesPtr = data.getDataAs<NeighborList<T>>(DataPath({"Statistics", "Mode"}));
      REQUIRE(modesPtr != nullptr);
      usize best = 0;
      std::vector<T> modes;
      for(usize first = 0; first < sorted.size();)
      {
        usize end = first + 1;
        while(end < sorted.size() && sorted[end] == sorted[first])
        {
          ++end;
        }
        if(end - first > best)
        {
          modes.clear();
          best = end - first;
        }
        if(end - first == best)
        {
          modes.push_back(sorted[first]);
        }
        first = end;
      }
      REQUIRE(modesPtr->getList(0) == modes);
    }
    if(unique)
    {
      REQUIRE(scalar.template operator()<int32>("NumUniqueValues") == std::unique(sorted.begin(), sorted.end()) - sorted.begin());
    }
  }
  std::cout << std::setprecision(12) << "resident type=" << static_cast<std::string>(DataTypeToString(GetDataType<T>())) << " request=" << request << " seconds=" << seconds << " input=" << fingerprint
            << " sum=" << actualSum << " mean=" << mean << " deviation=" << deviation << " peak=" << peak << " budget=" << CacheMemoryBudgetManager::Instance().budgetBytes() << '\n';
}
} // namespace

TEMPLATE_TEST_CASE("SimplnxCore::StatisticsResidentBenchmark", "[.benchmark][SimplnxCore][StatisticsResidentBenchmark]", uint16, float32, int32)
{
  SECTION("Basic")
  {
    MeasureResidentStatistics<TestType>("Basic");
  }
  if constexpr(std::is_integral_v<TestType>)
  {
    SECTION("Mode")
    {
      MeasureResidentStatistics<TestType>("Mode");
    }
  }
  if constexpr(std::is_same_v<TestType, uint16>)
  {
    SECTION("MedianUnique")
    {
      MeasureResidentStatistics<TestType>("MedianUnique");
    }
  }
  if constexpr(!std::is_same_v<TestType, int32>)
  {
    SECTION("Median")
    {
      MeasureResidentStatistics<TestType>("Median");
    }
    SECTION("Unique")
    {
      MeasureResidentStatistics<TestType>("Unique");
    }
    SECTION("Order")
    {
      MeasureResidentStatistics<TestType>("Order");
    }
    SECTION("Standardize")
    {
      MeasureResidentStatistics<TestType>("Standardize");
    }
    SECTION("Masked")
    {
      MeasureResidentStatistics<TestType>("Masked");
    }
  }
}
