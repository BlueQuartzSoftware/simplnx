#include "TriangleGeometrySupportTestUtils.hpp"

#include "SimplnxCore/Filters/Algorithms/FeatureFaceCurvature.hpp"
#include "SimplnxCore/Filters/FeatureFaceCurvatureFilter.hpp"
#include "SimplnxCore/Filters/TriangleCentroidFilter.hpp"
#include "SimplnxCore/Filters/TriangleNormalFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureReader.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureWriter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

using namespace nx::core;
using namespace nx::core::triangle_geometry_support_test;
namespace fs = std::filesystem;

namespace
{
enum class FloatComparison
{
  Standard,
  Absolute
};

template <FloatComparison ComparisonValue = FloatComparison::Standard>
void CompareDataArrays(const DataStructure& dataStructure, const DataPath& arrayPath1, const DataPath& arrayPath2)
{
  const auto* dataArray1Ptr = dataStructure.getDataAs<Float64ArrayType>(arrayPath1);
  const auto* dataArray2Ptr = dataStructure.getDataAs<Float64ArrayType>(arrayPath2);

  REQUIRE(dataArray1Ptr != nullptr);
  REQUIRE(dataArray2Ptr != nullptr);

  const auto length = dataArray1Ptr->getSize();
  REQUIRE(dataArray1Ptr->getSize() == dataArray2Ptr->getSize());

  const Float64AbstractDataStoreType& dataStore1 = dataArray1Ptr->getDataStoreRef();
  const Float64AbstractDataStoreType& dataStore2 = dataArray2Ptr->getDataStoreRef();

  for(usize i = 0; i < length; i++)
  {
    INFO(fmt::format("i = {} | d1 = {} | d2 = {}", i, dataStore1[i], dataStore2[i]));
    if constexpr(ComparisonValue == FloatComparison::Standard)
    {
      REQUIRE(unit_test::CloseEnough<float64>(dataStore1[i], dataStore2[i]));
    }
    else
    {
      REQUIRE(unit_test::CloseEnoughAbs<float64>(dataStore1[i], dataStore2[i]));
    }
  }
}
} // namespace

TEST_CASE("SimplnxCore::FeatureFaceCurvatureFilter: Test Algorithm", "[FeatureFaceCurvatureFilter]")
{
  unit_test::LoadPlugins();

  DataPath triangleGeomPath({"TriangleDataContainer"});
  DataPath faceAttribMatrixPath = triangleGeomPath.createChildPath("FaceData");

  DataPath kPrincipalCurvature1Path = faceAttribMatrixPath.createChildPath("PrincipalCurvature1_D3D-2");
  DataPath kPrincipalCurvature2Path = faceAttribMatrixPath.createChildPath("PrincipalCurvature2_D3D-2");
  DataPath kPrincipalDirection1Path = faceAttribMatrixPath.createChildPath("PrincipalDirection1_D3D-2");
  DataPath kPrincipalDirection2Path = faceAttribMatrixPath.createChildPath("PrincipalDirection2_D3D-2");
  DataPath kGaussianCurvaturePath = faceAttribMatrixPath.createChildPath("GaussianCurvatures-2");
  DataPath kMeanCurvaturePath = faceAttribMatrixPath.createChildPath("MeanCurvatures-2");
  DataPath kWeingartenMatrixPath = faceAttribMatrixPath.createChildPath("WeingartenMatrix-2");

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_5_Goldfeather.tar.gz", "6_5_Goldfeather");

  FeatureFaceCurvatureFilter filter;

  // Read Exemplar DREAM3D File Filter
  auto exemplarFilePath = fs::path(fmt::format("{}/6_5_Goldfeather/6_5_Goldfeather.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(exemplarFilePath);

  Arguments args;
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_TriangleGeomPath_Key, std::make_any<DataPath>(triangleGeomPath));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_NeighborhoodRing_Key, std::make_any<int32>(3));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputePrincipalDirection_Key, std::make_any<bool>(true));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputeGaussianCurvature_Key, std::make_any<bool>(true));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputeMeanCurvaturePath_Key, std::make_any<bool>(true));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputeWeingartenMatrix_Key, std::make_any<bool>(true));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_UseFaceNormals_Key, std::make_any<bool>(true));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceAttribMatrixPath_Key, std::make_any<DataPath>(faceAttribMatrixPath));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceLabelsPath_Key, std::make_any<DataPath>(faceAttribMatrixPath.createChildPath("FaceLabels")));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FeatureFaceIdsPath_Key, std::make_any<DataPath>(faceAttribMatrixPath.createChildPath("FeatureFaceId")));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceNormalsPath_Key, std::make_any<DataPath>(faceAttribMatrixPath.createChildPath("FaceNormals")));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceCentroidsPath_Key, std::make_any<DataPath>(faceAttribMatrixPath.createChildPath("FaceCentroids")));

  args.insertOrAssign(FeatureFaceCurvatureFilter::k_PrincipalCurvature1Path_Key, std::make_any<DataPath>(kPrincipalCurvature1Path));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_PrincipalCurvature2Path_Key, std::make_any<DataPath>(kPrincipalCurvature2Path));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_PrincipalDirection1Path_Key, std::make_any<DataPath>(kPrincipalDirection1Path));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_PrincipalDirection2Path_Key, std::make_any<DataPath>(kPrincipalDirection2Path));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_GaussianCurvaturePath_Key, std::make_any<DataPath>(kGaussianCurvaturePath));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_MeanCurvaturePath_Key, std::make_any<DataPath>(kMeanCurvaturePath));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_WeingartenMatrixPath_Key, std::make_any<DataPath>(kWeingartenMatrixPath));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // Compare arrays
  {
    INFO("Principal Curvature 1");
    DataPath path1 = faceAttribMatrixPath.createChildPath("PrincipalCurvature1_D3D");
    ::CompareDataArrays(dataStructure, path1, kPrincipalCurvature1Path);
  }

  {
    INFO("Principal Curvature 2");
    DataPath path1 = faceAttribMatrixPath.createChildPath("PrincipalCurvature2_D3D");
    ::CompareDataArrays(dataStructure, path1, kPrincipalCurvature2Path);
  }

  /*
   * The principal directions can be sign flipped. This is due to Eigen::SelfAdjointEigenSolver
   * which returns unique eigenvectors up to a sign.
   */
  {
    INFO("Principal Direction 1");
    DataPath path1 = faceAttribMatrixPath.createChildPath("PrincipalDirection1_D3D");
    const DataPath& path2 = kPrincipalDirection1Path;
    CompareDataArrays<FloatComparison::Absolute>(dataStructure, path1, path2);
  }

  {
    INFO("Principal Direction 2");
    DataPath path1 = faceAttribMatrixPath.createChildPath("PrincipalDirection2_D3D");
    const DataPath& path2 = kPrincipalDirection2Path;
    CompareDataArrays<FloatComparison::Absolute>(dataStructure, path1, path2);
  }

  {
    INFO("Gaussian Curvatures");
    DataPath path1 = faceAttribMatrixPath.createChildPath("GaussianCurvatures");
    ::CompareDataArrays(dataStructure, path1, kGaussianCurvaturePath);
  }

  {
    INFO("Mean Curvatures");
    DataPath path1 = faceAttribMatrixPath.createChildPath("MeanCurvatures");
    ::CompareDataArrays(dataStructure, path1, kMeanCurvaturePath);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::FeatureFaceCurvatureFilter: NaN patch data", "[FeatureFaceCurvatureFilter][NaNPatch]")
{
  unit_test::LoadPlugins();
  const bool useNormals = GENERATE(false, true);
  const bool optionalOutputs = GENERATE(false, true);
  const usize badComponent = GENERATE(0, 1, 2, 3, 4, 5);
  // Nine faces leave eight valid samples for the seven-coefficient cubic fit.
  const usize badFace = GENERATE(8, 0, 4);
  const usize validCount = GENERATE(8, 1, 0);
  CAPTURE(useNormals, optionalOutputs, badComponent, badFace, validCount);

  DataStructure dataStructure;
  auto* geomPtr = TriangleGeom::Create(dataStructure, "Triangles");
  REQUIRE(geomPtr != nullptr);
  auto* faceDataPtr = AttributeMatrix::Create(dataStructure, "FaceData", {9}, geomPtr->getId());
  REQUIRE(faceDataPtr != nullptr);
  geomPtr->setFaceAttributeMatrix(*faceDataPtr);
  auto* verticesPtr = Float32ArrayType::Create(dataStructure, "Vertices", std::make_unique<DataStore<float32>>(ShapeType{19}, ShapeType{3}, 0.0F), geomPtr->getId());
  auto* facesPtr = DataArray<IGeometry::MeshIndexType>::Create(dataStructure, "Faces", std::make_unique<DataStore<IGeometry::MeshIndexType>>(ShapeType{9}, ShapeType{3}, 0), geomPtr->getId());
  REQUIRE(verticesPtr != nullptr);
  REQUIRE(facesPtr != nullptr);
  geomPtr->setVertices(*verticesPtr);
  geomPtr->setFaceList(*facesPtr);
  auto* labelsPtr = Int32ArrayType::Create(dataStructure, "Labels", std::make_unique<DataStore<int32>>(ShapeType{9}, ShapeType{2}, 1), faceDataPtr->getId());
  auto* idsPtr = Int32ArrayType::Create(dataStructure, "Ids", std::make_unique<DataStore<int32>>(ShapeType{9}, ShapeType{1}, 1), faceDataPtr->getId());
  auto* normalsPtr = Float64ArrayType::Create(dataStructure, "Normals", std::make_unique<DataStore<float64>>(ShapeType{9}, ShapeType{3}, 0.0), faceDataPtr->getId());
  auto* centroidsPtr = Float64ArrayType::Create(dataStructure, "Centroids", std::make_unique<DataStore<float64>>(ShapeType{9}, ShapeType{3}, 0.0), faceDataPtr->getId());
  REQUIRE(labelsPtr != nullptr);
  REQUIRE(idsPtr != nullptr);
  REQUIRE(normalsPtr != nullptr);
  REQUIRE(centroidsPtr != nullptr);

  for(usize t = 0; t < 9; ++t)
  {
    // All faces share vertex 0, so every one-ring patch is the sorted set {0,...,8}.
    // The other vertices are 1.5*c +/- (-cy,cx), giving centroid c and normal +Z.
    const float64 x = 1.0 + static_cast<float64>(t % 3);
    const usize row = t / 3;
    const float64 y = 1.0 + static_cast<float64>(row * row);
    verticesPtr->setComponent(2 * t + 1, 0, static_cast<float32>(1.5 * x + y));
    verticesPtr->setComponent(2 * t + 1, 1, static_cast<float32>(1.5 * y - x));
    verticesPtr->setComponent(2 * t + 2, 0, static_cast<float32>(1.5 * x - y));
    verticesPtr->setComponent(2 * t + 2, 1, static_cast<float32>(1.5 * y + x));
    facesPtr->setComponent(t, 1, 2 * t + 1);
    facesPtr->setComponent(t, 2, 2 * t + 2);
    labelsPtr->setComponent(t, 1, 2);
    normalsPtr->setComponent(t, 2, 1.0);
    centroidsPtr->setComponent(t, 0, x);
    centroidsPtr->setComponent(t, 1, y);
    const bool invalid = validCount == 0 || (validCount == 1 ? t != badFace : t == badFace);
    if(invalid)
    {
      auto* dataPtr = badComponent < 3 ? normalsPtr : centroidsPtr;
      dataPtr->setComponent(t, badComponent % 3, std::numeric_limits<float64>::quiet_NaN());
    }
  }

  const DataPath geomPath({"Triangles"});
  const DataPath facePath = geomPath.createChildPath("FaceData");
  Arguments args;
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_TriangleGeomPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceAttribMatrixPath_Key, std::make_any<DataPath>(facePath));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_NeighborhoodRing_Key, std::make_any<int32>(1));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_UseFaceNormals_Key, std::make_any<bool>(useNormals));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputePrincipalDirection_Key, std::make_any<bool>(optionalOutputs));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputeGaussianCurvature_Key, std::make_any<bool>(optionalOutputs));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputeMeanCurvaturePath_Key, std::make_any<bool>(optionalOutputs));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputeWeingartenMatrix_Key, std::make_any<bool>(optionalOutputs));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceLabelsPath_Key, std::make_any<DataPath>(facePath.createChildPath("Labels")));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FeatureFaceIdsPath_Key, std::make_any<DataPath>(facePath.createChildPath("Ids")));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceNormalsPath_Key, std::make_any<DataPath>(facePath.createChildPath("Normals")));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceCentroidsPath_Key, std::make_any<DataPath>(facePath.createChildPath("Centroids")));
  const std::array outputKeys = {FeatureFaceCurvatureFilter::k_PrincipalCurvature1Path_Key, FeatureFaceCurvatureFilter::k_PrincipalCurvature2Path_Key,
                                 FeatureFaceCurvatureFilter::k_GaussianCurvaturePath_Key,   FeatureFaceCurvatureFilter::k_MeanCurvaturePath_Key,
                                 FeatureFaceCurvatureFilter::k_WeingartenMatrixPath_Key,    FeatureFaceCurvatureFilter::k_PrincipalDirection1Path_Key,
                                 FeatureFaceCurvatureFilter::k_PrincipalDirection2Path_Key};
  for(usize i = 0; i < outputKeys.size(); ++i)
  {
    args.insertOrAssign(outputKeys[i], std::make_any<DataPath>(facePath.createChildPath("Output" + std::to_string(i))));
  }
  FeatureFaceCurvatureFilter filter;
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  for(usize i = 0; i < (optionalOutputs ? outputKeys.size() : 2); ++i)
  {
    const auto* outputPtr = dataStructure.getDataAs<Float64ArrayType>(facePath.createChildPath("Output" + std::to_string(i)));
    REQUIRE(outputPtr != nullptr);
    for(usize t = 0; t < 9; ++t)
    {
      for(usize c = 0; c < outputPtr->getNumberOfComponents(); ++c)
      {
        CAPTURE(i, t, c);
        const float64 value = outputPtr->getDataStoreRef().getComponentValue(t, c);
        if(validCount < 2 || t == badFace)
        {
          CHECK(std::isnan(value));
        }
        else if(i < 5)
        {
          // Closed-form oracle: z=0 has zero Hessian, principal/mean/Gaussian
          // curvatures and Weingarten matrix, including after removing a sample.
          CHECK(value == Approx(0.0).margin(1.0e-12));
        }
        else
        {
          CHECK(std::isfinite(value));
        }
      }
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::FeatureFaceCurvatureFilter: Single triangle face", "[SimplnxCore][FeatureFaceCurvatureFilter][SingleTriangle]")
{
  const bool useNormals = GENERATE(false, true);
  const bool optionalOutputs = GENERATE(false, true);
  CAPTURE(useNormals, optionalOutputs);

  DataStructure dataStructure;
  auto* geomPtr = TriangleGeom::Create(dataStructure, "Triangles");
  REQUIRE(geomPtr != nullptr);
  auto* faceDataPtr = AttributeMatrix::Create(dataStructure, "FaceData", {1}, geomPtr->getId());
  REQUIRE(faceDataPtr != nullptr);
  geomPtr->setFaceAttributeMatrix(*faceDataPtr);
  auto* verticesPtr = Float32ArrayType::Create(dataStructure, "Vertices", std::make_unique<DataStore<float32>>(ShapeType{3}, ShapeType{3}, 0.0F), geomPtr->getId());
  auto* facesPtr = DataArray<IGeometry::MeshIndexType>::Create(dataStructure, "Faces", std::make_unique<DataStore<IGeometry::MeshIndexType>>(ShapeType{1}, ShapeType{3}, 0), geomPtr->getId());
  REQUIRE(verticesPtr != nullptr);
  REQUIRE(facesPtr != nullptr);
  geomPtr->setVertices(*verticesPtr);
  geomPtr->setFaceList(*facesPtr);
  auto* labelsPtr = Int32ArrayType::Create(dataStructure, "Labels", std::make_unique<DataStore<int32>>(ShapeType{1}, ShapeType{2}, 1), faceDataPtr->getId());
  auto* idsPtr = Int32ArrayType::Create(dataStructure, "Ids", std::make_unique<DataStore<int32>>(ShapeType{1}, ShapeType{1}, 1), faceDataPtr->getId());
  auto* normalsPtr = Float64ArrayType::Create(dataStructure, "Normals", std::make_unique<DataStore<float64>>(ShapeType{1}, ShapeType{3}, 0.0), faceDataPtr->getId());
  auto* centroidsPtr = Float64ArrayType::Create(dataStructure, "Centroids", std::make_unique<DataStore<float64>>(ShapeType{1}, ShapeType{3}, 0.0), faceDataPtr->getId());
  REQUIRE(labelsPtr != nullptr);
  REQUIRE(idsPtr != nullptr);
  REQUIRE(normalsPtr != nullptr);
  REQUIRE(centroidsPtr != nullptr);

  // Triangle (0,0,0), (1,0,0), (0,1,0): centroid (1/3,1/3,0), normal +Z.
  verticesPtr->setComponent(1, 0, 1.0F);
  verticesPtr->setComponent(2, 1, 1.0F);
  facesPtr->setComponent(0, 1, 1);
  facesPtr->setComponent(0, 2, 2);
  labelsPtr->setComponent(0, 1, 2);
  normalsPtr->setComponent(0, 2, 1.0);
  centroidsPtr->setComponent(0, 0, 1.0 / 3.0);
  centroidsPtr->setComponent(0, 1, 1.0 / 3.0);

  const DataPath geomPath({"Triangles"});
  const DataPath facePath = geomPath.createChildPath("FaceData");
  Arguments args;
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_TriangleGeomPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceAttribMatrixPath_Key, std::make_any<DataPath>(facePath));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_NeighborhoodRing_Key, std::make_any<int32>(1));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_UseFaceNormals_Key, std::make_any<bool>(useNormals));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputePrincipalDirection_Key, std::make_any<bool>(optionalOutputs));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputeGaussianCurvature_Key, std::make_any<bool>(optionalOutputs));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputeMeanCurvaturePath_Key, std::make_any<bool>(optionalOutputs));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputeWeingartenMatrix_Key, std::make_any<bool>(optionalOutputs));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceLabelsPath_Key, std::make_any<DataPath>(facePath.createChildPath("Labels")));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FeatureFaceIdsPath_Key, std::make_any<DataPath>(facePath.createChildPath("Ids")));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceNormalsPath_Key, std::make_any<DataPath>(facePath.createChildPath("Normals")));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceCentroidsPath_Key, std::make_any<DataPath>(facePath.createChildPath("Centroids")));
  const std::array outputKeys = {FeatureFaceCurvatureFilter::k_PrincipalCurvature1Path_Key, FeatureFaceCurvatureFilter::k_PrincipalCurvature2Path_Key,
                                 FeatureFaceCurvatureFilter::k_GaussianCurvaturePath_Key,   FeatureFaceCurvatureFilter::k_MeanCurvaturePath_Key,
                                 FeatureFaceCurvatureFilter::k_WeingartenMatrixPath_Key,    FeatureFaceCurvatureFilter::k_PrincipalDirection1Path_Key,
                                 FeatureFaceCurvatureFilter::k_PrincipalDirection2Path_Key};
  for(usize i = 0; i < outputKeys.size(); ++i)
  {
    args.insertOrAssign(outputKeys[i], std::make_any<DataPath>(facePath.createChildPath("Output" + std::to_string(i))));
  }
  FeatureFaceCurvatureFilter filter;
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // Independent oracle: one centroid and normal cannot determine surface curvature.
  // The insufficient-patch convention requires NaN in every requested component.
  for(usize i = 0; i < (optionalOutputs ? outputKeys.size() : 2); ++i)
  {
    const auto* outputPtr = dataStructure.getDataAs<Float64ArrayType>(facePath.createChildPath("Output" + std::to_string(i)));
    REQUIRE(outputPtr != nullptr);
    REQUIRE(outputPtr->getNumberOfTuples() == 1);
    for(usize c = 0; c < outputPtr->getNumberOfComponents(); ++c)
    {
      CAPTURE(i, c);
      CHECK(std::isnan(outputPtr->getDataStoreRef().getComponentValue(0, c)));
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

namespace
{
constexpr float64 k_PatchRadius = 10.0;
using PatchSampleType = std::array<float64, 2>;

/**
 * @brief Runs the filter on a one-ring patch that samples the paraboloid z = -(x*x + y*y) / (2R).
 * @param samples The (x, y) centroid of each triangle. Sample 0 is the evaluated seed triangle.
 * @param useNormals Selects the 7-coefficient fit instead of the 3-coefficient fit.
 * @param optionalOutputs Also requests the Gaussian, mean, Weingarten and principal direction outputs.
 * @param zNoise Optional offset added to the z value of each centroid, to model rounding of the vertex coordinates.
 * @return The data structure after execute. Output i is FaceData/Output<i>.
 *
 * All triangles share vertex 0, so the one-ring patch of the seed contains every triangle. At (0, 0) the normal is
 * +Z and both signed principal curvatures are +1/R, and the quadratic fit is exact.
 */
DataStructure ExecutePatchFit(const std::vector<PatchSampleType>& samples, bool useNormals, bool optionalOutputs, const std::vector<float64>& zNoise = {})
{
  const usize faceCount = samples.size();
  DataStructure dataStructure;
  auto* geomPtr = TriangleGeom::Create(dataStructure, "Triangles");
  REQUIRE(geomPtr != nullptr);
  auto* faceDataPtr = AttributeMatrix::Create(dataStructure, "FaceData", {faceCount}, geomPtr->getId());
  REQUIRE(faceDataPtr != nullptr);
  geomPtr->setFaceAttributeMatrix(*faceDataPtr);
  auto* verticesPtr = Float32ArrayType::Create(dataStructure, "Vertices", std::make_unique<DataStore<float32>>(ShapeType{2 * faceCount + 1}, ShapeType{3}, 0.0F), geomPtr->getId());
  auto* facesPtr = DataArray<IGeometry::MeshIndexType>::Create(dataStructure, "Faces", std::make_unique<DataStore<IGeometry::MeshIndexType>>(ShapeType{faceCount}, ShapeType{3}, 0), geomPtr->getId());
  REQUIRE(verticesPtr != nullptr);
  REQUIRE(facesPtr != nullptr);
  geomPtr->setVertices(*verticesPtr);
  geomPtr->setFaceList(*facesPtr);
  auto* labelsPtr = Int32ArrayType::Create(dataStructure, "Labels", std::make_unique<DataStore<int32>>(ShapeType{faceCount}, ShapeType{2}, 1), faceDataPtr->getId());
  auto* idsPtr = Int32ArrayType::Create(dataStructure, "Ids", std::make_unique<DataStore<int32>>(ShapeType{faceCount}, ShapeType{1}, 1), faceDataPtr->getId());
  auto* normalsPtr = Float64ArrayType::Create(dataStructure, "Normals", std::make_unique<DataStore<float64>>(ShapeType{faceCount}, ShapeType{3}, 0.0), faceDataPtr->getId());
  auto* centroidsPtr = Float64ArrayType::Create(dataStructure, "Centroids", std::make_unique<DataStore<float64>>(ShapeType{faceCount}, ShapeType{3}, 0.0), faceDataPtr->getId());
  REQUIRE(labelsPtr != nullptr);
  REQUIRE(idsPtr != nullptr);
  REQUIRE(normalsPtr != nullptr);
  REQUIRE(centroidsPtr != nullptr);

  verticesPtr->setComponent(0, 2, 1.0F);
  for(usize t = 0; t < faceCount; ++t)
  {
    const float64 x = samples[t][0];
    const float64 y = samples[t][1];
    const float64 z = -(x * x + y * y) / (2.0 * k_PatchRadius);
    // Distinct vertices give each triangle the supplied centroid, including seed 0.
    verticesPtr->setComponent(2 * t + 1, 0, static_cast<float32>(3.0 * x + 1.0));
    verticesPtr->setComponent(2 * t + 1, 1, static_cast<float32>(3.0 * y + 1.0));
    verticesPtr->setComponent(2 * t + 1, 2, static_cast<float32>(3.0 * z - 0.5));
    verticesPtr->setComponent(2 * t + 2, 0, -1.0F);
    verticesPtr->setComponent(2 * t + 2, 1, -1.0F);
    verticesPtr->setComponent(2 * t + 2, 2, -0.5F);
    facesPtr->setComponent(t, 1, 2 * t + 1);
    facesPtr->setComponent(t, 2, 2 * t + 2);
    labelsPtr->setComponent(t, 1, 2);
    const float64 length = std::sqrt(1.0 + (x * x + y * y) / (k_PatchRadius * k_PatchRadius));
    normalsPtr->setComponent(t, 0, x / (k_PatchRadius * length));
    normalsPtr->setComponent(t, 1, y / (k_PatchRadius * length));
    normalsPtr->setComponent(t, 2, 1.0 / length);
    centroidsPtr->setComponent(t, 0, x);
    centroidsPtr->setComponent(t, 1, y);
    centroidsPtr->setComponent(t, 2, zNoise.empty() ? z : z + zNoise[t]);
  }

  const DataPath geomPath({"Triangles"});
  const DataPath facePath = geomPath.createChildPath("FaceData");
  Arguments args;
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_TriangleGeomPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceAttribMatrixPath_Key, std::make_any<DataPath>(facePath));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_NeighborhoodRing_Key, std::make_any<int32>(1));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_UseFaceNormals_Key, std::make_any<bool>(useNormals));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputePrincipalDirection_Key, std::make_any<bool>(optionalOutputs));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputeGaussianCurvature_Key, std::make_any<bool>(optionalOutputs));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputeMeanCurvaturePath_Key, std::make_any<bool>(optionalOutputs));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputeWeingartenMatrix_Key, std::make_any<bool>(optionalOutputs));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceLabelsPath_Key, std::make_any<DataPath>(facePath.createChildPath("Labels")));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FeatureFaceIdsPath_Key, std::make_any<DataPath>(facePath.createChildPath("Ids")));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceNormalsPath_Key, std::make_any<DataPath>(facePath.createChildPath("Normals")));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceCentroidsPath_Key, std::make_any<DataPath>(facePath.createChildPath("Centroids")));
  const std::array outputKeys = {FeatureFaceCurvatureFilter::k_PrincipalCurvature1Path_Key, FeatureFaceCurvatureFilter::k_PrincipalCurvature2Path_Key,
                                 FeatureFaceCurvatureFilter::k_GaussianCurvaturePath_Key,   FeatureFaceCurvatureFilter::k_MeanCurvaturePath_Key,
                                 FeatureFaceCurvatureFilter::k_WeingartenMatrixPath_Key,    FeatureFaceCurvatureFilter::k_PrincipalDirection1Path_Key,
                                 FeatureFaceCurvatureFilter::k_PrincipalDirection2Path_Key};
  for(usize i = 0; i < outputKeys.size(); ++i)
  {
    args.insertOrAssign(outputKeys[i], std::make_any<DataPath>(facePath.createChildPath("Output" + std::to_string(i))));
  }
  FeatureFaceCurvatureFilter filter;
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  return dataStructure;
}

/**
 * @brief Checks the requested outputs of seed triangle 0 against the paraboloid of ExecutePatchFit().
 * @param expectSolvable True: the closed-form 1/R curvatures. False: NaN in every requested component.
 */
void CheckSeedFit(const DataStructure& dataStructure, bool optionalOutputs, bool expectSolvable)
{
  const DataPath facePath({"Triangles", "FaceData"});
  for(usize i = 0; i < (optionalOutputs ? 7 : 2); ++i)
  {
    const auto* outputPtr = dataStructure.getDataAs<Float64ArrayType>(facePath.createChildPath("Output" + std::to_string(i)));
    REQUIRE(outputPtr != nullptr);
    for(usize c = 0; c < outputPtr->getNumberOfComponents(); ++c)
    {
      CAPTURE(i, c);
      const float64 value = outputPtr->getDataStoreRef().getComponentValue(0, c);
      if(!expectSolvable)
      {
        CHECK(std::isnan(value));
      }
      else if(i < 4)
      {
        const float64 expected = i == 2 ? 1.0 / (k_PatchRadius * k_PatchRadius) : 1.0 / k_PatchRadius;
        // Exact polynomial fit at the origin, with absolute roundoff tolerance.
        CHECK(value == Approx(expected).margin(1.0e-10));
      }
      else if(i == 4)
      {
        CHECK(value == Approx(c == 0 || c == 3 ? -1.0 / k_PatchRadius : 0.0).margin(1.0e-10));
      }
      else
      {
        CHECK(std::isfinite(value));
      }
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace

TEST_CASE("SimplnxCore::FeatureFaceCurvatureFilter: Patch solvability", "[SimplnxCore][FeatureFaceCurvatureFilter][PatchSolvability]")
{
  const bool useNormals = GENERATE(false, true);
  const bool optionalOutputs = GENERATE(false, true);
  const usize nonSeedCount = GENERATE(1, 2, 3, 6, 7, 8);
  const bool duplicateSeed = GENERATE(false, true);
  CAPTURE(useNormals, optionalOutputs, nonSeedCount, duplicateSeed);

  // These neighbors are in general position, so the row count alone decides whether the fit is unique.
  const std::array<PatchSampleType, 9> spread = {{{0, 0}, {1, 0}, {0, 1}, {1, 1}, {-1, 1}, {2, 1}, {1, 2}, {-1, 2}, {2, -1}}};
  std::vector<PatchSampleType> samples(spread.begin(), spread.begin() + static_cast<std::ptrdiff_t>(nonSeedCount + 1));
  if(duplicateSeed)
  {
    // The duplicate provides neither a tangent direction nor a usable row.
    samples.insert(samples.begin() + 1, spread[0]);
  }

  const DataStructure dataStructure = ExecutePatchFit(samples, useNormals, optionalOutputs);
  CheckSeedFit(dataStructure, optionalOutputs, nonSeedCount >= (useNormals ? 7 : 3));
}

TEST_CASE("SimplnxCore::FeatureFaceCurvatureFilter: Rank-deficient patch", "[SimplnxCore][FeatureFaceCurvatureFilter][PatchSolvability]")
{
  const bool optionalOutputs = GENERATE(false, true);
  CAPTURE(optionalOutputs);

  SECTION("Neighbors on one line through the seed")
  {
    // Every centroid has y = 0 in the local frame, so the xy and y*y coefficients have no data.
    const bool useNormals = GENERATE(false, true);
    CAPTURE(useNormals);
    const std::vector<PatchSampleType> samples = {{0, 0}, {1, 0}, {2, 0}, {3, 0}, {-1, 0}, {-2, 0}, {-3, 0}, {4, 0}, {-4, 0}};
    CheckSeedFit(ExecutePatchFit(samples, useNormals, optionalOutputs), optionalOutputs, false);
  }

  // A one-triangle-wide strip: the seed line y = 0 and a parallel line y = 1. The cubic y*(y-1)*x is zero at every
  // centroid, so the 7-coefficient fit has a null space. The 3-coefficient fit is unique on the same strip.
  const std::vector<PatchSampleType> strip = {{0, 0}, {1, 0}, {2, 0}, {-1, 0}, {-2, 0}, {0, 1}, {1, 1}, {2, 1}, {-1, 1}, {-2, 1}};
  SECTION("Two parallel lines with face normals")
  {
    CheckSeedFit(ExecutePatchFit(strip, true, optionalOutputs), optionalOutputs, false);
  }
  SECTION("Two parallel lines without face normals")
  {
    CheckSeedFit(ExecutePatchFit(strip, false, optionalOutputs), optionalOutputs, true);
  }
  SECTION("Two parallel lines with face normals, within rounding of the strip")
  {
    // Offsets of about 1e-6 in y (float32 rounding of coordinates near 10) and 1e-9 in z leave a strip with rounding
    // noise. Eigen's default rank threshold accepts this patch as full rank, and the fitted y*y coefficient is then
    // about 1e3 instead of -0.1.
    std::vector<PatchSampleType> noisyStrip = strip;
    std::vector<float64> zNoise(strip.size(), 0.0);
    for(usize t = 1; t < noisyStrip.size(); ++t)
    {
      auto& sample = noisyStrip[t];
      sample[1] += sample[1] == 0.0 ? 0.0 : 1.0e-6 * (1.0 + sample[0] * sample[0]);
      zNoise[t] = (t % 2 == 0 ? 1.0e-9 : -1.0e-9);
    }
    CheckSeedFit(ExecutePatchFit(noisyStrip, true, optionalOutputs, zNoise), optionalOutputs, false);
  }
}

namespace
{
const std::array k_CurvatureOutputKeys = {FeatureFaceCurvatureFilter::k_PrincipalCurvature1Path_Key, FeatureFaceCurvatureFilter::k_PrincipalCurvature2Path_Key,
                                          FeatureFaceCurvatureFilter::k_GaussianCurvaturePath_Key,   FeatureFaceCurvatureFilter::k_MeanCurvaturePath_Key,
                                          FeatureFaceCurvatureFilter::k_WeingartenMatrixPath_Key,    FeatureFaceCurvatureFilter::k_PrincipalDirection1Path_Key,
                                          FeatureFaceCurvatureFilter::k_PrincipalDirection2Path_Key};

DataPath CurvatureOutputPath(usize index)
{
  return k_MeshFacePath.createChildPath("Output" + std::to_string(index));
}

Arguments CurvatureArguments(bool optionalOutputs)
{
  Arguments args;
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_TriangleGeomPath_Key, std::make_any<DataPath>(k_MeshGeomPath));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceAttribMatrixPath_Key, std::make_any<DataPath>(k_MeshFacePath));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_NeighborhoodRing_Key, std::make_any<int32>(1));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_UseFaceNormals_Key, std::make_any<bool>(true));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputePrincipalDirection_Key, std::make_any<bool>(optionalOutputs));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputeGaussianCurvature_Key, std::make_any<bool>(optionalOutputs));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputeMeanCurvaturePath_Key, std::make_any<bool>(optionalOutputs));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputeWeingartenMatrix_Key, std::make_any<bool>(optionalOutputs));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceLabelsPath_Key, std::make_any<DataPath>(k_MeshFacePath.createChildPath("Labels")));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FeatureFaceIdsPath_Key, std::make_any<DataPath>(k_MeshFacePath.createChildPath("Ids")));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceNormalsPath_Key, std::make_any<DataPath>(k_MeshFacePath.createChildPath("Normals")));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceCentroidsPath_Key, std::make_any<DataPath>(k_MeshFacePath.createChildPath("Centroids")));
  for(usize i = 0; i < k_CurvatureOutputKeys.size(); ++i)
  {
    args.insertOrAssign(k_CurvatureOutputKeys[i], std::make_any<DataPath>(CurvatureOutputPath(i)));
  }
  return args;
}

Arguments CreateCurvatureFixture(DataStructure& dataStructure, bool incidence, bool optionalOutputs, bool neighbors = false)
{
  auto* geometryPtr = TriangleGeom::Create(dataStructure, "Triangles");
  REQUIRE(geometryPtr != nullptr);
  auto* faceDataPtr = AttributeMatrix::Create(dataStructure, "FaceData", {9}, geometryPtr->getId());
  REQUIRE(faceDataPtr != nullptr);
  geometryPtr->setFaceAttributeMatrix(*faceDataPtr);
  auto& vertices = CreateSupportFixtureArray<float32>(dataStructure, k_MeshGeomPath.createChildPath("Vertices"), 19, 3, geometryPtr->getId());
  auto& faces = CreateSupportFixtureArray<SupportIndexType>(dataStructure, k_MeshGeomPath.createChildPath("Faces"), 9, 3, geometryPtr->getId());
  geometryPtr->setVertices(vertices);
  geometryPtr->setFaceList(faces);
  auto& labels = CreateSupportFixtureArray<int32>(dataStructure, k_MeshFacePath.createChildPath("Labels"), 9, 2, faceDataPtr->getId());
  auto& ids = CreateSupportFixtureArray<int32>(dataStructure, k_MeshFacePath.createChildPath("Ids"), 9, 1, faceDataPtr->getId());
  auto& normals = CreateSupportFixtureArray<float64>(dataStructure, k_MeshFacePath.createChildPath("Normals"), 9, 3, faceDataPtr->getId());
  auto& centroids = CreateSupportFixtureArray<float64>(dataStructure, k_MeshFacePath.createChildPath("Centroids"), 9, 3, faceDataPtr->getId());
  for(usize t = 0; t < 9; ++t)
  {
    const float64 x = 1.0 + static_cast<float64>(t % 3);
    const usize row = t / 3;
    const float64 y = 1.0 + static_cast<float64>(row * row);
    vertices.setComponent(2 * t + 1, 0, static_cast<float32>(1.5 * x + y));
    vertices.setComponent(2 * t + 1, 1, static_cast<float32>(1.5 * y - x));
    vertices.setComponent(2 * t + 2, 0, static_cast<float32>(1.5 * x - y));
    vertices.setComponent(2 * t + 2, 1, static_cast<float32>(1.5 * y + x));
    faces.setComponent(t, 1, 2 * t + 1);
    faces.setComponent(t, 2, 2 * t + 2);
    labels.setComponent(t, 0, 11);
    labels.setComponent(t, 1, 13);
    ids[t] = 1;
    normals.setComponent(t, 2, 1.0);
    centroids.setComponent(t, 0, x);
    centroids.setComponent(t, 1, y);
  }
  if(incidence)
  {
    // Literal independent vertex incidence, in vertex order 0..18.
    CreateSupportData(dataStructure, SupportKind::VertexIncidence, {{0, 1, 2, 3, 4, 5, 6, 7, 8}, {0}, {0}, {1}, {1}, {2}, {2}, {3}, {3}, {4}, {4}, {5}, {5}, {6}, {6}, {7}, {7}, {8}, {8}});
  }
  if(neighbors)
  {
    CreateSupportData(dataStructure, SupportKind::FaceNeighbors, {{}, {}, {}, {}, {}, {}, {}, {}, {}});
  }
  return CurvatureArguments(optionalOutputs);
}

Result<> RunCurvature(DataStructure& dataStructure, bool cancelled)
{
  FeatureFaceCurvatureInputValues inputs{};
  inputs.n_ring_count = 1;
  inputs.triangle_geom_path = k_MeshGeomPath;
  inputs.surface_mesh_principal_curvature1_path = CurvatureOutputPath(0);
  inputs.surface_mesh_feature_face_ids_path = k_MeshFacePath.createChildPath("Ids");
  inputs.surface_mesh_face_labels_path = k_MeshFacePath.createChildPath("Labels");
  inputs.surface_mesh_face_normals_path = k_MeshFacePath.createChildPath("Normals");
  inputs.surface_mesh_triangle_centroids_path = k_MeshFacePath.createChildPath("Centroids");
  inputs.use_normals_for_curve_fitting = true;
  inputs.surface_mesh_principal_curvature1s_path = CurvatureOutputPath(0);
  inputs.surface_mesh_principal_curvature2s_path = CurvatureOutputPath(1);
  inputs.surface_mesh_gaussian_curvatures_path = CurvatureOutputPath(2);
  inputs.surface_mesh_mean_curvatures_path = CurvatureOutputPath(3);
  inputs.surface_mesh_weingarten_matrix_path = CurvatureOutputPath(4);
  inputs.surface_mesh_principal_direction1s_path = CurvatureOutputPath(5);
  inputs.surface_mesh_principal_direction2s_path = CurvatureOutputPath(6);
  const std::atomic_bool cancel = cancelled;
  return FeatureFaceCurvature(dataStructure, {}, cancel, &inputs)();
}

void CheckCurvatureInputs(const DataStructure& dataStructure)
{
  const auto* verticesPtr = dataStructure.getDataAs<Float32ArrayType>(k_MeshGeomPath.createChildPath("Vertices"));
  const auto* facesPtr = dataStructure.getDataAs<DataArray<SupportIndexType>>(k_MeshGeomPath.createChildPath("Faces"));
  const auto* labelsPtr = dataStructure.getDataAs<Int32ArrayType>(k_MeshFacePath.createChildPath("Labels"));
  const auto* idsPtr = dataStructure.getDataAs<Int32ArrayType>(k_MeshFacePath.createChildPath("Ids"));
  const auto* normalsPtr = dataStructure.getDataAs<Float64ArrayType>(k_MeshFacePath.createChildPath("Normals"));
  const auto* centroidsPtr = dataStructure.getDataAs<Float64ArrayType>(k_MeshFacePath.createChildPath("Centroids"));
  REQUIRE(verticesPtr != nullptr);
  REQUIRE(facesPtr != nullptr);
  REQUIRE(labelsPtr != nullptr);
  REQUIRE(idsPtr != nullptr);
  REQUIRE(normalsPtr != nullptr);
  REQUIRE(centroidsPtr != nullptr);
  REQUIRE(verticesPtr->getNumberOfTuples() == 19);
  REQUIRE(facesPtr->getNumberOfTuples() == 9);
  for(usize c = 0; c < 3; ++c)
  {
    CHECK(verticesPtr->getDataStoreRef().getComponentValue(0, c) == 0.0F);
  }
  for(usize t = 0; t < 9; ++t)
  {
    const float64 x = 1.0 + static_cast<float64>(t % 3);
    const usize row = t / 3;
    const float64 y = 1.0 + static_cast<float64>(row * row);
    const std::array<float32, 6> expectedVertices = {static_cast<float32>(1.5 * x + y), static_cast<float32>(1.5 * y - x), 0, static_cast<float32>(1.5 * x - y), static_cast<float32>(1.5 * y + x), 0};
    for(usize i = 0; i < expectedVertices.size(); ++i)
    {
      CHECK((*verticesPtr)[(2 * t + 1) * 3 + i] == expectedVertices[i]);
    }
    CHECK(facesPtr->getDataStoreRef().getComponentValue(t, 0) == 0);
    CHECK(facesPtr->getDataStoreRef().getComponentValue(t, 1) == 2 * t + 1);
    CHECK(facesPtr->getDataStoreRef().getComponentValue(t, 2) == 2 * t + 2);
    CHECK(labelsPtr->getDataStoreRef().getComponentValue(t, 0) == 11);
    CHECK(labelsPtr->getDataStoreRef().getComponentValue(t, 1) == 13);
    CHECK((*idsPtr)[t] == 1);
    const std::array<float64, 3> expectedNormal = {0, 0, 1};
    const std::array<float64, 3> expectedCentroid = {x, y, 0};
    for(usize c = 0; c < 3; ++c)
    {
      CHECK(normalsPtr->getDataStoreRef().getComponentValue(t, c) == expectedNormal[c]);
      CHECK(centroidsPtr->getDataStoreRef().getComponentValue(t, c) == expectedCentroid[c]);
    }
  }
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(k_MeshGeomPath));
  const auto& geometry = dataStructure.getDataRefAs<TriangleGeom>(k_MeshGeomPath);
  CHECK(geometry.getVertices() == verticesPtr);
  CHECK(geometry.getFaces() == facesPtr);
}

std::vector<float64> CheckCurvatureOutputs(const DataStructure& dataStructure, bool optionalOutputs)
{
  std::vector<float64> values;
  for(usize i = 0; i < (optionalOutputs ? k_CurvatureOutputKeys.size() : 2); ++i)
  {
    const auto* outputPtr = dataStructure.getDataAs<Float64ArrayType>(CurvatureOutputPath(i));
    REQUIRE(outputPtr != nullptr);
    REQUIRE(outputPtr->getNumberOfTuples() == 9);
    for(usize j = 0; j < outputPtr->getSize(); ++j)
    {
      const float64 value = (*outputPtr)[j];
      // A plane has zero Hessian. Direction signs remain unconstrained.
      if(i < 5)
      {
        CHECK(value == Approx(0.0).margin(1.0e-12));
      }
      else
      {
        CHECK(std::isfinite(value));
      }
      values.push_back(value);
    }
  }
  return values;
}

void CheckCurvatureSave(DataStructure& dataStructure, const SupportSnapshot& incidence)
{
  SupportSaveFile file("curvature");
  const auto outputs = CheckCurvatureOutputs(dataStructure, false);
  // The writer omits supplied connectivity and leaves the caller's objects in place.
  const auto save = hdf5::DataStructureWriter::WriteFile(dataStructure, file.path);
  SIMPLNX_RESULT_REQUIRE_VALID(save);
  RequireSupportSnapshot(dataStructure, SupportKind::VertexIncidence, incidence);
  CheckCurvatureInputs(dataStructure);
  CHECK(CheckCurvatureOutputs(dataStructure, false) == outputs);
  const auto read = hdf5::DataStructureReader::ReadFile(file.path);
  SIMPLNX_RESULT_REQUIRE_VALID(read);
  CheckCurvatureInputs(read.value());
  CHECK(CheckCurvatureOutputs(read.value(), false) == outputs);
  RequireSupportSnapshot(read.value(), SupportKind::VertexIncidence, {});
  RequireSupportSnapshot(read.value(), SupportKind::FaceNeighbors, {});
  unit_test::CheckArraysInheritTupleDims(read.value());
}

void CheckCurvatureSuccess(bool incidence, bool cancelled, bool optionalOutputs, bool save, bool ooc)
{
  DataStructure dataStructure;
  const auto args = CreateCurvatureFixture(dataStructure, incidence, optionalOutputs, !save);
  const auto incidenceBefore = CaptureSupportSnapshot(dataStructure, SupportKind::VertexIncidence);
  const auto neighborsBefore = CaptureSupportSnapshot(dataStructure, SupportKind::FaceNeighbors);
  FeatureFaceCurvatureFilter filter;
  if(cancelled)
  {
    ApplySupportFixtureActions(dataStructure, filter, args);
    const auto result = RunCurvature(dataStructure, true);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }
  else
  {
    const auto preflight = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
    const auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    CheckCurvatureOutputs(dataStructure, optionalOutputs);
  }
  CheckCurvatureInputs(dataStructure);
  RequireSupportSnapshot(dataStructure, SupportKind::FaceNeighbors, neighborsBefore);
  if(ooc)
  {
    std::vector<DataPath> paths = {k_MeshGeomPath.createChildPath("Vertices"), k_MeshGeomPath.createChildPath("Faces"),   k_MeshFacePath.createChildPath("Labels"),
                                   k_MeshFacePath.createChildPath("Ids"),      k_MeshFacePath.createChildPath("Normals"), k_MeshFacePath.createChildPath("Centroids")};
    for(usize i = 0; i < (optionalOutputs ? k_CurvatureOutputKeys.size() : 2); ++i)
    {
      paths.push_back(CurvatureOutputPath(i));
    }
    RequireSupportFixtureOocStores(dataStructure, paths);
  }
  if(save)
  {
    CheckCurvatureSave(dataStructure, incidenceBefore);
  }
  else
  {
    RequireSupportSnapshot(dataStructure, SupportKind::VertexIncidence, incidenceBefore);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace

TEST_CASE("SimplnxCore::FeatureFaceCurvatureFilter: closed cube tangent frames", "[SimplnxCore][FeatureFaceCurvatureFilter]")
{
  // In #1819 the first neighbor of triangle 2 lies directly below it. Swapping the bottom
  // triangles puts a usable neighbor first without changing the surface or the seed.
  const bool reorder = GENERATE(false, true);
  const bool useNormals = GENERATE(false, true);
  CAPTURE(reorder, useNormals);
  constexpr std::array<float32, 24> k_Vertices = {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 0, 0, 1, 1, 0, 1, 1, 1, 1, 0, 1, 1};
  std::array<SupportIndexType, 36> indices = {0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4, 1, 2, 6, 1, 6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7};
  if(reorder)
  {
    std::swap_ranges(indices.begin(), indices.begin() + 3, indices.begin() + 3);
  }

  DataStructure data;
  auto* geometryPtr = TriangleGeom::Create(data, "Triangles");
  REQUIRE(geometryPtr != nullptr);
  auto* faceDataPtr = AttributeMatrix::Create(data, "FaceData", {12}, geometryPtr->getId());
  REQUIRE(faceDataPtr != nullptr);
  geometryPtr->setFaceAttributeMatrix(*faceDataPtr);
  auto& vertices = CreateSupportFixtureArray<float32>(data, k_MeshGeomPath.createChildPath("Vertices"), 8, 3, geometryPtr->getId());
  auto& faces = CreateSupportFixtureArray<SupportIndexType>(data, k_MeshGeomPath.createChildPath("Faces"), 12, 3, geometryPtr->getId());
  const auto vertexWrite = vertices.getDataStoreRef().copyFromBuffer(0, {k_Vertices.data(), k_Vertices.size()});
  SIMPLNX_RESULT_REQUIRE_VALID(vertexWrite);
  const auto faceWrite = faces.getDataStoreRef().copyFromBuffer(0, {indices.data(), indices.size()});
  SIMPLNX_RESULT_REQUIRE_VALID(faceWrite);
  geometryPtr->setVertices(vertices);
  geometryPtr->setFaceList(faces);
  auto& labels = CreateSupportFixtureArray<int32>(data, k_MeshFacePath.createChildPath("Labels"), 12, 2, faceDataPtr->getId());
  CreateSupportFixtureArray<int32>(data, k_MeshFacePath.createChildPath("Ids"), 12, 1, faceDataPtr->getId()).fill(1);
  for(usize t = 0; t < 12; ++t)
  {
    labels.setComponent(t, 0, -1);
    labels.setComponent(t, 1, 1);
  }

  Arguments normalArgs;
  normalArgs.insertOrAssign(TriangleNormalFilter::k_TriGeometryDataPath_Key, std::make_any<DataPath>(k_MeshGeomPath));
  normalArgs.insertOrAssign(TriangleNormalFilter::k_SurfaceMeshTriangleNormalsArrayName_Key, std::make_any<std::string>("Normals"));
  const auto normals = TriangleNormalFilter().execute(data, normalArgs);
  SIMPLNX_RESULT_REQUIRE_VALID(normals.result);
  Arguments centroidArgs;
  centroidArgs.insertOrAssign(TriangleCentroidFilter::k_TriGeometryDataPath_Key, std::make_any<DataPath>(k_MeshGeomPath));
  centroidArgs.insertOrAssign(TriangleCentroidFilter::k_CentroidsArrayName_Key, std::make_any<std::string>("Centroids"));
  const auto centroids = TriangleCentroidFilter().execute(data, centroidArgs);
  SIMPLNX_RESULT_REQUIRE_VALID(centroids.result);

  auto args = CurvatureArguments(false);
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_NeighborhoodRing_Key, std::make_any<int32>(2));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_UseFaceNormals_Key, std::make_any<bool>(useNormals));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputePrincipalDirection_Key, std::make_any<bool>(true));
  const auto result = FeatureFaceCurvatureFilter().execute(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  CHECK(result.result.warnings().empty());

  for(usize i : {0, 1})
  {
    const auto* curvaturePtr = data.getDataAs<Float64ArrayType>(CurvatureOutputPath(i));
    REQUIRE(curvaturePtr != nullptr);
    REQUIRE(curvaturePtr->getSize() == 12);
    for(float64 value : *curvaturePtr)
    {
      CHECK(std::isfinite(value));
    }
  }

  // A cube has no unique smooth curvature at its edges. Each fit must still give
  // finite curvatures and an orthonormal pair in the plane of its triangle.
  const auto* firstPtr = data.getDataAs<Float64ArrayType>(CurvatureOutputPath(5));
  const auto* secondPtr = data.getDataAs<Float64ArrayType>(CurvatureOutputPath(6));
  REQUIRE(firstPtr != nullptr);
  REQUIRE(secondPtr != nullptr);
  REQUIRE(firstPtr->getSize() == 36);
  REQUIRE(secondPtr->getSize() == 36);
  for(usize t = 0; t < 12; ++t)
  {
    CAPTURE(t);
    const Float64Vec3Type first = {(*firstPtr)[3 * t], (*firstPtr)[3 * t + 1], (*firstPtr)[3 * t + 2]};
    const Float64Vec3Type second = {(*secondPtr)[3 * t], (*secondPtr)[3 * t + 1], (*secondPtr)[3 * t + 2]};
    constexpr std::array<usize, 6> k_NormalAxes = {2, 2, 1, 0, 1, 0};
    CHECK(first.magnitude() == Approx(1.0).epsilon(1.0e-12));
    CHECK(second.magnitude() == Approx(1.0).epsilon(1.0e-12));
    CHECK(first.dot(second) == Approx(0.0).margin(1.0e-12));
    CHECK(first[k_NormalAxes[t / 2]] == 0.0);
    CHECK(second[k_NormalAxes[t / 2]] == 0.0);
  }
}

TEST_CASE("SimplnxCore::FeatureFaceCurvatureFilter: undefined tangent frame", "[SimplnxCore][FeatureFaceCurvatureFilter]")
{
  DataStructure data;
  const auto args = CreateCurvatureFixture(data, false, true);
  usize expectedCount = 1;
  SECTION("Zero seed normal")
  {
    auto* normalsPtr = data.getDataAs<Float64ArrayType>(k_MeshFacePath.createChildPath("Normals"));
    REQUIRE(normalsPtr != nullptr);
    normalsPtr->setComponent(0, 2, 0.0);
  }
  SECTION("All neighbors lie along the normal")
  {
    expectedCount = 9;
    auto* centroidsPtr = data.getDataAs<Float64ArrayType>(k_MeshFacePath.createChildPath("Centroids"));
    REQUIRE(centroidsPtr != nullptr);
    for(usize t = 0; t < 9; ++t)
    {
      centroidsPtr->setComponent(t, 0, 0.0);
      centroidsPtr->setComponent(t, 1, 0.0);
      centroidsPtr->setComponent(t, 2, static_cast<float64>(t));
    }
  }
  const auto result = FeatureFaceCurvatureFilter().execute(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  CheckSeedFit(data, true, false);
  REQUIRE(result.result.warnings().size() == 1);
  CHECK(result.result.warnings().front().code == -58401);
  CHECK(result.result.warnings().front().message.find(fmt::format("{} of 9 triangles", expectedCount)) != std::string::npos);
}

TEST_CASE("SimplnxCore::FeatureFaceCurvatureFilter: support ownership", "[SimplnxCore][FeatureFaceCurvatureFilter]")
{
  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 1);
  const bool incidence = GENERATE(false, true);
  CAPTURE(incidence);
  CheckCurvatureSuccess(incidence, false, false, false, false);
}

TEST_CASE("SimplnxCore::FeatureFaceCurvatureFilter: finite planar control", "[SimplnxCore][FeatureFaceCurvatureFilter]")
{
  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 1);
  CheckCurvatureSuccess(false, false, true, false, false);
}

TEST_CASE("SimplnxCore::FeatureFaceCurvatureFilter: cancelled cleanup", "[SimplnxCore][FeatureFaceCurvatureFilter]")
{
  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 1);
  const bool incidence = GENERATE(false, true);
  CAPTURE(incidence);
  CheckCurvatureSuccess(incidence, true, false, false, false);
}

TEST_CASE("SimplnxCore::FeatureFaceCurvatureFilter: support creation failure", "[SimplnxCore][FeatureFaceCurvatureFilter]")
{
  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 1);
  DataStructure dataStructure;
  const auto args = CreateCurvatureFixture(dataStructure, false, false);
  ApplySupportFixtureActions(dataStructure, FeatureFaceCurvatureFilter{}, args);
  for(usize i = 0; i < 2; ++i)
  {
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float64ArrayType>(CurvatureOutputPath(i)));
    dataStructure.getDataRefAs<Float64ArrayType>(CurvatureOutputPath(i)).fill(73.0);
  }
  auto store = std::make_shared<InjectedFailureStore<SupportIndexType>>(ShapeType{9}, ShapeType{3}, 0);
  for(usize t = 0; t < 9; ++t)
  {
    (*store)[3 * t + 1] = 2 * t + 1;
    (*store)[3 * t + 2] = 2 * t + 2;
  }
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<DataArray<SupportIndexType>>(k_MeshGeomPath.createChildPath("Faces")));
  const auto replacement = dataStructure.getDataRefAs<DataArray<SupportIndexType>>(k_MeshGeomPath.createChildPath("Faces")).setDataStore(store);
  SIMPLNX_RESULT_REQUIRE_VALID(replacement);
  store->reads.clear();
  store->failing_read = 1;
  const auto result = RunCurvature(dataStructure, false);
  RequireInjectedFailure(result, "injected face read failure");
  const std::vector<std::pair<usize, usize>> expectedReads = {{0, 27}};
  REQUIRE(store->reads == expectedReads);
  RequireSupportSnapshot(dataStructure, SupportKind::VertexIncidence, {});
  RequireSupportSnapshot(dataStructure, SupportKind::FaceNeighbors, {});
  for(usize i = 0; i < 2; ++i)
  {
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float64ArrayType>(CurvatureOutputPath(i)));
    const auto& output = dataStructure.getDataRefAs<Float64ArrayType>(CurvatureOutputPath(i));
    for(usize t = 0; t < output.getSize(); ++t)
    {
      CHECK(output[t] == 73.0);
    }
  }
  CheckCurvatureInputs(dataStructure);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::FeatureFaceCurvatureFilter: unassociated named child", "[SimplnxCore][FeatureFaceCurvatureFilter]")
{
  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 1);
  DataStructure dataStructure;
  const auto args = CreateCurvatureFixture(dataStructure, false, false);
  CreateSupportData(dataStructure, SupportKind::VertexIncidence, {{42, 7}}, false);
  const auto before = CaptureSupportSnapshot(dataStructure, SupportKind::VertexIncidence);
  ApplySupportFixtureActions(dataStructure, FeatureFaceCurvatureFilter{}, args);
  const auto result = RunCurvature(dataStructure, false);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == 1);
  CHECK(result.errors()[0].code == -2231);
  RequireSupportSnapshot(dataStructure, SupportKind::VertexIncidence, before);
  RequireSupportSnapshot(dataStructure, SupportKind::FaceNeighbors, {});
  CheckCurvatureInputs(dataStructure);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::FeatureFaceCurvatureFilter: retained support save compatibility", "[SimplnxCore][FeatureFaceCurvatureFilter]")
{
  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 1);
  const bool incidence = GENERATE(false, true);
  CAPTURE(incidence);
  CheckCurvatureSuccess(incidence, false, false, true, false);
}

TEST_CASE("SimplnxCore::FeatureFaceCurvatureFilter: real store support ownership", "[SimplnxCore][.OocStoreContract]")
{
  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  REQUIRE(Application::GetOrCreateInstance()->getIOManager("HDF5-OOC") != nullptr);
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceOutOfCore, 1);
  const bool incidence = GENERATE(false, true);
  CAPTURE(incidence);
  CheckCurvatureSuccess(incidence, false, false, true, true);
  std::cout << fmt::format(
      "Curvature ownership/save/recovery complete incidence={} vertices=HDF5-OOC faces=HDF5-OOC labels=HDF5-OOC ids=HDF5-OOC normals=HDF5-OOC centroids=HDF5-OOC outputs=HDF5-OOC\n", incidence);
}

namespace
{
Arguments CreateCountCurvatureFixture(DataStructure& dataStructure)
{

  auto* geomPtr = TriangleGeom::Create(dataStructure, "Triangles");
  REQUIRE(geomPtr != nullptr);
  auto* faceDataPtr = AttributeMatrix::Create(dataStructure, "FaceData", {9}, geomPtr->getId());
  REQUIRE(faceDataPtr != nullptr);
  geomPtr->setFaceAttributeMatrix(*faceDataPtr);
  auto* verticesPtr = Float32ArrayType::Create(dataStructure, "Vertices", std::make_unique<DataStore<float32>>(ShapeType{19}, ShapeType{3}, 0.0F), geomPtr->getId());
  auto* facesPtr = DataArray<IGeometry::MeshIndexType>::Create(dataStructure, "Faces", std::make_unique<DataStore<IGeometry::MeshIndexType>>(ShapeType{9}, ShapeType{3}, 0), geomPtr->getId());
  REQUIRE(verticesPtr != nullptr);
  REQUIRE(facesPtr != nullptr);
  geomPtr->setVertices(*verticesPtr);
  geomPtr->setFaceList(*facesPtr);
  auto* labelsPtr = Int32ArrayType::Create(dataStructure, "Labels", std::make_unique<DataStore<int32>>(ShapeType{9}, ShapeType{2}, 1), faceDataPtr->getId());
  auto* idsPtr = Int32ArrayType::Create(dataStructure, "Ids", std::make_unique<DataStore<int32>>(ShapeType{9}, ShapeType{1}, 1), faceDataPtr->getId());
  auto* normalsPtr = Float64ArrayType::Create(dataStructure, "Normals", std::make_unique<DataStore<float64>>(ShapeType{9}, ShapeType{3}, 0.0), faceDataPtr->getId());
  auto* centroidsPtr = Float64ArrayType::Create(dataStructure, "Centroids", std::make_unique<DataStore<float64>>(ShapeType{9}, ShapeType{3}, 0.0), faceDataPtr->getId());
  REQUIRE(labelsPtr != nullptr);
  REQUIRE(idsPtr != nullptr);
  REQUIRE(normalsPtr != nullptr);
  REQUIRE(centroidsPtr != nullptr);

  for(usize t = 0; t < 9; ++t)
  {
    // All facesPtr share vertex 0, so every one-ring patch is the sorted set {0,...,8}.
    // The other verticesPtr are 1.5*c +/- (-cy,cx), giving centroid c and normal +Z.
    const float64 x = 1.0 + static_cast<float64>(t % 3);
    const usize row = t / 3;
    const float64 y = 1.0 + static_cast<float64>(row * row);
    verticesPtr->setComponent(2 * t + 1, 0, static_cast<float32>(1.5 * x + y));
    verticesPtr->setComponent(2 * t + 1, 1, static_cast<float32>(1.5 * y - x));
    verticesPtr->setComponent(2 * t + 2, 0, static_cast<float32>(1.5 * x - y));
    verticesPtr->setComponent(2 * t + 2, 1, static_cast<float32>(1.5 * y + x));
    facesPtr->setComponent(t, 1, 2 * t + 1);
    facesPtr->setComponent(t, 2, 2 * t + 2);
    labelsPtr->setComponent(t, 1, 2);
    normalsPtr->setComponent(t, 2, 1.0);
    centroidsPtr->setComponent(t, 0, x);
    centroidsPtr->setComponent(t, 1, y);
  }

  const DataPath geomPath({"Triangles"});
  const DataPath facePath = geomPath.createChildPath("FaceData");
  Arguments args;
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_TriangleGeomPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceAttribMatrixPath_Key, std::make_any<DataPath>(facePath));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_NeighborhoodRing_Key, std::make_any<int32>(1));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_UseFaceNormals_Key, std::make_any<bool>(true));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputePrincipalDirection_Key, std::make_any<bool>(true));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputeGaussianCurvature_Key, std::make_any<bool>(true));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputeMeanCurvaturePath_Key, std::make_any<bool>(true));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_ComputeWeingartenMatrix_Key, std::make_any<bool>(true));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceLabelsPath_Key, std::make_any<DataPath>(facePath.createChildPath("Labels")));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FeatureFaceIdsPath_Key, std::make_any<DataPath>(facePath.createChildPath("Ids")));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceNormalsPath_Key, std::make_any<DataPath>(facePath.createChildPath("Normals")));
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_FaceCentroidsPath_Key, std::make_any<DataPath>(facePath.createChildPath("Centroids")));
  const std::array outputKeys = {FeatureFaceCurvatureFilter::k_PrincipalCurvature1Path_Key, FeatureFaceCurvatureFilter::k_PrincipalCurvature2Path_Key,
                                 FeatureFaceCurvatureFilter::k_GaussianCurvaturePath_Key,   FeatureFaceCurvatureFilter::k_MeanCurvaturePath_Key,
                                 FeatureFaceCurvatureFilter::k_WeingartenMatrixPath_Key,    FeatureFaceCurvatureFilter::k_PrincipalDirection1Path_Key,
                                 FeatureFaceCurvatureFilter::k_PrincipalDirection2Path_Key};
  for(usize i = 0; i < outputKeys.size(); ++i)
  {
    args.insertOrAssign(outputKeys[i], std::make_any<DataPath>(facePath.createChildPath("Output" + std::to_string(i))));
  }

  return args;
}
} // namespace

TEST_CASE("SimplnxCore::FeatureFaceCurvatureFilter: Neighborhood count boundaries", "[SimplnxCore][GeometryCountControls]")
{

  DataStructure ds;
  auto args = CreateCountCurvatureFixture(ds);
  FeatureFaceCurvatureFilter filter;
  SECTION("Large positive parameter")
  {
    args.insertOrAssign(FeatureFaceCurvatureFilter::k_NeighborhoodRing_Key, std::numeric_limits<int32>::max());
    auto result = filter.preflight(ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  SECTION("Flat plane")
  {
    auto result = filter.execute(ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    for(usize output = 0; output < 7; ++output)
    {
      const DataPath path({"Triangles", "FaceData", "Output" + std::to_string(output)});
      REQUIRE_NOTHROW(ds.getDataRefAs<Float64ArrayType>(path));
      const auto& values = ds.getDataRefAs<Float64ArrayType>(path);
      for(usize tuple = 0; tuple < 9; ++tuple)
      {
        if(output < 5)
        {
          for(usize component = 0; component < values.getNumberOfComponents(); ++component)
          {
            CHECK(values[tuple * values.getNumberOfComponents() + component] == Approx(0).margin(1e-12));
          }
        }
        else
        {
          float64 square = 0;
          for(usize axis = 0; axis < 3; ++axis)
          {
            const auto value = values[3 * tuple + axis];
            CHECK(std::isfinite(value));
            square += value * value;
          }
          CHECK(square == Approx(1).margin(1e-6));
          CHECK(values[3 * tuple + 2] == Approx(0).margin(1e-12));
        }
      }
    }
    unit_test::CheckArraysInheritTupleDims(ds);
  }
}

namespace
{
void CheckMultiFeatureCurvature(bool diskBacked, bool optionalOutputs)
{
  const unit_test::PreferencesSentinel preferences(diskBacked ? DataStorageMode::ForceOutOfCore : DataStorageMode::ForceInCore, 1);
  constexpr usize k_FeatureCount = 8;
  constexpr usize k_FacesPerFeature = 9;
  constexpr usize k_FaceCount = k_FeatureCount * k_FacesPerFeature;
  const DataPath geomPath({"Triangles"});
  const DataPath facePath = geomPath.createChildPath("FaceData");
  DataStructure dataStructure;
  auto* geomPtr = TriangleGeom::Create(dataStructure, "Triangles");
  REQUIRE(geomPtr != nullptr);
  auto* faceDataPtr = AttributeMatrix::Create(dataStructure, "FaceData", {k_FaceCount}, geomPtr->getId());
  REQUIRE(faceDataPtr != nullptr);
  geomPtr->setFaceAttributeMatrix(*faceDataPtr);
  auto* verticesPtr = Float32ArrayType::Create(dataStructure, "Vertices",
                                               data_store_utilities::CreateDataStore<float32>(dataStructure, geomPath.createChildPath("Vertices"), {k_FeatureCount * 19}, {3}), geomPtr->getId());
  auto* facesPtr = DataArray<IGeometry::MeshIndexType>::Create(
      dataStructure, "Faces", data_store_utilities::CreateDataStore<IGeometry::MeshIndexType>(dataStructure, geomPath.createChildPath("Faces"), {k_FaceCount}, {3}), geomPtr->getId());
  REQUIRE(verticesPtr != nullptr);
  REQUIRE(facesPtr != nullptr);
  geomPtr->setVertices(*verticesPtr);
  geomPtr->setFaceList(*facesPtr);
  auto* labelsPtr =
      Int32ArrayType::Create(dataStructure, "Labels", data_store_utilities::CreateDataStore<int32>(dataStructure, facePath.createChildPath("Labels"), {k_FaceCount}, {2}), faceDataPtr->getId());
  auto* idsPtr = Int32ArrayType::Create(dataStructure, "Ids", data_store_utilities::CreateDataStore<int32>(dataStructure, facePath.createChildPath("Ids"), {k_FaceCount}, {1}), faceDataPtr->getId());
  auto* normalsPtr =
      Float64ArrayType::Create(dataStructure, "Normals", data_store_utilities::CreateDataStore<float64>(dataStructure, facePath.createChildPath("Normals"), {k_FaceCount}, {3}), faceDataPtr->getId());
  auto* centroidsPtr = Float64ArrayType::Create(dataStructure, "Centroids", data_store_utilities::CreateDataStore<float64>(dataStructure, facePath.createChildPath("Centroids"), {k_FaceCount}, {3}),
                                                faceDataPtr->getId());
  REQUIRE(labelsPtr != nullptr);
  REQUIRE(idsPtr != nullptr);
  REQUIRE(normalsPtr != nullptr);
  REQUIRE(centroidsPtr != nullptr);
  for(usize f = 0; f < k_FeatureCount; ++f)
  {
    const usize base = f * 19;
    verticesPtr->setComponent(base, 0, 0.0F);
    verticesPtr->setComponent(base, 1, 0.0F);
    verticesPtr->setComponent(base, 2, static_cast<float32>(f));
    for(usize t = 0; t < k_FacesPerFeature; ++t)
    {
      const usize face = f * k_FacesPerFeature + t;
      const float64 x = 1.0 + static_cast<float64>(t % 3);
      const usize row = t / 3; // integer row index 0, 1, 2
      const float64 y = 1.0 + static_cast<float64>(row * row);
      // Each feature is a disjoint patch of the plane z=f. All nine triangles
      // share a vertex, have centroid (x,y,f), and normal +Z.
      for(usize side = 0; side < 2; ++side)
      {
        const float64 sign = side == 0 ? 1.0 : -1.0;
        verticesPtr->setComponent(base + 2 * t + 1 + side, 0, static_cast<float32>(1.5 * x + sign * y));
        verticesPtr->setComponent(base + 2 * t + 1 + side, 1, static_cast<float32>(1.5 * y - sign * x));
        verticesPtr->setComponent(base + 2 * t + 1 + side, 2, static_cast<float32>(f));
      }
      facesPtr->setComponent(face, 0, base);
      facesPtr->setComponent(face, 1, base + 2 * t + 1);
      facesPtr->setComponent(face, 2, base + 2 * t + 2);
      labelsPtr->setComponent(face, 0, static_cast<int32>(2 * f + 1));
      labelsPtr->setComponent(face, 1, static_cast<int32>(2 * f + 2));
      idsPtr->setComponent(face, 0, static_cast<int32>(f + 1));
      normalsPtr->setComponent(face, 0, 0.0);
      normalsPtr->setComponent(face, 1, 0.0);
      normalsPtr->setComponent(face, 2, 1.0);
      centroidsPtr->setComponent(face, 0, x);
      centroidsPtr->setComponent(face, 1, y);
      centroidsPtr->setComponent(face, 2, static_cast<float64>(f));
    }
  }
  for(const IDataArray* arrayPtr : std::array<const IDataArray*, 6>{verticesPtr, facesPtr, labelsPtr, idsPtr, normalsPtr, centroidsPtr})
  {
    REQUIRE((arrayPtr->getIDataStoreRef().getStoreType() == IDataStore::StoreType::OutOfCore) == diskBacked);
    if(diskBacked)
    {
      REQUIRE(arrayPtr->getIDataStoreRef().getDataFormat() == "HDF5-OOC");
    }
  }
  // Run the algorithm on output arrays that already hold a sentinel. The expected curvatures of a plane are 0, the
  // same value an unwritten store returns, so the sentinel makes every lost or skipped write fail the checks below.
  constexpr float64 k_Sentinel = 999.0;
  constexpr usize k_OutputCount = 7;
  const std::array<usize, k_OutputCount> outputComponents = {1, 1, 1, 1, 4, 3, 3};
  std::array<DataPath, k_OutputCount> outputPaths;
  for(usize i = 0; i < k_OutputCount; ++i)
  {
    outputPaths[i] = facePath.createChildPath("Output" + std::to_string(i));
    if(i >= 2 && !optionalOutputs)
    {
      continue;
    }
    auto* outputPtr = Float64ArrayType::Create(dataStructure, outputPaths[i].getTargetName(),
                                               data_store_utilities::CreateDataStore<float64>(dataStructure, outputPaths[i], {k_FaceCount}, {outputComponents[i]}), faceDataPtr->getId());
    REQUIRE(outputPtr != nullptr);
    outputPtr->fill(k_Sentinel);
  }
  FeatureFaceCurvatureInputValues inputValues;
  inputValues.n_ring_count = 1;
  inputValues.use_normals_for_curve_fitting = true;
  inputValues.triangle_geom_path = geomPath;
  inputValues.surface_mesh_face_labels_path = facePath.createChildPath("Labels");
  inputValues.surface_mesh_feature_face_ids_path = facePath.createChildPath("Ids");
  inputValues.surface_mesh_face_normals_path = facePath.createChildPath("Normals");
  inputValues.surface_mesh_triangle_centroids_path = facePath.createChildPath("Centroids");
  inputValues.surface_mesh_principal_curvature1_path = outputPaths[0];
  inputValues.surface_mesh_principal_curvature1s_path = outputPaths[0];
  inputValues.surface_mesh_principal_curvature2s_path = outputPaths[1];
  inputValues.surface_mesh_gaussian_curvatures_path = outputPaths[2];
  inputValues.surface_mesh_mean_curvatures_path = outputPaths[3];
  inputValues.surface_mesh_weingarten_matrix_path = outputPaths[4];
  inputValues.surface_mesh_principal_direction1s_path = outputPaths[5];
  inputValues.surface_mesh_principal_direction2s_path = outputPaths[6];
  // This existing status message is emitted only when tasks are queued to TBB.
  // It witnesses the gate decision without relying on a race corrupting data.
  std::atomic_bool queued = false;
  const IFilter::MessageHandler handler{[&](const IFilter::Message& message) {
    if(message.message.find("Feature Faces to the work queue") != std::string::npos)
    {
      queued = true;
    }
  }};
  const std::atomic_bool shouldCancel = false;
  const auto result = FeatureFaceCurvature(dataStructure, handler, shouldCancel, &inputValues)();
  SIMPLNX_RESULT_REQUIRE_VALID(result);
#ifdef SIMPLNX_ENABLE_MULTICORE
  CHECK(queued.load() == !diskBacked);
#else
  CHECK_FALSE(queued.load());
#endif
  for(usize i = 0; i < (optionalOutputs ? k_OutputCount : 2); ++i)
  {
    const auto& output = dataStructure.getDataRefAs<Float64ArrayType>(outputPaths[i]);
    REQUIRE((output.getDataStoreRef().getStoreType() == IDataStore::StoreType::OutOfCore) == diskBacked);
    if(diskBacked)
    {
      REQUIRE(output.getDataStoreRef().getDataFormat() == "HDF5-OOC");
    }
    for(usize t = 0; t < k_FaceCount; ++t)
    {
      CAPTURE(i, t);
      if(i < 5)
      {
        // Independent oracle: a plane has zero Hessian, hence zero principal,
        // Gaussian and mean curvatures and a zero Weingarten matrix everywhere.
        for(usize c = 0; c < output.getNumberOfComponents(); ++c)
        {
          CHECK(output.getDataStoreRef().getComponentValue(t, c) == Approx(0.0).margin(1.0e-12));
        }
      }
      else
      {
        // Repeated eigenvalues do not define a unique direction. Both returned
        // directions must still be unit vectors in the plane (up to sign).
        const float64 x = output.getDataStoreRef().getComponentValue(t, 0);
        const float64 y = output.getDataStoreRef().getComponentValue(t, 1);
        CHECK(x * x + y * y == Approx(1.0).margin(1.0e-12));
        CHECK(output.getDataStoreRef().getComponentValue(t, 2) == Approx(0.0).margin(1.0e-12));
      }
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace

TEST_CASE("SimplnxCore::FeatureFaceCurvatureFilter: multi-feature planes", "[SimplnxCore][FeatureFaceCurvatureFilter]")
{
  // Storage-aware array creation and the storage preferences need the application, not the plugins.
  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  const bool optionalOutputs = GENERATE(false, true);
  CheckMultiFeatureCurvature(false, optionalOutputs);
}

TEST_CASE("SimplnxCore::FeatureFaceCurvatureFilter: multi-feature planes with real OOC stores", "[SimplnxCore][FeatureFaceCurvatureFilter][OOC]")
{
  unit_test::LoadPlugins();
  if(!data_store_utilities::GetIOCollection().hasDataStoreCreationFunction("HDF5-OOC"))
  {
#if SIMPLNX_TEST_ALGORITHM_PATH == 1
    FAIL("The OOC-only build must register HDF5-OOC storage.");
#else
    WARN("Real-store body requires an OOC-enabled build.");
    return;
#endif
  }
  const bool optionalOutputs = GENERATE(false, true);
  CheckMultiFeatureCurvature(true, optionalOutputs);
}

TEST_CASE("SimplnxCore::FeatureFaceCurvatureFilter: Negative Feature Face Id", "[SimplnxCore][FeatureFaceCurvatureFilter]")
{
  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 1);
  DataStructure dataStructure;
  const Arguments args = CreateCurvatureFixture(dataStructure, false, false);
  // Feature Face Ids index the per-group triangle counts, so -1 has no entry.
  dataStructure.getDataRefAs<Int32ArrayType>(k_MeshFacePath.createChildPath("Ids"))[4] = -1;

  FeatureFaceCurvatureFilter filter;
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE(executeResult.result.errors().front().code == -86300);
  // The check runs before the filter adds its temporary vertex incidence to the geometry.
  CHECK(dataStructure.getData(k_MeshGeomPath.createChildPath(TriangleGeom::k_EltsContainingVert)) == nullptr);
}

TEST_CASE("SimplnxCore::FeatureFaceCurvatureFilter: Always-used arrays are validated with every option off", "[SimplnxCore][FeatureFaceCurvatureFilter]")
{
  // The tangent plane needs the Face Normals, and the filter always writes both principal curvatures.
  const auto requiredKey =
      GENERATE(FeatureFaceCurvatureFilter::k_FaceNormalsPath_Key, FeatureFaceCurvatureFilter::k_PrincipalCurvature1Path_Key, FeatureFaceCurvatureFilter::k_PrincipalCurvature2Path_Key);
  CAPTURE(requiredKey.view());

  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  DataStructure dataStructure;
  Arguments args = CreateCurvatureFixture(dataStructure, false, false);
  args.insertOrAssign(FeatureFaceCurvatureFilter::k_UseFaceNormals_Key, std::make_any<bool>(false));
  args.insertOrAssign(requiredKey, std::make_any<DataPath>());

  auto preflightResult = FeatureFaceCurvatureFilter().preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors().front().code == filter_parameter::constants::k_ValidateEmptyValue);
}
