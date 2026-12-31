#include "SimplnxCore/Filters/AlignSectionsFeatureCentroidFilter.hpp"
#include "SimplnxCore/Filters/AlignSectionsListFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/NumberBounds.hpp"
#include "simplnx/UnitTest/CellTupleCountTest.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <catch2/catch.hpp>

#include <array>
#include <cmath>
#include <filesystem>

namespace fs = std::filesystem;
using namespace nx::core;

TEST_CASE("SimplnxCore::AlignSectionsFeatureCentroidFilter: Algorithm Test", "[Reconstruction][AlignSectionsFeatureCentroidFilter]")
{
  const DataPath kExemplarShiftsPath = constants::k_ExemplarDataContainerPath.createChildPath("Exemplar Shifts");

  unit_test::LoadPlugins();

  // SIMPLNX_TEST_ALGORITHM_PATH selects the in-core and OOC scenarios for this test.
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "align_sections_feature_centroids.tar.gz", "align_sections_feature_centroids");

  // Load the exemplar before the selected algorithm scenario.
  auto exemplarFilePath = fs::path(fmt::format("{}/align_sections_feature_centroids/6_6_align_sections_feature_centroids.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(exemplarFilePath);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(constants::k_MaskArrayPath));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(constants::k_MaskArrayPath));

  // Execute the alignment with a fixed reference slice.
  {
    AlignSectionsFeatureCentroidFilter filter;

    Arguments args;
    args.insertOrAssign(AlignSectionsFeatureCentroidFilter::k_UseReferenceSlice_Key, std::make_any<bool>(true));
    args.insertOrAssign(AlignSectionsFeatureCentroidFilter::k_ReferenceSlice_Key, std::make_any<int32>(0));
    args.insertOrAssign(AlignSectionsFeatureCentroidFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(constants::k_MaskArrayPath));
    args.insertOrAssign(AlignSectionsFeatureCentroidFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(constants::k_DataContainerPath));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
  }

  unit_test::CompareExemplarToGeneratedData(dataStructure, dataStructure, constants::k_CellAttributeMatrix, constants::k_ExemplarDataContainer);

// The optional output supports manual inspection of the aligned result.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fmt::format("{}/align_sections_feature_centroid.dream3d", unit_test::k_BinaryTestOutputDir));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::AlignSectionsFeatureCentroidFilter: output test", "[Reconstruction][AlignSectionsFeatureCentroidFilter]")
{
  const std::string kCentroidsName = "Centroids";

  unit_test::LoadPlugins();

  // SIMPLNX_TEST_ALGORITHM_PATH selects the in-core and OOC scenarios for this test.
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "align_sections_feature_centroids.tar.gz", "align_sections_feature_centroids");

  // Load the baseline before the selected algorithm scenario.
  auto baselineFilePath = fs::path(fmt::format("{}/align_sections_feature_centroids/6_6_align_sections_feature_centroids.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baselineFilePath);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(constants::k_MaskArrayPath));
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(constants::k_MaskArrayPath));

  // Execute the alignment and retain its diagnostic shift arrays.
  {
    AlignSectionsFeatureCentroidFilter filter;

    Arguments args;
    args.insertOrAssign(AlignSectionsFeatureCentroidFilter::k_UseReferenceSlice_Key, std::make_any<bool>(true));
    args.insertOrAssign(AlignSectionsFeatureCentroidFilter::k_ReferenceSlice_Key, std::make_any<int32>(0));
    args.insertOrAssign(AlignSectionsFeatureCentroidFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(constants::k_MaskArrayPath));
    args.insertOrAssign(AlignSectionsFeatureCentroidFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(constants::k_DataContainerPath));

    args.insertOrAssign(AlignSectionsFeatureCentroidFilter::k_StoreAlignmentShifts_Key, std::make_any<bool>(true));
    args.insertOrAssign(AlignSectionsFeatureCentroidFilter::k_AlignmentAMName_Key, std::make_any<std::string>(constants::k_AlignmentAMName));
    args.insertOrAssign(AlignSectionsFeatureCentroidFilter::k_SlicesArrayName_Key, std::make_any<std::string>(constants::k_SlicesArrayName));
    args.insertOrAssign(AlignSectionsFeatureCentroidFilter::k_RelativeShiftsArrayName_Key, std::make_any<std::string>(constants::k_RelativeShiftsArrayName));
    args.insertOrAssign(AlignSectionsFeatureCentroidFilter::k_CumulativeShiftsArrayName_Key, std::make_any<std::string>(constants::k_CumulativeShiftsArrayName));
    args.insertOrAssign(AlignSectionsFeatureCentroidFilter::k_CentroidsArrayName_Key, std::make_any<std::string>(kCentroidsName));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
  }

  // Load the expected shift arrays from the output exemplar.
  auto exemplarFilePath = fs::path(fmt::format("{}/align_sections_feature_centroids/output_align_sections_feature_centroids.dream3d", unit_test::k_TestFilesDir));
  DataStructure exemplarDataStructure = unit_test::LoadDataStructure(exemplarFilePath);

  const DataPath alignmentAMPath = constants::k_DataContainerPath.createChildPath(constants::k_AlignmentAMName);

  const DataPath slicesPath = alignmentAMPath.createChildPath(constants::k_SlicesArrayName);
  REQUIRE_NOTHROW(exemplarDataStructure.getDataRefAs<IDataArray>(slicesPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(slicesPath));
  unit_test::CompareDataArrays<uint32>(exemplarDataStructure.getDataRefAs<IDataArray>(slicesPath), dataStructure.getDataRefAs<IDataArray>(slicesPath));

  const DataPath relativeShiftsPath = alignmentAMPath.createChildPath(constants::k_RelativeShiftsArrayName);
  {
    // The exemplar stores reference-relative values in Relative Shifts. Derive the expected slice-to-slice values from
    // its Cumulative Shifts instead.
    const DataPath exemplarCumulativePath = alignmentAMPath.createChildPath(constants::k_CumulativeShiftsArrayName);
    REQUIRE_NOTHROW(exemplarDataStructure.getDataRefAs<Int64ArrayType>(exemplarCumulativePath));
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int64ArrayType>(relativeShiftsPath));
    const auto& exemplarCumulative = exemplarDataStructure.getDataRefAs<Int64ArrayType>(exemplarCumulativePath);
    const auto& relative = dataStructure.getDataRefAs<Int64ArrayType>(relativeShiftsPath);
    REQUIRE(relative.getTupleShape() == exemplarCumulative.getTupleShape());
    REQUIRE(relative.getNumberOfComponents() == 2);
    REQUIRE(exemplarCumulative.getNumberOfComponents() == 2);
    REQUIRE(relative.getNumberOfTuples() > 0);
    REQUIRE(relative[0] == 0);
    REQUIRE(relative[1] == 0);
    for(usize iter = 1; iter < relative.getNumberOfTuples(); iter++)
    {
      for(usize component = 0; component < 2; component++)
      {
        CAPTURE(iter, component);
        const usize index = iter * 2 + component;
        REQUIRE(relative[index] == exemplarCumulative[index] - exemplarCumulative[index - 2]);
      }
    }
  }

  const DataPath cumulativeShiftsPath = alignmentAMPath.createChildPath(constants::k_CumulativeShiftsArrayName);
  REQUIRE_NOTHROW(exemplarDataStructure.getDataRefAs<IDataArray>(cumulativeShiftsPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(cumulativeShiftsPath));
  unit_test::CompareDataArrays<int64>(exemplarDataStructure.getDataRefAs<IDataArray>(cumulativeShiftsPath), dataStructure.getDataRefAs<IDataArray>(cumulativeShiftsPath));

  const DataPath centroidsPath = alignmentAMPath.createChildPath(kCentroidsName);
  REQUIRE_NOTHROW(exemplarDataStructure.getDataRefAs<IDataArray>(centroidsPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(centroidsPath));
  unit_test::CompareDataArrays<float32>(exemplarDataStructure.getDataRefAs<IDataArray>(centroidsPath), dataStructure.getDataRefAs<IDataArray>(centroidsPath));

// The optional output supports manual inspection of the aligned result.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fmt::format("{}/output_align_sections_feature_centroids.dream3d", unit_test::k_BinaryTestOutputDir));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::AlignSectionsFeatureCentroidFilter: Geometry cell tuple count", "[Reconstruction][AlignSectionsFeatureCentroidFilter][TupleCount]")
{
  using FilterType = AlignSectionsFeatureCentroidFilter;
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image");
  unit_test::SetGridDimensionsAndCellData(imageGeomPtr, {2, 3, 2}, {2, 3, 2});
  REQUIRE(imageGeomPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());

  // Matching arrays remain valid outside the geometry's Cell Attribute Matrix, with a different tuple shape.
  const usize tuples = GENERATE(usize{0}, usize{11}, usize{12}, usize{13});
  CAPTURE(tuples);
  const auto inputPath = unit_test::CreateCellTupleCountInput<uint8>(dataStructure, {tuples}, 0);

  FilterType filter;
  Arguments args;
  args.insertOrAssign(FilterType::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FilterType::k_MaskArrayPath_Key, std::make_any<DataPath>(inputPath));

  const auto result = filter.preflight(dataStructure, args);
  if(tuples == 12)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    unit_test::RequireCellTupleCountError(result.output_actions, -68071, inputPath, tuples, "'Image' has 12 cells");
  }
}

TEST_CASE("SimplnxCore::AlignSectionsFeatureCentroidFilter: Nonzero reference top slice", "[SimplnxCore][AlignSectionsFeatureCentroidFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const bool storeShifts = GENERATE(false, true);
  CAPTURE(scenario, storeShifts);
  unit_test::AlgorithmTestScope scope(scenario);
  using FilterType = AlignSectionsFeatureCentroidFilter;
  DataStructure dataStructure;
  auto* geomPtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(geomPtr != nullptr);
  geomPtr->setDimensions({3, 3, 4});
  REQUIRE(geomPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cells", ShapeType{4, 3, 3}, geomPtr->getId());
  REQUIRE(cellsPtr != nullptr);
  geomPtr->setCellData(*cellsPtr);
  auto* maskPtr = UInt8ArrayType::Create(dataStructure, "Mask", std::make_shared<DataStore<uint8>>(ShapeType{4, 3, 3}, ShapeType{1}, 0), cellsPtr->getId());
  REQUIRE(maskPtr != nullptr);
  maskPtr->fill(0);
  // One marked cell per slice: (1,1), (0,0), (1,1), (2,2) in ascending Z.
  // Reference index 1 counts from the top, so it is physical slice 2.
  // Centroid differences in descending Z are (+1,+1), (0,0), (-1,-1), (0,0).
  // Reading source at destination + shift must place all marks at (1,1).
  (*maskPtr)[4] = 1;
  (*maskPtr)[9] = 1;
  (*maskPtr)[22] = 1;
  (*maskPtr)[35] = 1;

  FilterType filter;
  Arguments args;
  args.insertOrAssign(FilterType::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FilterType::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Image", "Cells", "Mask"})));
  args.insertOrAssign(FilterType::k_UseReferenceSlice_Key, std::make_any<bool>(true));
  args.insertOrAssign(FilterType::k_ReferenceSlice_Key, std::make_any<int32>(1));
  args.insertOrAssign(FilterType::k_StoreAlignmentShifts_Key, std::make_any<bool>(storeShifts));
  args.insertOrAssign(FilterType::k_AlignmentAMName_Key, std::make_any<std::string>("Shifts"));
  args.insertOrAssign(FilterType::k_CumulativeShiftsArrayName_Key, std::make_any<std::string>("Cumulative"));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  for(usize z = 0; z < 4; z++)
  {
    for(usize xy = 0; xy < 9; xy++)
    {
      CAPTURE(z, xy);
      CHECK((*maskPtr)[(z * 9) + xy] == (xy == 4 ? 1 : 0));
    }
  }
  if(storeShifts)
  {
    const auto& slices = dataStructure.getDataRefAs<UInt32ArrayType>(DataPath({"Image", "Shifts", "Slice Indices"}));
    // Row 0 pairs the top slice (physical 3) with the reference (physical 2).
    CHECK(slices[0] == 3);
    CHECK(slices[1] == 2);
    const DataPath shiftsPath({"Image", "Shifts", "Cumulative"});
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int64ArrayType>(shiftsPath));
    const auto& shifts = dataStructure.getDataRefAs<Int64ArrayType>(shiftsPath);
    const DataPath relativePath({"Image", "Shifts", "Relative Shifts"});
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int64ArrayType>(relativePath));
    const auto& relative = dataStructure.getDataRefAs<Int64ArrayType>(relativePath);
    const std::array<int64, 4> expectedShifts = {1, 0, -1, 0};
    // Row 0 has no previous row, so its relative shift equals its cumulative shift.
    const std::array<int64, 4> expectedRelative = {1, -1, -1, 1};
    for(usize iter = 0; iter < 4; iter++)
    {
      CAPTURE(iter);
      CHECK(shifts[iter * 2] == expectedShifts[iter]);
      CHECK(shifts[(iter * 2) + 1] == expectedShifts[iter]);
      CHECK(relative[iter * 2] == expectedRelative[iter]);
      CHECK(relative[(iter * 2) + 1] == expectedRelative[iter]);
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::AlignSectionsFeatureCentroidFilter: Empty slices", "[SimplnxCore][AlignSectionsFeatureCentroidFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const bool storeShifts = GENERATE(false, true);
  const int emptyCase = GENERATE(0, 1, 2); // Empty top, middle, or fixed reference.
  const bool useReference = emptyCase != 1;
  CAPTURE(scenario, storeShifts, emptyCase);
  unit_test::AlgorithmTestScope scope(scenario);
  using FilterType = AlignSectionsFeatureCentroidFilter;
  DataStructure dataStructure;
  auto* geomPtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(geomPtr != nullptr);
  geomPtr->setDimensions({3, 3, 4});
  REQUIRE(geomPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cells", ShapeType{4, 3, 3}, geomPtr->getId());
  REQUIRE(cellsPtr != nullptr);
  geomPtr->setCellData(*cellsPtr);
  auto* maskPtr = UInt8ArrayType::Create(dataStructure, "Mask", std::make_shared<DataStore<uint8>>(ShapeType{4, 3, 3}, ShapeType{1}, 0), cellsPtr->getId());
  REQUIRE(maskPtr != nullptr);
  maskPtr->fill(0);
  // Descending-Z centroids are (2,2), (1,1), (0,0), (1,1) before removing a mark.
  // Empty top with reference 1: offsets [0,0,-1,0]. Empty reference: all offsets 0.
  // Empty middle (index 2), consecutive: relative [0,-1,0,0], cumulative [0,-1,-1,-1].
  // Both axes have the same values. A zero relative shift preserves the previous cumulative shift.
  std::array<int64, 4> expectedShifts{};
  // Relative shifts are slice-to-slice differences of the cumulative shifts: [0,0,-1,1] for an empty top.
  std::array<int64, 4> expectedRelative{};
  usize emptyZ = 2;
  if(emptyCase == 0)
  {
    expectedShifts = {0, 0, -1, 0};
    expectedRelative = {0, 0, -1, 1};
    emptyZ = 3;
  }
  else if(emptyCase == 1)
  {
    expectedShifts = {0, -1, -1, -1};
    expectedRelative = {0, -1, 0, 0};
    emptyZ = 1;
  }
  const std::array<usize, 4> markXY = {4, 0, 4, 8};
  for(usize z = 0; z < 4; z++)
  {
    if(z != emptyZ)
    {
      (*maskPtr)[z * 9 + markXY[z]] = 1;
    }
  }
  // A separate marker makes the empty slice's applied shift observable without diagnostics.
  auto* valuesPtr = Int32ArrayType::Create(dataStructure, "Values", std::make_shared<DataStore<int32>>(ShapeType{4, 3, 3}, ShapeType{1}, 0), cellsPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  valuesPtr->fill(0);
  for(usize z = 0; z < 4; z++)
  {
    (*valuesPtr)[z * 9 + 4] = 7;
  }

  FilterType filter;
  Arguments args;
  args.insertOrAssign(FilterType::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FilterType::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Image", "Cells", "Mask"})));
  args.insertOrAssign(FilterType::k_UseReferenceSlice_Key, std::make_any<bool>(useReference));
  args.insertOrAssign(FilterType::k_ReferenceSlice_Key, std::make_any<int32>(1));
  args.insertOrAssign(FilterType::k_StoreAlignmentShifts_Key, std::make_any<bool>(storeShifts));
  args.insertOrAssign(FilterType::k_AlignmentAMName_Key, std::make_any<std::string>("Shifts"));
  args.insertOrAssign(FilterType::k_CumulativeShiftsArrayName_Key, std::make_any<std::string>("Cumulative"));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto result = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  for(usize z = 0; z < 4; z++)
  {
    const int64 shift = expectedShifts[3 - z];
    for(usize xy = 0; xy < 9; xy++)
    {
      CAPTURE(z, xy);
      const int64 sourceX = static_cast<int64>(xy % 3) + shift;
      const int64 sourceY = static_cast<int64>(xy / 3) + shift;
      CHECK((*valuesPtr)[z * 9 + xy] == (sourceX == 1 && sourceY == 1 ? 7 : 0));
    }
  }
  if(storeShifts)
  {
    const DataPath shiftsPath({"Image", "Shifts", "Cumulative"});
    const DataPath relativePath({"Image", "Shifts", "Relative Shifts"});
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int64ArrayType>(shiftsPath));
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int64ArrayType>(relativePath));
    const auto& shifts = dataStructure.getDataRefAs<Int64ArrayType>(shiftsPath);
    const auto& relative = dataStructure.getDataRefAs<Int64ArrayType>(relativePath);
    for(usize iter = 0; iter < 4; iter++)
    {
      CAPTURE(iter);
      for(usize axis = 0; axis < 2; axis++)
      {
        CHECK(shifts[iter * 2 + axis] == expectedShifts[iter]);
        CHECK(relative[iter * 2 + axis] == expectedRelative[iter]);
      }
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::AlignSectionsFeatureCentroidFilter: Reference slice bounds", "[SimplnxCore][AlignSectionsFeatureCentroidFilter]")
{
  using FilterType = AlignSectionsFeatureCentroidFilter;
  const usize zDim = GENERATE(usize{1}, usize{3});
  const bool useReference = GENERATE(true, false);
  const bool atUpperBound = GENERATE(true, false);
  const bool storeShifts = GENERATE(false, true);
  // Z slices have exactly the integer indices 0 through Z-1. Z itself is not an index.
  const int32 reference = static_cast<int32>(atUpperBound ? zDim : zDim - 1);
  CAPTURE(zDim, useReference, reference, storeShifts);
  DataStructure dataStructure;
  auto* geomPtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(geomPtr != nullptr);
  geomPtr->setDimensions({3, 3, zDim});
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cells", ShapeType{zDim, 3, 3}, geomPtr->getId());
  REQUIRE(cellsPtr != nullptr);
  geomPtr->setCellData(*cellsPtr);
  REQUIRE(UInt8ArrayType::Create(dataStructure, "Mask", std::make_shared<DataStore<uint8>>(ShapeType{zDim, 3, 3}, ShapeType{1}, 0), cellsPtr->getId()) != nullptr);

  FilterType filter;
  Arguments args;
  args.insertOrAssign(FilterType::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FilterType::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Image", "Cells", "Mask"})));
  args.insertOrAssign(FilterType::k_UseReferenceSlice_Key, std::make_any<bool>(useReference));
  args.insertOrAssign(FilterType::k_ReferenceSlice_Key, std::make_any<int32>(reference));
  args.insertOrAssign(FilterType::k_StoreAlignmentShifts_Key, std::make_any<bool>(storeShifts));
  // Stop at preflight: invalid references must never reach the alignment algorithm.
  IFilter::PreflightResult result;
  REQUIRE_NOTHROW(result = filter.preflight(dataStructure, args));
  if(useReference && atUpperBound)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    const auto& error = result.output_actions.errors()[0];
    REQUIRE(error.code == -68073);
    CHECK(error.message.find(fmt::format("Reference Slice value ({}) is too large.", reference)) != std::string::npos);
    CHECK(error.message.find(fmt::format("Z dimension {}", zDim)) != std::string::npos);
    CHECK(error.message.find(fmt::format("0 to {}", zDim - 1)) != std::string::npos);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::AlignSectionsFeatureCentroidFilter: Reference slice relative shifts round trip", "[SimplnxCore][AlignSectionsFeatureCentroidFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  // Reference Slice counts rows from the top. Reference 0 is the top row, so its cumulative shift is zero.
  const int32 referenceSlice = GENERATE(0, 2);
  CAPTURE(scenario, referenceSlice);
  unit_test::AlgorithmTestScope scope(scenario);
  const DataPath imagePath({"Image"});
  const DataPath maskPath({"Image", "Cells", "Mask"});
  const DataPath valuesPath({"Image", "Cells", "Values"});
  const DataPath relativePath({"Image", "Alignment", "Relative"});
  const DataPath cumulativePath({"Image", "Alignment", "Cumulative"});
  const auto buildInput = [&]() {
    DataStructure data;
    auto* imagePtr = ImageGeom::Create(data, "Image");
    REQUIRE(imagePtr != nullptr);
    imagePtr->setDimensions({9, 9, 4});
    REQUIRE(imagePtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());
    imagePtr->setUnits(IGeometry::LengthUnit::Micrometer);
    auto* cellsPtr = AttributeMatrix::Create(data, "Cells", {4, 9, 9}, imagePtr->getId());
    REQUIRE(cellsPtr != nullptr);
    imagePtr->setCellData(*cellsPtr);
    auto* maskPtr = UInt8ArrayType::Create(data, "Mask", data_store_utilities::CreateDataStore<uint8>(data, maskPath, {4, 9, 9}, {1}), cellsPtr->getId());
    auto* valuesPtr = Int32ArrayType::Create(data, "Values", data_store_utilities::CreateDataStore<int32>(data, valuesPath, {4, 9, 9}, {1}), cellsPtr->getId());
    REQUIRE(maskPtr != nullptr);
    REQUIRE(valuesPtr != nullptr);
    maskPtr->fill(0);
    // Centroids in descending Z order: (3,3), (5,4), (4,6), (6,5).
    const std::array<usize, 4> x = {6, 4, 5, 3};
    const std::array<usize, 4> y = {5, 6, 4, 3};
    for(usize z = 0; z < 4; z++)
    {
      (*maskPtr)[z * 81 + y[z] * 9 + x[z]] = 1;
    }
    for(usize i = 0; i < valuesPtr->getSize(); i++)
    {
      (*valuesPtr)[i] = static_cast<int32>(i + 1);
    }
    return data;
  };
  auto data = buildInput();
  using FilterType = AlignSectionsFeatureCentroidFilter;
  Arguments args;
  args.insertOrAssign(FilterType::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(imagePath));
  args.insertOrAssign(FilterType::k_MaskArrayPath_Key, std::make_any<DataPath>(maskPath));
  args.insertOrAssign(FilterType::k_UseReferenceSlice_Key, std::make_any<bool>(true));
  args.insertOrAssign(FilterType::k_ReferenceSlice_Key, std::make_any<int32>(referenceSlice));
  args.insertOrAssign(FilterType::k_StoreAlignmentShifts_Key, std::make_any<bool>(true));
  args.insertOrAssign(FilterType::k_AlignmentAMName_Key, std::make_any<std::string>("Alignment"));
  args.insertOrAssign(FilterType::k_RelativeShiftsArrayName_Key, std::make_any<std::string>("Relative"));
  args.insertOrAssign(FilterType::k_CumulativeShiftsArrayName_Key, std::make_any<std::string>("Cumulative"));
  auto result = scope.executeFilter(FilterType{}, data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE_NOTHROW(data.getDataRefAs<Int64ArrayType>(relativePath));
  REQUIRE_NOTHROW(data.getDataRefAs<Int64ArrayType>(cumulativePath));
  const auto& relative = data.getDataRefAs<Int64ArrayType>(relativePath);
  const auto& cumulative = data.getDataRefAs<Int64ArrayType>(cumulativePath);
  SECTION("Literal shift oracle")
  {
    // Cumulative: centroid of the row minus centroid of the reference row. Relative: difference to the row above.
    const std::array<int64, 8> expectedRelative = referenceSlice == 0 ? std::array<int64, 8>{0, 0, 2, 1, -1, 2, 2, -1} : std::array<int64, 8>{-1, -3, 2, 1, -1, 2, 2, -1};
    const std::array<int64, 8> expectedCumulative = referenceSlice == 0 ? std::array<int64, 8>{0, 0, 2, 1, 1, 3, 3, 2} : std::array<int64, 8>{-1, -3, 1, -2, 0, 0, 2, -1};
    for(usize i = 0; i < expectedRelative.size(); i++)
    {
      CAPTURE(i);
      CHECK(relative[i] == expectedRelative[i]);
      CHECK(cumulative[i] == expectedCumulative[i]);
    }
  }
  SECTION("List relative and cumulative inputs align identically")
  {
    // Align Sections (List) does not read row 0: the top section stays in place. Relative input therefore moves row k
    // by its cumulative shift minus the shift of row 0. For a nonzero reference, compare it with that cumulative input.
    std::array<int64, 8> cumulativeInput = {};
    for(usize i = 0; i < cumulativeInput.size(); i++)
    {
      cumulativeInput[i] = cumulative[i] - cumulative[i % 2];
    }
    auto relativeData = buildInput();
    auto cumulativeData = buildInput();
    const auto runList = [&](DataStructure& target, const auto& shifts, ChoicesParameter::ValueType type) {
      auto* arrayPtr = Int64ArrayType::Create(target, "Shifts", data_store_utilities::CreateDataStore<int64>(target, DataPath({"Shifts"}), {4}, {2}));
      REQUIRE(arrayPtr != nullptr);
      for(usize i = 0; i < 8; i++)
      {
        (*arrayPtr)[i] = shifts[i];
      }
      Arguments listArgs;
      listArgs.insertOrAssign(AlignSectionsListFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(imagePath));
      listArgs.insertOrAssign(AlignSectionsListFilter::k_ShiftsArrayPath_Key, std::make_any<DataPath>(DataPath({"Shifts"})));
      listArgs.insertOrAssign(AlignSectionsListFilter::k_InputArrayType_Key, std::make_any<ChoicesParameter::ValueType>(type));
      auto listResult = scope.executeFilter(AlignSectionsListFilter{}, target, listArgs);
      SIMPLNX_RESULT_REQUIRE_VALID(listResult.result);
      unit_test::CheckArraysInheritTupleDims(target);
    };
    runList(relativeData, relative, 0);
    runList(cumulativeData, cumulativeInput, 1);
    // The top section (Z = 3) keeps its input values.
    const auto& alignedValues = relativeData.getDataRefAs<Int32ArrayType>(valuesPath);
    for(usize i = 3ULL * 81; i < 4ULL * 81; i++)
    {
      CAPTURE(i);
      REQUIRE(alignedValues[i] == static_cast<int32>(i + 1));
    }
    for(const auto& path : {maskPath, valuesPath})
    {
      REQUIRE_NOTHROW(relativeData.getDataRefAs<IDataArray>(path));
      REQUIRE_NOTHROW(cumulativeData.getDataRefAs<IDataArray>(path));
    }
    unit_test::CompareDataArrays<uint8>(relativeData.getDataRefAs<IDataArray>(maskPath), cumulativeData.getDataRefAs<IDataArray>(maskPath));
    unit_test::CompareDataArrays<int32>(relativeData.getDataRefAs<IDataArray>(valuesPath), cumulativeData.getDataRefAs<IDataArray>(valuesPath));
  }
  unit_test::CheckArraysInheritTupleDims(data);
}

TEST_CASE("SimplnxCore::AlignSectionsFeatureCentroidFilter: Only an active reference slice is limited", "[SimplnxCore][AlignSectionsFeatureCentroidFilter]")
{
  using FilterType = AlignSectionsFeatureCentroidFilter;
  const bool useReference = GENERATE(true, false);
  CAPTURE(useReference);
  DataStructure dataStructure;
  auto* geomPtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(geomPtr != nullptr);
  geomPtr->setDimensions({3, 3, 3});
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cells", ShapeType{3, 3, 3}, geomPtr->getId());
  REQUIRE(cellsPtr != nullptr);
  geomPtr->setCellData(*cellsPtr);
  REQUIRE(UInt8ArrayType::Create(dataStructure, "Mask", std::make_shared<DataStore<uint8>>(ShapeType{3, 3, 3}, ShapeType{1}, 0), cellsPtr->getId()) != nullptr);

  const FilterType filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(FilterType::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(FilterType::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Image", "Cells", "Mask"})));
  args.insertOrAssign(FilterType::k_UseReferenceSlice_Key, std::make_any<bool>(useReference));
  args.insertOrAssign(FilterType::k_ReferenceSlice_Key, std::make_any<int32>(-1));
  const auto result = filter.preflight(dataStructure, args);
  if(useReference)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    CHECK(result.output_actions.errors()[0].code == k_NumberBelowLowerBound);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
}
