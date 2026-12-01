#include "ItkGoldenTestUtils.hpp"
#include "UnaryFilterTestUtils.hpp"

#include "NXImageProcessing/Filters/AbsImageFilter.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"

#include <array>

using namespace nx::core;

// PART C multi-component (vector) input: the pointwise filters call PreflightImageFilter with requireScalar=false,
// so a MULTI-COMPONENT input is ACCEPTED and every component is transformed independently -- ApplyPointwise streams
// the flat store whose length is tuples*components, applying the op to each value. This asserts that shared
// requireScalar=false multi-component path once via Abs; it is identical for ALL the pointwise filters.
TEST_CASE("NXImageProcessing::AbsImageFilter: multi-component (vector) input is processed per-component", "[NXImageProcessing][AbsImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image Geometry");
  imageGeomPtr->setDimensions({2, 1, 1}); // 2 cells
  const ShapeType cellShape = {1, 1, 2};
  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", cellShape, imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);

  const DataPath inputPath({"Image Geometry", "CellData", "Input"});
  auto store = data_store_utilities::CreateDataStore<float32>(dataStructure, inputPath, cellShape, {3});
  auto* inArrayPtr = DataArray<float32>::Create(dataStructure, "Input", store, cellAmPtr->getId());
  auto& inRef = inArrayPtr->getDataStoreRef();
  // 2 tuples x 3 components = 6 values, mixed signs so abs is non-trivial on every component.
  const std::array<float32, 6> inputValues = {-1.0f, 2.0f, -3.0f, 4.0f, -5.0f, 6.0f};
  for(usize i = 0; i < inputValues.size(); ++i)
  {
    inRef.setValue(i, inputValues[i]);
  }
  REQUIRE(inArrayPtr->getNumberOfComponents() == 3);

  const DataPath outputPath = ip_test::RunPointwiseFilter<AbsImageFilter>(dataStructure, inputPath);

  const auto& outArray = dataStructure.getDataRefAs<DataArray<float32>>(outputPath);
  REQUIRE(outArray.getNumberOfComponents() == 3); // component shape preserved
  const auto& outRef = outArray.getDataStoreRef();
  for(usize i = 0; i < inputValues.size(); ++i)
  {
    REQUIRE(outRef.getValue(i) == std::abs(inputValues[i]));
  }
}

// Regression for the int64 precision loss: -(2^53 + 1) is representable in int64 but NOT in float64 (it rounds
// to -(2^53)), so the pre-fix `static_cast<U>(std::abs(static_cast<double>(value)))` returned 2^53 (off by one).
// The integer-domain abs returns the exact 2^53 + 1.
TEST_CASE("NXImageProcessing::AbsImageFilter: int64 abs is exact in the integer domain", "[NXImageProcessing][AbsImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  constexpr int64 k_Neg = -9007199254740993LL;     // -(2^53 + 1)
  constexpr int64 k_Expected = 9007199254740993LL; // 2^53 + 1 (unrepresentable in float64)

  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image Geometry");
  imageGeomPtr->setDimensions({2, 1, 1});
  const ShapeType cellShape = {1, 1, 2};
  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", cellShape, imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellAmPtr);
  const DataPath inputPath({"Image Geometry", "CellData", "Input"});
  auto store = data_store_utilities::CreateDataStore<int64>(dataStructure, inputPath, cellShape, {1});
  auto* inArrayPtr = DataArray<int64>::Create(dataStructure, "Input", store, cellAmPtr->getId());
  inArrayPtr->getDataStoreRef().setValue(0, k_Neg);
  inArrayPtr->getDataStoreRef().setValue(1, int64{-5});

  AbsImageFilter filter;
  Arguments args;
  args.insertOrAssign(AbsImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(AbsImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(AbsImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  const auto& outStore = dataStructure.getDataRefAs<DataArray<int64>>(outputPath).getDataStoreRef();
  REQUIRE(outStore.getValue(0) == k_Expected); // exact, NOT 2^53
  REQUIRE(outStore.getValue(1) == int64{5});
}

namespace
{
// -----------------------------------------------------------------------------
// Shared body for the two ITK-sourced real-image baseline golden cases below. Mirrors ITKAbsImageTest.cpp:
// read the ITK case's input (float32 or int16) through OUR ITK-free reader, run OUR AbsImageFilter (SameAsInput,
// no params), then compare our output to ITK's committed baseline .nrrd (SAME reader) at tol 0.01 via
// ip_golden::CompareImages. The baseline stays valid after the ITK removal.
// -----------------------------------------------------------------------------
void RunAbsItkGolden(const std::string& inputFile, const std::string& baselineFile)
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
  args.insertOrAssign(AbsImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(geom));
  args.insertOrAssign(AbsImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(input));
  args.insertOrAssign(AbsImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  AbsImageFilter filter;
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // DURABLE golden: baseline compare @ 0.01.
  const DataPath bGeom({"Baseline Geometry"});
  const auto readBaseline = ip_golden::ReadInputImage(dataStructure, ip_golden::BaselinePath(baselineFile), bGeom, "CellData", "Baseline");
  SIMPLNX_RESULT_REQUIRE_VALID(readBaseline);
  const DataPath baseline = bGeom.createChildPath("CellData").createChildPath("Baseline");
  const auto compareResult = ip_golden::CompareImages(dataStructure, bGeom, baseline, geom, output, 0.01);
  SIMPLNX_RESULT_REQUIRE_VALID(compareResult);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace

TEST_CASE("NXImageProcessing::AbsImageFilter: ITK real-image golden (float)", "[NXImageProcessing][ItkGolden][AbsImageFilter]")
{
  RunAbsItkGolden("RA-Slice-Float.nrrd", "BasicFilters_AbsImageFilter_float.nrrd");
}

TEST_CASE("NXImageProcessing::AbsImageFilter: ITK real-image golden (short)", "[NXImageProcessing][ItkGolden][AbsImageFilter]")
{
  RunAbsItkGolden("RA-Slice-Short.nrrd", "BasicFilters_AbsImageFilter_short.nrrd");
}

// -----------------------------------------------------------------------------
// Representative exercise of the SHARED PreflightImageFilter geometry-mismatch branch (k_GeometryMismatch,
// -8001) used by EVERY NXImageProcessing filter: when the input array's tuple count does not equal the Image
// Geometry's cell count, preflight must fail. Asserted once here via Abs (the simplest single-impl pointwise
// filter, whose preflightImpl calls the shared facade directly); the branch is identical for all filters.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::AbsImageFilter: Preflight rejects an array whose tuple count != geometry cell count", "[NXImageProcessing][AbsImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image Geometry");
  imageGeomPtr->setDimensions({4, 4, 4}); // 64 cells

  // Input array with a DELIBERATELY MISMATCHED tuple count (8 tuples != 64 cells), held in its own top-level
  // AttributeMatrix (NOT wired as the geometry's cell data), so the array's tuple count and the geometry's cell
  // count differ and the shared PreflightImageFilter geometry check is the sole violation.
  const ShapeType mismatchedShape = {8};
  auto* amPtr = AttributeMatrix::Create(dataStructure, "Data", ShapeType(mismatchedShape.cbegin(), mismatchedShape.cend()));
  const DataPath inputPath({"Data", "Input"});
  auto store = data_store_utilities::CreateDataStore<float32>(dataStructure, inputPath, mismatchedShape, {1});
  DataArray<float32>::Create(dataStructure, "Input", store, amPtr->getId());

  AbsImageFilter filter;
  Arguments args;
  args.insertOrAssign(AbsImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(AbsImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(AbsImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));

  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors().front().code == nx::core::image_processing::k_GeometryMismatch);
}
