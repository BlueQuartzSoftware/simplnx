#include "H5Support.hpp"

#include <cstring>
#include <iostream>

#if SIMPLNX_BUILD_TESTS
namespace
{
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables) Per-thread test hook selects the id type whose next close fails.
thread_local H5I_type_t SFailCloseType = H5I_BADID;
} // namespace

void nx::core::hdf5::FailNextIdCloseForTesting(H5I_type_t type) noexcept
{
  SFailCloseType = type;
}

bool nx::core::hdf5::ConsumeIdCloseFailureForTesting(hid_t id) noexcept
{
  if(SFailCloseType == H5I_BADID || H5Iget_type(id) != SFailCloseType)
  {
    return false;
  }
  SFailCloseType = H5I_BADID;
  return true;
}
#endif

nx::core::hdf5::Type nx::core::hdf5::support::GetTypeFromIdLocked(hid_t typeId)
{
  if(typeId < 0)
  {
    return Type::unknown;
  }
  if(H5Tequal(typeId, H5T_NATIVE_INT8) > 0)
  {
    return Type::int8;
  }
  if(H5Tequal(typeId, H5T_NATIVE_INT16) > 0)
  {
    return Type::int16;
  }
  if(H5Tequal(typeId, H5T_NATIVE_INT32) > 0)
  {
    return Type::int32;
  }
  if(H5Tequal(typeId, H5T_NATIVE_INT64) > 0)
  {
    return Type::int64;
  }
  if(H5Tequal(typeId, H5T_NATIVE_UINT8) > 0)
  {
    return Type::uint8;
  }
  if(H5Tequal(typeId, H5T_NATIVE_UINT16) > 0)
  {
    return Type::uint16;
  }
  if(H5Tequal(typeId, H5T_NATIVE_UINT32) > 0)
  {
    return Type::uint32;
  }
  if(H5Tequal(typeId, H5T_NATIVE_UINT64) > 0)
  {
    return Type::uint64;
  }
  if(H5Tequal(typeId, H5T_NATIVE_FLOAT) > 0)
  {
    return Type::float32;
  }
  if(H5Tequal(typeId, H5T_NATIVE_DOUBLE) > 0)
  {
    return Type::float64;
  }

  return Type::unknown;
}

bool nx::core::hdf5::support::IsGroup(hid_t nodeId, const std::string& objectName)
{
  SIMPLNX_H5SUPPORT_MUTEX_LOCK()

  herr_t error = -1;
  H5O_info2_t objectInfo{};
  error = H5Oget_info_by_name3(nodeId, objectName.c_str(), &objectInfo, H5O_INFO_BASIC, H5P_DEFAULT);
  if(error < 0)
  {
    std::cout << "Error in method H5Oget_info_by_name()" << '\n';
    return false;
  }
  return objectInfo.type == H5O_TYPE_GROUP;
}

std::string nx::core::hdf5::support::GetObjectPath(hid_t locationId)
{
  SIMPLNX_H5SUPPORT_MUTEX_LOCK()

  size_t nameSize = 1 + H5Iget_name(locationId, nullptr, 0);
  std::vector<char> objectName(nameSize, 0);
  H5Iget_name(locationId, objectName.data(), nameSize);
  std::string objectPath(objectName.data());

  if((objectPath != "/") && (objectPath.at(0) == '/'))
  {
    objectPath.erase(0, 1);
  }

  return objectPath;
}

hid_t nx::core::hdf5::support::GetDatasetType(hid_t locationId, const std::string& datasetName)
{
  const std::lock_guard<std::mutex> hdf5Lock(ApiLock());
  DatasetIdHandle dataset{H5Dopen(locationId, datasetName.c_str(), H5P_DEFAULT)};
  if(!dataset.isValid())
  {
    return -1;
  }
  DatatypeIdHandle datatype{H5Dget_type(dataset.get())};
  const herr_t status = dataset.close();
  if(status < 0)
  {
    return status;
  }
  return datatype.release();
}

herr_t nx::core::hdf5::support::FindAttr(hid_t /*locationID*/, const char* name, const H5A_info_t* /*info*/, void* opData)
{
  /* Define a default zero value for return. This will cause the iterator to
   * continue if the palette attribute is not found yet.
   */
  int32 returnError = 0;

  char* attributeNamePtr = reinterpret_cast<char*>(opData);

  /* Define a positive value for return value if the attribute was found. This
   * will cause the iterator to immediately return that positive value,
   * indicating short-circuit success
   */
  if(std::strcmp(name, attributeNamePtr) == 0)
  {
    returnError = 1;
  }

  return returnError;
}

herr_t nx::core::hdf5::support::FindAttribute(hid_t locationId, const std::string& attributeName)
{
  SIMPLNX_H5SUPPORT_MUTEX_LOCK()

  hsize_t attributeNum = 0;
  herr_t returnError = 0;

  attributeNum = 0;
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast) H5Aiterate takes void* context and FindAttr only reads the name.
  returnError = H5Aiterate(locationId, H5_INDEX_NAME, H5_ITER_INC, &attributeNum, FindAttr, const_cast<char*>(attributeName.c_str()));

  return returnError;
}

std::string nx::core::hdf5::support::HdfClassTypeAsStr(hid_t classType)
{
  switch(classType)
  {
  case H5T_INTEGER:
    return "H5T_INTEGER";
    break;
  case H5T_FLOAT:
    return "H5T_FLOAT";
    break;
  case H5T_STRING:
    return "H5T_STRING";
    break;
  case H5T_TIME:
    return "H5T_TIME";
    break;
  case H5T_BITFIELD:
    return "H5T_BITFIELD";
    break;
  case H5T_OPAQUE:
    return "H5T_OPAQUE";
    break;
  case H5T_COMPOUND:
    return "H5T_COMPOUND";
    break;
  case H5T_REFERENCE:
    return "H5T_REFERENCE";
    break;
  case H5T_ENUM:
    return "H5T_ENUM";
    break;
  case H5T_VLEN:
    return "H5T_VLEN";
    break;
  case H5T_ARRAY:
    return "H5T_ARRAY";
    break;
  default:
    return "OTHER";
  }
}

std::string nx::core::hdf5::support::StringForHDFType(hid_t dataTypeIdentifier)
{
  const std::lock_guard<std::mutex> hdf5Lock(ApiLock());
  return StringForHDFTypeLocked(dataTypeIdentifier);
}

std::string nx::core::hdf5::support::StringForHDFTypeLocked(hid_t dataTypeIdentifier)
{
  if(dataTypeIdentifier == H5T_STRING)
  {
    return "H5T_STRING";
  }

  if(H5Tequal(dataTypeIdentifier, H5T_NATIVE_INT8) > 0)
  {
    return "H5T_NATIVE_INT8";
  }
  if(H5Tequal(dataTypeIdentifier, H5T_NATIVE_UINT8) > 0)
  {
    return "H5T_NATIVE_UINT8";
  }

  if(H5Tequal(dataTypeIdentifier, H5T_NATIVE_INT16) > 0)
  {
    return "H5T_NATIVE_INT16";
  }
  if(H5Tequal(dataTypeIdentifier, H5T_NATIVE_UINT16) > 0)
  {
    return "H5T_NATIVE_UINT16";
  }

  if(H5Tequal(dataTypeIdentifier, H5T_NATIVE_INT32) > 0)
  {
    return "H5T_NATIVE_INT32";
  }
  if(H5Tequal(dataTypeIdentifier, H5T_NATIVE_UINT32) > 0)
  {
    return "H5T_NATIVE_UINT32";
  }

  if(H5Tequal(dataTypeIdentifier, H5T_NATIVE_INT64) > 0)
  {
    return "H5T_NATIVE_INT64";
  }
  if(H5Tequal(dataTypeIdentifier, H5T_NATIVE_UINT64) > 0)
  {
    return "H5T_NATIVE_UINT64";
  }

  if(H5Tequal(dataTypeIdentifier, H5T_NATIVE_FLOAT) > 0)
  {
    return "H5T_NATIVE_FLOAT";
  }
  if(H5Tequal(dataTypeIdentifier, H5T_NATIVE_DOUBLE) > 0)
  {
    return "H5T_NATIVE_DOUBLE";
  }

  std::cout << "Error: StringForHDFType - Match for numeric type not found: " << dataTypeIdentifier << '\n';
  return "Unknown";
}

std::string nx::core::hdf5::support::GetNameFromFilterType(H5Z_filter_t id)
{
  switch(id)
  {
  case H5Z_FILTER_DEFLATE:
    return "GZIP";
  case H5Z_FILTER_SHUFFLE:
    return "SHUFFLE";
  case H5Z_FILTER_FLETCHER32:
    return "FLETCHER32";
  case H5Z_FILTER_SZIP:
    return "SZIP";
  case H5Z_FILTER_NBIT:
    return "N-BIT";
  case H5Z_FILTER_SCALEOFFSET:
    return "SCALE-OFFSET";
  case H5Z_FILTER_ERROR:
  case H5Z_FILTER_NONE:
    return "NONE";
  default:
    return "UNKNOWN";
  }
}

std::mutex& nx::core::hdf5::support::ApiLock()
{
  // Keep the process lock alive while static HDF5 handles can still close.
  // Intentional heap lifetime avoids locking a destroyed function-local mutex during shutdown.
  static std::mutex* sApiLockPtr = new std::mutex();
  return *sApiLockPtr;
}
