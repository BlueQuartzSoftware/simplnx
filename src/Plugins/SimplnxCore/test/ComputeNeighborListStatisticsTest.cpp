#include "SimplnxCore/Filters/ComputeNeighborListStatisticsFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <string>

namespace fs = std::filesystem;
using namespace nx::core;
using namespace nx::core::constants;

TEST_CASE("SimplnxCore::ComputeNeighborListStatisticsFilter: Large integer medians", "[SimplnxCore][ComputeNeighborListStatisticsFilter]")
{
  using FilterType = ComputeNeighborListStatisticsFilter;
  DataStructure dataStructure;
  auto* groupPtr = DataGroup::Create(dataStructure, "Data");
  REQUIRE(groupPtr != nullptr);
  auto* listsPtr = NeighborList<int32>::Create(dataStructure, "Neighbors", ShapeType{3}, groupPtr->getId());
  REQUIRE(listsPtr != nullptr);
  listsPtr->setLists({{2100000000, 2000000000}, {-3, 4}, {}});

  FilterType filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(FilterType::k_InputNeighborListPath_Key, std::make_any<DataPath>(DataPath({"Data", "Neighbors"})));
  for(const auto key : {FilterType::k_FindLength_Key, FilterType::k_FindMinimum_Key, FilterType::k_FindMaximum_Key, FilterType::k_FindMean_Key, FilterType::k_FindStandardDeviation_Key,
                        FilterType::k_FindSummation_Key})
  {
    args.insertOrAssign(key, std::make_any<bool>(false));
  }
  args.insertOrAssign(FilterType::k_FindMedian_Key, std::make_any<bool>(true));
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto* mediansPtr = dataStructure.getDataAs<Float32ArrayType>(DataPath({"Data", "Median"}));
  REQUIRE(mediansPtr != nullptr);
  REQUIRE(RequireTupleCount(mediansPtr->getNumberOfTuples()) == 3);
  CHECK((*mediansPtr)[0] == 2050000000.0F);
  CHECK((*mediansPtr)[1] == 0.5F);
  CHECK((*mediansPtr)[2] == 0.0F);
}

TEST_CASE("SimplnxCore::ComputeNeighborListStatisticsFilter: Single Int64 median rounds once", "[SimplnxCore][ComputeNeighborListStatisticsFilter]")
{
  using FilterType = ComputeNeighborListStatisticsFilter;
  DataStructure dataStructure;
  auto* groupPtr = DataGroup::Create(dataStructure, "Data");
  REQUIRE(groupPtr != nullptr);
  auto* listsPtr = NeighborList<int64>::Create(dataStructure, "Neighbors", ShapeType{3}, groupPtr->getId());
  REQUIRE(listsPtr != nullptr);
  // One integer above the Float32 halfway point rounds up. Converting to Float64 first loses the deciding bit.
  constexpr int64 k_Tie = (int64{1} << 62) + (int64{1} << 38);
  listsPtr->setLists({{k_Tie - 1}, {k_Tie}, {k_Tie + 1}});

  FilterType filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(FilterType::k_InputNeighborListPath_Key, std::make_any<DataPath>(DataPath({"Data", "Neighbors"})));
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto* mediansPtr = dataStructure.getDataAs<Float32ArrayType>(DataPath({"Data", "Median"}));
  REQUIRE(mediansPtr != nullptr);
  REQUIRE(RequireTupleCount(mediansPtr->getNumberOfTuples()) == 3);
  CHECK((*mediansPtr)[0] == 0x1p62F);
  CHECK((*mediansPtr)[1] == 0x1p62F);
  CHECK((*mediansPtr)[2] == 0x1.000002p62F);
  const auto* meansPtr = dataStructure.getDataAs<Float32ArrayType>(DataPath({"Data", "Mean"}));
  const auto* sumsPtr = dataStructure.getDataAs<Float32ArrayType>(DataPath({"Data", "Summation"}));
  REQUIRE(meansPtr != nullptr);
  REQUIRE(sumsPtr != nullptr);
  CHECK((*mediansPtr)[2] == (*meansPtr)[2]);
  CHECK((*mediansPtr)[2] == (*sumsPtr)[2]);
}

TEST_CASE("SimplnxCore::ComputeNeighborListStatisticsFilter: Test Algorithm", "[ComputeNeighborListStatisticsFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure;
  DataGroup* topLevelGroupPtr = DataGroup::Create(dataStructure, "TestData");
  DataPath statsDataPath({"TestData"});
  DataPath inputArrayPath({"TestData", "Neighbor List"});
  std::string length = "Length";
  std::string minimum = "Minimum";
  std::string maximum = "Maximum";
  std::string mean = "Mean";
  std::string median = "Median";
  std::string stdDev = "Standard Deviation";
  std::string summation = "Summation";
  DataPath lengthOutputPath = statsDataPath.createChildPath(length);
  DataPath minimumOutputPath = statsDataPath.createChildPath(minimum);
  DataPath maximumOutputPath = statsDataPath.createChildPath(maximum);
  DataPath meanOutputPath = statsDataPath.createChildPath(mean);
  DataPath medianOutputPath = statsDataPath.createChildPath(median);
  DataPath stdDevOutputPath = statsDataPath.createChildPath(stdDev);
  DataPath summationOutputPath = statsDataPath.createChildPath(summation);

  usize numTuples = 3;
  auto* neighborListPtr = NeighborList<float32>::Create(dataStructure, "Neighbor List", ShapeType{numTuples}, topLevelGroupPtr->getId());
  std::vector<float32> list1 = {117, 875, 1035, 3905, 4214};
  std::vector<float32> list2 = {750, 1905, 1912, 2015, 2586, 3180, 3592, 4041, 4772};
  std::vector<float32> list3 = {309, 775, 2625, 2818, 3061, 3751, 4235, 4817};
  neighborListPtr->setList(0, std::make_shared<std::vector<float32>>(list1));
  neighborListPtr->setList(1, std::make_shared<std::vector<float32>>(list2));
  neighborListPtr->setList(2, std::make_shared<std::vector<float32>>(list3));

  ComputeNeighborListStatisticsFilter filter;
  Arguments args;

  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_FindLength_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_FindMinimum_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_FindMaximum_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_FindMean_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_FindMedian_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_FindStandardDeviation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_FindSummation_Key, std::make_any<bool>(true));

  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_InputNeighborListPath_Key, std::make_any<DataPath>(inputArrayPath));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_LengthName_Key, std::make_any<std::string>(length));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_MinimumName_Key, std::make_any<std::string>(minimum));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_MaximumName_Key, std::make_any<std::string>(maximum));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_MeanName_Key, std::make_any<std::string>(mean));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_MedianName_Key, std::make_any<std::string>(median));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_StandardDeviationName_Key, std::make_any<std::string>(stdDev));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_SummationName_Key, std::make_any<std::string>(summation));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // Check resulting values
  auto* lengthArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(lengthOutputPath);
  REQUIRE(lengthArrayPtr != nullptr);
  auto* minArrayPtr = dataStructure.getDataAs<Float32ArrayType>(minimumOutputPath);
  REQUIRE(minArrayPtr != nullptr);
  auto* maxArrayPtr = dataStructure.getDataAs<Float32ArrayType>(maximumOutputPath);
  REQUIRE(maxArrayPtr != nullptr);
  auto* meanArrayPtr = dataStructure.getDataAs<Float32ArrayType>(meanOutputPath);
  REQUIRE(meanArrayPtr != nullptr);
  auto* medianArrayPtr = dataStructure.getDataAs<Float32ArrayType>(medianOutputPath);
  REQUIRE(medianArrayPtr != nullptr);
  auto* stdArrayPtr = dataStructure.getDataAs<Float32ArrayType>(stdDevOutputPath);
  REQUIRE(stdArrayPtr != nullptr);
  auto* sumArrayPtr = dataStructure.getDataAs<Float32ArrayType>(summationOutputPath);
  REQUIRE(sumArrayPtr != nullptr);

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

  auto meadianVal1 = (*medianArrayPtr)[0];
  auto meadianVal2 = (*medianArrayPtr)[1];
  auto meadianVal3 = (*medianArrayPtr)[2];

  auto stdVal1 = (*stdArrayPtr)[0];
  auto stdVal2 = (*stdArrayPtr)[1];
  auto stdVal3 = (*stdArrayPtr)[2];

  auto sumVal1 = (*sumArrayPtr)[0];
  auto sumVal2 = (*sumArrayPtr)[1];
  auto sumVal3 = (*sumArrayPtr)[2];

  REQUIRE(lengthVal1 == 5);
  REQUIRE(lengthVal2 == 9);
  REQUIRE(lengthVal3 == 8);

  REQUIRE(minVal1 == 117.0f);
  REQUIRE(minVal2 == 750.0f);
  REQUIRE(minVal3 == 309.0f);

  REQUIRE(maxVal1 == 4214.0f);
  REQUIRE(maxVal2 == 4772.0f);
  REQUIRE(maxVal3 == 4817.0f);

  REQUIRE(meanVal1 == 2029.2f);
  REQUIRE(meanVal2 == 2750.33325f);
  REQUIRE(meanVal3 == 2798.875f);

  REQUIRE(meadianVal1 == 1035.0f);
  REQUIRE(meadianVal2 == 2586.0f);
  REQUIRE(meadianVal3 == 2939.5f);

  REQUIRE(stdVal1 == 1689.32507f);
  REQUIRE(stdVal2 == 1184.73706f);
  REQUIRE(stdVal3 == 1476.3418f);

  REQUIRE(sumVal1 == 10146.0f);
  REQUIRE(sumVal2 == 24753.0f);
  REQUIRE(sumVal3 == 22391.0f);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeNeighborListStatisticsFilter: Invalid Input Array", "[ComputeNeighborListStatisticsFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure;
  DataGroup* topLevelGroupPtr = DataGroup::Create(dataStructure, "TestData");
  DataPath statsDataPath({"TestData"});
  DataPath inputArrayPath({"TestData", "Data Array"});
  std::string length = "Length";
  std::string minimum = "Minimum";
  std::string maximum = "Maximum";
  std::string mean = "Mean";
  std::string median = "Median";
  std::string stdDev = "Standard Deviation";
  std::string summation = "Summation";
  DataPath lengthOutputPath = statsDataPath.createChildPath(length);
  DataPath minimumOutputPath = statsDataPath.createChildPath(minimum);
  DataPath maximumOutputPath = statsDataPath.createChildPath(maximum);
  DataPath meanOutputPath = statsDataPath.createChildPath(mean);
  DataPath medianOutputPath = statsDataPath.createChildPath(median);
  DataPath stdDevOutputPath = statsDataPath.createChildPath(stdDev);
  DataPath summationOutputPath = statsDataPath.createChildPath(summation);

  auto dataStore = std::make_unique<DataStore<float32>>(std::vector<usize>{0}, std::vector<usize>{3}, 0.0f);
  auto* dataArrayPtr = DataArray<float32>::Create(dataStructure, "Data Array", std::move(dataStore), topLevelGroupPtr->getId());
  dataArrayPtr->fill(10.0f);

  ComputeNeighborListStatisticsFilter filter;
  Arguments args;

  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_FindLength_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_FindMinimum_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_FindMaximum_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_FindMean_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_FindMedian_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_FindStandardDeviation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_FindSummation_Key, std::make_any<bool>(true));

  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_InputNeighborListPath_Key, std::make_any<DataPath>(inputArrayPath));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_LengthName_Key, std::make_any<std::string>(length));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_MinimumName_Key, std::make_any<std::string>(minimum));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_MaximumName_Key, std::make_any<std::string>(maximum));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_MeanName_Key, std::make_any<std::string>(mean));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_MedianName_Key, std::make_any<std::string>(median));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_StandardDeviationName_Key, std::make_any<std::string>(stdDev));
  args.insertOrAssign(ComputeNeighborListStatisticsFilter::k_SummationName_Key, std::make_any<std::string>(summation));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  REQUIRE(preflightResult.output_actions.invalid());

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  REQUIRE(executeResult.result.invalid());

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeNeighborListStatisticsFilter: SIMPL Backwards Compatibility", "[SimplnxCore][ComputeNeighborListStatisticsFilter][BackwardsCompatibility]")
{
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / "6_5" / "ComputeNeighborListStatisticsFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ComputeNeighborListStatisticsFilter>::uuid);
  CHECK(args.value<bool>(ComputeNeighborListStatisticsFilter::k_FindLength_Key) == true);
  CHECK(args.value<bool>(ComputeNeighborListStatisticsFilter::k_FindMinimum_Key) == true);
  CHECK(args.value<bool>(ComputeNeighborListStatisticsFilter::k_FindMaximum_Key) == true);
  CHECK(args.value<bool>(ComputeNeighborListStatisticsFilter::k_FindMean_Key) == true);
  CHECK(args.value<bool>(ComputeNeighborListStatisticsFilter::k_FindMedian_Key) == true);
  CHECK(args.value<bool>(ComputeNeighborListStatisticsFilter::k_FindStandardDeviation_Key) == true);
  CHECK(args.value<bool>(ComputeNeighborListStatisticsFilter::k_FindSummation_Key) == true);
  CHECK(args.value<DataPath>(ComputeNeighborListStatisticsFilter::k_InputNeighborListPath_Key) == DataPath({"DataContainer", "FeatureData", "NeighborList"}));
  CHECK(args.value<std::string>(ComputeNeighborListStatisticsFilter::k_LengthName_Key) == "Length");
  CHECK(args.value<std::string>(ComputeNeighborListStatisticsFilter::k_MinimumName_Key) == "Minimum");
  CHECK(args.value<std::string>(ComputeNeighborListStatisticsFilter::k_MaximumName_Key) == "Maximum");
  CHECK(args.value<std::string>(ComputeNeighborListStatisticsFilter::k_MeanName_Key) == "Mean");
  CHECK(args.value<std::string>(ComputeNeighborListStatisticsFilter::k_MedianName_Key) == "Median");
  CHECK(args.value<std::string>(ComputeNeighborListStatisticsFilter::k_StandardDeviationName_Key) == "StdDeviation");
  CHECK(args.value<std::string>(ComputeNeighborListStatisticsFilter::k_SummationName_Key) == "Summation");
}
