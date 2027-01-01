#include "GeometryTestUtilities.hpp"

#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/EmptyDataStore.hpp"
#include "simplnx/DataStructure/Geometry/EdgeGeom.hpp"
#include "simplnx/DataStructure/Geometry/HexahedralGeom.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/QuadGeom.hpp"
#include "simplnx/DataStructure/Geometry/RectGridGeom.hpp"
#include "simplnx/DataStructure/Geometry/TetrahedralGeom.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateGeometry1DAction.hpp"
#include "simplnx/Filter/Actions/CreateGeometry2DAction.hpp"
#include "simplnx/Filter/Actions/CreateGeometry3DAction.hpp"
#include "simplnx/Filter/Actions/CreateImageGeometryAction.hpp"
#include "simplnx/Filter/Actions/CreateRectGridGeometryAction.hpp"
#include "simplnx/Filter/Actions/CreateVertexGeometryAction.hpp"
#include "simplnx/Filter/Actions/UpdateImageGeomAction.hpp"
#include "simplnx/Filter/Output.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/ArrayCreationUtilities.hpp"

#include <catch2/catch.hpp>

#include <array>
#include <limits>
#include <memory>
#include <string>
#include <type_traits>

using namespace nx::core;

namespace
{
/**
 * @brief Verifies common node geometry operations.
 * @param geom Geometry under test.
 */
void TestAbstractGeometry(IGeometry* geom)
{
  SECTION("length units")
  {
    const auto units = IGeometry::LengthUnit::Fathom;
    geom->setUnits(units);
    REQUIRE(geom->getUnits() == units);
  }
}

/**
 * @brief Checks that a created, an imported and a deep-copied geometry of type GeometryT all
 * report the given unit dimensionality, and that the type reports a spatial dimensionality of 3.
 * @tparam GeometryT Geometry type under test.
 * @param unitDimension Expected unit dimensionality.
 */
template <class GeometryT>
void CheckGeometryDimensions(uint32 unitDimension)
{
  static_assert(!requires(GeometryT& geometry, uint32 value) { geometry.setUnitDimensionality(value); });
  static_assert(!requires(GeometryT& geometry, uint32 value) { geometry.setSpatialDimensionality(value); });

  INFO(GeometryT::k_TypeName.view());
  const auto checkDimensions = [unitDimension](const IGeometry* geometryPtr) {
    REQUIRE(geometryPtr != nullptr);
    CHECK(geometryPtr->getUnitDimensionality() == unitDimension);
  };
  CHECK(GeometryT::GetSpatialDimensionality() == 3);

  DataStructure dataStructure;
  checkDimensions(GeometryT::Create(dataStructure, "Created"));
  auto* importedPtr = GeometryT::Import(dataStructure, "Imported", 100);
  checkDimensions(importedPtr);
  const auto copy = importedPtr->deepCopy(DataPath({"Copy"}), DataObject::CopyMode::Full);
  checkDimensions(dynamic_cast<const GeometryT*>(copy.get()));
}

TEST_CASE("Geometry dimensionality is fixed across creation, import and deepCopy", "[simplnx][IGeometry]")
{
  // The geometry type determines both dimensions, including on deep copies (#2078).
  CheckGeometryDimensions<VertexGeom>(0);
  CheckGeometryDimensions<EdgeGeom>(1);
  CheckGeometryDimensions<TriangleGeom>(2);
  CheckGeometryDimensions<QuadGeom>(2);
  CheckGeometryDimensions<TetrahedralGeom>(3);
  CheckGeometryDimensions<HexahedralGeom>(3);
  CheckGeometryDimensions<ImageGeom>(3);
  CheckGeometryDimensions<RectGridGeom>(3);
}

/**
 * @brief Verifies vertex and edge operations on a two-dimensional geometry.
 * @param geom Geometry under test.
 */
void TestGeom2D(INodeGeometry2D* geom)
{
  SECTION("abstract geometry 2D")
  {
    const usize vertId = 2;
    const Vec3<float32> coord = {0.5f, 0.0f, 2.0f};

    // Vertices
    {
      const auto* verticesPtr = CreateVertexList(geom);
      REQUIRE(verticesPtr != nullptr);
      geom->setVertices(*verticesPtr);
      REQUIRE(geom->getVertices() == verticesPtr);
      const usize numVertices = 10;
      REQUIRE(geom->resizeVertexList(numVertices).valid());
      REQUIRE(geom->getNumberOfVertices() == numVertices);

      geom->setVertexCoordinate(vertId, coord);
      REQUIRE(geom->getVertexCoordinate(vertId) == coord);
    }

    // edges
    {
      const auto* edgesPtr = CreateEdgeList(geom);
      geom->setEdgeList(*edgesPtr);
      REQUIRE(geom->getEdges() == edgesPtr);
      const usize numEdges = 5;
      REQUIRE(geom->resizeEdgeList(numEdges).valid());
      REQUIRE(geom->getNumberOfEdges() == numEdges);
      const usize edgeId = 3;
      std::array<usize, 2> verts = {vertId, vertId + 1};
      geom->setEdgePointIds(edgeId, verts);

      std::array<FloatVec3Type, 2> edgeVerts;
      std::array<usize, 2> vertsOut = {0, 0};
      geom->getEdgePointIds(edgeId, vertsOut);
      for(usize i = 0; i < 2; i++)
      {
        REQUIRE(verts[i] == vertsOut[i]);
      }
      geom->getEdgeCoordinates(edgeId, edgeVerts);
      REQUIRE(edgeVerts[0] == coord);
    }
  }
}

/**
 * @brief Verifies vertex, edge, and face operations on a three-dimensional geometry.
 * @param geom Geometry under test.
 */
void TestGeom3D(INodeGeometry3D* geom)
{
  SECTION("abstract geometry 3D")
  {
    const usize vertId = 2;
    const Vec3<float32> coord = {0.5f, 0.0f, 2.0f};

    // vertices
    {
      const auto* verticesPtr = CreateVertexList(geom);
      geom->setVertices(*verticesPtr);
      REQUIRE(geom->getVertices() == verticesPtr);
      const usize numVertices = 10;
      REQUIRE(geom->resizeVertexList(numVertices).valid());
      REQUIRE(geom->getNumberOfVertices() == numVertices);

      geom->setVertexCoordinate(vertId, coord);
      REQUIRE(geom->getVertexCoordinate(vertId) == coord);
    }
    // edges
    {
      const auto* edgesPtr = CreateEdgeList(geom);
      geom->setEdgeList(*edgesPtr);
      REQUIRE(geom->getEdges() == edgesPtr);
      const usize numEdges = 5;
      REQUIRE(geom->resizeEdgeList(numEdges).valid());
      REQUIRE(geom->getNumberOfEdges() == numEdges);
      const usize edgeId = 3;
      std::array<usize, 2> verts = {vertId, vertId + 1};
      geom->setEdgePointIds(edgeId, verts);
      usize vertsOut[2];
      geom->getEdgePointIds(edgeId, vertsOut);
      for(usize i = 0; i < 2; i++)
      {
        REQUIRE(verts[i] == vertsOut[i]);
      }
      std::array<FloatVec3Type, 2> edgeVerts;

      geom->getEdgeCoordinates(edgeId, edgeVerts);
      REQUIRE(edgeVerts[0] == coord);
    }
    // faces
    {
    }
  }
}

/**
 * @brief Verifies dimensions and cell counts on a grid geometry.
 * @param geom Geometry under test.
 */
void TestGeomGrid(IGridGeometry* geom)
{
  SECTION("abstract geometry grid")
  {
    const usize xDim = 10;
    const usize yDim = 150;
    const usize zDim = 50;
    const SizeVec3Type dims = {xDim, yDim, zDim};
    geom->setDimensions(dims);
    REQUIRE(geom->getDimensions() == dims);

    REQUIRE(geom->getNumXCells() == xDim);
    REQUIRE(geom->getNumYCells() == yDim);
    REQUIRE(geom->getNumZCells() == zDim);
  }
}

// Bounding-box tests cover negative, mixed-sign, and positive coordinates.
// These ranges verify that corner initialization handles every node geometry.
/**
 * @brief Requires a bounding box to match the expected minimum and maximum points.
 * @tparam T Specifies the coordinate type.
 * @param bbox Bounding box to inspect.
 * @param expectedMin Expected minimum point.
 * @param expectedMax Expected maximum point.
 */
template <typename T>
void CheckBoundingBox(const BoundingBox3DType<T>& bbox, const Vec3<T>& expectedMin, const Vec3<T>& expectedMax)
{
  REQUIRE(bbox.isValid());
  REQUIRE(bbox.getMinPoint()[0] == Approx(expectedMin[0]));
  REQUIRE(bbox.getMinPoint()[1] == Approx(expectedMin[1]));
  REQUIRE(bbox.getMinPoint()[2] == Approx(expectedMin[2]));
  REQUIRE(bbox.getMaxPoint()[0] == Approx(expectedMax[0]));
  REQUIRE(bbox.getMaxPoint()[1] == Approx(expectedMax[1]));
  REQUIRE(bbox.getMaxPoint()[2] == Approx(expectedMax[2]));
}

/**
 * @brief Tests bounding boxes for one node geometry type.
 * @tparam GeomType Specifies the geometry type.
 */
template <class GeomType>
void TestNodeGeometryBoundingBox()
{
  DataStructure dataStructure;
  auto* geomPtr = CreateGeom<GeomType>(dataStructure);

  const auto* verticesPtr = CreateVertexList(geomPtr);
  geomPtr->setVertices(*verticesPtr);

  // Negative coordinates require the upper corner to start below every input value.
  {
    REQUIRE(geomPtr->resizeVertexList(4).valid());
    geomPtr->setVertexCoordinate(0, FloatVec3Type{-3.0f, -4.0f, -5.0f});
    geomPtr->setVertexCoordinate(1, FloatVec3Type{-1.0f, -8.0f, -2.0f});
    geomPtr->setVertexCoordinate(2, FloatVec3Type{-6.0f, -2.0f, -9.0f});
    geomPtr->setVertexCoordinate(3, FloatVec3Type{-4.0f, -5.0f, -7.0f});
    CheckBoundingBox<float32>(geomPtr->getBoundingBox(), FloatVec3Type{-6.0f, -8.0f, -9.0f}, FloatVec3Type{-1.0f, -2.0f, -2.0f});
  }

  // Mixed-sign coordinates include zero on every axis.
  {
    REQUIRE(geomPtr->resizeVertexList(3).valid());
    geomPtr->setVertexCoordinate(0, FloatVec3Type{-2.0f, 3.0f, -4.0f});
    geomPtr->setVertexCoordinate(1, FloatVec3Type{5.0f, -6.0f, 1.0f});
    geomPtr->setVertexCoordinate(2, FloatVec3Type{0.0f, 0.0f, 0.0f});
    CheckBoundingBox<float32>(geomPtr->getBoundingBox(), FloatVec3Type{-2.0f, -6.0f, -4.0f}, FloatVec3Type{5.0f, 3.0f, 1.0f});
  }

  // Positive coordinates verify the common case remains correct.
  {
    REQUIRE(geomPtr->resizeVertexList(2).valid());
    geomPtr->setVertexCoordinate(0, FloatVec3Type{2.0f, 4.0f, 6.0f});
    geomPtr->setVertexCoordinate(1, FloatVec3Type{8.0f, 1.0f, 3.0f});
    CheckBoundingBox<float32>(geomPtr->getBoundingBox(), FloatVec3Type{2.0f, 1.0f, 3.0f}, FloatVec3Type{8.0f, 4.0f, 6.0f});
  }
}
} // namespace

// Geometry-specific cases verify each concrete geometry type.
TEST_CASE("EdgeGeomTest")
{
  DataStructure dataStructure;
  auto* geomPtr = CreateGeom<EdgeGeom>(dataStructure);

  TestAbstractGeometry(geomPtr);

  SECTION("type as string")
  {
    REQUIRE(geomPtr->getTypeName() == "EdgeGeom");
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("HexahedralGeomTest")
{
  DataStructure dataStructure;
  auto* geomPtr = CreateGeom<HexahedralGeom>(dataStructure);

  TestGeom3D(geomPtr);

  SECTION("type as string")
  {
    REQUIRE(geomPtr->getTypeName() == "HexahedralGeom");
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("ImageGeomTest")
{
  DataStructure dataStructure;
  auto* geomPtr = CreateGeom<ImageGeom>(dataStructure);

  TestGeomGrid(geomPtr);

  SECTION("type as string")
  {
    REQUIRE(geomPtr->getTypeName() == "ImageGeom");
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

// ImageGeom::findElementSizes rejects non-positive spacing and uses each spacing value.
// These cases verify the contract directly.
TEST_CASE("ImageGeom::findElementSizes 3D valid spacing")
{
  DataStructure dataStructure;
  auto* geomPtr = ImageGeom::Create(dataStructure, "Image");
  geomPtr->setDimensions(SizeVec3Type{2, 3, 4});
  REQUIRE(geomPtr->setSpacing(FloatVec3Type{2.0f, 3.0f, 5.0f}).valid());

  REQUIRE(geomPtr->findElementSizes(false).valid());
  const auto* voxelSizesPtr = geomPtr->getElementSizes();
  REQUIRE(voxelSizesPtr != nullptr);
  REQUIRE(RequireTupleCount(voxelSizesPtr->getNumberOfTuples()) == 2ULL * 3 * 4);
  // Every voxel has the same volume: spacing[0] * spacing[1] * spacing[2].
  REQUIRE((*voxelSizesPtr)[0] == Approx(2.0f * 3.0f * 5.0f));
  REQUIRE((*voxelSizesPtr)[RequireTupleCount(voxelSizesPtr->getNumberOfTuples()) - 1] == Approx(2.0f * 3.0f * 5.0f));
}

TEST_CASE("ImageGeom::findElementSizes 2D uses spacing product verbatim (paper example)", "[simplnx][ImageGeom]")
{
  // This mirrors the 'piece of paper' example in Geometry.rst: dims 17x22x1,
  // spacing {0.5, 0.5, 0.004}. The element size is the product of all three
  // spacings — the filter treats the empty-axis spacing as real thickness.
  DataStructure dataStructure;
  auto* geomPtr = ImageGeom::Create(dataStructure, "Paper");
  geomPtr->setDimensions(SizeVec3Type{17, 22, 1});
  CHECK(geomPtr->getDimensionality() == 2);
  CHECK(geomPtr->getUnitDimensionality() == 3);
  REQUIRE(geomPtr->setSpacing(FloatVec3Type{0.5f, 0.5f, 0.004f}).valid());

  REQUIRE(geomPtr->findElementSizes(false).valid());
  const auto* voxelSizesPtr = geomPtr->getElementSizes();
  REQUIRE(voxelSizesPtr != nullptr);
  REQUIRE((*voxelSizesPtr)[0] == Approx(0.5f * 0.5f * 0.004f));

  // Unit spacing explicitly represents a zero-thickness axis.
  REQUIRE(geomPtr->setSpacing(FloatVec3Type{0.5f, 0.5f, 1.0f}).valid());
  REQUIRE(geomPtr->findElementSizes(true).valid());
  const auto* voxelSizesFlatPtr = geomPtr->getElementSizes();
  REQUIRE((*voxelSizesFlatPtr)[0] == Approx(0.25f));
}

TEST_CASE("ImageGeom rejects invalid spacing atomically", "[simplnx][ImageGeom]")
{
  const usize axis = GENERATE(usize{0}, usize{1}, usize{2});
  const float32 value = GENERATE(std::numeric_limits<float32>::quiet_NaN(), std::numeric_limits<float32>::infinity(), -std::numeric_limits<float32>::infinity(), 0.0f, -2.0f);
  CAPTURE(axis, value);
  const std::array<std::string, 3> axes = {"X", "Y", "Z"};
  DataStructure dataStructure;
  auto* geomPtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(geomPtr != nullptr);
  CHECK(geomPtr->getSpacing() == FloatVec3Type{1.0f, 1.0f, 1.0f});
  const FloatVec3Type original{0.5f, 2.0f, 4.0f};
  const auto initialResult = geomPtr->setSpacing(original);
  SIMPLNX_RESULT_REQUIRE_VALID(initialResult);

  FloatVec3Type candidate{3.0f, 5.0f, 7.0f};
  candidate[axis] = value;
  const auto result = geomPtr->setSpacing(candidate[0], candidate[1], candidate[2]);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  CHECK(result.errors().front().code == ImageGeom::k_InvalidSpacing);
  CHECK(result.errors().front().message.find(axes[axis]) != std::string::npos);
  CHECK(result.errors().front().message.find(fmt::format("{}", value)) != std::string::npos);
  CHECK(geomPtr->getSpacing() == original);
}

TEST_CASE("ImageGeom rejects nonfinite origin atomically", "[simplnx][ImageGeom]")
{
  const usize axis = GENERATE(usize{0}, usize{1}, usize{2});
  const float32 value = GENERATE(std::numeric_limits<float32>::quiet_NaN(), std::numeric_limits<float32>::infinity(), -std::numeric_limits<float32>::infinity());
  CAPTURE(axis, value);
  const std::array<std::string, 3> axes = {"X", "Y", "Z"};
  DataStructure dataStructure;
  auto* geomPtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(geomPtr != nullptr);
  CHECK(geomPtr->getOrigin() == FloatVec3Type{0.0f, 0.0f, 0.0f});
  const FloatVec3Type original{-3.0f, 0.0f, 5.0f};
  const auto initialResult = geomPtr->setOrigin(original[0], original[1], original[2]);
  SIMPLNX_RESULT_REQUIRE_VALID(initialResult);

  FloatVec3Type candidate{1.0f, 2.0f, 3.0f};
  candidate[axis] = value;
  const auto result = geomPtr->setOrigin(candidate);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  CHECK(result.errors().front().code == ImageGeom::k_InvalidOrigin);
  CHECK(result.errors().front().message.find(axes[axis]) != std::string::npos);
  CHECK(result.errors().front().message.find(fmt::format("{}", value)) != std::string::npos);
  CHECK(geomPtr->getOrigin() == original);
}

TEST_CASE("Image geometry actions reject invalid metadata", "[simplnx][CreateImageGeometryAction][UpdateImageGeomAction]")
{
  const auto mode = GENERATE(IDataAction::Mode::Preflight, IDataAction::Mode::Execute);
  const bool badSpacing = GENERATE(false, true);
  const float32 infinity = std::numeric_limits<float32>::infinity();
  const FloatVec3Type origin{-2.0f, 5.0f, badSpacing ? 0.0f : infinity};
  const FloatVec3Type spacing{2.0f, 3.0f, badSpacing ? 0.0f : 4.0f};
  const auto expectedCode = badSpacing ? ImageGeom::k_InvalidSpacing : ImageGeom::k_InvalidOrigin;
  DataStructure dataStructure;
  const DataPath path({"Parent", "Image"});
  SECTION("create")
  {
    const CreateImageGeometryAction action(path, {2, 3, 4}, origin.toContainer<std::vector<float32>>(), spacing.toContainer<std::vector<float32>>(), "Cell Data", IGeometry::LengthUnit::Micrometer);
    const auto result = action.apply(dataStructure, mode);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    CHECK(result.errors().front().code == expectedCode);
    CHECK(result.errors().front().message.find(path.toString()) != std::string::npos);
    CHECK_FALSE(dataStructure.containsData(path));
  }
  SECTION("update")
  {
    REQUIRE(DataGroup::Create(dataStructure, "Parent") != nullptr);
    auto* geomPtr = ImageGeom::Create(dataStructure, "Image", dataStructure.getId(path.getParent()));
    REQUIRE(geomPtr != nullptr);
    const UpdateImageGeomAction action(origin, spacing, path);
    const auto result = action.apply(dataStructure, mode);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    CHECK(result.errors().front().code == expectedCode);
    CHECK(result.errors().front().message.find(path.toString()) != std::string::npos);
    CHECK(geomPtr->getSpacing() == FloatVec3Type{1.0f, 1.0f, 1.0f});
    CHECK(geomPtr->getOrigin() == FloatVec3Type{0.0f, 0.0f, 0.0f});
  }
}

TEST_CASE("ImageGeom::findElementSizes 1D image computes length correctly")
{
  // One-dimensional images require unit spacing on their empty axes.
  // Element size is the remaining-axis length scaled by the other spacings.
  DataStructure dataStructure;
  auto* geomPtr = ImageGeom::Create(dataStructure, "Line");
  geomPtr->setDimensions(SizeVec3Type{5, 1, 1});
  REQUIRE(geomPtr->setSpacing(FloatVec3Type{2.0f, 1.0f, 1.0f}).valid());

  REQUIRE(geomPtr->findElementSizes(false).valid());
  const auto* voxelSizesPtr = geomPtr->getElementSizes();
  REQUIRE(voxelSizesPtr != nullptr);
  REQUIRE(RequireTupleCount(voxelSizesPtr->getNumberOfTuples()) == 5);
  REQUIRE((*voxelSizesPtr)[0] == Approx(2.0f));
}

TEST_CASE("QuadGeomTest")
{
  DataStructure dataStructure;
  auto* geomPtr = CreateGeom<QuadGeom>(dataStructure);

  TestGeom2D(geomPtr);

  SECTION("type as string")
  {
    REQUIRE(geomPtr->getTypeName() == "QuadGeom");
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("CreateRectGridGeometryAction creates bounds in preflight and execute", "[simplnx][CreateRectGridGeometryAction]")
{
  const auto mode = GENERATE(IDataAction::Mode::Preflight, IDataAction::Mode::Execute);
  INFO("mode = " << (mode == IDataAction::Mode::Preflight ? "Preflight" : "Execute"));
  DataStructure dataStructure;
  const DataPath path({"RectGrid"});
  constexpr usize k_XTuples = 4;
  constexpr usize k_YTuples = 5;
  constexpr usize k_ZTuples = 6;
  const CreateRectGridGeometryAction action(path, k_XTuples, k_YTuples, k_ZTuples, "Cell Data", "X Bounds", "Y Bounds", "Z Bounds");

  const Result<> result = action.apply(dataStructure, mode);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  const auto* geomPtr = dataStructure.getDataAs<RectGridGeom>(path);
  REQUIRE(geomPtr != nullptr);
  REQUIRE(geomPtr->getDimensions() == SizeVec3Type{k_XTuples - 1, k_YTuples - 1, k_ZTuples - 1});

  const auto* xBoundsPtr = dataStructure.getDataAs<Float32ArrayType>(path.createChildPath("X Bounds"));
  const auto* yBoundsPtr = dataStructure.getDataAs<Float32ArrayType>(path.createChildPath("Y Bounds"));
  const auto* zBoundsPtr = dataStructure.getDataAs<Float32ArrayType>(path.createChildPath("Z Bounds"));
  REQUIRE(xBoundsPtr != nullptr);
  REQUIRE(yBoundsPtr != nullptr);
  REQUIRE(zBoundsPtr != nullptr);
  REQUIRE(RequireTupleCount(xBoundsPtr->getNumberOfTuples()) == k_XTuples);
  REQUIRE(RequireTupleCount(yBoundsPtr->getNumberOfTuples()) == k_YTuples);
  REQUIRE(RequireTupleCount(zBoundsPtr->getNumberOfTuples()) == k_ZTuples);
  REQUIRE(geomPtr->getXBounds() == xBoundsPtr);
  REQUIRE(geomPtr->getYBounds() == yBoundsPtr);
  REQUIRE(geomPtr->getZBounds() == zBoundsPtr);

  if(mode == IDataAction::Mode::Execute)
  {
    CHECK(xBoundsPtr->getValue(0) == 0.0f);
    CHECK(xBoundsPtr->getValue(k_XTuples - 1) == 3.0f);
    CHECK(yBoundsPtr->getValue(k_YTuples - 1) == 4.0f);
    CHECK(zBoundsPtr->getValue(k_ZTuples - 1) == 5.0f);
  }

  const auto* cellDataPtr = dataStructure.getDataAs<AttributeMatrix>(path.createChildPath("Cell Data"));
  REQUIRE(cellDataPtr != nullptr);
  REQUIRE(geomPtr->getCellData() == cellDataPtr);
  REQUIRE(cellDataPtr->getShape().requireDimensions() == ShapeType{k_ZTuples - 1, k_YTuples - 1, k_XTuples - 1});
}

TEST_CASE("CreateRectGridGeometryAction reports a bound array that cannot be created", "[simplnx][CreateRectGridGeometryAction]")
{
  const auto mode = GENERATE(IDataAction::Mode::Preflight, IDataAction::Mode::Execute);
  INFO("mode = " << (mode == IDataAction::Mode::Preflight ? "Preflight" : "Execute"));
  DataStructure dataStructure;
  const DataPath path({"RectGrid"});
  const CreateRectGridGeometryAction action(path, 4, 5, 6, "Cell Data", "Cell Data", "Y Bounds", "Z Bounds");

  const Result<> result = action.apply(dataStructure, mode);
  REQUIRE(result.invalid());
  REQUIRE_FALSE(result.errors().empty());
  REQUIRE(dataStructure.getDataAs<Float32ArrayType>(path.createChildPath("Cell Data")) == nullptr);
}

TEST_CASE("CreateRectGridGeometryAction rejects a count below two", "[simplnx][CreateRectGridGeometryAction]")
{
  const auto mode = GENERATE(IDataAction::Mode::Preflight, IDataAction::Mode::Execute);
  DataStructure dataStructure;
  const DataPath path({"RectGrid"});
  const CreateRectGridGeometryAction action(path, 3, 1, 3, "Cell Data", "X Bounds", "Y Bounds", "Z Bounds");
  const auto result = action.apply(dataStructure, mode);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  CHECK(result.errors().front().code == -5914);
  CHECK(result.errors().front().message.find("Y bounds") != std::string::npos);
  CHECK_FALSE(dataStructure.containsData(path));
}

TEST_CASE("RectGridGeomTest")
{
  DataStructure dataStructure;
  auto* geomPtr = CreateGeom<RectGridGeom>(dataStructure);

  TestGeomGrid(geomPtr);

  SECTION("type as string")
  {
    REQUIRE(geomPtr->getTypeName() == "RectGridGeom");
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("TetrahedralGeomTest")
{
  DataStructure dataStructure;
  auto* geomPtr = CreateGeom<TetrahedralGeom>(dataStructure);

  TestGeom3D(geomPtr);

  SECTION("type as string")
  {
    REQUIRE(geomPtr->getTypeName() == "TetrahedralGeom");
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("TriangleGeomTest")
{
  DataStructure dataStructure;
  auto* geomPtr = CreateGeom<TriangleGeom>(dataStructure);

  TestGeom2D(geomPtr);

  SECTION("type as string")
  {
    REQUIRE(geomPtr->getTypeName() == "TriangleGeom");
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("VertexGeomTest")
{
  DataStructure dataStructure;
  auto* geomPtr = CreateGeom<VertexGeom>(dataStructure);

  TestAbstractGeometry(geomPtr);

  SECTION("type as string")
  {
    REQUIRE(geomPtr->getTypeName() == "VertexGeom");
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("CreateVertexGeometryAction: units and cloning", "[simplnx][CreateVertexGeometryAction]")
{
  const auto handling = GENERATE(ArrayHandlingType::Create, ArrayHandlingType::Copy, ArrayHandlingType::Move, ArrayHandlingType::Reference);
  const auto units = GENERATE(IGeometry::LengthUnit::Meter, IGeometry::LengthUnit::Unspecified, IGeometry::LengthUnit::Millimeter);
  const auto mode = GENERATE(IDataAction::Mode::Preflight, IDataAction::Mode::Execute);
  const bool shouldCloneAction = GENERATE(false, true);
  CAPTURE(handling, units, mode, shouldCloneAction);

  DataStructure dataStructure;
  const DataPath kGeometryPath({"Vertices"});
  const std::string kInputGroupName = "Input";
  const std::string kCoordinatesName = "Coordinates";
  const std::string kVertexDataName = "Vertex Data";
  constexpr usize k_NumVertices = 2;
  constexpr usize k_NumComponents = 3;
  const DataPath kInputPath({kInputGroupName, kCoordinatesName});
  if(handling != ArrayHandlingType::Create)
  {
    REQUIRE(DataGroup::Create(dataStructure, kInputGroupName) != nullptr);
    const auto result = array_creation_utilities::CreateArray<float32>(dataStructure, {k_NumVertices}, {k_NumComponents}, kInputPath, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }

  std::unique_ptr<CreateVertexGeometryAction> actionPtr;
  if(handling == ArrayHandlingType::Create)
  {
    if(units == IGeometry::LengthUnit::Meter)
    {
      actionPtr = std::make_unique<CreateVertexGeometryAction>(kGeometryPath, k_NumVertices, kVertexDataName, kCoordinatesName);
    }
    else
    {
      actionPtr = std::make_unique<CreateVertexGeometryAction>(kGeometryPath, k_NumVertices, kVertexDataName, kCoordinatesName, units);
    }
  }
  else
  {
    if(units == IGeometry::LengthUnit::Meter)
    {
      actionPtr = std::make_unique<CreateVertexGeometryAction>(kGeometryPath, kInputPath, kVertexDataName, handling);
    }
    else
    {
      actionPtr = std::make_unique<CreateVertexGeometryAction>(kGeometryPath, kInputPath, kVertexDataName, handling, units);
    }
  }
  CHECK(actionPtr->units() == units);
  IDataAction::UniquePointerType clonedActionPtr;
  if(shouldCloneAction)
  {
    clonedActionPtr = actionPtr->clone();
    REQUIRE(clonedActionPtr != nullptr);
    const auto* vertexActionPtr = dynamic_cast<const CreateVertexGeometryAction*>(clonedActionPtr.get());
    REQUIRE(vertexActionPtr != nullptr);
    CHECK(vertexActionPtr->units() == units);
  }
  const auto result = shouldCloneAction ? clonedActionPtr->apply(dataStructure, mode) : actionPtr->apply(dataStructure, mode);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  const auto* vertexGeomPtr = dataStructure.getDataAs<VertexGeom>(kGeometryPath);
  REQUIRE(vertexGeomPtr != nullptr);
  CHECK(vertexGeomPtr->getUnits() == units);
  CHECK(vertexGeomPtr->getNumberOfVertices() == k_NumVertices);
  if(handling == ArrayHandlingType::Copy)
  {
    CHECK(vertexGeomPtr->getVerticesRef().getStoreType() == (mode == IDataAction::Mode::Preflight ? IDataStore::StoreType::Empty : IDataStore::StoreType::InMemory));
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEMPLATE_TEST_CASE("Mesh geometry actions preserve length units through cloning", "[simplnx][GeometryActionUnits]", CreateEdgeGeometryActionType, CreateTriangleGeometryActionType,
                   CreateTetrahedralGeometryActionType)
{
  const auto mode = GENERATE(IDataAction::Mode::Preflight, IDataAction::Mode::Execute);
  const bool useClone = GENERATE(false, true);
  CAPTURE(mode, useClone);

  DataStructure dataStructure;
  const DataPath meshPath({"Mesh"});
  const DataPath referencedPath({"Referenced"});
  const TestType createAction(meshPath, 1, 4, "Vertex Data", "Element Data", "Vertices", "Elements", IGeometry::LengthUnit::Millimeter);
  const TestType referenceAction(referencedPath, meshPath.createChildPath("Vertices"), meshPath.createChildPath("Elements"), "Vertex Data", "Element Data", ArrayHandlingType::Reference,
                                 IGeometry::LengthUnit::Micrometer);

  const auto createResult = useClone ? createAction.clone()->apply(dataStructure, mode) : createAction.apply(dataStructure, mode);
  SIMPLNX_RESULT_REQUIRE_VALID(createResult);
  const auto referenceResult = useClone ? referenceAction.clone()->apply(dataStructure, mode) : referenceAction.apply(dataStructure, mode);
  SIMPLNX_RESULT_REQUIRE_VALID(referenceResult);

  const auto* meshPtr = dataStructure.getDataAs<IGeometry>(meshPath);
  const auto* referencedPtr = dataStructure.getDataAs<IGeometry>(referencedPath);
  REQUIRE(meshPtr != nullptr);
  REQUIRE(referencedPtr != nullptr);
  CHECK(meshPtr->getUnits() == IGeometry::LengthUnit::Millimeter);
  CHECK(referencedPtr->getUnits() == IGeometry::LengthUnit::Micrometer);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEMPLATE_TEST_CASE("Mesh geometry copy actions use placeholders only in preflight", "[simplnx][GeometryActionCopy]", CreateEdgeGeometryActionType, CreateTriangleGeometryActionType,
                   CreateTetrahedralGeometryActionType)
{
  const auto mode = GENERATE(IDataAction::Mode::Preflight, IDataAction::Mode::Execute);
  DataStructure dataStructure;
  const DataPath source({"Source"});
  const DataPath copy({"Copy"});
  const TestType create(source, 1, 4, "Vertex Data", "Element Data", "Vertices", "Elements", IGeometry::LengthUnit::Millimeter);
  auto created = create.apply(dataStructure, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  const TestType action(copy, source.createChildPath("Vertices"), source.createChildPath("Elements"), "Vertex Data", "Element Data", ArrayHandlingType::Copy, IGeometry::LengthUnit::Millimeter);
  auto result = action.apply(dataStructure, mode);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  for(const auto* namePtr : {"Vertices", "Elements"})
  {
    CAPTURE(namePtr);
    const auto& original = dataStructure.getDataRefAs<IDataArray>(source.createChildPath(namePtr));
    const auto& copied = dataStructure.getDataRefAs<IDataArray>(copy.createChildPath(namePtr));
    CHECK(copied.getTupleShape().copyDimensions() == original.getTupleShape().copyDimensions());
    CHECK(copied.getComponentShape() == original.getComponentShape());
    CHECK(copied.getStoreType() == (mode == IDataAction::Mode::Preflight ? IDataStore::StoreType::Empty : original.getStoreType()));
  }
}

TEST_CASE("simplnx::Geometry length unit choice indices", "[simplnx][IGeometry]")
{
  using UnitType = IGeometry::LengthUnit;
  const auto& names = IGeometry::GetAllLengthUnitStrings();
  REQUIRE(names.size() == 29);
  CHECK(IGeometry::GetLengthUnitFromChoiceIndex(7) == UnitType::Millimeter);
  CHECK(IGeometry::GetLengthUnitFromChoiceIndex(27) == UnitType::Unspecified);
  CHECK(IGeometry::GetLengthUnitFromChoiceIndex(28) == UnitType::Unknown);
  CHECK(IGeometry::GetLengthUnitFromChoiceIndex(names.size()) == UnitType::Unknown);
  for(usize i = 0; i < names.size(); ++i)
  {
    CAPTURE(i);
    CHECK(names[i] == IGeometry::LengthUnitToString(IGeometry::GetLengthUnitFromChoiceIndex(i)));
  }
}

TEST_CASE("CreateImageGeometryAction: units and cloning", "[simplnx][CreateImageGeometryAction]")
{
  using ActionType = CreateImageGeometryAction;
  static_assert(!std::is_constructible_v<ActionType, DataPath, ActionType::DimensionType, ActionType::OriginType, ActionType::SpacingType, std::string>);
  static_assert(std::is_constructible_v<ActionType, DataPath, ActionType::DimensionType, ActionType::OriginType, ActionType::SpacingType, std::string, IGeometry::LengthUnit>);

  const auto units = GENERATE(IGeometry::LengthUnit::Unspecified, IGeometry::LengthUnit::Millimeter, IGeometry::LengthUnit::Micrometer);
  const auto mode = GENERATE(IDataAction::Mode::Preflight, IDataAction::Mode::Execute);
  CAPTURE(units, mode);

  const DataPath kGeometryPath({"Image"});
  const CreateImageGeometryAction::DimensionType kDimensions = {2, 3, 4};
  const CreateImageGeometryAction::OriginType kOrigin = {0.0F, 0.0F, 0.0F};
  const CreateImageGeometryAction::SpacingType kSpacing = {1.0F, 1.0F, 1.0F};
  const std::string kCellDataName = "Cell Data";

  const CreateImageGeometryAction action(kGeometryPath, kDimensions, kOrigin, kSpacing, kCellDataName, units);
  CHECK(action.units() == units);

  const auto clonedActionPtr = action.clone();
  REQUIRE(clonedActionPtr != nullptr);
  const auto* imageActionPtr = dynamic_cast<const CreateImageGeometryAction*>(clonedActionPtr.get());
  REQUIRE(imageActionPtr != nullptr);
  CHECK(imageActionPtr->units() == units);

  DataStructure dataStructure;
  const auto result = clonedActionPtr->apply(dataStructure, mode);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  const auto* imageGeomPtr = dataStructure.getDataAs<ImageGeom>(kGeometryPath);
  REQUIRE(imageGeomPtr != nullptr);
  CHECK(imageGeomPtr->getUnits() == units);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("CreateVertexGeometryAction: existing DataArray at the geometry path", "[simplnx][CreateVertexGeometryAction]")
{
  const auto mode = GENERATE(IDataAction::Mode::Preflight, IDataAction::Mode::Execute);
  CAPTURE(mode);

  DataStructure dataStructure;
  const DataPath kGeometryPath({"Vertices"});
  const auto createResult = array_creation_utilities::CreateArray<float32>(dataStructure, {2}, {3}, kGeometryPath, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(createResult);
  const auto existingId = dataStructure.getId(kGeometryPath);
  REQUIRE(existingId.has_value());

  // VertexGeom::Create fails because a DataArray already uses the name. The action must return an error, not use the missing geometry.
  const CreateVertexGeometryAction action(kGeometryPath, 2, "Vertex Data", "Coordinates", IGeometry::LengthUnit::Unspecified);
  const auto result = action.apply(dataStructure, mode);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == 1);
  CHECK(result.errors().front().code == -6108);
  CHECK(result.errors().front().message.find(kGeometryPath.toString()) != std::string::npos);
  CHECK(dataStructure.getDataAs<Float32ArrayType>(kGeometryPath) != nullptr);
  CHECK(dataStructure.getId(kGeometryPath) == existingId);
}

TEST_CASE("simplnx::INodeGeometry0D: Plane detection", "[simplnx][INodeGeometry0D]")
{
  DataStructure ds;
  const DataPath path({"Points"});
  std::vector<float32> x;
  bool expected = false;
  constexpr auto k_Nan = std::numeric_limits<float32>::quiet_NaN();
  SECTION("Empty vertices")
  {
  }
  SECTION("Equal finite coordinates")
  {
    x = {3, 3};
    expected = true;
  }
  SECTION("Unequal finite coordinates")
  {
    x = {3, 4};
  }
  SECTION("Finite and NaN coordinates")
  {
    const bool nanFirst = GENERATE(false, true);
    x = nanFirst ? std::vector<float32>{k_Nan, 3} : std::vector<float32>{3, k_Nan};
  }
  SECTION("All NaN coordinates")
  {
    x = {k_Nan, k_Nan};
    expected = true;
  }
  const auto action = CreateVertexGeometryAction(path, x.size(), "Vertex Data", "Vertices").apply(ds, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(action);
  REQUIRE_NOTHROW(ds.getDataRefAs<VertexGeom>(path));
  auto& geom = ds.getDataRefAs<VertexGeom>(path);
  for(usize i = 0; i < x.size(); ++i)
  {
    geom.setVertexCoordinate(i, {x[i], 0, 0});
  }
  const auto result = geom.isYZPlane();
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  CHECK(result.value() == expected);
}

// Each node geometry inherits the same bounding-box implementation.
// The cases verify it for every concrete type and coordinate range.
TEST_CASE("Node geometry getBoundingBox handles negative coordinates")
{
  SECTION("VertexGeom")
  {
    TestNodeGeometryBoundingBox<VertexGeom>();
  }
  SECTION("EdgeGeom")
  {
    TestNodeGeometryBoundingBox<EdgeGeom>();
  }
  SECTION("TriangleGeom")
  {
    TestNodeGeometryBoundingBox<TriangleGeom>();
  }
  SECTION("QuadGeom")
  {
    TestNodeGeometryBoundingBox<QuadGeom>();
  }
  SECTION("TetrahedralGeom")
  {
    TestNodeGeometryBoundingBox<TetrahedralGeom>();
  }
  SECTION("HexahedralGeom")
  {
    TestNodeGeometryBoundingBox<HexahedralGeom>();
  }
}

// -----------------------------------------------------------------------------
// RectGridGeom::setBounds validation.
// Covers positive, negative, zero-straddling and minimum-size inputs, plus clearing with a null pointer.
// Checks size errors (-4006) and monotonicity errors (-4007) on each axis.
// The geometry must stay unchanged when validation fails on any axis.
// -----------------------------------------------------------------------------
namespace
{
Float32ArrayType* MakeBoundsAxis(DataStructure& dataStructure, RectGridGeom* geom, const std::string& name, std::vector<float32> values)
{
  auto* arrPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, name, ShapeType{values.size()}, ShapeType{1}, geom->getId());
  for(usize i = 0; i < values.size(); ++i)
  {
    arrPtr->setValue(i, values[i]);
  }
  return arrPtr;
}
} // namespace

TEST_CASE("RectGridGeom::setBounds accepts valid arrays")
{
  DataStructure dataStructure;
  auto* geomPtr = RectGridGeom::Create(dataStructure, "RectGrid");

  SECTION("positive monotonically increasing")
  {
    auto* xPtr = MakeBoundsAxis(dataStructure, geomPtr, "X", {0.0f, 1.0f, 2.5f, 5.0f});
    auto* yPtr = MakeBoundsAxis(dataStructure, geomPtr, "Y", {0.0f, 3.0f});
    auto* zPtr = MakeBoundsAxis(dataStructure, geomPtr, "Z", {0.0f, 1.0f, 2.0f});
    auto result = geomPtr->setBounds(xPtr, yPtr, zPtr);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(geomPtr->getXBounds() == xPtr);
    REQUIRE(geomPtr->getYBounds() == yPtr);
    REQUIRE(geomPtr->getZBounds() == zPtr);
  }

  SECTION("all-negative monotonically increasing")
  {
    auto* xPtr = MakeBoundsAxis(dataStructure, geomPtr, "X", {-10.0f, -5.0f, -1.0f});
    auto* yPtr = MakeBoundsAxis(dataStructure, geomPtr, "Y", {-20.0f, -3.0f});
    auto* zPtr = MakeBoundsAxis(dataStructure, geomPtr, "Z", {-7.0f, -0.5f});
    auto result = geomPtr->setBounds(xPtr, yPtr, zPtr);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(geomPtr->getXBounds() == xPtr);
    REQUIRE(geomPtr->getYBounds() == yPtr);
    REQUIRE(geomPtr->getZBounds() == zPtr);
  }

  SECTION("straddling zero")
  {
    auto* xPtr = MakeBoundsAxis(dataStructure, geomPtr, "X", {-2.0f, 0.0f, 3.0f});
    auto* yPtr = MakeBoundsAxis(dataStructure, geomPtr, "Y", {-5.0f, 1.0f});
    auto* zPtr = MakeBoundsAxis(dataStructure, geomPtr, "Z", {-1.0f, 0.0f, 1.0f});
    auto result = geomPtr->setBounds(xPtr, yPtr, zPtr);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }

  SECTION("minimum valid size — 2 elements each")
  {
    auto* xPtr = MakeBoundsAxis(dataStructure, geomPtr, "X", {0.0f, 1.0f});
    auto* yPtr = MakeBoundsAxis(dataStructure, geomPtr, "Y", {0.0f, 1.0f});
    auto* zPtr = MakeBoundsAxis(dataStructure, geomPtr, "Z", {0.0f, 1.0f});
    auto result = geomPtr->setBounds(xPtr, yPtr, zPtr);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }

  SECTION("nullptr pointers clear bounds IDs")
  {
    auto* xPtr = MakeBoundsAxis(dataStructure, geomPtr, "X", {0.0f, 1.0f});
    auto* yPtr = MakeBoundsAxis(dataStructure, geomPtr, "Y", {0.0f, 1.0f});
    auto* zPtr = MakeBoundsAxis(dataStructure, geomPtr, "Z", {0.0f, 1.0f});
    auto setResult = geomPtr->setBounds(xPtr, yPtr, zPtr);
    SIMPLNX_RESULT_REQUIRE_VALID(setResult);

    auto clearResult = geomPtr->setBounds(nullptr, nullptr, nullptr);
    SIMPLNX_RESULT_REQUIRE_VALID(clearResult);
    REQUIRE(geomPtr->getXBounds() == nullptr);
    REQUIRE(geomPtr->getYBounds() == nullptr);
    REQUIRE(geomPtr->getZBounds() == nullptr);
  }
}

TEST_CASE("RectGridGeom::setBounds validates EmptyDataStore metadata")
{
  const usize size = GENERATE(usize{0}, usize{1}, usize{2}, usize{3});
  const usize axis = GENERATE(usize{0}, usize{1}, usize{2});
  CAPTURE(size, axis);
  DataStructure dataStructure;
  auto* geomPtr = RectGridGeom::Create(dataStructure, "RectGrid");
  std::array<Float32ArrayType*, 3> bounds = {};
  const std::array<std::string, 3> names = {"X", "Y", "Z"};
  for(usize i = 0; i < bounds.size(); ++i)
  {
    auto storeResult = EmptyDataStore<float32>::Create(ShapeType{i == axis ? size : 3}, ShapeType{1}, "");
    SIMPLNX_RESULT_REQUIRE_VALID(storeResult);
    bounds[i] = Float32ArrayType::Create(dataStructure, names[i], std::move(storeResult.value()), geomPtr->getId());
    REQUIRE(bounds[i] != nullptr);
    REQUIRE(bounds[i]->getDataStoreRef().getStoreType() == IDataStore::StoreType::Empty);
  }
  const auto result = geomPtr->setBounds(bounds[0], bounds[1], bounds[2]);
  if(size < 2)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -4006);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(geomPtr->getXBounds() == bounds[0]);
    REQUIRE(geomPtr->getYBounds() == bounds[1]);
    REQUIRE(geomPtr->getZBounds() == bounds[2]);
  }
}

TEST_CASE("RectGridGeom::setBounds rejects nonscalar bounds", "[simplnx][RectGridGeom]")
{
  DataStructure dataStructure;
  auto* geomPtr = RectGridGeom::Create(dataStructure, "RectGrid");
  REQUIRE(geomPtr != nullptr);
  auto* boundsPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "Y", ShapeType{3}, ShapeType{2}, geomPtr->getId());
  REQUIRE(boundsPtr != nullptr);
  const auto result = geomPtr->setBounds(nullptr, boundsPtr, nullptr);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  CHECK(result.errors().front().code == RectGridGeom::k_NonscalarBounds);
  CHECK(geomPtr->getYBounds() == nullptr);
}

TEST_CASE("RectGridGeom::setBounds rejects nonfinite bounds", "[simplnx][RectGridGeom]")
{
  const usize axis = GENERATE(usize{0}, usize{1}, usize{2});
  const float32 value = GENERATE(std::numeric_limits<float32>::quiet_NaN(), std::numeric_limits<float32>::infinity(), -std::numeric_limits<float32>::infinity());
  CAPTURE(axis, value);
  DataStructure dataStructure;
  auto* geomPtr = RectGridGeom::Create(dataStructure, "RectGrid");
  REQUIRE(geomPtr != nullptr);
  const std::array<std::string, 3> axes = {"X", "Y", "Z"};
  std::array<Float32ArrayType*, 3> bounds = {};
  for(usize i = 0; i < bounds.size(); ++i)
  {
    bounds[i] = MakeBoundsAxis(dataStructure, geomPtr, axes[i], {0.0f, 1.0f, 2.0f});
  }
  bounds[axis]->setValue(1, value);
  const auto result = geomPtr->setBounds(bounds[0], bounds[1], bounds[2]);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  CHECK(result.errors().front().code == RectGridGeom::k_NonfiniteBounds);
  CHECK(result.errors().front().message.find(axes[axis] + " bounds") != std::string::npos);
  CHECK(result.errors().front().message.find("index 1") != std::string::npos);
  CHECK(result.errors().front().message.find(fmt::format("{}", value)) != std::string::npos);
  CHECK(geomPtr->getXBounds() == nullptr);
  CHECK(geomPtr->getYBounds() == nullptr);
  CHECK(geomPtr->getZBounds() == nullptr);
}

TEST_CASE("CreateRectGridGeometryAction copies bounds values only during execution", "[simplnx][CreateRectGridGeometryAction]")
{
  const auto mode = GENERATE(IDataAction::Mode::Preflight, IDataAction::Mode::Execute);
  DataStructure dataStructure;
  auto* sourcePtr = RectGridGeom::Create(dataStructure, "Source");
  REQUIRE(sourcePtr != nullptr);
  sourcePtr->setUnits(IGeometry::LengthUnit::Millimeter);
  MakeBoundsAxis(dataStructure, sourcePtr, "X", {0.0F, 2.0F});
  MakeBoundsAxis(dataStructure, sourcePtr, "Y", {0.0F, 3.0F, 4.0F});
  MakeBoundsAxis(dataStructure, sourcePtr, "Z", {0.0F, 5.0F, 6.0F, 7.0F});
  const DataPath path({"Copy"});
  const CreateRectGridGeometryAction action(path, DataPath({"Source", "X"}), DataPath({"Source", "Y"}), DataPath({"Source", "Z"}), "Cell Data", ArrayHandlingType::Copy);
  auto result = action.apply(dataStructure, mode);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  const auto& copy = dataStructure.getDataRefAs<RectGridGeom>(path);
  CHECK(copy.getDimensions() == SizeVec3Type{1, 2, 3});
  REQUIRE(copy.getXBounds() != nullptr);
  REQUIRE(copy.getYBounds() != nullptr);
  REQUIRE(copy.getZBounds() != nullptr);
  if(mode == IDataAction::Mode::Preflight)
  {
    CHECK(copy.getXBounds()->getStoreType() == IDataStore::StoreType::Empty);
    CHECK(copy.getYBounds()->getStoreType() == IDataStore::StoreType::Empty);
    CHECK(copy.getZBounds()->getStoreType() == IDataStore::StoreType::Empty);
  }
  else
  {
    CHECK(copy.getXBounds()->getValue(1) == 2.0F);
    CHECK(copy.getYBounds()->getValue(1) == 3.0F);
    CHECK(copy.getZBounds()->getValue(1) == 5.0F);
  }
}

TEST_CASE("CreateRectGridGeometryAction reports invalid input bounds before moving arrays", "[simplnx][CreateRectGridGeometryAction]")
{
  const auto mode = GENERATE(IDataAction::Mode::Preflight, IDataAction::Mode::Execute);
  const auto handling = GENERATE(ArrayHandlingType::Copy, ArrayHandlingType::Move, ArrayHandlingType::Reference);
  DataStructure dataStructure;
  auto* sourcePtr = RectGridGeom::Create(dataStructure, "Source");
  REQUIRE(sourcePtr != nullptr);
  MakeBoundsAxis(dataStructure, sourcePtr, "X", {0.0f, 1.0f});
  MakeBoundsAxis(dataStructure, sourcePtr, "Y", {0.0f, 1.0f});
  MakeBoundsAxis(dataStructure, sourcePtr, "Z", {0.0f, 0.0f});
  const DataPath path({"Parent", "RectGrid"});
  const DataPath xPath({"Source", "X"});
  const DataPath yPath({"Source", "Y"});
  const DataPath zPath({"Source", "Z"});
  const CreateRectGridGeometryAction action(path, xPath, yPath, zPath, "Cell Data", handling);
  const auto result = action.apply(dataStructure, mode);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  CHECK(result.errors().front().code == -4007);
  CHECK(result.errors().front().message.find(path.toString()) != std::string::npos);
  CHECK(dataStructure.containsData(xPath));
  CHECK(dataStructure.containsData(yPath));
  CHECK(dataStructure.containsData(zPath));
  CHECK_FALSE(dataStructure.containsData(path));
}

TEST_CASE("RectGridGeom::setBounds validates across bulk read boundaries")
{
  DataStructure dataStructure;
  auto* geomPtr = RectGridGeom::Create(dataStructure, "RectGrid");
  std::vector<float32> values(8193);
  for(usize i = 0; i < values.size(); ++i)
  {
    values[i] = static_cast<float32>(i);
  }
  auto* xPtr = MakeBoundsAxis(dataStructure, geomPtr, "X", values);
  auto* yPtr = MakeBoundsAxis(dataStructure, geomPtr, "Y", {0.0f, 1.0f});
  auto* zPtr = MakeBoundsAxis(dataStructure, geomPtr, "Z", {0.0f, 1.0f});
  const auto validResult = geomPtr->setBounds(xPtr, yPtr, zPtr);
  SIMPLNX_RESULT_REQUIRE_VALID(validResult);

  // The first value of the second 4096-value chunk decreases from the preceding chunk.
  xPtr->setValue(4096, 4094.0f);
  const auto result = geomPtr->setBounds(xPtr, yPtr, zPtr);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().front().code == -4007);
  REQUIRE(result.errors().front().message == "RectGridGeom: X bounds array is not strictly monotonically increasing at index 4096: bounds[4095]=4095 >= bounds[4096]=4094");
}

TEST_CASE("RectGridGeom::setBounds rejects too-small arrays")
{
  DataStructure dataStructure;
  auto* geomPtr = RectGridGeom::Create(dataStructure, "RectGrid");
  auto* goodYPtr = MakeBoundsAxis(dataStructure, geomPtr, "GoodY", {0.0f, 1.0f});
  auto* goodZPtr = MakeBoundsAxis(dataStructure, geomPtr, "GoodZ", {0.0f, 1.0f});

  SECTION("empty X array")
  {
    auto* xPtr = MakeBoundsAxis(dataStructure, geomPtr, "X", {});
    auto result = geomPtr->setBounds(xPtr, goodYPtr, goodZPtr);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -4006);
  }

  SECTION("single-element X array")
  {
    auto* xPtr = MakeBoundsAxis(dataStructure, geomPtr, "X", {5.0f});
    auto result = geomPtr->setBounds(xPtr, goodYPtr, goodZPtr);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -4006);
  }

  SECTION("single-element Y array")
  {
    auto* goodXPtr = MakeBoundsAxis(dataStructure, geomPtr, "GoodX", {0.0f, 1.0f});
    auto* yPtr = MakeBoundsAxis(dataStructure, geomPtr, "Y", {3.0f});
    auto result = geomPtr->setBounds(goodXPtr, yPtr, goodZPtr);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -4006);
  }

  SECTION("single-element Z array")
  {
    auto* goodXPtr = MakeBoundsAxis(dataStructure, geomPtr, "GoodX", {0.0f, 1.0f});
    auto* zPtr = MakeBoundsAxis(dataStructure, geomPtr, "Z", {7.0f});
    auto result = geomPtr->setBounds(goodXPtr, goodYPtr, zPtr);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -4006);
  }
}

TEST_CASE("RectGridGeom::setBounds rejects non-monotonic arrays")
{
  DataStructure dataStructure;
  auto* geomPtr = RectGridGeom::Create(dataStructure, "RectGrid");
  auto* goodYPtr = MakeBoundsAxis(dataStructure, geomPtr, "GoodY", {0.0f, 1.0f});
  auto* goodZPtr = MakeBoundsAxis(dataStructure, geomPtr, "GoodZ", {0.0f, 1.0f});

  SECTION("equal adjacent values on X")
  {
    auto* xPtr = MakeBoundsAxis(dataStructure, geomPtr, "X", {0.0f, 1.0f, 1.0f, 2.0f});
    auto result = geomPtr->setBounds(xPtr, goodYPtr, goodZPtr);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -4007);
  }

  SECTION("strictly decreasing on X")
  {
    auto* xPtr = MakeBoundsAxis(dataStructure, geomPtr, "X", {5.0f, 3.0f, 1.0f});
    auto result = geomPtr->setBounds(xPtr, goodYPtr, goodZPtr);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -4007);
  }

  SECTION("reversal in the middle of X")
  {
    auto* xPtr = MakeBoundsAxis(dataStructure, geomPtr, "X", {0.0f, 2.0f, 1.0f, 3.0f});
    auto result = geomPtr->setBounds(xPtr, goodYPtr, goodZPtr);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -4007);
  }

  SECTION("non-monotonic Y axis")
  {
    auto* goodXPtr = MakeBoundsAxis(dataStructure, geomPtr, "GoodX", {0.0f, 1.0f, 2.0f});
    auto* yPtr = MakeBoundsAxis(dataStructure, geomPtr, "Y", {3.0f, 1.0f});
    auto result = geomPtr->setBounds(goodXPtr, yPtr, goodZPtr);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -4007);
  }

  SECTION("non-monotonic Z axis")
  {
    auto* goodXPtr = MakeBoundsAxis(dataStructure, geomPtr, "GoodX", {0.0f, 1.0f});
    auto* zPtr = MakeBoundsAxis(dataStructure, geomPtr, "Z", {2.0f, 1.0f});
    auto result = geomPtr->setBounds(goodXPtr, goodYPtr, zPtr);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -4007);
  }

  SECTION("equal adjacent negative values")
  {
    auto* xPtr = MakeBoundsAxis(dataStructure, geomPtr, "X", {-5.0f, -3.0f, -3.0f, -1.0f});
    auto result = geomPtr->setBounds(xPtr, goodYPtr, goodZPtr);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -4007);
  }
}

TEST_CASE("RectGridGeom::setBounds is atomic — geometry unchanged on failure")
{
  DataStructure dataStructure;
  auto* geomPtr = RectGridGeom::Create(dataStructure, "RectGrid");

  auto* x0Ptr = MakeBoundsAxis(dataStructure, geomPtr, "X0", {0.0f, 1.0f, 2.0f});
  auto* y0Ptr = MakeBoundsAxis(dataStructure, geomPtr, "Y0", {0.0f, 5.0f});
  auto* z0Ptr = MakeBoundsAxis(dataStructure, geomPtr, "Z0", {0.0f, 3.0f});
  auto initialSet = geomPtr->setBounds(x0Ptr, y0Ptr, z0Ptr);
  SIMPLNX_RESULT_REQUIRE_VALID(initialSet);

  SECTION("X fails — Y and Z original IDs preserved")
  {
    auto* x1Ptr = MakeBoundsAxis(dataStructure, geomPtr, "X1", {9.0f}); // too small
    auto* y1Ptr = MakeBoundsAxis(dataStructure, geomPtr, "Y1", {0.0f, 4.0f});
    auto* z1Ptr = MakeBoundsAxis(dataStructure, geomPtr, "Z1", {0.0f, 2.0f});
    auto badResult = geomPtr->setBounds(x1Ptr, y1Ptr, z1Ptr);
    SIMPLNX_RESULT_REQUIRE_INVALID(badResult);
    REQUIRE(geomPtr->getXBounds() == x0Ptr);
    REQUIRE(geomPtr->getYBounds() == y0Ptr);
    REQUIRE(geomPtr->getZBounds() == z0Ptr);
  }

  SECTION("Y fails — X and Z original IDs preserved")
  {
    auto* x1Ptr = MakeBoundsAxis(dataStructure, geomPtr, "X1", {0.0f, 4.0f});
    auto* y1Ptr = MakeBoundsAxis(dataStructure, geomPtr, "Y1", {99.0f}); // too small
    auto* z1Ptr = MakeBoundsAxis(dataStructure, geomPtr, "Z1", {0.0f, 2.0f});
    auto badResult = geomPtr->setBounds(x1Ptr, y1Ptr, z1Ptr);
    SIMPLNX_RESULT_REQUIRE_INVALID(badResult);
    REQUIRE(geomPtr->getXBounds() == x0Ptr);
    REQUIRE(geomPtr->getYBounds() == y0Ptr);
    REQUIRE(geomPtr->getZBounds() == z0Ptr);
  }

  SECTION("Z fails — X and Y original IDs preserved")
  {
    auto* x1Ptr = MakeBoundsAxis(dataStructure, geomPtr, "X1", {0.0f, 4.0f});
    auto* y1Ptr = MakeBoundsAxis(dataStructure, geomPtr, "Y1", {0.0f, 2.0f});
    auto* z1Ptr = MakeBoundsAxis(dataStructure, geomPtr, "Z1", {5.0f, 2.0f}); // decreasing
    auto badResult = geomPtr->setBounds(x1Ptr, y1Ptr, z1Ptr);
    SIMPLNX_RESULT_REQUIRE_INVALID(badResult);
    REQUIRE(geomPtr->getXBounds() == x0Ptr);
    REQUIRE(geomPtr->getYBounds() == y0Ptr);
    REQUIRE(geomPtr->getZBounds() == z0Ptr);
  }
}

TEST_CASE("ImageGeom getBoundingBox handles a negative origin")
{
  DataStructure dataStructure;
  auto* geomPtr = ImageGeom::Create(dataStructure, "Image");
  geomPtr->setDimensions(SizeVec3Type{4, 5, 6});
  REQUIRE(geomPtr->setSpacing(FloatVec3Type{0.5f, 2.0f, 1.5f}).valid());
  REQUIRE(geomPtr->setOrigin(FloatVec3Type{-3.0f, -10.0f, -1.0f}).valid());

  // Lower corner is the origin; upper corner is origin + dims * spacing:
  //   x: -3 + 4 * 0.5  = -1
  //   y: -10 + 5 * 2.0 =  0
  //   z: -1 + 6 * 1.5  =  8
  CheckBoundingBox<float64>(geomPtr->getBoundingBox(), Float64Vec3Type{-3.0, -10.0, -1.0}, Float64Vec3Type{-1.0, 0.0, 8.0});
  CheckBoundingBox<float32>(geomPtr->getBoundingBoxf(), FloatVec3Type{-3.0f, -10.0f, -1.0f}, FloatVec3Type{-1.0f, 0.0f, 8.0f});
}

TEST_CASE("simplnx::Geometry actions reject unrepresentable cell shapes before creating any object", "[simplnx][TupleShape][Geometry]")
{
  const auto mode = GENERATE(IDataAction::Mode::Preflight, IDataAction::Mode::Execute);
  DataStructure data;
  const DataPath path({"New parent", "Grid"});
  constexpr usize k_Side = 3000000;
  SECTION("Image")
  {
    const CreateImageGeometryAction action(path, {k_Side, k_Side, k_Side}, {0, 0, 0}, {1, 1, 1}, "Cells", IGeometry::LengthUnit::Micrometer);
    const auto result = action.apply(data, mode);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors().front().message.find("Cells") != std::string::npos);
  }
  SECTION("Rectilinear")
  {
    const CreateRectGridGeometryAction action(path, k_Side + 1, k_Side + 1, k_Side + 1, "Cells", "X", "Y", "Z");
    const auto result = action.apply(data, mode);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors().front().message.find("Cells") != std::string::npos);
  }
  CHECK(data.getData(path.getParent()) == nullptr);
  CHECK(data.getData(path) == nullptr);
}

TEMPLATE_TEST_CASE("simplnx::Node geometry validation requires only the primary lists", "[simplnx][NodeGeometryValidation]", VertexGeom, EdgeGeom, TriangleGeom, QuadGeom, TetrahedralGeom,
                   HexahedralGeom)
{
  DataStructure data;
  auto* meshPtr = CreateGeom<TestType>(data);
  meshPtr->setUnits(IGeometry::LengthUnit::Meter);
  const auto missingVertices = meshPtr->validate();
  SIMPLNX_RESULT_REQUIRE_INVALID(missingVertices);
  REQUIRE_FALSE(missingVertices.errors().empty());
  CHECK(missingVertices.errors().front().code == -4510);

  SECTION("Vertex components must be XYZ")
  {
    auto* pointsPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(data, "Points", {0}, {2}, meshPtr->getId());
    REQUIRE(pointsPtr != nullptr);
    meshPtr->setVertices(*pointsPtr);
    const auto result = meshPtr->validate();
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE_FALSE(result.errors().empty());
    CHECK(result.errors().front().code == -4511);
  }
  SECTION("Empty lists require no attributes or derived topology")
  {
    meshPtr->setVertices(*CreateVertexList(meshPtr));
    if constexpr(!std::is_same_v<TestType, VertexGeom>)
    {
      const auto missingCells = meshPtr->validate();
      SIMPLNX_RESULT_REQUIRE_INVALID(missingCells);
      REQUIRE(missingCells.errors().size() == 1);
      CHECK(missingCells.errors().front().code == -4512);
      // Independent connectivity widths for edges, triangles, quads, tetrahedra and hexahedra.
      usize width = 4;
      if constexpr(std::is_same_v<TestType, EdgeGeom>)
      {
        width = 2;
      }
      else if constexpr(std::is_same_v<TestType, TriangleGeom>)
      {
        width = 3;
      }
      else if constexpr(std::is_same_v<TestType, HexahedralGeom>)
      {
        width = 8;
      }
      using IndexType = IGeometry::MeshIndexType;
      auto* cellsPtr = DataArray<IndexType>::CreateWithStore<DataStore<IndexType>>(data, "Cells", {0}, {width}, meshPtr->getId());
      REQUIRE(cellsPtr != nullptr);
      if constexpr(std::is_same_v<TestType, EdgeGeom>)
      {
        meshPtr->setEdgeList(*cellsPtr);
      }
      else if constexpr(std::is_base_of_v<INodeGeometry3D, TestType>)
      {
        meshPtr->setPolyhedraList(*cellsPtr);
      }
      else
      {
        meshPtr->setFaceList(*cellsPtr);
      }

      SECTION("Reject a wrong connectivity width even for zero cells")
      {
        const auto changed = cellsPtr->setDataStore(std::make_shared<DataStore<IndexType>>(ShapeType{0}, ShapeType{1}, 0));
        SIMPLNX_RESULT_REQUIRE_VALID(changed);
        const auto invalid = meshPtr->validate();
        SIMPLNX_RESULT_REQUIRE_INVALID(invalid);
        REQUIRE_FALSE(invalid.errors().empty());
        CHECK(invalid.errors().front().code == -4513);
      }
      SECTION("A nonempty cell list requires vertices")
      {
        const auto resized = cellsPtr->resizeTuples({1});
        SIMPLNX_RESULT_REQUIRE_VALID(resized);
        const auto invalid = meshPtr->validate();
        SIMPLNX_RESULT_REQUIRE_INVALID(invalid);
        REQUIRE_FALSE(invalid.errors().empty());
        CHECK(invalid.errors().front().code == -4514);
      }
      SECTION("Both lists are present and empty")
      {
        const auto valid = meshPtr->validate();
        SIMPLNX_RESULT_REQUIRE_VALID(valid);
      }
    }
    else
    {
      const auto valid = meshPtr->validate();
      SIMPLNX_RESULT_REQUIRE_VALID(valid);
    }
  }
}

TEST_CASE("Mesh actions preserve pending XYZ during vertex geometry preflight", "[simplnx][CreateVertexGeometryAction]")
{
  const auto handling = GENERATE(ArrayHandlingType::Copy, ArrayHandlingType::Move, ArrayHandlingType::Reference);
  DataStructure data;
  const DataPath xyz({"Centroids"});
  const DataPath cloud({"Cloud"});
  const CreateVertexGeometryAction action(cloud, xyz, "Vertex Data", handling);
  const auto missing = action.apply(data, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_INVALID(missing);
  CHECK_FALSE(data.containsData(cloud));

  const auto created = CreateArrayAction(DataType::float32, TupleShapeType::ExecutionDependent(), {3}, xyz).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  DataStructure snapshot = data;
  const auto preview = action.clone()->apply(snapshot, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(preview);
  const auto* geometryPtr = snapshot.getDataAs<VertexGeom>(cloud);
  REQUIRE(geometryPtr != nullptr);
  CHECK_FALSE(geometryPtr->getVerticesRef().getNumberOfTuples().has_value());
  CHECK_FALSE(geometryPtr->getVertexAttributeMatrixRef().getNumberOfTuples().has_value());
  const auto unresolved = action.apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_INVALID(unresolved);
  CHECK_FALSE(data.containsData(cloud));
  auto* inputPtr = data.getDataAs<Float32ArrayType>(xyz);
  REQUIRE(inputPtr != nullptr);
  const auto resized = inputPtr->resizeTuples({1, 2});
  SIMPLNX_RESULT_REQUIRE_VALID(resized);
  const auto executed = action.apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(executed);
  const auto* outputPtr = data.getDataAs<VertexGeom>(cloud);
  REQUIRE(outputPtr != nullptr);
  CHECK(outputPtr->getVertexAttributeMatrixRef().getShape().compareShape(TupleShapeType({1, 2})) == ShapeComparison::Equal);
}

TEMPLATE_TEST_CASE("Mesh actions keep vertex and connectivity shapes independent", "[simplnx][GeometryActionUnits]", CreateEdgeGeometryActionType, CreateTriangleGeometryActionType,
                   CreateQuadGeometryActionType, CreateTetrahedralGeometryActionType, CreateHexahedralGeometryActionType)
{
  const auto mode = GENERATE(IDataAction::Mode::Preflight, IDataAction::Mode::Execute);
  const bool pendingVertices = GENERATE(true, false);
  const auto pending = TupleShapeType::ExecutionDependent();
  const auto vertexShape = pendingVertices ? pending : TupleShapeType({2, 4});
  const auto elementShape = pendingVertices ? TupleShapeType({0}) : pending;
  const DataPath path({"Mesh"});
  const TestType action(path, elementShape, vertexShape, "Vertex Data", "Element Data", "Points", "Elements", IGeometry::LengthUnit::Millimeter);
  CHECK(action.numVertices().has_value() == !pendingVertices);
  if constexpr(std::is_same_v<TestType, CreateEdgeGeometryActionType>)
  {
    CHECK(action.numEdges().has_value() == pendingVertices);
  }
  else if constexpr(std::is_same_v<TestType, CreateTriangleGeometryActionType> || std::is_same_v<TestType, CreateQuadGeometryActionType>)
  {
    CHECK(action.numFaces().has_value() == pendingVertices);
  }
  else
  {
    CHECK(action.numCells().has_value() == pendingVertices);
  }

  DataStructure data;
  const auto created = action.clone()->apply(data, mode);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  const auto* geometryPtr = data.getDataAs<INodeGeometry0D>(path);
  REQUIRE(geometryPtr != nullptr);
  CHECK(geometryPtr->getUnits() == IGeometry::LengthUnit::Millimeter);
  const auto valid = geometryPtr->validate();
  SIMPLNX_RESULT_REQUIRE_VALID(valid);
  const auto checkShape = [&](const DataPath& meshPath, const std::string& list, const std::string& matrix, const TupleShapeType& expected) {
    const auto* listPtr = data.getDataAs<IDataArray>(meshPath.createChildPath(list));
    const auto* matrixPtr = data.getDataAs<AttributeMatrix>(meshPath.createChildPath(matrix));
    REQUIRE(listPtr != nullptr);
    REQUIRE(matrixPtr != nullptr);
    if(expected.getNumberOfTuples().has_value())
    {
      CHECK(listPtr->getTupleShape().compareShape(expected) == ShapeComparison::Equal);
      CHECK(matrixPtr->getShape().compareShape(expected) == ShapeComparison::Equal);
    }
    else
    {
      CHECK_FALSE(listPtr->getNumberOfTuples().has_value());
      CHECK_FALSE(matrixPtr->getNumberOfTuples().has_value());
    }
  };
  checkShape(path, "Points", "Vertex Data", vertexShape);
  checkShape(path, "Elements", "Element Data", elementShape);
  const DataPath reused({"Reused"});
  const auto handling = GENERATE(ArrayHandlingType::Copy, ArrayHandlingType::Move, ArrayHandlingType::Reference);
  const TestType reuseAction(reused, path.createChildPath("Points"), path.createChildPath("Elements"), "Vertex Data", "Element Data", handling);
  CHECK_FALSE(reuseAction.numVertices().has_value());
  const auto result = reuseAction.clone()->apply(data, mode);
  if(mode == IDataAction::Mode::Preflight)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    checkShape(reused, "Points", "Vertex Data", vertexShape);
    checkShape(reused, "Elements", "Element Data", elementShape);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors().front().code == TupleShapeType::k_UnresolvedCount);
    CHECK_FALSE(data.containsData(reused));
  }
}
