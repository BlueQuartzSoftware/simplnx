#include <catch2/catch.hpp>

#include "OrientationAnalysis/Filters/Algorithms/ComputeMisorientations.hpp"
#include "OrientationAnalysis/Filters/ComputeMisorientationsFilter.hpp"
#include "OrientationAnalysis/OrientationAnalysis_test_dirs.hpp"
#include "OrientationAnalysisTestUtils.hpp"
#include "simplnx/Common/Constants.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"

#include "simplnx/Common/Types.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/UnitTest/CellTupleCountTest.hpp"
#include "simplnx/UnitTest/RequireValue.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <EbsdLib/Core/EbsdLibConstants.h>

#include <array>
#include <atomic>
#include <filesystem>
#include <limits>
#include <memory>
using namespace nx::core::unit_test;
namespace fs = std::filesystem;
using namespace nx::core;

namespace compute_misorientations_test
{
const DataPath k_CrystalStructuresDataPath({"CrystalStructures"});
const std::string k_OutputArrayName = "Output";

constexpr size_t k_Size = 4;
constexpr float32 k_Increment = 90.0f / k_Size;

static std::vector<usize> KTupleShape = {k_Size * k_Size * k_Size};

} // namespace compute_misorientations_test

// MAJ manually verified generated reference values in March 2025. Regeneration
// requires fresh human validation before test data publication.
#ifdef GENERATE_TEST_DATA
Result<> CreateDataStructure(DataStructure& dataStructure, uint32 xtal)
{
  unit_test::LoadPlugins();
  ShapeType compShape = {3};
  DataPath k_EulersDataPath = DataPath::FromString(fmt::format("{}/Eulers", xtal)).value();

  DataGroup* dgPtr = DataGroup::Create(dataStructure, fmt::format("{}", xtal));
  REQUIRE(dgPtr != nullptr);

  Result<> result = CreateArray<float32>(dataStructure, tupleShape, compShape, k_EulersDataPath, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  DataPath k_Eulers2DataPath = DataPath::FromString(fmt::format("{}/Eulers2", xtal)).value();
  result = CreateArray<float32>(dataStructure, tupleShape, compShape, k_Eulers2DataPath, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  compShape = {1};
  DataPath phasePath = DataPath::FromString(fmt::format("{}/Phases", xtal)).value();
  result = CreateArray<int32>(dataStructure, tupleShape, compShape, phasePath, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(k_EulersDataPath));
  auto& eulersRef = dataStructure.getDataRefAs<Float32ArrayType>(k_EulersDataPath);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(k_Eulers2DataPath));
  auto& eulers2Ref = dataStructure.getDataRefAs<Float32ArrayType>(k_Eulers2DataPath);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(phasePath));
  auto& phasesRef = dataStructure.getDataRefAs<Int32ArrayType>(phasePath);
  size_t tupleIdx = 0;

  for(size_t phi1 = 0; phi1 < size; phi1++)
  {
    for(size_t Phi = 0; Phi < size; Phi++)
    {
      for(size_t phi2 = 0; phi2 < size; phi2++)
      {
        eulersRef[tupleIdx * 3 + 0] = (phi1 * increment) * nx::core::constants::k_PiOver180F;
        eulersRef[tupleIdx * 3 + 1] = (Phi * increment) * nx::core::constants::k_PiOver180F;
        eulersRef[tupleIdx * 3 + 2] = (phi2 * increment) * nx::core::constants::k_PiOver180F;

        eulers2Ref[tupleIdx * 3 + 0] = (phi1 * increment * 0.5) * nx::core::constants::k_PiOver180F;
        eulers2Ref[tupleIdx * 3 + 1] = (Phi * increment * 2.0f) * nx::core::constants::k_PiOver180F;
        eulers2Ref[tupleIdx * 3 + 2] = (phi2 * increment) * nx::core::constants::k_PiOver180F;

        phasesRef[tupleIdx] = static_cast<int32>(xtal + 1);
        tupleIdx++;
      }
    }
  }
  return {};
}

void GenerateReferenceOrientationTestData()
{
  DataStructure dataStructure;

  Result<> result = CreateArray<uint32>(dataStructure, {12ULL}, {1ULL}, k_CrystalStructuresDataPath, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt32ArrayType>(k_CrystalStructuresDataPath));
  auto& xtalRef = dataStructure.getDataRefAs<UInt32ArrayType>(k_CrystalStructuresDataPath);
  xtalRef[0] = ebsdlib::CrystalStructure::UnknownCrystalStructure;
  for(uint32 i = 1; i < 12; i++)
  {
    xtalRef[i] = i - 1;
  }

  for(uint32 xtal = 0; xtal < 11; xtal++)
  {
    result = CreateDataStructure(dataStructure, xtal);
    SIMPLNX_RESULT_REQUIRE_VALID(result);

    DataPath k_EulersDataPath = DataPath::FromString(fmt::format("{}/Eulers", xtal)).value();
    DataPath k_Eulers2DataPath = DataPath::FromString(fmt::format("{}/Eulers2", xtal)).value();
    DataPath k_PhasesDataPath = DataPath::FromString(fmt::format("{}/Phases", xtal)).value();

    ComputeMisorientationsFilter filter;
    Arguments args;

    args.insertOrAssign(ComputeMisorientationsFilter::k_ComputationType_Key, std::make_any<ChoicesParameter::ValueType>(1ULL));
    args.insertOrAssign(ComputeMisorientationsFilter::k_InputOrientationArrayPath1_Key, std::make_any<DataPath>(k_EulersDataPath));
    args.insertOrAssign(ComputeMisorientationsFilter::k_PhasesArrayPath_Key, std::make_any<DataPath>(k_PhasesDataPath));
    args.insertOrAssign(ComputeMisorientationsFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(k_CrystalStructuresDataPath));
    args.insertOrAssign(ComputeMisorientationsFilter::k_ReferenceOrientation_Key, std::make_any<VectorFloat32ParameterType::ValueType>({0.0f, 0.0f, 1.0f, 0.0f}));
    args.insertOrAssign(ComputeMisorientationsFilter::k_OutputMisorientationArrayName_Key, std::make_any<std::string>(k_OutputArrayName));

    auto preflightResult = filter.preflight(dataStructure, args);
    REQUIRE(preflightResult.output_actions.valid());

    auto executeResult = filter.execute(dataStructure, args);
    REQUIRE(executeResult.result.valid());
  }
  WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/compute_misorientations/ComputeMisorientationsFilter_Ref.dream3d", unit_test::k_TestFilesDir)));
}

void GenerateTestDataInputArrays()
{
  DataStructure dataStructure;

  Result<> result = CreateArray<uint32>(dataStructure, {12ULL}, {1ULL}, k_CrystalStructuresDataPath, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(result);

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt32ArrayType>(k_CrystalStructuresDataPath));
  auto& xtalRef = dataStructure.getDataRefAs<UInt32ArrayType>(k_CrystalStructuresDataPath);
  xtalRef[0] = ebsdlib::CrystalStructure::UnknownCrystalStructure;
  for(uint32 i = 1; i < 12; i++)
  {
    xtalRef[i] = i - 1;
  }

  for(uint32 xtal = 0; xtal < 11; xtal++)
  {
    result = CreateDataStructure(dataStructure, xtal);
    SIMPLNX_RESULT_REQUIRE_VALID(result);

    DataPath k_EulersDataPath = DataPath::FromString(fmt::format("{}/Eulers", xtal)).value();
    DataPath k_Eulers2DataPath = DataPath::FromString(fmt::format("{}/Eulers2", xtal)).value();
    DataPath k_PhasesDataPath = DataPath::FromString(fmt::format("{}/Phases", xtal)).value();

    ComputeMisorientationsFilter filter;
    Arguments args;

    args.insertOrAssign(ComputeMisorientationsFilter::k_ComputationType_Key, std::make_any<ChoicesParameter::ValueType>(0ULL));
    args.insertOrAssign(ComputeMisorientationsFilter::k_InputOrientationArrayPath1_Key, std::make_any<DataPath>(k_EulersDataPath));
    args.insertOrAssign(ComputeMisorientationsFilter::k_InputOrientationArrayPath2_Key, std::make_any<DataPath>(k_Eulers2DataPath));
    args.insertOrAssign(ComputeMisorientationsFilter::k_PhasesArrayPath_Key, std::make_any<DataPath>(k_PhasesDataPath));
    args.insertOrAssign(ComputeMisorientationsFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(k_CrystalStructuresDataPath));
    args.insertOrAssign(ComputeMisorientationsFilter::k_ReferenceOrientation_Key, std::make_any<VectorFloat32ParameterType::ValueType>({0.0f, 0.0f, 1.0f, 0.0f}));
    args.insertOrAssign(ComputeMisorientationsFilter::k_OutputMisorientationArrayName_Key, std::make_any<std::string>(k_OutputArrayName));

    auto preflightResult = filter.preflight(dataStructure, args);
    REQUIRE(preflightResult.output_actions.valid());

    auto executeResult = filter.execute(dataStructure, args);
    REQUIRE(executeResult.result.valid());
  }

  WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/compute_misorientations/ComputeMisorientationsFilter_Arrays.dream3d", unit_test::k_TestFilesDir)));
}

TEST_CASE("OrientationAnalysis::ComputeMisorientationsFilter:MakeTestData", "[OrientationAnalysis][ComputeMisorientations]")
{
  GenerateTestDataInputArrays();
  GenerateReferenceOrientationTestData();

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
#endif

TEST_CASE("OrientationAnalysis::ComputeMisorientationsFilter:Reference Orientation", "[OrientationAnalysis][ComputeMisorientations]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "compute_misorientations.tar.gz", "compute_misorientations");

  auto baseDataFilePath = fs::path(fmt::format("{}/compute_misorientations/ComputeMisorientationsFilter_Ref.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);

  for(uint32 xtal = 0; xtal < 11; xtal++)
  {
    DataPath kEulersDataPath = unit_test::RequireValue(DataPath::FromString(fmt::format("{}/Eulers", xtal)));
    DataPath kEulers2DataPath = unit_test::RequireValue(DataPath::FromString(fmt::format("{}/Eulers2", xtal)));
    DataPath kPhasesDataPath = unit_test::RequireValue(DataPath::FromString(fmt::format("{}/Phases", xtal)));

    ComputeMisorientationsFilter filter;
    Arguments args;
    std::string computedArrayName = "Computed Values";
    args.insertOrAssign(ComputeMisorientationsFilter::k_ComputationType_Key, std::make_any<ChoicesParameter::ValueType>(1ULL));
    args.insertOrAssign(ComputeMisorientationsFilter::k_InputOrientationArrayPath1_Key, std::make_any<DataPath>(kEulersDataPath));
    args.insertOrAssign(ComputeMisorientationsFilter::k_InputOrientationArrayPath2_Key, std::make_any<DataPath>(kEulers2DataPath));
    args.insertOrAssign(ComputeMisorientationsFilter::k_PhasesArrayPath_Key, std::make_any<DataPath>(kPhasesDataPath));
    args.insertOrAssign(ComputeMisorientationsFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(compute_misorientations_test::k_CrystalStructuresDataPath));
    args.insertOrAssign(ComputeMisorientationsFilter::k_ReferenceOrientation_Key, std::make_any<VectorFloat32ParameterType::ValueType>({0.0f, 0.0f, 1.0f, 0.0f}));
    args.insertOrAssign(ComputeMisorientationsFilter::k_OutputMisorientationArrayName_Key, std::make_any<std::string>(computedArrayName));

    auto preflightResult = filter.preflight(dataStructure, args);
    REQUIRE(preflightResult.output_actions.valid());

    auto executeResult = filter.execute(dataStructure, args);
    REQUIRE(executeResult.result.valid());

    unit_test::CompareArrays<float32>(dataStructure, kEulersDataPath.replaceName(computedArrayName), kEulersDataPath.replaceName(compute_misorientations_test::k_OutputArrayName));
  }
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fmt::format("{}/compute_misorientation_reference_orientation.dream3d", unit_test::k_BinaryTestOutputDir));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ComputeMisorientationsFilter:InputArrays", "[Reconstruction][ComputeMisorientationsFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "compute_misorientations.tar.gz", "compute_misorientations");

  auto baseDataFilePath = fs::path(fmt::format("{}/compute_misorientations/ComputeMisorientationsFilter_Arrays.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);

  for(uint32 xtal = 0; xtal < 11; xtal++)
  {
    INFO(fmt::format("Crystal Class:'{}'", xtal));

    DataPath kEulersDataPath = unit_test::RequireValue(DataPath::FromString(fmt::format("{}/Eulers", xtal)));
    DataPath kEulers2DataPath = unit_test::RequireValue(DataPath::FromString(fmt::format("{}/Eulers2", xtal)));
    DataPath kPhasesDataPath = unit_test::RequireValue(DataPath::FromString(fmt::format("{}/Phases", xtal)));

    ComputeMisorientationsFilter filter;
    Arguments args;

    std::string computedArrayName = "Computed Values";
    args.insertOrAssign(ComputeMisorientationsFilter::k_ComputationType_Key, std::make_any<ChoicesParameter::ValueType>(0ULL));
    args.insertOrAssign(ComputeMisorientationsFilter::k_InputOrientationArrayPath1_Key, std::make_any<DataPath>(kEulersDataPath));
    args.insertOrAssign(ComputeMisorientationsFilter::k_InputOrientationArrayPath2_Key, std::make_any<DataPath>(kEulers2DataPath));
    args.insertOrAssign(ComputeMisorientationsFilter::k_PhasesArrayPath_Key, std::make_any<DataPath>(kPhasesDataPath));
    args.insertOrAssign(ComputeMisorientationsFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(compute_misorientations_test::k_CrystalStructuresDataPath));
    args.insertOrAssign(ComputeMisorientationsFilter::k_ReferenceOrientation_Key, std::make_any<VectorFloat32ParameterType::ValueType>({0.0f, 0.0f, 1.0f, 0.0f}));
    args.insertOrAssign(ComputeMisorientationsFilter::k_OutputMisorientationArrayName_Key, std::make_any<std::string>(computedArrayName));

    auto preflightResult = filter.preflight(dataStructure, args);
    REQUIRE(preflightResult.output_actions.valid());

    auto executeResult = filter.execute(dataStructure, args);
    REQUIRE(executeResult.result.valid());

    unit_test::CompareArrays<float32>(dataStructure, kEulersDataPath.replaceName(computedArrayName), kEulersDataPath.replaceName(compute_misorientations_test::k_OutputArrayName));
  }

#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fmt::format("{}/compute_misorientation_arrays.dream3d", unit_test::k_BinaryTestOutputDir));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ComputeMisorientationsFilter: Phase and Laue Index Bounds", "[OrientationAnalysis][ComputeMisorientations]")
{
  unit_test::LoadPlugins();

  const ChoicesParameter::ValueType computationType = GENERATE(0ULL, 1ULL);
  CAPTURE(computationType);
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);
  const unit_test::TestFileSentinel testDataSentinel(unit_test::k_TestFilesDir, "compute_misorientations.tar.gz", "compute_misorientations");

  const fs::path inputFile = fs::path(unit_test::k_TestFilesDir.view()) / "compute_misorientations" / "ComputeMisorientationsFilter_Arrays.dream3d";
  DataStructure dataStructure = unit_test::LoadDataStructure(inputFile);
  const DataPath inputOrientationsPath1 = unit_test::RequireValue(DataPath::FromString("0/Eulers"));
  const DataPath inputOrientationsPath2 = unit_test::RequireValue(DataPath::FromString("0/Eulers2"));
  const DataPath cellPhasesPath = unit_test::RequireValue(DataPath::FromString("0/Phases"));

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(cellPhasesPath));
  auto& cellPhasesArrayRef = dataStructure.getDataRefAs<Int32ArrayType>(cellPhasesPath);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt32ArrayType>(compute_misorientations_test::k_CrystalStructuresDataPath));
  auto& crystalStructuresArrayRef = dataStructure.getDataRefAs<UInt32ArrayType>(compute_misorientations_test::k_CrystalStructuresDataPath);
  if(Application::Instance()->getIOManager("HDF5-OOC") != nullptr)
  {
    REQUIRE(cellPhasesArrayRef.getDataStoreRef().getDataFormat() == "HDF5-OOC");
  }
  ComputeMisorientationsFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeMisorientationsFilter::k_ComputationType_Key, std::make_any<ChoicesParameter::ValueType>(computationType));
  args.insertOrAssign(ComputeMisorientationsFilter::k_InputOrientationArrayPath1_Key, std::make_any<DataPath>(inputOrientationsPath1));
  args.insertOrAssign(ComputeMisorientationsFilter::k_InputOrientationArrayPath2_Key, std::make_any<DataPath>(inputOrientationsPath2));
  args.insertOrAssign(ComputeMisorientationsFilter::k_PhasesArrayPath_Key, std::make_any<DataPath>(cellPhasesPath));
  args.insertOrAssign(ComputeMisorientationsFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(compute_misorientations_test::k_CrystalStructuresDataPath));
  args.insertOrAssign(ComputeMisorientationsFilter::k_ReferenceOrientation_Key, std::make_any<VectorFloat32ParameterType::ValueType>({0.0F, 0.0F, 1.0F, 0.0F}));
  args.insertOrAssign(ComputeMisorientationsFilter::k_OutputMisorientationArrayName_Key, std::make_any<std::string>("Bounds Output"));

  SECTION("Participating Phase returns an error")
  {
    cellPhasesArrayRef.getDataStoreRef()[0] = static_cast<int32>(crystalStructuresArrayRef.getNumberOfTuples());
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -68064);
  }

  SECTION("Participating Laue index returns an error")
  {
    crystalStructuresArrayRef.getDataStoreRef()[1] = 999U;
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -68065);
  }

  SECTION("Nonpositive Phase is ignored")
  {
    cellPhasesArrayRef.getDataStoreRef()[0] = -1;
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ComputeMisorientationsFilter: Phase tuple counts", "[OrientationAnalysis][ComputeMisorientationsFilter][TupleCount]")
{
  using FilterType = ComputeMisorientationsFilter;
  const auto computationType = GENERATE(compute_misorientations_constants::k_UseArraysIndex, compute_misorientations_constants::k_UseReferenceAxesIndex);
  const auto [phaseCount, secondEulerCount] = GENERATE(table<usize, usize>({{1, 2}, {2, 2}, {3, 2}, {2, 1}}));
  CAPTURE(phaseCount, secondEulerCount, computationType);
  DataStructure dataStructure;
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cells", {2});
  REQUIRE(cellsPtr != nullptr);
  unit_test::CreateTestDataArray<float32>(dataStructure, "Eulers", {2}, {3}, cellsPtr->getId());
  unit_test::CreateTestDataArray<float32>(dataStructure, "Eulers2", {secondEulerCount}, {3});
  const auto phasesPath = unit_test::CreateCellTupleCountInput<int32>(dataStructure, {phaseCount}, 1);
  unit_test::CreateTestDataArray<uint32>(dataStructure, "Structures", {3}, {1});

  FilterType filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(FilterType::k_ComputationType_Key, std::make_any<ChoicesParameter::ValueType>(computationType));
  args.insertOrAssign(FilterType::k_InputOrientationArrayPath1_Key, std::make_any<DataPath>(DataPath({"Cells", "Eulers"})));
  args.insertOrAssign(FilterType::k_InputOrientationArrayPath2_Key, std::make_any<DataPath>(DataPath({"Eulers2"})));
  args.insertOrAssign(FilterType::k_PhasesArrayPath_Key, std::make_any<DataPath>(phasesPath));
  args.insertOrAssign(FilterType::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"Structures"})));

  const auto result = filter.preflight(dataStructure, args);
  if(phaseCount != 2)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    const auto& error = result.output_actions.errors().front();
    CHECK(error.code == -68066);
    CHECK(error.message.find("Cells/Eulers") != std::string::npos);
    CHECK(error.message.find(phasesPath.toString()) != std::string::npos);
    CHECK(error.message.find("Tuple Count: 2") != std::string::npos);
    CHECK(error.message.find(fmt::format("Tuple Count: {}", phaseCount)) != std::string::npos);
  }
  else if(computationType == compute_misorientations_constants::k_UseArraysIndex && secondEulerCount != 2)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().front().code == -651);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
}

TEST_CASE("OrientationAnalysis::ComputeMisorientationsFilter: Invalid Reference Axis", "[OrientationAnalysis][ComputeMisorientations]")
{
  // The Reference Orientation parameter rejects NaN and infinity; the filter rejects an axis of length 0.
  const std::vector<float32> referenceOrientation = {0.0F, 0.0F, 0.0F, 30.0F};

  DataStructure dataStructure;
  auto* eulersPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "Eulers", {2}, {3});
  eulersPtr->fill(0.0F);
  auto* phasesPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "Phases", {2}, {1});
  phasesPtr->fill(1);
  auto* crystalStructuresPtr = unit_test::CreateTestDataArray<uint32>(dataStructure, "CrystalStructures", {2}, {1});
  (*crystalStructuresPtr)[0] = ebsdlib::CrystalStructure::UnknownCrystalStructure;
  (*crystalStructuresPtr)[1] = ebsdlib::CrystalStructure::Cubic_High;

  ComputeMisorientationsFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeMisorientationsFilter::k_ComputationType_Key, std::make_any<ChoicesParameter::ValueType>(compute_misorientations_constants::k_UseReferenceAxesIndex));
  args.insertOrAssign(ComputeMisorientationsFilter::k_ReferenceOrientation_Key, std::make_any<VectorFloat32ParameterType::ValueType>(referenceOrientation));
  args.insertOrAssign(ComputeMisorientationsFilter::k_InputOrientationArrayPath1_Key, std::make_any<DataPath>(DataPath({"Eulers"})));
  args.insertOrAssign(ComputeMisorientationsFilter::k_InputOrientationArrayPath2_Key, std::make_any<DataPath>(DataPath({"Eulers"})));
  args.insertOrAssign(ComputeMisorientationsFilter::k_PhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"Phases"})));
  args.insertOrAssign(ComputeMisorientationsFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"CrystalStructures"})));
  args.insertOrAssign(ComputeMisorientationsFilter::k_OutputMisorientationArrayName_Key, std::make_any<std::string>("Misorientations"));

  SECTION("Preflight and execute reject the axis")
  {
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors()[0].code == -68005);

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -68005);
  }

  SECTION("Use Arrays ignores the reference axis")
  {
    args.insertOrAssign(ComputeMisorientationsFilter::k_ComputationType_Key, std::make_any<ChoicesParameter::ValueType>(compute_misorientations_constants::k_UseArraysIndex));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  }
}
