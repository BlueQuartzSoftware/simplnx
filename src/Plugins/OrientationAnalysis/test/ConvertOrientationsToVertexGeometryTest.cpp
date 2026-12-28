#include "simplnx/Filter/Actions/CreateArrayAction.hpp"

#include <catch2/catch.hpp>

#include "OrientationAnalysis/Filters/Algorithms/ConvertOrientations.hpp"
#include "OrientationAnalysis/Filters/ConvertOrientationsToVertexGeometryFilter.hpp"
#include "OrientationAnalysis/OrientationAnalysis_test_dirs.hpp"

#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <array>

using namespace nx::core::unit_test;

namespace convert_orientation_to_vertex_geom
{
const DataPath k_InputOrientationsPath({"DataContainer", "CellData", "EulerAngles"});
const DataPath k_InputCrystalStructuresPath({"DataContainer", "All_Laue_Classes", "CrystalStructures"});

} // namespace convert_orientation_to_vertex_geom

TEST_CASE("OrientationAnalysis::ConvertOrientationsToVertexGeometry", "[OrientationAnalysis][ConvertOrientationsToVertexGeometry]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "convert_orientations_to_vertex_geometry.tar.gz", "convert_orientations_to_vertex_geometry");
  auto baseDataFilePath = fs::path(fmt::format("{}/convert_orientations_to_vertex_geometry/convert_orientations_to_vertex_geometry.dream3d", unit_test::k_TestFilesDir));

  const std::vector<std::string> kPhaseNames = {"Laue_1", "Laue_2", "Laue_222", "Laue_23", "Laue_3", "Laue_32", "Laue_4", "Laue_422", "Laue_432", "Laue_6", "Laue_622"};

  for(const auto& phaseName : kPhaseNames)
  {
    SECTION(phaseName)
    {
      // Read the modified Small IN100 Data set
      DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);

      // Instantiate the filter, a DataStructure object and an Arguments Object
      ConvertOrientationsToVertexGeometryFilter filter;
      Arguments args;

      const DataPath kInputPhasesPath({"DataContainer", "CellData", phaseName});

      const DataPath kOutputGeometry({phaseName});

      args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_InputType_Key, std::make_any<ChoicesParameter::ValueType>(0));
      args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_InputOrientationArrayPath_Key, std::make_any<DataPath>(convert_orientation_to_vertex_geom::k_InputOrientationsPath));
      args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_ConvertToFundamentalZone_Key, std::make_any<bool>(true));

      args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(kInputPhasesPath));
      args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(convert_orientation_to_vertex_geom::k_InputCrystalStructuresPath));
      args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_CopyVertexPaths_Key,
                          std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{kInputPhasesPath}));

      args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_VertexGeometryPath_Key, std::make_any<DataPath>(kOutputGeometry));
      // args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_VertexAttrMatrixName_Key, std::make_any<std::string>(""));
      // args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_SharedVertexListName_Key, std::make_any<std::string>(""));

      // Preflight the filter and check result
      auto preflightResult = filter.preflight(dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)
      unit_test::RequireAutomaticCreateArrayActions(preflightResult.output_actions, 1);
      unit_test::RequireAutomaticCreateArrayActions(preflightResult.output_actions,
                                                    std::vector<DataPath>{kOutputGeometry.createChildPath(VertexGeom::k_VertexAttributeMatrixName).createChildPath(kInputPhasesPath.getTargetName())});

      // Execute the filter and check the result
      auto executeResult = filter.execute(dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
      const auto* vertexGeomPtr = dataStructure.getDataAs<VertexGeom>(kOutputGeometry);
      REQUIRE(vertexGeomPtr != nullptr);
      CHECK(vertexGeomPtr->getUnits() == IGeometry::LengthUnit::Unspecified);

      // Write the DataStructure out to the file system
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
      WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/convert_orientations_to_vertex_geometry_{}.dream3d", unit_test::k_BinaryTestOutputDir, phaseName)));
#endif

      const DataPath kExemplarGeometry({fmt::format("{} Data", phaseName)});
      unit_test::CompareFloatArraysWithNans<float32>(dataStructure, kOutputGeometry.createChildPath("Shared Vertex List"), kExemplarGeometry.createChildPath("Shared Vertex List"), 5.0E-7f, false);
    }
  }
}

TEST_CASE("OrientationAnalysis::ConvertOrientationsToVertexGeometry: Phase Index Bounds", "[OrientationAnalysis][ConvertOrientationsToVertexGeometry]")
{
  unit_test::LoadPlugins();

  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);
  const unit_test::TestFileSentinel testDataSentinel(unit_test::k_TestFilesDir, "convert_orientations_to_vertex_geometry.tar.gz", "convert_orientations_to_vertex_geometry");
  const fs::path inputFile = fs::path(unit_test::k_TestFilesDir.view()) / "convert_orientations_to_vertex_geometry" / "convert_orientations_to_vertex_geometry.dream3d";
  DataStructure dataStructure = unit_test::LoadDataStructure(inputFile);
  const DataPath cellPhasesPath({"DataContainer", "CellData", "Laue_1"});

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(cellPhasesPath));
  auto& cellPhasesArrayRef = dataStructure.getDataRefAs<Int32ArrayType>(cellPhasesPath);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt32ArrayType>(convert_orientation_to_vertex_geom::k_InputCrystalStructuresPath));
  const auto& crystalStructuresArrayRef = dataStructure.getDataRefAs<UInt32ArrayType>(convert_orientation_to_vertex_geom::k_InputCrystalStructuresPath);
  if(Application::Instance()->getIOManager("HDF5-OOC") != nullptr)
  {
    REQUIRE(cellPhasesArrayRef.getDataStoreRef().getDataFormat() == "HDF5-OOC");
  }

  ConvertOrientationsToVertexGeometryFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_InputType_Key, std::make_any<ChoicesParameter::ValueType>(0));
  args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_InputOrientationArrayPath_Key, std::make_any<DataPath>(convert_orientation_to_vertex_geom::k_InputOrientationsPath));
  args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_ConvertToFundamentalZone_Key, std::make_any<bool>(true));
  args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(cellPhasesPath));
  args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(convert_orientation_to_vertex_geom::k_InputCrystalStructuresPath));
  args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_VertexGeometryPath_Key, std::make_any<DataPath>(DataPath({"Bounds Vertices"})));

  SECTION("Negative Phase returns an error")
  {
    cellPhasesArrayRef.getDataStoreRef()[0] = -1;
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -1005);
  }

  SECTION("Phase missing from Crystal Structures returns an error")
  {
    cellPhasesArrayRef.getDataStoreRef()[0] = static_cast<int32>(RequireTupleCount(crystalStructuresArrayRef.getNumberOfTuples()));
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -1005);
  }

  SECTION("Phase is ignored without fundamental-zone conversion")
  {
    cellPhasesArrayRef.getDataStoreRef()[0] = -1;
    args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_ConvertToFundamentalZone_Key, std::make_any<bool>(false));
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    const DataPath kOutputGeometryPath({"Bounds Vertices"});
    const auto* vertexGeomPtr = dataStructure.getDataAs<VertexGeom>(kOutputGeometryPath);
    REQUIRE(vertexGeomPtr != nullptr);
    CHECK(vertexGeomPtr->getUnits() == IGeometry::LengthUnit::Unspecified);
  }
}

TEST_CASE("OrientationAnalysis::ConvertOrientationsToVertexGeometry: float64 Euler angles", "[OrientationAnalysis][ConvertOrientationsToVertexGeometry]")
{
  unit_test::LoadPlugins();

  // More tuples than one 4096-tuple execution chunk, so the float64 input is converted in more than one chunk.
  constexpr usize k_NumTuples = 4100;
  // {1, 3} has the three components of an Euler angle, so the parameter accepts it like {3}.
  const ShapeType float64ComponentShape = GENERATE(ShapeType{3}, ShapeType{1, 3});
  CAPTURE(float64ComponentShape);

  DataStructure dataStructure;
  auto* eulers32Ptr = unit_test::CreateTestDataArray<float32>(dataStructure, "Euler Angles float32", {k_NumTuples}, {3});
  auto* eulers64Ptr = unit_test::CreateTestDataArray<float64>(dataStructure, "Euler Angles float64", {k_NumTuples}, float64ComponentShape);
  auto* copiedPtr = unit_test::CreateTestDataArray<int16>(dataStructure, "Copied", {k_NumTuples}, {1, 2});
  auto* phasesPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "Phases", {k_NumTuples}, {1});
  auto* crystalStructuresPtr = unit_test::CreateTestDataArray<uint32>(dataStructure, "Crystal Structures", {2}, {1});
  REQUIRE(eulers32Ptr != nullptr);
  REQUIRE(eulers64Ptr != nullptr);
  REQUIRE(copiedPtr != nullptr);
  REQUIRE(phasesPtr != nullptr);
  REQUIRE(crystalStructuresPtr != nullptr);

  auto& eulers32 = eulers32Ptr->getDataStoreRef();
  auto& eulers64 = eulers64Ptr->getDataStoreRef();
  auto& copied = copiedPtr->getDataStoreRef();
  for(usize tupleIndex = 0; tupleIndex < k_NumTuples; tupleIndex++)
  {
    // Nonzero angles inside the Bunge ranges: phi1 and phi2 in [0, 2pi), Phi in [0, pi].
    const std::array<float64, 3> euler = {0.25 + 1.0E-3 * static_cast<float64>(tupleIndex), 0.5 + 5.0E-4 * static_cast<float64>(tupleIndex), 1.0 + 1.0E-3 * static_cast<float64>(tupleIndex)};
    for(usize comp = 0; comp < 3; comp++)
    {
      eulers64.setValue(tupleIndex * 3 + comp, euler[comp]);
      eulers32.setValue(tupleIndex * 3 + comp, static_cast<float32>(euler[comp]));
    }
    copied.setValue(tupleIndex * 2, static_cast<int16>(tupleIndex));
    copied.setValue(tupleIndex * 2 + 1, static_cast<int16>(-static_cast<int32>(tupleIndex)));
    phasesPtr->getDataStoreRef().setValue(tupleIndex, 1);
  }
  crystalStructuresPtr->getDataStoreRef().setValue(0, 999);
  crystalStructuresPtr->getDataStoreRef().setValue(1, 1);

  const ConvertOrientationsToVertexGeometryFilter filter;
  auto makeArguments = [&filter](const DataPath& inputPath, const DataPath& geometryPath, const MultiArraySelectionParameter::ValueType& copyPaths) {
    Arguments args = filter.getDefaultArguments();
    args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_InputType_Key, std::make_any<ChoicesParameter::ValueType>(0));
    args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_InputOrientationArrayPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_ConvertToFundamentalZone_Key, std::make_any<bool>(false));
    args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"Phases"})));
    args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"Crystal Structures"})));
    args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_CopyVertexPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(copyPaths));
    args.insertOrAssign(ConvertOrientationsToVertexGeometryFilter::k_VertexGeometryPath_Key, std::make_any<DataPath>(geometryPath));
    return args;
  };

  {
    DataStructure pendingData;
    const DataPath orientations({"Orientations"});
    const auto created = CreateArrayAction(DataType::float32, TupleShapeType::ExecutionDependent(), {3}, orientations).apply(pendingData, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(created);
    const DataPath output({"Pending Points"});
    const auto args = makeArguments(orientations, output, {});
    const auto preview = filter.preflight(pendingData, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
    const auto applied = preview.output_actions.value().applyAll(pendingData, IDataAction::Mode::Preflight);
    SIMPLNX_RESULT_REQUIRE_VALID(applied);
    const auto* pointsPtr = pendingData.getDataAs<VertexGeom>(output);
    REQUIRE(pointsPtr != nullptr);
    CHECK_FALSE(pointsPtr->getVerticesRef().getNumberOfTuples().has_value());
  }

  // float32 control
  const DataPath controlGeometryPath({"float32 Vertices"});
  {
    const Arguments args = makeArguments(DataPath({"Euler Angles float32"}), controlGeometryPath, {});
    const auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    const auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  // float64 input; preflight used to throw "Bad dynamic_cast!" because it read the array as float32.
  const DataPath geometryPath({"float64 Vertices"});
  {
    const Arguments args = makeArguments(DataPath({"Euler Angles float64"}), geometryPath, {DataPath({"Copied"})});
    IFilter::PreflightResult preflightResult;
    REQUIRE_NOTHROW(preflightResult = filter.preflight(dataStructure, args));
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    const auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  const auto& controlVertices = dataStructure.getDataRefAs<VertexGeom>(controlGeometryPath).getVerticesRef();
  const auto& vertices = dataStructure.getDataRefAs<VertexGeom>(geometryPath).getVerticesRef();
  REQUIRE(RequireTupleCount(vertices.getNumberOfTuples()) == k_NumTuples);
  REQUIRE(controlVertices.getSize() == vertices.getSize());
  for(usize index = 0; index < vertices.getSize(); index++)
  {
    REQUIRE(vertices[index] == Approx(controlVertices[index]).margin(1.0E-6));
  }

  const DataPath copiedOutputPath = geometryPath.createChildPath(VertexGeom::k_VertexAttributeMatrixName).createChildPath("Copied");
  const auto* copiedOutputPtr = dataStructure.getDataAs<Int16ArrayType>(copiedOutputPath);
  REQUIRE(copiedOutputPtr != nullptr);
  REQUIRE(RequireTupleCount(copiedOutputPtr->getNumberOfTuples()) == k_NumTuples);
  REQUIRE(copiedOutputPtr->getComponentShape() == ShapeType{1, 2});
  for(usize index = 0; index < copied.getSize(); index++)
  {
    REQUIRE(copiedOutputPtr->getDataStoreRef().getValue(index) == copied.getValue(index));
  }
}
