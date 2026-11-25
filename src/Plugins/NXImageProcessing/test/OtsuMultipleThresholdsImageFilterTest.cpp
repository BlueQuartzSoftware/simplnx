#include "ItkGoldenTestUtils.hpp"
#include "UnaryFilterTestUtils.hpp"

#include "NXImageProcessing/Filters/OtsuMultipleThresholdsImageFilter.hpp"

#include "simplnx/Core/Application.hpp"
#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <any>
#include <array>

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
