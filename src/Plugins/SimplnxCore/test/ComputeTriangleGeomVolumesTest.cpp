#include "SimplnxCore/Filters/ComputeTriangleGeomVolumesFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/Filter/Actions/CreateGeometry2DAction.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <array>

using namespace nx::core;
using namespace nx::core::unit_test;

namespace compute_triangle_geom_sizes_filter_test
{
const std::string k_TriangleGeometryName = "TriangleDataContainer";
const std::string k_FaceLabelsName = "FaceLabels";
const std::string k_FaceFeatureName = "FaceFeatureData";
const std::string k_FaceAttributeMatrixName = "FaceData";
const std::string k_VolumesArrayName = "Volumes [NX Computed]";

const DataPath k_GeometryPath = DataPath({k_TriangleGeometryName});
const DataPath k_FeatureAttributeMatrixPath = k_GeometryPath.createChildPath(k_FaceFeatureName);
const DataPath k_FaceLabelsPath = k_GeometryPath.createChildPath(k_FaceAttributeMatrixName).createChildPath(k_FaceLabelsName);

} // namespace compute_triangle_geom_sizes_filter_test

using namespace compute_triangle_geom_sizes_filter_test;

TEST_CASE("SimplnxCore::ComputeTriangleGeomVolumes: ignored face labels preserve feature data", "[SimplnxCore][ComputeTriangleGeomVolumes]")
{
  // Cover an empty face list, an exterior-only tetrahedron, and a tetrahedron enclosing feature 3.
  const auto [faceCount, firstLabel] = GENERATE(table<usize, int32>({{0, -1}, {4, -2}, {4, 3}}));
  CAPTURE(faceCount, firstLabel);
  const bool exteriorOnly = firstLabel < 0;
  DataStructure data;
  const CreateTriangleGeometryActionType mesh(k_GeometryPath, faceCount, 4, "VertexData", k_FaceAttributeMatrixName, "Vertices", "Faces");
  const auto meshResult = mesh.apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(meshResult);
  auto& geom = data.getDataRefAs<TriangleGeom>(k_GeometryPath);
  geom.setVertexCoordinate(0, {0, 0, 0});
  geom.setVertexCoordinate(1, {1, 0, 0});
  geom.setVertexCoordinate(2, {0, 2, 0});
  geom.setVertexCoordinate(3, {0, 0, 3});
  std::array<std::array<usize, 3>, 4> faces = {{{0, 2, 1}, {0, 1, 3}, {0, 3, 2}, {1, 2, 3}}};
  auto* labelsPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(data, k_FaceLabelsName, {faceCount}, {2}, geom.getFaceAttributeMatrixRef().getId());
  REQUIRE(labelsPtr != nullptr);
  for(usize i = 0; i < faceCount; ++i)
  {
    geom.setFacePointIds(i, nonstd::span<usize>(faces[i].data(), 3));
    (*labelsPtr)[2 * i] = firstLabel;
    (*labelsPtr)[2 * i + 1] = -1;
  }

  // A multidimensional feature table also detects reshaping that preserves the tuple count.
  const ShapeType shape = exteriorOnly ? ShapeType{2, 2} : ShapeType{4};
  auto* featuresPtr = AttributeMatrix::Create(data, k_FaceFeatureName, TupleShapeType::FromStorage(shape), geom.getId());
  REQUIRE(featuresPtr != nullptr);
  auto* tagsPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(data, "Tags", shape, {2}, featuresPtr->getId());
  auto* weightsPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(data, "Weights", shape, {1}, featuresPtr->getId());
  REQUIRE(tagsPtr != nullptr);
  REQUIRE(weightsPtr != nullptr);
  for(usize i = 0; i < 4; ++i)
  {
    (*tagsPtr)[2 * i] = static_cast<int32>(i) + 11;
    (*tagsPtr)[2 * i + 1] = -static_cast<int32>(i) - 11;
    (*weightsPtr)[i] = static_cast<float32>(i) + 0.5F;
  }

  const ComputeTriangleGeomVolumesFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeTriangleGeomVolumesFilter::k_TriGeometryDataPath_Key, k_GeometryPath);
  args.insertOrAssign(ComputeTriangleGeomVolumesFilter::k_FaceLabelsArrayPath_Key, k_FaceLabelsPath);
  args.insertOrAssign(ComputeTriangleGeomVolumesFilter::k_FeatureAttributeMatrixPath_Key, k_FeatureAttributeMatrixPath);
  args.insertOrAssign(ComputeTriangleGeomVolumesFilter::k_VolumesArrayName_Key, k_VolumesArrayName);
  const auto preflight = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  DataStructure preview(data);
  const auto applied = preflight.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto& table = unit_test::GetRequiredData<AttributeMatrix>(preview, k_FeatureAttributeMatrixPath);
  const auto& projected = unit_test::GetRequiredData<Float32ArrayType>(preview, k_FeatureAttributeMatrixPath.createChildPath(k_VolumesArrayName));
  if(faceCount == 0)
  {
    CHECK(table.getShape().compareShape(featuresPtr->getShape()) == ShapeComparison::Equal);
    CHECK(projected.getTupleShape().compareShape(featuresPtr->getShape()) == ShapeComparison::Equal);
  }
  else
  {
    CHECK_FALSE(table.getNumberOfTuples().has_value());
    CHECK_FALSE(projected.getNumberOfTuples().has_value());
    CHECK_FALSE(unit_test::GetRequiredData<Int32ArrayType>(preview, k_FeatureAttributeMatrixPath.createChildPath("Tags")).getNumberOfTuples().has_value());
  }
  const auto result = filter.execute(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  const auto& volumes = data.getDataRefAs<Float32ArrayType>(k_FeatureAttributeMatrixPath.createChildPath(k_VolumesArrayName));
  REQUIRE(featuresPtr->getShape().requireDimensions() == shape);
  REQUIRE(volumes.getTupleShape().copyDimensions() == shape);
  REQUIRE(tagsPtr->getTupleShape().copyDimensions() == shape);
  REQUIRE(weightsPtr->getTupleShape().copyDimensions() == shape);
  for(usize i = 0; i < 4; ++i)
  {
    // The tetrahedron has volume 1 * 2 * 3 / 6 = 1. Only feature 3 can receive it.
    CHECK(volumes[i] == (i == 3 && !exteriorOnly ? 1.0F : 0.0F));
    CHECK((*tagsPtr)[2 * i] == static_cast<int32>(i) + 11);
    CHECK((*tagsPtr)[2 * i + 1] == -static_cast<int32>(i) - 11);
    CHECK((*weightsPtr)[i] == static_cast<float32>(i) + 0.5F);
  }
}

TEST_CASE("SimplnxCore::ComputeTriangleGeomSizes", "[SimplnxCore][ComputeTriangleGeomSizes]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "12_IN625_GBCD.tar.gz", "12_IN625_GBCD");

  // Read Exemplar DREAM3D File Filter
  auto exemplarFilePath = fs::path(fmt::format("{}/12_IN625_GBCD/12_IN625_GBCD.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = LoadDataStructure(exemplarFilePath);

  {
    // Instantiate the filter and an Arguments Object
    ComputeTriangleGeomVolumesFilter filter;
    Arguments args;

    // Create default Parameters for the filter.
    args.insertOrAssign(ComputeTriangleGeomVolumesFilter::k_TriGeometryDataPath_Key, std::make_any<GeometrySelectionParameter::ValueType>(k_GeometryPath));
    args.insertOrAssign(ComputeTriangleGeomVolumesFilter::k_FaceLabelsArrayPath_Key, std::make_any<DataPath>(k_FaceLabelsPath));
    args.insertOrAssign(ComputeTriangleGeomVolumesFilter::k_FeatureAttributeMatrixPath_Key, std::make_any<DataPath>(k_FeatureAttributeMatrixPath));
    // Output Path
    args.insertOrAssign(ComputeTriangleGeomVolumesFilter::k_VolumesArrayName_Key, std::make_any<DataObjectNameParameter::ValueType>(k_VolumesArrayName));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }
  // Compare the results
  {
    const std::string kExemplarArrayName = "Volumes";
    const DataPath kExemplarArrayPath = k_FeatureAttributeMatrixPath.createChildPath(kExemplarArrayName);
    const DataPath kNxArrayPath = k_FeatureAttributeMatrixPath.createChildPath(k_VolumesArrayName);

    const auto& kExemplarsArray = dataStructure.getDataRefAs<IDataArray>(kExemplarArrayPath);

    // The corrected version of the filter ensures there are no negative values. instead of
    // uploading a new test file, we can just safely ensure the same applies to the
    // exemplar data.
    auto& exemplarData = dataStructure.getDataRefAs<Float32ArrayType>(kExemplarArrayPath);
    auto& resultStore = exemplarData.getIDataStoreRefAs<AbstractDataStore<float32>>();
    for(auto valueProxy : resultStore)
    {
      float32 value = valueProxy.getValue();
      if(value < 0)
      {
        valueProxy = std::abs(value);
      }
    }
    const auto& kNxArray = dataStructure.getDataRefAs<IDataArray>(kNxArrayPath);
    CompareDataArrays<float32>(kExemplarsArray, kNxArray);
  }

#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/find_triangle_geom_sizes.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
