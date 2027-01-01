#include <algorithm>
#include <catch2/catch.hpp>

#include "SimplnxCore/Filters/Algorithms/VerifyTriangleWinding.hpp"
#include "SimplnxCore/Filters/LabelTriangleGeometryFilter.hpp"
#include "SimplnxCore/Filters/ReadStlFileFilter.hpp"
#include "SimplnxCore/Filters/VerifyTriangleWindingFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureReader.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureWriter.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Parameters/ComponentShapeCompatibility.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/UnitTest/AlgorithmTestScope.hpp"
#include "simplnx/UnitTest/RequireValue.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using namespace nx::core;

namespace
{
const DataPath k_TriangleGeomPath = DataPath({constants::k_DataContainer});
const DataPath k_FaceDataPath = k_TriangleGeomPath.createChildPath(constants::k_FaceDataWithSpaces);

/**
 * @brief Creates four resident tuples without consulting storage preferences.
 * @tparam T Value type of the fixture array.
 * @param dataStructure Owns the new array and its existing parent.
 * @param path Identifies the array below an existing geometry or attribute matrix.
 * @param componentCount Number of values per tuple.
 * @param values Supplies all four tuples.
 * @return Array owned by dataStructure.
 */
template <typename T>
DataArray<T>* CreateDisabledNormalsArray(DataStructure& dataStructure, const DataPath& path, const ShapeType& componentShape, nonstd::span<const T> values)
{
  REQUIRE(values.size() == 4 * ComponentCount(componentShape));
  const auto* parentPtr = dataStructure.getData(path.getParent());
  REQUIRE(parentPtr != nullptr);
  auto store = std::make_shared<DataStore<T>>(ShapeType{4}, componentShape, T{});
  auto writeResult = store->copyFromBuffer(0, values);
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  auto* arrayPtr = DataArray<T>::Create(dataStructure, path.getTargetName(), store, parentPtr->getId());
  REQUIRE(arrayPtr != nullptr);
  return arrayPtr;
}

/**
 * @brief Checks every value, shape, and identity while the DataStructure owns the array.
 * @tparam T Value type of the fixture array.
 * @param dataStructure Owns the array under test.
 * @param path Identifies the original array location.
 * @param expectedId Original DataObject ID.
 * @param expectedStorePtr Original store address, used only for comparison.
 * @param componentCount Expected values per tuple.
 * @param expectedValues Independent expected values for all four tuples.
 */
template <typename T>
void CheckDisabledNormalsArray(const DataStructure& dataStructure, const DataPath& path, DataObject::IdType expectedId, const AbstractDataStore<T>* expectedStorePtr, const ShapeType& componentShape,
                               nonstd::span<const T> expectedValues)
{
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<DataArray<T>>(path));
  const auto& array = dataStructure.getDataRefAs<DataArray<T>>(path);
  REQUIRE(array.getId() == expectedId);
  REQUIRE(array.getDataStore() == expectedStorePtr);
  REQUIRE(array.getDataStoreRef().getStoreType() == IDataStore::StoreType::InMemory);
  REQUIRE(array.getTupleShape().copyDimensions() == ShapeType{4});
  REQUIRE(array.getComponentShape() == componentShape);
  REQUIRE(array.getSize() == expectedValues.size());
  std::vector<T> actualValues(expectedValues.size(), T{});
  auto readResult = array.getDataStoreRef().copyIntoBuffer(0, nonstd::span<T>(actualValues.data(), actualValues.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(readResult);
  for(usize valueIndex = 0; valueIndex < expectedValues.size(); ++valueIndex)
  {
    CAPTURE(path.toString(), valueIndex);
    CHECK(actualValues[valueIndex] == expectedValues[valueIndex]);
  }
}
} // namespace

TEST_CASE("SimplnxCore::VerifyTriangleWindingFilter: Valid Face Labels Execution", "[SimplnxCore][VerifyTriangleWindingFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "STL_Models.tar.gz", "STL_Models");

  DataStructure dataStructure = {};
  {
    Arguments args;
    ReadStlFileFilter filter;

    std::string inputFile = fmt::format("{}/STL_Models/Example_Triangle_Geometry.stl", unit_test::k_TestFilesDir);

    // Create default Parameters for the filter.
    args.insertOrAssign(ReadStlFileFilter::k_StlFilePath_Key, std::make_any<fs::path>(fs::path(inputFile)));
    args.insertOrAssign(ReadStlFileFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(k_TriangleGeomPath));
    args.insertOrAssign(ReadStlFileFilter::k_CreateFaceLabels_Key, std::make_any<bool>(true));
    args.insertOrAssign(ReadStlFileFilter::k_FaceLabelsName_Key, std::make_any<std::string>(constants::k_FaceLabels));
    args.insertOrAssign(ReadStlFileFilter::k_FaceNormalsName_Key, std::make_any<std::string>(constants::k_FaceNormals));
    args.insertOrAssign(ReadStlFileFilter::k_FaceAttributeMatrixName_Key, std::make_any<std::string>(constants::k_FaceDataWithSpaces));
    args.insertOrAssign(ReadStlFileFilter::k_VertexAttributeMatrixName_Key, std::make_any<std::string>(constants::k_VertexDataWithSpaces));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    auto& triGeom = dataStructure.getDataRefAs<TriangleGeom>(k_TriangleGeomPath);
    auto& triangles = triGeom.getFacesRef();

    for(usize i = 0; i < RequireTupleCount(triangles.getNumberOfTuples()); i++)
    {
      if(i % 4 == 0)
      {
        IGeometry::MeshIndexType temp = triangles[(i * 3) + 0];
        triangles[(i * 3) + 0] = triangles[(i * 3) + 2];
        triangles[(i * 3) + 2] = temp;
      }
    }
  }

  {
    // Instantiate the filter, a DataStructure object and an Arguments Object
    LabelTriangleGeometryFilter filter;
    Arguments args;

    // Create default Parameters for the filter.
    args.insertOrAssign(LabelTriangleGeometryFilter::k_TriangleGeomPath_Key, std::make_any<DataPath>(::k_TriangleGeomPath));
    args.insertOrAssign(LabelTriangleGeometryFilter::k_CreatedRegionIdsPath_Key, std::make_any<DataPath>(::k_FaceDataPath.createChildPath(constants::k_FeatureIds)));
    args.insertOrAssign(LabelTriangleGeometryFilter::k_TriangleAttributeMatrixName_Key, std::make_any<std::string>("Region Data"));
    args.insertOrAssign(LabelTriangleGeometryFilter::k_NumTrianglesName_Key, std::make_any<std::string>("Num Triangles"));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    // copy region ids into the surface labels
    auto& faceLabels = dataStructure.getDataRefAs<Int32ArrayType>(k_FaceDataPath.createChildPath(constants::k_FaceLabels));
    auto& regionIds = dataStructure.getDataRefAs<Int32ArrayType>(k_FaceDataPath.createChildPath(constants::k_FeatureIds));
    for(usize i = 0; i < RequireTupleCount(faceLabels.getNumberOfTuples()); i++)
    {
      faceLabels[(i * 2) + 0] = 0;
      faceLabels[(i * 2) + 1] = regionIds[i];
    }
  }

  {
    // Instantiate the filter, a DataStructure object and an Arguments Object
    VerifyTriangleWindingFilter filter;
    Arguments args;

    // Create default Parameters for the filter.
    args.insertOrAssign(VerifyTriangleWindingFilter::k_LabelsPath_Key, std::make_any<DataPath>(k_FaceDataPath.createChildPath(constants::k_FaceLabels)));
    args.insertOrAssign(VerifyTriangleWindingFilter::k_RepairNormals_Key, std::make_any<bool>(true));
    args.insertOrAssign(VerifyTriangleWindingFilter::k_TriangleNormalsPath_Key, std::make_any<DataPath>(k_FaceDataPath.createChildPath(constants::k_FaceNormals)));

    const DataPath labelsPath = k_FaceDataPath.createChildPath(constants::k_FaceLabels);
    const DataPath normalsPath = k_FaceDataPath.createChildPath(constants::k_FaceNormals);
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(k_TriangleGeomPath));
    const auto& triangleGeom = dataStructure.getDataRefAs<TriangleGeom>(k_TriangleGeomPath);
    REQUIRE(triangleGeom.getVertices() != nullptr);
    REQUIRE(triangleGeom.getFaces() != nullptr);
    scope.requireExpectedStore(*triangleGeom.getVertices());
    scope.requireExpectedStore(*triangleGeom.getFaces());
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(labelsPath));
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(normalsPath));
    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(labelsPath));
    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(normalsPath));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    REQUIRE(preflightResult.output_actions.valid());

    // Execute the filter and check the result
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    REQUIRE(executeResult.result.valid());

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(k_TriangleGeomPath));
    const auto& repairedTriangleGeom = dataStructure.getDataRefAs<TriangleGeom>(k_TriangleGeomPath);
    REQUIRE(repairedTriangleGeom.getVertices() != nullptr);
    REQUIRE(repairedTriangleGeom.getFaces() != nullptr);
    scope.requireExpectedStore(*repairedTriangleGeom.getVertices());
    scope.requireExpectedStore(*repairedTriangleGeom.getFaces());
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(labelsPath));
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(normalsPath));
    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(labelsPath));
    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(normalsPath));
  }

  DataStructure exemplarDataStructure = {};
  {
    Arguments args;
    ReadStlFileFilter filter;

    std::string inputFile = fmt::format("{}/STL_Models/Example_Triangle_Geometry.stl", unit_test::k_TestFilesDir);

    // Create default Parameters for the filter.
    args.insertOrAssign(ReadStlFileFilter::k_StlFilePath_Key, std::make_any<fs::path>(fs::path(inputFile)));
    args.insertOrAssign(ReadStlFileFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(k_TriangleGeomPath));
    args.insertOrAssign(ReadStlFileFilter::k_CreateFaceLabels_Key, std::make_any<bool>(true));
    args.insertOrAssign(ReadStlFileFilter::k_FaceLabelsName_Key, std::make_any<std::string>(constants::k_FaceLabels));
    args.insertOrAssign(ReadStlFileFilter::k_FaceNormalsName_Key, std::make_any<std::string>(constants::k_FaceNormals));
    args.insertOrAssign(ReadStlFileFilter::k_FaceAttributeMatrixName_Key, std::make_any<std::string>(constants::k_FaceDataWithSpaces));
    args.insertOrAssign(ReadStlFileFilter::k_VertexAttributeMatrixName_Key, std::make_any<std::string>(constants::k_VertexDataWithSpaces));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(exemplarDataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    // Execute the filter and check the result
    auto executeResult = filter.execute(exemplarDataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  const DataPath normalsPath = k_FaceDataPath.createChildPath(constants::k_FaceNormals);

  unit_test::CompareDataArrays<float64>(dataStructure.getDataRefAs<Float64ArrayType>(normalsPath), exemplarDataStructure.getDataRefAs<Float64ArrayType>(normalsPath));

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::VerifyTriangleWindingFilter: Valid Region Ids Execution", "[SimplnxCore][VerifyTriangleWindingFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "STL_Models.tar.gz", "STL_Models");

  DataStructure dataStructure = {};
  {
    Arguments args;
    ReadStlFileFilter filter;

    std::string inputFile = fmt::format("{}/STL_Models/Example_Triangle_Geometry.stl", unit_test::k_TestFilesDir);

    // Create default Parameters for the filter.
    args.insertOrAssign(ReadStlFileFilter::k_StlFilePath_Key, std::make_any<fs::path>(fs::path(inputFile)));
    args.insertOrAssign(ReadStlFileFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(k_TriangleGeomPath));
    args.insertOrAssign(ReadStlFileFilter::k_CreateFaceLabels_Key, std::make_any<bool>(true));
    args.insertOrAssign(ReadStlFileFilter::k_FaceLabelsName_Key, std::make_any<std::string>(constants::k_FaceLabels));
    args.insertOrAssign(ReadStlFileFilter::k_FaceNormalsName_Key, std::make_any<std::string>(constants::k_FaceNormals));
    args.insertOrAssign(ReadStlFileFilter::k_FaceAttributeMatrixName_Key, std::make_any<std::string>(constants::k_FaceDataWithSpaces));
    args.insertOrAssign(ReadStlFileFilter::k_VertexAttributeMatrixName_Key, std::make_any<std::string>(constants::k_VertexDataWithSpaces));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    auto& triGeom = dataStructure.getDataRefAs<TriangleGeom>(k_TriangleGeomPath);
    auto& triangles = triGeom.getFacesRef();

    for(usize i = 0; i < RequireTupleCount(triangles.getNumberOfTuples()); i++)
    {
      if(i % 4 == 0)
      {
        IGeometry::MeshIndexType temp = triangles[(i * 3) + 0];
        triangles[(i * 3) + 0] = triangles[(i * 3) + 2];
        triangles[(i * 3) + 2] = temp;
      }
    }
  }

  {
    // Instantiate the filter, a DataStructure object and an Arguments Object
    LabelTriangleGeometryFilter filter;
    Arguments args;

    // Create default Parameters for the filter.
    args.insertOrAssign(LabelTriangleGeometryFilter::k_TriangleGeomPath_Key, std::make_any<DataPath>(::k_TriangleGeomPath));
    args.insertOrAssign(LabelTriangleGeometryFilter::k_CreatedRegionIdsPath_Key, std::make_any<DataPath>(::k_FaceDataPath.createChildPath(constants::k_FeatureIds)));
    args.insertOrAssign(LabelTriangleGeometryFilter::k_TriangleAttributeMatrixName_Key, std::make_any<std::string>("Region Data"));
    args.insertOrAssign(LabelTriangleGeometryFilter::k_NumTrianglesName_Key, std::make_any<std::string>("Num Triangles"));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  {
    // Instantiate the filter, a DataStructure object and an Arguments Object
    VerifyTriangleWindingFilter filter;
    Arguments args;

    // Create default Parameters for the filter.
    args.insertOrAssign(VerifyTriangleWindingFilter::k_LabelsPath_Key, std::make_any<DataPath>(k_FaceDataPath.createChildPath(constants::k_FeatureIds)));
    args.insertOrAssign(VerifyTriangleWindingFilter::k_RepairNormals_Key, std::make_any<bool>(true));
    args.insertOrAssign(VerifyTriangleWindingFilter::k_TriangleNormalsPath_Key, std::make_any<DataPath>(k_FaceDataPath.createChildPath(constants::k_FaceNormals)));

    const DataPath labelsPath = k_FaceDataPath.createChildPath(constants::k_FeatureIds);
    const DataPath normalsPath = k_FaceDataPath.createChildPath(constants::k_FaceNormals);
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(k_TriangleGeomPath));
    const auto& triangleGeom = dataStructure.getDataRefAs<TriangleGeom>(k_TriangleGeomPath);
    REQUIRE(triangleGeom.getVertices() != nullptr);
    REQUIRE(triangleGeom.getFaces() != nullptr);
    scope.requireExpectedStore(*triangleGeom.getVertices());
    scope.requireExpectedStore(*triangleGeom.getFaces());
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(labelsPath));
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(normalsPath));
    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(labelsPath));
    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(normalsPath));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    REQUIRE(preflightResult.output_actions.valid());

    // Execute the filter and check the result
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    REQUIRE(executeResult.result.valid());

    REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(k_TriangleGeomPath));
    const auto& repairedTriangleGeom = dataStructure.getDataRefAs<TriangleGeom>(k_TriangleGeomPath);
    REQUIRE(repairedTriangleGeom.getVertices() != nullptr);
    REQUIRE(repairedTriangleGeom.getFaces() != nullptr);
    scope.requireExpectedStore(*repairedTriangleGeom.getVertices());
    scope.requireExpectedStore(*repairedTriangleGeom.getFaces());
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(labelsPath));
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(normalsPath));
    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(labelsPath));
    scope.requireExpectedStore(dataStructure.getDataRefAs<IDataArray>(normalsPath));
  }

  DataStructure exemplarDataStructure = {};
  {
    Arguments args;
    ReadStlFileFilter filter;

    std::string inputFile = fmt::format("{}/STL_Models/Example_Triangle_Geometry.stl", unit_test::k_TestFilesDir);

    // Create default Parameters for the filter.
    args.insertOrAssign(ReadStlFileFilter::k_StlFilePath_Key, std::make_any<fs::path>(fs::path(inputFile)));
    args.insertOrAssign(ReadStlFileFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(k_TriangleGeomPath));
    args.insertOrAssign(ReadStlFileFilter::k_CreateFaceLabels_Key, std::make_any<bool>(true));
    args.insertOrAssign(ReadStlFileFilter::k_FaceLabelsName_Key, std::make_any<std::string>(constants::k_FaceLabels));
    args.insertOrAssign(ReadStlFileFilter::k_FaceNormalsName_Key, std::make_any<std::string>(constants::k_FaceNormals));
    args.insertOrAssign(ReadStlFileFilter::k_FaceAttributeMatrixName_Key, std::make_any<std::string>(constants::k_FaceDataWithSpaces));
    args.insertOrAssign(ReadStlFileFilter::k_VertexAttributeMatrixName_Key, std::make_any<std::string>(constants::k_VertexDataWithSpaces));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(exemplarDataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    // Execute the filter and check the result
    auto executeResult = filter.execute(exemplarDataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  const DataPath normalsPath = k_FaceDataPath.createChildPath(constants::k_FaceNormals);

  unit_test::CompareDataArrays<float64>(dataStructure.getDataRefAs<Float64ArrayType>(normalsPath), exemplarDataStructure.getDataRefAs<Float64ArrayType>(normalsPath));

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::VerifyTriangleWindingFilter: Duplicate Vertices Catch", "[SimplnxCore][VerifyTriangleWindingFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "STL_Models.tar.gz", "STL_Models");

  DataStructure dataStructure = {};
  {
    Arguments args;
    ReadStlFileFilter filter;

    std::string inputFile = fmt::format("{}/STL_Models/Example_Triangle_Geometry.stl", unit_test::k_TestFilesDir);

    // Create default Parameters for the filter.
    args.insertOrAssign(ReadStlFileFilter::k_StlFilePath_Key, std::make_any<fs::path>(fs::path(inputFile)));
    args.insertOrAssign(ReadStlFileFilter::k_CreatedTriangleGeometryPath_Key, std::make_any<DataPath>(k_TriangleGeomPath));
    args.insertOrAssign(ReadStlFileFilter::k_CreateFaceLabels_Key, std::make_any<bool>(true));
    args.insertOrAssign(ReadStlFileFilter::k_FaceLabelsName_Key, std::make_any<std::string>(constants::k_FaceLabels));
    args.insertOrAssign(ReadStlFileFilter::k_FaceNormalsName_Key, std::make_any<std::string>(constants::k_FaceNormals));
    args.insertOrAssign(ReadStlFileFilter::k_FaceAttributeMatrixName_Key, std::make_any<std::string>(constants::k_FaceDataWithSpaces));
    args.insertOrAssign(ReadStlFileFilter::k_VertexAttributeMatrixName_Key, std::make_any<std::string>(constants::k_VertexDataWithSpaces));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    auto& triGeom = dataStructure.getDataRefAs<TriangleGeom>(k_TriangleGeomPath);
    auto& vertexList = triGeom.getVerticesRef();

    constexpr usize k_CurrentVert = 3;
    constexpr usize k_PrevVert = 0;

    // Replace the vertex with a duplicate point. This test can invalidate faces.
    vertexList[k_CurrentVert] = vertexList[k_PrevVert];
    vertexList[k_CurrentVert + 1] = vertexList[k_PrevVert + 1];
    vertexList[k_CurrentVert + 2] = vertexList[k_PrevVert + 2];
  }

  {
    // Instantiate the filter, a DataStructure object and an Arguments Object
    VerifyTriangleWindingFilter filter;
    Arguments args;

    const DataPath faceDataPath = k_TriangleGeomPath.createChildPath(constants::k_FaceDataWithSpaces);

    // Create default Parameters for the filter.
    args.insertOrAssign(VerifyTriangleWindingFilter::k_LabelsPath_Key, std::make_any<DataPath>(faceDataPath.createChildPath(constants::k_FaceLabels)));
    args.insertOrAssign(VerifyTriangleWindingFilter::k_RepairNormals_Key, std::make_any<bool>(true));
    args.insertOrAssign(VerifyTriangleWindingFilter::k_TriangleNormalsPath_Key, std::make_any<DataPath>(faceDataPath.createChildPath(constants::k_FaceNormals)));

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::VerifyTriangleWindingFilter: SIMPL Backwards Compatibility", "[SimplnxCore][VerifyTriangleWindingFilter][BackwardsCompatibility]")
{
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / "6_5" / "VerifyTriangleWindingFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<VerifyTriangleWindingFilter>::uuid);
  CHECK(args.value<DataPath>(VerifyTriangleWindingFilter::k_LabelsPath_Key) == DataPath({"DataContainer", "FaceData", "FaceLabels"}));
}

TEST_CASE("SimplnxCore::VerifyTriangleWindingFilter: winding repair preserves disabled normals", "[SimplnxCore][VerifyTriangleWindingFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  const bool useFaceLabels = GENERATE(false, true);
  const bool hasNormals = GENERATE(false, true);
  // Labels read from files can carry an equivalent component shape, such as {1, 2} for {2}.
  const bool multidimensionalLabels = GENERATE(false, true);
  DYNAMIC_SECTION("Face labels: " << useFaceLabels << ", existing normals: " << hasNormals << ", multidimensional labels: " << multidimensionalLabels)
  {
    const DataPath geometryPath({"DisabledNormalsTetrahedron"});
    const DataPath faceDataPath = geometryPath.createChildPath("FaceData");
    const DataPath vertexDataPath = geometryPath.createChildPath("VertexData");
    const DataPath facesPath = geometryPath.createChildPath("Faces");
    const DataPath verticesPath = geometryPath.createChildPath("Vertices");
    const DataPath idsPath = faceDataPath.createChildPath("Ids");
    const DataPath normalsPath = faceDataPath.createChildPath("Normals");
    const usize idComponentCount = useFaceLabels ? 2 : 1;
    const ShapeType idComponentShape = multidimensionalLabels ? ShapeType{1, idComponentCount} : ShapeType{idComponentCount};
    const std::vector<int32> expectedIds = useFaceLabels ? std::vector<int32>{0, 1, 0, 1, 0, 1, 0, 1} : std::vector<int32>{1, 1, 1, 1};
    constexpr std::array<float32, 12> k_Vertices = {0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1};
    // Each expected edge has an opposite edge on its neighboring face. These faces enclose a unit tetrahedron with outward normals.
    constexpr std::array<IGeometry::MeshIndexType, 12> k_ExpectedFaces = {0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3};
    // Faces 1 and 3 start reversed; face 0 retains the outward seed orientation.
    constexpr std::array<IGeometry::MeshIndexType, 12> k_InputFaces = {0, 2, 1, 3, 1, 0, 0, 3, 2, 3, 2, 1};
    constexpr std::array<float64, 12> k_SentinelNormals = {11, 12, 13, 21, 22, 23, 31, 32, 33, 41, 42, 43};
    REQUIRE(k_InputFaces != k_ExpectedFaces);

    DataStructure dataStructure;
    auto* triangleGeomPtr = TriangleGeom::Create(dataStructure, geometryPath.getTargetName());
    REQUIRE(triangleGeomPtr != nullptr);
    const auto geometryId = triangleGeomPtr->getId();
    auto* faceDataPtr = AttributeMatrix::Create(dataStructure, faceDataPath.getTargetName(), TupleShapeType({4}), geometryId);
    auto* vertexDataPtr = AttributeMatrix::Create(dataStructure, vertexDataPath.getTargetName(), TupleShapeType({4}), geometryId);
    REQUIRE(faceDataPtr != nullptr);
    REQUIRE(vertexDataPtr != nullptr);
    triangleGeomPtr->setFaceAttributeMatrix(*faceDataPtr);
    triangleGeomPtr->setVertexAttributeMatrix(*vertexDataPtr);

    auto* verticesPtr = CreateDisabledNormalsArray<float32>(dataStructure, verticesPath, ShapeType{3}, nonstd::span<const float32>(k_Vertices.data(), k_Vertices.size()));
    auto* facesPtr =
        CreateDisabledNormalsArray<IGeometry::MeshIndexType>(dataStructure, facesPath, ShapeType{3}, nonstd::span<const IGeometry::MeshIndexType>(k_InputFaces.data(), k_InputFaces.size()));
    auto* idsPtr = CreateDisabledNormalsArray<int32>(dataStructure, idsPath, idComponentShape, nonstd::span<const int32>(expectedIds.data(), expectedIds.size()));
    triangleGeomPtr->setVertices(*verticesPtr);
    triangleGeomPtr->setFaceList(*facesPtr);
    const auto verticesId = verticesPtr->getId();
    const auto facesId = facesPtr->getId();
    const auto idsId = idsPtr->getId();
    const auto* verticesStorePtr = verticesPtr->getDataStore();
    const auto* facesStorePtr = facesPtr->getDataStore();
    const auto* idsStorePtr = idsPtr->getDataStore();
    std::optional<DataObject::IdType> normalsId;
    const AbstractDataStore<float64>* normalsStorePtr = nullptr;
    if(hasNormals)
    {
      auto* normalsPtr = CreateDisabledNormalsArray<float64>(dataStructure, normalsPath, ShapeType{3}, nonstd::span<const float64>(k_SentinelNormals.data(), k_SentinelNormals.size()));
      normalsId = normalsPtr->getId();
      normalsStorePtr = normalsPtr->getDataStore();
    }

    const auto checkUnchangedInputs = [&]() {
      REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(geometryPath));
      const auto& geometry = dataStructure.getDataRefAs<TriangleGeom>(geometryPath);
      REQUIRE(geometry.getId() == geometryId);
      REQUIRE(geometry.getVertices() == verticesPtr);
      REQUIRE(geometry.getFaces() == facesPtr);
      REQUIRE(geometry.getFaceAttributeMatrix() == faceDataPtr);
      REQUIRE(geometry.getVertexAttributeMatrix() == vertexDataPtr);
      REQUIRE(dataStructure.getData(faceDataPath) == faceDataPtr);
      REQUIRE(dataStructure.getData(vertexDataPath) == vertexDataPtr);
      REQUIRE(geometry.getFaceAttributeMatrix()->getShape().requireDimensions() == ShapeType{4});
      REQUIRE(geometry.getVertexAttributeMatrix()->getShape().requireDimensions() == ShapeType{4});
      CheckDisabledNormalsArray<float32>(dataStructure, verticesPath, verticesId, verticesStorePtr, ShapeType{3}, nonstd::span<const float32>(k_Vertices.data(), k_Vertices.size()));
      CheckDisabledNormalsArray<int32>(dataStructure, idsPath, idsId, idsStorePtr, idComponentShape, nonstd::span<const int32>(expectedIds.data(), expectedIds.size()));
      if(hasNormals)
      {
        REQUIRE(normalsId.has_value());
        CheckDisabledNormalsArray<float64>(dataStructure, normalsPath, normalsId.value(), normalsStorePtr, ShapeType{3},
                                           nonstd::span<const float64>(k_SentinelNormals.data(), k_SentinelNormals.size()));
      }
      else
      {
        REQUIRE(dataStructure.getData(normalsPath) == nullptr);
      }
    };
    checkUnchangedInputs();
    CheckDisabledNormalsArray<IGeometry::MeshIndexType>(dataStructure, facesPath, facesId, facesStorePtr, ShapeType{3},
                                                        nonstd::span<const IGeometry::MeshIndexType>(k_InputFaces.data(), k_InputFaces.size()));

    VerifyTriangleWindingFilter filter;
    Arguments args;
    args.insertOrAssign(VerifyTriangleWindingFilter::k_LabelsPath_Key, std::make_any<DataPath>(idsPath));
    args.insertOrAssign(VerifyTriangleWindingFilter::k_RepairNormals_Key, std::make_any<bool>(false));
    args.insertOrAssign(VerifyTriangleWindingFilter::k_TriangleNormalsPath_Key, std::make_any<DataPath>(normalsPath));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    scope.requireExpectedStore(*verticesPtr);
    scope.requireExpectedStore(*facesPtr);
    scope.requireExpectedStore(*idsPtr);
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    checkUnchangedInputs();
    CheckDisabledNormalsArray<IGeometry::MeshIndexType>(dataStructure, facesPath, facesId, facesStorePtr, ShapeType{3},
                                                        nonstd::span<const IGeometry::MeshIndexType>(k_ExpectedFaces.data(), k_ExpectedFaces.size()));
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("SimplnxCore::VerifyTriangleWindingFilter: resident late phase equivalence", "[SimplnxCore][VerifyTriangleWindingFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const usize idCase = GENERATE(usize{0}, usize{1}, usize{2}, usize{3});
  const bool reverseInput = GENERATE(false, true);
  const bool repairNormals = GENERATE(false, true);
  CAPTURE(scenario, idCase, reverseInput, repairNormals);
  unit_test::AlgorithmTestScope scope(scenario);

  const DataPath geometryPath({"LatePhaseTetrahedron"});
  const DataPath facesPath = geometryPath.createChildPath("Faces");
  const DataPath verticesPath = geometryPath.createChildPath("Vertices");
  const DataPath faceDataPath = geometryPath.createChildPath("FaceData");
  const DataPath idsPath = faceDataPath.createChildPath("Ids");
  const DataPath normalsPath = faceDataPath.createChildPath("Normals");
  constexpr std::array<float32, 12> k_Vertices = {0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1};
  constexpr std::array<IGeometry::MeshIndexType, 12> k_OutwardFaces = {0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3};
  constexpr std::array<float64, 12> k_SentinelNormals = {11, 12, 13, 21, 22, 23, 31, 32, 33, 41, 42, 43};
  auto inputFaces = k_OutwardFaces;
  auto expectedFaces = k_OutwardFaces;
  for(usize face = 0; face < 4; ++face)
  {
    if(reverseInput)
    {
      std::swap(inputFaces[face * 3], inputFaces[face * 3 + 2]);
    }
    // A positive label in slot zero uses the opposite volume convention.
    if(idCase == 3)
    {
      std::swap(expectedFaces[face * 3], expectedFaces[face * 3 + 2]);
    }
  }
  const usize idComponents = idCase == 0 ? 1 : 2;
  std::vector<int32> ids;
  for(usize face = 0; face < 4; ++face)
  {
    if(idCase == 0)
    {
      ids.push_back(3);
    }
    else if(idCase == 1)
    {
      ids.insert(ids.end(), {0, 3});
    }
    else if(idCase == 2)
    {
      ids.insert(ids.end(), {-1, 3});
    }
    else
    {
      ids.insert(ids.end(), {3, -1});
    }
  }

  DataStructure dataStructure;
  auto* geometryPtr = TriangleGeom::Create(dataStructure, geometryPath.getTargetName());
  REQUIRE(geometryPtr != nullptr);
  auto* faceDataPtr = AttributeMatrix::Create(dataStructure, faceDataPath.getTargetName(), TupleShapeType({4}), geometryPtr->getId());
  REQUIRE(faceDataPtr != nullptr);
  geometryPtr->setFaceAttributeMatrix(*faceDataPtr);
  auto* vertexArrayPtr = CreateDisabledNormalsArray<float32>(dataStructure, verticesPath, ShapeType{3}, {k_Vertices.data(), k_Vertices.size()});
  auto* faceArrayPtr = CreateDisabledNormalsArray<IGeometry::MeshIndexType>(dataStructure, facesPath, ShapeType{3}, {inputFaces.data(), inputFaces.size()});
  auto* idsArrayPtr = CreateDisabledNormalsArray<int32>(dataStructure, idsPath, ShapeType{idComponents}, {ids.data(), ids.size()});
  auto* normalsArrayPtr = CreateDisabledNormalsArray<float64>(dataStructure, normalsPath, ShapeType{3}, {k_SentinelNormals.data(), k_SentinelNormals.size()});
  geometryPtr->setVertices(*vertexArrayPtr);
  geometryPtr->setFaceList(*faceArrayPtr);
  const auto vertexId = vertexArrayPtr->getId();
  const auto faceId = faceArrayPtr->getId();
  const auto idsId = idsArrayPtr->getId();
  const auto normalsId = normalsArrayPtr->getId();
  const auto* vertexStorePtr = vertexArrayPtr->getDataStore();
  const auto* faceStorePtr = faceArrayPtr->getDataStore();
  const auto* idsStorePtr = idsArrayPtr->getDataStore();
  const auto* normalsStorePtr = normalsArrayPtr->getDataStore();
  scope.requireExpectedStore(*vertexArrayPtr);
  scope.requireExpectedStore(*faceArrayPtr);
  scope.requireExpectedStore(*idsArrayPtr);
  scope.requireExpectedStore(*normalsArrayPtr);

  VerifyTriangleWindingFilter filter;
  Arguments args;
  args.insertOrAssign(VerifyTriangleWindingFilter::k_LabelsPath_Key, std::make_any<DataPath>(idsPath));
  args.insertOrAssign(VerifyTriangleWindingFilter::k_RepairNormals_Key, std::make_any<bool>(repairNormals));
  args.insertOrAssign(VerifyTriangleWindingFilter::k_TriangleNormalsPath_Key, std::make_any<DataPath>(normalsPath));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  CheckDisabledNormalsArray<float32>(dataStructure, verticesPath, vertexId, vertexStorePtr, ShapeType{3}, {k_Vertices.data(), k_Vertices.size()});
  CheckDisabledNormalsArray<IGeometry::MeshIndexType>(dataStructure, facesPath, faceId, faceStorePtr, ShapeType{3}, {expectedFaces.data(), expectedFaces.size()});
  CheckDisabledNormalsArray<int32>(dataStructure, idsPath, idsId, idsStorePtr, ShapeType{idComponents}, {ids.data(), ids.size()});
  if(repairNormals)
  {
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float64ArrayType>(normalsPath));
    const auto& normals = dataStructure.getDataRefAs<Float64ArrayType>(normalsPath);
    REQUIRE(normals.getId() == normalsId);
    REQUIRE(normals.getDataStore() == normalsStorePtr);
    REQUIRE(normals.getTupleShape().copyDimensions() == ShapeType{4});
    REQUIRE(normals.getComponentShape() == ShapeType{3});
    // NOLINTNEXTLINE(modernize-use-std-numbers) The quotient can differ from std::numbers::inv_sqrt3 by one ulp.
    const float64 diagonal = 1.0 / std::sqrt(3.0);
    const std::array<float64, 12> outwardNormals = {0, 0, -1, 0, -1, 0, -1, 0, 0, diagonal, diagonal, diagonal};
    const float64 sign = idCase == 3 ? -1.0 : 1.0;
    for(usize index = 0; index < outwardNormals.size(); ++index)
    {
      if(index < 9)
      {
        CHECK(normals[index] == sign * outwardNormals[index]);
      }
      else
      {
        // Both paths normalize in float64; this tolerates only final rounding.
        CHECK(normals[index] == Approx(sign * outwardNormals[index]).margin(1.0e-14));
      }
    }
  }
  else
  {
    CheckDisabledNormalsArray<float64>(dataStructure, normalsPath, normalsId, normalsStorePtr, ShapeType{3}, {k_SentinelNormals.data(), k_SentinelNormals.size()});
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::VerifyTriangleWindingFilter: float32 volume accumulation order", "[SimplnxCore][VerifyTriangleWindingFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  const bool reordered = GENERATE(false, true);
  const usize blockCapacity = GENERATE(usize{1}, usize{3});
  CAPTURE(scenario, reordered, blockCapacity);
  unit_test::AlgorithmTestScope scope(scenario);

  const DataPath geometryPath({"VolumeOrderTriangles"});
  const DataPath facesPath = geometryPath.createChildPath("Faces");
  const DataPath verticesPath = geometryPath.createChildPath("Vertices");
  const DataPath faceDataPath = geometryPath.createChildPath("FaceData");
  const DataPath idsPath = faceDataPath.createChildPath("Ids");
  const DataPath normalsPath = faceDataPath.createChildPath("UnusedNormals");
  constexpr std::array<float32, 27> k_Vertices = {0, 0, 1, 6, 0, 1, 0, 16777216, 1, 16, 0, 1, 22, 0, 1, 16, 1, 1, 32, 0, 1, 38, 0, 1, 32, 16777216, 1};
  std::array<IGeometry::MeshIndexType, 9> inputFaces = {0, 2, 1, 3, 5, 4, 6, 7, 8};
  constexpr std::array<int32, 3> k_Ids = {1, 1, 1};
  if(reordered)
  {
    for(usize corner = 0; corner < 3; ++corner)
    {
      std::swap(inputFaces[3 + corner], inputFaces[6 + corner]);
    }
  }
  auto expectedFaces = inputFaces;
  // Disconnected triangles have no shared edges for the initial repair to change.
  // Original region contributions are {-2^24, -1, +2^24}: float32 left additions give zero.
  // In row order {first, third, second}, the sum is -1, so every face must reverse.
  // A double accumulator or regrouped additions incorrectly reverses the original order.
  if(reordered)
  {
    for(usize face = 0; face < 3; ++face)
    {
      std::swap(expectedFaces[face * 3], expectedFaces[face * 3 + 2]);
    }
  }

  DataStructure dataStructure;
  auto* geometryPtr = TriangleGeom::Create(dataStructure, geometryPath.getTargetName());
  REQUIRE(geometryPtr != nullptr);
  auto* faceDataPtr = AttributeMatrix::Create(dataStructure, faceDataPath.getTargetName(), TupleShapeType({3}), geometryPtr->getId());
  REQUIRE(faceDataPtr != nullptr);
  geometryPtr->setFaceAttributeMatrix(*faceDataPtr);
  auto vertexStore = std::make_shared<DataStore<float32>>(ShapeType{9}, ShapeType{3}, 0.0f);
  auto faceStore = std::make_shared<DataStore<IGeometry::MeshIndexType>>(ShapeType{3}, ShapeType{3}, IGeometry::MeshIndexType{0});
  auto idsStore = std::make_shared<DataStore<int32>>(ShapeType{3}, ShapeType{1}, int32{0});
  auto vertexWrite = vertexStore->copyFromBuffer(0, {k_Vertices.data(), k_Vertices.size()});
  auto faceWrite = faceStore->copyFromBuffer(0, {inputFaces.data(), inputFaces.size()});
  auto idsWrite = idsStore->copyFromBuffer(0, {k_Ids.data(), k_Ids.size()});
  SIMPLNX_RESULT_REQUIRE_VALID(vertexWrite);
  SIMPLNX_RESULT_REQUIRE_VALID(faceWrite);
  SIMPLNX_RESULT_REQUIRE_VALID(idsWrite);
  auto* vertexArrayPtr = Float32ArrayType::Create(dataStructure, verticesPath.getTargetName(), vertexStore, geometryPtr->getId());
  auto* faceArrayPtr = TriangleGeom::SharedFaceListType::Create(dataStructure, facesPath.getTargetName(), faceStore, geometryPtr->getId());
  auto* idsArrayPtr = Int32ArrayType::Create(dataStructure, idsPath.getTargetName(), idsStore, faceDataPtr->getId());
  REQUIRE(vertexArrayPtr != nullptr);
  REQUIRE(faceArrayPtr != nullptr);
  REQUIRE(idsArrayPtr != nullptr);
  geometryPtr->setVertices(*vertexArrayPtr);
  geometryPtr->setFaceList(*faceArrayPtr);
  scope.requireExpectedStore(*vertexArrayPtr);
  scope.requireExpectedStore(*faceArrayPtr);
  scope.requireExpectedStore(*idsArrayPtr);

  VerifyTriangleWindingFilter filter;
  Arguments args;
  args.insertOrAssign(VerifyTriangleWindingFilter::k_LabelsPath_Key, std::make_any<DataPath>(idsPath));
  args.insertOrAssign(VerifyTriangleWindingFilter::k_RepairNormals_Key, std::make_any<bool>(false));
  args.insertOrAssign(VerifyTriangleWindingFilter::k_TriangleNormalsPath_Key, std::make_any<DataPath>(normalsPath));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  auto& budget = CacheMemoryBudgetManager::Instance();
  const uint64 reservedBefore = budget.reservedWorkingMemoryBytes();
  {
    CacheMemoryBudgetManager::WorkingMemoryReservation occupied;
    const uint64 bytesPerTriangle = 3 * sizeof(IGeometry::MeshIndexType) + 3 * sizeof(usize) + 18 * sizeof(float32) + sizeof(int32);
    const uint64 targetGrant = blockCapacity * bytesPerTriangle;
    if(scenario == unit_test::AlgorithmTestScenario::OutOfCoreAlgorithmOnInMemoryStore)
    {
      REQUIRE(budget.maximumWorkingMemoryBytes() >= reservedBefore + targetGrant);
      const uint64 occupyBytes = budget.maximumWorkingMemoryBytes() - reservedBefore - targetGrant;
      occupied = budget.reserveWorkingMemory(occupyBytes);
      REQUIRE(occupied.sizeBytes() == occupyBytes);
    }
    uint64 observedGrant = 0;
    const IFilter::MessageHandler messageHandler{[&](const IFilter::Message& message) {
      if(message.message == "Scanning feature IDs")
      {
        observedGrant = budget.reservedWorkingMemoryBytes() - reservedBefore - occupied.sizeBytes();
      }
    }};
    auto executeResult = scope.executeFilter(filter, dataStructure, args, nullptr, messageHandler);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    if(scenario == unit_test::AlgorithmTestScenario::OutOfCoreAlgorithmOnInMemoryStore)
    {
      CHECK(observedGrant == targetGrant);
    }
    CHECK(budget.reservedWorkingMemoryBytes() == reservedBefore + occupied.sizeBytes());
  }
  CHECK(budget.reservedWorkingMemoryBytes() == reservedBefore);
  std::array<IGeometry::MeshIndexType, 9> actualFaces = {};
  auto faceRead = faceArrayPtr->getDataStoreRef().copyIntoBuffer(0, {actualFaces.data(), actualFaces.size()});
  SIMPLNX_RESULT_REQUIRE_VALID(faceRead);
  CHECK(actualFaces == expectedFaces);
  CHECK(dataStructure.getData(normalsPath) == nullptr);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

namespace
{
using MeshIndexType = IGeometry::MeshIndexType;
using SupportListType = TriangleGeom::ElementDynamicListType;
constexpr int32 k_InjectedFaceReadError = -56992;
constexpr int32 k_InjectedFaceWriteError = -56993;
const DataPath k_SupportGeometryPath({"SupportMesh"});
const DataPath k_SupportVerticesPath = k_SupportGeometryPath.createChildPath("Vertices");
const DataPath k_SupportFacesPath = k_SupportGeometryPath.createChildPath("Faces");
const DataPath k_SupportLabelsPath = k_SupportGeometryPath.createChildPath("FaceData").createChildPath("Labels");
const std::array<MeshIndexType, 12> k_InputFaces = {1, 2, 0, 3, 1, 0, 3, 2, 1, 3, 0, 2};
// These memberships follow the four input faces. They do not specify winding or list order.
const std::vector<std::vector<MeshIndexType>> k_ExpectedIncidence = {{0, 1, 3}, {0, 1, 2}, {0, 2, 3}, {1, 2, 3}};
const std::vector<std::vector<MeshIndexType>> k_ExpectedNeighbors = {{1, 2, 3}, {0, 2, 3}, {0, 1, 3}, {0, 1, 2}};

// Faults use resident stores and existing virtual methods. They make no disk-failure claim.
class FailingFaceStore : public DataStore<MeshIndexType>
{
public:
  using DataStore<MeshIndexType>::DataStore;
  ~FailingFaceStore() noexcept override = default;
  FailingFaceStore(const FailingFaceStore&) = delete;
  FailingFaceStore(FailingFaceStore&&) = delete;
  FailingFaceStore& operator=(const FailingFaceStore&) = delete;
  FailingFaceStore& operator=(FailingFaceStore&&) = delete;

  usize failing_read = 0;
  bool reject_write = false;
  mutable std::vector<std::pair<usize, usize>> reads;
  std::vector<std::pair<usize, usize>> writes;

  Result<> copyIntoBuffer(usize start, nonstd::span<MeshIndexType> buffer) const override
  {
    reads.emplace_back(start, buffer.size());
    return reads.size() == failing_read ? MakeErrorResult(k_InjectedFaceReadError, "Injected face read failure") : DataStore<MeshIndexType>::copyIntoBuffer(start, buffer);
  }

  Result<> copyFromBuffer(usize start, nonstd::span<const MeshIndexType> buffer) override
  {
    writes.emplace_back(start, buffer.size());
    return reject_write ? MakeErrorResult(k_InjectedFaceWriteError, "Injected face write failure") : DataStore<MeshIndexType>::copyFromBuffer(start, buffer);
  }
};

struct SupportSnapshot
{
  SupportSnapshot() = default;
  ~SupportSnapshot() noexcept = default;
  SupportSnapshot(const SupportSnapshot&) = default;
  SupportSnapshot(SupportSnapshot&&) noexcept = default;
  SupportSnapshot& operator=(const SupportSnapshot&) = default;
  SupportSnapshot& operator=(SupportSnapshot&&) noexcept = default;

  std::optional<DataObject::IdType> id;
  std::optional<DataObject::IdType> association;
  const SupportListType* object = nullptr;
  std::vector<DataPath> paths;
};

DataPath SupportPath(bool neighbors)
{
  return k_SupportGeometryPath.createChildPath(neighbors ? TriangleGeom::k_EltNeighbors : TriangleGeom::k_EltsContainingVert);
}

TriangleGeom& GetSupportGeometry(DataStructure& dataStructure)
{
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<TriangleGeom>(k_SupportGeometryPath));
  return dataStructure.getDataRefAs<TriangleGeom>(k_SupportGeometryPath);
}

SupportSnapshot SnapshotSupport(DataStructure& dataStructure, bool neighbors)
{
  const auto& triGeom = GetSupportGeometry(dataStructure);
  SupportSnapshot snapshot;
  snapshot.association = neighbors ? triGeom.getElementNeighborsId() : triGeom.getElementContainingVertId();
  snapshot.object = dataStructure.getDataAs<SupportListType>(SupportPath(neighbors));
  if(snapshot.object != nullptr)
  {
    snapshot.id = snapshot.object->getId();
    snapshot.paths = snapshot.object->getDataPaths();
  }
  return snapshot;
}

void RequireSupport(DataStructure& dataStructure, bool neighbors, const SupportSnapshot& expected)
{
  const auto actual = SnapshotSupport(dataStructure, neighbors);
  CHECK(actual.association == expected.association);
  REQUIRE(actual.id == expected.id);
  CHECK(actual.object == expected.object);
  CHECK(actual.paths == expected.paths);
  if(expected.id.has_value())
  {
    CHECK(dataStructure.getData(expected.id.value()) == expected.object);
  }
}

void RequireSupportMemberships(DataStructure& dataStructure, bool neighbors)
{
  const auto* supportPtr = dataStructure.getDataAs<SupportListType>(SupportPath(neighbors));
  REQUIRE(supportPtr != nullptr);
  const auto& expected = neighbors ? k_ExpectedNeighbors : k_ExpectedIncidence;
  REQUIRE(supportPtr->size() == expected.size());
  for(usize tupleIdx = 0; tupleIdx < expected.size(); ++tupleIdx)
  {
    std::vector<MeshIndexType> members;
    members.reserve(supportPtr->getNumberOfElements(tupleIdx));
    for(usize memberIdx = 0; memberIdx < supportPtr->getNumberOfElements(tupleIdx); ++memberIdx)
    {
      members.push_back(supportPtr->getElementListPointer(tupleIdx)[memberIdx]);
    }
    std::ranges::sort(members);
    CHECK(members == expected[tupleIdx]);
  }
}

template <typename T>
DataArray<T>& CreateMeshArray(DataStructure& dataStructure, const DataPath& path, usize tuples, usize components, DataObject::IdType parent)
{
  auto storePtr = data_store_utilities::CreateDataStore<T>(dataStructure, path, {tuples}, {components});
  REQUIRE(storePtr != nullptr);
  storePtr->fill(T{});
  auto* arrayPtr = DataArray<T>::Create(dataStructure, path.getTargetName(), std::move(storePtr), parent);
  REQUIRE(arrayPtr != nullptr);
  return *arrayPtr;
}

Arguments CreateSupportFixture(DataStructure& dataStructure, bool incidence, bool neighbors, usize labelComponents)
{
  auto* triGeomPtr = TriangleGeom::Create(dataStructure, k_SupportGeometryPath.getTargetName());
  REQUIRE(triGeomPtr != nullptr);
  auto* faceDataPtr = AttributeMatrix::Create(dataStructure, "FaceData", TupleShapeType({4}), triGeomPtr->getId());
  REQUIRE(faceDataPtr != nullptr);
  triGeomPtr->setFaceAttributeMatrix(*faceDataPtr);
  auto& verticesRef = CreateMeshArray<float32>(dataStructure, k_SupportVerticesPath, 4, 3, triGeomPtr->getId());
  const std::array<float32, 12> coordinates = {0, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0, 4};
  for(usize valueIdx = 0; valueIdx < coordinates.size(); ++valueIdx)
  {
    verticesRef[valueIdx] = coordinates[valueIdx];
  }
  auto& facesRef = CreateMeshArray<MeshIndexType>(dataStructure, k_SupportFacesPath, 4, 3, triGeomPtr->getId());
  for(usize valueIdx = 0; valueIdx < k_InputFaces.size(); ++valueIdx)
  {
    facesRef[valueIdx] = k_InputFaces[valueIdx];
  }
  triGeomPtr->setVertices(verticesRef);
  triGeomPtr->setFaceList(facesRef);
  auto& labelsRef = CreateMeshArray<int32>(dataStructure, k_SupportLabelsPath, 4, labelComponents, faceDataPtr->getId());
  for(usize tupleIdx = 0; tupleIdx < 4; ++tupleIdx)
  {
    labelsRef[tupleIdx * labelComponents] = 1;
  }
  if(neighbors)
  {
    const auto result = triGeomPtr->findElementNeighbors(false);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }
  else if(incidence)
  {
    const auto result = triGeomPtr->findElementsContainingVert(false);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }
  if(neighbors && !incidence)
  {
    const auto id = unit_test::RequireValue(triGeomPtr->getElementContainingVertId());
    REQUIRE(dataStructure.removeData(id));
    triGeomPtr->setElementContainingVertId(std::nullopt);
  }
  if(incidence)
  {
    RequireSupportMemberships(dataStructure, false);
  }
  if(neighbors)
  {
    RequireSupportMemberships(dataStructure, true);
  }
  Arguments args;
  args.insertOrAssign(VerifyTriangleWindingFilter::k_LabelsPath_Key, std::make_any<DataPath>(k_SupportLabelsPath));
  args.insertOrAssign(VerifyTriangleWindingFilter::k_RepairNormals_Key, std::make_any<bool>(false));
  return args;
}

void ApplyWindingActions(DataStructure& dataStructure, const Arguments& args)
{
  auto preflight = VerifyTriangleWindingFilter{}.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto applied = preflight.output_actions.value().applyAll(dataStructure, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
}

Result<> RunVerifyTriangleWinding(DataStructure& dataStructure)
{
  VerifyTriangleWindingInputValues inputs{.target_geometry_path = k_SupportGeometryPath, .labels_path = k_SupportLabelsPath, .repair_normals = false, .triangle_normals_path = {}};
  const std::atomic_bool cancelled = false;
  return VerifyTriangleWinding(dataStructure, {}, cancelled, &inputs)();
}

std::shared_ptr<FailingFaceStore> ArmFaceTransferFailure(DataStructure& dataStructure, usize failingRead, bool rejectWrite)
{
  auto storePtr = std::make_shared<FailingFaceStore>(ShapeType{4}, ShapeType{3}, 0);
  for(usize valueIdx = 0; valueIdx < k_InputFaces.size(); ++valueIdx)
  {
    (*storePtr)[valueIdx] = k_InputFaces[valueIdx];
  }
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<DataArray<MeshIndexType>>(k_SupportFacesPath));
  const auto replaced = dataStructure.getDataRefAs<DataArray<MeshIndexType>>(k_SupportFacesPath).setDataStore(storePtr);
  SIMPLNX_RESULT_REQUIRE_VALID(replaced);
  storePtr->reads.clear();
  storePtr->writes.clear();
  storePtr->failing_read = failingRead;
  storePtr->reject_write = rejectWrite;
  return storePtr;
}

void RequireError(const Result<>& result, int32 code, const std::string& message)
{
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == 1);
  CHECK(result.errors()[0].code == code);
  CHECK(result.errors()[0].message == message);
}

void RequireSameMesh(const DataStructure& actual, const DataStructure& baseline)
{
  REQUIRE_NOTHROW(actual.getDataRefAs<DataArray<MeshIndexType>>(k_SupportFacesPath));
  REQUIRE_NOTHROW(baseline.getDataRefAs<DataArray<MeshIndexType>>(k_SupportFacesPath));
  unit_test::CompareDataArrays<MeshIndexType>(actual.getDataRefAs<DataArray<MeshIndexType>>(k_SupportFacesPath), baseline.getDataRefAs<DataArray<MeshIndexType>>(k_SupportFacesPath));
  REQUIRE_NOTHROW(actual.getDataRefAs<Int32ArrayType>(k_SupportLabelsPath));
  REQUIRE_NOTHROW(baseline.getDataRefAs<Int32ArrayType>(k_SupportLabelsPath));
  unit_test::CompareDataArrays<int32>(actual.getDataRefAs<Int32ArrayType>(k_SupportLabelsPath), baseline.getDataRefAs<Int32ArrayType>(k_SupportLabelsPath));
  REQUIRE_NOTHROW(actual.getDataRefAs<Float32ArrayType>(k_SupportVerticesPath));
  REQUIRE_NOTHROW(baseline.getDataRefAs<Float32ArrayType>(k_SupportVerticesPath));
  unit_test::CompareDataArrays<float32>(actual.getDataRefAs<Float32ArrayType>(k_SupportVerticesPath), baseline.getDataRefAs<Float32ArrayType>(k_SupportVerticesPath));
}

void RequireDiskBackedMesh(const DataStructure& dataStructure)
{
  for(const auto& path : {k_SupportVerticesPath, k_SupportFacesPath, k_SupportLabelsPath})
  {
    CAPTURE(path);
    const auto* arrayPtr = dataStructure.getDataAs<IDataArray>(path);
    REQUIRE(arrayPtr != nullptr);
    REQUIRE(arrayPtr->getDataFormat() == "HDF5-OOC");
    REQUIRE(arrayPtr->getIDataStoreRef().getStoreType() == IDataStore::StoreType::OutOfCore);
  }
}

std::vector<std::vector<MeshIndexType>> ReadSupportLists(const DataStructure& dataStructure, bool neighbors)
{
  std::vector<std::vector<MeshIndexType>> lists;
  const auto* supportPtr = dataStructure.getDataAs<SupportListType>(SupportPath(neighbors));
  if(supportPtr == nullptr)
  {
    return lists;
  }
  for(usize tupleIdx = 0; tupleIdx < supportPtr->size(); ++tupleIdx)
  {
    const auto* membersPtr = supportPtr->getElementListPointer(tupleIdx);
    lists.emplace_back(membersPtr, membersPtr + supportPtr->getNumberOfElements(tupleIdx));
  }
  return lists;
}

// Saving omits connectivity from the file and leaves the caller's objects and their contents in place.
void CheckSupportSave(DataStructure& dataStructure, const DataStructure& baseline, const SupportSnapshot& incidence, const SupportSnapshot& neighbors, const std::string& label)
{
  const auto incidenceLists = ReadSupportLists(dataStructure, false);
  const auto neighborLists = ReadSupportLists(dataStructure, true);
  const fs::path filePath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / fmt::format("VerifyTriangleWindingSupportSave-{}.dream3d", label);
  const auto save = hdf5::DataStructureWriter::WriteFile(dataStructure, filePath);
  SIMPLNX_RESULT_REQUIRE_VALID(save);
  RequireSupport(dataStructure, false, incidence);
  RequireSupport(dataStructure, true, neighbors);
  CHECK(ReadSupportLists(dataStructure, false) == incidenceLists);
  CHECK(ReadSupportLists(dataStructure, true) == neighborLists);

  auto read = hdf5::DataStructureReader::ReadFile(filePath);
  SIMPLNX_RESULT_REQUIRE_VALID(read);
  RequireSameMesh(read.value(), baseline);
  RequireSupport(read.value(), false, {});
  RequireSupport(read.value(), true, {});
  unit_test::CheckArraysInheritTupleDims(read.value());
  std::error_code removeError;
  fs::remove(filePath, removeError);
}

void CheckSupportOwnership(bool incidence, bool neighbors, usize labelComponents, bool ooc)
{
  DataStructure baseline;
  const auto baselineArgs = CreateSupportFixture(baseline, false, false, labelComponents);
  const auto baselineResult = VerifyTriangleWindingFilter{}.execute(baseline, baselineArgs);
  SIMPLNX_RESULT_REQUIRE_VALID(baselineResult.result);
  RequireSupport(baseline, false, {});
  RequireSupport(baseline, true, {});

  DataStructure dataStructure;
  const auto args = CreateSupportFixture(dataStructure, incidence, neighbors, labelComponents);
  const auto incidenceBefore = SnapshotSupport(dataStructure, false);
  const auto neighborsBefore = SnapshotSupport(dataStructure, true);
  if(ooc)
  {
    RequireDiskBackedMesh(baseline);
    RequireDiskBackedMesh(dataStructure);
  }
  const auto result = VerifyTriangleWindingFilter{}.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  RequireSameMesh(dataStructure, baseline);
  RequireSupport(dataStructure, false, incidenceBefore);
  RequireSupport(dataStructure, true, neighborsBefore);
  if(incidence)
  {
    RequireSupportMemberships(dataStructure, false);
  }
  if(neighbors)
  {
    RequireSupportMemberships(dataStructure, true);
  }
  if(ooc)
  {
    RequireDiskBackedMesh(dataStructure);
  }
  CheckSupportSave(dataStructure, baseline, incidenceBefore, neighborsBefore, fmt::format("{}-{}-{}-{}", incidence, neighbors, labelComponents, ooc));
  unit_test::CheckArraysInheritTupleDims(dataStructure);
  unit_test::CheckArraysInheritTupleDims(baseline);
}

void CheckFailureCleanup(bool incidence, bool neighbors, usize failingRead, bool rejectWrite)
{
  DataStructure baseline;
  const auto baselineArgs = CreateSupportFixture(baseline, false, false, 2);
  ApplyWindingActions(baseline, baselineArgs);
  const auto baselineStorePtr = ArmFaceTransferFailure(baseline, failingRead, rejectWrite);
  const auto baselineResult = RunVerifyTriangleWinding(baseline);

  DataStructure dataStructure;
  const auto args = CreateSupportFixture(dataStructure, incidence, neighbors, 2);
  auto incidenceBefore = SnapshotSupport(dataStructure, false);
  auto neighborsBefore = SnapshotSupport(dataStructure, true);
  ApplyWindingActions(dataStructure, args);
  const auto storePtr = ArmFaceTransferFailure(dataStructure, failingRead, rejectWrite);
  const auto result = RunVerifyTriangleWinding(dataStructure);
  const bool producerFailure = failingRead > 0 && failingRead <= 3;
  const int32 transferCode = rejectWrite ? k_InjectedFaceWriteError : k_InjectedFaceReadError;
  const char* transferMessagePtr = rejectWrite ? "Injected face write failure" : "Injected face read failure";
  const int32 code = producerFailure ? -56321 : transferCode;
  const std::string message = producerFailure ? "Unable to generate the connectivity list for SupportMesh geometry." : transferMessagePtr;
  RequireError(result, code, message);
  RequireError(baselineResult, code, message);
  // Recalculation invalidates both IDs on incidence failure, and only the neighbor ID on neighbor failure.
  if(producerFailure)
  {
    neighborsBefore.association.reset();
    if(failingRead <= 2)
    {
      incidenceBefore.association.reset();
    }
  }
  RequireSupport(dataStructure, false, incidenceBefore);
  RequireSupport(dataStructure, true, neighborsBefore);
  if(incidence && (!producerFailure || failingRead == 3))
  {
    RequireSupportMemberships(dataStructure, false);
  }
  if(neighbors && !producerFailure)
  {
    RequireSupportMemberships(dataStructure, true);
  }
  const std::vector<std::pair<usize, usize>> expectedReads(rejectWrite ? 4 : failingRead, {0, 12});
  const std::vector<std::pair<usize, usize>> expectedWrites = rejectWrite ? std::vector<std::pair<usize, usize>>{{0, 12}} : std::vector<std::pair<usize, usize>>{};
  CHECK(storePtr->reads == expectedReads);
  CHECK(storePtr->writes == expectedWrites);
  CHECK(baselineStorePtr->reads == expectedReads);
  CHECK(baselineStorePtr->writes == expectedWrites);
  RequireSameMesh(dataStructure, baseline);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
  unit_test::CheckArraysInheritTupleDims(baseline);
}
} // namespace

TEST_CASE("SimplnxCore::VerifyTriangleWindingFilter: Supplied support ownership", "[SimplnxCore][VerifyTriangleWindingFilter]")
{
  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 1);
  const bool incidence = GENERATE(false, true);
  const bool neighbors = GENERATE(false, true);
  const usize labelComponents = GENERATE(1, 2);
  CAPTURE(incidence, neighbors, labelComponents);
  CheckSupportOwnership(incidence, neighbors, labelComponents, false);
}

TEST_CASE("SimplnxCore::VerifyTriangleWindingFilter: labels require one or two components", "[SimplnxCore][VerifyTriangleWindingFilter]")
{
  DataStructure dataStructure;
  auto args = CreateSupportFixture(dataStructure, false, false, 2);
  const auto componentShape = GENERATE(ShapeType{1}, ShapeType{2}, ShapeType{3}, (ShapeType{1, 1}), (ShapeType{1, 2}), (ShapeType{2, 1}), (ShapeType{1, 3}));
  CAPTURE(componentShape);

  const auto faceDataPath = k_SupportLabelsPath.getParent();
  const auto labelsPath = faceDataPath.createChildPath("Selected Labels");
  const auto& faceData = dataStructure.getDataRefAs<AttributeMatrix>(faceDataPath);
  auto store = std::make_unique<DataStore<int32>>(ShapeType{4}, componentShape, 1);
  REQUIRE(Int32ArrayType::Create(dataStructure, labelsPath.getTargetName(), std::move(store), faceData.getId()) != nullptr);
  args.insertOrAssign(VerifyTriangleWindingFilter::k_LabelsPath_Key, labelsPath);

  const auto result = VerifyTriangleWindingFilter{}.preflight(dataStructure, args);
  // Any shape with one or two components describes Region Ids or Face Labels.
  if(ComponentCount(componentShape) <= 2)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    REQUIRE(result.output_actions.invalid());
    REQUIRE(result.output_actions.errors().size() == 1);
    const auto& error = result.output_actions.errors().front();
    CHECK(error.code == filter_parameter::constants::k_ValidateTupleShapeValue);
    CHECK(error.message.find(labelsPath.toString()) != std::string::npos);
  }
}

TEST_CASE("SimplnxCore::VerifyTriangleWindingFilter: normals repair rejects arrays that are not DataArrays", "[SimplnxCore][VerifyTriangleWindingFilter]")
{
  // Replacing a StringArray or NeighborList at the normals path is not supported. Issue #2059 tracks how
  // the normals output is selected.
  DataStructure dataStructure;
  auto args = CreateSupportFixture(dataStructure, false, false, 2);
  const auto faceDataPath = k_SupportLabelsPath.getParent();
  const auto normalsPath = faceDataPath.createChildPath("Normals");
  const auto faceDataId = dataStructure.getDataRefAs<AttributeMatrix>(faceDataPath).getId();
  const bool useStringArray = GENERATE(false, true);
  CAPTURE(useStringArray);
  if(useStringArray)
  {
    REQUIRE(StringArray::CreateWithValues(dataStructure, normalsPath.getTargetName(), {4}, {"a", "b", "c", "d"}, faceDataId) != nullptr);
  }
  else
  {
    REQUIRE(NeighborList<float64>::Create(dataStructure, normalsPath.getTargetName(), {4}, faceDataId) != nullptr);
  }
  args.insertOrAssign(VerifyTriangleWindingFilter::k_RepairNormals_Key, std::make_any<bool>(true));
  args.insertOrAssign(VerifyTriangleWindingFilter::k_TriangleNormalsPath_Key, std::make_any<DataPath>(normalsPath));

  const auto result = VerifyTriangleWindingFilter{}.preflight(dataStructure, args);
  REQUIRE(result.output_actions.invalid());
  REQUIRE(result.output_actions.errors().size() == 1);
  const auto& error = result.output_actions.errors().front();
  CHECK(error.code == filter_parameter::constants::k_ValidateArrayTypeError);
  CHECK(error.message.find(normalsPath.toString()) != std::string::npos);
}

TEST_CASE("SimplnxCore::VerifyTriangleWindingFilter: normals repair replaces normals with the wrong tuple count", "[SimplnxCore][VerifyTriangleWindingFilter]")
{
  DataStructure dataStructure;
  auto args = CreateSupportFixture(dataStructure, false, false, 2);
  const auto faceDataPath = k_SupportLabelsPath.getParent();
  const auto normalsPath = faceDataPath.createChildPath("Normals");
  // A float64 array with three components but two tuples instead of four. It lives outside the face Attribute Matrix
  // so that the matrix's tuple count does not prevent the wrong size.
  const auto groupId = dataStructure.getDataRefAs<TriangleGeom>(k_SupportGeometryPath).getId();
  const auto wrongNormalsPath = k_SupportGeometryPath.createChildPath("Normals");
  REQUIRE(Float64ArrayType::CreateWithStore<DataStore<float64>>(dataStructure, wrongNormalsPath.getTargetName(), {2}, {3}, groupId) != nullptr);
  const bool wrongTupleCount = GENERATE(false, true);
  CAPTURE(wrongTupleCount);
  const DataPath selectedNormalsPath = wrongTupleCount ? wrongNormalsPath : normalsPath;
  if(!wrongTupleCount)
  {
    // An equivalent component shape is kept and overwritten in place.
    REQUIRE(Float64ArrayType::CreateWithStore<DataStore<float64>>(dataStructure, normalsPath.getTargetName(), {4}, {1, 3}, dataStructure.getDataRefAs<AttributeMatrix>(faceDataPath).getId()) !=
            nullptr);
  }
  args.insertOrAssign(VerifyTriangleWindingFilter::k_RepairNormals_Key, std::make_any<bool>(true));
  args.insertOrAssign(VerifyTriangleWindingFilter::k_TriangleNormalsPath_Key, std::make_any<DataPath>(selectedNormalsPath));

  const VerifyTriangleWindingFilter filter;
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto& normals = dataStructure.getDataRefAs<Float64ArrayType>(selectedNormalsPath);
  REQUIRE(RequireTupleCount(normals.getNumberOfTuples()) == 4);
  REQUIRE(ComponentCount(normals.getComponentShape()) == 3);
  const auto& geometry = dataStructure.getDataRefAs<TriangleGeom>(k_SupportGeometryPath);
  const auto& faces = geometry.getFacesRef();
  const auto& vertices = geometry.getVerticesRef();
  // Independent oracle: each stored normal is the unit cross product of its corrected face, and all faces point to the
  // same side of the closed surface, so the winding is consistent.
  std::array<float64, 3> centroid = {0.0, 0.0, 0.0};
  for(usize vertexIdx = 0; vertexIdx < 4; ++vertexIdx)
  {
    for(usize axis = 0; axis < 3; ++axis)
    {
      centroid[axis] += static_cast<float64>(vertices[vertexIdx * 3 + axis]) / 4.0;
    }
  }
  std::vector<float64> sides;
  for(usize faceIdx = 0; faceIdx < 4; ++faceIdx)
  {
    CAPTURE(faceIdx);
    std::array<std::array<float64, 3>, 3> corners{};
    for(usize corner = 0; corner < 3; ++corner)
    {
      const auto vertexIdx = static_cast<usize>(faces[faceIdx * 3 + corner]);
      for(usize axis = 0; axis < 3; ++axis)
      {
        corners[corner][axis] = static_cast<float64>(vertices[vertexIdx * 3 + axis]);
      }
    }
    const std::array<float64, 3> edgeA = {corners[1][0] - corners[0][0], corners[1][1] - corners[0][1], corners[1][2] - corners[0][2]};
    const std::array<float64, 3> edgeB = {corners[2][0] - corners[0][0], corners[2][1] - corners[0][1], corners[2][2] - corners[0][2]};
    std::array<float64, 3> expected = {edgeA[1] * edgeB[2] - edgeA[2] * edgeB[1], edgeA[2] * edgeB[0] - edgeA[0] * edgeB[2], edgeA[0] * edgeB[1] - edgeA[1] * edgeB[0]};
    const float64 length = std::sqrt(expected[0] * expected[0] + expected[1] * expected[1] + expected[2] * expected[2]);
    REQUIRE(length > 0.0);
    float64 outward = 0.0;
    for(usize axis = 0; axis < 3; ++axis)
    {
      expected[axis] /= length;
      outward += expected[axis] * ((corners[0][axis] + corners[1][axis] + corners[2][axis]) / 3.0 - centroid[axis]);
      CHECK(normals[faceIdx * 3 + axis] == Approx(expected[axis]).margin(1.0e-12));
    }
    REQUIRE(outward != 0.0);
    sides.push_back(outward);
  }
  CHECK((std::ranges::all_of(sides, [](float64 side) { return side > 0.0; }) || std::ranges::all_of(sides, [](float64 side) { return side < 0.0; })));
}

TEST_CASE("SimplnxCore::VerifyTriangleWindingFilter: Producer failure cleanup", "[SimplnxCore][VerifyTriangleWindingFilter]")
{
  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 1);
  const bool incidence = GENERATE(false, true);
  const bool neighbors = GENERATE(false, true);
  const usize failingRead = GENERATE(1, 2, 3);
  CAPTURE(incidence, neighbors, failingRead);
  CheckFailureCleanup(incidence, neighbors, failingRead, false);
}

TEST_CASE("SimplnxCore::VerifyTriangleWindingFilter: Repair failure cleanup", "[SimplnxCore][VerifyTriangleWindingFilter]")
{
  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 1);
  const bool incidence = GENERATE(false, true);
  const bool neighbors = GENERATE(false, true);
  const bool rejectWrite = GENERATE(false, true);
  CAPTURE(incidence, neighbors, rejectWrite);
  CheckFailureCleanup(incidence, neighbors, rejectWrite ? 0 : 4, rejectWrite);
}

TEST_CASE("SimplnxCore::VerifyTriangleWindingFilter: Real store support ownership", "[SimplnxCore][VerifyTriangleWindingFilter][.OocStoreContract]")
{
  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  REQUIRE(Application::GetOrCreateInstance()->getIOManager("HDF5-OOC") != nullptr);
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceOutOfCore, 1);
  const bool incidence = GENERATE(false, true);
  const bool neighbors = GENERATE(false, true);
  const usize labelComponents = GENERATE(1, 2);
  CAPTURE(incidence, neighbors, labelComponents);
  CheckSupportOwnership(incidence, neighbors, labelComponents, true);
  std::cout << fmt::format("VerifyTriangleWinding support ownership complete incidence={} neighbors={} components={} vertices=HDF5-OOC faces=HDF5-OOC labels=HDF5-OOC\n", incidence, neighbors,
                           labelComponents);
}

TEST_CASE("SimplnxCore::VerifyTriangleWindingFilter: Unassociated named child", "[SimplnxCore][VerifyTriangleWindingFilter]")
{
  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 1);
  const bool neighbors = GENERATE(false, true);
  CAPTURE(neighbors);
  DataStructure dataStructure;
  const auto args = CreateSupportFixture(dataStructure, false, false, 2);
  auto* supportPtr = SupportListType::Create(dataStructure, SupportPath(neighbors).getTargetName(), GetSupportGeometry(dataStructure).getId());
  REQUIRE(supportPtr != nullptr);
  supportPtr->allocateLists(std::vector<uint16>{2});
  std::array<MeshIndexType, 2> marker = {42, 7};
  REQUIRE(supportPtr->setElementList(0, 2, marker.data()));
  const auto incidenceBefore = SnapshotSupport(dataStructure, false);
  const auto neighborsBefore = SnapshotSupport(dataStructure, true);
  ApplyWindingActions(dataStructure, args);
  const auto result = RunVerifyTriangleWinding(dataStructure);
  RequireError(result, -56321, "Unable to generate the connectivity list for SupportMesh geometry.");
  RequireSupport(dataStructure, false, incidenceBefore);
  RequireSupport(dataStructure, true, neighborsBefore);
  REQUIRE(supportPtr->size() == 1);
  REQUIRE(supportPtr->getNumberOfElements(0) == marker.size());
  for(usize memberIdx = 0; memberIdx < marker.size(); ++memberIdx)
  {
    CHECK(supportPtr->getElementListPointer(0)[memberIdx] == marker[memberIdx]);
  }

  DataStructure baseline;
  const auto baselineArgs = CreateSupportFixture(baseline, false, false, 2);
  ApplyWindingActions(baseline, baselineArgs);
  const auto storePtr = ArmFaceTransferFailure(baseline, neighbors ? 3 : 1, false);
  const auto baselineResult = RunVerifyTriangleWinding(baseline);
  RequireError(baselineResult, -56321, "Unable to generate the connectivity list for SupportMesh geometry.");
  const std::vector<std::pair<usize, usize>> expectedReads(neighbors ? 3 : 1, {0, 12});
  CHECK(storePtr->reads == expectedReads);
  RequireSameMesh(dataStructure, baseline);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
  unit_test::CheckArraysInheritTupleDims(baseline);
}

TEST_CASE("SimplnxCore::VerifyTriangleWindingFilter: Cancel after sorting", "[SimplnxCore][VerifyTriangleWindingFilter][L19]")
{
  DataStructure dataStructure;
  auto* geomPtr = TriangleGeom::Create(dataStructure, "Mesh");
  REQUIRE(geomPtr != nullptr);
  auto* verticesPtr = unit_test::CreateTestDataArray<float32>(dataStructure, "Vertices", {3}, {3}, geomPtr->getId());
  verticesPtr->fill(0);
  geomPtr->setVertices(*verticesPtr);
  auto* facesPtr = unit_test::CreateTestDataArray<IGeometry::MeshIndexType>(dataStructure, "Faces", {1}, {3}, geomPtr->getId());
  (*facesPtr)[0] = 0;
  (*facesPtr)[1] = 1;
  (*facesPtr)[2] = 2;
  geomPtr->setFaceList(*facesPtr);
  VerifyTriangleWindingInputValues inputs;
  inputs.target_geometry_path = DataPath({"Mesh"});
  inputs.repair_normals = false;
  const std::atomic_bool cancel = true;
  const IFilter::MessageHandler handler;
  // No labels are needed: cancellation must return before duplicate validation or winding work.
  auto result = VerifyTriangleWinding(dataStructure, handler, cancel, &inputs)();
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  CHECK_FALSE(geomPtr->getElementNeighborsId().has_value());
  CHECK((*facesPtr)[0] == 0);
  CHECK((*facesPtr)[1] == 1);
  CHECK((*facesPtr)[2] == 2);
}

TEST_CASE("SimplnxCore::VerifyTriangleWindingFilter: defer normals replacement until the face count resolves", "[SimplnxCore][VerifyTriangleWindingFilter]")
{
  DataStructure data;
  auto args = CreateSupportFixture(data, false, false, 2);
  auto* meshPtr = data.getDataAs<TriangleGeom>(k_SupportGeometryPath);
  REQUIRE(meshPtr != nullptr);
  const auto pending = k_SupportGeometryPath.createChildPath("Pending Faces");
  const auto created = CreateArrayAction(DataType::uint64, TupleShapeType::ExecutionDependent(), {3}, pending).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  meshPtr->setFaceListId(data.getId(pending));
  const bool inMatrix = GENERATE(true, false);
  const auto normals = (inMatrix ? k_SupportLabelsPath.getParent() : k_SupportGeometryPath).createChildPath("Normals");
  const auto rows = inMatrix ? TupleShapeType({4}) : TupleShapeType({2});
  const auto made = CreateArrayAction(DataType::float64, rows, {3}, normals).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(made);
  const auto original = data.getId(normals);
  args.insertOrAssign(VerifyTriangleWindingFilter::k_RepairNormals_Key, true);
  args.insertOrAssign(VerifyTriangleWindingFilter::k_TriangleNormalsPath_Key, normals);
  const VerifyTriangleWindingFilter filter;
  const auto preview = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
  CHECK(preview.output_actions.value().actions.empty());
  CHECK(preview.output_actions.value().deferred_actions.empty());
  DataStructure snapshot = data;
  const auto applied = preview.output_actions.value().applyAll(snapshot, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto* previewPtr = snapshot.getDataAs<Float64ArrayType>(normals);
  REQUIRE(previewPtr != nullptr);
  CHECK(previewPtr->getNumberOfTuples().has_value() == inMatrix);
  const auto blocked = filter.execute(data, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(blocked.result);
  REQUIRE(blocked.result.errors().size() == 1);
  CHECK(blocked.result.errors().front().code == TupleShapeType::k_UnresolvedCount);
  CHECK(data.getId(normals) == original);
  meshPtr->setFaceListId(data.getId(k_SupportFacesPath));
  const auto executed = filter.execute(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executed.result);
  const auto* resultPtr = data.getDataAs<Float64ArrayType>(normals);
  REQUIRE(resultPtr != nullptr);
  CHECK(RequireTupleCount(resultPtr->getNumberOfTuples()) == 4);
  CHECK((data.getId(normals) == original) == inMatrix);
}

TEST_CASE("SimplnxCore::VerifyTriangleWindingFilter: validate the mesh and face labels before repair", "[SimplnxCore][VerifyTriangleWindingFilter]")
{
  DataStructure data;
  auto args = CreateSupportFixture(data, false, false, 1);
  auto* meshPtr = data.getDataAs<TriangleGeom>(k_SupportGeometryPath);
  REQUIRE(meshPtr != nullptr);
  int32 expected = -25744;
  SECTION("Missing vertices")
  {
    meshPtr->setVertexListId({});
    expected = -4510;
  }
  SECTION("Missing faces")
  {
    meshPtr->setFaceListId({});
    expected = -4512;
  }
  SECTION("Known zero labels with a known face matrix")
  {
    const auto labels = k_SupportGeometryPath.createChildPath("Empty Labels");
    const auto created = CreateArrayAction(DataType::int32, TupleShapeType({0}), {1}, labels).apply(data, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(created);
    args.insertOrAssign(VerifyTriangleWindingFilter::k_LabelsPath_Key, labels);
    const auto pending = k_SupportGeometryPath.createChildPath("Pending Faces");
    const auto made = CreateArrayAction(DataType::uint64, TupleShapeType::ExecutionDependent(), {3}, pending).apply(data, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(made);
    meshPtr->setFaceListId(data.getId(pending));
  }
  const auto result = VerifyTriangleWindingFilter{}.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  CHECK(result.output_actions.errors().front().code == expected);
}

TEST_CASE("SimplnxCore::VerifyTriangleWindingFilter: unresolved inputs leave winding and normals untouched", "[SimplnxCore][VerifyTriangleWindingFilter]")
{
  DataStructure data;
  auto args = CreateSupportFixture(data, false, false, 1);
  const auto normals = k_SupportGeometryPath.createChildPath("Normals");
  const auto pendingLabels = k_SupportGeometryPath.createChildPath("Pending Labels");
  const bool labels = GENERATE(true, false);
  const auto pending = TupleShapeType::ExecutionDependent();
  const auto made = CreateArrayAction(DataType::float64, labels ? TupleShapeType({2}) : pending, {3}, normals).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(made);
  if(labels)
  {
    const auto created = CreateArrayAction(DataType::int32, pending, {1}, pendingLabels).apply(data, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(created);
    args.insertOrAssign(VerifyTriangleWindingFilter::k_LabelsPath_Key, pendingLabels);
  }
  const auto original = data.getId(normals);
  args.insertOrAssign(VerifyTriangleWindingFilter::k_RepairNormals_Key, true);
  args.insertOrAssign(VerifyTriangleWindingFilter::k_TriangleNormalsPath_Key, normals);
  const VerifyTriangleWindingFilter filter;
  const auto preview = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
  const auto blocked = filter.execute(data, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(blocked.result);
  REQUIRE(blocked.result.errors().size() == 1);
  CHECK(blocked.result.errors().front().code == TupleShapeType::k_UnresolvedCount);
  CHECK(data.getId(normals) == original);
  const auto* facesPtr = data.getDataAs<DataArray<MeshIndexType>>(k_SupportFacesPath);
  REQUIRE(facesPtr != nullptr);
  for(usize i = 0; i < k_InputFaces.size(); ++i)
  {
    CHECK((*facesPtr)[i] == k_InputFaces[i]);
  }
  if(!labels)
  {
    args.insertOrAssign(VerifyTriangleWindingFilter::k_RepairNormals_Key, false);
    const auto disabled = filter.execute(data, args);
    SIMPLNX_RESULT_REQUIRE_VALID(disabled.result);
  }
}

TEST_CASE("SimplnxCore::VerifyTriangleWindingFilter: a normals matrix cannot be resized by replacing a child", "[SimplnxCore][VerifyTriangleWindingFilter]")
{
  DataStructure data;
  auto args = CreateSupportFixture(data, false, false, 1);
  auto* matrixPtr = AttributeMatrix::Create(data, "Other", TupleShapeType({2}));
  REQUIRE(matrixPtr != nullptr);
  const DataPath normals({"Other", "Normals"});
  const auto made = CreateArrayAction(DataType::float64, TupleShapeType({2}), {3}, normals).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(made);
  args.insertOrAssign(VerifyTriangleWindingFilter::k_RepairNormals_Key, true);
  args.insertOrAssign(VerifyTriangleWindingFilter::k_TriangleNormalsPath_Key, normals);
  const auto preview = VerifyTriangleWindingFilter{}.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preview.output_actions);
  REQUIRE(preview.output_actions.errors().size() == 1);
  CHECK(preview.output_actions.errors().front().code == -25745);
}
