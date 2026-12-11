#pragma once

#include "simplnx/Utilities/Parsing/HDF5/H5.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5IdHandle.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/ObjectIO.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"

#include <H5Apublic.h>
#include <H5Dpublic.h>
#include <H5Ppublic.h>

#include <fmt/format.h>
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
class GroupIO;
/**
 * @struct ChunkedDataInfo
 * @brief Holds the handles that incremental chunk reads and writes use.
 *
 * The handles close when the struct is destroyed, so destroy it while holding support::ApiLock(),
 * or call DatasetIO::CloseChunkedDataset(), which takes the HDF5 lock, closes them and reports a failed dataset close.
 * Call CloseChunkedDataset() after writing chunks: destroying the struct discards the close result.
 */
struct SIMPLNX_EXPORT ChunkedDataInfo
{
  DatatypeIdHandle data_type;     ///< Copy of the native element type.
  DatasetIdHandle dataset_id;     ///< Second reference to the wrapper's dataset.
  DataspaceIdHandle dataspace_id; ///< Dataspace of the full dataset.
};

/**
 * @class DatasetIO
 * @brief Reads, writes, and inspects one HDF5 dataset.
 *
 * Public methods manage the process-wide nonrecursive HDF5 API lock. Internal
 * code must not hold that lock while it calls another public wrapper method.
 */
class SIMPLNX_EXPORT DatasetIO : public ObjectIO
{
public:
  friend class GroupIO;

  /**
   * @brief Constructs an invalid DatasetIO.
   */
  DatasetIO();

  /**
   * @brief Creates a dataset wrapper under one HDF5 parent.
   * @param parentId Specifies the parent HDF5 object.
   * @param dataName Specifies the dataset name.
   */
  DatasetIO(hid_t parentId, const std::string& dataName);

  DatasetIO(const DatasetIO& other) = delete;

  /**
   * @brief Moves dataset ownership.
   * @param other Provides dataset state.
   */
  DatasetIO(DatasetIO&& other) noexcept;

  DatasetIO& operator=(const DatasetIO& rhs) = delete;
  /**
   * @brief Closes the dataset this wrapper owns, then takes ownership of the other wrapper's dataset.
   * Any close error is discarded. Call close() first when the result matters.
   * Takes support::ApiLock() when a dataset is open, so do not call it while holding the HDF5 lock.
   * @param rhs The wrapper to move from. It is left empty unless assigned to itself.
   * @return This wrapper.
   */
  DatasetIO& operator=(DatasetIO&& rhs) noexcept;

  /**
   * @brief Releases the HDF5 dataset.
   */
  ~DatasetIO() noexcept override;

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

  hid_t getClassType() const;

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
   * @brief Reads the complete dataset into a caller span.
   * @tparam T Specifies the destination scalar type.
   * @param data Receives exactly the dataset element count.
   * @return Shape, codec, or HDF5 read error, or success.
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
   * @param tupleDims Specifies tuple dimensions.
   * @param componentDims Specifies component dimensions.
   * @return DataStore or null after size mismatch or read failure.
   */
  template <typename T>
  std::shared_ptr<AbstractDataStore<T>> readAsDataStore(const ShapeType& tupleDims, const ShapeType& componentDims) const;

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

#if 0
  /**
   * @brief Reads a chunk of the dataset into the given span. Requires the span to be the
   * correct size. Returns false if unable to read.
   * @tparam T
   * @param data
   */
  template <class T>
  nx::core::Result<> readChunkIntoSpan(nonstd::span<T> data, nonstd::span<const usize> offset, nonstd::span<const usize> chunkDims) const;
#endif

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
   * @brief Creates or replaces the dataset with typed values.
   * @tparam T Specifies the scalar type.
   * @param dims Specifies N-dimensional dataset shape.
   * @param values Provides exactly the shape's element count.
   * @return Shape, codec, or HDF5 create/write error, or success.
   *
   * Compressed eligible datasets use parallel chunk compression outside the HDF5 lock.
   */
  template <typename T>
  nx::core::Result<> writeSpan(const DimsType& dims, nonstd::span<const T> values);

  /**
   * @brief Creates a typed dataset without writing values.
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
   * @pre This wrapper already has an open dataset identifier.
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
   * @brief Closes the handles from initChunkedDataset() and leaves datasetInfo empty.
   *
   * When datasetInfo holds the last reference to the dataset (the wrapper was closed first), HDF5 writes the cached
   * chunks during this close, so a failed dataset close is reported. Close failures of the dataspace and the
   * datatype are not reported. If HDF5 keeps an id open after a failed close, datasetInfo keeps that handle, and
   * destroying it (under the HDF5 lock) tries the close again.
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
   * @param chunkDims Specifies selected chunk shape.
   * @param offset Specifies chunk-grid offsets.
   * @return Selection, shape, or HDF5 read error, or success.
   */
  template <typename T>
  nx::core::Result<> readChunk(const ChunkedDataInfo& chunkInfo, const DimsType& dims, nonstd::span<T> values, const DimsType& chunkDims, nonstd::span<const usize> offset) const;

  /**
   * @brief Writes one chunk selection through open chunk handles.
   * @tparam T Specifies the scalar type.
   * @param chunkInfo Provides open dataset handles.
   * @param dims Specifies full dataset shape.
   * @param values Provides selected values.
   * @param chunkDims Specifies nominal chunk shape.
   * @param trueChunkDims Specifies clipped boundary shape.
   * @param offset Specifies chunk-grid offsets.
   * @return Selection, shape, or HDF5 write error, or success.
   */
  template <typename T>
  nx::core::Result<> writeChunk(const ChunkedDataInfo& chunkInfo, const DimsType& dims, nonstd::span<const T> values, const DimsType& chunkDims, const DimsType& trueChunkDims,
                                nonstd::span<const usize> offset);

#if 0
  /**
   * @brief Returns the number of attributes in the object. Returns 0 if the
   * object is not valid.
   * @return usize
   */
  usize getNumAttributes() const override;

  /**
   * @brief Returns a vector with each attribute name.
   * @return std::vector<std::string>
   */
  std::vector<std::string> getAttributeNames() const override;

  /**
   * @brief Deletes the attribute with the specified name.
   * @param name
   */
  void deleteAttribute(const std::string& name) override;

  /**
   * @brief Creates an attribute with the specified name and value.
   * @param name
   * @param value
   */
  template <typename T>
  nx::core::Result<> createAttribute(const std::string& attributeName, const T& value)
  {
    try
    {
      auto dataset = openH5Dataset();
      if(dataset.hasAttribute(attributeName))
      {
        dataset.deleteAttribute(attributeName);
      }
      dataset.createAttribute(attributeName, value);
      return {};
    } catch(const std::exception& e)
    {
      try
      {
        return createScalarAttribute(attributeName, value);
      }
      catch (const std::exception& e)
      {
        std::string msg = fmt::format("Error writing Dataset Attribute '{}': {}", attributeName, e.what());
        return MakeErrorResult(-6452, msg);
      }
    }
  }

  /**
   * @brief Creates a string attribute with the specified name and value.
   * @param name
   * @param value
   */
  template <>
  nx::core::Result<> createAttribute<std::string>(const std::string& attributeName, const std::string& value)
  {
    auto dataset = openH5Dataset();
    if(dataset.hasAttribute(attributeName))
    {
      dataset.deleteAttribute(attributeName);
    }
    writeStringAttribute(dataset.getId(), attributeName, value);
    return {};
  }

  template <typename T>
  nx::core::Result<> createScalarAttribute(const std::string& attributeName, const T& value)
  {
    herr_t error = 0;
    nx::core::Result<> returnError = {};

    hid_t dataType = HdfTypeForPrimitive<T>();
    if(dataType == -1)
    {
      return MakeErrorResult(-101, "Cannot write specified data type");
    }

    int32_t rank = 1;
    hsize_t dims = 1;
    hid_t dataspaceId = H5Screate_simple(rank, &dims, nullptr);
    if(dataspaceId >= 0)
    {
      // Delete existing attribute
      auto result = deleteH5Attribute(attributeName);
      if(result.valid())
      {
        /* Create the attribute. */
        hid_t attributeId = H5Acreate(getId(), attributeName.c_str(), dataType, dataspaceId, H5P_DEFAULT, H5P_DEFAULT);
        if(attributeId >= 0)
        {
          /* Write the attribute data. */
          error = H5Awrite(attributeId, dataType, &value);
          if(error < 0)
          {
            returnError = MakeErrorResult(error, "Error Writing Attribute");
          }
        }
        /* Close the attribute. */
        error = H5Aclose(attributeId);
        if(error < 0)
        {
          returnError = MakeErrorResult(error, "Error Closing Attribute");
        }
      }
      /* Close the dataspace. */
      error = H5Sclose(dataspaceId);
      if(error < 0)
      {
        returnError = MakeErrorResult(error, "Error Closing Dataspace");
      }
    }
    else
    {
      returnError = MakeErrorResult(dataspaceId, "Invalid Dataspace ID");
    }

    return returnError;
  }

  template <typename T>
  nx::core::Result<> createVectorAttribute(const std::string& attributeName, const std::vector<T>& vector)
  {
    try
    {
      auto dataset = openH5Dataset();
      if(dataset.hasAttribute(attributeName))
      {
        dataset.deleteAttribute(attributeName);
      }
      dataset.createAttribute(attributeName, vector);
      return {};
    } catch(const std::exception& e)
    {
      DimsType dims{vector.size()};
      return createVectorAttribute(attributeName, dims, vector);
    }
  }

  template <typename T>
  nx::core::Result<> createVectorAttribute(const std::string& attributeName, const DimsType& dims, const std::vector<T>& vector)
  {
    nx::core::Result<> returnError = {};
    ErrorType error = 0;
    int32_t rank = static_cast<int32_t>(dims.size());

    hid_t dataType = HdfTypeForPrimitive<T>();
    if(dataType == -1)
    {
      return MakeErrorResult(-101, "Unknown data type");
    }
    std::vector<hsize_t> hDims(dims.size());
    std::transform(dims.begin(), dims.end(), hDims.begin(), [](DimsType::value_type x) { return static_cast<hsize_t>(x); });
    hid_t dataspaceId = H5Screate_simple(rank, hDims.data(), nullptr);
    if(dataspaceId >= 0)
    {
      // Delete any existing attribute
      auto result = findAndDeleteAttribute();
      if(result.valid())
      {
        /* Create the attribute. */
        hid_t h5dId = getRawH5Id();
        hid_t attributeId = H5Acreate(h5dId, attributeName.c_str(), dataType, dataspaceId, H5P_DEFAULT, H5P_DEFAULT);
        if(attributeId >= 0)
        {
          /* Write the attribute data. */
          error = H5Awrite(attributeId, dataType, static_cast<const void*>(vector.data()));
          if(error < 0)
          {
            returnError = MakeErrorResult(error, "Error Writing Attribute");
          }
        }
        /* Close the attribute. */
        error = H5Aclose(attributeId);
        if(error < 0)
        {
          returnError = MakeErrorResult(error, "Error Closing Attribute");
        }
      }
      /* Close the dataspace. */
      error = H5Sclose(dataspaceId);
      if(error < 0)
      {
        returnError = MakeErrorResult(error, "Error Closing Dataspace");
      }
    }
    else
    {
      returnError = MakeErrorResult(dataspaceId, "Error Opening Dataspace ID");
    }

    return returnError;
  }

  /**
   * @brief Reads an attribute with the specified name.
   * @param name
   * @param value
   */
  template <typename T>
  void readAttribute(const std::string& attributeName, T& value) const
  {
    auto dataset = openH5Dataset();
    if(dataset.hasAttribute(attributeName))
    {
      dataset.getAttribute(attributeName).read(value);
    }
  }

  /**
   * @brief Reads a string attribute with the specified name.
   * @param name
   * @param value
   */
  template <>
  void readAttribute<std::string>(const std::string& attributeName, std::string& value) const
  {
    auto dataset = openH5Dataset();
    if(dataset.hasAttribute(attributeName))
    {
      auto attrib = dataset.getAttribute(attributeName);
      value = readStringAttribute(attrib.getId());
    }
  }
#endif

  /**
   * @brief Checks if the dataset already exists in HDF5 file.
   * @return True if the dataset exists.
   */
  bool exists() const;

  std::string getFilterName() const;

  /**
   * @brief Closes the dataset and reports whether HDF5 closed it.
   * Takes support::ApiLock() when the dataset is open, so do not call it while holding the HDF5 lock.
   * @return Success, also when the dataset is already closed, or -20622 if HDF5 cannot close the dataset.
   */
  Result<> close() override;

protected:
  /**
   * @brief Deletes one dataset attribute when it exists.
   * @param name Specifies the attribute.
   * @return HDF5 deletion error or success.
   */
  nx::core::Result<> deleteH5Attribute(const std::string& name);

#if 0
  /**
   * @brief Finds and deletes any existing attribute with the current name.
   * Returns any error that might occur when deleting the attribute.
   * @return nx::core::Result<>
   */
  nx::core::Result<> findAndDeleteAttribute();
#endif

  /**
   * @brief Opens the target HDF5 dataset.
   * @return Dataset ID, or a negative HDF5 error value.
   */
  hid_t open() const override;

  /** @copydoc ObjectIO::storedId() */
  hid_t storedId() const override;

  /** @copydoc ObjectIO::storeId() */
  void storeId(hid_t id) const override;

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

  mutable DatasetIdHandle m_DatasetId;
  int32 m_CompressionLevel = 0;
};

extern template std::vector<int8_t> DatasetIO::readAsVector() const;
extern template std::vector<int16_t> DatasetIO::readAsVector() const;
extern template std::vector<int32_t> DatasetIO::readAsVector() const;
extern template std::vector<int64_t> DatasetIO::readAsVector() const;
extern template std::vector<uint8_t> DatasetIO::readAsVector() const;
extern template std::vector<uint16_t> DatasetIO::readAsVector() const;
extern template std::vector<uint32_t> DatasetIO::readAsVector() const;
extern template std::vector<uint64_t> DatasetIO::readAsVector() const;
#ifdef __APPLE__
extern template std::vector<usize> DatasetIO::readAsVector() const;
#endif
extern template std::vector<float> DatasetIO::readAsVector() const;
extern template std::vector<double> DatasetIO::readAsVector() const;
#ifdef _WIN32
extern template std::vector<bool> DatasetIO::readAsVector() const;
#endif

extern template std::shared_ptr<AbstractDataStore<int8_t>> DatasetIO::readAsDataStore<int8_t>() const;
extern template std::shared_ptr<AbstractDataStore<int16_t>> DatasetIO::readAsDataStore<int16_t>() const;
extern template std::shared_ptr<AbstractDataStore<int32_t>> DatasetIO::readAsDataStore<int32_t>() const;
extern template std::shared_ptr<AbstractDataStore<int64_t>> DatasetIO::readAsDataStore<int64_t>() const;
extern template std::shared_ptr<AbstractDataStore<uint8_t>> DatasetIO::readAsDataStore<uint8_t>() const;
extern template std::shared_ptr<AbstractDataStore<uint16_t>> DatasetIO::readAsDataStore<uint16_t>() const;
extern template std::shared_ptr<AbstractDataStore<uint32_t>> DatasetIO::readAsDataStore<uint32_t>() const;
extern template std::shared_ptr<AbstractDataStore<uint64_t>> DatasetIO::readAsDataStore<uint64_t>() const;
#ifdef __APPLE__
// extern template std::shared_ptr<AbstractDataStore<size_t>> DatasetIO::readAsDataStore<size_t>() const;
#endif
extern template std::shared_ptr<AbstractDataStore<float>> DatasetIO::readAsDataStore<float>() const;
extern template std::shared_ptr<AbstractDataStore<double>> DatasetIO::readAsDataStore<double>() const;
extern template std::shared_ptr<AbstractDataStore<bool>> DatasetIO::readAsDataStore<bool>() const;

extern template std::shared_ptr<AbstractDataStore<int8_t>> DatasetIO::readAsDataStore<int8_t>(const ShapeType&, const ShapeType&) const;
extern template std::shared_ptr<AbstractDataStore<int16_t>> DatasetIO::readAsDataStore<int16_t>(const ShapeType&, const ShapeType&) const;
extern template std::shared_ptr<AbstractDataStore<int32_t>> DatasetIO::readAsDataStore<int32_t>(const ShapeType&, const ShapeType&) const;
extern template std::shared_ptr<AbstractDataStore<int64_t>> DatasetIO::readAsDataStore<int64_t>(const ShapeType&, const ShapeType&) const;
extern template std::shared_ptr<AbstractDataStore<uint8_t>> DatasetIO::readAsDataStore<uint8_t>(const ShapeType&, const ShapeType&) const;
extern template std::shared_ptr<AbstractDataStore<uint16_t>> DatasetIO::readAsDataStore<uint16_t>(const ShapeType&, const ShapeType&) const;
extern template std::shared_ptr<AbstractDataStore<uint32_t>> DatasetIO::readAsDataStore<uint32_t>(const ShapeType&, const ShapeType&) const;
extern template std::shared_ptr<AbstractDataStore<uint64_t>> DatasetIO::readAsDataStore<uint64_t>(const ShapeType&, const ShapeType&) const;
#ifdef __APPLE__
// extern template std::shared_ptr<AbstractDataStore<size_t>> DatasetIO::readAsDataStore<size_t>(const ShapeType&, const ShapeType&) const;
#endif
extern template std::shared_ptr<AbstractDataStore<float>> DatasetIO::readAsDataStore<float>(const ShapeType&, const ShapeType&) const;
extern template std::shared_ptr<AbstractDataStore<double>> DatasetIO::readAsDataStore<double>(const ShapeType&, const ShapeType&) const;
extern template std::shared_ptr<AbstractDataStore<bool>> DatasetIO::readAsDataStore<bool>(const ShapeType&, const ShapeType&) const;

extern template nx::core::Result<> DatasetIO::readIntoSpan<int8_t>(nonstd::span<int8_t>) const;
extern template nx::core::Result<> DatasetIO::readIntoSpan<int16_t>(nonstd::span<int16_t>) const;
extern template nx::core::Result<> DatasetIO::readIntoSpan<int32_t>(nonstd::span<int32_t>) const;
extern template nx::core::Result<> DatasetIO::readIntoSpan<int64_t>(nonstd::span<int64_t>) const;
extern template nx::core::Result<> DatasetIO::readIntoSpan<uint8_t>(nonstd::span<uint8_t>) const;
extern template nx::core::Result<> DatasetIO::readIntoSpan<uint16_t>(nonstd::span<uint16_t>) const;
extern template nx::core::Result<> DatasetIO::readIntoSpan<uint32_t>(nonstd::span<uint32_t>) const;
extern template nx::core::Result<> DatasetIO::readIntoSpan<uint64_t>(nonstd::span<uint64_t>) const;
extern template nx::core::Result<> DatasetIO::readIntoSpan<float>(nonstd::span<float>) const;
extern template nx::core::Result<> DatasetIO::readIntoSpan<double>(nonstd::span<double>) const;
template <>
SIMPLNX_EXPORT nx::core::Result<> DatasetIO::readIntoSpan<bool>(nonstd::span<bool> /*data*/) const;

extern template nx::core::Result<> DatasetIO::readIntoSpan<int8_t>(nonstd::span<int8_t>, const std::optional<std::vector<uint64>>&, const std::optional<std::vector<uint64>>&) const;
extern template nx::core::Result<> DatasetIO::readIntoSpan<int16_t>(nonstd::span<int16_t>, const std::optional<std::vector<uint64>>&, const std::optional<std::vector<uint64>>&) const;
extern template nx::core::Result<> DatasetIO::readIntoSpan<int32_t>(nonstd::span<int32_t>, const std::optional<std::vector<uint64>>&, const std::optional<std::vector<uint64>>&) const;
extern template nx::core::Result<> DatasetIO::readIntoSpan<int64_t>(nonstd::span<int64_t>, const std::optional<std::vector<uint64>>&, const std::optional<std::vector<uint64>>&) const;
extern template nx::core::Result<> DatasetIO::readIntoSpan<uint8_t>(nonstd::span<uint8_t>, const std::optional<std::vector<uint64>>&, const std::optional<std::vector<uint64>>&) const;
extern template nx::core::Result<> DatasetIO::readIntoSpan<uint16_t>(nonstd::span<uint16_t>, const std::optional<std::vector<uint64>>&, const std::optional<std::vector<uint64>>&) const;
extern template nx::core::Result<> DatasetIO::readIntoSpan<uint32_t>(nonstd::span<uint32_t>, const std::optional<std::vector<uint64>>&, const std::optional<std::vector<uint64>>&) const;
extern template nx::core::Result<> DatasetIO::readIntoSpan<uint64_t>(nonstd::span<uint64_t>, const std::optional<std::vector<uint64>>&, const std::optional<std::vector<uint64>>&) const;
extern template nx::core::Result<> DatasetIO::readIntoSpan<float>(nonstd::span<float>, const std::optional<std::vector<uint64>>&, const std::optional<std::vector<uint64>>&) const;
extern template nx::core::Result<> DatasetIO::readIntoSpan<double>(nonstd::span<double>, const std::optional<std::vector<uint64>>&, const std::optional<std::vector<uint64>>&) const;
template <>
SIMPLNX_EXPORT nx::core::Result<> DatasetIO::readIntoSpan<bool>(nonstd::span<bool> /*data*/, const std::optional<std::vector<uint64>>& /*start*/,
                                                                const std::optional<std::vector<uint64>>& /*count*/) const;

#if 0
extern template nx::core::Result<> DatasetIO::readChunkIntoSpan<bool>(nonstd::span<bool>, nonstd::span<const usize>, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunkIntoSpan<char>(nonstd::span<char>, nonstd::span<const usize>, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunkIntoSpan<int8_t>(nonstd::span<int8_t>, nonstd::span<const usize>, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunkIntoSpan<int16_t>(nonstd::span<int16_t>, nonstd::span<const usize>, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunkIntoSpan<int32_t>(nonstd::span<int32_t>, nonstd::span<const usize>, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunkIntoSpan<int64_t>(nonstd::span<int64_t>, nonstd::span<const usize>, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunkIntoSpan<uint8_t>(nonstd::span<uint8_t>, nonstd::span<const usize>, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunkIntoSpan<uint16_t>(nonstd::span<uint16_t>, nonstd::span<const usize>, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunkIntoSpan<uint32_t>(nonstd::span<uint32_t>, nonstd::span<const usize>, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunkIntoSpan<uint64_t>(nonstd::span<uint64_t>, nonstd::span<const usize>, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunkIntoSpan<float>(nonstd::span<float>, nonstd::span<const usize>, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunkIntoSpan<double>(nonstd::span<double>, nonstd::span<const usize>, nonstd::span<const usize>) const;
#endif

extern template nx::core::Result<> DatasetIO::writeSpan<int8_t>(const DimsType&, nonstd::span<const int8_t>);
extern template nx::core::Result<> DatasetIO::writeSpan<int16_t>(const DimsType&, nonstd::span<const int16_t>);
extern template nx::core::Result<> DatasetIO::writeSpan<int32_t>(const DimsType&, nonstd::span<const int32_t>);
extern template nx::core::Result<> DatasetIO::writeSpan<int64_t>(const DimsType&, nonstd::span<const int64_t>);
extern template nx::core::Result<> DatasetIO::writeSpan<uint8_t>(const DimsType&, nonstd::span<const uint8_t>);
extern template nx::core::Result<> DatasetIO::writeSpan<uint16_t>(const DimsType&, nonstd::span<const uint16_t>);
extern template nx::core::Result<> DatasetIO::writeSpan<uint32_t>(const DimsType&, nonstd::span<const uint32_t>);
extern template nx::core::Result<> DatasetIO::writeSpan<uint64_t>(const DimsType&, nonstd::span<const uint64_t>);
extern template nx::core::Result<> DatasetIO::writeSpan<float>(const DimsType&, nonstd::span<const float>);
extern template nx::core::Result<> DatasetIO::writeSpan<double>(const DimsType&, nonstd::span<const double>);
#ifdef _WIN32
extern template nx::core::Result<> DatasetIO::writeSpan<bool>(const DimsType&, nonstd::span<const bool>);
#endif

extern template Result<ChunkedDataInfo> DatasetIO::initChunkedDataset<int8_t>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> DatasetIO::initChunkedDataset<int16_t>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> DatasetIO::initChunkedDataset<int32_t>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> DatasetIO::initChunkedDataset<int64_t>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> DatasetIO::initChunkedDataset<uint8_t>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> DatasetIO::initChunkedDataset<uint16_t>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> DatasetIO::initChunkedDataset<uint32_t>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> DatasetIO::initChunkedDataset<uint64_t>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> DatasetIO::initChunkedDataset<float>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> DatasetIO::initChunkedDataset<double>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> DatasetIO::initChunkedDataset<bool>(const DimsType&, const DimsType&) const;
extern template Result<ChunkedDataInfo> DatasetIO::initChunkedDataset<char>(const DimsType&, const DimsType&) const;
#ifdef _WIN32
extern template Result<ChunkedDataInfo> DatasetIO::initChunkedDataset<bool>(const DimsType&, const DimsType&) const;
#endif

extern template nx::core::Result<> DatasetIO::readChunk<int8_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<int8_t>, const DimsType&, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunk<int16_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<int16_t>, const DimsType&, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunk<int32_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<int32_t>, const DimsType&, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunk<int64_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<int64_t>, const DimsType&, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunk<uint8_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<uint8_t>, const DimsType&, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunk<uint16_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<uint16_t>, const DimsType&, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunk<uint32_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<uint32_t>, const DimsType&, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunk<uint64_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<uint64_t>, const DimsType&, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunk<float>(const ChunkedDataInfo&, const DimsType&, nonstd::span<float>, const DimsType&, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunk<double>(const ChunkedDataInfo&, const DimsType&, nonstd::span<double>, const DimsType&, nonstd::span<const usize>) const;
extern template nx::core::Result<> DatasetIO::readChunk<char>(const ChunkedDataInfo&, const DimsType&, nonstd::span<char>, const DimsType&, nonstd::span<const usize>) const;
#ifdef _WIN32
extern template nx::core::Result<> DatasetIO::readChunk<bool>(const ChunkedDataInfo&, const DimsType&, nonstd::span<bool>, const DimsType&, nonstd::span<const usize>) const;
#endif

extern template nx::core::Result<> DatasetIO::writeChunk<int8_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const int8_t>, const DimsType&, const DimsType&, nonstd::span<const usize>);
extern template nx::core::Result<> DatasetIO::writeChunk<int16_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const int16_t>, const DimsType&, const DimsType&, nonstd::span<const usize>);
extern template nx::core::Result<> DatasetIO::writeChunk<int32_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const int32_t>, const DimsType&, const DimsType&, nonstd::span<const usize>);
extern template nx::core::Result<> DatasetIO::writeChunk<int64_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const int64_t>, const DimsType&, const DimsType&, nonstd::span<const usize>);
extern template nx::core::Result<> DatasetIO::writeChunk<uint8_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const uint8_t>, const DimsType&, const DimsType&, nonstd::span<const usize>);
extern template nx::core::Result<> DatasetIO::writeChunk<uint16_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const uint16_t>, const DimsType&, const DimsType&, nonstd::span<const usize>);
extern template nx::core::Result<> DatasetIO::writeChunk<uint32_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const uint32_t>, const DimsType&, const DimsType&, nonstd::span<const usize>);
extern template nx::core::Result<> DatasetIO::writeChunk<uint64_t>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const uint64_t>, const DimsType&, const DimsType&, nonstd::span<const usize>);
extern template nx::core::Result<> DatasetIO::writeChunk<float>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const float>, const DimsType&, const DimsType&, nonstd::span<const usize>);
extern template nx::core::Result<> DatasetIO::writeChunk<double>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const double>, const DimsType&, const DimsType&, nonstd::span<const usize>);
extern template nx::core::Result<> DatasetIO::writeChunk<char>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const char>, const DimsType&, const DimsType&, nonstd::span<const usize>);
#ifdef _WIN32
extern template nx::core::Result<> DatasetIO::writeChunk<bool>(const ChunkedDataInfo&, const DimsType&, nonstd::span<const bool>, const DimsType&, const DimsType&, nonstd::span<const usize>);
#endif
} // namespace nx::core::hdf5
