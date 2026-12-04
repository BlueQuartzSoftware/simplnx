#include "ImageFilterIntegrationTestUtils.hpp"

#include "ItkGoldenTestUtils.hpp"
#include "ReconstructionFilterTestUtils.hpp"
#include "UnaryFilterTestUtils.hpp"

#include "NXImageProcessing/Filters/OtsuMultipleThresholdsImageFilter.hpp"

#include "SimplnxCore/Filters/ScalarSegmentFeaturesFilter.hpp"

#include "simplnx/Common/Aliases.hpp"
#include "simplnx/Common/AtomicFile.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/DataStructure/IDataStore.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/Arguments.hpp"
#include "simplnx/Filter/IParameter.hpp"
#include "simplnx/Filter/Parameters.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/UnitTest/OtsuTransferStore.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/OtsuImageEngine.hpp"

#include "NXImageProcessing/NXImageProcessing_test_dirs.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include <catch2/catch.hpp>
#include <fmt/format.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <nlohmann/json_fwd.hpp>
#include <nonstd/span.hpp>

#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace nx::core;

namespace
{
/**
 * @brief Builds an ImageGeom "Image Geometry" with cell AttributeMatrix "CellData" and a float32 cell
 *        array "Input" holding a deterministic MULTIMODAL distribution: the voxels are split into four
 *        equal blocks whose intensities cluster around 10, 70, 140 and 210 (with a small in-block spread),
 *        so multi-threshold Otsu results are meaningful. The value is a pure function of the flat index,
 *        so two DataStructures built with the same dimension hold byte-identical input.
 */
DataPath BuildMultimodalImage(DataStructure& dataStructure, usize dim)
{
  const ShapeType cellShape = {dim, dim, dim};
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image Geometry");
  imageGeomPtr->setDimensions({dim, dim, dim});
  REQUIRE(imageGeomPtr->setSpacing({1.0f, 1.0f, 1.0f}).valid());
  REQUIRE(imageGeomPtr->setOrigin({0.0f, 0.0f, 0.0f}).valid());

  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", cellShape, imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);

  const DataPath inputPath({"Image Geometry", "CellData", "Input"});
  auto store = data_store_utilities::CreateDataStore<float32>(dataStructure, inputPath, cellShape, {1});
  auto* arrayPtr = DataArray<float32>::Create(dataStructure, "Input", store, cellAmPtr->getId());
  auto& ref = arrayPtr->getDataStoreRef();

  const std::array<float32, 4> clusterBase = {10.0f, 70.0f, 140.0f, 210.0f};
  const usize total = ref.getSize();
  const usize quarter = (total >= 4) ? (total / 4) : 1;
  for(usize i = 0; i < total; ++i)
  {
    const usize cluster = std::min<usize>(3, i / quarter);
    ref.setValue(i, clusterBase[cluster] + static_cast<float32>(i % 8)); // clusters at ~10-17, 70-77, 140-147, 210-217
  }
  return inputPath;
}

DataPath BuildCompactInt16Image(DataStructure& dataStructure, usize dim)
{
  const ShapeType cellShape = {dim, dim, dim};
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image Geometry");
  imageGeomPtr->setDimensions({dim, dim, dim});

  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", cellShape, imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);

  const DataPath inputPath({"Image Geometry", "CellData", "Input"});
  auto store = data_store_utilities::CreateDataStore<int16>(dataStructure, inputPath, cellShape, {1});
  auto* arrayPtr = DataArray<int16>::Create(dataStructure, "Input", store, cellAmPtr->getId());
  auto& ref = arrayPtr->getDataStoreRef();
  for(usize i = 0; i < ref.getSize(); ++i)
  {
    const int32 cluster = static_cast<int32>((i / 37) % 4);
    ref.setValue(i, static_cast<int16>(-360 + cluster * 240 + static_cast<int32>(i % 23)));
  }
  return inputPath;
}

void RunCompactInt16Otsu(DataStructure& dataStructure, const DataPath& inputPath)
{
  OtsuMultipleThresholdsImageFilter filter;
  Arguments args;
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfThresholds_Key, std::make_any<uint8>(uint8{3}));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_LabelOffset_Key, std::make_any<uint8>(uint8{7}));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfHistogramBins_Key, std::make_any<uint32>(uint32{128}));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_ValleyEmphasis_Key, std::make_any<bool>(true));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_ReturnBinMidpoint_Key, std::make_any<bool>(true));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
}
} // namespace

TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: uint8 class label interval", "[NXImageProcessing][OtsuMultipleThresholdsImageFilter][Issue1874]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel prefsSentinel(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const DataPath inputPath = ip_test::BuildScalarValuesImage<uint8>(dataStructure, {0, 4});
  const OtsuMultipleThresholdsImageFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));

  SECTION("preflight checks the last configured class label")
  {
    const auto [offset, thresholds, valid] = GENERATE(Catch::Generators::table<uint8, uint8, bool>({{255, 1, false}, {254, 2, false}, {253, 2, true}, {0, 255, true}}));
    CAPTURE(static_cast<uint32>(offset), static_cast<uint32>(thresholds));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_LabelOffset_Key, std::make_any<uint8>(offset));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfThresholds_Key, std::make_any<uint8>(thresholds));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfHistogramBins_Key, std::make_any<uint32>(256));
    const auto preflight = filter.preflight(dataStructure, args);
    if(valid)
    {
      SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
    }
    else
    {
      SIMPLNX_RESULT_REQUIRE_INVALID(preflight.output_actions);
      REQUIRE_FALSE(preflight.output_actions.errors().empty());
      REQUIRE(preflight.output_actions.errors().front().code == -8312);
    }
  }
  SECTION("one threshold can write labels 254 and 255")
  {
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_LabelOffset_Key, std::make_any<uint8>(254));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfThresholds_Key, std::make_any<uint8>(1));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfHistogramBins_Key, std::make_any<uint32>(2));
    const auto preflight = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
    const auto execution = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(execution.result);
    const auto* labelsPtr = dataStructure.getDataAs<UInt8ArrayType>(inputPath.replaceName("Output"));
    REQUIRE(labelsPtr != nullptr);
    REQUIRE(labelsPtr->getSize() == 2);
    CHECK((*labelsPtr)[0] == 254);
    CHECK((*labelsPtr)[1] == 255);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

// -----------------------------------------------------------------------------
// (3) Validation: a data-independent guard must reject a threshold count that is 0 or >= the bin count
//     (which would otherwise make the backend return an empty threshold set and silently collapse the
//     image into a single class). preflight() must return an INVALID result with error code -8311.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: Invalid threshold count (-8311)", "[NXImageProcessing][OtsuMultipleThresholdsImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  DataStructure dataStructure;
  const DataPath inputPath = BuildMultimodalImage(dataStructure, 8);

  uint8 numThresholds = 1;
  uint32 numBins = 128;
  SECTION("thresholds >= bins")
  {
    numThresholds = 200;
    numBins = 128;
  }
  SECTION("thresholds == 0")
  {
    numThresholds = 0;
    numBins = 128;
  }

  OtsuMultipleThresholdsImageFilter filter;
  Arguments args;
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfThresholds_Key, std::make_any<uint8>(numThresholds));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_LabelOffset_Key, std::make_any<uint8>(uint8{0}));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfHistogramBins_Key, std::make_any<uint32>(numBins));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_ValleyEmphasis_Key, std::make_any<bool>(false));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_ReturnBinMidpoint_Key, std::make_any<bool>(false));

  auto preflightResult = filter.preflight(dataStructure, args);
  REQUIRE(preflightResult.output_actions.invalid());
  REQUIRE(preflightResult.output_actions.errors()[0].code == -8311);
}

// -----------------------------------------------------------------------------
// (4) Classify tie rule (regression for the upper_bound -> lower_bound fix). On a CONSTANT image the single
//     Otsu threshold equals the constant value, so every voxel's value is exactly equal to the threshold. ITK's
//     ThresholdLabeler puts a value == threshold in the LOWER class, so every voxel must be labeled labelOffset
//     (0). The pre-fix std::upper_bound put them one class too high (all labeled 1).
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: constant image -> lower class at the tie", "[NXImageProcessing][OtsuMultipleThresholdsImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image Geometry");
  imageGeomPtr->setDimensions({4, 4, 4});
  const ShapeType cellShape = {4, 4, 4};
  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", cellShape, imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);
  const DataPath inputPath({"Image Geometry", "CellData", "Input"});
  auto store = data_store_utilities::CreateDataStore<float32>(dataStructure, inputPath, cellShape, {1});
  auto* arrayPtr = DataArray<float32>::Create(dataStructure, "Input", store, cellAmPtr->getId());
  auto& ref = arrayPtr->getDataStoreRef();
  for(usize i = 0; i < ref.getSize(); ++i)
  {
    ref.setValue(i, 42.0f); // constant
  }

  OtsuMultipleThresholdsImageFilter filter;
  Arguments args;
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfThresholds_Key, std::make_any<uint8>(uint8{1}));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_LabelOffset_Key, std::make_any<uint8>(uint8{0}));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfHistogramBins_Key, std::make_any<uint32>(uint32{128}));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_ValleyEmphasis_Key, std::make_any<bool>(false));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_ReturnBinMidpoint_Key, std::make_any<bool>(false));
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  const auto& outStore = dataStructure.getDataRefAs<DataArray<uint8>>(outputPath).getDataStoreRef();
  for(usize i = 0; i < outStore.getSize(); ++i)
  {
    INFO("index=" << i);
    REQUIRE(outStore.getValue(i) == uint8{0}); // value == threshold -> lower class (NOT 1)
  }
}

// -----------------------------------------------------------------------------
// (5) Label offset: the classify op is `offset + idx` (OtsuMultipleThresholdsImageFilter.cpp classify lambda,
//     `return static_cast<U>(offset + idx);`). Every other test pins LabelOffset == 0; this asserts a non-zero
//     LabelOffset shifts EVERY output label by exactly that amount. Running the SAME multimodal image with
//     LabelOffset 0 and LabelOffset 10 must yield outputs that differ by a constant 10 at every voxel (labels
//     0,1,2,3 -> 10,11,12,13). A filter that IGNORED LabelOffset would produce identical outputs and fail here.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: LabelOffset shifts labels", "[NXImageProcessing][OtsuMultipleThresholdsImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  constexpr uint8 k_Offset = 10;
  const auto runWithOffset = [](DataStructure& dataStructure, const DataPath& inputPath, uint8 labelOffset) {
    OtsuMultipleThresholdsImageFilter filter;
    Arguments args;
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfThresholds_Key, std::make_any<uint8>(uint8{3})); // 4 classes -> labels 0..3
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_LabelOffset_Key, std::make_any<uint8>(labelOffset));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfHistogramBins_Key, std::make_any<uint32>(uint32{128}));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_ValleyEmphasis_Key, std::make_any<bool>(false));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_ReturnBinMidpoint_Key, std::make_any<bool>(false));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  };

  DataStructure baseDs;
  const DataPath baseInput = BuildMultimodalImage(baseDs, 8);
  runWithOffset(baseDs, baseInput, uint8{0});

  DataStructure offsetDs;
  const DataPath offsetInput = BuildMultimodalImage(offsetDs, 8);
  runWithOffset(offsetDs, offsetInput, k_Offset);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  const auto& baseStore = baseDs.getDataRefAs<DataArray<uint8>>(outputPath).getDataStoreRef();
  const auto& offsetStore = offsetDs.getDataRefAs<DataArray<uint8>>(outputPath).getDataStoreRef();
  REQUIRE(baseStore.getSize() == offsetStore.getSize());
  bool allShifted = true;
  bool anyNonZeroBase = false; // guard against a degenerate all-zero base making the shift trivially satisfied
  usize badIndex = 0;
  for(usize i = 0; i < baseStore.getSize(); ++i)
  {
    if(baseStore.getValue(i) != 0)
    {
      anyNonZeroBase = true;
    }
    if(static_cast<uint8>(baseStore.getValue(i) + k_Offset) != offsetStore.getValue(i))
    {
      allShifted = false;
      badIndex = i;
      break;
    }
  }
  if(!allShifted)
  {
    UNSCOPED_INFO(fmt::format("index={} base={} offset={} expected={}", badIndex, static_cast<uint32>(baseStore.getValue(badIndex)), static_cast<uint32>(offsetStore.getValue(badIndex)),
                              static_cast<uint32>(static_cast<uint8>(baseStore.getValue(badIndex) + k_Offset))));
  }
  REQUIRE(allShifted);
  REQUIRE(anyNonZeroBase);
}

TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: real OOC int16 compact-range parity", "[.OOC][NXImageProcessing][OtsuMultipleThresholdsImageFilter]")
{
  unit_test::LoadPlugins();
  constexpr usize k_Dim = 19;
  const DataPath outputPath({"Image Geometry", "CellData", "Output"});

  DataStructure inCoreDs;
  {
    const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);
    const DataPath inputPath = BuildCompactInt16Image(inCoreDs, k_Dim);
    RunCompactInt16Otsu(inCoreDs, inputPath);
  }

  DataStructure oocDs;
  {
    const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceOutOfCore, 0);
    const DataPath inputPath = BuildCompactInt16Image(oocDs, k_Dim);
    REQUIRE(oocDs.getDataRefAs<IDataArray>(inputPath).getIDataStoreRef().getStoreType() == IDataStore::StoreType::OutOfCore);
    RunCompactInt16Otsu(oocDs, inputPath);
    REQUIRE(oocDs.getDataRefAs<IDataArray>(outputPath).getIDataStoreRef().getStoreType() == IDataStore::StoreType::OutOfCore);
  }

  const auto& inCoreOutput = inCoreDs.getDataRefAs<IDataArray>(outputPath);
  const auto& oocOutput = oocDs.getDataRefAs<IDataArray>(outputPath);
  unit_test::CompareDataArrays<uint8>(inCoreOutput, oocOutput);
}

namespace
{
// -----------------------------------------------------------------------------
// Shared body for the four ITK-sourced real-image md5 golden cases below. Mirrors ITKOtsuMultipleThresholdsImageTest.cpp:
// read the ITK case's input through OUR ITK-free reader, run OUR OtsuMultipleThresholdsImageFilter (AlwaysUInt8Type label
// output) with the ITK case's params, then apply the (A) md5-validity-first golden (plan Sec.4). Pinned ForceInCore.
// -----------------------------------------------------------------------------
void RunOtsuItkGolden(const std::string& inputFile, const std::function<void(Arguments&)>& setParams, const std::string& committedMd5)
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  const DataPath geom({"Image Geometry"});
  const DataPath input = geom.createChildPath("CellData").createChildPath("Input");
  const DataPath output = geom.createChildPath("CellData").createChildPath("Output");

  DataStructure dataStructure;
  const auto readInput = ip_golden::ReadInputImage(dataStructure, ip_golden::InputPath(inputFile), geom, "CellData", "Input");
  SIMPLNX_RESULT_REQUIRE_VALID(readInput);

  Arguments args;
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(geom));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(input));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  setParams(args);
  OtsuMultipleThresholdsImageFilter filter;
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // (A) DURABLE golden: md5-validity-first (plan Sec.4).
  const std::string ourMd5 = ip_golden::ComputeMd5Hash(dataStructure, output);
  INFO(fmt::format("OtsuMultipleThresholdsImageFilter md5: ours='{}' committed='{}'", ourMd5, committedMd5));
  REQUIRE(ourMd5 == committedMd5);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace

TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: ITK real-image golden (default)", "[NXImageProcessing][ItkGolden][OtsuMultipleThresholdsImageFilter]")
{
  RunOtsuItkGolden("RA-Short.nrrd", [](Arguments&) {}, "a9c3b0c0971c5cbda12b29db916451c6");
}

TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: ITK real-image golden (two_on_float)", "[NXImageProcessing][ItkGolden][OtsuMultipleThresholdsImageFilter]")
{
  RunOtsuItkGolden(
      "Ramp-Zero-One-Float.nrrd",
      [](Arguments& args) {
        args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfThresholds_Key, std::make_any<uint8>(2));
        args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_ReturnBinMidpoint_Key, std::make_any<bool>(true));
      },
      "1ab20d3cd9a354b45ac07ec59c0413b3");
}

TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: ITK real-image golden (three_on)", "[NXImageProcessing][ItkGolden][OtsuMultipleThresholdsImageFilter]")
{
  RunOtsuItkGolden(
      "cthead1.png",
      [](Arguments& args) {
        args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfThresholds_Key, std::make_any<uint8>(3));
        args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfHistogramBins_Key, std::make_any<uint32>(256));
        args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_ReturnBinMidpoint_Key, std::make_any<bool>(true));
      },
      "b61c3f4e063fcdd24dba76227129ae34");
}

TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: ITK real-image golden (valley_emphasis)", "[NXImageProcessing][ItkGolden][OtsuMultipleThresholdsImageFilter]")
{
  RunOtsuItkGolden(
      "cthead1.png",
      [](Arguments& args) {
        args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfThresholds_Key, std::make_any<uint8>(3));
        args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_ValleyEmphasis_Key, std::make_any<bool>(true));
        args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_ReturnBinMidpoint_Key, std::make_any<bool>(true));
      },
      "fb65e730472c8001185f355fb626ca3f");
}

TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: preflight rejects a non-scalar input", "[NXImageProcessing][OtsuMultipleThresholdsImageFilter]")
{
  ip_test::RequirePreflightRejectsNonScalarInput<OtsuMultipleThresholdsImageFilter, float32>();
}

// NOLINTBEGIN(bugprone-chained-comparison) Catch2 comparison decomposition triggers this check.
TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: image samples do not require a policy parameter", "[NXImageProcessing][Issue1874][OtsuMultipleThresholdsImageFilter][OtsuSafeRed]")
{
  const OtsuMultipleThresholdsImageFilter filter;
  const Parameters parameters = filter.parameters();
  const std::string policyKey = "nonfinite_input_handling_index";

  REQUIRE_FALSE(parameters.contains(policyKey));
}
// NOLINTEND(bugprone-chained-comparison)

// NOLINTBEGIN(bugprone-chained-comparison) Catch2 comparison decomposition triggers this check.
TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: explicit mask selection is optional and linked", "[NXImageProcessing][Issue1874][OtsuMultipleThresholdsImageFilter][OtsuSafeRed]")
{
  const OtsuMultipleThresholdsImageFilter filter;
  const Parameters parameters = filter.parameters();
  const std::string useMaskKey = "use_mask_array";
  const std::string maskPathKey = "mask_array_path";

  REQUIRE(parameters.contains(useMaskKey));
  REQUIRE(parameters.contains(maskPathKey));
  const auto* useMaskPtr = dynamic_cast<const BoolParameter*>(parameters.at(useMaskKey).get());
  const auto* maskPtr = dynamic_cast<const ArraySelectionParameter*>(parameters.at(maskPathKey).get());
  REQUIRE(useMaskPtr != nullptr);
  REQUIRE(maskPtr != nullptr);
  REQUIRE(useMaskPtr->humanName() == "Use Mask Array");
  REQUIRE_FALSE(std::any_cast<bool>(useMaskPtr->defaultValue()));
  REQUIRE(maskPtr->allowedDataTypes() == DataTypeSetType{DataType::boolean, DataType::uint8});
  REQUIRE(maskPtr->requiredComponentShapes() == ArraySelectionParameter::AllowedComponentShapesType{{1}});
  REQUIRE(maskPtr->allowsInMemory());
  REQUIRE(maskPtr->allowsOutOfCore());

  REQUIRE(parameters.containsGroup(useMaskKey));
  const std::vector<std::string> linkedKeys = parameters.getKeysInGroup(useMaskKey);
  REQUIRE(std::ranges::find(linkedKeys, maskPathKey) != linkedKeys.end());
  REQUIRE(std::ranges::find(linkedKeys, "masked_label") != linkedKeys.end());
  Arguments arguments = filter.getDefaultArguments();
  REQUIRE_FALSE(arguments.value<bool>(useMaskKey));
  REQUIRE_FALSE(parameters.isParameterActive(maskPathKey, arguments));
  arguments.insertOrAssign(useMaskKey, std::make_any<bool>(true));
  REQUIRE(parameters.isParameterActive(maskPathKey, arguments));
}
// NOLINTEND(bugprone-chained-comparison)

// NOLINTBEGIN(bugprone-chained-comparison) Catch2 comparison decomposition triggers this check.
TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: excluded label is active only with the mask", "[NXImageProcessing][Issue1874][OtsuMultipleThresholdsImageFilter][OtsuSafeRed]")
{
  const OtsuMultipleThresholdsImageFilter filter;
  const Parameters parameters = filter.parameters();
  const std::string maskedLabelKey = "masked_label";

  REQUIRE(parameters.contains(maskedLabelKey));
  const auto* maskedLabelPtr = dynamic_cast<const UInt8ParameterType*>(parameters.at(maskedLabelKey).get());
  REQUIRE(maskedLabelPtr != nullptr);
  REQUIRE(maskedLabelPtr->humanName() == "Excluded Label");
  REQUIRE(std::any_cast<uint8>(maskedLabelPtr->defaultValue()) == uint8{255});
  const Arguments defaultArguments = filter.getDefaultArguments();
  REQUIRE(defaultArguments.value<uint8>(maskedLabelKey) == uint8{255});
  const bool masked = GENERATE(false, true);
  Arguments args = defaultArguments;
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_UseMaskArray_Key, std::make_any<bool>(masked));
  REQUIRE(parameters.isParameterActive(maskedLabelKey, args) == masked);
}
// NOLINTEND(bugprone-chained-comparison)

namespace
{
// NOLINTBEGIN(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while) Catch2 and simplnx assertion macros.
Arguments OtsuArguments(const DataPath& inputPath)
{
  Arguments args = OtsuMultipleThresholdsImageFilter().getDefaultArguments();
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(inputPath.getParent().getParent()));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfHistogramBins_Key, std::make_any<uint32>(2));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_LabelOffset_Key, std::make_any<uint8>(7));
  return args;
}

template <class MaskT, usize N>
DataPath CreateOtsuMask(DataStructure& dataStructure, const std::array<MaskT, N>& values, const ShapeType& componentShape = {1})
{
  const DataPath maskPath({"Mask"});
  auto storePtr = data_store_utilities::CreateDataStore<MaskT>(dataStructure, maskPath, {N / componentShape.front()}, componentShape);
  REQUIRE(storePtr != nullptr);
  const auto writeResult = storePtr->copyFromBuffer(0, nonstd::span<const MaskT>(values.data(), values.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  auto* arrayPtr = DataArray<MaskT>::Create(dataStructure, "Mask", storePtr);
  REQUIRE(arrayPtr != nullptr);
  return maskPath;
}

void RequireOtsuLabels(const DataStructure& dataStructure, const DataPath& inputPath, const std::vector<std::optional<uint8>>& expected)
{
  const DataPath outputPath = inputPath.replaceName("Output");
  const IDataArray* arrayPtr = nullptr;
  REQUIRE_NOTHROW(arrayPtr = &dataStructure.getDataRefAs<IDataArray>(outputPath));
  REQUIRE(arrayPtr->getDataType() == DataType::uint8);
  REQUIRE(arrayPtr->getComponentShape() == ShapeType{1});
  REQUIRE(arrayPtr->getNumberOfTuples() == expected.size());
  REQUIRE(arrayPtr->getTupleShape() == dataStructure.getDataRefAs<IDataArray>(inputPath).getTupleShape());
  const UInt8ArrayType* labelsPtr = nullptr;
  REQUIRE_NOTHROW(labelsPtr = &dataStructure.getDataRefAs<UInt8ArrayType>(outputPath));
  std::vector<uint8> actual(expected.size());
  const auto readResult = labelsPtr->getDataStoreRef().copyIntoBuffer(0, nonstd::span<uint8>(actual.data(), actual.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(readResult);
  for(usize index = 0; index < expected.size(); ++index)
  {
    if(expected[index].has_value())
    {
      REQUIRE(actual[index] == *expected[index]);
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
// NOLINTEND(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while)
} // namespace

// NOLINTBEGIN(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while) Catch2 and simplnx assertion macros trigger these checks.
TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: exact bin edges preserve reference labels", "[NXImageProcessing][Issue1874][OtsuMultipleThresholdsImageFilter]")
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const bool useMask = GENERATE(false, true);
  CAPTURE(useMask);
  std::vector<int32> samples{0, 501, 502, 1003, 1504, 2500};
  // SimpleITK 2.5.8 gives threshold 1503 and these labels with five bins and one threshold.
  std::vector<std::optional<uint8>> expected{0, 0, 0, 0, 1, 1};
  if(useMask)
  {
    samples.push_back(16000);
    expected.emplace_back(uint8{255});
  }

  DataStructure dataStructure;
  const auto inputPath = ip_test::BuildScalarValuesImage<int32>(dataStructure, samples);
  auto args = OtsuArguments(inputPath);
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfHistogramBins_Key, std::make_any<uint32>(5u));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_LabelOffset_Key, std::make_any<uint8>(0u));
  if(useMask)
  {
    const auto maskPath = CreateOtsuMask(dataStructure, std::array<uint8, 7>{1, 1, 1, 1, 1, 1, 0});
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_UseMaskArray_Key, std::make_any<bool>(true));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(maskPath));
  }

  const auto result = OtsuMultipleThresholdsImageFilter().execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  RequireOtsuLabels(dataStructure, inputPath, expected);
}

TEMPLATE_TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: unmasked floats and integers can use all 256 labels", "[NXImageProcessing][Issue1874][OtsuMultipleThresholdsImageFilter]",
                   float64, int32)
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  // Every bin has one sample. Placing 255 boundaries in 256 bins has a single configuration.
  std::vector<TestType> values(256);
  for(usize index = 0; index < values.size(); ++index)
  {
    values[index] = static_cast<TestType>(index);
  }
  const auto inputPath = recon_test::BuildImageFromPattern<TestType>(dataStructure, values.size(), 1, 1, values);
  const OtsuMultipleThresholdsImageFilter filter;
  auto args = OtsuArguments(inputPath);
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfHistogramBins_Key, std::make_any<uint32>(256));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfThresholds_Key, std::make_any<uint8>(255));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_LabelOffset_Key, std::make_any<uint8>(0));
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().empty());
  const UInt8ArrayType* labelsPtr = nullptr;
  REQUIRE_NOTHROW(labelsPtr = &dataStructure.getDataRefAs<UInt8ArrayType>(inputPath.replaceName("Output")));
  REQUIRE(labelsPtr->getNumberOfTuples() == values.size());
  for(usize index = 0; index < values.size(); ++index)
  {
    REQUIRE((*labelsPtr)[index] == static_cast<uint8>(index));
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: selected finite samples determine thresholds and the mask assigns excluded labels",
          "[NXImageProcessing][Issue1874][OtsuMultipleThresholdsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const usize rotation = GENERATE(usize{0}, usize{1}, usize{5}, usize{6}, usize{7});
  const bool useMask = GENERATE(false, true);
  const float64 infinity = std::numeric_limits<float64>::infinity();
  std::vector<float64> values{0, 0, 1, 1, 2, -infinity, infinity, std::numeric_limits<float64>::quiet_NaN()};
  // The finite histogram [2, 2, 1] splits after bin 0. Including the infinities would move the split to bin 1.
  std::vector<std::optional<uint8>> expected{7, 7, 8, 8, 8, std::nullopt, std::nullopt, std::nullopt};
  std::ranges::rotate(values, values.begin() + static_cast<std::vector<float64>::difference_type>(rotation));
  std::ranges::rotate(expected, expected.begin() + static_cast<std::vector<std::optional<uint8>>::difference_type>(rotation));
  DataStructure dataStructure;
  const DataPath inputPath = recon_test::BuildImageFromPattern<float64>(dataStructure, values.size(), 1, 1, values);
  const Float64ArrayType* inputPtr = nullptr;
  REQUIRE_NOTHROW(inputPtr = &dataStructure.getDataRefAs<Float64ArrayType>(inputPath));
  const std::atomic_bool shouldCancel{false};
  const image_processing::OtsuImageOptions options{.number_of_bins = 3, .label_offset = 7, .excluded_label = 42};
  const auto histogramResult = image_processing::ComputeOtsuHistogram(inputPtr->getDataStoreRef(), static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(histogramResult);
  REQUIRE(histogramResult.value().finite_count == 5);
  REQUIRE(histogramResult.value().histogram_data.min == 0);
  REQUIRE(histogramResult.value().histogram_data.max == 2);
  REQUIRE(histogramResult.value().histogram_data.counts == std::vector<usize>{2, 2, 1});
  auto args = OtsuArguments(inputPath);
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfHistogramBins_Key, std::make_any<uint32>(3));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskedLabel_Key, std::make_any<uint8>(42));
  const OtsuMultipleThresholdsImageFilter filter;
  if(useMask)
  {
    std::array<uint8, 8> inputMask{1, 1, 1, 1, 1, 1, 1, 1};
    const auto infinityIndex = std::distance(values.begin(), std::ranges::find(values, infinity));
    inputMask.at(static_cast<usize>(infinityIndex)) = 0;
    expected.at(static_cast<usize>(infinityIndex)) = 42;
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_UseMaskArray_Key, std::make_any<bool>(true));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(CreateOtsuMask(dataStructure, inputMask)));
  }
  const auto restored = filter.fromJson(filter.toJson(args));
  SIMPLNX_RESULT_REQUIRE_VALID(restored);
  const auto result = filter.execute(dataStructure, restored.value());
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().empty());
  RequireOtsuLabels(dataStructure, inputPath, expected);
}
// NOLINTEND(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while)

// NOLINTBEGIN(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while) Catch2 and simplnx assertion macros trigger these checks.
TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: selected nonfinite values leave finite classes unchanged", "[NXImageProcessing][Issue1874][OtsuMultipleThresholdsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const float64 value = GENERATE(std::numeric_limits<float64>::quiet_NaN(), -std::numeric_limits<float64>::infinity(), std::numeric_limits<float64>::infinity());
  DataStructure dataStructure;
  const auto inputPath = recon_test::BuildImageFromPattern<float64>(dataStructure, 3, 1, 1, {0, value, 4});
  const OtsuMultipleThresholdsImageFilter filter;
  const auto result = filter.execute(dataStructure, OtsuArguments(inputPath));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().empty());
  RequireOtsuLabels(dataStructure, inputPath, {7, std::nullopt, 8});
}
// NOLINTEND(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while)

// NOLINTBEGIN(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while) Catch2 and simplnx assertion macros trigger these checks.
TEMPLATE_TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: mask excludes pixels and accepts equal flat tuple counts across parents",
                   "[NXImageProcessing][Issue1874][OtsuMultipleThresholdsImageFilter]", bool, uint8)
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const auto inputPath = recon_test::BuildImageFromPattern<float64>(
      dataStructure, 7, 1, 1, {0, 0, 4, 4, std::numeric_limits<float64>::quiet_NaN(), -std::numeric_limits<float64>::infinity(), std::numeric_limits<float64>::infinity()});
  constexpr TestType k_Selected = static_cast<TestType>(255);
  const auto maskPath = CreateOtsuMask(dataStructure, std::array<TestType, 7>{k_Selected, k_Selected, k_Selected, k_Selected, false, false, false});
  const uint8 maskedLabel = GENERATE(uint8{0}, uint8{255});
  const DataArray<TestType>* maskPtr = nullptr;
  const Float64ArrayType* inputPtr = nullptr;
  REQUIRE_NOTHROW(maskPtr = &dataStructure.getDataRefAs<DataArray<TestType>>(maskPath));
  REQUIRE_NOTHROW(inputPtr = &dataStructure.getDataRefAs<Float64ArrayType>(inputPath));
  const std::atomic_bool shouldCancel{false};
  const image_processing::OtsuImageOptions options{.number_of_bins = 2};
  const auto histogramResult = image_processing::ComputeOtsuHistogram(inputPtr->getDataStoreRef(), &maskPtr->getDataStoreRef(), options, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(histogramResult);
  REQUIRE(histogramResult.value().histogram_data.counts == std::vector<usize>{2, 2});
  REQUIRE(histogramResult.value().finite_count == 4);
  auto args = OtsuArguments(inputPath);
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_UseMaskArray_Key, std::make_any<bool>(true));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(maskPath));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskedLabel_Key, std::make_any<uint8>(maskedLabel));
  const OtsuMultipleThresholdsImageFilter filter;
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().empty());
  RequireOtsuLabels(dataStructure, inputPath, {7, 7, 8, 8, maskedLabel, maskedLabel, maskedLabel});
}
// NOLINTEND(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while)

TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: an all-false mask assigns the excluded label to every pixel", "[NXImageProcessing][Issue1874][OtsuMultipleThresholdsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const auto inputPath = recon_test::BuildImageFromPattern<float64>(dataStructure, 2, 1, 1, {0, 4});
  const auto maskPath = CreateOtsuMask(dataStructure, std::array<uint8, 2>{0, 0});
  auto args = OtsuArguments(inputPath);
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_UseMaskArray_Key, std::make_any<bool>(true));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(maskPath));
  const OtsuMultipleThresholdsImageFilter filter;
  const auto result = filter.execute(dataStructure, args);
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-do-while) simplnx assertion macro.
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().empty());
  RequireOtsuLabels(dataStructure, inputPath, {255, 255});
}

TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: configured mask label collisions fail preflight", "[NXImageProcessing][Issue1874][OtsuMultipleThresholdsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const auto inputPath = recon_test::BuildImageFromPattern<float32>(dataStructure, 4, 1, 1, {0, 0, 4, 4});
  auto args = OtsuArguments(inputPath);
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_UseMaskArray_Key, std::make_any<bool>(true));
  SECTION("unused interior class is still reserved")
  {
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfHistogramBins_Key, std::make_any<uint32>(3));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfThresholds_Key, std::make_any<uint8>(2));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskedLabel_Key, std::make_any<uint8>(8));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(CreateOtsuMask(dataStructure, std::array<uint8, 4>{1, 1, 1, 1})));
  }
  SECTION("interval lower endpoint")
  {
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskedLabel_Key, std::make_any<uint8>(7));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(CreateOtsuMask(dataStructure, std::array<uint8, 4>{1, 1, 1, 1})));
  }
  SECTION("interval upper endpoint")
  {
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskedLabel_Key, std::make_any<uint8>(8));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(CreateOtsuMask(dataStructure, std::array<uint8, 4>{1, 1, 1, 1})));
  }
  SECTION("full class interval leaves no label for masked pixels")
  {
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfHistogramBins_Key, std::make_any<uint32>(256));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfThresholds_Key, std::make_any<uint8>(255));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_LabelOffset_Key, std::make_any<uint8>(0));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(CreateOtsuMask(dataStructure, std::array<uint8, 4>{1, 1, 1, 1})));
  }
  const OtsuMultipleThresholdsImageFilter filter;
  const auto result = filter.preflight(dataStructure, args);
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-do-while) simplnx assertion macro.
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE_FALSE(result.output_actions.errors().empty());
  // NOLINTNEXTLINE(bugprone-chained-comparison) Catch2 comparison decomposition.
  REQUIRE(result.output_actions.errors().front().code == -28907);
  const auto execution = filter.execute(dataStructure, args);
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-do-while) simplnx assertion macro.
  SIMPLNX_RESULT_REQUIRE_INVALID(execution.result);
  REQUIRE_FALSE(execution.result.errors().empty());
  // NOLINTNEXTLINE(bugprone-chained-comparison) Catch2 comparison decomposition.
  REQUIRE(execution.result.errors().front().code == -28907);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

// NOLINTBEGIN(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while) Catch2 and simplnx assertion macros trigger these checks.
TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: pipeline accepts a mask resized by an upstream filter", "[NXImageProcessing][Issue1874][OtsuMultipleThresholdsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const auto inputPath = recon_test::BuildImageFromPattern<int32>(dataStructure, 3, 1, 1, {0, 0, 4});
  const auto geometryPath = inputPath.getParent().getParent();
  const auto maskPath = geometryPath.createChildPath("Features").createChildPath("Active");
  auto segmenter = std::make_unique<ScalarSegmentFeaturesFilter>();
  auto segmentArgs = segmenter->getDefaultArguments();
  segmentArgs.insertOrAssign(ScalarSegmentFeaturesFilter::k_GridGeomPath_Key, std::make_any<DataPath>(geometryPath));
  segmentArgs.insertOrAssign(ScalarSegmentFeaturesFilter::k_InputArrayPathKey, std::make_any<DataPath>(inputPath));
  segmentArgs.insertOrAssign(ScalarSegmentFeaturesFilter::k_ScalarToleranceKey, std::make_any<int32>(0));
  segmentArgs.insertOrAssign(ScalarSegmentFeaturesFilter::k_UseMask_Key, std::make_any<bool>(false));
  segmentArgs.insertOrAssign(ScalarSegmentFeaturesFilter::k_RandomizeFeatures_Key, std::make_any<bool>(false));
  segmentArgs.insertOrAssign(ScalarSegmentFeaturesFilter::k_CellFeatureName_Key, std::make_any<std::string>("Features"));
  segmentArgs.insertOrAssign(ScalarSegmentFeaturesFilter::k_ActiveArrayName_Key, std::make_any<std::string>("Active"));

  auto args = OtsuArguments(inputPath);
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_UseMaskArray_Key, std::make_any<bool>(true));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(maskPath));
  Pipeline pipeline;
  REQUIRE(pipeline.push_back(std::move(segmenter), segmentArgs));
  REQUIRE(pipeline.push_back(std::make_unique<OtsuMultipleThresholdsImageFilter>(), args));
  const std::atomic_bool cancel = false;
  DataStructure preflightData = dataStructure;
  REQUIRE(pipeline.preflight(preflightData, cancel));
  const UInt8ArrayType* placeholderPtr = nullptr;
  REQUIRE_NOTHROW(placeholderPtr = &preflightData.getDataRefAs<UInt8ArrayType>(maskPath));
  REQUIRE(placeholderPtr->getNumberOfTuples() == 1);

  REQUIRE(pipeline.execute(dataStructure, cancel));
  const UInt8ArrayType* maskPtr = nullptr;
  REQUIRE_NOTHROW(maskPtr = &dataStructure.getDataRefAs<UInt8ArrayType>(maskPath));
  REQUIRE(maskPtr->getNumberOfTuples() == 3);
  std::array<uint8, 3> actualMask{};
  const auto readMask = maskPtr->getDataStoreRef().copyIntoBuffer(0, actualMask);
  SIMPLNX_RESULT_REQUIRE_VALID(readMask);
  REQUIRE(actualMask == std::array<uint8, 3>{0, 1, 1});
  RequireOtsuLabels(dataStructure, inputPath, {255, 7, 8});
}

TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: final mask tuple mismatch fails before store reads", "[NXImageProcessing][Issue1874][OtsuMultipleThresholdsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const auto inputPath = recon_test::BuildImageFromPattern<float32>(dataStructure, 4, 1, 1, {0, 0, 4, 4});
  auto inputStorePtr = std::make_shared<unit_test::OtsuTransferStore<float32>>(4, IDataStore::StoreType::OutOfCore);
  Float32ArrayType* inputPtr = nullptr;
  REQUIRE_NOTHROW(inputPtr = &dataStructure.getDataRefAs<Float32ArrayType>(inputPath));
  const auto resize = inputStorePtr->resizeTuples({1, 1, 4});
  SIMPLNX_RESULT_REQUIRE_VALID(resize);
  const auto setStore = inputPtr->setDataStore(inputStorePtr);
  SIMPLNX_RESULT_REQUIRE_VALID(setStore);
  auto maskStorePtr = std::make_shared<unit_test::OtsuTransferStore<uint8>>(3, IDataStore::StoreType::OutOfCore);
  const DataPath maskPath({"Mask"});
  REQUIRE(UInt8ArrayType::Create(dataStructure, maskPath.getTargetName(), maskStorePtr) != nullptr);

  auto args = OtsuArguments(inputPath);
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_UseMaskArray_Key, std::make_any<bool>(true));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(maskPath));
  const OtsuMultipleThresholdsImageFilter filter;
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  REQUIRE(inputStorePtr->reads() == 0);
  REQUIRE(maskStorePtr->reads() == 0);
  SECTION("Final mask still has three tuples")
  {
    const auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
    REQUIRE_FALSE(result.result.errors().empty());
    REQUIRE(result.result.errors().front().code == -28908);
    REQUIRE(result.result.errors().front().message.find("has 3 tuples") != std::string::npos);
    REQUIRE(inputStorePtr->reads() == 0);
    REQUIRE(maskStorePtr->reads() == 0);
  }
  SECTION("Resize after preflight makes all four tuples available")
  {
    const auto resized = maskStorePtr->resizeTuples({4});
    SIMPLNX_RESULT_REQUIRE_VALID(resized);
    for(usize index = 0; index < 4; ++index)
    {
      inputStorePtr->setValue(index, index < 2 ? 0.0F : 4.0F);
      maskStorePtr->setValue(index, index == 3 ? uint8{0} : uint8{2});
    }
    const auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    REQUIRE(inputStorePtr->reads() == 3);
    REQUIRE(maskStorePtr->reads() == 3);
    RequireOtsuLabels(dataStructure, inputPath, {7, 7, 8, 255});
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
// NOLINTEND(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while)

// NOLINTBEGIN(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while) Catch2 and simplnx assertion macros trigger these checks.
TEMPLATE_TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: full native integer spans retain a valid two-bin split", "[NXImageProcessing][Issue1874][OtsuMultipleThresholdsImageFilter]",
                   int64, uint64)
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const bool midpoint = GENERATE(false, true);
  DataStructure dataStructure;
  const auto inputPath = recon_test::BuildImageFromPattern<TestType>(dataStructure, 2, 1, 1, {std::numeric_limits<TestType>::lowest(), std::numeric_limits<TestType>::max()});
  const DataArray<TestType>* inputPtr = nullptr;
  REQUIRE_NOTHROW(inputPtr = &dataStructure.getDataRefAs<DataArray<TestType>>(inputPath));
  const std::atomic_bool shouldCancel{false};
  const image_processing::OtsuImageOptions options{.number_of_bins = 2};
  const auto histogramResult = image_processing::ComputeOtsuHistogram(inputPtr->getDataStoreRef(), static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(histogramResult);
  REQUIRE(histogramResult.value().histogram_data.counts == std::vector<usize>{1, 1});
  auto args = OtsuArguments(inputPath);
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_LabelOffset_Key, std::make_any<uint8>(0));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_ReturnBinMidpoint_Key, std::make_any<bool>(midpoint));
  const OtsuMultipleThresholdsImageFilter filter;
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  RequireOtsuLabels(dataStructure, inputPath, {0, 1});
}
// NOLINTEND(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while)

// NOLINTBEGIN(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while) Catch2 and simplnx assertion macros trigger these checks.
TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: finite histograms reach each checked search objective", "[NXImageProcessing][Issue1874][OtsuMultipleThresholdsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  std::vector<float64> values;
  uint32 bins = 2;
  bool valleyEmphasis = true;
  int32 expectedError = 0;
  SECTION("initial valley weighting underflows")
  {
    values = {2e-162, 2e-162, 2e-162, 2.1e-162};
    expectedError = -28951;
  }
  SECTION("candidate objective overflows")
  {
    values = {0, 5e153, 1.45e154};
    bins = 4;
    valleyEmphasis = false;
    expectedError = -28952;
  }
  SECTION("candidate valley weighting underflows")
  {
    values = {2e-162, 2.1e-162, 2.1e-162, 2.1e-162, 2.2e-162};
    bins = 3;
    expectedError = -28953;
  }
  DataStructure dataStructure;
  const auto input = recon_test::BuildImageFromPattern<float64>(dataStructure, values.size(), 1, 1, values);
  auto args = OtsuArguments(input);
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfHistogramBins_Key, std::make_any<uint32>(bins));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_ValleyEmphasis_Key, std::make_any<bool>(valleyEmphasis));
  const auto result = OtsuMultipleThresholdsImageFilter().execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE_FALSE(result.result.errors().empty());
  REQUIRE(result.result.errors().front().code == expectedError);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
// NOLINTEND(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while)

// NOLINTBEGIN(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while) Catch2 and simplnx assertion macros trigger these checks.
TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: compatible pipeline imports receive intentional defaults", "[NXImageProcessing][Issue1874][OtsuMultipleThresholdsImageFilter]")
{
  unit_test::LoadPlugins();
  using FilterType = OtsuMultipleThresholdsImageFilter;
  SECTION("Reopen saved NX filter steps")
  {
    const uint32 version = GENERATE(1U, 2U);
    const bool useMask = version == 2;
    DataStructure dataStructure;
    const auto input = ip_test::BuildScalarValuesImage<float32>(dataStructure, {0, 4, 0});
    const auto mask = CreateOtsuMask(dataStructure, std::array<uint8, 3>{1, 1, 0});
    auto args = OtsuArguments(input);
    args.insertOrAssign(FilterType::k_UseMaskArray_Key, std::make_any<bool>(useMask));
    args.insertOrAssign(FilterType::k_MaskArrayPath_Key, std::make_any<DataPath>(mask));
    args.insertOrAssign(FilterType::k_MaskedLabel_Key, std::make_any<uint8>(42));
    Pipeline saved;
    REQUIRE(saved.push_back(std::make_unique<FilterType>(), args));
    auto json = saved.toJson();
    auto& step = json.at("pipeline").at(0).at("args");
    REQUIRE(step.at("parameters_version") == 2);
    if(version == 1)
    {
      step["parameters_version"] = 1;
      step.erase("use_mask_array");
      step.erase("mask_array_path");
      step.erase("masked_label");
    }
    const auto temporary = AtomicFile::Create(std::filesystem::temp_directory_path() / "OtsuMaskMigration.d3dpipeline");
    SIMPLNX_RESULT_REQUIRE_VALID(temporary);
    const auto path = temporary.value().tempFilePath();
    {
      std::ofstream output(path);
      output << json;
      output.close();
      REQUIRE(output.good());
    }
    auto loaded = Pipeline::FromFile(path);
    SIMPLNX_RESULT_REQUIRE_VALID(loaded);
    REQUIRE(loaded.warnings().size() == (useMask ? 0 : 3));
    for(const auto& warning : loaded.warnings())
    {
      CHECK(warning.code == -5432);
    }
    REQUIRE(loaded.value().size() == 1);
    const auto* stepPtr = dynamic_cast<const PipelineFilter*>(loaded.value().at(0));
    REQUIRE(stepPtr != nullptr);
    const auto restored = stepPtr->getArguments();
    REQUIRE(restored.value<bool>(FilterType::k_UseMaskArray_Key) == useMask);
    REQUIRE(restored.value<DataPath>(FilterType::k_MaskArrayPath_Key) == (useMask ? mask : DataPath{}));
    REQUIRE(restored.value<uint8>(FilterType::k_MaskedLabel_Key) == (useMask ? 42 : 255));
    REQUIRE(loaded.value().execute(dataStructure, std::atomic_bool{false}));
    RequireOtsuLabels(dataStructure, input, {7, 8, useMask ? uint8{42} : uint8{7}});
  }
  SECTION("Load original SIMPL 6.4 and 6.5 fixture files")
  {
    const auto version = GENERATE(std::string("6_4"), std::string("6_5"));
    const auto path = std::filesystem::path(unit_test::k_SourceDir.view()) / "test/simpl_conversion" / version / "OtsuMultipleThresholdsImageFilter.json";
    auto loaded = Pipeline::FromSIMPLFile(path);
    SIMPLNX_RESULT_REQUIRE_VALID(loaded);
    REQUIRE(loaded.value().size() == 1);
    const auto* stepPtr = dynamic_cast<const PipelineFilter*>(loaded.value().at(0));
    REQUIRE(stepPtr != nullptr);
    REQUIRE(stepPtr->getFilter()->uuid() == FilterTraits<FilterType>::uuid);
    const auto restored = stepPtr->getArguments();
    REQUIRE_FALSE(restored.value<bool>(FilterType::k_UseMaskArray_Key));
    REQUIRE(restored.value<DataPath>(FilterType::k_MaskArrayPath_Key) == DataPath{});
    REQUIRE(restored.value<uint8>(FilterType::k_MaskedLabel_Key) == uint8{255});
    REQUIRE(restored.value<uint8>(FilterType::k_LabelOffset_Key) == uint8{5});
    REQUIRE(restored.value<DataPath>(FilterType::k_InputImageDataPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  }
}
// NOLINTEND(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while)

// NOLINTBEGIN(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while) Catch2 and simplnx assertion macros trigger these checks.
TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: StringArray masks return a preflight error only when enabled", "[NXImageProcessing][Issue1874][OtsuMultipleThresholdsImageFilter]")
{
  const bool useMask = GENERATE(true, false);
  CAPTURE(useMask);
  const auto application = Application::GetOrCreateInstance();
  REQUIRE(application != nullptr);
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const auto inputPath = recon_test::BuildImageFromPattern<float64>(dataStructure, 2, 1, 1, {0, 4});
  const DataPath maskPath({"String Mask"});
  const auto* maskPtr = StringArray::CreateWithValues(dataStructure, "String Mask", ShapeType{2}, {"1", "1"});
  REQUIRE(maskPtr != nullptr);
  auto args = OtsuArguments(inputPath);
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_UseMaskArray_Key, std::make_any<bool>(useMask));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(maskPath));
  const OtsuMultipleThresholdsImageFilter filter;
  const auto result = filter.preflight(dataStructure, args);
  if(useMask)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE_FALSE(result.output_actions.errors().empty());
    const auto& error = result.output_actions.errors().front();
    REQUIRE(error.code == filter_parameter::constants::k_ValidateArrayTypeError);
    REQUIRE(error.message.find(maskPath.toString()) != std::string::npos);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  REQUIRE(dataStructure.getData(inputPath.replaceName("Output")) == nullptr);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: mask selection validates scalar bool or uint8 and ignores disabled paths",
          "[NXImageProcessing][Issue1874][OtsuMultipleThresholdsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const auto inputPath = recon_test::BuildImageFromPattern<float64>(dataStructure, 2, 1, 1, {0, 4});
  auto args = OtsuArguments(inputPath);
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_UseMaskArray_Key, std::make_any<bool>(true));
  int32 expectedCode = 0;
  SECTION("wrong mask type")
  {
    expectedCode = filter_parameter::constants::k_ValidateAllowedTypeError;
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(CreateOtsuMask(dataStructure, std::array<float32, 2>{1, 1})));
  }
  SECTION("multiple mask components")
  {
    expectedCode = filter_parameter::constants::k_ValidateTupleShapeValue;
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(CreateOtsuMask(dataStructure, std::array<uint8, 4>{1, 1, 1, 1}, {2})));
  }
  SECTION("disabled stale mask path")
  {
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_UseMaskArray_Key, std::make_any<bool>(false));
    args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Does Not Exist"})));
  }
  const OtsuMultipleThresholdsImageFilter filter;
  const auto result = filter.preflight(dataStructure, args);
  if(expectedCode == 0)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE_FALSE(result.output_actions.errors().empty());
    REQUIRE(result.output_actions.errors().front().code == expectedCode);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
// NOLINTEND(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while)

TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: highest legal class labels coexist with masked label zero", "[NXImageProcessing][Issue1874][OtsuMultipleThresholdsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const auto inputPath = recon_test::BuildImageFromPattern<float64>(dataStructure, 3, 1, 1, {0, 4, std::numeric_limits<float64>::quiet_NaN()});
  const auto maskPath = CreateOtsuMask(dataStructure, std::array<uint8, 3>{1, 255, 0});
  auto args = OtsuArguments(inputPath);
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_LabelOffset_Key, std::make_any<uint8>(254));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_UseMaskArray_Key, std::make_any<bool>(true));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(maskPath));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskedLabel_Key, std::make_any<uint8>(0));
  const OtsuMultipleThresholdsImageFilter filter;
  const auto result = filter.execute(dataStructure, args);
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-do-while) simplnx assertion macro.
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().empty());
  RequireOtsuLabels(dataStructure, inputPath, {254, 255, 0});
}

// NOLINTBEGIN(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while) Catch2 and simplnx assertion macros trigger these checks.
TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: two thresholds preserve finite classes with nonfinite input", "[NXImageProcessing][Issue1874][OtsuMultipleThresholdsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const auto inputPath = recon_test::BuildImageFromPattern<float64>(
      dataStructure, 6, 1, 1, {0, 2, 4, std::numeric_limits<float64>::quiet_NaN(), -std::numeric_limits<float64>::infinity(), std::numeric_limits<float64>::infinity()});
  const Float64ArrayType* inputPtr = nullptr;
  REQUIRE_NOTHROW(inputPtr = &dataStructure.getDataRefAs<Float64ArrayType>(inputPath));
  const std::atomic_bool shouldCancel{false};
  const image_processing::OtsuImageOptions options{.number_of_bins = 3, .number_of_thresholds = 2, .label_offset = 7};
  const auto histogramResult = image_processing::ComputeOtsuHistogram(inputPtr->getDataStoreRef(), static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(histogramResult);
  REQUIRE(histogramResult.value().histogram_data.counts == std::vector<usize>{1, 1, 1});
  // Three bins and two thresholds have exactly one possible split: each finite intensity gets its own class.
  auto args = OtsuArguments(inputPath);
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfHistogramBins_Key, std::make_any<uint32>(3));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfThresholds_Key, std::make_any<uint8>(2));
  const OtsuMultipleThresholdsImageFilter filter;
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().empty());
  RequireOtsuLabels(dataStructure, inputPath, {7, 8, 9, std::nullopt, std::nullopt, std::nullopt});
}
// NOLINTEND(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while)

// NOLINTBEGIN(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while) Catch2 and simplnx assertion macros trigger these checks.
TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: first centroid may equal minimum with usable two-bin separation",
          "[NXImageProcessing][Issue1874][OtsuMultipleThresholdsImageFilter][OtsuCentroidSafeRed]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const bool midpoint = GENERATE(false, true);
  REQUIRE(std::numeric_limits<float64>::is_iec559);
  REQUIRE(std::numeric_limits<float64>::radix == 2);
  REQUIRE(std::numeric_limits<float64>::digits == 53);
  constexpr float64 k_Epsilon = std::numeric_limits<float64>::epsilon();
  constexpr float64 k_Minimum = 1.0;
  constexpr float64 k_Maximum = 1.0 + (2.0 * k_Epsilon);
  REQUIRE(k_Maximum > k_Minimum);
  REQUIRE(k_Maximum - k_Minimum == 2.0 * k_Epsilon);
  REQUIRE(k_Minimum + k_Epsilon > k_Minimum);
  REQUIRE(k_Minimum + k_Epsilon < k_Maximum);
  REQUIRE(k_Minimum + (0.5 * k_Epsilon) == k_Minimum);
  REQUIRE(k_Maximum + ((k_Maximum - k_Minimum) / 200.0) == k_Maximum);

  DataStructure dataStructure;
  const auto inputPath = recon_test::BuildImageFromPattern<float64>(dataStructure, 2, 1, 1, {k_Minimum, k_Maximum});
  const Float64ArrayType* inputPtr = nullptr;
  REQUIRE_NOTHROW(inputPtr = &dataStructure.getDataRefAs<Float64ArrayType>(inputPath));
  REQUIRE(inputPtr->getTupleShape() == ShapeType{1, 1, 2});
  REQUIRE(inputPtr->getComponentShape() == ShapeType{1});
  const std::atomic_bool shouldCancel{false};
  const image_processing::OtsuImageOptions options{.number_of_bins = 2, .return_bin_midpoint = midpoint};
  const auto histogramResult = image_processing::ComputeOtsuHistogram(inputPtr->getDataStoreRef(), static_cast<const AbstractDataStore<uint8>*>(nullptr), options, shouldCancel);
  // Binary64 centroids are [minimum, maximum], with one finite, distinct split. Rejecting the first centroid is incorrect.
  SIMPLNX_RESULT_REQUIRE_VALID(histogramResult);
  REQUIRE(histogramResult.value().histogram_data.counts == std::vector<usize>{1, 1});

  auto args = OtsuArguments(inputPath);
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_LabelOffset_Key, std::make_any<uint8>(0));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_ReturnBinMidpoint_Key, std::make_any<bool>(midpoint));
  const OtsuMultipleThresholdsImageFilter filter;
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const IDataArray* outputPtr = nullptr;
  REQUIRE_NOTHROW(outputPtr = &dataStructure.getDataRefAs<IDataArray>(inputPath.replaceName("Output")));
  REQUIRE(outputPtr->getDataType() == DataType::uint8);
  REQUIRE(outputPtr->getTupleShape() == ShapeType{1, 1, 2});
  REQUIRE(outputPtr->getComponentShape() == ShapeType{1});
  RequireOtsuLabels(dataStructure, inputPath, {0, 1});
}
// NOLINTEND(bugprone-chained-comparison,cppcoreguidelines-avoid-do-while)

// NOLINTBEGIN(bugprone-chained-comparison) Catch2 comparison decomposition triggers this check.
TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: resident integration Otsu excluded labels preserve class measurements",
          "[NXImageProcessing][ImageFilterIntegration][Issue1874][OtsuMultipleThresholdsImageFilter]")
{
  (void)Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const image_integration::StoreExpectation expectedStore{IDataStore::StoreType::InMemory};
  const auto nan = std::numeric_limits<float64>::quiet_NaN();
  const auto inf = std::numeric_limits<float64>::infinity();
  const std::vector<float64> original{0, 4, inf, 4, nan, -inf, 0};
  const ShapeType shape{1, 1, original.size()};
  DataStructure dataStructure;
  const auto input = ip_test::BuildScalarValuesImage<float64>(dataStructure, original);
  const OtsuMultipleThresholdsImageFilter filter;
  auto args = image_integration::ImageArguments(filter, input, "Classes");
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfHistogramBins_Key, std::make_any<uint32>(2));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_NumberOfThresholds_Key, std::make_any<uint8>(1));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_LabelOffset_Key, std::make_any<uint8>(7));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskedLabel_Key, std::make_any<uint8>(255));
  const auto mask = CreateOtsuMask(dataStructure, std::array<uint8, 7>{1, 1, 0, 1, 0, 0, 1});
  REQUIRE(image_integration::Read<uint8>(dataStructure, mask, ShapeType{7}, expectedStore) == std::vector<uint8>{1, 1, 0, 1, 0, 0, 1});
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_UseMaskArray_Key, std::make_any<bool>(true));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(mask));
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().empty());
  const auto classes = input.replaceName("Classes");
  REQUIRE(image_integration::Read<uint8>(dataStructure, classes, shape, expectedStore) == std::vector<uint8>{7, 8, 255, 8, 255, 255, 7});
  const auto selected = image_integration::Select(dataStructure, classes, 8, 8, "DesiredClass");
  REQUIRE(image_integration::Read<uint8>(dataStructure, selected, shape, expectedStore) == std::vector<uint8>{0, 1, 0, 1, 0, 0, 0});
  const auto components = image_integration::Components(dataStructure, selected, "Components");
  REQUIRE(image_integration::Read<uint32>(dataStructure, components, shape, expectedStore) == std::vector<uint32>{0, 1, 0, 2, 0, 0, 0});
  const auto validity = image_integration::Select(dataStructure, classes, 7, 8, "Validity");
  REQUIRE(image_integration::Read<uint8>(dataStructure, validity, shape, expectedStore) == std::vector<uint8>{1, 1, 0, 1, 0, 0, 1});
  const auto fraction = image_integration::ComputeMaskedMean(dataStructure, selected, validity);
  REQUIRE(image_integration::Read<float32>(dataStructure, fraction, {1}, expectedStore) == std::vector<float32>{0.5F});
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
// NOLINTEND(bugprone-chained-comparison)

TEMPLATE_TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: every scalar input type accepts a nonzero UInt8 mask", "[NXImageProcessing][OtsuMultipleThresholdsImageFilter]", int8, uint8,
                   int16, uint16, int32, uint32, int64, uint64, float32, float64)
{
  DataStructure dataStructure;
  const auto input = ip_test::BuildScalarValuesImage<TestType>(dataStructure, {0, 4, 99});
  const auto mask = CreateOtsuMask(dataStructure, std::array<uint8, 3>{2, 255, 0});
  auto args = OtsuArguments(input);
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_UseMaskArray_Key, std::make_any<bool>(true));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(mask));
  const auto result = OtsuMultipleThresholdsImageFilter().execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().empty());
  RequireOtsuLabels(dataStructure, input, {7, 8, 255});
}

TEST_CASE("NXImageProcessing::OtsuMultipleThresholdsImageFilter: eight-pixel masked image matches the manual fixture", "[NXImageProcessing][OtsuMultipleThresholdsImageFilter]")
{
  DataStructure dataStructure;
  const auto infinity = std::numeric_limits<float32>::infinity();
  const auto input = ip_test::BuildScalarValuesImage<float32>(dataStructure, {0, 4, std::numeric_limits<float32>::quiet_NaN(), infinity, 0, 4, 0, -infinity});
  auto args = OtsuArguments(input);
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_UseMaskArray_Key, std::make_any<bool>(true));
  args.insertOrAssign(OtsuMultipleThresholdsImageFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(CreateOtsuMask(dataStructure, std::array<uint8, 8>{1, 1, 0, 0, 1, 1, 0, 0})));
  const auto result = OtsuMultipleThresholdsImageFilter().execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().empty());
  RequireOtsuLabels(dataStructure, input, {7, 8, 255, 255, 7, 8, 255, 255});
}
