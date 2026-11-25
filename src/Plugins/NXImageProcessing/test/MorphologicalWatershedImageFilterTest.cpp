#include "ItkGoldenTestUtils.hpp"
#include "ReconstructionFilterTestUtils.hpp"
#include "WatershedPreflightTestUtils.hpp"

#include "NXImageProcessing/Filters/MorphologicalWatershedImageFilter.hpp"

#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/EmptyDataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Filter/IParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingFilterUtilities.hpp"

// ITK-free composite: HMinima -> RegionalMinima -> ConnectedComponent -> FAH flood.

#include <catch2/catch.hpp>

#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace nx::core;
namespace rt = recon_test;

namespace
{
using WsFilterType = MorphologicalWatershedImageFilter;

// Sets the standard geom/input/output keys + Level/MarkWatershedLine/FullyConnected on a shared Arguments, runs
// preflight + execute, and requires both succeed.
void RunWatershed(IFilter& filter, DataStructure& dataStructure, const DataPath& inputPath, float64 level, bool markWatershedLine, bool fullyConnected, const std::string& outputName = "Output")
{
  const DataPath geomPath = inputPath.getParent().getParent();
  Arguments args;
  args.insertOrAssign(WsFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(WsFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(WsFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>(outputName));
  args.insertOrAssign(WsFilterType::k_Level_Key, std::make_any<float64>(level));
  args.insertOrAssign(WsFilterType::k_MarkWatershedLine_Key, std::make_any<bool>(markWatershedLine));
  args.insertOrAssign(WsFilterType::k_FullyConnected_Key, std::make_any<bool>(fullyConnected));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
}

} // namespace

// -----------------------------------------------------------------------------
// (2) Preflight guards: a multi-component input is rejected; a valid scalar input (of ANY numeric
//     type, incl. float) produces a FIXED uint32 output array (AlwaysUInt32).
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::MorphologicalWatershedImageFilter: preflight guards", "[NXImageProcessing][MorphologicalWatershedImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  SECTION("multi-component rejected")
  {
    DataStructure dataStructure;
    const DataPath scalarPath = rt::BuildImageFromPattern<int32>(dataStructure, 6, 6, 1, std::vector<int32>(36, 0));
    const DataPath vecPath({"Image Geometry", "CellData", "Vec"});
    auto vecStore = data_store_utilities::CreateDataStore<int32>(dataStructure, vecPath, {1, 6, 6}, {3});
    const auto& cellAM = dataStructure.getDataRefAs<AttributeMatrix>(DataPath({"Image Geometry", "CellData"}));
    DataArray<int32>::Create(dataStructure, "Vec", vecStore, cellAM.getId());
    const DataPath geomPath = vecPath.getParent().getParent();
    WsFilterType filter;
    Arguments args;
    args.insertOrAssign(WsFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
    args.insertOrAssign(WsFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(vecPath));
    args.insertOrAssign(WsFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(WsFilterType::k_Level_Key, std::make_any<float64>(0.0));
    args.insertOrAssign(WsFilterType::k_MarkWatershedLine_Key, std::make_any<bool>(true));
    args.insertOrAssign(WsFilterType::k_FullyConnected_Key, std::make_any<bool>(false));
    const auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().front().code == filter_parameter::constants::k_ValidateTupleShapeValue);
  }
  SECTION("scalar input creates a uint32 output")
  {
    DataStructure dataStructure;
    const std::vector<float32> field = rt::MakePlateauPattern<float32>(12, 12, 1);
    const DataPath inputPath = rt::BuildImageFromPattern<float32>(dataStructure, 12, 12, 1, field);
    WsFilterType filter;
    RunWatershed(filter, dataStructure, inputPath, /*level=*/0.0, /*markWatershedLine=*/true, /*fullyConnected=*/false);
    const DataPath outputPath({"Image Geometry", "CellData", "Output"});
    REQUIRE(dataStructure.getDataRefAs<IDataArray>(outputPath).getDataType() == DataType::uint32);
  }
}

// -----------------------------------------------------------------------------
// (5) Preflight RAM-fit guard: ValidateWatershedFitsInMemory hard-errors (with the code this filter passes, -79042)
//     for an absurd tuple count whose working set exceeds ANY machine's RAM, WITHOUT allocating an array; a small
//     tuple count is accepted on the test machine. No specific available-RAM number is asserted -- only that an absurd
//     size is rejected and a plausibly-small size is accepted.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::MorphologicalWatershedImageFilter: preflight RAM-fit guard", "[NXImageProcessing][MorphologicalWatershedImageFilter]")
{
  // ~1e11 voxels * >=11 bytes/voxel ~= 1.1 TB working set: larger than any machine's RAM, so it must be rejected with
  // this filter's memory code (-79042). The guard is a pure numeric estimate -- nothing is allocated. The ERROR takes
  // precedence over the OOC warning, so inputIsOutOfCore is irrelevant here.
  const Result<OutputActions> tooLarge = image_processing::ValidateWatershedFitsInMemory(DataType::int16, static_cast<usize>(100'000'000'000ULL), /*inputIsOutOfCore=*/true, -79042, -79044);
  SIMPLNX_RESULT_REQUIRE_INVALID(tooLarge);
  REQUIRE(tooLarge.errors().front().code == -79042);

  // A tiny volume trivially fits on any test machine. In-core input: accepted with NO warning (RAM is the expected
  // backing -- no surprise to report).
  const Result<OutputActions> tinyInCore = image_processing::ValidateWatershedFitsInMemory(DataType::int16, static_cast<usize>(64), /*inputIsOutOfCore=*/false, -79042, -79044);
  SIMPLNX_RESULT_REQUIRE_VALID(tinyInCore);
  REQUIRE(tinyInCore.warnings().empty());

  // Same tiny volume, but the input is stored out-of-core: still VALID (it fits), yet now carries the OOC-override
  // warning with this filter's warning code (-79044) -- watershed will load its working set into RAM regardless.
  const Result<OutputActions> tinyOoc = image_processing::ValidateWatershedFitsInMemory(DataType::int16, static_cast<usize>(64), /*inputIsOutOfCore=*/true, -79042, -79044);
  SIMPLNX_RESULT_REQUIRE_VALID(tinyOoc);
  REQUIRE(tinyOoc.warnings().size() == 1);
  REQUIRE(tinyOoc.warnings().front().code == -79044);
}

// -----------------------------------------------------------------------------
// (4) FromSIMPLJson: the legacy SIMPL parameter set (Level + the two bools + geom/array/name) round-trips onto the
//     new filter's Arguments.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::MorphologicalWatershedImageFilter: FromSIMPLJson", "[NXImageProcessing][MorphologicalWatershedImageFilter]")
{
  const nlohmann::json json = {{"Level", 4.5},
                               {"MarkWatershedLine", false},
                               {"FullyConnected", true},
                               {"SelectedCellArrayPath", {{"Data Container Name", "Image Geometry"}, {"Attribute Matrix Name", "CellData"}, {"Data Array Name", "Input"}}},
                               {"NewCellArrayName", "Watershed"}};

  Result<Arguments> result = MorphologicalWatershedImageFilter::FromSIMPLJson(json);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  const Arguments& args = result.value();
  REQUIRE(args.value<float64>(MorphologicalWatershedImageFilter::k_Level_Key) == 4.5);
  REQUIRE(args.value<bool>(MorphologicalWatershedImageFilter::k_MarkWatershedLine_Key) == false);
  REQUIRE(args.value<bool>(MorphologicalWatershedImageFilter::k_FullyConnected_Key) == true);
  REQUIRE(args.value<DataPath>(MorphologicalWatershedImageFilter::k_InputImageGeomPath_Key) == DataPath({"Image Geometry"}));
  REQUIRE(args.value<DataPath>(MorphologicalWatershedImageFilter::k_InputImageDataPath_Key) == DataPath({"Image Geometry", "CellData", "Input"}));
  REQUIRE(args.value<std::string>(MorphologicalWatershedImageFilter::k_OutputImageArrayName_Key) == "Watershed");
}

// -----------------------------------------------------------------------------
// ITK-sourced real-image golden -- duplicates ITKMorphologicalWatershedImageTest.cpp on OUR ITK-free filter
// (cthead1-grad-mag.nrrd input). Output is a FIXED uint32 label image (AlwaysUInt32Type); the DURABLE golden is
// md5-validity-first (plan Sec.4). The helper pins ForceInCore.
//   defaults: filter defaults (Level 0.0, MarkWatershedLine true, FullyConnected false -- identical vs legacy ITK).
//   level_1:  Level = 1.0, MarkWatershedLine = false.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::MorphologicalWatershedImageFilter: ITK real-image golden (defaults)", "[NXImageProcessing][ItkGolden][MorphologicalWatershedImageFilter]")
{
  rt::RunReconstructionMd5ItkGolden<MorphologicalWatershedImageFilter>("cthead1-grad-mag.nrrd", "406079d7904d4e9ab0b5f29f7a3a1ea8");
}

TEST_CASE("NXImageProcessing::MorphologicalWatershedImageFilter: ITK real-image golden (level_1)", "[NXImageProcessing][ItkGolden][MorphologicalWatershedImageFilter]")
{
  rt::RunReconstructionMd5ItkGolden<MorphologicalWatershedImageFilter>("cthead1-grad-mag.nrrd", "a204ce7cf8ec4e7bc6538f0515a8910e", [](Arguments& args) {
    args.insertOrAssign(MorphologicalWatershedImageFilter::k_Level_Key, std::make_any<float64>(1.0));
    args.insertOrAssign(MorphologicalWatershedImageFilter::k_MarkWatershedLine_Key, std::make_any<bool>(false));
  });
}

TEST_CASE("NXImageProcessing::MorphologicalWatershedImageFilter: preflight rejects missing temporary provider", "[NXImageProcessing][MorphologicalWatershedImageFilter]")
{
  unit_test::LoadPlugins();
  const auto application = Application::GetOrCreateInstance();
  auto& collection = application->getIOCollection();
  const DataIOCollection::MapType originalManagers(collection.begin(), collection.end());
  const bool originalTemporaryCapability = collection.hasTemporaryRecordStoreCapability();
  const bool originalSortCapability = collection.hasExternalSortCapability();
  const bool originalImportCapability = collection.anyManagerFinalizesImport();
  const auto originalNumericFormats = collection.getFormatNames();
  const auto originalDisplayNames = collection.getFormatDisplayNames();
  const std::string plannedFormat = "HDF5";
  REQUIRE(collection.getManager(plannedFormat) != nullptr);
  const auto originalInMemoryManager = collection.getManager(Preferences::k_InMemoryFormat.str());
  REQUIRE(originalInMemoryManager != nullptr);

  {
    watershed_preflight_test::ScopedMissingTemporaryProvider guard(collection);
    REQUIRE_FALSE(collection.hasTemporaryRecordStoreCapability());
    REQUIRE(collection.getManager(Preferences::k_InMemoryFormat.str()) == originalInMemoryManager);
    REQUIRE(collection.hasDataStoreCreationFunction(plannedFormat));

    DataStructure dataStructure;
    const DataPath geomPath({"Planned Image"});
    const auto cellPath = geomPath.createChildPath("CellData");
    const auto inputPath = cellPath.createChildPath("Grayscale");
    const auto outputPath = cellPath.createChildPath("Output");
    const ShapeType tupleShape{1, 2, 3};
    const ShapeType componentShape{1};
    auto* imageGeomPtr = ImageGeom::Create(dataStructure, geomPath.getTargetName());
    REQUIRE(imageGeomPtr != nullptr);
    imageGeomPtr->setDimensions({3, 2, 1});
    REQUIRE(imageGeomPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());
    REQUIRE(imageGeomPtr->setOrigin({0.0F, 0.0F, 0.0F}).valid());
    auto* cellDataPtr = AttributeMatrix::Create(dataStructure, cellPath.getTargetName(), tupleShape, imageGeomPtr->getId());
    REQUIRE(cellDataPtr != nullptr);
    imageGeomPtr->setCellData(*cellDataPtr);

    // HDF5 identifies a registered metadata-only format here. The input contains no HDF5 values.
    auto inputStoreResult = EmptyDataStore<int16>::Create(tupleShape, componentShape, plannedFormat);
    SIMPLNX_RESULT_REQUIRE_VALID(inputStoreResult);
    const auto* inputStorePtr = inputStoreResult.value().get();
    auto* inputArrayPtr = Int16ArrayType::Create(dataStructure, inputPath.getTargetName(), std::move(inputStoreResult.value()), cellDataPtr->getId());
    REQUIRE(inputArrayPtr != nullptr);

    const auto checkInput = [&] {
      REQUIRE(dataStructure.getDataAs<Int16ArrayType>(inputPath) == inputArrayPtr);
      REQUIRE(inputArrayPtr->getIDataStore() == inputStorePtr);
      REQUIRE(inputArrayPtr->getDataType() == DataType::int16);
      REQUIRE(inputArrayPtr->getTupleShape() == tupleShape);
      REQUIRE(inputArrayPtr->getComponentShape() == componentShape);
      REQUIRE(inputArrayPtr->getStoreType() == IDataStore::StoreType::Empty);
      REQUIRE(inputStorePtr->getPlannedStoreType() == IDataStore::StoreType::OutOfCore);
      REQUIRE(inputArrayPtr->getDataFormat() == plannedFormat);
    };
    checkInput();
    REQUIRE(dataStructure.getData(outputPath) == nullptr);
    const auto originalIds = dataStructure.getAllDataObjectIds();

    WsFilterType filter;
    Arguments args;
    args.insertOrAssign(WsFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
    args.insertOrAssign(WsFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(WsFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>(outputPath.getTargetName()));
    args.insertOrAssign(WsFilterType::k_Level_Key, std::make_any<float64>(0.0));
    args.insertOrAssign(WsFilterType::k_MarkWatershedLine_Key, std::make_any<bool>(true));
    args.insertOrAssign(WsFilterType::k_FullyConnected_Key, std::make_any<bool>(false));
    const auto result = filter.preflight(dataStructure, args);
    REQUIRE(result.output_actions.invalid());
    REQUIRE(result.output_actions.errors().size() == 1);
    REQUIRE(result.output_actions.errors().front().code == -79048);
    REQUIRE(result.output_actions.errors().front().message.find(inputPath.toString()) != std::string::npos);
    REQUIRE(result.output_actions.warnings().empty());
    REQUIRE(dataStructure.getData(outputPath) == nullptr);
    REQUIRE(dataStructure.getAllDataObjectIds() == originalIds);
    checkInput();
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }

  const DataIOCollection::MapType restoredManagers(collection.begin(), collection.end());
  REQUIRE(restoredManagers == originalManagers);
  REQUIRE(collection.hasTemporaryRecordStoreCapability() == originalTemporaryCapability);
  REQUIRE(collection.hasExternalSortCapability() == originalSortCapability);
  REQUIRE(collection.anyManagerFinalizesImport() == originalImportCapability);
  REQUIRE(collection.getFormatNames() == originalNumericFormats);
  REQUIRE(collection.getFormatDisplayNames() == originalDisplayNames);
}
