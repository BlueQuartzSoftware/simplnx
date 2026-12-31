#include <catch2/catch.hpp>

#include "OrientationAnalysis/Filters/WriteINLFileFilter.hpp"
#include "OrientationAnalysis/OrientationAnalysis_test_dirs.hpp"

#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/Common/Uuid.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/UnitTest/CellTupleCountTest.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <EbsdLib/Core/EbsdLibConstants.h>
#include <EbsdLib/IO/TSL/AngConstants.h>

#include <array>
#include <atomic>
#include <filesystem>
#include <fmt/ranges.h>
#include <fstream>
#include <iterator>
#include <memory>
#include <nlohmann/json.hpp>
#include <nonstd/span.hpp>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

using namespace nx::core;

namespace
{
const std::string k_MaterialName = "MaterialName";
const std::string k_NumFeatures = "NumFeatures";

const fs::path k_ExemplarFilePath = fs::path(fmt::format("{}/INL_writer/INLWriterExemplar.inl", unit_test::k_TestFilesDir));
const fs::path k_WrittenFilePath = fs::path(fmt::format("{}/WriteINLFile.inl", unit_test::k_BinaryTestOutputDir));

/**
 * @brief Compares the full export with the legacy INL file, translating its cell corners to centers.
 * @param exemplarPath Archive file with two initial metadata lines.
 * @param generatedPath Generated file with one initial metadata line.
 * @return Empty string on equality, or the first open, read, length, or content error.
 */
std::string FindINLFileDifference(const fs::path& exemplarPath, const fs::path& generatedPath)
{
  std::ifstream exemplarFile(exemplarPath, std::ios::binary);
  if(!exemplarFile.is_open())
  {
    return fmt::format("Cannot open exemplar INL file '{}'.", exemplarPath.string());
  }

  std::ifstream generatedFile(generatedPath, std::ios::binary);
  if(!generatedFile.is_open())
  {
    return fmt::format("Cannot open generated INL file '{}'.", generatedPath.string());
  }

  const auto readLine = [](std::ifstream& file, std::string& line) {
    const bool hasLine = static_cast<bool>(std::getline(file, line));
    // Only a CR before the LF delimiter belongs to the line ending.
    if(hasLine && !file.eof() && !line.empty() && line.back() == '\r')
    {
      line.pop_back();
    }
    return hasLine;
  };

  std::string exemplar;
  std::string generated;
  // The archive has version and timestamp lines. The generated file has only a version line.
  for(usize headerLine = 1; headerLine <= 2; ++headerLine)
  {
    if(!readLine(exemplarFile, exemplar))
    {
      return fmt::format("Cannot read metadata line {} from exemplar INL file '{}'.", headerLine, exemplarPath.string());
    }
  }
  if(!readLine(generatedFile, generated))
  {
    return fmt::format("Cannot read metadata line 1 from generated INL file '{}'.", generatedPath.string());
  }

  bool readingCells = false;
  for(usize comparedLine = 1;; ++comparedLine)
  {
    const bool hasExemplarLine = readLine(exemplarFile, exemplar);
    const bool hasGeneratedLine = readLine(generatedFile, generated);
    if(exemplarFile.bad() || (exemplarFile.fail() && !exemplarFile.eof()))
    {
      return fmt::format("Cannot read compared line {} from exemplar INL file '{}'.", comparedLine, exemplarPath.string());
    }
    if(generatedFile.bad() || (generatedFile.fail() && !generatedFile.eof()))
    {
      return fmt::format("Cannot read compared line {} from generated INL file '{}'.", comparedLine, generatedPath.string());
    }
    if(hasExemplarLine != hasGeneratedLine)
    {
      return fmt::format("{} generated content at compared line {} (exemplar line {}, generated line {}).", hasExemplarLine ? "Missing" : "Extra", comparedLine, comparedLine + 2, comparedLine + 1);
    }
    if(!hasExemplarLine)
    {
      return {};
    }
    // The archived image has spacing (0.25, 0.25, 1). Its rows store the minimum corner of each cell.
    if(readingCells)
    {
      auto fields = string_utilities::Split(exemplar, ' ');
      if(fields.size() != 9)
      {
        return fmt::format("Invalid cell record at exemplar line {}.", comparedLine + 2);
      }
      fields[3] = fmt::format("{}", std::stod(fields[3]) + 0.125);
      fields[4] = fmt::format("{}", std::stod(fields[4]) + 0.125);
      fields[5] = fmt::format("{}", std::stod(fields[5]) + 0.5);
      exemplar = fmt::format("{}", fmt::join(fields, " "));
    }
    else if(exemplar.starts_with("# X_") || exemplar.starts_with("# Y_") || exemplar.starts_with("# Z_"))
    {
      // The archived header used six decimal places for spatial values.
      const usize valueStart = exemplar.rfind(' ') + 1;
      exemplar = exemplar.substr(0, valueStart) + fmt::format("{}", std::stod(exemplar.substr(valueStart)));
    }
    else if(exemplar.starts_with("# phi1 "))
    {
      readingCells = true;
    }
    if(exemplar != generated)
    {
      return fmt::format("Content differs at compared line {} (exemplar line {}, generated line {}): '{}' != '{}'.", comparedLine, comparedLine + 2, comparedLine + 1, exemplar, generated);
    }
  }
}
} // namespace

TEST_CASE("OrientationAnalysis::WriteINLFileFilter: Complete file comparison", "[OrientationAnalysis][WriteINLFileFilter]")
{
  const fs::path fixtureDir = fs::temp_directory_path() / ("nx_inl_comparison_" + Uuid::GenerateV4().str());
  const fs::path exemplarPath = fixtureDir / "exemplar.inl";
  const fs::path generatedPath = fixtureDir / "generated.inl";
  REQUIRE(fs::create_directory(fixtureDir));
  auto fixtureGuard = MakeScopeGuard([&]() noexcept {
    std::error_code errorCode;
    fs::remove(exemplarPath, errorCode);
    fs::remove(generatedPath, errorCode);
    fs::remove(fixtureDir, errorCode);
  });

  const std::string exemplarNewline = GENERATE("\n", "\r\n");
  const std::string generatedNewline = GENERATE("\n", "\r\n");
  CAPTURE(exemplarNewline, generatedNewline);
  std::string exemplarText = "# Archived version" + exemplarNewline + "# Archive timestamp" + exemplarNewline;
  std::string generatedText = "# Generated version" + generatedNewline;
  for(usize record = 1; record <= 1024; ++record)
  {
    const std::string text = fmt::format("record {}", record);
    exemplarText += text + exemplarNewline;
    generatedText += text + generatedNewline;
  }
  exemplarText += "last record" + exemplarNewline;
  std::string expectedDifference;
  bool writeGeneratedFile = true;

  SECTION("Equal complete content with different metadata")
  {
    generatedText += "last record" + generatedNewline;
  }
  SECTION("Equal final record without a line ending")
  {
    generatedText += "last record";
  }
  SECTION("Missing generated tail after record 1024")
  {
    expectedDifference = "Missing generated content at compared line 1025 ";
  }
  SECTION("Extra generated tail after record 1024")
  {
    generatedText += "last record" + generatedNewline + "extra record" + generatedNewline;
    expectedDifference = "Extra generated content at compared line 1026 ";
  }
  SECTION("Different generated tail after record 1024")
  {
    generatedText += "last record changed" + generatedNewline;
    expectedDifference = "Content differs at compared line 1025 ";
  }
  SECTION("Extra blank generated tail")
  {
    generatedText += "last record" + generatedNewline + generatedNewline;
    expectedDifference = "Extra generated content at compared line 1026 ";
  }
  SECTION("Record whitespace remains significant")
  {
    generatedText += "last record " + generatedNewline;
    expectedDifference = "Content differs at compared line 1025 ";
  }
  SECTION("Embedded carriage return remains significant")
  {
    generatedText += "last record\runexpected" + generatedNewline;
    expectedDifference = "Content differs at compared line 1025 ";
  }
  SECTION("Unterminated carriage return remains significant")
  {
    generatedText += "last record\r";
    expectedDifference = "Content differs at compared line 1025 ";
  }
  SECTION("Generated file cannot be opened")
  {
    writeGeneratedFile = false;
    expectedDifference = fmt::format("Cannot open generated INL file '{}'.", generatedPath.string());
  }

  const auto writeFixture = [](const fs::path& path, const std::string& contents) {
    std::ofstream outputStream(path, std::ios::binary | std::ios::trunc);
    REQUIRE(outputStream.is_open());
    outputStream << contents;
    outputStream.close();
    REQUIRE(outputStream.good());
  };
  writeFixture(exemplarPath, exemplarText);
  if(writeGeneratedFile)
  {
    writeFixture(generatedPath, generatedText);
  }

  const std::string difference = FindINLFileDifference(exemplarPath, generatedPath);
  INFO(difference);
  if(expectedDifference.empty())
  {
    REQUIRE(difference.empty());
  }
  else
  {
    REQUIRE_THAT(difference, Catch::Matchers::Contains(expectedDifference));
  }
}

TEST_CASE("OrientationAnalysis::WriteINLFileFilter: Valid Filter Execution", "[OrientationAnalysis][WriteINLFileFilter]")
{
  unit_test::LoadPlugins();

  // AlgorithmTestScope forces the selected path and records its target-call
  // witness.
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "INL_writer.tar.gz", "INL_writer");

  WriteINLFileFilter filter;
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/INL_writer/6_6_INL_writer.dream3d", unit_test::k_TestFilesDir)));
  Arguments args;

  args.insertOrAssign(WriteINLFileFilter::k_OutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(k_WrittenFilePath));
  args.insertOrAssign(WriteINLFileFilter::k_ImageGeomPath_Key, std::make_any<DataPath>(DataPath({constants::k_SmallIN100})));
  args.insertOrAssign(WriteINLFileFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({constants::k_SmallIN100, constants::k_EbsdScanData, constants::k_FeatureIds})));
  args.insertOrAssign(WriteINLFileFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(DataPath({constants::k_SmallIN100, constants::k_EbsdScanData, constants::k_Phases})));
  args.insertOrAssign(WriteINLFileFilter::k_CellEulerAnglesArrayPath_Key, std::make_any<DataPath>(DataPath({constants::k_SmallIN100, constants::k_EbsdScanData, constants::k_EulerAngles})));
  args.insertOrAssign(WriteINLFileFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({constants::k_SmallIN100, constants::k_PhaseData, constants::k_CrystalStructures})));
  args.insertOrAssign(WriteINLFileFilter::k_MaterialNameArrayPath_Key, std::make_any<DataPath>(DataPath({constants::k_SmallIN100, constants::k_PhaseData, ::k_MaterialName})));
  args.insertOrAssign(WriteINLFileFilter::k_NumFeaturesArrayPath_Key, std::make_any<DataPath>(DataPath({constants::k_SmallIN100, constants::k_PhaseData, ::k_NumFeatures})));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const std::string difference = FindINLFileDifference(k_ExemplarFilePath, k_WrittenFilePath);
  INFO(difference);
  REQUIRE(difference.empty());

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::WriteINLFileFilter: Cell centers and all Laue symmetry codes", "[OrientationAnalysis][WriteINLFileFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // Independent oracle: the TSL Laue codes (AngConstants.h) are m-3m=43, m-3=23,
  // 4/mmm=42, 4/m=4, mmm=22, 2/m (c axis)=2, -1=1, 6/mmm=62, 6/m=6, -3m=32,
  // and -3=3. Unknown/unsupported structures and phase zero must use TSL unknown=999.
  // Give phase zero a known structure to verify that it remains an unknown phase.
  const std::array<uint32, 14> structures = {ebsdlib::CrystalStructure::Cubic_High,
                                             ebsdlib::CrystalStructure::Cubic_High,
                                             ebsdlib::CrystalStructure::Cubic_Low,
                                             ebsdlib::CrystalStructure::Tetragonal_High,
                                             ebsdlib::CrystalStructure::Tetragonal_Low,
                                             ebsdlib::CrystalStructure::OrthoRhombic,
                                             ebsdlib::CrystalStructure::Monoclinic,
                                             ebsdlib::CrystalStructure::Triclinic,
                                             ebsdlib::CrystalStructure::Hexagonal_High,
                                             ebsdlib::CrystalStructure::Hexagonal_Low,
                                             ebsdlib::CrystalStructure::Trigonal_High,
                                             ebsdlib::CrystalStructure::Trigonal_Low,
                                             ebsdlib::CrystalStructure::UnknownCrystalStructure,
                                             12345};
  const std::array<uint32, 14> expectedCodes = {999, 43, 23, 42, 4, 22, 2, 1, 62, 6, 32, 3, 999, 999};
  const usize numCells = structures.size();

  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "ImageGeometry");
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({numCells, 1, 1});
  // Six decimal places would round the Z step to zero and the center to the lower boundary (#1779).
  constexpr float32 k_ZStep = 1.0e-7F;
  const auto spacingResult = imageGeomPtr->setSpacing({0.5F, 0.25F, k_ZStep});
  SIMPLNX_RESULT_REQUIRE_VALID(spacingResult);
  const auto originResult = imageGeomPtr->setOrigin({-392.5F, 182.0F, -1.0F});
  SIMPLNX_RESULT_REQUIRE_VALID(originResult);
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, "Cell Data", {1, 1, numCells}, imageGeomPtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  imageGeomPtr->setCellData(*cellDataPtr);
  auto* featureIdsPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, "FeatureIds", {1, 1, numCells}, {1}, cellDataPtr->getId());
  auto* phasesPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, "Phases", {1, 1, numCells}, {1}, cellDataPtr->getId());
  auto* eulersPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "EulerAngles", {1, 1, numCells}, {3}, cellDataPtr->getId());
  REQUIRE(featureIdsPtr != nullptr);
  REQUIRE(phasesPtr != nullptr);
  REQUIRE(eulersPtr != nullptr);
  eulersPtr->fill(0.0F);
  auto* crystalStructuresPtr = UInt32ArrayType::CreateWithStore<UInt32DataStoreType>(dataStructure, "CrystalStructures", {numCells}, {1});
  auto* numFeaturesPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, "NumFeatures", {numCells}, {1});
  REQUIRE(crystalStructuresPtr != nullptr);
  REQUIRE(numFeaturesPtr != nullptr);
  numFeaturesPtr->fill(1);
  REQUIRE(StringArray::CreateWithValues(dataStructure, "Materials", {numCells}, std::vector<std::string>(numCells, "Phase")) != nullptr);
  for(usize i = 0; i < numCells; ++i)
  {
    (*featureIdsPtr)[i] = static_cast<int32>(i);
    (*phasesPtr)[i] = static_cast<int32>(i);
    (*crystalStructuresPtr)[i] = structures[i];
  }

  const fs::path outputPath = fs::temp_directory_path() / "nx_all_laue_inl_writer.inl";
  auto outputFileGuard = MakeScopeGuard([&outputPath]() noexcept {
    std::error_code errorCode;
    fs::remove(outputPath, errorCode);
  });
  WriteINLFileFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(WriteINLFileFilter::k_OutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(outputPath));
  args.insertOrAssign(WriteINLFileFilter::k_ImageGeomPath_Key, std::make_any<DataPath>(DataPath({"ImageGeometry"})));
  args.insertOrAssign(WriteINLFileFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"ImageGeometry", "Cell Data", "FeatureIds"})));
  args.insertOrAssign(WriteINLFileFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"ImageGeometry", "Cell Data", "Phases"})));
  args.insertOrAssign(WriteINLFileFilter::k_CellEulerAnglesArrayPath_Key, std::make_any<DataPath>(DataPath({"ImageGeometry", "Cell Data", "EulerAngles"})));
  args.insertOrAssign(WriteINLFileFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"CrystalStructures"})));
  args.insertOrAssign(WriteINLFileFilter::k_NumFeaturesArrayPath_Key, std::make_any<DataPath>(DataPath({"NumFeatures"})));
  args.insertOrAssign(WriteINLFileFilter::k_MaterialNameArrayPath_Key, std::make_any<DataPath>(DataPath({"Materials"})));
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  std::ifstream inputStream(outputPath);
  REQUIRE(inputStream.is_open());
  usize rowCount = 0;
  usize headerCount = 0;
  float64 zStep = 0;
  float64 zMax = 0;
  std::string line;
  while(std::getline(inputStream, line))
  {
    if(line.starts_with("# Z_STEP: "))
    {
      zStep = std::stod(line.substr(line.rfind(' ') + 1));
    }
    if(line.starts_with("# Z_MAX: "))
    {
      zMax = std::stod(line.substr(line.rfind(' ') + 1));
    }
    if(line.starts_with("# Symmetry_"))
    {
      ++headerCount;
      REQUIRE(headerCount < numCells);
      CAPTURE(headerCount);
      CHECK(line == fmt::format("# Symmetry_{}: {}", headerCount, expectedCodes[headerCount]));
    }
    if(line.empty() || line[0] == '#')
    {
      continue;
    }
    REQUIRE(rowCount < numCells);
    CAPTURE(rowCount);
    std::istringstream row(line);
    float64 phi1 = 0;
    float64 phi = 0;
    float64 phi2 = 0;
    float64 x = 0;
    float64 y = 0;
    float64 z = 0;
    int32 featureId = -1;
    int32 phaseId = -1;
    uint32 symmetry = 0;
    REQUIRE(static_cast<bool>(row >> phi1 >> phi >> phi2 >> x >> y >> z >> featureId >> phaseId >> symmetry));
    CHECK(x == -392.25 + 0.5 * static_cast<float64>(rowCount));
    CHECK(y == 182.125);
    CHECK(z == -1.0 + 0.5 * k_ZStep);
    CHECK(phaseId == static_cast<int32>(rowCount));
    CHECK(symmetry == expectedCodes[rowCount]);
    ++rowCount;
  }
  CHECK(zStep == static_cast<float64>(k_ZStep));
  CHECK(zMax == -1.0 + k_ZStep);
  CHECK(headerCount == numCells - 1);
  CHECK(rowCount == numCells);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::WriteINLFileFilter: cancellation leaves the existing output untouched", "[OrientationAnalysis][WriteINLFileFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "INL_writer.tar.gz", "INL_writer");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/INL_writer/6_6_INL_writer.dream3d", unit_test::k_TestFilesDir)));

  const fs::path outputPath = fs::temp_directory_path() / "nx_cancel_inl_writer.inl";
  auto outputFileGuard = MakeScopeGuard([&outputPath]() noexcept {
    std::error_code errorCode;
    fs::remove(outputPath, errorCode);
  });
  const std::string sentinel = "PRE-EXISTING USER OUTPUT";
  {
    std::ofstream outputStream(outputPath, std::ios::binary | std::ios::trunc);
    REQUIRE(outputStream.is_open());
    outputStream << sentinel;
  }

  WriteINLFileFilter filter;
  Arguments args;
  args.insertOrAssign(WriteINLFileFilter::k_OutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(outputPath));
  args.insertOrAssign(WriteINLFileFilter::k_ImageGeomPath_Key, std::make_any<DataPath>(DataPath({constants::k_SmallIN100})));
  args.insertOrAssign(WriteINLFileFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({constants::k_SmallIN100, constants::k_EbsdScanData, constants::k_FeatureIds})));
  args.insertOrAssign(WriteINLFileFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(DataPath({constants::k_SmallIN100, constants::k_EbsdScanData, constants::k_Phases})));
  args.insertOrAssign(WriteINLFileFilter::k_CellEulerAnglesArrayPath_Key, std::make_any<DataPath>(DataPath({constants::k_SmallIN100, constants::k_EbsdScanData, constants::k_EulerAngles})));
  args.insertOrAssign(WriteINLFileFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({constants::k_SmallIN100, constants::k_PhaseData, constants::k_CrystalStructures})));
  args.insertOrAssign(WriteINLFileFilter::k_MaterialNameArrayPath_Key, std::make_any<DataPath>(DataPath({constants::k_SmallIN100, constants::k_PhaseData, ::k_MaterialName})));
  args.insertOrAssign(WriteINLFileFilter::k_NumFeaturesArrayPath_Key, std::make_any<DataPath>(DataPath({constants::k_SmallIN100, constants::k_PhaseData, ::k_NumFeatures})));

  std::atomic_bool shouldCancel = false;
  IFilter::MessageHandler cancelOnFirstMessage{[&shouldCancel](const IFilter::Message&) { shouldCancel.store(true); }};
  auto executeResult = scope.executeFilter(filter, dataStructure, args, nullptr, cancelOnFirstMessage, shouldCancel);

  REQUIRE(shouldCancel.load());
  REQUIRE(executeResult.result.invalid());
  std::ifstream inputStream(outputPath, std::ios::binary);
  REQUIRE(inputStream.is_open());
  const std::string contents((std::istreambuf_iterator<char>(inputStream)), std::istreambuf_iterator<char>());
  REQUIRE(contents == sentinel);
}

TEST_CASE("OrientationAnalysis::WriteINLFileFilter: SIMPL Backwards Compatibility", "[OrientationAnalysis][WriteINLFileFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "WriteINLFileFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<WriteINLFileFilter>::uuid);
  CHECK(args.value<FileSystemPathParameter::ValueType>(WriteINLFileFilter::k_OutputFile_Key) == fs::path("/test/path/file.txt"));
  CHECK(args.value<DataPath>(WriteINLFileFilter::k_FeatureIdsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(WriteINLFileFilter::k_CellPhasesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(WriteINLFileFilter::k_CellEulerAnglesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(WriteINLFileFilter::k_CrystalStructuresArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(WriteINLFileFilter::k_MaterialNameArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(WriteINLFileFilter::k_NumFeaturesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(WriteINLFileFilter::k_ImageGeomPath_Key) == DataPath({"DataContainer"}));
}

TEST_CASE("OrientationAnalysis::WriteINLFileFilter: Rejects a DataArray or Attribute Matrix for Material Names", "[OrientationAnalysis][WriteINLFileFilter]")
{
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({1, 1, 1});
  REQUIRE(Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, "FeatureIds", {1}, {1}) != nullptr);
  REQUIRE(Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, "Phases", {1}, {1}) != nullptr);
  REQUIRE(Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Eulers", {1}, {3}) != nullptr);
  REQUIRE(UInt32ArrayType::CreateWithStore<UInt32DataStoreType>(dataStructure, "CrystalStructures", {2}, {1}) != nullptr);
  REQUIRE(Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, "NumFeatures", {2}, {1}) != nullptr);
  REQUIRE(AttributeMatrix::Create(dataStructure, "Ensemble Data", {2}) != nullptr);

  const WriteINLFileFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(WriteINLFileFilter::k_OutputFile_Key, fs::path(unit_test::k_BinaryTestOutputDir.view()) / "Rejected_Material_Names.inl");
  args.insertOrAssign(WriteINLFileFilter::k_ImageGeomPath_Key, DataPath({"Image"}));
  args.insertOrAssign(WriteINLFileFilter::k_FeatureIdsArrayPath_Key, DataPath({"FeatureIds"}));
  args.insertOrAssign(WriteINLFileFilter::k_CellPhasesArrayPath_Key, DataPath({"Phases"}));
  args.insertOrAssign(WriteINLFileFilter::k_CellEulerAnglesArrayPath_Key, DataPath({"Eulers"}));
  args.insertOrAssign(WriteINLFileFilter::k_CrystalStructuresArrayPath_Key, DataPath({"CrystalStructures"}));
  args.insertOrAssign(WriteINLFileFilter::k_NumFeaturesArrayPath_Key, DataPath({"NumFeatures"}));
  const bool selectAttributeMatrix = GENERATE(false, true);
  const DataPath rejectedPath({selectAttributeMatrix ? "Ensemble Data" : "NumFeatures"});
  CAPTURE(rejectedPath.toString());
  args.insertOrAssign(WriteINLFileFilter::k_MaterialNameArrayPath_Key, rejectedPath);
  const auto result = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  const auto& error = result.output_actions.errors().front();
  const auto expectedCode = selectAttributeMatrix ? filter_parameter::constants::k_ValidateTypeError : filter_parameter::constants::k_ValidateArrayTypeError;
  CHECK(error.code == expectedCode);
  CHECK(error.message.find("material_name_array_path") != std::string::npos);
}

TEST_CASE("OrientationAnalysis::WriteINLFileFilter: Ensemble tuple counts", "[OrientationAnalysis][WriteINLFileFilter][TupleCount]")
{
  using FilterType = WriteINLFileFilter;
  const auto [nameCount, structureCount, featureCount, valid] = GENERATE(table<usize, usize, usize, bool>({{2, 2, 2, true}, {1, 2, 2, false}, {3, 2, 2, false}, {2, 1, 2, false}, {2, 2, 1, false}}));
  CAPTURE(nameCount, structureCount, featureCount);
  DataStructure dataStructure;
  auto* gridPtr = ImageGeom::Create(dataStructure, "Grid");
  unit_test::SetGridDimensionsAndCellData(gridPtr, {1, 1, 1}, {1, 1, 1});
  unit_test::CreateTestDataArray<int32>(dataStructure, "FeatureIds", {1}, {1});
  unit_test::CreateTestDataArray<int32>(dataStructure, "Phases", {1}, {1});
  unit_test::CreateTestDataArray<float32>(dataStructure, "Eulers", {1}, {3});
  auto* namesPtr = AttributeMatrix::Create(dataStructure, "Names", {nameCount});
  REQUIRE(namesPtr != nullptr);
  REQUIRE(StringArray::CreateWithValues(dataStructure, "Materials", {nameCount}, std::vector<std::string>(nameCount, "Phase"), namesPtr->getId()) != nullptr);
  auto* structuresPtr = AttributeMatrix::Create(dataStructure, "Structures", {structureCount});
  REQUIRE(structuresPtr != nullptr);
  unit_test::CreateTestDataArray<uint32>(dataStructure, "CrystalStructures", {structureCount}, {1}, structuresPtr->getId());
  auto* featuresPtr = AttributeMatrix::Create(dataStructure, "Features", {featureCount});
  REQUIRE(featuresPtr != nullptr);
  unit_test::CreateTestDataArray<int32>(dataStructure, "NumFeatures", {featureCount}, {1}, featuresPtr->getId());

  FilterType filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(FilterType::k_ImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Grid"})));
  args.insertOrAssign(FilterType::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"FeatureIds"})));
  args.insertOrAssign(FilterType::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"Phases"})));
  args.insertOrAssign(FilterType::k_CellEulerAnglesArrayPath_Key, std::make_any<DataPath>(DataPath({"Eulers"})));
  args.insertOrAssign(FilterType::k_MaterialNameArrayPath_Key, std::make_any<DataPath>(DataPath({"Names", "Materials"})));
  args.insertOrAssign(FilterType::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"Structures", "CrystalStructures"})));
  args.insertOrAssign(FilterType::k_NumFeaturesArrayPath_Key, std::make_any<DataPath>(DataPath({"Features", "NumFeatures"})));
  args.insertOrAssign(FilterType::k_OutputFile_Key, std::make_any<fs::path>(fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ensemble-count.inl"));

  if(!valid)
  {
    const auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    const auto& error = result.output_actions.errors().front();
    CHECK(error.code == -78432);
    CHECK(error.message == fmt::format("**Material Names** 'Names/Materials' has {} tuples, **Crystal Structures** 'Structures/CrystalStructures' has {} tuples and **Number of Features** "
                                       "'Features/NumFeatures' has {} tuples. Select arrays with the same number of tuples.",
                                       nameCount, structureCount, featureCount));
  }
  else
  {
    const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
    CAPTURE(scenario);
    unit_test::AlgorithmTestScope scope(scenario);
    const auto result = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  }
}

TEST_CASE("OrientationAnalysis::WriteINLFileFilter: Geometry cell tuple counts", "[OrientationAnalysis][WriteINLFileFilter][TupleCount]")
{
  // Cases: all short, all long, all matching outside Cell Data, then each input short.
  const int testCase = GENERATE(0, 1, 2, 3, 4, 5);
  CAPTURE(testCase);
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "TupleGeometry");
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({2, 2, 2});
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, "Cell Data", {2, 2, 2}, imageGeomPtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  imageGeomPtr->setCellData(*cellDataPtr);

  WriteINLFileFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(WriteINLFileFilter::k_ImageGeomPath_Key, std::make_any<DataPath>(DataPath({"TupleGeometry"})));
  const usize countUnlessShort = testCase == 1 ? 12 : 8;
  const usize commonCount = testCase == 0 ? 4 : countUnlessShort;
  const usize count0 = testCase == 3 ? 4 : commonCount;
  auto* inputAM0Ptr = AttributeMatrix::Create(dataStructure, "Input0", {count0});
  REQUIRE(inputAM0Ptr != nullptr);
  REQUIRE(DataArray<int32>::CreateWithStore<DataStore<int32>>(dataStructure, "FeatureIds", {count0}, {1}, inputAM0Ptr->getId()) != nullptr);
  args.insertOrAssign(WriteINLFileFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Input0", "FeatureIds"})));
  const usize count1 = testCase == 4 ? 4 : commonCount;
  auto* inputAM1Ptr = AttributeMatrix::Create(dataStructure, "Input1", {count1});
  REQUIRE(inputAM1Ptr != nullptr);
  REQUIRE(DataArray<int32>::CreateWithStore<DataStore<int32>>(dataStructure, "Phases", {count1}, {1}, inputAM1Ptr->getId()) != nullptr);
  args.insertOrAssign(WriteINLFileFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"Input1", "Phases"})));
  const usize count2 = testCase == 5 ? 4 : commonCount;
  auto* inputAM2Ptr = AttributeMatrix::Create(dataStructure, "Input2", {count2});
  REQUIRE(inputAM2Ptr != nullptr);
  REQUIRE(DataArray<float32>::CreateWithStore<DataStore<float32>>(dataStructure, "EulerAngles", {count2}, {3}, inputAM2Ptr->getId()) != nullptr);
  args.insertOrAssign(WriteINLFileFilter::k_CellEulerAnglesArrayPath_Key, std::make_any<DataPath>(DataPath({"Input2", "EulerAngles"})));
  REQUIRE(UInt32ArrayType::CreateWithStore<DataStore<uint32>>(dataStructure, "CrystalStructures", {2}, {1}) != nullptr);
  args.insertOrAssign(WriteINLFileFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"CrystalStructures"})));
  REQUIRE(StringArray::CreateWithValues(dataStructure, "Materials", {2}, {"Unknown", "Phase1"}) != nullptr);
  REQUIRE(Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "NumFeatures", {2}, {1}) != nullptr);
  args.insertOrAssign(WriteINLFileFilter::k_MaterialNameArrayPath_Key, std::make_any<DataPath>(DataPath({"Materials"})));
  args.insertOrAssign(WriteINLFileFilter::k_NumFeaturesArrayPath_Key, std::make_any<DataPath>(DataPath({"NumFeatures"})));
  args.insertOrAssign(WriteINLFileFilter::k_OutputFile_Key, std::make_any<fs::path>(fs::path(unit_test::k_BinaryTestOutputDir.view()) / "tuple-count.inl"));

  const auto result = filter.preflight(dataStructure, args);
  if(testCase == 2)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    {
      const auto& errorRef = result.output_actions.errors()[0];
      CHECK(errorRef.code == -78431);
      const std::vector<DataPath> inputPaths = {DataPath({"Input0", "FeatureIds"}), DataPath({"Input1", "Phases"}), DataPath({"Input2", "EulerAngles"})};
      const usize inputIndex = testCase >= 3 ? static_cast<usize>(testCase - 3) : 0;
      CHECK(errorRef.message.find(inputPaths[inputIndex].toString()) != std::string::npos);
      CHECK(errorRef.message.find(testCase == 1 ? "12 tuples" : "4 tuples") != std::string::npos);
      CHECK(errorRef.message.find("8 cells") != std::string::npos);
      CHECK(errorRef.message.find("TupleGeometry") != std::string::npos);
    }
  }
}

TEST_CASE("OrientationAnalysis::WriteINLFileFilter: Cell Phase range", "[OrientationAnalysis][WriteINLFileFilter]")
{
  unit_test::LoadPlugins();

  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "INL_writer.tar.gz", "INL_writer");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/INL_writer/6_6_INL_writer.dream3d", unit_test::k_TestFilesDir)));

  const DataPath cellPhasesPath({constants::k_SmallIN100, constants::k_EbsdScanData, constants::k_Phases});
  const DataPath crystalStructuresPath({constants::k_SmallIN100, constants::k_PhaseData, constants::k_CrystalStructures});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(cellPhasesPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt32ArrayType>(crystalStructuresPath));
  // The first index past the Ensemble arrays.
  dataStructure.getDataRefAs<Int32ArrayType>(cellPhasesPath).getDataStoreRef()[1] = static_cast<int32>(dataStructure.getDataRefAs<UInt32ArrayType>(crystalStructuresPath).getNumberOfTuples());

  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "inl_writer_cell_phase_range.inl";
  std::error_code errorCode;
  fs::remove(outputPath, errorCode);

  WriteINLFileFilter filter;
  Arguments args;
  args.insertOrAssign(WriteINLFileFilter::k_OutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(outputPath));
  args.insertOrAssign(WriteINLFileFilter::k_ImageGeomPath_Key, std::make_any<DataPath>(DataPath({constants::k_SmallIN100})));
  args.insertOrAssign(WriteINLFileFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({constants::k_SmallIN100, constants::k_EbsdScanData, constants::k_FeatureIds})));
  args.insertOrAssign(WriteINLFileFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(cellPhasesPath));
  args.insertOrAssign(WriteINLFileFilter::k_CellEulerAnglesArrayPath_Key, std::make_any<DataPath>(DataPath({constants::k_SmallIN100, constants::k_EbsdScanData, constants::k_EulerAngles})));
  args.insertOrAssign(WriteINLFileFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(crystalStructuresPath));
  args.insertOrAssign(WriteINLFileFilter::k_MaterialNameArrayPath_Key, std::make_any<DataPath>(DataPath({constants::k_SmallIN100, constants::k_PhaseData, ::k_MaterialName})));
  args.insertOrAssign(WriteINLFileFilter::k_NumFeaturesArrayPath_Key, std::make_any<DataPath>(DataPath({constants::k_SmallIN100, constants::k_PhaseData, ::k_NumFeatures})));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE(executeResult.result.errors()[0].code == -5351);
  REQUIRE_FALSE(fs::exists(outputPath));
}

TEST_CASE("OrientationAnalysis::WriteINLFileFilter: Legacy conversion takes the geometry from its own array", "[OrientationAnalysis][WriteINLFileFilter][BackwardsCompatibility]")
{
  // Each legacy path names its own Data Container, so a geometry taken from the wrong path is visible.
  std::ifstream file(fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / "6_5" / "WriteINLFileFilter.json");
  REQUIRE(file.is_open());
  nlohmann::json json = nlohmann::json::parse(file)["0"];
  for(const auto& [key, value] : json.items())
  {
    if(value.is_object() && value.contains("Data Container Name"))
    {
      value["Data Container Name"] = key;
    }
  }
  const auto result = WriteINLFileFilter::FromSIMPLJson(json);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  CHECK(result.value().value<DataPath>(WriteINLFileFilter::k_ImageGeomPath_Key) == DataPath({"FeatureIdsArrayPath"}));
}
