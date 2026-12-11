#pragma once

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5ErrorPrintingGuard.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5IdHandle.hpp"
#include "simplnx/simplnx_export.hpp"

#include <H5Apublic.h>
#include <H5Ipublic.h>
#include <H5Opublic.h>
#include <H5Ppublic.h>
#include <H5Spublic.h>
#include <H5Tpublic.h>

#include <fmt/format.h>

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

/**
 * @namespace nx::core::HDF5
 * @brief Provides process-locked HDF5 object wrappers.
 */
namespace nx::core::hdf5
{
class FileIO;
class GroupIO;

/**
 * @namespace support
 * @brief Provides shared HDF5 synchronization support.
 */
namespace support
{
/**
 * @brief Returns the process-wide nonrecursive HDF5 API mutex.
 * @return Shared mutex.
 *
 * This forward declaration avoids an H5Support include cycle.
 */
SIMPLNX_EXPORT std::mutex& ApiLock();
} // namespace support

/**
 * @class ObjectIO
 * @brief Base wrapper for one HDF5 file, group, or dataset object.
 *
 * Public HDF5 operations use support::ApiLock(). A public wrapper method must
 * not run while the caller holds that nonrecursive lock.
 */
class SIMPLNX_EXPORT ObjectIO
{
public:
  /**
   * @enum ObjectType
   * @brief Identifies the wrapped HDF5 object category.
   */
  enum class ObjectType
  {
    File,    ///< Identifies a file wrapper.
    Group,   ///< Identifies a group wrapper.
    Dataset, ///< Identifies a dataset wrapper.
    Unknown  ///< Identifies no known wrapper category.
  };

  /**
   * @typedef DimsType
   * @brief Defines an HDF5 dimension vector.
   */
  using DimsType = std::vector<usize>;

  /**
   * @brief Constructs an invalid ObjectIO.
   */
  ObjectIO();

  ObjectIO(const ObjectIO& other) = delete;
  ObjectIO& operator=(const ObjectIO& other) = delete;

  /**
   * @brief Destroys the wrapper. ObjectIO owns no HDF5 id. Each derived wrapper closes its own id.
   */
  virtual ~ObjectIO() noexcept;

  /**
   * @brief Tests whether this wrapper has a valid target.
   * @return True for a valid target.
   */
  virtual bool isValid() const;

  /**
   * @brief Returns the HDF5 object name.
   * @return Name, or empty string for an invalid object.
   */
  virtual std::string getName() const;

  /**
   * @brief Returns the HDF5 path from the parent ID.
   * @return Path, or empty string for an invalid object.
   */
  virtual std::string getNamePath() const;

  /**
   * @brief Returns the stored HDF5 object path.
   * @return Object path.
   */
  virtual std::string getObjectPath() const;

  /**
   * @brief Returns the wrapper category.
   * @return Object type.
   */
  ObjectType getObjectType() const;

  /**
   * @brief Returns the parent object name.
   * @return Name, or empty string for an invalid object.
   */
  static std::string GetParentName();

  /**
   * @brief Returns object attribute count.
   * @return Attribute count, or 0 for an invalid object.
   */
  usize getNumAttributes() const;

  /**
   * @brief Returns all attribute names.
   * @return Names, or empty vector for an invalid object.
   */
  std::vector<std::string> getAttributeNames() const;

  /**
   * @brief Returns one attribute name by index.
   * @param id Specifies the zero-based attribute index.
   * @return Name, or empty string for an invalid index.
   */
  std::string getAttributeNameByIndex(int64 id) const;

  /**
   * @brief Deletes one attribute.
   * @param name Specifies the attribute.
   */
  void deleteAttribute(const std::string& name) const;

  /**
   * @brief Tests whether one attribute exists.
   * @param name Specifies the attribute.
   * @return True if the attribute exists.
   */
  bool hasAttribute(const std::string& name) const;

  /**
   * @brief Deletes all object attributes.
   */
  void deleteAttributes() const;

  /**
   * @brief Reads one string attribute.
   * @param attributeName Specifies the attribute.
   * @return String value or HDF5 read error.
   */
  Result<std::string> readStringAttribute(const std::string& attributeName) const;

  /**
   * @brief Reads one scalar attribute.
   * @tparam T Specifies the scalar type.
   * @param attributeName Specifies the attribute.
   * @return Scalar value, shape error, or HDF5 read error.
   */
  template <typename T>
  Result<T> readScalarAttribute(const std::string& attributeName) const
  {
    if(getId() <= 0)
    {
      return MakeErrorResult<T>(-970, fmt::format("Cannot read attribute '{}'. Object '{}' is invalid", attributeName, getName()));
    }

    auto vectorResult = readVectorAttribute<T>(attributeName);
    if(vectorResult.invalid())
    {
      return ConvertInvalidResult<T>(std::move(vectorResult));
    }
    auto vector = std::move(vectorResult.value());
    if(vector.size() != 1)
    {
      std::string ss = fmt::format("Attribute values of unexpected size. One value expected. {} values read", std::to_string(vector.size()));
      std::cout << ss << '\n';
      return MakeErrorResult<T>(-972, ss);
    }

    return {vector[0]};
  }

  /**
   * @brief Reads one vector attribute.
   * @tparam T Specifies the scalar type.
   * @param attributeName Specifies the attribute.
   * @return Values, -102 if the attribute is not numeric, -20636 if its number of values cannot be read, or the HDF5
   * open or read error.
   */
  template <typename T>
  Result<std::vector<T>> readVectorAttribute(const std::string& attributeName) const
  {
    // getId() and getName() can take support::ApiLock(), so call them before locking.
    const hid_t objectId = getId();
    const std::string objectName = getName();
    if(objectId <= 0)
    {
      return MakeErrorResult<std::vector<T>>(-1, fmt::format("Cannot Read Attribute '{}' within Invalid Object '{}'", attributeName, objectName));
    }

    const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    AttributeIdHandle attribute;
    {
      const H5ErrorPrintingGuard printingGuard;
      attribute = AttributeIdHandle{H5Aopen(objectId, attributeName.c_str(), H5P_DEFAULT)};
    }
    if(!attribute.isValid())
    {
      return MakeErrorResult<std::vector<T>>(attribute.get(), fmt::format("Error Opening Attribute '{}' within '{}'", attributeName, objectName));
    }

    const DatatypeIdHandle fileType{H5Aget_type(attribute.get())};
    const auto typeClass = fileType.isValid() ? H5Tget_class(fileType.get()) : H5T_NO_CLASS;
    if(typeClass != H5T_INTEGER && typeClass != H5T_FLOAT && typeClass != H5T_ENUM)
    {
      return MakeErrorResult<std::vector<T>>(-102, fmt::format("Attribute '{}' within '{}' is not numeric.", attributeName, objectName));
    }
    const DataspaceIdHandle space{H5Aget_space(attribute.get())};
    const hssize_t numElements = space.isValid() ? H5Sget_simple_extent_npoints(space.get()) : -1;
    if(numElements < 0)
    {
      return MakeErrorResult<std::vector<T>>(-20636, fmt::format("Cannot read the number of values of attribute '{}' within '{}'.", attributeName, objectName));
    }
    std::vector<T> values(static_cast<usize>(numElements));
    herr_t error = 0;
    if(!values.empty())
    {
      const hid_t memoryTypeId = HdfTypeForPrimitive<T>();
      error = memoryTypeId < 0 ? -1 : H5Aread(attribute.get(), memoryTypeId, values.data());
    }
    if(error < 0)
    {
      std::string ss = fmt::format("Error Reading Vector Attribute '{}'.", attributeName);
      return MakeErrorResult<std::vector<T>>(error, ss);
    }

    return {values};
  }

  /**
   * @brief Creates or replaces one string attribute.
   * @param attributeName Specifies the attribute.
   * @param value Specifies the string value.
   * @return -20635 if the attribute cannot be created, the HDF5 status if the write fails, or -20632 if it fails to close, even after a failed write.
   *
   * Takes support::ApiLock(), so do not call it while holding the HDF5 lock.
   */
  Result<> writeStringAttribute(const std::string& attributeName, const std::string& value) const;

  /**
   * @brief Creates or replaces one scalar attribute.
   * @tparam T Specifies the scalar type.
   * @param attributeName Specifies the attribute.
   * @param value Specifies the scalar value.
   * @return -101 if the native HDF5 type is unavailable, -1 if the dataspace cannot be created, -20633 if the attribute cannot be
   * created, the HDF5 status if the write fails, or -20630 if it fails to close, even after a failed write.
   * @throws std::runtime_error If T is not a supported scalar type.
   *
   * Takes support::ApiLock(), so do not call it while holding the HDF5 lock.
   */
  template <typename T>
  Result<> writeScalarAttribute(const std::string& attributeName, const T& value)
  {
    // getId() can take support::ApiLock(), so call it before locking.
    const hid_t objectId = getId();
    const std::string objectName = getAttributeOwnerName();
    const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    const hid_t dataType = HdfTypeForPrimitive<T>();
    if(dataType == -1)
    {
      return MakeErrorResult(-101, "Cannot write specified data type");
    }
    const hsize_t size = 1;
    const DataspaceIdHandle space{H5Screate_simple(1, &size, nullptr)};
    if(!space.isValid())
    {
      return MakeErrorResult(space.get(), "Invalid Dataspace ID");
    }
    deleteAttributeLocked(attributeName);
    AttributeIdHandle attribute{H5Acreate(objectId, attributeName.c_str(), dataType, space.get(), H5P_DEFAULT, H5P_DEFAULT)};
    if(!attribute.isValid())
    {
      return MakeErrorResult(-20633, fmt::format("Cannot create HDF5 attribute '{}' on '{}'.", attributeName, objectName));
    }
    const herr_t error = H5Awrite(attribute.get(), dataType, &value);
    if(attribute.close() < 0)
    {
      return MakeErrorResult(-20630, fmt::format("Cannot close HDF5 attribute '{}' on '{}'.", attributeName, objectName));
    }
    if(error < 0)
    {
      return MakeErrorResult(error, "Error Writing Attribute");
    }
    return {};
  }

  /**
   * @brief Creates or replaces one vector attribute.
   * @tparam T Specifies the scalar type.
   * @param attributeName Specifies the attribute.
   * @param value Specifies vector values.
   * @return -101 if the native HDF5 type is unavailable, -1 if the dataspace cannot be created, -20634 if the attribute cannot be
   * created, the HDF5 status if the write fails, or -20631 if it fails to close, even after a failed write.
   * @throws std::runtime_error If T is not a supported scalar type.
   *
   * Takes support::ApiLock(), so do not call it while holding the HDF5 lock.
   */
  template <typename T>
  Result<> writeVectorAttribute(const std::string& attributeName, const std::vector<T>& value)
  {
    // getId() can take support::ApiLock(), so call it before locking.
    const hid_t objectId = getId();
    const std::string objectName = getAttributeOwnerName();
    const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());
    const hid_t dataType = HdfTypeForPrimitive<T>();
    if(dataType == -1)
    {
      return MakeErrorResult(-101, "Unknown data type");
    }
    const hsize_t size = value.size();
    const DataspaceIdHandle space{H5Screate_simple(1, &size, nullptr)};
    if(!space.isValid())
    {
      return MakeErrorResult(space.get(), "Error Opening Dataspace ID");
    }
    deleteAttributeLocked(attributeName);
    AttributeIdHandle attribute{H5Acreate(objectId, attributeName.c_str(), dataType, space.get(), H5P_DEFAULT, H5P_DEFAULT)};
    if(!attribute.isValid())
    {
      return MakeErrorResult(-20634, fmt::format("Cannot create HDF5 attribute '{}' on '{}'.", attributeName, objectName));
    }
    const herr_t error = value.empty() ? 0 : H5Awrite(attribute.get(), dataType, value.data());
    if(attribute.close() < 0)
    {
      return MakeErrorResult(-20631, fmt::format("Cannot close HDF5 attribute '{}' on '{}'.", attributeName, objectName));
    }
    if(error < 0)
    {
      return MakeErrorResult(error, "Error Writing Attribute");
    }
    return {};
  }

  /**
   * @brief Returns the HDF5 file path.
   * @return File path, or empty path when unavailable.
   */
  std::filesystem::path getFilePath() const;

  /**
   * @brief Returns the parent FileIO.
   * @return Parent pointer, or null when this object is a file.
   */
  virtual FileIO* parentFile() const;

  /**
   * @brief Returns a pointer to the parent GroupIO. Returns null if there is no known parent.
   * @return GroupIO*
   */
  // GroupIO* parentGroup() const;

#if 0
  /**
   * @brief Returns the HighFive::File for the current IO handler.
   * Returns an empty optional if the file could not be determined.
   *
   * This method should only be called by simplnx HDF5 IO wrapper classes.
   * @return std::optional<HighFive::File>
   */
  virtual std::optional<HighFive::File> h5File() const;
#endif

  /**
   * @brief Returns or opens the HDF5 object ID.
   * @return Object ID, or a negative HDF5 error value.
   * @note Use only from HDF5 wrapper classes.
   */
  hid_t getId() const;

  /**
   * @brief Gives up ownership of the stored id without opening or closing it. Does not take support::ApiLock().
   * The caller then owns the id and must close it while holding the HDF5 lock.
   * @return The id, or H5I_INVALID_HID if the wrapper holds none.
   */
  hid_t releaseId();

  /**
   * @brief Closes the owned id and reports whether HDF5 closed it.
   *
   * Call it after writing user data. The destructor also closes the id, but it discards the result.
   * Takes support::ApiLock() when an id is open, so do not call it while holding the HDF5 lock.
   * @return Success, also when no id is open, or the derived wrapper's close error.
   */
  virtual Result<> close() = 0;

  hid_t getParentId() const;

protected:
  /**
   * @brief Moves the file path, object name and parent id. Each derived wrapper moves its own id handle.
   *
   * Protected so that a wrapper cannot be moved through an ObjectIO reference: that would move the metadata
   * without the id, and the destination would then name one object and write to another.
   * @param other The wrapper to move from.
   */
  ObjectIO(ObjectIO&& other) noexcept;

  /**
   * @brief Replaces the file path, object name and parent id. Each derived wrapper moves its own id handle.
   *
   * Protected for the same reason as the move constructor. Move a FileIO, GroupIO or DatasetIO as its own type.
   * @param other The wrapper to move from.
   * @return This wrapper.
   */
  ObjectIO& operator=(ObjectIO&& other) noexcept;

  /**
   * @brief Deletes the named attribute if the object has one.
   * @param name The attribute name.
   * @pre The object is open and the caller holds support::ApiLock().
   */
  void deleteAttributeLocked(const std::string& name) const;

  /**
   * @brief Maps a C++ scalar type to its native HDF5 type.
   * @tparam T Specifies the scalar type.
   * @return Native HDF5 type ID.
   * @throws std::runtime_error If T is unsupported.
   */
  template <typename T>
  static hid_t HdfTypeForPrimitive()
  {
    if constexpr(std::is_same_v<T, float>)
    {
      return H5T_NATIVE_FLOAT;
    }
    else if constexpr(std::is_same_v<T, double>)
    {
      return H5T_NATIVE_DOUBLE;
    }
    else if constexpr(std::is_same_v<T, int8>)
    {
      return H5T_NATIVE_INT8;
    }
    else if constexpr(std::is_same_v<T, uint8> || std::is_same_v<T, bool>)
    {
      return H5T_NATIVE_UINT8;
    }
    else if constexpr(std::is_same_v<T, char>)
    {
      if constexpr(std::is_signed_v<char>)
      {
        return H5T_NATIVE_INT8;
      }
      else
      {
        return H5T_NATIVE_UINT8;
      }
    }
    else if constexpr(std::is_same_v<T, int16>)
    {
      return H5T_NATIVE_INT16;
    }
    else if constexpr(std::is_same_v<T, uint16>)
    {
      return H5T_NATIVE_UINT16;
    }
    else if constexpr(std::is_same_v<T, int32>)
    {
      return H5T_NATIVE_INT32;
    }
    else if constexpr(std::is_same_v<T, uint32>)
    {
      return H5T_NATIVE_UINT32;
    }
    else if constexpr(std::is_same_v<T, int64>)
    {
      return H5T_NATIVE_INT64;
    }
    else if constexpr(std::is_same_v<T, uint64> || std::is_same_v<T, usize>)
    {
      return H5T_NATIVE_UINT64;
    }
    else
    {
      throw std::runtime_error("HdfTypeForPrimitive does not support this type");
      return -1;
    }
  }

  /**
   * @brief Creates a wrapper from file and object paths.
   * @param filepath Specifies the HDF5 file.
   * @param objectPath Specifies the object path.
   */
  ObjectIO(std::filesystem::path filepath, std::string objectPath);
  /**
   * @brief Creates a wrapper from a parent ID and child name.
   * @param parentId Specifies the parent HDF5 object.
   * @param objectName Specifies the child object name.
   */
  ObjectIO(hid_t parentId, std::string objectName);

  /**
   * @brief Sets the target HDF5 file path.
   * @param filepath Specifies the file.
   */
  void setFilePath(const std::filesystem::path& filepath);

  /**
   * @brief Sets the HDF5 object name.
   * @param name Specifies the name.
   */
  void setName(const std::string& name);

  /**
   * @brief Returns the stored id without opening the object or taking support::ApiLock().
   * @return The stored id, or H5I_INVALID_HID if none is stored.
   */
  virtual hid_t storedId() const = 0;

  /**
   * @brief Takes ownership of an id. The previous id is released, not closed, so close or release it first.
   * @param id The id to store. A value of zero or less leaves the wrapper empty.
   */
  virtual void storeId(hid_t id) const = 0;

  /**
   * @brief Stores an id without closing the previous one. Same as storeId().
   * @param id The id to store.
   * @deprecated Use releaseId() to give up ownership of the stored id.
   */
  void setId(hid_t id) const;

  /**
   * @brief Sets the parent HDF5 object ID.
   * @param parentId Specifies the parent ID.
   */
  void setParentId(hid_t parentId);

  /**
   * @brief Reads a string attribute by HDF5 attribute ID.
   * @param id Specifies the attribute ID.
   * @return String value, or empty string after a read failure.
   */
  std::string readStringAttribute(int64 id) const;

  /**
   * @brief Creates or replaces a string attribute on one HDF5 object.
   * @param objectId Specifies the object ID.
   * @param attributeName Specifies the attribute.
   * @param str Specifies the value.
   * @return HDF5 create/write error, or success.
   */
  Result<> writeStringAttribute(int64 objectId, const std::string& attributeName, const std::string& str);

  /**
   * @brief Tests whether the target HDF5 object is open.
   * @return True for an open object.
   */
  bool isOpen() const;
  /**
   * @brief Opens the target HDF5 object.
   * @return Object ID, or a negative HDF5 error value.
   */
  virtual hid_t open() const = 0;

private:
  /**
   * @brief Names the object in attribute error messages.
   * @return The stored object path, or the file path when the object path is empty.
   */
  std::string getAttributeOwnerName() const;

  std::filesystem::path m_FilePath;
  std::string m_ObjectName;
  hid_t m_ParentId = 0;
};
} // namespace nx::core::hdf5
