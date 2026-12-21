#include "FeatureRemovalTestUtils.hpp"
#include "SimplnxCore/Filters/ComputeArrayStatisticsFilter.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include <array>

#include "SimplnxCore/Filters/KeepRemoveRankedFeaturesFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include <algorithm>
#include <catch2/catch.hpp>

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <limits>
#include <set>
#include <tuple>
#include <vector>

using namespace nx::core;
using namespace nx::core::constants;
using namespace nx::core::unit_test;
using nx::core::feature_removal_test::HasWarningCode;

namespace
{
const DataPath k_ImageGeomPath({k_DataContainer});
const DataPath k_FeatureIdsPath({k_DataContainer, k_CellData, k_FeatureIds});
const std::string k_NumElements("NumElements");
const DataPath k_FeatureAmPath({k_DataContainer, k_CellFeatureData});
const DataPath k_RankingArrayPath({k_DataContainer, k_CellFeatureData, k_NumElements});

/**
 * @brief Builds a 5x2x1 Image Geometry holding 4 features of distinct, deliberately non-monotonic sizes.
 *
 * Cell layout (row major, y = 0 then y = 1):
 *   row 0:  1 1 1 2 3
 *   row 1:  1 4 4 4 3
 *
 * Feature sizes: id 1 -> 4 cells, id 2 -> 1 cell, id 3 -> 2 cells, id 4 -> 3 cells.
 * Ranked largest first: 1 (4), 4 (3), 3 (2), 2 (1). The sizes are not in id order, so a sort is
 * genuinely exercised rather than accidentally satisfied by the natural ordering.
 */
DataStructure BuildTestData()
{
  DataStructure dataStructure;

  auto* imageGeomPtr = ImageGeom::Create(dataStructure, k_DataContainer);
  const std::vector<usize> dims = {5, 2, 1};
  imageGeomPtr->setDimensions(dims);
  REQUIRE(imageGeomPtr->setOrigin({0.0f, 0.0f, 0.0f}).valid());
  REQUIRE(imageGeomPtr->setSpacing({1.0f, 1.0f, 1.0f}).valid());

  const std::vector<usize> cellTupleDims(dims.rbegin(), dims.rend());
  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, k_CellData, TupleShapeType::FromStorage(cellTupleDims), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);

  auto* featureIdsPtr = unit_test::CreateTestDataArray<int32>(dataStructure, k_FeatureIds, cellTupleDims, {1}, cellAmPtr->getId());
  auto& featureIdsRef = featureIdsPtr->getDataStoreRef();
  const std::vector<int32> ids = {1, 1, 1, 2, 3, 1, 4, 4, 4, 3};
  for(usize i = 0; i < ids.size(); i++)
  {
    featureIdsRef[i] = ids[i];
  }

  // Feature Attribute Matrix: 5 tuples, where index 0 is the unused dummy feature.
  const std::vector<usize> featureTupleDims = {5};
  auto* featureAmPtr = AttributeMatrix::Create(dataStructure, k_CellFeatureData, TupleShapeType::FromStorage(featureTupleDims), imageGeomPtr->getId());

  auto* numElementsPtr = unit_test::CreateTestDataArray<int32>(dataStructure, k_NumElements, featureTupleDims, {1}, featureAmPtr->getId());
  auto& numElementsRef = numElementsPtr->getDataStoreRef();
  const std::vector<int32> sizes = {0, 4, 1, 2, 3};
  for(usize i = 0; i < sizes.size(); i++)
  {
    numElementsRef[i] = sizes[i];
  }

  return dataStructure;
}

Arguments MakeArgs(uint64 operation, uint64 rankFrom, uint64 numFeatures)
{
  Arguments args;
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Operation_Key, std::make_any<ChoicesParameter::ValueType>(operation));
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_RankFrom_Key, std::make_any<ChoicesParameter::ValueType>(rankFrom));
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Criterion_Key, std::make_any<ChoicesParameter::ValueType>(0ULL));
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_NumFeatures_Key, std::make_any<uint64>(numFeatures));
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Percent_Key, std::make_any<float64>(10.0));
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_FillRemovedFeatures_Key, std::make_any<bool>(false));
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(k_ImageGeomPath));
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(k_FeatureIdsPath));
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_RankingArrayPath_Key, std::make_any<DataPath>(k_RankingArrayPath));
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_IgnoredDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{}));
  return args;
}

/**
 * @brief Checks for one specific warning code.
 *
 * Asserting only that the warning list is non-empty is not enough. Unrelated machinery such as the
 * NeighborList removal check also contributes warnings, so a bare non-empty assertion passes even
 * when the warning under test was never emitted.
 */
std::vector<int32> ReadFeatureIds(const DataStructure& dataStructure)
{
  return feature_removal_test::ReadInt32(dataStructure, k_FeatureIdsPath);
}

/**
 * @brief Builds a 6x2x1 Image Geometry holding 5 features, again with sizes out of id order.
 *
 * Cell layout (row major, y = 0 then y = 1):
 *   row 0:  1 1 1 1 1 2
 *   row 1:  3 3 4 4 4 5
 *
 * Feature sizes: id 1 -> 5, id 2 -> 1, id 3 -> 2, id 4 -> 3, id 5 -> 1.
 * Ranked largest first: 1 (5), 4 (3), 3 (2), then 2 and 5 tied at 1 with 2 winning on id order.
 *
 * With 5 features, "keep the 2 largest" and "remove the 3 smallest" select different counts, so the
 * duality invariant is genuinely exercised rather than satisfied by k == N - k.
 */
DataStructure BuildFiveFeatureData()
{
  DataStructure dataStructure;

  auto* imageGeomPtr = ImageGeom::Create(dataStructure, k_DataContainer);
  const std::vector<usize> dims = {6, 2, 1};
  imageGeomPtr->setDimensions(dims);
  REQUIRE(imageGeomPtr->setOrigin({0.0f, 0.0f, 0.0f}).valid());
  REQUIRE(imageGeomPtr->setSpacing({1.0f, 1.0f, 1.0f}).valid());

  const std::vector<usize> cellTupleDims(dims.rbegin(), dims.rend());
  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, k_CellData, TupleShapeType::FromStorage(cellTupleDims), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);

  auto* featureIdsPtr = unit_test::CreateTestDataArray<int32>(dataStructure, k_FeatureIds, cellTupleDims, {1}, cellAmPtr->getId());
  auto& featureIdsRef = featureIdsPtr->getDataStoreRef();
  const std::vector<int32> ids = {1, 1, 1, 1, 1, 2, 3, 3, 4, 4, 4, 5};
  for(usize i = 0; i < ids.size(); i++)
  {
    featureIdsRef[i] = ids[i];
  }

  const std::vector<usize> featureTupleDims = {6};
  auto* featureAmPtr = AttributeMatrix::Create(dataStructure, k_CellFeatureData, TupleShapeType::FromStorage(featureTupleDims), imageGeomPtr->getId());

  auto* numElementsPtr = unit_test::CreateTestDataArray<int32>(dataStructure, k_NumElements, featureTupleDims, {1}, featureAmPtr->getId());
  auto& numElementsRef = numElementsPtr->getDataStoreRef();
  const std::vector<int32> sizes = {0, 5, 1, 2, 3, 1};
  for(usize i = 0; i < sizes.size(); i++)
  {
    numElementsRef[i] = sizes[i];
  }

  return dataStructure;
}

/**
 * @brief Returns the set of distinct positive FeatureIds present, which identifies the survivors
 * independently of how they were renumbered.
 */
std::set<int32> SurvivingIdSet(const DataStructure& dataStructure)
{
  std::set<int32> ids;
  for(int32 featureId : ReadFeatureIds(dataStructure))
  {
    if(featureId > 0)
    {
      ids.insert(featureId);
    }
  }
  return ids;
}

} // namespace

TEST_CASE("SimplnxCore::KeepRemoveRankedFeaturesFilter: Feature Count", "[SimplnxCore][KeepRemoveRankedFeatures]")
{
  unit_test::LoadPlugins();

  // Original ids:            1 1 1 2 3 1 4 4 4 3
  // Sizes: 1->4, 2->1, 3->2, 4->3.  Ranked largest first: 1, 4, 3, 2.
  // Surviving features are always renumbered by ascending original id.
  const std::vector<std::tuple<std::string, uint64, uint64, uint64, std::vector<int32>>> cases = {
      // Keep the 2 largest: features 1 and 4 survive, renumbered 1 and 2.
      {"Keep 2 Largest", 0ULL, 0ULL, 2ULL, {1, 1, 1, 0, 0, 1, 2, 2, 2, 0}},
      // Keep the 2 smallest: features 2 and 3 survive, renumbered 1 and 2.
      {"Keep 2 Smallest", 0ULL, 1ULL, 2ULL, {0, 0, 0, 1, 2, 0, 0, 0, 0, 2}},
      // Remove the 2 largest leaves the same survivors as keeping the 2 smallest.
      {"Remove 2 Largest", 1ULL, 0ULL, 2ULL, {0, 0, 0, 1, 2, 0, 0, 0, 0, 2}},
      // Remove the 2 smallest leaves the same survivors as keeping the 2 largest.
      {"Remove 2 Smallest", 1ULL, 1ULL, 2ULL, {1, 1, 1, 0, 0, 1, 2, 2, 2, 0}},
  };

  for(const auto& [name, operation, rankFrom, numFeatures, expected] : cases)
  {
    DYNAMIC_SECTION(name)
    {
      DataStructure dataStructure = BuildTestData();
      KeepRemoveRankedFeaturesFilter filter;
      Arguments args = MakeArgs(operation, rankFrom, numFeatures);

      auto preflightResult = filter.preflight(dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

      auto executeResult = filter.execute(dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

      REQUIRE(ReadFeatureIds(dataStructure) == expected);

      // Two features survived, so the compacted Feature Attribute Matrix holds 3 tuples: dummy + 2.
      REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_RankingArrayPath));
      REQUIRE(RequireTupleCount(dataStructure.getDataRefAs<Int32ArrayType>(k_RankingArrayPath).getNumberOfTuples()) == 3);

      unit_test::CheckArraysInheritTupleDims(dataStructure);
    }
  }
}

TEST_CASE("SimplnxCore::KeepRemoveRankedFeaturesFilter: Percent of Feature Count", "[SimplnxCore][KeepRemoveRankedFeatures]")
{
  unit_test::LoadPlugins();
  KeepRemoveRankedFeaturesFilter filter;

  SECTION("50% of 4 Features keeps the 2 largest")
  {
    DataStructure dataStructure = BuildTestData();
    Arguments args = MakeArgs(0ULL, 0ULL, 2ULL);
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Criterion_Key, std::make_any<ChoicesParameter::ValueType>(1ULL));
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Percent_Key, std::make_any<float64>(50.0));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    const std::vector<int32> expected = {1, 1, 1, 0, 0, 1, 2, 2, 2, 0};
    REQUIRE(ReadFeatureIds(dataStructure) == expected);

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }

  SECTION("30% of 4 Features rounds to 1")
  {
    // 0.30 * 4 = 1.2, which rounds to 1. Only the single largest Feature (id 1) survives.
    DataStructure dataStructure = BuildTestData();
    Arguments args = MakeArgs(0ULL, 0ULL, 2ULL);
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Criterion_Key, std::make_any<ChoicesParameter::ValueType>(1ULL));
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Percent_Key, std::make_any<float64>(30.0));

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    const std::vector<int32> expected = {1, 1, 1, 0, 0, 1, 0, 0, 0, 0};
    REQUIRE(ReadFeatureIds(dataStructure) == expected);

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }

  SECTION("1% of 4 Features clamps up to 1 and warns")
  {
    // 0.01 * 4 = 0.04, which rounds to 0. The clamp keeps the filter doing something.
    DataStructure dataStructure = BuildTestData();
    Arguments args = MakeArgs(0ULL, 0ULL, 2ULL);
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Criterion_Key, std::make_any<ChoicesParameter::ValueType>(1ULL));
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Percent_Key, std::make_any<float64>(1.0));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    REQUIRE(HasWarningCode(preflightResult.output_actions.warnings(), -78121));

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    const std::vector<int32> expected = {1, 1, 1, 0, 0, 1, 0, 0, 0, 0};
    REQUIRE(ReadFeatureIds(dataStructure) == expected);

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("SimplnxCore::KeepRemoveRankedFeaturesFilter: Percent of Summed Value", "[SimplnxCore][KeepRemoveRankedFeatures]")
{
  unit_test::LoadPlugins();
  KeepRemoveRankedFeaturesFilter filter;

  // Sizes 4, 1, 2, 3 sum to 10, so a percentage maps onto a cumulative sum without rounding noise.
  SECTION("70% of the summed size keeps the 2 largest")
  {
    // Target = 7.0. Cumulative largest first: 4 (below 7, continue), 7 (reaches 7, stop). k = 2.
    DataStructure dataStructure = BuildTestData();
    Arguments args = MakeArgs(0ULL, 0ULL, 2ULL);
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Criterion_Key, std::make_any<ChoicesParameter::ValueType>(2ULL));
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Percent_Key, std::make_any<float64>(70.0));

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    const std::vector<int32> expected = {1, 1, 1, 0, 0, 1, 2, 2, 2, 0};
    REQUIRE(ReadFeatureIds(dataStructure) == expected);

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }

  SECTION("The Feature straddling the cutoff is included")
  {
    // Target = 5.0. Cumulative: 4 (below 5, continue), 7 (passes 5, stop). k = 2, not 1: the
    // Feature that crosses the threshold counts, so the selection always reaches the target.
    DataStructure dataStructure = BuildTestData();
    Arguments args = MakeArgs(0ULL, 0ULL, 2ULL);
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Criterion_Key, std::make_any<ChoicesParameter::ValueType>(2ULL));
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Percent_Key, std::make_any<float64>(50.0));

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    const std::vector<int32> expected = {1, 1, 1, 0, 0, 1, 2, 2, 2, 0};
    REQUIRE(ReadFeatureIds(dataStructure) == expected);

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }

  SECTION("A small percentage still selects the single largest Feature")
  {
    // Target = 0.1. The first Feature accumulated already passes it, so k = 1.
    DataStructure dataStructure = BuildTestData();
    Arguments args = MakeArgs(0ULL, 0ULL, 2ULL);
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Criterion_Key, std::make_any<ChoicesParameter::ValueType>(2ULL));
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Percent_Key, std::make_any<float64>(1.0));

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    const std::vector<int32> expected = {1, 1, 1, 0, 0, 1, 0, 0, 0, 0};
    REQUIRE(ReadFeatureIds(dataStructure) == expected);

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }

  SECTION("Negative values are an error")
  {
    DataStructure dataStructure = BuildTestData();
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_RankingArrayPath));
    auto& numElementsRef = dataStructure.getDataRefAs<Int32ArrayType>(k_RankingArrayPath).getDataStoreRef();
    numElementsRef[2] = -5;

    Arguments args = MakeArgs(0ULL, 0ULL, 2ULL);
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Criterion_Key, std::make_any<ChoicesParameter::ValueType>(2ULL));
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Percent_Key, std::make_any<float64>(50.0));

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  }

  SECTION("A zero total sum is an error")
  {
    DataStructure dataStructure = BuildTestData();
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_RankingArrayPath));
    auto& numElementsRef = dataStructure.getDataRefAs<Int32ArrayType>(k_RankingArrayPath).getDataStoreRef();
    for(usize i = 0; i < RequireTupleCount(numElementsRef.getNumberOfTuples()); i++)
    {
      numElementsRef[i] = 0;
    }

    Arguments args = MakeArgs(0ULL, 0ULL, 2ULL);
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Criterion_Key, std::make_any<ChoicesParameter::ValueType>(2ULL));
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Percent_Key, std::make_any<float64>(50.0));

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  }
}

TEST_CASE("SimplnxCore::KeepRemoveRankedFeaturesFilter: Ties and non-finite values and fill", "[SimplnxCore][KeepRemoveRankedFeatures]")
{
  unit_test::LoadPlugins();
  KeepRemoveRankedFeaturesFilter filter;

  SECTION("A tie straddling the cutoff warns and breaks by ascending feature id")
  {
    // Give Features 3 and 4 the same size of 3. Ranked largest first: 1 (4), then the tied pair
    // 3 and 4, then 2 (1). Keeping 2 must take Feature 1 and, of the tied pair, the lower id.
    DataStructure dataStructure = BuildTestData();
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_RankingArrayPath));
    auto& numElementsRef = dataStructure.getDataRefAs<Int32ArrayType>(k_RankingArrayPath).getDataStoreRef();
    numElementsRef[3] = 3;

    Arguments args = MakeArgs(0ULL, 0ULL, 2ULL);
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    REQUIRE(HasWarningCode(executeResult.result.warnings(), -78122));

    // Features 1 and 3 survive and renumber to 1 and 2. Feature 3 occupied cells 4 and 9.
    const std::vector<int32> expected = {1, 1, 1, 0, 2, 1, 0, 0, 0, 2};
    REQUIRE(ReadFeatureIds(dataStructure) == expected);

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }

  SECTION("A non-finite ranking value is an error")
  {
    DataStructure dataStructure = BuildTestData();
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(k_FeatureAmPath));
    auto& featureAmRef = dataStructure.getDataRefAs<AttributeMatrix>(k_FeatureAmPath);
    auto* ratiosPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "AspectRatios", {5}, {1}, featureAmRef.getId());
    auto& ratiosRef = ratiosPtr->getDataStoreRef();
    ratiosRef[0] = 0.0f;
    ratiosRef[1] = 1.0f;
    ratiosRef[2] = std::numeric_limits<float32>::quiet_NaN();
    ratiosRef[3] = 3.0f;
    ratiosRef[4] = 4.0f;

    Arguments args = MakeArgs(0ULL, 0ULL, 2ULL);
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_RankingArrayPath_Key, std::make_any<DataPath>(DataPath({k_DataContainer, k_CellFeatureData, "AspectRatios"})));

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  }

  SECTION("Fill terminates when the input has background cells")
  {
    // Cell 0 becomes background (FeatureId 0). Background is never a fill target, so it must stay 0
    // and the shared fill loop must still terminate. Before the shared utility skipped background
    // cells this section ran forever.
    DataStructure dataStructure = BuildTestData();
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_FeatureIdsPath));
    dataStructure.getDataRefAs<Int32ArrayType>(k_FeatureIdsPath).getDataStoreRef()[0] = 0;
    Arguments args = MakeArgs(0ULL, 0ULL, 2ULL);
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_FillRemovedFeatures_Key, std::make_any<bool>(true));

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    const std::vector<int32> featureIds = ReadFeatureIds(dataStructure);
    REQUIRE(featureIds[0] == 0);
    for(usize i = 1; i < featureIds.size(); i++)
    {
      REQUIRE(featureIds[i] > 0);
    }

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }

  SECTION("Fill leaves no Cell at zero")
  {
    DataStructure dataStructure = BuildTestData();
    Arguments args = MakeArgs(0ULL, 0ULL, 2ULL);
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_FillRemovedFeatures_Key, std::make_any<bool>(true));

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    for(int32 featureId : ReadFeatureIds(dataStructure))
    {
      REQUIRE(featureId > 0);
    }

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("SimplnxCore::KeepRemoveRankedFeaturesFilter: Invariants", "[SimplnxCore][KeepRemoveRankedFeatures]")
{
  unit_test::LoadPlugins();
  KeepRemoveRankedFeaturesFilter filter;

  // Sizes on the five feature fixture: 1->5, 2->1, 3->2, 4->3, 5->1.
  // Ranked largest first: 1, 4, 3, 2, 5 (2 before 5 on the id tie-break).

  SECTION("Keep k largest and Remove (N-k) smallest select the same survivors")
  {
    // k = 2 of 5, so the dual is "remove the 3 smallest" — different counts, real duality check.
    DataStructure keepDs = BuildFiveFeatureData();
    auto keepResult = filter.execute(keepDs, MakeArgs(0ULL, 0ULL, 2ULL));
    SIMPLNX_RESULT_REQUIRE_VALID(keepResult.result);

    DataStructure removeDs = BuildFiveFeatureData();
    auto removeResult = filter.execute(removeDs, MakeArgs(1ULL, 1ULL, 3ULL));
    SIMPLNX_RESULT_REQUIRE_VALID(removeResult.result);

    REQUIRE(ReadFeatureIds(keepDs) == ReadFeatureIds(removeDs));
    // Features 1 and 4 survive, renumbered 1 and 2.
    const std::vector<int32> expected = {1, 1, 1, 1, 1, 0, 0, 0, 2, 2, 2, 0};
    REQUIRE(ReadFeatureIds(keepDs) == expected);
  }

  SECTION("Survivors are renumbered contiguously from 1 with no gaps")
  {
    DataStructure dataStructure = BuildFiveFeatureData();
    auto executeResult = filter.execute(dataStructure, MakeArgs(0ULL, 0ULL, 3ULL));
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    const std::set<int32> survivors = SurvivingIdSet(dataStructure);
    REQUIRE(survivors.size() == 3);
    for(int32 expectedId = 1; expectedId <= 3; expectedId++)
    {
      REQUIRE(survivors.count(expectedId) == 1);
    }

    // The compacted Attribute Matrix holds the dummy tuple plus one per survivor.
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_RankingArrayPath));
    REQUIRE(RequireTupleCount(dataStructure.getDataRefAs<Int32ArrayType>(k_RankingArrayPath).getNumberOfTuples()) == 4);
  }

  SECTION("Keeping k largest is a superset of keeping k-1 largest")
  {
    // Compare against the ORIGINAL ids, since renumbering differs between the two runs.
    // Keeping 2 gives {1, 4}; keeping 3 gives {1, 4, 3}. Compare cell-wise: every cell surviving
    // under k=2 must also survive under k=3.
    DataStructure smallDs = BuildFiveFeatureData();
    auto smallDsResult = filter.execute(smallDs, MakeArgs(0ULL, 0ULL, 2ULL)).result;
    SIMPLNX_RESULT_REQUIRE_VALID(smallDsResult);
    DataStructure largeDs = BuildFiveFeatureData();
    auto largeDsResult = filter.execute(largeDs, MakeArgs(0ULL, 0ULL, 3ULL)).result;
    SIMPLNX_RESULT_REQUIRE_VALID(largeDsResult);

    const std::vector<int32> smallIds = ReadFeatureIds(smallDs);
    const std::vector<int32> largeIds = ReadFeatureIds(largeDs);
    REQUIRE(smallIds.size() == largeIds.size());
    for(usize i = 0; i < smallIds.size(); i++)
    {
      if(smallIds[i] > 0)
      {
        REQUIRE(largeIds[i] > 0);
      }
    }
  }
}

TEST_CASE("SimplnxCore::KeepRemoveRankedFeaturesFilter: Remove with percent criteria", "[SimplnxCore][KeepRemoveRankedFeatures]")
{
  unit_test::LoadPlugins();
  KeepRemoveRankedFeaturesFilter filter;

  SECTION("Remove 40% of the Feature count, ranked smallest first")
  {
    // 0.40 * 5 = 2, so features 2 and 5 (both size 1, 2 first on id order) are removed.
    // Survivors 1, 3, 4 renumber to 1, 2, 3 by ascending original id.
    DataStructure dataStructure = BuildFiveFeatureData();
    Arguments args = MakeArgs(1ULL, 1ULL, 2ULL);
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Criterion_Key, std::make_any<ChoicesParameter::ValueType>(1ULL));
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Percent_Key, std::make_any<float64>(40.0));

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    const std::vector<int32> expected = {1, 1, 1, 1, 1, 0, 2, 2, 3, 3, 3, 0};
    REQUIRE(ReadFeatureIds(dataStructure) == expected);

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }

  SECTION("Remove Features making up the smallest 20% of summed size")
  {
    // Total = 12, target = 2.4. Smallest first: 2 (1) -> 1.0, 5 (1) -> 2.0, 3 (2) -> 4.0 crosses.
    // So features 2, 5 and 3 are removed; 1 and 4 survive and renumber to 1 and 2.
    DataStructure dataStructure = BuildFiveFeatureData();
    Arguments args = MakeArgs(1ULL, 1ULL, 2ULL);
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Criterion_Key, std::make_any<ChoicesParameter::ValueType>(2ULL));
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Percent_Key, std::make_any<float64>(20.0));

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    const std::vector<int32> expected = {1, 1, 1, 1, 1, 0, 0, 0, 2, 2, 2, 0};
    REQUIRE(ReadFeatureIds(dataStructure) == expected);

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("SimplnxCore::KeepRemoveRankedFeaturesFilter: Unsigned ranking array", "[SimplnxCore][KeepRemoveRankedFeatures]")
{
  unit_test::LoadPlugins();
  KeepRemoveRankedFeaturesFilter filter;

  // Exercises the is_signed_v == false branch, where the negative value check is compiled out.
  DataStructure dataStructure = BuildTestData();
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(k_FeatureAmPath));
  auto& featureAmRef = dataStructure.getDataRefAs<AttributeMatrix>(k_FeatureAmPath);
  auto* sizesPtr = unit_test::CreateTestDataArray<uint16>(dataStructure, "UnsignedSizes", {5}, {1}, featureAmRef.getId());
  auto& sizesRef = sizesPtr->getDataStoreRef();
  const std::vector<uint16> sizes = {0, 4, 1, 2, 3};
  for(usize i = 0; i < sizes.size(); i++)
  {
    sizesRef[i] = sizes[i];
  }

  Arguments args = MakeArgs(0ULL, 0ULL, 2ULL);
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_RankingArrayPath_Key, std::make_any<DataPath>(DataPath({k_DataContainer, k_CellFeatureData, "UnsignedSizes"})));
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Criterion_Key, std::make_any<ChoicesParameter::ValueType>(2ULL));
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Percent_Key, std::make_any<float64>(70.0));

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const std::vector<int32> expected = {1, 1, 1, 0, 0, 1, 2, 2, 2, 0};
  REQUIRE(ReadFeatureIds(dataStructure) == expected);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::KeepRemoveRankedFeaturesFilter: Strict Feature Ids", "[SimplnxCore][KeepRemoveRankedFeaturesFilter][StrictFeatureIds]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure;
  namespace Fixture = feature_removal_test::strict_feature_ids;
  const auto parents = Fixture::BuildInput<int32>(dataStructure);

  KeepRemoveRankedFeaturesFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(Fixture::k_GeometryPath));
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(Fixture::k_CellPath.createChildPath("Ids")));
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_RankingArrayPath_Key, std::make_any<DataPath>(Fixture::k_FeatureValuesPath));
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_FillRemovedFeatures_Key, std::make_any<bool>(true));

  int32 expectedCode = 0;
  DataPath offendingPath;
  SECTION("Correct Cell and Feature Attribute Matrices")
  {
  }
  SECTION("Feature Ids in a second Attribute Matrix with the same tuple shape")
  {
    offendingPath = Fixture::k_OtherValuesPath;
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(offendingPath));
    expectedCode = -78125;
  }
  SECTION("Feature array outside the selected geometry")
  {
    offendingPath = DataPath({"Elsewhere", "External Features", "Feature Values"});
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_RankingArrayPath_Key, std::make_any<DataPath>(offendingPath));
    expectedCode = -78127;
  }
  SECTION("Feature array under a plain DataGroup")
  {
    REQUIRE(unit_test::CreateTestDataArray<int32>(dataStructure, "Ungrouped Features", {4}, {1}, parents.elsewhere) != nullptr);
    offendingPath = DataPath({"Elsewhere", "Ungrouped Features"});
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_RankingArrayPath_Key, std::make_any<DataPath>(offendingPath));
    expectedCode = -78127;
  }
  SECTION("Feature array in the Cell Attribute Matrix")
  {
    offendingPath = Fixture::k_CellPath.createChildPath("Cell Feature Values");
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_RankingArrayPath_Key, std::make_any<DataPath>(offendingPath));
    expectedCode = -78127;
  }
  SECTION("Feature Ids through a shared Cell Attribute Matrix")
  {
    REQUIRE(dataStructure.setAdditionalParent(parents.cells, parents.elsewhere));
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Elsewhere", "Cells", "Ids"})));
  }
  SECTION("Ignored array in a second Attribute Matrix")
  {
    offendingPath = Fixture::k_OtherValuesPath;
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_IgnoredDataArrayPaths_Key, std::make_any<std::vector<DataPath>>(std::vector<DataPath>{Fixture::k_OtherValuesPath}));
    expectedCode = -78126;
  }
  SECTION("Unused ignore list with fill disabled")
  {
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_FillRemovedFeatures_Key, std::make_any<bool>(false));
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_IgnoredDataArrayPaths_Key, std::make_any<std::vector<DataPath>>(std::vector<DataPath>{Fixture::k_OtherValuesPath}));
  }
  const auto result = filter.preflight(dataStructure, args);
  Fixture::CheckPreflight(result, expectedCode, offendingPath);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::KeepRemoveRankedFeaturesFilter: Shared Cell Paths and Selected Feature Matrix", "[SimplnxCore][KeepRemoveRankedFeaturesFilter][StrictFeatureIds]")
{
  unit_test::LoadPlugins();
  const bool useAliasForIds = GENERATE(false, true);
  CAPTURE(useAliasForIds);
  DataStructure dataStructure;
  namespace Fixture = feature_removal_test::shared_cell_paths;
  Fixture::BuildInput<int32>(dataStructure, {0, 3, 1});

  KeepRemoveRankedFeaturesFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(Fixture::k_GeometryPath));
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>((useAliasForIds ? Fixture::k_AliasCellPath : Fixture::k_CellPath).createChildPath("Ids")));
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_RankingArrayPath_Key, std::make_any<DataPath>(Fixture::k_FeatureValuesPath));
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Operation_Key, std::make_any<uint64>(0));
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_NumFeatures_Key, std::make_any<uint64>(1));
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_FillRemovedFeatures_Key, std::make_any<bool>(true));
  const auto ignoreParent = useAliasForIds ? Fixture::k_CellPath : Fixture::k_AliasCellPath;
  args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_IgnoredDataArrayPaths_Key,
                      std::make_any<std::vector<DataPath>>(std::vector<DataPath>{ignoreParent.createChildPath("Ignored"), ignoreParent.createChildPath("Ids")}));
  const auto preflight = filter.preflight(dataStructure, args);
  Fixture::CheckCompactionPreview(dataStructure, preflight);
  const auto execute = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(execute.result);
  Fixture::CheckCompaction(dataStructure);
  Fixture::CheckIgnoredValues(dataStructure);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::KeepRemoveRankedFeaturesFilter: Preflight validation", "[SimplnxCore][KeepRemoveRankedFeatures]")
{
  unit_test::LoadPlugins();
  KeepRemoveRankedFeaturesFilter filter;

  SECTION("Number of Features of 0 is an error")
  {
    DataStructure dataStructure = BuildTestData();
    Arguments args = MakeArgs(0ULL, 0ULL, 0ULL);
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  }

  SECTION("Number of Features above the feature count warns and clamps")
  {
    // 99 requested but only 4 features exist. Keep-largest so the clamp leaves everything surviving
    // rather than tripping the all-flagged error.
    DataStructure dataStructure = BuildTestData();
    Arguments args = MakeArgs(0ULL, 0ULL, 99ULL);
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    REQUIRE(HasWarningCode(preflightResult.output_actions.warnings(), -78120));
  }

  SECTION("Percent at or below 0 is an error")
  {
    DataStructure dataStructure = BuildTestData();
    Arguments args = MakeArgs(0ULL, 0ULL, 2ULL);
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Criterion_Key, std::make_any<ChoicesParameter::ValueType>(1ULL));
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Percent_Key, std::make_any<float64>(0.0));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  }

  SECTION("Percent above 100 is an error")
  {
    DataStructure dataStructure = BuildTestData();
    Arguments args = MakeArgs(0ULL, 0ULL, 2ULL);
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Criterion_Key, std::make_any<ChoicesParameter::ValueType>(1ULL));
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_Percent_Key, std::make_any<float64>(100.1));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  }

  SECTION("A Feature Attribute Matrix holding only the dummy feature is an error")
  {
    DataStructure dataStructure = BuildTestData();
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(k_FeatureAmPath));
    auto& featureAmRef = dataStructure.getDataRefAs<AttributeMatrix>(k_FeatureAmPath);
    auto featureAmRefResizeResult = featureAmRef.resizeTuples({1});
    SIMPLNX_RESULT_REQUIRE_VALID(featureAmRefResizeResult);

    Arguments args = MakeArgs(0ULL, 0ULL, 2ULL);
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  }

  SECTION("Keeping every feature flags nothing and warns")
  {
    DataStructure dataStructure = BuildTestData();
    Arguments args = MakeArgs(0ULL, 0ULL, 4ULL);
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    REQUIRE(HasWarningCode(preflightResult.output_actions.warnings(), -78123));
  }

  SECTION("Removing every feature warns at preflight and fails at execute")
  {
    DataStructure dataStructure = BuildTestData();
    Arguments args = MakeArgs(1ULL, 0ULL, 4ULL);
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    REQUIRE(HasWarningCode(preflightResult.output_actions.warnings(), -78124));

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  }

  SECTION("A ranking array whose parent is not an Attribute Matrix is an error")
  {
    DataStructure dataStructure = BuildTestData();
    // Put a feature-shaped array under a plain DataGroup rather than an Attribute Matrix.
    auto* groupPtr = DataGroup::Create(dataStructure, "NotAnAttributeMatrix");
    unit_test::CreateTestDataArray<int32>(dataStructure, "Sizes", {5}, {1}, groupPtr->getId());

    Arguments args = MakeArgs(0ULL, 0ULL, 2ULL);
    args.insertOrAssign(KeepRemoveRankedFeaturesFilter::k_RankingArrayPath_Key, std::make_any<DataPath>(DataPath({"NotAnAttributeMatrix", "Sizes"})));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors().front().code == -78127);
  }

  SECTION("A NeighborList in the Feature Attribute Matrix produces a warning")
  {
    DataStructure dataStructure = BuildTestData();
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(k_FeatureAmPath));
    auto& featureAmRef = dataStructure.getDataRefAs<AttributeMatrix>(k_FeatureAmPath);
    auto* neighborListPtr = Int32NeighborListType::Create(dataStructure, "NeighborList", ShapeType{5}, featureAmRef.getId());
    REQUIRE(neighborListPtr != nullptr);

    auto preflightResult = filter.preflight(dataStructure, MakeArgs(0ULL, 0ULL, 2ULL));
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    // Assert both the code and that the message names the list that will actually be removed.
    const auto& warnings = preflightResult.output_actions.warnings();
    const auto neighborListWarning = std::ranges::find_if(warnings, [](const Warning& warning) { return warning.code == -5558; });
    REQUIRE(neighborListWarning != warnings.cend());
    REQUIRE(neighborListWarning->message.find("NeighborList") != std::string::npos);
  }

  SECTION("Number of Features above the count clamps at execute as well as preflight")
  {
    // Keep-largest with a count of 99 clamps to 4, keeping every Feature and removing nothing.
    DataStructure dataStructure = BuildTestData();
    Arguments args = MakeArgs(0ULL, 0ULL, 99ULL);

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    // Nothing removed, so FeatureIds are untouched and the Attribute Matrix keeps all 5 tuples.
    const std::vector<int32> expected = {1, 1, 1, 2, 3, 1, 4, 4, 4, 3};
    REQUIRE(ReadFeatureIds(dataStructure) == expected);
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_RankingArrayPath));
    REQUIRE(RequireTupleCount(dataStructure.getDataRefAs<Int32ArrayType>(k_RankingArrayPath).getNumberOfTuples()) == 5);
  }
}

TEST_CASE("SimplnxCore::KeepRemoveRankedFeaturesFilter: Preflight Stale Arrays", "[SimplnxCore][KeepRemoveRankedFeaturesFilter][preflight]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure = BuildTestData();
  const auto* featureAmPtr = dataStructure.getDataAs<AttributeMatrix>(k_FeatureAmPath);
  REQUIRE(featureAmPtr != nullptr);
  const DataPath neighborListPath = k_FeatureAmPath.createChildPath("NeighborList");
  const DataPath labelsPath = k_FeatureAmPath.createChildPath("Labels");
  REQUIRE(Int32NeighborListType::Create(dataStructure, "NeighborList", featureAmPtr->getShape().requireDimensions(), featureAmPtr->getId()) != nullptr);
  REQUIRE(StringArray::CreateWithValues(dataStructure, "Labels", featureAmPtr->getShape().requireDimensions(), {"Background", "One", "Two", "Three", "Four"}, featureAmPtr->getId()) != nullptr);

  KeepRemoveRankedFeaturesFilter filter;
  auto preflightResult = filter.preflight(dataStructure, MakeArgs(0, 0, 2));
  const auto report = feature_removal_test::GetStaleArrayReport(preflightResult);
  CHECK(report.find(k_RankingArrayPath.toString()) != std::string::npos);
  CHECK(report.find(neighborListPath.toString()) == std::string::npos);
  CHECK(report.find(labelsPath.toString()) == std::string::npos);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::KeepRemoveRankedFeatures: indexed statistics can feed ranking in a single pipeline", "[SimplnxCore][KeepRemoveRankedFeatures][TupleShape]")
{
  using StatisticsType = ComputeArrayStatisticsFilter;
  using RankType = KeepRemoveRankedFeaturesFilter;
  const DataPath means = k_FeatureAmPath.createChildPath("MeanValue");
  const DataPath lengths = k_FeatureAmPath.createChildPath("CellCount");
  const std::vector<int32> original{0, 1, 2, 3, 4, 5, 6};
  const auto makeInput = [&] {
    DataStructure data;
    auto* imagePtr = ImageGeom::Create(data, k_DataContainer);
    REQUIRE(imagePtr != nullptr);
    imagePtr->setDimensions({7, 1, 1});
    REQUIRE(imagePtr->setSpacing({1, 1, 1}).valid());
    auto* cellsPtr = AttributeMatrix::Create(data, k_CellData, TupleShapeType({1, 1, 7}), imagePtr->getId());
    REQUIRE(cellsPtr != nullptr);
    imagePtr->setCellData(*cellsPtr);
    auto* idsPtr = unit_test::CreateTestDataArray<int32>(data, k_FeatureIds, {1, 1, 7}, {1}, cellsPtr->getId());
    REQUIRE(idsPtr != nullptr);
    const auto written = idsPtr->getDataStoreRef().copyFromBuffer(0, original);
    SIMPLNX_RESULT_REQUIRE_VALID(written);
    return data;
  };
  auto statsArgs = StatisticsType().getDefaultArguments();
  statsArgs.insertOrAssign(StatisticsType::k_ComputeByIndex_Key, std::make_any<bool>(true));
  statsArgs.insertOrAssign(StatisticsType::k_SelectedArrayPath_Key, std::make_any<DataPath>(k_FeatureIdsPath));
  statsArgs.insertOrAssign(StatisticsType::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(k_FeatureIdsPath));
  statsArgs.insertOrAssign(StatisticsType::k_DestinationAttributeMatrixPath_Key, std::make_any<DataPath>(k_FeatureAmPath));
  statsArgs.insertOrAssign(StatisticsType::k_FindLength_Key, std::make_any<bool>(true));
  statsArgs.insertOrAssign(StatisticsType::k_LengthArrayName_Key, std::make_any<std::string>("CellCount"));
  statsArgs.insertOrAssign(StatisticsType::k_FindMean_Key, std::make_any<bool>(true));
  statsArgs.insertOrAssign(StatisticsType::k_MeanArrayName_Key, std::make_any<std::string>("MeanValue"));
  auto rankArgs = MakeArgs(0, 0, 2);
  rankArgs.insertOrAssign(RankType::k_RankingArrayPath_Key, std::make_any<DataPath>(means));

  const auto checkRows = [&](const DataStructure& data, const std::vector<float32>& expected) {
    const auto* matrixPtr = data.getDataAs<AttributeMatrix>(k_FeatureAmPath);
    const auto* meansPtr = data.getDataAs<Float32ArrayType>(means);
    const auto* countsPtr = data.getDataAs<UInt64ArrayType>(lengths);
    REQUIRE(matrixPtr != nullptr);
    REQUIRE(meansPtr != nullptr);
    REQUIRE(countsPtr != nullptr);
    REQUIRE(RequireTupleCount(matrixPtr->getNumberOfTuples()) == expected.size());
    REQUIRE(meansPtr->getTupleShape().compareShape(matrixPtr->getShape()) == ShapeComparison::Equal);
    REQUIRE(countsPtr->getTupleShape().compareShape(matrixPtr->getShape()) == ShapeComparison::Equal);
    for(usize i = 0; i < expected.size(); ++i)
    {
      CHECK((*meansPtr)[i] == expected[i]);
      CHECK((*countsPtr)[i] == 1);
    }
  };

  SECTION("A pending table still rejects invalid selection parameters")
  {
    auto preview = makeInput();
    const auto stats = StatisticsType().preflight(preview, statsArgs);
    SIMPLNX_RESULT_REQUIRE_VALID(stats.output_actions);
    const auto applied = stats.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
    SIMPLNX_RESULT_REQUIRE_VALID(applied);
    const auto criterion = GENERATE(0ULL, 1ULL, 2ULL);
    rankArgs.insertOrAssign(RankType::k_Criterion_Key, std::make_any<ChoicesParameter::ValueType>(criterion));
    rankArgs.insertOrAssign(RankType::k_NumFeatures_Key, std::make_any<uint64>(0));
    rankArgs.insertOrAssign(RankType::k_Percent_Key, std::make_any<float64>(criterion == 1 ? 0.0 : 101.0));
    const auto invalid = RankType().preflight(preview, rankArgs);
    SIMPLNX_RESULT_REQUIRE_INVALID(invalid.output_actions);
    REQUIRE_FALSE(invalid.output_actions.errors().empty());
    CHECK(invalid.output_actions.errors().front().code == (criterion == 0 ? -78103 : -78102));
    CHECK(ReadFeatureIds(preview) == original);
  }

  SECTION("Known inputs remain unchanged when a request fails")
  {
    auto live = makeInput();
    const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
    unit_test::AlgorithmTestScope scope(scenario);
    const auto stats = scope.executeFilter(StatisticsType(), live, statsArgs);
    SIMPLNX_RESULT_REQUIRE_VALID(stats.result);
    checkRows(live, {0, 1, 2, 3, 4, 5, 6});
    rankArgs.insertOrAssign(RankType::k_NumFeatures_Key, std::make_any<uint64>(0));
    const auto rejected = RankType().execute(live, rankArgs);
    SIMPLNX_RESULT_REQUIRE_INVALID(rejected.result);
    REQUIRE_FALSE(rejected.result.errors().empty());
    CHECK(rejected.result.errors().front().code == -78103);
    CHECK(ReadFeatureIds(live) == original);
    checkRows(live, {0, 1, 2, 3, 4, 5, 6});
  }

  SECTION("Each ranking criterion defers population checks and resolves its own output")
  {
    const auto criterion = GENERATE(0ULL, 1ULL, 2ULL);
    rankArgs.insertOrAssign(RankType::k_Criterion_Key, std::make_any<ChoicesParameter::ValueType>(criterion));
    rankArgs.insertOrAssign(RankType::k_Percent_Key, std::make_any<float64>(50.0));
    Pipeline pipeline;
    REQUIRE(pipeline.push_back(std::make_unique<StatisticsType>(), statsArgs));
    REQUIRE(pipeline.push_back(std::make_unique<RankType>(), rankArgs));
    auto preview = makeInput();
    REQUIRE(pipeline.preflight(preview, false));
    const auto* rankPtr = dynamic_cast<const PipelineFilter*>(pipeline.at(1));
    REQUIRE(rankPtr != nullptr);
    for(const auto code : {-78120, -78121, -78123, -78124})
    {
      CHECK_FALSE(HasWarningCode(rankPtr->getWarnings(), code));
    }
    for(usize step = 0; step < 2; ++step)
    {
      const auto& snapshot = pipeline.at(step)->getPreflightStructure();
      const auto* matrixPtr = snapshot.getDataAs<AttributeMatrix>(k_FeatureAmPath);
      REQUIRE(matrixPtr != nullptr);
      CHECK_FALSE(matrixPtr->getNumberOfTuples().has_value());
      for(const auto& path : {means, lengths})
      {
        const auto* arrayPtr = snapshot.getDataAs<IArray>(path);
        REQUIRE(arrayPtr != nullptr);
        CHECK_FALSE(arrayPtr->getNumberOfTuples().has_value());
      }
    }
    auto live = makeInput();
    const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
    unit_test::AlgorithmTestScope scope(scenario);
    REQUIRE(scope.executeFilter(pipeline, live, false));
    if(criterion == 1)
    {
      checkRows(live, {0, 4, 5, 6});
      CHECK(ReadFeatureIds(live) == std::vector<int32>{0, 0, 0, 0, 1, 2, 3});
    }
    else
    {
      checkRows(live, {0, 5, 6});
      CHECK(ReadFeatureIds(live) == std::vector<int32>{0, 0, 0, 0, 0, 1, 2});
    }
  }
}

TEST_CASE("SimplnxCore::KeepRemoveRankedFeatures: only the post-removal feature shape becomes unresolved", "[SimplnxCore][KeepRemoveRankedFeatures][TupleShape]")
{
  const auto rows = GENERATE(usize{0}, usize{1}, usize{5});
  auto live = BuildTestData();
  auto* matrixPtr = live.getDataAs<AttributeMatrix>(k_FeatureAmPath);
  REQUIRE(matrixPtr != nullptr);
  REQUIRE(matrixPtr->resizeTuples({rows}).valid());
  const auto original = ReadFeatureIds(live);
  KeepRemoveRankedFeaturesFilter filter;
  const auto args = MakeArgs(0, 0, 2);
  const auto result = filter.preflight(live, args);
  if(rows < 2)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE_FALSE(result.output_actions.errors().empty());
    CHECK(result.output_actions.errors().front().code == -78101);
    const auto rejected = filter.execute(live, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(rejected.result);
    CHECK(ReadFeatureIds(live) == original);
    CHECK(RequireTupleCount(matrixPtr->getNumberOfTuples()) == rows);
    return;
  }
  SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  DataStructure preview(live);
  const auto applied = result.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto* projectedPtr = preview.getDataAs<AttributeMatrix>(k_FeatureAmPath);
  REQUIRE(projectedPtr != nullptr);
  CHECK_FALSE(projectedPtr->getNumberOfTuples().has_value());
  CHECK(RequireTupleCount(matrixPtr->getNumberOfTuples()) == 5);
  CHECK(ReadFeatureIds(live) == original);
  CHECK(ReadFeatureIds(preview) == original);
}

TEST_CASE("SimplnxCore::KeepRemoveRankedFeatures: keeping all features can still flatten the table", "[SimplnxCore][KeepRemoveRankedFeatures][TupleShape]")
{
  const bool flat = GENERATE(true, false);
  auto live = BuildTestData();
  auto* matrixPtr = live.getDataAs<AttributeMatrix>(k_FeatureAmPath);
  REQUIRE(matrixPtr != nullptr);
  if(!flat)
  {
    REQUIRE(matrixPtr->resizeTuples({1, 5}).valid());
  }
  KeepRemoveRankedFeaturesFilter filter;
  const auto args = MakeArgs(0, 0, 4);
  const auto result = filter.preflight(live, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  DataStructure preview(live);
  const auto applied = result.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto* projectedPtr = preview.getDataAs<AttributeMatrix>(k_FeatureAmPath);
  REQUIRE(projectedPtr != nullptr);
  const auto executed = filter.execute(live, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executed.result);
  CHECK(matrixPtr->getShape().compareShape(TupleShapeType({5})) == ShapeComparison::Equal);
  if(flat || projectedPtr->getNumberOfTuples().has_value())
  {
    CHECK(projectedPtr->getShape().compareShape(matrixPtr->getShape()) == ShapeComparison::Equal);
  }
}
