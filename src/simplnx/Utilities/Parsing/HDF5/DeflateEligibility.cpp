#include "simplnx/Utilities/Parsing/HDF5/DeflateEligibility.hpp"
#include "simplnx/Utilities/Parsing/HDF5/ParallelChunkCodec.hpp"
#include <array>

#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"

#include <H5Dpublic.h>
#include <H5Ppublic.h>
#include <H5Tpublic.h>
#include <H5Zpublic.h>

#include <cstdint>
#include <mutex>

namespace nx::core::hdf5
{

bool HostIsLittleEndian()
{
  const uint16_t probe = 0x0001;
  return *reinterpret_cast<const uint8_t*>(&probe) == 0x01;
}

bool ProbeSingleDeflateEligibility(hid_t datasetId, usize elementSize, hid_t memoryTypeId, int32* deflateLevelOut)
{
  const std::lock_guard<std::mutex> hdf5Lock(support::ApiLock());

  // Require one deflate filter. The captured level lets raw writers match the
  // dataset creation property list.
  const PropertyListIdHandle dcpl{SIMPLNX_OBSERVE_METADATA_CALL(MetadataLayoutCall, H5Dget_create_plist(datasetId))};
  if(!dcpl.isValid())
  {
    return false;
  }
  const int nFilters = SIMPLNX_OBSERVE_METADATA_CALL(MetadataFilterCall, H5Pget_nfilters(dcpl.get()));
  bool deflateOnly = false;
  if(nFilters == 1)
  {
    unsigned int flags = 0;
    size_t cdNelmts = 16; // Input capacity and output client-value count.
    std::array<unsigned int, 16> cdValues{};
    std::array<char, 64> name{};
    unsigned int filterConfig = 0;
    const H5Z_filter_t filterId = SIMPLNX_OBSERVE_METADATA_CALL(MetadataFilterCall, H5Pget_filter2(dcpl.get(), 0, &flags, &cdNelmts, cdValues.data(), name.size(), name.data(), &filterConfig));
    deflateOnly = (filterId == H5Z_FILTER_DEFLATE);
    if(deflateOnly && cdNelmts >= 1 && deflateLevelOut != nullptr)
    {
      *deflateLevelOut = static_cast<int32>(cdValues[0]);
    }
  }
  if(!deflateOnly)
  {
    return false;
  }

  // Raw bytes require the complete memory representation, including width, signedness, and precision.
  const DatatypeIdHandle dtype{SIMPLNX_OBSERVE_METADATA_CALL(MetadataTypeCall, H5Dget_type(datasetId))};
  if(!dtype.isValid())
  {
    return false;
  }
  const bool identical = elementSize > 0 && memoryTypeId >= 0 && SIMPLNX_OBSERVE_METADATA_CALL(MetadataTypeCall, H5Tget_size(memoryTypeId)) == elementSize &&
                         SIMPLNX_OBSERVE_METADATA_CALL(MetadataTypeCall, H5Tequal(dtype.get(), memoryTypeId)) > 0;
  const H5T_order_t order = identical && elementSize > 1 ? SIMPLNX_OBSERVE_METADATA_CALL(MetadataTypeCall, H5Tget_order(dtype.get())) : H5T_ORDER_ERROR;
  const H5T_order_t hostOrder = HostIsLittleEndian() ? H5T_ORDER_LE : H5T_ORDER_BE;
  return identical && (elementSize == 1 || order == hostOrder);
}

} // namespace nx::core::hdf5
