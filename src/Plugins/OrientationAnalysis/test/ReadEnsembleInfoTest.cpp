#include "OrientationAnalysis/Filters/Algorithms/ReadEnsembleInfo.hpp"
#include "OrientationAnalysis/Filters/ReadEnsembleInfoFilter.hpp"
#include "OrientationAnalysis/OrientationAnalysis_test_dirs.hpp"

#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;
using namespace nx::core;
using namespace unit_test;

namespace
{
const std::string k_TestFileIni = k_BinaryTestOutputDir.str() + "/EnsembleInfoTest.ini";
const std::string k_TestFileTxt = k_BinaryTestOutputDir.str() + "/EnsembleInfoTest.txt";
const std::string k_TestFileDoc = k_BinaryTestOutputDir.str() + "/EnsembleInfoTest.doc";

// -----------------------------------------------------------------------------
void WriteTestFile(const std::string& filePath, const std::string& groups)
{
  std::ofstream ofs(filePath);
  REQUIRE(ofs.good());
  ofs << groups;
  ofs.close();
}
} // namespace

TEST_CASE("OrientationAnalysis::ReadEnsembleInfoFilter: Valid Filter Execution", "[OrientationAnalysis][ReadEnsembleInfoFilter]")
{
  unit_test::LoadPlugins();

  // Instantiate the filter, a DataStructure object and an Arguments Object
  ReadEnsembleInfoFilter filter;
  DataStructure dataStructure;
  DataGroup* topLevelGroupPtr = DataGroup::Create(dataStructure, constants::k_DataContainer);
  Arguments args;
  args.insertOrAssign(ReadEnsembleInfoFilter::k_ParentGroupPath_Key, std::make_any<DataPath>(DataPath({constants::k_DataContainer})));
  args.insertOrAssign(ReadEnsembleInfoFilter::k_CellEnsembleAttributeMatrixName_Key, std::make_any<std::string>(constants::k_EnsembleAttributeMatrix));
  args.insertOrAssign(ReadEnsembleInfoFilter::k_CrystalStructuresArrayName_Key, std::make_any<std::string>(constants::k_CrystalStructures));
  args.insertOrAssign(ReadEnsembleInfoFilter::k_PhaseTypesArrayName_Key, std::make_any<std::string>(constants::k_Phases));

  std::string groups = "[EnsembleInfo]\nNumber_Phases = 2\n\n\
          [1]\nCrystalStructure = Cubic_High\nPhaseType = PrimaryPhase\n\n\
          [2]\nCrystalStructure = Hexagonal_High\nPhaseType = MatrixPhase\n"; // the correct groups and keys for writing the .ini file

  SECTION("txt extension")
  {
    WriteTestFile(k_TestFileTxt, groups);
    args.insertOrAssign(ReadEnsembleInfoFilter::k_InputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(fs::path(k_TestFileTxt)));
  }
  SECTION("ini extension")
  {
    WriteTestFile(k_TestFileIni, groups);
    args.insertOrAssign(ReadEnsembleInfoFilter::k_InputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(fs::path(k_TestFileIni)));
  }

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  const auto* crystalStructuresPtr = dataStructure.getDataAs<UInt32ArrayType>(DataPath({constants::k_DataContainer, constants::k_EnsembleAttributeMatrix, constants::k_CrystalStructures}));
  REQUIRE(crystalStructuresPtr != nullptr);
  REQUIRE(crystalStructuresPtr->getNumberOfTuples() == 3);
  REQUIRE((*crystalStructuresPtr)[0] == 999);
  REQUIRE((*crystalStructuresPtr)[1] == 1);
  REQUIRE((*crystalStructuresPtr)[2] == 0);

  const auto* phaseTypesPtr = dataStructure.getDataAs<UInt32ArrayType>(DataPath({constants::k_DataContainer, constants::k_EnsembleAttributeMatrix, constants::k_Phases}));
  REQUIRE(phaseTypesPtr != nullptr);
  REQUIRE(phaseTypesPtr->getNumberOfTuples() == 3);
  REQUIRE((*phaseTypesPtr)[0] == 999);
  REQUIRE((*phaseTypesPtr)[1] == 0);
  REQUIRE((*phaseTypesPtr)[2] == 3);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ReadEnsembleInfoFilter: InValid Filter Execution")
{
  unit_test::LoadPlugins();

  // Instantiate the filter, a DataStructure object and an Arguments Object
  ReadEnsembleInfoFilter filter;
  DataStructure dataStructure;
  DataGroup* topLevelGroupPtr = DataGroup::Create(dataStructure, constants::k_DataContainer);
  Arguments args;
  args.insertOrAssign(ReadEnsembleInfoFilter::k_ParentGroupPath_Key, std::make_any<DataPath>(DataPath({constants::k_DataContainer})));
  args.insertOrAssign(ReadEnsembleInfoFilter::k_CellEnsembleAttributeMatrixName_Key, std::make_any<std::string>(constants::k_EnsembleAttributeMatrix));
  args.insertOrAssign(ReadEnsembleInfoFilter::k_CrystalStructuresArrayName_Key, std::make_any<std::string>(constants::k_CrystalStructures));
  args.insertOrAssign(ReadEnsembleInfoFilter::k_PhaseTypesArrayName_Key, std::make_any<std::string>(constants::k_Phases));

  SECTION("doc extension")
  {
    std::string groups = "[EnsembleInfo]\nNumber_Phases = 2\n\n\
          [1]\nCrystalStructure = Cubic_High\nPhaseType = PrimaryPhase\n\n\
          [2]\nCrystalStructure = Hexagonal_High\nPhaseType = MatrixPhase\n"; // the correct groups and keys for writing the .ini file
    WriteTestFile(k_TestFileDoc, groups);
    args.insertOrAssign(ReadEnsembleInfoFilter::k_InputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(fs::path(k_TestFileDoc)));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)
  }
  SECTION("EnsembleInfo misspelled")
  {
    std::string groups = "[EnsembleInf]\nNumber_Phases = 2\n\n[1]\nCrystalStructure = Cubic_High\nPhaseType = PrimaryPhase\n\n[2]\nCrystalStructure = Hexagonal_High\nPhaseType = MatrixPhase\n";
    WriteTestFile(k_TestFileIni, groups);
    args.insertOrAssign(ReadEnsembleInfoFilter::k_InputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(fs::path(k_TestFileIni)));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)
  }
  SECTION("NumberPhases missing")
  {
    std::string groups = "[EnsembleInfo]\n\n[1]\nCrystalStructure = Cubic_High\nPhaseType = PrimaryPhase\n\n[2]\nCrystalStructure = Hexagonal_High\nPhaseType = MatrixPhase\n";
    WriteTestFile(k_TestFileIni, groups);
    args.insertOrAssign(ReadEnsembleInfoFilter::k_InputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(fs::path(k_TestFileIni)));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)
  }
  SECTION("Wrong number of phases")
  {
    std::string groups = "[EnsembleInfo]\nNumber_Phases = 0\n\n[1]\nCrystalStructure = Cubic_High\nPhaseType = PrimaryPhase\n\n[2]\nCrystalStructure = Hexagonal_High\nPhaseType = MatrixPhase\n";
    WriteTestFile(k_TestFileIni, groups);
    args.insertOrAssign(ReadEnsembleInfoFilter::k_InputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(fs::path(k_TestFileIni)));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)
  }
  SECTION("PhaseType missing")
  {
    std::string groups = "[EnsembleInfo]\nNumber_Phases = 2\n\n[1]\nCrystalStructure = Cubic_High\n\n\n[2]\nCrystalStructure = Hexagonal_High\nPhaseType = MatrixPhase\n";
    WriteTestFile(k_TestFileIni, groups);
    args.insertOrAssign(ReadEnsembleInfoFilter::k_InputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(fs::path(k_TestFileIni)));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)
  }
  SECTION("CrystalStructure missing")
  {
    std::string groups = "[EnsembleInfo]\nNumber_Phases = 2\n\n[1]\nCrystalStructure = Cubic_High\nPhaseType = PrimaryPhase\n\n[2]\n\nPhaseType = MatrixPhase\n";
    WriteTestFile(k_TestFileIni, groups);
    args.insertOrAssign(ReadEnsembleInfoFilter::k_InputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(fs::path(k_TestFileIni)));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)
  }
  SECTION("PrimaryPhase misspelled")
  {
    std::string groups = "[EnsembleInfo]\nNumber_Phases = 2\n\n[1]\nCrystalStructure = Cubic_High\nPhaseType = PrimaryPase\n\n[2]\nCrystalStructure = Hexagonal_High\nPhaseType = MatrixPhase\n";
    WriteTestFile(k_TestFileIni, groups);
    args.insertOrAssign(ReadEnsembleInfoFilter::k_InputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(fs::path(k_TestFileIni)));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)
  }
  SECTION("Cubic misspelled")
  {
    std::string groups = "[EnsembleInfo]\nNumber_Phases = 2\n\n[1]\nCrystalStructure = Cubc\nPhaseType = PrimaryPhase\n\n[2]\nCrystalStructure = Hexagonal_High\nPhaseType = MatrixPhase\n";
    WriteTestFile(k_TestFileIni, groups);
    args.insertOrAssign(ReadEnsembleInfoFilter::k_InputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(fs::path(k_TestFileIni)));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)
  }
  SECTION("Incorrect group numbers")
  {
    std::string groups = "[EnsembleInfo]\nNumber_Phases = 2\n\n[1]\nCrystalStructure = Cubic_High\nPhaseType = PrimaryPhase\n\n[3]\nCrystalStructure = Hexagonal_High\nPhaseType = MatrixPhase\n";
    WriteTestFile(k_TestFileIni, groups);
    args.insertOrAssign(ReadEnsembleInfoFilter::k_InputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(fs::path(k_TestFileIni)));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)
  }

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result)

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ReadEnsembleInfoFilter: SIMPL Backwards Compatibility", "[OrientationAnalysis][ReadEnsembleInfoFilter][BackwardsCompatibility]")
{
  auto app = Application::GetOrCreateInstance();
  unit_test::LoadPlugins();
  auto* filterListPtr = app->getFilterList();

  const fs::path conversionDir = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion";

  const std::vector<std::pair<std::string, fs::path>> fixtures = {
      {"SIMPL 6.5 (UUID)", conversionDir / "6_5" / "ReadEnsembleInfoFilter.json"},
      {"SIMPL 6.4 (Filter_Name)", conversionDir / "6_4" / "ReadEnsembleInfoFilter.json"},
  };

  for(const auto& [label, fixturePath] : fixtures)
  {
    DYNAMIC_SECTION(label)
    {
      auto pipelineResult = Pipeline::FromSIMPLFile(fixturePath, filterListPtr);
      REQUIRE(pipelineResult.valid());

      auto& pipeline = pipelineResult.value();
      REQUIRE(pipeline.size() == 1);

      auto* pipelineFilterPtr = dynamic_cast<PipelineFilter*>(pipeline.at(0));
      REQUIRE(pipelineFilterPtr != nullptr);

      const IFilter* filterPtr = pipelineFilterPtr->getFilter();
      REQUIRE(filterPtr != nullptr);
      REQUIRE(filterPtr->uuid() == FilterTraits<ReadEnsembleInfoFilter>::uuid);

      CHECK(pipelineFilterPtr->getComments().empty());

      const Arguments args = pipelineFilterPtr->getArguments();
      CHECK(args.value<FileSystemPathParameter::ValueType>(ReadEnsembleInfoFilter::k_InputFile_Key) == fs::path("/test/path/file.txt"));
      CHECK(args.value<DataPath>(ReadEnsembleInfoFilter::k_ParentGroupPath_Key) == DataPath({"DataContainer"}));
      CHECK(args.value<std::string>(ReadEnsembleInfoFilter::k_CellEnsembleAttributeMatrixName_Key) == "TestName");
      CHECK(args.value<std::string>(ReadEnsembleInfoFilter::k_CrystalStructuresArrayName_Key) == "TestName");
      CHECK(args.value<std::string>(ReadEnsembleInfoFilter::k_PhaseTypesArrayName_Key) == "TestName");
    }
  }
}

TEST_CASE("OrientationAnalysis::ReadEnsembleInfo: EBSD regression preflight validation", "[OrientationAnalysis][ReadEnsembleInfoFilter]")
{
  const auto input = GENERATE(std::make_pair(std::string("[EnsembleInfo]\nNumber_Phases=-1\n"), -13003), std::make_pair(std::string("[EnsembleInfo]\nNumber_Phases=1\n"), -13004),
                              std::make_pair(std::string("[EnsembleInfo]\nNumber_Phases=1\n[1]\nPhaseType=PrimaryPhase\n"), -13005),
                              std::make_pair(std::string("[EnsembleInfo]\nNumber_Phases=1\n[1]\nCrystalStructure=Cubic_High\n"), -13006),
                              std::make_pair(std::string("[EnsembleInfo]\nNumber_Phases=1\n[1]\nCrystalStructure=bad\nPhaseType=PrimaryPhase\n"), -13007),
                              std::make_pair(std::string("[EnsembleInfo]\nNumber_Phases=1\n[1]\nCrystalStructure=Cubic_High\nPhaseType=bad\n"), -13008),
                              std::make_pair(std::string("[EnsembleInfo]\nNumber_Phases\n"), -13010), std::make_pair(std::string("[EnsembleInfo\nNumber_Phases=1\n"), -13010),
                              std::make_pair(std::string("Number_Phases=1\n[EnsembleInfo]\n"), -13010), std::make_pair(std::string("[EnsembleInfo]\nNumber_Phases=two\n"), -13011),
                              std::make_pair(std::string("[EnsembleInfo]\nNumber_Phases=1.5\n"), -13011), std::make_pair(std::string("[EnsembleInfo]\nNumber_Phases=4294967297\n"), -13003));
  const fs::path path = fs::path(k_BinaryTestOutputDir.view()) / "ensemble_regression.ini";
  const auto cleanup = MakeScopeGuard([&]() noexcept {
    std::error_code ec;
    fs::remove(path, ec);
  });
  WriteTestFile(path.string(), input.first);
  DataStructure ds;
  DataGroup::Create(ds, "Data");
  ReadEnsembleInfoFilter filter;
  Arguments args;
  args.insertOrAssign(ReadEnsembleInfoFilter::k_InputFile_Key, path);
  args.insertOrAssign(ReadEnsembleInfoFilter::k_ParentGroupPath_Key, DataPath({"Data"}));
  auto result = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().front().code == input.second);
}

TEST_CASE("OrientationAnalysis::ReadEnsembleInfo: Direct algorithm clears extra tuples", "[OrientationAnalysis][ReadEnsembleInfoFilter]")
{
  const fs::path path = fs::path(k_BinaryTestOutputDir.view()) / "ensemble_shrink.ini";
  const auto cleanup = MakeScopeGuard([&]() noexcept {
    std::error_code ec;
    fs::remove(path, ec);
  });
  WriteTestFile(path.string(), "[EnsembleInfo]\nNumber_Phases=1\n[1]\nCrystalStructure=Cubic_High\nPhaseType=PrimaryPhase\n");
  DataStructure ds;
  ReadEnsembleInfoInputValues input;
  input.input_file = path.string();
  input.crystal_structures_array_name = DataPath({"Crystals"});
  input.phase_types_array_name = DataPath({"Phases"});
  for(const auto& output : {input.crystal_structures_array_name, input.phase_types_array_name})
  {
    auto created = CreateArrayAction(DataType::uint32, ShapeType{4}, ShapeType{1}, output).apply(ds, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(created);
    auto* arrayPtr = ds.getDataAs<UInt32ArrayType>(output);
    REQUIRE(arrayPtr != nullptr);
    arrayPtr->fill(1);
  }
  const std::atomic_bool cancel = false;
  const IFilter::MessageHandler handler;
  auto result = ReadEnsembleInfo(ds, handler, cancel, &input)();
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  for(const auto& output : {input.crystal_structures_array_name, input.phase_types_array_name})
  {
    const auto* arrayPtr = ds.getDataAs<UInt32ArrayType>(output);
    REQUIRE(arrayPtr != nullptr);
    CHECK((*arrayPtr)[0] == 999);
    CHECK((*arrayPtr)[1] == (output == input.crystal_structures_array_name ? 1 : 0));
    CHECK((*arrayPtr)[2] == 999);
    CHECK((*arrayPtr)[3] == 999);
  }
  unit_test::CheckArraysInheritTupleDims(ds);
}
