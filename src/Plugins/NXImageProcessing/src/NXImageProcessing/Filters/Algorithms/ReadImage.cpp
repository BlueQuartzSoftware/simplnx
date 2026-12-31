#include "ReadImage.hpp"

#include "simplnx/Utilities/ImageIO/ReaderGeometryOverrides.hpp"

#include "NXImageProcessing/Filters/Algorithms/ReadNrrdFile.hpp"

#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/ImageIO/IImageIO.hpp"
#include "simplnx/Utilities/ImageIO/ImageIOFactory.hpp"
#include "simplnx/Utilities/ImageIO/ImageIOUtilities.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>
#include <type_traits>

using namespace nx::core;

namespace
{
constexpr int32 k_InconsistentPageLayout = -22606;

std::string DescribePageLayout(const IImageIO::PageMetadata& layout)
{
  if(layout.num_components == 0)
  {
    return fmt::format("missing the SamplesPerPixel tag ({}-bit samples)", layout.bits_per_sample);
  }
  switch(layout.sample_format)
  {
  case IImageIO::SampleFormat::Unsigned:
    return fmt::format("{}-component uint{}", layout.num_components, layout.bits_per_sample);
  case IImageIO::SampleFormat::Signed:
    return fmt::format("{}-component int{}", layout.num_components, layout.bits_per_sample);
  case IImageIO::SampleFormat::Float:
    return fmt::format("{}-component float{}", layout.num_components, layout.bits_per_sample);
  case IImageIO::SampleFormat::Unknown:
    break;
  }
  return fmt::format("{}-component {}-bit samples of an unsupported type", layout.num_components, layout.bits_per_sample);
}

/**
 * @brief Geometry of one raster read (2D raster or multi-page TIFF Z-stack).
 *
 * Source dimensions describe one decoded page. Destination dimensions describe the post-crop output,
 * and the start coordinates select its source-space corner. Destination page dz reads source page
 * zStart + dz unless singlePageOnly restricts the read to page zero.
 */
struct RasterStreamInfo
{
  usize src_width = 0;
  usize src_height = 0;
  usize num_components = 1;
  usize dst_width = 0;
  usize dst_height = 0;
  usize dst_depth = 1;
  usize x_start = 0;
  usize y_start = 0;
  usize z_start = 0;
  bool single_page_only = false;
};

/**
 * @brief Copies one typed element from raw decoder bytes.
 * @tparam T Specifies the decoded scalar type.
 * @param data Provides decoder bytes.
 * @param byteOffset Specifies the first byte to copy.
 * @return Decoded value.
 *
 * memcpy avoids alignment and aliasing violations.
 */
template <typename T>
T ReadElementAs(const uint8* data, usize byteOffset)
{
  T value;
  std::memcpy(&value, data + byteOffset, sizeof(T));
  return value;
}

/**
 * @brief Bulk-writes decoder bytes whose scalar type matches the destination.
 *
 * destinationOffset is a component (element) offset into the destination store.
 */
struct CopyPixelDataFunctor
{
  /**
   * @brief Copies one decoded row segment to the destination store.
   * @tparam T Specifies the shared source and destination scalar type.
   * @param dataArray Receives decoded values.
   * @param bytes Provides a complete number of typed values.
   * @param destinationOffset Specifies the first destination value.
   * @return Destination bulk-write result.
   */
  template <typename T>
  Result<> operator()(IDataArray& dataArray, std::span<const uint8> bytes, usize destinationOffset)
  {
    auto& dataStore = dataArray.template getIDataStoreRefAs<AbstractDataStore<T>>();
    const usize elementCount = bytes.size() / sizeof(T);
    auto values = std::make_unique<T[]>(elementCount);
    std::memcpy(values.get(), bytes.data(), bytes.size());
    return dataStore.copyFromBuffer(destinationOffset, nonstd::span<const T>(values.get(), elementCount));
  }
};

/**
 * @brief Converts one decoder row or band from SrcT to a normalized destination scalar type.
 *
 * Uses the same saturation and normalization convention as the whole-image path.
 */
template <typename SrcT>
struct ConvertPixelDataFunctor
{
  /**
   * @brief Converts and writes one decoded row segment.
   * @tparam DestT Specifies the destination scalar type.
   * @param dataArray Receives converted values.
   * @param bytes Provides a complete number of source values.
   * @param destinationOffset Specifies the first destination value.
   * @return Destination bulk-write result.
   */
  template <typename DestT>
  Result<> operator()(IDataArray& dataArray, std::span<const uint8> bytes, usize destinationOffset)
  {
    auto& dataStore = dataArray.template getIDataStoreRefAs<AbstractDataStore<DestT>>();

    // Integer types use their positive maximum. Floating-point image data uses
    // the stb HDR range [0, 1]. This rule prevents valid HDR values from becoming black.
    constexpr double k_SrcMax = std::is_floating_point_v<SrcT> ? 1.0 : static_cast<double>(std::numeric_limits<SrcT>::max());
    constexpr double k_DestMax = std::is_floating_point_v<DestT> ? 1.0 : static_cast<double>(std::numeric_limits<DestT>::max());

    const usize elementCount = bytes.size() / sizeof(SrcT);
    auto convertedValues = std::make_unique<DestT[]>(elementCount);
    for(usize i = 0; i < elementCount; ++i)
    {
      const SrcT srcValue = ReadElementAs<SrcT>(bytes.data(), i * sizeof(SrcT));
      // Clamp before normalization so exterior values do not wrap in the destination type.
      const double clampedSrc = std::clamp(static_cast<double>(srcValue), 0.0, k_SrcMax);
      const double normalized = clampedSrc / k_SrcMax;
      convertedValues[i] = static_cast<DestT>(normalized * k_DestMax);
    }
    return dataStore.copyFromBuffer(destinationOffset, nonstd::span<const DestT>(convertedValues.get(), elementCount));
  }
};

/**
 * @struct DispatchConversionFunctor
 * @brief Dispatches the destination type after source-type dispatch.
 */
struct DispatchConversionFunctor
{
  /**
   * @brief Invokes one source/destination conversion specialization.
   * @tparam SrcT Specifies the decoder scalar type.
   * @param destinationPixelType Selects the destination scalar type.
   * @param dataArray Receives converted values.
   * @param bytes Provides a complete number of source values.
   * @param destinationOffset Specifies the first destination value.
   * @return Destination bulk-write result.
   */
  template <typename SrcT>
  Result<> operator()(DataType destinationPixelType, IDataArray& dataArray, std::span<const uint8> bytes, usize destinationOffset)
  {
    return ExecuteDataFunction(ConvertPixelDataFunctor<SrcT>{}, destinationPixelType, dataArray, bytes, destinationOffset);
  }
};

// Reads the NRRD backend by reusing the existing ReadNrrdFile algorithm verbatim -- the NRRD header
// parse, crop-bounds resolution, and per-scanline streaming all live there. ReadImage only maps its
// own inputs onto ReadNrrdFileInputValues so there is a single NRRD implementation.
Result<> ReadNrrdBackend(DataStructure& dataStructure, const ReadImageInputValues& inputValues, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel)
{
  ReadNrrdFileInputValues nrrdInputs;
  nrrdInputs.input_file_path = inputValues.input_file_path;
  nrrdInputs.image_geometry_path = inputValues.image_geometry_path;
  nrrdInputs.cell_attribute_matrix_name = inputValues.cell_data_name;
  nrrdInputs.image_data_array_name = inputValues.image_data_array_path.getTargetName();
  nrrdInputs.cropping_options = inputValues.cropping_options;
  nrrdInputs.geometry_overrides = {.origin = inputValues.change_origin ? std::optional{inputValues.origin} : std::nullopt,
                                   .spacing = inputValues.change_spacing ? std::optional{inputValues.spacing} : std::nullopt};
  nrrdInputs.processing = inputValues.origin_spacing_processing;
  nrrdInputs.center_origin = inputValues.center_origin;

  return ReadNrrdFile(dataStructure, messageHandler, shouldCancel, &nrrdInputs)();
}

// Reads the raster backend (2D raster or multi-page TIFF Z-stack). Each selected source page is streamed
// row/tile segment at a time directly into the destination store (bounded row streaming = the OOC memory
// contract), so no whole-page staging buffer is ever allocated.
Result<> ReadRasterBackend(DataStructure& dataStructure, const ReadImageInputValues& inputValues, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel)
{
  const auto& inputFilePath = inputValues.input_file_path;

  auto imageIOResult = CreateImageIO(inputFilePath);
  if(imageIOResult.invalid())
  {
    return ConvertResult(std::move(imageIOResult));
  }
  auto& imageIO = imageIOResult.value();

  auto metadataResult = imageIO->readMetadata(inputFilePath);
  if(metadataResult.invalid())
  {
    return ConvertResult(std::move(metadataResult));
  }
  const auto& metadata = metadataResult.value();

  auto& imageArray = dataStructure.getDataRefAs<IDataArray>(inputValues.image_data_array_path);
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(inputValues.image_geometry_path);
  const SizeVec3Type geomDims = imageGeom.getDimensions(); // final (post-crop) destination dims: X, Y, Z

  RasterStreamInfo stream;
  stream.src_width = metadata.width;
  stream.src_height = metadata.height;
  stream.num_components = metadata.num_components;
  stream.dst_width = geomDims[0];
  stream.dst_height = geomDims[1];
  // When only page 0 is requested (ReadImageStack sub-call), the geometry is Z==1 and no Z crop
  // applies; otherwise the destination depth is whatever the (possibly Z-cropped) geometry has.
  stream.dst_depth = inputValues.read_single_page_only ? 1 : geomDims[2];
  stream.single_page_only = inputValues.read_single_page_only;

  // Resolve the source-space start offsets (xStart, yStart, zStart). X/Y cropping mirrors the prior
  // 2D behavior exactly; Z cropping is only honored for a genuine multi-page volume that is not being
  // read as a single page. The destination extents (dstWidth/dstHeight/dstDepth) already come from the
  // cropped geometry that preflight produced, so here we only need the start corner.
  const auto& croppingOptions = inputValues.cropping_options;
  const bool cropImage = croppingOptions.type != CropGeometryParameter::CropValues::TypeEnum::NoCropping;
  const bool zCropActive = cropImage && croppingOptions.crop_z && !inputValues.read_single_page_only && metadata.num_pages > 1;
  if(cropImage)
  {
    if(croppingOptions.type == CropGeometryParameter::CropValues::TypeEnum::VoxelSubvolume)
    {
      if(croppingOptions.crop_x)
      {
        stream.x_start = static_cast<usize>(croppingOptions.x_bound_voxels[0]);
      }
      if(croppingOptions.crop_y)
      {
        stream.y_start = static_cast<usize>(croppingOptions.y_bound_voxels[0]);
      }
      if(zCropActive)
      {
        stream.z_start = static_cast<usize>(croppingOptions.z_bound_voxels[0]);
      }
    }
    else // PhysicalSubvolume
    {
      FloatVec3Type srcOrigin = metadata.origin.value_or(FloatVec3Type{0.0F, 0.0F, 0.0F});
      FloatVec3Type srcSpacing = metadata.spacing.value_or(FloatVec3Type{1.0F, 1.0F, 1.0F});
      const image_io::GeometryOverrides overrides{.origin = inputValues.change_origin ? std::optional{inputValues.origin} : std::nullopt,
                                                  .spacing = inputValues.change_spacing ? std::optional{inputValues.spacing} : std::nullopt};
      const SizeVec3Type srcDims{metadata.width, metadata.height, inputValues.read_single_page_only ? usize{1} : metadata.num_pages};
      if(auto result = image_io::ResolveCropGeometry(inputFilePath, overrides, inputValues.origin_spacing_processing, inputValues.center_origin, srcDims, srcOrigin, srcSpacing); result.invalid())
      {
        return result;
      }
      if(croppingOptions.crop_x)
      {
        const float64 xMin = static_cast<float64>(croppingOptions.x_bound_physical[0]);
        const int64 voxelX = xMin >= srcOrigin[0] ? static_cast<int64>(std::floor((xMin - static_cast<float64>(srcOrigin[0])) / static_cast<float64>(srcSpacing[0]))) : 0;
        if(voxelX < 0 || static_cast<usize>(voxelX) >= stream.src_width)
        {
          return MakeErrorResult(-22601, fmt::format("Physical crop X minimum {} is outside the source image extent [{}, {}) given file origin {} and spacing {}", xMin, srcOrigin[0],
                                                     srcOrigin[0] + srcSpacing[0] * static_cast<float32>(stream.src_width), srcOrigin[0], srcSpacing[0]));
        }
        stream.x_start = static_cast<usize>(voxelX);
      }
      if(croppingOptions.crop_y)
      {
        const float64 yMin = static_cast<float64>(croppingOptions.y_bound_physical[0]);
        const int64 voxelY = yMin >= srcOrigin[1] ? static_cast<int64>(std::floor((yMin - static_cast<float64>(srcOrigin[1])) / static_cast<float64>(srcSpacing[1]))) : 0;
        if(voxelY < 0 || static_cast<usize>(voxelY) >= stream.src_height)
        {
          return MakeErrorResult(-22602, fmt::format("Physical crop Y minimum {} is outside the source image extent [{}, {}) given file origin {} and spacing {}", yMin, srcOrigin[1],
                                                     srcOrigin[1] + srcSpacing[1] * static_cast<float32>(stream.src_height), srcOrigin[1], srcSpacing[1]));
        }
        stream.y_start = static_cast<usize>(voxelY);
      }
      if(zCropActive)
      {
        const float64 zMin = static_cast<float64>(croppingOptions.z_bound_physical[0]);
        const int64 voxelZ = zMin >= srcOrigin[2] ? static_cast<int64>(std::floor((zMin - static_cast<float64>(srcOrigin[2])) / static_cast<float64>(srcSpacing[2]))) : 0;
        if(voxelZ < 0 || static_cast<usize>(voxelZ) >= metadata.num_pages)
        {
          return MakeErrorResult(-22603, fmt::format("Physical crop Z minimum {} is outside the source image extent [{}, {}) given file origin {} and spacing {}", zMin, srcOrigin[2],
                                                     srcOrigin[2] + srcSpacing[2] * static_cast<float32>(metadata.num_pages), srcOrigin[2], srcSpacing[2]));
        }
        stream.z_start = static_cast<usize>(voxelZ);
      }
    }
  }

  if(stream.x_start + stream.dst_width > stream.src_width || stream.y_start + stream.dst_height > stream.src_height || stream.z_start + stream.dst_depth > metadata.num_pages)
  {
    return MakeErrorResult(-22600, fmt::format("Crop window (start=[{},{},{}], size=[{},{},{}]) does not fit within the source image (size=[{},{},{}])", stream.x_start, stream.y_start, stream.z_start,
                                               stream.dst_width, stream.dst_height, stream.dst_depth, stream.src_width, stream.src_height, metadata.num_pages));
  }
  // Read-time check of the file: ReadImageFilter::preflightImpl() runs the same check, but the file can change after
  // preflight. Only the decoded pages are validated. Page 0 sets the output layout, so each decoded page is compared
  // with it.
  auto layoutResult = ReadImage::ValidatePageLayouts(*imageIO, inputFilePath, stream.single_page_only ? usize{0} : stream.z_start, stream.dst_depth);
  if(layoutResult.invalid())
  {
    return layoutResult;
  }

  const DataType destinationPixelType = imageArray.getDataType();
  const DataType sourcePixelType = metadata.data_type;

  const bool convertData = inputValues.change_data_type && sourcePixelType != destinationPixelType;
  if(convertData)
  {
    messageHandler.sendMessage(IFilter::Message::Type::Info, fmt::format("Converting pixel data from {} to {}", DataTypeToString(sourcePixelType), DataTypeToString(destinationPixelType)));
  }

  const usize bytesPerComponent = GetDataTypeSize(sourcePixelType);
  const usize bytesPerPixel = stream.num_components * bytesPerComponent;
  const usize sliceElements = stream.dst_width * stream.dst_height * stream.num_components; // destination component (element) count per Z slice

  // Stream each selected page directly into the destination store. Every write offset folds in the Z
  // slice base (dz * sliceElements) so a multi-page volume lands each page at its correct depth, and the
  // XY crop is applied per row segment so only the requested window is written.
  ThrottledMessageHandler progressThrottle(messageHandler);
  const bool singlePage = stream.dst_depth == 1;
  progressThrottle.reset(singlePage ? stream.src_width * stream.src_height : stream.dst_depth, singlePage ? "Reading source image rows" : "Reading image pages");
  usize decodedPixels = 0;
  bool cancelled = false;
  Result<> readResult;
  for(usize dz = 0; dz < stream.dst_depth; dz++)
  {
    if(shouldCancel)
    {
      cancelled = true;
      break;
    }
    const usize sourcePage = stream.single_page_only ? 0 : (stream.z_start + dz);
    const usize destSliceBase = dz * sliceElements;

    // Destination offsets use the dimensions and pixel stride of page 0. ValidatePageLayouts() already compared the
    // component count and sample type of each decoded page with page 0. Here, check the segment byte counts and the
    // observed dimensions of each page.
    usize observedRows = 0;
    usize observedColumns = 0;

    readResult = imageIO->readPixelDataRows(
        inputFilePath,
        [&](usize sourceRow, usize sourceColumn, usize pixelCount, std::span<const uint8> pixels) -> Result<> {
          if(shouldCancel)
          {
            cancelled = true;
            return MakeErrorResult(-22605, "Image read cancelled.");
          }

          // Decoder segments are synchronous and may arrive in tile order. Count
          // decoded pixels so cropped-out rows also advance single-image progress.
          const auto reportDecodedSegment = [&] {
            if(singlePage)
            {
              decodedPixels += pixelCount;
              progressThrottle.updatePercent(decodedPixels);
            }
          };

          // Track the page's true extent (before cropping) so it can be validated against page 0.
          observedRows = std::max(observedRows, sourceRow + 1);
          observedColumns = std::max(observedColumns, sourceColumn + pixelCount);
          if(pixels.size() != pixelCount * bytesPerPixel)
          {
            // Reject an incompatible segment before forming a span with page 0's pixel stride.
            return MakeErrorResult(k_InconsistentPageLayout,
                                   fmt::format("Page {} of '{}' has a pixel byte count that differs from page 0. All pages must have the same dimensions, component count, and "
                                               "scalar type.",
                                               sourcePage, inputFilePath.string()));
          }

          // Y crop: skip rows outside the destination window.
          if(sourceRow < stream.y_start || sourceRow >= stream.y_start + stream.dst_height)
          {
            reportDecodedSegment();
            return {};
          }

          // X crop: intersect this segment with the destination column window.
          const usize segmentEnd = sourceColumn + pixelCount;
          const usize cropEnd = stream.x_start + stream.dst_width;
          const usize copyStart = std::max(sourceColumn, stream.x_start);
          const usize copyEnd = std::min(segmentEnd, cropEnd);
          if(copyStart >= copyEnd)
          {
            reportDecodedSegment();
            return {};
          }

          const usize copiedPixels = copyEnd - copyStart;
          const usize sourceByteOffset = (copyStart - sourceColumn) * bytesPerPixel;
          const usize copiedBytes = copiedPixels * bytesPerPixel;
          const std::span<const uint8> copiedSpan = pixels.subspan(sourceByteOffset, copiedBytes);
          const usize destinationOffset = destSliceBase + (((sourceRow - stream.y_start) * stream.dst_width) + (copyStart - stream.x_start)) * stream.num_components;

          auto copyResult = convertData ? ExecuteDataFunction(DispatchConversionFunctor{}, sourcePixelType, destinationPixelType, imageArray, copiedSpan, destinationOffset) :
                                          ExecuteDataFunction(CopyPixelDataFunctor{}, sourcePixelType, imageArray, copiedSpan, destinationOffset);
          if(copyResult.valid())
          {
            reportDecodedSegment();
          }
          return copyResult;
        },
        sourcePage);

    if(cancelled)
    {
      return {};
    }
    if(readResult.invalid())
    {
      return readResult;
    }

    if(observedRows != stream.src_height || observedColumns != stream.src_width)
    {
      return MakeErrorResult(k_InconsistentPageLayout,
                             fmt::format("Page {} of '{}' has dimensions {}x{} that do not match page 0 ({}x{}). All pages must have the same dimensions, component count, and "
                                         "scalar type.",
                                         sourcePage, inputFilePath.string(), observedColumns, observedRows, stream.src_width, stream.src_height));
    }
    if(singlePage)
    {
      messageHandler.sendProgressPercent("Reading source image rows", decodedPixels, stream.src_width * stream.src_height);
    }
    else
    {
      progressThrottle.updateCount(dz + 1);
      if(dz + 1 == stream.dst_depth)
      {
        messageHandler.sendProgressCount("Reading image pages", stream.dst_depth, stream.dst_depth);
      }
    }
  }

  // Single-page-only reads are driven by ReadImageStack, which contributes one slice per file. If such
  // a file is a multi-page TIFF, every page past the first is intentionally discarded, so warn to make
  // the dropped data explicit. The warning is attached to the Result (so it propagates into the stack's
  // execute result) and also emitted through the message handler. It never fires for a normal standalone
  // read, where readSinglePageOnly is false and all pages are read into a genuine 3D volume.
  if(readResult.valid() && inputValues.read_single_page_only && metadata.num_pages > 1)
  {
    std::string warningMessage = fmt::format("Image file '{}' has {} pages; reading only the first page (page 0).", inputFilePath.string(), metadata.num_pages);
    messageHandler.sendMessage(IFilter::Message::Type::Warning, warningMessage);
    readResult.warnings().push_back(Warning{.code = -22604, .message = std::move(warningMessage)});
  }

  return readResult;
}
} // namespace

ReadImage::ReadImage(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, const ReadImageInputValues& inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

Result<> ReadImage::operator()()
{
  const auto& inputFilePath = m_InputValues.input_file_path;

  m_MessageHandler.sendMessage(IFilter::Message::Type::Info, fmt::format("Reading image file: {}", inputFilePath.string()));

  if(DetermineReadImageBackend(inputFilePath) == ReadImageBackend::Nrrd)
  {
    return ReadNrrdBackend(m_DataStructure, m_InputValues, m_MessageHandler, m_ShouldCancel);
  }

  return ReadRasterBackend(m_DataStructure, m_InputValues, m_MessageHandler, m_ShouldCancel);
}

// -----------------------------------------------------------------------------
Result<> ReadImage::ValidatePageLayouts(const IImageIO& imageIO, const std::filesystem::path& filePath, usize firstPage, usize pageCount)
{
  // Page 0 sets the output layout. A read of page 0 alone has nothing to compare.
  if(pageCount == 0 || (firstPage == 0 && pageCount == 1))
  {
    return {};
  }
  auto result = imageIO.readPageLayouts(filePath);
  if(result.invalid())
  {
    return ConvertResult(std::move(result));
  }
  const auto& layouts = result.value();
  if(layouts.empty())
  {
    return {};
  }
  const auto& first = layouts.front();
  const usize endPage = std::min(layouts.size(), firstPage + pageCount);
  for(usize page = std::max(firstPage, usize{1}); page < endPage; ++page)
  {
    const auto& current = layouts[page];
    if(current.num_components != first.num_components || current.bits_per_sample != first.bits_per_sample || current.sample_format != first.sample_format)
    {
      return MakeErrorResult(
          -50579, fmt::format("TIFF '{}': page {} is {}, page 0 is {}. Each page that is read must have the same component count and data type as page 0. Use a TIFF with matching page layouts.",
                              filePath.string(), page, DescribePageLayout(current), DescribePageLayout(first)));
    }
  }
  return {};
}
