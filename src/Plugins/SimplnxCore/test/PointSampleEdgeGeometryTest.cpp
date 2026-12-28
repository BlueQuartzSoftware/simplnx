#include "SimplnxCore/Filters/Algorithms/PointSampleEdgeGeometry.hpp"
#include "SimplnxCore/Filters/PointSampleEdgeGeometryFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/Common/Aliases.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataObject.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/EdgeGeom.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/DataStructure/IDataStore.hpp"
#include "simplnx/Filter/Actions/CreateGeometry1DAction.hpp"
#include "simplnx/Filter/Arguments.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <catch2/catch.hpp>

#include <algorithm>
#include <any>
#include <array>
#include <cmath>
#include <filesystem>
#include <limits>
#include <string>

using namespace nx::core;
namespace fs = std::filesystem;

namespace
{
const DataPath k_ScanVectorGeometryPath = DataPath({"ALSAM Scan"});
const DataPath k_PowerArrayPath = k_ScanVectorGeometryPath.createChildPath("Segments").createChildPath("Traveler - Power");
const DataPath k_SliceIdArrayPath = k_ScanVectorGeometryPath.createChildPath("Segments").createChildPath("LayerNumber");
const DataPath k_SampledVertexGeomPath = DataPath({"Sampled Vertex Geometry"});
const DataPath k_SampledVertexAMPath = k_SampledVertexGeomPath.createChildPath(VertexGeom::k_VertexAttributeMatrixName);
const DataPath k_ExemplarySampledVertexGeomPath = DataPath({"Exemplary Sampled Vertex Geometry"});

template <typename T>
DataArray<T>& CreateFixtureArray(DataStructure& dataStructure, const DataPath& path, const ShapeType& tupleShape, const ShapeType& componentShape, DataObject::IdType parentId)
{
  auto store = data_store_utilities::CreateDataStore<T>(dataStructure, path, tupleShape, componentShape);
  REQUIRE((store != nullptr));
  auto* arrayPtr = DataArray<T>::Create(dataStructure, path.getTargetName(), store, parentId);
  REQUIRE((arrayPtr != nullptr));
  return *arrayPtr;
}

void RequireArrayStorage(const IDataArray& array, bool outOfCore)
{
  const auto expectedStore = outOfCore ? IDataStore::StoreType::OutOfCore : IDataStore::StoreType::InMemory;
  REQUIRE((array.getIDataStoreRef().getStoreType() == expectedStore));
  if(outOfCore)
  {
    REQUIRE((array.getIDataStoreRef().getDataFormat() == "HDF5-OOC"));
  }
}

void RequireEndpointDistances(const EdgeGeom& inputGeom, const VertexGeom& outputGeom, const UInt64ArrayType& edgeIds, const Float32ArrayType& distances)
{
  const auto& inputVertices = inputGeom.getVerticesRef();
  const auto& edges = inputGeom.getEdgesRef();
  const auto& outputVertices = outputGeom.getVerticesRef();
  REQUIRE((RequireTupleCount(distances.getNumberOfTuples()) == outputGeom.getNumberOfVertices()));
  REQUIRE((RequireTupleCount(edgeIds.getNumberOfTuples()) == RequireTupleCount(distances.getNumberOfTuples())));
  for(usize sample = 0; sample < RequireTupleCount(distances.getNumberOfTuples()); ++sample)
  {
    const uint64 edge = edgeIds[sample];
    REQUIRE((edge < inputGeom.getNumberOfEdges()));
    const uint64 startVertex = edges[2 * edge];
    REQUIRE((startVertex < inputGeom.getNumberOfVertices()));
    std::array<float64, 3> displacement{};
    float64 coordinateScale = 1.0;
    for(usize component = 0; component < 3; ++component)
    {
      const float64 start = inputVertices[(3 * startVertex) + component];
      const float64 point = outputVertices[(3 * sample) + component];
      displacement.at(component) = point - start;
      coordinateScale = std::max({coordinateScale, std::abs(start), std::abs(point)});
    }
    const float64 expectedDistance = std::hypot(displacement[0], displacement[1], displacement[2]);
    // Coordinate rounding grows with the magnitude of the stored float32 coordinates.
    const float64 tolerance = 8.0 * std::numeric_limits<float32>::epsilon() * coordinateScale;
    CAPTURE(sample, edge, expectedDistance, distances[sample]);
    REQUIRE((distances[sample] == Approx(expectedDistance).margin(tolerance)));
  }
}

void RequireEndpointDistanceFixture(bool outOfCore, bool calculateDistance, const std::array<float64, 3>& direction)
{
  constexpr std::array<float64, 3> k_Lengths{2.5, 0.1, 2.6};
  constexpr std::array<usize, 3> k_SampleCounts{11, 1, 11};
  constexpr std::array<float64, 3> k_Start{1.0, -2.0, 3.0};
  const DataPath inputPath{{"Input Edges"}};
  const DataPath attributePath = inputPath.createChildPath(EdgeGeom::k_EdgeAttributeMatrixName).createChildPath("Attributes");
  DataStructure dataStructure;
  auto* geomPtr = EdgeGeom::Create(dataStructure, inputPath.getTargetName());
  REQUIRE((geomPtr != nullptr));
  geomPtr->setUnits(IGeometry::LengthUnit::Micrometer);
  auto* edgeAmPtr = AttributeMatrix::Create(dataStructure, EdgeGeom::k_EdgeAttributeMatrixName, TupleShapeType({3}), geomPtr->getId());
  REQUIRE((edgeAmPtr != nullptr));
  geomPtr->setEdgeAttributeMatrix(*edgeAmPtr);
  auto& inputVertices = CreateFixtureArray<float32>(dataStructure, inputPath.createChildPath(EdgeGeom::k_SharedVertexListName), {6}, {3}, geomPtr->getId());
  auto& inputEdges = CreateFixtureArray<IGeometry::MeshIndexType>(dataStructure, inputPath.createChildPath(EdgeGeom::k_SharedEdgeListName), {3}, {2}, geomPtr->getId());
  auto& inputAttributes = CreateFixtureArray<int32>(dataStructure, attributePath, {3}, {2}, edgeAmPtr->getId());
  geomPtr->setVertices(inputVertices);
  geomPtr->setEdgeList(inputEdges);
  for(usize edge = 0; edge < 3; ++edge)
  {
    for(usize endpoint = 0; endpoint < 2; ++endpoint)
    {
      inputEdges[(2 * edge) + endpoint] = (2 * edge) + endpoint;
      inputAttributes[(2 * edge) + endpoint] = 100 + static_cast<int32>((10 * edge) + endpoint);
      for(usize component = 0; component < 3; ++component)
      {
        inputVertices[(6 * edge) + (3 * endpoint) + component] = static_cast<float32>(k_Start.at(component) + (static_cast<float64>(endpoint) * k_Lengths.at(edge) * direction.at(component)));
      }
    }
  }
  RequireArrayStorage(inputVertices, outOfCore);
  RequireArrayStorage(inputEdges, outOfCore);
  RequireArrayStorage(inputAttributes, outOfCore);

  const PointSampleEdgeGeometryFilter filter;
  Arguments args;
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_ScanVectorSamplingRes_Key, std::make_any<float32>(0.25F));
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_ScanVectorGeometryPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_CalculateCumulativeSampleDistance_Key, std::make_any<bool>(calculateDistance));
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_SampledVertexGeometryPath_Key, std::make_any<DataPath>(k_SampledVertexGeomPath));
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>({attributePath}));
  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  DataStructure preview = dataStructure;
  const auto applied = preflight.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto* pendingPtr = preview.getDataAs<VertexGeom>(k_SampledVertexGeomPath);
  REQUIRE(pendingPtr != nullptr);
  CHECK_FALSE(pendingPtr->getVerticesRef().getNumberOfTuples().has_value());
  CHECK_FALSE(pendingPtr->getVertexAttributeMatrixRef().getNumberOfTuples().has_value());
  auto execute = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(execute.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<VertexGeom>(k_SampledVertexGeomPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt64ArrayType>(k_SampledVertexAMPath.createChildPath("Edge Ids")));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_SampledVertexAMPath.createChildPath("Attributes")));
  const auto& outputGeom = dataStructure.getDataRefAs<VertexGeom>(k_SampledVertexGeomPath);
  CHECK(outputGeom.getUnits() == IGeometry::LengthUnit::Micrometer);
  const auto& vertices = outputGeom.getVerticesRef();
  const auto& edgeIds = dataStructure.getDataRefAs<UInt64ArrayType>(k_SampledVertexAMPath.createChildPath("Edge Ids"));
  const auto& attributes = dataStructure.getDataRefAs<Int32ArrayType>(k_SampledVertexAMPath.createChildPath("Attributes"));
  RequireArrayStorage(vertices, outOfCore);
  RequireArrayStorage(edgeIds, outOfCore);
  RequireArrayStorage(attributes, outOfCore);
  REQUIRE((outputGeom.getNumberOfVertices() == 23));
  REQUIRE((RequireTupleCount(edgeIds.getNumberOfTuples()) == 23));
  REQUIRE((RequireTupleCount(attributes.getNumberOfTuples()) == 23));
  REQUIRE((attributes.getNumberOfComponents() == 2));
  usize sample = 0;
  for(usize edge = 0; edge < 3; ++edge)
  {
    for(usize localSample = 0; localSample < k_SampleCounts.at(edge); ++localSample, ++sample)
    {
      CAPTURE(edge, localSample);
      REQUIRE((edgeIds[sample] == edge));
      const float64 fraction = (static_cast<float64>(localSample) + 0.5) / static_cast<float64>(k_SampleCounts.at(edge));
      for(usize component = 0; component < 3; ++component)
      {
        const float64 expectedCoordinate = k_Start.at(component) + (fraction * k_Lengths.at(edge) * direction.at(component));
        REQUIRE((vertices[(3 * sample) + component] == Approx(expectedCoordinate).margin(2.0e-6)));
      }
      for(usize component = 0; component < 2; ++component)
      {
        REQUIRE((attributes[(2 * sample) + component] == 100 + static_cast<int32>((10 * edge) + component)));
      }
    }
    for(usize endpoint = 0; endpoint < 2; ++endpoint)
    {
      REQUIRE((inputEdges[(2 * edge) + endpoint] == (2 * edge) + endpoint));
      REQUIRE((inputAttributes[(2 * edge) + endpoint] == 100 + static_cast<int32>((10 * edge) + endpoint)));
      for(usize component = 0; component < 3; ++component)
      {
        const float32 originalCoordinate = static_cast<float32>(k_Start.at(component) + (static_cast<float64>(endpoint) * k_Lengths.at(edge) * direction.at(component)));
        REQUIRE((inputVertices[(6 * edge) + (3 * endpoint) + component] == originalCoordinate));
      }
    }
  }
  const DataPath distancePath = k_SampledVertexAMPath.createChildPath("Cumulative Sample Distance");
  if(calculateDistance)
  {
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(distancePath));
    const auto& distances = dataStructure.getDataRefAs<Float32ArrayType>(distancePath);
    RequireArrayStorage(distances, outOfCore);
    RequireEndpointDistances(*geomPtr, outputGeom, edgeIds, distances);
  }
  else
  {
    REQUIRE((dataStructure.getDataAs<IDataArray>(distancePath) == nullptr));
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

void RequireEndpointDistanceVariants(bool outOfCore)
{
  constexpr std::array<std::array<float64, 3>, 5> k_Directions{{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}, {-1.0, 0.0, 0.0}, {3.0 / 13.0, 4.0 / 13.0, 12.0 / 13.0}}};
  for(const auto& direction : k_Directions)
  {
    DYNAMIC_SECTION("Direction " << direction[0] << ", " << direction[1] << ", " << direction[2])
    {
      RequireEndpointDistanceFixture(outOfCore, false, direction);
      RequireEndpointDistanceFixture(outOfCore, true, direction);
    }
  }
}
} // namespace

TEST_CASE("SimplnxCore::PointSampleEdgeGeometryFilter: Distance from endpoint", "[SimplnxCore][PointSampleEdgeGeometryFilter]")
{
  REQUIRE((Application::GetOrCreateInstance() != nullptr));
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 1);
  RequireEndpointDistanceVariants(false);
}

TEST_CASE("SimplnxCore::PointSampleEdgeGeometryFilter: real-store distance from endpoint", "[SimplnxCore][PointSampleEdgeGeometryFilter][.OocStoreContract]")
{
  REQUIRE((Application::GetOrCreateInstance()->getIOManager("HDF5-OOC") != nullptr));
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceOutOfCore, 1);
  RequireEndpointDistanceVariants(true);
}

TEST_CASE("SimplnxCore::PointSampleEdgeGeometryFilter: Valid Filter Execution", "[SimplnxCore][PointSampleEdgeGeometryFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "point_sample_edge_geometry.tar.gz", "point_sample_edge_geometry");

  DataStructure exemplarDataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/point_sample_edge_geometry/point_sample_edge_geometry.dream3d", unit_test::k_TestFilesDir)));
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/point_sample_edge_geometry/point_sample_edge_geometry.dream3d", unit_test::k_TestFilesDir)));

  // Instantiate the filter and an Arguments Object
  PointSampleEdgeGeometryFilter filter;
  Arguments args;

  // Create default Parameters for the filter.
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_ScanVectorSamplingRes_Key, std::make_any<float32>(0.1f));
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_ScanVectorGeometryPath_Key, std::make_any<DataPath>(k_ScanVectorGeometryPath));
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_CalculateCumulativeSampleDistance_Key, std::make_any<bool>(true));
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_SampledVertexGeometryPath_Key, std::make_any<DataPath>(k_SampledVertexGeomPath));
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_EdgeIdsArrayName_Key, std::make_any<std::string>("Edge Ids"));
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_CumulativeSampleDistanceArrayName_Key, std::make_any<std::string>("Cumulative Sample Distance"));
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>({k_PowerArrayPath, k_SliceIdArrayPath}));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<EdgeGeom>(k_ScanVectorGeometryPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<VertexGeom>(k_SampledVertexGeomPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt64ArrayType>(k_SampledVertexAMPath.createChildPath("Edge Ids")));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(k_SampledVertexAMPath.createChildPath("Cumulative Sample Distance")));
  RequireEndpointDistances(dataStructure.getDataRefAs<EdgeGeom>(k_ScanVectorGeometryPath), dataStructure.getDataRefAs<VertexGeom>(k_SampledVertexGeomPath),
                           dataStructure.getDataRefAs<UInt64ArrayType>(k_SampledVertexAMPath.createChildPath("Edge Ids")),
                           dataStructure.getDataRefAs<Float32ArrayType>(k_SampledVertexAMPath.createChildPath("Cumulative Sample Distance")));
  // The archive's distance array uses a different origin. Compare all other arrays with the unchanged archive.
  REQUIRE((exemplarDataStructure.removeData(k_ExemplarySampledVertexGeomPath.createChildPath(VertexGeom::k_VertexAttributeMatrixName).createChildPath("Cumulative Sample Distance"))));
  unit_test::CompareExemplarToGeneratedData(dataStructure, exemplarDataStructure, k_SampledVertexAMPath, k_ExemplarySampledVertexGeomPath.getTargetName());

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::PointSampleEdgeGeometryFilter: Invalid Filter Execution", "[SimplnxCore][PointSampleEdgeGeometryFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "point_sample_edge_geometry.tar.gz", "point_sample_edge_geometry");

  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/point_sample_edge_geometry/point_sample_edge_geometry.dream3d", unit_test::k_TestFilesDir)));

  // Instantiate the filter, a DataStructure object and an Arguments Object
  PointSampleEdgeGeometryFilter filter;
  Arguments args;

  // Create default Parameters for the filter.
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_ScanVectorSamplingRes_Key, std::make_any<float32>(0.1f));
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_ScanVectorGeometryPath_Key, std::make_any<DataPath>(k_ScanVectorGeometryPath));
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_CalculateCumulativeSampleDistance_Key, std::make_any<bool>(true));
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_SampledVertexGeometryPath_Key, std::make_any<DataPath>(k_SampledVertexGeomPath));
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_EdgeIdsArrayName_Key, std::make_any<std::string>("Edge Ids"));
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_CumulativeSampleDistanceArrayName_Key, std::make_any<std::string>(""));
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>({k_PowerArrayPath, k_SliceIdArrayPath}));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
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
} // namespace

TEST_CASE("SimplnxCore::PointSampleEdgeGeometryFilter: Checked final sample counts", "[SimplnxCore][PointSampleEdgeGeometryFilter][SpatialSamplingControls]")
{
  DataStructure ds;
  CreateSamplingEdges(ds);
  PointSampleEdgeGeometryFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_ScanVectorGeometryPath_Key, DataPath({"Edges"}));
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_CalculateCumulativeSampleDistance_Key, false);
  const auto spacing = GENERATE(1.0F, std::ldexp(1.0F, -30), std::numeric_limits<float32>::denorm_min());
  CAPTURE(spacing);
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_ScanVectorSamplingRes_Key, spacing);
  auto result = filter.execute(ds, args);
  if(spacing < 1.0F)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
    CHECK(result.result.errors()[0].code == (spacing == std::numeric_limits<float32>::denorm_min() ? -86220 : -86124));
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    REQUIRE_NOTHROW(ds.getDataRefAs<VertexGeom>(DataPath({"Sampled Vertex Geometry"})));
    const auto& geom = ds.getDataRefAs<VertexGeom>(DataPath({"Sampled Vertex Geometry"}));
    REQUIRE(geom.getNumberOfVertices() == 3);
    for(usize idx = 0; idx < 3; ++idx)
    {
      CHECK(geom.getVerticesRef()[3 * idx] == Approx((2 * idx + 1) / 3.0F).margin(1e-6F));
      CHECK(geom.getVerticesRef()[3 * idx + 1] == 0);
      CHECK(geom.getVerticesRef()[3 * idx + 2] == 0);
    }
    unit_test::CheckArraysInheritTupleDims(ds);
  }
  REQUIRE_NOTHROW(ds.getDataRefAs<EdgeGeom>(DataPath({"Edges"})));
  const auto& source = ds.getDataRefAs<EdgeGeom>(DataPath({"Edges"}));
  CHECK(source.getNumberOfVertices() == 2);
  CHECK(source.getVerticesRef()[3] == 2);
}

TEST_CASE("SimplnxCore::PointSampleEdgeGeometryFilter: Sample size arithmetic", "[SimplnxCore][PointSampleEdgeGeometryFilter][SpatialSamplingControls]")
{
  const auto maximum = std::numeric_limits<usize>::max();
  SECTION("Aggregate overflow")
  {
    auto result = detail::AddSampleCounts(maximum, 1);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    CHECK(result.errors()[0].code == -86125);
    CHECK(result.errors()[0].message.find("total sample count") != std::string::npos);
    CHECK(result.errors()[0].message.find(std::to_string(maximum)) != std::string::npos);
    CHECK(result.errors()[0].message.find("1 on the next edge") != std::string::npos);
  }
  SECTION("Index overflow")
  {
    auto result = detail::CheckSampleIndexCount(usize{1} << 63);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    CHECK(result.errors()[0].code == -86221);
    CHECK(result.errors()[0].message.find("sample index count") != std::string::npos);
    CHECK(result.errors()[0].message.find(std::to_string(usize{1} << 63)) != std::string::npos);
    CHECK(result.errors()[0].message.find(std::to_string(std::numeric_limits<int64>::max())) != std::string::npos);
  }
  SECTION("Value overflow")
  {
    auto result = detail::CheckSampleArraySize(usize{1} << 62, 4, 1, "TestValues");
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    CHECK(result.errors()[0].code == -86222);
    CHECK(result.errors()[0].message.find("too many sample values") != std::string::npos);
    CHECK(result.errors()[0].message.find("TestValues") != std::string::npos);
    CHECK(result.errors()[0].message.find(std::to_string(usize{1} << 62)) != std::string::npos);
    CHECK(result.errors()[0].message.find("4 components") != std::string::npos);
  }
  SECTION("Byte overflow")
  {
    auto result = detail::CheckSampleArraySize(usize{1} << 61, 1, 8, "TestEdgeIds");
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    CHECK(result.errors()[0].code == -86223);
    CHECK(result.errors()[0].message.find("is too large") != std::string::npos);
    CHECK(result.errors()[0].message.find("TestEdgeIds") != std::string::npos);
    CHECK(result.errors()[0].message.find(std::to_string(usize{1} << 61)) != std::string::npos);
    CHECK(result.errors()[0].message.find("8 bytes each") != std::string::npos);
  }
  SECTION("Representable boundaries")
  {
    auto result = detail::AddSampleCounts(maximum - 1, 1);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    CHECK(result.value() == maximum);
    auto size = detail::CheckSampleArraySize(maximum / 12, 3, 4, "Vertices");
    SIMPLNX_RESULT_REQUIRE_VALID(size);
  }
}

TEST_CASE("SimplnxCore::PointSampleEdgeGeometryFilter: Empty edges", "[SimplnxCore][PointSampleEdgeGeometryFilter]")
{
  DataStructure ds;
  auto created = CreateEdgeGeometryActionType(DataPath({"Edges"}), 0, 0, "Vertex Data", "Edge Data", "Vertices", "Edges").apply(ds, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  PointSampleEdgeGeometryFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_ScanVectorGeometryPath_Key, DataPath({"Edges"}));
  args.insertOrAssign(PointSampleEdgeGeometryFilter::k_CalculateCumulativeSampleDistance_Key, false);
  auto preflight = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  CHECK(result.result.errors().front().code == -86224);
}
