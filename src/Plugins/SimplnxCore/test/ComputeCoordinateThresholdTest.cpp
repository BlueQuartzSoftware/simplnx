#include <catch2/catch.hpp>
#include <nonstd/span.hpp>

#include <array>

#include "SimplnxCore/Filters/Algorithms/ComputeCoordinateThreshold.hpp"
#include "SimplnxCore/Filters/ComputeCoordinateThresholdFilter.hpp"

#include "simplnx/DataStructure/Geometry/EdgeGeom.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/QuadGeom.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"

#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include "simplnx/Filter/Actions/CreateVertexGeometryAction.hpp"
#include <limits>

using namespace nx::core;

namespace
{
constexpr uint64 k_TupleCount = 8;

constexpr StringLiteralType k_GeomName = "TestGeom";
const DataPath k_GeomPath({k_GeomName});

constexpr StringLiteralType k_MaskName = "mask_array";
const DataPath k_MaskPath({k_MaskName});

void SphereExecuteFilter(DataStructure& dataStructure, bool shouldInvert, const VectorFloat32ParameterType::ValueType& sphereInfo)
{
  // Configure the filter arguments.
  ComputeCoordinateThresholdFilter filter;
  Arguments args;

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_ContainerShapeType_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(ComputeCoordinateThreshold::BoundsType::Sphere)));
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_SelectedGeometryPath_Key, std::make_any<DataPath>(k_GeomPath));
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_InvertContainer_Key, std::make_any<bool>(shouldInvert));

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_SphereInfo_Key, std::make_any<VectorFloat32ParameterType::ValueType>(sphereInfo));

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_CreatedMaskPath_Key, std::make_any<DataPath>(k_MaskPath));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
}

void RectangleExecuteFilter(DataStructure& dataStructure, bool shouldInvert, const VectorFloat32ParameterType::ValueType& minPoint, const VectorFloat32ParameterType::ValueType& maxPoint)
{
  // Configure the filter arguments.
  ComputeCoordinateThresholdFilter filter;
  Arguments args;

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_ContainerShapeType_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(ComputeCoordinateThreshold::BoundsType::Rectangle)));
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_SelectedGeometryPath_Key, std::make_any<DataPath>(k_GeomPath));
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_InvertContainer_Key, std::make_any<bool>(shouldInvert));

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_MinCoord_Key, std::make_any<VectorFloat32ParameterType::ValueType>(minPoint));
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_MaxCoord_Key, std::make_any<VectorFloat32ParameterType::ValueType>(maxPoint));

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_CreatedMaskPath_Key, std::make_any<DataPath>(k_MaskPath));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
}
} // namespace

TEST_CASE("SimplnxCore::ComputeCoordinateThresholdFilter: Rectangle Preflight Error - Triangle Geom", "[SimplnxCore][ComputeCoordinateThresholdFilter]")
{
  DataStructure dataStructure;

  auto* geomPtr = TriangleGeom::Create(dataStructure, k_GeomName);
  auto* vertexArrayPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Vertices", {6}, {3}, geomPtr->getId());
  geomPtr->setVertices(*vertexArrayPtr);

  auto* facesArrayPtr = IGeometry::MeshIndexArrayType::CreateWithStore<DataStore<IGeometry::MeshIndexType>>(dataStructure, "faces", {2}, {3}, geomPtr->getId());
  geomPtr->setFaceList(*facesArrayPtr);

  auto& vertices = vertexArrayPtr->getDataStoreRef();
  auto& faces = facesArrayPtr->getDataStoreRef();
  for(usize i = 0; i < 6; ++i)
  {
    faces[i] = i;
    vertices[(i * 3) + 0] = i;
    vertices[(i * 3) + 1] = i;
    vertices[(i * 3) + 2] = i;
  }

  VectorFloat32ParameterType::ValueType minCoord = {3.5f, 3.5f, 3.5f};
  VectorFloat32ParameterType::ValueType maxCoord = {-1.0f, -1.0f, -1.0f};

  // Configure the filter arguments.
  ComputeCoordinateThresholdFilter filter;
  Arguments args;

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_ContainerShapeType_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(ComputeCoordinateThreshold::BoundsType::Rectangle)));
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_SelectedGeometryPath_Key, std::make_any<DataPath>(k_GeomPath));

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_MinCoord_Key, std::make_any<VectorFloat32ParameterType::ValueType>(minCoord));
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_MaxCoord_Key, std::make_any<VectorFloat32ParameterType::ValueType>(maxCoord));

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_CreatedMaskPath_Key, std::make_any<DataPath>(k_MaskPath));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeCoordinateThresholdFilter: Sphere Preflight Error - Triangle Geom", "[SimplnxCore][ComputeCoordinateThresholdFilter]")
{
  DataStructure dataStructure;

  auto* geomPtr = TriangleGeom::Create(dataStructure, k_GeomName);
  auto* vertexArrayPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Vertices", {6}, {3}, geomPtr->getId());
  geomPtr->setVertices(*vertexArrayPtr);

  auto* facesArrayPtr = IGeometry::MeshIndexArrayType::CreateWithStore<DataStore<IGeometry::MeshIndexType>>(dataStructure, "faces", {2}, {3}, geomPtr->getId());
  geomPtr->setFaceList(*facesArrayPtr);

  auto& vertices = vertexArrayPtr->getDataStoreRef();
  auto& faces = facesArrayPtr->getDataStoreRef();
  for(usize i = 0; i < 6; ++i)
  {
    faces[i] = i;
    vertices[(i * 3) + 0] = i;
    vertices[(i * 3) + 1] = i;
    vertices[(i * 3) + 2] = i;
  }

  VectorFloat32ParameterType::ValueType sphereInfo = {1.0f, 1.0f, 1.0f, -1.75f};

  // Configure the filter arguments.
  ComputeCoordinateThresholdFilter filter;
  Arguments args;

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_ContainerShapeType_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(ComputeCoordinateThreshold::BoundsType::Sphere)));
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_SelectedGeometryPath_Key, std::make_any<DataPath>(k_GeomPath));

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_SphereInfo_Key, std::make_any<VectorFloat32ParameterType::ValueType>(sphereInfo));

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_CreatedMaskPath_Key, std::make_any<DataPath>(k_MaskPath));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeCoordinateThresholdFilter: Rectangle Preflight Bounds Error - Image Geom", "[SimplnxCore][ComputeCoordinateThresholdFilter]")
{
  DataStructure dataStructure;

  ImageGeom* imageGeomPtr = ImageGeom::Create(dataStructure, k_GeomName);
  constexpr size_t k_DimsIn[3] = {5, 5, 1};
  imageGeomPtr->setDimensions(k_DimsIn);
  REQUIRE(imageGeomPtr->setOrigin({0, 0, 0}).valid());
  REQUIRE(imageGeomPtr->setSpacing({1, 1, 1}).valid());

#if 0
      0, 0, 0, 0, 0,
      0, 1, 1, 1, 0,
      0, 1, 1, 1, 0,
      0, 1, 1, 1, 0,
      0, 0, 0, 0, 0;
#endif

  VectorFloat32ParameterType::ValueType minCoord = {5.5f, 5.5f, 1.5f};
  VectorFloat32ParameterType::ValueType maxCoord = {6.5f, 6.5f, 1.5f};

  // Configure the filter arguments.
  ComputeCoordinateThresholdFilter filter;
  Arguments args;

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_ContainerShapeType_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(ComputeCoordinateThreshold::BoundsType::Rectangle)));
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_SelectedGeometryPath_Key, std::make_any<DataPath>(k_GeomPath));

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_MinCoord_Key, std::make_any<VectorFloat32ParameterType::ValueType>(minCoord));
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_MaxCoord_Key, std::make_any<VectorFloat32ParameterType::ValueType>(maxCoord));

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_CreatedMaskPath_Key, std::make_any<DataPath>(k_MaskPath));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeCoordinateThresholdFilter: Sphere Preflight Bounds Error - Image Geom", "[SimplnxCore][ComputeCoordinateThresholdFilter]")
{
  DataStructure dataStructure;

  ImageGeom* imageGeomPtr = ImageGeom::Create(dataStructure, k_GeomName);
  constexpr size_t k_DimsIn[3] = {5, 5, 1};
  imageGeomPtr->setDimensions(k_DimsIn);
  REQUIRE(imageGeomPtr->setOrigin({0, 0, 0}).valid());
  REQUIRE(imageGeomPtr->setSpacing({1, 1, 1}).valid());

#if 0
      0, 0, 0, 0, 0,
      0, 0, 1, 0, 0,
      0, 1, 1, 1, 0,
      0, 0, 1, 0, 0,
      0, 0, 0, 0, 0;
#endif

  VectorFloat32ParameterType::ValueType sphereInfo = {5.5f, 5.5f, 1.5f, 0.5f};

  // Configure the filter arguments.
  ComputeCoordinateThresholdFilter filter;
  Arguments args;

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_ContainerShapeType_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(ComputeCoordinateThreshold::BoundsType::Sphere)));
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_SelectedGeometryPath_Key, std::make_any<DataPath>(k_GeomPath));

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_SphereInfo_Key, std::make_any<VectorFloat32ParameterType::ValueType>(sphereInfo));

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_CreatedMaskPath_Key, std::make_any<DataPath>(k_MaskPath));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeCoordinateThresholdFilter: Rectangle Runtime Warning - Triangle Geom", "[SimplnxCore][ComputeCoordinateThresholdFilter]")
{
  DataStructure dataStructure;

  auto* geomPtr = TriangleGeom::Create(dataStructure, k_GeomName);
  auto* vertexArrayPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Vertices", {6}, {3}, geomPtr->getId());
  geomPtr->setVertices(*vertexArrayPtr);

  auto* facesArrayPtr = IGeometry::MeshIndexArrayType::CreateWithStore<DataStore<IGeometry::MeshIndexType>>(dataStructure, "faces", {2}, {3}, geomPtr->getId());
  geomPtr->setFaceList(*facesArrayPtr);

  auto& vertices = vertexArrayPtr->getDataStoreRef();
  auto& faces = facesArrayPtr->getDataStoreRef();
  for(usize i = 0; i < 6; ++i)
  {
    faces[i] = i;
    vertices[(i * 3) + 0] = i;
    vertices[(i * 3) + 1] = i;
    vertices[(i * 3) + 2] = i;
  }

  VectorFloat32ParameterType::ValueType minCoord;
  VectorFloat32ParameterType::ValueType maxCoord;

  SECTION("Positive Case")
  {
    minCoord = {6.0f, 6.0f, 6.0f};
    maxCoord = {9.0f, 9.0f, 9.0f};
  }

  SECTION("Negative Case")
  {
    minCoord = {-2.0f, -2.0f, -2.0f};
    maxCoord = {-1.0f, -1.0f, -1.0f};
  }

  // Configure the filter arguments.
  ComputeCoordinateThresholdFilter filter;
  Arguments args;

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_ContainerShapeType_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(ComputeCoordinateThreshold::BoundsType::Rectangle)));
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_SelectedGeometryPath_Key, std::make_any<DataPath>(k_GeomPath));

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_MinCoord_Key, std::make_any<VectorFloat32ParameterType::ValueType>(minCoord));
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_MaxCoord_Key, std::make_any<VectorFloat32ParameterType::ValueType>(maxCoord));

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_CreatedMaskPath_Key, std::make_any<DataPath>(k_MaskPath));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  REQUIRE(!executeResult.result.warnings().empty());

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeCoordinateThresholdFilter: Sphere Runtime Warning - Triangle Geom", "[SimplnxCore][ComputeCoordinateThresholdFilter]")
{
  DataStructure dataStructure;

  auto* geomPtr = TriangleGeom::Create(dataStructure, k_GeomName);
  auto* vertexArrayPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Vertices", {6}, {3}, geomPtr->getId());
  geomPtr->setVertices(*vertexArrayPtr);

  auto* facesArrayPtr = IGeometry::MeshIndexArrayType::CreateWithStore<DataStore<IGeometry::MeshIndexType>>(dataStructure, "faces", {2}, {3}, geomPtr->getId());
  geomPtr->setFaceList(*facesArrayPtr);

  auto& vertices = vertexArrayPtr->getDataStoreRef();
  auto& faces = facesArrayPtr->getDataStoreRef();
  for(usize i = 0; i < 6; ++i)
  {
    faces[i] = i;
    vertices[(i * 3) + 0] = i;
    vertices[(i * 3) + 1] = i;
    vertices[(i * 3) + 2] = i;
  }

  VectorFloat32ParameterType::ValueType sphereInfo = {6.0f, 6.0f, 6.0f, 0.75f};

  // Configure the filter arguments.
  ComputeCoordinateThresholdFilter filter;
  Arguments args;

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_ContainerShapeType_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(ComputeCoordinateThreshold::BoundsType::Sphere)));
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_SelectedGeometryPath_Key, std::make_any<DataPath>(k_GeomPath));

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_SphereInfo_Key, std::make_any<VectorFloat32ParameterType::ValueType>(sphereInfo));

  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_CreatedMaskPath_Key, std::make_any<DataPath>(k_MaskPath));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  REQUIRE(!executeResult.result.warnings().empty());

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeCoordinateThresholdFilter: Image Geom Test - Rectangle", "[SimplnxCore][ComputeCoordinateThresholdFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  DataStructure dataStructure;

  ImageGeom* imageGeomPtr = ImageGeom::Create(dataStructure, k_GeomName);
  constexpr size_t k_DimsIn[3] = {5, 5, 1};
  imageGeomPtr->setDimensions(k_DimsIn);
  REQUIRE(imageGeomPtr->setOrigin({0, 0, 0}).valid());
  REQUIRE(imageGeomPtr->setSpacing({1, 1, 1}).valid());

#if 0
      0, 0, 0, 0, 0,
      0, 1, 1, 1, 0,
      0, 1, 1, 1, 0,
      0, 1, 1, 1, 0,
      0, 0, 0, 0, 0;
#endif

  VectorFloat32ParameterType::ValueType minCoord = {1.0f, 1.0f, 0.0f};
  VectorFloat32ParameterType::ValueType maxCoord = {4.0f, 4.0f, 1.0f};

  SECTION("Baseline")
  {
    scope.execute([&] { RectangleExecuteFilter(dataStructure, false, minCoord, maxCoord); });

    const auto& mask = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath);

    REQUIRE(mask[0] == 0);
    REQUIRE(mask[1] == 0);
    REQUIRE(mask[2] == 0);
    REQUIRE(mask[3] == 0);
    REQUIRE(mask[4] == 0);

    REQUIRE(mask[5] == 0);
    REQUIRE(mask[6] == 1);
    REQUIRE(mask[7] == 1);
    REQUIRE(mask[8] == 1);
    REQUIRE(mask[9] == 0);

    REQUIRE(mask[10] == 0);
    REQUIRE(mask[11] == 1);
    REQUIRE(mask[12] == 1);
    REQUIRE(mask[13] == 1);
    REQUIRE(mask[14] == 0);

    REQUIRE(mask[15] == 0);
    REQUIRE(mask[16] == 1);
    REQUIRE(mask[17] == 1);
    REQUIRE(mask[18] == 1);
    REQUIRE(mask[19] == 0);

    REQUIRE(mask[20] == 0);
    REQUIRE(mask[21] == 0);
    REQUIRE(mask[22] == 0);
    REQUIRE(mask[23] == 0);
    REQUIRE(mask[24] == 0);
  }

  SECTION("Inverted")
  {
    scope.execute([&] { RectangleExecuteFilter(dataStructure, true, minCoord, maxCoord); });

    const auto& mask = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath);

    REQUIRE(mask[0] == 1);
    REQUIRE(mask[1] == 1);
    REQUIRE(mask[2] == 1);
    REQUIRE(mask[3] == 1);
    REQUIRE(mask[4] == 1);

    REQUIRE(mask[5] == 1);
    REQUIRE(mask[6] == 0);
    REQUIRE(mask[7] == 0);
    REQUIRE(mask[8] == 0);
    REQUIRE(mask[9] == 1);

    REQUIRE(mask[10] == 1);
    REQUIRE(mask[11] == 0);
    REQUIRE(mask[12] == 0);
    REQUIRE(mask[13] == 0);
    REQUIRE(mask[14] == 1);

    REQUIRE(mask[15] == 1);
    REQUIRE(mask[16] == 0);
    REQUIRE(mask[17] == 0);
    REQUIRE(mask[18] == 0);
    REQUIRE(mask[19] == 1);

    REQUIRE(mask[20] == 1);
    REQUIRE(mask[21] == 1);
    REQUIRE(mask[22] == 1);
    REQUIRE(mask[23] == 1);
    REQUIRE(mask[24] == 1);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeCoordinateThresholdFilter: Image Geom Test - Sphere", "[SimplnxCore][ComputeCoordinateThresholdFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure;

  ImageGeom* imageGeomPtr = ImageGeom::Create(dataStructure, k_GeomName);
  constexpr size_t k_DimsIn[3] = {5, 5, 1};
  imageGeomPtr->setDimensions(k_DimsIn);
  REQUIRE(imageGeomPtr->setOrigin({0, 0, 0}).valid());
  REQUIRE(imageGeomPtr->setSpacing({1, 1, 1}).valid());

#if 0
      0, 0, 0, 0, 0,
      0, 0, 1, 0, 0,
      0, 1, 1, 1, 0,
      0, 0, 1, 0, 0,
      0, 0, 0, 0, 0;
#endif

  VectorFloat32ParameterType::ValueType sphereInfo = {2.5f, 2.5f, 0.5f, 1.66f};

  SECTION("Baseline")
  {
    scope.execute([&] { SphereExecuteFilter(dataStructure, false, sphereInfo); });

    const auto& mask = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath);

    REQUIRE(mask[0] == 0);
    REQUIRE(mask[1] == 0);
    REQUIRE(mask[2] == 0);
    REQUIRE(mask[3] == 0);
    REQUIRE(mask[4] == 0);

    REQUIRE(mask[5] == 0);
    REQUIRE(mask[6] == 0);
    REQUIRE(mask[7] == 1);
    REQUIRE(mask[8] == 0);
    REQUIRE(mask[9] == 0);

    REQUIRE(mask[10] == 0);
    REQUIRE(mask[11] == 1);
    REQUIRE(mask[12] == 1);
    REQUIRE(mask[13] == 1);
    REQUIRE(mask[14] == 0);

    REQUIRE(mask[15] == 0);
    REQUIRE(mask[16] == 0);
    REQUIRE(mask[17] == 1);
    REQUIRE(mask[18] == 0);
    REQUIRE(mask[19] == 0);

    REQUIRE(mask[20] == 0);
    REQUIRE(mask[21] == 0);
    REQUIRE(mask[22] == 0);
    REQUIRE(mask[23] == 0);
    REQUIRE(mask[24] == 0);
  }

  SECTION("Inverted")
  {
    scope.execute([&] { SphereExecuteFilter(dataStructure, true, sphereInfo); });

    const auto& mask = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath);

    REQUIRE(mask[0] == 1);
    REQUIRE(mask[1] == 1);
    REQUIRE(mask[2] == 1);
    REQUIRE(mask[3] == 1);
    REQUIRE(mask[4] == 1);

    REQUIRE(mask[5] == 1);
    REQUIRE(mask[6] == 1);
    REQUIRE(mask[7] == 0);
    REQUIRE(mask[8] == 1);
    REQUIRE(mask[9] == 1);

    REQUIRE(mask[10] == 1);
    REQUIRE(mask[11] == 0);
    REQUIRE(mask[12] == 0);
    REQUIRE(mask[13] == 0);
    REQUIRE(mask[14] == 1);

    REQUIRE(mask[15] == 1);
    REQUIRE(mask[16] == 1);
    REQUIRE(mask[17] == 0);
    REQUIRE(mask[18] == 1);
    REQUIRE(mask[19] == 1);

    REQUIRE(mask[20] == 1);
    REQUIRE(mask[21] == 1);
    REQUIRE(mask[22] == 1);
    REQUIRE(mask[23] == 1);
    REQUIRE(mask[24] == 1);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeCoordinateThresholdFilter: Image Geom Chunk Boundary", "[SimplnxCore][ComputeCoordinateThresholdFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure;

  ImageGeom* imageGeomPtr = ImageGeom::Create(dataStructure, k_GeomName);
  constexpr std::array<usize, 3> k_Dimensions = {257, 257, 1};
  imageGeomPtr->setDimensions(k_Dimensions);
  REQUIRE(imageGeomPtr->setOrigin({0, 0, 0}).valid());
  REQUIRE(imageGeomPtr->setSpacing({1, 1, 1}).valid());

  const VectorFloat32ParameterType::ValueType minCoord = {1.0f, 255.0f, 0.0f};
  const VectorFloat32ParameterType::ValueType maxCoord = {2.0f, 256.0f, 1.0f};
  scope.execute([&] { RectangleExecuteFilter(dataStructure, false, minCoord, maxCoord); });

  const UInt8ArrayType* maskPtr = nullptr;
  REQUIRE_NOTHROW(maskPtr = &dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath));
  constexpr usize k_FirstTupleAfterChunkBoundary = 65536;
  REQUIRE((*maskPtr)[k_FirstTupleAfterChunkBoundary - 1] == 0);
  REQUIRE((*maskPtr)[k_FirstTupleAfterChunkBoundary] == 1);
  REQUIRE((*maskPtr)[k_FirstTupleAfterChunkBoundary + 1] == 0);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeCoordinateThresholdFilter: Vertex Geom Test - Rectangle", "[SimplnxCore][ComputeCoordinateThresholdFilter]")
{
  DataStructure dataStructure;

  auto* vertexGeomPtr = VertexGeom::Create(dataStructure, k_GeomName);
  auto* vertexArrayPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Vertices", {k_TupleCount}, {3}, vertexGeomPtr->getId());
  vertexGeomPtr->setVertices(*vertexArrayPtr);

  auto& vertices = vertexArrayPtr->getDataStoreRef();
  for(usize i = 0; i < k_TupleCount; ++i)
  {
    vertices[i * 3 + 0] = i;
    vertices[i * 3 + 1] = i;
    vertices[i * 3 + 2] = i;
  }

  VectorFloat32ParameterType::ValueType minCoord = {3.0f, 3.0f, 3.0f};
  VectorFloat32ParameterType::ValueType maxCoord = {5.0f, 5.0f, 5.0f};

  SECTION("Baseline")
  {
    RectangleExecuteFilter(dataStructure, false, minCoord, maxCoord);

    const auto& mask = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath);

    REQUIRE(mask[0] == 0);
    REQUIRE(mask[1] == 0);
    REQUIRE(mask[2] == 0);
    REQUIRE(mask[3] == 1);
    REQUIRE(mask[4] == 1);
    REQUIRE(mask[5] == 1);
    REQUIRE(mask[6] == 0);
    REQUIRE(mask[7] == 0);
  }

  SECTION("Inverted")
  {
    RectangleExecuteFilter(dataStructure, true, minCoord, maxCoord);

    const auto& mask = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath);

    REQUIRE(mask[0] == 1);
    REQUIRE(mask[1] == 1);
    REQUIRE(mask[2] == 1);
    REQUIRE(mask[3] == 0);
    REQUIRE(mask[4] == 0);
    REQUIRE(mask[5] == 0);
    REQUIRE(mask[6] == 1);
    REQUIRE(mask[7] == 1);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeCoordinateThresholdFilter: Vertex Geom Test - Sphere", "[SimplnxCore][ComputeCoordinateThresholdFilter]")
{
  DataStructure dataStructure;

  auto* vertexGeomPtr = VertexGeom::Create(dataStructure, k_GeomName);
  auto* vertexArrayPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Vertices", {k_TupleCount}, {3}, vertexGeomPtr->getId());
  vertexGeomPtr->setVertices(*vertexArrayPtr);

  auto& vertices = vertexArrayPtr->getDataStoreRef();
  for(usize i = 0; i < k_TupleCount; ++i)
  {
    vertices[i * 3 + 0] = i;
    vertices[i * 3 + 1] = i;
    vertices[i * 3 + 2] = i;
  }

  VectorFloat32ParameterType::ValueType sphereInfo = {2.5f, 2.5f, 2.5f, 2.6f};

  SECTION("Baseline")
  {
    SphereExecuteFilter(dataStructure, false, sphereInfo);

    const auto& mask = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath);
    REQUIRE(mask[0] == 0);
    REQUIRE(mask[1] == 1);
    REQUIRE(mask[2] == 1);
    REQUIRE(mask[3] == 1);
    REQUIRE(mask[4] == 1);
    REQUIRE(mask[5] == 0);
    REQUIRE(mask[6] == 0);
    REQUIRE(mask[7] == 0);
  }

  SECTION("Inverted")
  {
    SphereExecuteFilter(dataStructure, true, sphereInfo);

    const auto& mask = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath);

    REQUIRE(mask[0] == 1);
    REQUIRE(mask[1] == 0);
    REQUIRE(mask[2] == 0);
    REQUIRE(mask[3] == 0);
    REQUIRE(mask[4] == 0);
    REQUIRE(mask[5] == 1);
    REQUIRE(mask[6] == 1);
    REQUIRE(mask[7] == 1);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeCoordinateThresholdFilter: Edge Geom Test - Rectangle", "[SimplnxCore][ComputeCoordinateThresholdFilter]")
{
  DataStructure dataStructure;

  auto* geomPtr = EdgeGeom::Create(dataStructure, k_GeomName);
  auto* vertexArrayPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Vertices", {k_TupleCount}, {3}, geomPtr->getId());
  geomPtr->setVertices(*vertexArrayPtr);

  auto* edgesArrayPtr = IGeometry::MeshIndexArrayType::CreateWithStore<DataStore<IGeometry::MeshIndexType>>(dataStructure, "edges", {k_TupleCount}, {2}, geomPtr->getId());
  geomPtr->setEdgeList(*edgesArrayPtr);

  auto& vertices = vertexArrayPtr->getDataStoreRef();
  auto& edges = edgesArrayPtr->getDataStoreRef();
  for(usize i = 0; i < k_TupleCount; ++i)
  {
    edges[(i * 2) + 0] = i;
    edges[(i * 2) + 1] = i + 1;
    vertices[(i * 3) + 0] = i;
    vertices[(i * 3) + 1] = i;
    vertices[(i * 3) + 2] = i;
  }
  edges[((k_TupleCount - 1) * 2) + 1] = 0;

  VectorFloat32ParameterType::ValueType minCoord = {3.0f, 3.0f, 3.0f};
  VectorFloat32ParameterType::ValueType maxCoord = {5.0f, 5.0f, 5.0f};

  SECTION("Baseline")
  {
    RectangleExecuteFilter(dataStructure, false, minCoord, maxCoord);

    const auto& mask = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath);

    REQUIRE(mask[0] == 0);
    REQUIRE(mask[1] == 0);
    REQUIRE(mask[2] == 0);
    REQUIRE(mask[3] == 1);
    REQUIRE(mask[4] == 1);
    REQUIRE(mask[5] == 0);
    REQUIRE(mask[6] == 0);
    REQUIRE(mask[7] == 0);
  }

  SECTION("Inverted")
  {
    RectangleExecuteFilter(dataStructure, true, minCoord, maxCoord);

    const auto& mask = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath);

    REQUIRE(mask[0] == 1);
    REQUIRE(mask[1] == 1);
    REQUIRE(mask[2] == 1);
    REQUIRE(mask[3] == 0);
    REQUIRE(mask[4] == 0);
    REQUIRE(mask[5] == 1);
    REQUIRE(mask[6] == 1);
    REQUIRE(mask[7] == 1);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeCoordinateThresholdFilter: Edge Geom Test - Sphere", "[SimplnxCore][ComputeCoordinateThresholdFilter]")
{
  DataStructure dataStructure;

  auto* geomPtr = EdgeGeom::Create(dataStructure, k_GeomName);
  auto* vertexArrayPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Vertices", {k_TupleCount}, {3}, geomPtr->getId());
  geomPtr->setVertices(*vertexArrayPtr);

  auto* edgesArrayPtr = IGeometry::MeshIndexArrayType::CreateWithStore<DataStore<IGeometry::MeshIndexType>>(dataStructure, "edges", {k_TupleCount}, {2}, geomPtr->getId());
  geomPtr->setEdgeList(*edgesArrayPtr);

  auto& vertices = vertexArrayPtr->getDataStoreRef();
  auto& edges = edgesArrayPtr->getDataStoreRef();
  for(usize i = 0; i < k_TupleCount; ++i)
  {
    edges[(i * 2) + 0] = i;
    edges[(i * 2) + 1] = i + 1;
    vertices[(i * 3) + 0] = i;
    vertices[(i * 3) + 1] = i;
    vertices[(i * 3) + 2] = i;
  }
  edges[((k_TupleCount - 1) * 2) + 1] = 0;

  VectorFloat32ParameterType::ValueType sphereInfo = {2.5f, 2.5f, 2.5f, 1.0f};

  SECTION("Baseline")
  {
    SphereExecuteFilter(dataStructure, false, sphereInfo);

    const auto& mask = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath);

    REQUIRE(mask[0] == 0);
    REQUIRE(mask[1] == 0);
    REQUIRE(mask[2] == 1);
    REQUIRE(mask[3] == 0);
    REQUIRE(mask[4] == 0);
    REQUIRE(mask[5] == 0);
    REQUIRE(mask[6] == 0);
    REQUIRE(mask[7] == 0);
  }

  SECTION("Inverted")
  {
    SphereExecuteFilter(dataStructure, true, sphereInfo);

    const auto& mask = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath);

    REQUIRE(mask[0] == 1);
    REQUIRE(mask[1] == 1);
    REQUIRE(mask[2] == 0);
    REQUIRE(mask[3] == 1);
    REQUIRE(mask[4] == 1);
    REQUIRE(mask[5] == 1);
    REQUIRE(mask[6] == 1);
    REQUIRE(mask[7] == 1);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeCoordinateThresholdFilter: Triangle Geom Test - Rectangle", "[SimplnxCore][ComputeCoordinateThresholdFilter]")
{
  DataStructure dataStructure;

  auto* geomPtr = TriangleGeom::Create(dataStructure, k_GeomName);
  auto* vertexArrayPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Vertices", {6}, {3}, geomPtr->getId());
  geomPtr->setVertices(*vertexArrayPtr);

  auto* facesArrayPtr = IGeometry::MeshIndexArrayType::CreateWithStore<DataStore<IGeometry::MeshIndexType>>(dataStructure, "faces", {2}, {3}, geomPtr->getId());
  geomPtr->setFaceList(*facesArrayPtr);

  auto& vertices = vertexArrayPtr->getDataStoreRef();
  auto& faces = facesArrayPtr->getDataStoreRef();
  for(usize i = 0; i < 6; ++i)
  {
    faces[i] = i;
    vertices[(i * 3) + 0] = i;
    vertices[(i * 3) + 1] = i;
    vertices[(i * 3) + 2] = i;
  }

  VectorFloat32ParameterType::ValueType minCoord = {-1.0f, -1.0f, -1.0f};
  VectorFloat32ParameterType::ValueType maxCoord = {3.5f, 3.5f, 3.5f};

  SECTION("Baseline")
  {
    RectangleExecuteFilter(dataStructure, false, minCoord, maxCoord);

    const auto& mask = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath);

    REQUIRE(mask[0] == 1);
    REQUIRE(mask[1] == 0);
  }

  SECTION("Inverted")
  {
    RectangleExecuteFilter(dataStructure, true, minCoord, maxCoord);

    const auto& mask = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath);

    REQUIRE(mask[0] == 0);
    REQUIRE(mask[1] == 1);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeCoordinateThresholdFilter: Triangle Geom Test - Sphere", "[SimplnxCore][ComputeCoordinateThresholdFilter]")
{
  DataStructure dataStructure;

  auto* geomPtr = TriangleGeom::Create(dataStructure, k_GeomName);
  auto* vertexArrayPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Vertices", {6}, {3}, geomPtr->getId());
  geomPtr->setVertices(*vertexArrayPtr);

  auto* facesArrayPtr = IGeometry::MeshIndexArrayType::CreateWithStore<DataStore<IGeometry::MeshIndexType>>(dataStructure, "faces", {2}, {3}, geomPtr->getId());
  geomPtr->setFaceList(*facesArrayPtr);

  auto& vertices = vertexArrayPtr->getDataStoreRef();
  auto& faces = facesArrayPtr->getDataStoreRef();
  for(usize i = 0; i < 6; ++i)
  {
    faces[i] = i;
    vertices[(i * 3) + 0] = i;
    vertices[(i * 3) + 1] = i;
    vertices[(i * 3) + 2] = i;
  }

  VectorFloat32ParameterType::ValueType sphereInfo = {1.0f, 1.0f, 1.0f, 1.75f};

  SECTION("Baseline")
  {
    SphereExecuteFilter(dataStructure, false, sphereInfo);

    const auto& mask = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath);

    REQUIRE(mask[0] == 1);
    REQUIRE(mask[1] == 0);
  }

  SECTION("Inverted")
  {
    SphereExecuteFilter(dataStructure, true, sphereInfo);

    const auto& mask = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath);

    REQUIRE(mask[0] == 0);
    REQUIRE(mask[1] == 1);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeCoordinateThresholdFilter: Quad Geom Test - Rectangle", "[SimplnxCore][ComputeCoordinateThresholdFilter]")
{
  DataStructure dataStructure;

  auto* geomPtr = QuadGeom::Create(dataStructure, k_GeomName);
  auto* vertexArrayPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Vertices", {k_TupleCount}, {3}, geomPtr->getId());
  geomPtr->setVertices(*vertexArrayPtr);

  auto* facesArrayPtr = IGeometry::MeshIndexArrayType::CreateWithStore<DataStore<IGeometry::MeshIndexType>>(dataStructure, "faces", {2}, {4}, geomPtr->getId());
  geomPtr->setFaceList(*facesArrayPtr);

  auto& vertices = vertexArrayPtr->getDataStoreRef();
  auto& faces = facesArrayPtr->getDataStoreRef();
  for(usize i = 0; i < k_TupleCount; ++i)
  {
    faces[i] = i;
    vertices[(i * 3) + 0] = i;
    vertices[(i * 3) + 1] = i;
    vertices[(i * 3) + 2] = i;
  }

  VectorFloat32ParameterType::ValueType minCoord = {0.0f, 0.0f, 0.0f};
  VectorFloat32ParameterType::ValueType maxCoord = {3.0f, 3.0f, 3.0f};

  SECTION("Baseline")
  {
    RectangleExecuteFilter(dataStructure, false, minCoord, maxCoord);

    const auto& mask = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath);

    REQUIRE(mask[0] == 1);
    REQUIRE(mask[1] == 0);
  }

  SECTION("Inverted")
  {
    RectangleExecuteFilter(dataStructure, true, minCoord, maxCoord);

    const auto& mask = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath);

    REQUIRE(mask[0] == 0);
    REQUIRE(mask[1] == 1);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeCoordinateThresholdFilter: Quad Geom Test - Sphere", "[SimplnxCore][ComputeCoordinateThresholdFilter]")
{
  DataStructure dataStructure;

  auto* geomPtr = QuadGeom::Create(dataStructure, k_GeomName);
  auto* vertexArrayPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Vertices", {k_TupleCount}, {3}, geomPtr->getId());
  geomPtr->setVertices(*vertexArrayPtr);

  auto* facesArrayPtr = IGeometry::MeshIndexArrayType::CreateWithStore<DataStore<IGeometry::MeshIndexType>>(dataStructure, "faces", {2}, {4}, geomPtr->getId());
  geomPtr->setFaceList(*facesArrayPtr);

  auto& vertices = vertexArrayPtr->getDataStoreRef();
  auto& faces = facesArrayPtr->getDataStoreRef();
  for(usize i = 0; i < k_TupleCount; ++i)
  {
    faces[i] = i;
    vertices[(i * 3) + 0] = i;
    vertices[(i * 3) + 1] = i;
    vertices[(i * 3) + 2] = i;
  }

  VectorFloat32ParameterType::ValueType sphereInfo = {5.5f, 5.5f, 5.5f, 2.6f};

  SECTION("Baseline")
  {
    SphereExecuteFilter(dataStructure, false, sphereInfo);

    const auto& mask = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath);

    REQUIRE(mask[0] == 0);
    REQUIRE(mask[1] == 1);
  }

  SECTION("Inverted")
  {
    SphereExecuteFilter(dataStructure, true, sphereInfo);

    const auto& mask = dataStructure.getDataRefAs<UInt8ArrayType>(k_MaskPath);

    REQUIRE(mask[0] == 1);
    REQUIRE(mask[1] == 0);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

namespace
{
void CreateSamplingVertices(DataStructure& ds)
{
  auto result = CreateVertexGeometryAction(DataPath({"Points"}), 2, "Vertex Data", "Vertices").apply(ds, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE_NOTHROW(ds.getDataRefAs<VertexGeom>(DataPath({"Points"})));
  auto& vertices = ds.getDataRefAs<VertexGeom>(DataPath({"Points"})).getVerticesRef();
  const std::array<float32, 6> coords = {0, 0, 0, 2, 0, 0};
  auto write = vertices.getDataStoreRef().copyFromBuffer(0, nonstd::span<const float32>(coords));
  SIMPLNX_RESULT_REQUIRE_VALID(write);
}
} // namespace

TEST_CASE("SimplnxCore::ComputeCoordinateThresholdFilter: Spatial parameter domains", "[SimplnxCore][ComputeCoordinateThresholdFilter][SpatialParameterDomains]")
{

  DataStructure ds;
  CreateSamplingVertices(ds);
  ComputeCoordinateThresholdFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_SelectedGeometryPath_Key, DataPath({"Points"}));
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_CreatedMaskPath_Key, DataPath({"Points", "Vertex Data", "Mask"}));
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_ContainerShapeType_Key, uint64{1});
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_InvertContainer_Key, false);
  const auto axis = GENERATE(0, 1, 2, 3);
  const auto value = GENERATE(std::numeric_limits<float32>::quiet_NaN(), std::numeric_limits<float32>::infinity(), -std::numeric_limits<float32>::infinity());
  CAPTURE(axis, value);
  std::vector<float32> sphere = {0, 0, 0, 1};
  sphere[axis] = value;
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_SphereInfo_Key, sphere);
  const int32 expectedCode = k_NumberNotFinite;
  const std::string parameter = "Sphere centroid and Radius (Physical Units)";

  auto result = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  CHECK(result.output_actions.errors()[0].code == expectedCode);
  CHECK(result.output_actions.errors()[0].message.find(parameter) != std::string::npos);

  CHECK(result.output_actions.errors()[0].message.find(fmt::format("{}", value)) != std::string::npos);
  CHECK(result.output_actions.errors()[0].message.find(axis == 3 ? "(Radius)" : fmt::format("({})", "XYZ"[axis])) != std::string::npos);
}

TEST_CASE("SimplnxCore::ComputeCoordinateThresholdFilter: Sphere and inactive controls", "[SimplnxCore][ComputeCoordinateThresholdFilter][SpatialSamplingControls]")
{

  DataStructure ds;
  CreateSamplingVertices(ds);
  ComputeCoordinateThresholdFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_SelectedGeometryPath_Key, DataPath({"Points"}));
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_CreatedMaskPath_Key, DataPath({"Points", "Vertex Data", "Mask"}));
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_ContainerShapeType_Key, uint64{1});
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_InvertContainer_Key, false);
  const auto row = GENERATE(0, 1, 2, 3, 4);
  CAPTURE(row);
  args.insertOrAssign(ComputeCoordinateThresholdFilter::k_SphereInfo_Key, std::vector<float32>{0, 0, 0, row == 0 ? 0.0F : row == 1 ? -1.0F : 1.0F});
  if(row == 2)
  {
    args.insertOrAssign(ComputeCoordinateThresholdFilter::k_SphereInfo_Key, std::vector<float32>{0, 0, 0});
  }
  if(row == 3)
  {
    args.insertOrAssign(ComputeCoordinateThresholdFilter::k_ContainerShapeType_Key, uint64{0});
    args.insertOrAssign(ComputeCoordinateThresholdFilter::k_SphereInfo_Key, std::vector<float32>{});
    args.insertOrAssign(ComputeCoordinateThresholdFilter::k_MinCoord_Key, std::vector<float32>{-1, -1, -1});
    args.insertOrAssign(ComputeCoordinateThresholdFilter::k_MaxCoord_Key, std::vector<float32>{1, 1, 1});
  }
  if(row < 3)
  {
    auto result = filter.preflight(ds, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    CHECK(result.output_actions.errors()[0].code == (row == 2 ? -1 : -24713));
    if(row == 2)
    {
      CHECK(filter.parameters().at(ComputeCoordinateThresholdFilter::k_SphereInfo_Key)->humanName() == "Sphere centroid and Radius (Physical Units)");
      CHECK(result.output_actions.errors()[0].message == "VectorParameter requires size 4. Received size 3.");
    }
  }
  else
  {
    auto result = filter.execute(ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    REQUIRE_NOTHROW(ds.getDataRefAs<UInt8ArrayType>(DataPath({"Points", "Vertex Data", "Mask"})));
    const auto& mask = ds.getDataRefAs<UInt8ArrayType>(DataPath({"Points", "Vertex Data", "Mask"}));
    CHECK(mask[0] == 1);
    CHECK(mask[1] == 0);
    unit_test::CheckArraysInheritTupleDims(ds);
  }
}
