#include "OrientationAnalysis/Filters/Algorithms/ReadH5OimData.hpp"
#include "OrientationAnalysis/Filters/ReadH5OimDataFilter.hpp"
#include "OrientationAnalysis/OrientationAnalysis_test_dirs.hpp"
#include "OrientationAnalysis/Parameters/OEMEbsdScanSelectionParameter.h"

#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataGroupCreationParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/PathUtilities.hpp"

#include <fmt/format.h>

#include <catch2/catch.hpp>

#include <EbsdLib/IO/TSL/AngConstants.h>
#include <EbsdLib/IO/TSL/AngFields.h>
#include <EbsdLib/IO/TSL/H5OIMReader.h>

#include "OrientationAnalysis/utilities/EbsdLibFileIdHandle.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5ErrorPrintingGuard.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5IdHandle.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"
#include <H5Support/H5Lite.h>
#include <H5Support/H5Utilities.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using namespace nx::core;
using namespace nx::core::constants;

namespace
{
const std::string k_ScanName1 = "Scan 1";
const std::string k_ScanName2 = "Scan 2";
const std::string k_ScanName3 = "Scan 3";

void WriteOimScans(const fs::path& h5TestFile, int32 secondColumns, int32 secondRows)
{
  const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
  const hid_t fileId = H5Support::H5Utilities::createFile(nx::core::file_utilities::PathToUtf8(h5TestFile));
  REQUIRE(fileId >= 0);
  const hdf5::EbsdLibFileIdHandle fileIdHandle{fileId};
  std::vector<hdf5::GroupIdHandle> groups;
  REQUIRE(H5Support::H5Lite::writeStringDataset(fileId, ebsdlib::H5OIM::Manufacturer, ebsdlib::H5OIM::EDAX) >= 0);
  REQUIRE(H5Support::H5Lite::writeStringDataset(fileId, ebsdlib::H5OIM::Version8, ebsdlib::H5OIM::OIMAnalysisVersion8) >= 0);

  const auto createGroup = [&groups](hid_t parentId, const std::string& name) {
    hdf5::GroupIdHandle child{H5Support::H5Utilities::createGroup(parentId, name)};
    REQUIRE(child.isValid());
    groups.push_back(std::move(child));
    return groups.back().get();
  };
  const auto writeScan = [&](const std::string& scanName, int32 columns, int32 rows) {
    const hid_t scanId = createGroup(fileId, scanName);
    const hid_t ebsdId = createGroup(scanId, ebsdlib::H5OIM::EBSD);
    const hid_t headerId = createGroup(ebsdId, ebsdlib::H5OIM::Header);
    const hid_t patternCenterId = createGroup(headerId, ebsdlib::H5OIM::PatternCenterCalibration);
    for(const auto& name : {ebsdlib::Ang::XStar, ebsdlib::Ang::YStar, ebsdlib::Ang::ZStar})
    {
      REQUIRE(H5Support::H5Lite::writeScalarDataset<float32>(patternCenterId, name, 0.5f) >= 0);
    }
    REQUIRE(H5Support::H5Lite::writeScalarDataset<float32>(headerId, ebsdlib::Ang::Working_Distance, 10.0f) >= 0);
    REQUIRE(H5Support::H5Lite::writeScalarDataset<float32>(headerId, ebsdlib::Ang::StepX, 1.0f) >= 0);
    REQUIRE(H5Support::H5Lite::writeScalarDataset<float32>(headerId, ebsdlib::Ang::StepY, 1.0f) >= 0);
    REQUIRE(H5Support::H5Lite::writeScalarDataset<int32>(headerId, ebsdlib::Ang::nColumns, columns) >= 0);
    REQUIRE(H5Support::H5Lite::writeScalarDataset<int32>(headerId, ebsdlib::Ang::nRows, rows) >= 0);
    REQUIRE(H5Support::H5Lite::writeStringDataset(headerId, ebsdlib::Ang::GridType, ebsdlib::Ang::SquareGrid) >= 0);

    const hid_t phasesId = createGroup(headerId, ebsdlib::H5OIM::Phase);
    const hid_t phaseId = createGroup(phasesId, "1");
    REQUIRE(H5Support::H5Lite::writeStringDataset(phaseId, ebsdlib::Ang::MaterialName, "Nickel") >= 0);
    REQUIRE(H5Support::H5Lite::writeStringDataset(phaseId, ebsdlib::Ang::Formula, "Ni") >= 0);
    REQUIRE(H5Support::H5Lite::writeScalarDataset<int32>(phaseId, ebsdlib::Ang::Symmetry, 43) >= 0);
    REQUIRE(H5Support::H5Lite::writeScalarDataset<int32>(phaseId, ebsdlib::Ang::NumberFamilies, 0) >= 0);
    for(const auto& name : {ebsdlib::Ang::LatticeConstantA, ebsdlib::Ang::LatticeConstantB, ebsdlib::Ang::LatticeConstantC})
    {
      REQUIRE(H5Support::H5Lite::writeScalarDataset<float32>(phaseId, name, 3.52f) >= 0);
    }
    for(const auto& name : {ebsdlib::Ang::LatticeConstantAlpha, ebsdlib::Ang::LatticeConstantBeta, ebsdlib::Ang::LatticeConstantGamma})
    {
      REQUIRE(H5Support::H5Lite::writeScalarDataset<float32>(phaseId, name, 90.0f) >= 0);
    }

    const hid_t dataId = createGroup(ebsdId, ebsdlib::H5OIM::Data);
    const usize count = static_cast<usize>(columns) * static_cast<usize>(rows);
    const std::vector<hsize_t> dims = {static_cast<hsize_t>(count)};
    for(const auto& name : {ebsdlib::Ang::Phi1, ebsdlib::Ang::Phi, ebsdlib::Ang::Phi2, ebsdlib::Ang::IQ, ebsdlib::Ang::CI, ebsdlib::Ang::Fit, ebsdlib::Ang::SEMSignal})
    {
      REQUIRE(H5Support::H5Lite::writeVectorDataset<float32>(dataId, name, dims, std::vector<float32>(count, 0.5f)) >= 0);
    }
    REQUIRE(H5Support::H5Lite::writeVectorDataset<int32>(dataId, ebsdlib::Ang::Phase, dims, std::vector<int32>(count, 1)) >= 0);
    std::vector<float32> xPositions(count);
    std::vector<float32> yPositions(count);
    for(usize index = 0; index < count; ++index)
    {
      xPositions[index] = static_cast<float32>(index % static_cast<usize>(columns));
      const usize row = index / static_cast<usize>(columns);
      yPositions[index] = static_cast<float32>(row);
    }
    REQUIRE(H5Support::H5Lite::writeVectorDataset<float32>(dataId, ebsdlib::Ang::XPosition, dims, xPositions) >= 0);
    REQUIRE(H5Support::H5Lite::writeVectorDataset<float32>(dataId, ebsdlib::Ang::YPosition, dims, yPositions) >= 0);
  };

  writeScan(k_ScanName1, 4, 3);
  writeScan(k_ScanName2, secondColumns, secondRows);
}

Arguments OimScanArguments(const fs::path& h5TestFile)
{
  Arguments args;
  OEMEbsdScanSelectionParameter::ValueType scanSelections = {.input_file_path = h5TestFile, .stacking_order = ebsdlib::RefFrameZDir::LowtoHigh, .scan_names = {k_ScanName1, k_ScanName2}};
  args.insertOrAssign(ReadH5OimDataFilter::k_SelectedScanNames_Key, std::make_any<OEMEbsdScanSelectionParameter::ValueType>(scanSelections));
  args.insertOrAssign(ReadH5OimDataFilter::k_ZSpacing_Key, std::make_any<float32>(1.0f));
  args.insertOrAssign(ReadH5OimDataFilter::k_Origin_Key, std::make_any<VectorFloat32ParameterType::ValueType>(std::vector<float32>(3, 0.0f)));
  args.insertOrAssign(ReadH5OimDataFilter::k_ReadPatternData_Key, std::make_any<bool>(false));
  args.insertOrAssign(ReadH5OimDataFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({ImageGeom::k_TypeName})));
  args.insertOrAssign(ReadH5OimDataFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(k_CellDataWithSpaces));
  args.insertOrAssign(ReadH5OimDataFilter::k_CellEnsembleAttributeMatrixName_Key, std::make_any<std::string>(k_CellEnsembleDataWithSpaces));

  return args;
}

void RequireAcquisitionCoordinates(const DataStructure& dataStructure, usize scanCount)
{
  // EdaxOIMData.h5 Scan 1/EBSD/Header describes a 186-column, 151-row SqrGrid
  // with Step X = Step Y = 1.5. Acquisition positions start at zero, so the
  // maxima are (186 - 1) * 1.5 = 277.5 and (151 - 1) * 1.5 = 225.0.
  constexpr usize k_Columns = 186;
  constexpr usize k_Rows = 151;
  constexpr float32 k_Step = 1.5f;
  constexpr float32 k_MinPosition = 0.0f;
  constexpr float32 k_MaxXPosition = 277.5f;
  constexpr float32 k_MaxYPosition = 225.0f;
  const DataPath geometryPath({ImageGeom::k_TypeName});
  const DataPath cellDataPath = geometryPath.createChildPath(k_CellDataWithSpaces);
  const DataPath xPositionPath = cellDataPath.createChildPath(ebsdlib::Ang::XPosition);
  const DataPath yPositionPath = cellDataPath.createChildPath(ebsdlib::Ang::YPosition);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(geometryPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(xPositionPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(yPositionPath));
  const auto& geometry = dataStructure.getDataRefAs<ImageGeom>(geometryPath);
  const auto& xPositions = dataStructure.getDataRefAs<Float32ArrayType>(xPositionPath);
  const auto& yPositions = dataStructure.getDataRefAs<Float32ArrayType>(yPositionPath);
  REQUIRE(geometry.getDimensions() == SizeVec3Type{k_Columns, k_Rows, scanCount});
  const auto spacing = geometry.getSpacing();
  REQUIRE(spacing[0] == k_Step);
  REQUIRE(spacing[1] == k_Step);
  REQUIRE(xPositions.getNumberOfTuples() == k_Columns * k_Rows * scanCount);
  REQUIRE(yPositions.getNumberOfTuples() == xPositions.getNumberOfTuples());
  REQUIRE(xPositions.getNumberOfComponents() == 1);
  REQUIRE(yPositions.getNumberOfComponents() == 1);

  const auto [minX, maxX] = std::ranges::minmax_element(xPositions);
  const auto [minY, maxY] = std::ranges::minmax_element(yPositions);
  CHECK(*minX == k_MinPosition);
  CHECK(*maxX == k_MaxXPosition);
  CHECK(*minY == k_MinPosition);
  CHECK(*maxY == k_MaxYPosition);
  for(usize slice = 0; slice < scanCount; slice++)
  {
    for(usize row = 0; row < k_Rows; row++)
    {
      for(usize column = 0; column < k_Columns; column++)
      {
        const usize tupleIndex = (slice * k_Rows + row) * k_Columns + column;
        CAPTURE(slice, row, column);
        REQUIRE(xPositions[tupleIndex] == static_cast<float32>(column) * spacing[0]);
        REQUIRE(yPositions[tupleIndex] == static_cast<float32>(row) * spacing[1]);
      }
    }
  }
}
} // namespace

TEST_CASE("OrientationAnalysis::ReadH5OimDataFilter: Scan Stacking Order", "[OrientationAnalysis][ReadH5OimDataFilter]")
{
  const unit_test::TestFileSentinel testDataSentinel(unit_test::k_TestFilesDir, "7_read_oem_ebsd_h5_files_v3.tar.gz", "7_read_oem_ebsd_h5_files_v3");
  const auto sourceFile = fs::path(fmt::format("{}/7_read_oem_ebsd_h5_files_v3/EdaxOIMData.h5", unit_test::k_TestFilesDir));
  const auto inputFile = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ReadH5OimData_StackingOrder.h5";
  fs::copy_file(sourceFile, inputFile, fs::copy_options::overwrite_existing);

  constexpr usize k_TuplesPerScan = 186ULL * 151;
  {
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    const hid_t fileId = H5Fopen(nx::core::file_utilities::PathToUtf8(inputFile).c_str(), H5F_ACC_RDWR, H5P_DEFAULT);
    REQUIRE(fileId >= 0);
    const hdf5::FileIdHandle fileIdHandle{fileId};
    const hdf5::H5ErrorPrintingGuard printingGuard;
    // The downloaded scans have identical IQ values. Give scan s the exact
    // integer-valued signal IQ(s, p) = 100000*s + p, where p is the pixel index.
    for(int32 scan = 1; scan <= 3; scan++)
    {
      std::vector<float32> values(k_TuplesPerScan);
      for(usize pixel = 0; pixel < k_TuplesPerScan; pixel++)
      {
        values[pixel] = static_cast<float32>(100000ULL * scan + pixel);
      }
      const std::string datasetPath = fmt::format("/Scan {}/EBSD/Data/IQ", scan);
      hdf5::DatasetIdHandle dataset{H5Dopen2(fileId, datasetPath.c_str(), H5P_DEFAULT)};
      REQUIRE(dataset.isValid());
      const herr_t writeResult = H5Dwrite(dataset.get(), H5T_NATIVE_FLOAT, H5S_ALL, H5S_ALL, H5P_DEFAULT, values.data());
      REQUIRE(dataset.close() >= 0);
      REQUIRE(writeResult >= 0);
    }
  }

  OEMEbsdScanSelectionParameter::ValueType scanSelections = {.input_file_path = inputFile, .stacking_order = ref_frame_z_dir::k_LowtoHigh, .scan_names = {k_ScanName2, k_ScanName1, k_ScanName3}};
  std::vector<int32> expectedScans;
  // For N selected scans, selection index i occupies Z slice i (Low to High)
  // or N-1-i (High to Low). Thus [2,1,3] becomes [2,1,3] or [3,1,2] in Z.
  SECTION("Low to High")
  {
    expectedScans = {2, 1, 3};
  }
  SECTION("High to Low")
  {
    scanSelections.stacking_order = ref_frame_z_dir::k_HightoLow;
    expectedScans = {3, 1, 2};
  }
  SECTION("High to Low single scan")
  {
    scanSelections.stacking_order = ref_frame_z_dir::k_HightoLow;
    scanSelections.scan_names = {k_ScanName2};
    expectedScans = {2};
  }

  DataStructure dataStructure;
  ReadH5OimDataFilter filter;
  Arguments args;
  args.insertOrAssign(ReadH5OimDataFilter::k_SelectedScanNames_Key, std::make_any<OEMEbsdScanSelectionParameter::ValueType>(scanSelections));
  args.insertOrAssign(ReadH5OimDataFilter::k_ZSpacing_Key, std::make_any<float32>(1.0f));
  args.insertOrAssign(ReadH5OimDataFilter::k_Origin_Key, std::make_any<VectorFloat32ParameterType::ValueType>(std::vector<float32>(3, 0.0f)));
  args.insertOrAssign(ReadH5OimDataFilter::k_ReadPatternData_Key, std::make_any<bool>(false));
  const DataPath geometryPath({ImageGeom::k_TypeName});
  args.insertOrAssign(ReadH5OimDataFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(geometryPath));
  args.insertOrAssign(ReadH5OimDataFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(k_CellDataWithSpaces));
  args.insertOrAssign(ReadH5OimDataFilter::k_CellEnsembleAttributeMatrixName_Key, std::make_any<std::string>(k_CellEnsembleDataWithSpaces));

  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)
  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
  REQUIRE(dataStructure.getDataRefAs<ImageGeom>(geometryPath).getDimensions() == SizeVec3Type{186, 151, expectedScans.size()});
  const auto& imageQuality = dataStructure.getDataRefAs<Float32ArrayType>(geometryPath.createChildPath(k_CellDataWithSpaces).createChildPath(ebsdlib::Ang::ImageQuality));
  REQUIRE(imageQuality.getNumberOfTuples() == k_TuplesPerScan * expectedScans.size());
  for(usize slice = 0; slice < expectedScans.size(); slice++)
  {
    for(usize pixel = 0; pixel < k_TuplesPerScan; pixel++)
    {
      CAPTURE(slice, pixel);
      REQUIRE(imageQuality[slice * k_TuplesPerScan + pixel] == static_cast<float32>(100000ULL * expectedScans[slice] + pixel));
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ReadH5OimDataFilter: Acquisition Coordinates", "[OrientationAnalysis][ReadH5OimDataFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::TestFileSentinel testDataSentinel(unit_test::k_TestFilesDir, "7_read_oem_ebsd_h5_files_v3.tar.gz", "7_read_oem_ebsd_h5_files_v3");
  const auto h5TestFile = fs::path(fmt::format("{}/7_read_oem_ebsd_h5_files_v3/EdaxOIMData.h5", unit_test::k_TestFilesDir));
  OEMEbsdScanSelectionParameter::ValueType scanSelections = {.input_file_path = h5TestFile, .stacking_order = ebsdlib::RefFrameZDir::LowtoHigh, .scan_names = {k_ScanName1}};
  SECTION("Single scan")
  {
    scanSelections.scan_names = {k_ScanName1};
  }
  SECTION("Three scan slices")
  {
    scanSelections.scan_names = {k_ScanName1, k_ScanName2, k_ScanName3};
  }

  DataStructure dataStructure;
  ReadH5OimDataFilter filter;
  Arguments args;
  args.insertOrAssign(ReadH5OimDataFilter::k_SelectedScanNames_Key, std::make_any<OEMEbsdScanSelectionParameter::ValueType>(scanSelections));
  args.insertOrAssign(ReadH5OimDataFilter::k_ZSpacing_Key, std::make_any<float32>(1.0f));
  args.insertOrAssign(ReadH5OimDataFilter::k_Origin_Key, std::make_any<VectorFloat32ParameterType::ValueType>(std::vector<float32>(3, 0.0f)));
  // The fixture has no pattern datasets.
  args.insertOrAssign(ReadH5OimDataFilter::k_ReadPatternData_Key, std::make_any<bool>(false));
  args.insertOrAssign(ReadH5OimDataFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({ImageGeom::k_TypeName})));
  args.insertOrAssign(ReadH5OimDataFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(k_CellDataWithSpaces));
  args.insertOrAssign(ReadH5OimDataFilter::k_CellEnsembleAttributeMatrixName_Key, std::make_any<std::string>(k_CellEnsembleDataWithSpaces));

  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)
  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
  RequireAcquisitionCoordinates(dataStructure, scanSelections.scan_names.size());
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ReadH5OimDataFilter: Single Scan", "[OrientationAnalysis][ReadH5OimDataFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "7_read_oem_ebsd_h5_files_v3.tar.gz", "7_read_oem_ebsd_h5_files_v3");

  auto exemplarFilePath = fs::path(fmt::format("{}/7_read_oem_ebsd_h5_files_v3/7_read_oem_ebsd_h5_files_v3.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(exemplarFilePath);

  ReadH5OimDataFilter filter;
  Arguments args;

  auto h5TestFile = fs::path(fmt::format("{}/7_read_oem_ebsd_h5_files_v3/EdaxOIMData.h5", unit_test::k_TestFilesDir));
  OEMEbsdScanSelectionParameter::ValueType scanSelections = {.input_file_path = h5TestFile, .stacking_order = ebsdlib::RefFrameZDir::LowtoHigh, .scan_names = {k_ScanName1}};

  args.insertOrAssign(ReadH5OimDataFilter::k_SelectedScanNames_Key, std::make_any<OEMEbsdScanSelectionParameter::ValueType>(scanSelections));
  args.insertOrAssign(ReadH5OimDataFilter::k_ZSpacing_Key, std::make_any<float32>(1.0f));
  args.insertOrAssign(ReadH5OimDataFilter::k_Origin_Key, std::make_any<VectorFloat32ParameterType::ValueType>(std::vector<float32>(3, 0.0f)));
  args.insertOrAssign(ReadH5OimDataFilter::k_ReadPatternData_Key, std::make_any<bool>(false));
  args.insertOrAssign(ReadH5OimDataFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({ImageGeom::k_TypeName})));
  args.insertOrAssign(ReadH5OimDataFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(k_CellDataWithSpaces));
  args.insertOrAssign(ReadH5OimDataFilter::k_CellEnsembleAttributeMatrixName_Key, std::make_any<std::string>(k_CellEnsembleDataWithSpaces));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  const DataPath exemplarImageGeomPath = DataPath({"EDAX_Single_Scan"});

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(DataPath({ImageGeom::k_TypeName})));
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(DataPath({ImageGeom::k_TypeName}));

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(exemplarImageGeomPath));
  const auto& exemplarImageGeom = dataStructure.getDataRefAs<ImageGeom>(exemplarImageGeomPath);

  REQUIRE(imageGeom.getDimensions() == exemplarImageGeom.getDimensions());
  REQUIRE(imageGeom.getSpacing() == exemplarImageGeom.getSpacing());
  REQUIRE(imageGeom.getOrigin() == exemplarImageGeom.getOrigin());
  REQUIRE(imageGeom.getUnits() == IGeometry::LengthUnit::Micrometer);

  const DataPath generatedImageGeomPath({ImageGeom::k_TypeName});
  unit_test::CompareExemplarToGeneratedData(dataStructure, dataStructure, generatedImageGeomPath.createChildPath(k_CellDataWithSpaces), exemplarImageGeomPath.getTargetName());

  unit_test::CompareExemplarToGeneratedData(dataStructure, dataStructure, generatedImageGeomPath.createChildPath(k_CellEnsembleDataWithSpaces), exemplarImageGeomPath.getTargetName());

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ReadH5OimDataFilter: Multi Scan", "[OrientationAnalysis][ReadH5OimDataFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "7_read_oem_ebsd_h5_files_v3.tar.gz", "7_read_oem_ebsd_h5_files_v3");

  auto exemplarFilePath = fs::path(fmt::format("{}/7_read_oem_ebsd_h5_files_v3/7_read_oem_ebsd_h5_files_v3.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(exemplarFilePath);

  ReadH5OimDataFilter filter;
  Arguments args;

  auto h5TestFile = fs::path(fmt::format("{}/7_read_oem_ebsd_h5_files_v3/EdaxOIMData.h5", unit_test::k_TestFilesDir));
  OEMEbsdScanSelectionParameter::ValueType scanSelections = {.input_file_path = h5TestFile, .stacking_order = ebsdlib::RefFrameZDir::LowtoHigh, .scan_names = {k_ScanName1, k_ScanName2, k_ScanName3}};

  args.insertOrAssign(ReadH5OimDataFilter::k_SelectedScanNames_Key, std::make_any<OEMEbsdScanSelectionParameter::ValueType>(scanSelections));
  args.insertOrAssign(ReadH5OimDataFilter::k_ZSpacing_Key, std::make_any<float32>(1.0f));
  args.insertOrAssign(ReadH5OimDataFilter::k_Origin_Key, std::make_any<VectorFloat32ParameterType::ValueType>(std::vector<float32>(3, 0.0f)));
  args.insertOrAssign(ReadH5OimDataFilter::k_ReadPatternData_Key, std::make_any<bool>(false));
  args.insertOrAssign(ReadH5OimDataFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({ImageGeom::k_TypeName})));
  args.insertOrAssign(ReadH5OimDataFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(k_CellDataWithSpaces));
  args.insertOrAssign(ReadH5OimDataFilter::k_CellEnsembleAttributeMatrixName_Key, std::make_any<std::string>(k_CellEnsembleDataWithSpaces));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  const DataPath exemplarImageGeomPath = DataPath({"EDAX_Multi_Scan"});

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(DataPath({ImageGeom::k_TypeName})));
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(DataPath({ImageGeom::k_TypeName}));

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<ImageGeom>(exemplarImageGeomPath));
  const auto& exemplarImageGeom = dataStructure.getDataRefAs<ImageGeom>(exemplarImageGeomPath);

  REQUIRE(imageGeom.getDimensions() == exemplarImageGeom.getDimensions());
  REQUIRE(imageGeom.getSpacing() == exemplarImageGeom.getSpacing());
  REQUIRE(imageGeom.getOrigin() == exemplarImageGeom.getOrigin());
  REQUIRE(imageGeom.getUnits() == IGeometry::LengthUnit::Micrometer);

  const DataPath generatedImageGeomPath({ImageGeom::k_TypeName});
  unit_test::CompareExemplarToGeneratedData(dataStructure, dataStructure, generatedImageGeomPath.createChildPath(k_CellDataWithSpaces), exemplarImageGeomPath.getTargetName());

  unit_test::CompareExemplarToGeneratedData(dataStructure, dataStructure, generatedImageGeomPath.createChildPath(k_CellEnsembleDataWithSpaces), exemplarImageGeomPath.getTargetName());

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ReadH5OimDataFilter: InValid Filter Execution", "[OrientationAnalysis][ReadH5OimDataFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "7_read_oem_ebsd_h5_files_v3.tar.gz", "7_read_oem_ebsd_h5_files_v3");

  ReadH5OimDataFilter filter;
  DataStructure dataStructure;
  Arguments args;
  args.insertOrAssign(ReadH5OimDataFilter::k_Origin_Key, std::make_any<VectorFloat32ParameterType::ValueType>(std::vector<float32>(3, 0.0f)));
  args.insertOrAssign(ReadH5OimDataFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({ImageGeom::k_TypeName})));
  args.insertOrAssign(ReadH5OimDataFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(k_CellDataWithSpaces));
  args.insertOrAssign(ReadH5OimDataFilter::k_CellEnsembleAttributeMatrixName_Key, std::make_any<std::string>(k_CellEnsembleData));

  auto h5TestFile = fs::path(fmt::format("{}/7_read_oem_ebsd_h5_files_v3/EdaxOIMData.h5", unit_test::k_TestFilesDir));
  OEMEbsdScanSelectionParameter::ValueType scanSelections = {.input_file_path = h5TestFile, .stacking_order = ebsdlib::RefFrameZDir::LowtoHigh, .scan_names = {k_ScanName1}};

  SECTION("Invalid Z Spacing")
  {
    args.insertOrAssign(ReadH5OimDataFilter::k_SelectedScanNames_Key, std::make_any<OEMEbsdScanSelectionParameter::ValueType>(scanSelections));
    args.insertOrAssign(ReadH5OimDataFilter::k_ZSpacing_Key, std::make_any<float32>(0.0f));
    args.insertOrAssign(ReadH5OimDataFilter::k_ReadPatternData_Key, std::make_any<bool>(false));
  }
  SECTION("No Scan Names Selected")
  {
    scanSelections.scan_names.clear();
    args.insertOrAssign(ReadH5OimDataFilter::k_SelectedScanNames_Key, std::make_any<OEMEbsdScanSelectionParameter::ValueType>(scanSelections));
    args.insertOrAssign(ReadH5OimDataFilter::k_ZSpacing_Key, std::make_any<float32>(1.0f));
    args.insertOrAssign(ReadH5OimDataFilter::k_ReadPatternData_Key, std::make_any<bool>(false));
  }
  SECTION("Invalid h5 file type (incompatible manufacturer)")
  {
    h5TestFile = fs::path(fmt::format("{}/7_read_oem_ebsd_h5_files_v3/H5EspritReaderTest.h5", unit_test::k_TestFilesDir));
    scanSelections.input_file_path = h5TestFile;
    args.insertOrAssign(ReadH5OimDataFilter::k_SelectedScanNames_Key, std::make_any<OEMEbsdScanSelectionParameter::ValueType>(scanSelections));
    args.insertOrAssign(ReadH5OimDataFilter::k_ZSpacing_Key, std::make_any<float32>(1.0f));
    args.insertOrAssign(ReadH5OimDataFilter::k_ReadPatternData_Key, std::make_any<bool>(false));
  }

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result)

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ReadH5OimDataFilter: SIMPL Backwards Compatibility", "[OrientationAnalysis][ReadH5OimDataFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ReadH5OimDataFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ReadH5OimDataFilter>::uuid);
  CHECK(args.value<float32>(ReadH5OimDataFilter::k_ZSpacing_Key) == 2.5f);
  CHECK(args.value<bool>(ReadH5OimDataFilter::k_ReadPatternData_Key) == true);
  CHECK(args.value<DataPath>(ReadH5OimDataFilter::k_CreatedImageGeometryPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<std::string>(ReadH5OimDataFilter::k_CellAttributeMatrixName_Key) == "TestName");
  CHECK(args.value<std::string>(ReadH5OimDataFilter::k_CellEnsembleAttributeMatrixName_Key) == "TestName");
  const auto scanSel = args.value<OEMEbsdScanSelectionParameter::ValueType>(ReadH5OimDataFilter::k_SelectedScanNames_Key);
  CHECK(scanSel.input_file_path == "/test/path/file.h5");
  CHECK(scanSel.scan_names == std::list<std::string>{"Scan1"});
}

TEST_CASE("OrientationAnalysis::ReadH5OimData: HeaderValidation", "[OrientationAnalysis][ReadH5OimDataFilter]")
{
  const std::string field = GENERATE("columns", "rows", "xstep", "ystep", "width", "height", "symmetry");
  const auto variant = GENERATE(0, 1, 2, 3);
  const bool laterScan = GENERATE(false, true);
  CAPTURE(field, variant, laterScan);
  const fs::path path = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "header_validation_Oim.h5";
  const auto cleanup = MakeScopeGuard([&]() noexcept {
    std::error_code ec;
    fs::remove(path, ec);
  });
  {
    namespace H5Lite = H5Support::H5Lite;
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    const hid_t id = H5Support::H5Utilities::createFile(nx::core::file_utilities::PathToUtf8(path));
    REQUIRE(id >= 0);
    const hdf5::EbsdLibFileIdHandle idHandle{id};
    const hdf5::H5ErrorPrintingGuard printingGuard;
    for(const std::string scanName : {"Scan", "Scan2"})
    {
      const bool invalidHeader = scanName == (laterScan ? "Scan2" : "Scan");
      const std::string header = scanName + "/EBSD/Header/";
      const auto intValue = [&](const std::string& name, const std::string& target, int32 normal) {
        const int32 invalidValue = variant % 2 == 0 ? 0 : -1;
        REQUIRE(H5Lite::writeScalarDataset<int32>(id, header + name, invalidHeader && field == target ? invalidValue : normal) >= 0);
      };
      const auto stepValue = [&](const std::string& name, const std::string& target) {
        const std::array<double, 4> values = {-1.0, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(), 0.0};
        REQUIRE(H5Lite::writeScalarDataset<float32>(id, header + name, invalidHeader && field == target ? values[variant] : 0.5) >= 0);
      };

      REQUIRE(H5Support::H5Utilities::createGroupsFromPath(header + "Pattern Center Calibration", id) >= 0);
      REQUIRE(H5Support::H5Utilities::createGroupsFromPath(header + "Phase/1", id) >= 0);
      for(const auto& key : {ebsdlib::Ang::XStar, ebsdlib::Ang::YStar, ebsdlib::Ang::ZStar})
      {
        REQUIRE(H5Lite::writeScalarDataset<float32>(id, fmt::format("{}Pattern Center Calibration/{}", header, key), 0.5F) >= 0);
      }
      REQUIRE(H5Lite::writeScalarDataset<float32>(id, header + ebsdlib::Ang::Working_Distance, 15.0F) >= 0);
      intValue(ebsdlib::Ang::nColumns, "columns", 1);
      intValue(ebsdlib::Ang::nRows, "rows", 1);
      intValue(ebsdlib::Ang::PatternWidth, "width", 1);
      intValue(ebsdlib::Ang::PatternHeight, "height", 1);
      stepValue(ebsdlib::Ang::StepX, "xstep");
      stepValue(ebsdlib::Ang::StepY, "ystep");
      REQUIRE(H5Lite::writeStringDataset(id, header + ebsdlib::Ang::GridType, "SqrGrid") >= 0);
      const std::string phase = header + "Phase/1/";
      for(const auto& key : {ebsdlib::Ang::MaterialName, ebsdlib::Ang::Formula})
      {
        REQUIRE(H5Lite::writeStringDataset(id, phase + key, "Nickel") >= 0);
      }
      REQUIRE(H5Lite::writeScalarDataset<int32>(id, phase + ebsdlib::Ang::Symmetry, invalidHeader && field == "symmetry" ? 999 : 43) >= 0);
      REQUIRE(H5Lite::writeScalarDataset<int32>(id, phase + ebsdlib::Ang::NumberFamilies, 0) >= 0);
      for(const auto& key : {ebsdlib::Ang::LatticeConstantA, ebsdlib::Ang::LatticeConstantB, ebsdlib::Ang::LatticeConstantC, ebsdlib::Ang::LatticeConstantAlpha, ebsdlib::Ang::LatticeConstantBeta,
                             ebsdlib::Ang::LatticeConstantGamma})
      {
        REQUIRE(H5Lite::writeScalarDataset<float32>(id, phase + key, 1.0F) >= 0);
      }
    }
  }
  DataStructure ds;
  ReadH5OimDataFilter filter;
  Arguments args;
  OEMEbsdScanSelectionParameter::ValueType selection = {.input_file_path = path, .stacking_order = ebsdlib::RefFrameZDir::LowtoHigh, .scan_names = {"Scan", "Scan2"}};
  args.insertOrAssign(ReadH5OimDataFilter::k_SelectedScanNames_Key, std::make_any<OEMEbsdScanSelectionParameter::ValueType>(selection));
  args.insertOrAssign(ReadH5OimDataFilter::k_ReadPatternData_Key, std::make_any<bool>(field == "width" || field == "height"));
  const auto argsForValidation = args;
  auto result = filter.preflight(ds, argsForValidation).output_actions;

  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  const auto executeResult = filter.execute(ds, argsForValidation);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE(executeResult.result.errors()[0].code == result.errors()[0].code);
  ReadH5DataInputValues directValues{};
  directValues.selected_scan_names = selection;
  directValues.read_pattern_data = field == "width" || field == "height";
  const std::atomic_bool cancel = false;
  const IFilter::MessageHandler handler;
  ReadH5OimData algorithm(ds, handler, cancel, &directValues);
  auto direct = algorithm.readData(laterScan ? "Scan2" : "Scan");
  SIMPLNX_RESULT_REQUIRE_INVALID(direct);
  REQUIRE(direct.errors().front().code == result.errors().front().code);
  // A zero pattern dimension keeps the reader's existing missing-pattern-dimensions error.
  if((field == "width" || field == "height") && variant % 2 == 0)
  {
    REQUIRE(result.errors()[0].code == -9583);
    return;
  }
  int32 expected = -67602;
  if(field == "symmetry")
  {
    expected = -67600;
  }
  else if(field == "columns" || field == "rows" || field == "width" || field == "height")
  {
    expected = -67601;
  }
  REQUIRE(result.errors()[0].code == expected);
}

namespace
{
void WriteStructuralOimFixture(const fs::path& path, const std::string& field)
{
  namespace H5Lite = H5Support::H5Lite;
  const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
  const hid_t id = H5Support::H5Utilities::createFile(nx::core::file_utilities::PathToUtf8(path));
  REQUIRE(id >= 0);
  const hdf5::EbsdLibFileIdHandle idHandle{id};
  const hdf5::H5ErrorPrintingGuard printingGuard;
  for(const std::string scanName : {"Scan", "Scan2"})
  {
    const std::string header = scanName + "/EBSD/Header/";
    const auto intValue = [&](const std::string& name, const std::string& target, int32 normal) {
      REQUIRE(H5Lite::writeScalarDataset<int32>(id, header + name, scanName == "Scan" && field == target ? 2 : normal) >= 0);
    };
    const auto stepValue = [&](const std::string& name, const std::string& target) {
      REQUIRE(H5Lite::writeScalarDataset<float32>(id, header + name, scanName == "Scan2" && field == target ? 0.75 : 0.5) >= 0);
    };

    REQUIRE(H5Support::H5Utilities::createGroupsFromPath(header + "Pattern Center Calibration", id) >= 0);
    REQUIRE(H5Support::H5Utilities::createGroupsFromPath(header + "Phase/1", id) >= 0);
    for(const auto& key : {ebsdlib::Ang::XStar, ebsdlib::Ang::YStar, ebsdlib::Ang::ZStar})
    {
      REQUIRE(H5Lite::writeScalarDataset<float32>(id, fmt::format("{}Pattern Center Calibration/{}", header, key), 0.5F) >= 0);
    }
    REQUIRE(H5Lite::writeScalarDataset<float32>(id, header + ebsdlib::Ang::Working_Distance, 15.0F) >= 0);
    intValue(ebsdlib::Ang::nColumns, "columns", field == "short" ? 2 : 1);
    intValue(ebsdlib::Ang::nRows, "rows", 1);
    intValue(ebsdlib::Ang::PatternWidth, "width", 1);
    intValue(ebsdlib::Ang::PatternHeight, "height", 1);
    stepValue(ebsdlib::Ang::StepX, "xstep");
    stepValue(ebsdlib::Ang::StepY, "ystep");
    REQUIRE(H5Lite::writeStringDataset(id, header + ebsdlib::Ang::GridType, "SqrGrid") >= 0);
    const std::string phase = header + "Phase/1/";
    for(const auto& key : {ebsdlib::Ang::MaterialName, ebsdlib::Ang::Formula})
    {
      REQUIRE(H5Lite::writeStringDataset(id, phase + key, "Nickel") >= 0);
    }
    REQUIRE(H5Lite::writeScalarDataset<int32>(id, phase + ebsdlib::Ang::Symmetry, 43) >= 0);
    REQUIRE(H5Lite::writeScalarDataset<int32>(id, phase + ebsdlib::Ang::NumberFamilies, 0) >= 0);
    for(const auto& key : {ebsdlib::Ang::LatticeConstantA, ebsdlib::Ang::LatticeConstantB, ebsdlib::Ang::LatticeConstantC, ebsdlib::Ang::LatticeConstantAlpha, ebsdlib::Ang::LatticeConstantBeta,
                           ebsdlib::Ang::LatticeConstantGamma})
    {
      REQUIRE(H5Lite::writeScalarDataset<float32>(id, phase + key, 1.0F) >= 0);
    }

    if(scanName == "Scan2" && field == "phases")
    {
      REQUIRE(H5Ocopy(id, (header + "Phase/1").c_str(), id, (header + "Phase/2").c_str(), H5P_DEFAULT, H5P_DEFAULT) >= 0);
    }
    if(scanName == "Scan2" && field == "material")
    {
      REQUIRE(H5Ldelete(id, (phase + ebsdlib::Ang::MaterialName).c_str(), H5P_DEFAULT) >= 0);
      REQUIRE(H5Lite::writeStringDataset(id, phase + ebsdlib::Ang::MaterialName, "Iron") >= 0);
    }
    REQUIRE(H5Support::H5Utilities::createGroupsFromPath(scanName + "/EBSD/Data", id) >= 0);
    if(field == "data")
    {
      for(const auto& name :
          {ebsdlib::Ang::Phi1, ebsdlib::Ang::Phi, ebsdlib::Ang::Phi2, ebsdlib::Ang::IQ, ebsdlib::Ang::CI, ebsdlib::Ang::XPosition, ebsdlib::Ang::YPosition, ebsdlib::Ang::Fit, ebsdlib::Ang::SEMSignal})
      {
        REQUIRE(H5Lite::writeVectorDataset<float32>(id, fmt::format("{}/EBSD/Data/{}", scanName, name), {1}, {0.25F}) >= 0);
      }
      for(const auto& name : {ebsdlib::Ang::Phase})
      {
        REQUIRE(H5Lite::writeVectorDataset<int32>(id, fmt::format("{}/EBSD/Data/{}", scanName, name), {1}, {name == ebsdlib::Ang::Phase ? 1 : 0}) >= 0);
      }
    }
    const std::string dataset = fmt::format("{}/EBSD/Data/{}", scanName, ebsdlib::Ang::PatternData);
    if(!(scanName == "Scan2" && field == "missing"))
    {
      if(field == "type")
      {
        REQUIRE(H5Lite::writeVectorDataset<float32>(id, dataset, {1, 1, 1}, {0.0F}) >= 0);
      }
      else if(field == "components")
      {
        REQUIRE(H5Lite::writeVectorDataset<uint8>(id, dataset, {1, 1, 2}, {0, 1}) >= 0);
      }
      else if(field == "rank")
      {
        REQUIRE(H5Lite::writeVectorDataset<uint8>(id, dataset, {1, 1}, {0}) >= 0);
      }
      else
      {
        REQUIRE(H5Lite::writeVectorDataset<uint8>(id, dataset, {1, 1, 1}, {static_cast<uint8>(scanName == "Scan" ? 17 : 29)}) >= 0);
      }
    }
  }
}
} // namespace

TEST_CASE("OrientationAnalysis::ReadH5OimData: StructuralValidation", "[OrientationAnalysis][ReadH5OimDataFilter]")
{
  const std::string field = GENERATE("columns", "rows", "xstep", "ystep", "phases", "material", "width", "height", "short", "type", "rank", "components", "missing");
  CAPTURE(field);
  const fs::path path = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "structural_Oim.h5";
  const auto cleanup = MakeScopeGuard([&]() noexcept {
    std::error_code ec;
    fs::remove(path, ec);
  });
  WriteStructuralOimFixture(path, field);
  DataStructure ds;
  ReadH5OimDataFilter filter;
  Arguments args;
  OEMEbsdScanSelectionParameter::ValueType selection = {.input_file_path = path, .stacking_order = ebsdlib::RefFrameZDir::LowtoHigh, .scan_names = {"Scan", "Scan2"}};
  args.insertOrAssign(ReadH5OimDataFilter::k_SelectedScanNames_Key, std::make_any<OEMEbsdScanSelectionParameter::ValueType>(selection));
  args.insertOrAssign(ReadH5OimDataFilter::k_ReadPatternData_Key,
                      std::make_any<bool>(field == "width" || field == "height" || field == "short" || field == "type" || field == "rank" || field == "components" || field == "missing"));
  auto result = filter.preflight(ds, args).output_actions;
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  int32 expected = -67612;
  if(field == "columns" || field == "rows")
  {
    expected = -67606;
  }
  else if(field == "xstep" || field == "ystep")
  {
    expected = -67607;
  }
  else if(field == "phases")
  {
    expected = -67608;
  }
  else if(field == "material")
  {
    expected = -67619;
  }
  else if(field == "width" || field == "height")
  {
    expected = -67620;
  }
  else if(field == "missing")
  {
    expected = -67609;
  }
  else if(field == "type")
  {
    expected = -67610;
  }
  else if(field == "rank")
  {
    expected = -67611;
  }
  REQUIRE(result.errors().front().code == expected);
  REQUIRE(result.errors().front().message.find(path.string()) != std::string::npos);
  WriteStructuralOimFixture(path, "valid");
  auto valid = filter.preflight(ds, args).output_actions;
  SIMPLNX_RESULT_REQUIRE_VALID(valid);
  auto applied = valid.value().applyRegular(ds, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  WriteStructuralOimFixture(path, field);
  ReadH5DataInputValues values{};
  values.selected_scan_names = selection;
  values.read_pattern_data = field == "width" || field == "height" || field == "short" || field == "type" || field == "rank" || field == "components" || field == "missing";
  const auto defaults = filter.getDefaultArguments();
  values.image_geometry_path = defaults.value<DataPath>(ReadH5OimDataFilter::k_CreatedImageGeometryPath_Key);
  values.cell_attribute_matrix_path = values.image_geometry_path.createChildPath(defaults.value<std::string>(ReadH5OimDataFilter::k_CellAttributeMatrixName_Key));
  values.cell_ensemble_attribute_matrix_path = values.image_geometry_path.createChildPath(defaults.value<std::string>(ReadH5OimDataFilter::k_CellEnsembleAttributeMatrixName_Key));
  const std::atomic_bool cancel = false;
  const IFilter::MessageHandler messageHandler;
  ReadH5OimData algorithm(ds, messageHandler, cancel, &values);
  auto direct = algorithm.readData(field == "short" || field == "type" || field == "rank" || field == "components" ? "Scan" : "Scan2");
  SIMPLNX_RESULT_REQUIRE_INVALID(direct);
  REQUIRE(direct.errors().front().code == expected);
  unit_test::CheckArraysInheritTupleDims(ds);
}

TEST_CASE("OrientationAnalysis::ReadH5OimData: StructuralValidation valid patterns and stale destination", "[OrientationAnalysis][ReadH5OimDataFilter]")
{
  const int stale = GENERATE(0, 1, 2, 3);
  CAPTURE(stale);
  const fs::path path = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "structural_Oim_patterns.h5";
  const auto cleanup = MakeScopeGuard([&]() noexcept {
    std::error_code ec;
    fs::remove(path, ec);
  });
  WriteStructuralOimFixture(path, "data");
  ReadH5OimDataFilter filter;
  Arguments args;
  OEMEbsdScanSelectionParameter::ValueType selection = {.input_file_path = path, .stacking_order = ebsdlib::RefFrameZDir::LowtoHigh, .scan_names = {"Scan", "Scan2"}};
  const DataPath geomPath({"Structural"});
  args.insertOrAssign(ReadH5OimDataFilter::k_SelectedScanNames_Key, std::make_any<OEMEbsdScanSelectionParameter::ValueType>(selection));
  args.insertOrAssign(ReadH5OimDataFilter::k_ReadPatternData_Key, std::make_any<bool>(true));
  args.insertOrAssign(ReadH5OimDataFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(ReadH5OimDataFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>("Cells"));
  args.insertOrAssign(ReadH5OimDataFilter::k_CellEnsembleAttributeMatrixName_Key, std::make_any<std::string>("Phases"));
  DataStructure ds;
  if(stale != 0)
  {
    auto preflight = filter.preflight(ds, args).output_actions;
    SIMPLNX_RESULT_REQUIRE_VALID(preflight);
    auto applied = preflight.value().applyRegular(ds, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(applied);
    ReadH5DataInputValues values{};
    values.selected_scan_names = selection;
    if(stale == 1)
    {
      values.selected_scan_names.scan_names.emplace_back("Scan");
    }
    values.read_pattern_data = true;
    values.image_geometry_path = geomPath;
    values.cell_attribute_matrix_path = geomPath.createChildPath("Cells");
    values.cell_ensemble_attribute_matrix_path = geomPath.createChildPath("Phases");
    if(stale == 2)
    {
      values.cell_attribute_matrix_path = geomPath.createChildPath("Missing Cells");
    }
    if(stale == 3)
    {
      const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
      const hid_t id = H5Support::H5Utilities::openFile(nx::core::file_utilities::PathToUtf8(path), false);
      REQUIRE(id >= 0);
      const hdf5::EbsdLibFileIdHandle idHandle{id};
      const hdf5::H5ErrorPrintingGuard printingGuard;
      for(const std::string scan : {"Scan", "Scan2"})
      {
        REQUIRE(H5Lmove(id, (scan + "/EBSD/Header/Phase/1").c_str(), id, (scan + "/EBSD/Header/Phase/2").c_str(), H5P_DEFAULT, H5P_DEFAULT) >= 0);
      }
    }
    const std::atomic_bool cancel = false;
    auto result = ReadH5OimData(ds, {}, cancel, &values)();
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    int32 expected = -67618;
    if(stale == 1)
    {
      expected = -67616;
    }
    else if(stale == 2)
    {
      expected = -67617;
    }
    REQUIRE(result.errors().front().code == expected);
  }
  else
  {
    auto result = filter.execute(ds, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
    const auto dataPath = geomPath.createChildPath("Cells").createChildPath(ebsdlib::Ang::PatternData);
    REQUIRE_NOTHROW(ds.getDataRefAs<UInt8ArrayType>(dataPath));
    const auto& patterns = ds.getDataRefAs<UInt8ArrayType>(dataPath);
    REQUIRE(patterns.getSize() == 2);
    REQUIRE(patterns[0] == 17);
    REQUIRE(patterns[1] == 29);
  }
  unit_test::CheckArraysInheritTupleDims(ds);
}

TEST_CASE("OrientationAnalysis::ReadH5OimDataFilter: Scans With Different Dimensions", "[OrientationAnalysis][ReadH5OimDataFilter]")
{
  const fs::path h5TestFile = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ReadH5OimData_Dimensions.h5";
  fs::create_directories(h5TestFile.parent_path());
  const auto cleanup = MakeScopeGuard([&]() noexcept {
    std::error_code ec;
    fs::remove(h5TestFile, ec);
  });
  const auto [columns, rows] = GENERATE(std::pair<int32, int32>{2, 2}, std::pair<int32, int32>{3, 4}, std::pair<int32, int32>{4, 2}, std::pair<int32, int32>{2, 3}, std::pair<int32, int32>{4, 3});
  CAPTURE(columns, rows);
  WriteOimScans(h5TestFile, columns, rows);
  for(const auto& scan : {k_ScanName1, k_ScanName2})
  {
    auto reader = ebsdlib::H5OIMReader::New();
    reader->setFileName(h5TestFile.string());
    reader->setHDF5Path(scan);
    reader->setReadPatternData(false);
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    const hdf5::H5ErrorPrintingGuard printingGuard;
    const auto readResult = reader->readFile();
    INFO(reader->getErrorMessage());
    REQUIRE(readResult >= 0);
    REQUIRE(reader->getXDimension() == (scan == k_ScanName1 ? 4 : columns));
    REQUIRE(reader->getYDimension() == (scan == k_ScanName1 ? 3 : rows));
  }
  DataStructure dataStructure;
  ReadH5OimDataFilter filter;
  auto result = filter.preflight(dataStructure, OimScanArguments(h5TestFile));
  if(columns == 4 && rows == 3)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    // -67606 is the scan grid mismatch code that the OIM and Esprit readers share.
    REQUIRE(result.output_actions.errors().front().code == -67606);
    const auto& message = result.output_actions.errors().front().message;
    REQUIRE(message.find("Scan '" + k_ScanName2 + "' in file '" + h5TestFile.string() + "' has " + std::to_string(columns) + " columns and " + std::to_string(rows) + " rows") != std::string::npos);
    REQUIRE(message.find("first selected scan '" + k_ScanName1 + "' has 4 columns and 3 rows") != std::string::npos);
  }
}

TEST_CASE("OrientationAnalysis::ReadH5OimDataFilter: Dimensions Changed After Preflight", "[OrientationAnalysis][ReadH5OimDataFilter]")
{
  const fs::path h5TestFile = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ReadH5OimData_ChangedDimensions.h5";
  fs::create_directories(h5TestFile.parent_path());
  const auto cleanup = MakeScopeGuard([&]() noexcept {
    std::error_code ec;
    fs::remove(h5TestFile, ec);
  });
  WriteOimScans(h5TestFile, 4, 3);
  DataStructure dataStructure;
  ReadH5OimDataFilter filter;
  auto result = filter.preflight(dataStructure, OimScanArguments(h5TestFile));
  SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  auto applyResult = result.output_actions.value().applyAll(dataStructure, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(applyResult);
  // Each source has at least 12 points, so a missing guard cannot over-read it.
  const auto [columns, rows] = GENERATE(std::pair<int32, int32>{3, 4}, std::pair<int32, int32>{4, 4}, std::pair<int32, int32>{5, 3});
  CAPTURE(columns, rows);
  WriteOimScans(h5TestFile, columns, rows);
  ReadH5DataInputValues inputValues{};
  inputValues.selected_scan_names = {.input_file_path = h5TestFile, .stacking_order = ebsdlib::RefFrameZDir::LowtoHigh, .scan_names = {k_ScanName1, k_ScanName2}};
  inputValues.image_geometry_path = DataPath({ImageGeom::k_TypeName});
  inputValues.cell_attribute_matrix_path = inputValues.image_geometry_path.createChildPath(k_CellDataWithSpaces);
  inputValues.cell_ensemble_attribute_matrix_path = inputValues.image_geometry_path.createChildPath(k_CellEnsembleDataWithSpaces);
  const IFilter::MessageHandler handler;
  const std::atomic_bool cancel = false;
  auto executeResult = ReadH5OimData(dataStructure, handler, cancel, &inputValues)();
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult);
  // readData() compares each scan with the first selected scan before it copies the scan (-67606).
  REQUIRE(executeResult.errors().front().code == -67606);
  const auto& message = executeResult.errors().front().message;
  REQUIRE(message.find("Scan '" + k_ScanName2 + "' in file '" + h5TestFile.string() + "' has " + std::to_string(columns) + " columns and " + std::to_string(rows) + " rows") != std::string::npos);
  REQUIRE(message.find("first selected scan '" + k_ScanName1 + "' has 4 columns and 3 rows") != std::string::npos);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ReadH5OimDataFilter: Optional Fit and SEM Signal", "[OrientationAnalysis][ReadH5OimDataFilter]")
{
  // Fit and SEM Signal are optional in an OIM HDF5 file. Remove both from Scan 1 only; Scan 2 keeps them.
  const unit_test::TestFileSentinel testDataSentinel(unit_test::k_TestFilesDir, "7_read_oem_ebsd_h5_files_v3.tar.gz", "7_read_oem_ebsd_h5_files_v3");
  const auto sourceFile = fs::path(fmt::format("{}/7_read_oem_ebsd_h5_files_v3/EdaxOIMData.h5", unit_test::k_TestFilesDir));
  const auto inputFile = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ReadH5OimData_OptionalChannels.h5";
  fs::copy_file(sourceFile, inputFile, fs::copy_options::overwrite_existing);
  {
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    const hdf5::FileIdHandle fileIdHandle{H5Fopen(nx::core::file_utilities::PathToUtf8(inputFile).c_str(), H5F_ACC_RDWR, H5P_DEFAULT)};
    REQUIRE(fileIdHandle.isValid());
    const hid_t fileId = fileIdHandle.get();
    const hdf5::H5ErrorPrintingGuard printingGuard;
    for(const auto& name : {ebsdlib::Ang::Fit, ebsdlib::Ang::SEMSignal})
    {
      const std::string datasetPath = fmt::format("/{}/EBSD/Data/{}", k_ScanName1, name);
      REQUIRE(H5Ldelete(fileId, datasetPath.c_str(), H5P_DEFAULT) >= 0);
    }
  }

  OEMEbsdScanSelectionParameter::ValueType scanSelections = {.input_file_path = inputFile, .stacking_order = ref_frame_z_dir::k_LowtoHigh, .scan_names = {k_ScanName1}};
  usize expectedWarnings = 0;
  SECTION("Missing from every selected scan")
  {
    expectedWarnings = 0;
  }
  SECTION("Missing from some selected scans")
  {
    scanSelections.scan_names = {k_ScanName2, k_ScanName1};
    expectedWarnings = 2;
  }

  DataStructure dataStructure;
  ReadH5OimDataFilter filter;
  Arguments args;
  args.insertOrAssign(ReadH5OimDataFilter::k_SelectedScanNames_Key, std::make_any<OEMEbsdScanSelectionParameter::ValueType>(scanSelections));
  args.insertOrAssign(ReadH5OimDataFilter::k_ZSpacing_Key, std::make_any<float32>(1.0f));
  args.insertOrAssign(ReadH5OimDataFilter::k_Origin_Key, std::make_any<VectorFloat32ParameterType::ValueType>(std::vector<float32>(3, 0.0f)));
  args.insertOrAssign(ReadH5OimDataFilter::k_ReadPatternData_Key, std::make_any<bool>(false));
  const DataPath geometryPath({ImageGeom::k_TypeName});
  args.insertOrAssign(ReadH5OimDataFilter::k_CreatedImageGeometryPath_Key, std::make_any<DataPath>(geometryPath));
  args.insertOrAssign(ReadH5OimDataFilter::k_CellAttributeMatrixName_Key, std::make_any<std::string>(k_CellDataWithSpaces));
  args.insertOrAssign(ReadH5OimDataFilter::k_CellEnsembleAttributeMatrixName_Key, std::make_any<std::string>(k_CellEnsembleDataWithSpaces));

  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)
  const auto& warnings = preflightResult.output_actions.warnings();
  REQUIRE(warnings.size() == expectedWarnings);
  for(const auto& warning : warnings)
  {
    REQUIRE(warning.code == -9593);
    REQUIRE(warning.message.find("1 of the 2 selected scans") != std::string::npos);
  }

  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  const DataPath cellDataPath = geometryPath.createChildPath(k_CellDataWithSpaces);
  REQUIRE_FALSE(dataStructure.containsData(cellDataPath.createChildPath(ebsdlib::Ang::Fit)));
  REQUIRE_FALSE(dataStructure.containsData(cellDataPath.createChildPath(ebsdlib::Ang::SEMSignal)));

  // The required channels are still read for every selected scan. The stacking-order test checks every pixel; here the
  // first Image Quality value of each slice (the same in both scans of EdaxOIMData.h5) shows that the import continued.
  constexpr usize k_TuplesPerScan = usize{186} * 151;
  constexpr float32 k_FirstImageQuality = 4514.3828125f;
  const auto& imageQuality = dataStructure.getDataRefAs<Float32ArrayType>(cellDataPath.createChildPath(ebsdlib::Ang::ImageQuality));
  REQUIRE(imageQuality.getNumberOfTuples() == k_TuplesPerScan * scanSelections.scan_names.size());
  for(usize slice = 0; slice < scanSelections.scan_names.size(); slice++)
  {
    CAPTURE(slice);
    REQUIRE(imageQuality[slice * k_TuplesPerScan] == k_FirstImageQuality);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
  fs::remove(inputFile);
}
