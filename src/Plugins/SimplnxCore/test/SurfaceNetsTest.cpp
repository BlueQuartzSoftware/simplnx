#include "SimplnxCore/Filters/Algorithms/SurfaceNets.hpp"
#include "SimplnxCore/Filters/Algorithms/SurfaceNetsScanline.hpp"
#include "SimplnxCore/Filters/Algorithms/TupleTransfer.hpp"
#include "SimplnxCore/Filters/QuickSurfaceMeshFilter.hpp"
#include "SimplnxCore/Filters/SurfaceNetsFilter.hpp"
#include "SimplnxCore/Filters/TriangleNormalFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Output.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/Meshing/TriangleUtilities.hpp"

#include <catch2/catch.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <string_view>

using namespace nx::core;
using namespace nx::core::unit_test;
using namespace nx::core::constants;

namespace
{
constexpr std::string_view k_SmallGeomName = "SurfaceNets Small Image";
constexpr std::string_view k_SmallCellName = "Cell Data";
constexpr std::string_view k_SmallFeatureName = "Feature Data";
const DataPath k_SmallGeomPath({std::string(k_SmallGeomName)});
const DataPath k_SmallCellPath = k_SmallGeomPath.createChildPath(std::string(k_SmallCellName));
const DataPath k_SmallFeaturePath = k_SmallGeomPath.createChildPath(std::string(k_SmallFeatureName));
const DataPath k_SmallFeatureIdsPath = k_SmallCellPath.createChildPath("FeatureIds");
const DataPath k_SmallCellIntPath = k_SmallCellPath.createChildPath("CellInt");
const DataPath k_SmallCellFloatPath = k_SmallCellPath.createChildPath("CellFloat");
const DataPath k_SmallCellBoolPath = k_SmallCellPath.createChildPath("CellBool");
const DataPath k_SmallFeatureVectorPath = k_SmallFeaturePath.createChildPath("FeatureVector");
const DataPath k_SmallOutputPath({"SurfaceNets Output"});

template <typename T>
class SurfaceNetsFailingReadStore : public DataStore<T>
{
public:
  SurfaceNetsFailingReadStore(const ShapeType& tupleShape, const ShapeType& componentShape, std::optional<T> value, int32 errorCode)
  : DataStore<T>(tupleShape, componentShape, value)
  , m_ErrorCode(errorCode)
  {
  }

  Result<> copyIntoBuffer(usize /*unused*/, nonstd::span<T> /*unused*/) const override
  {
    return MakeErrorResult(m_ErrorCode, "Injected SurfaceNets bulk-read failure");
  }

private:
  int32 m_ErrorCode;
};

template <typename T>
class SurfaceNetsFailingWriteStore : public DataStore<T>
{
public:
  SurfaceNetsFailingWriteStore(const ShapeType& tupleShape, const ShapeType& componentShape, std::optional<T> value, int32 errorCode)
  : DataStore<T>(tupleShape, componentShape, value)
  , m_ErrorCode(errorCode)
  {
  }

  Result<> copyFromBuffer(usize /*unused*/, nonstd::span<const T> /*unused*/) override
  {
    return MakeErrorResult(m_ErrorCode, "Injected SurfaceNets bulk-write failure");
  }

private:
  int32 m_ErrorCode;
};

struct SurfaceNetsFixture
{
  inline static const ShapeType k_CellShape = {2, 3, 4};
  inline static const ShapeType k_FeatureShape = {4};

  static void Create(DataStructure& dataStructure, bool useConfiguredStores, bool featureIdsInMemory = false, bool selectedCellOnly = false)
  {
    auto* imagePtr = ImageGeom::Create(dataStructure, std::string(k_SmallGeomName));
    REQUIRE(imagePtr != nullptr);
    imagePtr->setDimensions(SizeVec3Type{4, 3, 2});
    auto* cellDataPtr = AttributeMatrix::Create(dataStructure, std::string(k_SmallCellName), TupleShapeType::FromStorage(k_CellShape), imagePtr->getId());
    REQUIRE(cellDataPtr != nullptr);
    imagePtr->setCellData(*cellDataPtr);
    auto* featureDataPtr = AttributeMatrix::Create(dataStructure, std::string(k_SmallFeatureName), TupleShapeType::FromStorage(k_FeatureShape), imagePtr->getId());
    REQUIRE(featureDataPtr != nullptr);

    std::shared_ptr<AbstractDataStore<int32>> featureIdsStore;
    if(useConfiguredStores && !featureIdsInMemory)
    {
      featureIdsStore = data_store_utilities::CreateDataStore<int32>(dataStructure, k_SmallFeatureIdsPath, k_CellShape, {1});
    }
    else
    {
      featureIdsStore = std::make_shared<DataStore<int32>>(k_CellShape, ShapeType{1}, std::optional<int32>{});
    }
    REQUIRE(Int32ArrayType::Create(dataStructure, "FeatureIds", featureIdsStore, cellDataPtr->getId()) != nullptr);
    auto cellIntStore = useConfiguredStores ? data_store_utilities::CreateDataStore<int32>(dataStructure, k_SmallCellIntPath, k_CellShape, {2}) :
                                              std::make_shared<DataStore<int32>>(k_CellShape, ShapeType{2}, std::optional<int32>{});
    auto cellFloatStore = useConfiguredStores && !selectedCellOnly ? data_store_utilities::CreateDataStore<float32>(dataStructure, k_SmallCellFloatPath, k_CellShape, {3}) :
                                                                     std::make_shared<DataStore<float32>>(k_CellShape, ShapeType{3}, std::optional<float32>{});
    auto cellBoolStore = useConfiguredStores && !selectedCellOnly ? data_store_utilities::CreateDataStore<bool>(dataStructure, k_SmallCellBoolPath, k_CellShape, {1}) :
                                                                    std::make_shared<DataStore<bool>>(k_CellShape, ShapeType{1}, std::optional<bool>{});
    auto featureStore = useConfiguredStores && !selectedCellOnly ? data_store_utilities::CreateDataStore<float32>(dataStructure, k_SmallFeatureVectorPath, k_FeatureShape, {3}) :
                                                                   std::make_shared<DataStore<float32>>(k_FeatureShape, ShapeType{3}, std::optional<float32>{});
    REQUIRE(Int32ArrayType::Create(dataStructure, "CellInt", cellIntStore, cellDataPtr->getId()) != nullptr);
    REQUIRE(Float32ArrayType::Create(dataStructure, "CellFloat", cellFloatStore, cellDataPtr->getId()) != nullptr);
    REQUIRE(BoolArrayType::Create(dataStructure, "CellBool", cellBoolStore, cellDataPtr->getId()) != nullptr);
    REQUIRE(Float32ArrayType::Create(dataStructure, "FeatureVector", featureStore, featureDataPtr->getId()) != nullptr);

    std::array<int32, 24> featureIds{};
    std::array<int32, 48> cellInts{};
    std::array<float32, 72> cellFloats{};
    auto cellBools = std::make_unique<bool[]>(24);
    std::array<float32, 12> featureValues{};
    for(usize i = 0; i < featureIds.size(); i++)
    {
      featureIds[i] = static_cast<int32>((i % 4) == 0 ? 1 : ((i / 4) % 3) + 1);
      cellInts[2 * i] = static_cast<int32>(i);
      cellInts[2 * i + 1] = -static_cast<int32>(i);
      cellFloats[3 * i] = static_cast<float32>(i) + 0.25F;
      cellFloats[3 * i + 1] = -static_cast<float32>(i) - 0.5F;
      cellFloats[3 * i + 2] = static_cast<float32>(i % 5) * 1.25F;
      cellBools[i] = (i % 2) == 0;
    }
    for(usize i = 0; i < featureValues.size(); i++)
    {
      featureValues[i] = static_cast<float32>(i) + 0.125F;
    }
    auto featureIdsStoreWriteResult = featureIdsStore->copyFromBuffer(0, nonstd::span<const int32>(featureIds.data(), featureIds.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(featureIdsStoreWriteResult);
    auto cellIntStoreWriteResult = cellIntStore->copyFromBuffer(0, nonstd::span<const int32>(cellInts.data(), cellInts.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(cellIntStoreWriteResult);
    auto cellFloatStoreWriteResult = cellFloatStore->copyFromBuffer(0, nonstd::span<const float32>(cellFloats.data(), cellFloats.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(cellFloatStoreWriteResult);
    auto cellBoolStoreWriteResult = cellBoolStore->copyFromBuffer(0, nonstd::span<const bool>(cellBools.get(), featureIds.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(cellBoolStoreWriteResult);
    auto featureStoreWriteResult = featureStore->copyFromBuffer(0, nonstd::span<const float32>(featureValues.data(), featureValues.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(featureStoreWriteResult);
  }

  static Arguments ArgumentsFor(bool smoothing, bool repairTriangleWinding = false)
  {
    Arguments args;
    args.insertOrAssign(SurfaceNetsFilter::k_RepairTriangleWinding_Key, std::make_any<bool>(repairTriangleWinding));
    args.insertOrAssign(SurfaceNetsFilter::k_ApplySmoothing_Key, std::make_any<bool>(smoothing));
    args.insertOrAssign(SurfaceNetsFilter::k_MaxDistanceFromVoxelCenter_Key, std::make_any<float32>(1.0F));
    args.insertOrAssign(SurfaceNetsFilter::k_RelaxationFactor_Key, std::make_any<float32>(0.5F));
    args.insertOrAssign(SurfaceNetsFilter::k_SmoothingIterations_Key, std::make_any<int32>(3));
    args.insertOrAssign(SurfaceNetsFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(k_SmallGeomPath));
    args.insertOrAssign(SurfaceNetsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(k_SmallFeatureIdsPath));
    args.insertOrAssign(SurfaceNetsFilter::k_SelectedDataArrayPaths_Key,
                        std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{k_SmallCellIntPath, k_SmallCellFloatPath, k_SmallCellBoolPath}));
    args.insertOrAssign(SurfaceNetsFilter::k_SelectedFeatureDataArrayPaths_Key,
                        std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{k_SmallFeatureVectorPath}));
    args.insertOrAssign(SurfaceNetsFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(k_SmallOutputPath));
    args.insertOrAssign(SurfaceNetsFilter::k_VertexDataGroupName_Key, std::make_any<std::string>(k_VertexDataGroupName));
    args.insertOrAssign(SurfaceNetsFilter::k_NodeTypesArrayName_Key, std::make_any<std::string>(k_NodeTypeArrayName));
    args.insertOrAssign(SurfaceNetsFilter::k_FaceDataGroupName_Key, std::make_any<std::string>(k_FaceDataGroupName));
    args.insertOrAssign(SurfaceNetsFilter::k_FaceLabelsArrayName_Key, std::make_any<std::string>(k_FaceLabelsWithSpaces));
    return args;
  }
};

void CompareSmallOutputs(const DataStructure& expected, const DataStructure& actual)
{
  const auto facePath = k_SmallOutputPath.createChildPath(k_FaceDataGroupName);
  const auto vertexPath = k_SmallOutputPath.createChildPath(k_VertexDataGroupName);
  CompareDataArrays<IGeometry::MeshIndexType>(expected.getDataRefAs<IDataArray>(k_SmallOutputPath.createChildPath(TriangleGeom::k_SharedFacesListName)),
                                              actual.getDataRefAs<IDataArray>(k_SmallOutputPath.createChildPath(TriangleGeom::k_SharedFacesListName)));
  CompareDataArrays<float32>(expected.getDataRefAs<IDataArray>(k_SmallOutputPath.createChildPath(INodeGeometry0D::k_SharedVertexListName)),
                             actual.getDataRefAs<IDataArray>(k_SmallOutputPath.createChildPath(INodeGeometry0D::k_SharedVertexListName)));
  CompareDataArrays<int8>(expected.getDataRefAs<IDataArray>(vertexPath.createChildPath(k_NodeTypeArrayName)), actual.getDataRefAs<IDataArray>(vertexPath.createChildPath(k_NodeTypeArrayName)));
  CompareDataArrays<int32>(expected.getDataRefAs<IDataArray>(facePath.createChildPath(k_FaceLabelsWithSpaces)), actual.getDataRefAs<IDataArray>(facePath.createChildPath(k_FaceLabelsWithSpaces)));
  CompareDataArrays<int32>(expected.getDataRefAs<IDataArray>(facePath.createChildPath("CellInt")), actual.getDataRefAs<IDataArray>(facePath.createChildPath("CellInt")));
  CompareDataArrays<float32>(expected.getDataRefAs<IDataArray>(facePath.createChildPath("CellFloat")), actual.getDataRefAs<IDataArray>(facePath.createChildPath("CellFloat")));
  CompareDataArrays<bool>(expected.getDataRefAs<IDataArray>(facePath.createChildPath("CellBool")), actual.getDataRefAs<IDataArray>(facePath.createChildPath("CellBool")));
  CompareDataArrays<float32>(expected.getDataRefAs<IDataArray>(facePath.createChildPath("FeatureVector")), actual.getDataRefAs<IDataArray>(facePath.createChildPath("FeatureVector")));
}

/**
 * @brief Checks the generated mesh and transferred values against the fixture.
 * @param dataStructure Contains one selected algorithm's output.
 */
void RequireSmallOutputValues(const DataStructure& dataStructure)
{
  const auto facePath = k_SmallOutputPath.createChildPath(k_FaceDataGroupName);
  const auto facesPath = k_SmallOutputPath.createChildPath(TriangleGeom::k_SharedFacesListName);
  const auto verticesPath = k_SmallOutputPath.createChildPath(INodeGeometry0D::k_SharedVertexListName);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<DataArray<IGeometry::MeshIndexType>>(facesPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(verticesPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(facePath.createChildPath(k_FaceLabelsWithSpaces)));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(facePath.createChildPath("CellInt")));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(facePath.createChildPath("CellFloat")));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<BoolArrayType>(facePath.createChildPath("CellBool")));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(facePath.createChildPath("FeatureVector")));
  const auto& faces = dataStructure.getDataRefAs<DataArray<IGeometry::MeshIndexType>>(facesPath);
  const auto& vertices = dataStructure.getDataRefAs<Float32ArrayType>(verticesPath);
  const auto& labels = dataStructure.getDataRefAs<Int32ArrayType>(facePath.createChildPath(k_FaceLabelsWithSpaces));
  const auto& ints = dataStructure.getDataRefAs<Int32ArrayType>(facePath.createChildPath("CellInt"));
  const auto& floats = dataStructure.getDataRefAs<Float32ArrayType>(facePath.createChildPath("CellFloat"));
  const auto& bools = dataStructure.getDataRefAs<BoolArrayType>(facePath.createChildPath("CellBool"));
  const auto& features = dataStructure.getDataRefAs<Float32ArrayType>(facePath.createChildPath("FeatureVector"));
  // The 4x3x2 box has 52 exterior voxel faces. Its labels add 12
  // internal y-faces and four internal x-faces. Each face gives two triangles.
  constexpr usize k_TriangleCount = 2ULL * (52 + 12 + 4);
  REQUIRE(RequireTupleCount(faces.getNumberOfTuples()) == k_TriangleCount);
  REQUIRE(faces.getNumberOfComponents() == 3);
  REQUIRE(vertices.getNumberOfComponents() == 3);
  REQUIRE(RequireTupleCount(vertices.getNumberOfTuples()) > 0);
  REQUIRE(labels.getSize() == 2 * k_TriangleCount);
  REQUIRE(ints.getSize() == 4 * k_TriangleCount);
  REQUIRE(floats.getSize() == 6 * k_TriangleCount);
  REQUIRE(bools.getSize() == 2 * k_TriangleCount);
  REQUIRE(features.getSize() == 6 * k_TriangleCount);
  for(usize valueIdx = 0; valueIdx < vertices.getSize(); ++valueIdx)
  {
    CHECK(std::isfinite(vertices[valueIdx]));
  }
  for(usize faceIdx = 0; faceIdx < k_TriangleCount; ++faceIdx)
  {
    CAPTURE(faceIdx);
    for(usize compIdx = 0; compIdx < 3; ++compIdx)
    {
      REQUIRE(faces[3 * faceIdx + compIdx] < RequireTupleCount(vertices.getNumberOfTuples()));
      CHECK(faces[3 * faceIdx + compIdx] != faces[3 * faceIdx + (compIdx + 1) % 3]);
    }
    std::array<int32, 2> sourceLabels = {};
    for(usize sideIdx = 0; sideIdx < 2; ++sideIdx)
    {
      const usize side = 2 * faceIdx + sideIdx;
      // CellFloat's first component distinguishes exterior zeroes from
      // input cell zero, whose first component is 0.25.
      if(floats[3 * side] == 0.0F)
      {
        sourceLabels[sideIdx] = -1;
        CHECK(ints[2 * side] == 0);
        CHECK(ints[2 * side + 1] == 0);
        CHECK_FALSE(bools[side]);
        for(usize compIdx = 0; compIdx < 3; ++compIdx)
        {
          CHECK(floats[3 * side + compIdx] == 0.0F);
          CHECK(features[3 * side + compIdx] == 0.0F);
        }
        continue;
      }
      const int32 sourceIdx = ints[2 * side];
      REQUIRE(sourceIdx >= 0);
      REQUIRE(sourceIdx < 24);
      const int32 label = sourceIdx % 4 == 0 ? 1 : (sourceIdx / 4) % 3 + 1;
      sourceLabels[sideIdx] = label;
      CHECK(ints[2 * side + 1] == -sourceIdx);
      CHECK(floats[3 * side] == static_cast<float32>(sourceIdx) + 0.25F);
      CHECK(floats[3 * side + 1] == -static_cast<float32>(sourceIdx) - 0.5F);
      CHECK(floats[3 * side + 2] == static_cast<float32>(sourceIdx % 5) * 1.25F);
      CHECK(bools[side] == (sourceIdx % 2 == 0));
      for(usize compIdx = 0; compIdx < 3; ++compIdx)
      {
        CHECK(features[3 * side + compIdx] == static_cast<float32>(3ULL * label + compIdx) + 0.125F);
      }
    }
    // Face labels are sorted; tuple transfer preserves source-side order.
    CHECK(labels[2 * faceIdx] == std::min(sourceLabels[0], sourceLabels[1]));
    CHECK(labels[2 * faceIdx + 1] == std::max(sourceLabels[0], sourceLabels[1]));
    CHECK(labels[2 * faceIdx] < labels[2 * faceIdx + 1]);
  }
}

SurfaceNetsInputValues CreateInputValues(const Arguments& args)
{
  SurfaceNetsInputValues values;
  values.apply_smoothing = args.value<bool>(SurfaceNetsFilter::k_ApplySmoothing_Key);
  values.repair_triangle_winding = args.value<bool>(SurfaceNetsFilter::k_RepairTriangleWinding_Key);
  values.smoothing_iterations = args.value<int32>(SurfaceNetsFilter::k_SmoothingIterations_Key);
  values.max_distance_from_voxel = args.value<float32>(SurfaceNetsFilter::k_MaxDistanceFromVoxelCenter_Key);
  values.relaxation_factor = args.value<float32>(SurfaceNetsFilter::k_RelaxationFactor_Key);
  values.grid_geom_data_path = args.value<DataPath>(SurfaceNetsFilter::k_GridGeometryDataPath_Key);
  values.feature_ids_array_path = args.value<DataPath>(SurfaceNetsFilter::k_CellFeatureIdsArrayPath_Key);
  values.selected_cell_data_array_paths = args.value<MultiArraySelectionParameter::ValueType>(SurfaceNetsFilter::k_SelectedDataArrayPaths_Key);
  values.selected_feature_data_array_paths = args.value<MultiArraySelectionParameter::ValueType>(SurfaceNetsFilter::k_SelectedFeatureDataArrayPaths_Key);
  values.triangle_geometry_path = args.value<DataPath>(SurfaceNetsFilter::k_CreatedTriangleGeometryPath_Key);
  values.vertex_group_data_path = values.triangle_geometry_path.createChildPath(args.value<std::string>(SurfaceNetsFilter::k_VertexDataGroupName_Key));
  values.node_types_data_path = values.vertex_group_data_path.createChildPath(args.value<std::string>(SurfaceNetsFilter::k_NodeTypesArrayName_Key));
  values.face_group_data_path = values.triangle_geometry_path.createChildPath(args.value<std::string>(SurfaceNetsFilter::k_FaceDataGroupName_Key));
  values.face_labels_data_path = values.face_group_data_path.createChildPath(args.value<std::string>(SurfaceNetsFilter::k_FaceLabelsArrayName_Key));
  for(const auto& path : values.selected_cell_data_array_paths)
  {
    values.created_data_array_paths.push_back(values.face_group_data_path.createChildPath(path.getTargetName()));
  }
  for(const auto& path : values.selected_feature_data_array_paths)
  {
    values.created_data_array_paths.push_back(values.face_group_data_path.createChildPath(path.getTargetName()));
  }
  return values;
}

void CreateOutputs(DataStructure& dataStructure, const Arguments& args)
{
  SurfaceNetsFilter filter;
  auto preflight = filter.preflight(dataStructure, args);
  if(preflight.output_actions.invalid())
  {
    for(const auto& error : preflight.output_actions.errors())
    {
      INFO("Preflight error code: " << error.code);
    }
  }
  REQUIRE(preflight.output_actions.valid());
  const auto values = CreateInputValues(args);
  unit_test::RequireAutomaticCreateArrayActions(preflight.output_actions, 2 + values.created_data_array_paths.size());
  std::vector<DataPath> expectedArrayPaths = {values.node_types_data_path, values.face_labels_data_path};
  expectedArrayPaths.insert(expectedArrayPaths.end(), values.created_data_array_paths.begin(), values.created_data_array_paths.end());
  unit_test::RequireAutomaticCreateArrayActions(preflight.output_actions, expectedArrayPaths);
  auto applyResult = preflight.output_actions.value().applyAll(dataStructure, IDataAction::Mode::Execute);
  if(applyResult.invalid())
  {
    for(const auto& error : applyResult.errors())
    {
      INFO("Output-action error code: " << error.code);
    }
  }
  REQUIRE(applyResult.valid());
}

void RequireSmallOutputStores(const DataStructure& dataStructure, const bool expectedOutOfCore)
{
  const auto faceDataPath = k_SmallOutputPath.createChildPath(k_FaceDataGroupName);
  const auto vertexDataPath = k_SmallOutputPath.createChildPath(k_VertexDataGroupName);
  const std::array<DataPath, 8> paths = {
      k_SmallOutputPath.createChildPath(INodeGeometry0D::k_SharedVertexListName),
      k_SmallOutputPath.createChildPath(TriangleGeom::k_SharedFacesListName),
      vertexDataPath.createChildPath(k_NodeTypeArrayName),
      faceDataPath.createChildPath(k_FaceLabelsWithSpaces),
      faceDataPath.createChildPath("CellInt"),
      faceDataPath.createChildPath("CellFloat"),
      faceDataPath.createChildPath("CellBool"),
      faceDataPath.createChildPath("FeatureVector"),
  };
  for(const auto& path : paths)
  {
    REQUIRE(IsOutOfCore(dataStructure.getDataRefAs<IDataArray>(path)) == expectedOutOfCore);
  }
}

void RequireLargeTransferValue(AbstractDataStore<int32>& store, const usize offset, const int32 expected)
{
  int32 value = 0;
  auto storeReadResult = store.copyIntoBuffer(offset, nonstd::span<int32>(&value, 1));
  SIMPLNX_RESULT_REQUIRE_VALID(storeReadResult);
  REQUIRE(value == expected);
}
} // namespace

TEST_CASE("SimplnxCore::SurfaceNetsFilter: Feature DataArray tuple bounds", "[SimplnxCore][SurfaceNetsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, std::string(k_SmallGeomName));
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({2, 1, 1});
  REQUIRE(imageGeomPtr->setOrigin({0, 0, 0}).valid());
  REQUIRE(imageGeomPtr->setSpacing({1, 1, 1}).valid());
  auto* cellAmPtr = AttributeMatrix::Create(dataStructure, std::string(k_SmallCellName), TupleShapeType({1, 1, 2}), imageGeomPtr->getId());
  REQUIRE(cellAmPtr != nullptr);
  imageGeomPtr->setCellData(*cellAmPtr);
  auto featureIdsStore = data_store_utilities::CreateDataStore<int32>(dataStructure, k_SmallFeatureIdsPath, {1, 1, 2}, {1});
  auto* featureIdsPtr = Int32ArrayType::Create(dataStructure, "FeatureIds", featureIdsStore, cellAmPtr->getId());
  REQUIRE(featureIdsPtr != nullptr);
  (*featureIdsPtr)[0] = 1;
  (*featureIdsPtr)[1] = 2;
  auto* featureAmPtr = AttributeMatrix::Create(dataStructure, std::string(k_SmallFeatureName), TupleShapeType({2}), imageGeomPtr->getId());
  REQUIRE(featureAmPtr != nullptr);
  auto featureStore = data_store_utilities::CreateDataStore<float32>(dataStructure, k_SmallFeatureVectorPath, {2}, {3});
  auto* featureValuesPtr = Float32ArrayType::Create(dataStructure, "FeatureVector", featureStore, featureAmPtr->getId());
  REQUIRE(featureValuesPtr != nullptr);
  featureValuesPtr->fill(7.0F);

  SurfaceNetsFilter filter;
  auto args = SurfaceNetsFixture::ArgumentsFor(false);
  args.insertOrAssign(SurfaceNetsFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>());
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE(executeResult.result.errors().size() == 1);
  REQUIRE(executeResult.result.errors()[0].code == -62073);
  // Direct validation can reject the feature ID before either matrix is sized.
  const auto* meshPtr = dataStructure.getDataAs<TriangleGeom>(k_SmallOutputPath);
  REQUIRE(meshPtr != nullptr);
  for(const auto* matrixPtr : {meshPtr->getVertexAttributeMatrix(), meshPtr->getFaceAttributeMatrix()})
  {
    REQUIRE(matrixPtr != nullptr);
    for(const auto& [id, child] : *matrixPtr)
    {
      const auto* arrayPtr = dynamic_cast<const IDataArray*>(child.get());
      REQUIRE(arrayPtr != nullptr);
      if(matrixPtr->getNumberOfTuples().has_value())
      {
        CHECK(matrixPtr->getShape().compareShape(arrayPtr->getTupleShape()) == ShapeComparison::Equal);
      }
      else
      {
        CHECK_FALSE(arrayPtr->getNumberOfTuples().has_value());
      }
    }
  }
}

TEST_CASE("SimplnxCore::SurfaceNetsFilter: Cell Data tuple count validation", "[SimplnxCore][SurfaceNetsFilter]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure;
  SurfaceNetsFixture::Create(dataStructure, false);
  SurfaceNetsFilter filter;
  auto args = SurfaceNetsFixture::ArgumentsFor(false);
  int32 expectedCode = -56350;

  SECTION("Cell Feature Ids have too few tuples")
  {
    auto* otherAmPtr = AttributeMatrix::Create(dataStructure, "Other Cell Data", TupleShapeType({12}));
    REQUIRE(otherAmPtr != nullptr);
    auto* featureIdsPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Other Feature Ids", ShapeType{12}, {1}, otherAmPtr->getId());
    REQUIRE(featureIdsPtr != nullptr);
    featureIdsPtr->fill(1);
    args.insertOrAssign(SurfaceNetsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Other Cell Data", "Other Feature Ids"})));
  }
  SECTION("Selected cell DataArray has too few tuples")
  {
    auto* otherAmPtr = AttributeMatrix::Create(dataStructure, "Other Cell Data", TupleShapeType({12}));
    REQUIRE(otherAmPtr != nullptr);
    auto* cellValuesPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, "Other Cell Values", ShapeType{12}, {1}, otherAmPtr->getId());
    REQUIRE(cellValuesPtr != nullptr);
    cellValuesPtr->fill(7);
    args.insertOrAssign(SurfaceNetsFilter::k_SelectedDataArrayPaths_Key,
                        std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{k_SmallCellIntPath, DataPath({"Other Cell Data", "Other Cell Values"})}));
    expectedCode = -56351;
  }
  IFilter::PreflightResult preflightResult;
  REQUIRE_NOTHROW(preflightResult = filter.preflight(dataStructure, args));
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors().size() == 1);
  REQUIRE(preflightResult.output_actions.errors()[0].code == expectedCode);
  REQUIRE(preflightResult.output_actions.errors()[0].message.find("12 tuples") != std::string::npos);
  REQUIRE(preflightResult.output_actions.errors()[0].message.find("24 cells") != std::string::npos);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::SurfaceNetsFilter: Cell arrays in another Attribute Matrix", "[SimplnxCore][SurfaceNetsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  const bool assignCellData = GENERATE(false, true);
  CAPTURE(assignCellData);

  DataStructure dataStructure;
  SurfaceNetsFixture::Create(dataStructure, true);
  if(!assignCellData)
  {
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(k_SmallGeomPath));
    dataStructure.getDataRefAs<ImageGeom>(k_SmallGeomPath).setCellData(std::nullopt);
  }
  const DataPath otherDataPath({"Other Cell Data"});
  const DataPath featureIdsPath = otherDataPath.createChildPath("Other Feature Ids");
  const DataPath cellValuesPath = otherDataPath.createChildPath("Other Cell Values");
  auto* otherAmPtr = AttributeMatrix::Create(dataStructure, otherDataPath.getTargetName(), TupleShapeType::FromStorage(SurfaceNetsFixture::k_CellShape));
  REQUIRE(otherAmPtr != nullptr);
  auto featureIdsStore = data_store_utilities::CreateDataStore<int32>(dataStructure, featureIdsPath, SurfaceNetsFixture::k_CellShape, {1});
  auto* featureIdsPtr = Int32ArrayType::Create(dataStructure, featureIdsPath.getTargetName(), featureIdsStore, otherAmPtr->getId());
  REQUIRE(featureIdsPtr != nullptr);
  featureIdsPtr->fill(1);
  auto cellValuesStore = data_store_utilities::CreateDataStore<int32>(dataStructure, cellValuesPath, SurfaceNetsFixture::k_CellShape, {1});
  auto* cellValuesPtr = Int32ArrayType::Create(dataStructure, cellValuesPath.getTargetName(), cellValuesStore, otherAmPtr->getId());
  REQUIRE(cellValuesPtr != nullptr);
  cellValuesPtr->fill(7);

  SurfaceNetsFilter filter;
  auto args = SurfaceNetsFixture::ArgumentsFor(false);
  args.insertOrAssign(SurfaceNetsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(featureIdsPath));
  args.insertOrAssign(SurfaceNetsFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(MultiArraySelectionParameter::ValueType{cellValuesPath}));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  const auto* triangleGeomPtr = dataStructure.getDataAs<TriangleGeom>(k_SmallOutputPath);
  REQUIRE(triangleGeomPtr != nullptr);
  REQUIRE(triangleGeomPtr->getNumberOfFaces() > 0);
  const auto* copiedValuesPtr = dataStructure.getDataAs<Int32ArrayType>(k_SmallOutputPath.createChildPath(k_FaceDataGroupName).createChildPath(cellValuesPath.getTargetName()));
  REQUIRE(copiedValuesPtr != nullptr);
  REQUIRE(RequireTupleCount(copiedValuesPtr->getNumberOfTuples()) == triangleGeomPtr->getNumberOfFaces());
  REQUIRE(copiedValuesPtr->getNumberOfComponents() == 2);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::SurfaceNetsFilter: Smoothing range validation", "[SimplnxCore][SurfaceNetsFilter]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure;
  SurfaceNetsFixture::Create(dataStructure, false);
  SurfaceNetsFilter filter;
  auto args = SurfaceNetsFixture::ArgumentsFor(true);
  int32 expectedCode = -56352;

  SECTION("Negative Max Distance from Voxel Center")
  {
    args.insertOrAssign(SurfaceNetsFilter::k_MaxDistanceFromVoxelCenter_Key, std::make_any<float32>(-0.25F));
  }
  SECTION("Negative Relaxation Iterations")
  {
    args.insertOrAssign(SurfaceNetsFilter::k_SmoothingIterations_Key, std::make_any<int32>(-1));
    expectedCode = -56353;
  }

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors().size() == 1);
  REQUIRE(preflightResult.output_actions.errors()[0].code == expectedCode);
}

TEST_CASE("SimplnxCore::SurfaceNetsFilter: Smoothing validation boundaries", "[SimplnxCore][SurfaceNetsFilter]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure;
  SurfaceNetsFixture::Create(dataStructure, false);
  SurfaceNetsFilter filter;
  auto args = SurfaceNetsFixture::ArgumentsFor(true);

  SECTION("Zero distance and iterations are valid")
  {
    args.insertOrAssign(SurfaceNetsFilter::k_MaxDistanceFromVoxelCenter_Key, std::make_any<float32>(0.0F));
    args.insertOrAssign(SurfaceNetsFilter::k_SmoothingIterations_Key, std::make_any<int32>(0));
  }
  SECTION("Negative values are ignored when smoothing is off")
  {
    args.insertOrAssign(SurfaceNetsFilter::k_ApplySmoothing_Key, std::make_any<bool>(false));
    args.insertOrAssign(SurfaceNetsFilter::k_MaxDistanceFromVoxelCenter_Key, std::make_any<float32>(-0.25F));
    args.insertOrAssign(SurfaceNetsFilter::k_SmoothingIterations_Key, std::make_any<int32>(-1));
  }

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
}

TEST_CASE("SimplnxCore::SurfaceNetsFilter: generated direct and scanline parity", "[SimplnxCore][SurfaceNetsFilter]")
{
  unit_test::LoadPlugins();
  for(const bool smoothing : {false, true})
  {
    CAPTURE(smoothing);
    DataStructure expectedData;
    bool hasExpectedData = false;
    const auto scenarios = SelectAlgorithmTestScenariosForInMemoryStores();
    for(const auto scenario : scenarios)
    {
      CAPTURE(scenario);
      AlgorithmTestScope scope(scenario);
      DataStructure dataStructure;
      SurfaceNetsFixture::Create(dataStructure, false);
      SurfaceNetsFilter filter;
      auto result = scope.executeFilter(filter, dataStructure, SurfaceNetsFixture::ArgumentsFor(smoothing));
      SIMPLNX_RESULT_REQUIRE_VALID(result.result);
      RequireSmallOutputValues(dataStructure);
      unit_test::CheckArraysInheritTupleDims(dataStructure);
      if(hasExpectedData)
      {
        CompareSmallOutputs(expectedData, dataStructure);
      }
      else
      {
        expectedData = std::move(dataStructure);
        hasExpectedData = true;
      }
    }
  }
}

#if SIMPLNX_TEST_ALGORITHM_PATH != 2
TEST_CASE("SimplnxCore::SurfaceNets: scanline bulk failures propagate", "[SimplnxCore][SurfaceNetsFilter]")
{
  unit_test::LoadPlugins();
  constexpr int32 k_ReadError = -73101;
  constexpr int32 k_WriteError = -73102;

  SECTION("FeatureIds classification read")
  {
    DataStructure dataStructure;
    SurfaceNetsFixture::Create(dataStructure, false);
    const auto& cellData = dataStructure.getDataRefAs<AttributeMatrix>(k_SmallCellPath);
    dataStructure.removeData(k_SmallFeatureIdsPath);
    auto store = std::make_shared<SurfaceNetsFailingReadStore<int32>>(SurfaceNetsFixture::k_CellShape, ShapeType{1}, int32{1}, k_ReadError);
    REQUIRE(Int32ArrayType::Create(dataStructure, "FeatureIds", store, cellData.getId()) != nullptr);
    const Arguments args = SurfaceNetsFixture::ArgumentsFor(false);
    CreateOutputs(dataStructure, args);
    auto values = CreateInputValues(args);
    std::atomic_bool shouldCancel = false;
    auto result = SurfaceNetsScanline(dataStructure, {}, shouldCancel, &values)();
    REQUIRE(result.invalid());
    REQUIRE(result.errors().front().code == k_ReadError);
  }

  SECTION("selected cell source read")
  {
    DataStructure dataStructure;
    SurfaceNetsFixture::Create(dataStructure, false);
    const auto& cellData = dataStructure.getDataRefAs<AttributeMatrix>(k_SmallCellPath);
    dataStructure.removeData(k_SmallCellIntPath);
    auto store = std::make_shared<SurfaceNetsFailingReadStore<int32>>(SurfaceNetsFixture::k_CellShape, ShapeType{2}, int32{1}, k_ReadError);
    REQUIRE(Int32ArrayType::Create(dataStructure, "CellInt", store, cellData.getId()) != nullptr);
    const Arguments args = SurfaceNetsFixture::ArgumentsFor(false);
    CreateOutputs(dataStructure, args);
    auto values = CreateInputValues(args);
    std::atomic_bool shouldCancel = false;
    auto result = SurfaceNetsScanline(dataStructure, {}, shouldCancel, &values)();
    REQUIRE(result.invalid());
    REQUIRE(result.errors().front().code == k_ReadError);
  }

  SECTION("created transfer output write")
  {
    DataStructure dataStructure;
    SurfaceNetsFixture::Create(dataStructure, false);
    const Arguments args = SurfaceNetsFixture::ArgumentsFor(false);
    CreateOutputs(dataStructure, args);
    const auto outputPath = k_SmallOutputPath.createChildPath(k_FaceDataGroupName).createChildPath("CellInt");
    // Materialize the test matrix before installing the failing store. First resolution replaces pending stores.
    auto* matrixPtr = dataStructure.getDataAs<AttributeMatrix>(outputPath.getParent());
    REQUIRE(matrixPtr != nullptr);
    const auto materialized = matrixPtr->resizeTuples({0});
    SIMPLNX_RESULT_REQUIRE_VALID(materialized);
    auto* outputPtr = dataStructure.getDataAs<Int32ArrayType>(outputPath);
    REQUIRE(outputPtr != nullptr);
    const auto installed = outputPtr->setDataStore(std::make_shared<SurfaceNetsFailingWriteStore<int32>>(ShapeType{0}, ShapeType{2, 2}, int32{0}, k_WriteError));
    SIMPLNX_RESULT_REQUIRE_VALID(installed);
    auto values = CreateInputValues(args);
    std::atomic_bool shouldCancel = false;
    auto result = SurfaceNetsScanline(dataStructure, {}, shouldCancel, &values)();
    REQUIRE(result.invalid());
    REQUIRE(result.errors().front().code == k_WriteError);
  }
}

TEST_CASE("SimplnxCore::SurfaceNets: pre-cancelled scanline does not write", "[SimplnxCore][SurfaceNetsFilter]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure;
  SurfaceNetsFixture::Create(dataStructure, false);
  const Arguments args = SurfaceNetsFixture::ArgumentsFor(false);
  CreateOutputs(dataStructure, args);
  auto values = CreateInputValues(args);
  std::atomic_bool shouldCancel = true;
  auto result = SurfaceNetsScanline(dataStructure, {}, shouldCancel, &values)();
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  const auto& geometry = dataStructure.getDataRefAs<TriangleGeom>(k_SmallOutputPath);
  CHECK_FALSE(geometry.getVerticesRef().getNumberOfTuples().has_value());
  CHECK_FALSE(geometry.getFacesRef().getNumberOfTuples().has_value());
  CHECK_FALSE(geometry.getVertexAttributeMatrixRef().getNumberOfTuples().has_value());
  CHECK_FALSE(geometry.getFaceAttributeMatrixRef().getNumberOfTuples().has_value());
}

TEST_CASE("SimplnxCore::TupleTransfer: large-component direct fallback", "[SimplnxCore][SurfaceNetsFilter][OOC]")
{
  constexpr usize k_Components = detail::k_TransferPageValues + 1;
  constexpr usize k_ValuesPerFace = k_Components * 2;
  DataStructure dataStructure;
  const DataPath sourcePath({"Direct Source"});
  const DataPath destinationPath({"Direct Destination"});
  auto* sourcePtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, sourcePath.getTargetName(), ShapeType{3}, ShapeType{k_Components});
  auto* destinationPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, destinationPath.getTargetName(), ShapeType{2}, ShapeType{2, k_Components});
  REQUIRE(sourcePtr != nullptr);
  REQUIRE(destinationPtr != nullptr);

  auto sourceValues = std::make_unique<int32[]>(3 * k_Components);
  for(usize tuple = 0; tuple < 3; tuple++)
  {
    for(usize component = 0; component < k_Components; component++)
    {
      sourceValues[tuple * k_Components + component] = static_cast<int32>(tuple * 1000000 + component);
    }
  }
  auto sourceWriteResult = sourcePtr->getDataStoreRef().copyFromBuffer(0, nonstd::span<const int32>(sourceValues.get(), 3 * k_Components));
  SIMPLNX_RESULT_REQUIRE_VALID(sourceWriteResult);

  const std::array<SurfaceNetsTransferData, 2> records = {
      SurfaceNetsTransferData{.face_index = 0, .quad_nx_array_indices = {0, 1}},
      SurfaceNetsTransferData{.face_index = 1, .quad_nx_array_indices = {2, std::numeric_limits<usize>::max()}},
  };
  TransferTuple<int32> transfer(dataStructure, sourcePath, destinationPath);
  auto surfaceNetsTransferResult = transfer.surfaceNetsTransferBatch(nonstd::span<const SurfaceNetsTransferData>(records.data(), records.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(surfaceNetsTransferResult);

  for(const usize component : {usize{0}, detail::k_TransferPageValues - 1, detail::k_TransferPageValues})
  {
    RequireLargeTransferValue(destinationPtr->getDataStoreRef(), component, static_cast<int32>(component));
    RequireLargeTransferValue(destinationPtr->getDataStoreRef(), k_Components + component, static_cast<int32>(1000000 + component));
    RequireLargeTransferValue(destinationPtr->getDataStoreRef(), k_ValuesPerFace + component, static_cast<int32>(2000000 + component));
    RequireLargeTransferValue(destinationPtr->getDataStoreRef(), k_ValuesPerFace + k_Components + component, 0);
  }
}

TEST_CASE("SimplnxCore::TupleTransfer: large-component feature fallback", "[SimplnxCore][SurfaceNetsFilter][OOC]")
{
  constexpr usize k_Components = detail::k_TransferPageValues + 1;
  constexpr usize k_ValuesPerFace = k_Components * 2;
  DataStructure dataStructure;
  const DataPath featureIdsPath({"Feature Ids"});
  const DataPath sourcePath({"Feature Source"});
  const DataPath destinationPath({"Feature Destination"});
  auto* featureIdsPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, featureIdsPath.getTargetName(), ShapeType{3}, ShapeType{1});
  auto* sourcePtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, sourcePath.getTargetName(), ShapeType{3}, ShapeType{k_Components});
  auto* destinationPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, destinationPath.getTargetName(), ShapeType{2}, ShapeType{2, k_Components});
  REQUIRE(featureIdsPtr != nullptr);
  REQUIRE(sourcePtr != nullptr);
  REQUIRE(destinationPtr != nullptr);

  const std::array<int32, 3> featureIdsValues = {2, 0, 1};
  auto featureIdsWriteResult = featureIdsPtr->getDataStoreRef().copyFromBuffer(0, nonstd::span<const int32>(featureIdsValues.data(), featureIdsValues.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(featureIdsWriteResult);
  auto sourceValues = std::make_unique<int32[]>(3 * k_Components);
  for(usize feature = 0; feature < 3; feature++)
  {
    for(usize component = 0; component < k_Components; component++)
    {
      sourceValues[feature * k_Components + component] = static_cast<int32>(feature * 1000000 + component);
    }
  }
  auto sourceWriteResult = sourcePtr->getDataStoreRef().copyFromBuffer(0, nonstd::span<const int32>(sourceValues.get(), 3 * k_Components));
  SIMPLNX_RESULT_REQUIRE_VALID(sourceWriteResult);

  const std::array<SurfaceNetsTransferData, 2> records = {
      SurfaceNetsTransferData{.face_index = 0, .quad_nx_array_indices = {0, 1}},
      SurfaceNetsTransferData{.face_index = 1, .quad_nx_array_indices = {2, std::numeric_limits<usize>::max()}},
  };
  TransferFeatureTuple<int32, int32> transfer(dataStructure, sourcePath, destinationPath, featureIdsPath);
  auto surfaceNetsTransferResult = transfer.surfaceNetsTransferBatch(nonstd::span<const SurfaceNetsTransferData>(records.data(), records.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(surfaceNetsTransferResult);

  for(const usize component : {usize{0}, detail::k_TransferPageValues - 1, detail::k_TransferPageValues})
  {
    RequireLargeTransferValue(destinationPtr->getDataStoreRef(), component, static_cast<int32>(2000000 + component));
    RequireLargeTransferValue(destinationPtr->getDataStoreRef(), k_Components + component, static_cast<int32>(component));
    RequireLargeTransferValue(destinationPtr->getDataStoreRef(), k_ValuesPerFace + component, static_cast<int32>(1000000 + component));
    RequireLargeTransferValue(destinationPtr->getDataStoreRef(), k_ValuesPerFace + k_Components + component, 0);
  }
}
#endif

TEST_CASE("SimplnxCore::SurfaceNetsFilter: Default", "[SimplnxCore][SurfaceNetsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "SurfaceNetsTest_v4.tar.gz", "SurfaceNetsTest_v4");

  // Load the Small IN100 input.
  auto baseDataFilePath = fs::path(fmt::format("{}/SurfaceNetsTest_v4/SurfaceNetsTest_v4.dream3d", nx::core::unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);
  DataPath smallIn100Group({nx::core::constants::k_DataContainer});
  DataPath gridGeomDataPath({k_DataContainer});
  DataPath featureIdsDataPath({k_DataContainer, k_CellData, k_FeatureIds});
  DataPath celDataPath({k_DataContainer, k_CellData});
  DataPath featureDataPath({k_DataContainer, k_CellFeatureData});
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(featureIdsDataPath));

  // DataPath triangleParentGroup({k_DataContainer});
  DataPath computedTriangleGeomPath({"Computed SurfaceNets"});
  DataPath vertexGroupDataPath = computedTriangleGeomPath.createChildPath(k_VertexDataGroupName);
  DataPath nodeTypeDataPath = vertexGroupDataPath.createChildPath(k_NodeTypeArrayName);
  DataPath faceGroupDataPath = computedTriangleGeomPath.createChildPath(k_FaceDataGroupName);
  DataPath faceLabelsDataPath = faceGroupDataPath.createChildPath(k_FaceLabelsWithSpaces);

  DataPath exemplarTriangleGeomPath({"Exemplar SurfaceNets"});
  DataPath exemplarSharedTriPath = exemplarTriangleGeomPath.createChildPath(INodeGeometry2D::k_SharedFacesListName);
  DataPath exemplarSharedVertexPath = exemplarTriangleGeomPath.createChildPath(INodeGeometry0D::k_SharedVertexListName);

  {
    Arguments args;
    SurfaceNetsFilter const filter;

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(celDataPath));
    auto voxelCellAttrMat = dataStructure.getDataRefAs<AttributeMatrix>(celDataPath);
    MultiArraySelectionParameter::ValueType selectedCellArrayPaths;
    for(const auto& child : voxelCellAttrMat)
    {
      // fmt::print("Adding Cell Array: {}\n", child.second->getName());
      selectedCellArrayPaths.push_back(celDataPath.createChildPath(child.second->getName()));
    }

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(featureDataPath));
    auto voxelFeatureAttrMat = dataStructure.getDataRefAs<AttributeMatrix>(featureDataPath);
    MultiArraySelectionParameter::ValueType selectedFeatureArrayPaths;
    for(const auto& child : voxelFeatureAttrMat)
    {
      // fmt::print("Adding Feature Array: {}\n", child.second->getName());
      selectedFeatureArrayPaths.push_back(featureDataPath.createChildPath(child.second->getName()));
    }

    args.insertOrAssign(SurfaceNetsFilter::k_RepairTriangleWinding_Key, std::make_any<bool>(false));
    args.insertOrAssign(SurfaceNetsFilter::k_ApplySmoothing_Key, std::make_any<bool>(false));
    args.insertOrAssign(SurfaceNetsFilter::k_MaxDistanceFromVoxelCenter_Key, std::make_any<float32>(1.0f));
    args.insertOrAssign(SurfaceNetsFilter::k_RelaxationFactor_Key, std::make_any<float32>(0.5f));
    args.insertOrAssign(SurfaceNetsFilter::k_SmoothingIterations_Key, std::make_any<int32>(20));

    args.insertOrAssign(SurfaceNetsFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(gridGeomDataPath));
    args.insertOrAssign(SurfaceNetsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(featureIdsDataPath));
    args.insertOrAssign(SurfaceNetsFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(selectedCellArrayPaths));
    args.insertOrAssign(SurfaceNetsFilter::k_SelectedFeatureDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(selectedFeatureArrayPaths));

    args.insertOrAssign(SurfaceNetsFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(computedTriangleGeomPath));
    args.insertOrAssign(SurfaceNetsFilter::k_VertexDataGroupName_Key, std::make_any<std::string>(k_VertexDataGroupName));
    args.insertOrAssign(SurfaceNetsFilter::k_NodeTypesArrayName_Key, std::make_any<std::string>(k_NodeTypeArrayName));
    args.insertOrAssign(SurfaceNetsFilter::k_FaceDataGroupName_Key, std::make_any<std::string>(k_FaceDataGroupName));
    args.insertOrAssign(SurfaceNetsFilter::k_FaceLabelsArrayName_Key, std::make_any<std::string>(k_FaceLabelsWithSpaces));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedFacesListName)));
    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(computedTriangleGeomPath.createChildPath(INodeGeometry0D::k_SharedVertexListName)));
    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(faceLabelsDataPath));

    // The optional output supports manual inspection.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
    WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/SurfaceNetsFilterTest_default.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif
  }
  // Verify the generated data.
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(computedTriangleGeomPath));
  TriangleGeom& triangleGeom = dataStructure.getDataRefAs<TriangleGeom>(computedTriangleGeomPath);
  IGeometry::SharedTriListType* trianglePtr = triangleGeom.getFaces();
  IGeometry::SharedVertexListType* verticesPtr = triangleGeom.getVertices();

  REQUIRE(RequireTupleCount(trianglePtr->getNumberOfTuples()) == 668786);
  REQUIRE(RequireTupleCount(verticesPtr->getNumberOfTuples()) == 319447);

  // Compare the shared vertex and triangle lists.
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(exemplarSharedTriPath));
  auto& exemplarDataArray = dataStructure.getDataRefAs<IDataArray>(exemplarSharedTriPath);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedFacesListName)));
  auto& computedDataArray = dataStructure.getDataRefAs<IDataArray>(computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedFacesListName));
  CompareDataArrays<IGeometry::MeshIndexType>(exemplarDataArray, computedDataArray);
  CompareArrays<float32>(dataStructure, exemplarSharedVertexPath, computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedVertexListName));

  DataPath exemplarFaceAttrMatPath = exemplarTriangleGeomPath.createChildPath(k_FaceDataGroupName);
  CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarFaceAttrMatPath, dataStructure, faceGroupDataPath, true);

  DataPath exemplarVertexAttrMatPath = exemplarTriangleGeomPath.createChildPath(k_VertexDataGroupName);
  CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarVertexAttrMatPath, dataStructure, vertexGroupDataPath, true);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::SurfaceNetsFilter: Smoothing", "[SimplnxCore][SurfaceNetsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "SurfaceNetsTest_v4.tar.gz", "SurfaceNetsTest_v4");

  // Load the Small IN100 input.
  auto baseDataFilePath = fs::path(fmt::format("{}/SurfaceNetsTest_v4/SurfaceNetsTest_v4.dream3d", nx::core::unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);
  DataPath smallIn100Group({nx::core::constants::k_DataContainer});
  DataPath gridGeomDataPath({k_DataContainer});
  DataPath featureIdsDataPath({k_DataContainer, k_CellData, k_FeatureIds});
  DataPath celDataPath({k_DataContainer, k_CellData});
  DataPath featureDataPath({k_DataContainer, k_CellFeatureData});

  // DataPath triangleParentGroup({k_DataContainer});
  DataPath computedTriangleGeomPath({"Computed SurfaceNets"});
  DataPath vertexGroupDataPath = computedTriangleGeomPath.createChildPath(k_VertexDataGroupName);
  DataPath nodeTypeDataPath = vertexGroupDataPath.createChildPath(k_NodeTypeArrayName);
  DataPath faceGroupDataPath = computedTriangleGeomPath.createChildPath(k_FaceDataGroupName);
  DataPath faceLabelsDataPath = faceGroupDataPath.createChildPath(k_FaceLabelsWithSpaces);

  DataPath exemplarTriangleGeomPath({"Exemplar SurfaceNets Smoothing"});
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(featureIdsDataPath));
  DataPath exemplarSharedTriPath = exemplarTriangleGeomPath.createChildPath(INodeGeometry2D::k_SharedFacesListName);
  DataPath exemplarSharedVertexPath = exemplarTriangleGeomPath.createChildPath(INodeGeometry0D::k_SharedVertexListName);

  {
    Arguments args;
    SurfaceNetsFilter const filter;

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(celDataPath));
    auto voxelCellAttrMat = dataStructure.getDataRefAs<AttributeMatrix>(celDataPath);
    MultiArraySelectionParameter::ValueType selectedCellArrayPaths;
    for(const auto& child : voxelCellAttrMat)
    {
      selectedCellArrayPaths.push_back(celDataPath.createChildPath(child.second->getName()));
    }

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(featureDataPath));
    auto voxelFeatureAttrMat = dataStructure.getDataRefAs<AttributeMatrix>(featureDataPath);
    MultiArraySelectionParameter::ValueType selectedFeatureArrayPaths;
    for(const auto& child : voxelFeatureAttrMat)
    {
      selectedFeatureArrayPaths.push_back(featureDataPath.createChildPath(child.second->getName()));
    }

    args.insertOrAssign(SurfaceNetsFilter::k_RepairTriangleWinding_Key, std::make_any<bool>(false));
    args.insertOrAssign(SurfaceNetsFilter::k_ApplySmoothing_Key, std::make_any<bool>(true));
    args.insertOrAssign(SurfaceNetsFilter::k_MaxDistanceFromVoxelCenter_Key, std::make_any<float32>(1.0f));
    args.insertOrAssign(SurfaceNetsFilter::k_RelaxationFactor_Key, std::make_any<float32>(0.5f));
    args.insertOrAssign(SurfaceNetsFilter::k_SmoothingIterations_Key, std::make_any<int32>(20));

    args.insertOrAssign(SurfaceNetsFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(gridGeomDataPath));
    args.insertOrAssign(SurfaceNetsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(featureIdsDataPath));
    args.insertOrAssign(SurfaceNetsFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(selectedCellArrayPaths));
    args.insertOrAssign(SurfaceNetsFilter::k_SelectedFeatureDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(selectedFeatureArrayPaths));

    args.insertOrAssign(SurfaceNetsFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(computedTriangleGeomPath));
    args.insertOrAssign(SurfaceNetsFilter::k_VertexDataGroupName_Key, std::make_any<std::string>(k_VertexDataGroupName));
    args.insertOrAssign(SurfaceNetsFilter::k_NodeTypesArrayName_Key, std::make_any<std::string>(k_NodeTypeArrayName));
    args.insertOrAssign(SurfaceNetsFilter::k_FaceDataGroupName_Key, std::make_any<std::string>(k_FaceDataGroupName));
    args.insertOrAssign(SurfaceNetsFilter::k_FaceLabelsArrayName_Key, std::make_any<std::string>(k_FaceLabelsWithSpaces));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedFacesListName)));
    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(computedTriangleGeomPath.createChildPath(INodeGeometry0D::k_SharedVertexListName)));
    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(faceLabelsDataPath));

    // The optional output supports manual inspection.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
    WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/SurfaceNetsFilterTest_Smoothing.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif
  }
  // Verify the generated data.
  {
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(computedTriangleGeomPath));
    TriangleGeom& triangleGeom = dataStructure.getDataRefAs<TriangleGeom>(computedTriangleGeomPath);
    IGeometry::SharedTriListType* trianglePtr = triangleGeom.getFaces();
    IGeometry::SharedVertexListType* verticesPtr = triangleGeom.getVertices();
    REQUIRE(RequireTupleCount(trianglePtr->getNumberOfTuples()) == 668786);
    REQUIRE(RequireTupleCount(verticesPtr->getNumberOfTuples()) == 319447);
  }

  // Compare the shared vertex and triangle lists.
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(exemplarSharedTriPath));
  auto& exemplarDataArray = dataStructure.getDataRefAs<IDataArray>(exemplarSharedTriPath);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedFacesListName)));
  auto& computedDataArray = dataStructure.getDataRefAs<IDataArray>(computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedFacesListName));
  CompareDataArrays<IGeometry::MeshIndexType>(exemplarDataArray, computedDataArray);
  CompareArrays<float32>(dataStructure, exemplarSharedVertexPath, computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedVertexListName));

  DataPath exemplarFaceAttrMatPath = exemplarTriangleGeomPath.createChildPath(k_FaceDataGroupName);
  CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarFaceAttrMatPath, dataStructure, faceGroupDataPath, true);

  DataPath exemplarVertexAttrMatPath = exemplarTriangleGeomPath.createChildPath(k_VertexDataGroupName);
  CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarVertexAttrMatPath, dataStructure, vertexGroupDataPath, true);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::SurfaceNetsFilter: Winding", "[SimplnxCore][SurfaceNetsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "SurfaceNetsTest_v4.tar.gz", "SurfaceNetsTest_v4");

  // Load the Small IN100 input.
  auto baseDataFilePath = fs::path(fmt::format("{}/SurfaceNetsTest_v4/SurfaceNetsTest_v4.dream3d", nx::core::unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);
  DataPath smallIn100Group({nx::core::constants::k_DataContainer});
  DataPath gridGeomDataPath({k_DataContainer});
  DataPath featureIdsDataPath({k_DataContainer, k_CellData, k_FeatureIds});
  DataPath celDataPath({k_DataContainer, k_CellData});
  DataPath featureDataPath({k_DataContainer, k_CellFeatureData});

  // DataPath triangleParentGroup({k_DataContainer});
  DataPath computedTriangleGeomPath({"Computed SurfaceNets"});
  DataPath vertexGroupDataPath = computedTriangleGeomPath.createChildPath(k_VertexDataGroupName);
  DataPath nodeTypeDataPath = vertexGroupDataPath.createChildPath(k_NodeTypeArrayName);
  DataPath faceGroupDataPath = computedTriangleGeomPath.createChildPath(k_FaceDataGroupName);
  DataPath faceLabelsDataPath = faceGroupDataPath.createChildPath(k_FaceLabelsWithSpaces);

  DataPath exemplarTriangleGeomPath({"Exemplar SurfaceNets Winding"});
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(featureIdsDataPath));
  DataPath exemplarSharedTriPath = exemplarTriangleGeomPath.createChildPath(INodeGeometry2D::k_SharedFacesListName);
  DataPath exemplarSharedVertexPath = exemplarTriangleGeomPath.createChildPath(INodeGeometry0D::k_SharedVertexListName);

  {
    Arguments args;
    SurfaceNetsFilter const filter;

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(celDataPath));
    auto voxelCellAttrMat = dataStructure.getDataRefAs<AttributeMatrix>(celDataPath);
    MultiArraySelectionParameter::ValueType selectedCellArrayPaths;
    for(const auto& child : voxelCellAttrMat)
    {
      selectedCellArrayPaths.push_back(celDataPath.createChildPath(child.second->getName()));
    }

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(featureDataPath));
    auto voxelFeatureAttrMat = dataStructure.getDataRefAs<AttributeMatrix>(featureDataPath);
    MultiArraySelectionParameter::ValueType selectedFeatureArrayPaths;
    for(const auto& child : voxelFeatureAttrMat)
    {
      selectedFeatureArrayPaths.push_back(featureDataPath.createChildPath(child.second->getName()));
    }

    args.insertOrAssign(SurfaceNetsFilter::k_RepairTriangleWinding_Key, std::make_any<bool>(true));
    args.insertOrAssign(SurfaceNetsFilter::k_ApplySmoothing_Key, std::make_any<bool>(false));
    args.insertOrAssign(SurfaceNetsFilter::k_MaxDistanceFromVoxelCenter_Key, std::make_any<float32>(1.0f));
    args.insertOrAssign(SurfaceNetsFilter::k_RelaxationFactor_Key, std::make_any<float32>(0.5f));
    args.insertOrAssign(SurfaceNetsFilter::k_SmoothingIterations_Key, std::make_any<int32>(20));

    args.insertOrAssign(SurfaceNetsFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(gridGeomDataPath));
    args.insertOrAssign(SurfaceNetsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(featureIdsDataPath));
    args.insertOrAssign(SurfaceNetsFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(selectedCellArrayPaths));
    args.insertOrAssign(SurfaceNetsFilter::k_SelectedFeatureDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(selectedFeatureArrayPaths));

    args.insertOrAssign(SurfaceNetsFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(computedTriangleGeomPath));
    args.insertOrAssign(SurfaceNetsFilter::k_VertexDataGroupName_Key, std::make_any<std::string>(k_VertexDataGroupName));
    args.insertOrAssign(SurfaceNetsFilter::k_NodeTypesArrayName_Key, std::make_any<std::string>(k_NodeTypeArrayName));
    args.insertOrAssign(SurfaceNetsFilter::k_FaceDataGroupName_Key, std::make_any<std::string>(k_FaceDataGroupName));
    args.insertOrAssign(SurfaceNetsFilter::k_FaceLabelsArrayName_Key, std::make_any<std::string>(k_FaceLabelsWithSpaces));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedFacesListName)));
    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(computedTriangleGeomPath.createChildPath(INodeGeometry0D::k_SharedVertexListName)));
    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(faceLabelsDataPath));

    // The optional output supports manual inspection.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
    WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/SurfaceNetsFilterTest_winding.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif
  }
  // Verify the generated data.
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(computedTriangleGeomPath));
  TriangleGeom& triangleGeom = dataStructure.getDataRefAs<TriangleGeom>(computedTriangleGeomPath);
  IGeometry::SharedTriListType* trianglePtr = triangleGeom.getFaces();
  IGeometry::SharedVertexListType* verticesPtr = triangleGeom.getVertices();

  REQUIRE(RequireTupleCount(trianglePtr->getNumberOfTuples()) == 668786);
  REQUIRE(RequireTupleCount(verticesPtr->getNumberOfTuples()) == 319447);

  // Compare the shared vertex and triangle lists.
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(exemplarSharedTriPath));
  auto& exemplarDataArray = dataStructure.getDataRefAs<IDataArray>(exemplarSharedTriPath);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedFacesListName)));
  auto& computedDataArray = dataStructure.getDataRefAs<IDataArray>(computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedFacesListName));
  CompareDataArrays<IGeometry::MeshIndexType>(exemplarDataArray, computedDataArray);
  CompareArrays<float32>(dataStructure, exemplarSharedVertexPath, computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedVertexListName));

  DataPath exemplarFaceAttrMatPath = exemplarTriangleGeomPath.createChildPath(k_FaceDataGroupName);
  CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarFaceAttrMatPath, dataStructure, faceGroupDataPath, true);

  DataPath exemplarVertexAttrMatPath = exemplarTriangleGeomPath.createChildPath(k_VertexDataGroupName);
  CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarVertexAttrMatPath, dataStructure, vertexGroupDataPath, true);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::SurfaceNetsFilter: Winding Smoothing", "[SimplnxCore][SurfaceNetsFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "SurfaceNetsTest_v4.tar.gz", "SurfaceNetsTest_v4");

  // Load the Small IN100 input.
  auto baseDataFilePath = fs::path(fmt::format("{}/SurfaceNetsTest_v4/SurfaceNetsTest_v4.dream3d", nx::core::unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);
  DataPath smallIn100Group({nx::core::constants::k_DataContainer});
  DataPath gridGeomDataPath({k_DataContainer});
  DataPath featureIdsDataPath({k_DataContainer, k_CellData, k_FeatureIds});
  DataPath celDataPath({k_DataContainer, k_CellData});
  DataPath featureDataPath({k_DataContainer, k_CellFeatureData});

  // DataPath triangleParentGroup({k_DataContainer});
  DataPath computedTriangleGeomPath({"Computed SurfaceNets"});
  DataPath vertexGroupDataPath = computedTriangleGeomPath.createChildPath(k_VertexDataGroupName);
  DataPath nodeTypeDataPath = vertexGroupDataPath.createChildPath(k_NodeTypeArrayName);
  DataPath faceGroupDataPath = computedTriangleGeomPath.createChildPath(k_FaceDataGroupName);
  DataPath faceLabelsDataPath = faceGroupDataPath.createChildPath(k_FaceLabelsWithSpaces);

  DataPath exemplarTriangleGeomPath({"Exemplar SurfaceNets Winding Smoothing"});
  scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(featureIdsDataPath));
  DataPath exemplarSharedTriPath = exemplarTriangleGeomPath.createChildPath(INodeGeometry2D::k_SharedFacesListName);
  DataPath exemplarSharedVertexPath = exemplarTriangleGeomPath.createChildPath(INodeGeometry0D::k_SharedVertexListName);

  {
    Arguments args;
    SurfaceNetsFilter const filter;

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(celDataPath));
    auto voxelCellAttrMat = dataStructure.getDataRefAs<AttributeMatrix>(celDataPath);
    MultiArraySelectionParameter::ValueType selectedCellArrayPaths;
    for(const auto& child : voxelCellAttrMat)
    {
      selectedCellArrayPaths.push_back(celDataPath.createChildPath(child.second->getName()));
    }

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(featureDataPath));
    auto voxelFeatureAttrMat = dataStructure.getDataRefAs<AttributeMatrix>(featureDataPath);
    MultiArraySelectionParameter::ValueType selectedFeatureArrayPaths;
    for(const auto& child : voxelFeatureAttrMat)
    {
      selectedFeatureArrayPaths.push_back(featureDataPath.createChildPath(child.second->getName()));
    }

    args.insertOrAssign(SurfaceNetsFilter::k_RepairTriangleWinding_Key, std::make_any<bool>(true));
    args.insertOrAssign(SurfaceNetsFilter::k_ApplySmoothing_Key, std::make_any<bool>(true));
    args.insertOrAssign(SurfaceNetsFilter::k_MaxDistanceFromVoxelCenter_Key, std::make_any<float32>(1.0f));
    args.insertOrAssign(SurfaceNetsFilter::k_RelaxationFactor_Key, std::make_any<float32>(0.5f));
    args.insertOrAssign(SurfaceNetsFilter::k_SmoothingIterations_Key, std::make_any<int32>(20));

    args.insertOrAssign(SurfaceNetsFilter::k_GridGeometryDataPath_Key, std::make_any<DataPath>(gridGeomDataPath));
    args.insertOrAssign(SurfaceNetsFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(featureIdsDataPath));
    args.insertOrAssign(SurfaceNetsFilter::k_SelectedDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(selectedCellArrayPaths));
    args.insertOrAssign(SurfaceNetsFilter::k_SelectedFeatureDataArrayPaths_Key, std::make_any<MultiArraySelectionParameter::ValueType>(selectedFeatureArrayPaths));

    args.insertOrAssign(SurfaceNetsFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(computedTriangleGeomPath));
    args.insertOrAssign(SurfaceNetsFilter::k_VertexDataGroupName_Key, std::make_any<std::string>(k_VertexDataGroupName));
    args.insertOrAssign(SurfaceNetsFilter::k_NodeTypesArrayName_Key, std::make_any<std::string>(k_NodeTypeArrayName));
    args.insertOrAssign(SurfaceNetsFilter::k_FaceDataGroupName_Key, std::make_any<std::string>(k_FaceDataGroupName));
    args.insertOrAssign(SurfaceNetsFilter::k_FaceLabelsArrayName_Key, std::make_any<std::string>(k_FaceLabelsWithSpaces));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedFacesListName)));
    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(computedTriangleGeomPath.createChildPath(INodeGeometry0D::k_SharedVertexListName)));
    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(faceLabelsDataPath));

    // The optional output supports manual inspection.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
    WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/SurfaceNetsFilterTest_winding_smoothing.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif
  }
  // Verify the generated data.
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(computedTriangleGeomPath));
  TriangleGeom& triangleGeom = dataStructure.getDataRefAs<TriangleGeom>(computedTriangleGeomPath);
  IGeometry::SharedTriListType* trianglePtr = triangleGeom.getFaces();
  IGeometry::SharedVertexListType* verticesPtr = triangleGeom.getVertices();

  REQUIRE(RequireTupleCount(trianglePtr->getNumberOfTuples()) == 668786);
  REQUIRE(RequireTupleCount(verticesPtr->getNumberOfTuples()) == 319447);

  // Compare the shared vertex and triangle lists.
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(exemplarSharedTriPath));
  auto& exemplarDataArray = dataStructure.getDataRefAs<IDataArray>(exemplarSharedTriPath);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedFacesListName)));
  auto& computedDataArray = dataStructure.getDataRefAs<IDataArray>(computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedFacesListName));
  CompareDataArrays<IGeometry::MeshIndexType>(exemplarDataArray, computedDataArray);
  CompareArrays<float32>(dataStructure, exemplarSharedVertexPath, computedTriangleGeomPath.createChildPath(TriangleGeom::k_SharedVertexListName));

  DataPath exemplarFaceAttrMatPath = exemplarTriangleGeomPath.createChildPath(k_FaceDataGroupName);
  CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarFaceAttrMatPath, dataStructure, faceGroupDataPath, true);

  DataPath exemplarVertexAttrMatPath = exemplarTriangleGeomPath.createChildPath(k_VertexDataGroupName);
  CompareExemplarToGenerateAttributeMatrix(dataStructure, exemplarVertexAttrMatPath, dataStructure, vertexGroupDataPath, true);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEMPLATE_TEST_CASE("SimplnxCore::Surface mesh preview defers topology and all transferred arrays", "[SimplnxCore][QuickSurfaceMeshFilter][SurfaceNetsFilter]", QuickSurfaceMeshFilter,
                   SurfaceNetsFilter)
{
  const auto scenario = GENERATE(from_range(SelectAlgorithmTestScenariosForInMemoryStores()));
  const bool empty = GENERATE(false, true);
  CAPTURE(scenario, empty);
  AlgorithmTestScope scope(scenario);
  DataStructure data;
  SurfaceNetsFixture::Create(data, false);
  const TestType filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(TestType::k_GridGeometryDataPath_Key, k_SmallGeomPath);
  args.insertOrAssign(TestType::k_CellFeatureIdsArrayPath_Key, k_SmallFeatureIdsPath);
  args.insertOrAssign(TestType::k_SelectedDataArrayPaths_Key, std::vector<DataPath>{k_SmallCellIntPath});
  args.insertOrAssign(TestType::k_SelectedFeatureDataArrayPaths_Key, std::vector<DataPath>{k_SmallFeatureVectorPath});
  args.insertOrAssign(TestType::k_CreatedTriangleGeometryPath_Key, k_SmallOutputPath);
  args.insertOrAssign(TestType::k_VertexDataGroupName_Key, std::string("Points"));
  args.insertOrAssign(TestType::k_FaceDataGroupName_Key, std::string("Polygons"));
  args.insertOrAssign(TestType::k_NodeTypesArrayName_Key, std::string("Kinds"));
  args.insertOrAssign(TestType::k_FaceLabelsArrayName_Key, std::string("Sides"));
  if(empty)
  {
    auto* idsPtr = data.getDataAs<Int32ArrayType>(k_SmallFeatureIdsPath);
    REQUIRE(idsPtr != nullptr);
    idsPtr->fill(0);
    args.insertOrAssign(TestType::k_BoundingBoxSkinMode_Key, ChoicesParameter::ValueType{bounding_box_skin_mode::k_BackgroundBackedWallsOnly});
  }
  const auto vertices = k_SmallOutputPath.createChildPath("Points");
  const auto faces = k_SmallOutputPath.createChildPath("Polygons");
  const auto preview = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
  DataStructure snapshot = data;
  const auto applied = preview.output_actions.value().applyAll(snapshot, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto* meshPtr = snapshot.getDataAs<TriangleGeom>(k_SmallOutputPath);
  REQUIRE(meshPtr != nullptr);
  CHECK_FALSE(meshPtr->getVerticesRef().getNumberOfTuples().has_value());
  CHECK_FALSE(meshPtr->getFacesRef().getNumberOfTuples().has_value());
  CHECK_FALSE(meshPtr->getVertexAttributeMatrixRef().getNumberOfTuples().has_value());
  CHECK_FALSE(meshPtr->getFaceAttributeMatrixRef().getNumberOfTuples().has_value());
  const auto checkPending = [&](const DataPath& path, const ShapeType& components) {
    const auto* arrayPtr = snapshot.getDataAs<IDataArray>(path);
    REQUIRE(arrayPtr != nullptr);
    CHECK_FALSE(arrayPtr->getNumberOfTuples().has_value());
    CHECK(arrayPtr->getComponentShape() == components);
  };
  checkPending(vertices.createChildPath("Kinds"), {1});
  checkPending(faces.createChildPath("Sides"), {2});
  checkPending(faces.createChildPath("CellInt"), {2, 2});
  checkPending(faces.createChildPath("FeatureVector"), {2, 3});

  Arguments normals;
  normals.insertOrAssign(TriangleNormalFilter::k_TriGeometryDataPath_Key, k_SmallOutputPath);
  normals.insertOrAssign(TriangleNormalFilter::k_SurfaceMeshTriangleNormalsArrayName_Key, std::string("Normals"));
  const auto downstream = TriangleNormalFilter{}.preflight(snapshot, normals);
  SIMPLNX_RESULT_REQUIRE_VALID(downstream.output_actions);
  const auto normalActions = downstream.output_actions.value().applyAll(snapshot, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(normalActions);
  checkPending(faces.createChildPath("Normals"), {3});

  const auto result = scope.executeFilter(filter, data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const auto* finalPtr = data.getDataAs<TriangleGeom>(k_SmallOutputPath);
  REQUIRE(finalPtr != nullptr);
  CHECK((finalPtr->getNumberOfVertices() == 0) == empty);
  CHECK((finalPtr->getNumberOfFaces() == 0) == empty);
  if(empty)
  {
    REQUIRE(result.result.warnings().size() == 1);
    CHECK(result.result.warnings().front().code == meshing_utilities::k_EmptyMeshAfterSkinRemovalWarning);
  }
  CHECK(RequireTupleCount(finalPtr->getVertexAttributeMatrixRef().getNumberOfTuples()) == finalPtr->getNumberOfVertices());
  CHECK(RequireTupleCount(finalPtr->getFaceAttributeMatrixRef().getNumberOfTuples()) == finalPtr->getNumberOfFaces());
  unit_test::CheckArraysInheritTupleDims(data);
  CHECK_FALSE(meshPtr->getFacesRef().getNumberOfTuples().has_value());
}

TEMPLATE_TEST_CASE("SimplnxCore::Surface mesh preview accepts pending inputs and execution requires them", "[SimplnxCore][QuickSurfaceMeshFilter][SurfaceNetsFilter]", QuickSurfaceMeshFilter,
                   SurfaceNetsFilter)
{
  DataStructure data;
  SurfaceNetsFixture::Create(data, false);
  const DataPath pending({"Pending"});
  const auto created = CreateArrayAction(DataType::int32, TupleShapeType::ExecutionDependent(), {1}, pending).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  const TestType filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(TestType::k_GridGeometryDataPath_Key, k_SmallGeomPath);
  args.insertOrAssign(TestType::k_CellFeatureIdsArrayPath_Key, k_SmallFeatureIdsPath);
  args.insertOrAssign(TestType::k_CreatedTriangleGeometryPath_Key, k_SmallOutputPath);
  SECTION("Feature IDs")
  {
    if constexpr(std::is_same_v<TestType, QuickSurfaceMeshFilter>)
    {
      args.insertOrAssign(TestType::k_FixProblemVoxels_Key, false);
    }
    args.insertOrAssign(TestType::k_CellFeatureIdsArrayPath_Key, pending);
  }
  SECTION("Cell data")
  {
    args.insertOrAssign(TestType::k_SelectedDataArrayPaths_Key, std::vector<DataPath>{pending});
  }
  SECTION("Feature data")
  {
    args.insertOrAssign(TestType::k_SelectedFeatureDataArrayPaths_Key, std::vector<DataPath>{pending});
  }
  const auto preview = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
  // Unresolved inputs stop the filter before algorithm dispatch.
  const auto result = filter.execute(data, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().size() == 1);
  CHECK(result.result.errors().front().code == TupleShapeType::k_UnresolvedCount);
  CHECK(result.result.errors().front().message.find("Pending") != std::string::npos);
}
