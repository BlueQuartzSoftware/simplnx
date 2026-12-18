#include "OrientationAnalysis/Filters/Algorithms/EbsdToH5Ebsd.hpp"
#include "OrientationAnalysis/Filters/EbsdToH5EbsdFilter.hpp"
#include "OrientationAnalysis/OrientationAnalysis_test_dirs.hpp"

#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Parameters/GeneratedFileListParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include "H5Support/H5Lite.h"
#include "H5Support/H5ScopedSentinel.h"
#include "H5Support/H5Utilities.h"

#include <catch2/catch.hpp>
#include <hdf5.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using namespace nx::core;
using namespace H5Support;

namespace
{

std::string SOutputFilePath;

const herr_t k_GroupDoesNotExist = -5;
const herr_t k_DatasetDoesNotExist = -10;

herr_t ValidateGroupPath(const char* groupPath)
{
  UNSCOPED_INFO(fmt::format("Validating Group: /{}", groupPath));
  hid_t outFileId = H5Utilities::openFile(SOutputFilePath, true);
  H5ScopedFileSentinel scopedFileSentinel(outFileId, true);

  return (H5Utilities::objectExists(outFileId, groupPath) ? 1 : k_GroupDoesNotExist);
}

herr_t ValidateDataset(hid_t exemplarFileId, const char* datasetPath)
{
  UNSCOPED_INFO(fmt::format("Validating Dataset: /{}", datasetPath));

  hid_t outFileId = H5Utilities::openFile(SOutputFilePath, true);
  H5ScopedFileSentinel scopedFileSentinel(outFileId, true);

  if(!H5Utilities::objectExists(outFileId, datasetPath))
  {
    return k_DatasetDoesNotExist;
  }

  std::vector<hsize_t> dims;
  H5T_class_t classType = H5T_NO_CLASS;
  size_t sizeType = 0;
  herr_t err = H5Lite::getDatasetInfo(exemplarFileId, datasetPath, dims, classType, sizeType);
  size_t totalElements = std::accumulate(dims.cbegin(), dims.cend(), static_cast<size_t>(1), std::multiplies<>());

  switch(classType)
  {
  case H5T_INTEGER:
    if(sizeType == 1)
    {
      std::vector<uint8_t> exemplarData(totalElements);
      err = H5Lite::readPointerDataset(exemplarFileId, datasetPath, exemplarData.data());
      REQUIRE(err >= 0);
      std::vector<uint8_t> generatedData(totalElements);
      err = H5Lite::readPointerDataset(outFileId, datasetPath, generatedData.data());
      REQUIRE(err >= 0);
      REQUIRE(exemplarData == generatedData);
    }
    else if(sizeType == 2)
    {
      std::vector<uint16_t> exemplarData(totalElements);
      err = H5Lite::readPointerDataset(exemplarFileId, datasetPath, exemplarData.data());
      REQUIRE(err >= 0);
      std::vector<uint16_t> generatedData(totalElements);
      err = H5Lite::readPointerDataset(outFileId, datasetPath, generatedData.data());
      REQUIRE(err >= 0);
      REQUIRE(exemplarData == generatedData);
    }
    else if(sizeType == 4)
    {
      std::vector<uint32_t> exemplarData(totalElements);
      err = H5Lite::readPointerDataset(exemplarFileId, datasetPath, exemplarData.data());
      REQUIRE(err >= 0);
      std::vector<uint32_t> generatedData(totalElements);
      err = H5Lite::readPointerDataset(outFileId, datasetPath, generatedData.data());
      REQUIRE(err >= 0);
      REQUIRE(exemplarData == generatedData);
    }
    else if(sizeType == 8)
    {
      std::vector<uint64_t> exemplarData(totalElements);
      err = H5Lite::readPointerDataset(exemplarFileId, datasetPath, exemplarData.data());
      REQUIRE(err >= 0);
      std::vector<uint64_t> generatedData(totalElements);
      err = H5Lite::readPointerDataset(outFileId, datasetPath, generatedData.data());
      REQUIRE(err >= 0);
      REQUIRE(exemplarData == generatedData);
    }
    break;
  case H5T_FLOAT:
    if(sizeType == 4)
    {
      std::vector<float32> exemplarData(totalElements);
      err = H5Lite::readPointerDataset(exemplarFileId, datasetPath, exemplarData.data());
      REQUIRE(err >= 0);
      std::vector<float32> generatedData(totalElements);
      err = H5Lite::readPointerDataset(outFileId, datasetPath, generatedData.data());
      REQUIRE(err >= 0);
      REQUIRE(exemplarData == generatedData);
    }
    else if(sizeType == 8)
    {
      std::vector<float64> exemplarData(totalElements);
      err = H5Lite::readPointerDataset(exemplarFileId, datasetPath, exemplarData.data());
      REQUIRE(err >= 0);
      std::vector<float64> generatedData(totalElements);
      err = H5Lite::readPointerDataset(outFileId, datasetPath, generatedData.data());
      REQUIRE(err >= 0);
      REQUIRE(exemplarData == generatedData);
    }
  default:
    break;
  }

  return err;
}

/************************************************************
  Operator function for H5Ovisit.  This function prints the
  name and type of the object passed to it.
 ************************************************************/
herr_t VisitorFunction(hid_t locId, const char* name, const H5O_info_t* info, void* /*operatorData*/)
{
  herr_t status = 0;

  switch(info->type)
  {
  case H5O_TYPE_GROUP:
    status = ValidateGroupPath(name);
    REQUIRE(status >= 1);
    break;
  case H5O_TYPE_DATASET:
    status = ValidateDataset(locId, name);
    REQUIRE(status >= 0);
    break;
  case H5O_TYPE_NAMED_DATATYPE:
  default:
    break;
  }
  return 0;
}

/**
 * @brief
 * @param fileName
 * @return
 */
int TraverseFile(const std::string& fileName)
{
  /*
   * Open file
   */
  hid_t file = H5Fopen(fileName.c_str(), H5F_ACC_RDONLY, H5P_DEFAULT);
  REQUIRE(file > 0);
  /*
   * Begin iteration using H5Ovisit
   */
  herr_t status = H5Ovisit(file, H5_INDEX_NAME, H5_ITER_NATIVE, VisitorFunction, nullptr);
  REQUIRE(status >= 0);

  /*
   * Close and release resources.
   */
  status = H5Fclose(file);
  REQUIRE(status >= 0);

  return 0;
}

const std::string k_ExemplarFilePath = fmt::format("{}/6_5_h5ebsd_exemplar/6_5_h5ebsd_exemplar.h5ebsd", unit_test::k_TestFilesDir);

const auto k_HighToLow = static_cast<ChoicesParameter::ValueType>(nx::core::file_path_generator::Ordering::HighToLow);
const int32 k_StartIndex = 1;
const int32 k_EndIndex = 2;
const int32 k_IncrementIndex = 1;
const uint32 k_PaddingDigits = 1;
const GeneratedFileListParameter::OrderingType k_Ordering = GeneratedFileListParameter::OrderingType::LowToHigh;
const std::string k_InputPath = fmt::format("{}/Small_IN100", unit_test::k_TestFilesDir);
const std::string k_FilePrefix = "Slice_";
const std::string k_FileSuffix;
const std::string k_FileExtension = ".ang";
GeneratedFileListParameter::ValueType KFileListInfo = {.start_index = k_StartIndex,
                                                       .end_index = k_EndIndex,
                                                       .increment_index = k_IncrementIndex,
                                                       .padding_digits = k_PaddingDigits,
                                                       .ordering = k_Ordering,
                                                       .input_path = k_InputPath,
                                                       .file_prefix = k_FilePrefix,
                                                       .file_suffix = k_FileSuffix,
                                                       .file_extension = k_FileExtension};

} // namespace

TEST_CASE("OrientationAnalysis::EbsdToH5Ebsd", "[OrientationAnalysis][EbsdToH5Ebsd]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "Small_IN100.tar.gz", "Small_IN100");
  const nx::core::unit_test::TestFileSentinel testDataSentinel1(nx::core::unit_test::k_TestFilesDir, "6_5_h5ebsd_exemplar.tar.gz", "6_5_h5ebsd_exemplar");

  fs::path inputPath(k_InputPath);
  REQUIRE(fs::exists(inputPath));

  // Set the global variable, so we have access to it later
  SOutputFilePath = fmt::format("{}/ebsd_to_h5ebsd_test.h5ebsd", unit_test::k_BinaryTestOutputDir);

  // Instantiate the filter, a DataStructure object and an Arguments Object
  EbsdToH5EbsdFilter filter;
  DataStructure dataStructure;
  Arguments args;

  // Create default Parameters for the filter.
  // Create default Parameters for the filter.
  args.insertOrAssign(EbsdToH5EbsdFilter::k_ZSpacing_Key, std::make_any<Float32ParameterType::ValueType>(0.25F));
  args.insertOrAssign(EbsdToH5EbsdFilter::k_StackingOrder_Key, std::make_any<ChoicesParameter::ValueType>(k_HighToLow));
  args.insertOrAssign(EbsdToH5EbsdFilter::k_ReferenceFrame_Key, std::make_any<ChoicesParameter::ValueType>(nx::core::ebsd_to_h5_ebsd_input_constants::k_Edax));
  args.insertOrAssign(EbsdToH5EbsdFilter::k_OutputPath_Key, std::make_any<FileSystemPathParameter::ValueType>(fs::path(SOutputFilePath)));
  args.insertOrAssign(EbsdToH5EbsdFilter::k_InputFileListInfo_Key, std::make_any<GeneratedFileListParameter::ValueType>(KFileListInfo));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  ::TraverseFile(k_ExemplarFilePath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("OrientationAnalysis::EbsdToH5Ebsd: Cancellation before publication preserves the destination", "[OrientationAnalysis][EbsdToH5Ebsd]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "Small_IN100.tar.gz", "Small_IN100");
  const fs::path outputPath = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "ebsd_to_h5ebsd_cancellation.h5ebsd";
  const std::string sentinel = "existing h5ebsd bytes";

  for(const bool destinationExists : {true, false})
  {
    DYNAMIC_SECTION((destinationExists ? "Existing destination" : "Absent destination"))
    {
      std::error_code cleanupError;
      fs::remove(outputPath, cleanupError);
      REQUIRE_FALSE(cleanupError);
      if(destinationExists)
      {
        std::ofstream outputStream(outputPath, std::ios::binary);
        REQUIRE(outputStream.is_open());
        outputStream << sentinel;
      }

      EbsdToH5EbsdFilter filter;
      DataStructure dataStructure;
      Arguments args;
      args.insertOrAssign(EbsdToH5EbsdFilter::k_ZSpacing_Key, std::make_any<Float32ParameterType::ValueType>(0.25F));
      args.insertOrAssign(EbsdToH5EbsdFilter::k_StackingOrder_Key, std::make_any<ChoicesParameter::ValueType>(k_HighToLow));
      args.insertOrAssign(EbsdToH5EbsdFilter::k_ReferenceFrame_Key, std::make_any<ChoicesParameter::ValueType>(nx::core::ebsd_to_h5_ebsd_input_constants::k_Edax));
      args.insertOrAssign(EbsdToH5EbsdFilter::k_OutputPath_Key, std::make_any<FileSystemPathParameter::ValueType>(outputPath));
      args.insertOrAssign(EbsdToH5EbsdFilter::k_InputFileListInfo_Key, std::make_any<GeneratedFileListParameter::ValueType>(KFileListInfo));

      auto preflightResult2 = filter.preflight(dataStructure, args).output_actions;
      SIMPLNX_RESULT_REQUIRE_VALID(preflightResult2);
      std::atomic_bool shouldCancel = false;
      bool sawSaveCheckpoint = false;
      const std::string saveMessage = fmt::format("Saving converted data to '{}'", outputPath.string());
      IFilter::MessageHandler cancelAtSaveCheckpoint{[&](const IFilter::Message& message) {
        if(message.type == IFilter::Message::Type::Info && message.message == saveMessage)
        {
          sawSaveCheckpoint = true;
          shouldCancel.store(true);
        }
      }};
      const auto executeResult = filter.execute(dataStructure, args, nullptr, cancelAtSaveCheckpoint, shouldCancel);

      REQUIRE(sawSaveCheckpoint);
      REQUIRE(shouldCancel.load());
      SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
      REQUIRE_FALSE(executeResult.result.errors().empty());
      REQUIRE(executeResult.result.errors().front().code == -1);
      if(destinationExists)
      {
        std::ifstream inputStream(outputPath, std::ios::binary);
        REQUIRE(inputStream.is_open());
        const std::string contents((std::istreambuf_iterator<char>(inputStream)), std::istreambuf_iterator<char>());
        REQUIRE(contents == sentinel);
      }
      else
      {
        REQUIRE_FALSE(fs::exists(outputPath));
      }

      unit_test::CheckArraysInheritTupleDims(dataStructure);
    }
  }
}

TEST_CASE("OrientationAnalysis::EbsdToH5Ebsd: empty file list after preflight", "[OrientationAnalysis][EbsdToH5Ebsd]")
{
  DataStructure dataStructure;
  EbsdToH5EbsdFilter filter;
  auto args = filter.getDefaultArguments();
  const auto output = fs::path(unit_test::k_BinaryTestOutputDir.view()) / "missing_input.h5ebsd";
  args.insertOrAssign(EbsdToH5EbsdFilter::k_OutputPath_Key, output);
  args.insertOrAssign(EbsdToH5EbsdFilter::k_InputFileListInfo_Key, KFileListInfo);
  {
    const unit_test::TestFileSentinel input(unit_test::k_TestFilesDir, "Small_IN100.tar.gz", "Small_IN100");
    const auto preflight = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  }
  // The input directory disappeared after a valid preflight. A fresh preflight and the pending write must agree.
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflight.output_actions);
  REQUIRE(preflight.output_actions.errors().front().code == -60801);

  EbsdToH5EbsdInputValues values{};
  values.input_file_list_info = KFileListInfo;
  values.output_path = output;
  values.z_spacing = 1.0F;
  const std::atomic_bool shouldCancel = false;
  const auto result = EbsdToH5Ebsd(dataStructure, {}, shouldCancel, &values)();
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().front().code == -60801);
}
