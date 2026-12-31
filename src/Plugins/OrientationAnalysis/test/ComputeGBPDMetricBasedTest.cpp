#include <algorithm>
#include <catch2/catch.hpp>

#include "simplnx/Core/Application.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/DynamicTableParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Parameters/NumberBounds.hpp"
#include "simplnx/Parameters/NumericTypeParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include "OrientationAnalysis/Filters/ComputeGBPDMetricBasedFilter.hpp"
#include "OrientationAnalysis/OrientationAnalysis_test_dirs.hpp"
#include "OrientationAnalysisTestUtils.hpp"

#include <EbsdLib/Core/EbsdLibConstants.h>

#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>
namespace fs = std::filesystem;

using namespace nx::core;
using namespace nx::core::constants;
using namespace nx::core::unit_test;

namespace
{
const DataPath k_TriangleDataContainerPath({k_TriangleDataContainerName});
const DataPath k_SmallIN100Path({k_SmallIN100});

const DataPath k_NodeTypesPath = k_TriangleDataContainerPath.createChildPath(k_VertexData).createChildPath(k_NodeType);

const DataPath k_FaceDataPath = k_TriangleDataContainerPath.createChildPath(k_FaceData);
const DataPath k_FaceLabelsPath = k_FaceDataPath.createChildPath(k_FaceLabels);
const DataPath k_FaceNormalsPath = k_FaceDataPath.createChildPath(k_FaceNormals);
const DataPath k_FaceAreasPath = k_FaceDataPath.createChildPath(k_FaceAreas);

const DataPath k_FeatureFaceLabelsPath = k_TriangleDataContainerPath.createChildPath(k_FaceFeatureData).createChildPath(k_FaceLabels);

const DataPath k_AvgEulerAnglesPath = k_SmallIN100Path.createChildPath(k_GrainDataWithSpaces).createChildPath(k_AvgEulerAngles);
const DataPath k_PhasesPath = k_SmallIN100Path.createChildPath(k_GrainDataWithSpaces).createChildPath(k_Phases);
const DataPath k_CrystalStructuresPath = k_SmallIN100Path.createChildPath(k_PhaseData).createChildPath(k_CrystalStructures);

/**
 * @brief Compares two float32 DataArrays after sorting their tuples, so that row ordering does not affect the comparison.
 * This is needed because the GBPD output row order depends on EbsdLib symmetry operator ordering, which may change between versions.
 */
void CompareSortedArrays(const DataStructure& dataStructure, const DataPath& exemplarPath, const DataPath& computedPath)
{
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<DataArray<float32>>(exemplarPath));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<DataArray<float32>>(computedPath));
  const auto& exemplarArray = dataStructure.getDataRefAs<DataArray<float32>>(exemplarPath);
  const auto& computedArray = dataStructure.getDataRefAs<DataArray<float32>>(computedPath);
  REQUIRE(exemplarArray.getNumberOfTuples() == computedArray.getNumberOfTuples());
  REQUIRE(exemplarArray.getNumberOfComponents() == computedArray.getNumberOfComponents());

  const usize numTuples = exemplarArray.getNumberOfTuples();
  const usize numComps = exemplarArray.getNumberOfComponents();

  auto extractAndSort = [numTuples, numComps](const DataArray<float32>& arr) {
    std::vector<std::vector<float32>> rows(numTuples, std::vector<float32>(numComps));
    for(usize i = 0; i < numTuples; i++)
    {
      for(usize c = 0; c < numComps; c++)
      {
        rows[i][c] = arr[i * numComps + c];
      }
    }
    std::ranges::sort(rows);
    return rows;
  };

  auto exemplarRows = extractAndSort(exemplarArray);
  auto computedRows = extractAndSort(computedArray);

  for(usize i = 0; i < numTuples; i++)
  {
    for(usize c = 0; c < numComps; c++)
    {
      float32 diff = std::fabs(exemplarRows[i][c] - computedRows[i][c]);
      INFO(fmt::format("Sorted row {}, comp {}: exemplar={}, computed={}", i, c, exemplarRows[i][c], computedRows[i][c]));
      REQUIRE(diff < unit_test::k_Epsilon);
    }
  }
}

const DataPath k_ExemplarDistributionPath({"6_6_distribution"});
const DataPath k_ExemplarErrorPath({"6_6_errors"});
const DataPath k_ComputedDistributionPath({"NX_distribution"});
const DataPath k_ComputedErrorPath({"NX_errors"});

// Number of data records in the 6.6 exemplar output files: one per symmetry operator for each sample point.
constexpr usize k_NumExemplarRecords = 3624;

/**
 * @brief Counts the data records in a GBCD or GBPD output file: every non-blank line after the one header line.
 *
 * ReadTextDataArray reads only the number of tuples it is given and ignores any records after them, so the tests
 * count the records through the end of the file to catch extra or missing sample points.
 */
usize CountDataRecords(const fs::path& filePath)
{
  std::ifstream inStream(filePath);
  REQUIRE(inStream.is_open());
  std::string line;
  std::getline(inStream, line); // header line
  usize count = 0;
  while(std::getline(inStream, line))
  {
    if(line.find_first_not_of(" \t\r") != std::string::npos)
    {
      count++;
    }
  }
  return count;
}
} // namespace

TEST_CASE("OrientationAnalysis::ComputeGBPDMetricBasedFilter: Valid Filter Execution", "[OrientationAnalysis][ComputeGBPDMetricBasedFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_find_gbpd_metric_based.tar.gz", "6_6_find_gbpd_metric_based");

  auto* filterListPtr = Application::Instance()->getFilterList();

  // Read Exemplar DREAM3D File Input
  auto exemplarInputFilePath = fs::path(fmt::format("{}/6_6_find_gbpd_metric_based/6_6_find_gbpd_metric_based.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(exemplarInputFilePath);

  fs::path exemplarDistOutput(fmt::format("{}/6_6_find_gbpd_metric_based/6_6_gbpd_distribution_1.dat", unit_test::k_TestFilesDir));
  fs::path exemplarErrorsOutput(fmt::format("{}/6_6_find_gbpd_metric_based/6_6_gbpd_distribution_errors_1.dat", unit_test::k_TestFilesDir));
  fs::path computedDistOutput(fmt::format("{}/computed_gbpd_distribution_1.dat", unit_test::k_BinaryTestOutputDir));
  fs::path computedErrorsOutput(fmt::format("{}/computed_gbpd_distribution_errors_1.dat", unit_test::k_BinaryTestOutputDir));

  // Run the ComputeGBCDMetricBased filter
  {
    // Instantiate the filter, a DataStructure object and an Arguments Object
    ComputeGBPDMetricBasedFilter filter;
    Arguments args;

    // Create default Parameters for the filter.
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_PhaseOfInterest_Key, std::make_any<int32>(1));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_LimitDist_Key, std::make_any<float32>(7.0f));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_NumSamplPts_Key, std::make_any<int32>(3000));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_ExcludeTripleLines_Key, std::make_any<bool>(false));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_DistOutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(computedDistOutput));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_ErrOutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(computedErrorsOutput));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_SaveRelativeErr_Key, std::make_any<bool>(false));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_TriangleGeometryPath_Key, std::make_any<DataPath>(k_TriangleDataContainerPath));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_NodeTypesArrayPath_Key, std::make_any<DataPath>(k_NodeTypesPath));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_SurfaceMeshFaceLabelsArrayPath_Key, std::make_any<DataPath>(k_FaceLabelsPath));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_SurfaceMeshFaceNormalsArrayPath_Key, std::make_any<DataPath>(k_FaceNormalsPath));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_SurfaceMeshFaceAreasArrayPath_Key, std::make_any<DataPath>(k_FaceAreasPath));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_SurfaceMeshFeatureFaceLabelsArrayPath_Key, std::make_any<DataPath>(k_FeatureFaceLabelsPath));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_FeatureEulerAnglesArrayPath_Key, std::make_any<DataPath>(k_AvgEulerAnglesPath));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(k_PhasesPath));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(k_CrystalStructuresPath));

    auto boundaryArgs = args;
    for(const int32 count : {1, 5000, 5001, 20000})
    {
      CAPTURE(count);
      boundaryArgs.insertOrAssign(ComputeGBPDMetricBasedFilter::k_NumSamplPts_Key, std::make_any<int32>(count));
      const auto preflight = filter.preflight(dataStructure, boundaryArgs);
      SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
      const bool samplingWarning = std::ranges::any_of(preflight.output_actions.warnings(), [](const Warning& warning) { return warning.code == -8321; });
      CHECK(samplingWarning == (count > 5000));
    }

    // Preflight the filter and check result
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

    // Execute the filter and check the result
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
  }

  // read in exemplar and computed data files for comparison
  {
    auto filter = filterListPtr->createFilter(k_ReadTextDataArrayFilterHandle);
    REQUIRE(nullptr != filter);
    // exemplar distribution
    {
      Arguments args;
      args.insertOrAssign(read_text_data_array_filter::k_InputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(exemplarDistOutput));
      args.insertOrAssign(read_text_data_array_filter::k_ScalarType_Key, std::make_any<NumericTypeParameter::ValueType>(nx::core::NumericType::float32));
      args.insertOrAssign(read_text_data_array_filter::k_NTuples_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{static_cast<double>(k_NumExemplarRecords)}}));
      args.insertOrAssign(read_text_data_array_filter::k_NComp_Key, std::make_any<uint64>(3));
      args.insertOrAssign(read_text_data_array_filter::k_NSkipLines_Key, std::make_any<uint64>(1));
      args.insertOrAssign(read_text_data_array_filter::k_DelimiterChoice_Key, std::make_any<ChoicesParameter::ValueType>(2));
      args.insertOrAssign(read_text_data_array_filter::k_DataArrayPath_Key, std::make_any<DataPath>(k_ExemplarDistributionPath));

      auto executeResult = filter->execute(dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
    }
    // exemplar errors
    {
      Arguments args;
      args.insertOrAssign(read_text_data_array_filter::k_InputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(exemplarErrorsOutput));
      args.insertOrAssign(read_text_data_array_filter::k_ScalarType_Key, std::make_any<NumericTypeParameter::ValueType>(nx::core::NumericType::float32));
      args.insertOrAssign(read_text_data_array_filter::k_NTuples_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{static_cast<double>(k_NumExemplarRecords)}}));
      args.insertOrAssign(read_text_data_array_filter::k_NComp_Key, std::make_any<uint64>(3));
      args.insertOrAssign(read_text_data_array_filter::k_NSkipLines_Key, std::make_any<uint64>(1));
      args.insertOrAssign(read_text_data_array_filter::k_DelimiterChoice_Key, std::make_any<ChoicesParameter::ValueType>(2));
      args.insertOrAssign(read_text_data_array_filter::k_DataArrayPath_Key, std::make_any<DataPath>(k_ExemplarErrorPath));

      auto executeResult = filter->execute(dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
    }
    // computed distribution
    {
      Arguments args;
      args.insertOrAssign(read_text_data_array_filter::k_InputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(computedDistOutput));
      args.insertOrAssign(read_text_data_array_filter::k_ScalarType_Key, std::make_any<NumericTypeParameter::ValueType>(nx::core::NumericType::float32));
      args.insertOrAssign(read_text_data_array_filter::k_NTuples_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{static_cast<double>(k_NumExemplarRecords)}}));
      args.insertOrAssign(read_text_data_array_filter::k_NComp_Key, std::make_any<uint64>(3));
      args.insertOrAssign(read_text_data_array_filter::k_NSkipLines_Key, std::make_any<uint64>(1));
      args.insertOrAssign(read_text_data_array_filter::k_DelimiterChoice_Key, std::make_any<ChoicesParameter::ValueType>(2));
      args.insertOrAssign(read_text_data_array_filter::k_DataArrayPath_Key, std::make_any<DataPath>(k_ComputedDistributionPath));

      auto executeResult = filter->execute(dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
    }
    // computed errors
    {
      Arguments args;
      args.insertOrAssign(read_text_data_array_filter::k_InputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(computedErrorsOutput));
      args.insertOrAssign(read_text_data_array_filter::k_ScalarType_Key, std::make_any<NumericTypeParameter::ValueType>(nx::core::NumericType::float32));
      args.insertOrAssign(read_text_data_array_filter::k_NTuples_Key, std::make_any<DynamicTableParameter::ValueType>(DynamicTableInfo::TableDataType{{static_cast<double>(k_NumExemplarRecords)}}));
      args.insertOrAssign(read_text_data_array_filter::k_NComp_Key, std::make_any<uint64>(3));
      args.insertOrAssign(read_text_data_array_filter::k_NSkipLines_Key, std::make_any<uint64>(1));
      args.insertOrAssign(read_text_data_array_filter::k_DelimiterChoice_Key, std::make_any<ChoicesParameter::ValueType>(2));
      args.insertOrAssign(read_text_data_array_filter::k_DataArrayPath_Key, std::make_any<DataPath>(k_ComputedErrorPath));

      auto executeResult = filter->execute(dataStructure, args);
      SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)
    }
  }

// Write the DataStructure out to the file system
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/Compute_GBPD_Metric_Based.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif

  // The reader above stops after k_NumExemplarRecords tuples, so check that every file ends there.
  REQUIRE(CountDataRecords(exemplarDistOutput) == k_NumExemplarRecords);
  REQUIRE(CountDataRecords(exemplarErrorsOutput) == k_NumExemplarRecords);
  REQUIRE(CountDataRecords(computedDistOutput) == k_NumExemplarRecords);
  REQUIRE(CountDataRecords(computedErrorsOutput) == k_NumExemplarRecords);

  // compare results (sorted to be independent of symmetry operator ordering)
  CompareSortedArrays(dataStructure, k_ExemplarDistributionPath, k_ComputedDistributionPath);
  CompareSortedArrays(dataStructure, k_ExemplarErrorPath, k_ComputedErrorPath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ComputeGBPDMetricBasedFilter: InValid Filter Execution")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "compute_gbcd_metric_based.tar.gz", "compute_gbcd_metric_based");

  // Read Exemplar DREAM3D File Input
  auto exemplarInputFilePath = fs::path(fmt::format("{}/compute_gbcd_metric_based/compute_gbcd_metric_based.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(exemplarInputFilePath);

  fs::path computedDistOutput(fmt::format("{}/computed_gbcd_distribution_1.dat", unit_test::k_BinaryTestOutputDir));
  fs::path computedErrorsOutput(fmt::format("{}/computed_gbcd_distribution_errors_1.dat", unit_test::k_BinaryTestOutputDir));

  // Instantiate the filter, a DataStructure object and an Arguments Object
  ComputeGBPDMetricBasedFilter filter;
  Arguments args;

  // Create default Parameters for the filter.
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_LimitDist_Key, std::make_any<float32>(7.0f));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_ExcludeTripleLines_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_DistOutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(computedDistOutput));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_SaveRelativeErr_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_TriangleGeometryPath_Key, std::make_any<DataPath>(k_TriangleDataContainerPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_NodeTypesArrayPath_Key, std::make_any<DataPath>(k_NodeTypesPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_SurfaceMeshFaceLabelsArrayPath_Key, std::make_any<DataPath>(k_FaceLabelsPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_SurfaceMeshFaceNormalsArrayPath_Key, std::make_any<DataPath>(k_FaceNormalsPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_SurfaceMeshFaceAreasArrayPath_Key, std::make_any<DataPath>(k_FaceAreasPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_SurfaceMeshFeatureFaceLabelsArrayPath_Key, std::make_any<DataPath>(k_FeatureFaceLabelsPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_FeatureEulerAnglesArrayPath_Key, std::make_any<DataPath>(k_AvgEulerAnglesPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(k_PhasesPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(k_CrystalStructuresPath));

  SECTION("Limiting Distance outside the allowed range")
  {
    const float32 limitDist = GENERATE(0.0F, -1.0F, 181.0F);
    CAPTURE(limitDist);
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_LimitDist_Key, std::make_any<float32>(limitDist));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_ErrOutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(computedErrorsOutput));

    const auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions)
    const auto expectedCode = limitDist <= 0.0F ? k_NumberBelowLowerBound : k_NumberAboveUpperBound;
    REQUIRE(result.output_actions.errors().front().code == expectedCode);
    return;
  }
  SECTION("Invalid Number of Sample Points")
  {
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_PhaseOfInterest_Key, std::make_any<int32>(1));
    const int32 invalidCount = GENERATE(0, 20001);
    CAPTURE(invalidCount);
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_NumSamplPts_Key, std::make_any<int32>(invalidCount));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_ErrOutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(computedErrorsOutput));
  }
  SECTION("Invalid Phase Of Interest Value (must be > 0)")
  {
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_PhaseOfInterest_Key, std::make_any<int32>(0));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_NumSamplPts_Key, std::make_any<int32>(3000));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_ErrOutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(computedErrorsOutput));
  }
  SECTION("Invalid Phase Of Interest Value (cannot be > number of ensembles)")
  {
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_PhaseOfInterest_Key, std::make_any<int32>(2));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_NumSamplPts_Key, std::make_any<int32>(3000));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_ErrOutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(computedErrorsOutput));
  }
  SECTION("Invalid Output File Names")
  {
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_PhaseOfInterest_Key, std::make_any<int32>(1));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_NumSamplPts_Key, std::make_any<int32>(3000));
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_ErrOutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(computedDistOutput));
  }

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)
  const int32 count = args.value<int32>(ComputeGBPDMetricBasedFilter::k_NumSamplPts_Key);
  if(count == 0 || count == 20001)
  {
    const auto& errors = preflightResult.output_actions.errors();
    REQUIRE(errors.size() == 1);
    CHECK(errors.front().code == (count == 0 ? k_NumberBelowLowerBound : k_NumberAboveUpperBound));
  }

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result)

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ComputeGBPDMetricBasedFilter: SIMPL Backwards Compatibility", "[OrientationAnalysis][ComputeGBPDMetricBasedFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ComputeGBPDMetricBasedFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ComputeGBPDMetricBasedFilter>::uuid);
  CHECK(args.value<int32>(ComputeGBPDMetricBasedFilter::k_PhaseOfInterest_Key) == 5);
  CHECK(args.value<float32>(ComputeGBPDMetricBasedFilter::k_LimitDist_Key) == 2.5f);
  CHECK(args.value<int32>(ComputeGBPDMetricBasedFilter::k_NumSamplPts_Key) == 5);
  CHECK(args.value<bool>(ComputeGBPDMetricBasedFilter::k_ExcludeTripleLines_Key) == true);
  CHECK(args.value<FileSystemPathParameter::ValueType>(ComputeGBPDMetricBasedFilter::k_DistOutputFile_Key) == fs::path("/test/path/file.txt"));
  CHECK(args.value<FileSystemPathParameter::ValueType>(ComputeGBPDMetricBasedFilter::k_ErrOutputFile_Key) == fs::path("/test/path/file.txt"));
  CHECK(args.value<bool>(ComputeGBPDMetricBasedFilter::k_SaveRelativeErr_Key) == true);
  CHECK(args.value<DataPath>(ComputeGBPDMetricBasedFilter::k_NodeTypesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeGBPDMetricBasedFilter::k_SurfaceMeshFaceLabelsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeGBPDMetricBasedFilter::k_SurfaceMeshFaceNormalsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeGBPDMetricBasedFilter::k_SurfaceMeshFaceAreasArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeGBPDMetricBasedFilter::k_SurfaceMeshFeatureFaceLabelsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeGBPDMetricBasedFilter::k_FeatureEulerAnglesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeGBPDMetricBasedFilter::k_FeaturePhasesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeGBPDMetricBasedFilter::k_TriangleGeometryPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<DataPath>(ComputeGBPDMetricBasedFilter::k_CrystalStructuresArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
}

TEST_CASE("OrientationAnalysis::ComputeGBPDMetricBasedFilter: Cubic Edges Include Their Endpoints", "[OrientationAnalysis][ComputeGBPDMetricBasedFilter]")
{
  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_find_gbpd_metric_based.tar.gz", "6_6_find_gbpd_metric_based");

  auto exemplarInputFilePath = fs::path(fmt::format("{}/6_6_find_gbpd_metric_based/6_6_find_gbpd_metric_based.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(exemplarInputFilePath);

  // Phase 1 must be cubic m-3m, the Laue class whose fundamental region edges this test counts.
  const auto& crystalStructures = dataStructure.getDataRefAs<DataArray<uint32>>(k_CrystalStructuresPath);
  REQUIRE(crystalStructures[1] == static_cast<uint32>(ebsdlib::CrystalStructure::Cubic_High));

  const fs::path computedDistOutput(fmt::format("{}/computed_gbpd_cubic_edges_distribution_1.dat", unit_test::k_BinaryTestOutputDir));
  const fs::path computedErrorsOutput(fmt::format("{}/computed_gbpd_cubic_edges_distribution_errors_1.dat", unit_test::k_BinaryTestOutputDir));

  // With one requested hemisphere point, no golden-section spiral point falls in the m-3m fundamental region, so every
  // sample point comes from the region's edges, sampled every 3 degrees, and each edge includes its exact endpoint:
  // - azimuth 0, zenith 0 through 45 degrees: 16 angles, plus the appended endpoint 45: 17
  // - azimuth 45, zenith 0 through 54.7356 degrees: 19 angles (0 through 54), plus the appended endpoint: 20
  // - the curved edge, azimuth 0 through 45 degrees: 16 angles
  // That is 53 sample points, written once for each of the 24 m-3m symmetry operators. A curved edge that stops at
  // 42 degrees, because 45 / 3 comes out just under 15 in radians, gives 51 sample points and 1,224 records.
  constexpr usize k_ExpectedSamplePoints = 17 + 20 + 16;
  constexpr usize k_NumCubicSymOps = 24;
  constexpr usize k_ExpectedRecords = k_ExpectedSamplePoints * k_NumCubicSymOps;

  ComputeGBPDMetricBasedFilter filter;
  Arguments args;
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_PhaseOfInterest_Key, std::make_any<int32>(1));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_LimitDist_Key, std::make_any<float32>(3.0F));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_NumSamplPts_Key, std::make_any<int32>(1));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_ExcludeTripleLines_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_DistOutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(computedDistOutput));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_ErrOutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(computedErrorsOutput));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_SaveRelativeErr_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_TriangleGeometryPath_Key, std::make_any<DataPath>(k_TriangleDataContainerPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_NodeTypesArrayPath_Key, std::make_any<DataPath>(k_NodeTypesPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_SurfaceMeshFaceLabelsArrayPath_Key, std::make_any<DataPath>(k_FaceLabelsPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_SurfaceMeshFaceNormalsArrayPath_Key, std::make_any<DataPath>(k_FaceNormalsPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_SurfaceMeshFaceAreasArrayPath_Key, std::make_any<DataPath>(k_FaceAreasPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_SurfaceMeshFeatureFaceLabelsArrayPath_Key, std::make_any<DataPath>(k_FeatureFaceLabelsPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_FeatureEulerAnglesArrayPath_Key, std::make_any<DataPath>(k_AvgEulerAnglesPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(k_PhasesPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(k_CrystalStructuresPath));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  REQUIRE(CountDataRecords(computedDistOutput) == k_ExpectedRecords);
  REQUIRE(CountDataRecords(computedErrorsOutput) == k_ExpectedRecords);
}

TEST_CASE("OrientationAnalysis::ComputeGBPDMetricBasedFilter: Face Label range", "[OrientationAnalysis][ComputeGBPDMetricBasedFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::TestFileSentinel testDataSentinel(unit_test::k_TestFilesDir, "compute_gbcd_metric_based.tar.gz", "compute_gbcd_metric_based");

  const fs::path inputFile = fs::path(unit_test::k_TestFilesDir.view()) / "compute_gbcd_metric_based" / "compute_gbcd_metric_based.dream3d";
  DataStructure dataStructure = unit_test::LoadDataStructure(inputFile);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(k_PhasesPath));
  const usize numFeatures = dataStructure.getDataRefAs<Int32ArrayType>(k_PhasesPath).getNumberOfTuples();

  const fs::path distributionOutput = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "gbpd_metric_face_label_range_distribution.dat";
  const fs::path errorsOutput = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "gbpd_metric_face_label_range_errors.dat";
  std::error_code errorCode;
  fs::remove(distributionOutput, errorCode);
  fs::remove(errorsOutput, errorCode);

  ComputeGBPDMetricBasedFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_PhaseOfInterest_Key, std::make_any<int32>(1));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_LimitDist_Key, std::make_any<float32>(7.0F));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_NumSamplPts_Key, std::make_any<int32>(1));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_DistOutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(distributionOutput));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_ErrOutputFile_Key, std::make_any<FileSystemPathParameter::ValueType>(errorsOutput));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_TriangleGeometryPath_Key, std::make_any<DataPath>(k_TriangleDataContainerPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_NodeTypesArrayPath_Key, std::make_any<DataPath>(k_NodeTypesPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_SurfaceMeshFaceLabelsArrayPath_Key, std::make_any<DataPath>(k_FaceLabelsPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_SurfaceMeshFaceNormalsArrayPath_Key, std::make_any<DataPath>(k_FaceNormalsPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_SurfaceMeshFaceAreasArrayPath_Key, std::make_any<DataPath>(k_FaceAreasPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_SurfaceMeshFeatureFaceLabelsArrayPath_Key, std::make_any<DataPath>(k_FeatureFaceLabelsPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_FeatureEulerAnglesArrayPath_Key, std::make_any<DataPath>(k_AvgEulerAnglesPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(k_PhasesPath));
  args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(k_CrystalStructuresPath));

  SECTION("Label equal to the Feature tuple count returns an error and writes no file")
  {
    const DataPath labelsPath = GENERATE_COPY(k_FaceLabelsPath, k_FeatureFaceLabelsPath);
    CAPTURE(labelsPath.toString());
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(labelsPath));
    dataStructure.getDataRefAs<Int32ArrayType>(labelsPath).getDataStoreRef()[1] = static_cast<int32>(numFeatures);
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors()[0].code == -5351);
    REQUIRE_FALSE(fs::exists(distributionOutput));
    REQUIRE_FALSE(fs::exists(errorsOutput));
  }

  SECTION("Feature-level arrays with different tuple counts fail preflight")
  {
    REQUIRE(unit_test::CreateTestDataArray<float32>(dataStructure, "ShortEulerAngles", {numFeatures - 1}, {3}) != nullptr);
    args.insertOrAssign(ComputeGBPDMetricBasedFilter::k_FeatureEulerAnglesArrayPath_Key, std::make_any<DataPath>(DataPath({"ShortEulerAngles"})));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors()[0].code == -8328);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::ComputeGBPDMetricBasedFilter: Legacy conversion takes the geometry from its own array", "[OrientationAnalysis][ComputeGBPDMetricBasedFilter][BackwardsCompatibility]")
{
  // Each legacy path names its own Data Container, so a geometry taken from the wrong path is visible.
  std::ifstream file(fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / "6_5" / "ComputeGBPDMetricBasedFilter.json");
  REQUIRE(file.is_open());
  nlohmann::json json = nlohmann::json::parse(file)["0"];
  for(const auto& [key, value] : json.items())
  {
    if(value.is_object() && value.contains("Data Container Name"))
    {
      value["Data Container Name"] = key;
    }
  }
  const auto result = ComputeGBPDMetricBasedFilter::FromSIMPLJson(json);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  CHECK(result.value().value<DataPath>(ComputeGBPDMetricBasedFilter::k_TriangleGeometryPath_Key) == DataPath({"SurfaceMeshFaceLabelsArrayPath"}));
}
