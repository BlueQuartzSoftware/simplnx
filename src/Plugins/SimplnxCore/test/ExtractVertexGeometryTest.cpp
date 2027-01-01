#include "SimplnxCore/Filters/ExtractVertexGeometryFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/UnitTest/PendingDataStore.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>
#include <filesystem>
#include <fstream>
#include <memory>

namespace fs = std::filesystem;
using namespace nx::core;
using namespace nx::core::constants;
using namespace nx::core::unit_test;

namespace
{
const std::string k_ImageGeometryName = "ImageGeometry";
const std::string k_WrongGeometryName = "TriangleGeometry";
const std::string k_CellDataName = "Cell Data";
const std::string k_MaskName = "Mask (IQ)";

const std::string k_CellAttrMatName = "CellData";
const std::string k_CellAttrMat2Name = "CellData2";
const std::string k_WrongAttrMatName = "WrongAttrMatrix";
const std::string k_FloatArrayName = "FloatArray";
const std::string k_MaskArrayName = "MaskArray";
// const DataPath k_VertexDataContainerPath = {{"VertexDataContainer"}};

const DataPath k_InputImageGeometryPath = DataPath({k_ImageGeometryName});
const DataPath k_InputMaskPath = DataPath({k_ImageGeometryName, k_CellDataName, k_MaskName});
const DataPath k_InputAttrMatPath = DataPath({k_ImageGeometryName, k_CellDataName});

const DataPath k_ComputedVertexDataPath = DataPath({"Computed Vertex Geometry"});
const std::string k_SharedVertexListName = "Shared Vertex List";
const std::string k_VertexAttrMatName = "Vertex Data";

const std::vector<std::string> k_CopyMoveArrayNames = {"Confidence Index", "EulerAngles", "Image Quality", "Mask", "Mask (IQ)", "Phases"};

namespace extract_vertex_geometry_test
{
// -----------------------------------------------------------------------------
DataStructure CreateDataStructure()
{
  DataStructure dataStructure;

  // Create an ImageGeometry
  ImageGeom* imageGeomPtr = ImageGeom::Create(dataStructure, k_ImageGeometryName);
  std::vector<usize> dims = {10ULL, 20ULL, 30ULL};
  usize cellCount = std::accumulate(dims.begin(), dims.end(), static_cast<usize>(1), std::multiplies<>());
  imageGeomPtr->setDimensions(dims);

  // Create wrong geometry
  TriangleGeom::Create(dataStructure, k_WrongGeometryName);

  // Create the Cell AttributeMatrix
  auto cellAttrMatrixDims = std::vector<usize>(dims.rbegin(), dims.rend());
  AttributeMatrix* cellAttrMatPtr = AttributeMatrix::Create(dataStructure, k_CellAttrMatName, TupleShapeType::FromStorage(cellAttrMatrixDims), imageGeomPtr->getId());

  // Generate a "mask"
  BoolArrayType* maskDataPtr = BoolArrayType::CreateWithStore<BoolDataStoreType>(dataStructure, k_MaskArrayName, cellAttrMatrixDims, {1}, cellAttrMatPtr->getId());
  maskDataPtr->fill(true);
  (*maskDataPtr)[1] = false;
  (*maskDataPtr)[4] = false;
  (*maskDataPtr)[9] = false;
  (*maskDataPtr)[13] = false;
  (*maskDataPtr)[14] = false;

  AttributeMatrix* cellAttrMat2Ptr = AttributeMatrix::Create(dataStructure, k_CellAttrMat2Name, TupleShapeType::FromStorage(cellAttrMatrixDims), imageGeomPtr->getId());

  // Create a cell attribute array
  Float32ArrayType* f32DataPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, k_FloatArrayName, cellAttrMatrixDims, {1}, cellAttrMatPtr->getId());
  f32DataPtr->fill(45.243f);

  Float32ArrayType* f32Data2Ptr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, k_FloatArrayName, cellAttrMatrixDims, {1}, cellAttrMat2Ptr->getId());
  f32Data2Ptr->fill(45.243f);

  AttributeMatrix* wrongTuplesAttrMatrixPtr = AttributeMatrix::Create(dataStructure, k_WrongAttrMatName, TupleShapeType({3}), imageGeomPtr->getId());

  Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, k_FloatArrayName, {3}, {1}, wrongTuplesAttrMatrixPtr->getId());

  BoolArrayType::CreateWithStore<BoolDataStoreType>(dataStructure, k_MaskArrayName, {3}, {1}, wrongTuplesAttrMatrixPtr->getId());

  Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, k_FloatArrayName, {cellCount}, {1});

  Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, k_FloatArrayName, {cellCount}, {1}, imageGeomPtr->getId());

  return dataStructure;
}
} // namespace extract_vertex_geometry_test
} // namespace

TEST_CASE("SimplnxCore::ExtractVertexGeometry: Pending first input does not hide a cell count mismatch", "[SimplnxCore][ExtractVertexGeometry]")
{
  DataStructure data;
  auto* imagePtr = ImageGeom::Create(data, "Image");
  REQUIRE(imagePtr != nullptr);
  imagePtr->setDimensions({4, 1, 1});
  REQUIRE(Int32ArrayType::Create(data, "Pending", std::make_shared<unit_test::PendingDataStore<int32>>()) != nullptr);
  REQUIRE(Int32ArrayType::CreateWithStore<DataStore<int32>>(data, "Short", {3}, {1}) != nullptr);
  const ExtractVertexGeometryFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ExtractVertexGeometryFilter::k_InputGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_IncludedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>({DataPath({"Pending"}), DataPath({"Short"})}));
  const auto result = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().front().code == -2006);
}

TEST_CASE("SimplnxCore::ExtractVertexGeometry: Data Array With Wrong Tuple Count", "[SimplnxCore][ExtractVertexGeometry]")
{
  unit_test::LoadPlugins();

  // Instantiate the filter, a DataStructure object and an Arguments Object
  ExtractVertexGeometryFilter filter;
  DataStructure dataStructure = extract_vertex_geometry_test::CreateDataStructure();
  Arguments args;

  // Create default Parameters for the filter.
  args.insertOrAssign(ExtractVertexGeometryFilter::k_ArrayHandling_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(ArrayHandlingType::Move)));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_InputGeometryPath_Key, std::make_any<DataPath>(DataPath{{k_ImageGeometryName}}));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_IncludedDataArrayPaths_Key,
                      std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{DataPath{{k_ImageGeometryName, k_WrongAttrMatName, k_FloatArrayName}}}));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  REQUIRE(preflightResult.output_actions.invalid());
  REQUIRE(preflightResult.output_actions.errors().size() == 1);
  REQUIRE(preflightResult.output_actions.errors()[0].code == -2006);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ExtractVertexGeometry: Mask Array With Wrong Tuple Count", "[SimplnxCore][ExtractVertexGeometry]")
{
  unit_test::LoadPlugins();

  // Instantiate the filter, a DataStructure object and an Arguments Object
  ExtractVertexGeometryFilter filter;
  DataStructure dataStructure = extract_vertex_geometry_test::CreateDataStructure();
  Arguments args;

  // Create default Parameters for the filter.
  args.insertOrAssign(ExtractVertexGeometryFilter::k_ArrayHandling_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(ArrayHandlingType::Move)));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_InputGeometryPath_Key, std::make_any<DataPath>(DataPath{{k_ImageGeometryName}}));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_IncludedDataArrayPaths_Key,
                      std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{DataPath{{k_ImageGeometryName, k_CellAttrMatName, k_FloatArrayName}}}));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_UseMask_Key, std::make_any<bool>(true));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath{{k_ImageGeometryName, k_WrongAttrMatName, k_MaskArrayName}}));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  REQUIRE(preflightResult.output_actions.invalid());
  REQUIRE(preflightResult.output_actions.errors().size() == 1);
  REQUIRE(preflightResult.output_actions.errors()[0].code == -651);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ExtractVertexGeometry: Copy cell data arrays", "[SimplnxCore][ExtractVertexGeometry]")
{
  unit_test::LoadPlugins();
  //  Read Exemplar DREAM3D File Filter
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "extract_vertex_geometry.tar.gz", "extract_vertex_geometry");
  auto baseDataFilePath = fs::path(fmt::format("{}/extract_vertex_geometry/extract_vertex_geometry.dream3d", unit_test::k_TestFilesDir));

  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);
  auto* imageGeomPtr = dataStructure.getDataAs<ImageGeom>(k_InputImageGeometryPath);
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setUnits(IGeometry::LengthUnit::Micrometer);

  // Instantiate the filter, a DataStructure object and an Arguments Object
  ExtractVertexGeometryFilter filter;
  Arguments args;

  MultiArraySelectionParameter::ValueType arrayPaths;
  for(const auto& name : k_CopyMoveArrayNames)
  {
    arrayPaths.push_back(k_InputAttrMatPath.createChildPath(name));
  }

  // Create default Parameters for the filter.
  args.insertOrAssign(ExtractVertexGeometryFilter::k_InputGeometryPath_Key, std::make_any<DataPath>(k_InputImageGeometryPath));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_UseMask_Key, std::make_any<bool>(false));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(k_InputMaskPath));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_ArrayHandling_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(ArrayHandlingType::Copy)));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_IncludedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(arrayPaths));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_VertexGeometryPath_Key, std::make_any<DataPath>(k_ComputedVertexDataPath));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_SharedVertexListName_Key, std::make_any<std::string>(k_SharedVertexListName));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_VertexAttrMatrixName_Key, std::make_any<std::string>(k_VertexAttrMatName));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  // Execute the filter and check the result
  DataStructure preview = dataStructure;
  const auto applied = preflightResult.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto* outputPtr = preview.getDataAs<VertexGeom>(k_ComputedVertexDataPath);
  REQUIRE(outputPtr != nullptr);
  const auto* imagePtr = dataStructure.getDataAs<ImageGeom>(k_InputImageGeometryPath);
  REQUIRE(imagePtr != nullptr);
  CHECK(outputPtr->getNumberOfVertices() == imagePtr->getNumberOfCells());
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  const auto* vertexGeomPtr = dataStructure.getDataAs<VertexGeom>(k_ComputedVertexDataPath);
  REQUIRE(vertexGeomPtr != nullptr);
  CHECK(vertexGeomPtr->getUnits() == IGeometry::LengthUnit::Micrometer);

  // Write out the .dream3d file now
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  WriteTestDataStructure(dataStructure, fmt::format("{}/extract_vertex_geometry_copy.dream3d", unit_test::k_BinaryTestOutputDir));
#endif

  {
    DataPath exemplarAttrMat = DataPath({"Exemplar_Copy", "Vertex Data"});
    unit_test::CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarAttrMat, dataStructure, k_ComputedVertexDataPath.createChildPath(k_VertexAttrMatName), true);
  }

  {
    DataPath computedAttrMat = k_InputImageGeometryPath.createChildPath("Cell Data");
    DataPath exemplarAttrMat = DataPath({"ImageGeometry_Copy_Input", "Cell Data"});
    unit_test::CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarAttrMat, dataStructure, computedAttrMat, true);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ExtractVertexGeometry: Copy cell data arrays with mask", "[SimplnxCore][ExtractVertexGeometry]")
{
  unit_test::LoadPlugins();
  //  Read Exemplar DREAM3D File Filter
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "extract_vertex_geometry.tar.gz", "extract_vertex_geometry");
  auto baseDataFilePath = fs::path(fmt::format("{}/extract_vertex_geometry/extract_vertex_geometry.dream3d", unit_test::k_TestFilesDir));

  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);

  // Instantiate the filter, a DataStructure object and an Arguments Object
  ExtractVertexGeometryFilter filter;
  Arguments args;

  MultiArraySelectionParameter::ValueType arrayPaths;
  for(const auto& name : k_CopyMoveArrayNames)
  {
    arrayPaths.push_back(k_InputAttrMatPath.createChildPath(name));
  }

  // Create default Parameters for the filter.
  args.insertOrAssign(ExtractVertexGeometryFilter::k_InputGeometryPath_Key, std::make_any<DataPath>(k_InputImageGeometryPath));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_UseMask_Key, std::make_any<bool>(true));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(k_InputMaskPath));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_ArrayHandling_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(ArrayHandlingType::Copy)));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_IncludedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(arrayPaths));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_VertexGeometryPath_Key, std::make_any<DataPath>(k_ComputedVertexDataPath));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_SharedVertexListName_Key, std::make_any<std::string>(k_SharedVertexListName));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_VertexAttrMatrixName_Key, std::make_any<std::string>(k_VertexAttrMatName));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  // Execute the filter and check the result
  DataStructure preview = dataStructure;
  const auto applied = preflightResult.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto* outputPtr = preview.getDataAs<VertexGeom>(k_ComputedVertexDataPath);
  REQUIRE(outputPtr != nullptr);
  CHECK_FALSE(outputPtr->getVerticesRef().getNumberOfTuples().has_value());
  CHECK_FALSE(outputPtr->getVertexAttributeMatrixRef().getNumberOfTuples().has_value());
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // Write out the .dream3d file now
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  WriteTestDataStructure(dataStructure, fmt::format("{}/extract_vertex_geometry_copy_mask.dream3d", unit_test::k_BinaryTestOutputDir));
#endif

  {
    DataPath exemplarAttrMat = DataPath({"Exemplar_Copy_Mask", "Vertex Data"});
    unit_test::CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarAttrMat, dataStructure, k_ComputedVertexDataPath.createChildPath(k_VertexAttrMatName), true);
  }

  {
    DataPath computedAttrMat = k_InputImageGeometryPath.createChildPath("Cell Data");
    DataPath exemplarAttrMat = DataPath({"ImageGeometry_Copy_Mask_Input", "Cell Data"});
    unit_test::CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarAttrMat, dataStructure, computedAttrMat, true);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ExtractVertexGeometry: Move cell data arrays", "[SimplnxCore][ExtractVertexGeometry]")
{
  unit_test::LoadPlugins();
  //  Read Exemplar DREAM3D File Filter
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "extract_vertex_geometry.tar.gz", "extract_vertex_geometry");
  auto baseDataFilePath = fs::path(fmt::format("{}/extract_vertex_geometry/extract_vertex_geometry.dream3d", unit_test::k_TestFilesDir));

  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);

  // Instantiate the filter, a DataStructure object and an Arguments Object
  ExtractVertexGeometryFilter filter;
  Arguments args;

  MultiArraySelectionParameter::ValueType arrayPaths;
  for(const auto& name : k_CopyMoveArrayNames)
  {
    arrayPaths.push_back(k_InputAttrMatPath.createChildPath(name));
  }

  // Create default Parameters for the filter.
  args.insertOrAssign(ExtractVertexGeometryFilter::k_InputGeometryPath_Key, std::make_any<DataPath>(k_InputImageGeometryPath));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_UseMask_Key, std::make_any<bool>(false));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(k_InputMaskPath));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_ArrayHandling_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(ArrayHandlingType::Move)));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_IncludedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(arrayPaths));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_VertexGeometryPath_Key, std::make_any<DataPath>(k_ComputedVertexDataPath));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_SharedVertexListName_Key, std::make_any<std::string>(k_SharedVertexListName));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_VertexAttrMatrixName_Key, std::make_any<std::string>(k_VertexAttrMatName));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // Write out the .dream3d file now
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  WriteTestDataStructure(dataStructure, fmt::format("{}/extract_vertex_geometry_move.dream3d", unit_test::k_BinaryTestOutputDir));
#endif

  {
    DataPath exemplarAttrMat = DataPath({"Exemplar_Move", "Vertex Data"});
    unit_test::CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarAttrMat, dataStructure, k_ComputedVertexDataPath.createChildPath(k_VertexAttrMatName), true);
  }

  {
    DataPath computedAttrMat = k_InputImageGeometryPath.createChildPath("Cell Data");
    DataPath exemplarAttrMat = DataPath({"ImageGeometry_Move_Input", "Cell Data"});
    unit_test::CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarAttrMat, dataStructure, computedAttrMat, true);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ExtractVertexGeometry: Move cell data arrays with mask", "[SimplnxCore][ExtractVertexGeometry]")
{
  unit_test::LoadPlugins();
  //  Read Exemplar DREAM3D File Filter
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "extract_vertex_geometry.tar.gz", "extract_vertex_geometry");
  auto baseDataFilePath = fs::path(fmt::format("{}/extract_vertex_geometry/extract_vertex_geometry.dream3d", unit_test::k_TestFilesDir));

  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);

  // Instantiate the filter, a DataStructure object and an Arguments Object
  ExtractVertexGeometryFilter filter;
  Arguments args;

  MultiArraySelectionParameter::ValueType arrayPaths;
  for(const auto& name : k_CopyMoveArrayNames)
  {
    arrayPaths.push_back(k_InputAttrMatPath.createChildPath(name));
  }

  // Create default Parameters for the filter.
  args.insertOrAssign(ExtractVertexGeometryFilter::k_InputGeometryPath_Key, std::make_any<DataPath>(k_InputImageGeometryPath));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_UseMask_Key, std::make_any<bool>(true));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(k_InputMaskPath));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_ArrayHandling_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(ArrayHandlingType::Move)));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_IncludedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(arrayPaths));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_VertexGeometryPath_Key, std::make_any<DataPath>(k_ComputedVertexDataPath));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_SharedVertexListName_Key, std::make_any<std::string>(k_SharedVertexListName));
  args.insertOrAssign(ExtractVertexGeometryFilter::k_VertexAttrMatrixName_Key, std::make_any<std::string>(k_VertexAttrMatName));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // Write out the .dream3d file now
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  WriteTestDataStructure(dataStructure, fmt::format("{}/extract_vertex_geometry_move_mask.dream3d", unit_test::k_BinaryTestOutputDir));
#endif

  {
    DataPath exemplarAttrMat = DataPath({"Exemplar_Move_Mask", "Vertex Data"});
    unit_test::CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarAttrMat, dataStructure, k_ComputedVertexDataPath.createChildPath(k_VertexAttrMatName), true);
  }

  {
    DataPath computedAttrMat = k_InputImageGeometryPath.createChildPath("Cell Data");
    DataPath exemplarAttrMat = DataPath({"ImageGeometry_Move_Mask_Input", "Cell Data"});
    unit_test::CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarAttrMat, dataStructure, computedAttrMat, true);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ExtractVertexGeometryFilter: SIMPL Backwards Compatibility", "[SimplnxCore][ExtractVertexGeometryFilter][BackwardsCompatibility]")
{
  const std::string version = GENERATE("6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ExtractVertexGeometryFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ExtractVertexGeometryFilter>::uuid);
  if(version == "6_5")
  {
    CHECK(args.value<bool>(ExtractVertexGeometryFilter::k_UseMask_Key) == true);
    CHECK(args.value<DataPath>(ExtractVertexGeometryFilter::k_MaskArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  }
  CHECK(args.value<std::vector<DataPath>>(ExtractVertexGeometryFilter::k_IncludedDataArrayPaths_Key) ==
        std::vector<DataPath>{DataPath({"DataContainer", "CellData", "Phases"}), DataPath({"DataContainer", "CellData", "Intensity"})});
  CHECK(args.value<DataPath>(ExtractVertexGeometryFilter::k_InputGeometryPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<DataPath>(ExtractVertexGeometryFilter::k_VertexGeometryPath_Key) == DataPath({"ExtractedPoints"}));
}
