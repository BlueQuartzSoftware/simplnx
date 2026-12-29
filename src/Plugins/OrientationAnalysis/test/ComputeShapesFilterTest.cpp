#include "OrientationAnalysis/Filters/ComputeShapesFilter.hpp"
#include "OrientationAnalysis/OrientationAnalysis_test_dirs.hpp"
#include "OrientationAnalysis/utilities/OrientationUtilities.hpp"

#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/UnitTest/CellTupleCountTest.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <EbsdLib/Orientation/Euler.hpp>

#include <algorithm>
#include <array>
#include <catch2/catch.hpp>
#include <cmath>

#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;
using namespace nx::core;
using namespace nx::core::constants;
using namespace nx::core::unit_test;

TEST_CASE("OrientationAnalysis::ComputeShapesFilter", "[SimplnxCore][ComputeShapesFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_stats_test_v2.tar.gz", "6_6_stats_test_v2.dream3d");

  // Read the Small IN100 Data set
  auto baseDataFilePath = fs::path(fmt::format("{}/6_6_stats_test_v2.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);

  const std::string kOmega3sArrayName("Omega3s");
  const std::string kAxisLengthsArrayName("AxisLengths");
  const std::string kAxisEulerAnglesArrayName("AxisEulerAngles");
  const std::string kAspectRatiosArrayName("AspectRatios");
  const std::string kVolumesArrayName("Shape Volumes");
  const std::string kOmega3sArrayNameNx("Omega3sNX");
  const std::string kAxisLengthsArrayNameNx("AxisLengthsNX");
  const std::string kAxisEulerAnglesArrayNameNx("AxisEulerAnglesNX");
  const std::string kAspectRatiosArrayNameNx("AspectRatiosNX");
  const std::string kVolumesArrayNameNx("Shape VolumesNX");

  // Instantiate ComputeShapesFilter
  {
    ComputeShapesFilter filter;
    Arguments args;

    const DataPath kFeatureIdsArrayPath2({k_DataContainer, k_CellData, k_FeatureIds});
    const DataPath kCellFeatureAttributeMatrixPath({k_DataContainer, k_CellFeatureData});
    const DataPath kCentroidsArrayPath({k_DataContainer, k_CellFeatureData, k_Centroids});

    const DataPath kOmega3sArrayPath({k_DataContainer, k_CellFeatureData, kOmega3sArrayNameNx});
    const DataPath kAxisLengthsArrayPath({k_DataContainer, k_CellFeatureData, kAxisLengthsArrayNameNx});
    const DataPath kAxisEulerAnglesArrayPath({k_DataContainer, k_CellFeatureData, kAxisEulerAnglesArrayNameNx});
    const DataPath kAspectRatiosArrayPath({k_DataContainer, k_CellFeatureData, kAspectRatiosArrayNameNx});
    const DataPath kVolumesArrayPath({k_DataContainer, k_CellFeatureData, kVolumesArrayNameNx});
    const DataPath kSelectedGeometryPath({k_DataContainer});

    // Create default Parameters for the filter.
    args.insertOrAssign(ComputeShapesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(kFeatureIdsArrayPath2));
    args.insertOrAssign(ComputeShapesFilter::k_CentroidsArrayPath_Key, std::make_any<DataPath>(kCentroidsArrayPath));
    args.insertOrAssign(ComputeShapesFilter::k_Omega3sArrayName_Key, std::make_any<std::string>(kOmega3sArrayNameNx));
    args.insertOrAssign(ComputeShapesFilter::k_AxisLengthsArrayName_Key, std::make_any<std::string>(kAxisLengthsArrayNameNx));
    args.insertOrAssign(ComputeShapesFilter::k_AxisEulerAnglesArrayName_Key, std::make_any<std::string>(kAxisEulerAnglesArrayNameNx));
    args.insertOrAssign(ComputeShapesFilter::k_AspectRatiosArrayName_Key, std::make_any<std::string>(kAspectRatiosArrayNameNx));
    args.insertOrAssign(ComputeShapesFilter::k_VolumesArrayName_Key, std::make_any<std::string>(kVolumesArrayNameNx));
    args.insertOrAssign(ComputeShapesFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(kSelectedGeometryPath));
    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
  }

  // Compare the output arrays with those precalculated from the file
  {
    std::vector<std::string> comparisonNames = {kOmega3sArrayName, kAxisLengthsArrayName, kAspectRatiosArrayName, kVolumesArrayName};
    for(const auto& comparisonName : comparisonNames)
    {
      const DataPath exemplarPath({k_DataContainer, k_CellFeatureData, comparisonName});
      const DataPath calculatedPath({k_DataContainer, k_CellFeatureData, comparisonName + "NX"});
      const auto& exemplarData = dataStructure.getDataRefAs<IDataArray>(exemplarPath);
      const auto& calculatedData = dataStructure.getDataRefAs<IDataArray>(calculatedPath);
      unit_test::CompareDataArrays<float>(exemplarData, calculatedData);
    }

    const DataPath exemplarPath({k_DataContainer, k_CellFeatureData, kAxisEulerAnglesArrayName});
    const DataPath calculatedPath({k_DataContainer, k_CellFeatureData, kAxisEulerAnglesArrayNameNx});
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(exemplarPath));
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(calculatedPath));
    const auto& exemplar = dataStructure.getDataRefAs<Float32ArrayType>(exemplarPath);
    const auto& calculated = dataStructure.getDataRefAs<Float32ArrayType>(calculatedPath);
    REQUIRE(exemplar.getNumberOfComponents() == 3);
    REQUIRE(calculated.getNumberOfComponents() == 3);
    REQUIRE(exemplar.getNumberOfTuples() == calculated.getNumberOfTuples());
    usize equalFeatures = 0;
    usize mirroredFeatures = 0;
    for(usize feature = 0; feature < calculated.getNumberOfTuples(); feature++)
    {
      CAPTURE(feature);
      const usize offset = 3 * feature;
      const auto orientation = ebsdlib::EulerDType(calculated[offset], calculated[offset + 1], calculated[offset + 2]).toOrientationMatrix();
      orientation_utilities::Matrix3dRType frame = Eigen::Map<const orientation_utilities::Matrix3dRType>(orientation.data());
      CHECK(frame.determinant() == Approx(1.0).margin(1.0e-6));
      bool equalsExemplar = true;
      for(usize component = 0; component < 3; component++)
      {
        equalsExemplar = equalsExemplar && std::abs(exemplar[offset + component] - calculated[offset + component]) <= unit_test::k_Epsilon;
      }
      if(equalsExemplar)
      {
        equalFeatures++;
        continue;
      }

      // The archive stores the old conversion of mirrored principal frames. Undo the row-2 mirror before that conversion.
      frame.row(2) *= -1.0;
      const auto legacyEuler = ebsdlib::OrientationMatrixDType(frame.data()).toEuler();
      for(usize component = 0; component < 3; component++)
      {
        CAPTURE(component);
        const float32 legacyValue = static_cast<float32>(legacyEuler[component]);
        CAPTURE(exemplar[offset + component], calculated[offset + component], legacyValue);
        REQUIRE(std::abs(exemplar[offset + component] - legacyValue) <= unit_test::k_Epsilon);
      }
      mirroredFeatures++;
    }
    // The archive holds both proper and mirrored principal frames, so both branches must be exercised.
    CHECK(equalFeatures > 0);
    CHECK(mirroredFeatures > 0);
  }

// Write the DataStructure out to the file system
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/find_shapes.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ComputeShapesFilter: SIMPL Backwards Compatibility", "[OrientationAnalysis][ComputeShapesFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ComputeShapesFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ComputeShapesFilter>::uuid);
  CHECK(args.value<DataPath>(ComputeShapesFilter::k_SelectedImageGeometryPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<DataPath>(ComputeShapesFilter::k_CellFeatureIdsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeShapesFilter::k_CentroidsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<std::string>(ComputeShapesFilter::k_Omega3sArrayName_Key) == "TestName");
  CHECK(args.value<std::string>(ComputeShapesFilter::k_AxisLengthsArrayName_Key) == "TestName");
  CHECK(args.value<std::string>(ComputeShapesFilter::k_AxisEulerAnglesArrayName_Key) == "TestName");
  CHECK(args.value<std::string>(ComputeShapesFilter::k_AspectRatiosArrayName_Key) == "TestName");
  CHECK(args.value<std::string>(ComputeShapesFilter::k_VolumesArrayName_Key) == "TestName");
}

TEST_CASE("OrientationAnalysis::ComputeShapesFilter: Geometry cell tuple count", "[OrientationAnalysis][ComputeShapesFilter][TupleCount]")
{
  using FilterType = ComputeShapesFilter;
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Grid");
  unit_test::SetGridDimensionsAndCellData(imageGeomPtr, {4, 3, 1}, {1, 3, 4});

  // Equal counts remain valid in another Attribute Matrix with a different tuple shape.
  const usize tuples = GENERATE(usize{0}, usize{11}, usize{12}, usize{13});
  CAPTURE(tuples);
  const auto inputPath = unit_test::CreateCellTupleCountInput<int32>(dataStructure, {tuples}, 0);

  FilterType filter;
  Arguments args;
  args.insertOrAssign(FilterType::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Grid"})));
  args.insertOrAssign(FilterType::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(inputPath));
  auto* featureAMPtr = AttributeMatrix::Create(dataStructure, "Feature Data", ShapeType{2}, imageGeomPtr->getId());
  REQUIRE(featureAMPtr != nullptr);
  REQUIRE(DataArray<float32>::Create(dataStructure, "Centroids", std::make_shared<DataStore<float32>>(ShapeType{2}, ShapeType{3}, 0), featureAMPtr->getId()) != nullptr);
  args.insertOrAssign(FilterType::k_CentroidsArrayPath_Key, std::make_any<DataPath>(DataPath({"Grid", "Feature Data", "Centroids"})));

  const auto result = filter.preflight(dataStructure, args);
  if(tuples == 12)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    unit_test::RequireCellTupleCountError(result.output_actions, -12806, inputPath, tuples, "'Grid' has 12 cells");
  }
}

TEST_CASE("OrientationAnalysis::ComputeShapesFilter: Cell Feature Ids requires 1 component", "[OrientationAnalysis][ComputeShapesFilter][ComponentShape]")
{
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(imageGeomPtr != nullptr);
  // The planar image is valid, so the component count is the only defect.
  imageGeomPtr->setDimensions({2, 2, 1});
  REQUIRE(imageGeomPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());
  REQUIRE(imageGeomPtr->setOrigin({0.0F, 0.0F, 0.0F}).valid());
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, "Cell Data", {1, 2, 2}, imageGeomPtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  imageGeomPtr->setCellData(*cellDataPtr);
  auto* featureIdsPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "Feature Ids", {1, 2, 2}, {2}, cellDataPtr->getId());
  featureIdsPtr->fill(0);
  (*featureIdsPtr)[0] = 1;
  (*featureIdsPtr)[1] = 0;
  (*featureIdsPtr)[2] = 2;
  (*featureIdsPtr)[3] = 0;
  auto* featureDataPtr = AttributeMatrix::Create(dataStructure, "Feature Data", {3}, imageGeomPtr->getId());
  REQUIRE(featureDataPtr != nullptr);
  auto* centroidsPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "Centroids", {3}, {3}, featureDataPtr->getId());
  (*centroidsPtr)[3] = 0.5F;
  (*centroidsPtr)[4] = 0.5F;
  (*centroidsPtr)[5] = 0.5F;
  (*centroidsPtr)[6] = 1.5F;
  (*centroidsPtr)[7] = 0.5F;
  (*centroidsPtr)[8] = 0.5F;

  ComputeShapesFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeShapesFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(ComputeShapesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Image", "Cell Data", "Feature Ids"})));
  args.insertOrAssign(ComputeShapesFilter::k_CentroidsArrayPath_Key, std::make_any<DataPath>(DataPath({"Image", "Feature Data", "Centroids"})));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(std::any_of(preflightResult.output_actions.errors().begin(), preflightResult.output_actions.errors().end(), [](const Error& error) { return error.code == -208; }));
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

namespace
{
Arguments ShapeArguments()
{
  ComputeShapesFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeShapesFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Grid"})));
  args.insertOrAssign(ComputeShapesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Grid", "Cells", "Ids"})));
  args.insertOrAssign(ComputeShapesFilter::k_CentroidsArrayPath_Key, std::make_any<DataPath>(DataPath({"Grid", "Features", "Centroids"})));
  args.insertOrAssign(ComputeShapesFilter::k_VolumesArrayName_Key, std::make_any<std::string>("Areas"));
  args.insertOrAssign(ComputeShapesFilter::k_AxisLengthsArrayName_Key, std::make_any<std::string>("Lengths"));
  args.insertOrAssign(ComputeShapesFilter::k_AspectRatiosArrayName_Key, std::make_any<std::string>("Ratios"));
  args.insertOrAssign(ComputeShapesFilter::k_AxisEulerAnglesArrayName_Key, std::make_any<std::string>("Eulers"));
  return args;
}

void CheckOrderedAxisLines(const std::array<float64, 3>& euler, const orientation_utilities::Matrix3dRType& expected)
{
  const auto orientation = ebsdlib::EulerDType(euler[0], euler[1], euler[2]).toOrientationMatrix();
  const Eigen::Map<const orientation_utilities::Matrix3dRType> actual(orientation.data());
  CHECK(actual.determinant() == Approx(1.0).margin(1.0e-6));
  for(usize row = 0; row < 3; row++)
  {
    CAPTURE(row);
    CHECK(std::abs(actual.row(row).dot(expected.row(row))) == Approx(1.0).margin(1.0e-6));
  }
}
} // namespace

namespace
{
/**
 * @brief Creates a planar image with one rectangular feature.
 * @param plane Selects the XY (0), YZ (1) or XZ (2) plane.
 * @param flatSpacing Spacing of the axis with one cell.
 * @return The populated DataStructure.
 */
DataStructure CreatePlanarRectangle(usize plane, float32 flatSpacing)
{
  // XY, YZ and XZ contain the same 2-by-3 rectangle with active spacings 2 and 4.
  const std::array<SizeVec3Type, 3> dims = {{{2, 3, 1}, {1, 2, 3}, {2, 1, 3}}};
  const std::array<FloatVec3Type, 3> spacing = {{{2, 4, flatSpacing}, {flatSpacing, 2, 4}, {2, flatSpacing, 4}}};
  const std::array<FloatVec3Type, 3> origin = {{{10, 20, 30}, {30, 10, 20}, {10, 30, 20}}};
  const float32 flatCenter = 30 + flatSpacing / 2;
  const std::array<FloatVec3Type, 3> centroid = {{{12, 26, flatCenter}, {flatCenter, 12, 26}, {12, flatCenter, 26}}};
  DataStructure dataStructure;
  auto* geometryPtr = ImageGeom::Create(dataStructure, "Grid");
  REQUIRE(geometryPtr != nullptr);
  geometryPtr->setDimensions(dims[plane]);
  REQUIRE(geometryPtr->setSpacing(spacing[plane]).valid());
  REQUIRE(geometryPtr->setOrigin(origin[plane]).valid());
  const ShapeType shape = {dims[plane][2], dims[plane][1], dims[plane][0]};
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cells", shape, geometryPtr->getId());
  REQUIRE(cellsPtr != nullptr);
  geometryPtr->setCellData(*cellsPtr);
  auto* idsPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "Ids", shape, {1}, cellsPtr->getId());
  REQUIRE(idsPtr != nullptr);
  idsPtr->fill(1);
  auto* featuresPtr = AttributeMatrix::Create(dataStructure, "Features", {2}, geometryPtr->getId());
  REQUIRE(featuresPtr != nullptr);
  auto* centersPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "Centroids", {2}, {3}, featuresPtr->getId());
  REQUIRE(centersPtr != nullptr);
  for(usize axis = 0; axis < 3; axis++)
  {
    (*centersPtr)[3 + axis] = centroid[plane][axis];
  }
  return dataStructure;
}
} // namespace

TEST_CASE("OrientationAnalysis::ComputeShapesFilter: Planar rectangle uses active axes and cell centers", "[OrientationAnalysis][ComputeShapesFilter]")
{
  const usize plane = GENERATE(usize{0}, usize{1}, usize{2});
  // The hand calculation below does not contain the flat spacing.
  const float32 flatSpacing = 8.0f;
  CAPTURE(plane, flatSpacing);
  DataStructure dataStructure = CreatePlanarRectangle(plane, flatSpacing);
  ComputeShapesFilter filter;
  const auto args = ShapeArguments();
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const Float32ArrayType* areasPtr = nullptr;
  const Float32ArrayType* lengthsPtr = nullptr;
  const Float32ArrayType* ratiosPtr = nullptr;
  const Float32ArrayType* eulersPtr = nullptr;
  REQUIRE_NOTHROW(areasPtr = &dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Grid", "Features", "Areas"})));
  REQUIRE_NOTHROW(lengthsPtr = &dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Grid", "Features", "Lengths"})));
  REQUIRE_NOTHROW(ratiosPtr = &dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Grid", "Features", "Ratios"})));
  REQUIRE_NOTHROW(eulersPtr = &dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Grid", "Features", "Eulers"})));
  // A=6*2*4=48. Four quarter-cell samples give E[x^2]=2^2*(2^2-1)/12+2^2/16=1.25.
  // E[y^2]=4^2*(3^2-1)/12+4^2/16=35/3, hence Ixx=560, Iyy=60 and Ixy=0.
  // a=(4/pi)^(1/4)*(560^3/60)^(1/8); b=(4/pi)^(1/4)*(60^3/560)^(1/8).
  CHECK((*areasPtr)[1] == Approx(48.0));
  CHECK((*lengthsPtr)[3] == Approx(6.83170545).margin(1.0e-5));
  CHECK((*lengthsPtr)[4] == Approx(2.23620053).margin(1.0e-5));
  CHECK((*lengthsPtr)[5] == 0.0F);
  CHECK((*ratiosPtr)[2] == Approx(0.327326835).margin(1.0e-6)); // sqrt(60/560).
  CHECK((*ratiosPtr)[3] == 0.0F);
  // Ixy=0 and Ixx>Iyy select the second axis: pi/2 radians, not pi/180.
  CHECK((*eulersPtr)[3] == Approx(1.5707963267948966).margin(1.0e-6));
  CHECK((*eulersPtr)[4] == 0.0F);
  CHECK((*eulersPtr)[5] == 0.0F);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ComputeShapesFilter: Planar results do not depend on the flat spacing", "[OrientationAnalysis][ComputeShapesFilter]")
{
  const usize plane = GENERATE(usize{0}, usize{1}, usize{2});
  const float32 flatSpacing = GENERATE(1000.0f, 0.001f);
  CAPTURE(plane, flatSpacing);
  DataStructure unitSpacing = CreatePlanarRectangle(plane, 1.0f);
  DataStructure otherSpacing = CreatePlanarRectangle(plane, flatSpacing);
  // Without one corner cell, the feature has a nonzero cross moment.
  for(DataStructure* dataStructurePtr : {&unitSpacing, &otherSpacing})
  {
    Int32ArrayType* idsPtr = nullptr;
    REQUIRE_NOTHROW(idsPtr = &dataStructurePtr->getDataRefAs<Int32ArrayType>(DataPath({"Grid", "Cells", "Ids"})));
    (*idsPtr)[0] = 0;
    const auto result = ComputeShapesFilter{}.execute(*dataStructurePtr, ShapeArguments());
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  }

  for(const std::string name : {"Areas", "Lengths", "Ratios", "Eulers"})
  {
    CAPTURE(name);
    const DataPath path({"Grid", "Features", name});
    const Float32ArrayType* expectedPtr = nullptr;
    const Float32ArrayType* actualPtr = nullptr;
    REQUIRE_NOTHROW(expectedPtr = &unitSpacing.getDataRefAs<Float32ArrayType>(path));
    REQUIRE_NOTHROW(actualPtr = &otherSpacing.getDataRefAs<Float32ArrayType>(path));
    REQUIRE(actualPtr->getSize() == expectedPtr->getSize());
    for(usize i = expectedPtr->getNumberOfComponents(); i < expectedPtr->getSize(); i++)
    {
      CAPTURE(i);
      CHECK((*actualPtr)[i] == (*expectedPtr)[i]);
    }
    if(name == "Areas")
    {
      CHECK((*actualPtr)[1] == 40.0F); // Five cells with area 2*4.
    }
  }
}

TEST_CASE("OrientationAnalysis::ComputeShapesFilter: Image needs two active axes", "[OrientationAnalysis][ComputeShapesFilter]")
{
  // One active axis covers each pair of flat axes. The last case has no active axis.
  const SizeVec3Type dims = GENERATE(SizeVec3Type{5, 1, 1}, SizeVec3Type{1, 5, 1}, SizeVec3Type{1, 1, 5}, SizeVec3Type{1, 1, 1});
  CAPTURE(dims[0], dims[1], dims[2]);
  DataStructure dataStructure;
  auto* geometryPtr = ImageGeom::Create(dataStructure, "Grid");
  REQUIRE(geometryPtr != nullptr);
  geometryPtr->setDimensions(dims);
  const ShapeType shape = {dims[2], dims[1], dims[0]};
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cells", shape, geometryPtr->getId());
  REQUIRE(cellsPtr != nullptr);
  geometryPtr->setCellData(*cellsPtr);
  REQUIRE(unit_test::CreateTestDataArray<int32>(dataStructure, "Ids", shape, {1}, cellsPtr->getId()) != nullptr);
  auto* featuresPtr = AttributeMatrix::Create(dataStructure, "Features", {2}, geometryPtr->getId());
  REQUIRE(featuresPtr != nullptr);
  REQUIRE(unit_test::CreateTestDataArray<float32>(dataStructure, "Centroids", {2}, {3}, featuresPtr->getId()) != nullptr);

  const ComputeShapesFilter filter;
  const auto result = filter.preflight(dataStructure, ShapeArguments());
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  CHECK(result.output_actions.errors().front().code == -12807);
  CHECK(result.output_actions.errors().front().message.find("Image Geometry 'Grid'") != std::string::npos);
}

TEST_CASE("OrientationAnalysis::ComputeShapesFilter: Principal Euler frame preserves ordered axes", "[OrientationAnalysis][ComputeShapesFilter]")
{
  orientation_utilities::Matrix3dRType frame;
  SECTION("Symmetric improper H frame")
  {
    // H=I-(2/3)*ones: H*H^T=I, det(H)=-1. Its rows are ordered axis lines.
    frame << 1, -2, -2, -2, 1, -2, -2, -2, 1;
    frame /= 3.0;
  }
  SECTION("Nonsymmetric proper frame")
  {
    // Rodrigues rotation about (1,2,2)/3 with cos(theta)=3/5, sin(theta)=4/5.
    // R=(1/45)*[[29,-20,28],[28,35,-4],[-20,20,35]], det(R)=1.
    frame << 29, -20, 28, 28, 35, -4, -20, 20, 35;
    frame /= 45.0;
  }
  SECTION("Nonsymmetric improper frame")
  {
    // Negating row 1 of the same proper frame gives determinant -1.
    frame << 29, -20, 28, -28, -35, 4, -20, 20, 35;
    frame /= 45.0;
  }
  const auto euler = orientation_utilities::PrincipalAxisFrameToEuler(frame);
  CheckOrderedAxisLines(euler, frame);
}

TEST_CASE("OrientationAnalysis::ComputeShapesFilter: Discrete grain preserves ordered axes under lattice transforms", "[OrientationAnalysis][ComputeShapesFilter]")
{
  const usize transform = GENERATE(usize{0}, usize{1}, usize{2});
  CAPTURE(transform);
  DataStructure dataStructure;
  auto* geometryPtr = ImageGeom::Create(dataStructure, "Grid");
  REQUIRE(geometryPtr != nullptr);
  geometryPtr->setDimensions({3, 3, 3});
  const std::array<FloatVec3Type, 3> spacings = {{{2, 4, 8}, {8, 2, 4}, {4, 2, 8}}};
  REQUIRE(geometryPtr->setSpacing(spacings[transform]).valid());
  REQUIRE(geometryPtr->setOrigin({10, 20, 30}).valid());
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cells", {3, 3, 3}, geometryPtr->getId());
  REQUIRE(cellsPtr != nullptr);
  geometryPtr->setCellData(*cellsPtr);
  auto* idsPtr = unit_test::CreateTestDataArray<int32>(dataStructure, "Ids", {3, 3, 3}, {1}, cellsPtr->getId());
  REQUIRE(idsPtr != nullptr);
  idsPtr->fill(0);
  for(usize z = 0; z < 3; z++)
  {
    for(usize y = 0; y < 3; y++)
    {
      for(usize x = 0; x < 3; x++)
      {
        // Nine cells in x=0 and two cells extending from its center form an asymmetric grain.
        if(x != 0 && (y != 1 || z != 1))
        {
          continue;
        }
        std::array<usize, 3> point = {x, y, z};
        if(transform == 1)
        {
          point = {z, x, y}; // Cyclic axis permutation.
        }
        if(transform == 2)
        {
          point = {2 - y, x, z}; // Exact 90-degree rotation about Z.
        }
        (*idsPtr)[point[0] + 3 * point[1] + 9 * point[2]] = 1;
      }
    }
  }
  auto* featuresPtr = AttributeMatrix::Create(dataStructure, "Features", {2}, geometryPtr->getId());
  REQUIRE(featuresPtr != nullptr);
  auto* centersPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "Centroids", {2}, {3}, featuresPtr->getId());
  REQUIRE(centersPtr != nullptr);
  // The eleven centers have mean (17/11,6,12) before translation.
  // Var(X)=43/11-(17/11)^2+2^2/16=857/484.
  // Var(Y)=96/11+4^2/16=107/11; Var(Z)=384/11+8^2/16=428/11.
  // Cross moments vanish by Y/Z symmetry.
  // Inertia is trace(C)*I-C, so its increasing eigenvalues have axis lines Z,Y,X.
  const std::array<FloatVec3Type, 3> means = {{{17.0F / 11.0F, 6, 12}, {12, 17.0F / 11.0F, 6}, {6, 17.0F / 11.0F, 12}}};
  for(usize axis = 0; axis < 3; axis++)
  {
    (*centersPtr)[3 + axis] = geometryPtr->getOrigin()[axis] + means[transform][axis];
  }
  ComputeShapesFilter filter;
  const auto result = filter.execute(dataStructure, ShapeArguments());
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const Float32ArrayType* eulersPtr = nullptr;
  REQUIRE_NOTHROW(eulersPtr = &dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Grid", "Features", "Eulers"})));
  orientation_utilities::Matrix3dRType expected;
  if(transform == 0)
  {
    expected << 0, 0, 1, 0, 1, 0, 1, 0, 0;
  }
  else if(transform == 1)
  {
    expected << 1, 0, 0, 0, 0, 1, 0, 1, 0;
  }
  else
  {
    expected << 0, 0, 1, -1, 0, 0, 0, 1, 0;
  }
  CheckOrderedAxisLines({(*eulersPtr)[3], (*eulersPtr)[4], (*eulersPtr)[5]}, expected);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
