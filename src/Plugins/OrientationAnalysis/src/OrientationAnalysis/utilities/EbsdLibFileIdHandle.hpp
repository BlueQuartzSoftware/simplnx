#pragma once

#include "simplnx/Utilities/Parsing/HDF5/H5IdHandle.hpp"

#include <H5Support/H5Utilities.h>

namespace nx::core::hdf5
{
/** @brief Closes an EbsdLib file and any child objects left open by its readers or writers. */
struct EbsdLibFileCloser
{
  /**
   * @brief Closes a file and the ids still open in it.
   * @param id The file id.
   * @return The closeFile() status, or -1 if closeFile() throws.
   */
  herr_t operator()(hid_t id) const noexcept
  {
    try
    {
      return H5Support::H5Utilities::closeFile(id);
    } catch(...)
    {
      // closeFile() can throw while it collects the ids still open in the file.
      // A handle must not throw from its destructor, so report a failed close instead.
      return -1;
    }
  }
};

/**
 * @brief Owns a file id from H5Support::H5Utilities::openFile() or createFile() and closes it with H5Utilities::closeFile().
 *
 * Like the other handles, it does not take support::ApiLock().
 */
class EbsdLibFileIdHandle final : public H5IdHandle<EbsdLibFileCloser>
{
public:
  using H5IdHandle<EbsdLibFileCloser>::H5IdHandle;
};
} // namespace nx::core::hdf5
