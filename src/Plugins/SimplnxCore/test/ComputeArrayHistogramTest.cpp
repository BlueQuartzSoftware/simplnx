#include "SimplnxCore/Filters/ComputeArrayHistogramFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/UnitTest/HistogramFixtures.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <catch2/catch.hpp>
#include <cmath>
#include <filesystem>
#include <limits>
#include <memory>
#include <nonstd/span.hpp>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using namespace nx::core;
namespace fs = std::filesystem;
namespace fixtures = nx::core::unit_test::histogram;

namespace
{
constexpr float64 k_MaxDifference = 0.0001;
constexpr StringLiteralType k_BinRangesName = "Ranges";
constexpr StringLiteralType k_BinCountsName = "Counts";
constexpr StringLiteralType k_Array0Name = "array0";
constexpr StringLiteralType k_Array1Name = "array1";
constexpr StringLiteralType k_Array2Name = "array2";

template <typename T, usize N>
void CompareHistograms(const AbstractDataStore<T>& calculated, const std::array<T, N>& actual)
{
  if(calculated.getSize() != actual.size())
  {
    throw std::runtime_error(fmt::format("Improper sizing of DataStore. {} vs {}", calculated.getSize(), actual.size()));
  }
  for(int32 i = 0; i < N; i++)
  {
    if constexpr(std::is_integral_v<T>)
    {
      REQUIRE(calculated[i] == actual[i]);
    }
    else
    {
      REQUIRE(std::fabs(calculated[i] - actual[i]) < ::k_MaxDifference);
    }
  }
}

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
Arguments CreateBinCountHistogramFixture(DataStructure& dataStructure, int32 numberOfBins)
{
  const DataPath inputPath({"BinCountInput"});
  auto store = data_store_utilities::CreateDataStore<float32>(dataStructure, inputPath, {10}, {1});
  auto* inputPtr = Float32ArrayType::Create(dataStructure, "BinCountInput", std::move(store));
  REQUIRE(inputPtr != nullptr);
  for(usize index = 0; index < 10; index++)
  {
    (*inputPtr)[index] = static_cast<float32>(index);
  }
  Arguments args;
  args.insertOrAssign(ComputeArrayHistogramFilter::k_NumberOfBins_Key, std::make_any<int32>(numberOfBins));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_SelectedArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>({inputPath}));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_UserDefinedRange_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_UseMask_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_CalculateModalBinRanges_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_CreateNewDataGroup_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_NewDataGroupPath_Key, std::make_any<DataPath>(DataPath({"BinCountHistograms"})));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_HistoBinCountName_Key, std::make_any<std::string>("Counts"));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_HistoBinRangeName_Key, std::make_any<std::string>("Ranges"));
  return args;
}

template <typename T>
void CheckCustomModalHistogram(unit_test::AlgorithmTestScope& scope, const std::vector<T>& values, float64 maximum, const std::array<uint64, 2>& expectedCounts,
                               const std::array<float64, 4>& expectedRanges, const std::vector<float64>& expectedModalRanges)
{
  DataStructure dataStructure;
  const DataPath inputPath({"Input"});
  auto storePtr = data_store_utilities::CreateDataStore<T>(dataStructure, inputPath, {values.size()}, {1});
  auto* inputPtr = DataArray<T>::Create(dataStructure, "Input", storePtr);
  REQUIRE(inputPtr != nullptr);
  auto writeResult = storePtr->copyFromBuffer(0, nonstd::span<const T>(values.data(), values.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  ComputeArrayHistogramFilter filter;
  Arguments args;
  args.insertOrAssign(ComputeArrayHistogramFilter::k_NumberOfBins_Key, std::make_any<int32>(2));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_UserDefinedRange_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_MinRange_Key, std::make_any<float64>(0));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_MaxRange_Key, std::make_any<float64>(maximum));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_CreateNewDataGroup_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_NewDataGroupPath_Key, std::make_any<DataPath>(DataPath({"Histograms"})));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_SelectedArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>({inputPath}));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_CalculateModalBinRanges_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_HistoBinCountName_Key, std::make_any<std::string>("Counts"));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_HistoBinRangeName_Key, std::make_any<std::string>("Ranges"));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_HistoModalBinRangesName_Key, std::make_any<std::string>("Modal"));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  const DataPath outputPath({"Histograms", "\"Input\" Histogram"});
  const UInt64ArrayType* countsPtr = nullptr;
  const Float64ArrayType* rangesPtr = nullptr;
  const NeighborList<float64>* modalPtr = nullptr;
  REQUIRE_NOTHROW(countsPtr = &dataStructure.getDataRefAs<UInt64ArrayType>(outputPath.createChildPath("Counts")));
  REQUIRE_NOTHROW(rangesPtr = &dataStructure.getDataRefAs<Float64ArrayType>(outputPath.createChildPath("Ranges")));
  REQUIRE_NOTHROW(modalPtr = &dataStructure.getDataRefAs<NeighborList<float64>>(outputPath.createChildPath("Modal")));
  std::array<uint64, 2> actualCounts = {};
  std::array<float64, 4> actualRanges = {};
  auto countsResult = countsPtr->getDataStoreRef().copyIntoBuffer(0, nonstd::span<uint64>(actualCounts.data(), actualCounts.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(countsResult);
  auto rangesResult = rangesPtr->getDataStoreRef().copyIntoBuffer(0, nonstd::span<float64>(actualRanges.data(), actualRanges.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(rangesResult);
  CHECK(actualCounts == expectedCounts);
  CHECK(actualRanges == expectedRanges);
  CHECK(modalPtr->getList(0) == expectedModalRanges);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace

TEST_CASE("SimplnxCore::ComputeArrayHistogram: Counts & Bins Only", "[SimplnxCore][ComputeArrayHistogram]")
{
  unit_test::LoadPlugins();

  // Configure the filter arguments.
  ComputeArrayHistogramFilter filter;
  DataStructure dataStruct;
  Arguments args;

  // load vector with data paths for test
  ::FillArray(*DataArray<float64>::CreateWithStore<DataStore<float64>>(dataStruct, k_Array0Name, {static_cast<usize>(4)}, {static_cast<usize>(3)}),
              {0.0, 5.5, 8.5, 9.2, 16.7, 907.3, 5.0, 6.9, 83.7387483, -56.8, 3.7, -4.9});
  ::FillArray(*DataArray<int32>::CreateWithStore<DataStore<int32>>(dataStruct, k_Array1Name, {static_cast<usize>(4)}, {static_cast<usize>(3)}), {56, 82, 46, 93, 73, 57, 24, 32, -90, -35, 74, -19});
  ::FillArray(*DataArray<uint32>::CreateWithStore<DataStore<uint32>>(dataStruct, k_Array2Name, {static_cast<usize>(4)}, {static_cast<usize>(3)}), {83, 93, 75, 67, 8977, 56, 48, 92, 57, 34, 34, 34});

  std::vector<DataPath> dataPaths = dataStruct.getAllDataPaths();
  auto parentPath = dataPaths[0].getParent();
  auto dataGPath = parentPath.createChildPath("HistogramDataGroup");

  args.insertOrAssign(ComputeArrayHistogramFilter::k_NumberOfBins_Key, std::make_any<int32>(4));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_UserDefinedRange_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_CreateNewDataGroup_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_SelectedArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(dataPaths));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_NewDataGroupPath_Key, std::make_any<DataPath>(dataGPath));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_HistoBinRangeName_Key, std::make_any<std::string>(std::string{::k_BinRangesName}));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_HistoBinCountName_Key, std::make_any<std::string>(std::string{::k_BinCountsName}));

  auto preflightResult = filter.preflight(dataStruct, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  auto executeResult = filter.execute(dataStruct, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  {
    std::array<float64, 8> binRangesSet = {-56.8, 184.225, 184.225, 425.25, 425.25, 666.275, 666.275, 907.3};
    std::array<uint64, 4> binCountsSet = {11, 0, 0, 1};
    const DataPath histogramPath = dataGPath.createChildPath(fmt::format("\"{}\" Histogram", k_Array0Name));

    CompareHistograms(dataStruct.getDataAs<Float64ArrayType>(histogramPath.createChildPath(std::string{k_BinRangesName}))->getDataStoreRef(), binRangesSet);
    CompareHistograms(dataStruct.getDataAs<UInt64ArrayType>(histogramPath.createChildPath(std::string{k_BinCountsName}))->getDataStoreRef(), binCountsSet);
  }
  {
    std::array<float64, 8> binRangesSet = {-90, -44.25, -44.25, 1.5, 1.5, 47.25, 47.25, 93};
    std::array<uint64, 4> binCountsSet = {1, 2, 3, 6};
    const DataPath histogramPath = dataGPath.createChildPath(fmt::format("\"{}\" Histogram", k_Array1Name));

    CompareHistograms(dataStruct.getDataAs<Float64ArrayType>(histogramPath.createChildPath(std::string{k_BinRangesName}))->getDataStoreRef(), binRangesSet);
    CompareHistograms(dataStruct.getDataAs<UInt64ArrayType>(histogramPath.createChildPath(std::string{k_BinCountsName}))->getDataStoreRef(), binCountsSet);
  }
  {
    std::array<float64, 8> binRangesSet = {34, 2269.75, 2269.75, 4505.5, 4505.5, 6741.25, 6741.25, 8977};
    std::array<uint64, 4> binCountsSet = {11, 0, 0, 1};
    const DataPath histogramPath = dataGPath.createChildPath(fmt::format("\"{}\" Histogram", k_Array2Name));

    CompareHistograms(dataStruct.getDataAs<Float64ArrayType>(histogramPath.createChildPath(std::string{k_BinRangesName}))->getDataStoreRef(), binRangesSet);
    CompareHistograms(dataStruct.getDataAs<UInt64ArrayType>(histogramPath.createChildPath(std::string{k_BinCountsName}))->getDataStoreRef(), binCountsSet);
  }

  unit_test::CheckArraysInheritTupleDims(dataStruct);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: All Histogram Calculations", "[SimplnxCore][ComputeArrayHistogram]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  unit_test::LoadPlugins();

  DataStructure dataStructure;
  DataGroup* topLevelGroupPtr = DataGroup::Create(dataStructure, "TestData");
  DataPath histogramsDataPath({"Histograms"});
  std::string inputArrayName = "InputArray";
  DataPath inputArrayPath({"TestData", inputArrayName});
  Int32ArrayType* testInputArrayPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, inputArrayName, {11}, {1}, topLevelGroupPtr->getId());
  auto& testInputDataStore = testInputArrayPtr->getDataStoreRef();
  testInputDataStore[0] = 1;
  testInputDataStore[1] = 20;
  testInputDataStore[2] = 20;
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

  const std::string histogram = "Histogram";
  const std::string ranges = "Ranges";
  const std::string mostPopulatedBin = "Most Populated Bin";
  const std::string modalBinRanges = "Modal Bin Ranges";

  // Execute the configured filter.
  {
    ComputeArrayHistogramFilter filter;
    Arguments args;

    args.insertOrAssign(ComputeArrayHistogramFilter::k_MinRange_Key, std::make_any<float64>(0));
    args.insertOrAssign(ComputeArrayHistogramFilter::k_MaxRange_Key, std::make_any<float64>(100));
    args.insertOrAssign(ComputeArrayHistogramFilter::k_UserDefinedRange_Key, std::make_any<bool>(false));
    args.insertOrAssign(ComputeArrayHistogramFilter::k_NumberOfBins_Key, std::make_any<int32>(5));
    args.insertOrAssign(ComputeArrayHistogramFilter::k_CreateNewDataGroup_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayHistogramFilter::k_SelectedArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>({inputArrayPath}));
    args.insertOrAssign(ComputeArrayHistogramFilter::k_NewDataGroupPath_Key, std::make_any<DataPath>(histogramsDataPath));
    args.insertOrAssign(ComputeArrayHistogramFilter::k_CalculateModalBinRanges_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayHistogramFilter::k_UseMask_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeArrayHistogramFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"TestData", "Mask"})));
    args.insertOrAssign(ComputeArrayHistogramFilter::k_HistoBinCountName_Key, std::make_any<std::string>(histogram));
    args.insertOrAssign(ComputeArrayHistogramFilter::k_HistoBinRangeName_Key, std::make_any<std::string>(ranges));
    args.insertOrAssign(ComputeArrayHistogramFilter::k_HistoMostPopulatedBinName_Key, std::make_any<std::string>(mostPopulatedBin));
    args.insertOrAssign(ComputeArrayHistogramFilter::k_HistoModalBinRangesName_Key, std::make_any<std::string>(modalBinRanges));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  {
    DataPath histogramPath = histogramsDataPath.createChildPath(fmt::format("\"{}\" Histogram", inputArrayName));
    auto* dataGroupPtr = dataStructure.getDataAs<DataGroup>(histogramPath);
    REQUIRE(dataGroupPtr != nullptr);
    auto* histArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(histogramPath.createChildPath(histogram));
    REQUIRE(histArrayPtr != nullptr);
    auto* rangesArrayPtr = dataStructure.getDataAs<Float64ArrayType>(histogramPath.createChildPath(ranges));
    REQUIRE(rangesArrayPtr != nullptr);
    auto* mostPopulatedBinArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(histogramPath.createChildPath(mostPopulatedBin));
    REQUIRE(mostPopulatedBinArrayPtr != nullptr);
    auto* modalBinRangesArrayPtr = dataStructure.getDataAs<NeighborList<float64>>(histogramPath.createChildPath(modalBinRanges));
    REQUIRE(modalBinRangesArrayPtr != nullptr);

    auto modalBinRangesVals = (*modalBinRangesArrayPtr).getList(0);

    REQUIRE(modalBinRangesVals.size() == 2);
    REQUIRE(modalBinRangesVals[0] == 1);
    // Selected values span 1 through 45. Mode 1 is in bin zero, width 44/5.
    REQUIRE(modalBinRangesVals[1] == Approx(9.8));

    REQUIRE(histArrayPtr->size() == 5);
    REQUIRE((*histArrayPtr)[0] == 4);
    REQUIRE((*histArrayPtr)[1] == 2);
    REQUIRE((*histArrayPtr)[2] == 2);
    REQUIRE((*histArrayPtr)[3] == 0);
    REQUIRE((*histArrayPtr)[4] == 1);

    CompareHistograms(rangesArrayPtr->getDataStoreRef(), std::array<float64, 10>{1, 9.8, 9.8, 18.6, 18.6, 27.4, 27.4, 36.2, 36.2, 45});

    REQUIRE(mostPopulatedBinArrayPtr->size() == 2);
    REQUIRE((*mostPopulatedBinArrayPtr)[0] == 0);
    REQUIRE((*mostPopulatedBinArrayPtr)[1] == 4);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: Masked Bulk Reads Cross Chunk Boundary", "[SimplnxCore][ComputeArrayHistogram]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  unit_test::LoadPlugins();

  constexpr usize k_NumTuples = 65538;
  DataStructure dataStructure;
  auto* inputArrayPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Input", {k_NumTuples}, {1});
  auto* maskArrayPtr = UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Mask", {k_NumTuples}, {1});
  auto& inputStore = inputArrayPtr->getDataStoreRef();
  auto& maskStore = maskArrayPtr->getDataStoreRef();
  inputStore.fill(int32{0});
  maskStore.fill(uint8{1});
  inputStore[65535] = 4;
  inputStore[65536] = 8;
  inputStore[65537] = 100;
  maskStore[65537] = 0;

  const DataPath histogramGroupPath({"Histograms"});
  ComputeArrayHistogramFilter filter;
  Arguments args;
  args.insertOrAssign(ComputeArrayHistogramFilter::k_NumberOfBins_Key, std::make_any<int32>(2));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_UserDefinedRange_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_CreateNewDataGroup_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_SelectedArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>({DataPath({"Input"})}));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_NewDataGroupPath_Key, std::make_any<DataPath>(histogramGroupPath));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_UseMask_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Mask"})));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_CalculateModalBinRanges_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_HistoModalBinRangesName_Key, std::make_any<std::string>("Modal Ranges"));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_HistoBinRangeName_Key, std::make_any<std::string>(std::string{::k_BinRangesName}));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_HistoBinCountName_Key, std::make_any<std::string>(std::string{::k_BinCountsName}));

  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const DataPath outputPath = histogramGroupPath.createChildPath("\"Input\" Histogram");
  const Float64ArrayType* rangesPtr = nullptr;
  REQUIRE_NOTHROW(rangesPtr = &dataStructure.getDataRefAs<Float64ArrayType>(outputPath.createChildPath(std::string{k_BinRangesName})));
  const UInt64ArrayType* countsPtr = nullptr;
  REQUIRE_NOTHROW(countsPtr = &dataStructure.getDataRefAs<UInt64ArrayType>(outputPath.createChildPath(std::string{k_BinCountsName})));
  CompareHistograms(rangesPtr->getDataStoreRef(), std::array<float64, 4>{0, 4, 4, 8});
  CompareHistograms(countsPtr->getDataStoreRef(), std::array<uint64, 2>{k_NumTuples - 3, 2});
  const NeighborList<float64>* modalRangesPtr = nullptr;
  REQUIRE_NOTHROW(modalRangesPtr = &dataStructure.getDataRefAs<NeighborList<float64>>(outputPath.createChildPath("Modal Ranges")));
  // Both 4 and 8 belong to the last bin. The mode is 0.
  const std::vector<float64> expectedModalRanges = {0, 4};
  REQUIRE(modalRangesPtr->getList(0) == expectedModalRanges);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: All Distinct Modal Values", "[SimplnxCore][ComputeArrayHistogram]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  unit_test::LoadPlugins();

  DataStructure dataStructure;
  auto* inputArrayPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Input", {3}, {1});
  inputArrayPtr->getDataStoreRef()[0] = 5;
  inputArrayPtr->getDataStoreRef()[1] = 1;
  inputArrayPtr->getDataStoreRef()[2] = 3;

  const DataPath histogramGroupPath({"Histograms"});
  ComputeArrayHistogramFilter filter;
  Arguments args;
  args.insertOrAssign(ComputeArrayHistogramFilter::k_NumberOfBins_Key, std::make_any<int32>(2));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_UserDefinedRange_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_CreateNewDataGroup_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_SelectedArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>({DataPath({"Input"})}));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_NewDataGroupPath_Key, std::make_any<DataPath>(histogramGroupPath));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_CalculateModalBinRanges_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_HistoModalBinRangesName_Key, std::make_any<std::string>("Modal Ranges"));

  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const DataPath modalPath = histogramGroupPath.createChildPath("\"Input\" Histogram").createChildPath("Modal Ranges");
  const NeighborList<float64>* modalRangesPtr = nullptr;
  REQUIRE_NOTHROW(modalRangesPtr = &dataStructure.getDataRefAs<NeighborList<float64>>(modalPath));
  // Modes 3 and 5 both select the last bin, so its pair appears twice.
  const std::vector<float64> expectedModalRanges = {1, 3, 3, 5, 3, 5};
  REQUIRE(modalRangesPtr->getList(0) == expectedModalRanges);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogramFilter: SIMPL Backwards Compatibility", "[SimplnxCore][ComputeArrayHistogramFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ComputeArrayHistogramFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ComputeArrayHistogramFilter>::uuid);
  CHECK(args.value<int32>(ComputeArrayHistogramFilter::k_NumberOfBins_Key) == 5);
  CHECK(args.value<bool>(ComputeArrayHistogramFilter::k_UserDefinedRange_Key));
  CHECK(args.value<float64>(ComputeArrayHistogramFilter::k_MinRange_Key) == 2.5);
  CHECK(args.value<float64>(ComputeArrayHistogramFilter::k_MaxRange_Key) == 12.5);
  CHECK(args.value<bool>(ComputeArrayHistogramFilter::k_CreateNewDataGroup_Key));
  CHECK(args.value<MultiArraySelectionParameter::ValueType>(ComputeArrayHistogramFilter::k_SelectedArrayPaths_Key) == std::vector<DataPath>{DataPath({"Scan", "Cells", "Intensities"})});
  CHECK(args.value<DataPath>(ComputeArrayHistogramFilter::k_NewDataGroupPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<std::string>(ComputeArrayHistogramFilter::k_HistoBinCountName_Key) == "TestName");
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: zero bins preflight", "[SimplnxCore][ComputeArrayHistogram]")
{
  DataStructure dataStructure;
  const Arguments args = CreateBinCountHistogramFixture(dataStructure, 0);
  const auto result = ComputeArrayHistogramFilter{}.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  CHECK(result.output_actions.errors().front().code == -57299);
  CHECK(result.output_actions.errors().front().message == "Number of Bins must be at least 1, but was 0.");
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: five bins control", "[SimplnxCore][ComputeArrayHistogram]")
{
  DataStructure dataStructure;
  auto args = CreateBinCountHistogramFixture(dataStructure, 5);
  args.insertOrAssign(ComputeArrayHistogramFilter::k_MinRange_Key, std::make_any<float64>(std::numeric_limits<float64>::infinity()));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_MaxRange_Key, std::make_any<float64>(std::numeric_limits<float64>::quiet_NaN()));
  ComputeArrayHistogramFilter filter;
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const DataPath outputPath({"BinCountHistograms", "\"BinCountInput\" Histogram"});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt64ArrayType>(outputPath.createChildPath("Counts")));
  const auto& counts = dataStructure.getDataRefAs<UInt64ArrayType>(outputPath.createChildPath("Counts"));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float64ArrayType>(outputPath.createChildPath("Ranges")));
  const auto& ranges = dataStructure.getDataRefAs<Float64ArrayType>(outputPath.createChildPath("Ranges"));
  CHECK_FALSE(dataStructure.containsData(outputPath.createChildPath("Modal Bin Ranges")));
  REQUIRE(counts.getSize() == 5);
  REQUIRE(ranges.getSize() == 10);
  const std::array<float64, 10> expectedRanges = {0, 1.8, 1.8, 3.6, 3.6, 5.4, 5.4, 7.2, 7.2, 9};
  for(usize index = 0; index < counts.getSize(); index++)
  {
    CHECK(counts[index] == 2);
  }
  for(usize index = 0; index < expectedRanges.size(); index++)
  {
    CHECK(ranges[index] == expectedRanges[index]);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: negative bins preflight", "[SimplnxCore][ComputeArrayHistogram]")
{
  DataStructure dataStructure;
  const Arguments args = CreateBinCountHistogramFixture(dataStructure, -1);
  const auto result = ComputeArrayHistogramFilter{}.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  CHECK(result.output_actions.errors().front().code == -57299);
  CHECK(result.output_actions.errors().front().message == "Number of Bins must be at least 1, but was -1.");
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: invalid bins execute leaves data unchanged", "[SimplnxCore][ComputeArrayHistogram]")
{
  const int32 numberOfBins = GENERATE(0, -1);
  CAPTURE(numberOfBins);
  DataStructure dataStructure;
  const Arguments args = CreateBinCountHistogramFixture(dataStructure, numberOfBins);
  const auto originalPaths = dataStructure.getAllDataPaths();
  const DataPath inputPath({"BinCountInput"});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(inputPath));
  const auto& input = dataStructure.getDataRefAs<Float32ArrayType>(inputPath);
  const std::vector<float32> originalValues(input.begin(), input.end());
  IFilter::ExecuteResult result;
  REQUIRE_NOTHROW(result = ComputeArrayHistogramFilter{}.execute(dataStructure, args));
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().size() == 1);
  CHECK(result.result.errors().front().code == -57299);
  CHECK(result.result.errors().front().message == fmt::format("Number of Bins must be at least 1, but was {}.", numberOfBins));
  CHECK(dataStructure.getAllDataPaths() == originalPaths);
  CHECK(std::vector<float32>(input.begin(), input.end()) == originalValues);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: positive bin count domain", "[SimplnxCore][ComputeArrayHistogram]")
{
  const int32 numberOfBins = GENERATE(1, std::numeric_limits<int32>::max());
  DataStructure dataStructure;
  const Arguments args = CreateBinCountHistogramFixture(dataStructure, numberOfBins);
  const auto preflight = ComputeArrayHistogramFilter{}.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

namespace
{
template <typename T>
class ByteReadStore : public DataStore<T>
{
public:
  using DataStore<T>::DataStore;

  Result<> copyIntoBuffer(usize startIndex, nonstd::span<T> buffer) const override
  {
    ++read_count;
    return DataStore<T>::copyIntoBuffer(startIndex, buffer);
  }

  mutable usize read_count = 0;
};

class InterruptReadStore : public DataStore<int32>
{
public:
  explicit InterruptReadStore(std::atomic_bool* cancelled)
  : DataStore<int32>({21846}, {3}, 0)
  , m_Cancelled(cancelled)
  {
  }

  ~InterruptReadStore() override = default;
  InterruptReadStore(const InterruptReadStore&) = delete;
  InterruptReadStore(InterruptReadStore&&) = delete;
  InterruptReadStore& operator=(const InterruptReadStore&) = delete;
  InterruptReadStore& operator=(InterruptReadStore&&) = delete;

  [[nodiscard]] Result<> copyIntoBuffer(usize startIndex, nonstd::span<int32> buffer) const override
  {
    Result<> result = DataStore<int32>::copyIntoBuffer(startIndex, buffer);
    if(result.valid())
    {
      m_Reads.emplace_back(startIndex, buffer.size());
      if(startIndex == 0)
      {
        result.warnings().push_back(Warning{.code = 1, .message = "First page"});
        if(m_Cancelled != nullptr)
        {
          m_Cancelled->store(true);
        }
      }
      else
      {
        return {{nonstd::make_unexpected(std::vector<Error>{})}};
      }
    }
    return result;
  }

  const std::vector<std::pair<usize, usize>>& reads() const
  {
    return m_Reads;
  }

private:
  std::atomic_bool* m_Cancelled;
  mutable std::vector<std::pair<usize, usize>> m_Reads;
};

Arguments C02HistogramArgs(bool customRange = true)
{
  const ComputeArrayHistogramFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeArrayHistogramFilter::k_NumberOfBins_Key, std::make_any<int32>(4));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_UserDefinedRange_Key, std::make_any<bool>(customRange));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_MinRange_Key, std::make_any<float64>(0));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_MaxRange_Key, std::make_any<float64>(8));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_CreateNewDataGroup_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_NewDataGroupPath_Key, std::make_any<DataPath>(DataPath({"Histograms"})));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_SelectedArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>({DataPath({"Input"})}));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_UseMask_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Mask"})));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_CalculateModalBinRanges_Key, std::make_any<bool>(true));
  return args;
}

template <typename T, usize N>
void C02CheckExact(const AbstractDataStore<T>& store, const std::array<T, N>& expected)
{
  REQUIRE(store.getSize() == expected.size());
  for(usize index = 0; index < expected.size(); ++index)
  {
    CAPTURE(index);
    REQUIRE(store[index] == expected.at(index));
  }
}

void C02CheckCounts(const DataStructure& dataStructure, const std::array<uint64, 4>& expected)
{
  const UInt64ArrayType* countsPtr = nullptr;
  REQUIRE_NOTHROW(countsPtr = &dataStructure.getDataRefAs<UInt64ArrayType>(DataPath({"Histograms", "\"Input\" Histogram", "Bin Counts"})));
  REQUIRE(countsPtr != nullptr);
  C02CheckExact(countsPtr->getDataStoreRef(), expected);
}
} // namespace

TEMPLATE_TEST_CASE("SimplnxCore::ComputeArrayHistogram: one pass over signed and unsigned bytes", "[SimplnxCore][ComputeArrayHistogram]", int8, uint8)
{
  const bool custom = GENERATE(false, true);
  CAPTURE(custom);
  constexpr usize k_Tuples = 21846;
  constexpr int32 k_Min = std::is_signed_v<TestType> ? -128 : 0;
  constexpr int32 k_Max = std::is_signed_v<TestType> ? 127 : 255;
  DataStructure dataStructure;
  auto store = std::make_shared<ByteReadStore<TestType>>(ShapeType{k_Tuples}, ShapeType{3}, TestType{0});
  REQUIRE(DataArray<TestType>::Create(dataStructure, "Input", store) != nullptr);
  auto* maskPtr = UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Mask", {k_Tuples}, {1});
  REQUIRE(maskPtr != nullptr);
  maskPtr->fill(2);
  (*maskPtr)[0] = 0;

  // The first page contains every native value 256 times. The mask removes
  // one occurrence of the first three. Two more maxima finish the split tuple.
  std::vector<TestType> values(3 * k_Tuples, static_cast<TestType>(k_Max));
  for(usize i = 0; i < 65536; ++i)
  {
    values[i] = static_cast<TestType>(k_Min + static_cast<int32>(i % 256));
  }
  const auto write = store->copyFromBuffer(0, {values.data(), values.size()});
  SIMPLNX_RESULT_REQUIRE_VALID(write);

  auto args = C02HistogramArgs(custom);
  args.insertOrAssign(ComputeArrayHistogramFilter::k_CalculateModalBinRanges_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_NumberOfBins_Key, std::make_any<int32>(255));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_MinRange_Key, std::make_any<float64>(k_Min));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_MaxRange_Key, std::make_any<float64>(k_Max));
  std::vector<std::string> exclusions;
  const IFilter::MessageHandler handler{[&](const IFilter::Message& message) {
    if(message.type == IFilter::Message::Type::Info && message.message.find("not categorized into bin") != std::string::npos)
    {
      exclusions.push_back(message.message);
    }
  }};
  const auto result = ComputeArrayHistogramFilter{}.execute(dataStructure, args, nullptr, handler);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  CHECK(store->read_count == 2);
  const DataPath output({"Histograms", "\"Input\" Histogram"});
  const auto* countsPtr = dataStructure.getDataAs<UInt64ArrayType>(output.createChildPath("Bin Counts"));
  REQUIRE(countsPtr != nullptr);
  REQUIRE(countsPtr->getNumberOfTuples() == 255);
  REQUIRE(countsPtr->getNumberOfComponents() == 1);
  for(usize i = 0; i < 255; ++i)
  {
    CAPTURE(i);
    const uint64 expected = i < 3 ? 255 : 256;
    CHECK((*countsPtr)[i] == expected + (i == 254 && !custom ? 258 : 0));
  }
  if(custom)
  {
    CHECK(exclusions == std::vector<std::string>{"258 values not categorized into bin for array Input"});
  }
  else
  {
    CHECK(exclusions.empty());
  }
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: mask selects whole tuples", "[SimplnxCore][ComputeArrayHistogram]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure;
  auto* inputPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Input", {3}, {3});
  REQUIRE(inputPtr != nullptr);
  FillArray(*inputPtr, std::vector<int32>{0, 2, 4, 100, 102, 104, 4, 6, 6});
  auto* maskPtr = UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Mask", {3}, {1});
  REQUIRE(maskPtr != nullptr);
  FillArray(*maskPtr, std::vector<uint8>{2, 0, 255});
  scope.requireExpectedStore(*inputPtr);
  scope.requireExpectedStore(*maskPtr);
  const ComputeArrayHistogramFilter filter;
  auto args = C02HistogramArgs();
  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  C02CheckCounts(dataStructure, {1, 1, 2, 2});
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: tuple masks full outputs", "[SimplnxCore][ComputeArrayHistogram]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  const bool boolMask = GENERATE(false, true);
  const bool customRange = GENERATE(false, true);
  CAPTURE(boolMask, customRange);
  DataStructure dataStructure;
  auto* inputPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Input", {3}, {3});
  REQUIRE(inputPtr != nullptr);
  FillArray(*inputPtr, std::vector<int32>{0, 2, 4, 100, 102, 104, 4, 6, 6});
  if(boolMask)
  {
    auto* maskPtr = BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, "Mask", {3}, {1});
    REQUIRE(maskPtr != nullptr);
    (*maskPtr)[0] = true;
    (*maskPtr)[1] = false;
    (*maskPtr)[2] = true;
    scope.requireExpectedStore(*maskPtr);
  }
  else
  {
    auto* maskPtr = UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Mask", {3}, {1});
    REQUIRE(maskPtr != nullptr);
    FillArray(*maskPtr, std::vector<uint8>{2, 0, 255});
    scope.requireExpectedStore(*maskPtr);
  }
  scope.requireExpectedStore(*inputPtr);
  const ComputeArrayHistogramFilter filter;
  auto args = C02HistogramArgs(customRange);
  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  C02CheckCounts(dataStructure, {1, 1, 2, 2});
  const DataPath output({"Histograms", "\"Input\" Histogram"});
  const Float64ArrayType* rangesPtr = nullptr;
  const UInt64ArrayType* mostPtr = nullptr;
  const NeighborList<float64>* modesPtr = nullptr;
  REQUIRE_NOTHROW(rangesPtr = &dataStructure.getDataRefAs<Float64ArrayType>(output.createChildPath("Bin Ranges")));
  REQUIRE_NOTHROW(mostPtr = &dataStructure.getDataRefAs<UInt64ArrayType>(output.createChildPath("Most Populated Bin")));
  REQUIRE_NOTHROW(modesPtr = &dataStructure.getDataRefAs<NeighborList<float64>>(output.createChildPath("Modal Bin Ranges")));
  REQUIRE(rangesPtr != nullptr);
  REQUIRE(mostPtr != nullptr);
  REQUIRE(modesPtr != nullptr);
  if(customRange)
  {
    C02CheckExact(rangesPtr->getDataStoreRef(), std::array<float64, 8>{0, 2, 2, 4, 4, 6, 6, 8});
  }
  else
  {
    C02CheckExact(rangesPtr->getDataStoreRef(), std::array<float64, 8>{0, 1.5, 1.5, 3, 3, 4.5, 4.5, 6});
  }
  C02CheckExact(mostPtr->getDataStoreRef(), std::array<uint64, 2>{2, 2});
  // Masked values {0,2,4,4,6,6} have modes 4 and 6. Each mode reports the stored pair of its counting bin:
  // custom range bins 2 and 3 are {4,6} and {6,8}; automatic width 6/4 puts them in bins 2 and 3, {3,4.5} and {4.5,6}.
  const std::vector<float64> expectedModes = customRange ? std::vector<float64>{4, 6, 6, 8} : std::vector<float64>{3, 4.5, 4.5, 6};
  REQUIRE(modesPtr->getList(0) == expectedModes);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: real OOC tuple masks", "[SimplnxCore][ComputeArrayHistogram][.OocStoreContract]")
{
  const auto appPtr = Application::GetOrCreateInstance();
  REQUIRE(appPtr != nullptr);
  REQUIRE(Application::Instance()->getIOManager("HDF5-OOC") != nullptr);
  const bool maskOnlyDisk = GENERATE(false, true);
  CAPTURE(maskOnlyDisk);
  DataStructure dataStructure;
  Int32ArrayType* inputPtr = nullptr;
  if(maskOnlyDisk)
  {
    inputPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Input", {3}, {3});
  }
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceOutOfCore, 1);
  if(!maskOnlyDisk)
  {
    auto store = data_store_utilities::CreateDataStore<int32>(dataStructure, DataPath({"Input"}), {3}, {3});
    inputPtr = Int32ArrayType::Create(dataStructure, "Input", store);
  }
  auto maskStore = data_store_utilities::CreateDataStore<uint8>(dataStructure, DataPath({"Mask"}), {3}, {1});
  auto* maskPtr = UInt8ArrayType::Create(dataStructure, "Mask", maskStore);
  REQUIRE(inputPtr != nullptr);
  REQUIRE(maskPtr != nullptr);
  REQUIRE((inputPtr->getDataStoreRef().getDataFormat() == "HDF5-OOC") == !maskOnlyDisk);
  REQUIRE(maskPtr->getDataStoreRef().getDataFormat() == "HDF5-OOC");
  FillArray(*inputPtr, std::vector<int32>{0, 2, 4, 100, 102, 104, 4, 6, 6});
  FillArray(*maskPtr, std::vector<uint8>{2, 0, 255});
  const ComputeArrayHistogramFilter filter;
  auto args = C02HistogramArgs();
  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto before = GetAlgorithmPathExecutionCounts();
  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto after = GetAlgorithmPathExecutionCounts();
  REQUIRE(after.out_of_core_on_out_of_core_store == before.out_of_core_on_out_of_core_store + 1);
  REQUIRE(after.in_core == before.in_core);
  C02CheckCounts(dataStructure, {1, 1, 2, 2});
  const NeighborList<float64>* modesPtr = nullptr;
  REQUIRE_NOTHROW(modesPtr = &dataStructure.getDataRefAs<NeighborList<float64>>(DataPath({"Histograms", "\"Input\" Histogram", "Modal Bin Ranges"})));
  REQUIRE(modesPtr != nullptr);
  // Masked values {0,2,4,4,6,6} have modes 4 and 6. The custom range [0,8) puts them in bins 2 and 3, and each mode
  // reports the stored pair of its counting bin: {4,6} and {6,8}.
  const std::vector<float64> expectedModes = {4, 6, 6, 8};
  REQUIRE(modesPtr->getList(0) == expectedModes);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: tuple masks cross value pages", "[SimplnxCore][ComputeArrayHistogram]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  const bool wideTuple = GENERATE(false, true);
  CAPTURE(wideTuple);
  const usize tuples = wideTuple ? 1 : 21846;
  const usize components = wideTuple ? 65537 : 3;
  DataStructure dataStructure;
  auto* inputPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Input", {tuples}, {components});
  auto* maskPtr = UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Mask", {tuples}, {1});
  REQUIRE(inputPtr != nullptr);
  REQUIRE(maskPtr != nullptr);
  inputPtr->fill(0);
  maskPtr->fill(1);
  if(wideTuple)
  {
    (*inputPtr)[0] = 2;
    (*inputPtr)[65535] = 4;
    (*inputPtr)[65536] = 6;
  }
  else
  {
    (*inputPtr)[65535] = 4;
    (*inputPtr)[65536] = 6;
    (*inputPtr)[65537] = 6;
  }
  scope.requireExpectedStore(*inputPtr);
  scope.requireExpectedStore(*maskPtr);
  const ComputeArrayHistogramFilter filter;
  auto args = C02HistogramArgs();
  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  if(wideTuple)
  {
    C02CheckCounts(dataStructure, {65534, 1, 1, 1});
  }
  else
  {
    C02CheckCounts(dataStructure, {65535, 0, 1, 2});
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: all masked automatic range", "[SimplnxCore][ComputeArrayHistogram]")
{
  const auto appPtr = Application::GetOrCreateInstance();
  REQUIRE(appPtr != nullptr);
  DataStructure dataStructure;
  auto* inputPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Input", {3}, {3});
  REQUIRE(inputPtr != nullptr);
  inputPtr->fill(2);
  auto* maskPtr = UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Mask", {3}, {1});
  REQUIRE(maskPtr != nullptr);
  maskPtr->fill(0);
  const ComputeArrayHistogramFilter filter;
  auto args = C02HistogramArgs(false);
  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().front().code == -23766);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: mixed component arrays", "[SimplnxCore][ComputeArrayHistogram]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure;
  auto* inputPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Input", {3}, {3});
  auto* secondPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Second", {3}, {2});
  auto* maskPtr = UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Mask", {3}, {1});
  REQUIRE(inputPtr != nullptr);
  REQUIRE(secondPtr != nullptr);
  REQUIRE(maskPtr != nullptr);
  FillArray(*inputPtr, std::vector<int32>{0, 2, 4, 100, 102, 104, 4, 6, 6});
  FillArray(*secondPtr, std::vector<int32>{0, 2, 100, 102, 4, 6});
  FillArray(*maskPtr, std::vector<uint8>{2, 0, 255});
  scope.requireExpectedStore(*inputPtr);
  scope.requireExpectedStore(*secondPtr);
  scope.requireExpectedStore(*maskPtr);
  const ComputeArrayHistogramFilter filter;
  auto args = C02HistogramArgs();
  args.insertOrAssign(ComputeArrayHistogramFilter::k_SelectedArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>({DataPath({"Input"}), DataPath({"Second"})}));
  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  C02CheckCounts(dataStructure, {1, 1, 2, 2});
  const UInt64ArrayType* countsPtr = nullptr;
  REQUIRE_NOTHROW(countsPtr = &dataStructure.getDataRefAs<UInt64ArrayType>(DataPath({"Histograms", "\"Second\" Histogram", "Bin Counts"})));
  REQUIRE(countsPtr != nullptr);
  C02CheckExact(countsPtr->getDataStoreRef(), std::array<uint64, 4>{1, 1, 1, 1});
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: HDF5 tuple straddles page", "[SimplnxCore][ComputeArrayHistogram][.OocStoreContract]")
{
  const auto appPtr = Application::GetOrCreateInstance();
  REQUIRE(appPtr != nullptr);
  REQUIRE(Application::Instance()->getIOManager("HDF5-OOC") != nullptr);
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceOutOfCore, 1);
  DataStructure dataStructure;
  auto inputStore = data_store_utilities::CreateDataStore<int32>(dataStructure, DataPath({"Input"}), {21846}, {3});
  auto maskStore = data_store_utilities::CreateDataStore<uint8>(dataStructure, DataPath({"Mask"}), {21846}, {1});
  auto* inputPtr = Int32ArrayType::Create(dataStructure, "Input", inputStore);
  auto* maskPtr = UInt8ArrayType::Create(dataStructure, "Mask", maskStore);
  REQUIRE(inputPtr != nullptr);
  REQUIRE(maskPtr != nullptr);
  REQUIRE(inputPtr->getDataStoreRef().getDataFormat() == "HDF5-OOC");
  REQUIRE(maskPtr->getDataStoreRef().getDataFormat() == "HDF5-OOC");
  inputPtr->fill(0);
  maskPtr->fill(0);
  (*maskPtr)[21845] = 2;
  (*inputPtr)[65535] = 2;
  (*inputPtr)[65536] = 4;
  (*inputPtr)[65537] = 6;
  const ComputeArrayHistogramFilter filter;
  auto args = C02HistogramArgs();
  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto before = GetAlgorithmPathExecutionCounts();
  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto after = GetAlgorithmPathExecutionCounts();
  REQUIRE(after.out_of_core_on_out_of_core_store == before.out_of_core_on_out_of_core_store + 1);
  REQUIRE(after.in_core == before.in_core);
  C02CheckCounts(dataStructure, {0, 1, 1, 1});
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: preserve a warning before a failed read without error records", "[SimplnxCore][ComputeArrayHistogram]")
{
  DataStructure dataStructure;
  auto store = std::make_shared<InterruptReadStore>(nullptr);
  REQUIRE(Int32ArrayType::Create(dataStructure, "Input", store) != nullptr);
  auto args = C02HistogramArgs(false);
  args.insertOrAssign(ComputeArrayHistogramFilter::k_UseMask_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_CalculateModalBinRanges_Key, std::make_any<bool>(false));
  const auto result = ComputeArrayHistogramFilter{}.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().empty());
  REQUIRE(result.result.warnings().size() == 1);
  CHECK(result.result.warnings().front().message == "First page");
  CHECK(store->reads().size() == 2);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: cancellation between value pages", "[SimplnxCore][ComputeArrayHistogram]")
{
  const auto appPtr = Application::GetOrCreateInstance();
  REQUIRE(appPtr != nullptr);
  std::atomic_bool cancelled = false;
  DataStructure dataStructure;
  auto inputStore = std::make_shared<InterruptReadStore>(&cancelled);
  auto* inputPtr = Int32ArrayType::Create(dataStructure, "Input", inputStore);
  auto* maskPtr = UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Mask", {21846}, {1});
  REQUIRE(inputPtr != nullptr);
  REQUIRE(maskPtr != nullptr);
  maskPtr->fill(1);
  const ComputeArrayHistogramFilter filter;
  auto args = C02HistogramArgs();
  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  REQUIRE(inputStore->reads().empty());
  REQUIRE_FALSE(cancelled.load());
  auto result = filter.execute(dataStructure, args, nullptr, {}, cancelled);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().front().code == -1);
  REQUIRE(cancelled.load());
  REQUIRE(result.result.warnings().size() == 1);
  CHECK(result.result.warnings().front().message == "First page");
  REQUIRE(inputStore->reads().size() == 1);
  REQUIRE(inputStore->reads().front().first == 0);
  REQUIRE(inputStore->reads().front().second == 65536);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: empty automatic range", "[SimplnxCore][ComputeArrayHistogram]")
{
  const auto appPtr = Application::GetOrCreateInstance();
  REQUIRE(appPtr != nullptr);
  DataStructure dataStructure;
  auto* inputPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Input", {0}, {3});
  auto* maskPtr = UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Mask", {0}, {1});
  REQUIRE(inputPtr != nullptr);
  REQUIRE(maskPtr != nullptr);
  const ComputeArrayHistogramFilter filter;
  auto args = C02HistogramArgs(false);
  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().front().code == -23766);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: checks mask tuples against every input", "[SimplnxCore][ComputeArrayHistogram]")
{
  DataStructure dataStructure;
  REQUIRE(UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Mask", {2}, {1}) != nullptr);
  REQUIRE(Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "First", {2}, {3}) != nullptr);
  REQUIRE(Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Second", {3}, {3}) != nullptr);
  const ComputeArrayHistogramFilter filter;
  auto args = C02HistogramArgs();
  args.insertOrAssign(ComputeArrayHistogramFilter::k_SelectedArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>({DataPath({"First"}), DataPath({"Second"})}));
  IFilter::PreflightResult result;
  REQUIRE_NOTHROW(result = filter.preflight(dataStructure, args));
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().front().code == -57207);
  REQUIRE(result.output_actions.errors().front().message.find("Second") != std::string::npos);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: rejects nonnumeric masks", "[SimplnxCore][ComputeArrayHistogram]")
{
  DataStructure dataStructure;
  REQUIRE(Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Input", {2}, {1}) != nullptr);
  REQUIRE(StringArray::CreateWithValues(dataStructure, "Mask", {2}, {"one", "two"}) != nullptr);
  const ComputeArrayHistogramFilter filter;
  const auto args = C02HistogramArgs();
  IFilter::PreflightResult preflight;
  REQUIRE_NOTHROW(preflight = filter.preflight(dataStructure, args));
  SIMPLNX_RESULT_REQUIRE_INVALID(preflight.output_actions);
  REQUIRE(preflight.output_actions.errors().front().code == filter_parameter::constants::k_ValidateArrayTypeError);
  REQUIRE(preflight.output_actions.errors().front().message.find("Mask") != std::string::npos);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: preflight preserves mask tuple mismatch error", "[SimplnxCore][ComputeArrayHistogram]")
{
  DataStructure dataStructure;
  REQUIRE(UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Mask", {2}, {1}) != nullptr);
  REQUIRE(Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Input", {3}, {3}) != nullptr);
  const ComputeArrayHistogramFilter filter;
  const auto args = C02HistogramArgs();
  IFilter::PreflightResult result;
  REQUIRE_NOTHROW(result = filter.preflight(dataStructure, args));
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().front().code == -57207);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: Fractional modal bounds", "[SimplnxCore][ComputeArrayHistogram]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  // Width 1/2: bins {0,1,1}; the unique mode 0.75 selects stored {0.5,1}.
  CheckCustomModalHistogram<float32>(scope, {0.25F, 0.75F, 0.75F}, 1.0, {1, 2}, {0, 0.5F, 0.5F, 1}, {0.5F, 1});
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: Fractional bounds for integer modes", "[SimplnxCore][ComputeArrayHistogram]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  // A fractional width stays visible for an integer mode.
  CheckCustomModalHistogram<int32>(scope, {0}, 1.0, {1, 0}, {0, 0.5, 0.5, 1}, {0, 0.5});
}

TEMPLATE_TEST_CASE("SimplnxCore::ComputeArrayHistogram: Tiny counting width modal bounds", "[SimplnxCore][ComputeArrayHistogram]", float32, float64)
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  // Width 2^-35 < 1E-10, but counting still gives bins {0,1,1}. Mode 2^-35 is in the upper bin.
  CheckCustomModalHistogram<TestType>(scope, {0, 0x1p-35, 0x1p-35}, 0x1p-34, {1, 2}, {0, 0x1p-35, 0x1p-35, 0x1p-34}, {0x1p-35, 0x1p-34});
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: Preserve tiny width tied mode multiplicity", "[SimplnxCore][ComputeArrayHistogram]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  // Width 2^-35 < 1E-10; bins {0,1} tie. Each mode contributes its own bin pair.
  CheckCustomModalHistogram<float32>(scope, {0, 0x1p-35F}, 0x1p-34, {1, 1}, {0, 0x1p-35F, 0x1p-35F, 0x1p-34F}, {0, 0x1p-35F, 0x1p-35F, 0x1p-34F});
}

namespace
{
// The expected counts are hand-binned from the literal values below, independent of the classifier.
template <typename T>
void CheckHistogramCounts(unit_test::AlgorithmTestScope& scope, const std::vector<T>& values, const std::vector<uint64>& expected, std::optional<std::pair<float64, float64>> bounds = std::nullopt,
                          const std::vector<float64>& edges = {}, const std::vector<float64>& modes = {})
{
  DataStructure dataStructure;
  auto* inputPtr = DataArray<T>::template CreateWithStore<DataStore<T>>(dataStructure, "Input", {values.size()}, {1});
  REQUIRE(inputPtr != nullptr);
  FillArray(*inputPtr, values);
  auto args = C02HistogramArgs(bounds.has_value());
  args.insertOrAssign(ComputeArrayHistogramFilter::k_UseMask_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_NumberOfBins_Key, std::make_any<int32>(static_cast<int32>(expected.size())));
  if(bounds.has_value())
  {
    args.insertOrAssign(ComputeArrayHistogramFilter::k_MinRange_Key, std::make_any<float64>(bounds->first));
    args.insertOrAssign(ComputeArrayHistogramFilter::k_MaxRange_Key, std::make_any<float64>(bounds->second));
  }
  const ComputeArrayHistogramFilter filter;
  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const DataPath output({"Histograms", "\"Input\" Histogram"});
  const auto* countsPtr = dataStructure.getDataAs<UInt64ArrayType>(output.createChildPath("Bin Counts"));
  REQUIRE(countsPtr != nullptr);
  REQUIRE(countsPtr->getNumberOfTuples() == expected.size());
  REQUIRE(countsPtr->getNumberOfComponents() == 1);
  const auto* winnerPtr = dataStructure.getDataAs<UInt64ArrayType>(output.createChildPath("Most Populated Bin"));
  REQUIRE(winnerPtr != nullptr);
  REQUIRE(winnerPtr->getNumberOfTuples() == 1);
  REQUIRE(winnerPtr->getNumberOfComponents() == 2);
  const auto winner = std::ranges::max_element(expected);
  REQUIRE(winner != expected.end());
  C02CheckExact(winnerPtr->getDataStoreRef(), std::array<uint64, 2>{static_cast<uint64>(winner - expected.begin()), *winner});
  if(!edges.empty())
  {
    REQUIRE(edges.size() == expected.size() + 1);
    const auto* rangesPtr = dataStructure.getDataAs<Float64ArrayType>(output.createChildPath("Bin Ranges"));
    const auto* modesPtr = dataStructure.getDataAs<NeighborList<float64>>(output.createChildPath("Modal Bin Ranges"));
    REQUIRE(rangesPtr != nullptr);
    REQUIRE(modesPtr != nullptr);
    REQUIRE(rangesPtr->getNumberOfTuples() == expected.size());
    REQUIRE(rangesPtr->getNumberOfComponents() == 2);
    REQUIRE(modesPtr->getNumberOfTuples() == 1);
    for(usize i = 0; i < expected.size(); ++i)
    {
      CAPTURE(i);
      CHECK((*rangesPtr)[2 * i] == edges[i]);
      CHECK((*rangesPtr)[2 * i + 1] == edges[i + 1]);
    }
    CHECK(modesPtr->getList(0) == modes);
  }
  for(usize i = 0; i < expected.size(); ++i)
  {
    CAPTURE(i);
    REQUIRE((*countsPtr)[i] == expected[i]);
  }
}
} // namespace

TEST_CASE("SimplnxCore::ComputeArrayHistogram: numeric range and bin classification", "[SimplnxCore][ComputeArrayHistogram]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  SECTION("A decimal lower edge belongs to the bin that starts there")
  {
    CheckHistogramCounts<float64>(scope, {fixtures::k_Tenths.begin(), fixtures::k_Tenths.end()}, {fixtures::k_TenthCounts.begin(), fixtures::k_TenthCounts.end()}, std::pair{0.0, 1.0},
                                  {0, 0.1, 0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8, 0.9, 1}, {fixtures::k_TenthModes.begin(), fixtures::k_TenthModes.end()});
  }
  SECTION("The first boundary above 2^52 rounds to the next integer")
  {
    // The offsets are i*17/16 rounded to the nearest integer. At 8.5 the even offset is 8.
    constexpr float64 k_Base = 0x1p52;
    std::vector<float64> edges = {0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 11, 12, 13, 14, 15, 16, 17};
    for(auto& edge : edges)
    {
      edge += k_Base;
    }
    CheckHistogramCounts<uint64>(scope, {fixtures::k_Rounded.begin(), fixtures::k_Rounded.end()}, {1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}, std::nullopt, edges,
                                 {k_Base, k_Base + 1, k_Base + 1, k_Base + 2, k_Base + 16, k_Base + 17});
  }
  SECTION("Distinct modes in one bin repeat the same pair")
  {
    CheckHistogramCounts<int32>(scope, {2, 1, 2, 1, 5}, {4, 1}, std::pair{0.0, 8.0}, {0, 4, 8}, {0, 4, 0, 4});
  }
  SECTION("Maximum is in the last automatic bin")
  {
    CheckHistogramCounts<uint8>(scope, {0, 127, 128, 255}, {2, 2});
  }
  SECTION("Bin 900 and out-of-range values")
  {
    std::vector<uint64> expected(1000, 0);
    expected[900] = 1;
    CheckHistogramCounts<uint8>(scope, {fixtures::k_FineBytes.begin(), fixtures::k_FineBytes.end()}, expected, std::pair{0.0, 10.0});
    // UInt16 uses the general classifier for exactly the same native values.
    CheckHistogramCounts<uint16>(scope, {fixtures::k_FineBytes.begin(), fixtures::k_FineBytes.end()}, expected, std::pair{0.0, 10.0});
  }
  SECTION("A value below Min does not wrap into the histogram")
  {
    std::vector<uint64> expected(400, 0);
    expected[0] = 1;
    CheckHistogramCounts<uint8>(scope, {100, 200}, expected, std::pair{200.0, 250.0});
  }
  SECTION("NaN position does not change the histogram")
  {
    const auto nan = std::numeric_limits<float32>::quiet_NaN();
    CheckHistogramCounts<float32>(scope, {nan, 1, 2, 3}, {1, 2});
    CheckHistogramCounts<float32>(scope, {1, nan, 2, 3}, {1, 2});
  }
  SECTION("Fractional custom bounds exclude both tails and admit the interior edge")
  {
    CheckHistogramCounts<int32>(scope, {-1, 0, 1, 2, 3}, {1, 2}, std::pair{-0.5, 2.5});
  }
  SECTION("Wide native integer ranges keep adjacent samples distinct")
  {
    constexpr uint64 k_Max = std::numeric_limits<uint64>::max();
    CheckHistogramCounts<uint64>(scope, {fixtures::k_Adjacent.begin(), fixtures::k_Adjacent.end()}, {1, 1, 2}, std::nullopt, std::vector<float64>(4, 0x1p64), std::vector<float64>(8, 0x1p64));
    CheckHistogramCounts<int64>(scope, {std::numeric_limits<int64>::lowest(), -1, 0, std::numeric_limits<int64>::max()}, {2, 2});
    CheckHistogramCounts<uint64>(scope, {0, k_Max / 2, k_Max / 2 + 1, k_Max}, {2, 2});
    CheckHistogramCounts<int32>(scope, {0, 100000000}, {1, 0, 0, 0, 0, 0, 0, 0, 0, 1});
  }
  SECTION("Exclusive custom upper bound can round to the same double as the last sample")
  {
    constexpr uint64 k_Mid = uint64{1} << 63;
    CheckHistogramCounts<uint64>(scope, {0, k_Mid - 1, k_Mid, std::numeric_limits<uint64>::max()}, {2, 2}, std::pair{0.0, 0x1p64});
    CheckHistogramCounts<uint64>(scope, {k_Mid - 1, k_Mid, k_Mid + 1}, {0, 1}, std::pair{0.0, 0x1p63});
  }
  SECTION("A rounded subtraction cannot move a negative value to the upper half")
  {
    constexpr float64 k_Max = std::numeric_limits<float64>::max();
    CheckHistogramCounts<float64>(scope, {-k_Max, -1, 0, 1, k_Max}, {2, 3});
    constexpr float64 k_Tiny = std::numeric_limits<float64>::denorm_min();
    CheckHistogramCounts<float64>(scope, {0, k_Tiny, 2 * k_Tiny}, {1, 0, 1, 1});
  }
  SECTION("Subnormal midpoint rounds to the even endpoint")
  {
    constexpr float64 k_Unit = std::numeric_limits<float64>::denorm_min();
    // The exact edge is 1.5 units. The stored boundary rounds to 2 units.
    CheckCustomModalHistogram<float64>(scope, {k_Unit, 2 * k_Unit, 2 * k_Unit}, 3 * k_Unit, {1, 2}, {0, 2 * k_Unit, 2 * k_Unit, 3 * k_Unit}, {2 * k_Unit, 3 * k_Unit});
  }
  SECTION("Modes outside the custom bounds contribute no pair")
  {
    CheckCustomModalHistogram<int32>(scope, {-1, -1, 0, 1, 2, 2}, 2.0, {1, 1}, {0, 1, 1, 2}, {});
  }
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: custom limits must be ordered", "[SimplnxCore][ComputeArrayHistogram]")
{
  const float64 maximum = GENERATE(2.0, 1.0);
  DataStructure dataStructure;
  auto args = CreateBinCountHistogramFixture(dataStructure, 2);
  args.insertOrAssign(ComputeArrayHistogramFilter::k_UserDefinedRange_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_MinRange_Key, std::make_any<float64>(2.0));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_MaxRange_Key, std::make_any<float64>(maximum));
  const auto result = ComputeArrayHistogramFilter{}.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().front().code == -57298);
  args.insertOrAssign(ComputeArrayHistogramFilter::k_UserDefinedRange_Key, std::make_any<bool>(false));
  const auto automatic = ComputeArrayHistogramFilter{}.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(automatic.output_actions);
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: constant or no finite selected values", "[SimplnxCore][ComputeArrayHistogram]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const bool constant = GENERATE(false, true);
  const bool custom = GENERATE(false, true);
  CAPTURE(scenario, constant, custom);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure;
  auto* inputPtr = Float64ArrayType::CreateWithStore<DataStore<float64>>(dataStructure, "Input", {6}, {1});
  auto* maskPtr = UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Mask", {6}, {1});
  REQUIRE(inputPtr != nullptr);
  REQUIRE(maskPtr != nullptr);
  const float64 infinity = std::numeric_limits<float64>::infinity();
  const float64 value = constant ? 6.0 : infinity;
  FillArray(*inputPtr, std::vector<float64>{std::numeric_limits<float64>::quiet_NaN(), infinity, -infinity, value, value, 99});
  FillArray(*maskPtr, std::vector<uint8>{1, 1, 1, 1, 1, 0});
  const ComputeArrayHistogramFilter filter;
  auto result = scope.executeFilter(filter, dataStructure, C02HistogramArgs(custom));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  CHECK(result.result.warnings().empty());
  const DataPath output({"Histograms", "\"Input\" Histogram"});
  const auto* rangesPtr = dataStructure.getDataAs<Float64ArrayType>(output.createChildPath("Bin Ranges"));
  const auto* winnerPtr = dataStructure.getDataAs<UInt64ArrayType>(output.createChildPath("Most Populated Bin"));
  const auto* modesPtr = dataStructure.getDataAs<NeighborList<float64>>(output.createChildPath("Modal Bin Ranges"));
  REQUIRE(rangesPtr != nullptr);
  REQUIRE(winnerPtr != nullptr);
  REQUIRE(modesPtr != nullptr);
  REQUIRE(rangesPtr->getNumberOfTuples() == 4);
  REQUIRE(rangesPtr->getNumberOfComponents() == 2);
  if(custom)
  {
    C02CheckExact(rangesPtr->getDataStoreRef(), std::array<float64, 8>{0, 2, 2, 4, 4, 6, 6, 8});
  }
  else
  {
    for(usize i = 0; i < 8; ++i)
    {
      CHECK((constant ? (*rangesPtr)[i] == 6 : std::isnan((*rangesPtr)[i])));
    }
  }
  if(constant)
  {
    C02CheckCounts(dataStructure, custom ? std::array<uint64, 4>{0, 0, 0, 2} : std::array<uint64, 4>{2, 0, 0, 0});
    C02CheckExact(winnerPtr->getDataStoreRef(), std::array<uint64, 2>{custom ? 3U : 0U, 2});
    CHECK(modesPtr->getList(0) == std::vector<float64>{6, custom ? 8.0 : 6.0});
  }
  else
  {
    C02CheckCounts(dataStructure, {0, 0, 0, 0});
    C02CheckExact(winnerPtr->getDataStoreRef(), std::array<uint64, 2>{0, 0});
    CHECK(modesPtr->getList(0).empty());
  }
}

TEMPLATE_TEST_CASE("SimplnxCore::ComputeArrayHistogram: exactly representable bin and modal bounds", "[SimplnxCore][ComputeArrayHistogram]", float64, int32)
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure;
  auto* inputPtr = DataArray<TestType>::template CreateWithStore<DataStore<TestType>>(dataStructure, "Input", {4}, {1});
  REQUIRE(inputPtr != nullptr);
  float64 lower = 0;
  float64 width = 1;
  if constexpr(std::is_floating_point_v<TestType>)
  {
    // At 2^52 the weighted products round. At 2^1023 they overflow without scaling.
    lower = GENERATE(0.0, -25.0, -7.0, 0x1p52, 0x1p1023);
    width = lower == 0x1p1023 ? 0x1p1018 : 1.0;
  }
  CAPTURE(lower, width);
  const auto edgeValue = [&](usize i) { return lower + static_cast<float64>(i) * width; };
  const auto mode = static_cast<TestType>(edgeValue(7));
  FillArray(*inputPtr, std::vector<TestType>{static_cast<TestType>(lower), mode, mode, static_cast<TestType>(edgeValue(25))});

  // Automatic Float64 and custom integer histograms have 25 equal intervals.
  // Rounding 7/25 before scaling it by 25 puts the reported edge above 7.
  auto args = C02HistogramArgs(std::is_integral_v<TestType>);
  args.insertOrAssign(ComputeArrayHistogramFilter::k_UseMask_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_NumberOfBins_Key, std::make_any<int32>(25));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_MaxRange_Key, std::make_any<float64>(25.0));
  const ComputeArrayHistogramFilter filter;
  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  const DataPath output({"Histograms", "\"Input\" Histogram"});
  const auto* rangesPtr = dataStructure.getDataAs<Float64ArrayType>(output.createChildPath("Bin Ranges"));
  const auto* countsPtr = dataStructure.getDataAs<UInt64ArrayType>(output.createChildPath("Bin Counts"));
  const auto* modesPtr = dataStructure.getDataAs<NeighborList<float64>>(output.createChildPath("Modal Bin Ranges"));
  REQUIRE(rangesPtr != nullptr);
  REQUIRE(countsPtr != nullptr);
  REQUIRE(modesPtr != nullptr);
  REQUIRE(countsPtr->getSize() == 25);
  REQUIRE(rangesPtr->getNumberOfTuples() == 25);
  REQUIRE(rangesPtr->getNumberOfComponents() == 2);
  CHECK((*countsPtr)[7] == 2);
  CHECK((*countsPtr)[24] == (std::is_integral_v<TestType> ? 0 : 1));
  for(usize i = 0; i < 25; ++i)
  {
    CAPTURE(i);
    CHECK((*rangesPtr)[2 * i] == edgeValue(i));
    CHECK((*rangesPtr)[2 * i + 1] == edgeValue(i + 1));
  }
  CHECK(modesPtr->getList(0) == std::vector<float64>{edgeValue(7), edgeValue(8)});
}

TEST_CASE("SimplnxCore::ComputeArrayHistogram: finite endpoints with an overflowing span", "[SimplnxCore][ComputeArrayHistogram]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const bool custom = GENERATE(false, true);
  CAPTURE(scenario, custom);
  unit_test::AlgorithmTestScope scope(scenario);

  // Float64 max + lower rounds to upper, although upper - lower overflows.
  constexpr float64 k_Lower = -0x1.8p+971;
  constexpr float64 k_Upper = 0x1.ffffffffffffep+1023;
  DataStructure dataStructure;
  auto* inputPtr = Float64ArrayType::CreateWithStore<DataStore<float64>>(dataStructure, "Input", {4}, {1});
  REQUIRE(inputPtr != nullptr);
  FillArray(*inputPtr, std::vector<float64>{k_Lower, k_Upper / 2, k_Upper / 2, k_Upper});

  auto args = C02HistogramArgs(custom);
  args.insertOrAssign(ComputeArrayHistogramFilter::k_UseMask_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_MinRange_Key, std::make_any<float64>(k_Lower));
  args.insertOrAssign(ComputeArrayHistogramFilter::k_MaxRange_Key, std::make_any<float64>(k_Upper));
  const ComputeArrayHistogramFilter filter;
  const auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  // Upper/2 is just above the midpoint. Only the automatic range includes Upper.
  C02CheckCounts(dataStructure, {1, 0, 2, custom ? 0U : 1U});
  const DataPath output({"Histograms", "\"Input\" Histogram"});
  const auto* winnerPtr = dataStructure.getDataAs<UInt64ArrayType>(output.createChildPath("Most Populated Bin"));
  const auto* rangesPtr = dataStructure.getDataAs<Float64ArrayType>(output.createChildPath("Bin Ranges"));
  const auto* modesPtr = dataStructure.getDataAs<NeighborList<float64>>(output.createChildPath("Modal Bin Ranges"));
  REQUIRE(winnerPtr != nullptr);
  REQUIRE(rangesPtr != nullptr);
  REQUIRE(modesPtr != nullptr);
  C02CheckExact(winnerPtr->getDataStoreRef(), std::array<uint64, 2>{2, 2});

  // Exact rational interpolation at 2/4 and 3/4, rounded once to Float64.
  constexpr float64 k_Start = 0x1.ffffffffffffcp+1022;
  constexpr float64 k_End = 0x1.7fffffffffffep+1023;
  REQUIRE(rangesPtr->getSize() == 8);
  CHECK((*rangesPtr)[4] == k_Start);
  CHECK((*rangesPtr)[5] == k_End);
  CHECK(modesPtr->getList(0) == std::vector<float64>{k_Start, k_End});
}
