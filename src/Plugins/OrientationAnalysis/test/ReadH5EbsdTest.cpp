#include "simplnx/UnitTest/ReaderGeometryTest.hpp"

#include "OrientationAnalysis/Filters/ReadH5EbsdFilter.hpp"
#include "OrientationAnalysis/Filters/RotateEulerRefFrameFilter.hpp"
#include "OrientationAnalysis/OrientationAnalysis_test_dirs.hpp"
#include "OrientationAnalysis/Parameters/ReadH5EbsdFileParameter.h"

#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/Actions/UpdateImageGeomAction.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/Dream3dImportParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/UnitTest/RequireValue.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include "OrientationAnalysis/utilities/EbsdLibFileIdHandle.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5ErrorPrintingGuard.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5IdHandle.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"
#include <EbsdLib/IO/HKL/H5CtfImporter.h>
#include <EbsdLib/IO/TSL/AngConstants.h>
#include <EbsdLib/IO/TSL/H5AngImporter.h>
#include <H5Support/H5Lite.h>
#include <H5Support/H5Utilities.h>

#include <catch2/catch.hpp>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <numbers>
#include <optional>
#include <system_error>

using namespace nx::core;
using namespace nx::core::unit_test;
namespace fs = std::filesystem;
namespace
{
const std::string k_MaterialName("MaterialName");

fs::path WriteHexagonalH5EbsdFixture(bool ang = false, const std::string& fileStem = "read_h5ebsd_hex_selection")
{
  const fs::path outputDir(unit_test::k_BinaryTestOutputDir.view());
  const auto ctfPath = outputDir / (fileStem + ".ctf");
  // The .ctf file is only the import source for the .h5ebsd fixture.
  auto ctfFileGuard = MakeScopeGuard([&ctfPath]() noexcept {
    std::error_code errorCode;
    fs::remove(ctfPath, errorCode);
  });
  {
    std::ofstream file(ctfPath);
    REQUIRE(file.is_open());
    file << "Channel Text File\n"
            "Prj\tHex selection regression\nAuthor\tUnitTest\nJobMode\tGrid\n"
            "XCells\t3\nYCells\t1\nXStep\t1\nYStep\t1\n"
            "AcqE1\t0\nAcqE2\t0\nAcqE3\t0\n"
            "Euler angles refer to Sample Coordinate system (CS0)!\tMag\t2000\tCoverage\t100\tDevice\t0\tKV\t20\tTiltAngle\t70\tTiltAxis\t0\n"
            "Phases\t2\n"
            "2.5;2.5;4.25\t90;90;120\tHexagonal\t9\tHex phase\n"
            "3.625;3.625;3.625\t90;90;90\tCubic\t11\tCubic phase\n"
            "Phase\tX\tY\tBands\tError\tEuler1\tEuler2\tEuler3\tMAD\tBC\tBS\n"
            "1\t0\t0\t7\t0\t30\t45\t60\t0\t100\t100\n"
            "2\t1\t0\t7\t0\t30\t45\t60\t0\t100\t100\n"
            "0\t2\t0\t0\t0\t30\t45\t60\t0\t100\t100\n";
    file.close();
    REQUIRE(file.good());
  }
  const auto h5Path = outputDir / (fileStem + ".h5ebsd");
  const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
  const hid_t fileId = H5Support::H5Utilities::createFile(h5Path.string());
  REQUIRE(fileId >= 0);
  const hdf5::EbsdLibFileIdHandle fileIdHandle{fileId};
  const hdf5::H5ErrorPrintingGuard printingGuard;
  if(ang)
  {
    auto angPath = ctfPath;
    angPath.replace_extension("ang");
    const auto cleanupAng = MakeScopeGuard([&]() noexcept {
      std::error_code ec;
      fs::remove(angPath, ec);
    });
    {
      std::ofstream file(angPath);
      file << R"(# TEM_PIXperUM 1
# x-star 0.5
# y-star 0.5
# z-star 0.5
# WorkingDistance 15
# Phase 1
# MaterialName Nickel
# Formula Ni
# Info
# Symmetry 43
# LatticeConstants 3.52 3.52 3.52 90 90 90
# NumberFamilies 0
# Categories 0 0 0 0 0
# GRID: SqrGrid
# XSTEP: 1
# YSTEP: 1
# NCOLS_ODD: 3
# NCOLS_EVEN: 3
# NROWS: 1
0 0 0 0 0 100 1 1 0 0
0 0 0 1 0 100 1 1 0 0
0 0 0 2 0 100 1 1 0 0
)";
      file.close();
      REQUIRE(file.good());
    }
    auto importer = ebsdlib::H5AngImporter::New();
    REQUIRE(importer->importFile(fileId, 0, angPath.string()) >= 0);
  }
  else
  {
    auto importer = ebsdlib::H5CtfImporter::New();
    REQUIRE(importer->importFile(fileId, 0, ctfPath.string()) >= 0);
    REQUIRE(importer->getErrorCode() == 0);
  }
  namespace H5Lite = H5Support::H5Lite;
  REQUIRE(H5Lite::writeStringDataset(fileId, ebsdlib::H5Ebsd::Manufacturer, ang ? ebsdlib::Ang::Manufacturer : ebsdlib::Ctf::Manufacturer) >= 0);
  REQUIRE(H5Lite::writeScalarDataset<int32>(fileId, ebsdlib::H5Ebsd::ZStartIndex, 0) >= 0);
  REQUIRE(H5Lite::writeScalarDataset<int32>(fileId, ebsdlib::H5Ebsd::ZEndIndex, 0) >= 0);
  REQUIRE(H5Lite::writeScalarDataset<int64>(fileId, ebsdlib::H5Ebsd::XPoints, 3) >= 0);
  REQUIRE(H5Lite::writeScalarDataset<int64>(fileId, ebsdlib::H5Ebsd::YPoints, 1) >= 0);
  for(const auto& name : {ebsdlib::H5Ebsd::XResolution, ebsdlib::H5Ebsd::YResolution, ebsdlib::H5Ebsd::ZResolution})
  {
    REQUIRE(H5Lite::writeScalarDataset<float32>(fileId, name, 1.0F) >= 0);
  }
  REQUIRE(H5Lite::writeScalarDataset<uint32>(fileId, ebsdlib::H5Ebsd::StackingOrder, 0) >= 0);
  for(const auto& name : {ebsdlib::H5Ebsd::SampleTransformationAngle, ebsdlib::H5Ebsd::EulerTransformationAngle})
  {
    REQUIRE(H5Lite::writeScalarDataset<float32>(fileId, name, 0.0F) >= 0);
  }
  for(const auto& name : {ebsdlib::H5Ebsd::SampleTransformationAxis, ebsdlib::H5Ebsd::EulerTransformationAxis})
  {
    REQUIRE(H5Lite::writeVectorDataset<float32>(fileId, name, {3}, {0.0F, 0.0F, 1.0F}) >= 0);
  }
  return h5Path;
}

// 189 x 201 points at 0.25 spacing span [0,47.25] x [0,50.25].
// A 180-degree Y rotation negates X and Z: minima are -47.25 and -sliceCount * 0.25.
constexpr usize k_XPoints = 189;
constexpr usize k_YPoints = 201;
constexpr int32 k_FirstSlice = 1;
constexpr int32 k_LastSlice = 2;
constexpr float32 k_Resolution = 0.25F;
constexpr float32 k_XMin = -47.25F;
constexpr float32 k_YMax = 50.25F;
constexpr float32 k_Zero = 0.0F;
constexpr float32 k_OriginTolerance = 1.0e-5F;
constexpr float32 k_EulerRotationDegrees = 90.0F;
constexpr float32 k_SampleRotationDegrees = 180.0F;
constexpr ChoicesParameter::ValueType k_AxisAngleRepresentation = 0;

// RotateSampleRefFrame lives in SimplnxCore, so the test addresses it through the filter list
// with the same handle and argument keys that ReadH5Ebsd uses.
constexpr StringLiteralType k_SimplnxCorePluginId = "05cc618b-781f-4ac0-b9ac-43f26ce1854f";
constexpr StringLiteralType k_RotateSampleRefFrameFilterId = "d2451dc1-a5a1-4ac2-a64d-7991669dcffc";
constexpr StringLiteralType k_RotateSelectedImageGeometryPath_Key = "input_image_geometry_path";
constexpr StringLiteralType k_RotateCreatedImageGeometryPath_Key = "output_image_geometry_path";
constexpr StringLiteralType k_RotateRotationAxisAngle_Key = "rotation_axis_angle";
constexpr StringLiteralType k_RotateRotationRepresentation_Key = "rotation_representation_index";
constexpr StringLiteralType k_RotateSliceBySlice_Key = "rotate_slice_by_slice";
constexpr StringLiteralType k_RotateRemoveOriginalGeometry_Key = "remove_original_geometry";
constexpr StringLiteralType k_RotateKeepInputGeometryOrigin_Key = "keep_input_geometry_origin";
constexpr StringLiteralType k_RotateClearFeatureAttributeMatrix_Key = "clear_feature_attribute_matrix";

template <typename T>
void CompareNumericValues(const IDataArray& generated, const IDataArray& expected, bool bitExact)
{
  CompareDataArrays<T>(generated, expected);
  if(bitExact)
  {
    const auto& generatedStore = generated.getIDataStoreRefAs<AbstractDataStore<T>>();
    const auto& expectedStore = expected.getIDataStoreRefAs<AbstractDataStore<T>>();
    const usize size = generatedStore.getSize();
    auto generatedValues = std::make_unique<T[]>(size);
    auto expectedValues = std::make_unique<T[]>(size);
    const auto generatedCopy = generatedStore.copyIntoBuffer(0, nonstd::span<T>(generatedValues.get(), size));
    SIMPLNX_RESULT_REQUIRE_VALID(generatedCopy);
    const auto expectedCopy = expectedStore.copyIntoBuffer(0, nonstd::span<T>(expectedValues.get(), size));
    SIMPLNX_RESULT_REQUIRE_VALID(expectedCopy);
    REQUIRE(std::memcmp(generatedValues.get(), expectedValues.get(), size * sizeof(T)) == 0);
  }
}

void CompareNumericArrays(const IDataArray& generatedDataArray, const IDataArray& exemplarDataArray, bool bitExact = false)
{
  REQUIRE(generatedDataArray.getDataType() == exemplarDataArray.getDataType());
  if(bitExact)
  {
    REQUIRE(generatedDataArray.getTupleShape().copyDimensions() == exemplarDataArray.getTupleShape().copyDimensions());
    REQUIRE(generatedDataArray.getComponentShape() == exemplarDataArray.getComponentShape());
  }
  switch(generatedDataArray.getDataType())
  {
  case DataType::boolean: {
    CompareNumericValues<bool>(generatedDataArray, exemplarDataArray, bitExact);
    break;
  }
  case DataType::int8: {
    CompareNumericValues<int8>(generatedDataArray, exemplarDataArray, bitExact);
    break;
  }
  case DataType::int16: {
    CompareNumericValues<int16>(generatedDataArray, exemplarDataArray, bitExact);
    break;
  }
  case DataType::int32: {
    CompareNumericValues<int32>(generatedDataArray, exemplarDataArray, bitExact);
    break;
  }
  case DataType::int64: {
    CompareNumericValues<int64>(generatedDataArray, exemplarDataArray, bitExact);
    break;
  }
  case DataType::uint8: {
    CompareNumericValues<uint8>(generatedDataArray, exemplarDataArray, bitExact);
    break;
  }
  case DataType::uint16: {
    CompareNumericValues<uint16>(generatedDataArray, exemplarDataArray, bitExact);
    break;
  }
  case DataType::uint32: {
    CompareNumericValues<uint32>(generatedDataArray, exemplarDataArray, bitExact);
    break;
  }
  case DataType::uint64: {
    CompareNumericValues<uint64>(generatedDataArray, exemplarDataArray, bitExact);
    break;
  }
  case DataType::float32: {
    CompareNumericValues<float32>(generatedDataArray, exemplarDataArray, bitExact);
    break;
  }
  case DataType::float64: {
    CompareNumericValues<float64>(generatedDataArray, exemplarDataArray, bitExact);
    break;
  }
  default: {
    throw std::runtime_error("Invalid DataType");
  }
  }
}

Arguments SmallArchiveArguments(int32 endSlice, bool useRecommendedTransform)
{
  ReadH5EbsdFileParameter::ValueType input;
  input.input_file_path = fmt::format("{}/6_5_h5ebsd_exemplar/6_5_h5ebsd_exemplar.h5ebsd", unit_test::k_TestFilesDir);
  input.start_slice = k_FirstSlice;
  input.end_slice = endSlice;
  input.euler_representation = ebsdlib::AngleRepresentation::Radians;
  input.selected_array_names = {constants::k_ConfidenceIndex, constants::k_EulerAngles, constants::k_Fit,        constants::k_ImageQuality,
                                constants::k_Phases,          constants::k_SEMSignal,   ebsdlib::Ang::XPosition, ebsdlib::Ang::YPosition};
  input.use_recommended_transform = useRecommendedTransform;
  Arguments args;
  args.insertOrAssign(ReadH5EbsdFilter::k_ReadH5EbsdParameter_Key, std::make_any<ReadH5EbsdFileParameter::ValueType>(input));
  args.insertOrAssign(ReadH5EbsdFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(constants::k_DataContainerPath));
  args.insertOrAssign(ReadH5EbsdFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(constants::k_CellData));
  args.insertOrAssign(ReadH5EbsdFilter::k_CellEnsembleAttributeMatrixName_Key, std::make_any<std::string>(constants::k_EnsembleAttributeMatrix));
  return args;
}

const ImageGeom& GetImageGeometry(const DataStructure& dataStructure)
{
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(constants::k_DataContainerPath));
  return dataStructure.getDataRefAs<ImageGeom>(constants::k_DataContainerPath);
}

void CheckRotatedGeometry(const ImageGeom& geometry, usize sliceCount)
{
  const SizeVec3Type expectedDims = {k_XPoints, k_YPoints, sliceCount};
  const FloatVec3Type expectedSpacing = {k_Resolution, k_Resolution, k_Resolution};
  const FloatVec3Type expectedMin = {k_XMin, k_Zero, -static_cast<float32>(sliceCount) * k_Resolution};
  const FloatVec3Type expectedMax = {k_Zero, k_YMax, k_Zero};
  CHECK(geometry.getDimensions() == expectedDims);
  CHECK(geometry.getSpacing() == expectedSpacing);
  const auto origin = geometry.getOrigin();
  const auto bounds = geometry.getBoundingBoxf();
  INFO(fmt::format("Observed origin: [{:.9g}, {:.9g}, {:.9g}]", origin[0], origin[1], origin[2]));
  for(usize axis = 0; axis < expectedMin.size(); ++axis)
  {
    CAPTURE(axis);
    CHECK(origin[axis] == Approx(expectedMin[axis]).epsilon(0).margin(k_OriginTolerance));
    CHECK(bounds.getMinPoint()[axis] == Approx(expectedMin[axis]).epsilon(0).margin(k_OriginTolerance));
    CHECK(bounds.getMaxPoint()[axis] == Approx(expectedMax[axis]).epsilon(0).margin(k_OriginTolerance));
  }
}

void ApplyExplicitTransforms(DataStructure& dataStructure)
{
  RotateEulerRefFrameFilter eulerFilter;
  Arguments eulerArgs;
  eulerArgs.insertOrAssign(RotateEulerRefFrameFilter::k_EulerAnglesArrayPath_Key, std::make_any<DataPath>(constants::k_CellAttributeMatrix.createChildPath(constants::k_EulerAngles)));
  eulerArgs.insertOrAssign(RotateEulerRefFrameFilter::k_RotationAxisAngle_Key, std::make_any<VectorFloat32ParameterType::ValueType>({0.0F, 0.0F, 1.0F, k_EulerRotationDegrees}));
  const auto eulerResult = eulerFilter.execute(dataStructure, eulerArgs);
  SIMPLNX_RESULT_REQUIRE_VALID(eulerResult.result);

  const auto pluginId = unit_test::RequireValue(Uuid::FromString(k_SimplnxCorePluginId.str()));
  const auto filterId = unit_test::RequireValue(Uuid::FromString(k_RotateSampleRefFrameFilterId.str()));
  auto sampleFilter = Application::Instance()->getFilterList()->createFilter(FilterHandle(filterId, pluginId));
  REQUIRE(sampleFilter != nullptr);
  Arguments sampleArgs;
  sampleArgs.insertOrAssign(k_RotateClearFeatureAttributeMatrix_Key, std::make_any<bool>(false));
  sampleArgs.insertOrAssign(k_RotateSelectedImageGeometryPath_Key, std::make_any<DataPath>(constants::k_DataContainerPath));
  sampleArgs.insertOrAssign(k_RotateCreatedImageGeometryPath_Key, std::make_any<DataPath>(constants::k_DataContainerPath));
  sampleArgs.insertOrAssign(k_RotateRotationAxisAngle_Key, std::make_any<VectorFloat32ParameterType::ValueType>({0.0F, 1.0F, 0.0F, k_SampleRotationDegrees}));
  sampleArgs.insertOrAssign(k_RotateRotationRepresentation_Key, std::make_any<ChoicesParameter::ValueType>(k_AxisAngleRepresentation));
  sampleArgs.insertOrAssign(k_RotateSliceBySlice_Key, std::make_any<bool>(true));
  sampleArgs.insertOrAssign(k_RotateRemoveOriginalGeometry_Key, std::make_any<bool>(true));
  sampleArgs.insertOrAssign(k_RotateKeepInputGeometryOrigin_Key, std::make_any<bool>(false));
  const auto sampleResult = sampleFilter->execute(dataStructure, sampleArgs);
  SIMPLNX_RESULT_REQUIRE_VALID(sampleResult.result);
}

void CompareImportedArrays(const DataStructure& automatic, const DataStructure& manual)
{
  for(const auto& groupPath : {constants::k_CellAttributeMatrix, constants::k_CellEnsembleAttributeMatrixPath})
  {
    REQUIRE_NOTHROW(automatic.getDataRefAs<AttributeMatrix>(groupPath));
    REQUIRE_NOTHROW(manual.getDataRefAs<AttributeMatrix>(groupPath));
    const auto& automaticGroup = automatic.getDataRefAs<AttributeMatrix>(groupPath);
    const auto& manualGroup = manual.getDataRefAs<AttributeMatrix>(groupPath);
    REQUIRE(automaticGroup.getSize() == manualGroup.getSize());
    for(const auto& [id, child] : automaticGroup)
    {
      const auto arrayPath = groupPath.createChildPath(child->getName());
      INFO(arrayPath.toString());
      if(child->getName() == k_MaterialName)
      {
        REQUIRE_NOTHROW(automatic.getDataRefAs<StringArray>(arrayPath));
        REQUIRE_NOTHROW(manual.getDataRefAs<StringArray>(arrayPath));
        CompareStringArrays(automatic.getDataRefAs<StringArray>(arrayPath), manual.getDataRefAs<StringArray>(arrayPath));
        continue;
      }
      REQUIRE_NOTHROW(automatic.getDataRefAs<IDataArray>(arrayPath));
      REQUIRE_NOTHROW(manual.getDataRefAs<IDataArray>(arrayPath));
      CompareNumericArrays(automatic.getDataRefAs<IDataArray>(arrayPath), manual.getDataRefAs<IDataArray>(arrayPath), true);
    }
  }
}
} // namespace

TEST_CASE("OrientationAnalysis::ReadH5Ebsd: HKL hex correction is independent of phase selection", "[OrientationAnalysis][ReadH5Ebsd]")
{
  unit_test::LoadPlugins();
  const auto inputPath = WriteHexagonalH5EbsdFixture();
  auto inputFileGuard = MakeScopeGuard([&inputPath]() noexcept {
    std::error_code errorCode;
    fs::remove(inputPath, errorCode);
  });
  const bool convertToRadians = GENERATE(true, false);
  CAPTURE(convertToRadians);
  // Hand calculation: only phase 1 is hexagonal, so phi2 is 60 + 30 = 90 degrees.
  // The cubic and unindexed cells keep 60 degrees. Other channels keep 30 and 45 degrees.
  constexpr float64 k_Pi = std::numbers::pi;
  const std::array<float64, 9> expectedRadians = {k_Pi / 6, k_Pi / 4, k_Pi / 2, k_Pi / 6, k_Pi / 4, k_Pi / 3, k_Pi / 6, k_Pi / 4, k_Pi / 3};
  const std::array<float64, 9> expectedDegrees = {30, 45, 90, 30, 45, 60, 30, 45, 60};
  const auto& expected = convertToRadians ? expectedRadians : expectedDegrees;
  std::array<float32, 9> eulersOnly = {};
  for(const auto& selection : std::vector<std::vector<std::string>>{{constants::k_EulerAngles}, {constants::k_EulerAngles, constants::k_Phases}, {constants::k_Phases}})
  {
    CAPTURE(selection);
    const bool hasEuler = selection.front() == constants::k_EulerAngles;
    const bool hasPhases = selection.back() == constants::k_Phases;
    ReadH5EbsdFileParameter::ValueType input;
    input.input_file_path = inputPath.string();
    input.start_slice = 0;
    input.end_slice = 0;
    input.euler_representation = ebsdlib::AngleRepresentation::Degrees;
    input.use_recommended_transform = convertToRadians;
    input.selected_array_names = selection;
    Arguments args;
    args.insertOrAssign(ReadH5EbsdFilter::k_ReadH5EbsdParameter_Key, std::make_any<ReadH5EbsdFileParameter::ValueType>(input));
    args.insertOrAssign(ReadH5EbsdFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(constants::k_DataContainerPath));
    args.insertOrAssign(ReadH5EbsdFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(constants::k_CellData));
    args.insertOrAssign(ReadH5EbsdFilter::k_CellEnsembleAttributeMatrixName_Key, std::make_any<std::string>(constants::k_EnsembleAttributeMatrix));
    ReadH5EbsdFilter filter;
    DataStructure dataStructure;
    const auto preflight = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
    // Two phases in the header plus the reserved phase-zero row.
    const auto checkEnsemble = [](const DataStructure& snapshot) {
      const auto& ensemble = unit_test::GetRequiredData<AttributeMatrix>(snapshot, constants::k_CellEnsembleAttributeMatrixPath);
      REQUIRE(ensemble.getShape().copyDimensions() == ShapeType{3});
      REQUIRE(ensemble.getSize() == 3);
      for(const auto& [id, child] : ensemble)
      {
        const auto* arrayPtr = dynamic_cast<const IArray*>(child.get());
        REQUIRE(arrayPtr != nullptr);
        CHECK(arrayPtr->getTupleShape().compareShape(ensemble.getShape()) == ShapeComparison::Equal);
      }
    };
    DataStructure preview(dataStructure);
    const auto applied = preflight.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
    SIMPLNX_RESULT_REQUIRE_VALID(applied);
    checkEnsemble(preview);
    const auto result = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    checkEnsemble(dataStructure);
    const auto eulerPath = constants::k_CellAttributeMatrix.createChildPath(constants::k_EulerAngles);
    const auto phasePath = constants::k_CellAttributeMatrix.createChildPath(constants::k_Phases);
    CHECK(dataStructure.containsData(eulerPath) == hasEuler);
    CHECK(dataStructure.containsData(phasePath) == hasPhases);
    if(hasEuler)
    {
      REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(eulerPath));
      const auto& eulers = dataStructure.getDataRefAs<Float32ArrayType>(eulerPath);
      REQUIRE(eulers.getSize() == expected.size());
      std::array<float32, 9> values = {};
      const auto copyResult = eulers.getDataStoreRef().copyIntoBuffer(0, nonstd::span<float32>(values));
      SIMPLNX_RESULT_REQUIRE_VALID(copyResult);
      for(usize i = 0; i < values.size(); ++i)
      {
        CAPTURE(i);
        CHECK(values[i] == Approx(expected[i]).epsilon(0).margin(1.0e-6));
      }
      if(hasPhases)
      {
        CHECK(values == eulersOnly);
      }
      else
      {
        eulersOnly = values;
      }
    }
    if(hasPhases)
    {
      REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(phasePath));
      const auto& phases = dataStructure.getDataRefAs<Int32ArrayType>(phasePath);
      REQUIRE(phases.getSize() == 3);
      std::array<int32, 3> values = {};
      const auto copyResult = phases.getDataStoreRef().copyIntoBuffer(0, nonstd::span<int32>(values));
      SIMPLNX_RESULT_REQUIRE_VALID(copyResult);
      CHECK(values == std::array<int32, 3>{1, 2, 0});
    }
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("OrientationAnalysis::ReadH5Ebsd: Valid filter execution", "[OrientationAnalysis][ReadH5Ebsd]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel1(nx::core::unit_test::k_TestFilesDir, "Small_IN100_dream3d_v3.tar.gz", "Small_IN100.dream3d");

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "Small_IN100_h5ebsd.tar.gz", "Small_IN100.h5ebsd");

  auto exemplarFilePath = fs::path(fmt::format("{}/Small_IN100.dream3d", unit_test::k_TestFilesDir));
  DataStructure exemplarDataStructure = LoadDataStructure(exemplarFilePath);

  DataStructure dataStructure;
  {
    ReadH5EbsdFilter filter;
    Arguments args;

    ReadH5EbsdFileParameter::ValueType h5ebsdParamVal;
    h5ebsdParamVal.input_file_path = fmt::format("{}/Small_IN100.h5ebsd", unit_test::k_TestFilesDir);
    h5ebsdParamVal.start_slice = 1;
    h5ebsdParamVal.end_slice = 117;
    h5ebsdParamVal.euler_representation = ebsdlib::AngleRepresentation::Radians;
    h5ebsdParamVal.selected_array_names = {ebsdlib::Ang::ConfidenceIndex, constants::k_EulerAngles, ebsdlib::Ang::Fit, ebsdlib::Ang::ImageQuality, constants::k_Phases, ebsdlib::Ang::SEMSignal};
    h5ebsdParamVal.use_recommended_transform = true;

    args.insertOrAssign(ReadH5EbsdFilter::k_ReadH5EbsdParameter_Key, std::make_any<ReadH5EbsdFileParameter::ValueType>(h5ebsdParamVal));
    args.insertOrAssign(ReadH5EbsdFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(constants::k_DataContainerPath));
    args.insertOrAssign(ReadH5EbsdFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(constants::k_CellData));
    args.insertOrAssign(ReadH5EbsdFilter::k_CellEnsembleAttributeMatrixName_Key, std::make_any<std::string>(constants::k_EnsembleAttributeMatrix));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/read_h5ebsd_test.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif

  {
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(constants::k_CellAttributeMatrix));
    auto& cellDataGroup = dataStructure.getDataRefAs<AttributeMatrix>(constants::k_CellAttributeMatrix);
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(constants::k_CellEnsembleAttributeMatrixPath));
    auto& cellEnsembleDataGroup = dataStructure.getDataRefAs<AttributeMatrix>(constants::k_CellEnsembleAttributeMatrixPath);
    std::vector<DataPath> selectedArrays;

    for(auto& child : cellDataGroup)
    {
      selectedArrays.push_back(constants::k_CellAttributeMatrix.createChildPath(child.second->getName()));
    }
    for(auto& child : cellEnsembleDataGroup)
    {
      selectedArrays.push_back(constants::k_CellEnsembleAttributeMatrixPath.createChildPath(child.second->getName()));
    }

    for(const auto& arrayPath : selectedArrays)
    {
      if(arrayPath.getTargetName() == ::k_MaterialName)
      {
        // MaterialName is a StringArray. The numeric-array switch cannot
        // compare it.
        continue;
      }
      REQUIRE_NOTHROW(dataStructure.getDataRefAs<IDataArray>(arrayPath));
      const auto& generatedDataArray = dataStructure.getDataRefAs<IDataArray>(arrayPath);
      DataType type = generatedDataArray.getDataType();
      REQUIRE_NOTHROW(exemplarDataStructure.getDataRefAs<IDataArray>(arrayPath));
      auto& exemplarDataArray = exemplarDataStructure.getDataRefAs<IDataArray>(arrayPath);
      DataType exemplarType = exemplarDataArray.getDataType();

      if(type != exemplarType)
      {
        std::cout << fmt::format("DataArray {} and {} do not have the same type: {} vs {}. Data Will not be compared.", generatedDataArray.getName(), exemplarDataArray.getName(),
                                 fmt::underlying(type), fmt::underlying(exemplarType))
                  << '\n';
        continue;
      }

      CompareNumericArrays(generatedDataArray, exemplarDataArray);
    }
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ReadH5EbsdFilter: SIMPL Backwards Compatibility", "[OrientationAnalysis][ReadH5EbsdFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ReadH5EbsdFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ReadH5EbsdFilter>::uuid);
  CHECK(args.value<DataPath>(ReadH5EbsdFilter::k_CreatedImageGeometryPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<std::string>(ReadH5EbsdFilter::k_CellAttributeMatrixName_Key) == "TestName");
  CHECK(args.value<std::string>(ReadH5EbsdFilter::k_CellEnsembleAttributeMatrixName_Key) == "TestName");

  const auto h5EbsdValue = args.value<ReadH5EbsdFileParameter::ValueType>(ReadH5EbsdFilter::k_ReadH5EbsdParameter_Key);
  CHECK(h5EbsdValue.input_file_path == "/test/path/file.h5ebsd");
  CHECK(h5EbsdValue.start_slice == 0);
  CHECK(h5EbsdValue.end_slice == 10);
  CHECK(h5EbsdValue.use_recommended_transform == true);
  CHECK(h5EbsdValue.selected_array_names == std::vector<std::string>{"Confidence Index", "Image Quality"});
}

TEST_CASE("OrientationAnalysis::ReadH5Ebsd: Single sample rotation origin", "[OrientationAnalysis][ReadH5Ebsd]")
{
  unit_test::LoadPlugins();
  const TestFileSentinel sentinel(unit_test::k_TestFilesDir, "6_5_h5ebsd_exemplar.tar.gz", "6_5_h5ebsd_exemplar");
  const int32 endSlice = GENERATE(k_FirstSlice, k_LastSlice);
  CAPTURE(endSlice);
  const auto args = SmallArchiveArguments(endSlice, true);
  ReadH5EbsdFilter filter;
  DataStructure dataStructure;
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  std::optional<FloatVec3Type> preflightOrigin;
  for(const auto& action : preflightResult.output_actions.value().actions)
  {
    if(const auto* updatePtr = dynamic_cast<const UpdateImageGeomAction*>(action.get()); updatePtr != nullptr)
    {
      REQUIRE(updatePtr->path() == constants::k_DataContainerPath);
      REQUIRE(updatePtr->origin().has_value());
      preflightOrigin = updatePtr->origin();
    }
  }
  const auto& expectedOrigin = unit_test::RequireValue(preflightOrigin);
  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  const auto& geometry = GetImageGeometry(dataStructure);
  CheckRotatedGeometry(geometry, static_cast<usize>(endSlice));
  CHECK(geometry.getOrigin() == expectedOrigin);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ReadH5Ebsd: Automatic and explicit transformations agree", "[OrientationAnalysis][ReadH5Ebsd]")
{
  unit_test::LoadPlugins();
  const TestFileSentinel sentinel(unit_test::k_TestFilesDir, "6_5_h5ebsd_exemplar.tar.gz", "6_5_h5ebsd_exemplar");
  const int32 endSlice = GENERATE(k_FirstSlice, k_LastSlice);
  CAPTURE(endSlice);
  ReadH5EbsdFilter filter;
  DataStructure automatic;
  const auto automaticResult = filter.execute(automatic, SmallArchiveArguments(endSlice, true));
  SIMPLNX_RESULT_REQUIRE_VALID(automaticResult.result);
  DataStructure manual;
  const auto manualResult = filter.execute(manual, SmallArchiveArguments(endSlice, false));
  SIMPLNX_RESULT_REQUIRE_VALID(manualResult.result);
  const FloatVec3Type untransformedOrigin = {k_Zero, k_Zero, k_Zero};
  REQUIRE(GetImageGeometry(manual).getOrigin() == untransformedOrigin);
  ApplyExplicitTransforms(manual);
  const auto& automaticGeometry = GetImageGeometry(automatic);
  const auto& manualGeometry = GetImageGeometry(manual);
  CheckRotatedGeometry(manualGeometry, static_cast<usize>(endSlice));
  CHECK(automaticGeometry.getOrigin() == manualGeometry.getOrigin());
  CHECK(automaticGeometry.getDimensions() == manualGeometry.getDimensions());
  CHECK(automaticGeometry.getSpacing() == manualGeometry.getSpacing());
  CompareImportedArrays(automatic, manual);
  unit_test::CheckArraysInheritTupleDims(automatic);
  unit_test::CheckArraysInheritTupleDims(manual);
}

TEST_CASE("OrientationAnalysis::ReadH5EbsdFilter: override origin and spacing", "[OrientationAnalysis][ReadH5Ebsd]")
{
  const unit_test::TestFileSentinel archive(unit_test::k_TestFilesDir, "Small_IN100_h5ebsd.tar.gz", "Small_IN100.h5ebsd");
  ReadH5EbsdFileParameter::ValueType input;
  input.input_file_path = fmt::format("{}/Small_IN100.h5ebsd", unit_test::k_TestFilesDir);
  input.start_slice = 1;
  input.end_slice = 2;
  input.euler_representation = ebsdlib::AngleRepresentation::Radians;
  input.selected_array_names = {constants::k_EulerAngles, constants::k_Phases};
  input.use_recommended_transform = false;
  Arguments args;
  const DataPath geometry({"Override H5EBSD"});
  args.insertOrAssign(ReadH5EbsdFilter::k_ReadH5EbsdParameter_Key, input);
  args.insertOrAssign(ReadH5EbsdFilter::k_CreatedImageGeometryPath_Key, geometry);
  unit_test::SetReaderGeometryOverrides(args, {4, -3, 8}, {2, 3, 4});
  unit_test::RequireReaderGeometryExecution(ReadH5EbsdFilter{}, args, geometry, {4, -3, 8}, {2, 3, 4});
}

TEST_CASE("OrientationAnalysis::ReadH5Ebsd: HeaderValidation", "[OrientationAnalysis][ReadH5Ebsd]")
{
  unit_test::LoadPlugins();
  const std::string field = GENERATE("Max X Points", "Max Y Points", "X Resolution", "Y Resolution", "SampleTransformationAxis", "LaueGroup");
  const auto variant = GENERATE(0, 1, 2, 3);
  CAPTURE(field, variant);
  const fs::path path = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "read_h5ebsd_hex_selection.h5ebsd";
  const auto cleanup = MakeScopeGuard([&]() noexcept {
    std::error_code ec;
    fs::remove(path, ec);
  });
  REQUIRE(WriteHexagonalH5EbsdFixture() == path);
  {
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    const hid_t id = H5Support::H5Utilities::openFile(path.string(), false);
    REQUIRE(id >= 0);
    const hdf5::EbsdLibFileIdHandle idHandle{id};
    const hdf5::H5ErrorPrintingGuard printingGuard;
    if(field == "LaueGroup")
    {
      REQUIRE(H5Ldelete(id, "0/Header/Phases/1/LaueGroup", H5P_DEFAULT) >= 0);
      REQUIRE(H5Support::H5Lite::writeScalarDataset<int32>(id, "0/Header/Phases/1/LaueGroup", 999) >= 0);
    }
    else
    {
      REQUIRE(H5Ldelete(id, field.c_str(), H5P_DEFAULT) >= 0);
      if(field.find("Points") != std::string::npos)
      {
        REQUIRE(H5Support::H5Lite::writeScalarDataset<int64>(id, field, variant % 2 == 0 ? 0 : -1) >= 0);
      }
      else if(field == "SampleTransformationAxis")
      {
        REQUIRE(H5Ldelete(id, ebsdlib::H5Ebsd::SampleTransformationAngle.c_str(), H5P_DEFAULT) >= 0);
        REQUIRE(H5Support::H5Lite::writeScalarDataset<float32>(id, ebsdlib::H5Ebsd::SampleTransformationAngle, 45.0F) >= 0);
        const float32 value = variant % 2 == 0 ? 0.0F : std::numeric_limits<float32>::infinity();
        REQUIRE(H5Support::H5Lite::writeVectorDataset<float32>(id, field, {3}, {value, 0.0F, 0.0F}) >= 0);
      }
      else
      {
        const std::array<float32, 4> values = {0.0F, -1.0F, std::numeric_limits<float32>::quiet_NaN(), std::numeric_limits<float32>::infinity()};
        REQUIRE(H5Support::H5Lite::writeScalarDataset<float32>(id, field, values[variant]) >= 0);
      }
    }
  }
  ReadH5EbsdFileParameter::ValueType input;
  input.input_file_path = path.string();
  input.start_slice = 0;
  input.end_slice = 0;
  input.use_recommended_transform = true;
  Arguments args;
  args.insertOrAssign(ReadH5EbsdFilter::k_ReadH5EbsdParameter_Key, std::make_any<ReadH5EbsdFileParameter::ValueType>(input));
  DataStructure ds;
  ReadH5EbsdFilter filter;
  const auto argsForValidation = args;
  auto result = filter.preflight(ds, argsForValidation).output_actions;
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  const auto executeResult = filter.execute(ds, argsForValidation);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE(executeResult.result.errors()[0].code == result.errors()[0].code);
  int32 expected = -1556;
  if(field == "LaueGroup")
  {
    expected = -67600;
  }
  else if(field.find("Points") != std::string::npos)
  {
    expected = -67601;
  }
  else if(field.find("Axis") != std::string::npos)
  {
    expected = -67603;
  }
  REQUIRE(result.errors()[0].code == expected);
}

TEST_CASE("OrientationAnalysis::ReadH5Ebsd: StructuralValidation slice range", "[OrientationAnalysis][ReadH5Ebsd]")
{
  unit_test::LoadPlugins();
  const bool ang = GENERATE(false, true);
  const int range = GENERATE(0, 1, 2, 3, 4);
  CAPTURE(ang, range);
  const fs::path path = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "read_h5ebsd_hex_selection.h5ebsd";
  const auto cleanup = MakeScopeGuard([&]() noexcept {
    std::error_code ec;
    fs::remove(path, ec);
  });
  REQUIRE(WriteHexagonalH5EbsdFixture(ang) == path);
  ReadH5EbsdFileParameter::ValueType input;
  input.input_file_path = path.string();
  input.start_slice = 0;
  input.end_slice = 0;
  switch(range)
  {
  case 0:
    input.end_slice = 1;
    break;
  case 1:
    input.start_slice = 1;
    break;
  case 2:
    input.end_slice = 2;
    break;
  case 3:
    input.start_slice = -1;
    break;
  default:
    break;
  }
  input.use_recommended_transform = false;
  // The valid range needs one array to read; an empty selection is its own preflight error.
  input.selected_array_names = {constants::k_EulerAngles};
  Arguments args;
  args.insertOrAssign(ReadH5EbsdFilter::k_ReadH5EbsdParameter_Key, std::make_any<ReadH5EbsdFileParameter::ValueType>(input));
  DataStructure ds;
  ReadH5EbsdFilter filter;
  auto result = filter.preflight(ds, args).output_actions;
  if(range == 4)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    return;
  }
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().front().code == (range == 1 ? -2002 : -67614));
}

TEST_CASE("OrientationAnalysis::ReadH5Ebsd: Float normalization axis", "[OrientationAnalysis][ReadH5Ebsd]")
{
  unit_test::LoadPlugins();
  const auto variant = GENERATE(0, 1, 2, 3, 4, 5);
  CAPTURE(variant);
  const fs::path path = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "read_h5ebsd_hex_selection.h5ebsd";
  const auto cleanup = MakeScopeGuard([&]() noexcept {
    std::error_code ec;
    fs::remove(path, ec);
  });
  REQUIRE(WriteHexagonalH5EbsdFixture() == path);
  {
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    const hid_t id = H5Support::H5Utilities::openFile(path.string(), false);
    REQUIRE(id >= 0);
    const hdf5::EbsdLibFileIdHandle idHandle{id};
    const hdf5::H5ErrorPrintingGuard printingGuard;
    REQUIRE(H5Ldelete(id, ebsdlib::H5Ebsd::SampleTransformationAxis.c_str(), H5P_DEFAULT) >= 0);
    REQUIRE(H5Ldelete(id, ebsdlib::H5Ebsd::SampleTransformationAngle.c_str(), H5P_DEFAULT) >= 0);
    REQUIRE(H5Support::H5Lite::writeScalarDataset<float32>(id, ebsdlib::H5Ebsd::SampleTransformationAngle, variant == 5 ? 90.0F : 45.0F) >= 0);
    const std::array<float32, 6> values = {0.0F, std::numeric_limits<float32>::infinity(), 1e-30F, 1e30F, std::numeric_limits<float32>::quiet_NaN(), 2.0F};
    REQUIRE(H5Support::H5Lite::writeVectorDataset<float32>(id, ebsdlib::H5Ebsd::SampleTransformationAxis, {3}, {variant == 5 ? 0.0F : values[variant], 0.0F, variant == 5 ? 2.0F : 0.0F}) >= 0);
  }
  ReadH5EbsdFileParameter::ValueType input;
  input.input_file_path = path.string();
  input.start_slice = 0;
  input.end_slice = 0;
  input.use_recommended_transform = true;
  input.selected_array_names = {constants::k_EulerAngles, constants::k_Phases};
  Arguments args;
  args.insertOrAssign(ReadH5EbsdFilter::k_ReadH5EbsdParameter_Key, std::make_any<ReadH5EbsdFileParameter::ValueType>(input));
  DataStructure ds;
  ReadH5EbsdFilter filter;
  auto result = filter.preflight(ds, args).output_actions;
  if(variant == 5)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    const auto executeResult = filter.execute(ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    unit_test::CheckArraysInheritTupleDims(ds);
    return;
  }
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors()[0].code == -67603);
  const auto executeResult = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE(executeResult.result.errors()[0].code == -67603);
}

TEST_CASE("OrientationAnalysis::ReadH5Ebsd: Child preflight errors", "[OrientationAnalysis][ReadH5Ebsd]")
{
  unit_test::LoadPlugins();
  const TestFileSentinel sentinel(unit_test::k_TestFilesDir, "6_5_h5ebsd_exemplar.tar.gz", "6_5_h5ebsd_exemplar");
  const bool invalidEulerTransform = GENERATE(false, true);
  CAPTURE(invalidEulerTransform);
  const fs::path inputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "read_h5ebsd_invalid_transform.h5ebsd";
  auto inputFileGuard = MakeScopeGuard([&inputPath]() noexcept {
    std::error_code errorCode;
    fs::remove(inputPath, errorCode);
  });
  auto args = SmallArchiveArguments(k_FirstSlice, true);
  auto input = args.value<ReadH5EbsdFileParameter::ValueType>(ReadH5EbsdFilter::k_ReadH5EbsdParameter_Key);
  REQUIRE(fs::copy_file(input.input_file_path, inputPath, fs::copy_options::overwrite_existing));
  {
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    const hid_t fileId = H5Support::H5Utilities::openFile(inputPath.string(), false);
    REQUIRE(fileId >= 0);
    const hdf5::EbsdLibFileIdHandle fileIdHandle{fileId};
    const hdf5::H5ErrorPrintingGuard printingGuard;
    namespace H5Lite = H5Support::H5Lite;
    if(invalidEulerTransform)
    {
      REQUIRE(H5Ldelete(fileId, ebsdlib::H5Ebsd::EulerTransformationAngle.c_str(), H5P_DEFAULT) >= 0);
      REQUIRE(H5Lite::writeScalarDataset<float32>(fileId, ebsdlib::H5Ebsd::EulerTransformationAngle, 45.0F) >= 0);
      REQUIRE(H5Ldelete(fileId, ebsdlib::H5Ebsd::EulerTransformationAxis.c_str(), H5P_DEFAULT) >= 0);
      REQUIRE(H5Lite::writeVectorDataset<float32>(fileId, ebsdlib::H5Ebsd::EulerTransformationAxis, {3}, {0.0F, 0.0F, 0.0F}) >= 0);
    }
    else
    {
      REQUIRE(H5Ldelete(fileId, ebsdlib::H5Ebsd::SampleTransformationAngle.c_str(), H5P_DEFAULT) >= 0);
      REQUIRE(H5Lite::writeScalarDataset<float32>(fileId, ebsdlib::H5Ebsd::SampleTransformationAngle, 45.0F) >= 0);
      REQUIRE(H5Ldelete(fileId, ebsdlib::H5Ebsd::SampleTransformationAxis.c_str(), H5P_DEFAULT) >= 0);
      REQUIRE(H5Lite::writeVectorDataset<float32>(fileId, ebsdlib::H5Ebsd::SampleTransformationAxis, {3}, {0.0F, 0.0F, 1.0F}) >= 0);
    }
  }
  input.input_file_path = inputPath.string();
  args.insertOrAssign(ReadH5EbsdFilter::k_ReadH5EbsdParameter_Key, std::make_any<ReadH5EbsdFileParameter::ValueType>(input));
  ReadH5EbsdFilter filter;
  DataStructure dataStructure;
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE(executeResult.result.errors().size() == 1);
  // RotateEulerRefFrame rejects a zero axis; RotateSampleRefFrame rejects a non-principal rotation.
  CHECK(executeResult.result.errors()[0].code == (invalidEulerTransform ? -96200 : -6850));
}

TEST_CASE("OrientationAnalysis::ReadH5Ebsd: Phase table validation", "[OrientationAnalysis][ReadH5Ebsd]")
{
  unit_test::LoadPlugins();
  const auto inputPath = WriteHexagonalH5EbsdFixture();
  auto inputFileGuard = MakeScopeGuard([&inputPath]() noexcept {
    std::error_code errorCode;
    fs::remove(inputPath, errorCode);
  });

  bool addPhase = false;
  int32 expectedCode = 0;
  std::string expectedText;
  {
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    const hid_t fileId = H5Support::H5Utilities::openFile(inputPath.string(), false);
    REQUIRE(fileId >= 0);
    const hdf5::EbsdLibFileIdHandle fileIdHandle{fileId};
    SECTION("Fewer than six lattice constants")
    {
      REQUIRE(H5Ldelete(fileId, "0/Header/Phases/1/LatticeConstants", H5P_DEFAULT) >= 0);
      REQUIRE(H5Support::H5Lite::writeVectorDataset<float32>(fileId, "0/Header/Phases/1/LatticeConstants", {3}, {2.5F, 2.5F, 4.25F}) >= 0);
      // EbsdLib rejects a LatticeConstants dataset without 6 values (-90350), so the reader returns no phases.
      expectedCode = -50027;
      expectedText = "-90350";
    }
    SECTION("A phase added after preflight changes the entire ensemble table")
    {
      addPhase = true;
    }
    SECTION("Phase index past the phase count")
    {
      REQUIRE(H5Lmove(fileId, "0/Header/Phases/2", fileId, "0/Header/Phases/3", H5P_DEFAULT, H5P_DEFAULT) >= 0);
      expectedCode = -50029;
    }
  }

  ReadH5EbsdFileParameter::ValueType input;
  input.input_file_path = inputPath.string();
  input.start_slice = 0;
  input.end_slice = 0;
  input.euler_representation = ebsdlib::AngleRepresentation::Degrees;
  input.use_recommended_transform = false;
  input.selected_array_names = {constants::k_EulerAngles, constants::k_Phases};
  Arguments args;
  args.insertOrAssign(ReadH5EbsdFilter::k_ReadH5EbsdParameter_Key, std::make_any<ReadH5EbsdFileParameter::ValueType>(input));
  args.insertOrAssign(ReadH5EbsdFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(constants::k_DataContainerPath));
  args.insertOrAssign(ReadH5EbsdFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(constants::k_CellData));
  args.insertOrAssign(ReadH5EbsdFilter::k_CellEnsembleAttributeMatrixName_Key, std::make_any<std::string>(constants::k_EnsembleAttributeMatrix));
  ReadH5EbsdFilter filter;
  DataStructure dataStructure;
  if(addPhase)
  {
    // Update only this test's file when the last ensemble action has been applied.
    bool changed = false;
    const auto& table = constants::k_CellEnsembleAttributeMatrixPath;
    const nod::scoped_connection connection(dataStructure.getSignal().connect([&](DataStructure*, const std::shared_ptr<AbstractDataStructureMessage>&) {
      const auto* matrixPtr = dataStructure.getDataAs<AttributeMatrix>(table);
      if(changed || matrixPtr == nullptr || matrixPtr->getSize() != 3)
      {
        return;
      }
      REQUIRE(RequireTupleCount(matrixPtr->getNumberOfTuples()) == 3);
      const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
      const hid_t fileId = H5Support::H5Utilities::openFile(inputPath.string(), false);
      REQUIRE(fileId >= 0);
      const hdf5::EbsdLibFileIdHandle fileIdHandle{fileId};
      REQUIRE(H5Ocopy(fileId, "0/Header/Phases/2", fileId, "0/Header/Phases/3", H5P_DEFAULT, H5P_DEFAULT) >= 0);
      changed = true;
    }));
    const auto loaded = filter.execute(dataStructure, args);
    REQUIRE(changed);
    SIMPLNX_RESULT_REQUIRE_VALID(loaded.result);
    const auto& ensemble = unit_test::GetRequiredData<AttributeMatrix>(dataStructure, table);
    CHECK(RequireTupleCount(ensemble.getNumberOfTuples()) == 4);
    unit_test::CheckArraysInheritTupleDims(dataStructure);
    return;
  }
  if(expectedCode == -50029)
  {
    // Preflight reads the phase table and rejects the index before execute allocates the Ensemble arrays.
    const auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors()[0].code == expectedCode);
  }
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors()[0].code == expectedCode);
  CHECK_THAT(result.result.errors()[0].message, Catch::Matchers::Contains(expectedText));
}

TEST_CASE("OrientationAnalysis::ReadH5Ebsd: Selected array missing from some or all selected slices", "[OrientationAnalysis][ReadH5Ebsd]")
{
  // Remove Fit from slice 2 only. Slices 1 and 2 then hold Fit in some but not all of the selected slices; slice 2 alone
  // holds no Fit at all.
  const unit_test::TestFileSentinel testDataSentinel(unit_test::k_TestFilesDir, "Small_IN100_h5ebsd.tar.gz", "Small_IN100.h5ebsd");
  const auto sourceFile = fs::path(fmt::format("{}/Small_IN100.h5ebsd", unit_test::k_TestFilesDir));
  const auto inputFile = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ReadH5Ebsd_MissingFit.h5ebsd";
  fs::copy_file(sourceFile, inputFile, fs::copy_options::overwrite_existing);
  auto removeInputFile = MakeScopeGuard([&inputFile]() noexcept {
    std::error_code errorCode;
    fs::remove(inputFile, errorCode);
  });
  {
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    const hdf5::FileIdHandle fileIdHandle{H5Fopen(inputFile.string().c_str(), H5F_ACC_RDWR, H5P_DEFAULT)};
    REQUIRE(fileIdHandle.isValid());
    const hid_t fileId = fileIdHandle.get();
    const hdf5::H5ErrorPrintingGuard printingGuard;
    const std::string datasetPath = fmt::format("/2/Data/{}", ebsdlib::Ang::Fit);
    REQUIRE(H5Ldelete(fileId, datasetPath.c_str(), H5P_DEFAULT) >= 0);
  }

  ReadH5EbsdFileParameter::ValueType input;
  input.input_file_path = inputFile.string();
  input.euler_representation = ebsdlib::AngleRepresentation::Radians;
  input.use_recommended_transform = false;
  input.selected_array_names = {ebsdlib::Ang::ConfidenceIndex, constants::k_EulerAngles, ebsdlib::Ang::Fit, ebsdlib::Ang::ImageQuality, constants::k_Phases, ebsdlib::Ang::SEMSignal};

  ReadH5EbsdFilter filter;
  DataStructure dataStructure;
  Arguments args;
  args.insertOrAssign(ReadH5EbsdFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(constants::k_DataContainerPath));
  args.insertOrAssign(ReadH5EbsdFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(constants::k_CellData));
  args.insertOrAssign(ReadH5EbsdFilter::k_CellEnsembleAttributeMatrixName_Key, std::make_any<std::string>(constants::k_EnsembleAttributeMatrix));

  SECTION("Missing from some selected slices")
  {
    input.start_slice = 1;
    input.end_slice = 2;
    args.insertOrAssign(ReadH5EbsdFilter::k_ReadH5EbsdParameter_Key, std::make_any<ReadH5EbsdFileParameter::ValueType>(input));

    const auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors()[0].code == -67503);
    CHECK_THAT(preflightResult.output_actions.errors()[0].message, Catch::Matchers::Contains("'Fit' array is missing from 1 of the 2 selected slices"));
    CHECK_THAT(preflightResult.output_actions.errors()[0].message, Catch::Matchers::Contains("The first slice without it is 2."));
  }
  SECTION("Missing from every selected slice")
  {
    input.start_slice = 2;
    input.end_slice = 2;
    args.insertOrAssign(ReadH5EbsdFilter::k_ReadH5EbsdParameter_Key, std::make_any<ReadH5EbsdFileParameter::ValueType>(input));

    const auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.warnings().empty());

    const auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    const DataPath cellDataPath = constants::k_DataContainerPath.createChildPath(constants::k_CellData);
    REQUIRE_FALSE(dataStructure.containsData(cellDataPath.createChildPath(ebsdlib::Ang::Fit)));
    REQUIRE(dataStructure.containsData(cellDataPath.createChildPath(ebsdlib::Ang::SEMSignal)));
    REQUIRE(dataStructure.containsData(cellDataPath.createChildPath(ebsdlib::Ang::ImageQuality)));
  }
  SECTION("Only the missing array is selected")
  {
    // Slice 2 holds no Fit, so nothing is left to read.
    input.start_slice = 2;
    input.end_slice = 2;
    input.selected_array_names = {ebsdlib::Ang::Fit};
    args.insertOrAssign(ReadH5EbsdFilter::k_ReadH5EbsdParameter_Key, std::make_any<ReadH5EbsdFileParameter::ValueType>(input));

    const auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors()[0].code == -67505);
    CHECK_THAT(preflightResult.output_actions.errors()[0].message, Catch::Matchers::Contains("None of the selected arrays is in the selected slices 2 to 2"));
  }
}

TEST_CASE("OrientationAnalysis::ReadH5Ebsd: Euler and phase source datasets are required in every selected slice", "[OrientationAnalysis][ReadH5Ebsd]")
{
  // Remove Phi1 and PhaseData from slice 2. Euler Angles is read from Phi1, Phi and Phi2, and Phases from PhaseData.
  const unit_test::TestFileSentinel testDataSentinel(unit_test::k_TestFilesDir, "Small_IN100_h5ebsd.tar.gz", "Small_IN100.h5ebsd");
  const auto sourceFile = fs::path(fmt::format("{}/Small_IN100.h5ebsd", unit_test::k_TestFilesDir));
  const auto inputFile = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ReadH5Ebsd_MissingEulerPhase.h5ebsd";
  fs::copy_file(sourceFile, inputFile, fs::copy_options::overwrite_existing);
  auto removeInputFile = MakeScopeGuard([&inputFile]() noexcept {
    std::error_code errorCode;
    fs::remove(inputFile, errorCode);
  });
  {
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    const hdf5::FileIdHandle fileIdHandle{H5Fopen(inputFile.string().c_str(), H5F_ACC_RDWR, H5P_DEFAULT)};
    REQUIRE(fileIdHandle.isValid());
    const hid_t fileId = fileIdHandle.get();
    const hdf5::H5ErrorPrintingGuard printingGuard;
    for(const auto& name : {ebsdlib::Ang::Phi1, ebsdlib::Ang::PhaseData})
    {
      const std::string datasetPath = fmt::format("/2/Data/{}", name);
      REQUIRE(H5Ldelete(fileId, datasetPath.c_str(), H5P_DEFAULT) >= 0);
    }
  }

  // Each output is checked against some (slices 1 and 2) and all (slice 2 alone) of the selected slices.
  const bool selectEuler = GENERATE(true, false);
  const int32 startSlice = GENERATE(1, 2);
  CAPTURE(selectEuler, startSlice);
  const std::string outputName = selectEuler ? constants::k_EulerAngles.str() : constants::k_Phases.str();
  const std::string sourceName = selectEuler ? ebsdlib::Ang::Phi1 : ebsdlib::Ang::PhaseData;

  ReadH5EbsdFileParameter::ValueType input;
  input.input_file_path = inputFile.string();
  input.start_slice = startSlice;
  input.end_slice = 2;
  input.euler_representation = ebsdlib::AngleRepresentation::Radians;
  input.use_recommended_transform = false;
  input.selected_array_names = {outputName, ebsdlib::Ang::ImageQuality};

  ReadH5EbsdFilter filter;
  DataStructure dataStructure;
  Arguments args;
  args.insertOrAssign(ReadH5EbsdFilter::k_ReadH5EbsdParameter_Key, std::make_any<ReadH5EbsdFileParameter::ValueType>(input));
  args.insertOrAssign(ReadH5EbsdFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(constants::k_DataContainerPath));
  args.insertOrAssign(ReadH5EbsdFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(constants::k_CellData));
  args.insertOrAssign(ReadH5EbsdFilter::k_CellEnsembleAttributeMatrixName_Key, std::make_any<std::string>(constants::k_EnsembleAttributeMatrix));

  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors()[0].code == -67504);
  const usize selectedSliceCount = startSlice == 1 ? 2 : 1;
  CHECK_THAT(preflightResult.output_actions.errors()[0].message,
             Catch::Matchers::Contains(fmt::format("The '{}' array, which '{}' is read from, is missing from 1 of the {} selected slices", sourceName, outputName, selectedSliceCount)));
  CHECK_THAT(preflightResult.output_actions.errors()[0].message, Catch::Matchers::Contains("The first slice without it is 2."));
}

TEST_CASE("OrientationAnalysis::ReadH5Ebsd: HKL Euler Angles require the phase dataset", "[OrientationAnalysis][ReadH5Ebsd]")
{
  // The Oxford Euler correction reads each cell's phase, so Euler Angles needs the Phase dataset even when Phases is
  // not selected.
  const auto inputPath = WriteHexagonalH5EbsdFixture(false, "read_h5ebsd_hkl_missing_phase");
  auto inputFileGuard = MakeScopeGuard([&inputPath]() noexcept {
    std::error_code errorCode;
    fs::remove(inputPath, errorCode);
  });
  {
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    const hdf5::FileIdHandle fileIdHandle{H5Fopen(inputPath.string().c_str(), H5F_ACC_RDWR, H5P_DEFAULT)};
    REQUIRE(fileIdHandle.isValid());
    const hid_t fileId = fileIdHandle.get();
    const hdf5::H5ErrorPrintingGuard printingGuard;
    const std::string datasetPath = fmt::format("/0/Data/{}", ebsdlib::Ctf::Phase);
    REQUIRE(H5Ldelete(fileId, datasetPath.c_str(), H5P_DEFAULT) >= 0);
  }

  ReadH5EbsdFileParameter::ValueType input;
  input.input_file_path = inputPath.string();
  input.start_slice = 0;
  input.end_slice = 0;
  input.euler_representation = ebsdlib::AngleRepresentation::Radians;
  input.use_recommended_transform = false;
  input.selected_array_names = {constants::k_EulerAngles};

  ReadH5EbsdFilter filter;
  DataStructure dataStructure;
  Arguments args;
  args.insertOrAssign(ReadH5EbsdFilter::k_ReadH5EbsdParameter_Key, std::make_any<ReadH5EbsdFileParameter::ValueType>(input));
  args.insertOrAssign(ReadH5EbsdFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(constants::k_DataContainerPath));
  args.insertOrAssign(ReadH5EbsdFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(constants::k_CellData));
  args.insertOrAssign(ReadH5EbsdFilter::k_CellEnsembleAttributeMatrixName_Key, std::make_any<std::string>(constants::k_EnsembleAttributeMatrix));

  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors()[0].code == -67504);
  CHECK_THAT(preflightResult.output_actions.errors()[0].message,
             Catch::Matchers::Contains(fmt::format("The '{}' array, which '{}' is read from, is missing from 1 of the 1 selected slices", ebsdlib::Ctf::Phase, constants::k_EulerAngles.view())));
}

TEST_CASE("OrientationAnalysis::ReadH5Ebsd: Slice at the largest int32 index", "[OrientationAnalysis][ReadH5Ebsd]")
{
  // Store slice 1 as the only selected slice, numbered INT32_MAX. The slice check must stop after that slice instead of
  // incrementing past the largest int32 value.
  constexpr int32 k_LargestSlice = std::numeric_limits<int32>::max();
  const unit_test::TestFileSentinel testDataSentinel(unit_test::k_TestFilesDir, "Small_IN100_h5ebsd.tar.gz", "Small_IN100.h5ebsd");
  const auto sourceFile = fs::path(fmt::format("{}/Small_IN100.h5ebsd", unit_test::k_TestFilesDir));
  const auto inputFile = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ReadH5Ebsd_LargestSliceIndex.h5ebsd";
  fs::copy_file(sourceFile, inputFile, fs::copy_options::overwrite_existing);
  auto removeInputFile = MakeScopeGuard([&inputFile]() noexcept {
    std::error_code errorCode;
    fs::remove(inputFile, errorCode);
  });
  {
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    const hdf5::FileIdHandle fileIdHandle{H5Fopen(inputFile.string().c_str(), H5F_ACC_RDWR, H5P_DEFAULT)};
    REQUIRE(fileIdHandle.isValid());
    const hid_t fileId = fileIdHandle.get();
    const hdf5::H5ErrorPrintingGuard printingGuard;
    const std::string lastSliceGroup = fmt::format("/{}", k_LargestSlice);
    REQUIRE(H5Lmove(fileId, "/1", fileId, lastSliceGroup.c_str(), H5P_DEFAULT, H5P_DEFAULT) >= 0);
    for(const auto& name : {ebsdlib::H5Ebsd::ZStartIndex, ebsdlib::H5Ebsd::ZEndIndex})
    {
      REQUIRE(H5Ldelete(fileId, name.c_str(), H5P_DEFAULT) >= 0);
      REQUIRE(H5Support::H5Lite::writeScalarDataset<int32>(fileId, name, k_LargestSlice) >= 0);
    }
  }

  ReadH5EbsdFileParameter::ValueType input;
  input.input_file_path = inputFile.string();
  input.start_slice = k_LargestSlice;
  input.end_slice = k_LargestSlice;
  input.euler_representation = ebsdlib::AngleRepresentation::Radians;
  input.use_recommended_transform = false;
  input.selected_array_names = {ebsdlib::Ang::ImageQuality, constants::k_EulerAngles, constants::k_Phases};

  ReadH5EbsdFilter filter;
  DataStructure dataStructure;
  Arguments args;
  args.insertOrAssign(ReadH5EbsdFilter::k_ReadH5EbsdParameter_Key, std::make_any<ReadH5EbsdFileParameter::ValueType>(input));
  args.insertOrAssign(ReadH5EbsdFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(constants::k_DataContainerPath));
  args.insertOrAssign(ReadH5EbsdFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(constants::k_CellData));
  args.insertOrAssign(ReadH5EbsdFilter::k_CellEnsembleAttributeMatrixName_Key, std::make_any<std::string>(constants::k_EnsembleAttributeMatrix));

  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(constants::k_DataContainerPath);
  REQUIRE(imageGeom.getDimensions()[2] == 1);
}

TEST_CASE("OrientationAnalysis::ReadH5Ebsd: HKL cell Phase range", "[OrientationAnalysis][ReadH5Ebsd]")
{
  unit_test::LoadPlugins();
  const auto inputPath = WriteHexagonalH5EbsdFixture(false, "read_h5ebsd_hkl_cell_phase_range");
  auto inputFileGuard = MakeScopeGuard([&inputPath]() noexcept {
    std::error_code errorCode;
    fs::remove(inputPath, errorCode);
  });
  // The fixture defines two phases, so the Ensemble arrays have three tuples and the valid cell Phases are 0, 1 and 2.
  const int32 invalidPhase = GENERATE(-1, 3);
  const auto selection = GENERATE(std::vector<std::string>{constants::k_EulerAngles}, std::vector<std::string>{constants::k_Phases});
  CAPTURE(invalidPhase, selection);
  {
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    const hdf5::FileIdHandle fileIdHandle{H5Fopen(inputPath.string().c_str(), H5F_ACC_RDWR, H5P_DEFAULT)};
    REQUIRE(fileIdHandle.isValid());
    const hid_t fileId = fileIdHandle.get();
    const std::string datasetPath = fmt::format("/0/Data/{}", ebsdlib::Ctf::Phase);
    REQUIRE(H5Ldelete(fileId, datasetPath.c_str(), H5P_DEFAULT) >= 0);
    REQUIRE(H5Support::H5Lite::writeVectorDataset<int32>(fileId, datasetPath, {3}, {1, invalidPhase, 0}) >= 0);
  }

  ReadH5EbsdFileParameter::ValueType input;
  input.input_file_path = inputPath.string();
  input.start_slice = 0;
  input.end_slice = 0;
  input.euler_representation = ebsdlib::AngleRepresentation::Degrees;
  input.use_recommended_transform = false;
  input.selected_array_names = selection;
  Arguments args;
  args.insertOrAssign(ReadH5EbsdFilter::k_ReadH5EbsdParameter_Key, std::make_any<ReadH5EbsdFileParameter::ValueType>(input));
  args.insertOrAssign(ReadH5EbsdFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(constants::k_DataContainerPath));
  args.insertOrAssign(ReadH5EbsdFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(constants::k_CellData));
  args.insertOrAssign(ReadH5EbsdFilter::k_CellEnsembleAttributeMatrixName_Key, std::make_any<std::string>(constants::k_EnsembleAttributeMatrix));
  ReadH5EbsdFilter filter;
  DataStructure dataStructure;
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors()[0].code == -50030);
}
