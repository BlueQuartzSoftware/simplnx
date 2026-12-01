#include "ReadNIfTIFile.hpp"

#include "NXImageProcessing/utils/NiftiUtilities.hpp"

#include "simplnx/Common/Bit.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <fmt/format.h>
#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <type_traits>
#include <vector>

using namespace nx::core;

namespace
{
/**
 * @brief Inclusive voxel-index range that the streamer will retain on
 *        each axis.
 *
 * Everything in `StreamCroppedVoxels` operates on these bounds; the
 * "no cropping" case is represented as the full [0, dim-1] range so
 * the streamer only needs one code path.
 */
struct CropBounds
{
  usize x_start{0}; ///< First source voxel retained on the x axis (inclusive).
  usize x_end{0};   ///< Last source voxel retained on the x axis (inclusive).
  usize y_start{0};
  usize y_end{0};
  usize z_start{0};
  usize z_end{0};
};

/**
 * @brief Resolves the user-supplied cropping options against the NIfTI
 *        volume's extent and returns inclusive voxel-index bounds.
 *
 * Three cases:
 *
 * - `NoCropping` → bounds cover the full volume.
 * - `VoxelSubvolume` → bounds copied from `opts.xBoundVoxels` /
 *   `yBoundVoxels` / `zBoundVoxels` for the axes whose `cropX/Y/Z`
 *   flag is set; other axes default to the full extent.
 * - `PhysicalSubvolume` → a temporary axis-aligned `ImageGeom` is
 *   built from the NIfTI metadata's origin / spacing / dimensions and
 *   `ImageGeom::getIndex()` converts the physical bounds into voxel
 *   indices. Bounds that don't map to a valid voxel produce
 *   `-34740` / `-34741`.
 *
 * Returns errors:
 * - `-34740` / `-34741` — physical bound does not resolve to a voxel.
 * - `-34742` — start > end on at least one axis.
 * - `-34743` — end voxel exceeds the volume extent on at least one axis.
 */
Result<CropBounds> ComputeCropBounds(const nx::core::nifti::NiftiMetadata& md, const CropGeometryParameter::ValueType& opts)
{
  CropBounds b;
  b.x_end = md.dimensions[0] - 1;
  b.y_end = md.dimensions[1] - 1;
  b.z_end = md.dimensions[2] - 1;

  using CropType = CropGeometryParameter::CropValues::TypeEnum;
  if(opts.type == CropType::NoCropping)
  {
    return {b};
  }

  if(opts.type == CropType::VoxelSubvolume)
  {
    if(opts.crop_x)
    {
      b.x_start = opts.x_bound_voxels[0];
      b.x_end = opts.x_bound_voxels[1];
    }
    if(opts.crop_y)
    {
      b.y_start = opts.y_bound_voxels[0];
      b.y_end = opts.y_bound_voxels[1];
    }
    if(opts.crop_z)
    {
      b.z_start = opts.z_bound_voxels[0];
      b.z_end = opts.z_bound_voxels[1];
    }
  }
  else // PhysicalSubvolume
  {
    DataStructure tmpDs;
    auto* srcImageGeomPtr = ImageGeom::Create(tmpDs, "srcImageGeom");
    if(auto result = srcImageGeomPtr->setOrigin({md.origin[0], md.origin[1], md.origin[2]}); result.invalid())
    {
      return ConvertInvalidResult<CropBounds>(std::move(result));
    }
    if(auto result = srcImageGeomPtr->setSpacing({md.spacing[0], md.spacing[1], md.spacing[2]}); result.invalid())
    {
      return ConvertInvalidResult<CropBounds>(std::move(result));
    }
    srcImageGeomPtr->setDimensions({md.dimensions[0], md.dimensions[1], md.dimensions[2]});

    const auto startCoords = srcImageGeomPtr->getCoordsf(b.x_start, b.y_start, b.z_start);
    const auto endCoords = srcImageGeomPtr->getCoordsf(b.x_end, b.y_end, b.z_end);

    FloatVec2Type xBoundPhysical = opts.crop_x ? opts.x_bound_physical : FloatVec2Type{startCoords[0], endCoords[0]};
    FloatVec2Type yBoundPhysical = opts.crop_y ? opts.y_bound_physical : FloatVec2Type{startCoords[1], endCoords[1]};
    FloatVec2Type zBoundPhysical = opts.crop_z ? opts.z_bound_physical : FloatVec2Type{startCoords[2], endCoords[2]};

    auto startIndex = srcImageGeomPtr->getIndex(xBoundPhysical[0], yBoundPhysical[0], zBoundPhysical[0]);
    if(!startIndex.has_value())
    {
      return MakeErrorResult<CropBounds>(
          -34740, fmt::format("Could not map starting physical bounds ({}, {}, {}) to a valid voxel index within the NIfTI volume.", xBoundPhysical[0], yBoundPhysical[0], zBoundPhysical[0]));
    }
    b.x_start = startIndex.value() % md.dimensions[0];
    b.y_start = (startIndex.value() / md.dimensions[0]) % md.dimensions[1];
    b.z_start = startIndex.value() / (md.dimensions[0] * md.dimensions[1]);

    auto endIndex = srcImageGeomPtr->getIndex(xBoundPhysical[1], yBoundPhysical[1], zBoundPhysical[1]);
    if(!endIndex.has_value())
    {
      return MakeErrorResult<CropBounds>(
          -34741, fmt::format("Could not map ending physical bounds ({}, {}, {}) to a valid voxel index within the NIfTI volume.", xBoundPhysical[1], yBoundPhysical[1], zBoundPhysical[1]));
    }
    b.x_end = endIndex.value() % md.dimensions[0];
    b.y_end = (endIndex.value() / md.dimensions[0]) % md.dimensions[1];
    b.z_end = endIndex.value() / (md.dimensions[0] * md.dimensions[1]);
  }

  if(b.x_start > b.x_end || b.y_start > b.y_end || b.z_start > b.z_end)
  {
    return MakeErrorResult<CropBounds>(-34742, fmt::format("Invalid crop bounds: start ({}, {}, {}) must be <= end ({}, {}, {}).", b.x_start, b.y_start, b.z_start, b.x_end, b.y_end, b.z_end));
  }
  if(b.x_end >= md.dimensions[0] || b.y_end >= md.dimensions[1] || b.z_end >= md.dimensions[2])
  {
    return MakeErrorResult<CropBounds>(
        -34743, fmt::format("Crop end voxel ({}, {}, {}) exceeds NIfTI volume extent ({}, {}, {}).", b.x_end, b.y_end, b.z_end, md.dimensions[0] - 1, md.dimensions[1] - 1, md.dimensions[2] - 1));
  }

  return {b};
}

/**
 * @brief Scan-line streamer that copies a cropped sub-volume from the
 *        gzip-or-plain input stream into the destination DataStore.
 *
 * The streamer reads one source scan-line (`srcNx * componentCount`
 * elements) per `gzread`. Out-of-range z-slices and y-rows are read
 * and discarded in place, so peak memory stays proportional to the
 * cropped region rather than the full source volume. In-range rows
 * are converted (byteswap if needed, cast to `OutputT`, and optional
 * `slope * x + inter` scaling when promoting to `float32` or
 * `float64`) into a destination-typed scratch buffer, then pushed
 * into the DataStore via a single `CopyFromArray::CopyData` call per
 * in-range scan-line. That bulk-write pattern avoids the virtual
 * `setValue` call per element, which matters a lot for
 * OOC-backed stores.
 *
 * @tparam NativeT The element type as it sits in the file (before
 *                 byteswap / scaling).
 * @tparam OutputT The element type of the destination DataArray.
 *                 Typically the same as `NativeT`; becomes `float32`
 *                 when the filter promotes for scaling.
 *
 * @param gz              Already-open gzip stream, positioned at the
 *                        first byte of voxel data.
 * @param store           Destination DataStore to fill.
 * @param md              Parsed NIfTI metadata. Provides source
 *                        extent, component count, byte order, and
 *                        scaling coefficients.
 * @param b               Inclusive source-voxel range to retain.
 * @param applyScaling    True when the output array is a floating-point
 *                        type and the filter wants
 *                        `y = slope * x + inter` applied on read.
 * @param shouldCancel    Cancel flag polled once per source row or z-slice.
 * @param messageHandler  Sink for progress messages.
 *
 * @return `Result<>` carrying `-34730` for a short read, or an error
 *         forwarded from `CopyFromArray::CopyData`.
 */
template <class NativeT, class OutputT>
Result<> StreamCroppedVoxels(gzFile gz, AbstractDataStore<OutputT>& store, const nx::core::nifti::NiftiMetadata& md, const CropBounds& b, bool applyScaling, const std::atomic_bool& shouldCancel,
                             const IFilter::MessageHandler& messageHandler)
{
  static_assert(std::is_arithmetic_v<NativeT>, "StreamCroppedVoxels requires arithmetic native type");

  const usize srcNx = md.dimensions[0];
  const usize srcNy = md.dimensions[1];
  const usize srcNz = md.dimensions[2];
  const usize componentCount = md.component_count;
  const bool byteSwap = md.byte_swap_required;
  const float32 slope = md.scl_slope;
  const float32 inter = std::isfinite(md.scl_inter) ? md.scl_inter : 0.0f;
  const std::string& filePath = md.file_path;

  const usize srcScanlineElements = srcNx * componentCount;
  const usize srcScanlineBytes = srcScanlineElements * sizeof(NativeT);
  std::vector<NativeT> srcScanline(srcScanlineElements);

  const usize destNx = b.x_end - b.x_start + 1;
  const usize destScanlineElements = destNx * componentCount;
  std::vector<OutputT> destScanline(destScanlineElements);

  usize destTupleOffset = 0;
  ThrottledMessageHandler progressThrottle(messageHandler);
  progressThrottle.reset(srcNz * srcNy, "Reading source rows");
  messageHandler.sendInfoMessage("Reading source rows and copying the selected volume; rows outside the crop are read and discarded");

  for(usize srcZ = 0; srcZ < srcNz; srcZ++)
  {
    if(shouldCancel)
    {
      return {};
    }
    const bool zInRange = (srcZ >= b.z_start && srcZ <= b.z_end);

    for(usize srcY = 0; srcY < srcNy; srcY++)
    {
      if(shouldCancel)
      {
        return {};
      }
      const int actuallyRead = gzread(gz, srcScanline.data(), static_cast<unsigned int>(srcScanlineBytes));
      if(actuallyRead != static_cast<int>(srcScanlineBytes))
      {
        return MakeErrorResult(-34730, fmt::format("Short voxel read from '{}' at (z={}, y={}): expected {} bytes, got {}", filePath, srcZ, srcY, srcScanlineBytes, actuallyRead));
      }

      if(!zInRange)
      {
        progressThrottle.updatePercent(srcZ * srcNy + srcY + 1);
        continue;
      }
      const bool yInRange = (srcY >= b.y_start && srcY <= b.y_end);
      if(!yInRange)
      {
        progressThrottle.updatePercent(srcZ * srcNy + srcY + 1);
        continue;
      }

      // Convert the x-subrange of this source scanline into a contiguous,
      // destination-typed scratch buffer so the DataStore receives one bulk
      // write per scanline instead of componentCount * destNx virtual setValue
      // calls. This matters a lot for OOC-backed stores.
      usize writeIdx = 0;
      for(usize srcX = b.x_start; srcX <= b.x_end; srcX++)
      {
        const usize baseIdx = srcX * componentCount;
        for(usize c = 0; c < componentCount; c++)
        {
          NativeT raw = srcScanline[baseIdx + c];
          if(byteSwap)
          {
            raw = nx::core::Byteswap(raw);
          }
          if constexpr(std::is_same_v<OutputT, float32>)
          {
            const auto promoted = static_cast<float32>(raw);
            destScanline[writeIdx++] = applyScaling ? (promoted * slope + inter) : promoted;
          }
          else if constexpr(std::is_same_v<OutputT, float64>)
          {
            const auto promoted = static_cast<float64>(raw);
            destScanline[writeIdx++] = applyScaling ? (promoted * slope + inter) : promoted;
          }
          else
          {
            // NOLINTNEXTLINE(bugprone-signed-char-misuse): int8 is numeric data here, so sign extension is intended.
            destScanline[writeIdx++] = static_cast<OutputT>(raw);
          }
        }
      }

      Result<> copyResult = copy_from_array::CopyData(destScanline, store, destTupleOffset, 0, destNx, componentCount);
      if(copyResult.invalid())
      {
        return copyResult;
      }
      destTupleOffset += destNx;
      progressThrottle.updatePercent(srcZ * srcNy + srcY + 1);
    }
  }
  messageHandler.sendProgressPercent("Reading source rows", srcNz * srcNy, srcNz * srcNy);
  return {};
}

/**
 * @brief Bridge between the runtime NIfTI datatype code and the
 *        compile-time `NativeT` that `StreamCroppedVoxels` needs.
 *
 * The destination type `OutputT` is known at the caller site (from
 * the DataStore the filter's preflight created). The source type is
 * known only at runtime from `md.niftiDatatype`. This function
 * dispatches on that code to pick the right `StreamCroppedVoxels<NativeT, OutputT>`
 * instantiation. RGB24 and RGBA32 are folded into the `uint8` case
 * because their on-disk representation is a packed byte stream — the
 * per-tuple component count is carried in `md.componentCount` and
 * handled inside the streamer.
 *
 * @return Forwards the streamer's result, or `-34731` for a code the
 *         dispatcher does not recognize (header validation should
 *         have rejected it earlier).
 */
template <class OutputT>
Result<> DispatchByNiftiType(gzFile gz, AbstractDataStore<OutputT>& store, const nx::core::nifti::NiftiMetadata& md, const CropBounds& b, bool applyScaling, const std::atomic_bool& shouldCancel,
                             const IFilter::MessageHandler& messageHandler)
{
  switch(md.nifti_datatype)
  {
  case NIFTI_TYPE_UINT8:
  case NIFTI_TYPE_RGB24:
  case NIFTI_TYPE_RGBA32:
    return StreamCroppedVoxels<uint8, OutputT>(gz, store, md, b, applyScaling, shouldCancel, messageHandler);
  case NIFTI_TYPE_INT8:
    return StreamCroppedVoxels<int8, OutputT>(gz, store, md, b, applyScaling, shouldCancel, messageHandler);
  case NIFTI_TYPE_UINT16:
    return StreamCroppedVoxels<uint16, OutputT>(gz, store, md, b, applyScaling, shouldCancel, messageHandler);
  case NIFTI_TYPE_INT16:
    return StreamCroppedVoxels<int16, OutputT>(gz, store, md, b, applyScaling, shouldCancel, messageHandler);
  case NIFTI_TYPE_UINT32:
    return StreamCroppedVoxels<uint32, OutputT>(gz, store, md, b, applyScaling, shouldCancel, messageHandler);
  case NIFTI_TYPE_INT32:
    return StreamCroppedVoxels<int32, OutputT>(gz, store, md, b, applyScaling, shouldCancel, messageHandler);
  case NIFTI_TYPE_UINT64:
    return StreamCroppedVoxels<uint64, OutputT>(gz, store, md, b, applyScaling, shouldCancel, messageHandler);
  case NIFTI_TYPE_INT64:
    return StreamCroppedVoxels<int64, OutputT>(gz, store, md, b, applyScaling, shouldCancel, messageHandler);
  case NIFTI_TYPE_FLOAT32:
    return StreamCroppedVoxels<float32, OutputT>(gz, store, md, b, applyScaling, shouldCancel, messageHandler);
  case NIFTI_TYPE_FLOAT64:
    return StreamCroppedVoxels<float64, OutputT>(gz, store, md, b, applyScaling, shouldCancel, messageHandler);
  default:
    return MakeErrorResult(-34731, fmt::format("Unsupported NIfTI datatype code {} encountered during voxel read (header validation should have rejected this).", md.nifti_datatype));
  }
}

} // namespace

namespace nx::core
{

// -----------------------------------------------------------------------------
ReadNIfTIFile::ReadNIfTIFile(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, ReadNIfTIFileInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
Result<> ReadNIfTIFile::operator()()
{
  auto metadataResult = nifti::ReadNiftiHeader(m_InputValues->input_file_path, m_InputValues->use_affine_if_present);
  if(metadataResult.invalid())
  {
    return ConvertResult(std::move(metadataResult));
  }
  auto md = std::move(metadataResult).value();
  if(auto geometryResult = m_InputValues->geometry_overrides.apply(m_InputValues->input_file_path, md.origin, md.spacing); geometryResult.invalid())
  {
    return geometryResult;
  }

  auto boundsResult = ComputeCropBounds(md, m_InputValues->cropping_options);
  if(boundsResult.invalid())
  {
    return ConvertResult(std::move(boundsResult));
  }
  const CropBounds bounds = boundsResult.value();

  const bool applyScaling = m_InputValues->apply_scaling_transform && md.has_nontrivial_scaling && md.component_count == 1;

  gzFile gzPtr = gzopen(m_InputValues->input_file_path.string().c_str(), "rb");
  if(gzPtr == nullptr)
  {
    return MakeErrorResult(-34720, fmt::format("Could not open NIfTI file for reading: '{}'", m_InputValues->input_file_path.string()));
  }

  // Enlarge zlib's internal buffer before the first read/seek so the file is
  // refilled in large chunks instead of zlib's 8 KB default. This drastically
  // reduces the number of latency-bound network round-trips when the input
  // lives on a NAS. See nifti::k_GzReadBufferSize for the rationale.
  gzbuffer(gzPtr, static_cast<unsigned int>(nx::core::nifti::k_GzReadBufferSize));

  const z_off_t targetOffset = static_cast<z_off_t>(md.vox_offset);
  if(gzseek(gzPtr, targetOffset, SEEK_SET) != targetOffset)
  {
    gzclose(gzPtr);
    return MakeErrorResult(-34721, fmt::format("Failed to seek to voxel offset {} in '{}'", md.vox_offset, m_InputValues->input_file_path.string()));
  }

  const DataPath dataArrayPath = m_InputValues->image_geometry_path.createChildPath(m_InputValues->cell_attribute_matrix_name).createChildPath(m_InputValues->image_data_array_name);
  auto& dataArrayBase = m_DataStructure.getDataRefAs<IDataArray>(dataArrayPath);

  Result<> streamResult;
  switch(dataArrayBase.getDataType())
  {
  case DataType::uint8:
    streamResult = DispatchByNiftiType<uint8>(gzPtr, m_DataStructure.getDataRefAs<DataArray<uint8>>(dataArrayPath).getDataStoreRef(), md, bounds, false, m_ShouldCancel, m_MessageHandler);
    break;
  case DataType::int8:
    streamResult = DispatchByNiftiType<int8>(gzPtr, m_DataStructure.getDataRefAs<DataArray<int8>>(dataArrayPath).getDataStoreRef(), md, bounds, false, m_ShouldCancel, m_MessageHandler);
    break;
  case DataType::uint16:
    streamResult = DispatchByNiftiType<uint16>(gzPtr, m_DataStructure.getDataRefAs<DataArray<uint16>>(dataArrayPath).getDataStoreRef(), md, bounds, false, m_ShouldCancel, m_MessageHandler);
    break;
  case DataType::int16:
    streamResult = DispatchByNiftiType<int16>(gzPtr, m_DataStructure.getDataRefAs<DataArray<int16>>(dataArrayPath).getDataStoreRef(), md, bounds, false, m_ShouldCancel, m_MessageHandler);
    break;
  case DataType::uint32:
    streamResult = DispatchByNiftiType<uint32>(gzPtr, m_DataStructure.getDataRefAs<DataArray<uint32>>(dataArrayPath).getDataStoreRef(), md, bounds, false, m_ShouldCancel, m_MessageHandler);
    break;
  case DataType::int32:
    streamResult = DispatchByNiftiType<int32>(gzPtr, m_DataStructure.getDataRefAs<DataArray<int32>>(dataArrayPath).getDataStoreRef(), md, bounds, false, m_ShouldCancel, m_MessageHandler);
    break;
  case DataType::uint64:
    streamResult = DispatchByNiftiType<uint64>(gzPtr, m_DataStructure.getDataRefAs<DataArray<uint64>>(dataArrayPath).getDataStoreRef(), md, bounds, false, m_ShouldCancel, m_MessageHandler);
    break;
  case DataType::int64:
    streamResult = DispatchByNiftiType<int64>(gzPtr, m_DataStructure.getDataRefAs<DataArray<int64>>(dataArrayPath).getDataStoreRef(), md, bounds, false, m_ShouldCancel, m_MessageHandler);
    break;
  case DataType::float32:
    streamResult = DispatchByNiftiType<float32>(gzPtr, m_DataStructure.getDataRefAs<DataArray<float32>>(dataArrayPath).getDataStoreRef(), md, bounds, applyScaling, m_ShouldCancel, m_MessageHandler);
    break;
  case DataType::float64:
    streamResult = DispatchByNiftiType<float64>(gzPtr, m_DataStructure.getDataRefAs<DataArray<float64>>(dataArrayPath).getDataStoreRef(), md, bounds, false, m_ShouldCancel, m_MessageHandler);
    break;
  default:
    gzclose(gzPtr);
    return MakeErrorResult(-34722, fmt::format("Internal error: unexpected output DataType {}", static_cast<int>(dataArrayBase.getDataType())));
  }

  gzclose(gzPtr);
  return streamResult;
}

} // namespace nx::core
