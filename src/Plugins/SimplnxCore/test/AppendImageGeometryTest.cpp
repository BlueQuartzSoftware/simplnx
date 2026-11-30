#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include <algorithm>
#include <catch2/catch.hpp>

#include "simplnx/Core/Application.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"
#include <simplnx/Utilities/DataArrayUtilities.hpp>

#include "SimplnxCore/Filters/AppendImageGeometryFilter.hpp"
#include "SimplnxCore/Filters/CreateDataArrayFilter.hpp"
#include "SimplnxCore/Filters/CropImageGeometryFilter.hpp"
#include "SimplnxCore/Filters/DeleteDataFilter.hpp"
#include "SimplnxCore/Filters/RenameDataObjectFilter.hpp"

#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;
using namespace nx::core;
using namespace nx::core::constants;
using namespace nx::core::unit_test;

namespace
{
const DataPath k_CroppedBottomZPath({"CroppedBottomZ"});
const DataPath k_CroppedMiddleZPath({"CroppedMiddleZ"});
const DataPath k_CroppedTopZPath({"CroppedTopZ"});
const DataPath k_CroppedBottomXPath({"CroppedBottomX"});
const DataPath k_CroppedMiddleXPath({"CroppedMiddleX"});
const DataPath k_CroppedTopXPath({"CroppedTopX"});
const DataPath k_CroppedBottomYPath({"CroppedBottomY"});
const DataPath k_CroppedMiddleYPath({"CroppedMiddleY"});
const DataPath k_CroppedTopYPath({"CroppedTopY"});
const DataPath k_AppendedGeometryPath({"AppendedGeometry"});
const DataPath k_SmallerDataContainerPath({"SmallerDataContainer"});
const DataPath k_MirroredXExemplarDCPath({"MirroredXDataContainer"});
const DataPath k_MirroredYExemplarDCPath({"MirroredYDataContainer"});
const DataPath k_MirroredZExemplarDCPath({"MirroredZDataContainer"});
const DataPath k_InvalidTestGeometryPath1({"Image2dDataContainer"});
const DataPath k_InvalidTestGeometryPath2({"Resampled_2D_ImageGeom"});
const DataPath k_InvalidTestGeometryPath3({"Resampled_3D_ImageGeom"});
const DataPath k_XInconsistentArraysExemplarDCPath({"XInconsistentArrays"});
const DataPath k_YInconsistentArraysExemplarDCPath({"YInconsistentArrays"});
const DataPath k_ZInconsistentArraysExemplarDCPath({"ZInconsistentArrays"});
const DataPath k_MirroredXInconsistentArraysExemplarDCPath({"MirroredXInconsistentArrays"});
const DataPath k_MirroredYInconsistentArraysExemplarDCPath({"MirroredYInconsistentArrays"});
const DataPath k_MirroredZInconsistentArraysExemplarDCPath({"MirroredZInconsistentArrays"});
const DataPath k_SmallIN100Path({k_SmallIN100});

void CropGeometry(DataStructure& dataStructure, const DataPath& selectedPath, const DataPath& createdPath, const std::vector<uint64>& minVoxel, const std::vector<uint64>& maxVoxel)
{
  CropImageGeometryFilter filter;
  Arguments args;

  args.insert(CropImageGeometryFilter::k_MinVoxel_Key, std::make_any<std::vector<uint64>>(minVoxel));
  args.insert(CropImageGeometryFilter::k_MaxVoxel_Key, std::make_any<std::vector<uint64>>(maxVoxel));
  args.insert(CropImageGeometryFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(selectedPath));
  args.insert(CropImageGeometryFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(createdPath));
  args.insert(CropImageGeometryFilter::k_RenumberFeatures_Key, std::make_any<bool>(false));
  args.insert(CropImageGeometryFilter::k_ClearFeatureAttributeMatrix_Key, std::make_any<bool>(false));
  args.insert(CropImageGeometryFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath{}));
  args.insert(CropImageGeometryFilter::k_RemoveOriginalGeometry_Key, std::make_any<bool>(false));
  args.insert(CropImageGeometryFilter::k_UsePhysicalBounds_Key, std::make_any<bool>(false));

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
}

void AddArray(DataStructure& dataStructure, const DataPath& dataArrayPath, NumericType numericType, uint64 compCount, const std::string& initValue)
{
  CreateDataArrayFilter filter;
  Arguments args;

  args.insert(CreateDataArrayFilter::k_NumericType_Key, std::make_any<NumericType>(numericType));
  args.insert(CreateDataArrayFilter::k_NumComps_Key, std::make_any<uint64>(compCount));
  args.insert(CreateDataArrayFilter::k_AdvancedOptions_Key, std::make_any<bool>(false));
  args.insert(CreateDataArrayFilter::k_DataPath_Key, std::make_any<DataPath>(dataArrayPath));
  args.insert(CreateDataArrayFilter::k_InitializationValue_Key, std::make_any<std::string>(initValue));

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
}

void RemoveArray(DataStructure& dataStructure, const DataPath& dataArrayPath)
{
  DeleteDataFilter filter;
  Arguments args;

  args.insert(DeleteDataFilter::k_DataPath_Key, std::make_any<std::vector<DataPath>>({dataArrayPath}));

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
}

void CreateNeighborListsAndStringArrays(DataStructure& dataStructure, const std::vector<uint64>& minBottomVoxel, const std::vector<uint64>& maxBottomVoxel, const std::vector<uint64>& minMiddleVoxel,
                                        const std::vector<uint64>& maxMiddleVoxel, const std::vector<uint64>& minTopVoxel, const std::vector<uint64>& maxTopVoxel, const DataPath& bottomPath,
                                        const DataPath& middlePath, const DataPath& topPath)
{
  // Create a neighbor list and string array for the original input geometry and manually divide them up to the two cropped halves since CropImageGeometryFilter only supports IDataArrays
  const auto& cellDataAM = dataStructure.getDataRefAs<AttributeMatrix>(k_SmallerDataContainerPath.createChildPath(k_CellData));
  const usize numTuples = cellDataAM.getNumberOfTuples();

  std::vector<std::string> stringArrayValues(numTuples);
  auto* neighborListPtr = NeighborList<float32>::Create(dataStructure, "NeighborList", cellDataAM.getShape(), cellDataAM.getId());
  for(usize i = 0; i < numTuples; ++i)
  {
    const float32 factor = static_cast<float32>(i) * 0.001;
    std::vector<float32> list = {factor * 117, factor * 875, factor * 1035, factor * 3905, factor * 4214};
    neighborListPtr->setList(i, std::make_shared<std::vector<float32>>(list));
    stringArrayValues[i] = "String_" + string_utilities::Number(factor);
  }

  const auto* stringArrayPtr = StringArray::CreateWithValues(dataStructure, "StringArray", cellDataAM.getShape(), stringArrayValues, cellDataAM.getId());

  const auto& croppedTopAM = dataStructure.getDataRefAs<AttributeMatrix>(topPath.createChildPath(k_CellData));
  const auto& croppedMiddleAM = dataStructure.getDataRefAs<AttributeMatrix>(middlePath.createChildPath(k_CellData));
  const auto& croppedBottomAM = dataStructure.getDataRefAs<AttributeMatrix>(bottomPath.createChildPath(k_CellData));
  const auto numTuplesTop = croppedTopAM.getNumberOfTuples();
  const auto numTuplesMiddle = croppedMiddleAM.getNumberOfTuples();
  const auto numTuplesBottom = croppedBottomAM.getNumberOfTuples();
  REQUIRE(numTuplesTop + numTuplesMiddle + numTuplesBottom == numTuples);

  usize xCount = maxTopVoxel[0] - minBottomVoxel[0] + 1;
  usize yCount = maxTopVoxel[1] - minBottomVoxel[1] + 1;

  auto* neighborListBottomPtr = NeighborList<float32>::Create(dataStructure, "NeighborList", croppedBottomAM.getShape(), croppedBottomAM.getId());
  std::vector<std::string> stringValuesBottom(numTuplesBottom);
  usize i = 0;
  for(usize z = minBottomVoxel[2]; z <= maxBottomVoxel[2]; ++z)
  {
    for(usize y = minBottomVoxel[1]; y <= maxBottomVoxel[1]; ++y)
    {
      for(usize x = minBottomVoxel[0]; x <= maxBottomVoxel[0]; ++x)
      {
        usize srcIdx = (z * yCount + y) * xCount + x;
        std::vector<float32> list = neighborListPtr->copyOfList(srcIdx);
        neighborListBottomPtr->setList(i, std::make_shared<std::vector<float32>>(list));
        std::string strVal = stringArrayPtr->at(srcIdx);
        stringValuesBottom[i] = strVal;
        i++;
      }
    }
  }
  StringArray::CreateWithValues(dataStructure, "StringArray", croppedBottomAM.getShape(), stringValuesBottom, croppedBottomAM.getId());

  auto* neighborListMiddlePtr = NeighborList<float32>::Create(dataStructure, "NeighborList", croppedMiddleAM.getShape(), croppedMiddleAM.getId());
  std::vector<std::string> stringValuesMiddle(numTuplesMiddle);
  i = 0;
  for(usize z = minMiddleVoxel[2]; z <= maxMiddleVoxel[2]; ++z)
  {
    for(usize y = minMiddleVoxel[1]; y <= maxMiddleVoxel[1]; ++y)
    {
      for(usize x = minMiddleVoxel[0]; x <= maxMiddleVoxel[0]; ++x)
      {
        usize srcIdx = (z * yCount + y) * xCount + x;
        std::vector<float32> list = neighborListPtr->copyOfList(srcIdx);
        neighborListMiddlePtr->setList(i, std::make_shared<std::vector<float32>>(list));
        std::string strVal = stringArrayPtr->at(srcIdx);
        stringValuesMiddle[i] = strVal;
        i++;
      }
    }
  }
  StringArray::CreateWithValues(dataStructure, "StringArray", croppedMiddleAM.getShape(), stringValuesMiddle, croppedMiddleAM.getId());

  auto* neighborListTopPtr = NeighborList<float32>::Create(dataStructure, "NeighborList", croppedTopAM.getShape(), croppedTopAM.getId());
  std::vector<std::string> stringValueTop(numTuplesTop);
  i = 0;
  for(usize z = minTopVoxel[2]; z <= maxTopVoxel[2]; ++z)
  {
    for(usize y = minTopVoxel[1]; y <= maxTopVoxel[1]; ++y)
    {
      for(usize x = minTopVoxel[0]; x <= maxTopVoxel[0]; ++x)
      {
        usize srcIdx = (z * yCount + y) * xCount + x;
        std::vector<float32> list = neighborListPtr->copyOfList(srcIdx);
        neighborListTopPtr->setList(i, std::make_shared<std::vector<float32>>(list));
        std::string strVal = stringArrayPtr->at(srcIdx);
        stringValueTop[i] = strVal;
        i++;
      }
    }
  }
  StringArray::CreateWithValues(dataStructure, "StringArray", croppedTopAM.getShape(), stringValueTop, croppedTopAM.getId());
}

void AppendGeometries(DataStructure& dataStructure, const DataPath& destinationPath, const std::vector<DataPath>& inputPaths, uint64 appendDimension, std::optional<const DataPath> newGeometryPathOpt,
                      bool mirror)
{
  AppendImageGeometryFilter filter;
  Arguments args;

  args.insertOrAssign(AppendImageGeometryFilter::k_InputGeometries_Key, std::make_any<std::vector<DataPath>>(inputPaths));
  args.insertOrAssign(AppendImageGeometryFilter::k_DestinationGeometry_Key, std::make_any<DataPath>(destinationPath));
  args.insertOrAssign(AppendImageGeometryFilter::k_Direction_Key, std::make_any<uint64>(appendDimension));
  args.insertOrAssign(AppendImageGeometryFilter::k_CheckResolution_Key, std::make_any<bool>(true));
  args.insertOrAssign(AppendImageGeometryFilter::k_SaveAsNewGeometry_Key, std::make_any<bool>(newGeometryPathOpt.has_value()));
  args.insertOrAssign(AppendImageGeometryFilter::k_MirrorGeometry_Key, std::make_any<bool>(mirror));
  args.insertOrAssign(AppendImageGeometryFilter::k_DefaultValue_Key, std::make_any<std::string>("2"));

  if(newGeometryPathOpt.has_value())
  {
    args.insertOrAssign(AppendImageGeometryFilter::k_NewGeometry_Key, std::make_any<DataPath>(newGeometryPathOpt.value()));
  }

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  if(newGeometryPathOpt.has_value())
  {
    const auto& newGeometryPath = newGeometryPathOpt.value();
    // rename the cell data attribute matrix for easier comparison with exemplar data
    RenameDataObjectFilter renameFilter;
    Arguments renameArgs;
    renameArgs.insert(RenameDataObjectFilter::k_NewName_Key, std::make_any<std::string>(k_CellData));
    renameArgs.insert(RenameDataObjectFilter::k_SourceDataObjectPath_Key, std::make_any<DataPath>(newGeometryPath.createChildPath(ImageGeom::k_CellAttributeMatrixName)));
    auto renameResult = renameFilter.execute(dataStructure, renameArgs);
    SIMPLNX_RESULT_REQUIRE_VALID(renameResult.result)
  }
}

} // namespace

static usize num = 1;

TEST_CASE("SimplnxCore::AppendImageGeometryFilter: Valid Filter Execution", "[SimplnxCore][AppendImageGeometryFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "Small_IN100_dream3d_v3.tar.gz", "Small_IN100.dream3d");
  // Read in starting/exemplar image geometry
  const auto exemplarFilePath = fs::path(fmt::format("{}/Small_IN100.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = LoadDataStructure(exemplarFilePath);

  {
    auto [dimensionStr, minBottom, maxBottom, minMiddle, maxMiddle, minTop, maxTop, bottomPath, middlePath, topPath, exemplarGeometryPath, appendDimension, mirror, testMissingArrays, testExtraArrays,
          exemplarNumAppendedArrays] =
        GENERATE(
            std::make_tuple("X Dimension", std::vector<uint64>{0, 0, 0}, std::vector<uint64>{10, 29, 29}, std::vector<uint64>{11, 0, 0}, std::vector<uint64>{20, 29, 29}, std::vector<uint64>{21, 0, 0},
                            std::vector<uint64>{29, 29, 29}, k_CroppedBottomXPath, k_CroppedMiddleXPath, k_CroppedTopXPath, k_SmallerDataContainerPath, 0, false, false, false, 8),
            std::make_tuple("Y Dimension", std::vector<uint64>{0, 0, 0}, std::vector<uint64>{29, 10, 29}, std::vector<uint64>{0, 11, 0}, std::vector<uint64>{29, 20, 29}, std::vector<uint64>{0, 21, 0},
                            std::vector<uint64>{29, 29, 29}, k_CroppedBottomYPath, k_CroppedMiddleYPath, k_CroppedTopYPath, k_SmallerDataContainerPath, 1, false, false, false, 8),
            std::make_tuple("Z Dimension", std::vector<uint64>{0, 0, 0}, std::vector<uint64>{29, 29, 10}, std::vector<uint64>{0, 0, 11}, std::vector<uint64>{29, 29, 20}, std::vector<uint64>{0, 0, 21},
                            std::vector<uint64>{29, 29, 29}, k_CroppedBottomZPath, k_CroppedMiddleZPath, k_CroppedTopZPath, k_SmallerDataContainerPath, 2, false, false, false, 8),
            std::make_tuple("X Dimension Mirrored", std::vector<uint64>{0, 0, 0}, std::vector<uint64>{10, 29, 29}, std::vector<uint64>{11, 0, 0}, std::vector<uint64>{20, 29, 29},
                            std::vector<uint64>{21, 0, 0}, std::vector<uint64>{29, 29, 29}, k_CroppedBottomXPath, k_CroppedMiddleXPath, k_CroppedTopXPath, k_MirroredXExemplarDCPath, 0, true, false,
                            false, 8),
            std::make_tuple("Y Dimension Mirrored", std::vector<uint64>{0, 0, 0}, std::vector<uint64>{29, 10, 29}, std::vector<uint64>{0, 11, 0}, std::vector<uint64>{29, 20, 29},
                            std::vector<uint64>{0, 21, 0}, std::vector<uint64>{29, 29, 29}, k_CroppedBottomYPath, k_CroppedMiddleYPath, k_CroppedTopYPath, k_MirroredYExemplarDCPath, 1, true, false,
                            false, 8),
            std::make_tuple("Z Dimension Mirrored", std::vector<uint64>{0, 0, 0}, std::vector<uint64>{29, 29, 10}, std::vector<uint64>{0, 0, 11}, std::vector<uint64>{29, 29, 20},
                            std::vector<uint64>{0, 0, 21}, std::vector<uint64>{29, 29, 29}, k_CroppedBottomZPath, k_CroppedMiddleZPath, k_CroppedTopZPath, k_MirroredZExemplarDCPath, 2, true, false,
                            false, 8),
            std::make_tuple("X Dimension - Inconsistent Arrays", std::vector<uint64>{0, 0, 0}, std::vector<uint64>{10, 29, 29}, std::vector<uint64>{11, 0, 0}, std::vector<uint64>{20, 29, 29},
                            std::vector<uint64>{21, 0, 0}, std::vector<uint64>{29, 29, 29}, k_CroppedBottomXPath, k_CroppedMiddleXPath, k_CroppedTopXPath, k_XInconsistentArraysExemplarDCPath, 0,
                            false, true, true, 9),
            std::make_tuple("Y Dimension - Inconsistent Arrays", std::vector<uint64>{0, 0, 0}, std::vector<uint64>{29, 10, 29}, std::vector<uint64>{0, 11, 0}, std::vector<uint64>{29, 20, 29},
                            std::vector<uint64>{0, 21, 0}, std::vector<uint64>{29, 29, 29}, k_CroppedBottomYPath, k_CroppedMiddleYPath, k_CroppedTopYPath, k_YInconsistentArraysExemplarDCPath, 1,
                            false, true, true, 9),
            std::make_tuple("Z Dimension - Inconsistent Arrays", std::vector<uint64>{0, 0, 0}, std::vector<uint64>{29, 29, 10}, std::vector<uint64>{0, 0, 11}, std::vector<uint64>{29, 29, 20},
                            std::vector<uint64>{0, 0, 21}, std::vector<uint64>{29, 29, 29}, k_CroppedBottomZPath, k_CroppedMiddleZPath, k_CroppedTopZPath, k_ZInconsistentArraysExemplarDCPath, 2,
                            false, true, true, 9),
            std::make_tuple("X Dimension Mirrored - Inconsistent Arrays", std::vector<uint64>{0, 0, 0}, std::vector<uint64>{10, 29, 29}, std::vector<uint64>{11, 0, 0}, std::vector<uint64>{20, 29, 29},
                            std::vector<uint64>{21, 0, 0}, std::vector<uint64>{29, 29, 29}, k_CroppedBottomXPath, k_CroppedMiddleXPath, k_CroppedTopXPath, k_MirroredXInconsistentArraysExemplarDCPath,
                            0, true, true, true, 9),
            std::make_tuple("Y Dimension Mirrored - Inconsistent Arrays", std::vector<uint64>{0, 0, 0}, std::vector<uint64>{29, 10, 29}, std::vector<uint64>{0, 11, 0}, std::vector<uint64>{29, 20, 29},
                            std::vector<uint64>{0, 21, 0}, std::vector<uint64>{29, 29, 29}, k_CroppedBottomYPath, k_CroppedMiddleYPath, k_CroppedTopYPath, k_MirroredYInconsistentArraysExemplarDCPath,
                            1, true, true, true, 9),
            std::make_tuple("Z Dimension Mirrored - Inconsistent Arrays", std::vector<uint64>{0, 0, 0}, std::vector<uint64>{29, 29, 10}, std::vector<uint64>{0, 0, 11}, std::vector<uint64>{29, 29, 20},
                            std::vector<uint64>{0, 0, 21}, std::vector<uint64>{29, 29, 29}, k_CroppedBottomZPath, k_CroppedMiddleZPath, k_CroppedTopZPath, k_MirroredZInconsistentArraysExemplarDCPath,
                            2, true, true, true, 9));

    SECTION(fmt::format("{}", dimensionStr))
    {
      // Crop bottom third
      CropGeometry(dataStructure, k_SmallerDataContainerPath, bottomPath, minBottom, maxBottom);

      // Crop middle third
      CropGeometry(dataStructure, k_SmallerDataContainerPath, middlePath, minMiddle, maxMiddle);

      // Crop top third
      CropGeometry(dataStructure, k_SmallerDataContainerPath, topPath, minTop, maxTop);

      // Create neighbor lists and string arrays
      CreateNeighborListsAndStringArrays(dataStructure, minBottom, maxBottom, minMiddle, maxMiddle, minTop, maxTop, bottomPath, middlePath, topPath);

      if(testMissingArrays)
      {
        // Remove arrays
        RemoveArray(dataStructure, topPath.createChildPath(k_CellData).createChildPath(k_ConfidenceIndexWithSpaces));
        RemoveArray(dataStructure, topPath.createChildPath(k_CellData).createChildPath(k_Phases));
      }

      if(testExtraArrays)
      {
        // Add array
        AddArray(dataStructure, topPath.createChildPath(k_CellData).createChildPath("Foo"), NumericType::float32, 1, "5");
      }

      DataPath appendedCellDataPath;
      SECTION("Append Geometry")
      {
        AppendGeometries(dataStructure, bottomPath, std::vector<DataPath>{middlePath, topPath}, appendDimension, {}, mirror);
        appendedCellDataPath = bottomPath.createChildPath(k_CellData);
      }

      SECTION("New Geometry")
      {
        AppendGeometries(dataStructure, bottomPath, std::vector<DataPath>{middlePath, topPath}, appendDimension, k_AppendedGeometryPath, mirror);
        appendedCellDataPath = k_AppendedGeometryPath.createChildPath(k_CellData);
      }

      const usize numAppendedArrays = dataStructure.getDataRefAs<AttributeMatrix>(appendedCellDataPath).getSize();
      REQUIRE(numAppendedArrays == exemplarNumAppendedArrays);

      CompareExemplarToGeneratedData(dataStructure, dataStructure, appendedCellDataPath, exemplarGeometryPath.getTargetName());
    }
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure, small_in100::k_TupleCheckIgnoredPaths);
}

TEST_CASE("SimplnxCore::AppendImageGeometryFilter: Invalid Filter Execution", "[SimplnxCore][AppendImageGeometryFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "ResampleImageGeom_Exemplar.tar.gz", "ResampleImageGeom_Exemplar.dream3d");

  // Read in test image geometries
  auto geomFilePath = fs::path(fmt::format("{}/ResampleImageGeom_Exemplar.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = LoadDataStructure(geomFilePath);

  AppendImageGeometryFilter filter;
  Arguments args;
  args.insertOrAssign(AppendImageGeometryFilter::k_CheckResolution_Key, std::make_any<bool>(true));
  args.insertOrAssign(AppendImageGeometryFilter::k_SaveAsNewGeometry_Key, std::make_any<bool>(true));
  args.insertOrAssign(AppendImageGeometryFilter::k_NewGeometry_Key, std::make_any<DataPath>(k_AppendedGeometryPath));

  SECTION("Mismatching Dimensions")
  {
    args.insertOrAssign(AppendImageGeometryFilter::k_InputGeometries_Key, std::make_any<std::vector<DataPath>>({k_InvalidTestGeometryPath3}));
    args.insertOrAssign(AppendImageGeometryFilter::k_DestinationGeometry_Key, std::make_any<DataPath>(DataPath({k_SmallIN100})));
    SECTION("X Dimension")
    {
      args.insertOrAssign(AppendImageGeometryFilter::k_Direction_Key, std::make_any<uint64>(0));
    }
    SECTION("Y Dimension")
    {
      args.insertOrAssign(AppendImageGeometryFilter::k_Direction_Key, std::make_any<uint64>(1));
    }
    SECTION("Z Dimension")
    {
      args.insertOrAssign(AppendImageGeometryFilter::k_Direction_Key, std::make_any<uint64>(2));
    }
  }
  SECTION("Mismatching Spacing")
  {
    // crop one of the invalid test geometries to get a second geometry with the same dimensions but different spacing
    {
      CropImageGeometryFilter cropFilter;
      Arguments cropArgs;

      cropArgs.insert(CropImageGeometryFilter::k_MinVoxel_Key, std::make_any<std::vector<uint64>>(std::vector<uint64>{0, 0, 0}));
      cropArgs.insert(CropImageGeometryFilter::k_MaxVoxel_Key, std::make_any<std::vector<uint64>>(std::vector<uint64>{10, 10, 0}));
      //   cropArgs.insert(CropImageGeometryFilter::k_UpdateOrigin_Key, std::make_any<bool>(true));
      cropArgs.insert(CropImageGeometryFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(k_InvalidTestGeometryPath2));
      cropArgs.insert(CropImageGeometryFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(k_CroppedTopZPath));
      cropArgs.insert(CropImageGeometryFilter::k_RenumberFeatures_Key, std::make_any<bool>(false));
      cropArgs.insert(CropImageGeometryFilter::k_ClearFeatureAttributeMatrix_Key, std::make_any<bool>(false));
      cropArgs.insert(CropImageGeometryFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath{}));
      cropArgs.insert(CropImageGeometryFilter::k_RemoveOriginalGeometry_Key, std::make_any<bool>(false));
      cropArgs.insert(CropImageGeometryFilter::k_UsePhysicalBounds_Key, std::make_any<bool>(false));

      auto cropResult = cropFilter.execute(dataStructure, cropArgs);
      SIMPLNX_RESULT_REQUIRE_VALID(cropResult.result)
    }
    {
      args.insertOrAssign(AppendImageGeometryFilter::k_InputGeometries_Key, std::make_any<std::vector<DataPath>>({k_InvalidTestGeometryPath1}));
      args.insertOrAssign(AppendImageGeometryFilter::k_DestinationGeometry_Key, std::make_any<DataPath>(k_CroppedTopZPath));
      SECTION("X Dimension")
      {
        args.insertOrAssign(AppendImageGeometryFilter::k_Direction_Key, std::make_any<uint64>(0));
      }
      SECTION("Y Dimension")
      {
        args.insertOrAssign(AppendImageGeometryFilter::k_Direction_Key, std::make_any<uint64>(1));
      }
      SECTION("Z Dimension")
      {
        args.insertOrAssign(AppendImageGeometryFilter::k_Direction_Key, std::make_any<uint64>(2));
      }
    }
  }

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result)

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::AppendImageGeometryFilter: SIMPL Backwards Compatibility", "[SimplnxCore][AppendImageGeometryFilter][BackwardsCompatibility]")
{
  auto app = Application::GetOrCreateInstance();
  unit_test::LoadPlugins();
  auto* filterListPtr = app->getFilterList();

  const fs::path conversionDir = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion";

  const std::vector<std::pair<std::string, fs::path>> fixtures = {
      {"SIMPL 6.5 (UUID)", conversionDir / "6_5" / "AppendImageGeometryFilter.json"},
      {"SIMPL 6.4 (Filter_Name)", conversionDir / "6_4" / "AppendImageGeometryFilter.json"},
  };

  for(const auto& [label, fixturePath] : fixtures)
  {
    DYNAMIC_SECTION(label)
    {
      auto pipelineResult = Pipeline::FromSIMPLFile(fixturePath, filterListPtr);
      REQUIRE(pipelineResult.valid());

      auto& pipeline = pipelineResult.value();
      REQUIRE(pipeline.size() == 1);

      auto* pipelineFilterPtr = dynamic_cast<PipelineFilter*>(pipeline.at(0));
      REQUIRE(pipelineFilterPtr != nullptr);

      const IFilter* filterPtr = pipelineFilterPtr->getFilter();
      REQUIRE(filterPtr != nullptr);
      REQUIRE(filterPtr->uuid() == FilterTraits<AppendImageGeometryFilter>::uuid);

      CHECK(pipelineFilterPtr->getComments().empty());

      const Arguments args = pipelineFilterPtr->getArguments();
      // Complex type (SingleToMultiDataPathSelectionFilterParameterConverter) - verified by successful pipeline loading
      CHECK(args.value<DataPath>(AppendImageGeometryFilter::k_DestinationGeometry_Key) == DataPath({"DataContainer"}));
      CHECK(args.value<bool>(AppendImageGeometryFilter::k_CheckResolution_Key) == true);
    }
  }
}

TEST_CASE("SimplnxCore::AppendImageGeometryFilter: In-place X overlap", "[SimplnxCore][AppendImageGeometryFilter][L05]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure;
  for(const auto& name : {"Destination", "Input"})
  {
    const usize width = std::string(name) == "Destination" ? 2 : 1;
    auto* geomPtr = ImageGeom::Create(dataStructure, name);
    REQUIRE(geomPtr != nullptr);
    geomPtr->setDimensions({width, 2, 1});
    REQUIRE(geomPtr->setSpacing({1.0F, 1.0F, 1.0F}).valid());
    auto* cellDataPtr = AttributeMatrix::Create(dataStructure, "Cell Data", ShapeType{1, 2, width}, geomPtr->getId());
    REQUIRE(cellDataPtr != nullptr);
    geomPtr->setCellData(*cellDataPtr);
    auto* valuesPtr = Int32ArrayType::Create(dataStructure, "Values", std::make_shared<DataStore<int32>>(ShapeType{1, 2, width}, ShapeType{1}, 0), cellDataPtr->getId());
    REQUIRE(valuesPtr != nullptr);
    const std::vector<int32> initial = width == 2 ? std::vector<int32>{1, 2, 3, 4} : std::vector<int32>{5, 6};
    // NOLINTNEXTLINE(modernize-use-ranges) simplnx array and store iterators return a proxy that the std::ranges algorithms cannot write through.
    std::copy(initial.begin(), initial.end(), valuesPtr->begin());
  }

  AppendGeometries(dataStructure, DataPath({"Destination"}), {DataPath({"Input"})}, 0, std::nullopt, false);
  const DataPath valuesPath({"Destination", "Cell Data", "Values"});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(valuesPath));
  const auto& values = dataStructure.getDataRefAs<Int32ArrayType>(valuesPath);
  // X is fastest: append 5 to row {1, 2} and 6 to row {3, 4}.
  const std::vector<int32> expected = {1, 2, 5, 3, 4, 6};
  REQUIRE(values.getSize() == expected.size());
  for(usize i = 0; i < expected.size(); ++i)
  {
    CAPTURE(i);
    CHECK(values[i] == expected[i]);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
