#include "OrientationAnalysis/utilities/EdaxUpPatternFileReader.hpp"

#include "OrientationAnalysis/utilities/EbsdPatternFileUtilities.hpp"

#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <type_traits>
#include <vector>

namespace nx::core
{
namespace
{
constexpr uint64 k_Version1HeaderSize = 16;
constexpr uint64 k_Version3HeaderSize = 42;
constexpr uint64 k_MinimumPatternDimension = 12;
constexpr uint64 k_MaximumPatternDimension = 4096;
constexpr uint64 k_TargetChunkBytes = 4ULL * 1024ULL * 1024ULL;

template <typename T>
Result<> ReadPayload(const std::filesystem::path& filePath, const EbsdPatternFileInfo& fileInfo, DataArray<T>& outputArray, const std::atomic_bool& shouldCancel,
                     const IFilter::MessageHandler& messageHandler)
{
  std::ifstream stream(filePath, std::ios::binary);
  if(!stream.is_open())
  {
    return MakeErrorResult(k_UpPayloadReadError, fmt::format("Unable to open EBSD pattern file '{}' for pattern import. Check that the file exists and is readable.", filePath.string()));
  }

  stream.seekg(static_cast<std::streamoff>(fileInfo.data_offset), std::ios::beg);
  if(!stream.good())
  {
    return MakeErrorResult(k_UpPayloadReadError, fmt::format("Unable to seek to pattern payload byte offset {} in EBSD pattern file '{}'.", fileInfo.data_offset, filePath.string()));
  }

  const uint64 patternsPerChunk = std::max<uint64>(1, k_TargetChunkBytes / fileInfo.pattern_stride);
  ThrottledMessageHandler progressThrottle(messageHandler);
  progressThrottle.reset(static_cast<usize>(fileInfo.number_of_patterns), "Reading EBSD patterns");

  auto& dataStoreRef = outputArray.getDataStoreRef();
  uint64 completedPatterns = 0;
  while(completedPatterns < fileInfo.number_of_patterns)
  {
    if(shouldCancel)
    {
      return {};
    }

    const uint64 chunkPatternCount = std::min(patternsPerChunk, fileInfo.number_of_patterns - completedPatterns);
    const uint64 requestedBytes = chunkPatternCount * fileInfo.pattern_stride;
    std::vector<uint8> buffer(static_cast<usize>(requestedBytes));
    stream.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(requestedBytes));
    const uint64 actualBytes = static_cast<uint64>(stream.gcount());
    if(actualBytes != requestedBytes)
    {
      return MakeErrorResult(k_UpPayloadReadError, fmt::format("Could not read a complete pattern chunk from EBSD pattern file '{}'. Byte offset: {}. Requested bytes: {}. Actual bytes: {}. "
                                                               "Complete patterns imported before the failure: {}.",
                                                               filePath.string(), fileInfo.data_offset + completedPatterns * fileInfo.pattern_stride, requestedBytes, actualBytes, completedPatterns));
    }

    const uint64 firstElement = completedPatterns * fileInfo.pattern_width * fileInfo.pattern_height;
    const uint64 elementCount = chunkPatternCount * fileInfo.pattern_width * fileInfo.pattern_height;
    std::vector<T> decodedValues(static_cast<usize>(elementCount));
    if constexpr(std::is_same_v<T, uint8>)
    {
      for(uint64 elementIndex = 0; elementIndex < elementCount; elementIndex++)
      {
        decodedValues[static_cast<usize>(elementIndex)] = buffer[static_cast<usize>(elementIndex)];
      }
    }
    else
    {
      for(uint64 elementIndex = 0; elementIndex < elementCount; elementIndex++)
      {
        const usize byteIndex = static_cast<usize>(elementIndex * 2);
        const uint16 value = static_cast<uint16>(buffer[byteIndex]) | static_cast<uint16>(static_cast<uint16>(buffer[byteIndex + 1]) << 8U);
        decodedValues[static_cast<usize>(elementIndex)] = value;
      }
    }

    if(auto* inMemoryStorePtr = dynamic_cast<DataStore<T>*>(&dataStoreRef); inMemoryStorePtr != nullptr)
    {
      std::copy(decodedValues.begin(), decodedValues.end(), inMemoryStorePtr->data() + static_cast<usize>(firstElement));
    }
    else
    {
      for(uint64 elementIndex = 0; elementIndex < elementCount; elementIndex++)
      {
        dataStoreRef.setValue(static_cast<usize>(firstElement + elementIndex), decodedValues[static_cast<usize>(elementIndex)]);
      }
    }

    completedPatterns += chunkPatternCount;
    progressThrottle.incrementPercent(static_cast<usize>(chunkPatternCount), 1);
  }

  return {};
}
} // namespace

EdaxUpPatternFileReader::EdaxUpPatternFileReader(std::filesystem::path filePath)
: m_FilePath(std::move(filePath))
{
}

Result<EbsdPatternFileInfo> EdaxUpPatternFileReader::readFileInfo() const
{
  std::error_code errorCode;
  const uint64 fileSize = std::filesystem::file_size(m_FilePath, errorCode);
  if(errorCode)
  {
    return MakeErrorResult<EbsdPatternFileInfo>(ebsd_pattern_file_utilities::k_FileAccessError,
                                                fmt::format("Unable to determine the size of EBSD pattern file '{}': {}", m_FilePath.string(), errorCode.message()));
  }
  if(fileSize < k_Version1HeaderSize)
  {
    return MakeErrorResult<EbsdPatternFileInfo>(ebsd_pattern_file_utilities::k_ExactReadError,
                                                fmt::format("EBSD pattern file '{}' is {} bytes, but the smallest UP header is {} bytes.", m_FilePath.string(), fileSize, k_Version1HeaderSize));
  }

  auto minimumHeaderResult = ebsd_pattern_file_utilities::ReadExactBytes(m_FilePath, 0, k_Version1HeaderSize);
  if(minimumHeaderResult.invalid())
  {
    return ConvertInvalidResult<EbsdPatternFileInfo>(std::move(minimumHeaderResult));
  }

  const uint32 headerVersion = ebsd_pattern_file_utilities::DecodeUInt32LittleEndian(minimumHeaderResult.value().data());
  if(headerVersion == 2 || headerVersion == 0)
  {
    return MakeErrorResult<EbsdPatternFileInfo>(
        k_UnsupportedUpVersionError,
        fmt::format("EDAX UP file '{}' has unsupported header version {}. Released UP header versions are 1 and 3; version 2 has no defined layout.", m_FilePath.string(), headerVersion));
  }

  const bool isVersion1 = headerVersion == 1;
  const bool usesVersion3Layout = headerVersion >= 3;
  if(!isVersion1 && !usesVersion3Layout)
  {
    return MakeErrorResult<EbsdPatternFileInfo>(k_UnsupportedUpVersionError,
                                                fmt::format("EDAX UP file '{}' has unsupported header version {}. Supported versions are 1 and 3.", m_FilePath.string(), headerVersion));
  }

  const uint64 headerSize = isVersion1 ? k_Version1HeaderSize : k_Version3HeaderSize;
  auto headerResult = ebsd_pattern_file_utilities::ReadExactBytes(m_FilePath, 0, headerSize);
  if(headerResult.invalid())
  {
    return ConvertInvalidResult<EbsdPatternFileInfo>(std::move(headerResult));
  }
  const auto& bytes = headerResult.value();

  EbsdPatternFileInfo fileInfo;
  fileInfo.format_name = "EDAX UP";
  fileInfo.header_version = headerVersion;
  fileInfo.pattern_width = ebsd_pattern_file_utilities::DecodeUInt32LittleEndian(bytes.data() + 4);
  fileInfo.pattern_height = ebsd_pattern_file_utilities::DecodeUInt32LittleEndian(bytes.data() + 8);
  fileInfo.data_offset = ebsd_pattern_file_utilities::DecodeUInt32LittleEndian(bytes.data() + 12);
  fileInfo.file_size = fileSize;

  const std::string extension = ebsd_pattern_file_utilities::NormalizeExtension(m_FilePath);
  fileInfo.pixel_data_type = extension == ".up1" ? DataType::uint8 : DataType::uint16;
  fileInfo.bytes_per_pixel = extension == ".up1" ? 1 : 2;

  if(fileInfo.pattern_width < k_MinimumPatternDimension || fileInfo.pattern_width > k_MaximumPatternDimension || fileInfo.pattern_height < k_MinimumPatternDimension ||
     fileInfo.pattern_height > k_MaximumPatternDimension)
  {
    return MakeErrorResult<EbsdPatternFileInfo>(k_InvalidUpDimensionsError,
                                                fmt::format("EDAX UP file '{}' has pattern dimensions {} x {} pixels. Each dimension must be in the inclusive range {} to {} pixels.",
                                                            m_FilePath.string(), fileInfo.pattern_width, fileInfo.pattern_height, k_MinimumPatternDimension, k_MaximumPatternDimension));
  }
  if(fileInfo.data_offset < headerSize || fileInfo.data_offset >= fileSize)
  {
    return MakeErrorResult<EbsdPatternFileInfo>(k_InvalidUpDataOffsetError,
                                                fmt::format("EDAX UP version {} file '{}' has data offset {}, but the offset must be at least {} and less than the file size {}.",
                                                            fileInfo.header_version, m_FilePath.string(), fileInfo.data_offset, headerSize, fileSize));
  }

  auto pixelCountResult = ebsd_pattern_file_utilities::CheckedMultiply(fileInfo.pattern_width, fileInfo.pattern_height, "the number of pixels per pattern", m_FilePath);
  if(pixelCountResult.invalid())
  {
    return ConvertInvalidResult<EbsdPatternFileInfo>(std::move(pixelCountResult));
  }
  auto strideResult = ebsd_pattern_file_utilities::CheckedMultiply(pixelCountResult.value(), fileInfo.bytes_per_pixel, "the pattern byte stride", m_FilePath);
  if(strideResult.invalid())
  {
    return ConvertInvalidResult<EbsdPatternFileInfo>(std::move(strideResult));
  }
  fileInfo.pattern_stride = strideResult.value();

  std::vector<Warning> warnings;
  if(isVersion1)
  {
    const uint64 payloadBytes = fileSize - fileInfo.data_offset;
    const uint64 residualBytes = payloadBytes % fileInfo.pattern_stride;
    if(residualBytes != 0)
    {
      return MakeErrorResult<EbsdPatternFileInfo>(
          k_InvalidUpPayloadError, fmt::format("EDAX UP version 1 file '{}' has {} payload bytes after offset {}, which is not an integral number of {}-byte patterns. Residual bytes: {}.",
                                               m_FilePath.string(), payloadBytes, fileInfo.data_offset, fileInfo.pattern_stride, residualBytes));
    }
    fileInfo.number_of_patterns = payloadBytes / fileInfo.pattern_stride;
    if(fileInfo.number_of_patterns == 0)
    {
      return MakeErrorResult<EbsdPatternFileInfo>(k_InvalidUpPayloadError,
                                                  fmt::format("EDAX UP version 1 file '{}' contains zero complete patterns after data offset {}.", m_FilePath.string(), fileInfo.data_offset));
    }
  }
  else
  {
    fileInfo.extra_patterns = bytes[16];
    fileInfo.number_of_columns = ebsd_pattern_file_utilities::DecodeUInt32LittleEndian(bytes.data() + 17);
    fileInfo.number_of_rows = ebsd_pattern_file_utilities::DecodeUInt32LittleEndian(bytes.data() + 21);
    fileInfo.is_hexagonal = bytes[25] != 0;
    const float64 xStep = ebsd_pattern_file_utilities::DecodeFloat64LittleEndian(bytes.data() + 26);
    const float64 yStep = ebsd_pattern_file_utilities::DecodeFloat64LittleEndian(bytes.data() + 34);
    if(!std::isfinite(xStep) || !std::isfinite(yStep) || xStep < 0.0 || yStep < 0.0)
    {
      return MakeErrorResult<EbsdPatternFileInfo>(
          k_InvalidUpDimensionsError, fmt::format("EDAX UP version {} file '{}' has invalid scan steps. X step: {} micrometers. Y step: {} micrometers. Values must be finite and nonnegative.",
                                                  fileInfo.header_version, m_FilePath.string(), xStep, yStep));
    }
    if(xStep > 0.0)
    {
      fileInfo.x_step = xStep;
    }
    if(yStep > 0.0)
    {
      fileInfo.y_step = yStep;
    }
    if(xStep == 0.0 || yStep == 0.0)
    {
      warnings.push_back({k_UnknownUpStepWarning, fmt::format("EDAX UP version {} file '{}' has an unknown scan step represented by zero. X step: {} micrometers. Y step: {} micrometers.",
                                                              fileInfo.header_version, m_FilePath.string(), xStep, yStep)});
    }

    auto gridPatternCountResult = ebsd_pattern_file_utilities::CheckedMultiply(fileInfo.number_of_rows.value(), fileInfo.number_of_columns.value(), "the version 3 grid pattern count", m_FilePath);
    if(gridPatternCountResult.invalid())
    {
      return ConvertInvalidResult<EbsdPatternFileInfo>(std::move(gridPatternCountResult));
    }
    fileInfo.number_of_patterns = gridPatternCountResult.value();
    if(fileInfo.number_of_patterns == 0)
    {
      return MakeErrorResult<EbsdPatternFileInfo>(k_InvalidUpPayloadError, fmt::format("EDAX UP version {} file '{}' describes an empty grid with {} rows and {} columns.", fileInfo.header_version,
                                                                                       m_FilePath.string(), fileInfo.number_of_rows.value(), fileInfo.number_of_columns.value()));
    }

    auto gridPayloadSizeResult = ebsd_pattern_file_utilities::CheckedMultiply(fileInfo.number_of_patterns, fileInfo.pattern_stride, "the version 3 grid payload size", m_FilePath);
    if(gridPayloadSizeResult.invalid())
    {
      return ConvertInvalidResult<EbsdPatternFileInfo>(std::move(gridPayloadSizeResult));
    }
    auto gridFileSizeResult = ebsd_pattern_file_utilities::CheckedAdd(fileInfo.data_offset, gridPayloadSizeResult.value(), "the version 3 grid file size", m_FilePath);
    if(gridFileSizeResult.invalid())
    {
      return ConvertInvalidResult<EbsdPatternFileInfo>(std::move(gridFileSizeResult));
    }
    const uint64 oppositeBytesPerPixel = fileInfo.bytes_per_pixel == 1 ? 2 : 1;
    bool matchesOppositePixelWidth = false;
    auto oppositeStrideResult =
        ebsd_pattern_file_utilities::CheckedMultiply(fileInfo.pattern_width * fileInfo.pattern_height, oppositeBytesPerPixel, "the opposite pixel-width pattern stride", m_FilePath);
    if(oppositeStrideResult.valid())
    {
      auto oppositePayloadResult = ebsd_pattern_file_utilities::CheckedMultiply(fileInfo.number_of_patterns, oppositeStrideResult.value(), "the opposite pixel-width grid payload", m_FilePath);
      if(oppositePayloadResult.valid())
      {
        auto oppositeFileSizeResult = ebsd_pattern_file_utilities::CheckedAdd(fileInfo.data_offset, oppositePayloadResult.value(), "the opposite pixel-width file size", m_FilePath);
        matchesOppositePixelWidth = oppositeFileSizeResult.valid() && fileSize == oppositeFileSizeResult.value();
      }
    }

    if(fileSize < gridFileSizeResult.value())
    {
      const std::string extensionHint = matchesOppositePixelWidth ? " The payload size exactly matches the opposite UP pixel width; verify the .up1/.up2 extension." : "";
      return MakeErrorResult<EbsdPatternFileInfo>(matchesOppositePixelWidth ? k_UpExtensionMismatchError : k_InvalidUpPayloadError,
                                                  fmt::format("EDAX UP version {} file '{}' is too small for its grid. Expected at least {} bytes for {} patterns; actual file size: {}.{}",
                                                              fileInfo.header_version, m_FilePath.string(), gridFileSizeResult.value(), fileInfo.number_of_patterns, fileSize, extensionHint));
    }

    const uint64 trailingBytes = fileSize - gridFileSizeResult.value();
    const uint64 declaredExtraBytes = static_cast<uint64>(fileInfo.extra_patterns) * fileInfo.pattern_stride;
    if(fileInfo.extra_patterns > 0)
    {
      warnings.push_back({k_ExtraUpPatternsWarning, fmt::format("EDAX UP version {} file '{}' declares {} extra patterns. They will be skipped; {} grid patterns will be imported.",
                                                                fileInfo.header_version, m_FilePath.string(), fileInfo.extra_patterns, fileInfo.number_of_patterns)});
      if(trailingBytes != declaredExtraBytes)
      {
        warnings.push_back({k_ExtraUpPatternsSizeWarning,
                            fmt::format("EDAX UP version {} file '{}' declares {} extra patterns ({} bytes), but {} trailing bytes follow the grid payload. The complete grid will still be imported.",
                                        fileInfo.header_version, m_FilePath.string(), fileInfo.extra_patterns, declaredExtraBytes, trailingBytes)});
      }
    }
    else if(trailingBytes != 0)
    {
      if(matchesOppositePixelWidth)
      {
        return MakeErrorResult<EbsdPatternFileInfo>(k_UpExtensionMismatchError,
                                                    fmt::format("EDAX UP version {} file '{}' has a payload size that exactly matches the opposite UP pixel width. Verify the .up1/.up2 extension.",
                                                                fileInfo.header_version, m_FilePath.string()));
      }
      return MakeErrorResult<EbsdPatternFileInfo>(
          k_InvalidUpPayloadError, fmt::format("EDAX UP version {} file '{}' has {} undeclared trailing bytes after the complete grid payload. Expected file size: {}. Actual file size: {}.",
                                               fileInfo.header_version, m_FilePath.string(), trailingBytes, gridFileSizeResult.value(), fileSize));
    }
  }

  if(fileInfo.header_version > 3)
  {
    warnings.push_back(
        {k_FutureUpVersionWarning, fmt::format("EDAX UP file '{}' reports header version {}. It will be read using the version 3 layout.", m_FilePath.string(), fileInfo.header_version)});
  }
  if(fileInfo.data_offset != headerSize)
  {
    warnings.push_back({k_UnusualUpDataOffsetWarning, fmt::format("EDAX UP version {} file '{}' uses data offset {}; the usual offset is {}. The file-supplied offset will be used.",
                                                                  fileInfo.header_version, m_FilePath.string(), fileInfo.data_offset, headerSize)});
  }

  Result<EbsdPatternFileInfo> result{fileInfo};
  result.warnings() = std::move(warnings);
  return result;
}

Result<> EdaxUpPatternFileReader::readPatternData(const EbsdPatternFileInfo& fileInfo, IDataArray& outputArray, const std::atomic_bool& shouldCancel,
                                                  const IFilter::MessageHandler& messageHandler) const
{
  const ShapeType& componentShape = outputArray.getComponentShape();
  const auto tupleCount = outputArray.getNumberOfTuples();
  if(outputArray.getDataType() != fileInfo.pixel_data_type || !tupleCount.has_value() || tupleCount->value != fileInfo.number_of_patterns ||
     componentShape != ShapeType{static_cast<usize>(fileInfo.pattern_height), static_cast<usize>(fileInfo.pattern_width)})
  {
    const std::string componentDescription = componentShape.size() == 2 ? fmt::format("{} x {}", componentShape[0], componentShape[1]) : fmt::format("[{}]", fmt::join(componentShape, ", "));
    return MakeErrorResult(k_UpDestinationMismatchError,
                           fmt::format("Output DataArray '{}' does not match EBSD pattern file '{}'. Array type: '{}', tuples: {}, components: {}. File type: '{}', patterns: {}, "
                                       "pattern size: {} x {}.",
                                       outputArray.getName(), m_FilePath.string(), DataTypeToString(outputArray.getDataType()), FormatTupleCount(tupleCount), componentDescription,
                                       DataTypeToString(fileInfo.pixel_data_type), fileInfo.number_of_patterns, fileInfo.pattern_height, fileInfo.pattern_width));
  }

  if(fileInfo.pixel_data_type == DataType::uint8)
  {
    return ReadPayload(m_FilePath, fileInfo, dynamic_cast<UInt8ArrayType&>(outputArray), shouldCancel, messageHandler);
  }
  return ReadPayload(m_FilePath, fileInfo, dynamic_cast<UInt16ArrayType&>(outputArray), shouldCancel, messageHandler);
}
} // namespace nx::core
