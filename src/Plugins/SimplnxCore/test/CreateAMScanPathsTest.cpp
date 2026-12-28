#include <catch2/catch.hpp>

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/Geometry/EdgeGeom.hpp"
#include "simplnx/Filter/Actions/CreateGeometry1DAction.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include "SimplnxCore/Filters/Algorithms/CreateAMScanPaths.hpp"
#include "SimplnxCore/Filters/CreateAMScanPathsFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace fs = std::filesystem;
using namespace nx::core;
using namespace nx::core::constants;
using namespace nx::core::unit_test;

namespace
{
const nx::core::DataPath k_ExemplarEdgeGeometryPath = DataPath({"Exemplar Slice Geometry"});
const nx::core::DataPath k_ExemplarScanVectorsPath = DataPath({"Exemplar Scan Paths Geometry"});
const nx::core::DataPath k_RegionIdsPath = DataPath({"Exemplar Slice Geometry", "Edge Data", "Part Number"});
const nx::core::DataPath k_SliceIdsPath = DataPath({"Exemplar Slice Geometry", "Edge Data", "Slice Ids"});

const nx::core::DataPath k_ComputedScanVectorsPath = DataPath({"Output Scan Vectors"});

const DataObjectNameParameter::ValueType k_EdgeData("Edge Data");
// const DataObjectNameParameter::ValueType k_VertexData("VertexData");
const DataObjectNameParameter::ValueType k_RegionIdsName("RegionIds");
} // namespace

TEST_CASE("SimplnxCore::CreateAMScanPathsFilter: Valid Filter Execution", "[SimplnxCore][CreateAMScanPathsFilter]")
{
  unit_test::LoadPlugins();

  //  Read Exemplar DREAM3D File Filter
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "7_0_SurfaceMesh_Test_Files_v2.tar.gz", "7_0_SurfaceMesh_Test_Files");
  auto baseDataFilePath = fs::path(fmt::format("{}/7_0_SurfaceMesh_Test_Files/7_0_SurfaceMesh_Test_Files.dream3d", unit_test::k_TestFilesDir));

  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);

  // Instantiate the filter, a DataStructure object and an Arguments Object
  CreateAMScanPathsFilter filter;
  DataStructure ds;
  Arguments args;

  // Create default Parameters for the filter.
  args.insertOrAssign(CreateAMScanPathsFilter::k_HatchSpacing_Key, std::make_any<float32>(0.14f));
  args.insertOrAssign(CreateAMScanPathsFilter::k_StripeWidth_Key, std::make_any<float32>(7.0f));
  args.insertOrAssign(CreateAMScanPathsFilter::k_RotationAngle, std::make_any<float32>(67.0f));
  args.insertOrAssign(CreateAMScanPathsFilter::k_CADSliceDataContainerPath_Key, std::make_any<DataPath>(k_ExemplarEdgeGeometryPath));
  args.insertOrAssign(CreateAMScanPathsFilter::k_CADSliceIdsArrayPath_Key, std::make_any<DataPath>(k_SliceIdsPath));
  args.insertOrAssign(CreateAMScanPathsFilter::k_CADRegionIdsArrayPath_Key, std::make_any<DataPath>(k_RegionIdsPath));
  args.insertOrAssign(CreateAMScanPathsFilter::k_HatchDataContainerPath_Key, std::make_any<DataPath>(k_ComputedScanVectorsPath));
  args.insertOrAssign(CreateAMScanPathsFilter::k_VertexAttributeMatrixName_Key, std::make_any<DataObjectNameParameter::ValueType>(k_VertexData));
  args.insertOrAssign(CreateAMScanPathsFilter::k_HatchAttributeMatrixName_Key, std::make_any<DataObjectNameParameter::ValueType>(k_EdgeData));
  args.insertOrAssign(CreateAMScanPathsFilter::k_RegionIdsArrayName_Key, std::make_any<DataObjectNameParameter::ValueType>(k_RegionIdsName));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  DataStructure snapshot = dataStructure;
  const auto applied = preflightResult.output_actions.value().applyAll(snapshot, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto* outputPtr = snapshot.getDataAs<EdgeGeom>(k_ComputedScanVectorsPath);
  REQUIRE(outputPtr != nullptr);
  CHECK_FALSE(outputPtr->getVerticesRef().getNumberOfTuples().has_value());
  CHECK_FALSE(outputPtr->getEdgesRef().getNumberOfTuples().has_value());
  CHECK_FALSE(outputPtr->getEdgeAttributeMatrixRef().getNumberOfTuples().has_value());

  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result)

// Write out the .dream3d file now
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  std::cout << "Writing File: " << fmt::format("{}/create_am_scan_paths_test.dream3d", unit_test::k_BinaryTestOutputDir) << "\n";
  WriteTestDataStructure(dataStructure, fmt::format("{}/create_am_scan_paths_test.dream3d", unit_test::k_BinaryTestOutputDir));
#endif

  // Compare the exemplar and the computed outputs
  {
    auto* exemplarGeomPtr = dataStructure.getDataAs<IGeometry>(k_ExemplarScanVectorsPath);
    auto* computedGeomPtr = dataStructure.getDataAs<IGeometry>(k_ComputedScanVectorsPath);
    REQUIRE(unit_test::CompareIGeometry(exemplarGeomPtr, computedGeomPtr));
  }

  {
    DataPath exemplarDataArray = k_ExemplarScanVectorsPath.createChildPath("EdgeData").createChildPath(k_SliceIdsPath.getTargetName());
    DataPath computedDataArray = k_ComputedScanVectorsPath.createChildPath(k_EdgeData).createChildPath(k_SliceIdsPath.getTargetName());
    unit_test::CompareArrays<int32>(dataStructure, exemplarDataArray, computedDataArray);
  }

  {
    DataPath exemplarDataArray = k_ExemplarScanVectorsPath.createChildPath("EdgeData").createChildPath("RegionIds");
    DataPath computedDataArray = k_ComputedScanVectorsPath.createChildPath(k_EdgeData).createChildPath(k_RegionIdsName);
    unit_test::CompareArrays<int32>(dataStructure, exemplarDataArray, computedDataArray);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CreateAMScanPathsFilter: SIMPL Backwards Compatibility", "[SimplnxCore][CreateAMScanPathsFilter][BackwardsCompatibility]")
{
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / "6_5" / "CreateAMScanPathsFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<CreateAMScanPathsFilter>::uuid);
  CHECK(args.value<float32>(CreateAMScanPathsFilter::k_StripeWidth_Key) == Approx(2.5f));
  CHECK(args.value<float32>(CreateAMScanPathsFilter::k_HatchSpacing_Key) == Approx(2.5f));
  CHECK(args.value<DataPath>(CreateAMScanPathsFilter::k_CADSliceDataContainerPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<DataPath>(CreateAMScanPathsFilter::k_CADSliceIdsArrayPath_Key) == DataPath({"DataContainer", "CellData", "SliceIds"}));
  CHECK(args.value<DataPath>(CreateAMScanPathsFilter::k_CADRegionIdsArrayPath_Key) == DataPath({"DataContainer", "CellData", "RegionIds"}));
  CHECK(args.value<DataPath>(CreateAMScanPathsFilter::k_HatchDataContainerPath_Key) == DataPath({"HatchDataContainer"}));
  CHECK(args.value<std::string>(CreateAMScanPathsFilter::k_VertexAttributeMatrixName_Key) == "VertexData");
  CHECK(args.value<std::string>(CreateAMScanPathsFilter::k_HatchAttributeMatrixName_Key) == "HatchData");
  CHECK(args.value<std::string>(CreateAMScanPathsFilter::k_RegionIdsArrayName_Key) == "RegionIds");
}

namespace
{
void CreateSamplingEdges(DataStructure& ds, bool squares = false)
{
  auto result = CreateEdgeGeometryActionType(DataPath({"Edges"}), squares ? 8 : 1, squares ? 8 : 2, "Vertex Data", "Edge Data", "Vertices", "Edges").apply(ds, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE_NOTHROW(ds.getDataRefAs<EdgeGeom>(DataPath({"Edges"})));
  auto& geom = ds.getDataRefAs<EdgeGeom>(DataPath({"Edges"}));
  auto& vertices = geom.getVerticesRef();
  auto& edges = geom.getEdgesRef();
  if(squares)
  {
    const std::array<float32, 24> coords = {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 0, 0, 1, 1, 0, 1, 1, 1, 1, 0, 1, 1};
    auto write = vertices.getDataStoreRef().copyFromBuffer(0, nonstd::span<const float32>(coords));
    SIMPLNX_RESULT_REQUIRE_VALID(write);
    for(usize i = 0; i < 8; ++i)
    {
      edges[2 * i] = i;
      edges[2 * i + 1] = (i / 4) * 4 + (i + 1) % 4;
    }
    for(const auto& name : {"Layers", "Regions"})
    {
      auto array = CreateArrayAction(DataType::int32, TupleShapeType({8}), {1}, DataPath({"Edges", "Edge Data", name})).apply(ds, IDataAction::Mode::Execute);
      SIMPLNX_RESULT_REQUIRE_VALID(array);
      REQUIRE_NOTHROW(ds.getDataRefAs<Int32ArrayType>(DataPath({"Edges", "Edge Data", name})));
      auto& values = ds.getDataRefAs<Int32ArrayType>(DataPath({"Edges", "Edge Data", name}));
      for(usize i = 0; i < 8; ++i)
      {
        values[i] = std::string(name) == "Layers" ? static_cast<int32>(i / 4) : 0;
      }
    }
  }
  else
  {
    const std::array<float32, 6> coords = {0, 0, 0, 2, 0, 0};
    auto write = vertices.getDataStoreRef().copyFromBuffer(0, nonstd::span<const float32>(coords));
    SIMPLNX_RESULT_REQUIRE_VALID(write);
    edges[0] = 0;
    edges[1] = 1;
  }
}

Arguments MakeSamplingArgs(const CreateAMScanPathsFilter& filter)
{
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(CreateAMScanPathsFilter::k_CADSliceDataContainerPath_Key, DataPath({"Edges"}));
  args.insertOrAssign(CreateAMScanPathsFilter::k_CADSliceIdsArrayPath_Key, DataPath({"Edges", "Edge Data", "Layers"}));
  args.insertOrAssign(CreateAMScanPathsFilter::k_CADRegionIdsArrayPath_Key, DataPath({"Edges", "Edge Data", "Regions"}));
  args.insertOrAssign(CreateAMScanPathsFilter::k_HatchDataContainerPath_Key, DataPath({"Hatches"}));
  args.insertOrAssign(CreateAMScanPathsFilter::k_HatchSpacing_Key, 0.5F);
  args.insertOrAssign(CreateAMScanPathsFilter::k_RotationAngle, 0.0F);
  return args;
}
} // namespace

TEST_CASE("SimplnxCore::CreateAMScanPathsFilter: Finite hatch controls", "[SimplnxCore][CreateAMScanPathsFilter][SpatialSamplingControls]")
{
  DataStructure ds;
  CreateSamplingEdges(ds, true);
  CreateAMScanPathsFilter filter;
  auto args = MakeSamplingArgs(filter);
  const auto angle = GENERATE(0.0F, -90.0F);
  args.insertOrAssign(CreateAMScanPathsFilter::k_RotationAngle, angle);
  auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE_NOTHROW(ds.getDataRefAs<EdgeGeom>(DataPath({"Hatches"})));
  const auto& output = ds.getDataRefAs<EdgeGeom>(DataPath({"Hatches"}));
  REQUIRE(output.getNumberOfEdges() > 0);
  const auto& vertices = output.getVerticesRef();
  const auto& edges = output.getEdgesRef();
  for(usize edge = 0; edge < output.getNumberOfEdges(); ++edge)
  {
    for(usize end = 0; end < 2; ++end)
    {
      const auto vertex = edges[2 * edge + end];
      const auto x = vertices[3 * vertex];
      const auto y = vertices[3 * vertex + 1];
      const auto z = vertices[3 * vertex + 2];
      CHECK(x >= -1e-6F);
      CHECK(x <= 1 + 1e-6F);
      CHECK(y >= -1e-6F);
      CHECK(y <= 1 + 1e-6F);
      CHECK((z == 0 || z == 1));
      CHECK((std::abs(x) < 1e-6F || std::abs(x - 1) < 1e-6F || std::abs(y) < 1e-6F || std::abs(y - 1) < 1e-6F));
    }
    if(angle == 0)
    {
      CHECK(vertices[3 * edges[2 * edge] + 1] == Approx(vertices[3 * edges[2 * edge + 1] + 1]));
    }
  }
  unit_test::CheckArraysInheritTupleDims(ds);
}

TEST_CASE("SimplnxCore::CreateAMScanPathsFilter: Tiny hatch spacing stops execution", "[SimplnxCore][CreateAMScanPathsFilter]")
{
  constexpr float32 k_MinY = 1000.0F;
  const auto row = GENERATE(0, 1, 2);
  const float32 spacing = row == 2 ? 1e-4F : 1e-5F;
  constexpr std::array<float32, 3> k_Heights = {1.0F, 16.0F, 200.0F};
  const float32 height = k_Heights[row];
  CHECK((k_MinY + spacing == k_MinY) == (row < 2));

  DataStructure ds;
  CreateSamplingEdges(ds, true);
  const DataPath inputPath({"Edges"});
  REQUIRE_NOTHROW(ds.getDataRefAs<EdgeGeom>(inputPath));
  auto& vertices = ds.getDataRefAs<EdgeGeom>(inputPath).getVerticesRef();
  for(usize vertex = 0; vertex < RequireTupleCount(vertices.getNumberOfTuples()); ++vertex)
  {
    const usize yIndex = 3 * vertex + 1;
    vertices[yIndex] = k_MinY + height * vertices[yIndex];
  }

  CreateAMScanPathsFilter filter;
  auto args = MakeSamplingArgs(filter);
  args.insertOrAssign(CreateAMScanPathsFilter::k_HatchSpacing_Key, spacing);
  const auto preflight = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().size() == 1);
  CHECK(result.result.errors()[0].code == (row == 0 ? -86227 : -86210));
  CHECK(result.result.errors()[0].message.find("Increase Hatch Spacing") != std::string::npos);
}

TEST_CASE("SimplnxCore::CreateAMScanPathsFilter: Rounded hatch count is within the line limit", "[SimplnxCore][CreateAMScanPathsFilter]")
{
  constexpr float32 k_HatchSpacing = 9e-5F;
  constexpr float32 k_MinY = 1024.0F;
  constexpr float32 k_MaxY = 1129.0F;
  // All coordinates are in the same float32 exponent range. The original
  // recurrence advances one float32 step, even though the requested step is smaller.
  constexpr float64 k_RoundedStep = 1.0 / 8192.0;
  REQUIRE((k_MaxY - k_MinY) / k_RoundedStep < 1'000'000);
  REQUIRE((k_MaxY - k_MinY) / k_HatchSpacing > 1'000'000);

  DataStructure ds;
  CreateSamplingEdges(ds);
  const DataPath inputPath({"Edges"});
  for(const auto& name : {"Layers", "Regions"})
  {
    auto action = CreateArrayAction(DataType::int32, TupleShapeType({1}), {1}, inputPath.createChildPath("Edge Data").createChildPath(name)).apply(ds, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(action);
  }
  REQUIRE_NOTHROW(ds.getDataRefAs<EdgeGeom>(inputPath));
  auto& vertices = ds.getDataRefAs<EdgeGeom>(inputPath).getVerticesRef();
  vertices[1] = k_MinY;
  vertices[4] = k_MaxY;

  CreateAMScanPathsFilter filter;
  auto args = MakeSamplingArgs(filter);
  args.insertOrAssign(CreateAMScanPathsFilter::k_HatchSpacing_Key, k_HatchSpacing);
  const auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto* hatchesPtr = ds.getDataAs<EdgeGeom>(DataPath({"Hatches"}));
  REQUIRE(hatchesPtr != nullptr);
  // One isolated edge gives one intersection. It gives no hatch segment.
  CHECK(hatchesPtr->getNumberOfEdges() == 0);
}

TEST_CASE("SimplnxCore::CreateAMScanPathsFilter: Hatch position narrowing", "[SimplnxCore][CreateAMScanPathsFilter]")
{
  const bool isStart = GENERATE(false, true);
  CAPTURE(isStart);
  const float64 max = std::numeric_limits<float32>::max();
  const float32 inside = std::nextafter(std::numeric_limits<float32>::max(), 0.0F);
  const int32 code = isStart ? -86249 : -86250;
  const DataPath inputPath({"Edges"});
  const auto check = [&](float64 y) { return create_am_scan_paths_detail::CheckedHatchY(y, isStart, inputPath); };
  for(const auto position : {static_cast<float64>(inside), -static_cast<float64>(inside)})
  {
    const auto result = check(position);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    CHECK(result.value() == (position < 0 ? -inside : inside));
  }
  for(const float64 position : {std::nextafter(max, std::numeric_limits<float64>::infinity()), std::nextafter(-max, -std::numeric_limits<float64>::infinity()),
                                std::numeric_limits<float64>::infinity(), std::numeric_limits<float64>::quiet_NaN()})
  {
    const auto result = check(position);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    CHECK(result.errors()[0].code == code);
    CHECK(result.errors()[0].message.find(isStart ? "first hatch line" : "hatch line position") != std::string::npos);
  }
}

TEST_CASE("SimplnxCore::CreateAMScanPathsFilter: Intersection X ordering laws", "[SimplnxCore][CreateAMScanPathsFilter]")
{
  constexpr auto k_Nan = std::numeric_limits<float32>::quiet_NaN();
  constexpr auto k_Inf = std::numeric_limits<float32>::infinity();
  const std::array<float32, 8> ordered = {-k_Inf, -3, -0.0F, 0.0F, 2, k_Inf, k_Nan, -k_Nan};
  const std::array<int, 8> rank = {0, 1, 2, 2, 3, 4, 5, 5};
  const auto lessPtr = create_am_scan_paths_detail::IntersectionXLess;
  for(usize a = 0; a < ordered.size(); ++a)
  {
    CHECK_FALSE(lessPtr(ordered[a], ordered[a]));
    for(usize b = 0; b < ordered.size(); ++b)
    {
      CHECK(lessPtr(ordered[a], ordered[b]) == (rank[a] < rank[b]));
      if(lessPtr(ordered[a], ordered[b]))
      {
        CHECK_FALSE(lessPtr(ordered[b], ordered[a]));
        for(const auto c : ordered)
        {
          if(lessPtr(ordered[b], c))
          {
            CHECK(lessPtr(ordered[a], c));
          }
        }
      }
    }
  }
}

TEST_CASE("SimplnxCore::CreateAMScanPathsFilter: Mixed intersection X coordinates", "[SimplnxCore][CreateAMScanPathsFilter]")
{
  DataStructure ds;
  const DataPath inputPath({"Edges"});
  const auto geometry = CreateEdgeGeometryActionType(inputPath, 4, 8, "Vertex Data", "Edge Data", "Vertices", "Edges").apply(ds, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(geometry);
  for(const auto* const namePtr : {"Layers", "Regions"})
  {
    const auto path = inputPath.createChildPath("Edge Data").createChildPath(namePtr);
    const auto array = CreateArrayAction(DataType::int32, TupleShapeType({4}), {1}, path).apply(ds, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(array);
    REQUIRE_NOTHROW(ds.getDataRefAs<Int32ArrayType>(path));
    ds.getDataRefAs<Int32ArrayType>(path).fill(0);
  }
  REQUIRE_NOTHROW(ds.getDataRefAs<EdgeGeom>(inputPath));
  auto& geom = ds.getDataRefAs<EdgeGeom>(inputPath);
  // The only hatch is at Y=0. The first edge gives 0 * infinity in X.
  const std::array<float32, 24> coords = {-2e38F, -2e38F, 0, 2e38F, 2e38F, 0, 3, -1, 0, 3, 1, 0, 1, -1, 0, 1, 1, 0, 2, -1, 0, 2, 1, 0};
  const auto write = geom.getVerticesRef().getDataStoreRef().copyFromBuffer(0, nonstd::span<const float32>(coords));
  SIMPLNX_RESULT_REQUIRE_VALID(write);
  for(usize i = 0; i < 8; ++i)
  {
    geom.getEdgesRef()[i] = i;
  }

  const CreateAMScanPathsFilter filter;
  auto args = MakeSamplingArgs(filter);
  args.insertOrAssign(CreateAMScanPathsFilter::k_HatchSpacing_Key, 3e38F);
  const auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto* hatchesPtr = ds.getDataAs<EdgeGeom>(DataPath({"Hatches"}));
  REQUIRE(hatchesPtr != nullptr);
  REQUIRE(hatchesPtr->getNumberOfEdges() == 2);
  REQUIRE(hatchesPtr->getNumberOfVertices() == 4);
  const auto& points = hatchesPtr->getVerticesRef();
  CHECK(points[0] == 1);
  CHECK(points[3] == 2);
  CHECK(points[6] == 3);
  CHECK(std::isnan(points[9]));
}

TEST_CASE("SimplnxCore::CreateAMScanPathsFilter: First hatch in the coordinate range", "[SimplnxCore][CreateAMScanPathsFilter]")
{
  const bool overflow = GENERATE(false, true);
  CAPTURE(overflow);
  DataStructure ds;
  CreateSamplingEdges(ds, true);
  const DataPath inputPath({"Edges"});
  REQUIRE_NOTHROW(ds.getDataRefAs<EdgeGeom>(inputPath));
  auto& geom = ds.getDataRefAs<EdgeGeom>(inputPath);
  const float32 limit = std::numeric_limits<float32>::max();
  const float32 nearLimit = std::nextafter(limit, 0.0F);
  for(usize vertex = 4; vertex < 8; ++vertex)
  {
    geom.setVertexCoordinate(vertex, {overflow ? limit : static_cast<float32>(vertex), overflow ? -limit : -nearLimit, 1});
  }

  const CreateAMScanPathsFilter filter;
  auto args = MakeSamplingArgs(filter);
  args.insertOrAssign(CreateAMScanPathsFilter::k_HatchSpacing_Key, nearLimit);
  args.insertOrAssign(CreateAMScanPathsFilter::k_RotationAngle, overflow ? 45.0F : 0.0F);
  const auto result = filter.execute(ds, args);
  if(overflow)
  {
    // The second slice rotates by 45 degrees. Its Y coordinate is below the float32 range.
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
    REQUIRE(result.result.errors().size() == 1);
    CHECK(result.result.errors()[0].code == -86249);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  }
}

TEST_CASE("SimplnxCore::CreateAMScanPathsFilter: Scan vector geometry below an Attribute Matrix", "[SimplnxCore][CreateAMScanPathsFilter][L02]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure;
  const DataPath slicePath({"Slice Geometry"});
  const auto created = CreateEdgeGeometryActionType(slicePath, 1, 2, "Vertex Data", "Edge Data", "Vertices", "Edges").apply(dataStructure, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  auto* edgeDataPtr = dataStructure.getDataAs<AttributeMatrix>(slicePath.createChildPath("Edge Data"));
  REQUIRE(edgeDataPtr != nullptr);
  REQUIRE(unit_test::CreateTestDataArray<int32>(dataStructure, "Slice Ids", {1}, {1}, edgeDataPtr->getId()) != nullptr);
  REQUIRE(unit_test::CreateTestDataArray<int32>(dataStructure, "Part Number", {1}, {1}, edgeDataPtr->getId()) != nullptr);

  auto* imagePtr = DataGroup::Create(dataStructure, "Image");
  REQUIRE(imagePtr != nullptr);
  REQUIRE(AttributeMatrix::Create(dataStructure, "Cell Data", TupleShapeType({1}), imagePtr->getId()) != nullptr);

  // The parent path 'Image/Cell Data/Sub' of the scan vector geometry needs a DataGroup inside an Attribute Matrix
  const DataPath hatchPath({"Image", "Cell Data", "Sub", "X"});
  Arguments args;
  args.insertOrAssign(CreateAMScanPathsFilter::k_CADSliceDataContainerPath_Key, std::make_any<DataPath>(DataPath({"Slice Geometry"})));
  args.insertOrAssign(CreateAMScanPathsFilter::k_CADSliceIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Slice Geometry", "Edge Data", "Slice Ids"})));
  args.insertOrAssign(CreateAMScanPathsFilter::k_CADRegionIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Slice Geometry", "Edge Data", "Part Number"})));
  args.insertOrAssign(CreateAMScanPathsFilter::k_HatchDataContainerPath_Key, std::make_any<DataPath>(hatchPath));
  args.insertOrAssign(CreateAMScanPathsFilter::k_HatchAttributeMatrixName_Key, std::make_any<DataObjectNameParameter::ValueType>(k_EdgeData));
  args.insertOrAssign(CreateAMScanPathsFilter::k_RegionIdsArrayName_Key, std::make_any<DataObjectNameParameter::ValueType>(k_RegionIdsName));

  CreateAMScanPathsFilter filter;
  Pipeline pipeline;
  auto pipelineFilter = std::make_shared<PipelineFilter>(filter.clone(), args);
  REQUIRE(pipeline.push_back(pipelineFilter));
  REQUIRE_FALSE(pipeline.preflight(dataStructure, std::atomic_bool{false}));
  REQUIRE_FALSE(pipelineFilter->getErrors().empty());
  REQUIRE(pipelineFilter->getErrors().front().code == -5403);
  REQUIRE_FALSE(dataStructure.containsData(hatchPath));
  REQUIRE_FALSE(dataStructure.containsData(hatchPath.getParent()));
}

TEST_CASE("SimplnxCore::CreateAMScanPathsFilter: Hatch crossings at vertices", "[SimplnxCore][CreateAMScanPathsFilter][L13]")
{
  unit_test::LoadPlugins();
  const bool reverseEdges = GENERATE(false, true);
  CAPTURE(reverseEdges);
  std::vector<float32> inputVertices;
  std::vector<float32> expectedVertices;
  SECTION("Diamond through vertices and tangent extrema")
  {
    // At y=0 and y=2 the hatch only touches a tip. At y=1 it crosses
    // (-1,1) and (1,1), so exactly one segment must survive.
    inputVertices = {0, 0, 0, 1, 1, 0, 0, 2, 0, -1, 1, 0};
    expectedVertices = {-1, 1, 0, 1, 1, 0};
  }
  SECTION("Square with hatch-parallel boundary edges")
  {
    // Half-open [minY,maxY) includes y=0 and y=1, excludes y=2.
    // Horizontal edges do not contribute crossings of their own.
    inputVertices = {0, 0, 0, 2, 0, 0, 2, 2, 0, 0, 2, 0};
    expectedVertices = {0, 0, 0, 2, 0, 0, 0, 1, 0, 2, 1, 0};
  }

  DataStructure dataStructure;
  auto* geomPtr = EdgeGeom::Create(dataStructure, "Polygon");
  REQUIRE(geomPtr != nullptr);
  geomPtr->setUnits(IGeometry::LengthUnit::Millimeter);
  auto* verticesPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Vertices", {4}, {3}, geomPtr->getId());
  REQUIRE(verticesPtr != nullptr);
  geomPtr->setVertices(*verticesPtr);
  for(usize i = 0; i < inputVertices.size(); i++)
  {
    (*verticesPtr)[i] = inputVertices[i];
  }
  auto* edgesPtr = IGeometry::MeshIndexArrayType::CreateWithStore<DataStore<IGeometry::MeshIndexType>>(dataStructure, "Edges", {4}, {2}, geomPtr->getId());
  REQUIRE(edgesPtr != nullptr);
  geomPtr->setEdgeList(*edgesPtr);
  for(usize i = 0; i < 4; i++)
  {
    (*edgesPtr)[2 * i] = reverseEdges ? (i + 1) % 4 : i;
    (*edgesPtr)[2 * i + 1] = reverseEdges ? i : (i + 1) % 4;
  }
  auto* edgeDataPtr = AttributeMatrix::Create(dataStructure, "Edge Data", TupleShapeType({4}), geomPtr->getId());
  REQUIRE(edgeDataPtr != nullptr);
  geomPtr->setEdgeAttributeMatrix(*edgeDataPtr);
  REQUIRE(unit_test::CreateTestDataArray<int32>(dataStructure, "Slice Ids", {4}, {1}, edgeDataPtr->getId()) != nullptr);
  REQUIRE(unit_test::CreateTestDataArray<int32>(dataStructure, "Part Number", {4}, {1}, edgeDataPtr->getId()) != nullptr);

  Arguments args;
  args.insertOrAssign(CreateAMScanPathsFilter::k_HatchSpacing_Key, std::make_any<float32>(1.0f));
  args.insertOrAssign(CreateAMScanPathsFilter::k_RotationAngle, std::make_any<float32>(0.0f));
  args.insertOrAssign(CreateAMScanPathsFilter::k_CADSliceDataContainerPath_Key, std::make_any<DataPath>(DataPath({"Polygon"})));
  args.insertOrAssign(CreateAMScanPathsFilter::k_CADSliceIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Polygon", "Edge Data", "Slice Ids"})));
  args.insertOrAssign(CreateAMScanPathsFilter::k_CADRegionIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Polygon", "Edge Data", "Part Number"})));
  args.insertOrAssign(CreateAMScanPathsFilter::k_HatchDataContainerPath_Key, std::make_any<DataPath>(k_ComputedScanVectorsPath));
  args.insertOrAssign(CreateAMScanPathsFilter::k_HatchAttributeMatrixName_Key, std::make_any<std::string>(k_EdgeData));
  args.insertOrAssign(CreateAMScanPathsFilter::k_RegionIdsArrayName_Key, std::make_any<std::string>(k_RegionIdsName));

  CreateAMScanPathsFilter filter;
  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto* outputPtr = dataStructure.getDataAs<EdgeGeom>(k_ComputedScanVectorsPath);
  REQUIRE(outputPtr != nullptr);
  CHECK(outputPtr->getUnits() == IGeometry::LengthUnit::Millimeter);
  REQUIRE(outputPtr->getNumberOfEdges() == expectedVertices.size() / 6);
  REQUIRE(outputPtr->getNumberOfVertices() == expectedVertices.size() / 3);
  const auto& outputVertices = outputPtr->getVerticesRef();
  const auto& outputEdges = outputPtr->getEdgesRef();
  for(usize i = 0; i < expectedVertices.size(); i++)
  {
    CAPTURE(i);
    REQUIRE(outputVertices[i] == expectedVertices[i]);
  }
  for(usize i = 0; i < outputEdges.getSize(); i++)
  {
    REQUIRE(outputEdges[i] == i);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::CreateAMScanPathsFilter: Hatches stay inside separate and subdivided contours", "[SimplnxCore][CreateAMScanPathsFilter]")
{
  // The expected hatches are worked out by hand. Hatch rows run at y = 0, 0.5, 1 and so on. A row crosses a
  // contour edge when y lies in the half-open range [minY, maxY) of that edge, so a row along the bottom of a
  // contour gets a hatch and a row along the top does not.
  std::vector<float32> inputVertices;
  std::vector<IGeometry::MeshIndexType> inputEdges;
  // Each expected hatch is {y, smaller x, larger x}, and the list is sorted.
  std::vector<std::array<float32, 3>> expectedHatches;
  SECTION("Two unit squares on the same hatch rows (issue #1795)")
  {
    // A hatch that joins x = 1 to x = 3 crosses the gap between the squares.
    inputVertices = {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 3, 0, 0, 4, 0, 0, 4, 1, 0, 3, 1, 0};
    inputEdges = {0, 1, 1, 2, 2, 3, 3, 0, 4, 5, 5, 6, 6, 7, 7, 4};
    expectedHatches = {{0.0f, 0.0f, 1.0f}, {0.0f, 3.0f, 4.0f}, {0.5f, 0.0f, 1.0f}, {0.5f, 3.0f, 4.0f}};
  }
  SECTION("2x2 square with a vertex at the middle of each vertical side (issue #1149)")
  {
    // The row y = 1 passes through both extra vertices and still spans the whole square.
    inputVertices = {0, 0, 0, 2, 0, 0, 2, 1, 0, 2, 2, 0, 0, 2, 0, 0, 1, 0};
    inputEdges = {0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 0};
    expectedHatches = {{0.0f, 0.0f, 2.0f}, {0.5f, 0.0f, 2.0f}, {1.0f, 0.0f, 2.0f}, {1.5f, 0.0f, 2.0f}};
  }
  const usize numVertices = inputVertices.size() / 3;
  const usize numEdges = inputEdges.size() / 2;

  DataStructure dataStructure;
  auto* geomPtr = EdgeGeom::Create(dataStructure, "Edges");
  REQUIRE(geomPtr != nullptr);
  auto* verticesPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Vertices", {numVertices}, {3}, geomPtr->getId());
  REQUIRE(verticesPtr != nullptr);
  geomPtr->setVertices(*verticesPtr);
  for(usize i = 0; i < inputVertices.size(); i++)
  {
    (*verticesPtr)[i] = inputVertices[i];
  }
  auto* edgesPtr = IGeometry::MeshIndexArrayType::CreateWithStore<DataStore<IGeometry::MeshIndexType>>(dataStructure, "Edges", {numEdges}, {2}, geomPtr->getId());
  REQUIRE(edgesPtr != nullptr);
  geomPtr->setEdgeList(*edgesPtr);
  for(usize i = 0; i < inputEdges.size(); i++)
  {
    (*edgesPtr)[i] = inputEdges[i];
  }
  auto* edgeDataPtr = AttributeMatrix::Create(dataStructure, "Edge Data", TupleShapeType({numEdges}), geomPtr->getId());
  REQUIRE(edgeDataPtr != nullptr);
  geomPtr->setEdgeAttributeMatrix(*edgeDataPtr);
  REQUIRE(unit_test::CreateTestDataArray<int32>(dataStructure, "Layers", {numEdges}, {1}, edgeDataPtr->getId()) != nullptr);
  REQUIRE(unit_test::CreateTestDataArray<int32>(dataStructure, "Regions", {numEdges}, {1}, edgeDataPtr->getId()) != nullptr);

  CreateAMScanPathsFilter filter;
  auto result = filter.execute(dataStructure, MakeSamplingArgs(filter));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto* outputPtr = dataStructure.getDataAs<EdgeGeom>(DataPath({"Hatches"}));
  REQUIRE(outputPtr != nullptr);
  const auto& outputVertices = outputPtr->getVerticesRef();
  const auto& outputEdges = outputPtr->getEdgesRef();

  // Sort the computed hatches before the comparison, so the test does not depend on scan order or direction.
  std::vector<std::array<float32, 3>> computedHatches;
  for(usize edge = 0; edge < outputPtr->getNumberOfEdges(); edge++)
  {
    const usize start = outputEdges[2 * edge];
    const usize end = outputEdges[2 * edge + 1];
    const float32 startX = outputVertices[3 * start];
    const float32 endX = outputVertices[3 * end];
    const float32 hatchY = outputVertices[3 * start + 1];
    CAPTURE(edge);
    REQUIRE(outputVertices[3 * end + 1] == hatchY);
    computedHatches.push_back({hatchY, std::min(startX, endX), std::max(startX, endX)});
  }
  std::ranges::sort(computedHatches);
  REQUIRE(computedHatches == expectedHatches);
}

TEST_CASE("SimplnxCore::CreateAMScanPathsFilter: Negative Slice Id or Region Id", "[SimplnxCore][CreateAMScanPathsFilter]")
{
  DataStructure ds;
  CreateSamplingEdges(ds, true);
  CreateAMScanPathsFilter filter;
  const auto args = MakeSamplingArgs(filter);

  // Slice Ids and Region Ids index the edge buckets, so -1 has no bucket.
  int32 expectedCode = 0;
  SECTION("Negative Slice Id")
  {
    ds.getDataRefAs<Int32ArrayType>(DataPath({"Edges", "Edge Data", "Layers"}))[5] = -1;
    expectedCode = -86252;
  }
  SECTION("Negative Region Id")
  {
    ds.getDataRefAs<Int32ArrayType>(DataPath({"Edges", "Edge Data", "Regions"}))[5] = -1;
    expectedCode = -86253;
  }
  auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().front().code == expectedCode);
}
