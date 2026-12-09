#pragma once

#include "simplnx/Utilities/Parsing/HDF5/H5IdHandle.hpp"

#include <H5Support/H5Utilities.h>

namespace nx::core::hdf5
{
/** @brief Closes an EbsdLib file and any child objects left open by its readers or writers. */
struct EbsdLibFileCloser
{
  /** @brief Closes the file and returns a negative status on failure. */
  herr_t operator()(hid_t id) const noexcept
  {
    try
    {
      return H5Support::H5Utilities::closeFile(id);
    } catch(...)
    {
      // H5Utilities can throw while collecting child ids. Report the close failure.
      return -1;
    }
  }
};

/** @brief Owns a file opened or created through H5Utilities. */
class EbsdLibFileIdHandle final : public H5IdHandle<EbsdLibFileCloser>
{
public:
  using H5IdHandle<EbsdLibFileCloser>::H5IdHandle;
};
} // namespace nx::core::hdf5
