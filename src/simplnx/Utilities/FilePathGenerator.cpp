#include "FilePathGenerator.hpp"

#include "simplnx/Utilities/PathUtilities.hpp"

#include <fmt/core.h>

#include <filesystem>

namespace fs = std::filesystem;

namespace nx::core::file_path_generator
{
// -----------------------------------------------------------------------------
std::pair<std::vector<std::string>, bool> GenerateAndValidateFileList(int32 start, int32 end, int32 increment, Ordering order, std::string_view inputPath, std::string_view filePrefix,
                                                                      std::string_view fileSuffix, std::string_view fileExtension, uint32 paddingDigits, bool failFast)
{
  std::vector<std::string> fileList = GenerateFileList(start, end, increment, order, inputPath, filePrefix, fileSuffix, fileExtension, paddingDigits);
  bool missingFiles = false;
  for(const auto& file : fileList)
  {
    if(!std::filesystem::exists(file_utilities::PathFromUtf8(file)))
    {
      missingFiles = true;
      if(failFast)
      {
        break;
      }
    }
  }
  return std::make_pair(std::move(fileList), missingFiles);
}

// -----------------------------------------------------------------------------
std::vector<std::string> GenerateFileList(int32 start, int32 end, int32 increment, Ordering order, std::string_view inputPath, std::string_view filePrefix, std::string_view fileSuffix,
                                          std::string_view fileExtension, uint32 paddingDigits)
{
  std::vector<std::string> fileList;
  if(!fs::exists(file_utilities::PathFromUtf8(inputPath)))
  {
    return fileList;
  }
  if(increment < 1)
  {
    return fileList;
  }
  int32 index = 0;
  std::string paddingSpecifier = paddingDigits >= 1 ? fmt::format(":0{}d", paddingDigits) : "";
  const std::string formatString = fmt::format("{{}}/{{}}{{{}}}{{}}{{}}", paddingSpecifier);
  for(int32 i = 0; i < (end - start) + 1; i += increment)
  {
    if(order == Ordering::LowToHigh)
    {
      index = start + i;
    }
    else
    {
      index = end - i;
    }
    std::string filePath = fmt::format(fmt::runtime(formatString), inputPath, filePrefix, index, fileSuffix, fileExtension);
    fileList.push_back(filePath);
  }

  return fileList;
}

// -----------------------------------------------------------------------------
std::string GenerateExampleFile(int32 start, int32 end, int32 /*increment*/, Ordering order, std::string_view /*inputPath*/, std::string_view filePrefix, std::string_view fileSuffix,
                                std::string_view fileExtension, uint32 paddingDigits)
{
  int32 index = 0;
  std::string paddingSpecifier = paddingDigits >= 1 ? fmt::format(":0{}d", paddingDigits) : "";
  const std::string formatString = fmt::format("{{}}{{{}}}{{}}{{}}", paddingSpecifier);
  if(order == Ordering::LowToHigh)
  {
    index = start;
  }
  else
  {
    index = end;
  }
  std::string filePath = fmt::format(fmt::runtime(formatString), filePrefix, index, fileSuffix, fileExtension);
  return filePath;
}
} // namespace nx::core::file_path_generator
