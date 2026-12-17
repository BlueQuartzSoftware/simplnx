#pragma once

#include "simplnx/simplnx_export.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"

#include <H5Ipublic.h>

#include <array>
#include <filesystem>
#include <optional>

namespace nx::core
{
/**
 * @brief Identifies a file independently of its name. All fields come from one open handle.
 *
 * A rewrite or a reused ID can escape detection if the size and recorded times also match.
 * FAT, exFAT and network volumes use only size and times. Coarse or preserved times can hide
 * a replacement, and a server that adjusts times can cause repeated false alarms.
 * An open handle does not detect later in-place changes without another check.
 */
struct SIMPLNX_EXPORT FileIdentity
{
#ifdef _WIN32
  using NativeHandleType = void*; ///< Windows HANDLE.
#else
  using NativeHandleType = int; ///< POSIX file descriptor.
#endif

  /** @brief Seconds since the Unix epoch and the fractional part in nanoseconds. */
  struct Timestamp
  {
    int64 seconds = 0;
    uint32 nanoseconds = 0;

    bool operator==(const Timestamp&) const noexcept = default;
  };

  uint64 volume = 0;
  std::array<uint8, 16> file_id{};
  uint64 size = 0;
  Timestamp modified;
  std::optional<Timestamp> birth;
  bool stable_ids = false;

  /** @brief Reads metadata without closing the caller's handle. */
  static Result<FileIdentity> FromHandle(NativeHandleType handle);

  /**
   * @brief Reads an open sec2 file. Other HDF5 drivers return an error.
   * @pre The caller does not hold the HDF5 API lock.
   */
  static Result<FileIdentity> FromHdf5(hid_t fileId);

  /** @brief Opens the path once, reads the identity and closes the handle. */
  static Result<FileIdentity> FromPath(const std::filesystem::path& path);

  /** @brief Compares volume and file ID, or size and times when IDs are unstable. */
  bool samePhysicalFile(const FileIdentity& other) const noexcept;

  /** @brief Also requires the size, modification time and available birth time to match. */
  bool sameFileAndContents(const FileIdentity& other) const noexcept;
};
} // namespace nx::core
