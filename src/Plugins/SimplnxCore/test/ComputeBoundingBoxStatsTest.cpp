#include "SimplnxCore/Filters/ComputeBoundingBoxStatsFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/UnitTest/CellTupleCountTest.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <catch2/catch.hpp>
#include <nonstd/span.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <numbers>
#include <vector>

using namespace nx::core;
using namespace nx::core::constants;

namespace
{
constexpr StringLiteralType k_Length = "Length";
constexpr StringLiteralType k_Min = "Minimum";
constexpr StringLiteralType k_Max = "Maximum";
constexpr StringLiteralType k_Mean = "Mean";
constexpr StringLiteralType k_Median = "Median";
constexpr StringLiteralType k_Mode = "Mode";
constexpr StringLiteralType k_StdDev = "Standard Deviation";
constexpr StringLiteralType k_Sum = "Summation";
constexpr StringLiteralType k_NumUniqueValues = "NumUniqueValues";
constexpr StringLiteralType k_BoundsHasData = "BoundsHasData";

constexpr StringLiteralType k_GeomName = "ImageGeom";
const DataPath k_GeomPath({k_GeomName});
constexpr StringLiteralType k_CellAMName = "Cell Data";
const DataPath k_CellAMPath = k_GeomPath.createChildPath(k_CellAMName);
const StringLiteralType k_InputArrayName = "Input Data";
const DataPath k_InputArrayPath = k_CellAMPath.createChildPath(k_InputArrayName);
constexpr StringLiteralType k_FeatureAMName = "Feature Data";
const DataPath k_FeatureAMPath = k_GeomPath.createChildPath(k_FeatureAMName);
constexpr StringLiteralType k_UnifiedBoundsName = "Unified Bounds";
const DataPath k_UnifiedBoundsPath = k_FeatureAMPath.createChildPath(k_UnifiedBoundsName);

DataStructure InitializeImageDataStructure()
{
  DataStructure dataStructure;

  ImageGeom* imageGeomPtr = ImageGeom::Create(dataStructure, k_GeomName);
  constexpr std::array<size_t, 3> k_DimsIn = {5, 5, 1};
  imageGeomPtr->setDimensions(k_DimsIn.data());
  REQUIRE(imageGeomPtr->setOrigin({0, 0, 0}).valid());
  REQUIRE(imageGeomPtr->setSpacing({1, 1, 1}).valid());
  std::vector<size_t> dims(3, 0);
  dims[0] = 1;
  dims[1] = 5;
  dims[2] = 5;

  AttributeMatrix* cellAmPtr = AttributeMatrix::Create(dataStructure, k_CellAMName, TupleShapeType::FromStorage(dims), imageGeomPtr->getId());

  Int32ArrayType* inputArrayPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, k_InputArrayName, dims, std::vector<usize>{1}, cellAmPtr->getId());
  (*inputArrayPtr)[0] = 1;
  (*inputArrayPtr)[1] = 2;
  (*inputArrayPtr)[2] = 3;
  (*inputArrayPtr)[3] = 4;
  (*inputArrayPtr)[4] = 5;
  (*inputArrayPtr)[5] = 6;
  (*inputArrayPtr)[6] = 7;
  (*inputArrayPtr)[7] = 8;
  (*inputArrayPtr)[8] = 9;
  (*inputArrayPtr)[9] = 10;
  (*inputArrayPtr)[10] = 11;
  (*inputArrayPtr)[11] = 12;
  (*inputArrayPtr)[12] = 13;
  (*inputArrayPtr)[13] = 14;
  (*inputArrayPtr)[14] = 15;
  (*inputArrayPtr)[15] = 16;
  (*inputArrayPtr)[16] = 17;
  (*inputArrayPtr)[17] = 18;
  (*inputArrayPtr)[18] = 19;
  (*inputArrayPtr)[19] = 20;
  (*inputArrayPtr)[20] = 21;
  (*inputArrayPtr)[21] = 22;
  (*inputArrayPtr)[22] = 23;
  (*inputArrayPtr)[23] = 24;
  (*inputArrayPtr)[24] = 25;

  dims.resize(1);
  dims[0] = 2;
  AttributeMatrix* featureAmPtr = AttributeMatrix::Create(dataStructure, k_FeatureAMName, TupleShapeType::FromStorage(dims), imageGeomPtr->getId());
  Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, k_UnifiedBoundsName, dims, std::vector<usize>{6}, featureAmPtr->getId());

  return dataStructure;
}

template <bool UseFreqV, bool UseModeV>
void FillArgs(Arguments& args)
{
  args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateLength_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateMin_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateMax_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateMean_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateStandardDeviation_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateSummation_Key, std::make_any<bool>(true));
  if constexpr(UseFreqV)
  {
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateUniqueValues_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateMedian_Key, std::make_any<bool>(true));
  }
  if constexpr(UseModeV)
  {
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateMode_Key, std::make_any<bool>(true));
  }

  args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CreateNewAM_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_OutputAMPath_Key, std::make_any<DataPath>(k_FeatureAMPath));

  args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_GeometryPath_Key, std::make_any<DataPath>(k_GeomPath));
  args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_InputArrayPath_Key, std::make_any<DataPath>(k_InputArrayPath));
  args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_UnifiedBoundsPath_Key, std::make_any<DataPath>(k_UnifiedBoundsPath));

  args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_BoundsHasDataName_Key, std::make_any<std::string>(k_BoundsHasData));
  args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_LengthName_Key, std::make_any<std::string>(k_Length));
  args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_MinName_Key, std::make_any<std::string>(k_Min));
  args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_MaxName_Key, std::make_any<std::string>(k_Max));
  args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_MeanName_Key, std::make_any<std::string>(k_Mean));
  args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_StdDevName_Key, std::make_any<std::string>(k_StdDev));
  args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_SummationName_Key, std::make_any<std::string>(k_Sum));
  if constexpr(UseFreqV)
  {
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_NumUniqueValuesName_Key, std::make_any<std::string>(k_NumUniqueValues));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_MedianName_Key, std::make_any<std::string>(k_Median));
  }
  if constexpr(UseModeV)
  {
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_ModeName_Key, std::make_any<std::string>(k_Mode));
  }
}

const std::function<void(Arguments&)> k_FillBaseArgs = [](Arguments& args) { FillArgs<false, false>(args); };
const std::function<void(Arguments&)> k_FillAllExceptModeArgs = [](Arguments& args) { FillArgs<true, false>(args); };
const std::function<void(Arguments&)> k_FillAllArgs = [](Arguments& args) { FillArgs<true, true>(args); };

constexpr usize k_BenchmarkDim = 200;
constexpr usize k_BenchmarkSliceTuples = k_BenchmarkDim * k_BenchmarkDim;
constexpr usize k_BenchmarkNumBounds = 4;
constexpr usize k_BenchmarkBoundsComponents = 6;
constexpr std::array<int32, 5> k_BenchmarkStripeValues = {1, 1, 1, 2, 3};

void BuildBenchmarkDataStructure(DataStructure& dataStructure)
{
  const ShapeType cellTupleShape = {k_BenchmarkDim, k_BenchmarkDim, k_BenchmarkDim};

  auto* imageGeomPtr = ImageGeom::Create(dataStructure, k_GeomName);
  imageGeomPtr->setDimensions({k_BenchmarkDim, k_BenchmarkDim, k_BenchmarkDim});
  REQUIRE(imageGeomPtr->setOrigin({0.0f, 0.0f, 0.0f}).valid());
  REQUIRE(imageGeomPtr->setSpacing({1.0f, 1.0f, 1.0f}).valid());

  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, k_CellAMName, TupleShapeType::FromStorage(cellTupleShape), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);

  auto inputStore = data_store_utilities::CreateDataStore<int32>(dataStructure, k_InputArrayPath, cellTupleShape, {1});
  auto* inputArrayPtr = Int32ArrayType::Create(dataStructure, k_InputArrayName, inputStore, cellAmPtr->getId());
  REQUIRE(inputArrayPtr != nullptr);

  auto sliceBuffer = std::make_unique<int32[]>(k_BenchmarkSliceTuples);
  for(usize y = 0; y < k_BenchmarkDim; y++)
  {
    for(usize x = 0; x < k_BenchmarkDim; x++)
    {
      sliceBuffer[(y * k_BenchmarkDim) + x] = k_BenchmarkStripeValues[x % k_BenchmarkStripeValues.size()];
    }
  }
  for(usize z = 0; z < k_BenchmarkDim; z++)
  {
    auto inputStoreWriteResult = inputStore->copyFromBuffer(z * k_BenchmarkSliceTuples, nonstd::span<const int32>(sliceBuffer.get(), k_BenchmarkSliceTuples));
    SIMPLNX_RESULT_REQUIRE_VALID(inputStoreWriteResult);
  }

  auto* featureAmPtr = AttributeMatrix::Create(dataStructure, k_FeatureAMName, TupleShapeType({k_BenchmarkNumBounds}), imageGeomPtr->getId());
  auto boundsStore = data_store_utilities::CreateDataStore<float32>(dataStructure, k_UnifiedBoundsPath, {k_BenchmarkNumBounds}, {k_BenchmarkBoundsComponents});
  auto* boundsArrayPtr = Float32ArrayType::Create(dataStructure, k_UnifiedBoundsName, boundsStore, featureAmPtr->getId());
  REQUIRE(boundsArrayPtr != nullptr);

  const std::array<float32, k_BenchmarkNumBounds * k_BenchmarkBoundsComponents> bounds = {
      0.0f,   0.0f,   0.0f,   200.0f, 200.0f, 200.0f, // Full volume
      50.0f,  40.0f,  25.0f,  150.0f, 160.0f, 175.0f, // Aligned interior
      2.0f,   20.0f,  30.0f,  8.0f,   180.0f, 190.0f, // Unaligned interior
      -20.0f, -20.0f, -20.0f, -1.0f,  -1.0f,  -1.0f   // Empty outside bound
  };
  auto boundsStoreWriteResult = boundsStore->copyFromBuffer(0, nonstd::span<const float32>(bounds.data(), bounds.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(boundsStoreWriteResult);
}
} // namespace

TEST_CASE("SimplnxCore::ComputeBoundingBoxStatsFilter: Test All Stats - Two Overlapping Bounds", "[SimplnxCore][ComputeBoundingBoxStatsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure = ::InitializeImageDataStructure();

  // Configure the unified bounds array.
  {
    auto& unifiedBounds = dataStructure.getDataRefAs<Float32ArrayType>(k_UnifiedBoundsPath);
    unifiedBounds[0] = 0.0f;
    unifiedBounds[1] = 0.0f;
    unifiedBounds[2] = 0.0f;
    unifiedBounds[3] = 3.0f;
    unifiedBounds[4] = 3.0f;
    unifiedBounds[5] = 1.0f;
    unifiedBounds[6] = 2.0f;
    unifiedBounds[7] = 2.0f;
    unifiedBounds[8] = 0.0f;
    unifiedBounds[9] = 5.0f;
    unifiedBounds[10] = 5.0f;
    unifiedBounds[11] = 1.0f;
  }

  {
    ComputeBoundingBoxStatsFilter filter;

    Arguments args;
    k_FillAllArgs(args);

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  // Compare the generated values.
  {
    auto* lengthArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(k_FeatureAMPath.createChildPath(k_Length));
    REQUIRE(lengthArrayPtr != nullptr);
    auto* minArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_Min));
    REQUIRE(minArrayPtr != nullptr);
    auto* maxArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_Max));
    REQUIRE(maxArrayPtr != nullptr);
    auto* meanArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Mean));
    REQUIRE(meanArrayPtr != nullptr);
    auto* medianArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Median));
    REQUIRE(medianArrayPtr != nullptr);
    auto* modeArrayPtr = dataStructure.getDataAs<NeighborList<int32>>(k_FeatureAMPath.createChildPath(k_Mode));
    REQUIRE(modeArrayPtr != nullptr);
    auto* stdArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_StdDev));
    REQUIRE(stdArrayPtr != nullptr);
    auto* sumArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Sum));
    REQUIRE(sumArrayPtr != nullptr);
    auto* numUniqueValuesArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_NumUniqueValues));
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
    REQUIRE(maxVal == 13);
    REQUIRE(modeVals.size() == 9);
    REQUIRE(modeVals[0] == 1);
    REQUIRE(std::fabs(sumVal - 63.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(meanVal - 7.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal - 7.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stdVal - 4.17f) < unit_test::k_Epsilon);
    REQUIRE(numUnique == 9);

    lengthVal = (*lengthArrayPtr)[1];
    minVal = (*minArrayPtr)[1];
    maxVal = (*maxArrayPtr)[1];
    meanVal = (*meanArrayPtr)[1];
    medianVal = (*medianArrayPtr)[1];
    modeVals = (*modeArrayPtr).getList(1);
    stdVal = (*stdArrayPtr)[1];
    stdVal = std::ceil(stdVal * 100.0f) / 100.0f; // round value to 2 decimal places
    sumVal = (*sumArrayPtr)[1];
    numUnique = (*numUniqueValuesArrayPtr)[1];

    REQUIRE(lengthVal == 9);
    REQUIRE(minVal == 13);
    REQUIRE(maxVal == 25);
    REQUIRE(modeVals.size() == 9);
    REQUIRE(modeVals[0] == 13);
    REQUIRE(std::fabs(sumVal - 171.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(meanVal - 19.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal - 19.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stdVal - 4.17f) < unit_test::k_Epsilon);
    REQUIRE(numUnique == 9);
  }
}

TEST_CASE("SimplnxCore::ComputeBoundingBoxStatsFilter: Test All Stats Except Mode - Two Overlapping Bounds", "[SimplnxCore][ComputeBoundingBoxStatsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure = ::InitializeImageDataStructure();

  // Configure the unified bounds array.
  {
    auto& unifiedBounds = dataStructure.getDataRefAs<Float32ArrayType>(k_UnifiedBoundsPath);
    unifiedBounds[0] = 0.0f;
    unifiedBounds[1] = 0.0f;
    unifiedBounds[2] = 0.0f;
    unifiedBounds[3] = 3.0f;
    unifiedBounds[4] = 3.0f;
    unifiedBounds[5] = 1.0f;
    unifiedBounds[6] = 2.0f;
    unifiedBounds[7] = 2.0f;
    unifiedBounds[8] = 0.0f;
    unifiedBounds[9] = 5.0f;
    unifiedBounds[10] = 5.0f;
    unifiedBounds[11] = 1.0f;
  }

  {
    ComputeBoundingBoxStatsFilter filter;

    Arguments args;
    k_FillAllExceptModeArgs(args);

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  // Compare the generated values.
  {
    auto* lengthArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(k_FeatureAMPath.createChildPath(k_Length));
    REQUIRE(lengthArrayPtr != nullptr);
    auto* minArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_Min));
    REQUIRE(minArrayPtr != nullptr);
    auto* maxArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_Max));
    REQUIRE(maxArrayPtr != nullptr);
    auto* meanArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Mean));
    REQUIRE(meanArrayPtr != nullptr);
    auto* medianArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Median));
    REQUIRE(medianArrayPtr != nullptr);
    auto* modeArrayPtr = dataStructure.getDataAs<NeighborList<int32>>(k_FeatureAMPath.createChildPath(k_Mode));
    REQUIRE(modeArrayPtr == nullptr);
    auto* stdArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_StdDev));
    REQUIRE(stdArrayPtr != nullptr);
    auto* sumArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Sum));
    REQUIRE(sumArrayPtr != nullptr);
    auto* numUniqueValuesArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_NumUniqueValues));
    REQUIRE(numUniqueValuesArrayPtr != nullptr);

    auto lengthVal = (*lengthArrayPtr)[0];
    auto minVal = (*minArrayPtr)[0];
    auto maxVal = (*maxArrayPtr)[0];
    auto meanVal = (*meanArrayPtr)[0];
    auto medianVal = (*medianArrayPtr)[0];
    auto stdVal = (*stdArrayPtr)[0];
    stdVal = std::ceil(stdVal * 100.0f) / 100.0f; // round value to 2 decimal places
    auto sumVal = (*sumArrayPtr)[0];
    auto numUnique = (*numUniqueValuesArrayPtr)[0];

    REQUIRE(lengthVal == 9);
    REQUIRE(minVal == 1);
    REQUIRE(maxVal == 13);
    REQUIRE(std::fabs(sumVal - 63.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(meanVal - 7.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal - 7.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stdVal - 4.17f) < unit_test::k_Epsilon);
    REQUIRE(numUnique == 9);

    lengthVal = (*lengthArrayPtr)[1];
    minVal = (*minArrayPtr)[1];
    maxVal = (*maxArrayPtr)[1];
    meanVal = (*meanArrayPtr)[1];
    medianVal = (*medianArrayPtr)[1];
    stdVal = (*stdArrayPtr)[1];
    stdVal = std::ceil(stdVal * 100.0f) / 100.0f; // round value to 2 decimal places
    sumVal = (*sumArrayPtr)[1];
    numUnique = (*numUniqueValuesArrayPtr)[1];

    REQUIRE(lengthVal == 9);
    REQUIRE(minVal == 13);
    REQUIRE(maxVal == 25);
    REQUIRE(std::fabs(sumVal - 171.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(meanVal - 19.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal - 19.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stdVal - 4.17f) < unit_test::k_Epsilon);
    REQUIRE(numUnique == 9);
  }
}

TEST_CASE("SimplnxCore::ComputeBoundingBoxStatsFilter: Test Base Stats - Two Overlapping Bounds", "[SimplnxCore][ComputeBoundingBoxStatsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure = ::InitializeImageDataStructure();

  // Configure the unified bounds array.
  {
    auto& unifiedBounds = dataStructure.getDataRefAs<Float32ArrayType>(k_UnifiedBoundsPath);
    unifiedBounds[0] = 0.0f;
    unifiedBounds[1] = 0.0f;
    unifiedBounds[2] = 0.0f;
    unifiedBounds[3] = 3.0f;
    unifiedBounds[4] = 3.0f;
    unifiedBounds[5] = 1.0f;
    unifiedBounds[6] = 2.0f;
    unifiedBounds[7] = 2.0f;
    unifiedBounds[8] = 0.0f;
    unifiedBounds[9] = 5.0f;
    unifiedBounds[10] = 5.0f;
    unifiedBounds[11] = 1.0f;
  }

  {
    ComputeBoundingBoxStatsFilter filter;

    Arguments args;
    k_FillBaseArgs(args);

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  // Compare the generated values.
  {
    auto* lengthArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(k_FeatureAMPath.createChildPath(k_Length));
    REQUIRE(lengthArrayPtr != nullptr);
    auto* minArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_Min));
    REQUIRE(minArrayPtr != nullptr);
    auto* maxArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_Max));
    REQUIRE(maxArrayPtr != nullptr);
    auto* meanArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Mean));
    REQUIRE(meanArrayPtr != nullptr);
    auto* medianArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Median));
    REQUIRE(medianArrayPtr == nullptr);
    auto* modeArrayPtr = dataStructure.getDataAs<NeighborList<int32>>(k_FeatureAMPath.createChildPath(k_Mode));
    REQUIRE(modeArrayPtr == nullptr);
    auto* stdArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_StdDev));
    REQUIRE(stdArrayPtr != nullptr);
    auto* sumArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Sum));
    REQUIRE(sumArrayPtr != nullptr);
    auto* numUniqueValuesArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_NumUniqueValues));
    REQUIRE(numUniqueValuesArrayPtr == nullptr);

    auto lengthVal = (*lengthArrayPtr)[0];
    auto minVal = (*minArrayPtr)[0];
    auto maxVal = (*maxArrayPtr)[0];
    auto meanVal = (*meanArrayPtr)[0];
    auto stdVal = (*stdArrayPtr)[0];
    stdVal = std::ceil(stdVal * 100.0f) / 100.0f; // round value to 2 decimal places
    auto sumVal = (*sumArrayPtr)[0];

    REQUIRE(lengthVal == 9);
    REQUIRE(minVal == 1);
    REQUIRE(maxVal == 13);
    REQUIRE(std::fabs(sumVal - 63.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(meanVal - 7.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stdVal - 4.17f) < unit_test::k_Epsilon);

    lengthVal = (*lengthArrayPtr)[1];
    minVal = (*minArrayPtr)[1];
    maxVal = (*maxArrayPtr)[1];
    meanVal = (*meanArrayPtr)[1];
    stdVal = (*stdArrayPtr)[1];
    stdVal = std::ceil(stdVal * 100.0f) / 100.0f; // round value to 2 decimal places
    sumVal = (*sumArrayPtr)[1];

    REQUIRE(lengthVal == 9);
    REQUIRE(minVal == 13);
    REQUIRE(maxVal == 25);
    REQUIRE(std::fabs(sumVal - 171.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(meanVal - 19.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stdVal - 4.17f) < unit_test::k_Epsilon);
  }
}

TEST_CASE("SimplnxCore::ComputeBoundingBoxStatsFilter: Test All Stats - Two Isolated Bounds - Box Bounds Checking", "[SimplnxCore][ComputeBoundingBoxStatsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure = ::InitializeImageDataStructure();

  // Configure the unified bounds array.
  {
    auto& unifiedBounds = dataStructure.getDataRefAs<Float32ArrayType>(k_UnifiedBoundsPath);
    unifiedBounds[0] = -1.0f;
    unifiedBounds[1] = -1.0f;
    unifiedBounds[2] = 0.0f;
    unifiedBounds[3] = 2.0f;
    unifiedBounds[4] = 2.0f;
    unifiedBounds[5] = 1.0f;
    unifiedBounds[6] = 3.0f;
    unifiedBounds[7] = 3.0f;
    unifiedBounds[8] = 0.0f;
    unifiedBounds[9] = 7.0f;
    unifiedBounds[10] = 7.0f;
    unifiedBounds[11] = 1.0f;
  }

  {
    ComputeBoundingBoxStatsFilter filter;

    Arguments args;
    k_FillAllArgs(args);

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  // Compare the generated values.
  {
    auto* lengthArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(k_FeatureAMPath.createChildPath(k_Length));
    REQUIRE(lengthArrayPtr != nullptr);
    auto* minArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_Min));
    REQUIRE(minArrayPtr != nullptr);
    auto* maxArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_Max));
    REQUIRE(maxArrayPtr != nullptr);
    auto* meanArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Mean));
    REQUIRE(meanArrayPtr != nullptr);
    auto* medianArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Median));
    REQUIRE(medianArrayPtr != nullptr);
    auto* modeArrayPtr = dataStructure.getDataAs<NeighborList<int32>>(k_FeatureAMPath.createChildPath(k_Mode));
    REQUIRE(modeArrayPtr != nullptr);
    auto* stdArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_StdDev));
    REQUIRE(stdArrayPtr != nullptr);
    auto* sumArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Sum));
    REQUIRE(sumArrayPtr != nullptr);
    auto* numUniqueValuesArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_NumUniqueValues));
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

    REQUIRE(lengthVal == 4);
    REQUIRE(minVal == 1);
    REQUIRE(maxVal == 7);
    REQUIRE(modeVals.size() == 4);
    REQUIRE(modeVals[0] == 1);
    REQUIRE(std::fabs(sumVal - 16.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(meanVal - 4.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal - 4.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stdVal - 2.55f) < unit_test::k_Epsilon);
    REQUIRE(numUnique == 4);

    lengthVal = (*lengthArrayPtr)[1];
    minVal = (*minArrayPtr)[1];
    maxVal = (*maxArrayPtr)[1];
    meanVal = (*meanArrayPtr)[1];
    medianVal = (*medianArrayPtr)[1];
    modeVals = (*modeArrayPtr).getList(1);
    stdVal = (*stdArrayPtr)[1];
    stdVal = std::ceil(stdVal * 100.0f) / 100.0f; // round value to 2 decimal places
    sumVal = (*sumArrayPtr)[1];
    numUnique = (*numUniqueValuesArrayPtr)[1];

    REQUIRE(lengthVal == 4);
    REQUIRE(minVal == 19);
    REQUIRE(maxVal == 25);
    REQUIRE(modeVals.size() == 4);
    REQUIRE(modeVals[0] == 19);
    REQUIRE(std::fabs(sumVal - 88.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(meanVal - 22.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal - 22.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stdVal - 2.55f) < unit_test::k_Epsilon);
    REQUIRE(numUnique == 4);
  }
}

TEST_CASE("SimplnxCore::ComputeBoundingBoxStatsFilter: Test All Stats Except Mode - Two Isolated Bounds - Box Bounds Checking", "[SimplnxCore][ComputeBoundingBoxStatsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure = ::InitializeImageDataStructure();

  // Configure the unified bounds array.
  {
    auto& unifiedBounds = dataStructure.getDataRefAs<Float32ArrayType>(k_UnifiedBoundsPath);
    unifiedBounds[0] = -1.0f;
    unifiedBounds[1] = -1.0f;
    unifiedBounds[2] = 0.0f;
    unifiedBounds[3] = 2.0f;
    unifiedBounds[4] = 2.0f;
    unifiedBounds[5] = 1.0f;
    unifiedBounds[6] = 3.0f;
    unifiedBounds[7] = 3.0f;
    unifiedBounds[8] = 0.0f;
    unifiedBounds[9] = 7.0f;
    unifiedBounds[10] = 7.0f;
    unifiedBounds[11] = 1.0f;
  }

  {
    ComputeBoundingBoxStatsFilter filter;

    Arguments args;
    k_FillAllExceptModeArgs(args);

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  // Compare the generated values.
  {
    auto* lengthArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(k_FeatureAMPath.createChildPath(k_Length));
    REQUIRE(lengthArrayPtr != nullptr);
    auto* minArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_Min));
    REQUIRE(minArrayPtr != nullptr);
    auto* maxArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_Max));
    REQUIRE(maxArrayPtr != nullptr);
    auto* meanArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Mean));
    REQUIRE(meanArrayPtr != nullptr);
    auto* medianArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Median));
    REQUIRE(medianArrayPtr != nullptr);
    auto* modeArrayPtr = dataStructure.getDataAs<NeighborList<int32>>(k_FeatureAMPath.createChildPath(k_Mode));
    REQUIRE(modeArrayPtr == nullptr);
    auto* stdArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_StdDev));
    REQUIRE(stdArrayPtr != nullptr);
    auto* sumArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Sum));
    REQUIRE(sumArrayPtr != nullptr);
    auto* numUniqueValuesArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_NumUniqueValues));
    REQUIRE(numUniqueValuesArrayPtr != nullptr);

    auto lengthVal = (*lengthArrayPtr)[0];
    auto minVal = (*minArrayPtr)[0];
    auto maxVal = (*maxArrayPtr)[0];
    auto meanVal = (*meanArrayPtr)[0];
    auto medianVal = (*medianArrayPtr)[0];
    auto stdVal = (*stdArrayPtr)[0];
    stdVal = std::ceil(stdVal * 100.0f) / 100.0f; // round value to 2 decimal places
    auto sumVal = (*sumArrayPtr)[0];
    auto numUnique = (*numUniqueValuesArrayPtr)[0];

    REQUIRE(lengthVal == 4);
    REQUIRE(minVal == 1);
    REQUIRE(maxVal == 7);
    REQUIRE(std::fabs(sumVal - 16.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(meanVal - 4.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal - 4.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stdVal - 2.55f) < unit_test::k_Epsilon);
    REQUIRE(numUnique == 4);

    lengthVal = (*lengthArrayPtr)[1];
    minVal = (*minArrayPtr)[1];
    maxVal = (*maxArrayPtr)[1];
    meanVal = (*meanArrayPtr)[1];
    medianVal = (*medianArrayPtr)[1];
    stdVal = (*stdArrayPtr)[1];
    stdVal = std::ceil(stdVal * 100.0f) / 100.0f; // round value to 2 decimal places
    sumVal = (*sumArrayPtr)[1];
    numUnique = (*numUniqueValuesArrayPtr)[1];

    REQUIRE(lengthVal == 4);
    REQUIRE(minVal == 19);
    REQUIRE(maxVal == 25);
    REQUIRE(std::fabs(sumVal - 88.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(meanVal - 22.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal - 22.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stdVal - 2.55f) < unit_test::k_Epsilon);
    REQUIRE(numUnique == 4);
  }
}

TEST_CASE("SimplnxCore::ComputeBoundingBoxStatsFilter: Test Base Stats - Two Isolated Bounds - Box Bounds Checking", "[SimplnxCore][ComputeBoundingBoxStatsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure = ::InitializeImageDataStructure();

  // Configure the unified bounds array.
  {
    auto& unifiedBounds = dataStructure.getDataRefAs<Float32ArrayType>(k_UnifiedBoundsPath);
    unifiedBounds[0] = -1.0f;
    unifiedBounds[1] = -1.0f;
    unifiedBounds[2] = 0.0f;
    unifiedBounds[3] = 2.0f;
    unifiedBounds[4] = 2.0f;
    unifiedBounds[5] = 1.0f;
    unifiedBounds[6] = 3.0f;
    unifiedBounds[7] = 3.0f;
    unifiedBounds[8] = 0.0f;
    unifiedBounds[9] = 7.0f;
    unifiedBounds[10] = 7.0f;
    unifiedBounds[11] = 1.0f;
  }

  {
    ComputeBoundingBoxStatsFilter filter;

    Arguments args;
    k_FillBaseArgs(args);

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  // Compare the generated values.
  {
    auto* lengthArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(k_FeatureAMPath.createChildPath(k_Length));
    REQUIRE(lengthArrayPtr != nullptr);
    auto* minArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_Min));
    REQUIRE(minArrayPtr != nullptr);
    auto* maxArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_Max));
    REQUIRE(maxArrayPtr != nullptr);
    auto* meanArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Mean));
    REQUIRE(meanArrayPtr != nullptr);
    auto* medianArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Median));
    REQUIRE(medianArrayPtr == nullptr);
    auto* modeArrayPtr = dataStructure.getDataAs<NeighborList<int32>>(k_FeatureAMPath.createChildPath(k_Mode));
    REQUIRE(modeArrayPtr == nullptr);
    auto* stdArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_StdDev));
    REQUIRE(stdArrayPtr != nullptr);
    auto* sumArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Sum));
    REQUIRE(sumArrayPtr != nullptr);
    auto* numUniqueValuesArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_NumUniqueValues));
    REQUIRE(numUniqueValuesArrayPtr == nullptr);

    auto lengthVal = (*lengthArrayPtr)[0];
    auto minVal = (*minArrayPtr)[0];
    auto maxVal = (*maxArrayPtr)[0];
    auto meanVal = (*meanArrayPtr)[0];
    auto stdVal = (*stdArrayPtr)[0];
    stdVal = std::ceil(stdVal * 100.0f) / 100.0f; // round value to 2 decimal places
    auto sumVal = (*sumArrayPtr)[0];

    REQUIRE(lengthVal == 4);
    REQUIRE(minVal == 1);
    REQUIRE(maxVal == 7);
    REQUIRE(std::fabs(sumVal - 16.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(meanVal - 4.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stdVal - 2.55f) < unit_test::k_Epsilon);

    lengthVal = (*lengthArrayPtr)[1];
    minVal = (*minArrayPtr)[1];
    maxVal = (*maxArrayPtr)[1];
    meanVal = (*meanArrayPtr)[1];
    stdVal = (*stdArrayPtr)[1];
    stdVal = std::ceil(stdVal * 100.0f) / 100.0f; // round value to 2 decimal places
    sumVal = (*sumArrayPtr)[1];

    REQUIRE(lengthVal == 4);
    REQUIRE(minVal == 19);
    REQUIRE(maxVal == 25);
    REQUIRE(std::fabs(sumVal - 88.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(meanVal - 22.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stdVal - 2.55f) < unit_test::k_Epsilon);
  }
}

TEST_CASE("SimplnxCore::ComputeBoundingBoxStatsFilter: Test All Stats - 1 Empty Bound - 1 In Bound", "[SimplnxCore][ComputeBoundingBoxStatsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure = ::InitializeImageDataStructure();

  // Configure the unified bounds array.
  {
    auto& unifiedBounds = dataStructure.getDataRefAs<Float32ArrayType>(k_UnifiedBoundsPath);
    unifiedBounds[0] = 0.0f;
    unifiedBounds[1] = 0.0f;
    unifiedBounds[2] = 0.0f;
    unifiedBounds[3] = 3.0f;
    unifiedBounds[4] = 3.0f;
    unifiedBounds[5] = 1.0f;
    unifiedBounds[6] = -40.0f;
    unifiedBounds[7] = -40.0f;
    unifiedBounds[8] = -40.0f;
    unifiedBounds[9] = -1.0f;
    unifiedBounds[10] = -1.0f;
    unifiedBounds[11] = -1.0f;
  }

  {
    ComputeBoundingBoxStatsFilter filter;

    Arguments args;
    k_FillAllArgs(args);

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  // Compare the generated values.
  {
    auto* boundsHasDataArrayPtr = dataStructure.getDataAs<BoolArrayType>(k_FeatureAMPath.createChildPath(k_BoundsHasData));
    REQUIRE(boundsHasDataArrayPtr != nullptr);
    auto* lengthArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(k_FeatureAMPath.createChildPath(k_Length));
    REQUIRE(lengthArrayPtr != nullptr);
    auto* minArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_Min));
    REQUIRE(minArrayPtr != nullptr);
    auto* maxArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_Max));
    REQUIRE(maxArrayPtr != nullptr);
    auto* meanArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Mean));
    REQUIRE(meanArrayPtr != nullptr);
    auto* medianArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Median));
    REQUIRE(medianArrayPtr != nullptr);
    auto* modeArrayPtr = dataStructure.getDataAs<NeighborList<int32>>(k_FeatureAMPath.createChildPath(k_Mode));
    REQUIRE(modeArrayPtr != nullptr);
    auto* stdArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_StdDev));
    REQUIRE(stdArrayPtr != nullptr);
    auto* sumArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Sum));
    REQUIRE(sumArrayPtr != nullptr);
    auto* numUniqueValuesArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_NumUniqueValues));
    REQUIRE(numUniqueValuesArrayPtr != nullptr);

    auto boundHasDataVal = (*boundsHasDataArrayPtr)[0];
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

    REQUIRE(boundHasDataVal);
    REQUIRE(lengthVal == 9);
    REQUIRE(minVal == 1);
    REQUIRE(maxVal == 13);
    REQUIRE(modeVals.size() == 9);
    REQUIRE(modeVals[0] == 1);
    REQUIRE(std::fabs(sumVal - 63.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(meanVal - 7.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal - 7.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stdVal - 4.17f) < unit_test::k_Epsilon);
    REQUIRE(numUnique == 9);

    boundHasDataVal = (*boundsHasDataArrayPtr)[1];
    lengthVal = (*lengthArrayPtr)[1];

    REQUIRE(!boundHasDataVal);
    REQUIRE(lengthVal == 0);
  }
}

TEST_CASE("SimplnxCore::ComputeBoundingBoxStatsFilter: Test All Except Mode Stats - 1 Empty Bound - 1 In Bound", "[SimplnxCore][ComputeBoundingBoxStatsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure = ::InitializeImageDataStructure();

  // Configure the unified bounds array.
  {
    auto& unifiedBounds = dataStructure.getDataRefAs<Float32ArrayType>(k_UnifiedBoundsPath);
    unifiedBounds[0] = 0.0f;
    unifiedBounds[1] = 0.0f;
    unifiedBounds[2] = 0.0f;
    unifiedBounds[3] = 3.0f;
    unifiedBounds[4] = 3.0f;
    unifiedBounds[5] = 1.0f;
    unifiedBounds[6] = -40.0f;
    unifiedBounds[7] = -40.0f;
    unifiedBounds[8] = -40.0f;
    unifiedBounds[9] = -1.0f;
    unifiedBounds[10] = -1.0f;
    unifiedBounds[11] = -1.0f;
  }

  {
    ComputeBoundingBoxStatsFilter filter;

    Arguments args;
    k_FillAllExceptModeArgs(args);

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  // Compare the generated values.
  {
    auto* boundsHasDataArrayPtr = dataStructure.getDataAs<BoolArrayType>(k_FeatureAMPath.createChildPath(k_BoundsHasData));
    REQUIRE(boundsHasDataArrayPtr != nullptr);
    auto* lengthArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(k_FeatureAMPath.createChildPath(k_Length));
    REQUIRE(lengthArrayPtr != nullptr);
    auto* minArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_Min));
    REQUIRE(minArrayPtr != nullptr);
    auto* maxArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_Max));
    REQUIRE(maxArrayPtr != nullptr);
    auto* meanArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Mean));
    REQUIRE(meanArrayPtr != nullptr);
    auto* medianArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Median));
    REQUIRE(medianArrayPtr != nullptr);
    auto* modeArrayPtr = dataStructure.getDataAs<NeighborList<int32>>(k_FeatureAMPath.createChildPath(k_Mode));
    REQUIRE(modeArrayPtr == nullptr);
    auto* stdArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_StdDev));
    REQUIRE(stdArrayPtr != nullptr);
    auto* sumArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Sum));
    REQUIRE(sumArrayPtr != nullptr);
    auto* numUniqueValuesArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_NumUniqueValues));
    REQUIRE(numUniqueValuesArrayPtr != nullptr);

    auto boundHasDataVal = (*boundsHasDataArrayPtr)[0];
    auto lengthVal = (*lengthArrayPtr)[0];
    auto minVal = (*minArrayPtr)[0];
    auto maxVal = (*maxArrayPtr)[0];
    auto meanVal = (*meanArrayPtr)[0];
    auto medianVal = (*medianArrayPtr)[0];
    auto stdVal = (*stdArrayPtr)[0];
    stdVal = std::ceil(stdVal * 100.0f) / 100.0f; // round value to 2 decimal places
    auto sumVal = (*sumArrayPtr)[0];
    auto numUnique = (*numUniqueValuesArrayPtr)[0];

    REQUIRE(boundHasDataVal);
    REQUIRE(lengthVal == 9);
    REQUIRE(minVal == 1);
    REQUIRE(maxVal == 13);
    REQUIRE(std::fabs(sumVal - 63.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(meanVal - 7.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(medianVal - 7.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stdVal - 4.17f) < unit_test::k_Epsilon);
    REQUIRE(numUnique == 9);

    boundHasDataVal = (*boundsHasDataArrayPtr)[1];
    lengthVal = (*lengthArrayPtr)[1];

    REQUIRE(!boundHasDataVal);
    REQUIRE(lengthVal == 0);
  }
}

TEST_CASE("SimplnxCore::ComputeBoundingBoxStatsFilter: Test Base Stats - 1 Empty Bound - 1 In Bound", "[SimplnxCore][ComputeBoundingBoxStatsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure = ::InitializeImageDataStructure();

  // Configure the unified bounds array.
  {
    auto& unifiedBounds = dataStructure.getDataRefAs<Float32ArrayType>(k_UnifiedBoundsPath);
    unifiedBounds[0] = 0.0f;
    unifiedBounds[1] = 0.0f;
    unifiedBounds[2] = 0.0f;
    unifiedBounds[3] = 3.0f;
    unifiedBounds[4] = 3.0f;
    unifiedBounds[5] = 1.0f;
    unifiedBounds[6] = -40.0f;
    unifiedBounds[7] = -40.0f;
    unifiedBounds[8] = -40.0f;
    unifiedBounds[9] = -1.0f;
    unifiedBounds[10] = -1.0f;
    unifiedBounds[11] = -1.0f;
  }

  {
    ComputeBoundingBoxStatsFilter filter;

    Arguments args;
    k_FillBaseArgs(args);

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  // Compare the generated values.
  {
    auto* boundsHasDataArrayPtr = dataStructure.getDataAs<BoolArrayType>(k_FeatureAMPath.createChildPath(k_BoundsHasData));
    REQUIRE(boundsHasDataArrayPtr != nullptr);
    auto* lengthArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(k_FeatureAMPath.createChildPath(k_Length));
    REQUIRE(lengthArrayPtr != nullptr);
    auto* minArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_Min));
    REQUIRE(minArrayPtr != nullptr);
    auto* maxArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_Max));
    REQUIRE(maxArrayPtr != nullptr);
    auto* meanArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Mean));
    REQUIRE(meanArrayPtr != nullptr);
    auto* medianArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Median));
    REQUIRE(medianArrayPtr == nullptr);
    auto* modeArrayPtr = dataStructure.getDataAs<NeighborList<int32>>(k_FeatureAMPath.createChildPath(k_Mode));
    REQUIRE(modeArrayPtr == nullptr);
    auto* stdArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_StdDev));
    REQUIRE(stdArrayPtr != nullptr);
    auto* sumArrayPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Sum));
    REQUIRE(sumArrayPtr != nullptr);
    auto* numUniqueValuesArrayPtr = dataStructure.getDataAs<Int32ArrayType>(k_FeatureAMPath.createChildPath(k_NumUniqueValues));
    REQUIRE(numUniqueValuesArrayPtr == nullptr);

    auto boundHasDataVal = (*boundsHasDataArrayPtr)[0];
    auto lengthVal = (*lengthArrayPtr)[0];
    auto minVal = (*minArrayPtr)[0];
    auto maxVal = (*maxArrayPtr)[0];
    auto meanVal = (*meanArrayPtr)[0];
    auto stdVal = (*stdArrayPtr)[0];
    stdVal = std::ceil(stdVal * 100.0f) / 100.0f; // round value to 2 decimal places
    auto sumVal = (*sumArrayPtr)[0];

    REQUIRE(boundHasDataVal);
    REQUIRE(lengthVal == 9);
    REQUIRE(minVal == 1);
    REQUIRE(maxVal == 13);
    REQUIRE(std::fabs(sumVal - 63.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(meanVal - 7.0f) < unit_test::k_Epsilon);
    REQUIRE(std::fabs(stdVal - 4.17f) < unit_test::k_Epsilon);

    boundHasDataVal = (*boundsHasDataArrayPtr)[1];
    lengthVal = (*lengthArrayPtr)[1];

    REQUIRE(!boundHasDataVal);
    REQUIRE(lengthVal == 0);
  }
}

TEST_CASE("SimplnxCore::ComputeBoundingBoxStatsFilter: Attribute Matrix Handling Checks - Create")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure = ::InitializeImageDataStructure();

  constexpr StringLiteralType k_NewAMName = "newAM";
  {
    ComputeBoundingBoxStatsFilter filter;

    Arguments args;
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateLength_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateMin_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateMax_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateMean_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateStandardDeviation_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateSummation_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateUniqueValues_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateMedian_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateMode_Key, std::make_any<bool>(true));

    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CreateNewAM_Key, std::make_any<bool>(true));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_NewAMName_Key, std::make_any<std::string>(k_NewAMName));

    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_GeometryPath_Key, std::make_any<DataPath>(k_GeomPath));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_InputArrayPath_Key, std::make_any<DataPath>(k_InputArrayPath));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_UnifiedBoundsPath_Key, std::make_any<DataPath>(k_UnifiedBoundsPath));

    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_BoundsHasDataName_Key, std::make_any<std::string>(k_BoundsHasData));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_LengthName_Key, std::make_any<std::string>(k_Length));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_MinName_Key, std::make_any<std::string>(k_Min));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_MaxName_Key, std::make_any<std::string>(k_Max));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_MeanName_Key, std::make_any<std::string>(k_Mean));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_StdDevName_Key, std::make_any<std::string>(k_StdDev));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_SummationName_Key, std::make_any<std::string>(k_Sum));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_NumUniqueValuesName_Key, std::make_any<std::string>(k_NumUniqueValues));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_MedianName_Key, std::make_any<std::string>(k_Median));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_ModeName_Key, std::make_any<std::string>(k_Mode));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }
  const DataPath newAMPath = k_GeomPath.createChildPath(k_NewAMName);
  auto* amPtr = dataStructure.getDataAs<AttributeMatrix>(newAMPath);
  REQUIRE(amPtr != nullptr);
  REQUIRE(RequireTupleCount(amPtr->getNumberOfTuples()) == 2);

  auto* lengthArrayPtr = dataStructure.getDataAs<UInt64ArrayType>(newAMPath.createChildPath(k_Length));
  REQUIRE(lengthArrayPtr != nullptr);
  auto* minArrayPtr = dataStructure.getDataAs<Int32ArrayType>(newAMPath.createChildPath(k_Min));
  REQUIRE(minArrayPtr != nullptr);
  auto* maxArrayPtr = dataStructure.getDataAs<Int32ArrayType>(newAMPath.createChildPath(k_Max));
  REQUIRE(maxArrayPtr != nullptr);
  auto* meanArrayPtr = dataStructure.getDataAs<Float32ArrayType>(newAMPath.createChildPath(k_Mean));
  REQUIRE(meanArrayPtr != nullptr);
  auto* medianArrayPtr = dataStructure.getDataAs<Float32ArrayType>(newAMPath.createChildPath(k_Median));
  REQUIRE(medianArrayPtr != nullptr);
  auto* modeArrayPtr = dataStructure.getDataAs<NeighborList<int32>>(newAMPath.createChildPath(k_Mode));
  REQUIRE(modeArrayPtr != nullptr);
  auto* stdArrayPtr = dataStructure.getDataAs<Float32ArrayType>(newAMPath.createChildPath(k_StdDev));
  REQUIRE(stdArrayPtr != nullptr);
  auto* sumArrayPtr = dataStructure.getDataAs<Float32ArrayType>(newAMPath.createChildPath(k_Sum));
  REQUIRE(sumArrayPtr != nullptr);
  auto* numUniqueValuesArrayPtr = dataStructure.getDataAs<Int32ArrayType>(newAMPath.createChildPath(k_NumUniqueValues));
  REQUIRE(numUniqueValuesArrayPtr != nullptr);
}

TEST_CASE("SimplnxCore::ComputeBoundingBoxStatsFilter: Attribute Matrix Handling Checks - Invalid Existing")
{
  DataStructure dataStructure = ::InitializeImageDataStructure();

  constexpr StringLiteralType k_NewAmName = "newAM";

  AttributeMatrix::Create(dataStructure, k_NewAmName, TupleShapeType::FromStorage(ShapeType(1, 1)));

  {
    ComputeBoundingBoxStatsFilter filter;

    Arguments args;
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateLength_Key, std::make_any<bool>(true));

    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CreateNewAM_Key, std::make_any<bool>(false));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_OutputAMPath_Key, std::make_any<DataPath>(DataPath{{k_NewAmName}}));

    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_GeometryPath_Key, std::make_any<DataPath>(k_GeomPath));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_InputArrayPath_Key, std::make_any<DataPath>(k_InputArrayPath));
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_UnifiedBoundsPath_Key, std::make_any<DataPath>(k_UnifiedBoundsPath));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  }
}

TEST_CASE("SimplnxCore::ComputeBoundingBoxStatsFilter: Geometry cell tuple count", "[SimplnxCore][ComputeBoundingBoxStatsFilter][TupleCount]")
{
  using FilterType = ComputeBoundingBoxStatsFilter;
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image");
  unit_test::SetGridDimensionsAndCellData(imageGeomPtr, {2, 3, 2}, {2, 3, 2});
  REQUIRE(imageGeomPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());

  // Matching arrays remain valid outside the geometry's Cell Attribute Matrix, with a different tuple shape.
  const usize tuples = GENERATE(usize{0}, usize{11}, usize{12}, usize{13});
  CAPTURE(tuples);
  const auto inputPath = unit_test::CreateCellTupleCountInput<int32>(dataStructure, {tuples}, 0);

  FilterType filter;
  Arguments args;
  args.insertOrAssign(FilterType::k_GeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FilterType::k_InputArrayPath_Key, std::make_any<DataPath>(inputPath));
  REQUIRE(Float32ArrayType::Create(dataStructure, "Bounds", std::make_shared<DataStore<float32>>(ShapeType{1}, ShapeType{6}, 0)) != nullptr);
  args.insertOrAssign(FilterType::k_UnifiedBoundsPath_Key, std::make_any<DataPath>(DataPath({"Bounds"})));
  args.insertOrAssign(FilterType::k_CreateNewAM_Key, std::make_any<bool>(true));
  args.insertOrAssign(FilterType::k_CalculateMean_Key, std::make_any<bool>(true));

  const auto result = filter.preflight(dataStructure, args);
  if(tuples == 12)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    unit_test::RequireCellTupleCountError(result.output_actions, -59204, inputPath, tuples, "'Image' has 12 cells");
  }
}

namespace
{
template <typename T>
void CheckBoxStatistics(const std::vector<T>& values, const Arguments& args, float32 sum, float32 mean, float32 deviation, unit_test::AlgorithmTestScope* scope)
{
  DataStructure data;
  const ShapeType shape = {1, 1, values.size()};
  auto* geomPtr = ImageGeom::Create(data, k_GeomName);
  REQUIRE(geomPtr != nullptr);
  geomPtr->setDimensions({values.size(), 1, 1});
  auto* cellsPtr = AttributeMatrix::Create(data, k_CellAMName, TupleShapeType(shape), geomPtr->getId());
  REQUIRE(cellsPtr != nullptr);
  geomPtr->setCellData(*cellsPtr);
  auto* featuresPtr = AttributeMatrix::Create(data, k_FeatureAMName, TupleShapeType({1}), geomPtr->getId());
  REQUIRE(featuresPtr != nullptr);
  auto input = data_store_utilities::CreateDataStore<T>(data, k_InputArrayPath, shape, {1});
  auto bounds = data_store_utilities::CreateDataStore<float32>(data, k_UnifiedBoundsPath, {1}, {6});
  auto* inputPtr = DataArray<T>::Create(data, k_InputArrayName, input, cellsPtr->getId());
  auto* boundsPtr = Float32ArrayType::Create(data, k_UnifiedBoundsName, bounds, featuresPtr->getId());
  REQUIRE(inputPtr != nullptr);
  REQUIRE(boundsPtr != nullptr);
  const auto writeInput = input->copyFromBuffer(0, nonstd::span<const T>(values));
  SIMPLNX_RESULT_REQUIRE_VALID(writeInput);
  const std::array<float32, 6> box = {0, 0, 0, static_cast<float32>(values.size()), 1, 1};
  const auto writeBounds = bounds->copyFromBuffer(0, nonstd::span<const float32>(box));
  SIMPLNX_RESULT_REQUIRE_VALID(writeBounds);

  ComputeBoundingBoxStatsFilter filter;
  if(scope == nullptr)
  {
    unit_test::RequireDiskBackedStore(*inputPtr);
    unit_test::RequireDiskBackedStore(*boundsPtr);
  }
  const auto result = scope == nullptr ? filter.execute(data, args) : scope->executeFilter(filter, data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  CHECK(result.result.warnings().empty());
  const auto checkOutput = [&](StringLiteralType name, float32 expected) {
    CAPTURE(name.str());
    const auto& output = unit_test::GetRequiredData<Float32ArrayType>(data, k_FeatureAMPath.createChildPath(name));
    REQUIRE(RequireTupleCount(output.getNumberOfTuples()) == 1);
    REQUIRE(output.getNumberOfComponents() == 1);
    if(scope == nullptr)
    {
      unit_test::RequireDiskBackedStore(output);
    }
    if(std::isnan(expected))
    {
      CHECK(std::isnan(output[0]));
    }
    else
    {
      CHECK(output[0] == expected);
    }
  };
  if(args.value<bool>(ComputeBoundingBoxStatsFilter::k_CalculateSummation_Key))
  {
    checkOutput(k_Sum, sum);
  }
  if(args.value<bool>(ComputeBoundingBoxStatsFilter::k_CalculateMean_Key))
  {
    checkOutput(k_Mean, mean);
  }
  checkOutput(k_StdDev, deviation);
}

template <typename T>
void CheckUnsignedDeviation(const Arguments& args, unit_test::AlgorithmTestScope* scope)
{
  CAPTURE(sizeof(T));
  // The sum exceeds 2^53, but the exact mean is representable in Float64 for both input types.
  constexpr usize k_Count = usize{1} << 22;
  constexpr usize k_Stride = 4096;
  constexpr uint32 k_High = std::numeric_limits<uint32>::max();
  std::vector<T> values(k_Count, k_High);
  for(usize i = 0; i < k_Count; i += k_Stride)
  {
    --values[i];
  }

  // A fraction p of the cells are one below the rest, so the population variance is p(1 - p).
  constexpr float64 k_Fraction = 1.0 / k_Stride;
  constexpr float64 k_MeanValue = k_High - k_Fraction;
  CheckBoxStatistics<T>(values, args, static_cast<float32>(k_MeanValue * k_Count), static_cast<float32>(k_MeanValue), static_cast<float32>(std::sqrt(k_Fraction * (1.0 - k_Fraction))), scope);
}

void CheckInt64Cancellation(const Arguments& args, unit_test::AlgorithmTestScope* scope)
{
  // Four cells of magnitude 2^52 dominate the Float32 deviation. The middle unit must survive cancellation.
  constexpr int64 k_Value = int64{1} << 52;
  CheckBoxStatistics<int64>({k_Value, k_Value, 1, -k_Value, -k_Value, 0, 0, 0}, args, 1, 0.125F, static_cast<float32>(k_Value / std::numbers::sqrt2), scope);

  // The partial sums reach each Int64 limit exactly. Converting the cells separately loses the unit.
  constexpr int64 k_Int64Max = std::numeric_limits<int64>::max();
  constexpr int64 k_Int64Min = std::numeric_limits<int64>::min();
  const auto deviation = static_cast<float32>(0x1p63 * std::sqrt(2.0 / 3.0));
  CheckBoxStatistics<int64>({k_Int64Max - 1, 1, -k_Int64Max}, args, 0, 0, deviation, scope);
  CheckBoxStatistics<int64>({k_Int64Min + 2, -2, k_Int64Max}, args, -1, -1.0F / 3, deviation, scope);

  // The second addition exceeds the upper or lower limit. Keep the subtotal and count every later term once.
  CheckBoxStatistics<int64>({k_Int64Max, 1, k_Int64Min, 3}, args, 3, 0.75F, static_cast<float32>(0x1p63 / std::numbers::sqrt2), scope);
  // A small subtotal has a zero high part. Keep its remainder when the next large cell triggers fallback.
  CheckBoxStatistics<int64>({1, k_Int64Max, k_Int64Min, 3}, args, 3, 0.75F, static_cast<float32>(0x1p63 / std::numbers::sqrt2), scope);
  CheckBoxStatistics<int64>({k_Int64Min, -1, k_Int64Max, 2}, args, 0, 0, static_cast<float32>(0x1p63 / std::numbers::sqrt2), scope);
  // The running sum first exceeds Int64 on the fourth cell. Include both the small prefix and the triggering cell.
  CheckBoxStatistics<int64>({1, 2, k_Int64Max - 3, 2, k_Int64Min}, args, 1, 0.2F, static_cast<float32>(0x1p63 * std::sqrt(2.0 / 5.0)), scope);
  // The second group needs compensation after the first three cells force fallback and cancel.
  const auto fallbackDeviation = static_cast<float32>(std::sqrt((2.0 * 0x1p126 + 4.0 * 0x1p104) / 8.0));
  CheckBoxStatistics<int64>({k_Int64Max, 1, k_Int64Min, k_Value, k_Value, 1, -k_Value, -k_Value}, args, 1, 0.125F, fallbackDeviation, scope);
}
} // namespace

TEST_CASE("SimplnxCore::ComputeBoundingBoxStatsFilter: Accumulation precision", "[SimplnxCore][ComputeBoundingBoxStatsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  Arguments args;
  k_FillBaseArgs(args);
  SECTION("Integer sums exceed the input range with and without frequency statistics")
  {
    const auto selection = GENERATE(0, 1, 2);
    CAPTURE(selection);
    if(selection == 1)
    {
      k_FillAllExceptModeArgs(args);
    }
    if(selection == 2)
    {
      k_FillAllArgs(args);
    }
    CheckBoxStatistics<uint8>({200, 200}, args, 400, 200, 0, &scope);
  }
  SECTION("Wide integers do not wrap near the unsigned limit")
  {
    constexpr uint64 k_High = uint64{1} << 63;
    CheckBoxStatistics<uint64>({k_High, k_High}, args, 0x1p64F, 0x1p63F, 0, &scope);
  }
  SECTION("Unsigned sums above 2^53 preserve small deviations")
  {
    CheckUnsignedDeviation<uint32>(args, &scope);
    CheckUnsignedDeviation<uint64>(args, &scope);
  }
  SECTION("Int64 cancellation preserves small terms at and beyond the integer limits")
  {
    CheckInt64Cancellation(args, &scope);
  }
  SECTION("Int64 totals outside the signed range do not wrap")
  {
    constexpr int64 k_Int64Min = std::numeric_limits<int64>::min();
    constexpr int64 k_Int64Max = std::numeric_limits<int64>::max();
    CheckBoxStatistics<int64>({k_Int64Max, k_Int64Max}, args, 0x1p64F, 0x1p63F, 0, &scope);
    CheckBoxStatistics<int64>({k_Int64Min, k_Int64Min}, args, -0x1p64F, -0x1p63F, 0, &scope);
  }
  SECTION("Int32 cancellation preserves a unit after a partial sum above 2^53")
  {
    constexpr usize k_Half = (usize{1} << 22) + 1;
    constexpr int32 k_Value = std::numeric_limits<int32>::max() - 1;
    std::vector<int32> values(2 * k_Half + 1, -k_Value);
    std::fill_n(values.begin(), k_Half, k_Value);
    values[k_Half] = 1;
    // The positive and negative groups cancel. The middle cell contributes one to the sum and sum of squares.
    const auto count = static_cast<float64>(values.size());
    const float64 mean = 1.0 / count;
    const float64 meanSquare = (2.0 * k_Half * k_Value * k_Value + 1.0) / count;
    CheckBoxStatistics<int32>(values, args, 1, static_cast<float32>(mean), static_cast<float32>(std::sqrt(meanSquare - mean * mean)), &scope);
  }
  SECTION("A rounded mean does not create variation in a uniform box")
  {
    // Three identical cells sum to 2^53 + 1, which rounds down in Float64.
    constexpr int64 k_Value = 3002399751580331LL;
    CheckBoxStatistics<int64>({k_Value, k_Value, k_Value}, args, 0x1p53F, static_cast<float32>(k_Value), 0, &scope);
    CheckBoxStatistics<float64>({0.1, 0.1, 0.1}, args, 0.3F, 0.1F, 0, &scope);
  }
  SECTION("A uniform Float32 field has zero population deviation")
  {
    CheckBoxStatistics<float32>(std::vector<float32>(65537, 0.1F), args, static_cast<float32>(65537.0 * 0.1F), 0.1F, 0, &scope);
  }
  SECTION("Standard deviation uses the Float64 mean without sum, mean or extrema outputs")
  {
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateMin_Key, false);
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateMax_Key, false);
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateMean_Key, false);
    args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateSummation_Key, false);
    CheckBoxStatistics<int32>({2000000000, 2000000001}, args, 0, 0, 0.5F, &scope);
    CheckBoxStatistics<int16>({-3, -3, -3}, args, 0, 0, 0, &scope);
    CheckBoxStatistics<int16>({-3, -3, 0}, args, 0, 0, std::numbers::sqrt2_v<float32>, &scope);
  }
  SECTION("Equal finite extrema do not hide a nonfinite sample")
  {
    constexpr auto k_NaN = std::numeric_limits<float32>::quiet_NaN();
    CheckBoxStatistics<float64>({2, k_NaN, 2}, args, k_NaN, k_NaN, k_NaN, &scope);
    constexpr auto k_Inf = std::numeric_limits<float32>::infinity();
    CheckBoxStatistics<float32>({k_Inf, k_Inf}, args, k_Inf, k_Inf, k_NaN, &scope);
  }
  SECTION("Cancellation retains the small middle term")
  {
    k_FillAllExceptModeArgs(args);
    CheckBoxStatistics<float64>({1.0e16, 1.0, -1.0e16}, args, 1, 1.0F / 3, static_cast<float32>(1.0e16 * std::sqrt(2.0 / 3.0)), &scope);
  }
  SECTION("Only the overflowing Float32 sum becomes infinite")
  {
    const float32 value = GENERATE(2.0e38F, -2.0e38F);
    CheckBoxStatistics<float32>({value, value}, args, std::copysign(std::numeric_limits<float32>::infinity(), value), value, 0, &scope);
  }
  SECTION("Squaring large finite differences does not overflow Float32 intermediates")
  {
    CheckBoxStatistics<float32>({-2.0e38F, 2.0e38F}, args, 0, 0, 2.0e38F, &scope);
  }
  SECTION("A nonfinite term does not turn a one-sided infinity into a NaN sum")
  {
    constexpr auto k_Inf = std::numeric_limits<float64>::infinity();
    CheckBoxStatistics<float64>({1, k_Inf, 2}, args, std::numeric_limits<float32>::infinity(), std::numeric_limits<float32>::infinity(), std::numeric_limits<float32>::quiet_NaN(), &scope);
    constexpr auto k_NaN = std::numeric_limits<float32>::quiet_NaN();
    CheckBoxStatistics<float32>({1, k_NaN, 2}, args, k_NaN, k_NaN, k_NaN, &scope);
  }
}

TEST_CASE("SimplnxCore::ComputeBoundingBoxStatsFilter: Accumulation on disk-backed arrays", "[SimplnxCore][ComputeBoundingBoxStatsFilter][.OocStoreContract]")
{
  REQUIRE(data_store_utilities::GetIOCollection().hasDataStoreCreationFunction("HDF5-OOC"));
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceOutOfCore, 1);
  Arguments args;
  k_FillBaseArgs(args);
  CheckBoxStatistics<float64>({1.0e16, 1.0, -1.0e16}, args, 1, 1.0F / 3, static_cast<float32>(1.0e16 * std::sqrt(2.0 / 3.0)), nullptr);
  CheckBoxStatistics<uint16>({0, 0, 3}, args, 3, 1, std::numbers::sqrt2_v<float32>, nullptr);
  CheckBoxStatistics<float32>({0.1F, 0.1F}, args, 0.2F, 0.1F, 0, nullptr);
  CheckInt64Cancellation(args, nullptr);
  CheckUnsignedDeviation<uint32>(args, nullptr);
  CheckUnsignedDeviation<uint64>(args, nullptr);
  CheckBoxStatistics<float64>({0.1, 0.1, 0.1}, args, 0.3F, 0.1F, 0, nullptr);
  k_FillAllArgs(args);
  CheckBoxStatistics<uint8>({200, 200}, args, 400, 200, 0, nullptr);
}

TEST_CASE("SimplnxCore::ComputeBoundingBoxStatsFilter: Median ranks", "[SimplnxCore][ComputeBoundingBoxStatsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  const usize caseIndex = GENERATE(0, 1, 2, 3, 4, 5, 6);
  CAPTURE(caseIndex);
  const std::vector<std::vector<int32>> smallInputs = {{1, 1, 2, 2}, {1, 2, 3, 4}, {1, 1, 1, 2}, {1, 2, 2, 2}, {5}, {1, 2, 3}};
  const std::array<float32, 7> expected = {1.5f, 2.5f, 1.0f, 2.0f, 5.0f, 2.0f, 32.5f};
  std::vector<int32> values;
  if(caseIndex < smallInputs.size())
  {
    values = smallInputs[caseIndex];
  }
  else
  {
    // Values 32 and 33 (the two middle ranks) are in different 32-entry Direct frequency batches.
    values.resize(64);
    for(usize i = 0; i < values.size(); i++)
    {
      values[i] = static_cast<int32>(i + 1);
    }
  }
  DataStructure dataStructure;
  auto* geomPtr = ImageGeom::Create(dataStructure, k_GeomName);
  geomPtr->setDimensions({values.size(), 1, 1});
  REQUIRE(geomPtr->setOrigin({0, 0, 0}).valid());
  REQUIRE(geomPtr->setSpacing({1, 1, 1}).valid());
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, k_CellAMName, TupleShapeType({1, 1, values.size()}), geomPtr->getId());
  geomPtr->setCellData(*cellsPtr);
  auto* inputPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, k_InputArrayName, ShapeType{1, 1, values.size()}, ShapeType{1}, cellsPtr->getId());
  for(usize i = 0; i < values.size(); i++)
  {
    (*inputPtr)[i] = values[i];
  }
  auto* featuresPtr = AttributeMatrix::Create(dataStructure, k_FeatureAMName, TupleShapeType({2}), geomPtr->getId());
  auto* boundsPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, k_UnifiedBoundsName, ShapeType{2}, ShapeType{6}, featuresPtr->getId());
  const std::array<float32, 12> boxValues = {0, 0, 0, static_cast<float32>(values.size()), 1, 1, 0, 0, 0, 1, 1, 1};
  for(usize i = 0; i < boxValues.size(); i++)
  {
    (*boundsPtr)[i] = boxValues[i];
  }
  Arguments args;
  k_FillAllExceptModeArgs(args);
  ComputeBoundingBoxStatsFilter filter;
  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Median)));
  const auto& medians = dataStructure.getDataRefAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Median));
  // Independent oracle: middle ranks of the listed inputs; (m + (m+1))/2 for 1..2m.
  CHECK(medians[0] == expected[caseIndex]);
  CHECK(medians[1] == static_cast<float32>(values[0]));
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeBoundingBoxStatsFilter: Median of large values", "[SimplnxCore][ComputeBoundingBoxStatsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  const bool distinctMiddleValues = GENERATE(false, true);
  CAPTURE(distinctMiddleValues);
  const std::vector<float32> values = distinctMiddleValues ? std::vector<float32>{2.0e38f, 3.0e38f} : std::vector<float32>{1.0f, 2.0e38f, 2.0e38f, 3.0e38f};
  // The middle pairs are {2e38, 3e38} and {2e38, 2e38}; their medians are 2.5e38 and 2e38.
  const float32 expectedMedian = distinctMiddleValues ? 2.5e38f : 2.0e38f;
  DataStructure dataStructure;
  auto* geomPtr = ImageGeom::Create(dataStructure, k_GeomName);
  geomPtr->setDimensions({values.size(), 1, 1});
  REQUIRE(geomPtr->setOrigin({0, 0, 0}).valid());
  REQUIRE(geomPtr->setSpacing({1, 1, 1}).valid());
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, k_CellAMName, TupleShapeType({1, 1, values.size()}), geomPtr->getId());
  geomPtr->setCellData(*cellsPtr);
  auto* inputPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, k_InputArrayName, ShapeType{1, 1, values.size()}, ShapeType{1}, cellsPtr->getId());
  for(usize i = 0; i < values.size(); i++)
  {
    (*inputPtr)[i] = values[i];
  }
  auto* featuresPtr = AttributeMatrix::Create(dataStructure, k_FeatureAMName, TupleShapeType({2}), geomPtr->getId());
  auto* boundsPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, k_UnifiedBoundsName, ShapeType{2}, ShapeType{6}, featuresPtr->getId());
  // Box 0 contains all values; box 1 contains the middle pair.
  const float32 boxEnd = static_cast<float32>(values.size());
  const std::array<float32, 12> boxValues = {0, 0, 0, boxEnd, 1, 1, distinctMiddleValues ? 0.0f : 1.0f, 0, 0, distinctMiddleValues ? 2.0f : 3.0f, 1, 1};
  for(usize i = 0; i < boxValues.size(); i++)
  {
    (*boundsPtr)[i] = boxValues[i];
  }
  Arguments args;
  k_FillAllExceptModeArgs(args);
  ComputeBoundingBoxStatsFilter filter;
  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Median)));
  const auto& medians = dataStructure.getDataRefAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Median));
  CHECK(medians[0] == Approx(expectedMedian));
  CHECK(medians[1] == Approx(expectedMedian));
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeBoundingBoxStatsFilter: Median does not require mean output", "[SimplnxCore][ComputeBoundingBoxStatsFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const bool evenCount = GENERATE(false, true);
  CAPTURE(scenario, evenCount);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure;
  const usize count = evenCount ? 2 : 1;
  auto* geomPtr = ImageGeom::Create(dataStructure, k_GeomName);
  geomPtr->setDimensions({count, 1, 1});
  REQUIRE(geomPtr->setSpacing({2, 3, 5}).valid());
  REQUIRE(geomPtr->setOrigin({10, 20, 30}).valid());
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, k_CellAMName, TupleShapeType({1, 1, count}), geomPtr->getId());
  geomPtr->setCellData(*cellsPtr);
  auto* valuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, k_InputArrayName, ShapeType{1, 1, count}, ShapeType{1}, cellsPtr->getId());
  (*valuesPtr)[0] = evenCount ? 2 : 7;
  if(evenCount)
  {
    (*valuesPtr)[1] = 6;
  }
  auto* featuresPtr = AttributeMatrix::Create(dataStructure, k_FeatureAMName, TupleShapeType({1}), geomPtr->getId());
  auto* boundsPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, k_UnifiedBoundsName, ShapeType{1}, ShapeType{6}, featuresPtr->getId());
  const std::array<float32, 6> boundValues = {10, 20, 30, evenCount ? 14.0F : 12.0F, 23, 35};
  for(usize i = 0; i < boundValues.size(); i++)
  {
    (*boundsPtr)[i] = boundValues[i];
  }
  Arguments args;
  FillArgs<false, false>(args);
  for(const auto key : {ComputeBoundingBoxStatsFilter::k_CalculateLength_Key, ComputeBoundingBoxStatsFilter::k_CalculateMin_Key, ComputeBoundingBoxStatsFilter::k_CalculateMax_Key,
                        ComputeBoundingBoxStatsFilter::k_CalculateMean_Key, ComputeBoundingBoxStatsFilter::k_CalculateStandardDeviation_Key, ComputeBoundingBoxStatsFilter::k_CalculateSummation_Key})
  {
    args.insertOrAssign(key, std::make_any<bool>(false));
  }
  args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_CalculateMedian_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeBoundingBoxStatsFilter::k_MedianName_Key, std::make_any<std::string>(k_Median));
  ComputeBoundingBoxStatsFilter filter;
  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto* medianPtr = dataStructure.getDataAs<Float32ArrayType>(k_FeatureAMPath.createChildPath(k_Median));
  const auto* hasDataPtr = dataStructure.getDataAs<BoolArrayType>(k_FeatureAMPath.createChildPath(k_BoundsHasData));
  REQUIRE(medianPtr != nullptr);
  REQUIRE(hasDataPtr != nullptr);
  CHECK((*hasDataPtr)[0]);
  // The singleton median is 7. The even median is (2 + 6) / 2 = 4.
  CHECK((*medianPtr)[0] == (evenCount ? 4.0F : 7.0F));
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
