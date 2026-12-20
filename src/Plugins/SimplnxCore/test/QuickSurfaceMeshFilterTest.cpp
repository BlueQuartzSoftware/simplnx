#include "SimplnxCore/Filters/QuickSurfaceMeshFilter.hpp"
#include "SimplnxCore/Filters/Algorithms/QuickSurfaceMesh.hpp"
#include "SimplnxCore/Filters/Algorithms/QuickSurfaceMeshDirect.hpp"
#include "SimplnxCore/Filters/Algorithms/QuickSurfaceMeshScanline.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include "SurfaceMeshingTestUtils.hpp"

#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry0D.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry2D.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/RectGridGeom.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/UnitTest/AlgorithmTestScope.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/Meshing/TriangleUtilities.hpp"

#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <catch2/catch.hpp>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <type_traits>

using namespace nx::core;
using namespace nx::core::unit_test;
using namespace nx::core::constants;
namespace fs = std::filesystem;

namespace
{
template <class GeometryT>
void RequirePreflightWithoutCellAttributeMatrix(unit_test::AlgorithmTestScope* algorithmScope = nullptr)
{
  DataStructure dataStructure;
  auto* gridGeomPtr = GeometryT::Create(dataStructure, "Grid Geometry");
  REQUIRE((gridGeomPtr != nullptr));
  gridGeomPtr->setUnits(IGeometry::LengthUnit::Micrometer);
  gridGeomPtr->setDimensions({4, 1, 1});
  if constexpr(std::is_same_v<GeometryT, ImageGeom>)
  {
    REQUIRE(gridGeomPtr->setOrigin({0, 0, 0}).valid());
    REQUIRE(gridGeomPtr->setSpacing({1, 1, 1}).valid());
  }
  REQUIRE((gridGeomPtr->getCellData() == nullptr));
  REQUIRE((gridGeomPtr->getNumberOfCells() == 4));
  auto* elsewherePtr = DataGroup::Create(dataStructure, "Elsewhere");
  REQUIRE((elsewherePtr != nullptr));

  usize tupleCount = 4;
  bool fixProblemVoxels = false;
  int32 expectedCode = 0;
  SECTION("Matching Feature Id count with correction off")
  {
  }
  SECTION("Mismatched Feature Id count")
  {
    tupleCount = 3;
    expectedCode = -76533;
  }
  SECTION("Correction requires the geometry Cell Attribute Matrix")
  {
    fixProblemVoxels = true;
    expectedCode = -76532;
  }

  auto* featureIdsPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Feature Ids", {tupleCount}, {1}, elsewherePtr->getId());
  REQUIRE((featureIdsPtr != nullptr));
  const std::array<int32, 4> featureIds{1, 1, 2, 2};
  for(usize index = 0; index < tupleCount; index++)
  {
    (*featureIdsPtr)[index] = featureIds.at(index);
  }

  const QuickSurfaceMeshFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(QuickSurfaceMeshFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(DataPath({"Grid Geometry"})));
  args.insertOrAssign(QuickSurfaceMeshFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Elsewhere", "Feature Ids"})));
  args.insertOrAssign(QuickSurfaceMeshFilter::k_FixProblemVoxels_Key, std::make_any<bool>(fixProblemVoxels));

  const auto result = filter.preflight(dataStructure, args);
  if(expectedCode == 0)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
    if(algorithmScope != nullptr)
    {
      const auto executeResult = algorithmScope->executeFilter(filter, dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
      const auto triangleGeomPath = args.value<DataPath>(QuickSurfaceMeshFilter::k_CreatedTriangleGeometryPath_Key);
      REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(triangleGeomPath));
      const auto& triangleGeomRef = dataStructure.getDataRefAs<TriangleGeom>(triangleGeomPath);
      CHECK(triangleGeomRef.getUnits() == IGeometry::LengthUnit::Micrometer);
      CHECK(triangleGeomRef.getBoundingBox() == BoundingBox3DfType({0, 0, 0}, {4, 1, 1}));
      // The 18 exterior quads and one interface quad each give two triangles.
      // All 5 x 2 x 2 lattice vertices lie on the strip boundary.
      CHECK((triangleGeomRef.getNumberOfFaces() == 38));
      CHECK((triangleGeomRef.getNumberOfVertices() == 20));
    }
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE((result.output_actions.errors().size() == 1));
    CHECK((result.output_actions.errors().front().code == expectedCode));
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

struct SwapExemplarSides
{
  template <typename T>
  void operator()(IDataArray& array, usize face) const
  {
    auto& typed = dynamic_cast<DataArray<T>&>(array);
    const usize components = typed.getNumberOfComponents() / 2;
    for(usize component = 0; component < components; component++)
    {
      const usize first = face * components * 2 + component;
      const usize second = first + components;
      const T value = typed[first];
      typed[first] = typed[second];
      typed[second] = value;
    }
  }
};

void CorrectLegacyExemplarTransferOrder(DataStructure& dataStructure, const DataPath& facePath)
{
  // The legacy exemplar transferred FeatureIds record the source side of every transferred tuple.
  // Use those IDs, independently of the computed mesh, to align all exemplar tuples with Face Labels.
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(facePath.createChildPath(k_FeatureIds)));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(facePath.createChildPath(k_FaceLabelsWithSpaces)));
  const auto& ids = dataStructure.getDataRefAs<Int32ArrayType>(facePath.createChildPath(k_FeatureIds));
  const auto& labels = dataStructure.getDataRefAs<Int32ArrayType>(facePath.createChildPath(k_FaceLabelsWithSpaces));
  auto& faces = dataStructure.getDataRefAs<AttributeMatrix>(facePath);
  for(usize face = 0; face < RequireTupleCount(labels.getNumberOfTuples()); face++)
  {
    if(labels[2 * face] >= 0 && labels[2 * face + 1] >= 0 && ids[2 * face] != labels[2 * face])
    {
      REQUIRE(ids[2 * face] == labels[2 * face + 1]);
      REQUIRE(ids[2 * face + 1] == labels[2 * face]);
      for(const auto& [id, object] : faces)
      {
        if(object->getName() != k_FaceLabelsWithSpaces)
        {
          auto* arrayPtr = dynamic_cast<IDataArray*>(object.get());
          REQUIRE(arrayPtr != nullptr);
          ExecuteDataFunction(SwapExemplarSides{}, arrayPtr->getDataType(), *arrayPtr, face);
        }
      }
    }
  }
}

DataStructure MakeProblemVoxelInput(const QuickSurfaceMeshInputValues& inputs, const Arguments& filterArgs)
{
  auto data = surface_meshing_test::CreateAllBackground();
  auto& ids = data.getDataRefAs<Int32ArrayType>(inputs.feature_ids_array_path);
  // Place 16 isolated body diagonals in the first two slices. A single pair can pick the same corner twice by chance.
  constexpr usize k_Width = surface_meshing_test::k_BoxDim;
  for(usize y = 0; y + 1 < k_Width; y += 3)
  {
    for(usize x = 0; x + 1 < k_Width; x += 3)
    {
      ids[y * k_Width + x] = 1;
      ids[k_Width * k_Width + (y + 1) * k_Width + x + 1] = 2;
    }
  }
  auto preflight = QuickSurfaceMeshFilter{}.preflight(data, filterArgs);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  auto applied = preflight.output_actions.value().applyRegular(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  return data;
}
} // namespace

TEST_CASE("SimplnxCore::QuickSurfaceMeshFilter: Image Geometry without a Cell Attribute Matrix", "[SimplnxCore][QuickSurfaceMeshFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  RequirePreflightWithoutCellAttributeMatrix<ImageGeom>(&scope);
}

TEST_CASE("SimplnxCore::QuickSurfaceMeshFilter: Rectilinear Grid without a Cell Attribute Matrix", "[SimplnxCore][QuickSurfaceMeshFilter]")
{
  RequirePreflightWithoutCellAttributeMatrix<RectGridGeom>();
}

TEST_CASE("SimplnxCore::QuickSurfaceMeshFilter: Transferred sides match face labels", "[SimplnxCore][QuickSurfaceMeshFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const usize axis = GENERATE(0, 1, 2);
  const bool ascending = GENERATE(false, true);
  CAPTURE(scenario, axis, ascending);
  unit_test::AlgorithmTestScope scope(scenario);

  DataStructure dataStructure;
  auto* imagePtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imagePtr != nullptr);
  SizeVec3Type dims = {1, 1, 1};
  dims[axis] = 2;
  imagePtr->setDimensions(dims);
  REQUIRE(imagePtr->setOrigin({0, 0, 0}).valid());
  REQUIRE(imagePtr->setSpacing({1, 1, 1}).valid());
  const ShapeType shape = {dims[2], dims[1], dims[0]};
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cells", TupleShapeType::FromStorage(shape), imagePtr->getId());
  REQUIRE(cellsPtr != nullptr);
  imagePtr->setCellData(cellsPtr->getId());
  auto* idsPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Ids", shape, {1}, cellsPtr->getId());
  auto* valuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Cell Values", shape, {2}, cellsPtr->getId());
  auto* featuresPtr = AttributeMatrix::Create(dataStructure, "Features", TupleShapeType({3}), imagePtr->getId());
  REQUIRE(featuresPtr != nullptr);
  auto* featureValuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Feature Values", {3}, {2}, featuresPtr->getId());
  REQUIRE(idsPtr != nullptr);
  REQUIRE(valuesPtr != nullptr);
  REQUIRE(featureValuesPtr != nullptr);
  // Independent oracle: feature f owns cell tuple (10*f, 10*f+1) and feature tuple (100*f, 100*f+1).
  // Two adjacent unit cubes have exactly two internal triangles, each with labels (1, 2).
  for(usize cell = 0; cell < 2; cell++)
  {
    const int32 id = ascending ? static_cast<int32>(cell + 1) : static_cast<int32>(2 - cell);
    (*idsPtr)[cell] = id;
    for(usize component = 0; component < 2; component++)
    {
      (*valuesPtr)[2 * cell + component] = 10 * id + static_cast<int32>(component);
    }
  }
  for(usize f = 0; f < 3; f++)
  {
    (*featureValuesPtr)[2 * f] = static_cast<int32>(100 * f);
    (*featureValuesPtr)[2 * f + 1] = static_cast<int32>(100 * f + 1);
  }
  QuickSurfaceMeshFilter filter;
  Arguments args;
  args.insertOrAssign(QuickSurfaceMeshFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(QuickSurfaceMeshFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Image", "Cells", "Ids"})));
  args.insertOrAssign(QuickSurfaceMeshFilter::k_SelectedDataArrayPaths_Key,
                      std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{DataPath({"Image", "Cells", "Cell Values"})}));
  args.insertOrAssign(QuickSurfaceMeshFilter::k_SelectedFeatureDataArrayPaths_Key,
                      std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{DataPath({"Image", "Features", "Feature Values"})}));
  args.insertOrAssign(QuickSurfaceMeshFilter::k_FixProblemVoxels_Key, std::make_any<bool>(false));
  args.insertOrAssign(QuickSurfaceMeshFilter::k_RepairTriangleWinding_Key, std::make_any<bool>(false));
  args.insertOrAssign(QuickSurfaceMeshFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(DataPath({"Mesh"})));
  args.insertOrAssign(QuickSurfaceMeshFilter::k_FaceDataGroupName_Key, std::make_any<std::string>("Faces"));
  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const DataPath facePath({"Mesh", "Faces"});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(facePath.createChildPath("FaceLabels")));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(facePath.createChildPath("Cell Values")));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(facePath.createChildPath("Feature Values")));
  const auto& labels = dataStructure.getDataRefAs<Int32ArrayType>(facePath.createChildPath("FaceLabels"));
  const auto& transferredCells = dataStructure.getDataRefAs<Int32ArrayType>(facePath.createChildPath("Cell Values"));
  const auto& transferredFeatures = dataStructure.getDataRefAs<Int32ArrayType>(facePath.createChildPath("Feature Values"));
  usize internalFaces = 0;
  for(usize face = 0; face < RequireTupleCount(labels.getNumberOfTuples()); face++)
  {
    if(labels[2 * face] >= 0 && labels[2 * face + 1] >= 0)
    {
      internalFaces++;
      CHECK(labels[2 * face] == 1);
      CHECK(labels[2 * face + 1] == 2);
    }
    for(usize side = 0; side < 2; side++)
    {
      const int32 label = labels[2 * face + side];
      for(usize component = 0; component < 2; component++)
      {
        const usize index = 4 * face + 2 * side + component;
        CHECK(transferredCells[index] == (label == -1 ? 0 : 10 * label + static_cast<int32>(component)));
        CHECK(transferredFeatures[index] == (label == -1 ? 0 : 100 * label + static_cast<int32>(component)));
      }
    }
  }
  CHECK(internalFaces == 2);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::QuickSurfaceMeshFilter: Preserve winding and pruning warnings", "[SimplnxCore][QuickSurfaceMeshFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // All wall voxels have positive Feature Ids, so Background-Backed mode cannot prune any faces.
  // The multi-feature junctions also produce a winding-repair warning, verified with the mode off.
  const auto runMesh = [&scope](DataStructure& dataStructure, ChoicesParameter::ValueType mode) {
    return surface_meshing_test::RunMesherRaw<QuickSurfaceMeshFilter>(
        dataStructure, DataPath({"QuickMesh"}), mode, [](Arguments& args) { args.insertOrAssign(QuickSurfaceMeshFilter::k_FixProblemVoxels_Key, std::make_any<bool>(false)); }, true, &scope);
  };
  auto fullDataStructure = surface_meshing_test::CreateFullyIndexedPolycrystal();
  auto fullResult = runMesh(fullDataStructure, bounding_box_skin_mode::k_Off);
  SIMPLNX_RESULT_REQUIRE_VALID(fullResult);
  REQUIRE(fullResult.warnings().size() == 1);
  REQUIRE(fullResult.warnings()[0].code == -56730);

  auto backgroundBackedDataStructure = surface_meshing_test::CreateFullyIndexedPolycrystal();
  auto backgroundBackedResult = runMesh(backgroundBackedDataStructure, bounding_box_skin_mode::k_BackgroundBackedWallsOnly);
  SIMPLNX_RESULT_REQUIRE_VALID(backgroundBackedResult);
  REQUIRE(backgroundBackedResult.warnings().size() == 2);
  REQUIRE(backgroundBackedResult.warnings()[0].code == -56730);
  REQUIRE(backgroundBackedResult.warnings()[1].code == meshing_utilities::k_NoFacesPrunedWarning);
  unit_test::CheckArraysInheritTupleDims(fullDataStructure);
  unit_test::CheckArraysInheritTupleDims(backgroundBackedDataStructure);
}

TEST_CASE("SimplnxCore::QuickSurfaceMeshFilter: Feature DataArray tuple bounds", "[SimplnxCore][QuickSurfaceMeshFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image Geometry");
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({3, 1, 1});
  REQUIRE(imageGeomPtr->setOrigin({0, 0, 0}).valid());
  REQUIRE(imageGeomPtr->setSpacing({1, 1, 1}).valid());
  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "Cell Data", TupleShapeType({1, 1, 3}), imageGeomPtr->getId());
  REQUIRE(cellAmPtr != nullptr);
  imageGeomPtr->setCellData(cellAmPtr->getId());
  auto* featureIdsPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Feature Ids", {1, 1, 3}, {1}, cellAmPtr->getId());
  REQUIRE(featureIdsPtr != nullptr);
  (*featureIdsPtr)[0] = 0;
  (*featureIdsPtr)[1] = 1;
  (*featureIdsPtr)[2] = 2;
  auto* featureAmPtr = AttributeMatrix::Create(dataStructure, "Feature Data", TupleShapeType({2}), imageGeomPtr->getId());
  REQUIRE(featureAmPtr != nullptr);
  auto* featureValuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Feature Values", {2}, {1}, featureAmPtr->getId());
  REQUIRE(featureValuesPtr != nullptr);
  featureValuesPtr->fill(7);

  QuickSurfaceMeshFilter filter;
  Arguments args;
  args.insertOrAssign(QuickSurfaceMeshFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(QuickSurfaceMeshFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry", "Cell Data", "Feature Ids"})));
  args.insertOrAssign(QuickSurfaceMeshFilter::k_SelectedFeatureDataArrayPaths_Key,
                      std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{DataPath({"Image Geometry", "Feature Data", "Feature Values"})}));
  args.insertOrAssign(QuickSurfaceMeshFilter::k_FixProblemVoxels_Key, std::make_any<bool>(false));
  args.insertOrAssign(QuickSurfaceMeshFilter::k_RepairTriangleWinding_Key, std::make_any<bool>(false));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE(executeResult.result.errors().size() == 1);
  REQUIRE(executeResult.result.errors()[0].code == -62073);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::QuickSurfaceMeshFilter", "[SimplnxCore][QuickSurfaceMeshFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "quick_surface_mesh_test_v3.tar.gz", "quick_surface_mesh_test_v3");

  // Load the Small IN100 input.
  auto baseDataFilePath = fs::path(fmt::format("{}/quick_surface_mesh_test_v3/quick_surface_mesh_test_v3.dream3d", nx::core::unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);
  DataPath smallIn100Group({nx::core::constants::k_DataContainer});
  DataPath gridGeomDataPath({k_DataContainer});
  DataPath featureIdsDataPath({k_DataContainer, k_CellData, k_FeatureIds});
  DataPath ebsdCellDataPath({k_DataContainer, k_CellData});
  DataPath ebsdFeatureDataPath({k_DataContainer, k_CellFeatureData});

  // DataPath triangleParentGroup({k_DataContainer});
  DataPath computedTriangleGeomPath({"Computed QuickMesh"});
  DataPath vertexGroupDataPath = computedTriangleGeomPath.createChildPath(k_VertexDataGroupName);
  DataPath nodeTypeDataPath = vertexGroupDataPath.createChildPath(k_NodeTypeArrayName);
  DataPath faceGroupDataPath = computedTriangleGeomPath.createChildPath(k_FaceDataGroupName);
  DataPath faceLabelsDataPath = faceGroupDataPath.createChildPath(k_FaceLabelsWithSpaces);

  DataPath exemplarTriangleGeomPath({"Exemplar QuickMesh"});
  DataPath exemplarSharedTriPath = exemplarTriangleGeomPath.createChildPath(INodeGeometry2D::k_SharedFacesListName);
  DataPath exemplarSharedVertexPath = exemplarTriangleGeomPath.createChildPath(INodeGeometry0D::k_SharedVertexListName);

  {
    Arguments args;
    QuickSurfaceMeshFilter filter;

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(ebsdCellDataPath));
    auto voxelCellAttrMat = dataStructure.getDataRefAs<AttributeMatrix>(ebsdCellDataPath);
    MultiArraySelectionParameter::ValueType selectedCellArrayPaths;
    for(const auto& child : voxelCellAttrMat)
    {
      selectedCellArrayPaths.push_back(ebsdCellDataPath.createChildPath(child.second->getName()));
    }

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(ebsdFeatureDataPath));
    auto voxelFeatureAttrMat = dataStructure.getDataRefAs<AttributeMatrix>(ebsdFeatureDataPath);
    MultiArraySelectionParameter::ValueType selectedFeatureArrayPaths;
    for(const auto& child : voxelFeatureAttrMat)
    {
      selectedFeatureArrayPaths.push_back(ebsdFeatureDataPath.createChildPath(child.second->getName()));
    }

    args.insertOrAssign(QuickSurfaceMeshFilter::k_FixProblemVoxels_Key, std::make_any<bool>(false));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_RepairTriangleWinding_Key, std::make_any<bool>(false));

    args.insertOrAssign(QuickSurfaceMeshFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(gridGeomDataPath));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(featureIdsDataPath));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(selectedCellArrayPaths));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_SelectedFeatureDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(selectedFeatureArrayPaths));

    args.insertOrAssign(QuickSurfaceMeshFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(computedTriangleGeomPath));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_VertexDataGroupName_Key, std::make_any<std::string>(k_VertexDataGroupName));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_NodeTypesArrayName_Key, std::make_any<std::string>(k_NodeTypeArrayName));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_FaceDataGroupName_Key, std::make_any<std::string>(k_FaceDataGroupName));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_FaceLabelsArrayName_Key, std::make_any<std::string>(k_FaceLabelsWithSpaces));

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

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

    // The optional output supports manual inspection.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
    WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/QuickSurfaceMeshFilterTest.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif
  }
  // Verify the generated data.
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(computedTriangleGeomPath));
  TriangleGeom& triangleGeom = dataStructure.getDataRefAs<TriangleGeom>(computedTriangleGeomPath);
  IGeometry::SharedTriListType* trianglePtr = triangleGeom.getFaces();
  IGeometry::SharedVertexListType* verticesPtr = triangleGeom.getVertices();

  REQUIRE(RequireTupleCount(trianglePtr->getNumberOfTuples()) == 63440);
  REQUIRE(RequireTupleCount(verticesPtr->getNumberOfTuples()) == 28910);

  // Compare the shared vertex and triangle lists.
  CompareArrays<IGeometry::MeshIndexType>(dataStructure, exemplarSharedTriPath, computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedFacesListName));
  CompareArrays<float32>(dataStructure, exemplarSharedVertexPath, computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedVertexListName));

  DataPath exemplarFaceAttrMatPath = exemplarTriangleGeomPath.createChildPath(k_FaceDataGroupName);
  CorrectLegacyExemplarTransferOrder(dataStructure, exemplarFaceAttrMatPath);
  CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarFaceAttrMatPath, dataStructure, faceGroupDataPath, true);

  DataPath exemplarVertexAttrMatPath = exemplarTriangleGeomPath.createChildPath(k_VertexDataGroupName);
  CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarVertexAttrMatPath, dataStructure, vertexGroupDataPath, true);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::QuickSurfaceMeshFilter: Winding", "[SimplnxCore][QuickSurfaceMeshFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "quick_surface_mesh_test_v3.tar.gz", "quick_surface_mesh_test_v3");

  // Load the Small IN100 input.
  auto baseDataFilePath = fs::path(fmt::format("{}/quick_surface_mesh_test_v3/quick_surface_mesh_test_v3.dream3d", nx::core::unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);
  DataPath smallIn100Group({nx::core::constants::k_DataContainer});
  DataPath gridGeomDataPath({k_DataContainer});
  DataPath featureIdsDataPath({k_DataContainer, k_CellData, k_FeatureIds});
  DataPath ebsdCellDataPath({k_DataContainer, k_CellData});
  DataPath ebsdFeatureDataPath({k_DataContainer, k_CellFeatureData});

  // DataPath triangleParentGroup({k_DataContainer});
  DataPath computedTriangleGeomPath({"Computed QuickMesh"});
  DataPath vertexGroupDataPath = computedTriangleGeomPath.createChildPath(k_VertexDataGroupName);
  DataPath nodeTypeDataPath = vertexGroupDataPath.createChildPath(k_NodeTypeArrayName);
  DataPath faceGroupDataPath = computedTriangleGeomPath.createChildPath(k_FaceDataGroupName);
  DataPath faceLabelsDataPath = faceGroupDataPath.createChildPath(k_FaceLabelsWithSpaces);

  DataPath exemplarTriangleGeomPath({"Exemplar QuickMesh Winding"});
  DataPath exemplarSharedTriPath = exemplarTriangleGeomPath.createChildPath(INodeGeometry2D::k_SharedFacesListName);
  DataPath exemplarSharedVertexPath = exemplarTriangleGeomPath.createChildPath(INodeGeometry0D::k_SharedVertexListName);

  {
    Arguments args;
    QuickSurfaceMeshFilter filter;

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(ebsdCellDataPath));
    auto voxelCellAttrMat = dataStructure.getDataRefAs<AttributeMatrix>(ebsdCellDataPath);
    MultiArraySelectionParameter::ValueType selectedCellArrayPaths;
    for(const auto& child : voxelCellAttrMat)
    {
      selectedCellArrayPaths.push_back(ebsdCellDataPath.createChildPath(child.second->getName()));
    }

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(ebsdFeatureDataPath));
    auto voxelFeatureAttrMat = dataStructure.getDataRefAs<AttributeMatrix>(ebsdFeatureDataPath);
    MultiArraySelectionParameter::ValueType selectedFeatureArrayPaths;
    for(const auto& child : voxelFeatureAttrMat)
    {
      selectedFeatureArrayPaths.push_back(ebsdFeatureDataPath.createChildPath(child.second->getName()));
    }

    args.insertOrAssign(QuickSurfaceMeshFilter::k_FixProblemVoxels_Key, std::make_any<bool>(false));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_RepairTriangleWinding_Key, std::make_any<bool>(true));

    args.insertOrAssign(QuickSurfaceMeshFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(gridGeomDataPath));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(featureIdsDataPath));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(selectedCellArrayPaths));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_SelectedFeatureDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(selectedFeatureArrayPaths));

    args.insertOrAssign(QuickSurfaceMeshFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(computedTriangleGeomPath));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_VertexDataGroupName_Key, std::make_any<std::string>(k_VertexDataGroupName));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_NodeTypesArrayName_Key, std::make_any<std::string>(k_NodeTypeArrayName));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_FaceDataGroupName_Key, std::make_any<std::string>(k_FaceDataGroupName));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_FaceLabelsArrayName_Key, std::make_any<std::string>(k_FaceLabelsWithSpaces));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

// The optional output supports manual inspection.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
    WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/QuickSurfaceMeshFilterTest.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif
  }
  // Verify the generated data.
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(computedTriangleGeomPath));
  TriangleGeom& triangleGeom = dataStructure.getDataRefAs<TriangleGeom>(computedTriangleGeomPath);
  IGeometry::SharedTriListType* trianglePtr = triangleGeom.getFaces();
  IGeometry::SharedVertexListType* verticesPtr = triangleGeom.getVertices();

  REQUIRE(RequireTupleCount(trianglePtr->getNumberOfTuples()) == 63440);
  REQUIRE(RequireTupleCount(verticesPtr->getNumberOfTuples()) == 28910);

  // Compare the shared vertex and triangle lists.
  CompareArrays<IGeometry::MeshIndexType>(dataStructure, computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedFacesListName), exemplarSharedTriPath);
  CompareArrays<float32>(dataStructure, computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedVertexListName), exemplarSharedVertexPath);

  DataPath exemplarFaceAttrMatPath = exemplarTriangleGeomPath.createChildPath(k_FaceDataGroupName);
  CorrectLegacyExemplarTransferOrder(dataStructure, exemplarFaceAttrMatPath);
  CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarFaceAttrMatPath, dataStructure, faceGroupDataPath, true);

  DataPath exemplarVertexAttrMatPath = exemplarTriangleGeomPath.createChildPath(k_VertexDataGroupName);
  CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarVertexAttrMatPath, dataStructure, vertexGroupDataPath, true);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::QuickSurfaceMeshFilter: Problem Voxels", "[SimplnxCore][QuickSurfaceMeshFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "quick_surface_mesh_test_v3.tar.gz", "quick_surface_mesh_test_v3");

  // Load the Small IN100 input.
  auto baseDataFilePath = fs::path(fmt::format("{}/quick_surface_mesh_test_v3/quick_surface_mesh_test_v3.dream3d", nx::core::unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);
  DataPath smallIn100Group({nx::core::constants::k_DataContainer});
  DataPath gridGeomDataPath({k_DataContainer});
  DataPath featureIdsDataPath({k_DataContainer, k_CellData, k_FeatureIds});
  DataPath ebsdCellDataPath({k_DataContainer, k_CellData});
  DataPath ebsdFeatureDataPath({k_DataContainer, k_CellFeatureData});

  // DataPath triangleParentGroup({k_DataContainer});
  DataPath computedTriangleGeomPath({"Computed QuickMesh"});
  DataPath vertexGroupDataPath = computedTriangleGeomPath.createChildPath(k_VertexDataGroupName);
  DataPath nodeTypeDataPath = vertexGroupDataPath.createChildPath(k_NodeTypeArrayName);
  DataPath faceGroupDataPath = computedTriangleGeomPath.createChildPath(k_FaceDataGroupName);
  DataPath faceLabelsDataPath = faceGroupDataPath.createChildPath(k_FaceLabelsWithSpaces);

  DataPath exemplarTriangleGeomPath({"Exemplar QuickMesh Problem Voxels"});
  DataPath exemplarSharedTriPath = exemplarTriangleGeomPath.createChildPath(INodeGeometry2D::k_SharedFacesListName);
  DataPath exemplarSharedVertexPath = exemplarTriangleGeomPath.createChildPath(INodeGeometry0D::k_SharedVertexListName);

  {
    Arguments args;
    QuickSurfaceMeshFilter filter;

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(ebsdCellDataPath));
    auto voxelCellAttrMat = dataStructure.getDataRefAs<AttributeMatrix>(ebsdCellDataPath);
    MultiArraySelectionParameter::ValueType selectedCellArrayPaths;
    for(const auto& child : voxelCellAttrMat)
    {
      selectedCellArrayPaths.push_back(ebsdCellDataPath.createChildPath(child.second->getName()));
    }

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(ebsdFeatureDataPath));
    auto voxelFeatureAttrMat = dataStructure.getDataRefAs<AttributeMatrix>(ebsdFeatureDataPath);
    MultiArraySelectionParameter::ValueType selectedFeatureArrayPaths;
    for(const auto& child : voxelFeatureAttrMat)
    {
      selectedFeatureArrayPaths.push_back(ebsdFeatureDataPath.createChildPath(child.second->getName()));
    }

    args.insertOrAssign(QuickSurfaceMeshFilter::k_FixProblemVoxels_Key, std::make_any<bool>(true));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_RepairTriangleWinding_Key, std::make_any<bool>(false));

    args.insertOrAssign(QuickSurfaceMeshFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(gridGeomDataPath));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(featureIdsDataPath));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(selectedCellArrayPaths));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_SelectedFeatureDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(selectedFeatureArrayPaths));

    args.insertOrAssign(QuickSurfaceMeshFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(computedTriangleGeomPath));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_VertexDataGroupName_Key, std::make_any<std::string>(k_VertexDataGroupName));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_NodeTypesArrayName_Key, std::make_any<std::string>(k_NodeTypeArrayName));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_FaceDataGroupName_Key, std::make_any<std::string>(k_FaceDataGroupName));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_FaceLabelsArrayName_Key, std::make_any<std::string>(k_FaceLabelsWithSpaces));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

// The optional output supports manual inspection.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
    WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/QuickSurfaceMeshFilterTest.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif
  }
  // Verify the generated data.
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(computedTriangleGeomPath));
  TriangleGeom& triangleGeom = dataStructure.getDataRefAs<TriangleGeom>(computedTriangleGeomPath);
  IGeometry::SharedTriListType* trianglePtr = triangleGeom.getFaces();
  IGeometry::SharedVertexListType* verticesPtr = triangleGeom.getVertices();

  REQUIRE(RequireTupleCount(trianglePtr->getNumberOfTuples()) == 63410);
  REQUIRE(RequireTupleCount(verticesPtr->getNumberOfTuples()) == 28902);

  // Compare the shared vertex and triangle lists.
  CompareArrays<IGeometry::MeshIndexType>(dataStructure, computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedFacesListName), exemplarSharedTriPath);
  CompareArrays<float32>(dataStructure, computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedVertexListName), exemplarSharedVertexPath);

  DataPath exemplarFaceAttrMatPath = exemplarTriangleGeomPath.createChildPath(k_FaceDataGroupName);
  CorrectLegacyExemplarTransferOrder(dataStructure, exemplarFaceAttrMatPath);
  CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarFaceAttrMatPath, dataStructure, faceGroupDataPath, true);

  DataPath exemplarVertexAttrMatPath = exemplarTriangleGeomPath.createChildPath(k_VertexDataGroupName);
  CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarVertexAttrMatPath, dataStructure, vertexGroupDataPath, true);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::QuickSurfaceMeshFilter: Winding and Problem Voxels", "[SimplnxCore][QuickSurfaceMeshFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "quick_surface_mesh_test_v3.tar.gz", "quick_surface_mesh_test_v3");

  // Load the Small IN100 input.
  auto baseDataFilePath = fs::path(fmt::format("{}/quick_surface_mesh_test_v3/quick_surface_mesh_test_v3.dream3d", nx::core::unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);
  DataPath smallIn100Group({nx::core::constants::k_DataContainer});
  DataPath gridGeomDataPath({k_DataContainer});
  DataPath featureIdsDataPath({k_DataContainer, k_CellData, k_FeatureIds});
  DataPath ebsdCellDataPath({k_DataContainer, k_CellData});
  DataPath ebsdFeatureDataPath({k_DataContainer, k_CellFeatureData});

  // DataPath triangleParentGroup({k_DataContainer});
  DataPath computedTriangleGeomPath({"Computed QuickMesh"});
  DataPath vertexGroupDataPath = computedTriangleGeomPath.createChildPath(k_VertexDataGroupName);
  DataPath nodeTypeDataPath = vertexGroupDataPath.createChildPath(k_NodeTypeArrayName);
  DataPath faceGroupDataPath = computedTriangleGeomPath.createChildPath(k_FaceDataGroupName);
  DataPath faceLabelsDataPath = faceGroupDataPath.createChildPath(k_FaceLabelsWithSpaces);

  DataPath exemplarTriangleGeomPath({"Exemplar QuickMesh Problem Voxel Winding"});
  DataPath exemplarSharedTriPath = exemplarTriangleGeomPath.createChildPath(INodeGeometry2D::k_SharedFacesListName);
  DataPath exemplarSharedVertexPath = exemplarTriangleGeomPath.createChildPath(INodeGeometry0D::k_SharedVertexListName);

  {
    Arguments args;
    QuickSurfaceMeshFilter filter;

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(ebsdCellDataPath));
    auto voxelCellAttrMat = dataStructure.getDataRefAs<AttributeMatrix>(ebsdCellDataPath);
    MultiArraySelectionParameter::ValueType selectedCellArrayPaths;
    for(const auto& child : voxelCellAttrMat)
    {
      selectedCellArrayPaths.push_back(ebsdCellDataPath.createChildPath(child.second->getName()));
    }

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(ebsdFeatureDataPath));
    auto voxelFeatureAttrMat = dataStructure.getDataRefAs<AttributeMatrix>(ebsdFeatureDataPath);
    MultiArraySelectionParameter::ValueType selectedFeatureArrayPaths;
    for(const auto& child : voxelFeatureAttrMat)
    {
      selectedFeatureArrayPaths.push_back(ebsdFeatureDataPath.createChildPath(child.second->getName()));
    }

    args.insertOrAssign(QuickSurfaceMeshFilter::k_FixProblemVoxels_Key, std::make_any<bool>(true));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_RepairTriangleWinding_Key, std::make_any<bool>(true));

    args.insertOrAssign(QuickSurfaceMeshFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(gridGeomDataPath));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(featureIdsDataPath));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(selectedCellArrayPaths));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_SelectedFeatureDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(selectedFeatureArrayPaths));

    args.insertOrAssign(QuickSurfaceMeshFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(computedTriangleGeomPath));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_VertexDataGroupName_Key, std::make_any<std::string>(k_VertexDataGroupName));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_NodeTypesArrayName_Key, std::make_any<std::string>(k_NodeTypeArrayName));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_FaceDataGroupName_Key, std::make_any<std::string>(k_FaceDataGroupName));
    args.insertOrAssign(QuickSurfaceMeshFilter::k_FaceLabelsArrayName_Key, std::make_any<std::string>(k_FaceLabelsWithSpaces));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

// The optional output supports manual inspection.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
    WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/QuickSurfaceMeshFilterTest.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif
  }
  // Verify the generated data.
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(computedTriangleGeomPath));
  TriangleGeom& triangleGeom = dataStructure.getDataRefAs<TriangleGeom>(computedTriangleGeomPath);
  IGeometry::SharedTriListType* trianglePtr = triangleGeom.getFaces();
  IGeometry::SharedVertexListType* verticesPtr = triangleGeom.getVertices();

  REQUIRE(RequireTupleCount(trianglePtr->getNumberOfTuples()) == 63410);
  REQUIRE(RequireTupleCount(verticesPtr->getNumberOfTuples()) == 28902);

  // Compare the shared vertex and triangle lists.
  CompareArrays<IGeometry::MeshIndexType>(dataStructure, computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedFacesListName), exemplarSharedTriPath);
  CompareArrays<float32>(dataStructure, computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedVertexListName), exemplarSharedVertexPath);

  DataPath exemplarFaceAttrMatPath = exemplarTriangleGeomPath.createChildPath(k_FaceDataGroupName);
  CorrectLegacyExemplarTransferOrder(dataStructure, exemplarFaceAttrMatPath);
  CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarFaceAttrMatPath, dataStructure, faceGroupDataPath, true);

  DataPath exemplarVertexAttrMatPath = exemplarTriangleGeomPath.createChildPath(k_VertexDataGroupName);
  CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarVertexAttrMatPath, dataStructure, vertexGroupDataPath, true);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::QuickSurfaceMeshFilter: Strict Feature Ids", "[SimplnxCore][QuickSurfaceMeshFilter][StrictFeatureIds]")
{
  unit_test::LoadPlugins();
  const bool rectilinear = GENERATE(false, true);
  const bool fixProblemVoxels = GENERATE(false, true);
  CAPTURE(rectilinear, fixProblemVoxels);
  DataStructure dataStructure;
  const DataPath geometryPath({"Strict Geometry"});
  const DataPath cellPath = geometryPath.createChildPath("Cell Data");
  const DataPath featureIdsPath = cellPath.createChildPath("Feature Ids");
  const ShapeType shape{1, 2, 2};
  IGridGeometry* gridGeomPtr = nullptr;
  if(rectilinear)
  {
    gridGeomPtr = RectGridGeom::Create(dataStructure, geometryPath.getTargetName());
  }
  else
  {
    gridGeomPtr = ImageGeom::Create(dataStructure, geometryPath.getTargetName());
  }
  REQUIRE(gridGeomPtr != nullptr);
  gridGeomPtr->setDimensions({2, 2, 1});
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cell Data", TupleShapeType::FromStorage(shape), gridGeomPtr->getId());
  REQUIRE(cellsPtr != nullptr);
  gridGeomPtr->setCellData(*cellsPtr);
  REQUIRE(AttributeMatrix::Create(dataStructure, "Feature Data", TupleShapeType({3}), gridGeomPtr->getId()) != nullptr);
  auto* otherPtr = AttributeMatrix::Create(dataStructure, "Other Data", TupleShapeType::FromStorage(shape), gridGeomPtr->getId());
  REQUIRE(otherPtr != nullptr);
  REQUIRE(Int32ArrayType::Create(dataStructure, "Feature Ids", std::make_shared<DataStore<int32>>(shape, ShapeType{1}, 1), cellsPtr->getId()) != nullptr);
  REQUIRE(Int32ArrayType::Create(dataStructure, "Feature Ids", std::make_shared<DataStore<int32>>(shape, ShapeType{1}, 1), otherPtr->getId()) != nullptr);

  QuickSurfaceMeshFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(QuickSurfaceMeshFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(geometryPath));
  args.insertOrAssign(QuickSurfaceMeshFilter::k_FixProblemVoxels_Key, std::make_any<bool>(fixProblemVoxels));
  DataPath selectedPath = featureIdsPath;
  int32 expectedCode = 0;
  SECTION("Correct Cell Attribute Matrix")
  {
  }
  SECTION("Feature Ids in another Attribute Matrix with the same tuple shape")
  {
    selectedPath = geometryPath.createChildPath("Other Data").createChildPath("Feature Ids");
    expectedCode = fixProblemVoxels ? -76532 : 0;
  }
  SECTION("Feature Ids through an alias of the Cell Attribute Matrix")
  {
    auto* alternateParentPtr = DataGroup::Create(dataStructure, "Alternate Parent");
    REQUIRE(alternateParentPtr != nullptr);
    REQUIRE(dataStructure.setAdditionalParent(cellsPtr->getId(), alternateParentPtr->getId()));
    selectedPath = DataPath({"Alternate Parent", "Cell Data", "Feature Ids"});
    REQUIRE(gridGeomPtr->getCellDataPath() == cellPath);
  }
  SECTION("Feature Ids with fewer tuples than grid cells")
  {
    selectedPath = DataPath({"Short Feature Ids"});
    REQUIRE(Int32ArrayType::Create(dataStructure, "Short Feature Ids", std::make_shared<DataStore<int32>>(ShapeType{3}, ShapeType{1}, 1)) != nullptr);
    expectedCode = -76533;
  }
  SECTION("Feature Ids with more tuples than grid cells")
  {
    selectedPath = DataPath({"Long Feature Ids"});
    REQUIRE(Int32ArrayType::Create(dataStructure, "Long Feature Ids", std::make_shared<DataStore<int32>>(ShapeType{5}, ShapeType{1}, 1)) != nullptr);
    expectedCode = -76533;
  }
  args.insertOrAssign(QuickSurfaceMeshFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(selectedPath));
  const auto result = filter.preflight(dataStructure, args);
  if(expectedCode == 0)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
    const auto& modificationsRef = result.output_actions.value().modified_actions;
    if(fixProblemVoxels)
    {
      REQUIRE(modificationsRef.size() == 1);
      CHECK(modificationsRef.front().modified_path == featureIdsPath);
      CHECK(modificationsRef.front().modified_type == DataObjectModification::ModifiedType::Modified);
    }
    else
    {
      CHECK(modificationsRef.empty());
    }
  }
  else
  {
    REQUIRE(result.output_actions.invalid());
    REQUIRE(result.output_actions.errors().size() == 1);
    const auto& errorRef = result.output_actions.errors().front();
    CHECK(errorRef.code == expectedCode);
    CHECK(errorRef.message.find(selectedPath.toString()) != std::string::npos);
    CHECK(errorRef.message.find(geometryPath.toString()) != std::string::npos);
    if(expectedCode == -76532)
    {
      CHECK(errorRef.message.find(cellPath.toString()) != std::string::npos);
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::QuickSurfaceMeshFilter: SIMPL Backwards Compatibility", "[SimplnxCore][QuickSurfaceMeshFilter][BackwardsCompatibility]")
{
  const std::string version = GENERATE("6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "QuickSurfaceMeshFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<QuickSurfaceMeshFilter>::uuid);
  if(version == "6_5")
  {
    CHECK(args.value<bool>(QuickSurfaceMeshFilter::k_FixProblemVoxels_Key) == true);
  }
  CHECK(args.value<DataPath>(QuickSurfaceMeshFilter::k_GridGeometryDataPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<DataPath>(QuickSurfaceMeshFilter::k_CellFeatureIdsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<std::vector<DataPath>>(QuickSurfaceMeshFilter::k_SelectedDataArrayPaths_Key) ==
        std::vector<DataPath>{DataPath({"DataContainer", "CellData", "Phases"}), DataPath({"DataContainer", "CellData", "Confidence"})});
  CHECK(args.value<DataPath>(QuickSurfaceMeshFilter::k_CreatedTriangleGeometryPath_Key) == DataPath({"Surface"}));
  CHECK(args.value<std::string>(QuickSurfaceMeshFilter::k_VertexDataGroupName_Key) == "Vertices");
  CHECK(args.value<std::string>(QuickSurfaceMeshFilter::k_NodeTypesArrayName_Key) == "NodeTypes");
  CHECK(args.value<std::string>(QuickSurfaceMeshFilter::k_FaceDataGroupName_Key) == "Faces");
  CHECK(args.value<std::string>(QuickSurfaceMeshFilter::k_FaceLabelsArrayName_Key) == "Labels");
}

TEST_CASE("SimplnxCore::QuickSurfaceMeshFilter: Problem voxel correction handles every body diagonal", "[SimplnxCore][QuickSurfaceMeshFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  const usize diagonal = GENERATE(0, 1, 2, 3);
  CAPTURE(scenario, diagonal);
  DataStructure dataStructure;
  auto* geometryPtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(geometryPtr != nullptr);
  geometryPtr->setDimensions({2, 2, 2});
  REQUIRE(geometryPtr->setSpacing({2, 3, 5}).valid());
  REQUIRE(geometryPtr->setOrigin({10, 20, 30}).valid());
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cells", TupleShapeType({2, 2, 2}), geometryPtr->getId());
  REQUIRE(cellsPtr != nullptr);
  geometryPtr->setCellData(cellsPtr->getId());
  const DataPath idsPath({"Image", "Cells", "Ids"});
  auto* idsPtr = Int32ArrayType::Create(dataStructure, "Ids", data_store_utilities::CreateDataStore<int32>(dataStructure, idsPath, {2, 2, 2}, {1}), cellsPtr->getId());
  REQUIRE(idsPtr != nullptr);
  // Opposite corners in X-fastest order are (0,7), (1,6), (2,5), and (3,4).
  std::array<int32, 8> input = {1, 1, 1, 1, 1, 1, 1, 1};
  input[diagonal] = 2;
  input[7 - diagonal] = 3;
  auto writeResult = idsPtr->getDataStoreRef().copyFromBuffer(0, input);
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  QuickSurfaceMeshFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(QuickSurfaceMeshFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(QuickSurfaceMeshFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(idsPath));
  args.insertOrAssign(QuickSurfaceMeshFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(DataPath({"Mesh"})));
  args.insertOrAssign(QuickSurfaceMeshFilter::k_FixProblemVoxels_Key, std::make_any<bool>(true));
  args.insertOrAssign(QuickSurfaceMeshFilter::k_RepairTriangleWinding_Key, std::make_any<bool>(false));
  args.insertOrAssign(QuickSurfaceMeshFilter::k_BoundingBoxSkinMode_Key, std::make_any<ChoicesParameter::ValueType>(bounding_box_skin_mode::k_Off));
  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  std::array<int32, 8> actual{};
  auto readResult = idsPtr->getDataStoreRef().copyIntoBuffer(0, actual);
  SIMPLNX_RESULT_REQUIRE_VALID(readResult);
  auto firstAllowed = input;
  auto secondAllowed = input;
  firstAllowed[diagonal] = 1;
  secondAllowed[7 - diagonal] = 1;
  CHECK((actual == firstAllowed || actual == secondAllowed));
  CHECK(std::count(actual.cbegin(), actual.cend(), 1) == 7);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(DataPath({"Mesh"})));
  // One minority voxel leaves 24 outer faces plus 3 internal faces, each split into two triangles.
  CHECK(dataStructure.getDataRefAs<TriangleGeom>(DataPath({"Mesh"})).getNumberOfFaces() == 54);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEMPLATE_TEST_CASE("SimplnxCore::QuickSurfaceMeshFilter: Independent runs make identical problem voxel corrections", "[SimplnxCore][QuickSurfaceMeshFilter]", QuickSurfaceMeshDirect,
                   QuickSurfaceMeshScanline)
{
  QuickSurfaceMeshInputValues inputs;
  inputs.fix_problem_voxels = true;
  inputs.bounding_box_skin_mode = bounding_box_skin_mode::k_Off;
  inputs.grid_geom_data_path = surface_meshing_test::k_ImageGeomPath;
  inputs.feature_ids_array_path = surface_meshing_test::k_FeatureIdsPath;
  inputs.triangle_geometry_path = DataPath({"Mesh"});
  inputs.vertex_group_data_path = inputs.triangle_geometry_path.createChildPath("Vertex Data");
  inputs.node_types_data_path = inputs.vertex_group_data_path.createChildPath("NodeTypes");
  inputs.face_group_data_path = inputs.triangle_geometry_path.createChildPath("Face Data");
  inputs.face_labels_data_path = inputs.face_group_data_path.createChildPath("FaceLabels");

  const auto filterArgs = surface_meshing_test::BuildMesherArgs<QuickSurfaceMeshFilter>(inputs.triangle_geometry_path, inputs.bounding_box_skin_mode, [&](Arguments& args) {
    args.insertOrAssign(QuickSurfaceMeshFilter::k_FixProblemVoxels_Key, std::make_any<bool>(inputs.fix_problem_voxels));
  });

  DataStructure first = MakeProblemVoxelInput(inputs, filterArgs);
  DataStructure second = MakeProblemVoxelInput(inputs, filterArgs);
  const IFilter::MessageHandler handler;
  const std::atomic_bool shouldCancel = false;
  // Preflight checked the cell IDs and its actions created the mesh outputs. The filter constructs each algorithm
  // just before running it, which would reseed the old shared generator and hide the interference.
  TestType firstMesh(first, handler, shouldCancel, &inputs);
  TestType secondMesh(second, handler, shouldCancel, &inputs);
  auto firstResult = firstMesh();
  SIMPLNX_RESULT_REQUIRE_VALID(firstResult);
  auto secondResult = secondMesh();
  SIMPLNX_RESULT_REQUIRE_VALID(secondResult);

  const auto& firstIds = first.getDataRefAs<Int32ArrayType>(inputs.feature_ids_array_path);
  const auto& secondIds = second.getDataRefAs<Int32ArrayType>(inputs.feature_ids_array_path);
  CHECK(std::count_if(firstIds.cbegin(), firstIds.cend(), [](int32 id) { return id != 0; }) == 16);
  unit_test::CompareDataArrays<int32>(firstIds, secondIds);
}
