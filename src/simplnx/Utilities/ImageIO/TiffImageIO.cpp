#include "TiffImageIO.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/Common/TypesUtility.hpp"

#include <iterator>
#include <tiffio.h>

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cstdarg>
#include <cstring>
#include <limits>
#include <vector>

using namespace nx::core;

namespace
{
constexpr int32_t k_ErrorOpenFailed = -20100;
constexpr int32_t k_ErrorReadMetadataFailed = -20101;
constexpr int32_t k_ErrorReadPixelFailed = -20102;
constexpr int32_t k_ErrorWriteFailed = -20103;
constexpr int32_t k_ErrorUnsupportedFormat = -20104;
constexpr int32_t k_ErrorBufferSizeMismatch = -20105;
constexpr int32_t k_ErrorInvalidPage = -20106;
constexpr nx::core::int32 k_WarningOriginOmitted = -20107;
constexpr nx::core::int32 k_ErrorWriteDirectory = -20108;
constexpr nx::core::int32 k_ErrorWriteOrigin = -20109;

/**
 * @class TiffFile
 * @brief Owns one TIFF handle and its per-handle diagnostic state.
 *
 * The constructor owns the open-options sequence and frees the options after open.
 * libTiff copies the options into the TIFF handle. libTiff stores the address of
 * m_ErrorMessage as user data. Therefore, this object is not copyable or movable.
 */
class TiffFile
{
public:
  /**
   * @brief Opens one TIFF file with local error and warning handlers.
   * @param pathStr Supplies the narrow native file path.
   * @param mode Supplies the libtiff open mode.
   */
  TiffFile(const std::string& pathStr, const char* mode)
  {
    TIFFOpenOptions* optsPtr = TIFFOpenOptionsAlloc();
    if(optsPtr == nullptr)
    {
      m_ErrorMessage = "TIFFOpenOptionsAlloc failed";
      return;
    }
    TIFFOpenOptionsSetErrorHandlerExtR(optsPtr, ErrorHandler, &m_ErrorMessage);
    TIFFOpenOptionsSetWarningHandlerExtR(optsPtr, WarningHandler, nullptr);
    m_Tiff = TIFFOpenExt(pathStr.c_str(), mode, optsPtr);
    TIFFOpenOptionsFree(optsPtr);
  }

  ~TiffFile() noexcept
  {
    if(m_Tiff != nullptr)
    {
      TIFFClose(m_Tiff);
    }
  }

  TiffFile(const TiffFile&) = delete;
  TiffFile& operator=(const TiffFile&) = delete;
  TiffFile(TiffFile&&) = delete;
  TiffFile& operator=(TiffFile&&) = delete;

  TIFF* get() const
  {
    return m_Tiff;
  }

  bool valid() const
  {
    return m_Tiff != nullptr;
  }

  // Use a stable fallback when libtiff fails without a diagnostic string.
  std::string_view errorMessage() const
  {
    return m_ErrorMessage.empty() ? std::string_view{"unknown error"} : std::string_view{m_ErrorMessage};
  }

private:
  // Store the diagnostic in this handle's user data. Returning one prevents
  // libtiff from forwarding the same error to its global stderr handler.
  static int ErrorHandler(TIFF* /*tif*/, void* user_data, const char* /*module*/, const char* formatStr, va_list args)
  {
    if(user_data == nullptr || formatStr == nullptr)
    {
      return 1;
    }
    char buf[1024];
    vsnprintf(std::data(buf), sizeof(buf), formatStr, args);
    *static_cast<std::string*>(user_data) = std::data(buf);
    return 1;
  }

  // Suppress optional libtiff warnings so library consumers receive Result diagnostics only.
  static int WarningHandler(TIFF* /*tif*/, void* /*user_data*/, const char* /*module*/, const char* /*formatStr*/, va_list /*args*/)
  {
    return 1;
  }

  TIFF* m_Tiff = nullptr;
  std::string m_ErrorMessage;
};

/**
 * @brief Converts supported TIFF sample tags to a simplnx data type.
 * @param tiff Supplies an open TIFF handle.
 * @return uint8_t, uint16, or float32, or an unsupported-format error.
 * @pre Tiff is valid.
 *
 * The function rejects bilevel, palette, int32, float64, and unknown combinations.
 * It does not silently convert them to uint8_t.
 */
Result<DataType> DetermineTiffDataType(TIFF* tiff)
{
  uint16_t bitsPerSample = 8;
  uint16_t sampleFormat = SAMPLEFORMAT_UINT;

  // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
  TIFFGetFieldDefaulted(tiff, TIFFTAG_BITSPERSAMPLE, &bitsPerSample);
  TIFFGetFieldDefaulted(tiff, TIFFTAG_SAMPLEFORMAT, &sampleFormat);
  // NOLINTEND(cppcoreguidelines-pro-type-vararg)

  if(sampleFormat == SAMPLEFORMAT_UINT)
  {
    if(bitsPerSample == 8)
    {
      return {DataType::uint8};
    }
    if(bitsPerSample == 16)
    {
      return {DataType::uint16};
    }
  }
  else if(sampleFormat == SAMPLEFORMAT_IEEEFP && bitsPerSample == 32)
  {
    return {DataType::float32};
  }

  return MakeErrorResult<DataType>(k_ErrorUnsupportedFormat,
                                   fmt::format("Unsupported TIFF pixel format: bits-per-sample={}, sample-format={}. Supported combinations are (8, UINT), (16, UINT), (32, IEEEFP).", bitsPerSample,
                                               static_cast<int>(sampleFormat)));
}

// Decode each uint8_t tile through libTiff's RGBA converter.
// Reuse one tile raster and one converted row to keep memory bounded.
Result<> ReadTiledUInt8Rows(const TiffFile& tiffFile, const std::string& pathStr, uint32_t width, uint32_t height, uint16_t samplesPerPixel, const IImageIO::ReadRowCallbackType& callback)
{
  TIFF* tiffPtr = tiffFile.get();
  if(samplesPerPixel == 0 || samplesPerPixel > 4)
  {
    return MakeErrorResult(k_ErrorUnsupportedFormat,
                           fmt::format("Tiled uint8_t TIFF '{}' has {} samples per pixel. The RGBA decoder supports component counts from 1 through 4.", pathStr, samplesPerPixel));
  }

  uint32_t tileWidth = 0;
  uint32_t tileHeight = 0;
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
  if(TIFFGetField(tiffPtr, TIFFTAG_TILEWIDTH, &tileWidth) == 0 || TIFFGetField(tiffPtr, TIFFTAG_TILELENGTH, &tileHeight) == 0 || tileWidth == 0 || tileHeight == 0)
  {
    return MakeErrorResult(k_ErrorReadMetadataFailed, fmt::format("Failed to read valid TIFF tile dimensions from '{}': {}", pathStr, tiffFile.errorMessage()));
  }

  constexpr usize k_MaxUSize = std::numeric_limits<usize>::max();
  if(static_cast<usize>(tileWidth) > k_MaxUSize / static_cast<usize>(tileHeight))
  {
    return MakeErrorResult(k_ErrorReadMetadataFailed, fmt::format("TIFF '{}' tile dimensions {} by {} overflow the platform element-count limit.", pathStr, tileWidth, tileHeight));
  }
  const usize tilePixelCount = static_cast<usize>(tileWidth) * static_cast<usize>(tileHeight);
  if(tilePixelCount > k_MaxUSize / sizeof(uint32_t))
  {
    return MakeErrorResult(k_ErrorReadMetadataFailed, fmt::format("TIFF '{}' tile dimensions {} by {} require more RGBA bytes than the platform supports.", pathStr, tileWidth, tileHeight));
  }
  if(static_cast<usize>(tileWidth) > k_MaxUSize / static_cast<usize>(samplesPerPixel))
  {
    return MakeErrorResult(k_ErrorReadMetadataFailed, fmt::format("TIFF '{}' tile width {} and component count {} overflow the platform row-element limit.", pathStr, tileWidth, samplesPerPixel));
  }

  constexpr uint32_t k_MaxSignedOffset = static_cast<uint32_t>(std::numeric_limits<int>::max());
  if((width > 0 && width - 1 > k_MaxSignedOffset) || (height > 0 && height - 1 > k_MaxSignedOffset))
  {
    return MakeErrorResult(k_ErrorUnsupportedFormat,
                           fmt::format("Tiled uint8_t TIFF '{}' dimensions {} by {} exceed the RGBA decoder's signed offset limit of {}.", pathStr, width, height, k_MaxSignedOffset));
  }

  std::array<char, 1024> errorMessage = {};
  TIFFRGBAImage image = {};
  if(TIFFRGBAImageBegin(&image, tiffPtr, 0, errorMessage.data()) == 0)
  {
    const std::string_view diagnostic = errorMessage[0] == '\0' ? tiffFile.errorMessage() : std::string_view{errorMessage.data()};
    return MakeErrorResult(k_ErrorReadPixelFailed, fmt::format("Failed to initialize the tiled uint8_t TIFF decoder for '{}': {}", pathStr, diagnostic));
  }
  auto imageGuard = MakeScopeGuard([&image]() noexcept { TIFFRGBAImageEnd(&image); });
  image.req_orientation = ORIENTATION_TOPLEFT;

  uint16_t orientation = ORIENTATION_TOPLEFT;
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
  TIFFGetFieldDefaulted(tiffPtr, TIFFTAG_ORIENTATION, &orientation);
  const bool flipX = orientation == ORIENTATION_TOPRIGHT || orientation == ORIENTATION_BOTRIGHT || orientation == ORIENTATION_RIGHTTOP || orientation == ORIENTATION_RIGHTBOT;
  const bool flipY = orientation == ORIENTATION_BOTRIGHT || orientation == ORIENTATION_BOTLEFT || orientation == ORIENTATION_RIGHTBOT || orientation == ORIENTATION_LEFTBOT;

  std::vector<uint32_t> rgbaTile(tilePixelCount);
  std::vector<uint8_t> convertedRow(static_cast<usize>(tileWidth) * samplesPerPixel);
  for(uint32_t tileY = 0; tileY < height; tileY += tileHeight)
  {
    for(uint32_t tileX = 0; tileX < width; tileX += tileWidth)
    {
      const uint32_t validWidth = std::min(tileWidth, width - tileX);
      const uint32_t validHeight = std::min(tileHeight, height - tileY);

      image.row_offset = static_cast<int>(tileY);
      image.col_offset = static_cast<int>(tileX);
      if(TIFFRGBAImageGet(&image, rgbaTile.data(), validWidth, validHeight) == 0)
      {
        return MakeErrorResult(k_ErrorReadPixelFailed, fmt::format("Failed to decode tiled TIFF '{}' at ({}, {}): {}", pathStr, tileX, tileY, tiffFile.errorMessage()));
      }

      // libtiff mirrors pixels inside each region. This origin mapping completes the mirror across the full image.
      const usize outputColumn = flipX ? static_cast<usize>(width - tileX - validWidth) : static_cast<usize>(tileX);
      const usize outputRow = flipY ? static_cast<usize>(height - tileY - validHeight) : static_cast<usize>(tileY);
      for(usize localRow = 0; localRow < validHeight; ++localRow)
      {
        const usize rgbaRowOffset = localRow * validWidth;
        for(usize localColumn = 0; localColumn < validWidth; ++localColumn)
        {
          const uint32_t rgba = rgbaTile[rgbaRowOffset + localColumn];
          const std::array<uint8_t, 4> components = {static_cast<uint8_t>(TIFFGetR(rgba)), static_cast<uint8_t>(TIFFGetG(rgba)), static_cast<uint8_t>(TIFFGetB(rgba)),
                                                     static_cast<uint8_t>(TIFFGetA(rgba))};
          const usize destinationOffset = localColumn * samplesPerPixel;
          std::copy_n(components.begin(), samplesPerPixel, convertedRow.begin() + static_cast<std::ptrdiff_t>(destinationOffset));
        }

        Result<> result = callback(outputRow + localRow, outputColumn, validWidth, std::span<const uint8_t>(convertedRow.data(), static_cast<usize>(validWidth) * samplesPerPixel));
        if(result.invalid())
        {
          return result;
        }
      }
    }
  }

  return {};
}

/**
 * @brief Builds the list of readable page (directory) indices in a multi-directory TIFF,
 * mirroring ITK 5.4.4's directory classification (itkTIFFReaderInternal.cxx / itkTIFFImageIO.cxx):
 * a directory whose SubfileType is 0 is a real page; a directory flagged FILETYPE_REDUCEDIMAGE
 * or FILETYPE_MASK is an ignored subfile (reduced-resolution pyramid level or transparency mask).
 *
 * If any real (SubfileType == 0) pages exist, only those are returned; otherwise every non-ignored
 * directory is returned. This makes the returned count identical to ITK's
 * numPages = (realPages > 0) ? realPages : (totalDirs - ignored). Falls back to {0} so a
 * single-image TIFF that omits the SubfileType tag still yields exactly one page.
 *
 * The returned vector's size is the page count; index i maps page i to its TIFF directory number.
 * Restores the TIFF to directory 0 before returning.
 */
std::vector<uint16_t> CollectPageDirectories(TIFF* tiff)
{
  const uint16_t total = TIFFNumberOfDirectories(tiff);
  std::vector<uint16_t> realPages;
  std::vector<uint16_t> nonIgnored;
  for(uint16_t d = 0; d < total; ++d)
  {
    uint32_t subfiletype = 0;
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
    const bool hasTag = TIFFGetField(tiff, TIFFTAG_SUBFILETYPE, &subfiletype) != 0;
    const bool ignored = hasTag && (((subfiletype & FILETYPE_REDUCEDIMAGE) != 0) || ((subfiletype & FILETYPE_MASK) != 0));
    if(hasTag && subfiletype == 0)
    {
      realPages.push_back(d);
    }
    if(!ignored)
    {
      nonIgnored.push_back(d);
    }
    TIFFReadDirectory(tiff);
  }
  TIFFSetDirectory(tiff, 0);

  std::vector<uint16_t>& pages = realPages.empty() ? nonIgnored : realPages;
  if(pages.empty())
  {
    return {0};
  }
  return pages;
}

/**
 * @brief Maps a TIFF SampleFormat tag value to the format-neutral page sample format.
 */
IImageIO::SampleFormat ToPageSampleFormat(uint16_t tiffSampleFormat)
{
  switch(tiffSampleFormat)
  {
  case SAMPLEFORMAT_UINT:
    return IImageIO::SampleFormat::Unsigned;
  case SAMPLEFORMAT_INT:
    return IImageIO::SampleFormat::Signed;
  case SAMPLEFORMAT_IEEEFP:
    return IImageIO::SampleFormat::Float;
  default:
    return IImageIO::SampleFormat::Unknown;
  }
}

/**
 * @brief Converts a TIFF resolution to a pixel spacing.
 * @param tagPresent False when the file has no resolution tag.
 * @param pixelsPerUnit Resolution read from the tag.
 * @return 1 without a tag, 0 for a stored zero so that validation can reject it, and the reciprocal otherwise.
 */
float32 ResolutionToSpacing(bool tagPresent, float32 pixelsPerUnit)
{
  if(!tagPresent)
  {
    return 1.0F;
  }
  return pixelsPerUnit == 0.0F ? 0.0F : 1.0F / pixelsPerUnit;
}
} // namespace

Result<ImageMetadata> TiffImageIO::readMetadata(const std::filesystem::path& filePath) const
{
  std::string pathStr = filePath.string();
  TiffFile tiffFile(pathStr, "r");
  if(!tiffFile.valid())
  {
    return MakeErrorResult<ImageMetadata>(k_ErrorOpenFailed, fmt::format("Failed to open TIFF file '{}': {}", pathStr, tiffFile.errorMessage()));
  }

  TIFF* tiffPtr = tiffFile.get();

  uint32_t width = 0;
  uint32_t height = 0;
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
  if(TIFFGetField(tiffPtr, TIFFTAG_IMAGEWIDTH, &width) == 0 || TIFFGetField(tiffPtr, TIFFTAG_IMAGELENGTH, &height) == 0)
  {
    return MakeErrorResult<ImageMetadata>(k_ErrorReadMetadataFailed, fmt::format("Failed to read TIFF dimensions from '{}': {}", pathStr, tiffFile.errorMessage()));
  }

  // TIFF defines a default of one, but this backend requires an explicit tag.
  // This restriction avoids treating malformed multichannel data as grayscale.
  uint16_t samplesPerPixel = 0;
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
  if(TIFFGetField(tiffPtr, TIFFTAG_SAMPLESPERPIXEL, &samplesPerPixel) == 0)
  {
    return MakeErrorResult<ImageMetadata>(k_ErrorReadMetadataFailed, fmt::format("Required TIFF tag SamplesPerPixel is missing from '{}'", pathStr));
  }

  Result<DataType> dataTypeResult = DetermineTiffDataType(tiffPtr);
  if(dataTypeResult.invalid())
  {
    return ConvertResultTo<ImageMetadata>(ConvertResult(std::move(dataTypeResult)), {});
  }

  ImageMetadata metadata;
  metadata.width = static_cast<usize>(width);
  metadata.height = static_cast<usize>(height);
  metadata.num_components = static_cast<usize>(samplesPerPixel);
  metadata.data_type = dataTypeResult.value();
  // Count only real pages, excluding reduced-resolution / mask subfiles, to match ITK.
  // CollectPageDirectories() restores the TIFF to directory 0, so the origin/spacing reads
  // below still come from directory 0.
  metadata.num_pages = CollectPageDirectories(tiffPtr).size();

  // X and Y position tags supply optional origin metadata.
  float xPosition = 0.0f;
  float yPosition = 0.0f;
  bool hasOrigin = false;
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
  if(TIFFGetField(tiffPtr, TIFFTAG_XPOSITION, &xPosition) != 0)
  {
    hasOrigin = true;
  }
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
  if(TIFFGetField(tiffPtr, TIFFTAG_YPOSITION, &yPosition) != 0)
  {
    hasOrigin = true;
  }
  if(hasOrigin)
  {
    metadata.origin = FloatVec3Type(xPosition, yPosition, 0.0f);
  }

  // X and Y resolution tags supply optional spacing metadata.
  float xRes = 0.0f;
  float yRes = 0.0f;
  // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
  const bool hasXResolution = TIFFGetField(tiffPtr, TIFFTAG_XRESOLUTION, &xRes) != 0;
  const bool hasYResolution = TIFFGetField(tiffPtr, TIFFTAG_YRESOLUTION, &yRes) != 0;
  // NOLINTEND(cppcoreguidelines-pro-type-vararg)
  if(hasXResolution || hasYResolution)
  {
    const float32 xSpacing = ResolutionToSpacing(hasXResolution, xRes);
    const float32 ySpacing = ResolutionToSpacing(hasYResolution, yRes);
    metadata.spacing = FloatVec3Type(xSpacing, ySpacing, 1.0F);
  }

  return {std::move(metadata)};
}

// -----------------------------------------------------------------------------
Result<std::vector<IImageIO::PageMetadata>> TiffImageIO::readPageLayouts(const std::filesystem::path& filePath) const
{
  const std::string pathStr = filePath.string();
  TiffFile file(pathStr, "r");
  if(!file.valid())
  {
    return MakeErrorResult<std::vector<PageMetadata>>(k_ErrorOpenFailed, fmt::format("Failed to open TIFF '{}': {}", pathStr, file.errorMessage()));
  }
  TIFF* tiffPtr = file.get();
  const auto directories = CollectPageDirectories(tiffPtr);
  std::vector<PageMetadata> layouts;
  layouts.reserve(directories.size());
  usize directory = 0;
  for(usize page = 0; page < directories.size(); ++page)
  {
    // CollectPageDirectories restores directory 0. Advance only forwards so reading
    // layouts does not repeatedly traverse the IFD chain from the beginning.
    while(directory < directories[page])
    {
      if(TIFFReadDirectory(tiffPtr) == 0)
      {
        return MakeErrorResult<std::vector<PageMetadata>>(k_ErrorReadMetadataFailed, fmt::format("Cannot select page {} of TIFF '{}': {}", page, pathStr, file.errorMessage()));
      }
      ++directory;
    }
    nx::core::uint32 width = 0;
    nx::core::uint32 height = 0;
    nx::core::uint16 components = 0;
    nx::core::uint16 bits = 1;
    nx::core::uint16 format = SAMPLEFORMAT_UINT;
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
    if(TIFFGetField(tiffPtr, TIFFTAG_IMAGEWIDTH, &width) == 0 || TIFFGetField(tiffPtr, TIFFTAG_IMAGELENGTH, &height) == 0)
    {
      return MakeErrorResult<std::vector<PageMetadata>>(k_ErrorReadMetadataFailed, fmt::format("Cannot read dimensions of page {} of TIFF '{}': {}", page, pathStr, file.errorMessage()));
    }
    // readMetadata() requires an explicit SamplesPerPixel tag on page 0. A page without the tag reports 0 components,
    // so it never matches page 0. Bits and format use the same defaulted tags as DetermineTiffDataType().
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
    if(TIFFGetField(tiffPtr, TIFFTAG_SAMPLESPERPIXEL, &components) == 0)
    {
      components = 0;
    }
    // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
    TIFFGetFieldDefaulted(tiffPtr, TIFFTAG_BITSPERSAMPLE, &bits);
    TIFFGetFieldDefaulted(tiffPtr, TIFFTAG_SAMPLEFORMAT, &format);
    // NOLINTEND(cppcoreguidelines-pro-type-vararg)
    layouts.push_back({.width = width, .height = height, .num_components = components, .bits_per_sample = bits, .sample_format = ToPageSampleFormat(format)});
  }
  return {std::move(layouts)};
}

// -----------------------------------------------------------------------------
Result<> TiffImageIO::readPixelData(const std::filesystem::path& filePath, std::span<uint8_t> buffer, usize pageIndex) const
{
  Result<ImageMetadata> metadataResult = readMetadata(filePath);
  if(metadataResult.invalid())
  {
    return ConvertResult(std::move(metadataResult));
  }
  const ImageMetadata& metadata = metadataResult.value();
  const usize bytesPerElement = GetDataTypeSize(metadata.data_type);
  const usize rowBytes = metadata.width * metadata.num_components * bytesPerElement;
  const usize expectedSize = rowBytes * metadata.height;
  if(buffer.size() != expectedSize)
  {
    return MakeErrorResult(k_ErrorBufferSizeMismatch, fmt::format("Buffer size {} does not match expected size {} for TIFF image '{}'", buffer.size(), expectedSize, filePath.string()));
  }

  return readPixelDataRows(
      filePath,
      [&](usize row, usize columnOffset, usize pixelCount, std::span<const uint8_t> pixels) -> Result<> {
        const usize byteOffset = row * rowBytes + columnOffset * metadata.num_components * bytesPerElement;
        const usize byteCount = pixelCount * metadata.num_components * bytesPerElement;
        std::memcpy(buffer.data() + byteOffset, pixels.data(), byteCount);
        return {};
      },
      pageIndex);
}

// -----------------------------------------------------------------------------
Result<> TiffImageIO::readPixelDataRows(const std::filesystem::path& filePath, const ReadRowCallbackType& callback, usize pageIndex) const
{
  const std::string pathStr = filePath.string();
  TiffFile tiffFile(pathStr, "r");
  if(!tiffFile.valid())
  {
    return MakeErrorResult(k_ErrorOpenFailed, fmt::format("Failed to open TIFF file '{}': {}", pathStr, tiffFile.errorMessage()));
  }

  TIFF* tiffPtr = tiffFile.get();

  // Map the requested page to its TIFF directory, skipping reduced-resolution / mask subfiles so
  // pageIndex indexes the same set of pages that readMetadata() counts (0-based, [0, numPages)).
  const std::vector<uint16_t> pageDirs = CollectPageDirectories(tiffPtr);
  if(pageIndex >= pageDirs.size())
  {
    return MakeErrorResult(k_ErrorInvalidPage, fmt::format("Page index {} is out of range for TIFF '{}', which has {} page(s)", pageIndex, pathStr, pageDirs.size()));
  }
  const uint16_t mappedDir = pageDirs[pageIndex];
  if(TIFFSetDirectory(tiffPtr, mappedDir) == 0)
  {
    return MakeErrorResult(k_ErrorReadPixelFailed, fmt::format("Failed to select directory {} in TIFF '{}': {}", mappedDir, pathStr, tiffFile.errorMessage()));
  }

  // Read this page's own geometry rather than assuming directory 0's dimensions, since pages in a
  // multi-directory TIFF can differ in size / component count / data type.
  uint32_t width = 0;
  uint32_t height = 0;
  uint16_t samplesPerPixel = 0;
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
  if(TIFFGetField(tiffPtr, TIFFTAG_IMAGEWIDTH, &width) == 0 || TIFFGetField(tiffPtr, TIFFTAG_IMAGELENGTH, &height) == 0 || TIFFGetField(tiffPtr, TIFFTAG_SAMPLESPERPIXEL, &samplesPerPixel) == 0)
  {
    return MakeErrorResult(k_ErrorReadMetadataFailed, fmt::format("Failed to read required TIFF dimensions/components from '{}': {}", pathStr, tiffFile.errorMessage()));
  }

  Result<DataType> dataTypeResult = DetermineTiffDataType(tiffPtr);
  if(dataTypeResult.invalid())
  {
    return ConvertResult(std::move(dataTypeResult));
  }
  const usize bytesPerElement = GetDataTypeSize(dataTypeResult.value());
  const usize pixelBytes = static_cast<usize>(samplesPerPixel) * bytesPerElement;

  if(TIFFIsTiled(tiffPtr) != 0 && dataTypeResult.value() == DataType::uint8)
  {
    return ReadTiledUInt8Rows(tiffFile, pathStr, width, height, samplesPerPixel, callback);
  }

  uint16_t planarConfig = PLANARCONFIG_CONTIG;
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
  TIFFGetFieldDefaulted(tiffPtr, TIFFTAG_PLANARCONFIG, &planarConfig);
  if(planarConfig != PLANARCONFIG_CONTIG)
  {
    return MakeErrorResult(k_ErrorUnsupportedFormat, fmt::format("Planar-separate TIFF data is not supported for '{}'.", pathStr));
  }

  // Check if the image is tiled
  if(TIFFIsTiled(tiffPtr) != 0)
  {
    uint32_t tileWidth = 0;
    uint32_t tileHeight = 0;
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
    if(TIFFGetField(tiffPtr, TIFFTAG_TILEWIDTH, &tileWidth) == 0 || TIFFGetField(tiffPtr, TIFFTAG_TILELENGTH, &tileHeight) == 0 || tileWidth == 0 || tileHeight == 0)
    {
      return MakeErrorResult(k_ErrorReadMetadataFailed, fmt::format("Failed to read valid TIFF tile dimensions from '{}': {}", pathStr, tiffFile.errorMessage()));
    }

    const tmsize_t encodedTileSize = TIFFTileSize(tiffPtr);
    const usize tileRowBytes = static_cast<usize>(tileWidth) * pixelBytes;
    const usize computedTileSize = tileRowBytes * static_cast<usize>(tileHeight);
    if(encodedTileSize <= 0)
    {
      return MakeErrorResult(k_ErrorReadMetadataFailed, fmt::format("TIFFTileSize returned {} for '{}': {}", encodedTileSize, pathStr, tiffFile.errorMessage()));
    }
    // One reusable tile buffer bounds memory for tiled input. The computed size
    // protects row access when libtiff reports a smaller encoded size.
    std::vector<uint8_t> tileBuffer(std::max(static_cast<usize>(encodedTileSize), computedTileSize));

    for(uint32_t tileY = 0; tileY < height; tileY += tileHeight)
    {
      for(uint32_t tileX = 0; tileX < width; tileX += tileWidth)
      {
        if(TIFFReadTile(tiffPtr, tileBuffer.data(), tileX, tileY, 0, 0) < 0)
        {
          return MakeErrorResult(k_ErrorReadPixelFailed, fmt::format("Failed to read tile at ({}, {}) from TIFF '{}': {}", tileX, tileY, pathStr, tiffFile.errorMessage()));
        }

        const usize validWidth = std::min<usize>(tileWidth, static_cast<usize>(width - tileX));
        const usize validHeight = std::min<usize>(tileHeight, static_cast<usize>(height - tileY));
        for(usize localRow = 0; localRow < validHeight; ++localRow)
        {
          const uint8_t* rowDataPtr = tileBuffer.data() + localRow * tileRowBytes;
          Result<> result = callback(static_cast<usize>(tileY) + localRow, tileX, validWidth, std::span<const uint8_t>(rowDataPtr, validWidth * pixelBytes));
          if(result.invalid())
          {
            return result;
          }
        }
      }
    }
    return {};
  }

  // TIFFScanlineSize has a signed return type. Reject nonpositive values before
  // conversion to usize. Otherwise, -1 can request an extremely large allocation.
  tsize_t scanlineSize = TIFFScanlineSize(tiffPtr);
  if(scanlineSize <= 0)
  {
    return MakeErrorResult(k_ErrorReadMetadataFailed, fmt::format("TIFFScanlineSize returned {} for '{}': {}", scanlineSize, pathStr, tiffFile.errorMessage()));
  }
  usize rowBytes = static_cast<usize>(width) * pixelBytes;

  // libtiff can include row padding. Allocate the larger reported or packed row size.
  usize scanlineBufSize = std::max(static_cast<usize>(scanlineSize), rowBytes);
  std::vector<uint8_t> scanlineBuf(scanlineBufSize);

  for(uint32_t row = 0; row < height; row++)
  {
    if(TIFFReadScanline(tiffPtr, scanlineBuf.data(), row) < 0)
    {
      return MakeErrorResult(k_ErrorReadPixelFailed, fmt::format("Failed to read scanline {} from TIFF '{}': {}", row, pathStr, tiffFile.errorMessage()));
    }
    Result<> result = callback(row, 0, width, std::span<const uint8_t>(scanlineBuf.data(), rowBytes));
    if(result.invalid())
    {
      return result;
    }
  }

  return {};
}

Result<> TiffImageIO::writePixelData(const std::filesystem::path& filePath, std::span<const uint8_t> buffer, const ImageMetadata& metadata) const
{
  if(metadata.data_type != DataType::uint8 && metadata.data_type != DataType::uint16 && metadata.data_type != DataType::float32)
  {
    return MakeErrorResult(k_ErrorUnsupportedFormat, fmt::format("Unsupported data type for TIFF writing to '{}'. Supported: uint8_t, uint16, float32.", filePath.string()));
  }
  usize bpe = GetDataTypeSize(metadata.data_type);

  usize expectedSize = metadata.width * metadata.height * metadata.num_components * bpe;
  if(buffer.size() != expectedSize)
  {
    return MakeErrorResult(k_ErrorBufferSizeMismatch, fmt::format("Buffer size {} does not match expected size {} for TIFF write to '{}'", buffer.size(), expectedSize, filePath.string()));
  }

  std::string pathStr = filePath.string();
  TiffFile tiffFile(pathStr, "w");
  if(!tiffFile.valid())
  {
    return MakeErrorResult(k_ErrorOpenFailed, fmt::format("Failed to open TIFF file for writing '{}': {}", pathStr, tiffFile.errorMessage()));
  }

  TIFF* tiffPtr = tiffFile.get();

  uint32_t w = static_cast<uint32_t>(metadata.width);
  uint32_t h = static_cast<uint32_t>(metadata.height);
  uint16_t comp = static_cast<uint16_t>(metadata.num_components);

  // TIFFSetField returns zero on failure. Most required-tag failures indicate an unwritable handle.
  // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
  if(TIFFSetField(tiffPtr, TIFFTAG_IMAGEWIDTH, w) == 0 || TIFFSetField(tiffPtr, TIFFTAG_IMAGELENGTH, h) == 0 || TIFFSetField(tiffPtr, TIFFTAG_SAMPLESPERPIXEL, comp) == 0 ||
     TIFFSetField(tiffPtr, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT) == 0 || TIFFSetField(tiffPtr, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) == 0 ||
     TIFFSetField(tiffPtr, TIFFTAG_COMPRESSION, COMPRESSION_LZW) == 0 || TIFFSetField(tiffPtr, TIFFTAG_ROWSPERSTRIP, TIFFDefaultStripSize(tiffPtr, 0)) == 0)
  // NOLINTEND(cppcoreguidelines-pro-type-vararg)
  {
    return MakeErrorResult(k_ErrorWriteFailed, fmt::format("Failed to set required TIFF tags for '{}': {}", pathStr, tiffFile.errorMessage()));
  }

  // The value type determines the bit width and TIFF sample format.
  bool fieldsSet = false;
  switch(metadata.data_type)
  {
  case DataType::uint8:
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
    fieldsSet = TIFFSetField(tiffPtr, TIFFTAG_BITSPERSAMPLE, 8) != 0 && TIFFSetField(tiffPtr, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT) != 0;
    break;
  case DataType::uint16:
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
    fieldsSet = TIFFSetField(tiffPtr, TIFFTAG_BITSPERSAMPLE, 16) != 0 && TIFFSetField(tiffPtr, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT) != 0;
    break;
  case DataType::float32:
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
    fieldsSet = TIFFSetField(tiffPtr, TIFFTAG_BITSPERSAMPLE, 32) != 0 && TIFFSetField(tiffPtr, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_IEEEFP) != 0;
    break;
  default:
    // Unreachable: filtered out above.
    return MakeErrorResult(k_ErrorUnsupportedFormat, fmt::format("Unsupported data type for TIFF writing to '{}'. Supported: uint8_t, uint16, float32.", pathStr));
  }
  if(!fieldsSet)
  {
    return MakeErrorResult(k_ErrorWriteFailed, fmt::format("Failed to set TIFF sample format tags for '{}': {}", pathStr, tiffFile.errorMessage()));
  }

  // Single component arrays are grayscale. Three and four component arrays use RGB photometric interpretation.
  uint16_t photometric = (comp == 1) ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_RGB;
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
  if(TIFFSetField(tiffPtr, TIFFTAG_PHOTOMETRIC, photometric) == 0)
  {
    return MakeErrorResult(k_ErrorWriteFailed, fmt::format("Failed to set TIFF photometric tag for '{}': {}", pathStr, tiffFile.errorMessage()));
  }

  // Declare the fourth RGBA sample as unassociated alpha. Otherwise, readers can
  // interpret it as an undefined extra channel.
  if(comp == 4)
  {
    const std::array<uint16_t, 1> extraSamples = {EXTRASAMPLE_UNASSALPHA};
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
    TIFFSetField(tiffPtr, TIFFTAG_EXTRASAMPLES, 1, extraSamples.data());
  }

  // TIFF positions are unsigned rationals. A lone tag would imply zero on the missing axis.
  const auto& origin = metadata.origin;
  const bool omitOrigin = origin.has_value() && (origin->getX() < 0 || origin->getY() < 0);
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
  if(origin.has_value() && !omitOrigin && (TIFFSetField(tiffPtr, TIFFTAG_XPOSITION, origin->getX()) == 0 || TIFFSetField(tiffPtr, TIFFTAG_YPOSITION, origin->getY()) == 0))
  {
    return MakeErrorResult(k_ErrorWriteOrigin, fmt::format("Failed to set the origin of TIFF '{}': {}", pathStr, tiffFile.errorMessage()));
  }

  // Store positive spacing as its pixels-per-unit resolution.
  if(metadata.spacing.has_value())
  {
    const FloatVec3Type& spacing = metadata.spacing.value();
    float32 xRes = (spacing[0] > 0.0f) ? (1.0f / spacing[0]) : 1.0f;
    float32 yRes = (spacing[1] > 0.0f) ? (1.0f / spacing[1]) : 1.0f;
    // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg) libtiff's field API is C variadic.
    TIFFSetField(tiffPtr, TIFFTAG_XRESOLUTION, xRes);
    TIFFSetField(tiffPtr, TIFFTAG_YRESOLUTION, yRes);
    TIFFSetField(tiffPtr, TIFFTAG_RESOLUTIONUNIT, RESUNIT_NONE);
    // NOLINTEND(cppcoreguidelines-pro-type-vararg)
  }

  usize rowBytes = static_cast<usize>(w) * static_cast<usize>(comp) * bpe;
  for(uint32_t row = 0; row < h; row++)
  {
    const uint8_t* rowDataPtr = buffer.data() + (static_cast<usize>(row) * rowBytes);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast) TIFFWriteScanline takes void* for these read-only input pixels.
    if(TIFFWriteScanline(tiffPtr, const_cast<uint8_t*>(rowDataPtr), row) < 0)
    {
      return MakeErrorResult(k_ErrorWriteFailed, fmt::format("Failed to write scanline {} to TIFF '{}': {}", row, pathStr, tiffFile.errorMessage()));
    }
  }

  // TIFFClose cannot report a failure to flush the last strip or write the image directory.
  if(TIFFWriteDirectory(tiffPtr) == 0)
  {
    return MakeErrorResult(k_ErrorWriteDirectory, fmt::format("Failed to finalize the image directory of TIFF '{}': {}", pathStr, tiffFile.errorMessage()));
  }
  if(omitOrigin)
  {
    return MakeWarningVoidResult(k_WarningOriginOmitted, fmt::format("TIFF requires nonnegative positions. Both position tags were omitted for origin ({}, {}). Use MHA to preserve the origin.",
                                                                     origin->getX(), origin->getY()));
  }
  return {};
}

std::set<DataType> TiffImageIO::supportedWriteDataTypes() const
{
  return {DataType::uint8, DataType::uint16, DataType::float32};
}

std::set<usize> TiffImageIO::supportedWriteComponentCounts() const
{
  // Supported layouts are grayscale, RGB, and RGBA with declared alpha.
  return {1, 3, 4};
}
