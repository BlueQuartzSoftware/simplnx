#include "SimplnxCore/Filters/FlyingEdges3DFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/IParameter.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <catch2/catch.hpp>

using namespace nx::core;
using namespace nx::core::unit_test;

namespace contour_test
{
const float64 k_IsoVal = 328;

const std::string k_ImageGeometryName = "Geometry";
const std::string k_DataName = "Data";
const std::string k_VertexNormals = "VertexNormals";

const DataPath k_GeometryPath = DataPath({k_ImageGeometryName});
const DataPath k_DataPath = k_GeometryPath.createChildPath(constants::k_CellDataWithSpaces).createChildPath(k_DataName);

const std::string k_NewTriangleContourName = "Contouring Test";
const std::string k_ExemplarTriangleContourName = "Contouring Geometry";

const DataPath k_ExemplarContourPath = DataPath({k_ExemplarTriangleContourName});
const DataPath k_NewContourPath = DataPath({k_NewTriangleContourName});

const DataPath k_ExemplarNormals = k_ExemplarContourPath.createChildPath(INodeGeometry0D::k_VertexAttributeMatrixName).createChildPath(k_VertexNormals);
const DataPath k_NewNormals = k_NewContourPath.createChildPath(INodeGeometry0D::k_VertexAttributeMatrixName).createChildPath(k_VertexNormals);
} // namespace contour_test

TEST_CASE("SimplnxCore::FlyingEdges3D: Contour passes through the physical cell samples", "[SimplnxCore][FlyingEdges3D]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure ds;
  auto* imagePtr = ImageGeom::Create(ds, "Samples");
  REQUIRE(imagePtr != nullptr);
  imagePtr->setDimensions({3, 3, 3});
  REQUIRE(imagePtr->setOrigin({0, 0, 0}).valid());
  REQUIRE(imagePtr->setSpacing({6, 6, 6}).valid());
  auto* cellsPtr = AttributeMatrix::Create(ds, "Cell Data", {3, 3, 3}, imagePtr->getId());
  REQUIRE(cellsPtr != nullptr);
  imagePtr->setCellData(*cellsPtr);
  auto* valuesPtr = unit_test::CreateTestDataArray<float32>(ds, "X", {3, 3, 3}, {1}, cellsPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  for(usize i = 0; i < valuesPtr->getNumberOfTuples(); ++i)
  {
    (*valuesPtr)[i] = 3.0F + static_cast<float32>(i % 3) * 6.0F;
  }
  FlyingEdges3DFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(FlyingEdges3DFilter::k_IsoVal_Key, float64{6.0});
  args.insertOrAssign(FlyingEdges3DFilter::k_SelectedImageGeometryPath_Key, DataPath({"Samples"}));
  args.insertOrAssign(FlyingEdges3DFilter::k_SelectedDataArrayPath_Key, DataPath({"Samples", "Cell Data", "X"}));
  const DataPath contourPath({"Contour"});
  args.insertOrAssign(FlyingEdges3DFilter::k_CreatedTriangleGeometryPath_Key, contourPath);
  const auto result = scope.executeFilter(filter, ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE_NOTHROW(ds.getDataRefAs<TriangleGeom>(contourPath));
  const auto& mesh = ds.getDataRefAs<TriangleGeom>(contourPath);
  REQUIRE(mesh.getNumberOfFaces() > 0);
  // The isoplane lies halfway between X samples 3 and 9 and spans the Y and Z sample centers.
  const auto bounds = mesh.getBoundingBox();
  CHECK(bounds.getMinPoint() == Vec3<float32>{6, 3, 3});
  CHECK(bounds.getMaxPoint() == Vec3<float32>{6, 15, 15});
  unit_test::CheckArraysInheritTupleDims(ds);
}

TEST_CASE("SimplnxCore::Image Contouring Valid Execution", "[SimplnxCore][FlyingEdges3D]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "flying_edges_exemplar_v2.tar.gz", "flying_edges_exemplar.dream3d");

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope algorithmTestScope(scenario);

  // Read Exemplar DREAM3D File Filter
  auto exemplarFilePath = fs::path(fmt::format("{}/flying_edges_exemplar.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = LoadDataStructure(exemplarFilePath);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(contour_test::k_DataPath));
  algorithmTestScope.requireExpectedStore(dataStructure.getDataRefAs<Float32ArrayType>(contour_test::k_DataPath));

  {
    // Instantiate the filter and an Arguments Object
    FlyingEdges3DFilter filter;
    Arguments args;

    // Create default Parameters for the filter.
    args.insertOrAssign(FlyingEdges3DFilter::k_IsoVal_Key, std::make_any<float64>(contour_test::k_IsoVal));
    // Selected Data Objects
    args.insertOrAssign(FlyingEdges3DFilter::k_SelectedImageGeometryPath_Key, std::make_any<GeometrySelectionParameter::ValueType>(contour_test::k_GeometryPath));
    args.insertOrAssign(FlyingEdges3DFilter::k_SelectedDataArrayPath_Key, std::make_any<DataPath>(contour_test::k_DataPath));
    // Output Path
    args.insertOrAssign(FlyingEdges3DFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataGroupCreationParameter::ValueType>(contour_test::k_NewContourPath));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    // The archive has 70 faces but an incorrect face AttributeMatrix size.
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(contour_test::k_ExemplarContourPath));
    auto& exemplarContourTriGeom = dataStructure.getDataRefAs<TriangleGeom>(contour_test::k_ExemplarContourPath);
    auto faceAttributeMatrixResizeResult = exemplarContourTriGeom.getFaceAttributeMatrixRef().resizeTuples({70});
    SIMPLNX_RESULT_REQUIRE_VALID(faceAttributeMatrixResizeResult);

    // Execute the filter and check the result
    auto executeResult = algorithmTestScope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  // Compare the results
  {
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(contour_test::k_NewContourPath));
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(contour_test::k_ExemplarContourPath));
    auto& newContourTriGeom = dataStructure.getDataRefAs<TriangleGeom>(contour_test::k_NewContourPath);
    auto& exemplarContourTriGeom = dataStructure.getDataRefAs<TriangleGeom>(contour_test::k_ExemplarContourPath);

    const auto& kNxVertArray = newContourTriGeom.getVerticesRef();
    const auto& kExemplarsVertArray = exemplarContourTriGeom.getVerticesRef();
    algorithmTestScope.requireExpectedStore(kNxVertArray);

    REQUIRE(kExemplarsVertArray.getComponentShape() == kNxVertArray.getComponentShape());
    REQUIRE(kExemplarsVertArray.getTupleShape() == kNxVertArray.getTupleShape());
    // The archive located samples at cell corners. Its 0.25 spacing places each center 0.125 farther along each axis.
    for(usize i = 0; i < kExemplarsVertArray.getSize(); ++i)
    {
      CAPTURE(i);
      CHECK(kNxVertArray[i] == Approx(kExemplarsVertArray[i] + 0.125F).epsilon(0.0).margin(unit_test::k_Epsilon));
    }

    const auto& kNxTriArray = newContourTriGeom.getFacesRef();
    const auto& kExemplarsTriArray = exemplarContourTriGeom.getFacesRef();
    algorithmTestScope.requireExpectedStore(kNxTriArray);

    CompareDataArrays<IGeometry::MeshIndexType>(kExemplarsTriArray, kNxTriArray);

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(contour_test::k_NewNormals));
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(contour_test::k_ExemplarNormals));
    const auto& kNxNormalsArray = dataStructure.getDataRefAs<Float32ArrayType>(contour_test::k_NewNormals);
    const auto& kExemplarsNormalsArray = dataStructure.getDataRefAs<Float32ArrayType>(contour_test::k_ExemplarNormals);
    algorithmTestScope.requireExpectedStore(kNxNormalsArray);

    CompareDataArrays<float32>(kExemplarsNormalsArray, kNxNormalsArray);
  }

#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/image_contouring_test.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::Image Contouring FlyingEdges3D: Geometry cell tuple count", "[SimplnxCore][FlyingEdges3D][TupleCount]")
{
  using FilterType = FlyingEdges3DFilter;
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({2, 3, 2});
  REQUIRE(imageGeomPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());
  auto* cellAMPtr = AttributeMatrix::Create(dataStructure, "Cell Data", ShapeType{12}, imageGeomPtr->getId());
  REQUIRE(cellAMPtr != nullptr);
  imageGeomPtr->setCellData(*cellAMPtr);

  // A matching array is valid outside Cell Data; short and long arrays must fail preflight.
  const usize tuples = GENERATE(usize{0}, usize{11}, usize{12}, usize{13});
  CAPTURE(tuples);
  auto* otherAMPtr = AttributeMatrix::Create(dataStructure, "Other Data", ShapeType{tuples});
  REQUIRE(otherAMPtr != nullptr);
  REQUIRE(DataArray<float32>::Create(dataStructure, "Values", std::make_shared<DataStore<float32>>(otherAMPtr->getShape(), ShapeType{1}, 0), otherAMPtr->getId()) != nullptr);
  const DataPath inputPath({"Other Data", "Values"});

  FilterType filter;
  Arguments args;
  args.insertOrAssign(FilterType::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FilterType::k_SelectedDataArrayPath_Key, std::make_any<DataPath>(inputPath));

  const auto result = filter.preflight(dataStructure, args);
  if(tuples == 12)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    const auto& errorRef = result.output_actions.errors()[0];
    REQUIRE(errorRef.code == -10510);
    const DataPath& expectedPath = inputPath;
    const usize expectedTuples = tuples;
    REQUIRE(errorRef.message.find(expectedPath.toString()) != std::string::npos);
    REQUIRE(errorRef.message.find(fmt::format("has {} tuples", expectedTuples)) != std::string::npos);
    REQUIRE(errorRef.message.find("'Image' has 12 cells") != std::string::npos);
  }
}

TEST_CASE("SimplnxCore::FlyingEdges3D component contract", "[SimplnxCore][FlyingEdges3D][ComponentContract]")
{
  const usize components = GENERATE(usize{1}, usize{3});
  CAPTURE(components);

  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({4, 3, 2});
  REQUIRE(imageGeomPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());
  const ShapeType tupleShape{2, 3, 4};
  auto* cellAMPtr = AttributeMatrix::Create(dataStructure, "Cell Data", tupleShape, imageGeomPtr->getId());
  REQUIRE(cellAMPtr != nullptr);
  imageGeomPtr->setCellData(*cellAMPtr);

  const DataPath inputPath({"Image", "Cell Data", "Values"});
  auto store = data_store_utilities::CreateDataStore<float32>(dataStructure, inputPath, tupleShape, ShapeType{components});
  REQUIRE(store != nullptr);
  auto* inputPtr = Float32ArrayType::Create(dataStructure, "Values", store, cellAMPtr->getId());
  REQUIRE(inputPtr != nullptr);
  REQUIRE(imageGeomPtr->getNumberOfCells() == 24);
  REQUIRE(inputPtr->getNumberOfTuples() == 24);
  REQUIRE(inputPtr->getNumberOfComponents() == components);

  const FlyingEdges3DFilter filter;
  Arguments args;
  args.insertOrAssign(FlyingEdges3DFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FlyingEdges3DFilter::k_SelectedDataArrayPath_Key, std::make_any<DataPath>(inputPath));

  const auto result = filter.preflight(dataStructure, args);
  if(components == 1)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    REQUIRE(result.output_actions.errors()[0].code == filter_parameter::constants::k_ValidateTupleShapeValue);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::FlyingEdges3D: rejects nonnumeric input arrays", "[SimplnxCore][FlyingEdges3D]")
{
  DataStructure dataStructure;
  auto* imagePtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imagePtr != nullptr);
  imagePtr->setDimensions({2, 1, 1});
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cell Data", {1, 1, 2}, imagePtr->getId());
  REQUIRE(cellsPtr != nullptr);
  imagePtr->setCellData(*cellsPtr);
  REQUIRE(StringArray::CreateWithValues(dataStructure, "Input", {2}, {"one", "two"}) != nullptr);

  const FlyingEdges3DFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(FlyingEdges3DFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FlyingEdges3DFilter::k_SelectedDataArrayPath_Key, std::make_any<DataPath>(DataPath({"Input"})));
  IFilter::PreflightResult preflight;
  REQUIRE_NOTHROW(preflight = filter.preflight(dataStructure, args));
  SIMPLNX_RESULT_REQUIRE_INVALID(preflight.output_actions);
  REQUIRE(preflight.output_actions.errors().front().code == filter_parameter::constants::k_ValidateArrayTypeError);
  REQUIRE(preflight.output_actions.errors().front().message.find("Input") != std::string::npos);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
