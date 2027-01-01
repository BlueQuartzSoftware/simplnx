#include "SimplnxCore/Filters/Algorithms/CropEdgeGeometry.hpp"
#include "SimplnxCore/Filters/CropEdgeGeometryFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"

#include "simplnx/Common/StringLiteral.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/Geometry/EdgeGeom.hpp"
#include "simplnx/DataStructure/IO/Generic/InMemoryFormatResolver.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/Actions/CopyDataObjectAction.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/IParameter.hpp"
#include "simplnx/UnitTest/PendingDataStore.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include <algorithm>
#include <simplnx/Parameters/ChoicesParameter.hpp>

#include <catch2/catch.hpp>

using namespace nx::core;

namespace
{
inline constexpr StringLiteralType k_EdgeGeometry("Edge Geometry");
inline constexpr StringLiteralType k_CroppedEdgeGeometry("Cropped Edge Geometry");
inline constexpr StringLiteralType k_VerticesName("Vertices");
inline constexpr StringLiteralType k_EdgesName("Edges");
inline constexpr StringLiteralType k_UInt32ArrayName("UInt32Array");
inline constexpr StringLiteralType k_Int32ArrayName("Int32Array");
inline constexpr StringLiteralType k_Int64ArrayName("Int64Array");
const DataPath k_UInt32ArrayPath = DataPath({k_EdgeGeometry}).createChildPath(constants::k_VertexData).createChildPath(k_UInt32ArrayName);
const DataPath k_Int32ArrayPath = DataPath({k_EdgeGeometry}).createChildPath(constants::k_EdgeDataWithSpaces).createChildPath(k_Int32ArrayName);
const DataPath k_Int64ArrayPath = DataPath({k_EdgeGeometry}).createChildPath(constants::k_EdgeDataWithSpaces).createChildPath(k_Int64ArrayName);

DataStructure CreateDataStructure()
{
  DataStructure dataStructure;
  EdgeGeom* edgeGeomPtr = EdgeGeom::Create(dataStructure, k_EdgeGeometry);

  Float32ArrayType* verticesPtr = unit_test::CreateTestDataArray<float32>(dataStructure, k_VerticesName, {4}, {3}, edgeGeomPtr->getId());
  auto& verticesRef = verticesPtr->getDataStoreRef();
  verticesRef[0] = 0;
  verticesRef[1] = 0;
  verticesRef[2] = 0;
  verticesRef[3] = 1;
  verticesRef[4] = 2;
  verticesRef[5] = -2;
  verticesRef[6] = 3;
  verticesRef[7] = 1;
  verticesRef[8] = -2;
  verticesRef[9] = 2;
  verticesRef[10] = -1;
  verticesRef[11] = 0;
  edgeGeomPtr->setVertices(*verticesPtr);

  IGeometry::SharedEdgeListType* edgesPtr = unit_test::CreateTestDataArray<uint64>(dataStructure, k_EdgesName, {4}, {2}, edgeGeomPtr->getId());
  auto& edgesRef = edgesPtr->getDataStoreRef();
  edgesRef[0] = 0;
  edgesRef[1] = 1;
  edgesRef[2] = 1;
  edgesRef[3] = 2;
  edgesRef[4] = 2;
  edgesRef[5] = 3;
  edgesRef[6] = 3;
  edgesRef[7] = 0;
  edgeGeomPtr->setEdgeList(*edgesPtr);

  auto* vertexDataPtr = AttributeMatrix::Create(dataStructure, constants::k_VertexData, TupleShapeType({4}), edgeGeomPtr->getId());
  edgeGeomPtr->setVertexAttributeMatrix(*vertexDataPtr);

  auto* edgeDataPtr = AttributeMatrix::Create(dataStructure, constants::k_EdgeDataWithSpaces, TupleShapeType({4}), edgeGeomPtr->getId());
  edgeGeomPtr->setEdgeAttributeMatrix(*edgeDataPtr);

  UInt32ArrayType* uint32ArrayPtr = unit_test::CreateTestDataArray<uint32>(dataStructure, "UInt32Array", {4}, {1}, vertexDataPtr->getId());
  auto& uint32ArrayRef = uint32ArrayPtr->getDataStoreRef();
  uint32ArrayRef[0] = 8;
  uint32ArrayRef[1] = 3;
  uint32ArrayRef[2] = 893;
  uint32ArrayRef[3] = 327;

  Int32ArrayType* int32ArrayPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "Int32Array", {4}, {1}, edgeDataPtr->getId());
  auto& int32ArrayRef = int32ArrayPtr->getDataStoreRef();
  int32ArrayRef[0] = 12;
  int32ArrayRef[1] = 56;
  int32ArrayRef[2] = 2;
  int32ArrayRef[3] = 91;

  Int64ArrayType* int64ArrayPtr = unit_test::CreateTestDataArray<int64>(dataStructure, "Int64Array", {4}, {1}, edgeDataPtr->getId());
  auto& int64ArrayRef = int64ArrayPtr->getDataStoreRef();
  int64ArrayRef[0] = 24;
  int64ArrayRef[1] = 124;
  int64ArrayRef[2] = 352;
  int64ArrayRef[3] = 786;

  return dataStructure;
}
// Two crossing edges share O; the crop variant keeps A-B as the second edge.
DataStructure CreateSharedOutsideVertexData(bool cropCase = false)
{
  DataStructure dataStructure;
  auto* geomPtr = EdgeGeom::Create(dataStructure, k_EdgeGeometry);
  REQUIRE(geomPtr != nullptr);
  const DataPath geomPath({k_EdgeGeometry});
  auto* verticesPtr =
      Float32ArrayType::Create(dataStructure, k_VerticesName, data_store_utilities::CreateDataStore<float32>(dataStructure, geomPath.createChildPath(k_VerticesName), {3}, {3}), geomPtr->getId());
  REQUIRE(verticesPtr != nullptr);
  const std::vector<float32> coordinates{0, 0, 0, 0.5F, 1, -1, 2, 4, 6};
  for(usize i = 0; i < coordinates.size(); ++i)
  {
    (*verticesPtr)[i] = coordinates[i];
  }
  geomPtr->setVertices(*verticesPtr);
  auto* edgesPtr = UInt64ArrayType::Create(dataStructure, k_EdgesName, data_store_utilities::CreateDataStore<uint64>(dataStructure, geomPath.createChildPath(k_EdgesName), {2}, {2}), geomPtr->getId());
  REQUIRE(edgesPtr != nullptr);
  const std::vector<uint64> connectivity = cropCase ? std::vector<uint64>{0, 2, 0, 1} : std::vector<uint64>{0, 2, 1, 2};
  for(usize i = 0; i < connectivity.size(); ++i)
  {
    (*edgesPtr)[i] = connectivity[i];
  }
  geomPtr->setEdgeList(*edgesPtr);
  auto* vertexDataPtr = AttributeMatrix::Create(dataStructure, constants::k_VertexData, TupleShapeType({3}), geomPtr->getId());
  auto* edgeDataPtr = AttributeMatrix::Create(dataStructure, constants::k_EdgeDataWithSpaces, TupleShapeType({2}), geomPtr->getId());
  REQUIRE(vertexDataPtr != nullptr);
  REQUIRE(edgeDataPtr != nullptr);
  geomPtr->setVertexAttributeMatrix(*vertexDataPtr);
  geomPtr->setEdgeAttributeMatrix(*edgeDataPtr);
  auto* vertexValuesPtr = Int32ArrayType::Create(dataStructure, "Values",
                                                 data_store_utilities::CreateDataStore<int32>(dataStructure, geomPath.createChildPath(constants::k_VertexData).createChildPath("Values"), {3}, {1}),
                                                 vertexDataPtr->getId());
  auto* edgeValuesPtr = Int32ArrayType::Create(
      dataStructure, "Values", data_store_utilities::CreateDataStore<int32>(dataStructure, geomPath.createChildPath(constants::k_EdgeDataWithSpaces).createChildPath("Values"), {2}, {1}),
      edgeDataPtr->getId());
  REQUIRE(vertexValuesPtr != nullptr);
  REQUIRE(edgeValuesPtr != nullptr);
  (*vertexValuesPtr)[0] = 7;
  (*vertexValuesPtr)[1] = 11;
  (*vertexValuesPtr)[2] = 13;
  (*edgeValuesPtr)[0] = 21;
  (*edgeValuesPtr)[1] = 34;
  return dataStructure;
}

Arguments SharedOutsideVertexArguments(bool cropCase = false)
{
  Arguments args;
  args.insert(CropEdgeGeometryFilter::k_ClearFeatureAttributeMatrix_Key, std::make_any<bool>(false));
  args.insert(CropEdgeGeometryFilter::k_RenumberFeatures_Key, std::make_any<bool>(false));
  args.insert(CropEdgeGeometryFilter::k_EdgeFeatureIdsPath_Key, std::make_any<DataPath>(DataPath{}));
  args.insert(CropEdgeGeometryFilter::k_FeatureAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath{}));
  args.insertOrAssign(CropEdgeGeometryFilter::k_SelectedEdgeGeometryPath_Key, std::make_any<DataPath>(DataPath({k_EdgeGeometry})));
  args.insertOrAssign(CropEdgeGeometryFilter::k_CreatedEdgeGeometryPath_Key, std::make_any<DataPath>(DataPath({k_CroppedEdgeGeometry})));
  args.insertOrAssign(CropEdgeGeometryFilter::k_RemoveOriginalGeometry_Key, std::make_any<bool>(false));
  args.insertOrAssign(CropEdgeGeometryFilter::k_CropXDim_Key, std::make_any<bool>(true));
  args.insertOrAssign(CropEdgeGeometryFilter::k_CropYDim_Key, std::make_any<bool>(false));
  args.insertOrAssign(CropEdgeGeometryFilter::k_CropZDim_Key, std::make_any<bool>(false));
  args.insertOrAssign(CropEdgeGeometryFilter::k_MinCoord_Key, std::make_any<std::vector<float32>>(std::vector<float32>{-1, 0, 0}));
  args.insertOrAssign(CropEdgeGeometryFilter::k_MaxCoord_Key, std::make_any<std::vector<float32>>(std::vector<float32>{1, 0, 0}));
  const auto behavior = cropCase ? CropEdgeGeometry::BoundaryIntersectionBehavior::IgnoreEdge : CropEdgeGeometry::BoundaryIntersectionBehavior::InterpolateOutsideVertex;
  args.insertOrAssign(CropEdgeGeometryFilter::k_BoundaryIntersectionBehavior_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(behavior)));
  return args;
}

DataStructure CreateFeatureCropFixture()
{
  DataStructure dataStructure;
  dataStructure.setFormatResolver(std::make_shared<InMemoryFormatResolver>());
  auto* edgeGeomPtr = EdgeGeom::Create(dataStructure, "Edge");
  REQUIRE(edgeGeomPtr != nullptr);
  edgeGeomPtr->setUnits(IGeometry::LengthUnit::Millimeter);
  auto* verticesPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "Vertices", {5}, {3}, edgeGeomPtr->getId());
  REQUIRE(verticesPtr != nullptr);
  verticesPtr->fill(0);
  for(usize i = 0; i < 5; ++i)
  {
    (*verticesPtr)[3 * i] = static_cast<float32>(i);
  }
  edgeGeomPtr->setVertices(*verticesPtr);
  auto* edgesPtr = unit_test::CreateTestDataArray<uint64>(dataStructure, "Edges", {4}, {2}, edgeGeomPtr->getId());
  REQUIRE(edgesPtr != nullptr);
  for(usize i = 0; i < 4; ++i)
  {
    (*edgesPtr)[2 * i] = i;
    (*edgesPtr)[2 * i + 1] = i + 1;
  }
  edgeGeomPtr->setEdgeList(*edgesPtr);
  auto* vertexDataPtr = AttributeMatrix::Create(dataStructure, "Vertex Data", TupleShapeType({5}), edgeGeomPtr->getId());
  REQUIRE(vertexDataPtr != nullptr);
  edgeGeomPtr->setVertexAttributeMatrix(*vertexDataPtr);
  auto* edgeDataPtr = AttributeMatrix::Create(dataStructure, "Edge Data", TupleShapeType({4}), edgeGeomPtr->getId());
  REQUIRE(edgeDataPtr != nullptr);
  edgeGeomPtr->setEdgeAttributeMatrix(*edgeDataPtr);
  auto* featureIdsPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "FeatureIds", {4}, {1}, edgeDataPtr->getId());
  REQUIRE(featureIdsPtr != nullptr);
  for(usize i = 0; i < 4; ++i)
  {
    (*featureIdsPtr)[i] = static_cast<int32>(i + 1);
  }

  auto* featureDataPtr = AttributeMatrix::Create(dataStructure, "Edge Feature Data", TupleShapeType({5}), edgeGeomPtr->getId());
  REQUIRE(featureDataPtr != nullptr);
  auto* numElementsPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "NumElements", {5}, {1}, featureDataPtr->getId());
  REQUIRE(numElementsPtr != nullptr);
  numElementsPtr->fill(1);
  (*numElementsPtr)[0] = 0;
  auto* neighborsPtr = NeighborList<int32>::Create(dataStructure, "NeighborList", ShapeType{5}, featureDataPtr->getId());
  REQUIRE(neighborsPtr != nullptr);
  neighborsPtr->setLists({{}, {2}, {1, 3}, {2, 4}, {3}});
  REQUIRE(StringArray::CreateWithValues(dataStructure, "Names", ShapeType{5}, {"Background", "One", "Two", "Three", "Four"}, featureDataPtr->getId()) != nullptr);

  auto* ensembleDataPtr = AttributeMatrix::Create(dataStructure, "Edge Ensemble Data", TupleShapeType({2}), edgeGeomPtr->getId());
  REQUIRE(ensembleDataPtr != nullptr);
  auto* crystalStructuresPtr = unit_test::CreateTestDataArray<uint32>(dataStructure, "CrystalStructures", {2}, {1}, ensembleDataPtr->getId());
  REQUIRE(crystalStructuresPtr != nullptr);
  (*crystalStructuresPtr)[0] = 999;
  (*crystalStructuresPtr)[1] = 1;
  return dataStructure;
}

/**
 * @brief Keeps features 3 and 4, clipping the first retained edge at x = 2.1.
 * @param clear Whether to clear the destination Feature Attribute Matrix.
 * @param renumber Stored renumber setting, effective only when clear is true.
 * @return Arguments that preserve the source and create the Cropped geometry.
 */
Arguments MakeFeatureCropArgs(bool clear, bool renumber)
{
  Arguments args;
  args.insert(CropEdgeGeometryFilter::k_CropXDim_Key, std::make_any<bool>(true));
  args.insert(CropEdgeGeometryFilter::k_CropYDim_Key, std::make_any<bool>(false));
  args.insert(CropEdgeGeometryFilter::k_CropZDim_Key, std::make_any<bool>(false));
  args.insert(CropEdgeGeometryFilter::k_MinCoord_Key, std::make_any<std::vector<float32>>(std::vector<float32>{2.1F, 0, 0}));
  args.insert(CropEdgeGeometryFilter::k_MaxCoord_Key, std::make_any<std::vector<float32>>(std::vector<float32>{4, 0, 0}));
  args.insert(CropEdgeGeometryFilter::k_BoundaryIntersectionBehavior_Key,
              std::make_any<ChoicesParameter::ValueType>(to_underlying(CropEdgeGeometry::BoundaryIntersectionBehavior::InterpolateOutsideVertex)));
  args.insert(CropEdgeGeometryFilter::k_RemoveOriginalGeometry_Key, std::make_any<bool>(false));
  args.insert(CropEdgeGeometryFilter::k_SelectedEdgeGeometryPath_Key, std::make_any<DataPath>(DataPath({"Edge"})));
  args.insert(CropEdgeGeometryFilter::k_CreatedEdgeGeometryPath_Key, std::make_any<DataPath>(DataPath({"Cropped"})));
  args.insert(CropEdgeGeometryFilter::k_ClearFeatureAttributeMatrix_Key, std::make_any<bool>(clear));
  args.insert(CropEdgeGeometryFilter::k_RenumberFeatures_Key, std::make_any<bool>(renumber));
  args.insert(CropEdgeGeometryFilter::k_FeatureAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Edge", "Edge Feature Data"})));
  args.insert(CropEdgeGeometryFilter::k_EdgeFeatureIdsPath_Key, std::make_any<DataPath>(DataPath({"Edge", "Edge Data", "FeatureIds"})));
  return args;
}
} // namespace

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter: Preflight warns for unchanged Attribute Matrices", "[SimplnxCore][CropEdgeGeometryFilter][UnchangedAttributeMatrices]")
{
  auto ds = CreateFeatureCropFixture();
  const DataPath featurePath({"Edge", "Edge Feature Data"});
  const DataPath ensemblePath({"Edge", "Edge Ensemble Data"});
  const CropEdgeGeometryFilter filter;

  SECTION("Feature clearing leaves Ensemble data")
  {
    auto result = filter.preflight(ds, MakeFeatureCropArgs(true, false));
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
    REQUIRE(result.output_actions.warnings().size() == 1);
    const auto& warning = result.output_actions.warnings().front();
    CHECK(warning.code == -4041);
    CHECK(warning.message.find("\n" + ensemblePath.toString() + "\n") != std::string::npos);
    CHECK(warning.message.find("\n" + featurePath.toString() + "\n") == std::string::npos);
  }

  SECTION("Only the registered element data remains")
  {
    REQUIRE(ds.removeData(featurePath));
    REQUIRE(ds.removeData(ensemblePath));
    auto result = filter.preflight(ds, MakeFeatureCropArgs(false, false));
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
    CHECK(result.output_actions.warnings().empty());
  }
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter - Filter Error", "[SimplnxCore][CropEdgeGeometryFilter]")
{
  unit_test::LoadPlugins();

  CropEdgeGeometryFilter filter;
  DataStructure dataStructure = CreateDataStructure();
  Arguments args;
  args.insert(CropEdgeGeometryFilter::k_ClearFeatureAttributeMatrix_Key, std::make_any<bool>(false));
  args.insert(CropEdgeGeometryFilter::k_RenumberFeatures_Key, std::make_any<bool>(false));
  args.insert(CropEdgeGeometryFilter::k_EdgeFeatureIdsPath_Key, std::make_any<DataPath>(DataPath{}));
  args.insert(CropEdgeGeometryFilter::k_FeatureAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath{}));

  const std::vector<float32> kMinCoords{0.5, 0.5, -0.5};
  const std::vector<float32> kMaxCoords{1.5, 2, 0.5};

  SECTION("X")
  {
    args.insert(CropEdgeGeometryFilter::k_CropXDim_Key, std::make_any<bool>(true));
    args.insert(CropEdgeGeometryFilter::k_CropYDim_Key, std::make_any<bool>(false));
    args.insert(CropEdgeGeometryFilter::k_CropZDim_Key, std::make_any<bool>(false));
  }
  SECTION("Y")
  {
    args.insert(CropEdgeGeometryFilter::k_CropXDim_Key, std::make_any<bool>(false));
    args.insert(CropEdgeGeometryFilter::k_CropYDim_Key, std::make_any<bool>(true));
    args.insert(CropEdgeGeometryFilter::k_CropZDim_Key, std::make_any<bool>(false));
  }
  SECTION("Z")
  {
    args.insert(CropEdgeGeometryFilter::k_CropXDim_Key, std::make_any<bool>(false));
    args.insert(CropEdgeGeometryFilter::k_CropYDim_Key, std::make_any<bool>(false));
    args.insert(CropEdgeGeometryFilter::k_CropZDim_Key, std::make_any<bool>(true));
  }

  args.insert(CropEdgeGeometryFilter::k_MinCoord_Key, std::make_any<std::vector<float32>>(kMinCoords));
  args.insert(CropEdgeGeometryFilter::k_MaxCoord_Key, std::make_any<std::vector<float32>>(kMaxCoords));
  args.insert(CropEdgeGeometryFilter::k_RemoveOriginalGeometry_Key, std::make_any<bool>(true));
  args.insert(CropEdgeGeometryFilter::k_BoundaryIntersectionBehavior_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(CropEdgeGeometry::BoundaryIntersectionBehavior::FilterError)));
  args.insert(CropEdgeGeometryFilter::k_SelectedEdgeGeometryPath_Key, std::make_any<DataPath>(DataPath({k_EdgeGeometry})));
  args.insert(CropEdgeGeometryFilter::k_CreatedEdgeGeometryPath_Key, std::make_any<DataPath>(DataPath({k_CroppedEdgeGeometry})));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().size() == 1);
  REQUIRE(result.result.errors()[0].code == to_underlying(CropEdgeGeometry::ErrorCodes::OutsideVertexError));

  // The failed crop has not yet sized its temporary outputs or replaced the source.
  const auto* temporaryPtr = dataStructure.getDataAs<EdgeGeom>(DataPath({k_TempGeometryName}));
  REQUIRE(temporaryPtr != nullptr);
  for(const auto* matrixPtr : {temporaryPtr->getEdgeAttributeMatrix(), temporaryPtr->getVertexAttributeMatrix()})
  {
    REQUIRE(matrixPtr != nullptr);
    CHECK_FALSE(matrixPtr->getNumberOfTuples().has_value());
    for(const auto& [id, object] : *matrixPtr)
    {
      const auto* arrayPtr = dynamic_cast<const IArray*>(object.get());
      REQUIRE(arrayPtr != nullptr);
      CHECK_FALSE(arrayPtr->getNumberOfTuples().has_value());
    }
  }
  REQUIRE(dataStructure.containsData(DataPath({k_EdgeGeometry})));
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter - Ignore Edges", "[SimplnxCore][CropEdgeGeometryFilter]")
{
  unit_test::LoadPlugins();

  CropEdgeGeometryFilter filter;
  DataStructure dataStructure = CreateDataStructure();
  Arguments args;
  args.insert(CropEdgeGeometryFilter::k_ClearFeatureAttributeMatrix_Key, std::make_any<bool>(false));
  args.insert(CropEdgeGeometryFilter::k_RenumberFeatures_Key, std::make_any<bool>(false));
  args.insert(CropEdgeGeometryFilter::k_EdgeFeatureIdsPath_Key, std::make_any<DataPath>(DataPath{}));
  args.insert(CropEdgeGeometryFilter::k_FeatureAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath{}));

  const std::vector<float32> kMinCoords{-0.5, -0.5, -0.5};
  const std::vector<float32> kMaxCoords{1.5, 2.5, 0.5};

  args.insert(CropEdgeGeometryFilter::k_CropXDim_Key, std::make_any<bool>(true));
  args.insert(CropEdgeGeometryFilter::k_CropYDim_Key, std::make_any<bool>(true));
  args.insert(CropEdgeGeometryFilter::k_CropZDim_Key, std::make_any<bool>(false));
  args.insert(CropEdgeGeometryFilter::k_MinCoord_Key, std::make_any<std::vector<float32>>(kMinCoords));
  args.insert(CropEdgeGeometryFilter::k_MaxCoord_Key, std::make_any<std::vector<float32>>(kMaxCoords));
  args.insert(CropEdgeGeometryFilter::k_RemoveOriginalGeometry_Key, std::make_any<bool>(true));
  args.insert(CropEdgeGeometryFilter::k_BoundaryIntersectionBehavior_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(CropEdgeGeometry::BoundaryIntersectionBehavior::IgnoreEdge)));
  args.insert(CropEdgeGeometryFilter::k_SelectedEdgeGeometryPath_Key, std::make_any<DataPath>(DataPath({k_EdgeGeometry})));
  args.insert(CropEdgeGeometryFilter::k_CreatedEdgeGeometryPath_Key, std::make_any<DataPath>(DataPath({k_CroppedEdgeGeometry})));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<EdgeGeom>(DataPath({k_EdgeGeometry})));
  auto& edgeGeom = dataStructure.getDataRefAs<EdgeGeom>(DataPath({k_EdgeGeometry}));
  Float32ArrayType& vertices = edgeGeom.getVerticesRef();
  UInt64ArrayType& edges = edgeGeom.getEdgesRef();
  REQUIRE(RequireTupleCount(vertices.getNumberOfTuples()) == 2);
  REQUIRE(RequireTupleCount(edges.getNumberOfTuples()) == 1);
  REQUIRE(vertices[0] == 0);
  REQUIRE(vertices[1] == 0);
  REQUIRE(vertices[2] == 0);
  REQUIRE(vertices[3] == 1);
  REQUIRE(vertices[4] == 2);
  REQUIRE(vertices[5] == -2);
  REQUIRE(edges[0] == 0);
  REQUIRE(edges[1] == 1);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt32ArrayType>(k_UInt32ArrayPath));
  auto& uint32Array = dataStructure.getDataRefAs<UInt32ArrayType>(k_UInt32ArrayPath);
  REQUIRE(RequireTupleCount(uint32Array.getNumberOfTuples()) == 2);
  REQUIRE(uint32Array[0] == 8);
  REQUIRE(uint32Array[1] == 3);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_Int32ArrayPath));
  auto& int32Array = dataStructure.getDataRefAs<Int32ArrayType>(k_Int32ArrayPath);
  REQUIRE(RequireTupleCount(int32Array.getNumberOfTuples()) == 1);
  REQUIRE(int32Array[0] == 12);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int64ArrayType>(k_Int64ArrayPath));
  auto& int64Array = dataStructure.getDataRefAs<Int64ArrayType>(k_Int64ArrayPath);
  REQUIRE(RequireTupleCount(int64Array.getNumberOfTuples()) == 1);
  REQUIRE(int64Array[0] == 24);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter - Interpolate Outside Vertices", "[SimplnxCore][CropEdgeGeometryFilter]")
{
  unit_test::LoadPlugins();

  CropEdgeGeometryFilter filter;
  DataStructure dataStructure = CreateDataStructure();
  Arguments args;
  args.insert(CropEdgeGeometryFilter::k_ClearFeatureAttributeMatrix_Key, std::make_any<bool>(false));
  args.insert(CropEdgeGeometryFilter::k_RenumberFeatures_Key, std::make_any<bool>(false));
  args.insert(CropEdgeGeometryFilter::k_EdgeFeatureIdsPath_Key, std::make_any<DataPath>(DataPath{}));
  args.insert(CropEdgeGeometryFilter::k_FeatureAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath{}));

  const std::vector<float32> kMinCoords{-0.5, -0.5, -0.5};
  const std::vector<float32> kMaxCoords{1.5, 2.5, 0.5};

  args.insert(CropEdgeGeometryFilter::k_CropXDim_Key, std::make_any<bool>(true));
  args.insert(CropEdgeGeometryFilter::k_CropYDim_Key, std::make_any<bool>(true));
  args.insert(CropEdgeGeometryFilter::k_CropZDim_Key, std::make_any<bool>(false));
  args.insert(CropEdgeGeometryFilter::k_MinCoord_Key, std::make_any<std::vector<float32>>(kMinCoords));
  args.insert(CropEdgeGeometryFilter::k_MaxCoord_Key, std::make_any<std::vector<float32>>(kMaxCoords));
  args.insert(CropEdgeGeometryFilter::k_RemoveOriginalGeometry_Key, std::make_any<bool>(true));
  args.insert(CropEdgeGeometryFilter::k_BoundaryIntersectionBehavior_Key,
              std::make_any<ChoicesParameter::ValueType>(to_underlying(CropEdgeGeometry::BoundaryIntersectionBehavior::InterpolateOutsideVertex)));
  args.insert(CropEdgeGeometryFilter::k_SelectedEdgeGeometryPath_Key, std::make_any<DataPath>(DataPath({k_EdgeGeometry})));
  args.insert(CropEdgeGeometryFilter::k_CreatedEdgeGeometryPath_Key, std::make_any<DataPath>(DataPath({k_CroppedEdgeGeometry})));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<EdgeGeom>(DataPath({k_EdgeGeometry})));
  auto& edgeGeom = dataStructure.getDataRefAs<EdgeGeom>(DataPath({k_EdgeGeometry}));
  Float32ArrayType& vertices = edgeGeom.getVerticesRef();
  UInt64ArrayType& edges = edgeGeom.getEdgesRef();
  REQUIRE(RequireTupleCount(vertices.getNumberOfTuples()) == 4);
  REQUIRE(RequireTupleCount(edges.getNumberOfTuples()) == 3);
  REQUIRE(vertices[0] == 0);
  REQUIRE(vertices[1] == 0);
  REQUIRE(vertices[2] == 0);
  REQUIRE(vertices[3] == 1);
  REQUIRE(vertices[4] == 2);
  REQUIRE(vertices[5] == -2);
  REQUIRE(vertices[6] == 1.5);
  REQUIRE(vertices[7] == 1.75);
  REQUIRE(vertices[8] == -2);
  REQUIRE(vertices[9] == 1);
  REQUIRE(vertices[10] == -0.5);
  REQUIRE(vertices[11] == 0);
  REQUIRE(edges[0] == 0);
  REQUIRE(edges[1] == 1);
  REQUIRE(edges[2] == 1);
  REQUIRE(edges[3] == 2);
  REQUIRE(edges[4] == 3);
  REQUIRE(edges[5] == 0);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt32ArrayType>(k_UInt32ArrayPath));
  auto& uint32Array = dataStructure.getDataRefAs<UInt32ArrayType>(k_UInt32ArrayPath);
  REQUIRE(RequireTupleCount(uint32Array.getNumberOfTuples()) == 4);
  REQUIRE(uint32Array[0] == 8);
  REQUIRE(uint32Array[1] == 3);
  REQUIRE(uint32Array[2] == 893);
  REQUIRE(uint32Array[3] == 327);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_Int32ArrayPath));
  auto& int32Array = dataStructure.getDataRefAs<Int32ArrayType>(k_Int32ArrayPath);
  REQUIRE(RequireTupleCount(int32Array.getNumberOfTuples()) == 3);
  REQUIRE(int32Array[0] == 12);
  REQUIRE(int32Array[1] == 56);
  REQUIRE(int32Array[2] == 91);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int64ArrayType>(k_Int64ArrayPath));
  auto& int64Array = dataStructure.getDataRefAs<Int64ArrayType>(k_Int64ArrayPath);
  REQUIRE(RequireTupleCount(int64Array.getNumberOfTuples()) == 3);
  REQUIRE(int64Array[0] == 24);
  REQUIRE(int64Array[1] == 124);
  REQUIRE(int64Array[2] == 786);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter - Invalid Params", "[SimplnxCore][CropEdgeGeometryFilter]")
{
  unit_test::LoadPlugins();

  CropEdgeGeometryFilter filter;
  DataStructure dataStructure = CreateDataStructure();
  Arguments args;
  args.insert(CropEdgeGeometryFilter::k_ClearFeatureAttributeMatrix_Key, std::make_any<bool>(false));
  args.insert(CropEdgeGeometryFilter::k_RenumberFeatures_Key, std::make_any<bool>(false));
  args.insert(CropEdgeGeometryFilter::k_EdgeFeatureIdsPath_Key, std::make_any<DataPath>(DataPath{}));
  args.insert(CropEdgeGeometryFilter::k_FeatureAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath{}));

  std::vector<float32> minCoords;
  std::vector<float32> maxCoords;
  int64 errCode = 0;

  SECTION("X Min > X Max")
  {
    minCoords = {2.5, -0.5, -0.5};
    maxCoords = {1.5, 2.5, 0.5};
    errCode = to_underlying(CropEdgeGeometry::ErrorCodes::XMinLargerThanXMax);
    args.insert(CropEdgeGeometryFilter::k_CropXDim_Key, std::make_any<bool>(true));
    args.insert(CropEdgeGeometryFilter::k_CropYDim_Key, std::make_any<bool>(false));
    args.insert(CropEdgeGeometryFilter::k_CropZDim_Key, std::make_any<bool>(false));
  }
  SECTION("Y Min > Y Max")
  {
    minCoords = {-0.5, 3.5, -0.5};
    maxCoords = {1.5, 2.5, 0.5};
    errCode = to_underlying(CropEdgeGeometry::ErrorCodes::YMinLargerThanYMax);
    args.insert(CropEdgeGeometryFilter::k_CropXDim_Key, std::make_any<bool>(false));
    args.insert(CropEdgeGeometryFilter::k_CropYDim_Key, std::make_any<bool>(true));
    args.insert(CropEdgeGeometryFilter::k_CropZDim_Key, std::make_any<bool>(false));
  }
  SECTION("Z Min > Z Max")
  {
    minCoords = {-0.5, -0.5, 1.0};
    maxCoords = {1.5, 2.5, 0.5};
    errCode = to_underlying(CropEdgeGeometry::ErrorCodes::ZMinLargerThanZMax);
    args.insert(CropEdgeGeometryFilter::k_CropXDim_Key, std::make_any<bool>(false));
    args.insert(CropEdgeGeometryFilter::k_CropYDim_Key, std::make_any<bool>(false));
    args.insert(CropEdgeGeometryFilter::k_CropZDim_Key, std::make_any<bool>(true));
  }
  SECTION("No dimensions chosen")
  {
    minCoords = {-0.5, -0.5, -0.5};
    maxCoords = {1.5, 2.5, 0.5};
    errCode = to_underlying(CropEdgeGeometry::ErrorCodes::NoDimensionsChosen);
    args.insert(CropEdgeGeometryFilter::k_CropXDim_Key, std::make_any<bool>(false));
    args.insert(CropEdgeGeometryFilter::k_CropYDim_Key, std::make_any<bool>(false));
    args.insert(CropEdgeGeometryFilter::k_CropZDim_Key, std::make_any<bool>(false));
  }

  args.insert(CropEdgeGeometryFilter::k_MinCoord_Key, std::make_any<std::vector<float32>>(minCoords));
  args.insert(CropEdgeGeometryFilter::k_MaxCoord_Key, std::make_any<std::vector<float32>>(maxCoords));
  args.insert(CropEdgeGeometryFilter::k_RemoveOriginalGeometry_Key, std::make_any<bool>(true));
  args.insert(CropEdgeGeometryFilter::k_BoundaryIntersectionBehavior_Key,
              std::make_any<ChoicesParameter::ValueType>(to_underlying(CropEdgeGeometry::BoundaryIntersectionBehavior::InterpolateOutsideVertex)));
  args.insert(CropEdgeGeometryFilter::k_SelectedEdgeGeometryPath_Key, std::make_any<DataPath>(DataPath({k_EdgeGeometry})));
  args.insert(CropEdgeGeometryFilter::k_CreatedEdgeGeometryPath_Key, std::make_any<DataPath>(DataPath({k_CroppedEdgeGeometry})));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)
  REQUIRE(preflightResult.output_actions.errors().size() == 1);
  REQUIRE(preflightResult.output_actions.errors()[0].code == errCode);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CropEdgeGeometry: Child names containing the geometry name are kept", "[SimplnxCore][CropEdgeGeometry]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure;
  const DataPath srcGeomPath({"Geom Group", "Geom"});
  const DataPath destGeomPath({"Group", "Geom Out"});
  auto* sourceGroupPtr = DataGroup::Create(dataStructure, "Geom Group");
  REQUIRE(sourceGroupPtr != nullptr);
  REQUIRE(DataGroup::Create(dataStructure, "Group") != nullptr);
  auto* geomPtr = EdgeGeom::Create(dataStructure, "Geom", sourceGroupPtr->getId());
  REQUIRE(geomPtr != nullptr);
  auto* verticesPtr = Float32ArrayType::Create(dataStructure, "Vertices",
                                               data_store_utilities::CreateDataStore<float32>(dataStructure, geomPtr->getDataPaths().front().createChildPath("Vertices"), {3}, {3}), geomPtr->getId());
  REQUIRE(verticesPtr != nullptr);
  verticesPtr->fill(0.0F);
  (*verticesPtr)[3] = 1.0F;
  (*verticesPtr)[6] = 2.0F;
  geomPtr->setVertices(*verticesPtr);
  auto* edgesPtr = UInt64ArrayType::Create(dataStructure, "Edges", data_store_utilities::CreateDataStore<uint64>(dataStructure, geomPtr->getDataPaths().front().createChildPath("Edges"), {2}, {2}),
                                           geomPtr->getId());
  REQUIRE(edgesPtr != nullptr);
  (*edgesPtr)[0] = 0;
  (*edgesPtr)[1] = 1;
  (*edgesPtr)[2] = 1;
  (*edgesPtr)[3] = 2;
  geomPtr->setEdgeList(*edgesPtr);
  auto* vertexAmPtr = AttributeMatrix::Create(dataStructure, "Vertex Data", TupleShapeType({3}), geomPtr->getId());
  REQUIRE(vertexAmPtr != nullptr);
  geomPtr->setVertexAttributeMatrix(*vertexAmPtr);
  auto* elementAmPtr = AttributeMatrix::Create(dataStructure, "Edge Data", TupleShapeType({2}), geomPtr->getId());
  REQUIRE(elementAmPtr != nullptr);
  geomPtr->setEdgeAttributeMatrix(*elementAmPtr);
  auto* dataPtr = Int32ArrayType::Create(
      dataStructure, "Data",
      data_store_utilities::CreateDataStore<int32>(dataStructure, elementAmPtr->getDataPaths().front().createChildPath("Data"), elementAmPtr->getShape().requireDimensions(), {1}),
      elementAmPtr->getId());
  REQUIRE(dataPtr != nullptr);
  dataPtr->fill(7);
  auto* featureAmPtr = AttributeMatrix::Create(dataStructure, "Geom Feature Data", TupleShapeType({2}), geomPtr->getId());
  REQUIRE(featureAmPtr != nullptr);
  auto* valuesPtr = Int32ArrayType::Create(
      dataStructure, "Geom Values", data_store_utilities::CreateDataStore<int32>(dataStructure, featureAmPtr->getDataPaths().front().createChildPath("Geom Values"), {2}, {1}), featureAmPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  valuesPtr->fill(42);
  CropEdgeGeometryFilter filter;
  Arguments args;
  args.insert(CropEdgeGeometryFilter::k_ClearFeatureAttributeMatrix_Key, std::make_any<bool>(false));
  args.insert(CropEdgeGeometryFilter::k_RenumberFeatures_Key, std::make_any<bool>(false));
  args.insert(CropEdgeGeometryFilter::k_EdgeFeatureIdsPath_Key, std::make_any<DataPath>(DataPath{}));
  args.insert(CropEdgeGeometryFilter::k_FeatureAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath{}));
  args.insertOrAssign(CropEdgeGeometryFilter::k_SelectedEdgeGeometryPath_Key, std::make_any<DataPath>(srcGeomPath));
  args.insertOrAssign(CropEdgeGeometryFilter::k_CreatedEdgeGeometryPath_Key, std::make_any<DataPath>(destGeomPath));
  args.insertOrAssign(CropEdgeGeometryFilter::k_RemoveOriginalGeometry_Key, std::make_any<bool>(false));
  args.insertOrAssign(CropEdgeGeometryFilter::k_CropXDim_Key, std::make_any<bool>(true));
  args.insertOrAssign(CropEdgeGeometryFilter::k_CropYDim_Key, std::make_any<bool>(false));
  args.insertOrAssign(CropEdgeGeometryFilter::k_CropZDim_Key, std::make_any<bool>(false));
  args.insertOrAssign(CropEdgeGeometryFilter::k_BoundaryIntersectionBehavior_Key,
                      std::make_any<ChoicesParameter::ValueType>(to_underlying(CropEdgeGeometry::BoundaryIntersectionBehavior::InterpolateOutsideVertex)));
  args.insertOrAssign(CropEdgeGeometryFilter::k_MinCoord_Key, std::make_any<std::vector<float32>>(std::vector<float32>{-1.0F, -1.0F, -1.0F}));
  args.insertOrAssign(CropEdgeGeometryFilter::k_MaxCoord_Key, std::make_any<std::vector<float32>>(std::vector<float32>{3.0F, 1.0F, 1.0F}));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const DataPath copiedAmPath = destGeomPath.createChildPath("Geom Feature Data");
  const DataPath copiedValuesPath = copiedAmPath.createChildPath("Geom Values");
  const DataPath renamedAmPath = destGeomPath.createChildPath("Geom Out Feature Data");

  SECTION("Declared recursive paths keep child names")
  {
    const CopyDataObjectAction* copyActionPtr = nullptr;
    for(const auto& action : preflightResult.output_actions.value().actions)
    {
      const auto* candidatePtr = dynamic_cast<const CopyDataObjectAction*>(action.get());
      if(candidatePtr != nullptr && candidatePtr->path() == srcGeomPath.createChildPath("Geom Feature Data"))
      {
        copyActionPtr = candidatePtr;
        break;
      }
    }
    REQUIRE(copyActionPtr != nullptr);
    const auto createdPaths = copyActionPtr->getAllCreatedPaths();
    REQUIRE(std::ranges::find(createdPaths, copiedValuesPath) != createdPaths.end());
    REQUIRE(std::ranges::find(createdPaths, renamedAmPath.createChildPath("Geom Out Values")) == createdPaths.end());
  }
  SECTION("Copied objects keep child names")
  {
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    REQUIRE(dataStructure.getDataAs<AttributeMatrix>(copiedAmPath) != nullptr);
    REQUIRE(dataStructure.getDataAs<Int32ArrayType>(copiedValuesPath) != nullptr);
    REQUIRE_FALSE(dataStructure.containsData(renamedAmPath));
    REQUIRE(dataStructure.getDataAs<Int32ArrayType>(destGeomPath.createChildPath("Edge Data").createChildPath("Data")) != nullptr);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CropEdgeGeometry: Shared outside vertex gets a clip point per edge", "[SimplnxCore][CropEdgeGeometry]")
{
  unit_test::LoadPlugins();
  auto dataStructure = CreateSharedOutsideVertexData();
  auto args = SharedOutsideVertexArguments();
  CropEdgeGeometryFilter filter;
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const DataPath outputPath({k_CroppedEdgeGeometry});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<EdgeGeom>(outputPath));
  const auto& geom = dataStructure.getDataRefAs<EdgeGeom>(outputPath);
  const auto& vertices = geom.getVerticesRef();
  const auto& edges = geom.getEdgesRef();
  REQUIRE(RequireTupleCount(vertices.getNumberOfTuples()) == 4);
  const std::vector<float32> expectedVertices{0, 0, 0, 0.5F, 1, -1, 1, 2, 3, 1, 2, 1.333333F};
  for(usize i = 0; i < expectedVertices.size(); ++i)
  {
    CAPTURE(i);
    REQUIRE(vertices[i] == Approx(expectedVertices[i]).margin(0.000001F));
  }
  REQUIRE(RequireTupleCount(edges.getNumberOfTuples()) == 2);
  const std::vector<uint64> expectedEdges{0, 2, 1, 3};
  for(usize i = 0; i < expectedEdges.size(); ++i)
  {
    REQUIRE(edges[i] == expectedEdges[i]);
  }
  const auto vertexPath = outputPath.createChildPath(constants::k_VertexData).createChildPath("Values");
  const auto edgePath = outputPath.createChildPath(constants::k_EdgeDataWithSpaces).createChildPath("Values");
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(vertexPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(edgePath));
  const auto& vertexValues = dataStructure.getDataRefAs<Int32ArrayType>(vertexPath);
  const auto& edgeValues = dataStructure.getDataRefAs<Int32ArrayType>(edgePath);
  REQUIRE(RequireTupleCount(vertexValues.getNumberOfTuples()) == 4);
  const std::vector<int32> expectedValues{7, 11, 13, 13};
  for(usize i = 0; i < expectedValues.size(); ++i)
  {
    REQUIRE(vertexValues[i] == expectedValues[i]);
  }
  REQUIRE(RequireTupleCount(edgeValues.getNumberOfTuples()) == 2);
  REQUIRE(edgeValues[0] == 21);
  REQUIRE(edgeValues[1] == 34);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CropEdgeGeometry: String and NeighborList data are cropped", "[SimplnxCore][CropEdgeGeometry]")
{
  unit_test::LoadPlugins();
  const bool cropCase = GENERATE(false, true);
  CAPTURE(cropCase);
  auto dataStructure = CreateSharedOutsideVertexData(cropCase);
  const DataPath inputPath({k_EdgeGeometry});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<EdgeGeom>(inputPath));
  auto& geom = dataStructure.getDataRefAs<EdgeGeom>(inputPath);
  auto* stringsPtr = StringArray::CreateWithValues(dataStructure, "Strings", {3}, {"a", "b", "o"}, geom.getVertexAttributeMatrixRef().getId());
  auto* neighborsPtr = NeighborList<int32>::Create(dataStructure, "Neighbors", {2}, geom.getEdgeAttributeMatrixRef().getId());
  REQUIRE(stringsPtr != nullptr);
  REQUIRE(neighborsPtr != nullptr);
  neighborsPtr->setLists({{1}, {2, 3}});
  auto args = SharedOutsideVertexArguments(cropCase);
  CropEdgeGeometryFilter filter;
  IFilter::PreflightResult preflightResult;
  REQUIRE_NOTHROW(preflightResult = filter.preflight(dataStructure, args));
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const DataPath outputPath({k_CroppedEdgeGeometry});
  const auto stringsPath = outputPath.createChildPath(constants::k_VertexData).createChildPath("Strings");
  const auto neighborsPath = outputPath.createChildPath(constants::k_EdgeDataWithSpaces).createChildPath("Neighbors");
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<StringArray>(stringsPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<NeighborList<int32>>(neighborsPath));
  const auto& outputStrings = dataStructure.getDataRefAs<StringArray>(stringsPath);
  const auto& outputNeighbors = dataStructure.getDataRefAs<NeighborList<int32>>(neighborsPath);
  const std::vector<std::string> expectedStrings = cropCase ? std::vector<std::string>{"a", "b"} : std::vector<std::string>{"a", "b", "o", "o"};
  const std::vector<std::vector<int32>> expectedNeighbors = cropCase ? std::vector<std::vector<int32>>{{2, 3}} : std::vector<std::vector<int32>>{{1}, {2, 3}};
  REQUIRE(RequireTupleCount(outputStrings.getNumberOfTuples()) == expectedStrings.size());
  for(usize i = 0; i < expectedStrings.size(); ++i)
  {
    REQUIRE(outputStrings[i] == expectedStrings[i]);
  }
  REQUIRE(RequireTupleCount(outputNeighbors.getNumberOfTuples()) == expectedNeighbors.size());
  for(usize i = 0; i < expectedNeighbors.size(); ++i)
  {
    REQUIRE(outputNeighbors.getList(i) == expectedNeighbors[i]);
  }
  // Output lists are independent copies of the input lists.
  neighborsPtr->updateListEntry(1, 0, 99);
  REQUIRE(outputNeighbors.getList(expectedNeighbors.size() - 1) == expectedNeighbors.back());
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter: Clear ON preflight", "[SimplnxCore][CropEdgeGeometryFilter][ClearFeatureAM]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure = CreateFeatureCropFixture();
  CropEdgeGeometryFilter filter;
  const bool renumber = GENERATE(false, true);
  auto result = filter.preflight(dataStructure, MakeFeatureCropArgs(true, renumber));
  SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  REQUIRE(result.output_actions.warnings().size() == 1);
  CHECK(result.output_actions.warnings().front().code == -4041);
  CHECK(std::ranges::none_of(result.output_values, [](const auto& value) { return value.value.find("Ensemble") != std::string::npos; }));
  const auto it = std::ranges::find_if(result.output_values, [](const auto& v) { return v.name == "Cleared Feature Data"; });
  REQUIRE(it != result.output_values.end());
  CHECK(it->value.find("Edge/Edge Feature Data/NumElements") != std::string::npos);
  CHECK(it->value.find("Edge/Edge Feature Data/NeighborList") != std::string::npos);
  CHECK(it->value.find("Edge/Edge Feature Data/Names") != std::string::npos);
  CHECK(it->value.find("Ensemble") == std::string::npos);
  CHECK(it->value.find(" Its values describe the uncropped geometry and are not copied. Recompute any of the following Data Arrays:\n") != std::string::npos);
  CHECK((it->value.find("\n\nFeature Ids are renumbered.\nThe Attribute Matrix is resized to the number of features remaining after the crop.") != std::string::npos) == renumber);
  CHECK(std::ranges::none_of(result.output_values, [](const auto& v) { return v.name == "Invalidated NeighborLists" || v.name == "Feature Data Not Cleared"; }));
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter: Clear OFF preflight", "[SimplnxCore][CropEdgeGeometryFilter][ClearFeatureAM]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure = CreateFeatureCropFixture();
  CropEdgeGeometryFilter filter;
  auto result = filter.preflight(dataStructure, MakeFeatureCropArgs(false, false));
  SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  REQUIRE(result.output_actions.warnings().size() == 1);
  CHECK(result.output_actions.warnings().front().code == -4041);
  CHECK(std::ranges::none_of(result.output_values, [](const auto& value) { return value.value.find("Ensemble") != std::string::npos; }));
  const auto it = std::ranges::find_if(result.output_values, [](const auto& v) { return v.name == "Feature Data Not Cleared"; });
  REQUIRE(it != result.output_values.end());
  CHECK(it->value == "Attribute Matrices other than the Edge and Vertex Attribute Matrices are copied to the cropped geometry unchanged. If one of them holds "
                     "Feature data, its values describe the uncropped geometry and are not valid for the cropped geometry.");
  CHECK(std::ranges::none_of(result.output_values, [](const auto& v) { return v.name == "Cleared Feature Data"; }));
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter: Clear OFF ignores stored renumber", "[SimplnxCore][CropEdgeGeometryFilter][ClearFeatureAM]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure = CreateFeatureCropFixture();
  CropEdgeGeometryFilter filter;
  Arguments args = MakeFeatureCropArgs(false, true);
  args.insertOrAssign(CropEdgeGeometryFilter::k_EdgeFeatureIdsPath_Key, std::make_any<DataPath>(DataPath({"Edge", "Edge Data", "DoesNotExist"})));
  args.insertOrAssign(CropEdgeGeometryFilter::k_FeatureAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"DoesNotExist"})));
  auto result = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  REQUIRE(result.output_actions.warnings().size() == 1);
  CHECK(result.output_actions.warnings().front().code == -4041);
  CHECK(std::ranges::none_of(result.output_values, [](const auto& value) { return value.value.find("Ensemble") != std::string::npos; }));
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter: StrictFeatureIds preflight", "[SimplnxCore][CropEdgeGeometryFilter][ClearFeatureAM][StrictFeatureIds]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure = CreateFeatureCropFixture();
  const auto* edgeGeomPtr = dataStructure.getDataAs<EdgeGeom>(DataPath({"Edge"}));
  REQUIRE(edgeGeomPtr != nullptr);
  const auto* edgeDataPtr = edgeGeomPtr->getEdgeAttributeMatrix();
  REQUIRE(edgeDataPtr != nullptr);
  auto* otherDataPtr = AttributeMatrix::Create(dataStructure, "Other Edge Data", edgeDataPtr->getShape(), edgeGeomPtr->getId());
  REQUIRE(otherDataPtr != nullptr);
  auto* misplacedIdsPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "MisplacedFeatureIds", otherDataPtr->getShape().requireDimensions(), {1}, otherDataPtr->getId());
  REQUIRE(misplacedIdsPtr != nullptr);
  misplacedIdsPtr->fill(1);

  CropEdgeGeometryFilter filter;
  Arguments args = MakeFeatureCropArgs(true, true);
  args.insertOrAssign(CropEdgeGeometryFilter::k_EdgeFeatureIdsPath_Key, std::make_any<DataPath>(DataPath({"Edge", "Other Edge Data", "MisplacedFeatureIds"})));

  SECTION("Renumber ON rejects Feature Ids in another Attribute Matrix")
  {
    auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    CHECK(result.output_actions.errors().front().code == -67413);
    CHECK(result.output_actions.errors().front().message ==
          "**Edge Feature Ids** DataArray 'Edge/Other Edge Data/MisplacedFeatureIds' must be in the Edge Attribute Matrix 'Edge/Edge Data' of the selected Edge Geometry 'Edge'. "
          "Select the DataArray from that Attribute Matrix.");
  }
  SECTION("Renumber OFF accepts Feature Ids in another Attribute Matrix")
  {
    args.insertOrAssign(CropEdgeGeometryFilter::k_RenumberFeatures_Key, std::make_any<bool>(false));
    auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  SECTION("Renumber ON accepts Feature Ids in the Edge Attribute Matrix")
  {
    args.insertOrAssign(CropEdgeGeometryFilter::k_EdgeFeatureIdsPath_Key, std::make_any<DataPath>(DataPath({"Edge", "Edge Data", "FeatureIds"})));
    auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter: Clear ON Feature AM errors", "[SimplnxCore][CropEdgeGeometryFilter][ClearFeatureAM]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure = CreateFeatureCropFixture();
  // An Attribute Matrix that is not a child of "Edge".
  REQUIRE(AttributeMatrix::Create(dataStructure, "Elsewhere", TupleShapeType({5})) != nullptr);
  CropEdgeGeometryFilter filter;

  Arguments args = MakeFeatureCropArgs(true, false);
  args.insertOrAssign(CropEdgeGeometryFilter::k_FeatureAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Elsewhere"})));
  auto notChild = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(notChild.output_actions);
  REQUIRE(notChild.output_actions.errors().size() == 1);
  CHECK(notChild.output_actions.errors().front().code == -67411);
  CHECK(notChild.output_actions.errors().front().message.find("Select an Attribute Matrix that is a direct child of the geometry, or turn off 'Clear Feature Attribute Matrix'.") != std::string::npos);

  args.insertOrAssign(CropEdgeGeometryFilter::k_FeatureAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Edge", "Edge Data"})));
  auto isEdgeAm = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(isEdgeAm.output_actions);
  REQUIRE(isEdgeAm.output_actions.errors().size() == 1);
  CHECK(isEdgeAm.output_actions.errors().front().code == -67412);

  args.insertOrAssign(CropEdgeGeometryFilter::k_FeatureAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Edge", "Vertex Data"})));
  auto isVertexAm = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(isVertexAm.output_actions);
  REQUIRE(isVertexAm.output_actions.errors().size() == 1);
  CHECK(isVertexAm.output_actions.errors().front().code == -67412);

  args.insertOrAssign(CropEdgeGeometryFilter::k_FeatureAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Edge", "Missing"})));
  auto missing = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(missing.output_actions);
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter: Clear ON, renumber OFF execute", "[SimplnxCore][CropEdgeGeometryFilter][ClearFeatureAM]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure = CreateFeatureCropFixture();
  CropEdgeGeometryFilter filter;
  auto result = filter.execute(dataStructure, MakeFeatureCropArgs(true, false));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(DataPath({"Cropped", "Edge Feature Data"})));
  const auto& am = dataStructure.getDataRefAs<AttributeMatrix>(DataPath({"Cropped", "Edge Feature Data"}));
  CHECK(am.getShape().requireDimensions() == std::vector<usize>{5});
  CHECK(am.getSize() == 0);
  // The kept edges retain Feature Ids 3 and 4, including the clipped edge.
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Cropped", "Edge Data", "FeatureIds"})));
  const auto& ids = dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Cropped", "Edge Data", "FeatureIds"}));
  REQUIRE(RequireTupleCount(ids.getNumberOfTuples()) == 2);
  const std::array<int32, 2> expectedIds = {3, 4};
  for(usize i = 0; i < expectedIds.size(); ++i)
  {
    CHECK(ids[i] == expectedIds[i]);
  }
  // The Ensemble AM is copied unchanged.
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt32ArrayType>(DataPath({"Cropped", "Edge Ensemble Data", "CrystalStructures"})));
  const auto& xtal = dataStructure.getDataRefAs<UInt32ArrayType>(DataPath({"Cropped", "Edge Ensemble Data", "CrystalStructures"}));
  REQUIRE(RequireTupleCount(xtal.getNumberOfTuples()) == 2);
  CHECK(xtal[0] == 999);
  CHECK(xtal[1] == 1);
  // The source geometry is untouched (debugging route).
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(DataPath({"Edge", "Edge Feature Data"})));
  CHECK(dataStructure.getDataRefAs<AttributeMatrix>(DataPath({"Edge", "Edge Feature Data"})).getSize() == 3);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter: Clear ON, renumber ON execute", "[SimplnxCore][CropEdgeGeometryFilter][ClearFeatureAM]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure = CreateFeatureCropFixture();
  CropEdgeGeometryFilter filter;
  auto result = filter.execute(dataStructure, MakeFeatureCropArgs(true, true));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(DataPath({"Cropped", "Edge Feature Data"})));
  const auto& am = dataStructure.getDataRefAs<AttributeMatrix>(DataPath({"Cropped", "Edge Feature Data"}));
  CHECK(am.getShape().requireDimensions() == std::vector<usize>{3}); // features 3 and 4 remain, plus row 0
  CHECK(am.getSize() == 0);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Cropped", "Edge Data", "FeatureIds"})));
  const auto& ids = dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Cropped", "Edge Data", "FeatureIds"}));
  REQUIRE(RequireTupleCount(ids.getNumberOfTuples()) == 2);
  const std::array<int32, 2> expectedIds = {1, 2};
  for(usize i = 0; i < expectedIds.size(); ++i)
  {
    CHECK(ids[i] == expectedIds[i]);
  }
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt32ArrayType>(DataPath({"Cropped", "Edge Ensemble Data", "CrystalStructures"})));
  const auto& xtal = dataStructure.getDataRefAs<UInt32ArrayType>(DataPath({"Cropped", "Edge Ensemble Data", "CrystalStructures"}));
  REQUIRE(RequireTupleCount(xtal.getNumberOfTuples()) == 2);
  CHECK(xtal[0] == 999);
  CHECK(xtal[1] == 1);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter: Clear OFF execute copies Feature AM unchanged", "[SimplnxCore][CropEdgeGeometryFilter][ClearFeatureAM]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure = CreateFeatureCropFixture();
  CropEdgeGeometryFilter filter;
  const bool renumber = GENERATE(false, true);
  CAPTURE(renumber);
  auto result = filter.execute(dataStructure, MakeFeatureCropArgs(false, renumber));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Cropped", "Edge Feature Data", "NumElements"})));
  const auto& numElements = dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Cropped", "Edge Feature Data", "NumElements"}));
  REQUIRE(RequireTupleCount(numElements.getNumberOfTuples()) == 5);
  const std::array<int32, 5> expectedNumElements = {0, 1, 1, 1, 1};
  for(usize i = 0; i < expectedNumElements.size(); ++i)
  {
    CHECK(numElements[i] == expectedNumElements[i]);
  }
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(DataPath({"Cropped", "Edge Feature Data"})));
  const auto& am = dataStructure.getDataRefAs<AttributeMatrix>(DataPath({"Cropped", "Edge Feature Data"}));
  CHECK(am.getShape().requireDimensions() == std::vector<usize>{5});
  CHECK(am.getSize() == 3);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<NeighborList<int32>>(DataPath({"Cropped", "Edge Feature Data", "NeighborList"})));
  const auto& neighbors = dataStructure.getDataRefAs<NeighborList<int32>>(DataPath({"Cropped", "Edge Feature Data", "NeighborList"}));
  const std::vector<std::vector<int32>> expectedNeighbors = {{}, {2}, {1, 3}, {2, 4}, {3}};
  REQUIRE(RequireTupleCount(neighbors.getNumberOfTuples()) == expectedNeighbors.size());
  for(usize i = 0; i < expectedNeighbors.size(); ++i)
  {
    CHECK(neighbors.getList(static_cast<int32>(i)) == expectedNeighbors[i]);
  }
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<StringArray>(DataPath({"Cropped", "Edge Feature Data", "Names"})));
  const auto& names = dataStructure.getDataRefAs<StringArray>(DataPath({"Cropped", "Edge Feature Data", "Names"}));
  const std::array<std::string, 5> expectedNames = {"Background", "One", "Two", "Three", "Four"};
  REQUIRE(RequireTupleCount(names.getNumberOfTuples()) == expectedNames.size());
  for(usize i = 0; i < expectedNames.size(); ++i)
  {
    CHECK(names[i] == expectedNames[i]);
  }
  // The stored renumber=true is ignored.
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Cropped", "Edge Data", "FeatureIds"})));
  const auto& ids = dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Cropped", "Edge Data", "FeatureIds"}));
  REQUIRE(RequireTupleCount(ids.getNumberOfTuples()) == 2);
  const std::array<int32, 2> expectedIds = {3, 4};
  for(usize i = 0; i < expectedIds.size(); ++i)
  {
    CHECK(ids[i] == expectedIds[i]);
  }
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt32ArrayType>(DataPath({"Cropped", "Edge Ensemble Data", "CrystalStructures"})));
  const auto& xtal = dataStructure.getDataRefAs<UInt32ArrayType>(DataPath({"Cropped", "Edge Ensemble Data", "CrystalStructures"}));
  REQUIRE(RequireTupleCount(xtal.getNumberOfTuples()) == 2);
  CHECK(xtal[0] == 999);
  CHECK(xtal[1] == 1);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter: Clear ON in place", "[SimplnxCore][CropEdgeGeometryFilter][ClearFeatureAM]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure = CreateFeatureCropFixture();
  CropEdgeGeometryFilter filter;
  Arguments args = MakeFeatureCropArgs(true, true);
  args.insertOrAssign(CropEdgeGeometryFilter::k_RemoveOriginalGeometry_Key, std::make_any<bool>(true));
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  DataStructure preview = dataStructure;
  const auto applied = preflight.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto* featuresPtr = preview.getDataAs<AttributeMatrix>(DataPath({"Edge", "Edge Feature Data"}));
  REQUIRE(featuresPtr != nullptr);
  CHECK_FALSE(featuresPtr->getNumberOfTuples().has_value());
  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(DataPath({"Edge", "Edge Feature Data"})));
  const auto& am = dataStructure.getDataRefAs<AttributeMatrix>(DataPath({"Edge", "Edge Feature Data"}));
  CHECK(am.getSize() == 0);
  CHECK(am.getShape().requireDimensions() == std::vector<usize>{3});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<EdgeGeom>(DataPath({"Edge"})));
  const auto& edgeGeom = dataStructure.getDataRefAs<EdgeGeom>(DataPath({"Edge"}));
  CHECK(edgeGeom.getUnits() == IGeometry::LengthUnit::Millimeter);
  CHECK(edgeGeom.getNumberOfEdges() == 2);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Edge", "Edge Data", "FeatureIds"})));
  const auto& ids = dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"Edge", "Edge Data", "FeatureIds"}));
  REQUIRE(RequireTupleCount(ids.getNumberOfTuples()) == 2);
  const std::array<int32, 2> expectedIds = {1, 2};
  for(usize i = 0; i < expectedIds.size(); ++i)
  {
    CHECK(ids[i] == expectedIds[i]);
  }
  CHECK(dataStructure.getData(DataPath({"Cropped"})) == nullptr);
  CHECK(dataStructure.getData(DataPath({".Edge"})) == nullptr);
  CHECK(dataStructure.getData(DataPath({".cropped_edge_geometry"})) == nullptr);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt32ArrayType>(DataPath({"Edge", "Edge Ensemble Data", "CrystalStructures"})));
  const auto& xtal = dataStructure.getDataRefAs<UInt32ArrayType>(DataPath({"Edge", "Edge Ensemble Data", "CrystalStructures"}));
  REQUIRE(RequireTupleCount(xtal.getNumberOfTuples()) == 2);
  CHECK(xtal[0] == 999);
  CHECK(xtal[1] == 1);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter: Clear ON Feature Id tuple count", "[SimplnxCore][CropEdgeGeometryFilter][ClearFeatureAM]")
{
  unit_test::LoadPlugins();
  auto ds = CreateFeatureCropFixture();
  auto* geomPtr = ds.getDataAs<EdgeGeom>(DataPath({"Edge"}));
  REQUIRE(geomPtr != nullptr);
  CropEdgeGeometryFilter filter;
  SECTION("The edge matrix itself disagrees with the geometry")
  {
    const auto resized = geomPtr->getEdgeAttributeMatrixRef().resizeTuples({3});
    SIMPLNX_RESULT_REQUIRE_VALID(resized);
    const auto result = filter.preflight(ds, MakeFeatureCropArgs(true, true));
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    CHECK(result.output_actions.errors().front().code == -4501);
    unit_test::CheckArraysInheritTupleDims(ds);
  }
  SECTION("Only the Feature Ids array has the wrong count")
  {
    auto* idsPtr = ds.getDataAs<Int32ArrayType>(DataPath({"Edge", "Edge Data", "FeatureIds"}));
    REQUIRE(idsPtr != nullptr);
    const auto resized = idsPtr->resizeTuples({3});
    SIMPLNX_RESULT_REQUIRE_VALID(resized);
    const auto result = filter.preflight(ds, MakeFeatureCropArgs(true, true));
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    CHECK(result.output_actions.errors().front().code == -67414);
  }
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter: Clear ON accepts shared parent paths", "[SimplnxCore][CropEdgeGeometryFilter][ClearFeatureAM]")
{
  unit_test::LoadPlugins();
  auto ds = CreateFeatureCropFixture();
  auto* aliasesPtr = DataGroup::Create(ds, "Aliases");
  REQUIRE(aliasesPtr != nullptr);
  const auto* geomPtr = ds.getDataAs<EdgeGeom>(DataPath({"Edge"}));
  REQUIRE(geomPtr != nullptr);
  const auto* featureAmPtr = ds.getDataAs<AttributeMatrix>(DataPath({"Edge", "Edge Feature Data"}));
  REQUIRE(featureAmPtr != nullptr);
  REQUIRE(ds.setAdditionalParent(geomPtr->getEdgeAttributeMatrix()->getId(), aliasesPtr->getId()));
  REQUIRE(ds.setAdditionalParent(featureAmPtr->getId(), aliasesPtr->getId()));
  auto args = MakeFeatureCropArgs(true, true);
  args.insertOrAssign(CropEdgeGeometryFilter::k_EdgeFeatureIdsPath_Key, std::make_any<DataPath>(DataPath({"Aliases", "Edge Data", "FeatureIds"})));
  args.insertOrAssign(CropEdgeGeometryFilter::k_FeatureAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Aliases", "Edge Feature Data"})));
  CropEdgeGeometryFilter filter;
  auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE_NOTHROW(ds.getDataRefAs<AttributeMatrix>(DataPath({"Cropped", "Edge Feature Data"})));
  const auto& am = ds.getDataRefAs<AttributeMatrix>(DataPath({"Cropped", "Edge Feature Data"}));
  CHECK(am.getSize() == 0);
  CHECK(RequireTupleCount(am.getNumberOfTuples()) == 3);
  REQUIRE_NOTHROW(ds.getDataRefAs<Int32ArrayType>(DataPath({"Cropped", "Edge Data", "FeatureIds"})));
  const auto& ids = ds.getDataRefAs<Int32ArrayType>(DataPath({"Cropped", "Edge Data", "FeatureIds"}));
  REQUIRE(RequireTupleCount(ids.getNumberOfTuples()) == 2);
  CHECK(ids[0] == 1);
  CHECK(ids[1] == 2);
  unit_test::CheckArraysInheritTupleDims(ds);
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter: Clear ON validates source Feature Id range", "[SimplnxCore][CropEdgeGeometryFilter][ClearFeatureAM]")
{
  unit_test::LoadPlugins();
  auto ds = CreateFeatureCropFixture();
  const int32 invalidId = GENERATE(-1, 5);
  const usize sourceEdge = GENERATE(usize{0}, usize{2});
  REQUIRE_NOTHROW(ds.getDataRefAs<Int32ArrayType>(DataPath({"Edge", "Edge Data", "FeatureIds"})));
  ds.getDataRefAs<Int32ArrayType>(DataPath({"Edge", "Edge Data", "FeatureIds"}))[sourceEdge] = invalidId;
  CropEdgeGeometryFilter filter;
  auto result = filter.execute(ds, MakeFeatureCropArgs(true, true));
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().size() == 1);
  CHECK(result.result.errors().front().code == (invalidId < 0 ? -5355 : -5351));
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter: Clear ON keeps Feature Ids with duplicated clip vertices", "[SimplnxCore][CropEdgeGeometryFilter][ClearFeatureAM]")
{
  unit_test::LoadPlugins();
  auto ds = CreateFeatureCropFixture();
  auto* geomPtr = ds.getDataAs<EdgeGeom>(DataPath({"Edge"}));
  REQUIRE(geomPtr != nullptr);
  const std::array<float32, 15> coordinates = {0, 4, 6, -1, 0, 0, 3, 0, 0, 3, 1, 0, 0, 0, 0};
  const std::array<uint64, 8> connectivity = {0, 1, 0, 4, 2, 4, 3, 4};
  for(usize i = 0; i < coordinates.size(); ++i)
  {
    geomPtr->getVerticesRef()[i] = coordinates[i];
  }
  for(usize i = 0; i < connectivity.size(); ++i)
  {
    geomPtr->getEdgesRef()[i] = connectivity[i];
  }
  const bool renumber = GENERATE(false, true);
  CropEdgeGeometryFilter filter;
  auto result = filter.execute(ds, MakeFeatureCropArgs(true, renumber));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto* croppedPtr = ds.getDataAs<EdgeGeom>(DataPath({"Cropped"}));
  REQUIRE(croppedPtr != nullptr);
  CHECK(croppedPtr->getUnits() == IGeometry::LengthUnit::Millimeter);
  CHECK(croppedPtr->getNumberOfVertices() == 4);
  CHECK(croppedPtr->getNumberOfEdges() == 2);
  CHECK(croppedPtr->getVerticesRef()[6] == Approx(2.1F));
  CHECK(croppedPtr->getVerticesRef()[7] == Approx(0));
  CHECK(croppedPtr->getVerticesRef()[9] == Approx(2.1F));
  CHECK(croppedPtr->getVerticesRef()[10] == Approx(0.7F));
  REQUIRE_NOTHROW(ds.getDataRefAs<Int32ArrayType>(DataPath({"Cropped", "Edge Data", "FeatureIds"})));
  const auto& ids = ds.getDataRefAs<Int32ArrayType>(DataPath({"Cropped", "Edge Data", "FeatureIds"}));
  REQUIRE(RequireTupleCount(ids.getNumberOfTuples()) == 2);
  CHECK(ids[0] == (renumber ? 1 : 3));
  CHECK(ids[1] == (renumber ? 2 : 4));
  unit_test::CheckArraysInheritTupleDims(ds);
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter: Clear ON with Ignore Edge and Filter Error", "[SimplnxCore][CropEdgeGeometryFilter][ClearFeatureAM]")
{
  unit_test::LoadPlugins();
  auto ds = CreateFeatureCropFixture();
  CropEdgeGeometryFilter filter;
  // Edge 2 (x = 2 to 3, Feature 3) crosses x = 2.1. Edge 3 (x = 3 to 4, Feature 4) is inside.
  SECTION("Ignore Edge drops the crossing feature")
  {
    const bool renumber = GENERATE(false, true);
    CAPTURE(renumber);
    Arguments args = MakeFeatureCropArgs(true, renumber);
    args.insertOrAssign(CropEdgeGeometryFilter::k_BoundaryIntersectionBehavior_Key,
                        std::make_any<ChoicesParameter::ValueType>(to_underlying(CropEdgeGeometry::BoundaryIntersectionBehavior::IgnoreEdge)));
    auto result = filter.execute(ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    REQUIRE_NOTHROW(ds.getDataRefAs<AttributeMatrix>(DataPath({"Cropped", "Edge Feature Data"})));
    const auto& am = ds.getDataRefAs<AttributeMatrix>(DataPath({"Cropped", "Edge Feature Data"}));
    CHECK(am.getSize() == 0);
    CHECK(am.getShape().requireDimensions() == std::vector<usize>{renumber ? usize{2} : usize{5}});
    REQUIRE_NOTHROW(ds.getDataRefAs<Int32ArrayType>(DataPath({"Cropped", "Edge Data", "FeatureIds"})));
    const auto& ids = ds.getDataRefAs<Int32ArrayType>(DataPath({"Cropped", "Edge Data", "FeatureIds"}));
    REQUIRE(RequireTupleCount(ids.getNumberOfTuples()) == 1);
    CHECK(ids[0] == (renumber ? 1 : 4));
    unit_test::CheckArraysInheritTupleDims(ds);
  }
  SECTION("Filter Error fails before renumbering")
  {
    Arguments args = MakeFeatureCropArgs(true, true);
    args.insertOrAssign(CropEdgeGeometryFilter::k_BoundaryIntersectionBehavior_Key,
                        std::make_any<ChoicesParameter::ValueType>(to_underlying(CropEdgeGeometry::BoundaryIntersectionBehavior::FilterError)));
    auto result = filter.execute(ds, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
    REQUIRE(result.result.errors().size() == 1);
    CHECK(result.result.errors().front().code == to_underlying(CropEdgeGeometry::ErrorCodes::OutsideVertexError));
  }
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter: Feature AM nested alias regression", "[SimplnxCore][CropEdgeGeometryFilter][NestedFeatureAlias]")
{
  unit_test::LoadPlugins();
  const bool clear = GENERATE(true, false);
  const bool renumber = GENERATE(false, true);
  const bool selectNested = GENERATE(false, true);
  auto ds = CreateFeatureCropFixture();
  const DataPath sourcePath({"Edge"});
  const DataPath outputPath({"Cropped"});
  const auto featurePath = sourcePath.createChildPath("Edge Feature Data");
  const auto* featuresPtr = ds.getDataAs<AttributeMatrix>(featurePath);
  REQUIRE(featuresPtr != nullptr);
  const auto featureId = featuresPtr->getId();
  const auto shape = featuresPtr->getShape().requireDimensions();
  const auto countsPath = featurePath.createChildPath("NumElements");
  const auto& counts = ds.getDataRefAs<Int32ArrayType>(countsPath);
  std::vector<int32> originalCounts(counts.getSize());
  for(usize i = 0; i < originalCounts.size(); ++i)
  {
    originalCounts[i] = counts[i];
  }
  auto* nestedPtr = DataGroup::Create(ds, "Misc", ds.getData(sourcePath)->getId());
  REQUIRE(nestedPtr != nullptr);
  auto* keepPtr = unit_test::CreateTestDataArray<int32>(ds, "Keep", {1}, {1}, nestedPtr->getId());
  REQUIRE(keepPtr != nullptr);
  (*keepPtr)[0] = 123;
  REQUIRE(ds.setAdditionalParent(featureId, nestedPtr->getId()));
  auto* outsidePtr = DataGroup::Create(ds, "Outside");
  REQUIRE(outsidePtr != nullptr);
  REQUIRE(ds.setAdditionalParent(nestedPtr->getId(), outsidePtr->getId()));
  const auto parents = ds.getData(featurePath)->getParentIds();
  auto args = MakeFeatureCropArgs(clear, renumber);
  if(selectNested)
  {
    args.insertOrAssign(CropEdgeGeometryFilter::k_FeatureAttributeMatrixPath_Key, std::make_any<DataPath>(sourcePath.createChildPath("Misc").createChildPath("Edge Feature Data")));
  }
  CropEdgeGeometryFilter filter;
  auto preflight = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  bool foundNestedCopy = false;
  const auto nestedOutputPath = outputPath.createChildPath("Misc").createChildPath("Edge Feature Data");
  for(const auto& action : preflight.output_actions.value().actions)
  {
    const auto* copyPtr = dynamic_cast<const CopyDataObjectAction*>(action.get());
    if(copyPtr != nullptr && copyPtr->path() == sourcePath.createChildPath("Misc"))
    {
      foundNestedCopy = true;
      bool declaresFeature = false;
      for(const auto& created : copyPtr->getAllCreatedPaths())
      {
        if(created.rebase(nestedOutputPath, DataPath{}).has_value())
        {
          declaresFeature = true;
        }
      }
      CHECK(declaresFeature == !clear);
    }
  }
  REQUIRE(foundNestedCopy);
  auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto* outputFeaturesPtr = ds.getDataAs<AttributeMatrix>(outputPath.createChildPath("Edge Feature Data"));
  REQUIRE(outputFeaturesPtr != nullptr);
  CHECK(outputFeaturesPtr->getSize() == (clear ? 0 : 3));
  CHECK((ds.getData(nestedOutputPath) == nullptr) == clear);
  CHECK(ds.getDataRefAs<Int32ArrayType>(outputPath.createChildPath("Misc").createChildPath("Keep"))[0] == 123);
  CHECK(ds.getData(featurePath)->getId() == featureId);
  CHECK(ds.getData(featurePath)->getParentIds() == parents);
  CHECK(ds.getDataRefAs<AttributeMatrix>(featurePath).getShape().requireDimensions() == shape);
  CHECK(ds.getDataRefAs<AttributeMatrix>(featurePath).getSize() == 3);
  CHECK(ds.getData(DataPath({"Outside", "Misc", "Edge Feature Data"}))->getId() == featureId);
  for(usize i = 0; i < originalCounts.size(); ++i)
  {
    CHECK(ds.getDataRefAs<Int32ArrayType>(countsPath)[i] == originalCounts[i]);
    if(!clear)
    {
      CHECK(ds.getDataRefAs<Int32ArrayType>(nestedOutputPath.createChildPath("NumElements"))[i] == originalCounts[i]);
    }
  }
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter: Reject nonnumeric Feature Ids", "[SimplnxCore][CropEdgeGeometryFilter][ClearFeatureAM]")
{
  unit_test::LoadPlugins();
  const bool strings = GENERATE(true, false);
  auto ds = CreateFeatureCropFixture();
  const auto idsPath = DataPath({"Edge", "Edge Data", "FeatureIds"});
  const auto* originalPtr = ds.getDataAs<Int32ArrayType>(idsPath);
  REQUIRE(originalPtr != nullptr);
  const auto shape = originalPtr->getTupleShape().copyDimensions();
  const auto tuples = RequireTupleCount(originalPtr->getNumberOfTuples());
  const auto parentId = ds.getData(idsPath.getParent())->getId();
  REQUIRE(ds.removeData(idsPath));
  if(strings)
  {
    REQUIRE(StringArray::CreateWithValues(ds, idsPath.getTargetName(), shape, std::vector<std::string>(tuples), parentId) != nullptr);
  }
  else
  {
    REQUIRE(NeighborList<int32>::Create(ds, idsPath.getTargetName(), shape, parentId) != nullptr);
  }
  CropEdgeGeometryFilter filter;
  auto args = MakeFeatureCropArgs(true, true);
  REQUIRE_NOTHROW(filter.preflight(ds, args));
  auto result = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  CHECK(result.output_actions.errors()[0].code == filter_parameter::constants::k_ValidateArrayTypeError);
  CHECK(result.output_actions.errors()[0].message.find(idsPath.toString()) != std::string::npos);
  CHECK(result.output_actions.errors()[0].message.find("Select an array of one of these kinds: DataArray.") != std::string::npos);
}

TEST_CASE("SimplnxCore::CropEdgeGeometryFilter: Reject another geometry element Feature AM", "[SimplnxCore][CropEdgeGeometryFilter][ClearFeatureAM]")
{
  unit_test::LoadPlugins();
  auto ds = CreateFeatureCropFixture();
  const auto featurePath = DataPath({"Edge", "Edge Feature Data"});
  const auto* featuresPtr = ds.getDataAs<AttributeMatrix>(featurePath);
  REQUIRE(featuresPtr != nullptr);
  auto* otherPtr = VertexGeom::Create(ds, "OtherGeometry");
  REQUIRE(otherPtr != nullptr);
  auto* verticesPtr = unit_test::CreateTestDataArray<float32>(ds, "Vertices", {RequireTupleCount(featuresPtr->getNumberOfTuples())}, {3}, otherPtr->getId());
  REQUIRE(verticesPtr != nullptr);
  otherPtr->setVertices(*verticesPtr);
  REQUIRE(ds.setAdditionalParent(featuresPtr->getId(), otherPtr->getId()));
  otherPtr->setVertexAttributeMatrix(*featuresPtr);
  CropEdgeGeometryFilter filter;
  auto result = filter.preflight(ds, MakeFeatureCropArgs(true, false));
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  CHECK(result.output_actions.errors()[0].code == -67460);
  CHECK(result.output_actions.errors()[0].message.find(featurePath.toString()) != std::string::npos);
  CHECK(result.output_actions.errors()[0].message.find("OtherGeometry") != std::string::npos);
  CHECK(otherPtr->getVertexAttributeMatrix() == featuresPtr);
  CHECK(featuresPtr->getSize() > 0);
}

TEST_CASE("SimplnxCore::Mesh comparisons: crop retains known edge constraints", "[SimplnxCore][CropEdgeGeometryFilter]")
{
  auto data = CreateFeatureCropFixture();
  auto* meshPtr = data.getDataAs<EdgeGeom>(DataPath({"Edge"}));
  REQUIRE(meshPtr != nullptr);
  const DataPath path({"Edge", "Pending Edges"});
  const auto action = CreateArrayAction(DataType::uint64, TupleShapeType::ExecutionDependent(), {2}, path);
  const auto created = action.apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  meshPtr->setEdgeListId(data.getId(path));
  CropEdgeGeometryFilter filter;
  const auto enabled = MakeFeatureCropArgs(true, true);
  const auto preview = filter.preflight(data, enabled);
  SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
  auto* idsPtr = data.getDataAs<Int32ArrayType>(DataPath({"Edge", "Edge Data", "FeatureIds"}));
  REQUIRE(idsPtr != nullptr);
  const auto resized = idsPtr->resizeTuples({3});
  SIMPLNX_RESULT_REQUIRE_VALID(resized);
  const auto mismatch = filter.preflight(data, enabled);
  SIMPLNX_RESULT_REQUIRE_INVALID(mismatch.output_actions);
  REQUIRE(mismatch.output_actions.errors().size() == 1);
  CHECK(mismatch.output_actions.errors().front().code == -67414);
  const auto disabled = filter.preflight(data, MakeFeatureCropArgs(true, false));
  SIMPLNX_RESULT_REQUIRE_VALID(disabled.output_actions);
}

TEST_CASE("SimplnxCore::Mesh comparisons: crop needs both attribute matrices", "[SimplnxCore][CropEdgeGeometryFilter]")
{
  auto data = CreateFeatureCropFixture();
  auto* meshPtr = data.getDataAs<EdgeGeom>(DataPath({"Edge"}));
  REQUIRE(meshPtr != nullptr);
  const bool vertex = GENERATE(true, false);
  if(vertex)
  {
    meshPtr->setVertexDataId({});
  }
  else
  {
    meshPtr->setEdgeDataId({});
  }
  const auto preview = CropEdgeGeometryFilter{}.preflight(data, MakeFeatureCropArgs(false, false));
  SIMPLNX_RESULT_REQUIRE_INVALID(preview.output_actions);
  REQUIRE(preview.output_actions.errors().size() == 1);
  CHECK(preview.output_actions.errors().front().code == (vertex ? -67415 : -67416));
}

TEST_CASE("SimplnxCore::Mesh comparisons: crop resolves copied attributes before indexing", "[SimplnxCore][CropEdgeGeometryFilter]")
{
  auto data = CreateFeatureCropFixture();
  auto* idsPtr = data.getDataAs<Int32ArrayType>(DataPath({"Edge", "Edge Data", "FeatureIds"}));
  REQUIRE(idsPtr != nullptr);
  const auto pending = idsPtr->setDataStore(std::make_shared<unit_test::PendingDataStore<int32>>());
  SIMPLNX_RESULT_REQUIRE_VALID(pending);
  CropEdgeGeometryFilter filter;
  const auto args = MakeFeatureCropArgs(true, GENERATE(true, false));
  const auto preview = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
  const auto result = filter.execute(data, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().size() == 1);
  CHECK(result.result.errors().front().code == TupleShapeType::k_UnresolvedCount);
  CHECK(result.result.errors().front().message.find("FeatureIds") != std::string::npos);
}
