#include "SimplnxCore/Filters/Algorithms/M3CSurfaceMeshing.hpp"
#include "SimplnxCore/Filters/M3CSurfaceMeshingFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include "SurfaceMeshingTestUtils.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/EmptyDataStore.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry0D.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry2D.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/RectGridGeom.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/UnitTest/CellTupleCountTest.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/Meshing/TriangleUtilities.hpp"

#include <catch2/catch.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

using namespace nx::core;
using namespace nx::core::unit_test;
using namespace nx::core::constants;
namespace fs = std::filesystem;

namespace
{
template <class FilterT>
auto ExecuteDispatchedFilter(FilterT& filter, DataStructure& dataStructure, const Arguments& args)
{
  const auto scenario = GENERATE_COPY(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  return scope.executeFilter(filter, dataStructure, args);
}

// Independent structural validation of an M3C output mesh (does NOT rely on the exemplar oracle):
//  - no degenerate triangles and all vertex indices in range,
//  - FaceLabels ordered (smaller feature id in component 0, per the output convention),
//  - every emitted vertex is a real node (compaction keeps only NodeType > 0),
//  - every emitted vertex is referenced by a triangle (no orphan vertices, issue #1706).
void CheckMeshIntegrity(DataStructure& dataStructure, const DataPath& triGeomPath, const DataPath& faceLabelsPath, const DataPath& nodeTypesPath)
{
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(triGeomPath));
  const TriangleGeom& tri = dataStructure.getDataRefAs<TriangleGeom>(triGeomPath);
  const auto& triStore = tri.getFaces()->getDataStoreRef();
  const usize numTriangles = tri.getNumberOfFaces();
  const usize numVertices = tri.getNumberOfVertices();
  REQUIRE(numTriangles > 0);
  REQUIRE(numVertices > 0);
  for(usize i = 0; i < numTriangles; i++)
  {
    const auto a = triStore[i * 3 + 0];
    const auto b = triStore[i * 3 + 1];
    const auto c = triStore[i * 3 + 2];
    REQUIRE(a < numVertices);
    REQUIRE(b < numVertices);
    REQUIRE(c < numVertices);
    REQUIRE(a != b);
    REQUIRE(b != c);
    REQUIRE(a != c);
  }
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(faceLabelsPath));
  const auto& faceLabelStore = dataStructure.getDataRefAs<Int32ArrayType>(faceLabelsPath).getDataStoreRef();
  for(usize i = 0; i < numTriangles; i++)
  {
    REQUIRE(faceLabelStore[i * 2 + 0] <= faceLabelStore[i * 2 + 1]);
  }
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int8ArrayType>(nodeTypesPath));
  const auto& nodeTypeStore = dataStructure.getDataRefAs<Int8ArrayType>(nodeTypesPath).getDataStoreRef();
  for(usize i = 0; i < numVertices; i++)
  {
    REQUIRE(nodeTypeStore[i] > 0);
  }

  // Every emitted vertex is referenced by at least one triangle. M3C used to leave orphan vertices
  // near the volume boundary (issue #1706): the legacy ghost shell carried six distinct sentinels, so
  // ghost cells looked like material interfaces to each other and marked candidate nodes whose
  // triangles were never built. A single shared ghost sentinel removed the cause; this guards it.
  std::vector<bool> referenced(numVertices, false);
  for(usize i = 0; i < numTriangles * 3; i++)
  {
    referenced[triStore[i]] = true;
  }
  for(usize i = 0; i < numVertices; i++)
  {
    INFO("vertex " << i << " is not referenced by any triangle (orphan vertex)");
    REQUIRE(referenced[i]);
  }

  // A face separates exactly two DISTINCT regions. (-1,-1) would mean a face between two cells that
  // are both outside the volume, which is the signature of the ghost shell being triangulated
  // against itself; (a,a) would mean a face inside a single feature.
  for(usize i = 0; i < numTriangles; i++)
  {
    const int32 labelA = faceLabelStore[i * 2 + 0];
    const int32 labelB = faceLabelStore[i * 2 + 1];
    INFO("triangle " << i << " has FaceLabels (" << labelA << ", " << labelB << ")");
    REQUIRE(labelA != labelB);
    REQUIRE_FALSE((labelA == -1 && labelB == -1));
  }
}

/**
 * @brief Asserts that the mesh lies within the source volume, and that its exterior surface lies ON
 * the volume boundary.
 *
 * These are first-principles properties of a surface mesh of a gridded volume, derived from the
 * input geometry alone - no golden file is involved, so they validate the mesher rather than merely
 * pinning whatever it last produced.
 *
 * The bound is inclusive: a correct mesh touches the boundary planes exactly.
 */
void CheckMeshWithinVolume(const DataStructure& dataStructure, const DataPath& triGeomPath, const DataPath& faceLabelsPath, const DataPath& imageGeomPath)
{
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(imageGeomPath));
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(imageGeomPath);
  const SizeVec3Type dims = imageGeom.getDimensions();
  const FloatVec3Type origin = imageGeom.getOrigin();
  const FloatVec3Type spacing = imageGeom.getSpacing();

  const std::array<float32, 3> lo = {origin[0], origin[1], origin[2]};
  const std::array<float32, 3> hi = {origin[0] + static_cast<float32>(dims[0]) * spacing[0], origin[1] + static_cast<float32>(dims[1]) * spacing[1],
                                     origin[2] + static_cast<float32>(dims[2]) * spacing[2]};
  // Tolerance has to clear float32 representation error at the coordinate magnitudes in play while
  // staying far below the defect being guarded against, which was half a cell. The spacing term sets
  // the physical scale; the epsilon term keeps the check from becoming flaky for volumes with a large
  // origin, where the gap between representable floats can exceed a small absolute tolerance.
  const float32 maxSpacing = std::max({spacing[0], spacing[1], spacing[2]});
  const float32 maxMagnitude = std::max({std::abs(lo[0]), std::abs(lo[1]), std::abs(lo[2]), std::abs(hi[0]), std::abs(hi[1]), std::abs(hi[2])});
  const float32 tol = std::max(1.0e-4f * maxSpacing, 8.0f * std::numeric_limits<float32>::epsilon() * maxMagnitude);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(triGeomPath));
  const auto& tri = dataStructure.getDataRefAs<TriangleGeom>(triGeomPath);
  const auto& vertStore = tri.getVertices()->getDataStoreRef();
  const usize numVertices = tri.getNumberOfVertices();

  for(usize i = 0; i < numVertices; i++)
  {
    for(usize ax = 0; ax < 3; ax++)
    {
      const float32 c = vertStore[i * 3 + ax];
      INFO("vertex " << i << " axis " << ax << " = " << c << ", volume spans [" << lo[ax] << ", " << hi[ax] << "]");
      REQUIRE(c >= lo[ax] - tol);
      REQUIRE(c <= hi[ax] + tol);
    }
  }

  // Every VERTEX of an exterior triangle (one side outside the volume) must lie on the boundary
  // surface of the volume, i.e. on at least one of the six bounding planes.
  //
  // Deliberately per-vertex rather than per-triangle: along a volume edge or corner the ghost-to-
  // feature interface wraps around, so a single exterior triangle legitimately spans two different
  // bounding planes and is not coplanar with either. Requiring the whole triangle to sit on one
  // plane fails on real data for that reason. Spurious geometry generated inside the ghost shell
  // still violates the per-vertex form, which is what this guards.
  const auto& triStore = tri.getFaces()->getDataStoreRef();
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(faceLabelsPath));
  const auto& faceLabelStore = dataStructure.getDataRefAs<Int32ArrayType>(faceLabelsPath).getDataStoreRef();

  for(usize i = 0; i < tri.getNumberOfFaces(); i++)
  {
    if(faceLabelStore[i * 2 + 0] != -1 && faceLabelStore[i * 2 + 1] != -1)
    {
      continue;
    }
    for(usize corner = 0; corner < 3; corner++)
    {
      const usize vertIndex = triStore[i * 3 + corner];
      bool onBoundary = false;
      for(usize ax = 0; ax < 3 && !onBoundary; ax++)
      {
        const float32 c = vertStore[vertIndex * 3 + ax];
        onBoundary = (std::abs(c - lo[ax]) <= tol) || (std::abs(c - hi[ax]) <= tol);
      }
      INFO("exterior triangle " << i << " corner " << corner << " (vertex " << vertIndex << ") is not on the volume boundary: (" << vertStore[vertIndex * 3 + 0] << ", " << vertStore[vertIndex * 3 + 1]
                                << ", " << vertStore[vertIndex * 3 + 2] << ")");
      REQUIRE(onBoundary);
    }
  }
}

/**
 * @brief Runs M3C on Small IN100 data and verifies the generated mesh and transfers.
 * @param repairWinding True to run the triangle-winding repair pass.
 * @param outputName Optional manual-output file name.
 */
void RunM3C(bool repairWinding, [[maybe_unused]] const std::string& outputName)
{
  unit_test::LoadPlugins();

  // The QuickSurfaceMesh fixture supplies a segmented Small IN100 volume.
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "quick_surface_mesh_test_v3.tar.gz", "quick_surface_mesh_test_v3");
  auto baseDataFilePath = fs::path(fmt::format("{}/quick_surface_mesh_test_v3/quick_surface_mesh_test_v3.dream3d", nx::core::unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);

  DataPath gridGeomDataPath({k_DataContainer});
  DataPath featureIdsDataPath({k_DataContainer, k_CellData, k_FeatureIds});

  DataPath cellDataPath({k_DataContainer, k_CellData});
  DataPath featureDataPath({k_DataContainer, k_CellFeatureData});

  DataPath computedTriangleGeomPath({"Computed M3C Mesh"});
  DataPath vertexGroupDataPath = computedTriangleGeomPath.createChildPath(k_VertexDataGroupName);
  DataPath faceGroupDataPath = computedTriangleGeomPath.createChildPath(k_FaceDataGroupName);

  // Transfer every cell and feature array to exercise both transfer paths.
  MultiArraySelectionParameter::ValueType selectedCellArrayPaths;
  for(const auto& [id, child] : dataStructure.getDataRefAs<AttributeMatrix>(cellDataPath))
  {
    selectedCellArrayPaths.push_back(cellDataPath.createChildPath(child->getName()));
  }
  MultiArraySelectionParameter::ValueType selectedFeatureArrayPaths;
  for(const auto& [id, child] : dataStructure.getDataRefAs<AttributeMatrix>(featureDataPath))
  {
    selectedFeatureArrayPaths.push_back(featureDataPath.createChildPath(child->getName()));
  }

  {
    Arguments args;
    M3CSurfaceMeshingFilter filter;

    args.insertOrAssign(M3CSurfaceMeshingFilter::k_RepairTriangleWinding_Key, std::make_any<bool>(repairWinding));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(gridGeomDataPath));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(featureIdsDataPath));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(selectedCellArrayPaths));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_SelectedFeatureDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(selectedFeatureArrayPaths));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(computedTriangleGeomPath));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_VertexDataGroupName_Key, std::make_any<std::string>(k_VertexDataGroupName));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_NodeTypesArrayName_Key, std::make_any<std::string>(k_NodeTypeArrayName));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_FaceDataGroupName_Key, std::make_any<std::string>(k_FaceDataGroupName));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_FaceLabelsArrayName_Key, std::make_any<std::string>(k_FaceLabelsWithSpaces));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)
    unit_test::RequireAutomaticCreateArrayActions(preflightResult.output_actions, 2 + selectedCellArrayPaths.size() + selectedFeatureArrayPaths.size());
    std::vector<DataPath> expectedArrayPaths = {vertexGroupDataPath.createChildPath(k_NodeTypeArrayName), faceGroupDataPath.createChildPath(k_FaceLabelsWithSpaces)};
    for(const auto& path : selectedCellArrayPaths)
    {
      expectedArrayPaths.push_back(faceGroupDataPath.createChildPath(path.getTargetName()));
    }
    for(const auto& path : selectedFeatureArrayPaths)
    {
      expectedArrayPaths.push_back(faceGroupDataPath.createChildPath(path.getTargetName()));
    }
    unit_test::RequireAutomaticCreateArrayActions(preflightResult.output_actions, expectedArrayPaths);

    auto executeResult = ExecuteDispatchedFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

#ifdef SIMPLNX_WRITE_TEST_OUTPUT
    WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/{}", unit_test::k_BinaryTestOutputDir, outputName)));
#endif
  }

  // Structural checks establish basic validity without depending on an exemplar.
  TriangleGeom& triangleGeom = dataStructure.getDataRefAs<TriangleGeom>(computedTriangleGeomPath);
  auto& triStore = triangleGeom.getFaces()->getDataStoreRef();
  auto& vertStore = triangleGeom.getVertices()->getDataStoreRef();

  const usize numTriangles = triangleGeom.getNumberOfFaces();
  const usize numVertices = triangleGeom.getNumberOfVertices();
  REQUIRE(numTriangles > 0);
  REQUIRE(numVertices > 0);

  // FaceLabels and NodeTypes must use the triangle and vertex tuple counts.
  const auto& faceLabels = dataStructure.getDataRefAs<Int32ArrayType>(faceGroupDataPath.createChildPath(k_FaceLabelsWithSpaces));
  const auto& nodeTypes = dataStructure.getDataRefAs<Int8ArrayType>(vertexGroupDataPath.createChildPath(k_NodeTypeArrayName));
  REQUIRE(RequireTupleCount(faceLabels.getNumberOfTuples()) == numTriangles);
  REQUIRE(faceLabels.getNumberOfComponents() == 2);
  REQUIRE(RequireTupleCount(nodeTypes.getNumberOfTuples()) == numVertices);

  // The output convention puts the smaller feature identifier in component 0.
  const auto& faceLabelsStore = faceLabels.getDataStoreRef();
  for(usize i = 0; i < numTriangles; i++)
  {
    REQUIRE(faceLabelsStore[i * 2] <= faceLabelsStore[i * 2 + 1]);
  }

  // Each face stores transferred values for both sides of its interface.
  auto checkTransferred = [&](const std::vector<DataPath>& selectedPaths) {
    for(const auto& sourcePath : selectedPaths)
    {
      const auto& source = dataStructure.getDataRefAs<IDataArray>(sourcePath);
      DataPath transferredPath = faceGroupDataPath.createChildPath(sourcePath.getTargetName());
      const auto* transferredPtr = dataStructure.getDataAs<IDataArray>(transferredPath);
      REQUIRE(transferredPtr != nullptr);
      REQUIRE(RequireTupleCount(transferredPtr->getNumberOfTuples()) == numTriangles);
      REQUIRE(transferredPtr->getNumberOfComponents() == 2 * source.getNumberOfComponents());
    }
  };
  checkTransferred(selectedCellArrayPaths);
  checkTransferred(selectedFeatureArrayPaths);

  for(usize i = 0; i < numTriangles; i++)
  {
    for(usize v = 0; v < 3; v++)
    {
      REQUIRE(triStore[i * 3 + v] < numVertices);
    }
  }
  (void)vertStore;

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace

TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Default", "[SimplnxCore][M3CSurfaceMeshingFilter]")
{
  RunM3C(false, "M3CSurfaceMeshingFilterTest.dream3d");
}

TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Winding", "[SimplnxCore][M3CSurfaceMeshingFilter]")
{
  RunM3C(true, "M3CSurfaceMeshingFilterTest_Winding.dream3d");
}

namespace
{
/**
 * @brief Runs M3C on a generated label volume and verifies mesh integrity.
 * @tparam LabelFuncT Specifies the coordinate-to-feature callable type.
 * @param xDim Number of cells on the X axis.
 * @param yDim Number of cells on the Y axis.
 * @param zDim Number of cells on the Z axis.
 * @param labeler Returns a feature identifier for each cell coordinate.
 * @param outputName Optional manual-output file name.
 *
 * Small generated volumes exercise selected marching-square configurations
 * without an external data file.
 */
template <typename LabelFuncT>
void RunM3COnToy(usize xDim, usize yDim, usize zDim, const LabelFuncT& labeler, [[maybe_unused]] const std::string& outputName)
{
  unit_test::LoadPlugins();

  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "ImageGeometry");
  imageGeomPtr->setDimensions({xDim, yDim, zDim});
  REQUIRE(imageGeomPtr->setSpacing({1.0f, 1.0f, 1.0f}).valid());
  REQUIRE(imageGeomPtr->setOrigin({0.0f, 0.0f, 0.0f}).valid());

  const std::vector<usize> tupleDims = {zDim, yDim, xDim};
  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "Cell Data", TupleShapeType::FromStorage(tupleDims), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);

  auto* featureIdsPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, "FeatureIds", tupleDims, std::vector<usize>{1}, cellAmPtr->getId());
  auto& fidStore = featureIdsPtr->getDataStoreRef();
  usize idx = 0;
  for(usize z = 0; z < zDim; z++)
  {
    for(usize y = 0; y < yDim; y++)
    {
      for(usize x = 0; x < xDim; x++)
      {
        fidStore[idx++] = labeler(x, y, z);
      }
    }
  }

  DataPath gridGeomDataPath({"ImageGeometry"});
  DataPath featureIdsDataPath({"ImageGeometry", "Cell Data", "FeatureIds"});
  DataPath computedTriangleGeomPath({"Computed M3C Mesh"});

  Arguments args;
  M3CSurfaceMeshingFilter filter;
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_RepairTriangleWinding_Key, std::make_any<bool>(true));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(gridGeomDataPath));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(featureIdsDataPath));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(computedTriangleGeomPath));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_VertexDataGroupName_Key, std::make_any<std::string>(k_VertexDataGroupName));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_NodeTypesArrayName_Key, std::make_any<std::string>(k_NodeTypeArrayName));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_FaceDataGroupName_Key, std::make_any<std::string>(k_FaceDataGroupName));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_FaceLabelsArrayName_Key, std::make_any<std::string>(k_FaceLabelsWithSpaces));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  DataStructure preview = dataStructure;
  const auto applied = preflightResult.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto* pendingPtr = preview.getDataAs<TriangleGeom>(computedTriangleGeomPath);
  REQUIRE(pendingPtr != nullptr);
  CHECK_FALSE(pendingPtr->getVerticesRef().getNumberOfTuples().has_value());
  CHECK_FALSE(pendingPtr->getFacesRef().getNumberOfTuples().has_value());
  for(const auto* matrixPtr : {pendingPtr->getVertexAttributeMatrix(), pendingPtr->getFaceAttributeMatrix()})
  {
    REQUIRE(matrixPtr != nullptr);
    CHECK_FALSE(matrixPtr->getNumberOfTuples().has_value());
    for(const auto& [id, object] : *matrixPtr)
    {
      const auto* arrayPtr = dynamic_cast<const IDataArray*>(object.get());
      REQUIRE(arrayPtr != nullptr);
      CHECK_FALSE(arrayPtr->getNumberOfTuples().has_value());
    }
  }

  auto executeResult = ExecuteDispatchedFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  TriangleGeom& triangleGeom = dataStructure.getDataRefAs<TriangleGeom>(computedTriangleGeomPath);
  auto& triStore = triangleGeom.getFaces()->getDataStoreRef();
  const usize numTriangles = triangleGeom.getNumberOfFaces();
  const usize numVertices = triangleGeom.getNumberOfVertices();
  REQUIRE(numTriangles > 0);
  REQUIRE(numVertices > 0);
  for(usize i = 0; i < numTriangles; i++)
  {
    for(usize v = 0; v < 3; v++)
    {
      REQUIRE(triStore[i * 3 + v] < numVertices);
    }
  }

  // Unit spacing and zero origin put vertices inside the padded range [-1, dimension].
  // A one-cell coordinate offset would exceed the upper limit.
  auto& vertStore = triangleGeom.getVertices()->getDataStoreRef();
  const float32 dimF[3] = {static_cast<float32>(xDim), static_cast<float32>(yDim), static_cast<float32>(zDim)};
  for(usize i = 0; i < numVertices; i++)
  {
    for(usize c = 0; c < 3; c++)
    {
      REQUIRE(vertStore[i * 3 + c] >= -1.0f);
      REQUIRE(vertStore[i * 3 + c] <= dimF[c]);
    }
  }

  CheckMeshIntegrity(dataStructure, computedTriangleGeomPath, computedTriangleGeomPath.createChildPath(k_FaceDataGroupName).createChildPath(k_FaceLabelsWithSpaces),
                     computedTriangleGeomPath.createChildPath(k_VertexDataGroupName).createChildPath(k_NodeTypeArrayName));

#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/{}", unit_test::k_BinaryTestOutputDir, outputName)));
#endif
}

int32 TripleLineFeatureId(usize x, usize y, usize split)
{
  if(x < split)
  {
    return 1;
  }
  return y < split ? 2 : 3;
}
} // namespace

// Issue #1874. Candidate node IDs can exceed INT32_MAX even for a cube with only four edges.
TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Large node IDs", "[SimplnxCore][M3CSurfaceMeshingFilter]")
{
  const int64 last = GENERATE(2147483647LL, 2147483648LL, 4294967296LL);
  const auto carried = m3c_detail::TriangulateForTesting({last - 3, last - 2, last - 1, last});
  CAPTURE(last);
  CHECK(carried == std::array<int64, 4>{last, last, last, last});
}

// Every checkerboard square has alternating corners and square index 15.
// This fixture runs treat_anomaly() on each effective square and detects a null-neighbor failure.
TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Toy Checkerboard Saddle", "[SimplnxCore][M3CSurfaceMeshingFilter]")
{
  RunM3COnToy(8, 8, 8, [](usize x, usize y, usize z) -> int32 { return static_cast<int32>(((x + y + z) & 1U) + 1); }, "M3CSurfaceMeshingFilterTest_Checkerboard.dream3d");
}

// The repeating 2-cubed pattern contains eight labels.
// Its squares include four-corner quad points with square index 19 and triple-line configurations.
TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Toy Octant Quad Points", "[SimplnxCore][M3CSurfaceMeshingFilter]")
{
  RunM3COnToy(8, 8, 8, [](usize x, usize y, usize z) -> int32 { return static_cast<int32>(1 + (x & 1U) + 2 * (y & 1U) + 4 * (z & 1U)); }, "M3CSurfaceMeshingFilterTest_Octant.dream3d");
}

// Three regions meet along a vertical line in this L-shaped split.
// The fixture produces triple-line square indices 7, 11, 13, and 14.
TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Toy Triple Line", "[SimplnxCore][M3CSurfaceMeshingFilter]")
{
  RunM3COnToy(8, 8, 8, [](usize x, usize y, usize /*z*/) -> int32 { return TripleLineFeatureId(x, y, 4); }, "M3CSurfaceMeshingFilterTest_TripleLine.dream3d");
}

// One isolated interior voxel produces each single-corner binary rotation.
// The related square indices are 3, 6, 9, and 12.
TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Toy Single Voxel Inclusion", "[SimplnxCore][M3CSurfaceMeshingFilter]")
{
  RunM3COnToy(8, 8, 8, [](usize x, usize y, usize z) -> int32 { return (x == 4 && y == 4 && z == 4) ? 2 : 1; }, "M3CSurfaceMeshingFilterTest_Inclusion.dream3d");
}

// The interleaved three-label tiling has different labels across every edge.
// Exactly one diagonal matches, which produces square indices 17 and 18.
TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Toy Interleaved Diagonal", "[SimplnxCore][M3CSurfaceMeshingFilter]")
{
  RunM3COnToy(
      8, 8, 8,
      [](usize x, usize y, usize /*z*/) -> int32 {
        if(y % 2 == 0)
        {
          return x % 2 == 0 ? 1 : 2;
        }
        return x % 2 == 0 ? 3 : 1;
      },
      "M3CSurfaceMeshingFilterTest_Interleaved.dream3d");
}

#if SIMPLNX_TEST_ALGORITHM_PATH == 1
namespace
{
const DataPath k_ParityGeomPath({"Parity Image"});
const DataPath k_ParityCellDataPath = k_ParityGeomPath.createChildPath("Cell Data");
const DataPath k_ParityFeatureDataPath = k_ParityGeomPath.createChildPath("Feature Data");
const DataPath k_ParityFeatureIdsPath = k_ParityCellDataPath.createChildPath("FeatureIds");
const DataPath k_ParityCellVectorsPath = k_ParityCellDataPath.createChildPath("CellVectors");
const DataPath k_ParityFeatureValuesPath = k_ParityFeatureDataPath.createChildPath("FeatureValues");
const DataPath k_ParityMeshPath({"Parity Mesh"});
const DataPath k_ParityFacesPath = k_ParityMeshPath.createChildPath(TriangleGeom::k_SharedFacesListName);
const DataPath k_ParityVerticesPath = k_ParityMeshPath.createChildPath(TriangleGeom::k_SharedVertexListName);
const DataPath k_ParityNodeTypesPath = k_ParityMeshPath.createChildPath(k_VertexDataGroupName).createChildPath(k_NodeTypeArrayName);
const DataPath k_ParityFaceLabelsPath = k_ParityMeshPath.createChildPath(k_FaceDataGroupName).createChildPath(k_FaceLabelsWithSpaces);
const DataPath k_ParityCellOutputPath = k_ParityMeshPath.createChildPath(k_FaceDataGroupName).createChildPath("CellVectors");
const DataPath k_ParityFeatureOutputPath = k_ParityMeshPath.createChildPath(k_FaceDataGroupName).createChildPath("FeatureValues");

/**
 * @brief Builds deterministic M3C input and transfer arrays for algorithm parity tests.
 * @param useConfiguredCellStores True to create cell arrays with configured OOC stores.
 * @return The populated parity DataStructure.
 */
DataStructure CreateM3CParityData(bool useConfiguredCellStores)
{
  constexpr usize k_Dim = 8;
  constexpr usize k_CellCount = k_Dim * k_Dim * k_Dim;
  const ShapeType tupleShape = {k_Dim, k_Dim, k_Dim};

  DataStructure dataStructure;
  auto* imageGeom = ImageGeom::Create(dataStructure, k_ParityGeomPath.getTargetName());
  REQUIRE(imageGeom != nullptr);
  imageGeom->setDimensions({k_Dim, k_Dim, k_Dim});
  REQUIRE(imageGeom->setSpacing({1.0F, 1.0F, 1.0F}).valid());
  REQUIRE(imageGeom->setOrigin({0.0F, 0.0F, 0.0F}).valid());
  auto* cellData = AttributeMatrix::Create(dataStructure, k_ParityCellDataPath.getTargetName(), TupleShapeType::FromStorage(tupleShape), imageGeom->getId());
  auto* featureData = AttributeMatrix::Create(dataStructure, k_ParityFeatureDataPath.getTargetName(), TupleShapeType({4}), imageGeom->getId());
  REQUIRE(cellData != nullptr);
  REQUIRE(featureData != nullptr);
  imageGeom->setCellData(*cellData);

  std::shared_ptr<AbstractDataStore<int32>> featureIdsStore;
  std::shared_ptr<AbstractDataStore<int32>> cellVectorsStore;
  if(useConfiguredCellStores)
  {
    featureIdsStore = data_store_utilities::CreateDataStore<int32>(dataStructure, k_ParityFeatureIdsPath, tupleShape, {1});
    cellVectorsStore = data_store_utilities::CreateDataStore<int32>(dataStructure, k_ParityCellVectorsPath, tupleShape, {2});
  }
  else
  {
    featureIdsStore = std::make_shared<Int32DataStoreType>(tupleShape, ShapeType{1}, std::optional<int32>{});
    cellVectorsStore = std::make_shared<Int32DataStoreType>(tupleShape, ShapeType{2}, std::optional<int32>{});
  }
  auto* featureIds = Int32ArrayType::Create(dataStructure, k_ParityFeatureIdsPath.getTargetName(), featureIdsStore, cellData->getId());
  auto* cellVectors = Int32ArrayType::Create(dataStructure, k_ParityCellVectorsPath.getTargetName(), cellVectorsStore, cellData->getId());
  auto* featureValues = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, k_ParityFeatureValuesPath.getTargetName(), {4}, {1}, featureData->getId());
  REQUIRE(featureIds != nullptr);
  REQUIRE(cellVectors != nullptr);
  REQUIRE(featureValues != nullptr);

  std::array<int32, k_CellCount> featureIdValues{};
  std::array<int32, k_CellCount * 2> cellVectorValues{};
  usize index = 0;
  for(usize z = 0; z < k_Dim; z++)
  {
    for(usize y = 0; y < k_Dim; y++)
    {
      for(usize x = 0; x < k_Dim; x++)
      {
        featureIdValues[index] = TripleLineFeatureId(x, y, 4);
        cellVectorValues[index * 2] = static_cast<int32>(index);
        cellVectorValues[index * 2 + 1] = static_cast<int32>(1000 + index);
        index++;
      }
    }
  }
  const std::array<float32, 4> featureValueBuffer = {0.0F, 1.25F, 2.5F, 3.75F};
  auto featureIdsWriteResult = featureIds->getDataStoreRef().copyFromBuffer(0, featureIdValues);
  SIMPLNX_RESULT_REQUIRE_VALID(featureIdsWriteResult);
  auto cellVectorsWriteResult = cellVectors->getDataStoreRef().copyFromBuffer(0, cellVectorValues);
  SIMPLNX_RESULT_REQUIRE_VALID(cellVectorsWriteResult);
  auto featureValuesWriteResult = featureValues->getDataStoreRef().copyFromBuffer(0, featureValueBuffer);
  SIMPLNX_RESULT_REQUIRE_VALID(featureValuesWriteResult);
  return dataStructure;
}

/**
 * @brief Creates M3C arguments for algorithm and storage parity tests.
 * @return Configured arguments with cell and feature transfer arrays.
 */
Arguments CreateM3CParityArguments()
{
  Arguments args;
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_RepairTriangleWinding_Key, std::make_any<bool>(true));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(k_ParityGeomPath));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(k_ParityFeatureIdsPath));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>({k_ParityCellVectorsPath}));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_SelectedFeatureDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>({k_ParityFeatureValuesPath}));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(k_ParityMeshPath));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_VertexDataGroupName_Key, std::make_any<std::string>(k_VertexDataGroupName));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_NodeTypesArrayName_Key, std::make_any<std::string>(k_NodeTypeArrayName));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_FaceDataGroupName_Key, std::make_any<std::string>(k_FaceDataGroupName));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_FaceLabelsArrayName_Key, std::make_any<std::string>(k_FaceLabelsWithSpaces));
  return args;
}

/**
 * @brief Executes one selected M3C algorithm path and verifies mesh integrity.
 * @param dataStructure Contains parity input and receives the mesh.
 * @param scope Selects and verifies the algorithm path.
 */
void ExecuteM3CParityCase(DataStructure& dataStructure, AlgorithmTestScope& scope)
{
  M3CSurfaceMeshingFilter filter;
  const Arguments args = CreateM3CParityArguments();
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  CheckMeshIntegrity(dataStructure, k_ParityMeshPath, k_ParityFaceLabelsPath, k_ParityNodeTypesPath);
}
} // namespace

#endif

TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: SIMPL Backwards Compatibility", "[SimplnxCore][M3CSurfaceMeshingFilter][BackwardsCompatibility]")
{
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / "6_5" / "M3CSurfaceMeshingFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<M3CSurfaceMeshingFilter>::uuid);
  CHECK(args.value<DataPath>(M3CSurfaceMeshingFilter::k_GridGeometryDataPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<DataPath>(M3CSurfaceMeshingFilter::k_FeatureIdsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(M3CSurfaceMeshingFilter::k_CreatedTriangleGeometryPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<std::string>(M3CSurfaceMeshingFilter::k_VertexDataGroupName_Key) == "TestName");
  CHECK(args.value<std::string>(M3CSurfaceMeshingFilter::k_NodeTypesArrayName_Key) == "TestName");
  CHECK(args.value<std::string>(M3CSurfaceMeshingFilter::k_FaceDataGroupName_Key) == "TestName");
  CHECK(args.value<std::string>(M3CSurfaceMeshingFilter::k_FaceLabelsArrayName_Key) == "TestName");
}

namespace
{
// The golden exemplar comes from this filter, so it detects output changes but
// cannot establish correctness independently. CheckMeshIntegrity() supplies
// independent structural invariants for the same output.
const fs::path k_ExemplarFile = fs::path(nx::core::unit_test::k_TestFilesDir.view()) / "M3CSurfaceMeshingExemplar_v2" / "M3CSurfaceMeshingExemplar_v2.dream3d";
const DataPath k_ExemplarMeshPath({"Computed M3C Mesh"});

/**
 * @brief Runs M3C with winding repair on an already loaded Small IN100 input.
 * @param dataStructure Contains the input and receives k_ExemplarMeshPath.
 */
void RunM3COnSmallIn100(DataStructure& dataStructure)
{
  Arguments args;
  M3CSurfaceMeshingFilter filter;
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_RepairTriangleWinding_Key, std::make_any<bool>(true));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(DataPath({k_DataContainer})));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({k_DataContainer, k_CellData, k_FeatureIds})));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(k_ExemplarMeshPath));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_VertexDataGroupName_Key, std::make_any<std::string>(k_VertexDataGroupName));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_NodeTypesArrayName_Key, std::make_any<std::string>(k_NodeTypeArrayName));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_FaceDataGroupName_Key, std::make_any<std::string>(k_FaceDataGroupName));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_FaceLabelsArrayName_Key, std::make_any<std::string>(k_FaceLabelsWithSpaces));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)
  auto executeResult = ExecuteDispatchedFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
}

/**
 * @brief Loads the Small IN100 input from the extracted QuickSurfaceMesh fixture.
 * @return The loaded DataStructure.
 */
DataStructure LoadSmallIn100Input()
{
  auto inputPath = fs::path(fmt::format("{}/quick_surface_mesh_test_v3/quick_surface_mesh_test_v3.dream3d", nx::core::unit_test::k_TestFilesDir));
  return unit_test::LoadDataStructure(inputPath);
}
} // namespace

TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Preflight Error Paths", "[SimplnxCore][M3CSurfaceMeshingFilter]")
{
  unit_test::LoadPlugins();

  // Error -90201 requires selected cell arrays to match the geometry cell count.
  SECTION("Cell transfer array tuple mismatch -> error -90201")
  {
    DataStructure dataStructure;
    auto* imageGeomPtr = ImageGeom::Create(dataStructure, "ImageGeometry");
    imageGeomPtr->setDimensions({2, 2, 2});
    REQUIRE(imageGeomPtr->setSpacing({1.0f, 1.0f, 1.0f}).valid());
    REQUIRE(imageGeomPtr->setOrigin({0.0f, 0.0f, 0.0f}).valid());
    auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "Cell Data", TupleShapeType({2, 2, 2}), imageGeomPtr->getId());
    imageGeomPtr->setCellData(*cellAmPtr);
    Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, "FeatureIds", std::vector<usize>{2, 2, 2}, std::vector<usize>{1}, cellAmPtr->getId());
    // This transfer array has five tuples, while FeatureIds has eight.
    auto* badAmPtr = AttributeMatrix::Create(dataStructure, "Bad", TupleShapeType({5}), imageGeomPtr->getId());
    Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, "BadArray", std::vector<usize>{5}, std::vector<usize>{1}, badAmPtr->getId());

    Arguments args;
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(DataPath({"ImageGeometry"})));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"ImageGeometry", "Cell Data", "FeatureIds"})));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(DataPath({"Mesh"})));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_VertexDataGroupName_Key, std::make_any<std::string>("Vertex Data"));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_NodeTypesArrayName_Key, std::make_any<std::string>("NodeTypes"));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_FaceDataGroupName_Key, std::make_any<std::string>("Face Data"));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_FaceLabelsArrayName_Key, std::make_any<std::string>("FaceLabels"));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>({DataPath({"ImageGeometry", "Bad", "BadArray"})}));

    M3CSurfaceMeshingFilter filter;
    auto preflightResult = filter.preflight(dataStructure, args);
    REQUIRE(preflightResult.output_actions.invalid());
    bool has90201 = false;
    for(const auto& err : preflightResult.output_actions.errors())
    {
      if(err.code == -90201)
      {
        has90201 = true;
      }
    }
    REQUIRE(has90201);
  }

  // M3C node coordinates require uniform cell spacing, so preflight rejects RectGridGeom input.
  SECTION("RectGrid geometry -> preflight fails")
  {
    DataStructure dataStructure;
    auto* rectGridPtr = RectGridGeom::Create(dataStructure, "RectGrid");
    rectGridPtr->setDimensions({2, 2, 2});
    const char* axes[3] = {"xBounds", "yBounds", "zBounds"};
    Float32ArrayType* bounds[3];
    for(int32 a = 0; a < 3; a++)
    {
      bounds[a] = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, axes[a], std::vector<usize>{3}, std::vector<usize>{1}, rectGridPtr->getId());
      bounds[a]->setValue(0, 0.0f);
      bounds[a]->setValue(1, 1.0f);
      bounds[a]->setValue(2, 2.0f);
    }
    const auto boundsResult = rectGridPtr->setBounds(bounds[0], bounds[1], bounds[2]);
    SIMPLNX_RESULT_REQUIRE_VALID(boundsResult);
    auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "Cell Data", TupleShapeType({2, 2, 2}), rectGridPtr->getId());
    rectGridPtr->setCellData(*cellAmPtr);
    Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, "FeatureIds", std::vector<usize>{2, 2, 2}, std::vector<usize>{1}, cellAmPtr->getId());

    Arguments args;
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(DataPath({"RectGrid"})));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"RectGrid", "Cell Data", "FeatureIds"})));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(DataPath({"Mesh"})));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_VertexDataGroupName_Key, std::make_any<std::string>("Vertex Data"));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_NodeTypesArrayName_Key, std::make_any<std::string>("NodeTypes"));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_FaceDataGroupName_Key, std::make_any<std::string>("Face Data"));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_FaceLabelsArrayName_Key, std::make_any<std::string>("FaceLabels"));

    M3CSurfaceMeshingFilter filter;
    auto preflightResult = filter.preflight(dataStructure, args);
    REQUIRE(preflightResult.output_actions.invalid());
  }
}

// Hidden test: regenerate the exemplar .dream3d from the current output. Run explicitly with the tag
// [.][M3CGenerateExemplar], then upload the file to the DREAM3D Data_Archive.
// PROVENANCE TRIPWIRE - read before using this.
//
// This hidden helper writes an M3C mesh to disk. It must NOT be used to recreate a golden mesh that
// M3C is then tested against. Doing so builds a circular oracle: the "expected" output is whatever
// this filter last produced, so any future defect that changes the mesh is simply re-baselined as
// correct. That is precisely how the half-cell offset and the ghost-shell surface survived - the
// retired exemplar had frozen both, and every byte-for-byte comparison against it passed.
//
// M3C is validated instead by properties derived from the input geometry alone (see
// CheckMeshIntegrity and CheckMeshWithinVolume), which fail on a wrong mesh rather than adopting it.
// If a stored mesh is ever genuinely needed - for cross-version diffing, say - it must be validated
// by those invariants first, and its provenance recorded.
TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Generate Exemplar", "[.][M3CGenerateExemplar]")
{
  unit_test::LoadPlugins();
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "quick_surface_mesh_test_v3.tar.gz", "quick_surface_mesh_test_v3");

  DataStructure dataStructure = LoadSmallIn100Input();
  RunM3COnSmallIn100(dataStructure);

  // Remove input and QuickSurfaceMesh exemplars so this archive contains only M3C output.
  for(DataObject* topLevelPtr : dataStructure.getTopLevelData())
  {
    if(topLevelPtr->getName() != k_ExemplarMeshPath.getTargetName())
    {
      dataStructure.removeData(topLevelPtr->getId());
    }
  }
  fs::create_directories(k_ExemplarFile.parent_path());
  WriteTestDataStructure(dataStructure, k_ExemplarFile);
}

TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Small IN100 structural validation", "[SimplnxCore][M3CSurfaceMeshingFilter]")
{
  unit_test::LoadPlugins();
  // Only the INPUT dataset is needed. The M3CSurfaceMeshingExemplar_v2 archive is no longer read -
  // see the note below on why the golden comparison was replaced.
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "quick_surface_mesh_test_v3.tar.gz", "quick_surface_mesh_test_v3");

  DataStructure dataStructure = LoadSmallIn100Input();
  RunM3COnSmallIn100(dataStructure);

  const DataPath faceLabelsPath = k_ExemplarMeshPath.createChildPath(k_FaceDataGroupName).createChildPath(k_FaceLabelsWithSpaces);
  const DataPath nodeTypesPath = k_ExemplarMeshPath.createChildPath(k_VertexDataGroupName).createChildPath(k_NodeTypeArrayName);

  // Validated against first-principles invariants rather than a stored golden mesh.
  //
  // The previous version of this test compared vertices, faces, FaceLabels and NodeTypes byte for
  // byte against M3CSurfaceMeshingExemplar_v2. That exemplar was generated by this filter while it
  // still placed roughly half of every mesh outside the source volume, so it cannot be used to
  // validate the corrected output. Regenerating it from the fixed filter and then testing the fixed
  // filter against it would be a circular oracle - it would pin whatever the code happens to emit
  // rather than establish that the emitted mesh is right.
  //
  // The checks below are derived from the input geometry alone and would have FAILED on the old
  // behaviour, so they validate the mesher rather than freeze it.
  CheckMeshIntegrity(dataStructure, k_ExemplarMeshPath, faceLabelsPath, nodeTypesPath);
  CheckMeshWithinVolume(dataStructure, k_ExemplarMeshPath, faceLabelsPath, DataPath({k_DataContainer}));

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Mesh lies within the source volume", "[SimplnxCore][M3CSurfaceMeshingFilter]")
{
  unit_test::LoadPlugins();

  // Every cell is its own Feature, so interfaces exist along all three axes and no axis can pass by
  // accident. A non-unit spacing and a non-zero origin are used deliberately: the two defects this
  // guards against were a half-CELL offset and a one-CELL overhang, either of which would be masked
  // by the common origin=0, spacing=1 case where those magnitudes coincide with round numbers.
  auto [dimX, dimY, dimZ] = GENERATE(std::make_tuple(2, 2, 2), std::make_tuple(3, 2, 4), std::make_tuple(2, 2, 1));
  const FloatVec3Type origin(10.0f, -5.0f, 2.5f);
  const FloatVec3Type spacing(0.25f, 2.0f, 0.5f);

  DYNAMIC_SECTION("dims " << dimX << "x" << dimY << "x" << dimZ)
  {
    DataStructure dataStructure;
    auto* imageGeomPtr = ImageGeom::Create(dataStructure, "ImageGeometry");
    imageGeomPtr->setUnits(IGeometry::LengthUnit::Micrometer);
    imageGeomPtr->setDimensions({static_cast<usize>(dimX), static_cast<usize>(dimY), static_cast<usize>(dimZ)});
    REQUIRE(imageGeomPtr->setSpacing(spacing).valid());
    REQUIRE(imageGeomPtr->setOrigin(origin).valid());
    const std::vector<usize> tupleShape = {static_cast<usize>(dimZ), static_cast<usize>(dimY), static_cast<usize>(dimX)};
    auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "Cell Data", TupleShapeType::FromStorage(tupleShape), imageGeomPtr->getId());
    imageGeomPtr->setCellData(*cellAmPtr);
    auto* featureIdsPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, "FeatureIds", tupleShape, std::vector<usize>{1}, cellAmPtr->getId());
    auto& featureIdsRef = featureIdsPtr->getDataStoreRef();
    for(usize i = 0; i < RequireTupleCount(featureIdsRef.getNumberOfTuples()); i++)
    {
      featureIdsRef[i] = static_cast<int32>(i) + 1;
    }

    M3CSurfaceMeshingFilter filter;
    Arguments args;
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_RepairTriangleWinding_Key, std::make_any<bool>(true));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(DataPath({"ImageGeometry"})));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"ImageGeometry", "Cell Data", "FeatureIds"})));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(k_ExemplarMeshPath));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_VertexDataGroupName_Key, std::make_any<std::string>(k_VertexDataGroupName));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_NodeTypesArrayName_Key, std::make_any<std::string>(k_NodeTypeArrayName));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_FaceDataGroupName_Key, std::make_any<std::string>(k_FaceDataGroupName));
    args.insertOrAssign(M3CSurfaceMeshingFilter::k_FaceLabelsArrayName_Key, std::make_any<std::string>(k_FaceLabelsWithSpaces));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = ExecuteDispatchedFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    const DataPath faceLabelsPath = k_ExemplarMeshPath.createChildPath(k_FaceDataGroupName).createChildPath(k_FaceLabelsWithSpaces);
    const DataPath nodeTypesPath = k_ExemplarMeshPath.createChildPath(k_VertexDataGroupName).createChildPath(k_NodeTypeArrayName);

    CheckMeshIntegrity(dataStructure, k_ExemplarMeshPath, faceLabelsPath, nodeTypesPath);
    CheckMeshWithinVolume(dataStructure, k_ExemplarMeshPath, faceLabelsPath, DataPath({"ImageGeometry"}));

    // The mesh must also REACH the volume boundary on every axis, not merely stay inside it. Without
    // this a mesher that collapsed everything to a point would satisfy the bounds check above.
    const auto& tri = dataStructure.getDataRefAs<TriangleGeom>(k_ExemplarMeshPath);
    CHECK(tri.getUnits() == IGeometry::LengthUnit::Micrometer);
    const auto& vertStore = tri.getVertices()->getDataStoreRef();
    const std::array<usize, 3> dims = {static_cast<usize>(dimX), static_cast<usize>(dimY), static_cast<usize>(dimZ)};
    for(usize ax = 0; ax < 3; ax++)
    {
      float32 minC = std::numeric_limits<float32>::max();
      float32 maxC = std::numeric_limits<float32>::lowest();
      for(usize i = 0; i < tri.getNumberOfVertices(); i++)
      {
        minC = std::min(minC, vertStore[i * 3 + ax]);
        maxC = std::max(maxC, vertStore[i * 3 + ax]);
      }
      const float32 expectedLo = origin[ax];
      const float32 expectedHi = origin[ax] + static_cast<float32>(dims[ax]) * spacing[ax];
      INFO("axis " << ax << " spans [" << minC << ", " << maxC << "], volume spans [" << expectedLo << ", " << expectedHi << "]");
      REQUIRE(minC == Approx(expectedLo));
      REQUIRE(maxC == Approx(expectedHi));
    }

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Single feature meshes exactly the bounding box", "[SimplnxCore][M3CSurfaceMeshingFilter]")
{
  unit_test::LoadPlugins();

  // A volume containing one Feature has no interior interfaces at all, so the entire mesh is the
  // exterior surface and must be exactly the bounding box of the volume - nothing inside it, nothing
  // outside it. That makes the expected answer fully hand-derivable, independent of any stored mesh.
  //
  // This is the case the ghost-shell defect distorted most visibly: with six distinct sentinels the
  // shell triangulated against itself and wrapped the box in extra surface.
  const FloatVec3Type origin(-1.0f, 3.0f, 0.5f);
  const FloatVec3Type spacing(2.0f, 0.5f, 1.5f);
  const usize dimX = 3;
  const usize dimY = 2;
  const usize dimZ = 2;

  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "ImageGeometry");
  imageGeomPtr->setDimensions({dimX, dimY, dimZ});
  REQUIRE(imageGeomPtr->setSpacing(spacing).valid());
  REQUIRE(imageGeomPtr->setOrigin(origin).valid());
  const std::vector<usize> tupleShape = {dimZ, dimY, dimX};
  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "Cell Data", TupleShapeType::FromStorage(tupleShape), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);
  auto* featureIdsPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, "FeatureIds", tupleShape, std::vector<usize>{1}, cellAmPtr->getId());
  auto& featureIdsRef = featureIdsPtr->getDataStoreRef();
  for(usize i = 0; i < RequireTupleCount(featureIdsRef.getNumberOfTuples()); i++)
  {
    featureIdsRef[i] = 1;
  }

  M3CSurfaceMeshingFilter filter;
  Arguments args;
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_RepairTriangleWinding_Key, std::make_any<bool>(true));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(DataPath({"ImageGeometry"})));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"ImageGeometry", "Cell Data", "FeatureIds"})));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(k_ExemplarMeshPath));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_VertexDataGroupName_Key, std::make_any<std::string>(k_VertexDataGroupName));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_NodeTypesArrayName_Key, std::make_any<std::string>(k_NodeTypeArrayName));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_FaceDataGroupName_Key, std::make_any<std::string>(k_FaceDataGroupName));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_FaceLabelsArrayName_Key, std::make_any<std::string>(k_FaceLabelsWithSpaces));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = ExecuteDispatchedFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const DataPath faceLabelsPath = k_ExemplarMeshPath.createChildPath(k_FaceDataGroupName).createChildPath(k_FaceLabelsWithSpaces);
  const auto& tri = dataStructure.getDataRefAs<TriangleGeom>(k_ExemplarMeshPath);
  const auto& vertStore = tri.getVertices()->getDataStoreRef();
  const auto& faceLabelStore = dataStructure.getDataRefAs<Int32ArrayType>(faceLabelsPath).getDataStoreRef();

  const std::array<float32, 3> lo = {origin[0], origin[1], origin[2]};
  const std::array<float32, 3> hi = {origin[0] + static_cast<float32>(dimX) * spacing[0], origin[1] + static_cast<float32>(dimY) * spacing[1], origin[2] + static_cast<float32>(dimZ) * spacing[2]};

  // With one feature every face must separate that feature from the outside.
  for(usize i = 0; i < tri.getNumberOfFaces(); i++)
  {
    INFO("triangle " << i << " FaceLabels (" << faceLabelStore[i * 2 + 0] << ", " << faceLabelStore[i * 2 + 1] << ")");
    REQUIRE(faceLabelStore[i * 2 + 0] == -1);
    REQUIRE(faceLabelStore[i * 2 + 1] == 1);
  }

  // Every vertex must lie on the surface of the bounding box - on at least one of the six planes -
  // and none may lie strictly inside it.
  constexpr float32 k_Tol = 1.0e-4f;
  for(usize i = 0; i < tri.getNumberOfVertices(); i++)
  {
    bool onBoundary = false;
    for(usize ax = 0; ax < 3 && !onBoundary; ax++)
    {
      const float32 c = vertStore[i * 3 + ax];
      onBoundary = (std::abs(c - lo[ax]) <= k_Tol) || (std::abs(c - hi[ax]) <= k_Tol);
    }
    INFO("vertex " << i << " (" << vertStore[i * 3 + 0] << ", " << vertStore[i * 3 + 1] << ", " << vertStore[i * 3 + 2] << ") is not on the bounding box");
    REQUIRE(onBoundary);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

namespace
{
// Portable environment-variable mutators. POSIX declares setenv()/unsetenv(), but MSVC does not,
// so plain std::getenv() is used for reads everywhere else in this repo while writes need this
// shim. MSVC's _putenv_s() removes a variable when given an empty string, which is the closest
// portable equivalent to unsetenv().
#ifdef _WIN32
void SetEnvVar(const std::string& name, const char* value)
{
  _putenv_s(name.c_str(), value != nullptr ? value : "");
}

void UnsetEnvVar(const std::string& name)
{
  _putenv_s(name.c_str(), "");
}
#else
void SetEnvVar(const std::string& name, const char* value)
{
  ::setenv(name.c_str(), value, 1);
}

void UnsetEnvVar(const std::string& name)
{
  ::unsetenv(name.c_str());
}
#endif

// Temporarily sets (or clears) an environment variable for the lifetime of the object, restoring
// whatever was there before on destruction. Used below to select M3C's sweep path, which is read
// once from the environment at the top of M3CSurfaceMeshing::operator()().
class ScopedEnvVar
{
public:
  ScopedEnvVar(std::string name, const char* value)
  : m_Name(std::move(name))
  {
    if(const char* previousPtr = std::getenv(m_Name.c_str()); previousPtr != nullptr)
    {
      m_HadPrevious = true;
      m_PreviousValue = previousPtr;
    }
    if(value != nullptr)
    {
      SetEnvVar(m_Name, value);
    }
    else
    {
      UnsetEnvVar(m_Name);
    }
  }

  ~ScopedEnvVar()
  {
    if(m_HadPrevious)
    {
      SetEnvVar(m_Name, m_PreviousValue.c_str());
    }
    else
    {
      UnsetEnvVar(m_Name);
    }
  }

  ScopedEnvVar(const ScopedEnvVar&) = delete;
  ScopedEnvVar(ScopedEnvVar&&) noexcept = delete;
  ScopedEnvVar& operator=(const ScopedEnvVar&) = delete;
  ScopedEnvVar& operator=(ScopedEnvVar&&) noexcept = delete;

private:
  std::string m_Name;
  bool m_HadPrevious = false;
  std::string m_PreviousValue;
};

const DataPath k_SweepPathTriGeomPath({"M3CSweepPathMesh"});

// Runs the flush-with-bottom cylinder (Task 1's shared test dataset) through M3C with the Bounding
// Box Skin option's 'Background-Backed Walls Only' mode enabled, forcing the sweep path selected by the two M3C_* environment variables (see
// M3CSurfaceMeshing::operator()()). Passing false/false for both selects the default parallel
// sliding-window path.
surface_meshing_test::MeshResult RunM3COmitSkinOnPath(bool wholeVolume, bool serial)
{
  const ScopedEnvVar wholeVolumeVar("M3C_WHOLE_VOLUME", wholeVolume ? "1" : nullptr);
  const ScopedEnvVar serialVar("M3C_SERIAL", serial ? "1" : nullptr);
  return surface_meshing_test::RunMesher<M3CSurfaceMeshingFilter>(surface_meshing_test::CreateCylinderInBox(true), k_SweepPathTriGeomPath, bounding_box_skin_mode::k_BackgroundBackedWallsOnly,
                                                                  [](Arguments&) {});
}
} // namespace

TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Bounding Box Skin agrees across sweep paths", "[SimplnxCore][M3CSurfaceMeshingFilter]")
{
  unit_test::LoadPlugins();

  // M3C's two serial paths (runEntireVolume and runWindowed(false)) are documented as byte-identical to
  // each other, including the exact triangulation. The default parallel path (runWindowed(true)) is
  // documented to produce byte-identical vertices, FaceLabels, and NodeTypes, but MAY legitimately
  // triangulate the same interfaces differently (the legacy per-cube loop triangulation depends on
  // cross-cube edge-flip propagation, which is inherently serial) -- so its Shared Faces List is not
  // compared for exact equality here. Confirm those same guarantees still hold with the Bounding Box
  // Skin option's 'Background-Backed Walls Only' mode enabled: the prune runs once, inside the shared
  // finalizeMesh(), after all three paths have produced their triangles/mCubeID vectors, so it should
  // not disturb this invariant either way.
  surface_meshing_test::MeshResult wholeVolumeResult = RunM3COmitSkinOnPath(/*wholeVolume*/ true, /*serial*/ false);
  surface_meshing_test::MeshResult serialWindowedResult = RunM3COmitSkinOnPath(/*wholeVolume*/ false, /*serial*/ true);
  surface_meshing_test::MeshResult parallelWindowedResult = RunM3COmitSkinOnPath(/*wholeVolume*/ false, /*serial*/ false);

  REQUIRE_NOTHROW(wholeVolumeResult.structure.getDataRefAs<TriangleGeom>(k_SweepPathTriGeomPath));
  REQUIRE_NOTHROW(serialWindowedResult.structure.getDataRefAs<TriangleGeom>(k_SweepPathTriGeomPath));
  REQUIRE_NOTHROW(parallelWindowedResult.structure.getDataRefAs<TriangleGeom>(k_SweepPathTriGeomPath));
  const auto& wholeVolumeGeom = wholeVolumeResult.structure.getDataRefAs<TriangleGeom>(k_SweepPathTriGeomPath);
  const auto& serialWindowedGeom = serialWindowedResult.structure.getDataRefAs<TriangleGeom>(k_SweepPathTriGeomPath);
  const auto& parallelWindowedGeom = parallelWindowedResult.structure.getDataRefAs<TriangleGeom>(k_SweepPathTriGeomPath);

  REQUIRE(wholeVolumeGeom.getNumberOfVertices() == serialWindowedGeom.getNumberOfVertices());
  REQUIRE(wholeVolumeGeom.getNumberOfVertices() == parallelWindowedGeom.getNumberOfVertices());
  REQUIRE(wholeVolumeGeom.getNumberOfFaces() == serialWindowedGeom.getNumberOfFaces());
  REQUIRE(wholeVolumeGeom.getNumberOfFaces() == parallelWindowedGeom.getNumberOfFaces());

  // Vertices (Shared Vertex List) must match exactly across all three paths.
  unit_test::CompareArrays<float32>(wholeVolumeGeom.getVertices(), serialWindowedGeom.getVertices());
  unit_test::CompareArrays<float32>(wholeVolumeGeom.getVertices(), parallelWindowedGeom.getVertices());

  // Shared Faces List: only the two serial paths are guaranteed to match exactly (see comment above).
  unit_test::CompareArrays<IGeometry::MeshIndexType>(wholeVolumeGeom.getFaces(), serialWindowedGeom.getFaces());

  // RunM3COmitSkinOnPath (via SurfaceMeshingTest::RunMesher) creates "FaceLabels" and "NodeTypes" --
  // NOT the nx::core::UnitTest::k_FaceLabelsWithSpaces ("Face Labels") / k_NodeTypeArrayName ("Node Type")
  // constants used elsewhere in this file for the SIMPL-compatibility/exemplar tests.
  const DataPath faceLabelsPath = wholeVolumeResult.face_labels_path;
  const DataPath nodeTypesPath = k_SweepPathTriGeomPath.createChildPath("Vertex Data").createChildPath("NodeTypes");

  // Face Labels must match exactly across all three paths.
  unit_test::CompareArrays<int32>(wholeVolumeResult.structure.getDataAs<IArray>(faceLabelsPath), serialWindowedResult.structure.getDataAs<IArray>(faceLabelsPath));
  unit_test::CompareArrays<int32>(wholeVolumeResult.structure.getDataAs<IArray>(faceLabelsPath), parallelWindowedResult.structure.getDataAs<IArray>(faceLabelsPath));

  // Node Types must match exactly across all three paths.
  unit_test::CompareArrays<int8>(wholeVolumeResult.structure.getDataAs<IArray>(nodeTypesPath), serialWindowedResult.structure.getDataAs<IArray>(nodeTypesPath));
  unit_test::CompareArrays<int8>(wholeVolumeResult.structure.getDataAs<IArray>(nodeTypesPath), parallelWindowedResult.structure.getDataAs<IArray>(nodeTypesPath));

  unit_test::CheckArraysInheritTupleDims(wholeVolumeResult.structure);
  unit_test::CheckArraysInheritTupleDims(serialWindowedResult.structure);
  unit_test::CheckArraysInheritTupleDims(parallelWindowedResult.structure);
}

namespace
{
const DataPath k_SharpEdgesTriGeomPath({"M3CSharpEdgesMesh"});
const DataPath k_SharpEdgesImageGeomPath({"ImageGeometry"});
const DataPath k_SharpEdgesFeatureIdsPath({"ImageGeometry", "Cell Data", "FeatureIds"});
const DataPath k_SharpEdgesFaceLabelsPath = k_SharpEdgesTriGeomPath.createChildPath(k_FaceDataGroupName).createChildPath(k_FaceLabelsWithSpaces);
const DataPath k_SharpEdgesNodeTypesPath = k_SharpEdgesTriGeomPath.createChildPath(k_VertexDataGroupName).createChildPath(k_NodeTypeArrayName);

// Builds an in-memory ImageGeom + FeatureIds volume from a labeling functor. Unlike RunM3COnToy this takes
// an arbitrary spacing and origin, so that a half-cell snap along one axis cannot be confused with one along
// another, and so that the floating-point arithmetic is exercised away from round numbers.
template <typename LabelFuncT>
DataStructure BuildToyVolume(const SizeVec3Type& dims, const FloatVec3Type& spacing, const FloatVec3Type& origin, const LabelFuncT& labeler)
{
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, k_SharpEdgesImageGeomPath.getTargetName());
  imageGeomPtr->setDimensions(dims);
  REQUIRE(imageGeomPtr->setSpacing(spacing).valid());
  REQUIRE(imageGeomPtr->setOrigin(origin).valid());
  const std::vector<usize> tupleShape = {dims[2], dims[1], dims[0]};
  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "Cell Data", TupleShapeType::FromStorage(tupleShape), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);
  auto* featureIdsPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, "FeatureIds", tupleShape, std::vector<usize>{1}, cellAmPtr->getId());
  auto& featureIdsRef = featureIdsPtr->getDataStoreRef();
  usize idx = 0;
  for(usize z = 0; z < dims[2]; z++)
  {
    for(usize y = 0; y < dims[1]; y++)
    {
      for(usize x = 0; x < dims[0]; x++)
      {
        featureIdsRef[idx++] = labeler(x, y, z);
      }
    }
  }
  return dataStructure;
}

// Runs M3C (winding repair on, Bounding Box Skin off) on the volume built by BuildToyVolume with the Sharp
// Bounding Box Edges option set as requested; the mesh is created at k_SharpEdgesTriGeomPath.
void RunM3CSharpEdges(DataStructure& dataStructure, bool sharpEdges)
{
  M3CSurfaceMeshingFilter filter;
  Arguments args;
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_RepairTriangleWinding_Key, std::make_any<bool>(true));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_BoundingBoxSkinMode_Key, std::make_any<ChoicesParameter::ValueType>(bounding_box_skin_mode::k_Off));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_SharpBoundingBoxEdges_Key, std::make_any<bool>(sharpEdges));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(k_SharpEdgesImageGeomPath));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(k_SharpEdgesFeatureIdsPath));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(k_SharpEdgesTriGeomPath));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_VertexDataGroupName_Key, std::make_any<std::string>(k_VertexDataGroupName));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_NodeTypesArrayName_Key, std::make_any<std::string>(k_NodeTypeArrayName));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_FaceDataGroupName_Key, std::make_any<std::string>(k_FaceDataGroupName));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_FaceLabelsArrayName_Key, std::make_any<std::string>(k_FaceLabelsWithSpaces));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = ExecuteDispatchedFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
}

// The bounding planes of an ImageGeom and a tolerance suited to its coordinate magnitudes (same reasoning as
// in CheckMeshWithinVolume).
struct VolumeBounds
{
  std::array<float32, 3> lo;
  std::array<float32, 3> hi;
  float32 tol;
};

VolumeBounds GetVolumeBounds(const DataStructure& dataStructure, const DataPath& imageGeomPath)
{
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(imageGeomPath));
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(imageGeomPath);
  const SizeVec3Type dims = imageGeom.getDimensions();
  const FloatVec3Type origin = imageGeom.getOrigin();
  const FloatVec3Type spacing = imageGeom.getSpacing();
  VolumeBounds bounds{};
  for(usize ax = 0; ax < 3; ax++)
  {
    bounds.lo[ax] = origin[ax];
    bounds.hi[ax] = origin[ax] + static_cast<float32>(dims[ax]) * spacing[ax];
  }
  const float32 maxSpacing = std::max({spacing[0], spacing[1], spacing[2]});
  const float32 maxMagnitude = std::max({std::abs(bounds.lo[0]), std::abs(bounds.lo[1]), std::abs(bounds.lo[2]), std::abs(bounds.hi[0]), std::abs(bounds.hi[1]), std::abs(bounds.hi[2])});
  bounds.tol = std::max(1.0e-4f * maxSpacing, 8.0f * std::numeric_limits<float32>::epsilon() * maxMagnitude);
  return bounds;
}

// Counts the exterior triangles (Face Label -1 on one side) whose three vertices do NOT all lie on one common
// bounding plane. Such a triangle bridges two walls: it is one of the 45 degree chamfer triangles M3C's
// marching-squares cases emit along the edges and at the corners of the bounding box. A box with sharp edges
// has none.
usize CountWallBridgingTriangles(const DataStructure& dataStructure, const DataPath& triGeomPath, const DataPath& faceLabelsPath, const DataPath& imageGeomPath)
{
  const VolumeBounds bounds = GetVolumeBounds(dataStructure, imageGeomPath);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(triGeomPath));
  const auto& tri = dataStructure.getDataRefAs<TriangleGeom>(triGeomPath);
  const auto& vertStore = tri.getVertices()->getDataStoreRef();
  const auto& triStore = tri.getFaces()->getDataStoreRef();
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(faceLabelsPath));
  const auto& faceLabelStore = dataStructure.getDataRefAs<Int32ArrayType>(faceLabelsPath).getDataStoreRef();

  usize numBridging = 0;
  for(usize i = 0; i < tri.getNumberOfFaces(); i++)
  {
    if(faceLabelStore[i * 2 + 0] != -1 && faceLabelStore[i * 2 + 1] != -1)
    {
      continue;
    }
    // Which of the six planes does EVERY vertex of this triangle lie on?
    bool sharesAPlane = false;
    for(usize ax = 0; ax < 3 && !sharesAPlane; ax++)
    {
      for(const float32 plane : {bounds.lo[ax], bounds.hi[ax]})
      {
        bool allOnPlane = true;
        for(usize corner = 0; corner < 3 && allOnPlane; corner++)
        {
          const usize vertIndex = triStore[i * 3 + corner];
          allOnPlane = std::abs(vertStore[vertIndex * 3 + ax] - plane) <= bounds.tol;
        }
        if(allOnPlane)
        {
          sharesAPlane = true;
          break;
        }
      }
    }
    if(!sharesAPlane)
    {
      numBridging++;
    }
  }
  return numBridging;
}

// Asserts that each of the eight corner points of the volume is present as a mesh vertex. A chamfered box
// has none of them; a sharp box has all of them.
void RequireBoxCornersPresent(const DataStructure& dataStructure, const DataPath& triGeomPath, const DataPath& imageGeomPath)
{
  const VolumeBounds bounds = GetVolumeBounds(dataStructure, imageGeomPath);
  const auto& tri = dataStructure.getDataRefAs<TriangleGeom>(triGeomPath);
  const auto& vertStore = tri.getVertices()->getDataStoreRef();
  for(int32 cornerBits = 0; cornerBits < 8; cornerBits++)
  {
    const std::array<float32, 3> corner = {((cornerBits & 1) != 0) ? bounds.hi[0] : bounds.lo[0], ((cornerBits & 2) != 0) ? bounds.hi[1] : bounds.lo[1],
                                           ((cornerBits & 4) != 0) ? bounds.hi[2] : bounds.lo[2]};
    bool found = false;
    for(usize i = 0; i < tri.getNumberOfVertices() && !found; i++)
    {
      found = std::abs(vertStore[i * 3 + 0] - corner[0]) <= bounds.tol && std::abs(vertStore[i * 3 + 1] - corner[1]) <= bounds.tol && std::abs(vertStore[i * 3 + 2] - corner[2]) <= bounds.tol;
    }
    INFO("box corner (" << corner[0] << ", " << corner[1] << ", " << corner[2] << ") is not a mesh vertex");
    REQUIRE(found);
  }
}

// Asserts that no two vertices share the same coordinates: the snap must MERGE the vertices it moves onto a
// common point, not leave coincident duplicates (which would make the walls disconnected along the edge).
void RequireNoCoincidentVertices(const DataStructure& dataStructure, const DataPath& triGeomPath)
{
  const auto& tri = dataStructure.getDataRefAs<TriangleGeom>(triGeomPath);
  const auto& vertStore = tri.getVertices()->getDataStoreRef();
  std::set<std::tuple<float32, float32, float32>> seen;
  for(usize i = 0; i < tri.getNumberOfVertices(); i++)
  {
    const auto key = std::make_tuple(vertStore[i * 3 + 0], vertStore[i * 3 + 1], vertStore[i * 3 + 2]);
    INFO("vertex " << i << " (" << std::get<0>(key) << ", " << std::get<1>(key) << ", " << std::get<2>(key) << ") coincides with an earlier vertex");
    REQUIRE(seen.insert(key).second);
  }
}

// Asserts the mesh reaches every bounding plane: min/max vertex coordinate per axis equals the volume extent.
void RequireMeshReachesBounds(const DataStructure& dataStructure, const DataPath& triGeomPath, const DataPath& imageGeomPath)
{
  const VolumeBounds bounds = GetVolumeBounds(dataStructure, imageGeomPath);
  const auto& tri = dataStructure.getDataRefAs<TriangleGeom>(triGeomPath);
  const auto& vertStore = tri.getVertices()->getDataStoreRef();
  for(usize ax = 0; ax < 3; ax++)
  {
    float32 minC = std::numeric_limits<float32>::max();
    float32 maxC = std::numeric_limits<float32>::lowest();
    for(usize i = 0; i < tri.getNumberOfVertices(); i++)
    {
      minC = std::min(minC, vertStore[i * 3 + ax]);
      maxC = std::max(maxC, vertStore[i * 3 + ax]);
    }
    REQUIRE(minC == Approx(bounds.lo[ax]));
    REQUIRE(maxC == Approx(bounds.hi[ax]));
  }
}

// The toy labelings the sharp-edge test runs. Each puts a real Feature in every voxel that touches a box
// edge, so every one of the twelve edges and eight corners is chamfered in stock M3C output.
int32 SingleFeatureLabeler(usize /*x*/, usize /*y*/, usize /*z*/)
{
  return 1;
}

// Three regions meeting along a line, so internal boundaries run into the walls and their triple-line
// vertices sit in the same outermost wall row as the chamfer vertices.
int32 TripleLineLabeler(usize x, usize y, usize /*z*/)
{
  return TripleLineFeatureId(x, y, 2);
}

// Every cell its own Feature: interfaces along all three axes, and internal boundaries meet every edge cell.
int32 UniqueCellLabeler(usize x, usize y, usize z)
{
  return static_cast<int32>(1 + x + 4 * y + 16 * z);
}
} // namespace

TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Sharp bounding box edges", "[SimplnxCore][M3CSurfaceMeshingFilter]")
{
  unit_test::LoadPlugins();

  // Non-unit, anisotropic spacing and a non-zero origin: the half-cell snap distance differs per axis, so a
  // snap applied along the wrong axis (or by the wrong amount) cannot pass by coincidence.
  const SizeVec3Type dims(4, 3, 5);
  const FloatVec3Type spacing(0.25f, 2.0f, 0.5f);
  const FloatVec3Type origin(10.0f, -5.0f, 2.5f);

  using LabelerFnType = int32 (*)(usize, usize, usize);
  const auto [labelerName, labeler] =
      GENERATE(std::make_tuple("single feature", static_cast<LabelerFnType>(SingleFeatureLabeler)), std::make_tuple("triple line", static_cast<LabelerFnType>(TripleLineLabeler)),
               std::make_tuple("unique cells", static_cast<LabelerFnType>(UniqueCellLabeler)));

  DYNAMIC_SECTION(labelerName << ": option off keeps the chamfer")
  {
    DataStructure dataStructure = BuildToyVolume(dims, spacing, origin, labeler);
    RunM3CSharpEdges(dataStructure, false);
    // Proves the assertion below discriminates: stock M3C output DOES bridge walls along every box edge.
    REQUIRE(CountWallBridgingTriangles(dataStructure, k_SharpEdgesTriGeomPath, k_SharpEdgesFaceLabelsPath, k_SharpEdgesImageGeomPath) > 0);
    CheckMeshIntegrity(dataStructure, k_SharpEdgesTriGeomPath, k_SharpEdgesFaceLabelsPath, k_SharpEdgesNodeTypesPath);
  }

  DYNAMIC_SECTION(labelerName << ": option on makes every wall triangle coplanar with one wall")
  {
    DataStructure dataStructure = BuildToyVolume(dims, spacing, origin, labeler);
    RunM3CSharpEdges(dataStructure, true);

    const usize numBridging = CountWallBridgingTriangles(dataStructure, k_SharpEdgesTriGeomPath, k_SharpEdgesFaceLabelsPath, k_SharpEdgesImageGeomPath);
    INFO(numBridging << " exterior triangles still bridge two bounding planes");
    REQUIRE(numBridging == 0);

    RequireBoxCornersPresent(dataStructure, k_SharpEdgesTriGeomPath, k_SharpEdgesImageGeomPath);
    RequireNoCoincidentVertices(dataStructure, k_SharpEdgesTriGeomPath);
    RequireMeshReachesBounds(dataStructure, k_SharpEdgesTriGeomPath, k_SharpEdgesImageGeomPath);
    CheckMeshIntegrity(dataStructure, k_SharpEdgesTriGeomPath, k_SharpEdgesFaceLabelsPath, k_SharpEdgesNodeTypesPath);
    CheckMeshWithinVolume(dataStructure, k_SharpEdgesTriGeomPath, k_SharpEdgesFaceLabelsPath, k_SharpEdgesImageGeomPath);

    // With a single Feature the mesh is nothing but the six walls, so a sharp box must be a closed surface:
    // every edge used by exactly two triangles. This is what proves the walls were JOINED along the box
    // edges rather than merely extended to them. (The multi-Feature labelings are excluded because, with
    // the Bounding Box Skin off, an internal boundary meeting a wall forms a documented T-junction.)
    if(std::string(labelerName) == "single feature")
    {
      const auto& tri = dataStructure.getDataRefAs<TriangleGeom>(k_SharpEdgesTriGeomPath);
      const surface_meshing_test::EdgeUseCounts counts = surface_meshing_test::CountEdgeUses(tri);
      INFO("edge use counts -- Total: " << counts.total_edges << " UsedOnce: " << counts.edges_used_once << " UsedTwice: " << counts.edges_used_twice
                                        << " UsedMoreThanTwice: " << counts.edges_used_more_than_twice);
      REQUIRE(surface_meshing_test::IsWatertight(tri));
    }
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Sharp bounding box edges on Small IN100", "[SimplnxCore][M3CSurfaceMeshingFilter]")
{
  unit_test::LoadPlugins();
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "quick_surface_mesh_test_v3.tar.gz", "quick_surface_mesh_test_v3");

  // Real segmented data: hundreds of Features, so triple lines and quad points run into every wall and
  // box edge. The option is on by default, which is what RunM3COnSmallIn100 uses.
  DataStructure dataStructure = LoadSmallIn100Input();
  RunM3COnSmallIn100(dataStructure);

  const DataPath faceLabelsPath = k_ExemplarMeshPath.createChildPath(k_FaceDataGroupName).createChildPath(k_FaceLabelsWithSpaces);
  const DataPath imageGeomPath({k_DataContainer});
  const usize numBridging = CountWallBridgingTriangles(dataStructure, k_ExemplarMeshPath, faceLabelsPath, imageGeomPath);
  INFO(numBridging << " exterior triangles still bridge two bounding planes");
  REQUIRE(numBridging == 0);
  RequireBoxCornersPresent(dataStructure, k_ExemplarMeshPath, imageGeomPath);
  RequireNoCoincidentVertices(dataStructure, k_ExemplarMeshPath);
  RequireMeshReachesBounds(dataStructure, k_ExemplarMeshPath, imageGeomPath);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Sharp bounding box edges on a one-cell-thick volume", "[SimplnxCore][M3CSurfaceMeshingFilter]")
{
  unit_test::LoadPlugins();

  // Along an axis that is only one cell thick, the single row of wall vertices is within half a cell of BOTH
  // bounding planes on that axis, so there is no unambiguous edge to snap it to; the option leaves that axis
  // chamfered. The other two axes are still sharpened, and the mesh must stay well-formed and span the volume.
  const SizeVec3Type dims(4, 3, 1);
  const FloatVec3Type spacing(0.25f, 2.0f, 0.5f);
  const FloatVec3Type origin(10.0f, -5.0f, 2.5f);

  DataStructure dataStructure = BuildToyVolume(dims, spacing, origin, TripleLineLabeler);
  RunM3CSharpEdges(dataStructure, true);

  RequireNoCoincidentVertices(dataStructure, k_SharpEdgesTriGeomPath);
  RequireMeshReachesBounds(dataStructure, k_SharpEdgesTriGeomPath, k_SharpEdgesImageGeomPath);
  CheckMeshIntegrity(dataStructure, k_SharpEdgesTriGeomPath, k_SharpEdgesFaceLabelsPath, k_SharpEdgesNodeTypesPath);
  CheckMeshWithinVolume(dataStructure, k_SharpEdgesTriGeomPath, k_SharpEdgesFaceLabelsPath, k_SharpEdgesImageGeomPath);

  // The four edges parallel to the thin (z) axis ARE sharp: the vertical box edge lines exist as vertices at
  // the z-midplane, where the x and y wall rows were merged.
  const VolumeBounds bounds = GetVolumeBounds(dataStructure, k_SharpEdgesImageGeomPath);
  const auto& tri = dataStructure.getDataRefAs<TriangleGeom>(k_SharpEdgesTriGeomPath);
  const auto& vertStore = tri.getVertices()->getDataStoreRef();
  const float32 zMid = origin[2] + 0.5f * spacing[2];
  for(int32 cornerBits = 0; cornerBits < 4; cornerBits++)
  {
    const float32 cx = ((cornerBits & 1) != 0) ? bounds.hi[0] : bounds.lo[0];
    const float32 cy = ((cornerBits & 2) != 0) ? bounds.hi[1] : bounds.lo[1];
    bool found = false;
    for(usize i = 0; i < tri.getNumberOfVertices() && !found; i++)
    {
      found = std::abs(vertStore[i * 3 + 0] - cx) <= bounds.tol && std::abs(vertStore[i * 3 + 1] - cy) <= bounds.tol && std::abs(vertStore[i * 3 + 2] - zMid) <= bounds.tol;
    }
    INFO("vertical box edge at (" << cx << ", " << cy << ") has no vertex at z = " << zMid);
    REQUIRE(found);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Sharp edges with multiple thin axes", "[SimplnxCore][M3CSurfaceMeshingFilter]")
{
  unit_test::LoadPlugins();
  const auto dims = GENERATE(SizeVec3Type(1, 1, 1), SizeVec3Type(1, 1, 4), SizeVec3Type(1, 4, 1), SizeVec3Type(4, 1, 1), SizeVec3Type(1, 4, 3), SizeVec3Type(4, 1, 3));
  CAPTURE(dims[0], dims[1], dims[2]);
  const FloatVec3Type spacing(0.25f, 2.0f, 0.5f);
  const FloatVec3Type origin(10.0f, -5.0f, 2.5f);
  DataStructure dataStructure = BuildToyVolume(dims, spacing, origin, SingleFeatureLabeler);
  RunM3CSharpEdges(dataStructure, true);

  // Thin axes cannot collapse both walls onto one plane or leave unreferenced vertices.
  RequireNoCoincidentVertices(dataStructure, k_SharpEdgesTriGeomPath);
  RequireMeshReachesBounds(dataStructure, k_SharpEdgesTriGeomPath, k_SharpEdgesImageGeomPath);
  CheckMeshIntegrity(dataStructure, k_SharpEdgesTriGeomPath, k_SharpEdgesFaceLabelsPath, k_SharpEdgesNodeTypesPath);
  CheckMeshWithinVolume(dataStructure, k_SharpEdgesTriGeomPath, k_SharpEdgesFaceLabelsPath, k_SharpEdgesImageGeomPath);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(k_SharpEdgesTriGeomPath));
  REQUIRE(surface_meshing_test::IsWatertight(dataStructure.getDataRefAs<TriangleGeom>(k_SharpEdgesTriGeomPath)));
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

// Regression for a user-reported defect: a grain surface came out of M3C with two tunnels (handles) that the
// legacy DREAM.3D mesh did not have. The 6 x 6 x 5 block below is that grain's neighbourhood lifted verbatim
// from the user's data (grain 10 -> 2, grain 112 -> 3, everything else -> 1). At z = 1 the face spanned by
// cells (2..3, 2..3) is a two-label checkerboard (case 15), and labels 2 and 3 are already connected around
// that face. Counting all 26 neighbours to disambiguate the saddle tied between a corner of each label and
// bridged label 2 across the face, adding a handle; counting the 8 in-plane neighbours, as legacy
// M3CSliceBySlice did, keeps label 2's closed surface a sphere.
TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Saddle tie does not add handles", "[SimplnxCore][M3CSurfaceMeshingFilter]")
{
  unit_test::LoadPlugins();

  constexpr usize k_BlockX = 6;
  constexpr usize k_BlockY = 6;
  constexpr usize k_BlockZ = 5;
  // k_SaddleBlock[z][y][x]
  constexpr std::array<std::array<std::array<int32, k_BlockX>, k_BlockY>, k_BlockZ> k_SaddleBlock = {{
      {{{1, 1, 1, 1, 1, 1}, {1, 1, 3, 3, 1, 1}, {1, 1, 3, 2, 3, 1}, {2, 2, 2, 3, 3, 3}, {2, 2, 3, 3, 3, 3}, {2, 3, 3, 1, 1, 1}}},
      {{{1, 1, 1, 1, 1, 1}, {1, 1, 3, 3, 1, 1}, {1, 1, 3, 2, 3, 1}, {2, 2, 2, 3, 3, 3}, {2, 3, 3, 3, 3, 3}, {2, 3, 3, 1, 1, 1}}},
      {{{1, 1, 1, 1, 1, 1}, {1, 1, 2, 2, 1, 1}, {1, 1, 2, 2, 3, 1}, {2, 2, 2, 3, 3, 3}, {2, 3, 3, 3, 1, 1}, {1, 3, 3, 1, 1, 3}}},
      {{{1, 1, 1, 1, 1, 1}, {1, 1, 2, 2, 3, 1}, {1, 2, 2, 2, 3, 1}, {2, 2, 3, 3, 3, 3}, {1, 3, 3, 3, 1, 1}, {1, 3, 3, 1, 1, 3}}},
      {{{1, 1, 1, 1, 1, 1}, {1, 1, 2, 2, 3, 1}, {1, 2, 2, 2, 3, 1}, {2, 2, 3, 3, 3, 3}, {1, 3, 3, 1, 1, 3}, {1, 3, 3, 1, 3, 3}}},
  }};
  constexpr int32 k_GrainLabel = 2;

  // One cell of label 1 padding on every side so label 2 is a closed, interior feature.
  const SizeVec3Type dims(k_BlockX + 2, k_BlockY + 2, k_BlockZ + 2);
  const FloatVec3Type spacing(1.0f, 1.0f, 1.0f);
  const FloatVec3Type origin(0.0f, 0.0f, 0.0f);
  auto labeler = [&](usize x, usize y, usize z) -> int32 {
    if(x == 0 || y == 0 || z == 0 || x > k_BlockX || y > k_BlockY || z > k_BlockZ)
    {
      return 1;
    }
    return k_SaddleBlock[z - 1][y - 1][x - 1];
  };

  DataStructure dataStructure = BuildToyVolume(dims, spacing, origin, labeler);
  RunM3CSharpEdges(dataStructure, true);
  CheckMeshIntegrity(dataStructure, k_SharpEdgesTriGeomPath, k_SharpEdgesFaceLabelsPath, k_SharpEdgesNodeTypesPath);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(k_SharpEdgesTriGeomPath));
  const auto& triangleGeom = dataStructure.getDataRefAs<TriangleGeom>(k_SharpEdgesTriGeomPath);
  const auto& facesRef = triangleGeom.getFaces()->getDataStoreRef();
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_SharpEdgesFaceLabelsPath));
  const auto& faceLabelsRef = dataStructure.getDataRefAs<Int32ArrayType>(k_SharpEdgesFaceLabelsPath).getDataStoreRef();

  // Euler characteristic V - E + F of the closed surface bounding label 2.
  std::set<usize> vertexIds;
  std::map<std::pair<usize, usize>, int32> edgeUseCounts;
  int64 numFaces = 0;
  const usize numTriangles = triangleGeom.getNumberOfFaces();
  for(usize t = 0; t < numTriangles; t++)
  {
    if(faceLabelsRef[t * 2] != k_GrainLabel && faceLabelsRef[t * 2 + 1] != k_GrainLabel)
    {
      continue;
    }
    numFaces++;
    const std::array<usize, 3> v = {facesRef[t * 3], facesRef[t * 3 + 1], facesRef[t * 3 + 2]};
    for(usize c = 0; c < 3; c++)
    {
      vertexIds.insert(v[c]);
      const usize a = std::min(v[c], v[(c + 1) % 3]);
      const usize b = std::max(v[c], v[(c + 1) % 3]);
      edgeUseCounts[{a, b}]++;
    }
  }
  REQUIRE(numFaces > 0);
  for(const auto& [edge, count] : edgeUseCounts)
  {
    INFO("edge (" << edge.first << ", " << edge.second << ") of label " << k_GrainLabel << " is used by " << count << " triangles");
    REQUIRE(count == 2);
  }
  const int64 numVertices = static_cast<int64>(vertexIds.size());
  const int64 numEdges = static_cast<int64>(edgeUseCounts.size());
  const int64 eulerCharacteristic = numVertices - numEdges + numFaces;
  INFO("label " << k_GrainLabel << ": V = " << numVertices << ", E = " << numEdges << ", F = " << numFaces << ", V - E + F = " << eulerCharacteristic << " (2 = sphere, each handle subtracts 2)");
  REQUIRE(eulerCharacteristic == 2);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Large padded grid", "[SimplnxCore][M3CSurfaceMeshingFilter]")
{
  using FilterType = M3CSurfaceMeshingFilter;
  DataStructure dataStructure;
  auto* imagePtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imagePtr != nullptr);

  // Issue #1874. A 1024-cubed image needs both square and node IDs above INT32_MAX.
  // An empty store supplies the tuple count for preflight without allocating the voxels.
  const auto [x, y, z, expectedError, expectedLimit] = GENERATE(table<usize, usize, usize, int32, std::string>({
      {1024, 1024, 1024, 0, ""},
      {1, 1, std::numeric_limits<usize>::max(), -90562, "18446744073709551613 cells per axis"},
      {1, 1, 1ULL << 61, -90549, "18446744073709551615 padded cells"},
      {2147483646, 1, 1, -90550, "2147483647 cells per padded row"},
      {1, 1, 1ULL << 60, -90563, "9223372036854775807 padded sites"},
      {1200000, 1200000, 1200000, -90551, "9223372036854775807 candidate nodes"},
  }));
  CAPTURE(x, y, z);
  imagePtr->setDimensions({x, y, z});
  // An extent that overflows during padding cannot have a matching int32 store, even as a placeholder.
  const usize storeZ = z == std::numeric_limits<usize>::max() ? 1 : z;
  auto store = EmptyDataStore<int32>::Create({storeZ, y, x}, {1}, "");
  SIMPLNX_RESULT_REQUIRE_VALID(store);
  REQUIRE(Int32ArrayType::Create(dataStructure, "Ids", std::shared_ptr<AbstractDataStore<int32>>(std::move(store.value()))) != nullptr);
  Arguments args;
  args.insertOrAssign(FilterType::k_GridGeometryDataPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FilterType::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Ids"})));

  FilterType filter;
  const auto result = filter.preflight(dataStructure, args);
  if(expectedError == 0)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    const auto& error = result.output_actions.errors().front();
    REQUIRE(error.code == expectedError);
    CHECK(error.message.find("'Image'") != std::string::npos);
    CHECK(error.message.find(fmt::format("Z={}, Y={}, X={}", z, y, x)) != std::string::npos);
    CHECK(error.message.find(expectedLimit) != std::string::npos);
  }
}

TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Geometry cell tuple count", "[SimplnxCore][M3CSurfaceMeshingFilter][TupleCount]")
{
  using FilterType = M3CSurfaceMeshingFilter;
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image");
  unit_test::SetGridDimensionsAndCellData(imageGeomPtr, {2, 3, 2}, {12});
  REQUIRE(imageGeomPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());

  // A matching array is valid outside Cell Data; arrays with too few or too many tuples must fail preflight.
  const usize tuples = GENERATE(usize{0}, usize{11}, usize{12}, usize{13});
  CAPTURE(tuples);
  const auto inputPath = unit_test::CreateCellTupleCountInput<int32>(dataStructure, {tuples}, 0);
  const bool shortSecondInput = GENERATE(false, true);
  CAPTURE(shortSecondInput);
  auto* secondAMPtr = AttributeMatrix::Create(dataStructure, "Second Data", TupleShapeType::FromStorage(ShapeType{1, 1, shortSecondInput ? usize{10} : tuples}));
  REQUIRE(secondAMPtr != nullptr);
  REQUIRE(DataArray<int32>::Create(dataStructure, "Second Values", std::make_shared<DataStore<int32>>(secondAMPtr->getShape().requireDimensions(), ShapeType{1}, 0), secondAMPtr->getId()) != nullptr);
  const DataPath secondPath({"Second Data", "Second Values"});

  FilterType filter;
  Arguments args;
  args.insertOrAssign(FilterType::k_GridGeometryDataPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FilterType::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(FilterType::k_SelectedDataArrayPaths_Key, std::make_any<std::vector<DataPath>>(std::vector<DataPath>{secondPath}));

  const auto result = filter.preflight(dataStructure, args);
  if(tuples == 12 && !shortSecondInput)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    const DataPath expectedPath = tuples != 12 ? inputPath : secondPath;
    const usize expectedTuples = tuples != 12 ? tuples : usize{10};
    unit_test::RequireCellTupleCountError(result.output_actions, -90201, expectedPath, expectedTuples, "'Image' has 12 cells");
  }
}

TEST_CASE("SimplnxCore::M3CSurfaceMeshingFilter: Feature Ids index the selected feature arrays", "[SimplnxCore][M3CSurfaceMeshingFilter]")
{
  const auto scenario = GENERATE_COPY(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // Features 1 and 2 fill the two halves of a 4 x 4 x 4 volume. The selected feature array has three tuples,
  // so the valid Feature Ids are 0, 1 and 2.
  const bool outOfRange = GENERATE(false, true);
  CAPTURE(outOfRange);
  const auto labeler = [outOfRange](usize x, usize y, usize z) -> int32 {
    if(outOfRange && x == 3 && y == 3 && z == 3)
    {
      return 3;
    }
    return x < 2 ? 1 : 2;
  };
  DataStructure dataStructure = BuildToyVolume(SizeVec3Type{4, 4, 4}, FloatVec3Type{1.0F, 1.0F, 1.0F}, FloatVec3Type{0.0F, 0.0F, 0.0F}, labeler);
  auto* featureDataPtr = AttributeMatrix::Create(dataStructure, "Feature Data", TupleShapeType({3}), dataStructure.getId(k_SharpEdgesImageGeomPath));
  REQUIRE(featureDataPtr != nullptr);
  auto* featureValuesPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "FeatureValues", {3}, {1}, featureDataPtr->getId());
  REQUIRE(featureValuesPtr != nullptr);
  const std::array<float32, 3> featureValues = {0.0F, 1.25F, 2.5F};
  for(usize i = 0; i < featureValues.size(); i++)
  {
    (*featureValuesPtr)[i] = featureValues[i];
  }
  const DataPath featureValuesPath = k_SharpEdgesImageGeomPath.createChildPath("Feature Data").createChildPath("FeatureValues");

  M3CSurfaceMeshingFilter filter;
  Arguments args;
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_RepairTriangleWinding_Key, std::make_any<bool>(true));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(k_SharpEdgesImageGeomPath));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(k_SharpEdgesFeatureIdsPath));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_SelectedFeatureDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>({featureValuesPath}));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(k_SharpEdgesTriGeomPath));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_VertexDataGroupName_Key, std::make_any<std::string>(k_VertexDataGroupName));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_NodeTypesArrayName_Key, std::make_any<std::string>(k_NodeTypeArrayName));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_FaceDataGroupName_Key, std::make_any<std::string>(k_FaceDataGroupName));
  args.insertOrAssign(M3CSurfaceMeshingFilter::k_FaceLabelsArrayName_Key, std::make_any<std::string>(k_FaceLabelsWithSpaces));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  if(outOfRange)
  {
    // Both algorithm paths report the Feature Id before they build the mesh.
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors().front().code == -62073);
    return;
  }
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // Each face carries the feature value of the Feature on each of its two sides.
  const auto& faceLabels = dataStructure.getDataRefAs<Int32ArrayType>(k_SharpEdgesFaceLabelsPath);
  const auto& faceValues = dataStructure.getDataRefAs<Float32ArrayType>(k_SharpEdgesTriGeomPath.createChildPath(k_FaceDataGroupName).createChildPath("FeatureValues"));
  REQUIRE(RequireTupleCount(faceValues.getNumberOfTuples()) == RequireTupleCount(faceLabels.getNumberOfTuples()));
  REQUIRE(faceValues.getNumberOfComponents() == 2);
  usize interiorFaces = 0;
  for(usize face = 0; face < RequireTupleCount(faceLabels.getNumberOfTuples()); face++)
  {
    const int32 label0 = faceLabels[2 * face];
    const int32 label1 = faceLabels[2 * face + 1];
    if(label0 > 0 && label1 > 0)
    {
      interiorFaces++;
      CHECK(faceValues[2 * face] == featureValues[static_cast<usize>(label0)]);
      CHECK(faceValues[2 * face + 1] == featureValues[static_cast<usize>(label1)]);
    }
  }
  // The interface between the two Features must produce faces, or the loop above checked nothing.
  CHECK(interiorFaces > 0);
}
