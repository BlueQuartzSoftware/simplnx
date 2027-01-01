#include "SimplnxCore/Filters/IterativeClosestPointFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <limits>
#include <string>

namespace fs = std::filesystem;
using namespace nx::core;
using namespace nx::core::constants;

TEST_CASE("SimplnxCore::IterativeClosestPointFilter: Create Filter", "[DREAM3DReview][IterativeClosestPointFilter]")
{
  unit_test::LoadPlugins();

  IterativeClosestPointFilter filter;
  DataStructure dataStructure;
  Arguments args;

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  REQUIRE(preflightResult.output_actions.invalid());

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  REQUIRE(executeResult.result.invalid());

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::IterativeClosestPointFilter: Test Algorithm", "[DREAM3DReview][IterativeClosestPointFilter]")
{
  unit_test::LoadPlugins();

  IterativeClosestPointFilter filter;
  DataStructure dataStructure = unit_test::CreateDataStructure();
  Arguments args;

  DataPath movingVertexPath({constants::k_SmallIN100, constants::k_EbsdScanData, constants::k_VertexGeometry});
  auto* movingVertexGeomPtr = dataStructure.getDataAs<VertexGeom>(movingVertexPath);

  uint64 numIterations = 1;
  bool applyTransformation = true;
  DataPath transformArrayPath({constants::k_SmallIN100, "Transform Array"});

  auto* targetVertexGeomPtr = VertexGeom::Create(dataStructure, "Vertex Geometry 2", movingVertexGeomPtr->getParentIds().front());
  auto* eulerData2Ptr = Float32ArrayType::CreateWithStore<DataStore<float>>(dataStructure, "Euler 2", {RequireTupleCount(movingVertexGeomPtr->getVertices()->getNumberOfTuples())}, {3},
                                                                            targetVertexGeomPtr->getParentIds().front());
  targetVertexGeomPtr->setVertices(*eulerData2Ptr);

  DataPath targetVertexPath({constants::k_SmallIN100, constants::k_EbsdScanData, targetVertexGeomPtr->getName()});

  auto* vertices1Ptr = movingVertexGeomPtr->getVertices();
  auto* vertices2Ptr = targetVertexGeomPtr->getVertices();
  usize numVertices = vertices1Ptr->getSize();
  for(usize i = 0; i < numVertices; i++)
  {
    (*vertices1Ptr)[i] = static_cast<float32>(i);
    (*vertices2Ptr)[i] = static_cast<float32>(i);
  }

  args.insertOrAssign(IterativeClosestPointFilter::k_MovingVertexPath_Key, std::make_any<DataPath>(movingVertexPath));
  args.insertOrAssign(IterativeClosestPointFilter::k_TargetVertexPath_Key, std::make_any<DataPath>(targetVertexPath));
  args.insertOrAssign(IterativeClosestPointFilter::k_NumIterations_Key, std::make_any<uint64>(numIterations));
  args.insertOrAssign(IterativeClosestPointFilter::k_ApplyTransformation_Key, std::make_any<bool>(applyTransformation));
  args.insertOrAssign(IterativeClosestPointFilter::k_TransformArrayPath_Key, std::make_any<DataPath>(transformArrayPath));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::IterativeClosestPointFilter: SIMPL Backwards Compatibility", "[SimplnxCore][IterativeClosestPointFilter][BackwardsCompatibility]")
{
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / "6_5" / "IterativeClosestPointFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<IterativeClosestPointFilter>::uuid);
  CHECK(args.value<DataPath>(IterativeClosestPointFilter::k_MovingVertexPath_Key) == DataPath({"MovingGeometry"}));
  CHECK(args.value<DataPath>(IterativeClosestPointFilter::k_TargetVertexPath_Key) == DataPath({"TargetGeometry"}));
  CHECK(args.value<uint64>(IterativeClosestPointFilter::k_NumIterations_Key) == 5);
  CHECK(args.value<bool>(IterativeClosestPointFilter::k_ApplyTransformation_Key) == true);
  CHECK(args.value<DataPath>(IterativeClosestPointFilter::k_TransformArrayPath_Key) == DataPath({"TransformArray"}));
}
