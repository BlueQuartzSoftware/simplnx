#include "SimplnxCore/Filters/ApproximatePointCloudHullFilter.hpp"
#include "SimplnxCore/Filters/ComputeCoordinateThresholdFilter.hpp"
#include "SimplnxCore/Filters/ComputeFeatureBoundsFilter.hpp"
#include "SimplnxCore/Filters/ComputeTriangleAreasFilter.hpp"
#include "SimplnxCore/Filters/ComputeVertexToTriangleDistancesFilter.hpp"
#include "SimplnxCore/Filters/ExtractInternalSurfacesFromTriangleGeometryFilter.hpp"
#include "SimplnxCore/Filters/ExtractTripleLinesFilter.hpp"
#include "SimplnxCore/Filters/LabelTriangleGeometryFilter.hpp"
#include "SimplnxCore/Filters/RemoveFlaggedEdgesFilter.hpp"
#include "SimplnxCore/Filters/RemoveFlaggedTrianglesFilter.hpp"
#include "SimplnxCore/Filters/RemoveFlaggedVerticesFilter.hpp"
#include "SimplnxCore/Filters/SliceTriangleGeometryFilter.hpp"
#include "SimplnxCore/Filters/TriangleCentroidFilter.hpp"
#include "SimplnxCore/Filters/TriangleDihedralAngleFilter.hpp"
#include "SimplnxCore/Filters/TriangleNormalFilter.hpp"

#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateGeometry1DAction.hpp"
#include "simplnx/Filter/Actions/CreateGeometry2DAction.hpp"
#include "simplnx/Filter/Actions/CreateVertexGeometryAction.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <array>
#include <type_traits>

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

namespace
{
const DataPath k_Queries({"Queries"});
const DataPath k_QueryData = k_Queries.createChildPath("Point Data");
const DataPath k_Normals({"Normals"});
const DataPath k_Distances = k_QueryData.createChildPath("Distances");
const DataPath k_ClosestIds = k_QueryData.createChildPath("Closest");

Arguments CreateDistanceInputs(DataStructure& data, const TupleShapeType& queryShape, const TupleShapeType& normalShape)
{
  auto* queriesPtr = VertexGeom::Create(data, k_Queries.getTargetName());
  REQUIRE(queriesPtr != nullptr);
  queriesPtr->setUnits(IGeometry::LengthUnit::Meter);
  const auto xyz = k_Queries.createChildPath("XYZ");
  const auto created = CreateArrayAction(DataType::float32, queryShape, {3}, xyz).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  queriesPtr->setVertexListId(data.getId(xyz));
  const auto normals = CreateArrayAction(DataType::float64, normalShape, {3}, k_Normals).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(normals);
  using FilterType = ComputeVertexToTriangleDistancesFilter;
  Arguments args;
  args.insertOrAssign(FilterType::k_SelectedVertexGeometryPath_Key, k_Queries);
  args.insertOrAssign(FilterType::k_SelectedTriangleGeometryPath_Key, k_Mesh);
  args.insertOrAssign(FilterType::k_TriangleNormalsArrayPath_Key, k_Normals);
  args.insertOrAssign(FilterType::k_DistancesArrayName_Key, k_Distances.getTargetName());
  args.insertOrAssign(FilterType::k_ClosestTriangleIdArrayName_Key, k_ClosestIds.getTargetName());
  return args;
}

AttributeMatrix* AddQueryMatrix(DataStructure& data, const TupleShapeType& queryTableShape)
{
  auto* sourcePtr = data.getDataAs<VertexGeom>(k_Queries);
  REQUIRE(sourcePtr != nullptr);
  auto* matrixPtr = AttributeMatrix::Create(data, k_QueryData.getTargetName(), queryTableShape, sourcePtr->getId());
  REQUIRE(matrixPtr != nullptr);
  sourcePtr->setVertexAttributeMatrix(*matrixPtr);
  return matrixPtr;
}

void CheckArrayShape(const DataStructure& data, const DataPath& path, const TupleShapeType& expected)
{
  const auto* arrayPtr = data.getDataAs<IArray>(path);
  REQUIRE(arrayPtr != nullptr);
  if(expected.getNumberOfTuples().has_value())
  {
    CHECK(arrayPtr->getTupleShape().copyDimensions() == expected.copyDimensions());
  }
  else
  {
    CHECK_FALSE(arrayPtr->getNumberOfTuples().has_value());
  }
}
} // namespace

TEST_CASE("SimplnxCore::ComputeVertexToTriangleDistancesFilter: query and target shapes are independent", "[SimplnxCore][ComputeVertexToTriangleDistancesFilter]")
{
  DataStructure data;
  const auto pending = TupleShapeType::ExecutionDependent();
  const TupleShapeType queries({2, 1});
  const TupleShapeType triangles({1, 3});
  auto vertexShape = TupleShapeType({2});
  auto queryTableShape = queries;
  auto faceShape = triangles;
  auto normalShape = TupleShapeType({3});
  auto meshPoints = TupleShapeType({5});
  SECTION("Ordered dimensions")
  {
  }
  SECTION("Pending query points with a known destination")
  {
    vertexShape = pending;
  }
  SECTION("Pending destination")
  {
    queryTableShape = pending;
  }
  SECTION("Pending query and target")
  {
    queryTableShape = vertexShape = faceShape = normalShape = pending;
  }
  SECTION("Pending target connectivity")
  {
    faceShape = pending;
  }
  SECTION("Pending target coordinates")
  {
    meshPoints = pending;
  }
  SECTION("Pending normals")
  {
    normalShape = pending;
  }
  SECTION("Empty query is known")
  {
    vertexShape = queryTableShape = TupleShapeType({0});
  }
  CreateMesh(data, meshPoints, faceShape);
  const auto args = CreateDistanceInputs(data, vertexShape, normalShape);
  AddQueryMatrix(data, queryTableShape);

  ComputeVertexToTriangleDistancesFilter filter;
  const auto preview = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
  DataStructure snapshot = data;
  const auto applied = preview.output_actions.value().applyRegular(snapshot, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  CheckArrayShape(snapshot, k_Distances, queryTableShape);
  CheckArrayShape(snapshot, k_ClosestIds, queryTableShape);
  CheckArrayShape(snapshot, DataPath({"Triangle Bounds"}), faceShape);
  if(!vertexShape.getNumberOfTuples() || !queryTableShape.getNumberOfTuples() || !faceShape.getNumberOfTuples() || !normalShape.getNumberOfTuples() || !meshPoints.getNumberOfTuples())
  {
    const auto result = filter.execute(data, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
    REQUIRE_FALSE(result.result.errors().empty());
    CHECK(result.result.errors().front().code == -79012);
  }
}

TEST_CASE("SimplnxCore::ComputeVertexToTriangleDistancesFilter: one normal per triangle", "[SimplnxCore][ComputeVertexToTriangleDistancesFilter]")
{
  DataStructure data;
  const bool pending = GENERATE(false, true);
  const usize normals = GENERATE(usize{0}, usize{3});
  auto* meshPtr = CreateMesh(data, TupleShapeType({4}), pending ? TupleShapeType::ExecutionDependent() : TupleShapeType({2}));
  auto* faceDataPtr = AttributeMatrix::Create(data, "Face Data", TupleShapeType({2}), meshPtr->getId());
  REQUIRE(faceDataPtr != nullptr);
  meshPtr->setFaceAttributeMatrix(*faceDataPtr);
  const auto args = CreateDistanceInputs(data, TupleShapeType({1}), TupleShapeType({normals}));
  AddQueryMatrix(data, TupleShapeType({1}));
  const auto result = ComputeVertexToTriangleDistancesFilter{}.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE_FALSE(result.output_actions.errors().empty());
  CHECK(result.output_actions.errors().front().code == -86901);
}

TEST_CASE("SimplnxCore::LabelTriangleGeometryFilter: region IDs follow their destination or the faces", "[SimplnxCore][LabelTriangleGeometryFilter]")
{
  DataStructure data;
  const auto pending = TupleShapeType::ExecutionDependent();
  const TupleShapeType faces({1, 2});
  const TupleShapeType table({2, 1});
  const bool pendingFaces = GENERATE(false, true);
  const auto faceShape = pendingFaces ? pending : faces;
  auto* meshPtr = CreateMesh(data, TupleShapeType({4}), faceShape);
  DataPath output({"Regions"});
  auto expected = faceShape;
  SECTION("Standalone output")
  {
  }
  SECTION("Destination matrix")
  {
    const bool pendingTable = GENERATE(false, true);
    expected = pendingTable ? pending : table;
    REQUIRE(AttributeMatrix::Create(data, "Destination", expected) != nullptr);
    output = DataPath({"Destination", "Regions"});
  }
  SECTION("A known mismatch cannot hide behind pending connectivity")
  {
    auto* faceDataPtr = AttributeMatrix::Create(data, "Face Data", faces, meshPtr->getId());
    REQUIRE(faceDataPtr != nullptr);
    meshPtr->setFaceAttributeMatrix(*faceDataPtr);
    REQUIRE(AttributeMatrix::Create(data, "Wrong", TupleShapeType({3})) != nullptr);
    output = DataPath({"Wrong", "Regions"});
  }
  LabelTriangleGeometryFilter filter;
  Arguments args;
  args.insertOrAssign(LabelTriangleGeometryFilter::k_TriangleGeomPath_Key, k_Mesh);
  args.insertOrAssign(LabelTriangleGeometryFilter::k_CreatedRegionIdsPath_Key, output);
  const auto preview = filter.preflight(data, args);
  if(output.getParent() == DataPath({"Wrong"}))
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(preview.output_actions);
    REQUIRE_FALSE(preview.output_actions.errors().empty());
    CHECK(preview.output_actions.errors().front().code == -34511);
    return;
  }
  SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
  DataStructure snapshot = data;
  const auto applied = preview.output_actions.value().applyAll(snapshot, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  CheckArrayShape(snapshot, output, expected);
  if(pendingFaces || !expected.getNumberOfTuples().has_value())
  {
    const auto executed = filter.execute(data, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executed.result);
    REQUIRE_FALSE(executed.result.errors().empty());
    CHECK(executed.result.errors().front().code == -79012);
    CHECK_FALSE(meshPtr->getElementNeighborsId().has_value());
  }
}

TEST_CASE("SimplnxCore::ComputeVertexToTriangleDistancesFilter: missing query matrix fails selection for output", "[SimplnxCore][ComputeVertexToTriangleDistancesFilter]")
{
  DataStructure data;
  CreateMesh(data, TupleShapeType({3}), TupleShapeType({1}));
  const auto args = CreateDistanceInputs(data, TupleShapeType({1}), TupleShapeType({1}));
  const auto preview = ComputeVertexToTriangleDistancesFilter{}.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preview.output_actions);
  REQUIRE(preview.output_actions.errors().size() == 1);
  CHECK(preview.output_actions.errors().front().code == -86900);
  CHECK(preview.output_actions.errors().front().message.find("Queries") != std::string::npos);
}

TEST_CASE("SimplnxCore::ComputeVertexToTriangleDistancesFilter: distances after resolving query points", "[SimplnxCore][ComputeVertexToTriangleDistancesFilter]")
{
  DataStructure data;
  auto* targetPtr = CreateMesh(data, TupleShapeType({3}), TupleShapeType({1}));
  const auto pending = TupleShapeType::ExecutionDependent();
  const auto args = CreateDistanceInputs(data, pending, TupleShapeType({1, 1}));
  auto* matrixPtr = AddQueryMatrix(data, pending);
  ComputeVertexToTriangleDistancesFilter filter;
  const auto preview = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
  DataStructure snapshot = data;
  const auto applied = preview.output_actions.value().applyAll(snapshot, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  CheckArrayShape(snapshot, k_Distances, pending);
  CheckArrayShape(snapshot, k_ClosestIds, pending);

  auto* queriesPtr = data.getDataAs<VertexGeom>(k_Queries);
  REQUIRE(queriesPtr != nullptr);
  const auto points = queriesPtr->resizeVertexList(2);
  SIMPLNX_RESULT_REQUIRE_VALID(points);
  const auto table = matrixPtr->resizeTuples({1, 2});
  SIMPLNX_RESULT_REQUIRE_VALID(table);
  queriesPtr->setVertexCoordinate(0, {0.25F, 0.25F, 2.0F});
  queriesPtr->setVertexCoordinate(1, {0.25F, 0.25F, -3.0F});
  targetPtr->setVertexCoordinate(0, {0, 0, 0});
  targetPtr->setVertexCoordinate(1, {1, 0, 0});
  targetPtr->setVertexCoordinate(2, {0, 1, 0});
  const std::array<uint64, 3> triangle{0, 1, 2};
  const auto write = targetPtr->getFacesRef().getDataStoreRef().copyFromBuffer(0, nonstd::span<const uint64>(triangle));
  SIMPLNX_RESULT_REQUIRE_VALID(write);
  auto* normalsPtr = data.getDataAs<Float64ArrayType>(k_Normals);
  REQUIRE(normalsPtr != nullptr);
  normalsPtr->fill(0);
  (*normalsPtr)[2] = 1;
  const auto executed = filter.execute(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executed.result);
  CheckArrayShape(data, k_Distances, TupleShapeType({1, 2}));
  CheckArrayShape(data, k_ClosestIds, TupleShapeType({1, 2}));
  const auto* distancesPtr = data.getDataAs<Float32ArrayType>(k_Distances);
  const auto* idsPtr = data.getDataAs<Int64ArrayType>(k_ClosestIds);
  REQUIRE(distancesPtr != nullptr);
  REQUIRE(idsPtr != nullptr);
  CHECK((*distancesPtr)[0] == 2.0F);
  CHECK((*distancesPtr)[1] == -3.0F);
  CHECK((*idsPtr)[0] == 0);
  CHECK((*idsPtr)[1] == 0);
  CHECK_FALSE(data.containsData(DataPath({"Triangle Bounds"})));
  CheckArrayShape(snapshot, k_Distances, pending);
}

TEST_CASE("SimplnxCore::LabelTriangleGeometryFilter: resolved faces label a square", "[SimplnxCore][LabelTriangleGeometryFilter]")
{
  DataStructure data;
  const auto pending = TupleShapeType::ExecutionDependent();
  auto* meshPtr = CreateMesh(data, TupleShapeType({4}), pending);
  const DataPath output({"Regions"});
  Arguments args;
  args.insertOrAssign(LabelTriangleGeometryFilter::k_TriangleGeomPath_Key, k_Mesh);
  args.insertOrAssign(LabelTriangleGeometryFilter::k_CreatedRegionIdsPath_Key, output);
  LabelTriangleGeometryFilter filter;
  const auto preview = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
  DataStructure snapshot = data;
  const auto applied = preview.output_actions.value().applyAll(snapshot, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  CheckArrayShape(snapshot, output, pending);
  const auto resized = meshPtr->getFacesRef().resizeTuples({1, 2});
  SIMPLNX_RESULT_REQUIRE_VALID(resized);
  const std::array<uint64, 6> indices{0, 1, 2, 0, 2, 3};
  const auto write = meshPtr->getFacesRef().getDataStoreRef().copyFromBuffer(0, nonstd::span<const uint64>(indices));
  SIMPLNX_RESULT_REQUIRE_VALID(write);
  const auto executed = filter.execute(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executed.result);
  CheckArrayShape(data, output, TupleShapeType({1, 2}));
  const auto* labelsPtr = data.getDataAs<Int32ArrayType>(output);
  REQUIRE(labelsPtr != nullptr);
  CHECK((*labelsPtr)[0] == 1);
  CHECK((*labelsPtr)[1] == 1);
  CheckArrayShape(snapshot, output, pending);
}

TEST_CASE("SimplnxCore::Mesh consumers recheck a deferred face count before creating outputs", "[SimplnxCore][ComputeVertexToTriangleDistancesFilter][LabelTriangleGeometryFilter]")
{
  DataStructure data;
  auto* meshPtr = CreateMesh(data, TupleShapeType({4}), TupleShapeType::ExecutionDependent());
  SECTION("The final mesh has more faces than normals")
  {
    const auto args = CreateDistanceInputs(data, TupleShapeType({1}), TupleShapeType({1}));
    AddQueryMatrix(data, TupleShapeType({1}));
    ComputeVertexToTriangleDistancesFilter filter;
    const auto preview = filter.preflight(data, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
    const auto resized = meshPtr->resizeFaceList(2);
    SIMPLNX_RESULT_REQUIRE_VALID(resized);
    const auto result = filter.execute(data, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
    REQUIRE(result.result.errors().size() == 1);
    CHECK(result.result.errors().front().code == -86901);
    CHECK_FALSE(data.containsData(k_Distances));
    CHECK_FALSE(data.containsData(k_ClosestIds));
  }
  SECTION("The final mesh has fewer faces than the region destination")
  {
    const DataPath output({"Destination", "Regions"});
    REQUIRE(AttributeMatrix::Create(data, "Destination", TupleShapeType({2})) != nullptr);
    Arguments args;
    args.insertOrAssign(LabelTriangleGeometryFilter::k_TriangleGeomPath_Key, k_Mesh);
    args.insertOrAssign(LabelTriangleGeometryFilter::k_CreatedRegionIdsPath_Key, output);
    LabelTriangleGeometryFilter filter;
    const auto preview = filter.preflight(data, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
    const auto resized = meshPtr->resizeFaceList(1);
    SIMPLNX_RESULT_REQUIRE_VALID(resized);
    const auto result = filter.execute(data, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
    REQUIRE(result.result.errors().size() == 1);
    CHECK(result.result.errors().front().code == -34511);
    CHECK_FALSE(data.containsData(output));
  }
}

TEMPLATE_TEST_CASE("SimplnxCore::Mesh comparisons: face data can precede the final connectivity", "[SimplnxCore][ExtractTripleLinesFilter][SliceTriangleGeometryFilter]", ExtractTripleLinesFilter,
                   SliceTriangleGeometryFilter)
{
  DataStructure data;
  TestType filter;
  auto args = filter.getDefaultArguments();
  const DataPath selected({"Selected"});
  const DataPath output({"Output"});
  constexpr bool k_Extract = std::is_same_v<TestType, ExtractTripleLinesFilter>;
  constexpr int32 k_Mismatch = k_Extract ? -57402 : -62104;
  if constexpr(k_Extract)
  {
    args.insertOrAssign(TestType::k_TriangleGeometryPath_Key, k_Mesh);
    args.insertOrAssign(TestType::k_FaceLabelsArrayPath_Key, selected);
    args.insertOrAssign(TestType::k_CopyNodeTypes_Key, false);
    args.insertOrAssign(TestType::k_CreatedTripleLineGeometryPath_Key, output);
  }
  else
  {
    args.insertOrAssign(TestType::k_TriangleGeometryDataPath_Key, k_Mesh);
    args.insertOrAssign(TestType::k_HaveRegionIds_Key, true);
    args.insertOrAssign(TestType::k_RegionIdArrayPath_Key, selected);
    args.insertOrAssign(TestType::k_OutputEdgeGeometryPath_Key, output);
  }

  const auto pending = TupleShapeType::ExecutionDependent();
  auto faces = pending;
  auto rows = TupleShapeType({1, 2});
  bool attachMatrix = false;
  bool mismatch = false;
  SECTION("Pending list defers comparison until execution")
  {
  }
  SECTION("Pending array defers comparison until execution")
  {
    faces = TupleShapeType({2});
    rows = pending;
  }
  SECTION("A known face matrix and mismatched array must still fail")
  {
    attachMatrix = true;
    mismatch = true;
  }
  SECTION("Known zero is a real constraint")
  {
    faces = TupleShapeType({0});
    mismatch = true;
  }
  SECTION("Equal counts with different dimensions are compatible")
  {
    faces = TupleShapeType({2});
  }
  auto* meshPtr = CreateMesh(data, TupleShapeType({4}), faces);
  if(attachMatrix)
  {
    auto* tablePtr = AttributeMatrix::Create(data, "Face Data", TupleShapeType({3}), meshPtr->getId());
    REQUIRE(tablePtr != nullptr);
    meshPtr->setFaceAttributeMatrix(*tablePtr);
  }
  const auto created = CreateArrayAction(DataType::int32, rows, {k_Extract ? 2ULL : 1ULL}, selected).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  const auto preview = filter.preflight(data, args);
  if(mismatch)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(preview.output_actions);
    REQUIRE(preview.output_actions.errors().size() == 1);
    CHECK(preview.output_actions.errors().front().code == k_Mismatch);
    if constexpr(!k_Extract)
    {
      args.insertOrAssign(TestType::k_HaveRegionIds_Key, false);
      const auto disabled = filter.preflight(data, args);
      SIMPLNX_RESULT_REQUIRE_VALID(disabled.output_actions);
    }
    return;
  }
  SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
  DataStructure snapshot = data;
  const auto applied = preview.output_actions.value().applyAll(snapshot, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  if(!faces.getNumberOfTuples().has_value() || !rows.getNumberOfTuples().has_value())
  {
    DataStructure unresolved = data;
    const auto blocked = filter.execute(unresolved, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(blocked.result);
    REQUIRE(blocked.result.errors().size() == 1);
    CHECK(blocked.result.errors().front().code == TupleShapeType::k_UnresolvedCount);
    CHECK(unresolved.getDataRefAs<TriangleGeom>(k_Mesh).getEdges() == nullptr);
  }
  if(!faces.getNumberOfTuples().has_value())
  {
    const auto resized = meshPtr->resizeFaceList(1);
    SIMPLNX_RESULT_REQUIRE_VALID(resized);
  }
  else if(!rows.getNumberOfTuples().has_value())
  {
    auto* arrayPtr = data.getDataAs<Int32ArrayType>(selected);
    REQUIRE(arrayPtr != nullptr);
    const auto resized = arrayPtr->resizeTuples({1});
    SIMPLNX_RESULT_REQUIRE_VALID(resized);
  }
  else
  {
    return;
  }
  const auto result = filter.execute(data, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().size() == 1);
  CHECK(result.result.errors().front().code == k_Mismatch);
  CHECK_FALSE(data.containsData(output));
}

TEST_CASE("SimplnxCore::Mesh comparisons: optional Node Types use the vertex domain", "[SimplnxCore][ExtractTripleLinesFilter]")
{
  DataStructure data;
  const auto pending = TupleShapeType::ExecutionDependent();
  auto* meshPtr = CreateMesh(data, pending, pending);
  const DataPath labels({"Labels"});
  const DataPath nodes({"Nodes"});
  const auto labelsResult = CreateArrayAction(DataType::int32, pending, {2}, labels).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(labelsResult);
  const auto nodesResult = CreateArrayAction(DataType::int8, TupleShapeType({3}), {1}, nodes).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(nodesResult);
  ExtractTripleLinesFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ExtractTripleLinesFilter::k_TriangleGeometryPath_Key, k_Mesh);
  args.insertOrAssign(ExtractTripleLinesFilter::k_FaceLabelsArrayPath_Key, labels);
  args.insertOrAssign(ExtractTripleLinesFilter::k_NodeTypesArrayPath_Key, nodes);
  args.insertOrAssign(ExtractTripleLinesFilter::k_CopyNodeTypes_Key, true);
  const auto preview = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
  auto* tablePtr = AttributeMatrix::Create(data, "Vertex Data", TupleShapeType({4}), meshPtr->getId());
  REQUIRE(tablePtr != nullptr);
  meshPtr->setVertexAttributeMatrix(*tablePtr);
  const auto mismatch = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(mismatch.output_actions);
  REQUIRE(mismatch.output_actions.errors().size() == 1);
  CHECK(mismatch.output_actions.errors().front().code == -57403);
  args.insertOrAssign(ExtractTripleLinesFilter::k_CopyNodeTypes_Key, false);
  const auto disabled = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(disabled.output_actions);
}

TEST_CASE("SimplnxCore::Mesh comparisons: only enabled Node Types must resolve", "[SimplnxCore][ExtractTripleLinesFilter]")
{
  DataStructure data;
  CreateMesh(data, TupleShapeType({0}), TupleShapeType({0}));
  const DataPath labels({"Labels"});
  const DataPath nodes({"Nodes"});
  const auto labelsResult = CreateArrayAction(DataType::int32, TupleShapeType({0}), {2}, labels).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(labelsResult);
  const auto nodesResult = CreateArrayAction(DataType::int8, TupleShapeType::ExecutionDependent(), {1}, nodes).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(nodesResult);
  ExtractTripleLinesFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ExtractTripleLinesFilter::k_TriangleGeometryPath_Key, k_Mesh);
  args.insertOrAssign(ExtractTripleLinesFilter::k_FaceLabelsArrayPath_Key, labels);
  args.insertOrAssign(ExtractTripleLinesFilter::k_NodeTypesArrayPath_Key, nodes);
  const bool copy = GENERATE(true, false);
  args.insertOrAssign(ExtractTripleLinesFilter::k_CopyNodeTypes_Key, copy);
  const auto preview = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
  const auto executed = filter.execute(data, args);
  if(copy)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(executed.result);
    REQUIRE(executed.result.errors().size() == 1);
    CHECK(executed.result.errors().front().code == TupleShapeType::k_UnresolvedCount);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(executed.result);
  }
}

TEMPLATE_TEST_CASE("SimplnxCore::Mesh actions propagate pending lists through mesh producers", "[SimplnxCore][MeshProducer]", ApproximatePointCloudHullFilter, RemoveFlaggedVerticesFilter,
                   RemoveFlaggedEdgesFilter, RemoveFlaggedTrianglesFilter, ExtractInternalSurfacesFromTriangleGeometryFilter)
{
  DataStructure data;
  TestType filter;
  auto args = filter.getDefaultArguments();
  const auto pending = TupleShapeType::ExecutionDependent();
  const DataPath output({"Reduced"});
  const DataPath mask({"Mask"});
  const DataPath nodeTypes({"Node Types"});
  const auto vertexData = k_Mesh.createChildPath("Vertex Data");
  const auto elementData = k_Mesh.createChildPath("Element Data");
  const auto values = vertexData.createChildPath("Values");
  const auto selected = elementData.createChildPath("Selected");
  constexpr bool k_Hull = std::is_same_v<TestType, ApproximatePointCloudHullFilter>;
  constexpr bool k_Vertices = std::is_same_v<TestType, RemoveFlaggedVerticesFilter>;
  constexpr bool k_Edges = std::is_same_v<TestType, RemoveFlaggedEdgesFilter>;
  constexpr bool k_Triangles = std::is_same_v<TestType, RemoveFlaggedTrianglesFilter>;
  if constexpr(k_Hull || k_Vertices)
  {
    const auto created = CreateVertexGeometryAction(k_Mesh, pending, "Vertex Data", "Vertices").apply(data, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(created);
  }
  else
  {
    using ActionType = std::conditional_t<k_Edges, CreateEdgeGeometryActionType, CreateTriangleGeometryActionType>;
    const auto created = ActionType(k_Mesh, pending, pending, "Vertex Data", "Element Data", "Vertices", "Elements").apply(data, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(created);
    const auto array = CreateArrayAction(DataType::int32, pending, {2, 2}, selected).apply(data, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(array);
  }
  const auto attribute = CreateArrayAction(DataType::float32, pending, {1, 3}, values).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(attribute);
  if constexpr(k_Hull)
  {
    args.insertOrAssign(TestType::k_VertexGeomPath_Key, k_Mesh);
    args.insertOrAssign(TestType::k_HullVertexGeomPath_Key, output);
  }
  else if constexpr(k_Vertices || k_Edges || k_Triangles)
  {
    const auto made = CreateArrayAction(DataType::uint8, pending, {1}, mask).apply(data, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(made);
    if constexpr(k_Vertices)
    {
      args.insertOrAssign(TestType::k_SelectedVertexGeometryPath_Key, k_Mesh);
      args.insertOrAssign(TestType::k_InputMaskPath_Key, mask);
      args.insertOrAssign(TestType::k_CreatedVertexGeometryPath_Key, output);
      args.insertOrAssign(TestType::k_ClearFeatureAttributeMatrix_Key, false);
    }
    else
    {
      args.insertOrAssign(TestType::k_MaskArrayPath_Key, mask);
      args.insertOrAssign(TestType::k_VertexDataSelectedArrays_Key, std::vector<DataPath>{values});
      if constexpr(k_Edges)
      {
        args.insertOrAssign(TestType::k_InputEdgeGeometryPath_Key, k_Mesh);
        args.insertOrAssign(TestType::k_OutputEdgeGeometryPath_Key, output);
        args.insertOrAssign(TestType::k_EdgeDataSelectedArrays_Key, std::vector<DataPath>{selected});
      }
      else
      {
        args.insertOrAssign(TestType::k_SelectedTriangleGeometryPath_Key, k_Mesh);
        args.insertOrAssign(TestType::k_CreatedTriangleGeometryPath_Key, output);
        args.insertOrAssign(TestType::k_TriangleDataSelectedArrays_Key, std::vector<DataPath>{selected});
      }
    }
  }
  else
  {
    const auto made = CreateArrayAction(DataType::int8, pending, {1}, nodeTypes).apply(data, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(made);
    args.insertOrAssign(TestType::k_SelectedTriangleGeometryPath_Key, k_Mesh);
    args.insertOrAssign(TestType::k_CreatedTriangleGeometryPath_Key, output);
    args.insertOrAssign(TestType::k_NodeTypesPath_Key, nodeTypes);
    args.insertOrAssign(TestType::k_TriangleAttributeMatrixName_Key, std::string("Element Data"));
    args.insertOrAssign(TestType::k_CopyVertexPaths_Key, std::vector<DataPath>{values});
    args.insertOrAssign(TestType::k_CopyTrianglePaths_Key, std::vector<DataPath>{selected});
  }
  const auto preview = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
  DataStructure snapshot = data;
  const auto applied = preview.output_actions.value().applyAll(snapshot, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto* meshPtr = snapshot.getDataAs<INodeGeometry0D>(output);
  REQUIRE(meshPtr != nullptr);
  CHECK_FALSE(meshPtr->getVerticesRef().getNumberOfTuples().has_value());
  CHECK_FALSE(meshPtr->getVertexAttributeMatrixRef().getNumberOfTuples().has_value());
  if constexpr(!k_Hull)
  {
    const auto* copiedPtr = snapshot.getDataAs<IDataArray>(output.createChildPath("Vertex Data").createChildPath("Values"));
    REQUIRE(copiedPtr != nullptr);
    CHECK_FALSE(copiedPtr->getNumberOfTuples().has_value());
    CHECK(copiedPtr->getComponentShape() == ShapeType{1, 3});
  }
  if constexpr(!k_Hull && !k_Vertices)
  {
    const auto* matrixPtr = snapshot.getDataAs<AttributeMatrix>(output.createChildPath("Element Data"));
    REQUIRE(matrixPtr != nullptr);
    CHECK_FALSE(matrixPtr->getNumberOfTuples().has_value());
    const auto* copiedPtr = snapshot.getDataAs<IDataArray>(output.createChildPath("Element Data").createChildPath("Selected"));
    REQUIRE(copiedPtr != nullptr);
    CHECK_FALSE(copiedPtr->getNumberOfTuples().has_value());
    CHECK(copiedPtr->getComponentShape() == ShapeType{2, 2});
  }
  const auto blocked = filter.execute(data, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(blocked.result);
  REQUIRE_FALSE(blocked.result.errors().empty());
  CHECK(blocked.result.errors().front().code == TupleShapeType::k_UnresolvedCount);
}

TEMPLATE_TEST_CASE("SimplnxCore::Mesh actions compare masks with copied elements before reduction", "[SimplnxCore][MeshProducer]", RemoveFlaggedEdgesFilter, RemoveFlaggedTrianglesFilter)
{
  constexpr bool k_Edges = std::is_same_v<TestType, RemoveFlaggedEdgesFilter>;
  using ActionType = std::conditional_t<k_Edges, CreateEdgeGeometryActionType, CreateTriangleGeometryActionType>;
  const bool pending = GENERATE(true, false);
  const bool copyAll = GENERATE(true, false);
  DataStructure data;
  const auto elements = pending ? TupleShapeType::ExecutionDependent() : TupleShapeType({2});
  const auto mesh = ActionType(k_Mesh, elements, TupleShapeType({3}), "Vertex Data", "Element Data", "Vertices", "Elements").apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(mesh);
  const DataPath mask({"Mask"});
  const auto maskArray = CreateArrayAction(DataType::uint8, TupleShapeType({1}), {1}, mask).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(maskArray);
  const DataPath other({"Other"});
  REQUIRE(AttributeMatrix::Create(data, "Other", TupleShapeType({2})) != nullptr);
  const auto values = other.createChildPath("Values");
  const auto array = CreateArrayAction(DataType::int32, TupleShapeType({2}), {1}, values).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(array);
  const TestType filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(TestType::k_MaskArrayPath_Key, mask);
  const auto selection = static_cast<ChoicesParameter::ValueType>(copyAll);
  if constexpr(k_Edges)
  {
    args.insertOrAssign(TestType::k_InputEdgeGeometryPath_Key, k_Mesh);
    args.insertOrAssign(TestType::k_EdgeDataHandling_Key, selection);
    args.insertOrAssign(TestType::k_EdgeDataSelectedAttributeMatrix_Key, other);
    args.insertOrAssign(TestType::k_EdgeDataSelectedArrays_Key, std::vector<DataPath>{values});
  }
  else
  {
    args.insertOrAssign(TestType::k_SelectedTriangleGeometryPath_Key, k_Mesh);
    args.insertOrAssign(TestType::k_TriangleDataHandling_Key, selection);
    args.insertOrAssign(TestType::k_TriangleDataSelectedAttributeMatrix_Key, other);
    args.insertOrAssign(TestType::k_TriangleDataSelectedArrays_Key, std::vector<DataPath>{values});
  }
  const auto result = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  constexpr int32 k_MaskError = k_Edges ? -56550 : -52550;
  CHECK(result.output_actions.errors().front().code == k_MaskError - static_cast<int32>(pending));
}

TEST_CASE("SimplnxCore::Pending mesh inputs support bounds and coordinate thresholds", "[SimplnxCore][ComputeFeatureBounds][ComputeCoordinateThreshold]")
{
  DataStructure data;
  const auto pending = TupleShapeType::ExecutionDependent();
  CreateMesh(data, pending, pending);
  const DataPath ids({"Ids"});
  const auto created = CreateArrayAction(DataType::int32, pending, {1}, ids).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  REQUIRE(AttributeMatrix::Create(data, "Features", TupleShapeType({3})) != nullptr);
  SECTION("Bounding boxes")
  {
    const ComputeFeatureBoundsFilter filter;
    auto args = filter.getDefaultArguments();
    args.insertOrAssign(ComputeFeatureBoundsFilter::k_SelectedGeometryPath_Key, k_Mesh);
    args.insertOrAssign(ComputeFeatureBoundsFilter::k_FeatureIdsArrayPath_Key, ids);
    args.insertOrAssign(ComputeFeatureBoundsFilter::k_FeatureAMPath_Key, DataPath({"Features"}));
    args.insertOrAssign(ComputeFeatureBoundsFilter::k_CreateEdgeGeometry_Key, true);
    args.insertOrAssign(ComputeFeatureBoundsFilter::k_OutputEdgeGeometryPath_Key, DataPath({"Boxes"}));
    const auto result = filter.preflight(data, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
    const auto applied = result.output_actions.value().applyAll(data, IDataAction::Mode::Preflight);
    SIMPLNX_RESULT_REQUIRE_VALID(applied);
    const auto* boxesPtr = data.getDataAs<EdgeGeom>(DataPath({"Boxes"}));
    REQUIRE(boxesPtr != nullptr);
    CHECK_FALSE(boxesPtr->getEdgesRef().getNumberOfTuples().has_value());
    CHECK_FALSE(boxesPtr->getVerticesRef().getNumberOfTuples().has_value());
  }
  SECTION("Mask")
  {
    const ComputeCoordinateThresholdFilter filter;
    auto args = filter.getDefaultArguments();
    args.insertOrAssign(ComputeCoordinateThresholdFilter::k_SelectedGeometryPath_Key, k_Mesh);
    const DataPath mask({"Mask"});
    args.insertOrAssign(ComputeCoordinateThresholdFilter::k_CreatedMaskPath_Key, mask);
    const auto result = filter.preflight(data, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
    const auto applied = result.output_actions.value().applyAll(data, IDataAction::Mode::Preflight);
    SIMPLNX_RESULT_REQUIRE_VALID(applied);
    CheckArrayShape(data, mask, pending);
  }
}
