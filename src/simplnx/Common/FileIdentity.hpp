#pragma once

#include "simplnx/simplnx_export.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"

#include <H5Ipublic.h>

#include <array>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string_view>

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
  using NativeHandle = void*; ///< Windows HANDLE.
#else
  using NativeHandle = int; ///< POSIX file descriptor.
#endif

  uint64 volume = 0;
  std::array<uint8, 16> file_id{};
  uint64 size = 0;
  int64 modified_ns = 0;         ///< Nanoseconds since the Unix epoch.
  std::optional<int64> birth_ns; ///< Nanoseconds since the Unix epoch, when available.
  bool stable_ids = false;

  /** @brief Reads metadata without closing the caller's handle. */
  static Result<FileIdentity> FromHandle(NativeHandle handle);

  /** @brief Reads an open sec2 file under the HDF5 API lock. Other drivers return an error. */
  static Result<FileIdentity> FromHdf5(hid_t fileId);

  /** @brief Opens the path once, reads the identity and closes the handle. */
  static Result<FileIdentity> FromPath(const std::filesystem::path& path);

  /** @brief Compares volume and file ID, or size and times when IDs are unstable. */
  bool samePhysicalFile(const FileIdentity& other) const noexcept;

  /** @brief Also requires the size, modification time and available birth time to match. */
  bool sameFileAndContents(const FileIdentity& other) const noexcept;
};

/** @brief Reports a failed identity check when an array opens its source again. */
class SIMPLNX_EXPORT StaleFileError : public std::runtime_error
{
public:
  static constexpr int32 k_Replaced = -93800;
  static constexpr int32 k_Uncertain = -93801;

  /** @brief Names the source and array and explains the limits of the volume's identity check. */
  StaleFileError(const std::filesystem::path& file, std::string_view array, bool stableIds);
  ~StaleFileError() noexcept override;
  StaleFileError(const StaleFileError&) = default;
  StaleFileError(StaleFileError&&) noexcept = default;
  StaleFileError& operator=(const StaleFileError&) = default;
  StaleFileError& operator=(StaleFileError&&) noexcept = default;

  /** @brief Returns the diagnostic code to preserve when converting this exception to a Result. */
  int32 code() const noexcept;

private:
  int32 m_Code;
};
} // namespace nx::core
