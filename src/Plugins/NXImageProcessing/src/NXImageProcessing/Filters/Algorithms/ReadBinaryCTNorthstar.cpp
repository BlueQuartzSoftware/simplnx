#include "ReadBinaryCTNorthstar.hpp"

#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <algorithm>
#include <cstdio>
#include <limits>
#include <memory>

#include <nonstd/span.hpp>

#if !defined(_MSC_VER)
#include <sys/types.h>
#endif

using namespace nx::core;

namespace
{
/**
 * @brief Seeks to one unsigned 64-bit byte offset when the platform supports it.
 * @param file Specifies an open binary stream.
 * @param offset Specifies an absolute byte offset.
 * @return True after a successful seek.
 *
 * Windows uses _fseeki64. POSIX platforms use fseeko with off_t range validation.
 */
bool SeekToOffset(FILE* file, uint64 offset)
{
#if defined(_MSC_VER)
  using FileOffsetType = int64;
#else
  using FileOffsetType = off_t;
#endif

  if(offset > static_cast<uint64>(std::numeric_limits<FileOffsetType>::max()))
  {
    return false;
  }

#if defined(_MSC_VER)
  return ::_fseeki64(file, static_cast<FileOffsetType>(offset), SEEK_SET) == 0;
#else
  return ::fseeko(file, static_cast<FileOffsetType>(offset), SEEK_SET) == 0;
#endif
}

/**
 * @brief Rejects a file smaller than its declared payload.
 * @param allocatedBytes Specifies declared payload bytes.
 * @param fileSize Specifies actual file bytes.
 * @return Error for a short file, or success when sufficient bytes exist.
 */
Result<> SanityCheckFileSizeVersusAllocatedSize(size_t allocatedBytes, size_t fileSize)
{
  if(fileSize < allocatedBytes)
  {
    return MakeErrorResult(-38719, fmt::format("File size ({} bytes) is less than allocated size ({} bytes).", fileSize, allocatedBytes));
  }

  return {};
}

/**
 * @brief Imports cropped CT rows from one or more binary data files.
 * @param dataStructure Receives density values and geometry units.
 * @param messageHandler Receives slice progress.
 * @param shouldCancel Stops before later source slices when true.
 * @param inputValues Specifies file layout, crop bounds, units, and output paths.
 * @return File, seek, read, or destination-write error, or success after cancellation.
 *
 * Destination initialization does not inspect cancellation.
 */
Result<> ReadBinaryCTFiles(DataStructure& dataStructure, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel, const ReadBinaryCTNorthstarInputValues* inputValues)
{
  auto& geom = dataStructure.getDataRefAs<ImageGeom>(inputValues->image_geometry_path);
  geom.setUnits(IGeometry::GetLengthUnitFromChoiceIndex(inputValues->length_unit));

  auto& density = dataStructure.getDataAs<Float32ArrayType>(inputValues->density_array_path)->getDataStoreRef();
  const usize deltaX = inputValues->end_voxel_coord[0] - inputValues->start_voxel_coord[0] + 1;

  // Initialize through slice-sized writes so an incomplete import retains sentinel values.
  const usize sliceSize = inputValues->imported_geometry_dims[0] * inputValues->imported_geometry_dims[1];
  auto initializationBuffer = std::make_unique<float32[]>(sliceSize);
  std::fill_n(initializationBuffer.get(), sliceSize, static_cast<float32>(0xABCDEF));
  for(usize offset = 0; offset < density.getSize(); offset += sliceSize)
  {
    const usize count = std::min(sliceSize, density.getSize() - offset);
    const Result<> initializeResult = density.copyFromBuffer(offset, nonstd::span<const float32>(initializationBuffer.get(), count));
    if(initializeResult.invalid())
    {
      return initializeResult;
    }
  }

  usize zShift = 0;
  // int32 fileIndex = 1;

  usize totalSlices = 0;
  for(const auto& dataFileInput : inputValues->data_file_paths)
  {
    totalSlices += dataFileInput.second;
  }
  ThrottledMessageHandler progressThrottle(messageHandler);
  progressThrottle.reset(totalSlices, "Importing Slices");

  for(const auto& dataFileInput : inputValues->data_file_paths)
  {
    const fs::path& dataFilePath = dataFileInput.first;
    const usize fileSize = fs::file_size(dataFilePath);
    // Validate this file against its declared slice count, not the complete output size.
    usize allocatedBytes = inputValues->original_geometry_dims[0] * inputValues->original_geometry_dims[1] * dataFileInput.second * sizeof(float32);

    Result<> result = SanityCheckFileSizeVersusAllocatedSize(allocatedBytes, fileSize);
    if(result.invalid())
    {
      return MakeErrorResult(-38705, fmt::format("The size of file '{}' on the file system ({} bytes) is less than the stated size in the binary CT header. ({} bytes).", dataFilePath.string(),
                                                 fileSize, allocatedBytes));
    }

    FILE* fPtr = fopen(dataFilePath.string().c_str(), "rb");
    if(nullptr == fPtr)
    {
      return MakeErrorResult(-38706, fmt::format("Error opening binary input file: {}.", dataFilePath.string()));
    }

    auto fileGuard = MakeScopeGuard([fPtr]() noexcept { fclose(fPtr); });

    usize fileZSlice = 0;

    // One row buffer makes each destination write contiguous.
    std::vector<float32> buffer(deltaX);

    messageHandler.sendInfoMessage(fmt::format("Importing data file '{}'", dataFilePath.string()));
    for(usize z = zShift; z < (zShift + dataFileInput.second); z++)
    {
      if(shouldCancel)
      {
        return {};
      }

      if(inputValues->import_subvolume && (z < inputValues->start_voxel_coord[2] || z > inputValues->end_voxel_coord[2]))
      {
        fileZSlice++;
        progressThrottle.updateCount(z + 1);
        continue;
      }
      for(usize y = 0; y < inputValues->original_geometry_dims[1]; y++)
      {
        if(inputValues->import_subvolume && (y < inputValues->start_voxel_coord[1] || y > inputValues->end_voxel_coord[1]))
        {
          continue;
        }

        const uint64 fpOffset = ((static_cast<uint64>(inputValues->original_geometry_dims[1]) * inputValues->original_geometry_dims[0] * fileZSlice) +
                                 (static_cast<uint64>(inputValues->original_geometry_dims[0]) * y) + static_cast<uint64>(inputValues->start_voxel_coord[0])) *
                                sizeof(float32);
        if(!SeekToOffset(fPtr, fpOffset))
        {
          return MakeErrorResult(-38707, fmt::format("Could not seek to position {} in file '{}'.", fpOffset, dataFileInput.first.string()));
        }

        usize index = (inputValues->imported_geometry_dims[0] * inputValues->imported_geometry_dims[1] * (z - inputValues->start_voxel_coord[2])) +
                      (inputValues->imported_geometry_dims[0] * (y - inputValues->start_voxel_coord[1])) + (0);
        if(fread(buffer.data(), sizeof(float32), deltaX, fPtr) != deltaX)
        {
          return MakeErrorResult(-38708, fmt::format("Error reading file at position {} in file '{}'.", fpOffset, dataFileInput.first.string()));
        }

        const Result<> copyResult = density.copyFromBuffer(index, nonstd::span<const float32>(buffer.data(), deltaX));
        if(copyResult.invalid())
        {
          return copyResult;
        }
      }
      fileZSlice++;
      progressThrottle.updateCount(z + 1);
    }
    zShift += dataFileInput.second;
    // fileIndex++;

    if(shouldCancel)
    {
      break;
    }
  }

  return {};
}
} // namespace

ReadBinaryCTNorthstar::ReadBinaryCTNorthstar(DataStructure& dataStructure, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel,
                                             ReadBinaryCTNorthstarInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(messageHandler)
{
}

const std::atomic_bool& ReadBinaryCTNorthstar::getCancel()
{
  return m_ShouldCancel;
}

Result<> ReadBinaryCTNorthstar::operator()()
{
  Result<> result = ReadBinaryCTFiles(m_DataStructure, m_MessageHandler, m_ShouldCancel, m_InputValues);
  if(result.invalid())
  {
    return result;
  }

  return {};
}
