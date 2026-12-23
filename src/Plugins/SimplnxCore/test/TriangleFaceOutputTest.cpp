#include "SimplnxCore/Filters/ComputeTriangleAreasFilter.hpp"
#include "SimplnxCore/Filters/TriangleCentroidFilter.hpp"
#include "SimplnxCore/Filters/TriangleDihedralAngleFilter.hpp"
#include "SimplnxCore/Filters/TriangleNormalFilter.hpp"

#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <array>

using namespace nx::core;

namespace
{
const DataPath k_Mesh({"Mesh"});
const DataPath k_Table = k_Mesh.createChildPath("Face Data");

// Keep the two lists independent of their optional Attribute Matrices. Real
// creation actions provide the same deferred stores that a producer would use.
TriangleGeom* CreateMesh(DataStructure& data, const TupleShapeType& vertices, const TupleShapeType& faces)
{
  auto* meshPtr = TriangleGeom::Create(data, k_Mesh.getTargetName());
  REQUIRE(meshPtr != nullptr);
  meshPtr->setUnits(IGeometry::LengthUnit::Meter);
  const auto vertexPath = k_Mesh.createChildPath("Points");
  const auto facePath = k_Mesh.createChildPath("Triangles");
  const auto vertexResult = CreateArrayAction(DataType::float32, vertices, {3}, vertexPath).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(vertexResult);
  const auto faceResult = CreateArrayAction(DataType::uint64, faces, {3}, facePath).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(faceResult);
  meshPtr->setVertexListId(data.getId(vertexPath));
  meshPtr->setFaceListId(data.getId(facePath));
  return meshPtr;
}
} // namespace

TEMPLATE_TEST_CASE("SimplnxCore::Triangle face outputs preserve the destination shape", "[SimplnxCore][TriangleFaceOutput]", ComputeTriangleAreasFilter, TriangleNormalFilter, TriangleCentroidFilter,
                   TriangleDihedralAngleFilter)
{
  DataStructure data;
  TestType filter;
  Arguments args;
  args.insertOrAssign("input_triangle_geometry_path", k_Mesh);
  const auto pending = TupleShapeType::ExecutionDependent();
  const TupleShapeType two({2});
  const TupleShapeType four({4});
  const TupleShapeType empty({0});

  auto vertexShape = four;
  auto faceShape = two;
  auto matrixShape = TupleShapeType({1, 2});
  bool expectPending = false;
  bool expectEmpty = false;
  int32 expectedError = 0;
  SECTION("Known equal products with different ranks")
  {
  }
  SECTION("Both lists are empty")
  {
    vertexShape = faceShape = matrixShape = empty;
    expectEmpty = true;
  }
  SECTION("Pending face list and known matrix")
  {
    faceShape = pending;
  }
  SECTION("Pending vertices and known faces")
  {
    vertexShape = pending;
  }
  SECTION("Pending face matrix")
  {
    matrixShape = pending;
    expectPending = true;
  }
  SECTION("Pending lists and matrix")
  {
    vertexShape = faceShape = matrixShape = pending;
    expectPending = true;
  }
  SECTION("Missing vertices")
  {
    expectedError = -4510;
  }
  SECTION("Missing faces must not look like a known empty mesh")
  {
    vertexShape = faceShape = matrixShape = empty;
    expectedError = -4512;
  }
  SECTION("Known mismatch remains an error with pending vertices")
  {
    vertexShape = pending;
    matrixShape = TupleShapeType({3});
    expectedError = -4501;
  }

  SECTION("An absent face matrix is a filter error, not an invalid mesh")
  {
    auto* meshPtr = CreateMesh(data, four, two);
    const auto validation = meshPtr->validate();
    SIMPLNX_RESULT_REQUIRE_VALID(validation);
    const auto result = filter.preflight(data, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    return;
  }

  auto* meshPtr = CreateMesh(data, vertexShape, faceShape);
  auto* tablePtr = AttributeMatrix::Create(data, k_Table.getTargetName(), matrixShape, meshPtr->getId());
  REQUIRE(tablePtr != nullptr);
  meshPtr->setFaceAttributeMatrix(*tablePtr);
  if(expectedError == -4510 || expectedError == -4512)
  {
    REQUIRE(data.removeData(k_Mesh.createChildPath(expectedError == -4510 ? "Points" : "Triangles")));
  }

  const auto preview = filter.preflight(data, args);
  if(expectedError != 0)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(preview.output_actions);
    REQUIRE(preview.output_actions.errors().size() == 1);
    CHECK(preview.output_actions.errors().front().code == expectedError);
    return;
  }

  SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
  const auto& actions = preview.output_actions.value();
  REQUIRE(actions.actions.size() == 1);
  const auto* actionPtr = dynamic_cast<const CreateArrayAction*>(actions.actions.front().get());
  REQUIRE(actionPtr != nullptr);
  CHECK(actionPtr->path().getParent() == k_Table);
  DataStructure snapshot = data;
  const auto applied = actions.applyAll(snapshot, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto* outputPtr = snapshot.getDataAs<IArray>(actionPtr->path());
  REQUIRE(outputPtr != nullptr);
  if(expectPending)
  {
    CHECK_FALSE(outputPtr->getNumberOfTuples().has_value());
  }
  else
  {
    const ShapeType expected = expectEmpty ? ShapeType{0} : ShapeType{1, 2};
    CHECK(outputPtr->getTupleShape().copyDimensions() == expected);
  }
  if(expectPending && !faceShape.getNumberOfTuples().has_value())
  {
    // The producer resolves a square as two triangles. Its table is intentionally rank two.
    const auto vertexResize = meshPtr->resizeVertexList(4);
    SIMPLNX_RESULT_REQUIRE_VALID(vertexResize);
    const auto faceResize = meshPtr->resizeFaceList(2);
    SIMPLNX_RESULT_REQUIRE_VALID(faceResize);
    const auto tableResize = tablePtr->resizeTuples({1, 2});
    SIMPLNX_RESULT_REQUIRE_VALID(tableResize);
    const std::array<float32, 12> points{0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0};
    const std::array<uint64, 6> triangles{0, 1, 2, 0, 2, 3};
    const auto pointWrite = meshPtr->getVerticesRef().getDataStoreRef().copyFromBuffer(0, nonstd::span<const float32>(points));
    SIMPLNX_RESULT_REQUIRE_VALID(pointWrite);
    const auto triangleWrite = meshPtr->getFacesRef().getDataStoreRef().copyFromBuffer(0, nonstd::span<const uint64>(triangles));
    SIMPLNX_RESULT_REQUIRE_VALID(triangleWrite);
    const auto execution = filter.execute(data, args);
    SIMPLNX_RESULT_REQUIRE_VALID(execution.result);
    const auto* actualPtr = data.getDataAs<Float64ArrayType>(actionPtr->path());
    REQUIRE(actualPtr != nullptr);
    CHECK(actualPtr->getTupleShape().copyDimensions() == ShapeType{1, 2});
    CHECK_FALSE(outputPtr->getNumberOfTuples().has_value());
  }
  else if(expectPending || !faceShape.getNumberOfTuples().has_value() || !vertexShape.getNumberOfTuples().has_value())
  {
    const auto execution = filter.execute(data, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(execution.result);
    REQUIRE_FALSE(execution.result.errors().empty());
    CHECK(execution.result.errors().front().code == -79012);
  }
}
