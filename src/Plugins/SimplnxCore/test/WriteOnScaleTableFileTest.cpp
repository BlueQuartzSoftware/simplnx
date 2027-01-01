#include "SimplnxCore/Filters/Algorithms/RotateSampleRefFrame.hpp"
#include "SimplnxCore/Filters/ReadOnScaleTableFileFilter.hpp"
#include "SimplnxCore/Filters/RotateSampleRefFrameFilter.hpp"
#include "SimplnxCore/Filters/WriteOnScaleTableFileFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include "SimplnxCore/utils/OnScaleNameBatch.hpp"

#include "simplnx/Common/Types.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/IGridGeometry.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/RectGridGeom.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/Arguments.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DynamicTableParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <algorithm>
#include <catch2/catch.hpp>
#include <fmt/format.h>

#include <Eigen/Dense>

#include <any>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <limits>
#include <numbers>
#include <numeric>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using namespace nx::core;

namespace
{
const DataPath k_GeometryPath({"Geometry"});
const DataPath k_CellDataPath = k_GeometryPath.createChildPath("Cell Data");
const DataPath k_FeatureIdsPath = k_CellDataPath.createChildPath("FeatureIds");
const DataPath k_EnsembleDataPath = k_GeometryPath.createChildPath("Cell Ensemble Data");
const DataPath k_PhaseNamesPath = k_EnsembleDataPath.createChildPath("PhaseNames");

template <class T>
DataStructure CreateImageDataStructure(const SizeVec3Type& dimensions, const std::vector<T>& featureIds, const std::vector<std::string>& phaseNames,
                                       const FloatVec3Type& spacing = {0.001F, 0.002F, 0.003F}, const FloatVec3Type& origin = {0.0F, 0.0F, 0.0F})
{
  DataStructure dataStructure;
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, k_GeometryPath.getTargetName());
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions(dimensions);
  REQUIRE(imageGeomPtr->setSpacing(spacing).valid());
  REQUIRE(imageGeomPtr->setOrigin(origin).valid());

  const ShapeType cellShape = {dimensions[2], dimensions[1], dimensions[0]};
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, k_CellDataPath.getTargetName(), TupleShapeType::FromStorage(cellShape), imageGeomPtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  imageGeomPtr->setCellData(*cellDataPtr);

  auto featureIdsStore = data_store_utilities::CreateDataStore<T>(dataStructure, k_FeatureIdsPath, cellShape, {1});
  auto* featureIdsArrayPtr = DataArray<T>::Create(dataStructure, k_FeatureIdsPath.getTargetName(), featureIdsStore, cellDataPtr->getId());
  REQUIRE(featureIdsArrayPtr != nullptr);
  REQUIRE(featureIds.size() == RequireTupleCount(featureIdsArrayPtr->getNumberOfTuples()));
  std::copy(featureIds.cbegin(), featureIds.cend(), featureIdsArrayPtr->begin());

  auto* ensembleDataPtr = AttributeMatrix::Create(dataStructure, k_EnsembleDataPath.getTargetName(), TupleShapeType({phaseNames.size()}), imageGeomPtr->getId());
  REQUIRE(ensembleDataPtr != nullptr);
  REQUIRE(StringArray::CreateWithValues(dataStructure, k_PhaseNamesPath.getTargetName(), {phaseNames.size()}, phaseNames, ensembleDataPtr->getId()) != nullptr);

  return dataStructure;
}

template <class T>
DataStructure CreateRectGridDataStructure(const SizeVec3Type& dimensions, const std::array<std::vector<float32>, 3>& bounds, const std::vector<T>& featureIds,
                                          const std::vector<std::string>& phaseNames)
{
  DataStructure dataStructure;
  auto* rectGridPtr = RectGridGeom::Create(dataStructure, k_GeometryPath.getTargetName());
  REQUIRE(rectGridPtr != nullptr);
  rectGridPtr->setDimensions(dimensions);

  const std::array<std::string, 3> boundsNames = {"X Bounds", "Y Bounds", "Z Bounds"};
  std::array<Float32ArrayType*, 3> boundsArrays = {};
  for(usize axis = 0; axis < bounds.size(); axis++)
  {
    boundsArrays[axis] = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, boundsNames[axis], {bounds[axis].size()}, {1}, rectGridPtr->getId());
    REQUIRE(boundsArrays[axis] != nullptr);
    std::copy(bounds[axis].cbegin(), bounds[axis].cend(), boundsArrays[axis]->begin());
  }
  const auto boundsResult = rectGridPtr->setBounds(boundsArrays[0], boundsArrays[1], boundsArrays[2]);
  SIMPLNX_RESULT_REQUIRE_VALID(boundsResult);

  const ShapeType cellShape = {dimensions[2], dimensions[1], dimensions[0]};
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, k_CellDataPath.getTargetName(), TupleShapeType::FromStorage(cellShape), rectGridPtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  rectGridPtr->setCellData(*cellDataPtr);

  auto featureIdsStore = data_store_utilities::CreateDataStore<T>(dataStructure, k_FeatureIdsPath, cellShape, {1});
  auto* featureIdsArrayPtr = DataArray<T>::Create(dataStructure, k_FeatureIdsPath.getTargetName(), featureIdsStore, cellDataPtr->getId());
  REQUIRE(featureIdsArrayPtr != nullptr);
  REQUIRE(featureIds.size() == RequireTupleCount(featureIdsArrayPtr->getNumberOfTuples()));
  std::copy(featureIds.cbegin(), featureIds.cend(), featureIdsArrayPtr->begin());

  auto* ensembleDataPtr = AttributeMatrix::Create(dataStructure, k_EnsembleDataPath.getTargetName(), TupleShapeType({phaseNames.size()}), rectGridPtr->getId());
  REQUIRE(ensembleDataPtr != nullptr);
  REQUIRE(StringArray::CreateWithValues(dataStructure, k_PhaseNamesPath.getTargetName(), {phaseNames.size()}, phaseNames, ensembleDataPtr->getId()) != nullptr);

  return dataStructure;
}

Arguments CreateArguments(const fs::path& outputPath, const std::string& prefix, const VectorInt32ParameterType::ValueType& numKeypoints = {2, 3, 4})
{
  Arguments args = WriteOnScaleTableFileFilter().getDefaultArguments();
  args.insertOrAssign(WriteOnScaleTableFileFilter::k_OutputPath_Key, std::make_any<FileSystemPathParameter::ValueType>(outputPath));
  args.insertOrAssign(WriteOnScaleTableFileFilter::k_FilePrefix_Key, std::make_any<StringParameter::ValueType>(prefix));
  args.insertOrAssign(WriteOnScaleTableFileFilter::k_NumKeypoints_Key, std::make_any<VectorInt32ParameterType::ValueType>(numKeypoints));
  args.insertOrAssign(WriteOnScaleTableFileFilter::k_InputGeometryPath_Key, std::make_any<DataPath>(k_GeometryPath));
  args.insertOrAssign(WriteOnScaleTableFileFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(k_FeatureIdsPath));
  args.insertOrAssign(WriteOnScaleTableFileFilter::k_PhaseNamesArrayPath_Key, std::make_any<DataPath>(k_PhaseNamesPath));
  return args;
}

std::string ReadFile(const fs::path& filePath)
{
  std::ifstream input(filePath, std::ios::binary);
  REQUIRE(input.is_open());
  return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

std::string ExtractMatrBlock(const std::string& contents)
{
  const usize headerPosition = contents.find("matr ");
  REQUIRE(headerPosition != std::string::npos);
  const usize valuesPosition = contents.find('\n', headerPosition);
  REQUIRE(valuesPosition != std::string::npos);
  return contents.substr(valuesPosition + 1);
}

DynamicTableParameter::ValueType ConvertRotationMatrixToTable(const Eigen::Matrix3f& matrix)
{
  DynamicTableParameter::ValueType table(4, std::vector<float64>(4, 0.0));
  for(usize row = 0; row < 3; row++)
  {
    for(usize col = 0; col < 3; col++)
    {
      table[row][col] = matrix(static_cast<Eigen::Index>(row), static_cast<Eigen::Index>(col));
    }
  }
  table[3][3] = 1.0;
  return table;
}

Eigen::Matrix3f CreateLegacyXRotationMatrix()
{
  const float32 angle = std::numbers::pi_v<float32> / 2.0F;
  const float32 cosAngle = std::cos(angle);
  const float32 sinAngle = std::sin(angle);
  Eigen::Matrix3f matrix;
  matrix << 1.0F, 0.0F, 0.0F, 0.0F, cosAngle, -sinAngle, 0.0F, sinAngle, cosAngle;
  return matrix;
}

Eigen::Matrix3f CreateLegacyYRotationMatrix()
{
  const float32 angle = std::numbers::pi_v<float32> / 2.0F;
  const float32 cosAngle = std::cos(angle);
  const float32 sinAngle = std::sin(angle);
  Eigen::Matrix3f matrix;
  matrix << cosAngle, 0.0F, sinAngle, 0.0F, 1.0F, 0.0F, -sinAngle, 0.0F, cosAngle;
  return matrix;
}

Eigen::Matrix3f CreateLegacyZRotationMatrix()
{
  const float32 angle = std::numbers::pi_v<float32> / 2.0F;
  const float32 cosAngle = std::cos(angle);
  const float32 sinAngle = std::sin(angle);
  Eigen::Matrix3f matrix;
  matrix << cosAngle, -sinAngle, 0.0F, sinAngle, cosAngle, 0.0F, 0.0F, 0.0F, 1.0F;
  return matrix;
}

void RotateFeatureIds(DataStructure& dataStructure, const Eigen::Matrix3f& rotationMatrix)
{
  RotateSampleRefFrameFilter rotateFilter;
  Arguments rotateArgs = rotateFilter.getDefaultArguments();
  rotateArgs.insertOrAssign(RotateSampleRefFrameFilter::k_ClearFeatureAttributeMatrix_Key, std::make_any<bool>(false));
  rotateArgs.insertOrAssign(RotateSampleRefFrameFilter::k_RotationRepresentation_Key,
                            std::make_any<ChoicesParameter::ValueType>(to_underlying(RotateSampleRefFrame::RotationRepresentation::RotationMatrix)));
  rotateArgs.insertOrAssign(RotateSampleRefFrameFilter::k_RotationMatrix_Key, std::make_any<DynamicTableParameter::ValueType>(ConvertRotationMatrixToTable(rotationMatrix)));
  rotateArgs.insertOrAssign(RotateSampleRefFrameFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(k_GeometryPath));
  rotateArgs.insertOrAssign(RotateSampleRefFrameFilter::k_RemoveOriginalGeometry_Key, std::make_any<bool>(true));
  rotateArgs.insertOrAssign(RotateSampleRefFrameFilter::k_RotateSliceBySlice_Key, std::make_any<bool>(false));
  rotateArgs.insertOrAssign(RotateSampleRefFrameFilter::k_KeepInputGeometryOrigin_Key, std::make_any<bool>(false));

  auto rotateResult = rotateFilter.execute(dataStructure, rotateArgs);
  SIMPLNX_RESULT_REQUIRE_VALID(rotateResult.result);
}

std::vector<std::string> CreateSequentialPhaseNames(usize count)
{
  std::vector<std::string> phaseNames(count + 1);
  for(usize index = 1; index < phaseNames.size(); index++)
  {
    phaseNames[index] = fmt::format("Phase{}", index);
  }
  return phaseNames;
}

std::string CreateMatrBlock(const Int32ArrayType& featureIds);

void RequireFeatureIdMultiset(const std::string& matrBlock, const std::vector<int32>& expectedFeatureIds)
{
  std::istringstream matrixStream(matrBlock);
  std::vector<int32> writtenIds{std::istream_iterator<int32>(matrixStream), std::istream_iterator<int32>()};
  std::ranges::sort(writtenIds);

  std::vector<int32> sortedExpected = expectedFeatureIds;
  std::ranges::sort(sortedExpected);
  REQUIRE(writtenIds == sortedExpected);
}

void RequireReorderedExportMatchesRotation(const SizeVec3Type& dimensions, const Eigen::Matrix3f& compositeRotation, const fs::path& outputPath, const std::string& filePrefix)
{
  const usize cellCount = dimensions[0] * dimensions[1] * dimensions[2];
  std::vector<int32> featureIds(cellCount);
  std::iota(featureIds.begin(), featureIds.end(), 1);
  const std::vector<std::string> phaseNames = CreateSequentialPhaseNames(cellCount);

  DataStructure dataStructure = CreateImageDataStructure<int32>(dimensions, featureIds, phaseNames, {1.0F, 1.0F, 1.0F});
  const WriteOnScaleTableFileFilter filter;
  auto executeResult = filter.execute(dataStructure, CreateArguments(outputPath, filePrefix));
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  DataStructure expectedDataStructure = CreateImageDataStructure<int32>(dimensions, featureIds, phaseNames, {1.0F, 1.0F, 1.0F});
  RotateFeatureIds(expectedDataStructure, compositeRotation);

  REQUIRE_NOTHROW(expectedDataStructure.getDataRefAs<Int32ArrayType>(k_FeatureIdsPath));
  const auto& expectedFeatureIds = expectedDataStructure.getDataRefAs<Int32ArrayType>(k_FeatureIdsPath);
  const std::string contents = ReadFile(outputPath / fmt::format("{}.flxtbl", filePrefix));
  REQUIRE(contents.find("divisions\n4 3 2\n") != std::string::npos);
  REQUIRE(ExtractMatrBlock(contents) == CreateMatrBlock(expectedFeatureIds));
  RequireFeatureIdMultiset(ExtractMatrBlock(contents), featureIds);
}

std::string CreateMatrBlock(const Int32ArrayType& featureIds)
{
  std::string block;
  for(usize index = 0; index < RequireTupleCount(featureIds.getNumberOfTuples()); index++)
  {
    if(index != 0)
    {
      block += index % 40 == 0 ? "\n" : " ";
    }
    block += fmt::format("{}", featureIds[index]);
  }
  return block;
}
} // namespace

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Image Geometry Descending Dims", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  unit_test::LoadPlugins();

  const std::vector<int32> featureIds = {1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3};
  DataStructure dataStructure = CreateImageDataStructure<int32>({4, 3, 2}, featureIds, {"", "pzt4t11", "pzt4t12"});
  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "WriteOnScaleTableFile" / "DescendingDims";
  fs::create_directories(outputPath);

  const WriteOnScaleTableFileFilter filter;
  const Arguments args = CreateArguments(outputPath, "OnScale_Test");
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const std::string expected = R"(hedr 0
info 1
xcrd 5
0.00000000E+00 1.00000005E-03 2.00000009E-03 3.00000003E-03 4.00000019E-03
ycrd 4
0.00000000E+00 2.00000009E-03 4.00000019E-03 6.00000005E-03
zcrd 3
0.00000000E+00 3.00000003E-03 6.00000005E-03
keypoints
2 3 4
divisions
4 3 2
name 3
pzt4t11 pzt4t12 Phase_3 
matr 24
1 2 3 1 2 3 1 2 3 1 2 3 1 2 3 1 2 3 1 2 3 1 2 3)";
  REQUIRE(ReadFile(outputPath / "OnScale_Test.flxtbl") == expected);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: UInt8 Feature Ids", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  unit_test::LoadPlugins();

  const std::vector<uint8> featureIds = {1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3};
  DataStructure dataStructure = CreateImageDataStructure<uint8>({4, 3, 2}, featureIds, {"", "pzt4t11", "pzt4t12"});
  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "WriteOnScaleTableFile" / "UInt8";
  fs::create_directories(outputPath);

  const WriteOnScaleTableFileFilter filter;
  auto executeResult = filter.execute(dataStructure, CreateArguments(outputPath, "OnScale_UInt8"));
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  REQUIRE(ExtractMatrBlock(ReadFile(outputPath / "OnScale_UInt8.flxtbl")) == "1 2 3 1 2 3 1 2 3 1 2 3 1 2 3 1 2 3 1 2 3 1 2 3");

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Matr Wraps At Forty", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  unit_test::LoadPlugins();

  std::vector<int32> featureIds(50);
  for(usize index = 0; index < featureIds.size(); index++)
  {
    featureIds[index] = static_cast<int32>(index % 3 + 1);
  }
  DataStructure dataStructure = CreateImageDataStructure<int32>({10, 5, 1}, featureIds, {"", "Phase1", "Phase2", "Phase3"});
  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "WriteOnScaleTableFile" / "MatrWrap";
  fs::create_directories(outputPath);

  const WriteOnScaleTableFileFilter filter;
  auto executeResult = filter.execute(dataStructure, CreateArguments(outputPath, "OnScale_MatrWrap"));
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const std::string expected = "1 2 3 1 2 3 1 2 3 1 2 3 1 2 3 1 2 3 1 2 3 1 2 3 1 2 3 1 2 3 1 2 3 1 2 3 1 2 3 1\n"
                               "2 3 1 2 3 1 2 3 1 2";
  REQUIRE(ExtractMatrBlock(ReadFile(outputPath / "OnScale_MatrWrap.flxtbl")) == expected);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Int64 And UInt64 Feature Ids", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  unit_test::LoadPlugins();

  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "WriteOnScaleTableFile" / "Int64UInt64";
  fs::create_directories(outputPath);
  const WriteOnScaleTableFileFilter filter;
  const std::string expected = "1 2 3 1 2 3";

  DataStructure int64DataStructure = CreateImageDataStructure<int64>({3, 2, 1}, {1, 2, 3, 1, 2, 3}, {"", "Phase1", "Phase2", "Phase3"});
  auto int64Result = filter.execute(int64DataStructure, CreateArguments(outputPath, "OnScale_Int64"));
  SIMPLNX_RESULT_REQUIRE_VALID(int64Result.result);
  REQUIRE(ExtractMatrBlock(ReadFile(outputPath / "OnScale_Int64.flxtbl")) == expected);

  DataStructure uint64DataStructure = CreateImageDataStructure<uint64>({3, 2, 1}, {1, 2, 3, 1, 2, 3}, {"", "Phase1", "Phase2", "Phase3"});
  auto uint64Result = filter.execute(uint64DataStructure, CreateArguments(outputPath, "OnScale_UInt64"));
  SIMPLNX_RESULT_REQUIRE_VALID(uint64Result.result);
  REQUIRE(ExtractMatrBlock(ReadFile(outputPath / "OnScale_UInt64.flxtbl")) == expected);

  unit_test::CheckArraysInheritTupleDims(int64DataStructure);
  unit_test::CheckArraysInheritTupleDims(uint64DataStructure);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Sparse names round trip", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  DataStructure dataStructure = CreateImageDataStructure<uint64>({2, 1, 1}, {1, 5}, {"unused", "alpha", "beta"});
  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "WriteOnScaleTableFile" / "SparseNames";
  fs::create_directories(outputPath);
  const fs::path outputFile = outputPath / "Sparse.flxtbl";
  const WriteOnScaleTableFileFilter writer;
  auto writeResult = writer.execute(dataStructure, CreateArguments(outputPath, "Sparse"));
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult.result);
  REQUIRE(ReadFile(outputFile).find("name 5\nalpha beta Phase_3 Phase_4 Phase_5 \nmatr 2\n1 5") != std::string::npos);

  DataStructure imported;
  const ReadOnScaleTableFileFilter reader;
  Arguments readArgs = reader.getDefaultArguments();
  readArgs.insertOrAssign(ReadOnScaleTableFileFilter::k_InputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(outputFile));
  auto readResult = reader.execute(imported, readArgs);
  SIMPLNX_RESULT_REQUIRE_VALID(readResult.result);
  const DataPath idsPath({"OnScale Volume", "Cell Data", "FeatureIds"});
  const DataPath namesPath({"OnScale Volume", "Material Data", "Material Names"});
  REQUIRE_NOTHROW(imported.getDataRefAs<Int32ArrayType>(idsPath));
  REQUIRE_NOTHROW(imported.getDataRefAs<StringArray>(namesPath));
  const auto& ids = imported.getDataRefAs<Int32ArrayType>(idsPath);
  const auto& names = imported.getDataRefAs<StringArray>(namesPath);
  REQUIRE(RequireTupleCount(ids.getNumberOfTuples()) == 2);
  CHECK(ids[0] == 1);
  CHECK(ids[1] == 5);
  REQUIRE(RequireTupleCount(names.getNumberOfTuples()) == 5);
  CHECK(names[0] == "alpha");
  CHECK(names[1] == "beta");
  CHECK(names[4] == "Phase_5");
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Name batch boundary", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  DataStructure dataStructure = CreateImageDataStructure<uint64>({1, 1, 1}, {1025}, {"unused"});
  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "WriteOnScaleTableFile" / "NameBatchBoundary";
  fs::create_directories(outputPath);
  const WriteOnScaleTableFileFilter filter;
  auto result = filter.execute(dataStructure, CreateArguments(outputPath, "NameBatchBoundary"));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const std::string contents = ReadFile(outputPath / "NameBatchBoundary.flxtbl");
  CHECK(contents.find("name 1025\nPhase_1 Phase_2 ") != std::string::npos);
  CHECK(contents.find("Phase_1023 Phase_1024 Phase_1025 \nmatr 1\n1025") != std::string::npos);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Final name batch at maximum ID", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  constexpr usize k_MaxId = std::numeric_limits<usize>::max();
  const auto batch = onscale_detail::NextNameBatch(k_MaxId - 2, k_MaxId);
  REQUIRE(batch.count == 2);
  CHECK(batch.first_id == k_MaxId - 1);
  CHECK(batch.first_id + (batch.count - 1) == k_MaxId);
  CHECK(onscale_detail::NextNameBatch(k_MaxId, k_MaxId).count == 0);
  CHECK(onscale_detail::NameProgress(1, 3) == 3333);
  CHECK(onscale_detail::NameProgress(k_MaxId - 1, k_MaxId) < onscale_detail::k_ProgressScale);
  CHECK(onscale_detail::NameProgress(k_MaxId, k_MaxId) == onscale_detail::k_ProgressScale);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Cancel large phase name output", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  const uint64 maxId = GENERATE(uint64{2000000000}, static_cast<uint64>(std::numeric_limits<usize>::max()));
  DataStructure dataStructure = CreateImageDataStructure<uint64>({1, 1, 1}, {maxId}, {"unused"});
  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "WriteOnScaleTableFile" / "CancelPhaseNames";
  fs::create_directories(outputPath);
  const fs::path outputFile = outputPath / "CancelPhaseNames.flxtbl";
  {
    std::ofstream existing(outputFile, std::ios::binary | std::ios::trunc);
    REQUIRE(existing.is_open());
    existing << "existing output";
    REQUIRE(existing.good());
  }

  std::atomic_bool shouldCancel{false};
  bool sawCount = false;
  bool sawProgress = false;
  const IFilter::MessageHandler handler{[&](const IFilter::Message& message) {
    if(message.message == fmt::format("Writing {} OnScale phase names...", maxId))
    {
      sawCount = true;
    }
    if(message.progress >= 0 && message.message.find("Writing OnScale phase names") != std::string::npos)
    {
      sawProgress = true;
      shouldCancel = true;
    }
  }};
  const WriteOnScaleTableFileFilter filter;
  auto result = filter.execute(dataStructure, CreateArguments(outputPath, "CancelPhaseNames"), nullptr, handler, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  CHECK(sawCount);
  CHECK(sawProgress);
  CHECK(ReadFile(outputFile) == "existing output");
  for(const auto& entry : fs::directory_iterator(outputPath))
  {
    CHECK(entry.path() == outputFile);
  }
  CHECK(fs::remove(outputFile));
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Disk-backed phase name output", "[SimplnxCore][WriteOnScaleTableFileFilter][.OocStoreContract]")
{
  REQUIRE(Application::GetOrCreateInstance() != nullptr);
  REQUIRE(data_store_utilities::GetIOCollection().hasDataStoreCreationFunction("HDF5-OOC"));
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceOutOfCore, 1);
  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "WriteOnScaleTableFile" / "DiskPhaseNames";
  fs::create_directories(outputPath);
  const WriteOnScaleTableFileFilter filter;

  DataStructure sparse = CreateImageDataStructure<uint64>({2, 1, 1}, {1, 5}, {"unused", "alpha", "beta"});
  REQUIRE_NOTHROW(sparse.getDataRefAs<UInt64ArrayType>(k_FeatureIdsPath));
  REQUIRE(sparse.getDataRefAs<UInt64ArrayType>(k_FeatureIdsPath).getDataStoreRef().getDataFormat() == "HDF5-OOC");
  auto sparseResult = filter.execute(sparse, CreateArguments(outputPath, "DiskSparse"));
  SIMPLNX_RESULT_REQUIRE_VALID(sparseResult.result);
  CHECK(ReadFile(outputPath / "DiskSparse.flxtbl").find("name 5\nalpha beta Phase_3 Phase_4 Phase_5 \nmatr 2\n1 5") != std::string::npos);

  const uint64 maxId = static_cast<uint64>(std::numeric_limits<usize>::max());
  DataStructure large = CreateImageDataStructure<uint64>({1, 1, 1}, {maxId}, {"unused"});
  REQUIRE_NOTHROW(large.getDataRefAs<UInt64ArrayType>(k_FeatureIdsPath));
  REQUIRE(large.getDataRefAs<UInt64ArrayType>(k_FeatureIdsPath).getDataStoreRef().getDataFormat() == "HDF5-OOC");
  const fs::path outputFile = outputPath / "DiskCancelled.flxtbl";
  {
    std::ofstream existing(outputFile, std::ios::binary | std::ios::trunc);
    REQUIRE(existing.is_open());
    existing << "existing output";
    REQUIRE(existing.good());
  }
  std::atomic_bool shouldCancel{false};
  bool sawProgress = false;
  const IFilter::MessageHandler handler{[&](const IFilter::Message& message) {
    if(message.progress >= 0 && message.message.find("Writing OnScale phase names") != std::string::npos)
    {
      sawProgress = true;
      shouldCancel = true;
    }
  }};
  auto cancelResult = filter.execute(large, CreateArguments(outputPath, "DiskCancelled"), nullptr, handler, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_INVALID(cancelResult.result);
  CHECK(sawProgress);
  CHECK(ReadFile(outputFile) == "existing output");
  CHECK(fs::remove(outputFile));
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Negative Feature Ids Fail", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure = CreateImageDataStructure<int32>({3, 1, 1}, {1, -1, 2}, {"", "Phase1", "Phase2"});
  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "WriteOnScaleTableFile" / "NegativeIds";
  fs::remove_all(outputPath);
  fs::create_directories(outputPath);
  const fs::path outputFile = outputPath / "OnScale_Negative.flxtbl";

  const WriteOnScaleTableFileFilter filter;
  auto executeResult = filter.execute(dataStructure, CreateArguments(outputPath, "OnScale_Negative"));
  REQUIRE(executeResult.result.invalid());
  REQUIRE(executeResult.result.errors().front().code == -12037);
  REQUIRE(executeResult.result.errors().front().message == "Found 1 negative feature ids in 'Geometry/Cell Data/FeatureIds'. OnScale material indices must be 0 or greater.");
  REQUIRE_FALSE(fs::exists(outputFile));

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: No Positive Feature Ids Warns", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure = CreateImageDataStructure<int32>({3, 1, 1}, {0, 0, 0}, {""});
  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "WriteOnScaleTableFile" / "NoPositiveIds";
  fs::create_directories(outputPath);
  std::vector<IFilter::Message> messages;
  const IFilter::MessageHandler messageHandler{[&messages](const IFilter::Message& message) { messages.push_back(message); }};

  const WriteOnScaleTableFileFilter filter;
  auto executeResult = filter.execute(dataStructure, CreateArguments(outputPath, "OnScale_NoPositive"), nullptr, messageHandler);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const std::string contents = ReadFile(outputPath / "OnScale_NoPositive.flxtbl");
  REQUIRE(contents.find("name 0\n\nmatr 3\n0 0 0") != std::string::npos);
  REQUIRE(std::ranges::any_of(messages, [](const IFilter::Message& message) {
    return message.type == IFilter::Message::Type::Warning && message.message == "No positive feature ids were found in 'Geometry/Cell Data/FeatureIds'; the name section is empty.";
  }));

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Cancel Writes Nothing", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure = CreateImageDataStructure<int32>({2, 3, 4}, std::vector<int32>(24, 1), {"", "Phase1"});
  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "WriteOnScaleTableFile" / "Cancelled";
  fs::remove_all(outputPath);
  fs::create_directories(outputPath);
  std::atomic_bool shouldCancel{true};

  const WriteOnScaleTableFileFilter filter;
  auto executeResult = filter.execute(dataStructure, CreateArguments(outputPath, "OnScale_Cancelled"), nullptr, {}, shouldCancel);
  REQUIRE(executeResult.result.invalid());
  REQUIRE_FALSE(fs::exists(outputPath / "OnScale_Cancelled.flxtbl"));
  REQUIRE(fs::directory_iterator(outputPath) == fs::directory_iterator());

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Cancel During Reorder Writes Nothing", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure = CreateImageDataStructure<int32>({2, 3, 4}, std::vector<int32>(24, 1), {"", "Phase1"});
  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "WriteOnScaleTableFile" / "CancelledDuringReorder";
  fs::remove_all(outputPath);
  fs::create_directories(outputPath);
  std::atomic_bool shouldCancel{false};
  bool receivedRotateMessage = false;
  const IFilter::MessageHandler messageHandler{[&shouldCancel, &receivedRotateMessage](const IFilter::Message& message) {
    if(message.message.find("Rotating Volume || Copying Data Array") != std::string::npos)
    {
      receivedRotateMessage = true;
      shouldCancel = true;
    }
  }};

  const WriteOnScaleTableFileFilter filter;
  auto executeResult = filter.execute(dataStructure, CreateArguments(outputPath, "OnScale_Cancelled_During_Reorder"), nullptr, messageHandler, shouldCancel);
  REQUIRE(executeResult.result.invalid());
  REQUIRE(receivedRotateMessage);
  REQUIRE_FALSE(fs::exists(outputPath / "OnScale_Cancelled_During_Reorder.flxtbl"));
  REQUIRE(fs::directory_iterator(outputPath) == fs::directory_iterator());

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Non Zero Origin", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure = CreateImageDataStructure<int32>({3, 2, 1}, {1, 2, 3, 1, 2, 3}, {"", "Phase1", "Phase2", "Phase3"}, {0.5F, 0.5F, 0.5F}, {1.5F, -2.0F, 0.25F});
  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "WriteOnScaleTableFile" / "NonZeroOrigin";
  fs::create_directories(outputPath);

  const WriteOnScaleTableFileFilter filter;
  auto executeResult = filter.execute(dataStructure, CreateArguments(outputPath, "OnScale_NonZeroOrigin"));
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const std::string contents = ReadFile(outputPath / "OnScale_NonZeroOrigin.flxtbl");
  REQUIRE(contents.find("xcrd 4\n1.50000000E+00 2.00000000E+00 2.50000000E+00 3.00000000E+00\n") != std::string::npos);
  REQUIRE(contents.find("ycrd 3\n-2.00000000E+00 -1.50000000E+00 -1.00000000E+00\n") != std::string::npos);
  REQUIRE(contents.find("zcrd 2\n2.50000000E-01 7.50000000E-01\n") != std::string::npos);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: RectGrid Geometry", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  unit_test::LoadPlugins();

  const std::array<std::vector<float32>, 3> bounds = {{{0.0F, 0.25F, 1.0F, 2.5F}, {0.0F, 0.1F, 0.75F}, {0.0F, 3.25F}}};
  DataStructure dataStructure = CreateRectGridDataStructure<int32>({3, 2, 1}, bounds, {1, 2, 3, 1, 2, 3}, {"", "Phase1", "Phase2", "Phase3"});
  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "WriteOnScaleTableFile" / "RectGrid";
  fs::create_directories(outputPath);

  const WriteOnScaleTableFileFilter filter;
  auto executeResult = filter.execute(dataStructure, CreateArguments(outputPath, "OnScale_RectGrid"));
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const std::string contents = ReadFile(outputPath / "OnScale_RectGrid.flxtbl");
  REQUIRE(contents.find("xcrd 4\n0.00000000E+00 2.50000000E-01 1.00000000E+00 2.50000000E+00\n") != std::string::npos);
  REQUIRE(contents.find("ycrd 3\n0.00000000E+00 1.00000001E-01 7.50000000E-01\n") != std::string::npos);
  REQUIRE(contents.find("zcrd 2\n0.00000000E+00 3.25000000E+00\n") != std::string::npos);
  REQUIRE(contents.find("divisions\n3 2 1\n") != std::string::npos);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Ascending Dims Are Reordered", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  unit_test::LoadPlugins();

  std::vector<int32> featureIds(24);
  std::iota(featureIds.begin(), featureIds.end(), 1);
  std::vector<std::string> phaseNames(25);
  for(usize index = 1; index < phaseNames.size(); index++)
  {
    phaseNames[index] = fmt::format("Phase{}", index);
  }

  DataStructure dataStructure = CreateImageDataStructure<int32>({2, 3, 4}, featureIds, phaseNames);
  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "WriteOnScaleTableFile" / "Reordered";
  fs::create_directories(outputPath);

  const WriteOnScaleTableFileFilter filter;
  auto executeResult = filter.execute(dataStructure, CreateArguments(outputPath, "OnScale_Reordered"));
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  DataStructure expectedDataStructure = CreateImageDataStructure<int32>({2, 3, 4}, featureIds, phaseNames);
  RotateFeatureIds(expectedDataStructure, CreateLegacyYRotationMatrix());

  REQUIRE_NOTHROW(expectedDataStructure.getDataRefAs<Int32ArrayType>(k_FeatureIdsPath));
  const auto& expectedFeatureIds = expectedDataStructure.getDataRefAs<Int32ArrayType>(k_FeatureIdsPath);
  const std::string contents = ReadFile(outputPath / "OnScale_Reordered.flxtbl");
  REQUIRE(contents.find("xcrd 5\n") != std::string::npos);
  REQUIRE(contents.find("ycrd 4\n") != std::string::npos);
  REQUIRE(contents.find("zcrd 3\n") != std::string::npos);
  REQUIRE(contents.find("xcrd 5\n-8.74227774E-11 3.00000003E-03 6.00000005E-03 8.99999961E-03 1.20000001E-02\n") != std::string::npos);
  REQUIRE(contents.find("ycrd 4\n0.00000000E+00 2.00000009E-03 4.00000019E-03 6.00000005E-03\n") != std::string::npos);
  REQUIRE(contents.find("zcrd 3\n-2.00000056E-03 -1.00000051E-03 -4.65661287E-10\n") != std::string::npos);
  REQUIRE(contents.find("divisions\n4 3 2\n") != std::string::npos);
  REQUIRE(ExtractMatrBlock(contents) == CreateMatrBlock(expectedFeatureIds));
  REQUIRE(ExtractMatrBlock(contents) == "2 8 14 20 4 10 16 22 6 12 18 24 1 7 13 19 3 9 15 21 5 11 17 23");

  RequireFeatureIdMultiset(ExtractMatrBlock(contents), featureIds);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
  unit_test::CheckArraysInheritTupleDims(expectedDataStructure);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Reorders Z Then X", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  unit_test::LoadPlugins();

  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "WriteOnScaleTableFile" / "ReorderedZThenX";
  fs::create_directories(outputPath);
  // The legacy filter left-multiplied each rotation, so Rz followed by Rx gives Rx * Rz.
  const Eigen::Matrix3f compositeRotation = CreateLegacyXRotationMatrix() * CreateLegacyZRotationMatrix();
  RequireReorderedExportMatchesRotation({2, 4, 3}, compositeRotation, outputPath, "OnScale_Reordered_ZX");
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Anisotropic Two Axis Reorder Preserves Cells", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope algorithmTestScope(scenario);

  std::vector<int32> featureIds(24);
  std::iota(featureIds.begin(), featureIds.end(), 1);
  DataStructure dataStructure = CreateImageDataStructure<int32>({2, 4, 3}, featureIds, CreateSequentialPhaseNames(24), {0.001F, 0.002F, 0.003F});
  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "WriteOnScaleTableFile" / "AnisotropicTwoAxisReorder";
  fs::remove_all(outputPath);
  fs::create_directories(outputPath);

  const WriteOnScaleTableFileFilter filter;
  auto executeResult = algorithmTestScope.executeFilter(filter, dataStructure, CreateArguments(outputPath, "OnScale_Anisotropic_Two_Axis"));
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  const std::string contents = ReadFile(outputPath / "OnScale_Anisotropic_Two_Axis.flxtbl");
  // Rx * Rz maps (x,y,z) to (-y,-z,x). Dimensions become (4,3,2).
  // Output (i,j,k) samples input (k,3-i,2-j), giving 1+k+2*(3-i)+8*(2-j).
  REQUIRE(contents.find("divisions\n4 3 2\n") != std::string::npos);
  REQUIRE(ExtractMatrBlock(contents) == "23 21 19 17 15 13 11 9 7 5 3 1 24 22 20 18 16 14 12 10 8 6 4 2");
  RequireFeatureIdMultiset(ExtractMatrBlock(contents), featureIds);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Reorders Y Then X", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  unit_test::LoadPlugins();

  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "WriteOnScaleTableFile" / "ReorderedYThenX";
  fs::create_directories(outputPath);
  // The legacy filter left-multiplied each rotation, so Ry followed by Rx gives Rx * Ry.
  const Eigen::Matrix3f compositeRotation = CreateLegacyXRotationMatrix() * CreateLegacyYRotationMatrix();
  RequireReorderedExportMatchesRotation({3, 2, 4}, compositeRotation, outputPath, "OnScale_Reordered_YX");
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: RectGrid Needs Reorder Fails Preflight", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  unit_test::LoadPlugins();

  const std::array<std::vector<float32>, 3> bounds = {{{0.0F, 1.0F}, {0.0F, 1.0F, 2.0F}, {0.0F, 1.0F, 2.0F, 3.0F}}};
  DataStructure dataStructure = CreateRectGridDataStructure<int32>({1, 2, 3}, bounds, {1, 2, 3, 1, 2, 3}, {"", "Phase1", "Phase2", "Phase3"});
  const WriteOnScaleTableFileFilter filter;
  auto preflightResult = filter.preflight(dataStructure, CreateArguments(fs::path(unit_test::k_BinaryTestOutputDir.view()), "RectGrid_Reorder"));
  REQUIRE(preflightResult.output_actions.invalid());

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Selected cell tuple counts", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  unit_test::LoadPlugins();
  const bool rectilinear = GENERATE(false, true);
  const usize tupleCount = GENERATE(usize{3}, usize{4}, usize{5});
  CAPTURE(rectilinear, tupleCount);

  DataStructure dataStructure;
  if(rectilinear)
  {
    const std::array<std::vector<float32>, 3> bounds = {{{0.0F, 1.0F, 2.0F}, {0.0F, 1.0F, 2.0F}, {0.0F, 1.0F}}};
    dataStructure = CreateRectGridDataStructure<int32>({2, 2, 1}, bounds, {1, 2, 3, 1}, {"", "Phase1", "Phase2", "Phase3"});
  }
  else
  {
    dataStructure = CreateImageDataStructure<int32>({2, 2, 1}, {1, 2, 3, 1}, {"", "Phase1", "Phase2", "Phase3"});
  }
  auto* selectedGroupPtr = DataGroup::Create(dataStructure, "Selected");
  REQUIRE(selectedGroupPtr != nullptr);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<IGridGeometry>(k_GeometryPath));
  REQUIRE(dataStructure.setAdditionalParent(dataStructure.getDataRefAs<IGridGeometry>(k_GeometryPath).getId(), selectedGroupPtr->getId()));
  const DataPath geometryPath({"Selected", "Geometry"});
  auto* storageGroupPtr = DataGroup::Create(dataStructure, "Storage");
  REQUIRE(storageGroupPtr != nullptr);
  auto* selectedCellDataPtr = AttributeMatrix::Create(dataStructure, "Cell Data", TupleShapeType({tupleCount}), storageGroupPtr->getId());
  REQUIRE(selectedCellDataPtr != nullptr);
  const DataPath featureIdsPath({"Storage", "Cell Data", "FeatureIds"});
  auto featureIdsStorePtr = data_store_utilities::CreateDataStore<int32>(dataStructure, featureIdsPath, {tupleCount}, {1});
  REQUIRE(Int32ArrayType::Create(dataStructure, "FeatureIds", featureIdsStorePtr, selectedCellDataPtr->getId()) != nullptr);

  const WriteOnScaleTableFileFilter filter;
  Arguments args = CreateArguments(fs::path(unit_test::k_BinaryTestOutputDir.view()), "Tuple_Mismatch");
  args.insertOrAssign(WriteOnScaleTableFileFilter::k_InputGeometryPath_Key, std::make_any<DataPath>(geometryPath));
  args.insertOrAssign(WriteOnScaleTableFileFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(featureIdsPath));
  const auto preflightResult = filter.preflight(dataStructure, args);
  if(tupleCount == 4)
  {
    // The separately stored flat tuple shape is a valid count-only match.
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors().size() == 1);
    const auto& error = preflightResult.output_actions.errors()[0];
    CHECK(error.code == -12024);
    CHECK(error.message.find(featureIdsPath.toString()) != std::string::npos);
    CHECK(error.message.find(geometryPath.toString()) != std::string::npos);
    CHECK(error.message.find(fmt::format("has {} tuples", tupleCount)) != std::string::npos);
    CHECK(error.message.find("has 4 cells") != std::string::npos);
    CHECK(error.message.find("one tuple per geometry cell") != std::string::npos);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEMPLATE_TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: All integer Feature Ids pass preflight", "[SimplnxCore][WriteOnScaleTableFileFilter]", int8, int16, int32, int64, uint8, uint16, uint32,
                   uint64)
{
  unit_test::LoadPlugins();
  DataStructure dataStructure = CreateImageDataStructure<TestType>({2, 2, 1}, {1, 2, 3, 1}, {"", "Phase1", "Phase2", "Phase3"});
  const auto initialPaths = dataStructure.getAllDataPaths();
  const auto args = CreateArguments(fs::path(unit_test::k_BinaryTestOutputDir.view()), "Integer_Preflight");
  IFilter::PreflightResult preflightResult;
  REQUIRE_NOTHROW(preflightResult = WriteOnScaleTableFileFilter().preflight(dataStructure, args));
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  CHECK(dataStructure.getAllDataPaths() == initialPaths);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<StringArray>(k_PhaseNamesPath));
  CHECK(dataStructure.getDataRefAs<StringArray>(k_PhaseNamesPath)[1] == "Phase1");
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Rejects unsupported array kinds before output path checks", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  unit_test::LoadPlugins();
  const bool useStringArray = GENERATE(false, true);
  const bool outputPathIsFile = GENERATE(false, true);
  const bool rectilinear = GENERATE(false, true);
  CAPTURE(useStringArray, outputPathIsFile, rectilinear);
  DataStructure dataStructure;
  if(rectilinear)
  {
    const std::array<std::vector<float32>, 3> bounds = {{{0.0F, 1.0F, 2.0F}, {0.0F, 1.0F, 2.0F}, {0.0F, 1.0F}}};
    dataStructure = CreateRectGridDataStructure<int32>({2, 2, 1}, bounds, {1, 2, 3, 1}, {"", "Phase1", "Phase2", "Phase3"});
  }
  else
  {
    dataStructure = CreateImageDataStructure<int32>({2, 2, 1}, {1, 2, 3, 1}, {"", "Phase1", "Phase2", "Phase3"});
  }
  const DataPath rejectedPath({"RejectedFeatureIds"});
  if(useStringArray)
  {
    REQUIRE(StringArray::CreateWithValues(dataStructure, rejectedPath.getTargetName(), {4}, {"1", "2", "3", "1"}) != nullptr);
  }
  else
  {
    auto* listsPtr = NeighborList<int32>::Create(dataStructure, rejectedPath.getTargetName(), {4});
    REQUIRE(listsPtr != nullptr);
    listsPtr->setLists({{1}, {2}, {3}, {1}});
  }
  const auto uniqueSuffix = std::chrono::high_resolution_clock::now().time_since_epoch().count();
  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / fmt::format("WriteOnScaleTableFile_ArrayKind_{}", uniqueSuffix);
  REQUIRE_FALSE(fs::exists(outputPath));
  if(outputPathIsFile)
  {
    fs::create_directories(outputPath.parent_path());
    std::ofstream output(outputPath);
    REQUIRE(output.is_open());
    output << "Existing regular file";
  }
  auto args = CreateArguments(outputPath, "Rejected_Input");
  args.insertOrAssign(WriteOnScaleTableFileFilter::k_FeatureIdsArrayPath_Key, rejectedPath);
  const auto initialPaths = dataStructure.getAllDataPaths();
  const auto initialNextId = dataStructure.getNextId();
  IFilter::PreflightResult preflightResult;
  REQUIRE_NOTHROW(preflightResult = WriteOnScaleTableFileFilter().preflight(dataStructure, args));
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors().size() == 1);
  const auto& error = preflightResult.output_actions.errors().front();
  CHECK(error.code == filter_parameter::constants::k_ValidateArrayTypeError);
  CHECK(error.message.find(rejectedPath.toString()) != std::string::npos);
  CHECK(error.message.find(useStringArray ? "StringArray" : "NeighborListArray") != std::string::npos);
  CHECK(error.message.find("Select an array of one of these kinds: DataArray") != std::string::npos);
  if(outputPathIsFile)
  {
    CHECK(ReadFile(outputPath) == "Existing regular file");
    fs::remove(outputPath);
  }
  else
  {
    CHECK_FALSE(fs::exists(outputPath));
  }
  CHECK(dataStructure.getAllDataPaths() == initialPaths);
  CHECK(dataStructure.getNextId() == initialNextId);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_FeatureIdsPath));
  CHECK(dataStructure.getDataRefAs<Int32ArrayType>(k_FeatureIdsPath)[0] == 1);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<StringArray>(k_PhaseNamesPath));
  CHECK(dataStructure.getDataRefAs<StringArray>(k_PhaseNamesPath)[1] == "Phase1");
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Rejects a DataArray for Phase Names", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  DataStructure dataStructure = CreateImageDataStructure<int32>({2, 2, 1}, {1, 2, 3, 1}, {"", "Phase1", "Phase2", "Phase3"});
  auto args = CreateArguments(fs::path(unit_test::k_BinaryTestOutputDir.view()), "Rejected_Phase_Names");
  args.insertOrAssign(WriteOnScaleTableFileFilter::k_PhaseNamesArrayPath_Key, k_FeatureIdsPath);

  const auto result = WriteOnScaleTableFileFilter().preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  const auto& error = result.output_actions.errors().front();
  CHECK(error.code == filter_parameter::constants::k_ValidateArrayTypeError);
  CHECK(error.message.find("phase_names_array_path") != std::string::npos);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Empty Phase Names Warns During Preflight", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure = CreateImageDataStructure<int32>({1, 1, 1}, {1}, {});
  const WriteOnScaleTableFileFilter filter;
  auto preflightResult = filter.preflight(dataStructure, CreateArguments(fs::path(unit_test::k_BinaryTestOutputDir.view()), "Empty_Phase_Names"));
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.warnings().size() == 1);
  REQUIRE(preflightResult.output_actions.warnings().front().code == -12038);
  REQUIRE(preflightResult.output_actions.warnings().front().message ==
          "The phase names StringArray 'Geometry/Cell Ensemble Data/PhaseNames' has 0 tuples. Every name will be written as 'Phase_<id>'.");

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Missing Output Directory", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure = CreateImageDataStructure<int32>({1, 1, 1}, {1}, {"", "Phase1"});
  const auto uniqueSuffix = std::chrono::high_resolution_clock::now().time_since_epoch().count();
  const fs::path missingPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / fmt::format("WriteOnScaleTableFile_Missing_{}", uniqueSuffix) / "Nested";
  REQUIRE_FALSE(fs::exists(missingPath.parent_path()));
  REQUIRE_FALSE(fs::exists(missingPath));

  const WriteOnScaleTableFileFilter filter;
  const std::string prefix = "Missing_Output_Directory";
  Arguments args = CreateArguments(missingPath, prefix);
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  REQUIRE(std::count_if(preflightResult.output_actions.warnings().cbegin(), preflightResult.output_actions.warnings().cend(), [](const Warning& warning) { return warning.code == -17; }) == 1);
  REQUIRE_FALSE(fs::exists(missingPath.parent_path()));

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  REQUIRE(fs::is_directory(missingPath));
  REQUIRE(fs::is_regular_file(missingPath / (prefix + ".flxtbl")));

  fs::remove_all(missingPath.parent_path());
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: Output Path Is A File", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure = CreateImageDataStructure<int32>({1, 1, 1}, {1}, {"", "Phase1"});
  const auto uniqueSuffix = std::chrono::high_resolution_clock::now().time_since_epoch().count();
  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / fmt::format("WriteOnScaleTableFile_File_{}", uniqueSuffix);
  fs::create_directories(outputPath.parent_path());
  REQUIRE_FALSE(fs::exists(outputPath));
  {
    std::ofstream output(outputPath);
    REQUIRE(output.is_open());
    output << "Existing regular file";
  }
  REQUIRE(fs::is_regular_file(outputPath));

  const WriteOnScaleTableFileFilter filter;
  Arguments args = CreateArguments(outputPath, "Output_Path_Is_A_File");
  auto preflightResult = filter.preflight(dataStructure, args);
  REQUIRE(preflightResult.output_actions.invalid());
  REQUIRE(preflightResult.output_actions.errors().size() == 1);
  REQUIRE(preflightResult.output_actions.errors().front().code == -12023);

  fs::remove(outputPath);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::WriteOnScaleTableFileFilter: SIMPL Backwards Compatibility", "[SimplnxCore][WriteOnScaleTableFileFilter]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "WriteOnScaleTableFileFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<WriteOnScaleTableFileFilter>::uuid);
  CHECK(args.value<FileSystemPathParameter::ValueType>(WriteOnScaleTableFileFilter::k_OutputPath_Key) == fs::path("/test/path"));
  CHECK(args.value<std::string>(WriteOnScaleTableFileFilter::k_FilePrefix_Key) == "TestPrefix");
  CHECK(args.value<VectorInt32ParameterType::ValueType>(WriteOnScaleTableFileFilter::k_NumKeypoints_Key) == VectorInt32ParameterType::ValueType{3, 4, 5});
  CHECK(args.value<DataPath>(WriteOnScaleTableFileFilter::k_InputGeometryPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<DataPath>(WriteOnScaleTableFileFilter::k_FeatureIdsArrayPath_Key) == DataPath({"DataContainer", "CellData", "FeatureIds"}));
  CHECK(args.value<DataPath>(WriteOnScaleTableFileFilter::k_PhaseNamesArrayPath_Key) == DataPath({"DataContainer", "CellEnsembleData", "PhaseName"}));
}
