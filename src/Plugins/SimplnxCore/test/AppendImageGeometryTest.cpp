#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include <algorithm>
#include <catch2/catch.hpp>

#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"
#include <simplnx/Utilities/DataArrayUtilities.hpp>

#include "SimplnxCore/Filters/AppendImageGeometryFilter.hpp"
#include "SimplnxCore/Filters/CreateDataArrayFilter.hpp"
#include "SimplnxCore/Filters/CropImageGeometryFilter.hpp"
#include "SimplnxCore/Filters/DeleteDataFilter.hpp"
#include "SimplnxCore/Filters/RenameDataObjectFilter.hpp"

#include <array>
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

/**
 * @brief Returns the neighbor list that the test creates for one tuple of the uncropped geometry.
 * @param sourceIndex Tuple index in the uncropped geometry.
 * @return Neighbor list of that tuple.
 */
std::vector<float32> CreateSourceNeighborList(usize sourceIndex)
{
  const float32 factor = static_cast<float32>(static_cast<float32>(sourceIndex) * 0.001);
  return {factor * 117, factor * 875, factor * 1035, factor * 3905, factor * 4214};
}

/**
 * @brief Checks that the appended neighbor list is the uncropped one mirrored along the append axis.
 * @param dataStructure Holds the appended geometry.
 * @param appendedCellDataPath Cell attribute matrix of the appended geometry.
 * @param appendDimension Append axis: 0 for X, 1 for Y, 2 for Z.
 *
 * The exemplar contains unmirrored neighbor lists. The mirrored cases therefore compare against the source lists
 * created by this test.
 */
void CheckMirroredNeighborList(const DataStructure& dataStructure, const DataPath& appendedCellDataPath, usize appendDimension)
{
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(appendedCellDataPath.getParent()));
  const auto& geometry = dataStructure.getDataRefAs<ImageGeom>(appendedCellDataPath.getParent());
  const SizeVec3Type dims = geometry.getDimensions();
  const DataPath neighborListPath = appendedCellDataPath.createChildPath("NeighborList");
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<NeighborList<float32>>(neighborListPath));
  const auto& neighborList = dataStructure.getDataRefAs<NeighborList<float32>>(neighborListPath);
  REQUIRE(RequireTupleCount(neighborList.getNumberOfTuples()) == dims[0] * dims[1] * dims[2]);

  for(usize z = 0; z < dims[2]; ++z)
  {
    for(usize y = 0; y < dims[1]; ++y)
    {
      for(usize x = 0; x < dims[0]; ++x)
      {
        std::array<usize, 3> source = {x, y, z};
        source[appendDimension] = dims[appendDimension] - 1 - source[appendDimension];
        const usize sourceIndex = (source[2] * dims[1] + source[1]) * dims[0] + source[0];
        const usize index = (z * dims[1] + y) * dims[0] + x;
        INFO(fmt::format("Appended tuple ({}, {}, {}) mirrors source tuple ({}, {}, {})", x, y, z, source[0], source[1], source[2]));
        REQUIRE(neighborList.copyOfList(static_cast<int32>(index)) == CreateSourceNeighborList(sourceIndex));
      }
    }
  }
}

/**
 * @brief Creates one slab of an uncut block as an image geometry with a neighbor list in its cell data.
 * @param dataStructure Receives the geometry.
 * @param name Name of the geometry.
 * @param blockDims Dimensions of the uncut block as X, Y, Z.
 * @param axis Axis along which the block is cut: 0 for X, 1 for Y, 2 for Z.
 * @param firstPlane First plane of the slab along that axis.
 * @param planeCount Number of planes in the slab.
 *
 * Each tuple gets the list that CreateSourceNeighborList returns for its tuple index in the uncut block.
 */
void CreateNeighborListSlab(DataStructure& dataStructure, const std::string& name, const std::array<usize, 3>& blockDims, usize axis, usize firstPlane, usize planeCount)
{
  std::array<usize, 3> slabDims = blockDims;
  slabDims[axis] = planeCount;

  auto* geometryPtr = ImageGeom::Create(dataStructure, name);
  REQUIRE(geometryPtr != nullptr);
  geometryPtr->setDimensions({slabDims[0], slabDims[1], slabDims[2]});
  const ShapeType tupleShape = {slabDims[2], slabDims[1], slabDims[0]};
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, k_CellData, TupleShapeType::FromStorage(tupleShape), geometryPtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  geometryPtr->setCellData(*cellDataPtr);
  auto* neighborListPtr = NeighborList<float32>::Create(dataStructure, "NeighborList", tupleShape, cellDataPtr->getId());
  REQUIRE(neighborListPtr != nullptr);

  int32 slabIndex = 0;
  for(usize z = 0; z < slabDims[2]; ++z)
  {
    for(usize y = 0; y < slabDims[1]; ++y)
    {
      for(usize x = 0; x < slabDims[0]; ++x)
      {
        std::array<usize, 3> source = {x, y, z};
        source[axis] += firstPlane;
        const usize sourceIndex = (source[2] * blockDims[1] + source[1]) * blockDims[0] + source[0];
        neighborListPtr->setList(slabIndex, CreateSourceNeighborList(sourceIndex));
        slabIndex++;
      }
    }
  }
}

void CreateNeighborListsAndStringArrays(DataStructure& dataStructure, const std::vector<uint64>& minBottomVoxel, const std::vector<uint64>& maxBottomVoxel, const std::vector<uint64>& minMiddleVoxel,
                                        const std::vector<uint64>& maxMiddleVoxel, const std::vector<uint64>& minTopVoxel, const std::vector<uint64>& maxTopVoxel, const DataPath& bottomPath,
                                        const DataPath& middlePath, const DataPath& topPath)
{
  // Create a neighbor list and string array for the original input geometry and manually divide them up to the two cropped halves since CropImageGeometryFilter only supports IDataArrays
  const auto& cellDataAM = dataStructure.getDataRefAs<AttributeMatrix>(k_SmallerDataContainerPath.createChildPath(k_CellData));
  const usize numTuples = RequireTupleCount(cellDataAM.getNumberOfTuples());

  std::vector<std::string> stringArrayValues(numTuples);
  auto* neighborListPtr = NeighborList<float32>::Create(dataStructure, "NeighborList", cellDataAM.getShape().requireDimensions(), cellDataAM.getId());
  for(usize i = 0; i < numTuples; ++i)
  {
    const float32 factor = static_cast<float32>(static_cast<float32>(i) * 0.001);
    neighborListPtr->setList(static_cast<int32>(i), std::make_shared<std::vector<float32>>(CreateSourceNeighborList(i)));
    stringArrayValues[i] = "String_" + string_utilities::Number(factor);
  }

  const auto* stringArrayPtr = StringArray::CreateWithValues(dataStructure, "StringArray", cellDataAM.getShape().requireDimensions(), stringArrayValues, cellDataAM.getId());

  const auto& croppedTopAM = dataStructure.getDataRefAs<AttributeMatrix>(topPath.createChildPath(k_CellData));
  const auto& croppedMiddleAM = dataStructure.getDataRefAs<AttributeMatrix>(middlePath.createChildPath(k_CellData));
  const auto& croppedBottomAM = dataStructure.getDataRefAs<AttributeMatrix>(bottomPath.createChildPath(k_CellData));
  const auto numTuplesTop = RequireTupleCount(croppedTopAM.getNumberOfTuples());
  const auto numTuplesMiddle = RequireTupleCount(croppedMiddleAM.getNumberOfTuples());
  const auto numTuplesBottom = RequireTupleCount(croppedBottomAM.getNumberOfTuples());
  REQUIRE(numTuplesTop + numTuplesMiddle + numTuplesBottom == numTuples);

  usize xCount = maxTopVoxel[0] - minBottomVoxel[0] + 1;
  usize yCount = maxTopVoxel[1] - minBottomVoxel[1] + 1;

  auto* neighborListBottomPtr = NeighborList<float32>::Create(dataStructure, "NeighborList", croppedBottomAM.getShape().requireDimensions(), croppedBottomAM.getId());
  std::vector<std::string> stringValuesBottom(numTuplesBottom);
  usize i = 0;
  for(usize z = minBottomVoxel[2]; z <= maxBottomVoxel[2]; ++z)
  {
    for(usize y = minBottomVoxel[1]; y <= maxBottomVoxel[1]; ++y)
    {
      for(usize x = minBottomVoxel[0]; x <= maxBottomVoxel[0]; ++x)
      {
        usize srcIdx = (z * yCount + y) * xCount + x;
        std::vector<float32> list = neighborListPtr->copyOfList(static_cast<int32>(srcIdx));
        neighborListBottomPtr->setList(static_cast<int32>(i), std::make_shared<std::vector<float32>>(list));
        std::string strVal = stringArrayPtr->at(srcIdx);
        stringValuesBottom[i] = strVal;
        i++;
      }
    }
  }
  StringArray::CreateWithValues(dataStructure, "StringArray", croppedBottomAM.getShape().requireDimensions(), stringValuesBottom, croppedBottomAM.getId());

  auto* neighborListMiddlePtr = NeighborList<float32>::Create(dataStructure, "NeighborList", croppedMiddleAM.getShape().requireDimensions(), croppedMiddleAM.getId());
  std::vector<std::string> stringValuesMiddle(numTuplesMiddle);
  i = 0;
  for(usize z = minMiddleVoxel[2]; z <= maxMiddleVoxel[2]; ++z)
  {
    for(usize y = minMiddleVoxel[1]; y <= maxMiddleVoxel[1]; ++y)
    {
      for(usize x = minMiddleVoxel[0]; x <= maxMiddleVoxel[0]; ++x)
      {
        usize srcIdx = (z * yCount + y) * xCount + x;
        std::vector<float32> list = neighborListPtr->copyOfList(static_cast<int32>(srcIdx));
        neighborListMiddlePtr->setList(static_cast<int32>(i), std::make_shared<std::vector<float32>>(list));
        std::string strVal = stringArrayPtr->at(srcIdx);
        stringValuesMiddle[i] = strVal;
        i++;
      }
    }
  }
  StringArray::CreateWithValues(dataStructure, "StringArray", croppedMiddleAM.getShape().requireDimensions(), stringValuesMiddle, croppedMiddleAM.getId());

  auto* neighborListTopPtr = NeighborList<float32>::Create(dataStructure, "NeighborList", croppedTopAM.getShape().requireDimensions(), croppedTopAM.getId());
  std::vector<std::string> stringValueTop(numTuplesTop);
  i = 0;
  for(usize z = minTopVoxel[2]; z <= maxTopVoxel[2]; ++z)
  {
    for(usize y = minTopVoxel[1]; y <= maxTopVoxel[1]; ++y)
    {
      for(usize x = minTopVoxel[0]; x <= maxTopVoxel[0]; ++x)
      {
        usize srcIdx = (z * yCount + y) * xCount + x;
        std::vector<float32> list = neighborListPtr->copyOfList(static_cast<int32>(srcIdx));
        neighborListTopPtr->setList(static_cast<int32>(i), std::make_shared<std::vector<float32>>(list));
        std::string strVal = stringArrayPtr->at(srcIdx);
        stringValueTop[i] = strVal;
        i++;
      }
    }
  }
  StringArray::CreateWithValues(dataStructure, "StringArray", croppedTopAM.getShape().requireDimensions(), stringValueTop, croppedTopAM.getId());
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

  const auto* destinationPtr = dataStructure.getDataAs<ImageGeom>(destinationPath);
  REQUIRE(destinationPtr != nullptr);
  const auto original = destinationPtr->getDimensions();
  auto expected = original;
  for(const auto& path : inputPaths)
  {
    const auto* inputPtr = dataStructure.getDataAs<ImageGeom>(path);
    REQUIRE(inputPtr != nullptr);
    expected[appendDimension] += inputPtr->getDimensions()[appendDimension];
  }
  DataStructure preview = dataStructure;
  const auto applied = preflightResult.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto* previewPtr = preview.getDataAs<ImageGeom>(newGeometryPathOpt.value_or(destinationPath));
  REQUIRE(previewPtr != nullptr);
  CHECK(previewPtr->getDimensions() == expected);
  REQUIRE(previewPtr->getCellData() != nullptr);
  CHECK(previewPtr->getCellData()->getShape().requireDimensions() == ShapeType{expected[2], expected[1], expected[0]});
  CHECK(destinationPtr->getDimensions() == original);
  for(const auto& [id, child] : *previewPtr->getCellData())
  {
    const auto* arrayPtr = dynamic_cast<const IArray*>(child.get());
    REQUIRE(arrayPtr != nullptr);
    CHECK(arrayPtr->getTupleShape().compareShape(previewPtr->getCellData()->getShape()) == ShapeComparison::Equal);
  }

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

      if(mirror)
      {
        CheckMirroredNeighborList(dataStructure, appendedCellDataPath, appendDimension);
        // Without its exemplar array, the comparison below skips the neighbor list.
        dataStructure.removeData(exemplarGeometryPath.createChildPath(k_CellData).createChildPath("NeighborList"));
      }

      CompareExemplarToGeneratedData(dataStructure, dataStructure, appendedCellDataPath, exemplarGeometryPath.getTargetName());
    }
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure, small_in100::k_TupleCheckIgnoredPaths);
}

TEST_CASE("SimplnxCore::AppendImageGeometryFilter: Mirrors neighbor lists of a geometry with unequal dimensions", "[SimplnxCore][AppendImageGeometryFilter]")
{
  // With unequal dimensions, a tuple index that uses the length of the wrong axis points at another tuple.
  const std::array<usize, 3> blockDims = {5, 4, 3};
  const usize axis = GENERATE(usize{0}, usize{1}, usize{2});
  CAPTURE(axis);

  DataStructure dataStructure;
  const DataPath bottomPath({"Bottom"});
  const DataPath middlePath({"Middle"});
  const DataPath topPath({"Top"});
  CreateNeighborListSlab(dataStructure, bottomPath.getTargetName(), blockDims, axis, 0, 1);
  CreateNeighborListSlab(dataStructure, middlePath.getTargetName(), blockDims, axis, 1, 1);
  CreateNeighborListSlab(dataStructure, topPath.getTargetName(), blockDims, axis, 2, blockDims[axis] - 2);

  AppendGeometries(dataStructure, bottomPath, std::vector<DataPath>{middlePath, topPath}, axis, {}, true);

  const SizeVec3Type appendedDims = dataStructure.getDataRefAs<ImageGeom>(bottomPath).getDimensions();
  REQUIRE(appendedDims[0] == blockDims[0]);
  REQUIRE(appendedDims[1] == blockDims[1]);
  REQUIRE(appendedDims[2] == blockDims[2]);
  CheckMirroredNeighborList(dataStructure, bottomPath.createChildPath(k_CellData), axis);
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
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "AppendImageGeometryFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<AppendImageGeometryFilter>::uuid);
  CHECK(args.value<std::vector<DataPath>>(AppendImageGeometryFilter::k_InputGeometries_Key) == std::vector<DataPath>{DataPath({"SourceVolume"})});
  CHECK(args.value<DataPath>(AppendImageGeometryFilter::k_DestinationGeometry_Key) == DataPath({"DestinationVolume"}));
  CHECK(args.value<bool>(AppendImageGeometryFilter::k_CheckResolution_Key) == true);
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
    auto* cellDataPtr = AttributeMatrix::Create(dataStructure, "Cell Data", TupleShapeType({1, 2, width}), geomPtr->getId());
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

TEST_CASE("SimplnxCore::AppendImageGeometryFilter: dimension diagnostics identify the mismatched axis", "[SimplnxCore][AppendImageGeometryFilter]")
{
  const usize axis = GENERATE(0, 1, 2);
  CAPTURE(axis);
  DataStructure dataStructure;
  auto* inputPtr = ImageGeom::Create(dataStructure, "Input");
  auto* destinationPtr = ImageGeom::Create(dataStructure, "Destination");
  REQUIRE(inputPtr != nullptr);
  REQUIRE(destinationPtr != nullptr);
  SizeVec3Type dims = {2, 3, 4};
  destinationPtr->setDimensions(dims);
  dims[axis]++;
  inputPtr->setDimensions(dims);

  AppendImageGeometryFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(AppendImageGeometryFilter::k_InputGeometries_Key, std::make_any<std::vector<DataPath>>({DataPath({"Input"})}));
  args.insertOrAssign(AppendImageGeometryFilter::k_DestinationGeometry_Key, std::make_any<DataPath>(DataPath({"Destination"})));
  const auto direction = axis == 0 ? copy_from_array::Direction::Y : copy_from_array::Direction::X;
  args.insertOrAssign(AppendImageGeometryFilter::k_Direction_Key, std::make_any<uint64>(to_underlying(direction)));
  const auto result = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  constexpr std::array<int32, 3> k_ExpectedCodes = {-8200, -8201, -8212};
  REQUIRE(result.output_actions.errors().front().code == k_ExpectedCodes[axis]);
}
