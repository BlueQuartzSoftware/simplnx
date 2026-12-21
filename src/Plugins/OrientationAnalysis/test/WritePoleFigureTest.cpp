#include <catch2/catch.hpp>

#include "simplnx/Common/Numbers.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numeric>
namespace fs = std::filesystem;

#include "OrientationAnalysis/Filters/WritePoleFigureFilter.hpp"
#include "OrientationAnalysis/OrientationAnalysis_test_dirs.hpp"

using namespace nx::core;
using namespace nx::core::unit_test;

// EbsdLib tests pin renderer pixels and projection details.
// These tests cover the simplnx value-add: parameter mapping, mask filtering,
// output-array creation, and SIMPL JSON conversion.

// The mask fixture contains 502 orientations with 251 selected values.
// Masked and unmasked outputs must differ by more than the configured threshold.
// Identical outputs would prove that mask filtering did not reach the renderer.
TEST_CASE("OrientationAnalysis::WritePoleFigureFilter: Mask filter changes the rendered pole figure", "[OrientationAnalysis][WritePoleFigureFilter]")
{
  unit_test::LoadPlugins();

  // Keep the extracted fixture for the later HexConvention test.
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "Pole_Figure_Exemplars_v6.tar.gz", "Pole_Figure_Exemplars_v6");

  auto baseDataFilePath = fs::path(fmt::format("{}/Pole_Figure_Exemplars_v6/Pole_Figure_Exemplars_v6.dream3d", unit_test::k_TestFilesDir));

  const DataPath kEulers({"Imported Data", "Eulers"});
  const DataPath kPhases({"Imported Data", "Phases"});
  const DataPath kMask({"Imported Data", "Mask"});
  const DataPath kCrystalStructures({"EnsembleAttributeMatrix", "CrystalStructures"});
  const DataPath kMaterialNames({"EnsembleAttributeMatrix", "PhaseNames"});

  auto runWithMask = [&](bool useMask, const std::string& outGeomName) {
    DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);
    WritePoleFigureFilter filter;
    Arguments args;
    args.insertOrAssign(WritePoleFigureFilter::k_Title_Key, std::make_any<StringParameter::ValueType>("Mask Test"));
    args.insertOrAssign(WritePoleFigureFilter::k_LambertSize_Key, std::make_any<int32>(64));
    args.insertOrAssign(WritePoleFigureFilter::k_NumColors_Key, std::make_any<int32>(32));
    args.insertOrAssign(WritePoleFigureFilter::k_GenerationAlgorithm_Key, std::make_any<ChoicesParameter::ValueType>(0)); // Color
    args.insertOrAssign(WritePoleFigureFilter::k_ImageLayout_Key, std::make_any<ChoicesParameter::ValueType>(0));         // Horizontal
    args.insertOrAssign(WritePoleFigureFilter::k_OutputPath_Key, std::make_any<FileSystemPathParameter::ValueType>(fs::path(fmt::format("{}/MaskTestDir", unit_test::k_BinaryTestOutputDir))));
    args.insertOrAssign(WritePoleFigureFilter::k_ImagePrefix_Key, std::make_any<StringParameter::ValueType>("mask_test_"));
    args.insertOrAssign(WritePoleFigureFilter::k_ImageSize_Key, std::make_any<int32>(256));
    args.insertOrAssign(WritePoleFigureFilter::k_SaveAsImageGeometry_Key, std::make_any<bool>(true));
    args.insertOrAssign(WritePoleFigureFilter::k_WriteImageToDisk, std::make_any<bool>(false));
    args.insertOrAssign(WritePoleFigureFilter::k_UseMask_Key, std::make_any<bool>(useMask));
    args.insertOrAssign(WritePoleFigureFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(kMask));
    args.insertOrAssign(WritePoleFigureFilter::k_CellEulerAnglesArrayPath_Key, std::make_any<DataPath>(kEulers));
    args.insertOrAssign(WritePoleFigureFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(kPhases));
    args.insertOrAssign(WritePoleFigureFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(kCrystalStructures));
    args.insertOrAssign(WritePoleFigureFilter::k_MaterialNameArrayPath_Key, std::make_any<DataPath>(kMaterialNames));
    args.insertOrAssign(WritePoleFigureFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({outGeomName})));
    args.insertOrAssign(WritePoleFigureFilter::k_HexConvention_Key, std::make_any<ChoicesParameter::ValueType>(1)); // X||a*
    args.insertOrAssign(WritePoleFigureFilter::k_SaveIntensityDataArrays, std::make_any<bool>(false));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    // Snapshot the rendered RGB array so we can compare across two filter runs
    // that live in different DataStructures (lambda-local).
    const DataPath imgPath = DataPath({outGeomName, "Cell Data", "Phase_1"});
    const auto& store = dataStructure.getDataRefAs<UInt8ArrayType>(imgPath).getDataStoreRef();
    std::vector<uint8> snapshot(store.getSize());
    for(usize i = 0; i < store.getSize(); ++i)
    {
      snapshot[i] = store[i];
    }
    return snapshot;
  };

  const auto unmasked = runWithMask(false, "Unmasked PF");
  const auto masked = runWithMask(true, "Masked PF");

  REQUIRE(unmasked.size() == masked.size());
  REQUIRE(!unmasked.empty());

  usize diffBytes = 0;
  for(usize i = 0; i < unmasked.size(); ++i)
  {
    if(unmasked[i] != masked[i])
    {
      ++diffBytes;
    }
  }
  INFO(fmt::format("Bytes that differ between mask-off and mask-on: {} / {} ({:.2f}%)", diffBytes, unmasked.size(), 100.0 * static_cast<double>(diffBytes) / static_cast<double>(unmasked.size())));

  // The fixture masks roughly half of its orientations.
  // A one-percent byte difference is above the zero-difference failure case.
  REQUIRE(diffBytes > unmasked.size() / 100);
}

// HexConvention must reach both EbsdLib configuration objects.
// For hexagonal input, basal-plane families rotate 30 degrees between bases.
// Intensity and composite outputs must therefore differ.
TEST_CASE("OrientationAnalysis::WritePoleFigureFilter: HexConvention choice reaches algorithm", "[OrientationAnalysis][WritePoleFigureFilter]")
{
  unit_test::LoadPlugins();

  // Keep the extracted fixture for both HexConvention runs.
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "Pole_Figure_Exemplars_v6.tar.gz", "Pole_Figure_Exemplars_v6");

  auto baseDataFilePath = fs::path(fmt::format("{}/Pole_Figure_Exemplars_v6/Pole_Figure_Exemplars_v6.dream3d", unit_test::k_TestFilesDir));

  const DataPath kEulers({"Imported Data", "Eulers"});
  const DataPath kPhases({"Imported Data", "Phases"});
  const DataPath kCrystalStructures({"EnsembleAttributeMatrix", "CrystalStructures"});
  const DataPath kMaterialNames({"EnsembleAttributeMatrix", "PhaseNames"});

  // Capture both intensity and composite RGB outputs.
  // They use separate configuration objects and must both honor HexConvention.
  struct ConvSnapshot
  {
    std::vector<float64> intensity;
    std::vector<uint8> composite_rgb;
  };

  auto runWithConv = [&](ChoicesParameter::ValueType convIndex, const std::string& geomName, const std::string& intensityName) {
    DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);
    WritePoleFigureFilter filter;
    Arguments args;
    args.insertOrAssign(WritePoleFigureFilter::k_Title_Key, std::make_any<StringParameter::ValueType>("Conv Test"));
    args.insertOrAssign(WritePoleFigureFilter::k_LambertSize_Key, std::make_any<int32>(64));
    args.insertOrAssign(WritePoleFigureFilter::k_NumColors_Key, std::make_any<int32>(32));
    args.insertOrAssign(WritePoleFigureFilter::k_GenerationAlgorithm_Key, std::make_any<ChoicesParameter::ValueType>(0)); // Color
    args.insertOrAssign(WritePoleFigureFilter::k_ImageLayout_Key, std::make_any<ChoicesParameter::ValueType>(0));         // Horizontal
    args.insertOrAssign(WritePoleFigureFilter::k_OutputPath_Key, std::make_any<FileSystemPathParameter::ValueType>(fs::path(fmt::format("{}/HexConvDir", unit_test::k_BinaryTestOutputDir))));
    args.insertOrAssign(WritePoleFigureFilter::k_ImagePrefix_Key, std::make_any<StringParameter::ValueType>("conv_test_"));
    args.insertOrAssign(WritePoleFigureFilter::k_ImageSize_Key, std::make_any<int32>(256));
    args.insertOrAssign(WritePoleFigureFilter::k_SaveAsImageGeometry_Key, std::make_any<bool>(true));
    args.insertOrAssign(WritePoleFigureFilter::k_WriteImageToDisk, std::make_any<bool>(false));
    args.insertOrAssign(WritePoleFigureFilter::k_UseMask_Key, std::make_any<bool>(false));
    args.insertOrAssign(WritePoleFigureFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({geomName})));
    args.insertOrAssign(WritePoleFigureFilter::k_SaveIntensityDataArrays, std::make_any<bool>(true));
    args.insertOrAssign(WritePoleFigureFilter::k_IntensityGeometryPath, std::make_any<DataPath>(DataPath({intensityName})));
    args.insertOrAssign(WritePoleFigureFilter::k_NormalizeToMRD, std::make_any<bool>(true));
    args.insertOrAssign(WritePoleFigureFilter::k_CellEulerAnglesArrayPath_Key, std::make_any<DataPath>(kEulers));
    args.insertOrAssign(WritePoleFigureFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(kPhases));
    args.insertOrAssign(WritePoleFigureFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(kCrystalStructures));
    args.insertOrAssign(WritePoleFigureFilter::k_MaterialNameArrayPath_Key, std::make_any<DataPath>(kMaterialNames));
    args.insertOrAssign(WritePoleFigureFilter::k_HexConvention_Key, std::make_any<ChoicesParameter::ValueType>(convIndex));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(DataPath({geomName})));
    CHECK(dataStructure.getDataRefAs<ImageGeom>(DataPath({geomName})).getUnits() == IGeometry::LengthUnit::Unspecified);
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(DataPath({intensityName})));
    CHECK(dataStructure.getDataRefAs<ImageGeom>(DataPath({intensityName})).getUnits() == IGeometry::LengthUnit::Unspecified);

    ConvSnapshot snap;

    // Snapshot the second-family intensity array.
    // Basal-plane families rotate between X||a and X||a*, while the c-axis does not.
    const DataPath intensityPath = DataPath({intensityName, "Cell Data", "Phase_1_<011>"});
    const auto& intensityStore = dataStructure.getDataRefAs<Float64ArrayType>(intensityPath).getDataStoreRef();
    snap.intensity.resize(intensityStore.getSize());
    for(usize i = 0; i < intensityStore.getSize(); ++i)
    {
      snap.intensity[i] = intensityStore[i];
    }

    // Snapshot the composite RGB array that becomes the PNG and downstream geometry.
    // This second snapshot verifies the composite configuration path separately.
    const DataPath compositePath = DataPath({geomName, "Cell Data", "Phase_1"});
    const auto& compositeStore = dataStructure.getDataRefAs<UInt8ArrayType>(compositePath).getDataStoreRef();
    snap.composite_rgb.resize(compositeStore.getSize());
    for(usize i = 0; i < compositeStore.getSize(); ++i)
    {
      snap.composite_rgb[i] = compositeStore[i];
    }

    return snap;
  };

  const auto xa = runWithConv(0, "ConvTest_XA", "ConvIntensity_XA");
  const auto xastar = runWithConv(1, "ConvTest_XAStar", "ConvIntensity_XAStar");

  // ---- Assertion 1 -- intensity array honors hexConvention ----
  REQUIRE(xa.intensity.size() == xastar.intensity.size());
  REQUIRE(!xa.intensity.empty());

  usize diffPixels = 0;
  for(usize i = 0; i < xa.intensity.size(); ++i)
  {
    if(std::abs(xa.intensity[i] - xastar.intensity[i]) > 1.0e-9)
    {
      ++diffPixels;
    }
  }
  INFO(fmt::format("Intensity pixels that differ between X||a and X||a* (<10-10> family): {} / {}", diffPixels, xa.intensity.size()));

  // Hexagonal basal-plane intensity must differ between conventions.
  // Require more than one percent differing pixels.
  REQUIRE(diffPixels > xa.intensity.size() / 100);

  // The composite RGB output uses the same convention.
  // Its basal-plane figures rotate, so require more than one percent differing bytes.
  REQUIRE(xa.composite_rgb.size() == xastar.composite_rgb.size());
  REQUIRE(!xa.composite_rgb.empty());

  usize diffBytes = 0;
  for(usize i = 0; i < xa.composite_rgb.size(); ++i)
  {
    if(xa.composite_rgb[i] != xastar.composite_rgb[i])
    {
      ++diffBytes;
    }
  }
  INFO(fmt::format("Composite RGB bytes that differ between X||a and X||a*: {} / {} ({:.2f}%)", diffBytes, xa.composite_rgb.size(),
                   100.0 * static_cast<double>(diffBytes) / static_cast<double>(xa.composite_rgb.size())));

  REQUIRE(diffBytes > xa.composite_rgb.size() / 100);
}

// Discrete mode must reach the renderer and differ from color mode.
// Marker radii of 1 and 10 pixels must also produce different composites.
TEST_CASE("OrientationAnalysis::WritePoleFigureFilter: Discrete mode and marker radius reach algorithm", "[OrientationAnalysis][WritePoleFigureFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "Pole_Figure_Exemplars_v6.tar.gz", "Pole_Figure_Exemplars_v6");

  auto baseDataFilePath = fs::path(fmt::format("{}/Pole_Figure_Exemplars_v6/Pole_Figure_Exemplars_v6.dream3d", unit_test::k_TestFilesDir));

  const DataPath kEulers({"Imported Data", "Eulers"});
  const DataPath kPhases({"Imported Data", "Phases"});
  const DataPath kCrystalStructures({"EnsembleAttributeMatrix", "CrystalStructures"});
  const DataPath kMaterialNames({"EnsembleAttributeMatrix", "PhaseNames"});

  auto runPoleFigure = [&](ChoicesParameter::ValueType generationAlgorithm, int32 markerRadius, const std::string& geomName) {
    DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);
    WritePoleFigureFilter filter;
    Arguments args;
    args.insertOrAssign(WritePoleFigureFilter::k_Title_Key, std::make_any<StringParameter::ValueType>("Discrete Test"));
    args.insertOrAssign(WritePoleFigureFilter::k_LambertSize_Key, std::make_any<int32>(64));
    args.insertOrAssign(WritePoleFigureFilter::k_NumColors_Key, std::make_any<int32>(32));
    args.insertOrAssign(WritePoleFigureFilter::k_GenerationAlgorithm_Key, std::make_any<ChoicesParameter::ValueType>(generationAlgorithm));
    args.insertOrAssign(WritePoleFigureFilter::k_DiscreteMarkerRadius_Key, std::make_any<int32>(markerRadius));
    args.insertOrAssign(WritePoleFigureFilter::k_ImageLayout_Key, std::make_any<ChoicesParameter::ValueType>(0)); // Horizontal
    args.insertOrAssign(WritePoleFigureFilter::k_OutputPath_Key, std::make_any<FileSystemPathParameter::ValueType>(fs::path(fmt::format("{}/DiscreteTestDir", unit_test::k_BinaryTestOutputDir))));
    args.insertOrAssign(WritePoleFigureFilter::k_ImagePrefix_Key, std::make_any<StringParameter::ValueType>("discrete_test_"));
    args.insertOrAssign(WritePoleFigureFilter::k_ImageSize_Key, std::make_any<int32>(256));
    args.insertOrAssign(WritePoleFigureFilter::k_SaveAsImageGeometry_Key, std::make_any<bool>(true));
    args.insertOrAssign(WritePoleFigureFilter::k_WriteImageToDisk, std::make_any<bool>(false));
    args.insertOrAssign(WritePoleFigureFilter::k_UseMask_Key, std::make_any<bool>(false));
    args.insertOrAssign(WritePoleFigureFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({geomName})));
    args.insertOrAssign(WritePoleFigureFilter::k_SaveIntensityDataArrays, std::make_any<bool>(false));
    args.insertOrAssign(WritePoleFigureFilter::k_CellEulerAnglesArrayPath_Key, std::make_any<DataPath>(kEulers));
    args.insertOrAssign(WritePoleFigureFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(kPhases));
    args.insertOrAssign(WritePoleFigureFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(kCrystalStructures));
    args.insertOrAssign(WritePoleFigureFilter::k_MaterialNameArrayPath_Key, std::make_any<DataPath>(kMaterialNames));
    args.insertOrAssign(WritePoleFigureFilter::k_HexConvention_Key, std::make_any<ChoicesParameter::ValueType>(0)); // X||a

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    const DataPath compositePath = DataPath({geomName, "Cell Data", "Phase_1"});
    const auto& compositeStore = dataStructure.getDataRefAs<UInt8ArrayType>(compositePath).getDataStoreRef();
    std::vector<uint8> snapshot(compositeStore.getSize());
    for(usize i = 0; i < compositeStore.getSize(); ++i)
    {
      snapshot[i] = compositeStore[i];
    }
    return snapshot;
  };

  auto countDiffBytes = [](const std::vector<uint8>& a, const std::vector<uint8>& b) {
    REQUIRE(a.size() == b.size());
    REQUIRE(!a.empty());
    usize diffBytes = 0;
    for(usize i = 0; i < a.size(); ++i)
    {
      if(a[i] != b[i])
      {
        ++diffBytes;
      }
    }
    return diffBytes;
  };

  const auto discreteSmall = runPoleFigure(1, 1, "Discrete_R1");
  const auto discreteLarge = runPoleFigure(1, 10, "Discrete_R10");
  const auto color = runPoleFigure(0, 3, "Color_PF");

  // Marker radius must reach the renderer: 1 px vs 10 px markers change the image.
  const usize radiusDiff = countDiffBytes(discreteSmall, discreteLarge);
  INFO(fmt::format("Bytes that differ between 1 px and 10 px markers: {} / {}", radiusDiff, discreteSmall.size()));
  REQUIRE(radiusDiff > discreteSmall.size() / 100);

  // Generation algorithm must reach the renderer: discrete and color composites differ.
  const usize modeDiff = countDiffBytes(discreteSmall, color);
  INFO(fmt::format("Bytes that differ between Discrete and Color modes: {} / {}", modeDiff, discreteSmall.size()));
  REQUIRE(modeDiff > discreteSmall.size() / 100);
}

TEST_CASE("OrientationAnalysis::WritePoleFigureFilter: real HDF5 65536-block discrete-count oracle", "[OrientationAnalysis][WritePoleFigureFilter][.OocStoreContract]")
{
  unit_test::LoadPlugins();
  REQUIRE(Application::Instance()->getIOManager("HDF5-OOC") != nullptr);
  const PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);
  constexpr usize k_BlockTuples = 65536;
  DataStructure dataStructure;
  const DataPath eulerPath({"Eulers"});
  const DataPath phasePath({"Phases"});
  const DataPath maskPath({"Mask"});
  const DataPath crystalPath({"CrystalStructures"});
  const DataPath namesPath({"Materials"});
  auto eulerStore = data_store_utilities::CreateDataStore<float32>(dataStructure, eulerPath, {k_BlockTuples + 1}, {3});
  auto phaseStore = data_store_utilities::CreateDataStore<int32>(dataStructure, phasePath, {k_BlockTuples + 1}, {1});
  auto maskStore = data_store_utilities::CreateDataStore<uint8>(dataStructure, maskPath, {k_BlockTuples + 1}, {1});
  auto crystalStore = data_store_utilities::CreateDataStore<uint32>(dataStructure, crystalPath, {2}, {1});
  auto* eulersPtr = Float32ArrayType::Create(dataStructure, "Eulers", eulerStore);
  auto* phasesPtr = Int32ArrayType::Create(dataStructure, "Phases", phaseStore);
  auto* maskPtr = UInt8ArrayType::Create(dataStructure, "Mask", maskStore);
  auto* crystalsPtr = UInt32ArrayType::Create(dataStructure, "CrystalStructures", crystalStore);
  REQUIRE(eulersPtr != nullptr);
  REQUIRE(phasesPtr != nullptr);
  REQUIRE(maskPtr != nullptr);
  REQUIRE(crystalsPtr != nullptr);
  REQUIRE(StringArray::CreateWithValues(dataStructure, "Materials", {2}, std::vector<std::string>{"Invalid", "Cubic"}) != nullptr);
  eulersPtr->fill(0);
  phasesPtr->fill(0);
  maskPtr->fill(0);
  (*phasesPtr)[1] = 1; // A masked-out orientation must not contribute a pole.
  (*phasesPtr)[k_BlockTuples - 1] = 1;
  (*phasesPtr)[k_BlockTuples] = 1;
  (*maskPtr)[k_BlockTuples - 1] = 1;
  (*maskPtr)[k_BlockTuples] = 1;
  (*eulersPtr)[k_BlockTuples * 3] = numbers::k_PiV<float32> / 4.0F;
  (*crystalsPtr)[0] = 999;
  (*crystalsPtr)[1] = 1;
  REQUIRE(eulerStore->getDataFormat() == "HDF5-OOC");
  REQUIRE(phaseStore->getDataFormat() == "HDF5-OOC");
  REQUIRE(maskStore->getDataFormat() == "HDF5-OOC");
  WritePoleFigureFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(WritePoleFigureFilter::k_ImageSize_Key, std::make_any<int32>(128));
  args.insertOrAssign(WritePoleFigureFilter::k_GenerationAlgorithm_Key, std::make_any<ChoicesParameter::ValueType>(1));
  args.insertOrAssign(WritePoleFigureFilter::k_SaveAsImageGeometry_Key, std::make_any<bool>(false));
  args.insertOrAssign(WritePoleFigureFilter::k_WriteImageToDisk, std::make_any<bool>(false));
  args.insertOrAssign(WritePoleFigureFilter::k_SaveIntensityDataArrays, std::make_any<bool>(true));
  args.insertOrAssign(WritePoleFigureFilter::k_NormalizeToMRD, std::make_any<bool>(false));
  args.insertOrAssign(WritePoleFigureFilter::k_IntensityGeometryPath, std::make_any<DataPath>(DataPath({"Counts"})));
  args.insertOrAssign(WritePoleFigureFilter::k_IntensityPlot1Name, std::make_any<std::string>("001"));
  args.insertOrAssign(WritePoleFigureFilter::k_IntensityPlot2Name, std::make_any<std::string>("011"));
  args.insertOrAssign(WritePoleFigureFilter::k_IntensityPlot3Name, std::make_any<std::string>("111"));
  args.insertOrAssign(WritePoleFigureFilter::k_UseMask_Key, std::make_any<bool>(true));
  args.insertOrAssign(WritePoleFigureFilter::k_CellEulerAnglesArrayPath_Key, std::make_any<DataPath>(eulerPath));
  args.insertOrAssign(WritePoleFigureFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(phasePath));
  args.insertOrAssign(WritePoleFigureFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(maskPath));
  args.insertOrAssign(WritePoleFigureFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(crystalPath));
  args.insertOrAssign(WritePoleFigureFilter::k_MaterialNameArrayPath_Key, std::make_any<DataPath>(namesPath));
  auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const std::array<std::string, 3> families = {"001", "011", "111"};
  const std::array<float64, 3> expectedSums = {12.0, 24.0, 16.0};
  for(usize familyIdx = 0; familyIdx < families.size(); familyIdx++)
  {
    const DataPath outputPath({"Counts", "Cell Data", "Phase_1_" + families[familyIdx]});
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float64ArrayType>(outputPath));
    const auto& output = dataStructure.getDataRefAs<Float64ArrayType>(outputPath);
    REQUIRE(output.getDataStoreRef().getDataFormat() == "HDF5-OOC");
    std::vector<float64> values(128ULL * 128);
    auto readResult = output.getDataStoreRef().copyIntoBuffer(0, nonstd::span<float64>(values.data(), values.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(readResult);
    REQUIRE(std::accumulate(values.begin(), values.end(), 0.0) == expectedSums[familyIdx]);
    if(familyIdx == 0)
    {
      // Two cubic <001> families give four poles at the center. Identity gives
      // four cardinal equatorial poles; the 45-degree tail gives four diagonals.
      // The stored image reverses row order, so the center is at (64,63).
      std::vector<float64> expected(128ULL * 128, 0.0);
      expected[63 * 128 + 64] = 4.0;
      for(usize index : {63 * 128 + 1, 63 * 128 + 127, 64, 126 * 128 + 64, 19 * 128 + 20, 19 * 128 + 108, 107 * 128 + 20, 107 * 128 + 108})
      {
        expected[index] = 1.0;
      }
      REQUIRE(values == expected);
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

namespace
{
// Two populated phases exercise preflight-created arrays and runtime-created arrays with the same structural oracle.
void CheckTwoPhaseIntensityTupleShapes(DataStorageMode storageMode)
{
  const auto app = Application::GetOrCreateInstance();
  const bool isOutOfCore = storageMode == DataStorageMode::ForceOutOfCore;
  if(isOutOfCore)
  {
    REQUIRE(app->getIOManager("HDF5-OOC") != nullptr);
  }
  const PreferencesSentinel preferencesSentinel(storageMode, 1);
  constexpr usize k_ImageSize = 128; // The Image Size parameter rejects values below 128.
  DataStructure dataStructure;
  const DataPath eulerPath({"Eulers"});
  const DataPath phasePath({"Phases"});
  const DataPath crystalPath({"CrystalStructures"});
  const DataPath namesPath({"Materials"});
  const DataPath intensityPath({"Counts"});
  const DataPath cellDataPath = intensityPath.createChildPath("Cell Data");

  auto eulerStore = data_store_utilities::CreateDataStore<float32>(dataStructure, eulerPath, {2}, {3});
  auto phaseStore = data_store_utilities::CreateDataStore<int32>(dataStructure, phasePath, {2}, {1});
  auto crystalStore = data_store_utilities::CreateDataStore<uint32>(dataStructure, crystalPath, {3}, {1});
  REQUIRE(eulerStore != nullptr);
  REQUIRE(phaseStore != nullptr);
  REQUIRE(crystalStore != nullptr);
  auto* eulersPtr = Float32ArrayType::Create(dataStructure, "Eulers", eulerStore);
  auto* phasesPtr = Int32ArrayType::Create(dataStructure, "Phases", phaseStore);
  auto* crystalsPtr = UInt32ArrayType::Create(dataStructure, "CrystalStructures", crystalStore);
  REQUIRE(eulersPtr != nullptr);
  REQUIRE(phasesPtr != nullptr);
  REQUIRE(crystalsPtr != nullptr);
  REQUIRE(StringArray::CreateWithValues(dataStructure, "Materials", {3}, std::vector<std::string>{"Invalid", "Cubic One", "Cubic Two"}) != nullptr);
  eulersPtr->fill(0.0F); // Each cubic phase contains one identity orientation.
  (*phasesPtr)[0] = 1;
  (*phasesPtr)[1] = 2;
  (*crystalsPtr)[0] = 999;
  (*crystalsPtr)[1] = 1; // Cubic_High.
  (*crystalsPtr)[2] = 1;
  const auto expectedStoreType = isOutOfCore ? IDataStore::StoreType::OutOfCore : IDataStore::StoreType::InMemory;
  REQUIRE(eulerStore->getStoreType() == expectedStoreType);
  REQUIRE(phaseStore->getStoreType() == expectedStoreType);
  REQUIRE(crystalStore->getStoreType() == expectedStoreType);
  if(isOutOfCore)
  {
    REQUIRE(eulerStore->getDataFormat() == "HDF5-OOC");
    REQUIRE(phaseStore->getDataFormat() == "HDF5-OOC");
    REQUIRE(crystalStore->getDataFormat() == "HDF5-OOC");
  }

  WritePoleFigureFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(WritePoleFigureFilter::k_ImageSize_Key, std::make_any<int32>(static_cast<int32>(k_ImageSize)));
  args.insertOrAssign(WritePoleFigureFilter::k_LambertSize_Key, std::make_any<int32>(64));
  args.insertOrAssign(WritePoleFigureFilter::k_GenerationAlgorithm_Key, std::make_any<ChoicesParameter::ValueType>(1)); // Discrete counts.
  args.insertOrAssign(WritePoleFigureFilter::k_SaveAsImageGeometry_Key, std::make_any<bool>(false));
  args.insertOrAssign(WritePoleFigureFilter::k_WriteImageToDisk, std::make_any<bool>(false));
  args.insertOrAssign(WritePoleFigureFilter::k_SaveIntensityDataArrays, std::make_any<bool>(true));
  args.insertOrAssign(WritePoleFigureFilter::k_NormalizeToMRD, std::make_any<bool>(false));
  args.insertOrAssign(WritePoleFigureFilter::k_IntensityGeometryPath, std::make_any<DataPath>(intensityPath));
  args.insertOrAssign(WritePoleFigureFilter::k_IntensityPlot1Name, std::make_any<std::string>("001"));
  args.insertOrAssign(WritePoleFigureFilter::k_IntensityPlot2Name, std::make_any<std::string>("011"));
  args.insertOrAssign(WritePoleFigureFilter::k_IntensityPlot3Name, std::make_any<std::string>("111"));
  args.insertOrAssign(WritePoleFigureFilter::k_UseMask_Key, std::make_any<bool>(false));
  args.insertOrAssign(WritePoleFigureFilter::k_CellEulerAnglesArrayPath_Key, std::make_any<DataPath>(eulerPath));
  args.insertOrAssign(WritePoleFigureFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(phasePath));
  args.insertOrAssign(WritePoleFigureFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(crystalPath));
  args.insertOrAssign(WritePoleFigureFilter::k_MaterialNameArrayPath_Key, std::make_any<DataPath>(namesPath));

  const bool populated = GENERATE(false, true);
  CAPTURE(populated);
  if(!populated)
  {
    phasesPtr->fill(0);
  }
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto metadataPath = intensityPath.createChildPath("MetaData");
  DataStructure preview(dataStructure);
  const auto applied = preflightResult.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  CHECK_FALSE(unit_test::GetRequiredData<StringArray>(preview, metadataPath).getNumberOfTuples().has_value());
  CHECK(unit_test::GetRequiredData<AttributeMatrix>(preview, cellDataPath).getShape().copyDimensions() == ShapeType{1, k_ImageSize, k_ImageSize});
  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto& metadata = unit_test::GetRequiredData<StringArray>(dataStructure, metadataPath);
  REQUIRE(RequireTupleCount(metadata.getNumberOfTuples()) == (populated ? 3 : 0));
  if(!populated)
  {
    unit_test::CheckArraysInheritTupleDims(dataStructure);
    return;
  }
  CHECK(metadata[1].find("Cubic One") != std::string::npos);
  CHECK(metadata[2].find("Cubic Two") != std::string::npos);
  const AttributeMatrix* cellDataPtr = nullptr;
  REQUIRE_NOTHROW(cellDataPtr = &dataStructure.getDataRefAs<AttributeMatrix>(cellDataPath));
  const ShapeType expectedShape = {1, k_ImageSize, k_ImageSize};
  const ShapeType expectedComponentShape = {1};
  REQUIRE(cellDataPtr->getShape().requireDimensions() == expectedShape);
  const std::array<std::string, 3> families = {"001", "011", "111"};
  for(int32 phase : {1, 2})
  {
    for(const auto& family : families)
    {
      const DataPath arrayPath = cellDataPath.createChildPath("Phase_" + std::to_string(phase) + "_" + family);
      CAPTURE(arrayPath.toString());
      const Float64ArrayType* arrayPtr = nullptr;
      REQUIRE_NOTHROW(arrayPtr = &dataStructure.getDataRefAs<Float64ArrayType>(arrayPath));
      REQUIRE(arrayPtr->getDataStoreRef().getStoreType() == expectedStoreType);
      if(isOutOfCore)
      {
        REQUIRE(arrayPtr->getDataStoreRef().getDataFormat() == "HDF5-OOC");
      }
      CHECK(RequireTupleCount(arrayPtr->getNumberOfTuples()) == k_ImageSize * k_ImageSize);
      CHECK(arrayPtr->getTupleShape().copyDimensions() == cellDataPtr->getShape().requireDimensions());
      CHECK(arrayPtr->getComponentShape() == expectedComponentShape);
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
  std::cout << fmt::format("Pole figure two-phase tuple shape fixture store={} inputs=3 outputs=6 shape={{1,{},{}}}\n", isOutOfCore ? "HDF5-OOC" : "in-memory", k_ImageSize, k_ImageSize);
}
} // namespace

TEST_CASE("OrientationAnalysis::WritePoleFigureFilter: two populated phases preserve count array tuple shape", "[OrientationAnalysis][WritePoleFigureFilter][TupleShapeRegression]")
{
  CheckTwoPhaseIntensityTupleShapes(DataStorageMode::ForceInCore);
}

TEST_CASE("OrientationAnalysis::WritePoleFigureFilter: real HDF5 two populated phases preserve count array tuple shape", "[OrientationAnalysis][WritePoleFigureFilter][.OocStoreContract]")
{
  CheckTwoPhaseIntensityTupleShapes(DataStorageMode::ForceOutOfCore);
}

TEST_CASE("OrientationAnalysis::WritePoleFigureFilter: composite dimensions use the measured X width", "[OrientationAnalysis][WritePoleFigureFilter]")
{
  const unit_test::TestFileSentinel sentinel(unit_test::k_TestFilesDir, "Pole_Figure_Exemplars_v6.tar.gz", "Pole_Figure_Exemplars_v6");
  auto dataStructure = unit_test::LoadDataStructure(fs::path(unit_test::k_TestFilesDir.view()) / "Pole_Figure_Exemplars_v6/Pole_Figure_Exemplars_v6.dream3d");
  const WritePoleFigureFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(WritePoleFigureFilter::k_CellEulerAnglesArrayPath_Key, std::make_any<DataPath>(DataPath({"Imported Data", "Eulers"})));
  args.insertOrAssign(WritePoleFigureFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"Imported Data", "Phases"})));
  args.insertOrAssign(WritePoleFigureFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"EnsembleAttributeMatrix", "CrystalStructures"})));
  args.insertOrAssign(WritePoleFigureFilter::k_MaterialNameArrayPath_Key, std::make_any<DataPath>(DataPath({"EnsembleAttributeMatrix", "PhaseNames"})));
  args.insertOrAssign(WritePoleFigureFilter::k_UseMask_Key, std::make_any<bool>(false));
  args.insertOrAssign(WritePoleFigureFilter::k_WriteImageToDisk, std::make_any<bool>(false));
  args.insertOrAssign(WritePoleFigureFilter::k_GenerationAlgorithm_Key, std::make_any<ChoicesParameter::ValueType>(0));
  args.insertOrAssign(WritePoleFigureFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Layout Pole Figures"})));
  args.insertOrAssign(WritePoleFigureFilter::k_IntensityGeometryPath, std::make_any<DataPath>(DataPath({"Layout Counts"})));
  args.insertOrAssign(WritePoleFigureFilter::k_ImageSize_Key, std::make_any<int32>(128));
  args.insertOrAssign(WritePoleFigureFilter::k_ImageLayout_Key, std::make_any<ChoicesParameter::ValueType>(0));
  args.insertOrAssign(WritePoleFigureFilter::k_SaveAsImageGeometry_Key, std::make_any<bool>(true));
  args.insertOrAssign(WritePoleFigureFilter::k_SaveIntensityDataArrays, std::make_any<bool>(false));

  // Independent font-table oracle: embedded LatoBold.hpp, cmap 'X' -> X,
  // hmtx advance 1358, head units_per_em 2000 (read with fontTools.ttLib).
  // At Image Size 128: font = 8, margin = 4, X width = 1358 * 8 / 2000 = 5.432.
  // Each panel is margin + image + margin + X width + margin = 145.432 wide, truncated to 145 before the
  // four Horizontal panels are placed: width = 4 * 145 = 580.
  // Height = (4 + 8) + (4 + 8 + 128 + 16 + 8) = 176.
  const SizeVec3Type expectedDims{580, 176, 1};
  auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  auto preview = dataStructure;
  auto applied = preflight.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const DataPath geometryPath({"Layout Pole Figures"});
  REQUIRE_NOTHROW(preview.getDataRefAs<ImageGeom>(geometryPath));
  // Preflight sizes the page with the renderer's layout, so it reports the size that execute renders.
  REQUIRE(preview.getDataRefAs<ImageGeom>(geometryPath).getDimensions() == expectedDims);
  auto executed = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executed.result);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(geometryPath));
  REQUIRE(dataStructure.getDataRefAs<ImageGeom>(geometryPath).getDimensions() == expectedDims);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::WritePoleFigureFilter: supported sampling dimensions", "[OrientationAnalysis][WritePoleFigureFilter]")
{
  const unit_test::TestFileSentinel sentinel(unit_test::k_TestFilesDir, "Pole_Figure_Exemplars_v6.tar.gz", "Pole_Figure_Exemplars_v6");
  auto dataStructure = unit_test::LoadDataStructure(fs::path(unit_test::k_TestFilesDir.view()) / "Pole_Figure_Exemplars_v6/Pole_Figure_Exemplars_v6.dream3d");
  WritePoleFigureFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(WritePoleFigureFilter::k_CellEulerAnglesArrayPath_Key, std::make_any<DataPath>(DataPath({"Imported Data", "Eulers"})));
  args.insertOrAssign(WritePoleFigureFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"Imported Data", "Phases"})));
  args.insertOrAssign(WritePoleFigureFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"EnsembleAttributeMatrix", "CrystalStructures"})));
  args.insertOrAssign(WritePoleFigureFilter::k_MaterialNameArrayPath_Key, std::make_any<DataPath>(DataPath({"EnsembleAttributeMatrix", "PhaseNames"})));
  args.insertOrAssign(WritePoleFigureFilter::k_UseMask_Key, std::make_any<bool>(false));
  args.insertOrAssign(WritePoleFigureFilter::k_WriteImageToDisk, std::make_any<bool>(false));
  args.insertOrAssign(WritePoleFigureFilter::k_GenerationAlgorithm_Key, std::make_any<ChoicesParameter::ValueType>(0));
  args.insertOrAssign(WritePoleFigureFilter::k_ImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Sampling Pole Figures"})));
  args.insertOrAssign(WritePoleFigureFilter::k_IntensityGeometryPath, std::make_any<DataPath>(DataPath({"Sampling Counts"})));
  struct Boundary
  {
    std::string key;
    int32 minimum;
    int32 maximum;
  };
  const std::array<Boundary, 3> boundaries = {{{.key = WritePoleFigureFilter::k_ImageSize_Key, .minimum = 128, .maximum = 8000},
                                               {.key = WritePoleFigureFilter::k_LambertSize_Key, .minimum = 16, .maximum = 1024},
                                               {.key = WritePoleFigureFilter::k_NumColors_Key, .minimum = 4, .maximum = 256}}};
  for(const auto& boundary : boundaries)
  {
    for(const int32 value : {boundary.minimum - 1, boundary.minimum, boundary.maximum, boundary.maximum + 1})
    {
      DYNAMIC_SECTION(boundary.key << " = " << value)
      {
        args.insertOrAssign(boundary.key, std::make_any<int32>(value));
        auto result = filter.preflight(dataStructure, args);
        if(value < boundary.minimum || value > boundary.maximum)
        {
          SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
          REQUIRE(result.output_actions.errors().size() == 1);
          REQUIRE(result.output_actions.errors()[0].code == (value < boundary.minimum ? k_NumberBelowLowerBound : k_NumberAboveUpperBound));
        }
        else
        {
          SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
        }
      }
    }
    if(boundary.key != WritePoleFigureFilter::k_ImageSize_Key)
    {
      for(const int32 value : {boundary.minimum - 1, boundary.maximum + 1})
      {
        DYNAMIC_SECTION("Discrete ignores " << boundary.key << " = " << value)
        {
          args.insertOrAssign(WritePoleFigureFilter::k_GenerationAlgorithm_Key, std::make_any<ChoicesParameter::ValueType>(1));
          args.insertOrAssign(boundary.key, std::make_any<int32>(value));
          auto result = filter.preflight(dataStructure, args);
          SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
        }
      }
    }
  }
  for(const int32 value : {127, 128, 8000, 8001})
  {
    DYNAMIC_SECTION("Discrete Image Size = " << value)
    {
      args.insertOrAssign(WritePoleFigureFilter::k_GenerationAlgorithm_Key, std::make_any<ChoicesParameter::ValueType>(1));
      args.insertOrAssign(WritePoleFigureFilter::k_ImageSize_Key, std::make_any<int32>(value));
      auto result = filter.preflight(dataStructure, args);
      if(value == 127 || value == 8001)
      {
        SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
        REQUIRE(result.output_actions.errors().size() == 1);
        REQUIRE(result.output_actions.errors()[0].code == (value == 127 ? k_NumberBelowLowerBound : k_NumberAboveUpperBound));
      }
      else
      {
        SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
      }
    }
  }
  SECTION("Color Intensity reports all unsupported sampling dimensions")
  {
    args.insertOrAssign(WritePoleFigureFilter::k_ImageSize_Key, std::make_any<int32>(127));
    args.insertOrAssign(WritePoleFigureFilter::k_LambertSize_Key, std::make_any<int32>(15));
    args.insertOrAssign(WritePoleFigureFilter::k_NumColors_Key, std::make_any<int32>(3));
    auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 3);
    for(const Error& error : result.output_actions.errors())
    {
      REQUIRE(error.code == k_NumberBelowLowerBound);
    }
  }
  SECTION("Color Intensity accepts all maximum dimensions")
  {
    args.insertOrAssign(WritePoleFigureFilter::k_ImageSize_Key, std::make_any<int32>(8000));
    args.insertOrAssign(WritePoleFigureFilter::k_LambertSize_Key, std::make_any<int32>(1024));
    args.insertOrAssign(WritePoleFigureFilter::k_NumColors_Key, std::make_any<int32>(256));
    auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  SECTION("Image Size 1 is unsupported")
  {
    args.insertOrAssign(WritePoleFigureFilter::k_ImageSize_Key, std::make_any<int32>(1));
    auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors()[0].code == k_NumberBelowLowerBound);
  }
  for(const int32 radius : {0, 1})
  {
    DYNAMIC_SECTION("Discrete Marker Radius = " << radius)
    {
      args.insertOrAssign(WritePoleFigureFilter::k_GenerationAlgorithm_Key, std::make_any<ChoicesParameter::ValueType>(1));
      args.insertOrAssign(WritePoleFigureFilter::k_DiscreteMarkerRadius_Key, std::make_any<int32>(radius));
      auto result = filter.preflight(dataStructure, args);
      if(radius < 1)
      {
        SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
        REQUIRE(result.output_actions.errors().size() == 1);
        REQUIRE(result.output_actions.errors()[0].code == k_NumberBelowLowerBound);
      }
      else
      {
        SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
      }
    }
  }
  SECTION("Color Intensity ignores Discrete Marker Radius")
  {
    args.insertOrAssign(WritePoleFigureFilter::k_DiscreteMarkerRadius_Key, std::make_any<int32>(0));
    auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  SECTION("Color Intensity executes at all minimum dimensions")
  {
    args.insertOrAssign(WritePoleFigureFilter::k_ImageSize_Key, std::make_any<int32>(128));
    args.insertOrAssign(WritePoleFigureFilter::k_LambertSize_Key, std::make_any<int32>(16));
    args.insertOrAssign(WritePoleFigureFilter::k_NumColors_Key, std::make_any<int32>(4));
    auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    const DataPath countsPath({"Sampling Counts", "Cell Data", "Phase_1_<001>"});
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float64ArrayType>(countsPath));
    REQUIRE(RequireTupleCount(dataStructure.getDataRefAs<Float64ArrayType>(countsPath).getNumberOfTuples()) == 128ULL * 128);
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("OrientationAnalysis::WritePoleFigureFilter: Rejects a DataArray for Material Name", "[OrientationAnalysis][WritePoleFigureFilter]")
{
  DataStructure dataStructure;
  REQUIRE(Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Eulers", {1}, {3}) != nullptr);
  REQUIRE(Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, "Phases", {1}, {1}) != nullptr);
  REQUIRE(UInt32ArrayType::CreateWithStore<UInt32DataStoreType>(dataStructure, "CrystalStructures", {2}, {1}) != nullptr);

  const WritePoleFigureFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(WritePoleFigureFilter::k_WriteImageToDisk, false);
  args.insertOrAssign(WritePoleFigureFilter::k_CellEulerAnglesArrayPath_Key, DataPath({"Eulers"}));
  args.insertOrAssign(WritePoleFigureFilter::k_CellPhasesArrayPath_Key, DataPath({"Phases"}));
  args.insertOrAssign(WritePoleFigureFilter::k_CrystalStructuresArrayPath_Key, DataPath({"CrystalStructures"}));
  args.insertOrAssign(WritePoleFigureFilter::k_MaterialNameArrayPath_Key, DataPath({"CrystalStructures"}));

  const auto result = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  const auto& error = result.output_actions.errors().front();
  CHECK(error.code == filter_parameter::constants::k_ValidateArrayTypeError);
  CHECK(error.message.find("material_name_array_path") != std::string::npos);
}

// -----------------------------------------------------------------------------
// SIMPL JSON backwards compatibility.
// -----------------------------------------------------------------------------
TEST_CASE("OrientationAnalysis::WritePoleFigureFilter: SIMPL Backwards Compatibility", "[OrientationAnalysis][WritePoleFigureFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "WritePoleFigureFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<WritePoleFigureFilter>::uuid);
  // The legacy ImageFormat choice is intentionally dropped during conversion (always PNG; deviation D5).
  CHECK(args.value<std::string>(WritePoleFigureFilter::k_Title_Key) == "TestName");
  CHECK(args.value<ChoicesParameter::ValueType>(WritePoleFigureFilter::k_GenerationAlgorithm_Key) == 0);
  CHECK(args.value<int32>(WritePoleFigureFilter::k_LambertSize_Key) == 5);
  CHECK(args.value<int32>(WritePoleFigureFilter::k_NumColors_Key) == 5);
  CHECK(args.value<ChoicesParameter::ValueType>(WritePoleFigureFilter::k_ImageLayout_Key) == 0);
  CHECK(args.value<FileSystemPathParameter::ValueType>(WritePoleFigureFilter::k_OutputPath_Key) == fs::path("/test/path/file.txt"));
  CHECK(args.value<std::string>(WritePoleFigureFilter::k_ImagePrefix_Key) == "TestName");
  CHECK(args.value<int32>(WritePoleFigureFilter::k_ImageSize_Key) == 5);
  CHECK(args.value<bool>(WritePoleFigureFilter::k_UseMask_Key) == true);
  CHECK(args.value<DataPath>(WritePoleFigureFilter::k_CellEulerAnglesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(WritePoleFigureFilter::k_CellPhasesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(WritePoleFigureFilter::k_MaskArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  // Legacy conversion uses the default output geometry path.
  // The old filter had no geometry parameter.
  CHECK(args.value<DataPath>(WritePoleFigureFilter::k_ImageGeometryPath_Key) == DataPath({"PoleFigure"}));
  CHECK(args.value<DataPath>(WritePoleFigureFilter::k_CrystalStructuresArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(WritePoleFigureFilter::k_MaterialNameArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
}
