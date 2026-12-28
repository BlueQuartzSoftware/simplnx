#include "SimplnxCore/Filters/CropVertexGeometryFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <array>
#include <catch2/catch.hpp>
#include <filesystem>
#include <fstream>

using namespace nx::core;
namespace fs = std::filesystem;

namespace
{
constexpr uint64 k_TupleCount = 8;
constexpr StringLiteralType k_VertexAttributeMatrixName = "VertexData";
const DataPath k_VertexGeomPath{std::vector<std::string>{"VertexGeom"}};
const DataPath k_VertexDataPath = k_VertexGeomPath.createChildPath(k_VertexAttributeMatrixName);
const DataPath k_CroppedGeomPath{std::vector<std::string>{"Cropped VertexGeom"}};
const std::vector<DataPath> k_TargetDataArrays{k_VertexDataPath.createChildPath("DataArray")};

DataStructure CreateTestData()
{
  DataStructure dataStructure;
  auto* vertexGeomPtr = VertexGeom::Create(dataStructure, "VertexGeom");
  auto* vertexArrayPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Vertices", {k_TupleCount}, {3}, vertexGeomPtr->getId());
  vertexGeomPtr->setVertices(*vertexArrayPtr);

  auto* vertexAttributeMatrixPtr = AttributeMatrix::Create(dataStructure, k_VertexAttributeMatrixName, TupleShapeType({k_TupleCount}), vertexGeomPtr->getId());
  vertexGeomPtr->setVertexAttributeMatrix(*vertexAttributeMatrixPtr);

  auto* dataArrayPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, "DataArray", {k_TupleCount}, {1}, vertexAttributeMatrixPtr->getId());
  auto& dataStore = dataArrayPtr->getDataStoreRef();
  auto& vertices = vertexArrayPtr->getDataStoreRef();
  for(usize i = 0; i < k_TupleCount; ++i)
  {
    dataStore[i] = static_cast<int32>(i);
    vertices[i * 3 + 0] = static_cast<float32>(i);
    vertices[i * 3 + 1] = static_cast<float32>(i);
    vertices[i * 3 + 2] = static_cast<float32>(i);
  }

  return dataStructure;
}
} // namespace

TEST_CASE("SimplnxCore::CropVertexGeometryFilter(Instantiate)", "[SimplnxCore][CropVertexGeometryFilter]")
{
  unit_test::LoadPlugins();

  static const std::vector<float32> kMinPos{0, 0, 0};
  static const std::vector<float32> kMaxPos{5, 6, 7};

  CropVertexGeometryFilter filter;
  DataStructure dataStructure = CreateTestData();
  Arguments args;

  args.insert(CropVertexGeometryFilter::k_SelectedVertexGeometryPath_Key, std::make_any<DataPath>(k_VertexGeomPath));
  args.insert(CropVertexGeometryFilter::k_CreatedVertexGeometryPath_Key, std::make_any<DataPath>(k_CroppedGeomPath));
  args.insert(CropVertexGeometryFilter::k_VertexAttributeMatrixName_Key, std::make_any<std::string>(k_VertexAttributeMatrixName));
  args.insert(CropVertexGeometryFilter::k_MinPos_Key, std::make_any<std::vector<float32>>(kMinPos));
  args.insert(CropVertexGeometryFilter::k_MaxPos_Key, std::make_any<std::vector<float32>>(kMaxPos));
  args.insert(CropVertexGeometryFilter::k_TargetArrayPaths_Key, std::make_any<std::vector<DataPath>>(k_TargetDataArrays));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CropVertexGeometryFilter(Data)", "[SimplnxCore][CropVertexGeometryFilter]")
{
  unit_test::LoadPlugins();

  static const std::vector<float32> kMinPos{0, 0, 0};
  static const std::vector<float32> kMaxPos{5, 6, 7};

  CropVertexGeometryFilter filter;
  DataStructure dataStructure = CreateTestData();
  Arguments args;

  args.insert(CropVertexGeometryFilter::k_SelectedVertexGeometryPath_Key, std::make_any<DataPath>(k_VertexGeomPath));
  args.insert(CropVertexGeometryFilter::k_CreatedVertexGeometryPath_Key, std::make_any<DataPath>(k_CroppedGeomPath));
  args.insert(CropVertexGeometryFilter::k_VertexAttributeMatrixName_Key, std::make_any<std::string>(k_VertexAttributeMatrixName));
  args.insert(CropVertexGeometryFilter::k_MinPos_Key, std::make_any<std::vector<float32>>(kMinPos));
  args.insert(CropVertexGeometryFilter::k_MaxPos_Key, std::make_any<std::vector<float32>>(kMaxPos));
  args.insert(CropVertexGeometryFilter::k_TargetArrayPaths_Key, std::make_any<std::vector<DataPath>>(k_TargetDataArrays));

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  auto* croppedGeomPtr = dataStructure.getDataAs<VertexGeom>(k_CroppedGeomPath);
  REQUIRE(croppedGeomPtr != nullptr);

  auto* croppedVerticesPtr = croppedGeomPtr->getVertices();
  REQUIRE(croppedVerticesPtr != nullptr);

  auto* croppedDataPtr = dataStructure.getDataAs<Int32ArrayType>(k_CroppedGeomPath.createChildPath(k_VertexAttributeMatrixName).createChildPath("DataArray"));
  REQUIRE(croppedDataPtr != nullptr);

  REQUIRE(RequireTupleCount(croppedDataPtr->getNumberOfTuples()) == 6);
  REQUIRE(RequireTupleCount(croppedVerticesPtr->getNumberOfTuples()) == 6);

  auto& croppedDataStore = croppedDataPtr->getDataStoreRef();
  for(usize i = 0; i < 6; ++i)
  {
    REQUIRE(croppedDataStore[i] == i);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CropVertexGeometryFilter(PreserveComponentShapes)", "[SimplnxCore][CropVertexGeometryFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure;
  auto* vertexGeomPtr = VertexGeom::Create(dataStructure, "VertexGeom");
  REQUIRE(vertexGeomPtr != nullptr);
  vertexGeomPtr->setUnits(IGeometry::LengthUnit::Millimeter);
  auto* verticesPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Vertices", {3}, {3}, vertexGeomPtr->getId());
  REQUIRE(verticesPtr != nullptr);
  vertexGeomPtr->setVertices(*verticesPtr);
  auto* vertexDataPtr = AttributeMatrix::Create(dataStructure, k_VertexAttributeMatrixName, TupleShapeType({3}), vertexGeomPtr->getId());
  REQUIRE(vertexDataPtr != nullptr);
  vertexGeomPtr->setVertexAttributeMatrix(*vertexDataPtr);

  // In the box [0, 1]^3, vertex 0 is outside; vertices 1 and 2 are kept in that order.
  const std::array<float32, 9> coordinates = {-1, 0, 0, 0, 0, 0, 1, 1, 1};
  auto coordinatesWriteResult = verticesPtr->getDataStoreRef().copyFromBuffer(0, coordinates);
  SIMPLNX_RESULT_REQUIRE_VALID(coordinatesWriteResult);
  auto* matricesPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, "Matrices", {3}, {3, 3}, vertexDataPtr->getId());
  auto* vectorsPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Vectors", {3}, {2}, vertexDataPtr->getId());
  REQUIRE(matricesPtr != nullptr);
  REQUIRE(vectorsPtr != nullptr);
  const std::array<int32, 27> matrixValues = {-9, -8, -7, -6, -5, -4, -3, -2, -1, 11, 12, 13, 14, 15, 16, 17, 18, 19, 21, 22, 23, 24, 25, 26, 27, 28, 29};
  const std::array<float32, 6> vectorValues = {-2, -1, 10, 11, 20, 21};
  auto matricesWriteResult = matricesPtr->getDataStoreRef().copyFromBuffer(0, matrixValues);
  SIMPLNX_RESULT_REQUIRE_VALID(matricesWriteResult);
  auto vectorsWriteResult = vectorsPtr->getDataStoreRef().copyFromBuffer(0, vectorValues);
  SIMPLNX_RESULT_REQUIRE_VALID(vectorsWriteResult);

  CropVertexGeometryFilter filter;
  Arguments args;
  args.insert(CropVertexGeometryFilter::k_SelectedVertexGeometryPath_Key, std::make_any<DataPath>(k_VertexGeomPath));
  args.insert(CropVertexGeometryFilter::k_CreatedVertexGeometryPath_Key, std::make_any<DataPath>(k_CroppedGeomPath));
  args.insert(CropVertexGeometryFilter::k_VertexAttributeMatrixName_Key, std::make_any<std::string>(k_VertexAttributeMatrixName));
  args.insert(CropVertexGeometryFilter::k_MinPos_Key, std::make_any<std::vector<float32>>(std::vector<float32>{0, 0, 0}));
  args.insert(CropVertexGeometryFilter::k_MaxPos_Key, std::make_any<std::vector<float32>>(std::vector<float32>{1, 1, 1}));
  args.insert(CropVertexGeometryFilter::k_TargetArrayPaths_Key,
              std::make_any<std::vector<DataPath>>(std::vector<DataPath>{k_VertexDataPath.createChildPath("Matrices"), k_VertexDataPath.createChildPath("Vectors")}));

  const auto preview = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
  DataStructure snapshot = dataStructure;
  const auto applied = preview.output_actions.value().applyAll(snapshot, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto* outputPtr = snapshot.getDataAs<VertexGeom>(k_CroppedGeomPath);
  REQUIRE(outputPtr != nullptr);
  CHECK_FALSE(outputPtr->getVerticesRef().getNumberOfTuples().has_value());
  CHECK_FALSE(outputPtr->getVertexAttributeMatrixRef().getNumberOfTuples().has_value());

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  const auto croppedDataPath = k_CroppedGeomPath.createChildPath(k_VertexAttributeMatrixName);
  const auto* croppedMatricesPtr = dataStructure.getDataAs<Int32ArrayType>(croppedDataPath.createChildPath("Matrices"));
  const auto* croppedVectorsPtr = dataStructure.getDataAs<Float32ArrayType>(croppedDataPath.createChildPath("Vectors"));
  const auto* croppedGeomPtr = dataStructure.getDataAs<VertexGeom>(k_CroppedGeomPath);
  REQUIRE(croppedMatricesPtr != nullptr);
  REQUIRE(croppedVectorsPtr != nullptr);
  REQUIRE(croppedGeomPtr != nullptr);
  REQUIRE(croppedGeomPtr->getVertices() != nullptr);
  CHECK(croppedGeomPtr->getUnits() == IGeometry::LengthUnit::Millimeter);
  REQUIRE(RequireTupleCount(croppedMatricesPtr->getNumberOfTuples()) == 2);
  REQUIRE(RequireTupleCount(croppedVectorsPtr->getNumberOfTuples()) == 2);
  REQUIRE(croppedGeomPtr->getNumberOfVertices() == 2);
  CHECK(croppedMatricesPtr->getComponentShape() == ShapeType{3, 3});
  CHECK(croppedVectorsPtr->getComponentShape() == ShapeType{2});

  // Literal oracle: discard the first tuple and retain the two boundary vertices.
  const std::array<int32, 18> expectedMatrices = {11, 12, 13, 14, 15, 16, 17, 18, 19, 21, 22, 23, 24, 25, 26, 27, 28, 29};
  const std::array<float32, 4> expectedVectors = {10, 11, 20, 21};
  const std::array<float32, 6> expectedCoordinates = {0, 0, 0, 1, 1, 1};
  std::array<int32, 18> actualMatrices{};
  std::array<float32, 4> actualVectors{};
  std::array<float32, 6> actualCoordinates{};
  auto matricesReadResult = croppedMatricesPtr->getDataStoreRef().copyIntoBuffer(0, actualMatrices);
  SIMPLNX_RESULT_REQUIRE_VALID(matricesReadResult);
  auto vectorsReadResult = croppedVectorsPtr->getDataStoreRef().copyIntoBuffer(0, actualVectors);
  SIMPLNX_RESULT_REQUIRE_VALID(vectorsReadResult);
  auto coordinatesReadResult = croppedGeomPtr->getVertices()->getDataStoreRef().copyIntoBuffer(0, actualCoordinates);
  SIMPLNX_RESULT_REQUIRE_VALID(coordinatesReadResult);
  CHECK(actualMatrices == expectedMatrices);
  CHECK(actualVectors == expectedVectors);
  CHECK(actualCoordinates == expectedCoordinates);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CropVertexGeometryFilter: SIMPL Backwards Compatibility", "[SimplnxCore][CropVertexGeometryFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "CropVertexGeometryFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<CropVertexGeometryFilter>::uuid);
  CHECK(args.value<VectorFloat32ParameterType::ValueType>(CropVertexGeometryFilter::k_MinPos_Key) == std::vector<float32>{-3.5F, -2, 0.5F});
  CHECK(args.value<VectorFloat32ParameterType::ValueType>(CropVertexGeometryFilter::k_MaxPos_Key) == std::vector<float32>{1, 4.5F, 7});
  CHECK(args.value<DataPath>(CropVertexGeometryFilter::k_SelectedVertexGeometryPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<DataPath>(CropVertexGeometryFilter::k_CreatedVertexGeometryPath_Key) == DataPath({"CroppedVertices"}));
}
