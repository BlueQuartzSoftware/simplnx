#include "SimplnxCore/Filters/ExtractInternalSurfacesFromTriangleGeometryFilter.hpp"
#include "SimplnxCore/Filters/QuickSurfaceMeshFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include "SurfaceMeshingTestUtils.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/Meshing/TriangleUtilities.hpp"

#include <catch2/catch.hpp>

#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using namespace nx::core;
using namespace nx::core::constants;
using namespace nx::core::unit_test;

namespace
{
constexpr StringLiteralType k_TriangleGeomName = "TriangleGeom";
constexpr StringLiteralType k_ComputedTriangleGeomName = "Internal Surface";

const DataPath k_TriangleGeomPath({k_TriangleGeomName});
const DataPath k_ComputedTrianglePath({k_ComputedTriangleGeomName});
const DataPath k_ExemplarFaceAttrMat({"Exemplar Internal Surface", "Face Data"});
const DataPath k_ExemplarVertexAttrMat({"Exemplar Internal Surface", "Vertex Data"});
const DataPath k_ComputedFaceAttrMat({k_ComputedTriangleGeomName, "Face Data"});
const DataPath k_ComputedVertexAttrMat({k_ComputedTriangleGeomName, "Vertex Data"});

const std::vector<DataPath> k_VertexArrays = {DataPath::FromString("TriangleGeom/Vertex Data/Node Types").value()};
const std::vector<DataPath> k_TriangleArrays = {DataPath::FromString("TriangleGeom/Face Data/Confidence Index").value(), DataPath::FromString("TriangleGeom/Face Data/EulerAngles").value(),
                                                DataPath::FromString("TriangleGeom/Face Data/FaceLabels").value()

};

} // namespace

TEST_CASE("SimplnxCore::ExtractInternalSurfacesFromTriangleGeometryFilter(Instantiate)", "[SimplnxCore][ExtractInternalSurfacesFromTriangleGeometryFilter]")
{
  unit_test::LoadPlugins();
  const TestFileSentinel testDataSentinel(unit_test::k_TestFilesDir, "extract_internal_surface.tar.gz", "extract_internal_surface");
  // Read Exemplar DREAM3D File Filter
  auto exemplarFilePath = fs::path(fmt::format("{}/extract_internal_surface/extract_internal_surface.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = LoadDataStructure(exemplarFilePath);

  ExtractInternalSurfacesFromTriangleGeometryFilter filter;
  Arguments args;

  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_SelectedTriangleGeometryPath_Key, std::make_any<DataPath>(k_TriangleGeomPath));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(k_ComputedTrianglePath));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_NodeTypesPath_Key, std::make_any<DataPath>(k_VertexArrays[0]));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CopyVertexPaths_Key, std::make_any<std::vector<DataPath>>(k_VertexArrays));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CopyTrianglePaths_Key, std::make_any<std::vector<DataPath>>(k_TriangleArrays));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_VertexAttributeMatrixName_Key, std::make_any<std::string>("Vertex Data"));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_TriangleAttributeMatrixName_Key, std::make_any<std::string>("Face Data"));

  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  {
    DataStructure preview = dataStructure;
    const auto applied = preflight.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
    SIMPLNX_RESULT_REQUIRE_VALID(applied);
    const auto* outputPtr = preview.getDataAs<TriangleGeom>(k_ComputedTrianglePath);
    REQUIRE(outputPtr != nullptr);
    CHECK_FALSE(outputPtr->getVerticesRef().getNumberOfTuples().has_value());
    CHECK_FALSE(outputPtr->getFacesRef().getNumberOfTuples().has_value());
  }
  unit_test::RequireAutomaticCreateArrayActions(preflight.output_actions, k_VertexArrays.size() + k_TriangleArrays.size());
  std::vector<DataPath> expectedArrayPaths;
  expectedArrayPaths.reserve(k_VertexArrays.size());
  for(const auto& path : k_VertexArrays)
  {
    expectedArrayPaths.push_back(k_ComputedTrianglePath.createChildPath("Vertex Data").createChildPath(path.getTargetName()));
  }
  for(const auto& path : k_TriangleArrays)
  {
    expectedArrayPaths.push_back(k_ComputedTrianglePath.createChildPath("Face Data").createChildPath(path.getTargetName()));
  }
  unit_test::RequireAutomaticCreateArrayActions(preflight.output_actions, expectedArrayPaths);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ExtractInternalSurfacesFromTriangleGeometryFilter(Failed Vertex Copy)", "[SimplnxCore][ExtractInternalSurfacesFromTriangleGeometryFilter]")
{
  unit_test::LoadPlugins();
  const TestFileSentinel testDataSentinel(unit_test::k_TestFilesDir, "extract_internal_surface.tar.gz", "extract_internal_surface");
  // Read Exemplar DREAM3D File Filter
  auto exemplarFilePath = fs::path(fmt::format("{}/extract_internal_surface/extract_internal_surface.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = LoadDataStructure(exemplarFilePath);

  ExtractInternalSurfacesFromTriangleGeometryFilter filter;
  Arguments args;

  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_SelectedTriangleGeometryPath_Key, std::make_any<DataPath>(k_TriangleGeomPath));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(k_ComputedTrianglePath));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_NodeTypesPath_Key, std::make_any<DataPath>(k_VertexArrays[0]));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CopyVertexPaths_Key, std::make_any<std::vector<DataPath>>(k_TriangleArrays));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CopyTrianglePaths_Key, std::make_any<std::vector<DataPath>>(k_TriangleArrays));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_VertexAttributeMatrixName_Key, std::make_any<std::string>("Vertex Data"));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_TriangleAttributeMatrixName_Key, std::make_any<std::string>("Face Data"));

  const bool badNodeTypes = GENERATE(false, true);
  if(badNodeTypes)
  {
    REQUIRE(unit_test::CreateTestDataArray<int8>(dataStructure, "Short Node Types", {1}, {1}) != nullptr);
    args.insertOrAssign(ExtractInternalSurfacesFromTriangleGeometryFilter::k_NodeTypesPath_Key, std::make_any<DataPath>(DataPath({"Short Node Types"})));
    args.insertOrAssign(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CopyVertexPaths_Key, std::make_any<std::vector<DataPath>>());
  }
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflight.output_actions);
  REQUIRE(preflight.output_actions.errors().front().code == (badNodeTypes ? -2078 : -2079));
}

TEST_CASE("SimplnxCore::ExtractInternalSurfacesFromTriangleGeometryFilter(Failed Face Copy)", "[SimplnxCore][ExtractInternalSurfacesFromTriangleGeometryFilter]")
{
  unit_test::LoadPlugins();
  const TestFileSentinel testDataSentinel(unit_test::k_TestFilesDir, "extract_internal_surface.tar.gz", "extract_internal_surface");
  // Read Exemplar DREAM3D File Filter
  auto exemplarFilePath = fs::path(fmt::format("{}/extract_internal_surface/extract_internal_surface.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = LoadDataStructure(exemplarFilePath);

  ExtractInternalSurfacesFromTriangleGeometryFilter filter;
  Arguments args;

  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_SelectedTriangleGeometryPath_Key, std::make_any<DataPath>(k_TriangleGeomPath));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(k_ComputedTrianglePath));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_NodeTypesPath_Key, std::make_any<DataPath>(k_VertexArrays[0]));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CopyVertexPaths_Key, std::make_any<std::vector<DataPath>>(k_VertexArrays));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CopyTrianglePaths_Key, std::make_any<std::vector<DataPath>>(k_VertexArrays));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_VertexAttributeMatrixName_Key, std::make_any<std::string>("Vertex Data"));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_TriangleAttributeMatrixName_Key, std::make_any<std::string>("Face Data"));

  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflight.output_actions);
  REQUIRE(preflight.output_actions.errors().front().code == -2080);
}
TEST_CASE("SimplnxCore::ExtractInternalSurfacesFromTriangleGeometryFilter(Data)", "[SimplnxCore][ExtractInternalSurfacesFromTriangleGeometryFilter]")
{
  LoadPlugins();
  const TestFileSentinel testDataSentinel(unit_test::k_TestFilesDir, "extract_internal_surface.tar.gz", "extract_internal_surface");
  // Read Exemplar DREAM3D File Filter
  auto exemplarFilePath = fs::path(fmt::format("{}/extract_internal_surface/extract_internal_surface.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = LoadDataStructure(exemplarFilePath);

  ExtractInternalSurfacesFromTriangleGeometryFilter filter;
  Arguments args;

  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_SelectedTriangleGeometryPath_Key, std::make_any<DataPath>(k_TriangleGeomPath));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(k_ComputedTrianglePath));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_NodeTypesPath_Key, std::make_any<DataPath>(k_VertexArrays[0]));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CopyVertexPaths_Key, std::make_any<std::vector<DataPath>>(k_VertexArrays));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CopyTrianglePaths_Key, std::make_any<std::vector<DataPath>>(k_TriangleArrays));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_VertexAttributeMatrixName_Key, std::make_any<std::string>("Vertex Data"));
  args.insert(ExtractInternalSurfacesFromTriangleGeometryFilter::k_TriangleAttributeMatrixName_Key, std::make_any<std::string>("Face Data"));

  auto* inputGeomPtr = dataStructure.getDataAs<TriangleGeom>(k_TriangleGeomPath);
  REQUIRE(inputGeomPtr != nullptr);
  inputGeomPtr->setUnits(IGeometry::LengthUnit::Micrometer);
  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto* computedGeomPtr = dataStructure.getDataAs<TriangleGeom>(k_ComputedTrianglePath);
  REQUIRE(computedGeomPtr != nullptr);
  CHECK(computedGeomPtr->getUnits() == IGeometry::LengthUnit::Micrometer);

#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/extract_internal_surface_test.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif

  CompareExemplarToGenerateAttributeMatrix(dataStructure, k_ExemplarFaceAttrMat, dataStructure, k_ComputedFaceAttrMat, true);
  CompareExemplarToGenerateAttributeMatrix(dataStructure, k_ExemplarVertexAttrMat, dataStructure, k_ComputedVertexAttrMat, true);

  CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ExtractInternalSurfacesFromTriangleGeometryFilter: SIMPL Backwards Compatibility", "[SimplnxCore][ExtractInternalSurfacesFromTriangleGeometryFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ExtractInternalSurfacesFromTriangleGeometryFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ExtractInternalSurfacesFromTriangleGeometryFilter>::uuid);
  CHECK(args.value<DataPath>(ExtractInternalSurfacesFromTriangleGeometryFilter::k_SelectedTriangleGeometryPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<DataPath>(ExtractInternalSurfacesFromTriangleGeometryFilter::k_NodeTypesPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CreatedTriangleGeometryPath_Key) == DataPath({"InternalTriangles"}));
}

namespace
{
// Meshes the flush cylinder from SurfaceMeshingTestUtils with QuickSurfaceMesh, leaving Fix
// Problem Voxels off so the mesh is deterministic. omitSkin selects whether QuickSurfaceMesh's own
// Bounding Box Skin option runs, so the same helper can build both the "full" mesh (skin left
// on, to be pruned by this filter) and the "direct" oracle mesh (skin already omitted by the mesher).
const DataPath k_QuickMeshPath({"QuickMesh"});

surface_meshing_test::MeshResult RunQuickSurfaceMeshForExtraction(ChoicesParameter::ValueType boundingBoxSkinMode)
{
  return surface_meshing_test::RunMesher<QuickSurfaceMeshFilter>(surface_meshing_test::CreateCylinderInBox(true), k_QuickMeshPath, boundingBoxSkinMode,
                                                                 [](Arguments& args) { args.insertOrAssign(QuickSurfaceMeshFilter::k_FixProblemVoxels_Key, std::make_any<bool>(false)); });
}
} // namespace

TEST_CASE("SimplnxCore::ExtractInternalSurfacesFromTriangleGeometryFilter: Face Labels criterion", "[SimplnxCore][ExtractInternalSurfacesFromTriangleGeometryFilter]")
{
  unit_test::LoadPlugins();

  // Mesh the flush cylinder WITHOUT omitting the skin, then strip it with the Face Labels
  // criterion. The result must match what QuickSurfaceMesh produces with the option ON.
  surface_meshing_test::MeshResult fullMeshResult = RunQuickSurfaceMeshForExtraction(bounding_box_skin_mode::k_Off);
  DataStructure dataStructure = std::move(fullMeshResult.structure);
  const DataPath faceLabelsPath = fullMeshResult.face_labels_path;
  auto* inputGeomPtr = dataStructure.getDataAs<TriangleGeom>(k_QuickMeshPath);
  REQUIRE(inputGeomPtr != nullptr);
  inputGeomPtr->setUnits(IGeometry::LengthUnit::Millimeter);

  const DataPath extractedPath({"Internal"});
  {
    ExtractInternalSurfacesFromTriangleGeometryFilter filter;
    Arguments args;
    args.insertOrAssign(ExtractInternalSurfacesFromTriangleGeometryFilter::k_SelectedTriangleGeometryPath_Key, std::make_any<DataPath>(k_QuickMeshPath));
    args.insertOrAssign(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CriterionMode_Key, std::make_any<ChoicesParameter::ValueType>(1));
    args.insertOrAssign(ExtractInternalSurfacesFromTriangleGeometryFilter::k_FaceLabelsPath_Key, std::make_any<DataPath>(faceLabelsPath));
    args.insertOrAssign(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(extractedPath));
    args.insertOrAssign(ExtractInternalSurfacesFromTriangleGeometryFilter::k_VertexAttributeMatrixName_Key, std::make_any<std::string>("Vertex Data"));
    args.insertOrAssign(ExtractInternalSurfacesFromTriangleGeometryFilter::k_TriangleAttributeMatrixName_Key, std::make_any<std::string>("Face Data"));
    args.insertOrAssign(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CopyVertexPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType()));
    // Copy Face Labels along into the extracted geometry too, so the "both code paths agree" claim
    // below can be checked array-for-array rather than just by counting faces and vertices.
    args.insertOrAssign(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CopyTrianglePaths_Key,
                        std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{faceLabelsPath}));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  const auto* extractedGeomPtr = dataStructure.getDataAs<TriangleGeom>(extractedPath);
  REQUIRE(extractedGeomPtr != nullptr);
  CHECK(extractedGeomPtr->getUnits() == IGeometry::LengthUnit::Millimeter);

  // Face-label stripping does not erode the rim, so the cylinder stays closed.
  REQUIRE(surface_meshing_test::IsWatertight(*extractedGeomPtr));

  // Same face and vertex counts as meshing with QuickSurfaceMesh's own option turned on directly:
  // both code paths must agree on what "internal" means.
  surface_meshing_test::MeshResult directMeshResult = RunQuickSurfaceMeshForExtraction(bounding_box_skin_mode::k_BackgroundBackedWallsOnly);
  const auto& directGeom = directMeshResult.structure.getDataRefAs<TriangleGeom>(k_QuickMeshPath);

  REQUIRE(extractedGeomPtr->getNumberOfFaces() == directGeom.getNumberOfFaces());
  REQUIRE(extractedGeomPtr->getNumberOfVertices() == directGeom.getNumberOfVertices());

  // The two paths must agree exactly, not just on counts: compare the Face Labels array copied
  // into the extracted geometry against the one QuickSurfaceMesh produced directly.
  const DataPath extractedFaceLabelsPath = extractedPath.createChildPath("Face Data").createChildPath(faceLabelsPath.getTargetName());
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(extractedFaceLabelsPath));
  REQUIRE_NOTHROW(directMeshResult.structure.getDataRefAs<Int32ArrayType>(directMeshResult.face_labels_path));
  unit_test::CompareDataArrays<int32>(dataStructure.getDataRefAs<Int32ArrayType>(extractedFaceLabelsPath), directMeshResult.structure.getDataRefAs<Int32ArrayType>(directMeshResult.face_labels_path));

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ExtractInternalSurfacesFromTriangleGeometryFilter: Face Labels criterion requires a valid array", "[SimplnxCore][ExtractInternalSurfacesFromTriangleGeometryFilter]")
{
  unit_test::LoadPlugins();

  surface_meshing_test::MeshResult meshResult = RunQuickSurfaceMeshForExtraction(bounding_box_skin_mode::k_Off);
  DataStructure dataStructure = std::move(meshResult.structure);

  ExtractInternalSurfacesFromTriangleGeometryFilter filter;
  Arguments args;
  args.insertOrAssign(ExtractInternalSurfacesFromTriangleGeometryFilter::k_SelectedTriangleGeometryPath_Key, std::make_any<DataPath>(k_QuickMeshPath));
  args.insertOrAssign(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CriterionMode_Key, std::make_any<ChoicesParameter::ValueType>(1));
  // Face Labels path is left at its default (an empty DataPath), which does not exist in the
  // DataStructure. Preflight must reject this with a clear error instead of crashing in execute.
  args.insertOrAssign(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(DataPath({"Internal"})));
  args.insertOrAssign(ExtractInternalSurfacesFromTriangleGeometryFilter::k_VertexAttributeMatrixName_Key, std::make_any<std::string>("Vertex Data"));
  args.insertOrAssign(ExtractInternalSurfacesFromTriangleGeometryFilter::k_TriangleAttributeMatrixName_Key, std::make_any<std::string>("Face Data"));
  args.insertOrAssign(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CopyVertexPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType()));
  args.insertOrAssign(ExtractInternalSurfacesFromTriangleGeometryFilter::k_CopyTrianglePaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType()));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
}
