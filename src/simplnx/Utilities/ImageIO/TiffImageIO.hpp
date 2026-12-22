#pragma once

#include "simplnx/simplnx_export.hpp"

#include "simplnx/Utilities/ImageIO/IImageIO.hpp"

namespace nx::core
{

/**
 * @class TiffImageIO
 * @brief Reads and writes TIFF images with libtiff.
 *
 * Supports uint8, uint16, and float32 pixel types.
 * Reads scanlines or tiles and writes scanlines.
 * Captures
 * libtiff error messages with a per-handle error handler.
 * Tiled uint8 reads apply libtiff photometric conversion.
 * The reader normalizes these tiles to TOPLEFT with mirror-only handling for
 * transposed tags.
 * Stripped input and other tiled types retain stored sample interpretation and row order.
 */
class SIMPLNX_EXPORT TiffImageIO : public IImageIO
{
public:
  TiffImageIO() = default;
  ~TiffImageIO() noexcept override = default;
  TiffImageIO(const TiffImageIO&) = delete;
  TiffImageIO(TiffImageIO&&) = delete;
  TiffImageIO& operator=(const TiffImageIO&) = delete;
  TiffImageIO& operator=(TiffImageIO&&) = delete;

  Result<ImageMetadata> readMetadata(const std::filesystem::path& filePath) const override;
  Result<std::vector<PageMetadata>> readPageLayouts(const std::filesystem::path& filePath) const override;
  /**
   * @brief Reads the requested TIFF page into the destination buffer.
   */
  Result<> readPixelData(const std::filesystem::path& filePath, std::span<uint8> buffer, usize pageIndex = 0) const override;

  /**
   * @brief Supplies TIFF scanlines or tile-row segments to a callback.
   * @param filePath Identifies the TIFF file.
   * @param callback Receives bounded first-page row segments.
   * @return Valid result on success, or a decoder or callback error.
   *
   * The bounded segments let callers crop or convert directly into destination pages.
   */
  Result<> readPixelDataRows(const std::filesystem::path& filePath, const ReadRowCallbackType& callback, usize pageIndex = 0) const override;

  /**
   * @brief Writes one TIFF image and checks that libtiff completed its image directory.
   * @return A warning if either in-plane coordinate is negative and both position tags
   * are omitted, or an error if the image could not be written or finalized.
   */
  Result<> writePixelData(const std::filesystem::path& filePath, std::span<const uint8> buffer, const ImageMetadata& metadata) const override;
  std::set<DataType> supportedWriteDataTypes() const override;
  std::set<usize> supportedWriteComponentCounts() const override;
};

} // namespace nx::core
