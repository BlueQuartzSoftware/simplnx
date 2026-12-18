#pragma once

#include "simplnx/Utilities/Parsing/HDF5/H5.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5IdHandle.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5ObjectIO.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"

#include <H5Dpublic.h>
#include <H5Ppublic.h>

#include <nonstd/span.hpp>

#include <string>
#include <vector>

/**
 * @def H5_BOOL_TYPE
 * @brief Maps Boolean storage to the HDF5-compatible UInt8 type.
 */
#define H5_BOOL_TYPE uint8

/**
 * @namespace nx::core::HDF5
 * @brief Provides locked HDF5 object wrappers and data transfers.
 */
namespace nx::core::hdf5
{
class H5ContainerIO;
/**
 * @struct ChunkedDataInfo
 * @brief Holds the handles that incremental chunk reads and writes use.
 *
 * Destruction and move replacement take support::ApiLock() if any handle is owned. The caller must leave the lock free in that case.
 * Call CloseChunkedDataset() after writing chunks: destroying the struct discards the close result.
 */
struct SIMPLNX_EXPORT ChunkedDataInfo
{
  ChunkedDataInfo() noexcept = default;
  ChunkedDataInfo(ChunkedDataInfo&&) noexcept = default;
  ChunkedDataInfo(const ChunkedDataInfo&) = delete;
  ChunkedDataInfo& operator=(const ChunkedDataInfo&) = delete;

  /**
   * @brief Closes the current ids without reporting the result, then takes the other object's ids.
   * Call H5DatasetIO::CloseChunkedDataset() first when the result matters.
   * Takes support::ApiLock() when an id is open, so do not call it while holding the HDF5 lock.
   * @param other The object to move from. It is left empty unless assigned to itself.
   * @return This object.
   */
  ChunkedDataInfo& operator=(ChunkedDataInfo&& other) noexcept;

  /** @brief Closes the owned ids under support::ApiLock() and discards the result. If HDF5 refuses to close an id, it is given up. */
  ~ChunkedDataInfo() noexcept;

  DatatypeIdHandle data_type;     ///< Copy of the native element type.
  DatasetIdHandle dataset_id;     ///< Second reference to the wrapper's dataset.
  DataspaceIdHandle dataspace_id; ///< Dataspace of the full dataset.

private:
  /** @brief Closes the owned ids under support::ApiLock() without reporting the result, and gives each id up even if HDF5 refuses. */
  void closeUnchecked() noexcept;
};

/**
 * @class H5DatasetIO
 * @brief Reads, writes, and inspects one HDF5 dataset.
 *
 * Public methods manage the process-wide nonrecursive HDF5 API lock. Internal
 * code must not hold that lock while it calls another public wrapper method.
 */
class SIMPLNX_EXPORT H5DatasetIO : public H5ObjectIO
{
public:
  friend class H5ContainerIO;

  /**
   * @brief Constructs an invalid H5DatasetIO.
   */
  H5DatasetIO();

  /**
   * @brief Creates a dataset wrapper under one HDF5 parent.
   * @param parentId Specifies the parent HDF5 object.
   * @param dataName Specifies the dataset name.
   */
  H5DatasetIO(hid_t parentId, const std::string& dataName);

  H5DatasetIO(const H5DatasetIO& other) = delete;

  /**
   * @brief Moves dataset ownership.
   * @param other Provides dataset state.
   */
  H5DatasetIO(H5DatasetIO&& other) noexcept;

  H5DatasetIO& operator=(const H5DatasetIO& rhs) = delete;
  /**
   * @brief Closes the current id without reporting the result, then takes the other wrapper's id.
   * Call close() first when the result matters.
   * Takes support::ApiLock() when an id is open, so do not call it while holding the HDF5 lock.
   * @param rhs The wrapper to move from. It is left empty unless assigned to itself.
   * @return This wrapper.
   */
  H5DatasetIO& operator=(H5DatasetIO&& rhs) noexcept;

  /**
   * @brief Closes the owned id and discards the result. If HDF5 refuses to close it, the id is given up.
   */
  ~H5DatasetIO() noexcept override;

  /**
   * @brief Converts the dataset type to an NX DataType.
   * @return Converted type or HDF5/type error.
   */
  Result<nx::core::DataType> getDataType() const;

  /**
   * @brief Returns the dataset's datatype. Takes support::ApiLock(), so do not call it while holding the HDF5 lock.
   * @return An owned datatype handle, or an empty handle on failure. Close or destroy it while holding the HDF5 lock.
   */
  DatatypeIdHandle getTypeId() const;

  /** @brief Returns the HDF5 datatype class, or H5T_NO_CLASS on failure. Takes support::ApiLock(). */
  hid_t getClassType() const;

  /** @brief Returns the HDF5 class name, including the base type for variable-length arrays, or OTHER on failure. Takes support::ApiLock(). */
  std::string getTypeDescription() const;

  /** @brief Returns the size in bytes reported by H5Tget_size(), or zero on failure. Takes support::ApiLock(). */
  size_t getTypeSize() const;

  /**
   * @brief Returns the total dataset element count.
   * @return Element count, or 0 for an invalid dataset.
   */
  size_t getNumElements() const;

  /**
   * @brief Returns elements in one configured HDF5 chunk.
   * @return Chunk element count, or 0 for a contiguous or invalid dataset.
   */
  size_t getNumChunkElements() const;

  /**
   * @brief Reads one string value.
   * @return String value, or empty string for an invalid or incompatible dataset.
   */
  std::string readAsString() const;

  /**
   * @brief Reads all string values.
   * @return String values, or an empty vector for an invalid or incompatible dataset.
   */
  std::vector<std::string> readAsVectorOfStrings() const;

  /**
   * @brief Reads all dataset values into a vector.
   * @tparam T Specifies the destination scalar type.
   * @return Values, or an empty vector after a read failure.
   */
  template <typename T>
  std::vector<T> readAsVector() const;

  /**
   * @brief Reads the entire dataset into a caller-provided buffer in row-major order.
   * @tparam T Specifies the destination scalar type.
   * @param data Receives exactly the dataset element count.
   * @return Success or an error if the buffer size, type or HDF5 read is invalid.
   *
   * Eligible compressed reads use the open dataset to locate the chunks, including through external links.
   * If the codec cannot read them, the method retries with H5Dread().
   */
  template <class T>
  nx::core::Result<> readIntoSpan(nonstd::span<T> data) const;

  /**
   * @brief Reads the complete dataset into a flat in-memory DataStore.
   * @tparam T Specifies the scalar type.
   * @return DataStore or null after a read failure.
   */
  template <typename T>
  std::shared_ptr<AbstractDataStore<T>> readAsDataStore() const;

  /**
   * @brief Reads the complete dataset into a shaped in-memory DataStore.
   * @tparam T Specifies the scalar type.
   * @param tupleShape Specifies tuple dimensions.
   * @param componentShape Specifies component dimensions.
   * @return DataStore or null after size mismatch or read failure.
   */
  template <typename T>
  std::shared_ptr<AbstractDataStore<T>> readAsDataStore(const ShapeType& tupleShape, const ShapeType& componentShape) const;

  /**
   * @brief Reads an optional HDF5 hyperslab into a caller span.
   * @tparam T Specifies the destination scalar type.
   * @param data Receives selected values.
   * @param start Optionally specifies N-dimensional start offsets.
   * @param count Optionally specifies N-dimensional extents.
   * @return Selection, shape, or HDF5 read error, or success.
   */
  template <class T>
  nx::core::Result<> readIntoSpan(nonstd::span<T> data, const std::optional<std::vector<uint64>>& start, const std::optional<std::vector<uint64>>& count) const;

  /**
   * @brief Returns configured HDF5 chunk dimensions.
   * @return Chunk dimensions, or empty vector for a contiguous or invalid dataset.
   */
  std::vector<usize> getChunkDimensions() const;

  /**
   * @brief Returns dataset dimensions.
   * @return Dimensions, or empty vector after a query failure.
   */
  std::vector<usize> getDimensions() const;

  /**
   * @brief Creates a dataset that contains one string.
   * @param text Specifies the value.
   * @return -20600 to -20603 if the string type or dataspace cannot be set up, -20604 if the dataset cannot be
   * created (for example, because the name already exists), -20605 if the write fails, or -20606 if the dataset
   * fails to close.
   *
   * Takes support::ApiLock(). The wrapper does not keep the new dataset open.
   *
   * Write dataset content before dataset attributes.
   */
  nx::core::Result<> writeString(const std::string& text);

  /**
   * @brief Creates a dataset that contains variable-length strings.
   * @param text Specifies values.
   * @return -20610 to -20613 if the dataspaces or string type cannot be set up, -20614 if the dataset cannot be
   * created (for example, because the name already exists), -20615 if a string cannot be selected, or -20616 if it cannot be written.
   *
   * Write dataset content before dataset attributes.
   * Takes support::ApiLock(). The wrapper keeps the new dataset open, so call close() and check its result when
   * you are done. If a write fails after the dataset is created, the partly written dataset stays in the file and
   * stays open in the wrapper.
   */
  nx::core::Result<> writeVectorOfStrings(const std::vector<std::string>& text);

  /**
   * @brief Sets gzip compression for later writeSpan() calls.
   * @param level Specifies 0 for contiguous output or 1 through 9 for deflate.
   *
   * Values outside [0, 9] are ignored.
   */
  void setCompressionLevel(int32 level) noexcept;

  /**
   * @brief Returns configured gzip compression.
   * @return Level in [0, 9]. Default 0 disables compression.
   */
  int32 getCompressionLevel() const noexcept;

  /**
   * @brief Writes all values to an existing dataset or creates a missing dataset.
   * @tparam T Specifies the scalar type.
   * @param dims Specifies N-dimensional dataset shape.
   * @param values Supplies one value per element. For an existing dataset, the shape must match its current extent.
   * @return Shape, codec, or HDF5 create/write error, or success.
   *
   * Compressed eligible datasets use parallel chunk compression outside the HDF5 lock.
   */
  template <typename T>
  nx::core::Result<> writeSpan(const DimsType& dims, nonstd::span<const T> values);

  /**
   * @brief Opens an existing dataset or creates a typed dataset without writing values.
   * @tparam T Specifies the scalar type.
   * @param dims Specifies N-dimensional dataset shape.
   * @return Shape or HDF5 creation error, or success.
   *
   * Use writeSpanHyperslab() to transfer selected regions after creation.
   */
  template <typename T>
  nx::core::Result<> createEmptyDataset(const DimsType& dims);

  /**
   * @brief Writes one typed hyperslab to an existing dataset.
   * @tparam T Specifies the scalar type.
   * @param values Provides at least the selected element count; unused trailing values are ignored.
   * @param start Specifies one start offset per dataset axis, at or within its extent.
   * @param count Specifies one extent per axis, within the dimension after its start offset.
   * @return Success, or a selection, buffer, dataspace, or native HDF5 error.
   * @pre This wrapper already has an open dataset id.
   *
   * Both vectors must match the dataset rank. All axes are validated before an empty simple selection succeeds without a transfer.
   * A start offset can equal its dimension only when that axis has zero count.
   * Nonempty selections require nonnull storage and representable element and byte counts.
   * Scalar and null dataspaces do not support hyperslab writes.
   */
  template <typename T>
  nx::core::Result<> writeSpanHyperslab(nonstd::span<const T> values, const std::vector<uint64>& start, const std::vector<uint64>& count);

  /**
   * @brief Creates a dataset and opens handles for direct chunk transfers.
   * @tparam T Specifies the scalar type.
   * @param dims Specifies full dataset shape.
   * @param chunkDims Specifies nominal chunk shape.
   * @return Handles to pass to CloseChunkedDataset(), or -120, -100 or -110 if the dataspace, type or dataset
   * cannot be set up.
   *
   * Takes support::ApiLock(). dataset_id holds its own reference to the dataset, so the wrapper's dataset stays
   * open after the handles close.
   */
  template <typename T>
  Result<ChunkedDataInfo> initChunkedDataset(const DimsType& dims, const DimsType& chunkDims) const;
  /**
   * @brief Closes the handles from initChunkedDataset() and reports a failed dataset close.
   *
   * When datasetInfo holds the last reference to the dataset (the wrapper was closed first), HDF5 writes the cached
   * chunks during this close, so a failed dataset close is reported. Close failures of the dataspace and the
   * datatype are not reported. If HDF5 keeps an id open after a failed close, datasetInfo keeps that handle, and
   * its destructor takes the HDF5 lock for a final close attempt.
   * Takes support::ApiLock(), so do not call it while holding the HDF5 lock.
   * @param datasetInfo The handles to close.
   * @return Success, or -20624 if the dataset close fails.
   */
  static nx::core::Result<> CloseChunkedDataset(ChunkedDataInfo& datasetInfo);

  /**
   * @brief Reads one chunk selection through open chunk handles.
   * @tparam T Specifies the scalar type.
   * @param chunkInfo Provides open dataset handles.
   * @param dims Specifies full dataset shape.
   * @param values Receives selected values.
   * @param chunkShape Specifies selected chunk shape.
   * @param offset Specifies chunk-grid offsets.
   * @return Selection, shape, or HDF5 read error, or success.
   */
  template <typename T>
  nx::core::Result<> readChunk(const ChunkedDataInfo& chunkInfo, const DimsType& dims, nonstd::span<T> values, const DimsType& chunkShape, nonstd::span<const usize> offset) const;

  /**
   * @brief Writes one chunk selection through open chunk handles.
   * @tparam T Specifies the scalar type.
   * @param chunkInfo Provides open dataset handles.
   * @param dims Specifies full dataset shape.
   * @param values Provides selected values.
   * @param chunkShape Specifies nominal chunk shape.
   * @param trueChunkDims Specifies clipped boundary shape.
   * @param offset Specifies chunk-grid offsets.
   * @return Selection, shape, or HDF5 write error, or success.
   */
  template <typename T>
  nx::core::Result<> writeChunk(const ChunkedDataInfo& chunkInfo, const DimsType& dims, nonstd::span<const T> values, const DimsType& chunkShape, const DimsType& trueChunkDims,
                                nonstd::span<const usize> offset);

  /**
   * @brief Checks if the dataset already exists in HDF5 file.
   * @return True if the dataset exists.
   */
  bool exists() const;

  /** @brief Lists the filters in pipeline order, separated by commas. Returns NONE when no filters are reported. */
  std::string getFilterName() const;

  /**
   * @brief Closes the dataset and reports whether HDF5 closed it.
   * Takes support::ApiLock() when the dataset is open, so do not call it while holding the HDF5 lock.
   * @return Success, also when the dataset is already closed, or -20622 if HDF5 cannot close the dataset.
   */
  Result<> close() override;

  /** @copydoc H5ObjectIO::releaseId() */
  hid_t releaseId() noexcept override;

protected:
  /**
   * @brief Opens the target HDF5 dataset.
   * @return Dataset id, or a negative HDF5 error value.
   */
  hid_t open() const override;

  /** @copydoc H5ObjectIO::storedId() */
  hid_t storedId() const override;

private:
  /**
   * @brief Returns the open dataset id. Otherwise tries to open the dataset, then tries to create it if opening fails.
   * @param typeId The datatype for a new dataset.
   * @param dataspaceId The dataspace for a new dataset.
   * @param propertiesId The dataset creation properties for a new dataset, or H5P_DEFAULT.
   * @return The dataset id, which the wrapper still owns, or a negative value on failure.
   * @pre The caller holds support::ApiLock().
   */
  hid_t createOrOpenDatasetLocked(hid_t typeId, hid_t dataspaceId, hid_t propertiesId) const;

  /**
   * @brief Closes the owned id under support::ApiLock() without reporting the result, and gives the id up even if HDF5 refuses.
   */
  void closeUnchecked() noexcept;

  mutable DatasetIdHandle m_DatasetId;
  int32 m_CompressionLevel = 0;
};

extern template std::vector<int8_t> H5DatasetIO::readAsVector() const;
extern template std::vector<int16_t> H5DatasetIO::readAsVector() const;
extern template std::vector<int32_t> H5DatasetIO::readAsVector() const;
extern template std::vector<int64_t> H5DatasetIO::readAsVector() const;
extern template std::vector<uint8_t> H5DatasetIO::readAsVector() const;
extern template std::vector<uint16_t> H5DatasetIO::readAsVector() const;
extern template std::vector<uint32_t> H5DatasetIO::readAsVector() const;
extern template std::vector<uint64_t> H5DatasetIO::readAsVector() const;
#ifdef __APPLE__
extern template std::vector<usize> H5DatasetIO::readAsVector() const;
#endif
extern template std::vector<float> H5DatasetIO::readAsVector() const;
extern template std::vector<double> H5DatasetIO::readAsVector() const;
#ifdef _WIN32
extern template std::vector<bool> H5DatasetIO::readAsVector() const;
#endif

extern template std::shared_ptr<AbstractDataStore<int8_t>> H5DatasetIO::readAsDataStore<int8_t>() const;
extern template std::shared_ptr<AbstractDataStore<int16_t>> H5DatasetIO::readAsDataStore<int16_t>() const;
extern template std::shared_ptr<AbstractDataStore<int32_t>> H5DatasetIO::readAsDataStore<int32_t>() const;
extern template std::shared_ptr<AbstractDataStore<int64_t>> H5DatasetIO::readAsDataStore<int64_t>() const;
extern template std::shared_ptr<AbstractDataStore<uint8_t>> H5DatasetIO::readAsDataStore<uint8_t>() const;
extern template std::shared_ptr<AbstractDataStore<uint16_t>> H5DatasetIO::readAsDataStore<uint16_t>() const;
extern template std::shared_ptr<AbstractDataStore<uint32_t>> H5DatasetIO::readAsDataStore<uint32_t>() const;
extern template std::shared_ptr<AbstractDataStore<uint64_t>> H5DatasetIO::readAsDataStore<uint64_t>() const;
extern template std::shared_ptr<AbstractDataStore<float>> H5DatasetIO::readAsDataStore<float>() const;
extern template std::shared_ptr<AbstractDataStore<double>> H5DatasetIO::readAsDataStore<double>() const;
extern template std::shared_ptr<AbstractDataStore<bool>> H5DatasetIO::readAsDataStore<bool>() const;

extern template std::shared_ptr<AbstractDataStore<int8_t>> H5DatasetIO::readAsDataStore<int8_t>(const ShapeType&, const ShapeType&) const;
extern template std::shared_ptr<AbstractDataStore<int16_t>> H5DatasetIO::readAsDataStore<int16_t>(const ShapeType&, const ShapeType&) const;
extern template std::shared_ptr<AbstractDataStore<int32_t>> H5DatasetIO::readAsDataStore<int32_t>(const ShapeType&, const ShapeType&) const;
extern template std::shared_ptr<AbstractDataStore<int64_t>> H5DatasetIO::readAsDataStore<int64_t>(const ShapeType&, const ShapeType&) const;
extern template std::shared_ptr<AbstractDataStore<uint8_t>> H5DatasetIO::readAsDataStore<uint8_t>(const ShapeType&, const ShapeType&) const;
extern template std::shared_ptr<AbstractDataStore<uint16_t>> H5DatasetIO::readAsDataStore<uint16_t>(const ShapeType&, const ShapeType&) const;
extern template std::shared_ptr<AbstractDataStore<uint32_t>> H5DatasetIO::readAsDataStore<uint32_t>(const ShapeType&, const ShapeType&) const;
extern template std::shared_ptr<AbstractDataStore<uint64_t>> H5DatasetIO::readAsDataStore<uint64_t>(const ShapeType&, const ShapeType&) const;
extern template std::shared_ptr<AbstractDataStore<float>> H5DatasetIO::readAsDataStore<float>(const ShapeType&, const ShapeType&) const;
extern template std::shared_ptr<AbstractDataStore<double>> H5DatasetIO::readAsDataStore<double>(const ShapeType&, const ShapeType&) const;
extern template std::shared_ptr<AbstractDataStore<bool>> H5DatasetIO::readAsDataStore<bool>(const ShapeType&, const ShapeType&) const;

extern template nx::core::Result<> H5DatasetIO::readIntoSpan<int8_t>(nonstd::span<int8_t>) const;
extern template nx::core::Result<> H5DatasetIO::readIntoSpan<int16_t>(nonstd::span<int16_t>) const;
extern template nx::core::Result<> H5DatasetIO::readIntoSpan<int32_t>(nonstd::span<int32_t>) const;
extern template nx::core::Result<> H5DatasetIO::readIntoSpan<int64_t>(nonstd::span<int64_t>) const;
extern template nx::core::Result<> H5DatasetIO::readIntoSpan<uint8_t>(nonstd::span<uint8_t>) const;
extern template nx::core::Result<> H5DatasetIO::readIntoSpan<uint16_t>(nonstd::span<uint16_t>) const;
extern template nx::core::Result<> H5DatasetIO::readIntoSpan<uint32_t>(nonstd::span<uint32_t>) const;
extern template nx::core::Result<> H5DatasetIO::readIntoSpan<uint64_t>(nonstd::span<uint64_t>) const;
extern template nx::core::Result<> H5DatasetIO::readIntoSpan<float>(nonstd::span<float>) const;
extern template nx::core::Result<> H5DatasetIO::readIntoSpan<double>(nonstd::span<double>) const;
template <>
SIMPLNX_EXPORT nx::core::Result<> H5DatasetIO::readIntoSpan<bool>(nonstd::span<bool> /*data*/) const;

extern template nx::core::Result<> H5DatasetIO::readIntoSpan<int8_t>(nonstd::span<int8_t>, const std::optional<std::vector<uint64>>&, const std::optional<std::vector<uint64>>&) const;
extern template nx::core::Result<> H5DatasetIO::readIntoSpan<int16_t>(nonstd::span<int16_t>, const std::optional<std::vector<uint64>>&, const std::optional<std::vector<uint64>>&) const;
extern template nx::core::Result<> H5DatasetIO::readIntoSpan<int32_t>(nonstd::span<int32_t>, const std::optional<std::vector<uint64>>&, const std::optional<std::vector<uint64>>&) const;
extern template nx::core::Result<> H5DatasetIO::readIntoSpan<int64_t>(nonstd::span<int64_t>, const std::optional<std::vector<uint64>>&, const std::optional<std::vector<uint64>>&) const;
extern template nx::core::Result<> H5DatasetIO::readIntoSpan<uint8_t>(nonstd::span<uint8_t>, const std::optional<std::vector<uint64>>&, const std::optional<std::vector<uint64>>&) const;
extern template nx::core::Result<> H5DatasetIO::readIntoSpan<uint16_t>(nonstd::span<uint16_t>, const std::optional<std::vector<uint64>>&, const std::optional<std::vector<uint64>>&) const;
extern template nx::core::Result<> H5DatasetIO::readIntoSpan<uint32_t>(nonstd::span<uint32_t>, const std::optional<std::vector<uint64>>&, const std::optional<std::vector<uint64>>&) const;
extern template nx::core::Result<> H5DatasetIO::readIntoSpan<uint64_t>(nonstd::span<uint64_t>, const std::optional<std::vector<uint64>>&, const std::optional<std::vector<uint64>>&) const;
extern template nx::core::Result<> H5DatasetIO::readIntoSpan<float>(nonstd::span<float>, const std::optional<std::vector<uint64>>&, const std::optional<std::vector<uint64>>&) const;
extern template nx::core::Result<> H5DatasetIO::readIntoSpan<double>(nonstd::span<double>, const std::optional<std::vector<uint64>>&, const std::optional<std::vector<uint64>>&) const;
template <>
SIMPLNX_EXPORT nx::core::Result<> H5DatasetIO::readIntoSpan<bool>(nonstd::span<bool> /*data*/, const std::optional<std::vector<uint64>>& /*start*/,
                                                                  const std::optional<std::vector<uint64>>& /*count*/) const;

extern template nx::core::Result<> H5DatasetIO::writeSpan<int8_t>(const DimsType&, nonstd::span<const int8_t>);
extern template nx::core::Result<> H5DatasetIO::writeSpan<int16_t>(const DimsType&, nonstd::span<const int16_t>);
extern template nx::core::Result<> H5DatasetIO::writeSpan<int32_t>(const DimsType&, nonstd::span<const int32_t>);
extern template nx::core::Result<> H5DatasetIO::writeSpan<int64_t>(const DimsType&, nonstd::span<const int64_t>);
extern template nx::core::Result<> H5DatasetIO::writeSpan<uint8_t>(const DimsType&, nonstd::span<const uint8_t>);
extern template nx::core::Result<> H5DatasetIO::writeSpan<uint16_t>(const DimsType&, nonstd::span<const uint16_t>);
extern template nx::core::Result<> H5DatasetIO::writeSpan<uint32_t>(const DimsType&, nonstd::span<const uint32_t>);
extern template nx::core::Result<> H5DatasetIO::writeSpan<uint64_t>(const DimsType&, nonstd::span<const uint64_t>);
extern template nx::core::Result<> H5DatasetIO::writeSpan<float>(const DimsType&, nonstd::span<const float>);
extern template nx::core::Result<> H5DatasetIO::writeSpan<double>(const DimsType&, nonstd::span<const double>);
#ifdef _WIN32
extern template nx::core::Result<> H5DatasetIO::writeSpan<bool>(const DimsType&, nonstd::span<const bool>);
#endif

extern template Result<ChunkedDataInfo> H5DatasetIO::initChunkedDataset<int8_t>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> H5DatasetIO::initChunkedDataset<int16_t>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> H5DatasetIO::initChunkedDataset<int32_t>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> H5DatasetIO::initChunkedDataset<int64_t>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> H5DatasetIO::initChunkedDataset<uint8_t>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> H5DatasetIO::initChunkedDataset<uint16_t>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> H5DatasetIO::initChunkedDataset<uint32_t>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> H5DatasetIO::initChunkedDataset<uint64_t>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> H5DatasetIO::initChunkedDataset<float>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> H5DatasetIO::initChunkedDataset<double>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> H5DatasetIO::initChunkedDataset<bool>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> H5DatasetIO::initChunkedDataset<char>(const DimsType&, const DimsType&) const;
#ifdef _WIN32
extern template Result<ChunkedDataInfo> H5DatasetIO::initChunkedDataset<bool>(const DimsType&, const DimsType&) const;
#endif

extern template nx::core::Result<> H5DatasetIO::readChunk<int8_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<int8_t>, const DimsType&, nonstd::span<const usize>) const;
extern template nx::core::Result<> H5DatasetIO::readChunk<int16_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<int16_t>, const DimsType&, nonstd::span<const usize>) const;
extern template nx::core::Result<> H5DatasetIO::readChunk<int32_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<int32_t>, const DimsType&, nonstd::span<const usize>) const;
extern template nx::core::Result<> H5DatasetIO::readChunk<int64_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<int64_t>, const DimsType&, nonstd::span<const usize>) const;
extern template nx::core::Result<> H5DatasetIO::readChunk<uint8_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<uint8_t>, const DimsType&, nonstd::span<const usize>) const;
extern template nx::core::Result<> H5DatasetIO::readChunk<uint16_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<uint16_t>, const DimsType&, nonstd::span<const usize>) const;
extern template nx::core::Result<> H5DatasetIO::readChunk<uint32_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<uint32_t>, const DimsType&, nonstd::span<const usize>) const;
extern template nx::core::Result<> H5DatasetIO::readChunk<uint64_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<uint64_t>, const DimsType&, nonstd::span<const usize>) const;
extern template nx::core::Result<> H5DatasetIO::readChunk<float>(const ChunkedDataInfo&, const DimsType&, nonstd::span<float>, const DimsType&, nonstd::span<const usize>) const;
extern template nx::core::Result<> H5DatasetIO::readChunk<double>(const ChunkedDataInfo&, const DimsType&, nonstd::span<double>, const DimsType&, nonstd::span<const usize>) const;
extern template nx::core::Result<> H5DatasetIO::readChunk<char>(const ChunkedDataInfo&, const DimsType&, nonstd::span<char>, const DimsType&, nonstd::span<const usize>) const;
#ifdef _WIN32
extern template nx::core::Result<> H5DatasetIO::readChunk<bool>(const ChunkedDataInfo&, const DimsType&, nonstd::span<bool>, const DimsType&, nonstd::span<const usize>) const;
#endif

extern template nx::core::Result<> H5DatasetIO::writeChunk<int8_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const int8_t>, const DimsType&, const DimsType&, nonstd::span<const usize>);
extern template nx::core::Result<> H5DatasetIO::writeChunk<int16_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const int16_t>, const DimsType&, const DimsType&, nonstd::span<const usize>);
extern template nx::core::Result<> H5DatasetIO::writeChunk<int32_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const int32_t>, const DimsType&, const DimsType&, nonstd::span<const usize>);
extern template nx::core::Result<> H5DatasetIO::writeChunk<int64_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const int64_t>, const DimsType&, const DimsType&, nonstd::span<const usize>);
extern template nx::core::Result<> H5DatasetIO::writeChunk<uint8_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const uint8_t>, const DimsType&, const DimsType&, nonstd::span<const usize>);
extern template nx::core::Result<> H5DatasetIO::writeChunk<uint16_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const uint16_t>, const DimsType&, const DimsType&,
                                                                     nonstd::span<const usize>);
extern template nx::core::Result<> H5DatasetIO::writeChunk<uint32_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const uint32_t>, const DimsType&, const DimsType&,
                                                                     nonstd::span<const usize>);
extern template nx::core::Result<> H5DatasetIO::writeChunk<uint64_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const uint64_t>, const DimsType&, const DimsType&,
                                                                     nonstd::span<const usize>);
extern template nx::core::Result<> H5DatasetIO::writeChunk<float>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const float>, const DimsType&, const DimsType&, nonstd::span<const usize>);
extern template nx::core::Result<> H5DatasetIO::writeChunk<double>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const double>, const DimsType&, const DimsType&, nonstd::span<const usize>);
extern template nx::core::Result<> H5DatasetIO::writeChunk<char>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const char>, const DimsType&, const DimsType&, nonstd::span<const usize>);
#ifdef _WIN32
extern template nx::core::Result<> H5DatasetIO::writeChunk<bool>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const bool>, const DimsType&, const DimsType&, nonstd::span<const usize>);
#endif
} // namespace nx::core::hdf5
