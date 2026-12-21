#include "simplnx/Utilities/Parsing/HDF5/ParallelChunkCodec.hpp"
#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/UnitTest/CodecOwnershipCountersForTesting.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/Parsing/HDF5/ChunkIndex.hpp"
#include "simplnx/Utilities/Parsing/HDF5/ChunkShapePolicy.hpp"
#include "simplnx/Utilities/Parsing/HDF5/DeflateEligibility.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5IdHandle.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5DatasetIO.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5FileIO.hpp"
#include "simplnx/Utilities/Parsing/HDF5/ParallelChunkLoop.hpp"

#include "simplnx/unit_test/simplnx_test_dirs.hpp"

#include <algorithm>
#include <catch2/catch.hpp>

#include <hdf5.h>
#include <zlib.h>

#ifdef SIMPLNX_ENABLE_MULTICORE
#include <tbb/global_control.h>
#endif

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <latch>
#include <memory>
#include <mutex>
#include <new>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

namespace fs = std::filesystem;
using namespace nx::core;
using namespace nx::core::hdf5;

namespace
{
const std::string k_DatasetName = "data";

/** @brief Keeps a test file and dataset open across codec calls. close() and the destructor close both under support::ApiLock(). */
struct CodecDataset
{
  FileIdHandle file;
  DatasetIdHandle dataset;

  void openReadOnly(const fs::path& filePath)
  {
    const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    file = FileIdHandle{H5Fopen(filePath.string().c_str(), H5F_ACC_RDONLY, H5P_DEFAULT)};
    REQUIRE(file.isValid());
    dataset = DatasetIdHandle{H5Dopen(file.get(), k_DatasetName.c_str(), H5P_DEFAULT)};
    REQUIRE(dataset.isValid());
  }

  void close()
  {
    const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    dataset.close();
    file.close();
  }

  CodecDataset() = default;
  CodecDataset(const CodecDataset&) = delete;
  CodecDataset& operator=(const CodecDataset&) = delete;
  CodecDataset(CodecDataset&&) = delete;
  CodecDataset& operator=(CodecDataset&&) = delete;

  /** @brief Attempts one locked close per owned id and gives up any id HDF5 leaves open. */
  ~CodecDataset() noexcept
  {
    if(!dataset.isValid() && !file.isValid())
    {
      return;
    }
    const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    dataset.closeAndRelease();
    file.closeAndRelease();
  }
};

/**
 * @brief Resolves a borrowed native memory type before a self-locking codec constructor.
 * @tparam T Specifies the actual resident buffer scalar type.
 * @return Predefined native type, which must not be closed.
 */
template <typename T>
hid_t CodecMemoryType()
{
  std::lock_guard lock(support::ApiLock());
  return support::HdfTypeForPrimitive<T>();
}

/**
 * @brief Multiplies all dimensions in a shape.
 * @param shape Dimensions to multiply.
 * @return Product of all dimensions, or 1 for an empty shape.
 */
usize Product(const std::vector<uint64>& shape)
{
  return std::accumulate(shape.begin(), shape.end(), usize{1}, std::multiplies<>());
}

/**
 * @brief Creates a chunked, deflated dataset through the HDF5 C API.
 * @param filePath Output HDF5 file path.
 * @param tupleShape Dataset tuple dimensions.
 * @param componentShape Dataset component dimensions.
 * @param chunkShape Tuple-space chunk dimensions.
 * @param h5Type HDF5 element type.
 * @param bytes Raw element bytes to write.
 * @param deflateLevel Deflate level from 0 through 9.
 *
 * Components form the trailing chunk dimensions. Direct C API calls keep this
 * test independent of higher-level compression wiring.
 */
void CreateChunkedDeflateDataset(const fs::path& filePath, const std::vector<uint64>& tupleShape, const std::vector<uint64>& componentShape, const std::vector<uint64>& chunkShape, hid_t h5Type,
                                 const std::vector<std::byte>& bytes, int deflateLevel = 5)
{
  const usize tupleRank = tupleShape.size();
  const usize fullRank = tupleRank + componentShape.size();

  std::vector<hsize_t> dims(fullRank);
  std::vector<hsize_t> chunkDims(fullRank);
  for(usize d = 0; d < tupleRank; ++d)
  {
    dims[d] = static_cast<hsize_t>(tupleShape[d]);
    chunkDims[d] = static_cast<hsize_t>(chunkShape[d]);
  }
  for(usize d = 0; d < componentShape.size(); ++d)
  {
    dims[tupleRank + d] = static_cast<hsize_t>(componentShape[d]);
    chunkDims[tupleRank + d] = static_cast<hsize_t>(componentShape[d]);
  }

  const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  FileIdHandle file{H5Fcreate(filePath.string().c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT)};
  REQUIRE(file.isValid());
  DataspaceIdHandle space{H5Screate_simple(static_cast<int>(fullRank), dims.data(), nullptr)};
  REQUIRE(space.isValid());
  PropertyListIdHandle dcpl{H5Pcreate(H5P_DATASET_CREATE)};
  REQUIRE(dcpl.isValid());
  REQUIRE(H5Pset_chunk(dcpl.get(), static_cast<int>(fullRank), chunkDims.data()) >= 0);
  REQUIRE(H5Pset_deflate(dcpl.get(), static_cast<unsigned int>(deflateLevel)) >= 0);
  DatasetIdHandle dataset{H5Dcreate(file.get(), k_DatasetName.c_str(), h5Type, space.get(), H5P_DEFAULT, dcpl.get(), H5P_DEFAULT)};
  REQUIRE(dataset.isValid());
  REQUIRE(H5Dwrite(dataset.get(), h5Type, H5S_ALL, H5S_ALL, H5P_DEFAULT, bytes.data()) >= 0);
}

/**
 * @brief Reads the entire dataset with one serial H5Dread call.
 * @param filePath HDF5 file path.
 * @param totalBytes Number of output bytes.
 * @param h5Type HDF5 element type.
 * @return Dataset bytes in file order.
 */
std::vector<std::byte> SerialReadWhole(const fs::path& filePath, usize totalBytes, hid_t h5Type)
{
  std::vector<std::byte> out(totalBytes);
  const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  FileIdHandle file{H5Fopen(filePath.string().c_str(), H5F_ACC_RDONLY, H5P_DEFAULT)};
  REQUIRE(file.isValid());
  DatasetIdHandle dataset{H5Dopen(file.get(), k_DatasetName.c_str(), H5P_DEFAULT)};
  REQUIRE(dataset.isValid());
  REQUIRE(H5Dread(dataset.get(), h5Type, H5S_ALL, H5S_ALL, H5P_DEFAULT, out.data()) >= 0);
  return out;
}

/**
 * @brief Creates an empty chunked, deflated dataset through the HDF5 C API.
 * @param filePath Output HDF5 file path.
 * @param tupleShape Dataset tuple dimensions.
 * @param componentShape Dataset component dimensions.
 * @param chunkShape Tuple-space chunk dimensions.
 * @param h5Type HDF5 element type.
 * @param codecDataset Receives the new file and dataset, and closes both under support::ApiLock().
 * @param deflateLevel Deflate level from 0 through 9.
 */
void CreateEmptyChunkedDeflateDataset(const fs::path& filePath, const std::vector<uint64>& tupleShape, const std::vector<uint64>& componentShape, const std::vector<uint64>& chunkShape, hid_t h5Type,
                                      CodecDataset& codecDataset, int deflateLevel = 5)
{
  const usize tupleRank = tupleShape.size();
  const usize fullRank = tupleRank + componentShape.size();

  std::vector<hsize_t> dims(fullRank);
  std::vector<hsize_t> chunkDims(fullRank);
  for(usize d = 0; d < tupleRank; ++d)
  {
    dims[d] = static_cast<hsize_t>(tupleShape[d]);
    chunkDims[d] = static_cast<hsize_t>(chunkShape[d]);
  }
  for(usize d = 0; d < componentShape.size(); ++d)
  {
    dims[tupleRank + d] = static_cast<hsize_t>(componentShape[d]);
    chunkDims[tupleRank + d] = static_cast<hsize_t>(componentShape[d]);
  }

  const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  codecDataset.file = FileIdHandle{H5Fcreate(filePath.string().c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT)};
  REQUIRE(codecDataset.file.isValid());
  DataspaceIdHandle space{H5Screate_simple(static_cast<int>(fullRank), dims.data(), nullptr)};
  REQUIRE(space.get() >= 0);
  PropertyListIdHandle dcpl{H5Pcreate(H5P_DATASET_CREATE)};
  REQUIRE(dcpl.get() >= 0);
  REQUIRE(H5Pset_chunk(dcpl.get(), static_cast<int>(fullRank), chunkDims.data()) >= 0);
  REQUIRE(H5Pset_deflate(dcpl.get(), static_cast<unsigned int>(deflateLevel)) >= 0);
  codecDataset.dataset = DatasetIdHandle{H5Dcreate(codecDataset.file.get(), k_DatasetName.c_str(), h5Type, space.get(), H5P_DEFAULT, dcpl.get(), H5P_DEFAULT)};
  REQUIRE(codecDataset.dataset.isValid());
}

/**
 * @brief Reads one clamped chunk region with a serial hyperslab H5Dread.
 * @param dataset Open HDF5 dataset identifier.
 * @param bounds Tuple-space region to read.
 * @param componentShape Dataset component dimensions.
 * @param elementSize Size of one element in bytes.
 * @param numComponents Number of components per tuple.
 * @param h5Type HDF5 element type.
 * @return Bytes in the selected region.
 */
std::vector<std::byte> SerialReadChunkRegion(hid_t dataset, const Extent& bounds, const std::vector<uint64>& componentShape, usize elementSize, usize numComponents, hid_t h5Type)
{
  const usize tupleRank = bounds.min.size();
  const usize fullRank = tupleRank + componentShape.size();

  std::vector<uint64> clampedTupleDims(tupleRank);
  std::vector<hsize_t> start(fullRank, 0);
  std::vector<hsize_t> count(fullRank, 0);
  std::vector<hsize_t> memDims(fullRank, 0);
  for(usize d = 0; d < tupleRank; ++d)
  {
    clampedTupleDims[d] = bounds.max[d] - bounds.min[d] + 1;
    start[d] = static_cast<hsize_t>(bounds.min[d]);
    count[d] = static_cast<hsize_t>(clampedTupleDims[d]);
    memDims[d] = static_cast<hsize_t>(clampedTupleDims[d]);
  }
  for(usize d = 0; d < componentShape.size(); ++d)
  {
    count[tupleRank + d] = static_cast<hsize_t>(componentShape[d]);
    memDims[tupleRank + d] = static_cast<hsize_t>(componentShape[d]);
  }

  const usize clampedTuples = Product(clampedTupleDims);
  std::vector<std::byte> out(clampedTuples * numComponents * elementSize);
  const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  DataspaceIdHandle fileSpace{H5Dget_space(dataset)};
  DataspaceIdHandle memSpace{H5Screate_simple(static_cast<int>(fullRank), memDims.data(), nullptr)};
  REQUIRE(H5Sselect_hyperslab(fileSpace.get(), H5S_SELECT_SET, start.data(), nullptr, count.data(), nullptr) >= 0);
  REQUIRE(H5Dread(dataset, h5Type, memSpace.get(), fileSpace.get(), H5P_DEFAULT, out.data()) >= 0);
  return out;
}

/**
 * @brief Resolves a test file name in the binary output directory.
 * @param name File name.
 * @return Output file path.
 */
fs::path TestFilePath(const std::string& name)
{
  return fs::path(unit_test::k_BinaryTestOutputDir.view()) / name;
}

/**
 * @brief Creates an unchunked, unfiltered dataset through the HDF5 C API.
 * @param filePath Output HDF5 file path.
 * @param dims Dataset dimensions.
 * @param h5Type HDF5 element type.
 * @param bytes Raw element bytes to write.
 *
 * H5DatasetIO must use its serial fallback for this dataset.
 */
void CreateContiguousDataset(const fs::path& filePath, const std::vector<uint64>& dims, hid_t h5Type, const std::vector<std::byte>& bytes)
{
  std::vector<hsize_t> hDims(dims.begin(), dims.end());
  const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  FileIdHandle file{H5Fcreate(filePath.string().c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT)};
  REQUIRE(file.isValid());
  DataspaceIdHandle space{H5Screate_simple(static_cast<int>(hDims.size()), hDims.data(), nullptr)};
  REQUIRE(space.isValid());
  DatasetIdHandle dataset{H5Dcreate(file.get(), k_DatasetName.c_str(), h5Type, space.get(), H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT)};
  REQUIRE(dataset.isValid());
  REQUIRE(H5Dwrite(dataset.get(), h5Type, H5S_ALL, H5S_ALL, H5P_DEFAULT, bytes.data()) >= 0);
}

/**
 * @brief Creates a chunked shuffle and deflate dataset through the HDF5 C API.
 * @param filePath Output HDF5 file path.
 * @param dims Dataset dimensions.
 * @param chunkShape Chunk dimensions.
 * @param h5Type HDF5 element type.
 * @param bytes Raw element bytes to write.
 *
 * The multi-filter pipeline is ineligible for the parallel codec.
 */
void CreateShuffleDeflateDataset(const fs::path& filePath, const std::vector<uint64>& dims, const std::vector<uint64>& chunkShape, hid_t h5Type, const std::vector<std::byte>& bytes)
{
  std::vector<hsize_t> hDims(dims.begin(), dims.end());
  std::vector<hsize_t> hChunk(chunkShape.begin(), chunkShape.end());
  const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
  FileIdHandle file{H5Fcreate(filePath.string().c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT)};
  REQUIRE(file.isValid());
  DataspaceIdHandle space{H5Screate_simple(static_cast<int>(hDims.size()), hDims.data(), nullptr)};
  REQUIRE(space.isValid());
  PropertyListIdHandle dcpl{H5Pcreate(H5P_DATASET_CREATE)};
  REQUIRE(dcpl.isValid());
  REQUIRE(H5Pset_chunk(dcpl.get(), static_cast<int>(hChunk.size()), hChunk.data()) >= 0);
  REQUIRE(H5Pset_shuffle(dcpl.get()) >= 0);
  REQUIRE(H5Pset_deflate(dcpl.get(), 5) >= 0);
  DatasetIdHandle dataset{H5Dcreate(file.get(), k_DatasetName.c_str(), h5Type, space.get(), H5P_DEFAULT, dcpl.get(), H5P_DEFAULT)};
  REQUIRE(dataset.isValid());
  REQUIRE(H5Dwrite(dataset.get(), h5Type, H5S_ALL, H5S_ALL, H5P_DEFAULT, bytes.data()) >= 0);
}
} // namespace

TEST_CASE("ParallelChunkCodec inflate matches serial H5Dread", "[ParallelChunkCodec]")
{
  SECTION("uint16, multiple chunks with an edge chunk")
  {
    // 10x7 (tuple), chunk 4x4 -> 3x2 chunks; last row/col are edge chunks.
    const std::vector<uint64> tupleShape = {10, 7};
    const std::vector<uint64> componentShape = {1};
    const std::vector<uint64> chunkShape = {4, 4};
    const usize elementSize = sizeof(uint16);
    const usize numElements = Product(tupleShape) * Product(componentShape);

    std::vector<uint16> values(numElements);
    for(usize i = 0; i < numElements; ++i)
    {
      values[i] = static_cast<uint16>((i * 7 + 3) & 0xFFFF);
    }
    std::vector<std::byte> bytes(numElements * elementSize);
    std::memcpy(bytes.data(), values.data(), bytes.size());

    const fs::path filePath = TestFilePath("ParallelChunkCodec_uint16.h5");
    CreateChunkedDeflateDataset(filePath, tupleShape, componentShape, chunkShape, H5T_NATIVE_UINT16, bytes);

    const std::vector<std::byte> bufferA = SerialReadWhole(filePath, bytes.size(), H5T_NATIVE_UINT16);

    CodecDataset native;
    native.openReadOnly(filePath);
    ParallelChunkCodec codec(filePath, k_DatasetName, tupleShape, chunkShape, componentShape, elementSize, native.dataset.get(), CodecMemoryType<uint16>());
    REQUIRE(codec.isEligible());

    const uint64 numChunks = GetNumberOfChunks(tupleShape, chunkShape);
    std::vector<uint64> allChunks(numChunks);
    std::iota(allChunks.begin(), allChunks.end(), uint64{0});

    std::vector<std::byte> bufferB(bytes.size());
    codec.inflateChunksIntoSpan(bufferB, allChunks);
    native.close();

    REQUIRE(bufferA == bufferB);
  }

  SECTION("uint8 single-byte element (no byte-swap path)")
  {
    const std::vector<uint64> tupleShape = {9, 5};
    const std::vector<uint64> componentShape = {1};
    const std::vector<uint64> chunkShape = {4, 4};
    const usize elementSize = sizeof(uint8);
    const usize numElements = Product(tupleShape) * Product(componentShape);

    std::vector<std::byte> bytes(numElements * elementSize);
    for(usize i = 0; i < numElements; ++i)
    {
      bytes[i] = static_cast<std::byte>((i * 13 + 1) & 0xFF);
    }

    const fs::path filePath = TestFilePath("ParallelChunkCodec_uint8.h5");
    CreateChunkedDeflateDataset(filePath, tupleShape, componentShape, chunkShape, H5T_NATIVE_UINT8, bytes);

    const std::vector<std::byte> bufferA = SerialReadWhole(filePath, bytes.size(), H5T_NATIVE_UINT8);

    CodecDataset native;
    native.openReadOnly(filePath);
    ParallelChunkCodec codec(filePath, k_DatasetName, tupleShape, chunkShape, componentShape, elementSize, native.dataset.get(), CodecMemoryType<uint8>());
    REQUIRE(codec.isEligible());

    const uint64 numChunks = GetNumberOfChunks(tupleShape, chunkShape);
    std::vector<uint64> allChunks(numChunks);
    std::iota(allChunks.begin(), allChunks.end(), uint64{0});

    std::vector<std::byte> bufferB(bytes.size());
    codec.inflateChunksIntoSpan(bufferB, allChunks);
    native.close();

    REQUIRE(bufferA == bufferB);
  }

  SECTION("multi-component (componentShape {3}) scatter")
  {
    const std::vector<uint64> tupleShape = {11, 6};
    const std::vector<uint64> componentShape = {3};
    const std::vector<uint64> chunkShape = {4, 4};
    const usize elementSize = sizeof(float32);
    const usize numElements = Product(tupleShape) * Product(componentShape);

    std::vector<float32> values(numElements);
    for(usize i = 0; i < numElements; ++i)
    {
      values[i] = static_cast<float32>(i) * 1.5f - 7.0f;
    }
    std::vector<std::byte> bytes(numElements * elementSize);
    std::memcpy(bytes.data(), values.data(), bytes.size());

    const fs::path filePath = TestFilePath("ParallelChunkCodec_vec3.h5");
    CreateChunkedDeflateDataset(filePath, tupleShape, componentShape, chunkShape, H5T_NATIVE_FLOAT, bytes);

    const std::vector<std::byte> bufferA = SerialReadWhole(filePath, bytes.size(), H5T_NATIVE_FLOAT);

    CodecDataset native;
    native.openReadOnly(filePath);
    ParallelChunkCodec codec(filePath, k_DatasetName, tupleShape, chunkShape, componentShape, elementSize, native.dataset.get(), CodecMemoryType<float32>());
    REQUIRE(codec.isEligible());

    const uint64 numChunks = GetNumberOfChunks(tupleShape, chunkShape);
    std::vector<uint64> allChunks(numChunks);
    std::iota(allChunks.begin(), allChunks.end(), uint64{0});

    std::vector<std::byte> bufferB(bytes.size());
    codec.inflateChunksIntoSpan(bufferB, allChunks);
    native.close();

    REQUIRE(bufferA == bufferB);
  }

  SECTION("inflateChunk per-chunk equality on an edge chunk")
  {
    const std::vector<uint64> tupleShape = {10, 7};
    const std::vector<uint64> componentShape = {1};
    const std::vector<uint64> chunkShape = {4, 4};
    const usize elementSize = sizeof(uint16);
    const usize numComponents = Product(componentShape);
    const usize numElements = Product(tupleShape) * numComponents;

    std::vector<uint16> values(numElements);
    for(usize i = 0; i < numElements; ++i)
    {
      values[i] = static_cast<uint16>((i * 5 + 11) & 0xFFFF);
    }
    std::vector<std::byte> bytes(numElements * elementSize);
    std::memcpy(bytes.data(), values.data(), bytes.size());

    const fs::path filePath = TestFilePath("ParallelChunkCodec_edge.h5");
    CreateChunkedDeflateDataset(filePath, tupleShape, componentShape, chunkShape, H5T_NATIVE_UINT16, bytes);

    CodecDataset native;
    native.openReadOnly(filePath);
    ParallelChunkCodec codec(filePath, k_DatasetName, tupleShape, chunkShape, componentShape, elementSize, native.dataset.get(), CodecMemoryType<uint16>());

    // Last chunk is the bottom-right edge chunk: rows 8-9 (clamped from 8-11), cols 4-6 (clamped from 4-7).
    const uint64 numChunks = GetNumberOfChunks(tupleShape, chunkShape);
    const uint64 edgeChunk = numChunks - 1;
    const Extent bounds = GetChunkBounds(edgeChunk, tupleShape, chunkShape);

    const std::vector<std::byte> expected = SerialReadChunkRegion(native.dataset.get(), bounds, componentShape, elementSize, numComponents, H5T_NATIVE_UINT16);
    const std::vector<std::byte> actual = codec.inflateChunk(edgeChunk);
    native.close();

    REQUIRE(actual == expected);
  }

  SECTION("isEligible reflects the dataset filter pipeline")
  {
    const std::vector<uint64> tupleShape = {8, 8};
    const std::vector<uint64> componentShape = {1};
    const std::vector<uint64> chunkShape = {4, 4};
    const usize elementSize = sizeof(uint16);
    const usize numElements = Product(tupleShape) * Product(componentShape);
    std::vector<std::byte> bytes(numElements * elementSize, std::byte{0});

    // Eligible: single-filter deflate.
    {
      const fs::path filePath = TestFilePath("ParallelChunkCodec_eligible.h5");
      CreateChunkedDeflateDataset(filePath, tupleShape, componentShape, chunkShape, H5T_NATIVE_UINT16, bytes);
      CodecDataset native;
      native.openReadOnly(filePath);
      ParallelChunkCodec codec(filePath, k_DatasetName, tupleShape, chunkShape, componentShape, elementSize, native.dataset.get(), CodecMemoryType<uint16>());
      REQUIRE(codec.isEligible());
      native.close();
    }

    // Ineligible: shuffle + deflate (multi-filter pipeline).
    {
      const fs::path filePath = TestFilePath("ParallelChunkCodec_shuffle.h5");
      std::vector<hsize_t> dims = {8, 8};
      std::vector<hsize_t> chunkDims = {4, 4};
      {
        const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
        FileIdHandle file{H5Fcreate(filePath.string().c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT)};
        REQUIRE(file.isValid());
        DataspaceIdHandle space{H5Screate_simple(2, dims.data(), nullptr)};
        PropertyListIdHandle dcpl{H5Pcreate(H5P_DATASET_CREATE)};
        REQUIRE(H5Pset_chunk(dcpl.get(), 2, chunkDims.data()) >= 0);
        REQUIRE(H5Pset_shuffle(dcpl.get()) >= 0);
        REQUIRE(H5Pset_deflate(dcpl.get(), 5) >= 0);
        DatasetIdHandle dataset{H5Dcreate(file.get(), k_DatasetName.c_str(), H5T_NATIVE_UINT16, space.get(), H5P_DEFAULT, dcpl.get(), H5P_DEFAULT)};
        REQUIRE(H5Dwrite(dataset.get(), H5T_NATIVE_UINT16, H5S_ALL, H5S_ALL, H5P_DEFAULT, bytes.data()) >= 0);
      }

      CodecDataset native;
      native.openReadOnly(filePath);
      ParallelChunkCodec codec(filePath, k_DatasetName, tupleShape, chunkShape, componentShape, elementSize, native.dataset.get(), CodecMemoryType<uint16>());
      REQUIRE_FALSE(codec.isEligible());
      native.close();
    }
  }

  SECTION("unallocated chunk falls back to fill-value serial read")
  {
    // The 8 by 8 dataset has four 4 by 4 chunks.
    // Incremental allocation leaves untouched chunks unallocated.
    // Writing only chunks 0 and 3 forces the serial fill-value fallback for chunks 1 and 2.
    // Late allocation would materialize every deflated chunk and would not test this path.
    const std::vector<uint64> tupleShape = {8, 8};
    const std::vector<uint64> componentShape = {1};
    const std::vector<uint64> chunkShape = {4, 4};
    const usize elementSize = sizeof(uint16);
    const usize numComponents = Product(componentShape);
    const usize chunkTuples = Product(chunkShape);
    const usize chunkElements = chunkTuples * numComponents;
    const usize chunkBytes = chunkElements * elementSize;
    const uint16 fillValue = 0xBEEFu;

    std::vector<hsize_t> dims = {8, 8};
    std::vector<hsize_t> chunkDims = {4, 4};

    const fs::path filePath = TestFilePath("ParallelChunkCodec_fill.h5");
    const std::vector<uint64> writtenChunks = {0, 3};
    {
      const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
      FileIdHandle file{H5Fcreate(filePath.string().c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT)};
      REQUIRE(file.isValid());
      DataspaceIdHandle space{H5Screate_simple(2, dims.data(), nullptr)};
      REQUIRE(space.isValid());
      PropertyListIdHandle dcpl{H5Pcreate(H5P_DATASET_CREATE)};
      REQUIRE(dcpl.isValid());
      REQUIRE(H5Pset_chunk(dcpl.get(), 2, chunkDims.data()) >= 0);
      REQUIRE(H5Pset_deflate(dcpl.get(), 5) >= 0);
      // Incremental allocation: a chunk's space is allocated only when that chunk is written.
      REQUIRE(H5Pset_alloc_time(dcpl.get(), H5D_ALLOC_TIME_INCR) >= 0);
      REQUIRE(H5Pset_fill_value(dcpl.get(), H5T_NATIVE_UINT16, &fillValue) >= 0);
      DatasetIdHandle dataset{H5Dcreate(file.get(), k_DatasetName.c_str(), H5T_NATIVE_UINT16, space.get(), H5P_DEFAULT, dcpl.get(), H5P_DEFAULT)};
      REQUIRE(dataset.isValid());

      // Write only chunks 0 and 3 with deflate-compressed bytes.
      // The dataset filter therefore receives already-filtered chunk data.
      for(const uint64 flatChunk : writtenChunks)
      {
        const Extent bounds = GetChunkBounds(flatChunk, tupleShape, chunkShape);

        // Build the chunk's nominal (4x4) element bytes from a deterministic pattern.
        std::vector<uint16> chunkValues(chunkElements);
        for(usize i = 0; i < chunkElements; ++i)
        {
          chunkValues[i] = static_cast<uint16>((flatChunk * 1000 + i * 7 + 1) & 0xFFFF);
        }
        std::vector<std::byte> nominalBytes(chunkBytes);
        std::memcpy(nominalBytes.data(), chunkValues.data(), chunkBytes);

        // Deflate the nominal bytes with zlib (the same codec HDF5's deflate filter uses).
        uLongf compressedLen = compressBound(static_cast<uLong>(chunkBytes));
        std::vector<std::byte> compressed(static_cast<usize>(compressedLen));
        const int zret = compress(reinterpret_cast<Bytef*>(compressed.data()), &compressedLen, reinterpret_cast<const Bytef*>(nominalBytes.data()), static_cast<uLong>(chunkBytes));
        REQUIRE(zret == Z_OK);
        compressed.resize(static_cast<usize>(compressedLen));

        std::vector<hsize_t> chunkOffset = {static_cast<hsize_t>(bounds.min[0]), static_cast<hsize_t>(bounds.min[1])};
        REQUIRE(H5Dwrite_chunk(dataset.get(), H5P_DEFAULT, 0u, chunkOffset.data(), static_cast<size_t>(compressed.size()), compressed.data()) >= 0);
      }
    }

    // Independent reference: a serial whole-dataset H5Dread (HDF5 supplies the fill value
    // for the unallocated chunks itself).
    const usize totalBytes = Product(tupleShape) * numComponents * elementSize;
    const std::vector<std::byte> bufferA = SerialReadWhole(filePath, totalBytes, H5T_NATIVE_UINT16);

    CodecDataset native;
    native.openReadOnly(filePath);

    // Confirm that only the written subset is allocated.
    // The untouched chunks must use the serial fill-value fallback.
    {
      const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
      DataspaceIdHandle allocSpace{H5Dget_space(native.dataset.get())};
      hsize_t allocatedChunks = 0;
      REQUIRE(H5Dget_num_chunks(native.dataset.get(), allocSpace.get(), &allocatedChunks) >= 0);
      REQUIRE(allocatedChunks == writtenChunks.size());
      REQUIRE(allocatedChunks < GetNumberOfChunks(tupleShape, chunkShape));
    }

    ParallelChunkCodec codec(filePath, k_DatasetName, tupleShape, chunkShape, componentShape, elementSize, native.dataset.get(), CodecMemoryType<uint16>());
    REQUIRE(codec.isEligible());

    const uint64 numChunks = GetNumberOfChunks(tupleShape, chunkShape);
    std::vector<uint64> allChunks(numChunks);
    std::iota(allChunks.begin(), allChunks.end(), uint64{0});

    std::vector<std::byte> bufferB(totalBytes);
    codec.inflateChunksIntoSpan(bufferB, allChunks);
    native.close();

    // The fill-value regions (chunks 1 and 2) come from the codec's serialFillRead fallback;
    // byte-equality with HDF5's own fill behavior confirms that path ran and is correct.
    REQUIRE(bufferA == bufferB);

    // Sample chunk 1 to prove that an unallocated region contains the configured fill value.
    uint16 sampledFill = 0;
    std::memcpy(&sampledFill, bufferA.data() + (0 * tupleShape[1] + 4) * elementSize, elementSize);
    REQUIRE(sampledFill == fillValue);
  }
}

TEST_CASE("ParallelChunkCodec batch-locates chunks for parallel inflate", "[ParallelChunkCodec]")
{
  const std::vector<uint64> tupleShape = {4, 64};
  const std::vector<uint64> componentShape = {1};
  const std::vector<uint64> chunkShape = {1, 64};
  std::vector<std::byte> source(Product(tupleShape));
  for(usize index = 0; index < source.size(); ++index)
  {
    source[index] = static_cast<std::byte>((index * 17 + index / 13) & 0xFF);
  }

  const fs::path filePath = TestFilePath("ParallelChunkCodec_metadata_batch.h5");
  CreateChunkedDeflateDataset(filePath, tupleShape, componentShape, chunkShape, H5T_NATIVE_UINT8, source, /*deflateLevel=*/1);

  CodecDataset native;
  native.openReadOnly(filePath);
  ParallelChunkCodec codec(filePath, k_DatasetName, tupleShape, chunkShape, componentShape, sizeof(uint8), native.dataset.get(), CodecMemoryType<uint8>());
  REQUIRE(codec.isEligible());

  const std::vector<uint64> chunkIndices = {0, 1, 2, 3};
  const std::vector<ParallelChunkCodec::ChunkInfo> chunkInfos = codec.getChunkInfos(chunkIndices);
  REQUIRE(chunkInfos.size() == chunkIndices.size());
  for(usize localIndex = 0; localIndex < chunkIndices.size(); ++localIndex)
  {
    INFO("Chunk " << chunkIndices[localIndex]);
    REQUIRE(chunkInfos[localIndex].allocated);
    REQUIRE(chunkInfos[localIndex].stored_size > 0);
    const std::vector<std::byte> inflated = codec.inflateChunk(chunkIndices[localIndex], chunkInfos[localIndex]);
    REQUIRE(std::equal(inflated.begin(), inflated.end(), source.begin() + static_cast<std::ptrdiff_t>(localIndex * chunkShape[1])));
  }

  native.close();
}

TEST_CASE("ParallelChunkCodec deflate round-trips byte-identically", "[ParallelChunkCodec]")
{
  SECTION("uint16 full-array round-trip with an edge chunk")
  {
    // 10x7 (tuple), chunk 4x4 -> 3x2 chunks; last row/col are edge chunks. The deflate path
    // gathers + compresses + H5Dwrite_chunk's every chunk; a serial H5Dread is the oracle.
    const std::vector<uint64> tupleShape = {10, 7};
    const std::vector<uint64> componentShape = {1};
    const std::vector<uint64> chunkShape = {4, 4};
    const usize elementSize = sizeof(uint16);
    const usize numElements = Product(tupleShape) * Product(componentShape);

    std::vector<uint16> values(numElements);
    for(usize i = 0; i < numElements; ++i)
    {
      values[i] = static_cast<uint16>((i * 7 + 3) & 0xFFFF);
    }
    std::vector<std::byte> source(numElements * elementSize);
    std::memcpy(source.data(), values.data(), source.size());

    const fs::path filePath = TestFilePath("ParallelChunkCodec_deflate_uint16.h5");
    CodecDataset native;
    CreateEmptyChunkedDeflateDataset(filePath, tupleShape, componentShape, chunkShape, H5T_NATIVE_UINT16, native);

    ParallelChunkCodec codec(filePath, k_DatasetName, tupleShape, chunkShape, componentShape, elementSize, native.dataset.get(), CodecMemoryType<uint16>());
    REQUIRE(codec.isEligible());

    const uint64 numChunks = GetNumberOfChunks(tupleShape, chunkShape);
    std::vector<uint64> allChunks(numChunks);
    std::iota(allChunks.begin(), allChunks.end(), uint64{0});

    std::string errorOut;
    REQUIRE(codec.deflateSpanIntoChunks(source, allChunks, 0, &errorOut));
    REQUIRE(errorOut.empty());
    native.close();

    const std::vector<std::byte> readBack = SerialReadWhole(filePath, source.size(), H5T_NATIVE_UINT16);
    REQUIRE(readBack == source);
  }

  SECTION("band write (sourceStartTuple != 0) of a dim-0 chunk-row range")
  {
    // 12x8 (tuple), chunk 4x8 -> 3 dim-0 chunk-rows that each span the FULL width, so a band of
    // whole chunk-rows is a contiguous tuple range. Write only chunk-rows 1 and 2 (tuple rows
    // 4..11) from a band-sized source; the oracle reads that region back via a serial hyperslab.
    const std::vector<uint64> tupleShape = {12, 8};
    const std::vector<uint64> componentShape = {1};
    const std::vector<uint64> chunkShape = {4, 8};
    const usize elementSize = sizeof(uint16);
    const usize numComponents = Product(componentShape);

    // Band = chunk-rows 1 and 2 -> tuple rows [4, 12) -> sourceStartTuple = 4 * 8 = 32.
    const std::vector<uint64> bandChunks = {1, 2};
    const uint64 sourceStartTuple = 4ULL * tupleShape[1];
    const uint64 bandTuples = 8ULL * tupleShape[1]; // 8 tuple-rows * 8 cols
    std::vector<uint16> bandValues(bandTuples * numComponents);
    for(usize i = 0; i < bandValues.size(); ++i)
    {
      bandValues[i] = static_cast<uint16>((i * 13 + 5) & 0xFFFF);
    }
    std::vector<std::byte> bandSource(bandValues.size() * elementSize);
    std::memcpy(bandSource.data(), bandValues.data(), bandSource.size());

    // Repeat the two-chunk batch to detect unsafe worker-thread commit routing.
    for(usize iteration = 0; iteration < 64; ++iteration)
    {
      INFO("band-write iteration " << iteration);
      const fs::path filePath = TestFilePath("ParallelChunkCodec_deflate_band.h5");
      CodecDataset native;
      CreateEmptyChunkedDeflateDataset(filePath, tupleShape, componentShape, chunkShape, H5T_NATIVE_UINT16, native);

      ParallelChunkCodec codec(filePath, k_DatasetName, tupleShape, chunkShape, componentShape, elementSize, native.dataset.get(), CodecMemoryType<uint16>());
      REQUIRE(codec.isEligible());

      std::string errorOut;
      REQUIRE(codec.deflateSpanIntoChunks(bandSource, bandChunks, sourceStartTuple, &errorOut));
      REQUIRE(errorOut.empty());

      // Oracle: serial hyperslab read of the band region [rows 4..11, all cols].
      const Extent bandBounds{{4, 0}, {11, 7}};
      const std::vector<std::byte> readBack = SerialReadChunkRegion(native.dataset.get(), bandBounds, componentShape, elementSize, numComponents, H5T_NATIVE_UINT16);
      native.close();

      REQUIRE(readBack == bandSource);
    }
  }

  SECTION("multi-component (componentShape {3}) full-array round-trip")
  {
    const std::vector<uint64> tupleShape = {11, 6};
    const std::vector<uint64> componentShape = {3};
    const std::vector<uint64> chunkShape = {4, 4};
    const usize elementSize = sizeof(float32);
    const usize numElements = Product(tupleShape) * Product(componentShape);

    std::vector<float32> values(numElements);
    for(usize i = 0; i < numElements; ++i)
    {
      values[i] = static_cast<float32>(i) * 1.5f - 7.0f;
    }
    std::vector<std::byte> source(numElements * elementSize);
    std::memcpy(source.data(), values.data(), source.size());

    const fs::path filePath = TestFilePath("ParallelChunkCodec_deflate_vec3.h5");
    CodecDataset native;
    CreateEmptyChunkedDeflateDataset(filePath, tupleShape, componentShape, chunkShape, H5T_NATIVE_FLOAT, native);

    ParallelChunkCodec codec(filePath, k_DatasetName, tupleShape, chunkShape, componentShape, elementSize, native.dataset.get(), CodecMemoryType<float32>());
    REQUIRE(codec.isEligible());

    const uint64 numChunks = GetNumberOfChunks(tupleShape, chunkShape);
    std::vector<uint64> allChunks(numChunks);
    std::iota(allChunks.begin(), allChunks.end(), uint64{0});

    std::string errorOut;
    REQUIRE(codec.deflateSpanIntoChunks(source, allChunks, 0, &errorOut));
    REQUIRE(errorOut.empty());
    native.close();

    const std::vector<std::byte> readBack = SerialReadWhole(filePath, source.size(), H5T_NATIVE_FLOAT);
    REQUIRE(readBack == source);
  }

  SECTION("cross-codec: deflate then inflateChunksIntoSpan equals the source")
  {
    // Write with the deflate path and read with the codec inflate path.
    // The round trip must be byte-identical.
    const std::vector<uint64> tupleShape = {13, 9};
    const std::vector<uint64> componentShape = {2};
    const std::vector<uint64> chunkShape = {5, 5};
    const usize elementSize = sizeof(uint16);
    const usize numElements = Product(tupleShape) * Product(componentShape);

    std::vector<uint16> values(numElements);
    for(usize i = 0; i < numElements; ++i)
    {
      values[i] = static_cast<uint16>((i * 17 + 9) & 0xFFFF);
    }
    std::vector<std::byte> source(numElements * elementSize);
    std::memcpy(source.data(), values.data(), source.size());

    const fs::path filePath = TestFilePath("ParallelChunkCodec_deflate_cross.h5");
    CodecDataset native;
    CreateEmptyChunkedDeflateDataset(filePath, tupleShape, componentShape, chunkShape, H5T_NATIVE_UINT16, native);

    ParallelChunkCodec codec(filePath, k_DatasetName, tupleShape, chunkShape, componentShape, elementSize, native.dataset.get(), CodecMemoryType<uint16>());
    REQUIRE(codec.isEligible());

    const uint64 numChunks = GetNumberOfChunks(tupleShape, chunkShape);
    std::vector<uint64> allChunks(numChunks);
    std::iota(allChunks.begin(), allChunks.end(), uint64{0});

    REQUIRE(codec.deflateSpanIntoChunks(source, allChunks, 0));

    std::vector<std::byte> readBack(source.size());
    codec.inflateChunksIntoSpan(readBack, allChunks);
    native.close();

    REQUIRE(readBack == source);
  }

  SECTION("failure signaling: mis-sized source and out-of-range index return false")
  {
    const std::vector<uint64> tupleShape = {8, 8};
    const std::vector<uint64> componentShape = {1};
    const std::vector<uint64> chunkShape = {4, 4};
    const usize elementSize = sizeof(uint16);
    const usize numElements = Product(tupleShape) * Product(componentShape);

    std::vector<std::byte> source(numElements * elementSize, std::byte{0});

    const fs::path filePath = TestFilePath("ParallelChunkCodec_deflate_fail.h5");
    CodecDataset native;
    CreateEmptyChunkedDeflateDataset(filePath, tupleShape, componentShape, chunkShape, H5T_NATIVE_UINT16, native);

    ParallelChunkCodec codec(filePath, k_DatasetName, tupleShape, chunkShape, componentShape, elementSize, native.dataset.get(), CodecMemoryType<uint16>());
    REQUIRE(codec.isEligible());

    const uint64 numChunks = GetNumberOfChunks(tupleShape, chunkShape);
    std::vector<uint64> allChunks(numChunks);
    std::iota(allChunks.begin(), allChunks.end(), uint64{0});

    // Mis-sized source (one byte short of a whole tuple).
    {
      std::vector<std::byte> shortSource(source.size() - 1, std::byte{0});
      std::string errorOut;
      REQUIRE_FALSE(codec.deflateSpanIntoChunks(shortSource, allChunks, 0, &errorOut));
      REQUIRE_FALSE(errorOut.empty());
    }

    // Out-of-range chunk index.
    {
      std::vector<uint64> badIndices = allChunks;
      badIndices.push_back(numChunks); // one past the last valid index
      std::string errorOut;
      REQUIRE_FALSE(codec.deflateSpanIntoChunks(source, badIndices, 0, &errorOut));
      REQUIRE_FALSE(errorOut.empty());
    }

    native.close();
  }
}

TEST_CASE("ParallelChunkCodec skips deflate only for incompressible chunks", "[ParallelChunkCodec]")
{
  constexpr usize k_ChunkBytes = 256ULL * 1024;
  const std::vector<uint64> tupleShape = {2, k_ChunkBytes};
  const std::vector<uint64> componentShape = {1};
  const std::vector<uint64> chunkShape = {1, k_ChunkBytes};

  std::vector<std::byte> source(2 * k_ChunkBytes, std::byte{0});
  std::mt19937_64 rng(0xD3D0C0DEC0FFEEULL);
  std::uniform_int_distribution<uint32> distribution(0, 255);
  for(usize index = 0; index < k_ChunkBytes; ++index)
  {
    source[index] = static_cast<std::byte>(distribution(rng));
  }

  const fs::path filePath = TestFilePath("ParallelChunkCodec_adaptive_deflate.h5");
  CodecDataset native;
  CreateEmptyChunkedDeflateDataset(filePath, tupleShape, componentShape, chunkShape, H5T_NATIVE_UINT8, native, /*deflateLevel=*/1);

  ParallelChunkCodec codec(filePath, k_DatasetName, tupleShape, chunkShape, componentShape, sizeof(uint8), native.dataset.get(), CodecMemoryType<uint8>());
  REQUIRE(codec.isEligible());

  const std::vector<uint64> allChunks = {0, 1};
  REQUIRE(codec.deflateSpanIntoChunks(source, allChunks));
  REQUIRE(H5Fflush(native.file.get(), H5F_SCOPE_LOCAL) >= 0);

  unsigned int randomFilterMask = 0;
  haddr_t randomAddress = HADDR_UNDEF;
  hsize_t randomStoredSize = 0;
  const std::vector<hsize_t> randomOffset = {0, 0, 0};
  REQUIRE(H5Dget_chunk_info_by_coord(native.dataset.get(), randomOffset.data(), &randomFilterMask, &randomAddress, &randomStoredSize) >= 0);

  unsigned int compressibleFilterMask = 0;
  haddr_t compressibleAddress = HADDR_UNDEF;
  hsize_t compressibleStoredSize = 0;
  const std::vector<hsize_t> compressibleOffset = {1, 0, 0};
  REQUIRE(H5Dget_chunk_info_by_coord(native.dataset.get(), compressibleOffset.data(), &compressibleFilterMask, &compressibleAddress, &compressibleStoredSize) >= 0);

  // A raw chunk is legal in a deflate dataset when filter-mask bit zero records that the
  // filter was skipped. The compressible neighbor must still run deflate and remain smaller.
  REQUIRE((randomFilterMask & 0x1U) != 0U);
  REQUIRE(randomStoredSize == k_ChunkBytes);
  REQUIRE((compressibleFilterMask & 0x1U) == 0U);
  REQUIRE(compressibleStoredSize < k_ChunkBytes);

  std::vector<std::byte> readBack(source.size());
  REQUIRE(H5Dread(native.dataset.get(), H5T_NATIVE_UINT8, H5S_ALL, H5S_ALL, H5P_DEFAULT, readBack.data()) >= 0);
  REQUIRE(readBack == source);
  std::vector<std::byte> boundedReadBack(source.size());
  // The public read stages the selected output beside raw, decoded, and decoder workspace payload.
  const uint64 boundedGrant = source.size() + randomStoredSize + k_ChunkBytes + 128ULL * 1024;
  const auto bounded = codec.readExtentIntoBufferBounded(Extent({0, 0, 0}, {1, k_ChunkBytes - 1, 0}), boundedReadBack, boundedGrant);
  REQUIRE(bounded.valid());
  REQUIRE(bounded.value());
  REQUIRE(boundedReadBack == source);

  native.close();
}

TEST_CASE("ParallelChunkCodec preserves rewritten skipped-deflate metadata for live writable datasets", "[ParallelChunkCodec]")
{
  constexpr usize k_ChunkBytes = 256ULL * 1024;
  const std::vector<uint64> tupleShape = {1, k_ChunkBytes};
  const std::vector<uint64> componentShape = {1};
  const std::vector<uint64>& chunkShape = tupleShape;

  std::vector<std::byte> source(k_ChunkBytes);
  std::mt19937_64 rng(0xA11CE5C0FFEEULL);
  std::uniform_int_distribution<uint32> distribution(0, 255);
  for(std::byte& value : source)
  {
    value = static_cast<std::byte>(distribution(rng));
  }

  const fs::path filePath = TestFilePath("ParallelChunkCodec_live_skipped_deflate.h5");
  CodecDataset native;
  CreateEmptyChunkedDeflateDataset(filePath, tupleShape, componentShape, chunkShape, H5T_NATIVE_UINT8, native, /*deflateLevel=*/1);

  {
    ParallelChunkCodec codec(filePath, k_DatasetName, tupleShape, chunkShape, componentShape, sizeof(uint8), native.dataset.get(), CodecMemoryType<uint8>());
    REQUIRE(codec.isEligible());
    const std::vector<uint64> chunkIndices = {0};
    const std::vector<std::byte> initial(k_ChunkBytes, std::byte{0});
    REQUIRE(codec.deflateSpanIntoChunks(initial, chunkIndices));

    unsigned int initialFilterMask = 0;
    haddr_t initialStoredAddress = HADDR_UNDEF;
    hsize_t initialStoredSize = 0;
    const std::vector<hsize_t> offset = {0, 0, 0};
    REQUIRE(H5Dget_chunk_info_by_coord(native.dataset.get(), offset.data(), &initialFilterMask, &initialStoredAddress, &initialStoredSize) >= 0);
    REQUIRE(initialStoredAddress != HADDR_UNDEF);
    REQUIRE((initialFilterMask & 0x1U) == 0U);
    REQUIRE(initialStoredSize < k_ChunkBytes);

    REQUIRE(codec.deflateSpanIntoChunks(source, chunkIndices));
    unsigned int filterMask = 0;
    haddr_t storedAddress = HADDR_UNDEF;
    hsize_t storedSize = 0;
    REQUIRE(H5Dget_chunk_info_by_coord(native.dataset.get(), offset.data(), &filterMask, &storedAddress, &storedSize) >= 0);
    REQUIRE(storedAddress != HADDR_UNDEF);
    REQUIRE((filterMask & 0x1U) != 0U);
    REQUIRE(storedSize == k_ChunkBytes);

    // The writable dataset remains open and unflushed after replacing a compressed
    // chunk with skipped-deflate bytes. The metadata filter mask is authoritative even
    // if the raw-read API reports a stale mask for this live chunk.
    REQUIRE(codec.inflateChunk(0) == source);
    std::vector<std::byte> boundedReadBack(source.size());
    const auto bounded = codec.readExtentIntoBufferBounded(Extent({0, 0, 0}, {0, k_ChunkBytes - 1, 0}), boundedReadBack, 1024ULL * 1024);
    REQUIRE(bounded.valid());
    REQUIRE(bounded.value());
    REQUIRE(boundedReadBack == source);
  }
}

TEST_CASE("ParallelChunkCodec per-chunk compress + write primitives", "[ParallelChunkCodec]")
{
  SECTION("compressNominalChunk then writeCompressedChunk round-trips one interior chunk")
  {
    // Compress one interior 4 by 4 chunk with the public primitive.
    // Store it with the write primitive and compare a serial read with the nominal bytes.
    const std::vector<uint64> tupleShape = {8, 8};
    const std::vector<uint64> componentShape = {1};
    const std::vector<uint64> chunkShape = {4, 4};
    const usize elementSize = sizeof(uint16);
    const usize numComponents = Product(componentShape);
    const usize chunkTuples = Product(chunkShape);
    const usize nominalElements = chunkTuples * numComponents;

    std::vector<uint16> nominalValues(nominalElements);
    for(usize i = 0; i < nominalElements; ++i)
    {
      nominalValues[i] = static_cast<uint16>((i * 23 + 7) & 0xFFFF);
    }
    std::vector<std::byte> nominalBytes(nominalElements * elementSize);
    std::memcpy(nominalBytes.data(), nominalValues.data(), nominalBytes.size());

    const fs::path filePath = TestFilePath("ParallelChunkCodec_primitives.h5");
    CodecDataset native;
    CreateEmptyChunkedDeflateDataset(filePath, tupleShape, componentShape, chunkShape, H5T_NATIVE_UINT16, native);

    ParallelChunkCodec codec(filePath, k_DatasetName, tupleShape, chunkShape, componentShape, elementSize, native.dataset.get(), CodecMemoryType<uint16>());
    REQUIRE(codec.isEligible());

    // Chunk 1 is interior, so its nominal and clamped layouts are identical.
    const uint64 targetChunk = 1;
    std::string errorOut;
    const std::vector<std::byte> compressed = codec.compressNominalChunk(targetChunk, nominalBytes, &errorOut);
    REQUIRE_FALSE(compressed.empty());
    REQUIRE(errorOut.empty());

    REQUIRE(codec.writeCompressedChunk(targetChunk, compressed, &errorOut));
    REQUIRE(errorOut.empty());

    const Extent bounds = GetChunkBounds(targetChunk, tupleShape, chunkShape);
    const std::vector<std::byte> readBack = SerialReadChunkRegion(native.dataset.get(), bounds, componentShape, elementSize, numComponents, H5T_NATIVE_UINT16);
    native.close();

    REQUIRE(readBack == nominalBytes);
  }

  SECTION("writeCompressedChunk on a closed dataset handle reports the failure")
  {
    // A closed dataset handle must make H5Dwrite_chunk fail and populate errorOut.
    const std::vector<uint64> tupleShape = {8, 8};
    const std::vector<uint64> componentShape = {1};
    const std::vector<uint64> chunkShape = {4, 4};
    const usize elementSize = sizeof(uint16);
    const usize nominalElements = Product(chunkShape) * Product(componentShape);

    std::vector<std::byte> nominalBytes(nominalElements * elementSize, std::byte{0});

    const fs::path filePath = TestFilePath("ParallelChunkCodec_primitives_fail.h5");
    CodecDataset native;
    CreateEmptyChunkedDeflateDataset(filePath, tupleShape, componentShape, chunkShape, H5T_NATIVE_UINT16, native);

    ParallelChunkCodec codec(filePath, k_DatasetName, tupleShape, chunkShape, componentShape, elementSize, native.dataset.get(), CodecMemoryType<uint16>());
    REQUIRE(codec.isEligible());

    std::string compressError;
    const std::vector<std::byte> compressed = codec.compressNominalChunk(0, nominalBytes, &compressError);
    REQUIRE_FALSE(compressed.empty());
    REQUIRE(compressError.empty());

    // Invalidate the handle the codec captured, so the leaf H5Dwrite_chunk fails.
    native.close();

    std::string writeError;
    REQUIRE_FALSE(codec.writeCompressedChunk(0, compressed, &writeError));
    REQUIRE_FALSE(writeError.empty());
  }
}

TEST_CASE("H5DatasetIO::readIntoSpan routes compressed chunked reads through the parallel codec", "[H5DatasetIO][ParallelChunkCodec]")
{
  using namespace nx::core::hdf5;

  SECTION("eligible: H5DatasetIO write path (compression level > 0) round-trips through the codec branch")
  {
    // This dataset exceeds the small-array threshold and uses the compressed chunk path.
    // Its dimensions produce multiple chunks and an edge chunk under the writer policy.
    const std::vector<usize> dims = {64, 999};
    const usize numElements = std::accumulate(dims.begin(), dims.end(), usize{1}, std::multiplies<>());

    std::vector<uint32> source(numElements);
    for(usize i = 0; i < numElements; ++i)
    {
      source[i] = static_cast<uint32>(i * 2654435761u + 1013904223u);
    }

    const fs::path filePath = TestFilePath("H5DatasetIO_codec_uint32.h5");
    {
      auto fileWriter = H5FileIO::WriteFile(filePath);
      REQUIRE(fileWriter.isValid());
      H5DatasetIO dataset = fileWriter.createDataset(k_DatasetName);
      dataset.setCompressionLevel(5);
      const Result<> writeResult = dataset.writeSpan<uint32>(dims, nonstd::span<const uint32>(source.data(), source.size()));
      REQUIRE(writeResult.valid());
    }

    auto fileReader = H5FileIO::ReadFile(filePath);
    REQUIRE(fileReader.isValid());
    H5DatasetIO dataset = fileReader.openDataset(k_DatasetName);
    // Confirm the write produced a real chunked dataset (otherwise the read would not exercise the
    // codec branch at all and this test would prove nothing).
    REQUIRE_FALSE(dataset.getChunkDimensions().empty());

    std::vector<uint32> readBack(numElements, 0u);
    const Result<> readResult = dataset.readIntoSpan<uint32>(nonstd::span<uint32>(readBack.data(), readBack.size()));
    REQUIRE(readResult.valid());
    REQUIRE(readBack == source);
  }

  SECTION("eligible: bool dataset round-trips through the codec branch via the H5_BOOL_TYPE delegation")
  {
    const std::vector<usize> dims = {64, 999};
    const usize numElements = std::accumulate(dims.begin(), dims.end(), usize{1}, std::multiplies<>());

    // std::vector<bool> is bit-packed and has no contiguous bool buffer for a nonstd::span<bool>,
    // so the known source and read-back buffers are real bool[] arrays.
    auto source = std::make_unique<bool[]>(numElements);
    for(usize i = 0; i < numElements; ++i)
    {
      source[i] = ((i * 7 + 1) % 3 == 0);
    }

    const fs::path filePath = TestFilePath("H5DatasetIO_codec_bool.h5");
    {
      auto fileWriter = H5FileIO::WriteFile(filePath);
      REQUIRE(fileWriter.isValid());
      H5DatasetIO dataset = fileWriter.createDataset(k_DatasetName);
      dataset.setCompressionLevel(5);
      const Result<> writeResult = dataset.writeSpan<bool>(dims, nonstd::span<const bool>(source.get(), numElements));
      REQUIRE(writeResult.valid());
    }

    auto fileReader = H5FileIO::ReadFile(filePath);
    REQUIRE(fileReader.isValid());
    H5DatasetIO dataset = fileReader.openDataset(k_DatasetName);
    REQUIRE_FALSE(dataset.getChunkDimensions().empty());

    auto readBack = std::make_unique<bool[]>(numElements);
    const Result<> readResult = dataset.readIntoSpan<bool>(nonstd::span<bool>(readBack.get(), numElements));
    REQUIRE(readResult.valid());
    bool allMatch = true;
    for(usize i = 0; i < numElements; ++i)
    {
      allMatch = allMatch && (readBack[i] == source[i]);
    }
    REQUIRE(allMatch);
  }

  SECTION("eligible edge-chunk (raw-API chunked + deflate) reads byte-identically via the codec branch")
  {
    // A controlled multi-chunk geometry with an edge chunk: 10 x 7 uint16, chunk 4 x 4 -> 3 x 2
    // chunks, last row/col clamped. Built with the raw HDF5 API so the chunk shape is exact.
    const std::vector<uint64> dims = {10, 7};
    const std::vector<uint64> chunkShape = {4, 4};
    const usize numElements = Product(dims);
    const usize elementSize = sizeof(uint16);

    std::vector<uint16> source(numElements);
    for(usize i = 0; i < numElements; ++i)
    {
      source[i] = static_cast<uint16>((i * 11 + 5) & 0xFFFF);
    }
    std::vector<std::byte> bytes(numElements * elementSize);
    std::memcpy(bytes.data(), source.data(), bytes.size());

    const fs::path filePath = TestFilePath("H5DatasetIO_codec_edge_uint16.h5");
    CreateChunkedDeflateDataset(filePath, dims, {1}, chunkShape, H5T_NATIVE_UINT16, bytes);

    auto fileReader = H5FileIO::ReadFile(filePath);
    REQUIRE(fileReader.isValid());
    H5DatasetIO dataset = fileReader.openDataset(k_DatasetName);
    REQUIRE_FALSE(dataset.getChunkDimensions().empty());

    std::vector<uint16> readBack(numElements, 0u);
    const Result<> readResult = dataset.readIntoSpan<uint16>(nonstd::span<uint16>(readBack.data(), readBack.size()));
    REQUIRE(readResult.valid());
    REQUIRE(readBack == source);
  }

  SECTION("ineligible: shuffle + deflate (multi-filter) reads correctly via the serial fallback")
  {
    const std::vector<uint64> dims = {10, 7};
    const std::vector<uint64> chunkShape = {4, 4};
    const usize numElements = Product(dims);
    const usize elementSize = sizeof(uint16);

    std::vector<uint16> source(numElements);
    for(usize i = 0; i < numElements; ++i)
    {
      source[i] = static_cast<uint16>((i * 13 + 7) & 0xFFFF);
    }
    std::vector<std::byte> bytes(numElements * elementSize);
    std::memcpy(bytes.data(), source.data(), bytes.size());

    const fs::path filePath = TestFilePath("H5DatasetIO_serial_shuffle.h5");
    CreateShuffleDeflateDataset(filePath, dims, chunkShape, H5T_NATIVE_UINT16, bytes);

    auto fileReader = H5FileIO::ReadFile(filePath);
    REQUIRE(fileReader.isValid());
    H5DatasetIO dataset = fileReader.openDataset(k_DatasetName);
    // The dataset IS chunked, but the multi-filter pipeline makes the codec ineligible, so the read
    // must take the serial fallback and still be correct.
    REQUIRE_FALSE(dataset.getChunkDimensions().empty());

    std::vector<uint16> readBack(numElements, 0u);
    const Result<> readResult = dataset.readIntoSpan<uint16>(nonstd::span<uint16>(readBack.data(), readBack.size()));
    REQUIRE(readResult.valid());
    REQUIRE(readBack == source);
  }

  SECTION("ineligible: contiguous (unchunked) dataset reads correctly via the serial fallback")
  {
    const std::vector<uint64> dims = {10, 7};
    const usize numElements = Product(dims);
    const usize elementSize = sizeof(float32);

    std::vector<float32> source(numElements);
    for(usize i = 0; i < numElements; ++i)
    {
      source[i] = static_cast<float32>(i) * 0.25f - 3.0f;
    }
    std::vector<std::byte> bytes(numElements * elementSize);
    std::memcpy(bytes.data(), source.data(), bytes.size());

    const fs::path filePath = TestFilePath("H5DatasetIO_serial_contiguous.h5");
    CreateContiguousDataset(filePath, dims, H5T_NATIVE_FLOAT, bytes);

    auto fileReader = H5FileIO::ReadFile(filePath);
    REQUIRE(fileReader.isValid());
    H5DatasetIO dataset = fileReader.openDataset(k_DatasetName);
    // No chunk dimensions -> the codec branch is skipped entirely; the serial path must be correct.
    REQUIRE(dataset.getChunkDimensions().empty());

    std::vector<float32> readBack(numElements, 0.0f);
    const Result<> readResult = dataset.readIntoSpan<float32>(nonstd::span<float32>(readBack.data(), readBack.size()));
    REQUIRE(readResult.valid());
    REQUIRE(readBack == source);
  }
}

TEST_CASE("H5DatasetIO::writeSpan routes compressed chunked writes through the parallel codec", "[H5DatasetIO][ParallelChunkCodec]")
{
  using namespace nx::core::hdf5;

  // The writer regime the in-core write path uses to pick the on-disk chunk shape.
  const ChunkShapeOptions kWriterRegime{.target_bytes = k_TargetChunkBytes, .regime = ChunkShapeRegime::BundleOuterSlabs};

  SECTION("eligible: single-chunk compressed write (level > 0) round-trips and writes the policy chunk shape")
  {
    // This 999 KiB array is above the small-array threshold and below the target chunk size.
    // BundleOuterSlabs therefore stores it in one chunk and exercises single-chunk gather and write.
    const std::vector<usize> dims = {64, 999};
    const usize numElements = std::accumulate(dims.begin(), dims.end(), usize{1}, std::multiplies<>());

    // Known source oracle (compared against directly, not via the codec).
    std::vector<uint32> source(numElements);
    for(usize i = 0; i < numElements; ++i)
    {
      source[i] = static_cast<uint32>(i * 2654435761u + 1013904223u);
    }

    const fs::path filePath = TestFilePath("H5DatasetIO_write_codec_uint32.h5");
    {
      auto fileWriter = H5FileIO::WriteFile(filePath);
      REQUIRE(fileWriter.isValid());
      H5DatasetIO dataset = fileWriter.createDataset(k_DatasetName);
      dataset.setCompressionLevel(5);
      const Result<> writeResult = dataset.writeSpan<uint32>(dims, nonstd::span<const uint32>(source.data(), source.size()));
      REQUIRE(writeResult.valid());
    }

    auto fileReader = H5FileIO::ReadFile(filePath);
    REQUIRE(fileReader.isValid());
    H5DatasetIO dataset = fileReader.openDataset(k_DatasetName);

    // The on-disk chunk shape must match the shared writer policy.
    // This proves that the write used chunked deflate rather than contiguous fallback.
    const std::vector<usize> onDiskChunk = dataset.getChunkDimensions();
    REQUIRE_FALSE(onDiskChunk.empty());
    const ShapeType expectedChunk = ComputeChunkShape(ShapeType(dims.begin(), dims.end()), /*numComponents=*/1, sizeof(uint32), kWriterRegime);
    REQUIRE(ShapeType(onDiskChunk.begin(), onDiskChunk.end()) == expectedChunk);

    std::vector<uint32> readBack(numElements, 0u);
    const Result<> readResult = dataset.readIntoSpan<uint32>(nonstd::span<uint32>(readBack.data(), readBack.size()));
    REQUIRE(readResult.valid());
    REQUIRE(readBack == source);
  }

  SECTION("eligible: multi-chunk + edge-chunk compressed write round-trips byte-identically")
  {
    // This 20 MiB dataset produces 20 policy chunks.
    // The final chunk has 12 rows instead of the nominal 52 rows.
    // This case exercises parallel scatter and edge-chunk padding.
    const std::vector<usize> dims = {1000, 5000};
    const usize numElements = std::accumulate(dims.begin(), dims.end(), usize{1}, std::multiplies<>());

    // Known source oracle: value == flat index (modulo 2^32). Compared against directly.
    std::vector<uint32> source(numElements);
    for(usize i = 0; i < numElements; ++i)
    {
      source[i] = static_cast<uint32>(i);
    }

    const fs::path filePath = TestFilePath("H5DatasetIO_write_codec_multichunk_uint32.h5");
    {
      auto fileWriter = H5FileIO::WriteFile(filePath);
      REQUIRE(fileWriter.isValid());
      H5DatasetIO dataset = fileWriter.createDataset(k_DatasetName);
      dataset.setCompressionLevel(5);
      const Result<> writeResult = dataset.writeSpan<uint32>(dims, nonstd::span<const uint32>(source.data(), source.size()));
      REQUIRE(writeResult.valid());
    }

    auto fileReader = H5FileIO::ReadFile(filePath);
    REQUIRE(fileReader.isValid());
    H5DatasetIO dataset = fileReader.openDataset(k_DatasetName);

    const std::vector<usize> onDiskChunk = dataset.getChunkDimensions();
    REQUIRE_FALSE(onDiskChunk.empty());
    const ShapeType expectedChunk = ComputeChunkShape(ShapeType(dims.begin(), dims.end()), /*numComponents=*/1, sizeof(uint32), kWriterRegime);
    REQUIRE(ShapeType(onDiskChunk.begin(), onDiskChunk.end()) == expectedChunk);

    // Require multiple chunks and a non-divisible outer extent.
    // These checks keep this test on the parallel edge-chunk path.
    const std::vector<uint64> chunkU64(onDiskChunk.begin(), onDiskChunk.end());
    const std::vector<uint64> dimsU64(dims.begin(), dims.end());
    REQUIRE(GetNumberOfChunks(dimsU64, chunkU64) > 1);
    REQUIRE(dimsU64[0] % chunkU64[0] != 0); // edge chunk exists along the banded outer dimension

    std::vector<uint32> readBack(numElements, 0u);
    const Result<> readResult = dataset.readIntoSpan<uint32>(nonstd::span<uint32>(readBack.data(), readBack.size()));
    REQUIRE(readResult.valid());
    REQUIRE(readBack == source);
  }

  SECTION("eligible: multi-component (Nx3) compressed write round-trips byte-identically")
  {
    // The common real path: DataStore::writeHdf5 passes dims = tupleShape ++ componentShape, so
    // every Nx3 / Nx2 array save reaches writeSpan with a trailing component dim. 90000 x 3
    // float32 (~1.03 MiB) bands the outer dim: chunk = [87381, 3] (87381 * 3 * 4 = ~1.0 MiB).
    // 90000 / 87381 = 1 r 2619, so there are 2 chunks and the last is a clamped EDGE chunk. This
    // covers both the multi-chunk write of a component-shaped dataset and the codec's
    // componentShape={} fold (writeSpan models the full dataspace dims as one flat tuple space).
    const std::vector<usize> dims = {90000, 3};
    const usize numElements = std::accumulate(dims.begin(), dims.end(), usize{1}, std::multiplies<>());

    std::vector<float32> source(numElements);
    for(usize i = 0; i < numElements; ++i)
    {
      source[i] = static_cast<float32>(i) * 0.125f - 7.0f;
    }

    const fs::path filePath = TestFilePath("H5DatasetIO_write_codec_multicomp_float.h5");
    {
      auto fileWriter = H5FileIO::WriteFile(filePath);
      REQUIRE(fileWriter.isValid());
      H5DatasetIO dataset = fileWriter.createDataset(k_DatasetName);
      dataset.setCompressionLevel(5);
      const Result<> writeResult = dataset.writeSpan<float32>(dims, nonstd::span<const float32>(source.data(), source.size()));
      REQUIRE(writeResult.valid());
    }

    auto fileReader = H5FileIO::ReadFile(filePath);
    REQUIRE(fileReader.isValid());
    H5DatasetIO dataset = fileReader.openDataset(k_DatasetName);

    const std::vector<usize> onDiskChunk = dataset.getChunkDimensions();
    REQUIRE_FALSE(onDiskChunk.empty());
    const ShapeType expectedChunk = ComputeChunkShape(ShapeType(dims.begin(), dims.end()), /*numComponents=*/1, sizeof(float32), kWriterRegime);
    REQUIRE(ShapeType(onDiskChunk.begin(), onDiskChunk.end()) == expectedChunk);

    const std::vector<uint64> chunkU64(onDiskChunk.begin(), onDiskChunk.end());
    const std::vector<uint64> dimsU64(dims.begin(), dims.end());
    REQUIRE(GetNumberOfChunks(dimsU64, chunkU64) > 1);
    REQUIRE(dimsU64[0] % chunkU64[0] != 0); // edge chunk exists along the banded outer dimension

    std::vector<float32> readBack(numElements, 0.0f);
    const Result<> readResult = dataset.readIntoSpan<float32>(nonstd::span<float32>(readBack.data(), readBack.size()));
    REQUIRE(readResult.valid());
    REQUIRE(readBack == source);
  }

  SECTION("eligible: bool write round-trips through the H5_BOOL_TYPE deflate delegation")
  {
    const std::vector<usize> dims = {64, 999};
    const usize numElements = std::accumulate(dims.begin(), dims.end(), usize{1}, std::multiplies<>());

    // std::vector<bool> is bit-packed and has no contiguous bool buffer for a nonstd::span<bool>,
    // so the known source and read-back buffers are real bool[] arrays.
    auto source = std::make_unique<bool[]>(numElements);
    for(usize i = 0; i < numElements; ++i)
    {
      source[i] = ((i * 7 + 1) % 3 == 0);
    }

    const fs::path filePath = TestFilePath("H5DatasetIO_write_codec_bool.h5");
    {
      auto fileWriter = H5FileIO::WriteFile(filePath);
      REQUIRE(fileWriter.isValid());
      H5DatasetIO dataset = fileWriter.createDataset(k_DatasetName);
      dataset.setCompressionLevel(5);
      const Result<> writeResult = dataset.writeSpan<bool>(dims, nonstd::span<const bool>(source.get(), numElements));
      REQUIRE(writeResult.valid());
    }

    auto fileReader = H5FileIO::ReadFile(filePath);
    REQUIRE(fileReader.isValid());
    H5DatasetIO dataset = fileReader.openDataset(k_DatasetName);

    // bool is stored as H5_BOOL_TYPE on disk; the policy shape uses that element size.
    const std::vector<usize> onDiskChunk = dataset.getChunkDimensions();
    REQUIRE_FALSE(onDiskChunk.empty());
    const ShapeType expectedChunk = ComputeChunkShape(ShapeType(dims.begin(), dims.end()), /*numComponents=*/1, sizeof(H5_BOOL_TYPE), kWriterRegime);
    REQUIRE(ShapeType(onDiskChunk.begin(), onDiskChunk.end()) == expectedChunk);

    auto readBack = std::make_unique<bool[]>(numElements);
    const Result<> readResult = dataset.readIntoSpan<bool>(nonstd::span<bool>(readBack.get(), numElements));
    REQUIRE(readResult.valid());
    bool allMatch = true;
    for(usize i = 0; i < numElements; ++i)
    {
      allMatch = allMatch && (readBack[i] == source[i]);
    }
    REQUIRE(allMatch);
  }

  // H5DatasetIO writeSpan creates either eligible compressed chunks or contiguous data.
  // The sections below verify the contiguous serial fallback.
  SECTION("ineligible: uncompressed write (level 0 -> contiguous) round-trips via the serial path")
  {
    const std::vector<usize> dims = {64, 999};
    const usize numElements = std::accumulate(dims.begin(), dims.end(), usize{1}, std::multiplies<>());

    std::vector<uint32> source(numElements);
    for(usize i = 0; i < numElements; ++i)
    {
      source[i] = static_cast<uint32>(i * 40503u + 7u);
    }

    const fs::path filePath = TestFilePath("H5DatasetIO_write_serial_uncompressed.h5");
    {
      auto fileWriter = H5FileIO::WriteFile(filePath);
      REQUIRE(fileWriter.isValid());
      H5DatasetIO dataset = fileWriter.createDataset(k_DatasetName);
      // Compression level 0 -> the DCPL falls through to contiguous, so writeSpan takes the
      // serial H5Dwrite backstop (the codec branch is skipped because there are no chunks).
      const Result<> writeResult = dataset.writeSpan<uint32>(dims, nonstd::span<const uint32>(source.data(), source.size()));
      REQUIRE(writeResult.valid());
    }

    auto fileReader = H5FileIO::ReadFile(filePath);
    REQUIRE(fileReader.isValid());
    H5DatasetIO dataset = fileReader.openDataset(k_DatasetName);
    // No compression requested -> contiguous layout -> no chunk dimensions.
    REQUIRE(dataset.getChunkDimensions().empty());

    std::vector<uint32> readBack(numElements, 0u);
    const Result<> readResult = dataset.readIntoSpan<uint32>(nonstd::span<uint32>(readBack.data(), readBack.size()));
    REQUIRE(readResult.valid());
    REQUIRE(readBack == source);
  }

  SECTION("ineligible: small compressed write (below the threshold -> contiguous) round-trips via the serial path")
  {
    // Below k_SmallArrayThresholdBytes (16 KiB): the DCPL bypasses chunking even with a
    // compression level set, so the write takes the serial contiguous path.
    const std::vector<usize> dims = {8, 8};
    const usize numElements = std::accumulate(dims.begin(), dims.end(), usize{1}, std::multiplies<>());

    std::vector<float32> source(numElements);
    for(usize i = 0; i < numElements; ++i)
    {
      source[i] = static_cast<float32>(i) * 0.5f - 2.0f;
    }

    const fs::path filePath = TestFilePath("H5DatasetIO_write_serial_small.h5");
    {
      auto fileWriter = H5FileIO::WriteFile(filePath);
      REQUIRE(fileWriter.isValid());
      H5DatasetIO dataset = fileWriter.createDataset(k_DatasetName);
      dataset.setCompressionLevel(5);
      const Result<> writeResult = dataset.writeSpan<float32>(dims, nonstd::span<const float32>(source.data(), source.size()));
      REQUIRE(writeResult.valid());
    }

    auto fileReader = H5FileIO::ReadFile(filePath);
    REQUIRE(fileReader.isValid());
    H5DatasetIO dataset = fileReader.openDataset(k_DatasetName);
    REQUIRE(dataset.getChunkDimensions().empty());

    std::vector<float32> readBack(numElements, 0.0f);
    const Result<> readResult = dataset.readIntoSpan<float32>(nonstd::span<float32>(readBack.data(), readBack.size()));
    REQUIRE(readResult.valid());
    REQUIRE(readBack == source);
  }
}

// This hidden benchmark compares end-to-end H5DatasetIO::writeSpan with a serial HDF5 write.
// Both paths use the same chunk shape and deflate level.
// The codec-written file must read back byte-identically through H5DatasetIO.
// The leading-dot tag excludes the benchmark from normal CTest runs.
TEST_CASE("H5DatasetIO::writeSpan in-core write benchmark: codec vs serial", "[.][benchmark]")
{
  using namespace nx::core::hdf5;
  using ClockType = std::chrono::steady_clock;

  // Match the regime the in-core write path uses to choose the on-disk chunk shape.
  const ChunkShapeOptions kWriterRegime{.target_bytes = k_TargetChunkBytes, .regime = ChunkShapeRegime::BundleOuterSlabs};
  const int kDeflateLevel = 5;

  WARN("ParallelChunkCodec write benchmark — hardware_concurrency = " << std::thread::hardware_concurrency());

  // These single-component float32 cases span approximately 4M, 17M, and 67M elements.
  // Each case produces multiple chunks and a clamped edge chunk.
  struct Case
  {
    std::vector<usize> dims;
    const char* label;
  };
  const std::vector<Case> cases = {
      {.dims = {4096, 1024}, .label = "~4.2M float32 (16 MiB)"},
      {.dims = {4096, 4096}, .label = "~16.8M float32 (64 MiB)"},
      {.dims = {8192, 8192}, .label = "~67.1M float32 (256 MiB)"},
  };

  for(const Case& testCase : cases)
  {
    const std::vector<usize>& dims = testCase.dims;
    const usize numElements = std::accumulate(dims.begin(), dims.end(), usize{1}, std::multiplies<>());

    // Repeat a deterministic high-entropy block so the data is compressible without reducing the
    // codec workload to an all-zero fast case. The repeated block also keeps the incompressibility
    // probe from bypassing deflate, so this benchmark measures the parallel compression path.
    std::vector<float32> source(numElements);
    {
      constexpr usize k_PatternElements = 256;
      std::mt19937_64 rng(0x9E3779B97F4A7C15ull);
      std::uniform_int_distribution<uint32> dist(0u, 0xFFFFFFFFu);
      std::vector<uint32> pattern(k_PatternElements);
      for(uint32& bits : pattern)
      {
        bits = dist(rng);
      }
      for(usize i = 0; i < numElements; ++i)
      {
        const uint32 bits = pattern[i % pattern.size()];
        std::memcpy(&source[i], &bits, sizeof(float32)); // Preserve the pattern's exact bits.
      }
    }
    const usize sourceBytes = numElements * sizeof(float32);

    // The on-disk chunk shape both paths use (exactly what writeSpan would pick for these dims).
    const ShapeType chunkShape = ComputeChunkShape(ShapeType(dims.begin(), dims.end()), /*numComponents=*/1, sizeof(float32), kWriterRegime);
    const std::vector<uint64> dimsU64(dims.begin(), dims.end());
    const std::vector<uint64> chunkU64(chunkShape.begin(), chunkShape.end());
    const uint64 numChunks = GetNumberOfChunks(dimsU64, chunkU64);

    // -------- Serial baseline: one H5Dwrite into a chunked+deflate dataset of that chunk shape ----
    const fs::path serialPath = TestFilePath("bench_write_serial.h5");
    double serialMs = 0.0;
    {
      std::vector<hsize_t> hDims(dimsU64.begin(), dimsU64.end());
      std::vector<hsize_t> hChunk(chunkU64.begin(), chunkU64.end());
      const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
      FileIdHandle file{H5Fcreate(serialPath.string().c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT)};
      REQUIRE(file.isValid());
      DataspaceIdHandle space{H5Screate_simple(static_cast<int>(hDims.size()), hDims.data(), nullptr)};
      PropertyListIdHandle dcpl{H5Pcreate(H5P_DATASET_CREATE)};
      REQUIRE(H5Pset_chunk(dcpl.get(), static_cast<int>(hChunk.size()), hChunk.data()) >= 0);
      REQUIRE(H5Pset_deflate(dcpl.get(), static_cast<unsigned int>(kDeflateLevel)) >= 0);
      DatasetIdHandle dataset{H5Dcreate(file.get(), k_DatasetName.c_str(), H5T_NATIVE_FLOAT, space.get(), H5P_DEFAULT, dcpl.get(), H5P_DEFAULT)};
      REQUIRE(dataset.isValid());

      const auto t0 = ClockType::now();
      REQUIRE(H5Dwrite(dataset.get(), H5T_NATIVE_FLOAT, H5S_ALL, H5S_ALL, H5P_DEFAULT, source.data()) >= 0);
      const auto t1 = ClockType::now();
      serialMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    }

    // -------- Codec path: H5DatasetIO::writeSpan at level 5 (production routes through the codec) ----
    const fs::path codecPath = TestFilePath("bench_write_codec.h5");
    double codecMs = 0.0;
    {
      auto fileWriter = H5FileIO::WriteFile(codecPath);
      REQUIRE(fileWriter.isValid());
      H5DatasetIO dataset = fileWriter.createDataset(k_DatasetName);
      dataset.setCompressionLevel(kDeflateLevel);

      const auto t0 = ClockType::now();
      const Result<> writeResult = dataset.writeSpan<float32>(dims, nonstd::span<const float32>(source.data(), source.size()));
      const auto t1 = ClockType::now();
      codecMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
      REQUIRE(writeResult.valid());
    }
    const uintmax_t codecFileBytes = fs::file_size(codecPath);
    REQUIRE(codecFileBytes < sourceBytes);

    // Prove the codec actually wrote the policy chunk shape (i.e. it did NOT silently fall back to
    // the serial backstop, which would make the A/B compare two serial writes).
    double codecReadMs = 0.0;
    {
      auto fileReader = H5FileIO::ReadFile(codecPath);
      REQUIRE(fileReader.isValid());
      H5DatasetIO dataset = fileReader.openDataset(k_DatasetName);
      const std::vector<usize> onDiskChunk = dataset.getChunkDimensions();
      REQUIRE_FALSE(onDiskChunk.empty());
      REQUIRE(ShapeType(onDiskChunk.begin(), onDiskChunk.end()) == chunkShape);

      // Byte-identical read-back of the codec-written file through the normal serial read API.
      std::vector<float32> readBack(numElements, 0.0f);
      const auto t0 = ClockType::now();
      const Result<> readResult = dataset.readIntoSpan<float32>(nonstd::span<float32>(readBack.data(), readBack.size()));
      const auto t1 = ClockType::now();
      codecReadMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
      REQUIRE(readResult.valid());
      REQUIRE(std::memcmp(readBack.data(), source.data(), sourceBytes) == 0);
    }

    // -------- Contiguous path: compression level 0 must bypass the codec entirely -----------------
    const fs::path contiguousPath = TestFilePath("bench_write_contiguous.h5");
    double contiguousWriteMs = 0.0;
    {
      auto fileWriter = H5FileIO::WriteFile(contiguousPath);
      REQUIRE(fileWriter.isValid());
      H5DatasetIO dataset = fileWriter.createDataset(k_DatasetName);
      dataset.setCompressionLevel(0);

      const auto t0 = ClockType::now();
      const Result<> writeResult = dataset.writeSpan<float32>(dims, nonstd::span<const float32>(source.data(), source.size()));
      const auto t1 = ClockType::now();
      contiguousWriteMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
      REQUIRE(writeResult.valid());
    }

    double contiguousReadMs = 0.0;
    {
      auto fileReader = H5FileIO::ReadFile(contiguousPath);
      REQUIRE(fileReader.isValid());
      H5DatasetIO dataset = fileReader.openDataset(k_DatasetName);
      REQUIRE(dataset.getChunkDimensions().empty());

      std::vector<float32> readBack(numElements, 0.0f);
      const auto t0 = ClockType::now();
      const Result<> readResult = dataset.readIntoSpan<float32>(nonstd::span<float32>(readBack.data(), readBack.size()));
      const auto t1 = ClockType::now();
      contiguousReadMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
      REQUIRE(readResult.valid());
      REQUIRE(std::memcmp(readBack.data(), source.data(), sourceBytes) == 0);
    }

    const double speedup = (codecMs > 0.0) ? (serialMs / codecMs) : 0.0;
    const double compressionRatio = static_cast<double>(codecFileBytes) / static_cast<double>(sourceBytes);
    WARN("WRITE " << testCase.label << " | chunks=" << numChunks << " chunkShape=[" << chunkU64[0] << "," << chunkU64[1] << "]"
                  << " | serial H5Dwrite=" << serialMs << " ms"
                  << " | codec writeSpan=" << codecMs << " ms"
                  << " | codec readIntoSpan=" << codecReadMs << " ms"
                  << " | contiguous write=" << contiguousWriteMs << " ms"
                  << " | contiguous read=" << contiguousReadMs << " ms"
                  << " | file/source=" << compressionRatio << " | speedup=" << speedup << "x");
  }
}

// ParallelLoadChunks is a pure threads/callables engine: these cases exercise its partition,
// per-chunk skip policy, and error-propagation contract WITHOUT any HDF5 dependency.
TEST_CASE("ParallelChunkCodec: ParallelLoadChunks fills every slot", "[ParallelLoadChunks]")
{
  const std::vector<uint64> chunkIndices = {0, 1, 2, 3, 4};
  std::vector<uint64> results(chunkIndices.size(), 0);

  ParallelLoadChunks<uint64>(
      nonstd::span<const uint64>(chunkIndices.data(), chunkIndices.size()), [](uint64 chunkIndex) -> uint64 { return chunkIndex * 10; },
      [&results](usize localIndex, uint64 value) { results[localIndex] = value; });

  REQUIRE(results == std::vector<uint64>{0, 10, 20, 30, 40});
}

TEST_CASE("ParallelChunkCodec: ParallelLoadChunks dispatches concurrent loader work", "[ParallelLoadChunks]")
{
  constexpr usize k_ChunkCount = 64;
  std::vector<uint64> chunkIndices(k_ChunkCount);
  std::iota(chunkIndices.begin(), chunkIndices.end(), uint64{0});
  std::atomic<usize> activeLoaders = 0;
  std::atomic<usize> maximumActiveLoaders = 0;

  ParallelLoadChunks<uint64>(
      nonstd::span<const uint64>(chunkIndices.data(), chunkIndices.size()),
      [&activeLoaders, &maximumActiveLoaders](uint64 chunkIndex) -> uint64 {
        const usize active = activeLoaders.fetch_add(1, std::memory_order_relaxed) + 1;
        usize observedMaximum = maximumActiveLoaders.load(std::memory_order_relaxed);
        while(observedMaximum < active && !maximumActiveLoaders.compare_exchange_weak(observedMaximum, active, std::memory_order_relaxed))
        {
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        activeLoaders.fetch_sub(1, std::memory_order_relaxed);
        return chunkIndex;
      },
      [](usize, uint64) {});

#ifdef SIMPLNX_ENABLE_MULTICORE
  if(tbb::global_control::active_value(tbb::global_control::max_allowed_parallelism) > 1)
  {
    REQUIRE(maximumActiveLoaders.load(std::memory_order_relaxed) > 1);
  }
  else
#endif
  {
    REQUIRE(maximumActiveLoaders.load(std::memory_order_relaxed) == 1);
  }
}

TEST_CASE("ParallelChunkCodec: ParallelLoadChunks skips unallocated chunks", "[ParallelLoadChunks]")
{
  const std::vector<uint64> chunkIndices = {0, 1, 2, 3, 4};
  // Sentinel: a slot left at this value proves the sink was never called for it.
  constexpr uint64 k_Untouched = 999;
  std::vector<uint64> results(chunkIndices.size(), k_Untouched);

  ParallelLoadChunks<uint64>(
      nonstd::span<const uint64>(chunkIndices.data(), chunkIndices.size()),
      [](uint64 chunkIndex) -> uint64 {
        if(chunkIndex == 2)
        {
          throw UnallocatedChunkError("chunk 2 is unallocated");
        }
        return chunkIndex * 10;
      },
      [&results](usize localIndex, uint64 value) { results[localIndex] = value; });

  // Slot 2 is skipped (sink never called); every other slot is filled.
  REQUIRE(results == std::vector<uint64>{0, 10, k_Untouched, 30, 40});
}

TEST_CASE("ParallelChunkCodec: ParallelLoadChunks rethrows a non-skip error", "[ParallelLoadChunks]")
{
  const std::vector<uint64> chunkIndices = {0, 1, 2, 3, 4};
  std::vector<uint64> results(chunkIndices.size(), 0);

  // A genuine (non-UnallocatedChunkError) loader failure must be rethrown after all workers join.
  REQUIRE_THROWS_AS(ParallelLoadChunks<uint64>(
                        nonstd::span<const uint64>(chunkIndices.data(), chunkIndices.size()),
                        [](uint64 chunkIndex) -> uint64 {
                          if(chunkIndex == 3)
                          {
                            throw std::runtime_error("genuine inflate failure");
                          }
                          return chunkIndex * 10;
                        },
                        [&results](usize localIndex, uint64 value) { results[localIndex] = value; }),
                    std::runtime_error);
}

namespace
{

/**
 * @brief Supplies exact finite values whose integer and float representations differ.
 * @tparam T Numeric memory type.
 * @return A 7-by-5 row-major image with several nonzero values.
 */
template <typename T>
std::vector<T> H8Values()
{
  const std::array<int32, 6> pattern = {-3, -1, 0, 1, 2, 17};
  std::vector<T> values(35);
  for(usize valueIdx = 0; valueIdx < values.size(); ++valueIdx)
  {
    values[valueIdx] = static_cast<T>(pattern[valueIdx % pattern.size()]);
  }
  return values;
}

/**
 * @brief Creates an independently encoded dataset with multiple clamped edge chunks.
 * @tparam FileT File scalar type before optional byte-order conversion.
 * @param path Receives the fixture.
 * @param oppositeOrder Requests the opposite of the native byte order.
 */
template <typename FileT>
void H8CreateDataset(const fs::path& path, bool oppositeOrder)
{
  const auto values = H8Values<FileT>();
  std::lock_guard lock(support::ApiLock());
  const hid_t nativeType = support::HdfTypeForPrimitive<FileT>();
  DatatypeIdHandle type{H5Tcopy(nativeType)};
  REQUIRE(type.get() >= 0);
  if(oppositeOrder)
  {
    const auto order = H5Tget_order(nativeType);
    REQUIRE((order == H5T_ORDER_LE || order == H5T_ORDER_BE));
    REQUIRE(H5Tset_order(type.get(), order == H5T_ORDER_LE ? H5T_ORDER_BE : H5T_ORDER_LE) >= 0);
  }
  FileIdHandle file{H5Fcreate(path.string().c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT)};
  REQUIRE(file.get() >= 0);
  const std::array<hsize_t, 2> dimensions = {7, 5};
  const std::array<hsize_t, 2> chunks = {3, 2};
  DataspaceIdHandle space{H5Screate_simple(2, dimensions.data(), nullptr)};
  PropertyListIdHandle property{H5Pcreate(H5P_DATASET_CREATE)};
  REQUIRE(space.get() >= 0);
  REQUIRE(property.get() >= 0);
  REQUIRE(H5Pset_chunk(property.get(), 2, chunks.data()) >= 0);
  REQUIRE(H5Pset_deflate(property.get(), 5) >= 0);
  DatasetIdHandle dataset{H5Dcreate2(file.get(), "data", type.get(), space.get(), H5P_DEFAULT, property.get(), H5P_DEFAULT)};
  REQUIRE(dataset.get() >= 0);
  REQUIRE(H5Dwrite(dataset.get(), nativeType, H5S_ALL, H5S_ALL, H5P_DEFAULT, values.data()) >= 0);
  REQUIRE(H5Fflush(file.get(), H5F_SCOPE_LOCAL) >= 0);
}

/**
 * @brief Reads through native typed HDF5 and checks the unchanged file representation.
 * @tparam MemoryT Output value type.
 * @tparam FileT Expected file scalar type.
 * @param path Identifies the fixture.
 * @param oppositeOrder Identifies the expected nonnative byte order.
 * @return Independently converted values.
 */
template <typename MemoryT, typename FileT>
std::vector<MemoryT> H8ReadNative(const fs::path& path, bool oppositeOrder)
{
  std::lock_guard lock(support::ApiLock());
  FileIdHandle file{H5Fopen(path.string().c_str(), H5F_ACC_RDONLY, H5P_DEFAULT)};
  REQUIRE(file.get() >= 0);
  DatasetIdHandle dataset{H5Dopen2(file.get(), "data", H5P_DEFAULT)};
  REQUIRE(dataset.get() >= 0);
  DatatypeIdHandle type{H5Dget_type(dataset.get())};
  DatatypeIdHandle expectedType{H5Tcopy(support::HdfTypeForPrimitive<FileT>())};
  DataspaceIdHandle space{H5Dget_space(dataset.get())};
  REQUIRE(type.get() >= 0);
  REQUIRE(expectedType.get() >= 0);
  REQUIRE(space.get() >= 0);
  if(oppositeOrder)
  {
    const auto order = H5Tget_order(expectedType.get());
    REQUIRE(H5Tset_order(expectedType.get(), order == H5T_ORDER_LE ? H5T_ORDER_BE : H5T_ORDER_LE) >= 0);
  }
  CHECK(H5Tequal(type.get(), expectedType.get()) > 0);
  REQUIRE(H5Sget_simple_extent_ndims(space.get()) == 2);
  REQUIRE(H5Sget_simple_extent_npoints(space.get()) == 35);
  std::vector<MemoryT> values(35);
  REQUIRE(H5Dread(dataset.get(), support::HdfTypeForPrimitive<MemoryT>(), H5S_ALL, H5S_ALL, H5P_DEFAULT, values.data()) >= 0);
  return values;
}
} // namespace

TEMPLATE_TEST_CASE("H8 H5DatasetIO full-span reads convert scalar values", "[H8][H5DatasetIO][ParallelChunkCodec]", int32, float32)
{
  using FileTType = TestType;
  using MemoryTType = std::conditional_t<std::is_same_v<FileTType, int32>, float32, int32>;
  const auto path = TestFilePath("H8_full_span_read.h5");
  H8CreateDataset<FileTType>(path, false);
  const auto expected = H8Values<MemoryTType>();
  CHECK((H8ReadNative<MemoryTType, FileTType>(path, false) == expected));
  auto file = H5FileIO::ReadFile(path);
  REQUIRE(file.isValid());
  auto dataset = file.openDataset("data");
  REQUIRE(dataset.getChunkDimensions() == std::vector<usize>{3, 2});
  std::vector<MemoryTType> hyperslab(35, MemoryTType{-99});
  REQUIRE(dataset.readIntoSpan<MemoryTType>(nonstd::span<MemoryTType>(hyperslab.data(), hyperslab.size()), std::vector<uint64>{0, 0}, std::vector<uint64>{7, 5}).valid());
  CHECK(hyperslab == expected);
  std::vector<MemoryTType> full(35, MemoryTType{-99});
  REQUIRE(dataset.readIntoSpan<MemoryTType>(nonstd::span<MemoryTType>(full.data(), full.size())).valid());
  CHECK(full == expected);
  CHECK(full == hyperslab);
}

TEMPLATE_TEST_CASE("H8 H5DatasetIO full-span writes convert into the existing file type", "[H8][H5DatasetIO][ParallelChunkCodec]", int32, float32)
{
  using FileTType = TestType;
  using MemoryTType = std::conditional_t<std::is_same_v<FileTType, int32>, float32, int32>;
  const auto path = TestFilePath("H8_full_span_write.h5");
  H8CreateDataset<FileTType>(path, false);
  auto values = H8Values<MemoryTType>();
  for(auto& value : values)
  {
    value += MemoryTType{2};
  }
  {
    auto file = H5FileIO::AppendFile(path);
    REQUIRE(file.isValid());
    auto dataset = file.openDataset("data");
    REQUIRE(dataset.getChunkDimensions() == std::vector<usize>{3, 2});
    REQUIRE(dataset.writeSpan<MemoryTType>({7, 5}, nonstd::span<const MemoryTType>(values.data(), values.size())).valid());
  }
  CHECK((H8ReadNative<MemoryTType, FileTType>(path, false) == values));
}

TEMPLATE_TEST_CASE("H8 H5DatasetIO opposite-endian full spans preserve numeric values", "[H8][H5DatasetIO][ParallelChunkCodec]", int32, float32)
{
  const auto path = TestFilePath("H8_opposite_endian.h5");
  H8CreateDataset<TestType>(path, true);
  auto expected = H8Values<TestType>();
  {
    auto file = H5FileIO::AppendFile(path);
    REQUIRE(file.isValid());
    auto dataset = file.openDataset("data");
    const hid_t id = dataset.getId();
    ParallelChunkCodec codec(path, "/data", {7, 5}, {3, 2}, {}, sizeof(TestType), id, CodecMemoryType<TestType>());
    REQUIRE_FALSE(codec.isEligible());
    std::vector<TestType> values(35, TestType{-99});
    REQUIRE(dataset.readIntoSpan<TestType>(nonstd::span<TestType>(values.data(), values.size())).valid());
    CHECK(values == expected);
    for(auto& value : expected)
    {
      value += TestType{2};
    }
    REQUIRE(dataset.writeSpan<TestType>({7, 5}, nonstd::span<const TestType>(expected.data(), expected.size())).valid());
  }
  CHECK((H8ReadNative<TestType, TestType>(path, true) == expected));
}

TEMPLATE_TEST_CASE("H8 exact native codecs preserve raw scalar bytes", "[H8][ParallelChunkCodec]", int32, float32)
{
  const auto path = TestFilePath("H8_exact_raw.h5");
  H8CreateDataset<TestType>(path, false);
  auto expected = H8Values<TestType>();
  {
    auto file = H5FileIO::AppendFile(path);
    REQUIRE(file.isValid());
    auto dataset = file.openDataset("data");
    const hid_t id = dataset.getId();
    ParallelChunkCodec codec(path, "/data", {7, 5}, {3, 2}, {}, sizeof(TestType), id, CodecMemoryType<TestType>());
    REQUIRE(codec.isEligible());
    std::vector<uint64> chunks(9);
    std::iota(chunks.begin(), chunks.end(), uint64{0});
    std::vector<std::byte> bytes(expected.size() * sizeof(TestType));
    codec.inflateChunksIntoSpan(bytes, chunks);
    CHECK(std::memcmp(bytes.data(), expected.data(), bytes.size()) == 0);
    for(auto& value : expected)
    {
      value += TestType{2};
    }
    REQUIRE(codec.deflateSpanIntoChunks(nonstd::span<const std::byte>(reinterpret_cast<const std::byte*>(expected.data()), bytes.size()), chunks));
    std::ranges::fill(bytes, std::byte{0});
    codec.inflateChunksIntoSpan(bytes, chunks);
    CHECK(std::memcmp(bytes.data(), expected.data(), bytes.size()) == 0);
  }
  CHECK((H8ReadNative<TestType, TestType>(path, false) == expected));
}

namespace
{
/**
 * @brief Requires rejection of a native file whose representation differs from the buffer type.
 * @tparam FileT Specifies the independent fixture's scalar type.
 * @tparam MemoryT Specifies the actual resident buffer representation.
 */
template <typename FileT, typename MemoryT>
void H8RequireRejectedRepresentation()
{
  const auto path = TestFilePath("H8_rejected_representation.h5");
  H8CreateDataset<FileT>(path, false);
  auto file = H5FileIO::ReadFile(path);
  REQUIRE(file.isValid());
  auto dataset = file.openDataset("data");
  const hid_t datasetId = dataset.getId();
  const hid_t memoryType = CodecMemoryType<MemoryT>();
  int32 level = -1;
  CHECK_FALSE(ProbeSingleDeflateEligibility(datasetId, sizeof(MemoryT), memoryType, &level));
  CHECK(level == 5);
  ParallelChunkCodec codec(path, "/data", {7, 5}, {3, 2}, {}, sizeof(MemoryT), datasetId, memoryType);
  CHECK_FALSE(codec.isEligible());
}
} // namespace

TEST_CASE("H8 codecs reject scalar class signedness and width mismatches", "[H8][ParallelChunkCodec]")
{
  SECTION("int32 file to float32 buffer")
  {
    H8RequireRejectedRepresentation<int32, float32>();
  }
  SECTION("float32 file to int32 buffer")
  {
    H8RequireRejectedRepresentation<float32, int32>();
  }
  SECTION("int8 file to uint8 buffer")
  {
    H8RequireRejectedRepresentation<int8, uint8>();
  }
  SECTION("uint8 file to int8 buffer")
  {
    H8RequireRejectedRepresentation<uint8, int8>();
  }
  SECTION("int32 file to uint32 buffer")
  {
    H8RequireRejectedRepresentation<int32, uint32>();
  }
  SECTION("uint32 file to int32 buffer")
  {
    H8RequireRejectedRepresentation<uint32, int32>();
  }
  SECTION("int32 file to int64 buffer")
  {
    H8RequireRejectedRepresentation<int32, int64>();
  }
  SECTION("int64 file to int32 buffer")
  {
    H8RequireRejectedRepresentation<int64, int32>();
  }
}

TEST_CASE("H8 codecs reject inconsistent memory size and invalid memory IDs", "[H8][ParallelChunkCodec]")
{
  const usize elementSize = GENERATE(usize{1}, usize{2}, usize{8});
  const auto path = TestFilePath("H8_memory_size.h5");
  H8CreateDataset<int32>(path, false);
  auto file = H5FileIO::ReadFile(path);
  REQUIRE(file.isValid());
  auto dataset = file.openDataset("data");
  const hid_t datasetId = dataset.getId();
  ParallelChunkCodec wrongSize(path, "/data", {7, 5}, {3, 2}, {}, elementSize, datasetId, CodecMemoryType<int32>());
  CHECK_FALSE(wrongSize.isEligible());
  ParallelChunkCodec invalidType(path, "/data", {7, 5}, {3, 2}, {}, sizeof(int32), datasetId, H5I_INVALID_HID);
  CHECK_FALSE(invalidType.isEligible());
  std::array<std::byte, sizeof(int32)> destination{};
  const Extent extent({0, 0}, {0, 0});
  const auto wrongBounded = wrongSize.readExtentIntoBufferBounded(extent, destination, 65536);
  REQUIRE(wrongBounded.invalid());
  REQUIRE(wrongBounded.errors().front().code == bounded_read::InvalidExtent);
  const auto invalidBounded = invalidType.readExtentIntoBufferBounded(extent, destination, 65536);
  REQUIRE(invalidBounded.invalid());
  REQUIRE(invalidBounded.errors().front().code == bounded_read::MetadataFailure);
}

TEST_CASE("H8 codecs reject reduced precision and same-size structured file types", "[H8][ParallelChunkCodec]")
{
  const int kind = GENERATE(0, 1, 2);
  INFO("file representation kind=" << kind);
  const auto path = TestFilePath("H8_structured_type.h5");
  CodecDataset native;
  hid_t memoryType = H5I_INVALID_HID;
  {
    std::lock_guard lock(support::ApiLock());
    DatatypeIdHandle fileType;
    memoryType = support::HdfTypeForPrimitive<int32>();
    if(kind == 0)
    {
      fileType = DatatypeIdHandle{H5Tcopy(memoryType)};
      REQUIRE(fileType.get() >= 0);
      REQUIRE(H5Tset_precision(fileType.get(), 24) >= 0);
    }
    else if(kind == 1)
    {
      const hsize_t one = 1;
      fileType = DatatypeIdHandle{H5Tarray_create2(memoryType, 1, &one)};
    }
    else
    {
      fileType = DatatypeIdHandle{H5Tcreate(H5T_COMPOUND, sizeof(int32))};
      REQUIRE(fileType.get() >= 0);
      REQUIRE(H5Tinsert(fileType.get(), "value", 0, memoryType) >= 0);
    }
    REQUIRE(fileType.get() >= 0);
    REQUIRE(H5Tget_size(fileType.get()) == sizeof(int32));
    REQUIRE(H5Tequal(fileType.get(), memoryType) == 0);
    native.file = FileIdHandle{H5Fcreate(path.string().c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT)};
    REQUIRE(native.file.get() >= 0);
    const hsize_t count = 8;
    const hsize_t chunk = 4;
    DataspaceIdHandle space{H5Screate_simple(1, &count, nullptr)};
    PropertyListIdHandle property{H5Pcreate(H5P_DATASET_CREATE)};
    REQUIRE(space.get() >= 0);
    REQUIRE(property.get() >= 0);
    REQUIRE(H5Pset_chunk(property.get(), 1, &chunk) >= 0);
    REQUIRE(H5Pset_deflate(property.get(), 5) >= 0);
    native.dataset = DatasetIdHandle{H5Dcreate2(native.file.get(), "data", fileType.get(), space.get(), H5P_DEFAULT, property.get(), H5P_DEFAULT)};
    REQUIRE(native.dataset.get() >= 0);
  }
  ParallelChunkCodec codec(path, "/data", {8}, {4}, {}, sizeof(int32), native.dataset.get(), memoryType);
  CHECK_FALSE(codec.isEligible());
  // These cases test raw identity only. No scalar conversion from structured values is attempted.
}

TEST_CASE("ParallelChunkCodec preserves legacy stream acceptance", "[ParallelChunkCodec][ooc-review-codec-baseline]")
{
  /**
   * @enum StreamCase
   * @brief Selects complete and damaged compressed byte fixtures.
   */
  enum class StreamCase
  {
    Complete,   ///< Supplies the complete valid compressed image.
    Trailing,   ///< Adds bytes after a complete valid stream.
    Checksum,   ///< Changes the checksum of a complete stream.
    Truncated,  ///< Removes the final stored byte.
    ShortOutput ///< Compresses fewer values than the nominal chunk requires.
  };
  const auto streamCase = GENERATE(StreamCase::Complete, StreamCase::Trailing, StreamCase::Checksum, StreamCase::Truncated, StreamCase::ShortOutput);
  CAPTURE(static_cast<int>(streamCase));

  const std::vector<uint64> tupleShape{64};
  const std::vector<uint64> componentShape{1};
  const std::vector<std::byte> expected(64, std::byte{37});
  const auto filePath = TestFilePath("ParallelChunkCodec_legacy_stream_acceptance.h5");
  CodecDataset native;
  CreateEmptyChunkedDeflateDataset(filePath, tupleShape, componentShape, tupleShape, H5T_NATIVE_UINT8, native, 1);

  const uLong sourceBytes = streamCase == StreamCase::ShortOutput ? 63 : 64;
  uLongf storedBytes = compressBound(sourceBytes);
  std::vector<std::byte> payload(static_cast<usize>(storedBytes));
  REQUIRE(compress2(reinterpret_cast<Bytef*>(payload.data()), &storedBytes, reinterpret_cast<const Bytef*>(expected.data()), sourceBytes, 1) == Z_OK);
  payload.resize(static_cast<usize>(storedBytes));
  if(streamCase == StreamCase::Trailing)
  {
    payload.insert(payload.end(), {std::byte{0xD3}, std::byte{0x71}, std::byte{0xAA}});
  }
  else if(streamCase == StreamCase::Checksum)
  {
    payload.back() ^= std::byte{1};
  }
  else if(streamCase == StreamCase::Truncated)
  {
    payload.pop_back();
  }
  const std::array<hsize_t, 2> offset{0, 0};
  REQUIRE(H5Dwrite_chunk(native.dataset.get(), H5P_DEFAULT, 0, offset.data(), payload.size(), payload.data()) >= 0);
  REQUIRE(H5Fflush(native.file.get(), H5F_SCOPE_LOCAL) >= 0);

  ParallelChunkCodec codec(filePath, k_DatasetName, tupleShape, tupleShape, componentShape, sizeof(uint8), native.dataset.get(), CodecMemoryType<uint8>());
  REQUIRE(codec.isEligible());
  std::vector<std::byte> boundedOutput(expected.size(), std::byte{0});
  const auto bounded = codec.readExtentIntoBufferBounded(Extent({0, 0}, {63, 0}), boundedOutput, 256ULL * 1024);
  if(streamCase == StreamCase::Complete)
  {
    REQUIRE(bounded.valid());
    REQUIRE(bounded.value());
    REQUIRE(boundedOutput == expected);
  }
  else
  {
    REQUIRE(bounded.invalid());
    REQUIRE(bounded.errors().front().code == bounded_read::DecodeFailure);
  }
  // The ordinary decoder retains its former trailing-byte acceptance.
  if(streamCase == StreamCase::Complete || streamCase == StreamCase::Trailing)
  {
    CHECK(codec.inflateChunk(0) == expected);
  }
  else
  {
    CHECK_THROWS_AS(codec.inflateChunk(0), std::runtime_error);
  }
}

TEST_CASE("ParallelChunkCodec observes nominal edge and returned payload lifetimes", "[ParallelChunkCodec][ooc-review-codec-ownership]")
{
  const std::vector<uint64> tuples{6, 5};
  const std::vector<uint64> components{1};
  const std::vector<uint64> chunks{4, 4};
  std::vector<std::byte> expected(30);
  for(usize index = 0; index < expected.size(); ++index)
  {
    expected[index] = static_cast<std::byte>(index);
  }
  const auto path = TestFilePath("ParallelChunkCodec_ownership.h5");
  CreateChunkedDeflateDataset(path, tuples, components, chunks, H5T_NATIVE_UINT8, expected);
  CodecDataset native;
  native.openReadOnly(path);
  ParallelChunkCodec codec(path, k_DatasetName, tuples, chunks, components, 1, native.dataset.get(), CodecMemoryType<uint8>());
  REQUIRE(codec.isEligible());
  CodecOwnershipCountersForTesting counters;
  const auto before = GetCodecOwnershipStateForTesting();
  REQUIRE(before.outstanding_buffers == 0);
  REQUIRE(before.active_tasks == 0);
  const auto previous = SetCodecIoObserverForTesting({.context = &counters, .callback = &CodecOwnershipCountersForTesting::Observe});
  auto observerGuard = MakeScopeGuard([&]() noexcept { (void)SetCodecIoObserverForTesting(previous); });
  const std::array<uint64, 4> selected{0, 1, 2, 3};
  std::vector<std::byte> result(expected.size());
  codec.inflateChunksIntoSpan(result, selected);
  REQUIRE(result == expected);
  const auto after = GetCodecOwnershipStateForTesting();
  CHECK(after.outstanding_buffers == 0);
  CHECK(after.active_tasks == 0);
  CHECK(after.integrity_failures == before.integrity_failures);
  CHECK(after.unobserved_returns == before.unobserved_returns);
  CHECK(counters.nominal_acquired.load() == 4);
  CHECK(counters.edge_acquired.load() == 3);
  CHECK(counters.live.load() == 0);
  CHECK_FALSE(counters.invalid_release.load());
  CHECK(counters.peak.load() >= 18);
}

TEST_CASE("ParallelChunkCodec observation refuses active replacement", "[ParallelChunkCodec][ooc-review-codec-ownership]")
{
  CodecOwnershipCountersForTesting original;
  CodecOwnershipCountersForTesting replacement;
  const auto before = GetCodecOwnershipStateForTesting();
  REQUIRE(before.outstanding_buffers == 0);
  REQUIRE(before.active_tasks == 0);
  const auto previous = SetCodecIoObserverForTesting({.context = &original, .callback = &CodecOwnershipCountersForTesting::Observe});
  auto observerGuard = MakeScopeGuard([&]() noexcept { (void)SetCodecIoObserverForTesting(previous); });
  const auto path = TestFilePath("ownership-control.h5");
  {
    LegacyPayloadTaskScopeForTesting task;
    (void)SetCodecIoObserverForTesting({.context = &replacement, .callback = &CodecOwnershipCountersForTesting::Observe});
    LegacyPayloadTicketForTesting ticket;
    const std::vector<std::byte> bytes(64);
    ticket.acquire(path, "/data", bytes, LegacyPayloadKindForTesting::Nominal);
  }
  const auto after = GetCodecOwnershipStateForTesting();
  CHECK(after.integrity_failures == before.integrity_failures + 1);
  CHECK(after.outstanding_buffers == 0);
  CHECK(after.active_tasks == 0);
  CHECK(original.nominal_acquired.load() == 1);
  CHECK(replacement.nominal_acquired.load() == 0);
  CHECK(original.live.load() == 0);
}

TEST_CASE("ParallelChunkCodec checks stranded receipts on each worker exit", "[ParallelChunkCodec][ooc-review-codec-ownership]")
{
  CodecOwnershipCountersForTesting counters;
  const auto before = GetCodecOwnershipStateForTesting();
  REQUIRE(before.outstanding_buffers == 0);
  REQUIRE(before.active_tasks == 0);
  const auto previous = SetCodecIoObserverForTesting({.context = &counters, .callback = &CodecOwnershipCountersForTesting::Observe});
  auto observerGuard = MakeScopeGuard([&]() noexcept { (void)SetCodecIoObserverForTesting(previous); });
  const auto path = TestFilePath("ownership-worker-control.h5");
  const std::array<uint64, 2> selected{0, 1};
  const auto loader = [](uint64 index) { return index; };
  const auto sink = [&](usize index, uint64 value) {
    (void)value;
    LegacyPayloadTicketForTesting ticket;
    const std::vector<std::byte> bytes(64);
    ticket.acquire(path, "/data", bytes, LegacyPayloadKindForTesting::Returned);
    ticket.forwardReturn();
    if(index == 0)
    {
      throw std::runtime_error("receipt worker control");
    }
  };
  CHECK_THROWS_AS(ParallelLoadChunks<uint64>(selected, loader, sink), std::runtime_error);
  const auto after = GetCodecOwnershipStateForTesting();
  // Each task strands one receipt. The throwing task also reaches error aggregation with that charge.
  CHECK(after.error_aggregations == before.error_aggregations + 1);
  CHECK(after.integrity_failures == before.integrity_failures + selected.size() + 1);
  CHECK(after.outstanding_buffers == 0);
  CHECK(after.active_tasks == 0);
  CHECK(counters.live.load() == 0);
  CHECK_FALSE(counters.invalid_release.load());
}

TEST_CASE("ParallelChunkCodec releases a throwing vector sink before error aggregation", "[ParallelChunkCodec][ooc-review-codec-ownership]")
{
  CodecOwnershipCountersForTesting counters;
  const auto before = GetCodecOwnershipStateForTesting();
  REQUIRE(before.outstanding_buffers == 0);
  REQUIRE(before.active_tasks == 0);
  const auto previous = SetCodecIoObserverForTesting({.context = &counters, .callback = &CodecOwnershipCountersForTesting::Observe});
  auto restore = MakeScopeGuard([&]() noexcept { (void)SetCodecIoObserverForTesting(previous); });
  const auto path = TestFilePath("throwing-vector-sink-control.h5");
  const std::array<uint64, 1> selected{0};
  const auto loader = [&](uint64) {
    LegacyPayloadTicketForTesting ticket;
    std::vector<std::byte> bytes(64);
    ticket.acquire(path, "/data", bytes, LegacyPayloadKindForTesting::Returned);
    ticket.forwardReturn();
    return bytes;
  };
  const auto sink = [](usize, const std::vector<std::byte>&) { throw std::runtime_error("throwing vector sink"); };
  CHECK_THROWS_AS(ParallelLoadChunks<std::vector<std::byte>>(selected, loader, sink), std::runtime_error);
  const auto after = GetCodecOwnershipStateForTesting();
  REQUIRE(after.error_aggregations == before.error_aggregations + 1);
  REQUIRE(after.integrity_failures == before.integrity_failures);
  REQUIRE(after.outstanding_buffers == 0);
  REQUIRE(after.active_tasks == 0);
  REQUIRE(counters.live.load() == 0);
}

TEST_CASE("ParallelChunkCodec observes simultaneous worker payloads deterministically", "[ParallelChunkCodec][ooc-review-codec-ownership]")
{
  CodecOwnershipCountersForTesting counters;
  const auto before = GetCodecOwnershipStateForTesting();
  REQUIRE(before.outstanding_buffers == 0);
  REQUIRE(before.active_tasks == 0);
  const auto previous = SetCodecIoObserverForTesting({.context = &counters, .callback = &CodecOwnershipCountersForTesting::Observe});
  auto restore = MakeScopeGuard([&]() noexcept { (void)SetCodecIoObserverForTesting(previous); });
  const auto path = TestFilePath("simultaneous-ownership-control.h5");
  std::latch acquired(2);
  std::latch release(1);
  std::mutex failureMutex;
  std::exception_ptr failure;
  std::thread first;
  std::thread second;
  bool released = false;
  auto joined = MakeScopeGuard([&]() noexcept {
    if(!released)
    {
      release.count_down();
    }
    if(first.joinable())
    {
      first.join();
    }
    if(second.joinable())
    {
      second.join();
    }
  });
  const auto worker = [&]() {
    bool signaled = false;
    try
    {
      LegacyPayloadTaskScopeForTesting task;
      LegacyPayloadTicketForTesting ticket;
      std::vector<std::byte> bytes(64);
      ticket.acquire(path, "/data", bytes, LegacyPayloadKindForTesting::Returned);
      acquired.count_down();
      signaled = true;
      release.wait();
    } catch(...)
    {
      {
        std::lock_guard lock(failureMutex);
        if(!failure)
        {
          failure = std::current_exception();
        }
      }
      if(!signaled)
      {
        acquired.count_down();
      }
    }
  };
  first = std::thread(worker);
  second = std::thread(worker);
  acquired.wait();
  {
    std::lock_guard lock(failureMutex);
    REQUIRE(failure == nullptr);
  }
  REQUIRE(counters.live.load() == 128);
  REQUIRE(counters.peak.load() == 128);
  released = true;
  release.count_down();
  first.join();
  second.join();
  const auto after = GetCodecOwnershipStateForTesting();
  REQUIRE(after.outstanding_buffers == 0);
  REQUIRE(after.active_tasks == 0);
  REQUIRE(after.integrity_failures == before.integrity_failures);
  REQUIRE(counters.live.load() == 0);
}

TEST_CASE("ParallelChunkCodec labels a non-codec vector return as unobserved", "[ParallelChunkCodec][ooc-review-codec-ownership]")
{
  CodecOwnershipCountersForTesting counters;
  const auto before = GetCodecOwnershipStateForTesting();
  REQUIRE(before.outstanding_buffers == 0);
  REQUIRE(before.active_tasks == 0);
  const auto previous = SetCodecIoObserverForTesting({.context = &counters, .callback = &CodecOwnershipCountersForTesting::Observe});
  auto restore = MakeScopeGuard([&]() noexcept { (void)SetCodecIoObserverForTesting(previous); });
  const std::array<uint64, 1> selected{0};
  const auto loader = [](uint64) { return std::vector<std::byte>(64); };
  const auto sink = [](usize, const std::vector<std::byte>& bytes) { REQUIRE(bytes.size() == 64); };
  ParallelLoadChunks<std::vector<std::byte>>(selected, loader, sink);
  const auto after = GetCodecOwnershipStateForTesting();
  REQUIRE(after.unobserved_returns == before.unobserved_returns + 1);
  REQUIRE(after.integrity_failures == before.integrity_failures);
  REQUIRE(after.outstanding_buffers == 0);
  REQUIRE(after.active_tasks == 0);
}

namespace
{
/** @brief Measures actual bounded allocations while preserving the existing scoped observer. */
struct BoundedCodecObservation
{
  uint64 live = 0;
  uint64 peak = 0;
  uint64 acquired = 0;
  uint64 released = 0;
  uint64 raw_read_attempts = 0;
  uint64 raw_reads = 0;
  uint64 bounded_positional_reads = 0;
  uint64 decoded = 0;
  uint64 queries = 0;
  uint64 metadata_calls = 0;
  uint64 success_constructions = 0;
  uint64 live_at_success_construction = 0;
  uint64 metadata_cleanups = 0;
  uint64 decoder_cleanups = 0;
  uint64 metadata_cleanups_at_success_construction = 0;
  uint64 decoder_cleanups_at_success_construction = 0;
  uint64 active_tasks_at_success_construction = 0;
  bool invalid = false;
  bool inject = false;
  uint64 fault_after_reads = 0;
  BoundedFaultPointForTesting fault = BoundedFaultPointForTesting::MetadataQuery;

  static void Observe(void* context, const fs::path& /*unused*/, std::string_view /*unused*/, CodecIoEventForTesting event, uint64 input, uint64 output) noexcept
  {
    auto& self = *static_cast<BoundedCodecObservation*>(context);
    if(event == CodecIoEventForTesting::BoundedAcquired)
    {
      self.acquired += input;
      self.live += input;
      self.peak = std::max(self.peak, self.live);
    }
    else if(event == CodecIoEventForTesting::BoundedReleased)
    {
      if(input > self.live)
      {
        self.invalid = true;
      }
      else
      {
        self.live -= input;
        self.released += input;
      }
    }
    else if(event == CodecIoEventForTesting::StoredReadAttempt)
    {
      ++self.raw_read_attempts;
    }
    else if(event == CodecIoEventForTesting::StoredRead)
    {
      ++self.raw_reads;
      // Only bounded positional reads supply the requested stored size as output.
      if(output != 0)
      {
        ++self.bounded_positional_reads;
      }
    }
    else if(event == CodecIoEventForTesting::Inflated)
    {
      self.decoded += input;
    }
    else if(event == CodecIoEventForTesting::ChunkRecordQuery)
    {
      ++self.queries;
    }
    else if(event >= CodecIoEventForTesting::MetadataTypeCall && event <= CodecIoEventForTesting::MetadataSpaceCall)
    {
      ++self.metadata_calls;
    }
  }

  static bool Fault(void* context, const fs::path& /*unused*/, std::string_view /*unused*/, BoundedFaultPointForTesting point) noexcept
  {
    auto& self = *static_cast<BoundedCodecObservation*>(context);
    if(point == BoundedFaultPointForTesting::SuccessResultConstruction)
    {
      ++self.success_constructions;
      self.live_at_success_construction = self.live;
      self.metadata_cleanups_at_success_construction = self.metadata_cleanups;
      self.decoder_cleanups_at_success_construction = self.decoder_cleanups;
      self.active_tasks_at_success_construction = GetCodecOwnershipStateForTesting().active_tasks;
    }
    else if(point == BoundedFaultPointForTesting::MetadataCleanup)
    {
      ++self.metadata_cleanups;
    }
    else if(point == BoundedFaultPointForTesting::DecoderCleanup)
    {
      ++self.decoder_cleanups;
    }
    return self.inject && self.fault == point && self.raw_reads >= self.fault_after_reads;
  }
};
} // namespace

TEST_CASE("Bounded codec reads strided physical component-split chunks within actual scratch", "[ParallelChunkCodec][bounded]")
{
  const int filter = GENERATE(0, 1);
  const fs::path path = TestFilePath("bounded_component_split_" + std::to_string(filter) + ".h5");
  const std::array<hsize_t, 3> shape{3, 5, 3};
  const std::array<hsize_t, 3> physicalChunks{2, 4, 2};
  std::vector<uint16> values(45);
  std::iota(values.begin(), values.end(), uint16{0});
  CodecDataset native;
  DatatypeIdHandle copiedType;
  const auto closeType = MakeH5CloseGuard(copiedType);
  {
    std::lock_guard lock(support::ApiLock());
    native.file = FileIdHandle{H5Fcreate(path.string().c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT)};
    REQUIRE(native.file.get() >= 0);
    DataspaceIdHandle space{H5Screate_simple(3, shape.data(), nullptr)};
    PropertyListIdHandle properties{H5Pcreate(H5P_DATASET_CREATE)};
    REQUIRE(space.get() >= 0);
    REQUIRE(properties.get() >= 0);
    REQUIRE(H5Pset_chunk(properties.get(), 3, physicalChunks.data()) >= 0);
    if(filter != 0)
    {
      REQUIRE(H5Pset_deflate(properties.get(), 1) >= 0);
    }
    native.dataset = DatasetIdHandle{H5Dcreate2(native.file.get(), "data", H5T_NATIVE_UINT16, space.get(), H5P_DEFAULT, properties.get(), H5P_DEFAULT)};
    REQUIRE(native.dataset.get() >= 0);
    REQUIRE(H5Dwrite(native.dataset.get(), H5T_NATIVE_UINT16, H5S_ALL, H5S_ALL, H5P_DEFAULT, values.data()) >= 0);
    REQUIRE(H5Fflush(native.file.get(), H5F_SCOPE_LOCAL) >= 0);
    copiedType = DatatypeIdHandle{H5Tcopy(H5T_NATIVE_UINT16)};
    REQUIRE(copiedType.get() >= 0);
  }
  ParallelChunkCodec codec(path, "data", {3, 5}, {2, 4}, {3}, sizeof(uint16), native.dataset.get(), copiedType.get());
  {
    std::lock_guard lock(support::ApiLock());
    copiedType.close();
  }
  // The bounded path uses the actual three-dimensional physical chunk shape.
  const Extent extent({0, 1, 0}, {2, 4, 2}, {2, 2, 1});
  std::vector<uint16> output(12, uint16{0xCAFE});
  std::vector<uint16> expected;
  for(uint64 z : {0ULL, 2ULL})
  {
    for(uint64 y : {1ULL, 3ULL})
    {
      for(uint64 component = 0; component < 3; ++component)
      {
        expected.push_back(values[(z * 5 + y) * 3 + component]);
      }
    }
  }
  BoundedCodecObservation observation;
  const auto previous = SetCodecIoObserverForTesting({.context = &observation, .callback = &BoundedCodecObservation::Observe, .bounded_fault = &BoundedCodecObservation::Fault});
  auto restore = MakeScopeGuard([&]() noexcept { (void)SetCodecIoObserverForTesting(previous); });
  const auto destination = nonstd::span<std::byte>(reinterpret_cast<std::byte*>(output.data()), output.size() * sizeof(uint16));
  SECTION("zero allowance refuses with required and available bytes before payload I/O")
  {
    const auto result = codec.readExtentIntoBufferBounded(extent, destination, 0);
    REQUIRE(result.valid());
    REQUIRE_FALSE(result.value());
    REQUIRE(result.warnings().size() == 1);
    REQUIRE(result.warnings().front().code == bounded_read::Insufficient);
    REQUIRE(result.warnings().front().message.find("available=0") != std::string::npos);
    REQUIRE(observation.queries > 0);
    REQUIRE(observation.raw_reads == 0);
    REQUIRE(output == std::vector<uint16>(12, uint16{0xCAFE}));
  }
  SECTION("complete selected values and actual allocation lifetime")
  {
    constexpr uint64 k_Allowance = 1024ULL * 1024;
    auto result = codec.readExtentIntoBufferBounded(extent, destination, k_Allowance);
    REQUIRE(result.valid());
    REQUIRE(result.value());
    REQUIRE(output == expected);
    REQUIRE(observation.raw_reads > 0);
    REQUIRE(observation.peak <= k_Allowance);
    REQUIRE(observation.queries >= 2 * observation.raw_reads);
  }
  SECTION("native tag independently rejects the wrong element size")
  {
    ParallelChunkCodec wrongSize(path, "data", {3, 5}, {2, 4}, {3}, 1, native.dataset.get(), CodecMemoryType<uint16>());
    auto result = wrongSize.readExtentIntoBufferBounded(extent, destination, 1024ULL * 1024);
    REQUIRE(result.invalid());
    REQUIRE(result.errors().front().code == bounded_read::InvalidExtent);
    REQUIRE(observation.raw_reads == 0);
    REQUIRE(output == std::vector<uint16>(12, uint16{0xCAFE}));
  }
  SECTION("faults do not fall back to a typed filtered read")
  {
    observation.inject = true;
    const auto fault = GENERATE(BoundedFaultPointForTesting::NativeSizeQuery, BoundedFaultPointForTesting::ContradictoryRecord, BoundedFaultPointForTesting::MetadataQuery,
                                BoundedFaultPointForTesting::SecondPassLargerRecord, BoundedFaultPointForTesting::StoredAllocation, BoundedFaultPointForTesting::RawRead);
    observation.fault = fault;
    auto result = codec.readExtentIntoBufferBounded(extent, destination, 1024ULL * 1024);
    REQUIRE(result.invalid());
    if(fault == BoundedFaultPointForTesting::NativeSizeQuery || fault == BoundedFaultPointForTesting::ContradictoryRecord || fault == BoundedFaultPointForTesting::MetadataQuery)
    {
      REQUIRE(result.errors().front().code == bounded_read::MetadataFailure);
    }
    REQUIRE(observation.raw_reads == 0);
    REQUIRE(output == std::vector<uint16>(12, uint16{0xCAFE}));
  }
  SECTION("decoder window admission refuses before reading payload")
  {
    if(filter == 1)
    {
      const auto result = codec.readExtentIntoBufferBounded(extent, destination, 32768);
      REQUIRE(result.valid());
      REQUIRE_FALSE(result.value());
      REQUIRE(result.warnings().size() == 1);
      REQUIRE(result.warnings().front().code == bounded_read::Insufficient);
      REQUIRE(observation.queries > 0);
      REQUIRE(observation.raw_reads == 0);
      REQUIRE(output == std::vector<uint16>(12, uint16{0xCAFE}));
    }
  }
  SECTION("a real zlib window request refuses an unexpected post-read quota reduction")
  {
    if(filter == 1)
    {
      observation.inject = true;
      observation.fault = BoundedFaultPointForTesting::DecoderQuotaAfterPayload;
      const auto result = codec.readExtentIntoBufferBounded(extent, destination, 1024ULL * 1024);
      REQUIRE(result.invalid());
      REQUIRE(result.errors().front().code == bounded_read::DecoderQuotaFailure);
      REQUIRE(observation.raw_reads > 0);
    }
  }
  SECTION("deflate allocation failure destroys initialized scratch")
  {
    if(filter == 1)
    {
      observation.inject = true;
      observation.fault = GENERATE(BoundedFaultPointForTesting::NominalAllocation, BoundedFaultPointForTesting::DecoderAllocation);
      auto result = codec.readExtentIntoBufferBounded(extent, destination, 1024ULL * 1024);
      REQUIRE(result.invalid());
      REQUIRE(result.errors().front().code == bounded_read::AllocationFailure);
      REQUIRE(observation.raw_reads == 0);
    }
  }
  REQUIRE_FALSE(observation.invalid);
  REQUIRE(observation.live == 0);
  REQUIRE(observation.acquired == observation.released);
}

TEST_CASE("ParallelChunkCodec reports metadata close failures for checked queries and sparse reads", "[simplnx][ParallelChunkCodec][bounded]")
{
  const auto path = TestFilePath("bounded_metadata_close.h5");
  CodecDataset native;
  const hid_t memoryType = CodecMemoryType<uint8>();
  CreateEmptyChunkedDeflateDataset(path, {4}, {1}, {2}, memoryType, native);
  ParallelChunkCodec codec(path, k_DatasetName, {4}, {2}, {1}, sizeof(uint8), native.dataset.get(), memoryType);
  const auto disarm = MakeScopeGuard([]() noexcept { FailNextIdCloseForTesting(H5I_BADID); });

  SECTION("a failed close invalidates an otherwise valid chunk record")
  {
    const auto type = GENERATE(H5I_DATASPACE, H5I_GENPROP_LST);
    CAPTURE(type);
    const std::array<uint64, 2> origin{0, 0};
    FailNextIdCloseForTesting(type);
    const auto result = codec.getChunkInfoChecked(origin);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    REQUIRE(result.errors().front().code == bounded_read::MetadataFailure);
    REQUIRE(result.errors().front().message.find(bounded_read::FormatSourceContext(path, k_DatasetName)) != std::string::npos);

    const auto retry = codec.getChunkInfoChecked(origin);
    SIMPLNX_RESULT_REQUIRE_VALID(retry);
    REQUIRE_FALSE(retry.value().allocated);
  }

  SECTION("a failed close preserves the original validation error")
  {
    const std::array<uint64, 2> unaligned{1, 0};
    FailNextIdCloseForTesting(H5I_GENPROP_LST);
    const auto result = codec.getChunkInfoChecked(unaligned);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    REQUIRE(result.errors().front().code == bounded_read::InvalidExtent);

    const std::array<uint64, 2> origin{0, 0};
    const auto retry = codec.getChunkInfoChecked(origin);
    SIMPLNX_RESULT_REQUIRE_VALID(retry);
  }

  SECTION("a failed close leaves the selected bytes and tail unchanged")
  {
    const auto type = GENERATE(H5I_DATATYPE, H5I_DATASPACE, H5I_GENPROP_LST);
    CAPTURE(type);
    const Extent extent({0, 0}, {3, 0});
    std::array<std::byte, 5> output{};
    output.fill(std::byte{0xCA});
    const auto sentinel = output;
    const nonstd::span<std::byte> destination(output.data(), 4);
    FailNextIdCloseForTesting(type);
    const auto result = codec.readExtentIntoBufferBounded(extent, destination, destination.size());
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    REQUIRE(result.errors().front().code == bounded_read::MetadataFailure);
    REQUIRE(result.errors().front().message.find(bounded_read::FormatSourceContext(path, k_DatasetName)) != std::string::npos);
    REQUIRE(output == sentinel);

    const auto retry = codec.readExtentIntoBufferBounded(extent, destination, destination.size());
    SIMPLNX_RESULT_REQUIRE_VALID(retry);
    REQUIRE(retry.value());
    REQUIRE((output == std::array<std::byte, 5>{std::byte{0}, std::byte{0}, std::byte{0}, std::byte{0}, std::byte{0xCA}}));
  }
}

TEST_CASE("Bounded codec payload grants and late failure preserve all caller bytes", "[simplnx][ParallelChunkCodec][bounded][payload-contract]")
{
  const bool compressed = GENERATE(false, true);
  const auto path = TestFilePath(compressed ? "bounded_payload_deflate.h5" : "bounded_payload_raw.h5");
  const std::array<uint8, 12> source{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
  CodecDataset native;
  uint64 maximumStored = 0;
  {
    std::lock_guard lock(support::ApiLock());
    native.file = FileIdHandle{H5Fcreate(path.string().c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT)};
    REQUIRE(native.file.get() >= 0);
    const hsize_t dimension = 12;
    const hsize_t chunk = 4;
    DataspaceIdHandle space{H5Screate_simple(1, &dimension, nullptr)};
    PropertyListIdHandle properties{H5Pcreate(H5P_DATASET_CREATE)};
    REQUIRE(space.get() >= 0);
    REQUIRE(properties.get() >= 0);
    REQUIRE(H5Pset_chunk(properties.get(), 1, &chunk) >= 0);
    if(compressed)
    {
      REQUIRE(H5Pset_deflate(properties.get(), 1) >= 0);
    }
    native.dataset = DatasetIdHandle{H5Dcreate2(native.file.get(), "data", H5T_NATIVE_UINT8, space.get(), H5P_DEFAULT, properties.get(), H5P_DEFAULT)};
    REQUIRE(native.dataset.get() >= 0);
    REQUIRE(H5Dwrite(native.dataset.get(), H5T_NATIVE_UINT8, H5S_ALL, H5S_ALL, H5P_DEFAULT, source.data()) >= 0);
    REQUIRE(H5Fflush(native.file.get(), H5F_SCOPE_LOCAL) >= 0);
    for(const hsize_t origin : {hsize_t{0}, hsize_t{4}})
    {
      hsize_t stored = 0;
      REQUIRE(H5Dget_chunk_storage_size(native.dataset.get(), &origin, &stored) >= 0);
      maximumStored = std::max(maximumStored, static_cast<uint64>(stored));
    }
    REQUIRE(properties.close() >= 0);
    REQUIRE(space.close() >= 0);
  }
  REQUIRE(fs::exists(path));
  ParallelChunkCodec codec(path, "data", {12}, {4}, {}, 1, native.dataset.get(), CodecMemoryType<uint8>());
  const Extent extent({0}, {7});
  std::array<std::byte, 11> output{};
  output.fill(std::byte{0xCA});
  const auto sentinel = output;
  // Two selected four-byte chunks share one input buffer; deflate also owns four decoded bytes and its named workspace.
  const uint64 required = 8 + maximumStored + (compressed ? 4 + 128 * 1024 : 0);
  BoundedCodecObservation observation;
  const auto previous = SetCodecIoObserverForTesting({.context = &observation, .callback = &BoundedCodecObservation::Observe, .bounded_fault = &BoundedCodecObservation::Fault});
  auto restore = MakeScopeGuard([&]() noexcept { (void)SetCodecIoObserverForTesting(previous); });
  SECTION("one byte short refuses before payload I/O")
  {
    const auto result = codec.readExtentIntoBufferBounded(extent, nonstd::span<std::byte>(output.data(), 8), required - 1);
    REQUIRE(result.valid());
    REQUIRE_FALSE(result.value());
    REQUIRE(result.warnings().size() == 1);
    REQUIRE(result.warnings().front().code == bounded_read::Insufficient);
    REQUIRE(result.warnings().front().message.find("required=" + std::to_string(required)) != std::string::npos);
    REQUIRE(result.warnings().front().message.find("available=" + std::to_string(required - 1)) != std::string::npos);
    REQUIRE(observation.raw_reads == 0);
    REQUIRE(output == sentinel);
  }
  SECTION("exact payload allowance publishes selected bytes and preserves the tail")
  {
    const auto result = codec.readExtentIntoBufferBounded(extent, nonstd::span<std::byte>(output.data(), 8), required);
    REQUIRE(result.valid());
    REQUIRE(result.value());
    REQUIRE((output == std::array<std::byte, 11>{std::byte{0}, std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}, std::byte{5}, std::byte{6}, std::byte{7}, std::byte{0xCA}, std::byte{0xCA},
                                                 std::byte{0xCA}}));
    REQUIRE(observation.raw_reads == 2);
    REQUIRE(observation.peak <= required);
  }
  SECTION("private state uses the backend grant without another output stage")
  {
    Result<> diagnostic;
    const auto status = codec.readExtentIntoBufferBoundedState(extent, nonstd::span<std::byte>(output.data(), 8), required - 8, diagnostic);
    REQUIRE(status == bounded_read::Status::Complete);
    REQUIRE(output[0] == std::byte{0});
    REQUIRE(output[7] == std::byte{7});
    REQUIRE(output[8] == std::byte{0xCA});
    REQUIRE(observation.peak <= required - 8);
  }
  SECTION("allocation failure preserves the whole caller allocation")
  {
    observation.inject = true;
    observation.fault = BoundedFaultPointForTesting::SelectedAllocation;
    const auto result = codec.readExtentIntoBufferBounded(extent, nonstd::span<std::byte>(output.data(), 8), required);
    REQUIRE(result.invalid());
    REQUIRE(result.errors().front().code == bounded_read::AllocationFailure);
    REQUIRE(observation.raw_reads == 0);
    REQUIRE(output == sentinel);
  }
#ifndef _WIN32
  SECTION("descriptor metadata cleanup failure precedes payload reads")
  {
    const auto type = GENERATE(H5I_GENPROP_LST, H5I_FILE);
    const bool privateState = GENERATE(false, true);
    CAPTURE(compressed, type, privateState);
    const auto disarm = MakeScopeGuard([]() noexcept { FailNextIdCloseForTesting(H5I_BADID); });
    const nonstd::span<std::byte> destination(output.data(), 8);
    Result<> diagnostic;
    FailNextIdCloseForTesting(type);
    if(privateState)
    {
      const auto status = codec.readExtentIntoBufferBoundedState(extent, destination, required - 8, diagnostic);
      REQUIRE(status == bounded_read::Status::Failed);
    }
    else
    {
      diagnostic = ConvertResult(codec.readExtentIntoBufferBounded(extent, destination, required));
    }
    SIMPLNX_RESULT_REQUIRE_INVALID(diagnostic);
    REQUIRE(diagnostic.errors().size() == 1);
    REQUIRE(diagnostic.errors().front().code == bounded_read::MetadataFailure);
    REQUIRE(observation.raw_read_attempts == 0);
    REQUIRE(observation.raw_reads == 0);
    REQUIRE(observation.metadata_cleanups == 0);
    REQUIRE(observation.success_constructions == 0);
    REQUIRE(output == sentinel);
  }
#endif
  SECTION("metadata cleanup failure leaves all successfully read chunks unpublished")
  {
    observation.inject = true;
    observation.fault = BoundedFaultPointForTesting::MetadataCleanup;
    observation.fault_after_reads = 2;
    const auto result = codec.readExtentIntoBufferBounded(extent, nonstd::span<std::byte>(output.data(), 8), required);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().size() == 1);
    REQUIRE(result.errors().front().code == bounded_read::MetadataFailure);
    REQUIRE(result.errors().front().message.find("Bounded chunk metadata cleanup failed.") != std::string::npos);
    REQUIRE(observation.raw_reads == 2);
    REQUIRE(observation.metadata_cleanups == 1);
    REQUIRE(observation.success_constructions == 0);
    REQUIRE(output == sentinel);
  }
  SECTION("private state reports a failed property list close after both reads")
  {
    Result<> diagnostic;
    const auto disarm = MakeScopeGuard([]() noexcept { FailNextIdCloseForTesting(H5I_BADID); });
    observation.inject = true;
    observation.fault = BoundedFaultPointForTesting::MetadataCleanup;
    observation.fault_after_reads = 2;
    const auto status = codec.readExtentIntoBufferBoundedState(extent, nonstd::span<std::byte>(output.data(), 8), required - 8, diagnostic);
    REQUIRE(status == bounded_read::Status::Failed);
    SIMPLNX_RESULT_REQUIRE_INVALID(diagnostic);
    REQUIRE(diagnostic.errors().size() == 1);
    REQUIRE(diagnostic.errors().front().code == bounded_read::MetadataFailure);
    REQUIRE(observation.raw_reads == 2);
    REQUIRE(observation.metadata_cleanups == 1);
    REQUIRE(observation.peak <= required - 8);
  }
  SECTION("decoder cleanup failure leaves all successfully decoded chunks unpublished")
  {
    if(compressed)
    {
      observation.inject = true;
      observation.fault = BoundedFaultPointForTesting::DecoderCleanup;
      const auto result = codec.readExtentIntoBufferBounded(extent, nonstd::span<std::byte>(output.data(), 8), required);
      REQUIRE(result.invalid());
      REQUIRE(result.errors().front().code == bounded_read::DecodeFailure);
      REQUIRE(observation.raw_reads == 2);
      REQUIRE(observation.decoded > 0);
      REQUIRE(output == sentinel);
    }
  }
  SECTION("actual result construction failure leaves both successful chunks unpublished")
  {
    observation.inject = true;
    observation.fault = BoundedFaultPointForTesting::SuccessResultConstruction;
    REQUIRE_THROWS_AS(static_cast<void>(codec.readExtentIntoBufferBounded(extent, nonstd::span<std::byte>(output.data(), 8), required)), std::bad_alloc);
    REQUIRE(observation.success_constructions == 1);
    REQUIRE(observation.raw_reads == 2);
    REQUIRE(observation.metadata_cleanups_at_success_construction == 1);
    REQUIRE(observation.decoder_cleanups_at_success_construction == (compressed ? 1 : 0));
    REQUIRE(observation.active_tasks_at_success_construction > 0);
    REQUIRE(output == sentinel);
    REQUIRE(observation.live_at_success_construction == 8);
  }
  SECTION("second chunk read failure leaves the successful first chunk unpublished")
  {
    observation.inject = true;
    observation.fault = BoundedFaultPointForTesting::RawRead;
    observation.fault_after_reads = 1;
    const auto result = codec.readExtentIntoBufferBounded(extent, nonstd::span<std::byte>(output.data(), 8), 1024ULL * 1024);
    REQUIRE(result.invalid());
    REQUIRE(result.errors().front().code == bounded_read::ReadFailure);
    REQUIRE(observation.raw_reads == 1);
    REQUIRE(output == sentinel);
  }
  SECTION("second compressed checksum failure leaves the successful first chunk unpublished")
  {
    if(compressed)
    {
      std::lock_guard lock(support::ApiLock());
      const hsize_t origin = 4;
      hsize_t stored = 0;
      REQUIRE(H5Dget_chunk_storage_size(native.dataset.get(), &origin, &stored) >= 0);
      std::vector<std::byte> bytes(static_cast<usize>(stored));
      unsigned mask = 0;
      REQUIRE(H5Dread_chunk(native.dataset.get(), H5P_DEFAULT, &origin, &mask, bytes.data()) >= 0);
      bytes.back() ^= std::byte{1};
      REQUIRE(H5Dwrite_chunk(native.dataset.get(), H5P_DEFAULT, mask, &origin, bytes.size(), bytes.data()) >= 0);
      REQUIRE(H5Fflush(native.file.get(), H5F_SCOPE_LOCAL) >= 0);
    }
    if(compressed)
    {
      const auto result = codec.readExtentIntoBufferBounded(extent, nonstd::span<std::byte>(output.data(), 8), 1024ULL * 1024);
      REQUIRE(result.invalid());
      REQUIRE(result.errors().front().code == bounded_read::DecodeFailure);
      REQUIRE(observation.raw_reads == 2);
      REQUIRE(observation.decoded > 0);
      REQUIRE(output == sentinel);
    }
  }
  SECTION("repeatable multi-chunk timing witness")
  {
    const auto start = std::chrono::steady_clock::now();
    for(usize repeat = 0; repeat < 100; ++repeat)
    {
      const auto result = codec.readExtentIntoBufferBounded(extent, nonstd::span<std::byte>(output.data(), 8), 1024ULL * 1024);
      REQUIRE(result.valid());
      REQUIRE(result.value());
      REQUIRE(output[0] == std::byte{0});
      REQUIRE(output[7] == std::byte{7});
      REQUIRE(output[8] == std::byte{0xCA});
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
    std::cout << "bounded-payload-timing compressed=" << compressed << " repeats=100 elapsed_us=" << elapsed << " reads=" << observation.raw_reads << " input_decoded=" << observation.decoded
              << " peak_payload=" << observation.peak << '\n';
  }
  REQUIRE_FALSE(observation.invalid);
  REQUIRE(observation.live == 0);
  REQUIRE(observation.acquired == observation.released);
}

TEST_CASE("Bounded codec distinguishes sparse fill from metadata failure", "[ParallelChunkCodec][bounded]")
{
  const int fillChoice = GENERATE(0, 1, 2);
  const uint16 fillValue = 123;
  const fs::path path = TestFilePath("bounded_sparse_fill.h5");
  CodecDataset native;
  {
    std::lock_guard lock(support::ApiLock());
    native.file = FileIdHandle{H5Fcreate(path.string().c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT)};
    REQUIRE(native.file.get() >= 0);
    const std::array<hsize_t, 3> dimensions{2, 3, 1};
    const std::array<hsize_t, 3> chunks{1, 2, 1};
    DataspaceIdHandle space{H5Screate_simple(3, dimensions.data(), nullptr)};
    PropertyListIdHandle properties{H5Pcreate(H5P_DATASET_CREATE)};
    REQUIRE(space.get() >= 0);
    REQUIRE(properties.get() >= 0);
    REQUIRE(H5Pset_chunk(properties.get(), 3, chunks.data()) >= 0);
    REQUIRE(H5Pset_deflate(properties.get(), 1) >= 0);
    if(fillChoice != 0)
    {
      REQUIRE(H5Pset_fill_value(properties.get(), H5T_NATIVE_UINT16, fillChoice == 1 ? &fillValue : nullptr) >= 0);
    }
    native.dataset = DatasetIdHandle{H5Dcreate2(native.file.get(), "data", H5T_NATIVE_UINT16, space.get(), H5P_DEFAULT, properties.get(), H5P_DEFAULT)};
    REQUIRE(native.dataset.get() >= 0);
  }
  ParallelChunkCodec codec(path, "data", {2, 3}, {1, 2}, {1}, sizeof(uint16), native.dataset.get(), CodecMemoryType<uint16>());
  std::vector<uint16> output(6, 77);
  BoundedCodecObservation observation;
  const auto previous = SetCodecIoObserverForTesting({.context = &observation, .callback = &BoundedCodecObservation::Observe, .bounded_fault = &BoundedCodecObservation::Fault});
  auto restore = MakeScopeGuard([&]() noexcept { (void)SetCodecIoObserverForTesting(previous); });
  const auto result = codec.readExtentIntoBufferBounded(Extent({0, 0, 0}, {1, 2, 0}), nonstd::span<std::byte>(reinterpret_cast<std::byte*>(output.data()), output.size() * sizeof(uint16)), 16384);
  REQUIRE(result.valid());
  if(fillChoice == 2)
  {
    REQUIRE_FALSE(result.value());
    REQUIRE(result.warnings().size() == 1);
    REQUIRE(result.warnings().front().code == bounded_read::UndefinedFill);
    REQUIRE(output == std::vector<uint16>(6, 77));
  }
  else
  {
    REQUIRE(result.value());
    REQUIRE(output == std::vector<uint16>(6, fillChoice == 1 ? fillValue : 0));
  }
  REQUIRE(observation.raw_reads == 0);
  REQUIRE(observation.decoded == 0);
  REQUIRE(observation.live == 0);
  const std::array<uint64, 3> origin{0, 0, 0};
  const auto info = codec.getChunkInfoChecked(origin);
  REQUIRE(info.valid());
  REQUIRE_FALSE(info.value().allocated);
  REQUIRE(info.value().stored_size == 0);
}

TEST_CASE("Bounded codec rejects a second-pass request for an unprepared decoder", "[ParallelChunkCodec][bounded]")
{
  const fs::path path = TestFilePath("bounded_unprepared_decoder.h5");
  CodecDataset native;
  std::array<std::byte, 64> raw{};
  CreateEmptyChunkedDeflateDataset(path, {64}, {1}, {64}, H5T_NATIVE_UINT8, native, 1);
  {
    std::lock_guard lock(support::ApiLock());
    const std::array<hsize_t, 2> origin{0, 0};
    REQUIRE(H5Dwrite_chunk(native.dataset.get(), H5P_DEFAULT, 1, origin.data(), raw.size(), raw.data()) >= 0);
    REQUIRE(H5Fflush(native.file.get(), H5F_SCOPE_LOCAL) >= 0);
  }
  ParallelChunkCodec codec(path, "data", {64}, {64}, {1}, sizeof(uint8), native.dataset.get(), CodecMemoryType<uint8>());
  BoundedCodecObservation observation;
  observation.inject = true;
  observation.fault = BoundedFaultPointForTesting::SecondPassUnpreparedDecoder;
  const auto previous = SetCodecIoObserverForTesting({.context = &observation, .callback = &BoundedCodecObservation::Observe, .bounded_fault = &BoundedCodecObservation::Fault});
  auto restore = MakeScopeGuard([&]() noexcept { (void)SetCodecIoObserverForTesting(previous); });
  std::array<std::byte, 64> destination{};
  destination.fill(std::byte{0x7B});
  const auto result = codec.readExtentIntoBufferBounded(Extent({0, 0}, {63, 0}), destination, 65536);
  REQUIRE(result.invalid());
  REQUIRE(result.errors().front().code == bounded_read::MetadataChanged);
  REQUIRE(observation.raw_reads == 0);
  REQUIRE(std::ranges::all_of(destination, [](std::byte value) { return value == std::byte{0x7B}; }));
  REQUIRE(observation.live == 0);
  REQUIRE_FALSE(observation.invalid);
}

TEST_CASE("Bounded codec scatter preserves selected values across contiguous runs and gaps", "[ParallelChunkCodec][bounded][bounded-scatter]")
{
  struct Fixture
  {
    const char* name;
    std::vector<uint64> tuple_shape;
    std::vector<uint64> component_shape;
    std::vector<hsize_t> physical_chunks;
    Extent extent;
    std::vector<uint16> expected;
    bool sparse = false;
  };
  // Literal outputs select from a dense row-major sequence that starts at 101.
  // These expectations do not use the reader's strides, chunk intersections or scatter helpers.
  const std::vector<Fixture> fixtures = {
      {.name = "full trailing suffix",
       .tuple_shape = {2, 3, 4},
       .component_shape = {1},
       .physical_chunks = {1, 3, 4, 1},
       .extent = Extent({0, 0, 0, 0}, {1, 2, 3, 0}),
       .expected = {101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112, 113, 114, 115, 116, 117, 118, 119, 120, 121, 122, 123, 124}},
      {.name = "nonzero chunk and extent origins",
       .tuple_shape = {4, 3, 4},
       .component_shape = {1},
       .physical_chunks = {2, 3, 4, 1},
       .extent = Extent({2, 1, 0, 0}, {3, 2, 3, 0}),
       .expected = {129, 130, 131, 132, 133, 134, 135, 136, 141, 142, 143, 144, 145, 146, 147, 148}},
      {.name = "adjacent source with output row gaps",
       .tuple_shape = {2, 4},
       .component_shape = {1},
       .physical_chunks = {2, 2, 1},
       .extent = Extent({0, 0, 0}, {1, 3, 0}),
       .expected = {101, 102, 103, 104, 105, 106, 107, 108}},
      {.name = "adjacent output with nominal source gaps",
       .tuple_shape = {2, 4},
       .component_shape = {1},
       .physical_chunks = {2, 4, 1},
       .extent = Extent({0, 1, 0}, {1, 2, 0}),
       .expected = {102, 103, 106, 107}},
      {.name = "physical component splits",
       .tuple_shape = {2, 3},
       .component_shape = {3},
       .physical_chunks = {2, 3, 2},
       .extent = Extent({0, 0, 0}, {1, 2, 2}),
       .expected = {101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112, 113, 114, 115, 116, 117, 118}},
      {.name = "clamped physical edges retain nominal padding",
       .tuple_shape = {3, 5},
       .component_shape = {1},
       .physical_chunks = {2, 4, 1},
       .extent = Extent({1, 2, 0}, {2, 4, 0}),
       .expected = {108, 109, 110, 113, 114, 115}},
      {.name = "tuple and component strides",
       .tuple_shape = {3, 4},
       .component_shape = {3},
       .physical_chunks = {2, 3, 2},
       .extent = Extent({0, 1, 0}, {2, 3, 2}, {2, 2, 2}),
       .expected = {104, 106, 110, 112, 128, 130, 134, 136}},
      {.name = "rank one contiguous", .tuple_shape = {9}, .component_shape = {}, .physical_chunks = {4}, .extent = Extent({1}, {8}), .expected = {102, 103, 104, 105, 106, 107, 108, 109}},
      {.name = "rank one strided", .tuple_shape = {9}, .component_shape = {}, .physical_chunks = {4}, .extent = Extent({1}, {8}, {3}), .expected = {102, 105, 108}},
      {.name = "singleton axes inside a contiguous suffix",
       .tuple_shape = {2, 1, 3, 1},
       .component_shape = {1},
       .physical_chunks = {2, 1, 3, 1, 1},
       .extent = Extent({0, 0, 0, 0, 0}, {1, 0, 2, 0, 0}),
       .expected = {101, 102, 103, 104, 105, 106}},
      {.name = "single selected scalar", .tuple_shape = {1}, .component_shape = {1}, .physical_chunks = {1, 1}, .extent = Extent({0, 0}, {0, 0}), .expected = {101}},
      {.name = "sparse fill stays scalar",
       .tuple_shape = {2, 4},
       .component_shape = {1},
       .physical_chunks = {2, 2, 1},
       .extent = Extent({0, 0, 0}, {1, 3, 0}),
       .expected = {513, 513, 513, 513, 513, 513, 513, 513},
       .sparse = true}};
  const int filter = GENERATE(0, 1);
  for(const auto& fixture : fixtures)
  {
    DYNAMIC_SECTION(fixture.name << ", deflate=" << filter)
    {
      const fs::path path = TestFilePath("bounded_scatter_" + std::to_string(filter) + ".h5");
      std::vector<hsize_t> shape(fixture.tuple_shape.begin(), fixture.tuple_shape.end());
      shape.insert(shape.end(), fixture.component_shape.begin(), fixture.component_shape.end());
      REQUIRE(shape.size() == fixture.physical_chunks.size());
      std::vector<uint16> values(Product(fixture.tuple_shape) * Product(fixture.component_shape));
      std::iota(values.begin(), values.end(), uint16{101});
      const uint16 fillValue = fixture.sparse ? uint16{513} : uint16{0x4F4F};
      CodecDataset native;
      {
        std::lock_guard lock(support::ApiLock());
        native.file = FileIdHandle{H5Fcreate(path.string().c_str(), H5F_ACC_TRUNC, H5P_DEFAULT, H5P_DEFAULT)};
        REQUIRE(native.file.get() >= 0);
        DataspaceIdHandle space{H5Screate_simple(static_cast<int>(shape.size()), shape.data(), nullptr)};
        REQUIRE(space.get() >= 0);
        PropertyListIdHandle properties{H5Pcreate(H5P_DATASET_CREATE)};
        REQUIRE(properties.get() >= 0);
        REQUIRE(H5Pset_chunk(properties.get(), static_cast<int>(shape.size()), fixture.physical_chunks.data()) >= 0);
        REQUIRE(H5Pset_fill_value(properties.get(), H5T_NATIVE_UINT16, &fillValue) >= 0);
        if(filter != 0)
        {
          REQUIRE(H5Pset_deflate(properties.get(), 5) >= 0);
        }
        native.dataset = DatasetIdHandle{H5Dcreate2(native.file.get(), "data", H5T_NATIVE_UINT16, space.get(), H5P_DEFAULT, properties.get(), H5P_DEFAULT)};
        REQUIRE(native.dataset.get() >= 0);
        if(!fixture.sparse)
        {
          REQUIRE(H5Dwrite(native.dataset.get(), H5T_NATIVE_UINT16, H5S_ALL, H5S_ALL, H5P_DEFAULT, values.data()) >= 0);
        }
        REQUIRE(H5Fflush(native.file.get(), H5F_SCOPE_LOCAL) >= 0);
      }
      const std::vector<uint64> tupleChunks(fixture.physical_chunks.begin(), fixture.physical_chunks.begin() + static_cast<std::ptrdiff_t>(fixture.tuple_shape.size()));
      ParallelChunkCodec codec(path, "data", fixture.tuple_shape, tupleChunks, fixture.component_shape, sizeof(uint16), native.dataset.get(), CodecMemoryType<uint16>());
      constexpr usize k_GuardValues = 16;
      constexpr uint16 k_LeadingGuard = 0xD1D1;
      constexpr uint16 k_TrailingGuard = 0xE2E2;
      constexpr uint16 k_Unfilled = 0xB6B6;
      std::vector<uint16> guardedOutput(k_GuardValues + fixture.expected.size() + k_GuardValues, k_Unfilled);
      std::fill_n(guardedOutput.begin(), k_GuardValues, k_LeadingGuard);
      std::fill_n(guardedOutput.end() - k_GuardValues, k_GuardValues, k_TrailingGuard);
      const auto destination = nonstd::span<std::byte>(reinterpret_cast<std::byte*>(guardedOutput.data() + k_GuardValues), fixture.expected.size() * sizeof(uint16));
      BoundedCodecObservation observation;
      const auto previous = SetCodecIoObserverForTesting({.context = &observation, .callback = &BoundedCodecObservation::Observe, .bounded_fault = &BoundedCodecObservation::Fault});
      auto restore = MakeScopeGuard([&]() noexcept { (void)SetCodecIoObserverForTesting(previous); });
      constexpr uint64 k_Allowance = 1024ULL * 1024;
      const auto result = codec.readExtentIntoBufferBounded(fixture.extent, destination, k_Allowance);
      REQUIRE(result.valid());
      REQUIRE(result.value());
      REQUIRE(result.warnings().empty());
      REQUIRE(std::equal(fixture.expected.begin(), fixture.expected.end(), guardedOutput.begin() + k_GuardValues));
      REQUIRE(std::all_of(guardedOutput.begin(), guardedOutput.begin() + k_GuardValues, [](uint16 value) { return value == k_LeadingGuard; }));
      REQUIRE(std::all_of(guardedOutput.end() - k_GuardValues, guardedOutput.end(), [](uint16 value) { return value == k_TrailingGuard; }));
      REQUIRE_FALSE(observation.invalid);
      REQUIRE(observation.live == 0);
      REQUIRE(observation.acquired == observation.released);
      REQUIRE(observation.peak <= k_Allowance);
      if(fixture.sparse)
      {
        REQUIRE(observation.raw_reads == 0);
        REQUIRE(observation.decoded == 0);
      }
      else
      {
        REQUIRE(observation.raw_reads > 0);
        REQUIRE((observation.decoded > 0) == (filter != 0));
      }
    }
  }
}

#ifndef _WIN32
TEST_CASE("ParallelChunkCodec reads the external dataset through lazy writers", "[simplnx][HDF5][ParallelChunkCodec]")
{
  const bool shared = GENERATE(false, true);
  const bool rewrite = GENERATE(false, true);
  CAPTURE(shared, rewrite);
  constexpr usize k_Count = 4096;
  const auto container = TestFilePath("codec_container.h5");
  const auto target = TestFilePath("codec_target.h5");
  const auto type = CodecMemoryType<int32>();
  // Identical layouts put valid compressed data at the same offset in both files.
  const auto create = [type](const fs::path& path, int32 value) {
    const std::vector<int32> values(k_Count, value);
    std::vector<std::byte> bytes(k_Count * sizeof(int32));
    std::memcpy(bytes.data(), values.data(), bytes.size());
    CreateChunkedDeflateDataset(path, {k_Count}, {}, {k_Count}, type, bytes);
  };
  create(container, 3);
  create(target, rewrite ? 5 : 7);
  {
    const std::lock_guard lock(support::ApiLock());
    FileIdHandle file{H5Fopen(container.string().c_str(), H5F_ACC_RDWR, H5P_DEFAULT)};
    REQUIRE(file.isValid());
    REQUIRE(H5Lcreate_external(target.filename().string().c_str(), "/data", file.get(), "External", H5P_DEFAULT, H5P_DEFAULT) >= 0);
    REQUIRE(file.close() >= 0);
  }
  auto file = H5FileIO::AppendFile(container);
  REQUIRE(file.isValid());
  const auto check = [&](H5DatasetIO& dataset) {
    CHECK(dataset.getFilePath() == container);
    const auto id = dataset.getId();
    REQUIRE(id >= 0);
    const std::vector<int32> expected(k_Count, 7);
    if(rewrite)
    {
      const auto written = dataset.writeSpan<int32>({k_Count}, {expected.data(), expected.size()});
      SIMPLNX_RESULT_REQUIRE_VALID(written);
      const std::lock_guard lock(support::ApiLock());
      REQUIRE(H5Dflush(id) >= 0);
    }
    std::vector<int32> native(k_Count);
    {
      const std::lock_guard lock(support::ApiLock());
      REQUIRE(H5Dread(id, type, H5S_ALL, H5S_ALL, H5P_DEFAULT, native.data()) >= 0);
    }
    REQUIRE(native == expected);
    std::vector<int32> actual(k_Count);
    const auto read = dataset.readIntoSpan<int32>({actual.data(), actual.size()});
    SIMPLNX_RESULT_REQUIRE_VALID(read);
    CHECK((actual == native));

    ParallelChunkCodec codec(container, "External", {k_Count}, {k_Count}, {}, sizeof(int32), id, type);
    REQUIRE(codec.isEligible());
    std::vector<std::byte> bytes(k_Count * sizeof(int32));
    const auto bounded = codec.readExtentIntoBufferBounded(Extent({0}, {k_Count - 1}), bytes, 1024ULL * 1024);
    SIMPLNX_RESULT_REQUIRE_VALID(bounded);
    REQUIRE(bounded.value());
    CHECK(std::memcmp(bytes.data(), native.data(), bytes.size()) == 0);
  };
  if(shared)
  {
    auto dataset = file.createDatasetPtr("External");
    REQUIRE(dataset != nullptr);
    check(*dataset);
  }
  else
  {
    auto dataset = file.createDataset("External");
    check(dataset);
  }
}

TEST_CASE("ParallelChunkCodec reads compressed chunks through the STDIO driver", "[simplnx][HDF5][ParallelChunkCodec]")
{
  const auto path = TestFilePath("codec_stdio_driver.h5");
  constexpr usize k_Count = 4096;
  const auto type = CodecMemoryType<int32>();
  const std::vector<int32> written(k_Count, 7);
  std::vector<std::byte> bytes(k_Count * sizeof(int32));
  std::memcpy(bytes.data(), written.data(), bytes.size());
  CreateChunkedDeflateDataset(path, {k_Count}, {1}, {k_Count}, type, bytes, 5);
  FileIdHandle file;
  const auto cleanup = MakeH5CloseGuard(file);
  {
    const std::lock_guard lock(support::ApiLock());
    PropertyListIdHandle access{H5Pcreate(H5P_FILE_ACCESS)};
    REQUIRE(access.isValid());
    REQUIRE(H5Pset_fapl_stdio(access.get()) >= 0);
    file = FileIdHandle{H5Fopen(path.string().c_str(), H5F_ACC_RDONLY, access.get())};
    REQUIRE(file.isValid());
    PropertyListIdHandle actualAccess{H5Fget_access_plist(file.get())};
    REQUIRE(actualAccess.isValid());
    REQUIRE(H5Pget_driver(actualAccess.get()) == H5FD_STDIO);
  }
  H5DatasetIO dataset(file.get(), k_DatasetName);
  const auto id = dataset.getId();
  REQUIRE(id >= 0);
  std::vector<int32> native(k_Count);
  {
    const std::lock_guard lock(support::ApiLock());
    REQUIRE(H5Dread(id, type, H5S_ALL, H5S_ALL, H5P_DEFAULT, native.data()) >= 0);
  }
  REQUIRE(native == written);
  ParallelChunkCodec codec(path, k_DatasetName, {k_Count}, {k_Count}, {1}, sizeof(int32), id, type);
  REQUIRE(codec.isEligible());
  BoundedCodecObservation observation;
  const auto previous = SetCodecIoObserverForTesting({.context = &observation, .callback = &BoundedCodecObservation::Observe});
  const auto restore = MakeScopeGuard([&]() noexcept { (void)SetCodecIoObserverForTesting(previous); });
  SECTION("span read")
  {
    std::vector<int32> actual(k_Count);
    const auto read = dataset.readIntoSpan<int32>({actual.data(), actual.size()});
    SIMPLNX_RESULT_REQUIRE_VALID(read);
    CHECK(actual == native);
  }
  SECTION("bounded read")
  {
    std::vector<std::byte> actual(bytes.size());
    const auto read = codec.readExtentIntoBufferBounded(Extent({0, 0}, {k_Count - 1, 0}), actual, 1024ULL * 1024);
    SIMPLNX_RESULT_REQUIRE_VALID(read);
    REQUIRE(read.value());
    CHECK(std::memcmp(actual.data(), native.data(), actual.size()) == 0);
    CHECK(observation.bounded_positional_reads == 0);
  }
  SECTION("inflate chunk zero into a span")
  {
    std::vector<std::byte> actual(bytes.size());
    const std::array<uint64, 1> indices{0};
    codec.inflateChunksIntoSpan(actual, indices);
    CHECK(std::memcmp(actual.data(), native.data(), actual.size()) == 0);
  }
  SECTION("direct inflate")
  {
    const auto actual = codec.inflateChunk(0);
    REQUIRE(actual.size() == bytes.size());
    CHECK(std::memcmp(actual.data(), native.data(), actual.size()) == 0);
  }
  SECTION("descriptor cleanup failure throws and the next inflate retries")
  {
    const auto typeToFail = GENERATE(H5I_GENPROP_LST, H5I_FILE);
    const auto disarm = MakeScopeGuard([]() noexcept { FailNextIdCloseForTesting(H5I_BADID); });
    FailNextIdCloseForTesting(typeToFail);
    REQUIRE_THROWS_WITH(codec.inflateChunk(0), "Chunk descriptor metadata cleanup failed.");
    REQUIRE(observation.raw_read_attempts == 0);
    const auto actual = codec.inflateChunk(0);
    REQUIRE(actual.size() == bytes.size());
    CHECK(std::memcmp(actual.data(), native.data(), actual.size()) == 0);
  }
  REQUIRE(observation.raw_reads == 1);
}

TEST_CASE("ParallelChunkCodec reads a memory-only update through the core driver", "[simplnx][HDF5][ParallelChunkCodec]")
{
  constexpr usize k_Count = 4096;
  const auto path = TestFilePath("codec_core_driver.h5");
  const auto type = CodecMemoryType<int32>();
  CreateChunkedDeflateDataset(path, {k_Count}, {}, {k_Count}, type, std::vector<std::byte>(k_Count * sizeof(int32)));
  FileIdHandle file;
  const auto cleanup = MakeH5CloseGuard(file);
  {
    const std::lock_guard lock(support::ApiLock());
    PropertyListIdHandle access{H5Pcreate(H5P_FILE_ACCESS)};
    REQUIRE(access.isValid());
    REQUIRE(H5Pset_fapl_core(access.get(), 65536, false) >= 0);
    file = FileIdHandle{H5Fopen(path.string().c_str(), H5F_ACC_RDWR, access.get())};
    REQUIRE(file.isValid());
  }
  H5DatasetIO dataset(file.get(), k_DatasetName);
  const auto id = dataset.getId();
  REQUIRE(id >= 0);
  const std::vector<int32> expected(k_Count, 42);
  {
    const std::lock_guard lock(support::ApiLock());
    REQUIRE(H5Dwrite(id, type, H5S_ALL, H5S_ALL, H5P_DEFAULT, expected.data()) >= 0);
    REQUIRE(H5Dflush(id) >= 0);
  }
  // The file on disk still contains zeros. Only the HDF5 driver sees the update.
  std::vector<int32> actual(k_Count);
  const auto read = dataset.readIntoSpan<int32>({actual.data(), actual.size()});
  SIMPLNX_RESULT_REQUIRE_VALID(read);
  CHECK((actual == expected));
}
#endif
