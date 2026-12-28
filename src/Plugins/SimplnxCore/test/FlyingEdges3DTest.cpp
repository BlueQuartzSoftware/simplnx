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
#include "simplnx/UnitTest/CellTupleCountTest.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <catch2/catch.hpp>

#include <array>
#include <cmath>
#include <limits>
#include <type_traits>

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
  imagePtr->setUnits(IGeometry::LengthUnit::Millimeter);
  imagePtr->setDimensions({3, 3, 3});
  REQUIRE(imagePtr->setOrigin({0, 0, 0}).valid());
  REQUIRE(imagePtr->setSpacing({6, 6, 6}).valid());
  auto* cellsPtr = AttributeMatrix::Create(ds, "Cell Data", TupleShapeType({3, 3, 3}), imagePtr->getId());
  REQUIRE(cellsPtr != nullptr);
  imagePtr->setCellData(*cellsPtr);
  auto* valuesPtr = unit_test::CreateTestDataArray<float32>(ds, "X", {3, 3, 3}, {1}, cellsPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  for(usize i = 0; i < RequireTupleCount(valuesPtr->getNumberOfTuples()); ++i)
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
  const auto preflightResult = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  DataStructure preview = ds;
  const auto applied = preflightResult.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto* pendingPtr = preview.getDataAs<TriangleGeom>(contourPath);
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

  const auto result = scope.executeFilter(filter, ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto* meshPtr = ds.getDataAs<TriangleGeom>(contourPath);
  REQUIRE(meshPtr != nullptr);
  CHECK(meshPtr->getUnits() == IGeometry::LengthUnit::Millimeter);
  REQUIRE(meshPtr->getNumberOfFaces() > 0);
  // The isoplane lies halfway between X samples 3 and 9 and spans the Y and Z sample centers.
  const auto bounds = meshPtr->getBoundingBox();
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
    REQUIRE(kExemplarsVertArray.getTupleShape().copyDimensions() == kNxVertArray.getTupleShape().copyDimensions());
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
  unit_test::SetGridDimensionsAndCellData(imageGeomPtr, {2, 3, 2}, {12});
  REQUIRE(imageGeomPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());

  // A matching array is valid outside Cell Data; short and long arrays must fail preflight.
  const usize tuples = GENERATE(usize{0}, usize{11}, usize{12}, usize{13});
  CAPTURE(tuples);
  const auto inputPath = unit_test::CreateCellTupleCountInput<float32>(dataStructure, {tuples}, 0.0F);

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
    unit_test::RequireCellTupleCountError(result.output_actions, -10510, inputPath, tuples, "'Image' has 12 cells");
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
  auto* cellAMPtr = AttributeMatrix::Create(dataStructure, "Cell Data", TupleShapeType::FromStorage(tupleShape), imageGeomPtr->getId());
  REQUIRE(cellAMPtr != nullptr);
  imageGeomPtr->setCellData(*cellAMPtr);

  const DataPath inputPath({"Image", "Cell Data", "Values"});
  auto store = data_store_utilities::CreateDataStore<float32>(dataStructure, inputPath, tupleShape, ShapeType{components});
  REQUIRE(store != nullptr);
  auto* inputPtr = Float32ArrayType::Create(dataStructure, "Values", store, cellAMPtr->getId());
  REQUIRE(inputPtr != nullptr);
  REQUIRE(imageGeomPtr->getNumberOfCells() == 24);
  REQUIRE(RequireTupleCount(inputPtr->getNumberOfTuples()) == 24);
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
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cell Data", TupleShapeType({1, 1, 2}), imagePtr->getId());
  REQUIRE(cellsPtr != nullptr);
  imagePtr->setCellData(*cellsPtr);
  const bool boolean = GENERATE(false, true);
  if(boolean)
  {
    REQUIRE(BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, "Input", {2}, {1}) != nullptr);
  }
  else
  {
    REQUIRE(StringArray::CreateWithValues(dataStructure, "Input", {2}, {"one", "two"}) != nullptr);
  }

  const FlyingEdges3DFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(FlyingEdges3DFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FlyingEdges3DFilter::k_SelectedDataArrayPath_Key, std::make_any<DataPath>(DataPath({"Input"})));
  IFilter::PreflightResult preflight;
  REQUIRE_NOTHROW(preflight = filter.preflight(dataStructure, args));
  SIMPLNX_RESULT_REQUIRE_INVALID(preflight.output_actions);
  REQUIRE(preflight.output_actions.errors().front().code == (boolean ? filter_parameter::constants::k_ValidateAllowedTypeError : filter_parameter::constants::k_ValidateArrayTypeError));
  REQUIRE(preflight.output_actions.errors().front().message.find("Input") != std::string::npos);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEMPLATE_TEST_CASE("SimplnxCore::FlyingEdges3D fractional edge interpolation", "[SimplnxCore][FlyingEdges3D][L17]", int32, uint8, uint32, float32)
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  // Inverted puts the high value at corner (0,0,0), so every cut edge descends.
  // Unsigned types then wrap if the weight is subtracted in T.
  const bool inverted = GENERATE(false, true);
  CAPTURE(inverted);
  unit_test::AlgorithmTestScope algorithmTestScope(scenario);
  DataStructure dataStructure;
  auto* imagePtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imagePtr != nullptr);
  imagePtr->setDimensions({2, 2, 2});
  REQUIRE(imagePtr->setOrigin({1.0F, 2.0F, 3.0F}).valid());
  REQUIRE(imagePtr->setSpacing({2.0F, 4.0F, 6.0F}).valid());
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cell Data", TupleShapeType({2, 2, 2}), imagePtr->getId());
  REQUIRE(cellsPtr != nullptr);
  imagePtr->setCellData(*cellsPtr);
  auto* valuesPtr = DataArray<TestType>::Create(dataStructure, "Values", std::make_shared<DataStore<TestType>>(cellsPtr->getShape().requireDimensions(), ShapeType{1}, 0), cellsPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  valuesPtr->fill(static_cast<TestType>(inverted ? 0 : 10));
  (*valuesPtr)[0] = static_cast<TestType>(inverted ? 10 : 0);

  FlyingEdges3DFilter filter;
  Arguments args;
  args.insertOrAssign(FlyingEdges3DFilter::k_IsoVal_Key, std::make_any<float64>(3.0));
  args.insertOrAssign(FlyingEdges3DFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FlyingEdges3DFilter::k_SelectedDataArrayPath_Key, std::make_any<DataPath>(DataPath({"Image", "Cell Data", "Values"})));
  args.insertOrAssign(FlyingEdges3DFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(DataPath({"Contour"})));
  auto result = algorithmTestScope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const DataPath contourPath({"Contour"});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(contourPath));
  const auto& contour = dataStructure.getDataRefAs<TriangleGeom>(contourPath);
  REQUIRE(contour.getNumberOfVertices() == 3);
  REQUIRE(contour.getNumberOfFaces() == 1);
  const auto& vertices = contour.getVerticesRef();
  const DataPath normalsPath = contourPath.createChildPath(INodeGeometry0D::k_VertexAttributeMatrixName).createChildPath(contour_test::k_VertexNormals);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(normalsPath));
  const auto& normals = dataStructure.getDataRefAs<Float32ArrayType>(normalsPath);
  // getPosCube samples each value at its cell center, origin + (index + 0.5) * spacing,
  // so corner (0,0,0) is at (2, 4, 6) and its neighbors are at (4, 4, 6), (2, 8, 6) and (2, 4, 12).
  // Only corner (0,0,0) is on its own side of iso. Each incident edge crosses at
  // t = (3 - 0) / (10 - 0) = 0.3, or t = (3 - 10) / (0 - 10) = 0.7 when inverted.
  const std::array<std::array<float32, 3>, 3> ascendingVertices = {{{2.6F, 4.0F, 6.0F}, {2.0F, 5.2F, 6.0F}, {2.0F, 4.0F, 7.8F}}};
  const std::array<std::array<float32, 3>, 3> descendingVertices = {{{3.4F, 4.0F, 6.0F}, {2.0F, 6.8F, 6.0F}, {2.0F, 4.0F, 10.2F}}};
  // One-sided negative gradients: the crossing-axis component stays -/+10/spacing;
  // the other components interpolate from -/+10/spacing to zero.
  const std::array<std::array<float32, 3>, 3> ascendingNormals = {{{-5.0F, -1.75F, -7.0F / 6.0F}, {-3.5F, -2.5F, -7.0F / 6.0F}, {-3.5F, -1.75F, -10.0F / 6.0F}}};
  const std::array<std::array<float32, 3>, 3> descendingNormals = {{{5.0F, 0.75F, 0.5F}, {1.5F, 2.5F, 0.5F}, {1.5F, 0.75F, 10.0F / 6.0F}}};
  const auto& expectedVertices = inverted ? descendingVertices : ascendingVertices;
  const auto& expectedNormals = inverted ? descendingNormals : ascendingNormals;
  std::array<bool, 3> seen = {};
  for(usize vertex = 0; vertex < 3; ++vertex)
  {
    usize axis = 0;
    if(!(vertices[3 * vertex] > 2.0F))
    {
      axis = vertices[3 * vertex + 1] > 4.0F ? 1 : 2;
    }
    REQUIRE_FALSE(seen[axis]);
    seen[axis] = true;
    for(usize component = 0; component < 3; ++component)
    {
      CHECK(vertices[3 * vertex + component] == Approx(expectedVertices[axis][component]).margin(1.0e-6));
      CHECK(normals[3 * vertex + component] == Approx(expectedNormals[axis][component]).margin(1.0e-6));
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEMPLATE_TEST_CASE("SimplnxCore::FlyingEdges3D 64-bit integer edge interpolation", "[SimplnxCore][FlyingEdges3D][L17]", int64, uint64)
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);

  struct EdgeCase
  {
    TestType corner0;
    TestType others;
    float64 iso_val;
    TestType iso_as_t;
    std::array<std::array<float32, 3>, 3> vertices;
  };
  // The filter receives the Contour Value as float64 and converts it with static_cast<T>.
  // Every isoVal below is exactly representable in float64 AND in T, so the cast is exact
  // (checked with isoAsT). Corner (0,0,0) holds corner0 and the other seven corners hold
  // others, so only the three edges incident on corner (0,0,0) are cut, each with
  // t = (iso - corner0) / (others - corner0). The values are sampled at cell centers, so the
  // vertices are (2 + 2t, 4, 6), (2, 4 + 4t, 6) and (2, 4, 6 + 6t). Cases 0/1: the endpoints and the iso value all round to the same float64
  // (2^54), so subtracting after converting to float64 gives 0/0. Cases 2/3: the full type
  // range, where subtracting in T overflows or wraps. Cases 4/5: values next to the type limit
  // that again round to one float64. Even cases ascend, odd cases descend.
  const std::array<std::array<float32, 3>, 3> half = {{{3.0F, 4.0F, 6.0F}, {2.0F, 6.0F, 6.0F}, {2.0F, 4.0F, 9.0F}}};
  const std::array<std::array<float32, 3>, 3> quarter = {{{2.5F, 4.0F, 6.0F}, {2.0F, 5.0F, 6.0F}, {2.0F, 4.0F, 7.5F}}};
  const std::array<std::array<float32, 3>, 3> threeQuarters = {{{3.5F, 4.0F, 6.0F}, {2.0F, 7.0F, 6.0F}, {2.0F, 4.0F, 10.5F}}};
  constexpr TestType k_Min = std::numeric_limits<TestType>::min();
  constexpr TestType k_Max = std::numeric_limits<TestType>::max();
  std::array<EdgeCase, 6> cases = {};
  // 2^54 - 1 < 2^54 < 2^54 + 1: t = 1 / 2 both ways.
  cases[0] = {static_cast<TestType>(18014398509481983ULL), static_cast<TestType>(18014398509481985ULL), 18014398509481984.0, static_cast<TestType>(18014398509481984ULL), half};
  cases[1] = {static_cast<TestType>(18014398509481985ULL), static_cast<TestType>(18014398509481983ULL), 18014398509481984.0, static_cast<TestType>(18014398509481984ULL), half};
  if constexpr(std::is_signed_v<TestType>)
  {
    // iso = 2^62. Ascending: t = (2^62 + 2^63) / (2^64 - 1) = 0.75 + 4.1e-20.
    // Descending: t = (2^62 - (2^63 - 1)) / (-2^63 - (2^63 - 1)) = (2^62 - 1) / (2^64 - 1) = 0.25 - 4.1e-20.
    cases[2] = {k_Min, k_Max, 4611686018427387904.0, static_cast<TestType>(4611686018427387904LL), threeQuarters};
    cases[3] = {k_Max, k_Min, 4611686018427387904.0, static_cast<TestType>(4611686018427387904LL), quarter};
    // iso = -2^63 + 1024, endpoints -2^63 + 1023 and -2^63 + 1025: t = 1 / 2.
    cases[4] = {k_Min + 1023, k_Min + 1025, -9223372036854774784.0, k_Min + 1024, half};
    cases[5] = {k_Min + 1025, k_Min + 1023, -9223372036854774784.0, k_Min + 1024, half};
  }
  else
  {
    // iso = 2^62. Ascending: t = 2^62 / (2^64 - 1) = 0.25 + 1.4e-20.
    // Descending: t = (2^62 - (2^64 - 1)) / (0 - (2^64 - 1)) = (3 * 2^62 - 1) / (2^64 - 1) = 0.75 - 1.4e-20.
    cases[2] = {k_Min, k_Max, 4611686018427387904.0, static_cast<TestType>(4611686018427387904ULL), quarter};
    cases[3] = {k_Max, k_Min, 4611686018427387904.0, static_cast<TestType>(4611686018427387904ULL), threeQuarters};
    // iso = 2^64 - 2048, endpoints 2^64 - 2049 and 2^64 - 2047: t = 1 / 2.
    cases[4] = {k_Max - 2048, k_Max - 2046, 18446744073709549568.0, k_Max - 2047, half};
    cases[5] = {k_Max - 2046, k_Max - 2048, 18446744073709549568.0, k_Max - 2047, half};
  }
  const usize caseIndex = GENERATE(range(usize{0}, usize{6}));
  CAPTURE(caseIndex);
  const EdgeCase& edgeCase = cases[caseIndex];
  REQUIRE(static_cast<TestType>(edgeCase.iso_val) == edgeCase.iso_as_t);
  REQUIRE(static_cast<float64>(edgeCase.iso_as_t) == edgeCase.iso_val);

  unit_test::AlgorithmTestScope algorithmTestScope(scenario);
  DataStructure dataStructure;
  auto* imagePtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imagePtr != nullptr);
  imagePtr->setDimensions({2, 2, 2});
  REQUIRE(imagePtr->setOrigin({1.0F, 2.0F, 3.0F}).valid());
  REQUIRE(imagePtr->setSpacing({2.0F, 4.0F, 6.0F}).valid());
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cell Data", TupleShapeType({2, 2, 2}), imagePtr->getId());
  REQUIRE(cellsPtr != nullptr);
  imagePtr->setCellData(*cellsPtr);
  auto* valuesPtr = DataArray<TestType>::Create(dataStructure, "Values", std::make_shared<DataStore<TestType>>(cellsPtr->getShape().requireDimensions(), ShapeType{1}, 0), cellsPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  valuesPtr->fill(edgeCase.others);
  (*valuesPtr)[0] = edgeCase.corner0;

  FlyingEdges3DFilter filter;
  Arguments args;
  args.insertOrAssign(FlyingEdges3DFilter::k_IsoVal_Key, std::make_any<float64>(edgeCase.iso_val));
  args.insertOrAssign(FlyingEdges3DFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FlyingEdges3DFilter::k_SelectedDataArrayPath_Key, std::make_any<DataPath>(DataPath({"Image", "Cell Data", "Values"})));
  args.insertOrAssign(FlyingEdges3DFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(DataPath({"Contour"})));
  auto result = algorithmTestScope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const DataPath contourPath({"Contour"});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(contourPath));
  const auto& contour = dataStructure.getDataRefAs<TriangleGeom>(contourPath);
  REQUIRE(contour.getNumberOfVertices() == 3);
  REQUIRE(contour.getNumberOfFaces() == 1);
  const auto& vertices = contour.getVerticesRef();
  const DataPath normalsPath = contourPath.createChildPath(INodeGeometry0D::k_VertexAttributeMatrixName).createChildPath(contour_test::k_VertexNormals);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(normalsPath));
  const auto& normals = dataStructure.getDataRefAs<Float32ArrayType>(normalsPath);
  std::array<bool, 3> seen = {};
  for(usize vertex = 0; vertex < 3; ++vertex)
  {
    const float32 x = vertices[3 * vertex];
    const float32 y = vertices[3 * vertex + 1];
    const float32 z = vertices[3 * vertex + 2];
    CAPTURE(vertex, x, y, z);
    REQUIRE(std::isfinite(x));
    REQUIRE(std::isfinite(y));
    REQUIRE(std::isfinite(z));
    for(usize component = 0; component < 3; ++component)
    {
      REQUIRE(std::isfinite(normals[3 * vertex + component]));
    }
    // The nearest wrong answer (a snapped vertex) is 0.5 away; NaN already failed above.
    usize axis = 0;
    if(!(x > 2.0F))
    {
      axis = y > 4.0F ? 1 : 2;
    }
    REQUIRE_FALSE(seen[axis]);
    seen[axis] = true;
    CHECK(x == Approx(edgeCase.vertices[axis][0]).epsilon(0.0).margin(1.0e-5));
    CHECK(y == Approx(edgeCase.vertices[axis][1]).epsilon(0.0).margin(1.0e-5));
    CHECK(z == Approx(edgeCase.vertices[axis][2]).epsilon(0.0).margin(1.0e-5));
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
