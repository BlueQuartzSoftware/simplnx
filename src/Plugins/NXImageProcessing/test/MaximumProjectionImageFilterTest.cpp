#include "ProjectionFilterTestUtils.hpp"
#include "UnaryFilterTestUtils.hpp"

#include "NXImageProcessing/Filters/MaximumProjectionImageFilter.hpp"

#include "simplnx/Core/Application.hpp"

#include <memory>

using namespace nx::core;

// -----------------------------------------------------------------------------
// (1b) In-place mode replaces the whole original geometry, so any OTHER arrays in its cell data are
//      discarded. Preflight must SUCCEED but emit a warning naming them (never silently drop them).
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::MaximumProjectionImageFilter: In-place discards sibling arrays with a warning", "[NXImageProcessing][MaximumProjectionImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  DataStructure dataStructure;
  const DataPath inputPath = ip_test::BuildRampImage<float32>(dataStructure, 8, 0.0, 1.0);

  // Add a second array "Extra" alongside "Input" in the same cell-data Attribute Matrix.
  const DataPath cellDataPath = inputPath.getParent();
  auto* cellAmPtr = dataStructure.getDataAs<AttributeMatrix>(cellDataPath);
  REQUIRE(cellAmPtr != nullptr);
  const ShapeType cellShape = cellAmPtr->getShape();
  auto extraStore = data_store_utilities::CreateDataStore<int16>(dataStructure, cellDataPath.createChildPath("Extra"), cellShape, {1});
  REQUIRE(DataArray<int16>::Create(dataStructure, "Extra", extraStore, cellAmPtr->getId()) != nullptr);

  MaximumProjectionImageFilter filter;
  Arguments args;
  args.insertOrAssign(MaximumProjectionImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(MaximumProjectionImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(MaximumProjectionImageFilter::k_ProjectionDimension_Key, std::make_any<uint32>(uint32{1}));
  args.insertOrAssign(MaximumProjectionImageFilter::k_RemoveOriginalGeometry_Key, std::make_any<bool>(true)); // in-place
  args.insertOrAssign(MaximumProjectionImageFilter::k_OutputImageGeomName_Key, std::make_any<std::string>("Projected Image"));
  args.insertOrAssign(MaximumProjectionImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto& warnings = preflightResult.output_actions.warnings();
  bool namesExtra = false;
  for(const auto& warning : warnings)
  {
    if(warning.message.find("Extra") != std::string::npos)
    {
      namesExtra = true;
    }
  }
  REQUIRE(namesExtra);
}

// -----------------------------------------------------------------------------
// (Shared-façade preflight guards, PreflightAxisProjection) Two data/param-independent guards: an out-of-range Projection Dimension (> 2) -> -8340, and a multi-component (non-scalar) input ->
// -8341. Exercised on Maximum (the guards live in the shared façade, so one filter covers them for all).
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::MaximumProjectionImageFilter: Preflight guards (projDim>2 -8340, non-scalar -8341)", "[NXImageProcessing][MaximumProjectionImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  MaximumProjectionImageFilter filter;

  SECTION("Projection Dimension > 2 -> -8340")
  {
    DataStructure dataStructure;
    const DataPath inputPath = ip_test::BuildRampImage<float32>(dataStructure, 6, 0.0, 1.0);
    Arguments args;
    args.insertOrAssign(MaximumProjectionImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
    args.insertOrAssign(MaximumProjectionImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(MaximumProjectionImageFilter::k_ProjectionDimension_Key, std::make_any<uint32>(uint32{3})); // invalid axis
    args.insertOrAssign(MaximumProjectionImageFilter::k_RemoveOriginalGeometry_Key, std::make_any<bool>(false));
    args.insertOrAssign(MaximumProjectionImageFilter::k_OutputImageGeomName_Key, std::make_any<std::string>("Projected Image"));
    args.insertOrAssign(MaximumProjectionImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    auto result = filter.preflight(dataStructure, args);
    REQUIRE(result.output_actions.invalid());
    REQUIRE(result.output_actions.errors().front().code == -8340);
  }

  SECTION("Non-scalar (multi-component) input -> -8341")
  {
    DataStructure dataStructure;
    const ShapeType cellShape = {4, 4, 4};
    auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image Geometry");
    imageGeomPtr->setDimensions({4, 4, 4});
    REQUIRE(imageGeomPtr->setSpacing({1.0f, 1.0f, 1.0f}).valid());
    REQUIRE(imageGeomPtr->setOrigin({0.0f, 0.0f, 0.0f}).valid());
    auto* cellAmPtr = AttributeMatrix::Create(dataStructure, "CellData", cellShape, imageGeomPtr->getId());
    imageGeomPtr->setCellData(*cellAmPtr);
    const DataPath inputPath({"Image Geometry", "CellData", "Input"});
    auto store = data_store_utilities::CreateDataStore<float32>(dataStructure, inputPath, cellShape, {3}); // 3-component (non-scalar)
    DataArray<float32>::Create(dataStructure, "Input", store, cellAmPtr->getId());
    Arguments args;
    args.insertOrAssign(MaximumProjectionImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
    args.insertOrAssign(MaximumProjectionImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(MaximumProjectionImageFilter::k_ProjectionDimension_Key, std::make_any<uint32>(uint32{0}));
    args.insertOrAssign(MaximumProjectionImageFilter::k_RemoveOriginalGeometry_Key, std::make_any<bool>(false));
    args.insertOrAssign(MaximumProjectionImageFilter::k_OutputImageGeomName_Key, std::make_any<std::string>("Projected Image"));
    args.insertOrAssign(MaximumProjectionImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    auto result = filter.preflight(dataStructure, args);
    REQUIRE(result.output_actions.invalid());
    REQUIRE(result.output_actions.errors().front().code == -8341);
  }
}

// -----------------------------------------------------------------------------
// ITK-sourced real-image golden tests (plan Task 5) -- duplicate each ITKMaximumProjectionImageTest.cpp case on
// OUR ITK-free filter: the output md5 must equal ITK's committed hash. Maximum is a type-preserving reducer
// (float32 in -> float32 out; int16 in -> int16 out), so the hash is bit-exact.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::MaximumProjectionImageFilter: ITK real-image golden (default in-place)", "[NXImageProcessing][ItkGolden][MaximumProjectionImageFilter]")
{
  projection_test::RunProjectionMd5ItkGolden<MaximumProjectionImageFilter>("RA-Float.nrrd", /*projectionDimension=*/0, /*removeOriginalGeometry=*/true, "fb78c55635b17fc9ff38ef0ef14f0948");
}
TEST_CASE("NXImageProcessing::MaximumProjectionImageFilter: ITK real-image golden (new geometry)", "[NXImageProcessing][ItkGolden][MaximumProjectionImageFilter]")
{
  projection_test::RunProjectionMd5ItkGolden<MaximumProjectionImageFilter>("RA-Float.nrrd", /*projectionDimension=*/0, /*removeOriginalGeometry=*/false, "fb78c55635b17fc9ff38ef0ef14f0948");
}
TEST_CASE("NXImageProcessing::MaximumProjectionImageFilter: ITK real-image golden (dimensional)", "[NXImageProcessing][ItkGolden][MaximumProjectionImageFilter]")
{
  projection_test::RunProjectionMd5ItkGolden<MaximumProjectionImageFilter>("RA-Float.nrrd", /*projectionDimension=*/2, /*removeOriginalGeometry=*/true, "f3f0d97c83c6b0d92df10c28e2481520");
}
TEST_CASE("NXImageProcessing::MaximumProjectionImageFilter: ITK real-image golden (short)", "[NXImageProcessing][ItkGolden][MaximumProjectionImageFilter]")
{
  projection_test::RunProjectionMd5ItkGolden<MaximumProjectionImageFilter>("Ramp-Up-Short.nrrd", /*projectionDimension=*/1, /*removeOriginalGeometry=*/true, "5390344262c91e83bc9208b0991a2fc9");
}

TEST_CASE("NXImageProcessing::MaximumProjectionImageFilter: Warning names discarded objects", "[NXImageProcessing][MaximumProjectionImageFilter]")
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel prefsSentinel(DataStorageMode::ForceInCore, 0);
  // No extra cell array, an extra one, and an old array with the output name (also discarded in place).
  const std::string extraName = GENERATE(std::string(""), std::string("Extra"), std::string("Output"));
  DataStructure dataStructure;
  const DataPath inputPath = ip_test::BuildRampImage<float32>(dataStructure, 3, 0.0, 1.0);
  const DataPath geomPath({"Image Geometry"});
  auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(geomPath);
  const DataPath featurePath = geomPath.createChildPath("Cell Feature Data");
  REQUIRE(AttributeMatrix::Create(dataStructure, "Cell Feature Data", {2}, imageGeom.getId()) != nullptr);
  const DataPath extraPath = inputPath.getParent().createChildPath(extraName.empty() ? "Extra" : extraName);
  if(!extraName.empty())
  {
    auto& cellAM = dataStructure.getDataRefAs<AttributeMatrix>(inputPath.getParent());
    auto store = data_store_utilities::CreateDataStore<int16>(dataStructure, extraPath, cellAM.getShape(), {1});
    REQUIRE(Int16ArrayType::Create(dataStructure, extraName, store, cellAM.getId()) != nullptr);
  }
  MaximumProjectionImageFilter filter;
  Arguments args;
  args.insertOrAssign(MaximumProjectionImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(MaximumProjectionImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(MaximumProjectionImageFilter::k_RemoveOriginalGeometry_Key, std::make_any<bool>(true));
  args.insertOrAssign(MaximumProjectionImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  std::string discardedWarning;
  for(const auto& warning : preflightResult.output_actions.warnings())
  {
    if(warning.code == -8343)
    {
      discardedWarning += warning.message;
    }
  }
  // The geometry swap deletes the original children. The warning excludes the consumed input,
  // but must name the feature matrix even when it is the only other discarded object, using full paths.
  CHECK(discardedWarning.find(featurePath.toString()) != std::string::npos);
  CHECK(discardedWarning.find(inputPath.toString()) == std::string::npos);
  if(!extraName.empty())
  {
    CHECK(discardedWarning.find(extraPath.toString()) != std::string::npos);
  }
  // Axis projection dispatches by store type; it has no Direct/Scanline override.
  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  CHECK(dataStructure.getData(featurePath) == nullptr);
  if(extraName != "Output")
  {
    CHECK(dataStructure.getData(extraPath) == nullptr);
  }
  REQUIRE(dataStructure.getDataRefAs<ImageGeom>(geomPath).getDimensions() == SizeVec3Type{1, 3, 3});
  const auto& output = dataStructure.getDataRefAs<Float32ArrayType>(inputPath.getParent().createChildPath("Output"));
  REQUIRE(output.getNumberOfTuples() == 9);
  for(usize slot = 0; slot < 9; ++slot)
  {
    // X columns are {3*s, 3*s+1, 3*s+2}: max = 3*s+2.
    CHECK(output[slot] == static_cast<float32>(3 * slot + 2));
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::MaximumProjectionImageFilter: Warning excludes an input outside cell data", "[NXImageProcessing][MaximumProjectionImageFilter]")
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel prefsSentinel(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const DataPath cellInputPath = ip_test::BuildRampImage<float32>(dataStructure, 3, 0.0, 1.0);
  const DataPath geomPath({"Image Geometry"});
  auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(geomPath);
  // The selected input is a direct child of the geometry. It has the cell tuple count, so it is accepted.
  const DataPath inputPath = geomPath.createChildPath("Geometry Input");
  auto store = data_store_utilities::CreateDataStore<float32>(dataStructure, inputPath, ShapeType{3, 3, 3}, {1});
  REQUIRE(Float32ArrayType::Create(dataStructure, "Geometry Input", store, imageGeom.getId()) != nullptr);
  MaximumProjectionImageFilter filter;
  Arguments args;
  args.insertOrAssign(MaximumProjectionImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(MaximumProjectionImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(MaximumProjectionImageFilter::k_RemoveOriginalGeometry_Key, std::make_any<bool>(true));
  args.insertOrAssign(MaximumProjectionImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  std::string discardedWarning;
  for(const auto& warning : preflightResult.output_actions.warnings())
  {
    if(warning.code == -8343)
    {
      discardedWarning += warning.message;
    }
  }
  // The cell array is not the input, so it is named. The consumed input is not named.
  CHECK(discardedWarning.find(cellInputPath.toString()) != std::string::npos);
  CHECK(discardedWarning.find(inputPath.toString()) == std::string::npos);
}
