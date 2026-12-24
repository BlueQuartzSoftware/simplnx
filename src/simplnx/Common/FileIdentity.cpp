#include "FileIdentity.hpp"

#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/Common/StaleFileError.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5IdHandle.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"

#include <fmt/std.h>
#include <hdf5.h>

#include <cstring>
#include <iterator>
#include <system_error>

#ifdef _WIN32
#include <Windows.h>
#include <io.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/mount.h>
#else
#include <sys/vfs.h>
#endif
#endif

using namespace nx::core;
namespace fs = std::filesystem;

namespace
{
constexpr int32 k_OpenFailed = -93802;
constexpr int32 k_MetadataFailed = -93803;
constexpr int32 k_DriverUnsupported = -93804;
constexpr int32 k_HandleUnavailable = -93805;
constexpr int32 k_AccessPropertiesFailed = -93806;
#ifdef _WIN32
constexpr int32 k_SizeFailed = -93807;
constexpr int32 k_IdFailed = -93808;
constexpr int32 k_DescriptorFailed = -93809;

FileIdentity::Timestamp FileTime(LARGE_INTEGER time)
{
  constexpr int64 k_EpochOffsetSeconds = 11644473600LL;
  constexpr int64 k_TicksPerSecond = 10000000;
  return {.seconds = time.QuadPart / k_TicksPerSecond - k_EpochOffsetSeconds, .nanoseconds = static_cast<uint32>(time.QuadPart % k_TicksPerSecond) * 100};
}
#else
FileIdentity::Timestamp FileTime(const timespec& time)
{
  return {.seconds = time.tv_sec, .nanoseconds = static_cast<uint32>(time.tv_nsec)};
}
#endif

bool SameSizeAndTimes(const FileIdentity& first, const FileIdentity& second) noexcept
{
  return first.size == second.size && first.modified == second.modified && first.birth == second.birth;
}
} // namespace

Result<FileIdentity> FileIdentity::FromHandle(NativeHandleType handle)
{
  FileIdentity identity;
#ifdef _WIN32
  FILE_BASIC_INFO basic{};
  if(!GetFileInformationByHandleEx(handle, FileBasicInfo, &basic, sizeof(basic)))
  {
    return MakeErrorResult<FileIdentity>(k_MetadataFailed, fmt::format("Could not read the file times. Windows error {}.", GetLastError()));
  }
  LARGE_INTEGER size{};
  if(!GetFileSizeEx(handle, &size))
  {
    return MakeErrorResult<FileIdentity>(k_SizeFailed, fmt::format("Could not read the file size. Windows error {}.", GetLastError()));
  }
  identity.size = static_cast<uint64>(size.QuadPart);
  identity.modified = FileTime(basic.LastWriteTime);
  if(basic.CreationTime.QuadPart != 0)
  {
    identity.birth = FileTime(basic.CreationTime);
  }

  // A remote server can report NTFS even when its IDs change on reconnect.
  wchar_t type[MAX_PATH]{};
  FILE_REMOTE_PROTOCOL_INFO remote{};
  identity.stable_ids = GetVolumeInformationByHandleW(handle, nullptr, 0, nullptr, nullptr, nullptr, type, MAX_PATH) && (_wcsicmp(type, L"NTFS") == 0 || _wcsicmp(type, L"ReFS") == 0) &&
                        !GetFileInformationByHandleEx(handle, FileRemoteProtocolInfo, &remote, sizeof(remote));
  FILE_ID_INFO id{};
  if(GetFileInformationByHandleEx(handle, FileIdInfo, &id, sizeof(id)))
  {
    identity.volume = id.VolumeSerialNumber;
    std::memcpy(identity.file_id.data(), id.FileId.Identifier, identity.file_id.size());
  }
  else if(identity.stable_ids)
  {
    return MakeErrorResult<FileIdentity>(k_IdFailed, fmt::format("Could not read the file ID. Windows error {}.", GetLastError()));
  }
#else
  struct stat info{};
  if(fstat(handle, &info) != 0)
  {
    return MakeErrorResult<FileIdentity>(k_MetadataFailed, fmt::format("Could not read file metadata. {}", std::error_code(errno, std::generic_category()).message()));
  }
  identity.volume = static_cast<uint64>(info.st_dev);
  std::memcpy(identity.file_id.data(), &info.st_ino, sizeof(info.st_ino));
  identity.size = static_cast<uint64>(info.st_size);
  struct statfs volumeInfo{};
#ifdef __APPLE__
  identity.modified = FileTime(info.st_mtimespec);
  identity.birth = FileTime(info.st_birthtimespec);
  if(fstatfs(handle, &volumeInfo) == 0 && (volumeInfo.f_flags & MNT_LOCAL) != 0)
  {
    const std::string_view type(std::data(volumeInfo.f_fstypename));
    identity.stable_ids = type == "apfs" || type == "hfs" || type == "zfs";
  }
#else
  identity.modified = FileTime(info.st_mtim);
#if defined(STATX_BTIME) && defined(AT_EMPTY_PATH)
  struct statx extended{};
  if(statx(handle, "", AT_EMPTY_PATH, STATX_BTIME, &extended) == 0 && (extended.stx_mask & STATX_BTIME) != 0)
  {
    identity.birth = Timestamp{.seconds = extended.stx_btime.tv_sec, .nanoseconds = extended.stx_btime.tv_nsec};
  }
#endif
  if(fstatfs(handle, &volumeInfo) == 0)
  {
    // Linux file system magic numbers for ext2/3/4, XFS, Btrfs and ZFS.
    const auto type = static_cast<uint32>(volumeInfo.f_type);
    identity.stable_ids = type == 0xef53 || type == 0x58465342 || type == 0x9123683e || type == 0x2fc12fc1;
  }
#endif
#endif
  return {identity};
}

Result<FileIdentity> FileIdentity::FromHdf5(hid_t fileId)
{
  const std::lock_guard lock(hdf5::support::ApiLock());
  // Declared after the lock, so the property list closes while the lock is held.
  const hdf5::PropertyListIdHandle properties(H5Fget_access_plist(fileId));
  if(!properties.isValid())
  {
    return MakeErrorResult<FileIdentity>(k_AccessPropertiesFailed, "Could not read the open HDF5 file's access properties.");
  }
  if(H5Pget_driver(properties.get()) != H5FD_SEC2)
  {
    return MakeErrorResult<FileIdentity>(k_DriverUnsupported, "Only the HDF5 sec2 driver supports this file identity check.");
  }
  void* descriptorPtr = nullptr;
  if(H5Fget_vfd_handle(fileId, H5P_DEFAULT, &descriptorPtr) < 0 || descriptorPtr == nullptr)
  {
    return MakeErrorResult<FileIdentity>(k_HandleUnavailable, "Could not get the open HDF5 file's descriptor.");
  }
  const int fd = *static_cast<int*>(descriptorPtr);
#ifdef _WIN32
  const auto handle = _get_osfhandle(fd);
  if(handle == -1)
  {
    return MakeErrorResult<FileIdentity>(k_DescriptorFailed, "Could not get a Windows handle for the HDF5 file.");
  }
  return FromHandle(reinterpret_cast<HANDLE>(handle));
#else
  return FromHandle(fd);
#endif
}

Result<FileIdentity> FileIdentity::FromPath(const fs::path& path)
{
#ifdef _WIN32
  const HANDLE handle = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  if(handle == INVALID_HANDLE_VALUE)
  {
    return MakeErrorResult<FileIdentity>(k_OpenFailed, fmt::format("Could not inspect file '{}'. Windows error {}.", path, GetLastError()));
  }
  const auto close = MakeScopeGuard([handle]() noexcept { CloseHandle(handle); });
#else
  // A directory can permit replacement of a file whose contents are not readable.
#ifdef __APPLE__
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) POSIX open() is variadic; no mode is passed.
  const int handle = open(path.c_str(), O_EVTONLY | O_CLOEXEC);
#else
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) POSIX open() is variadic; no mode is passed.
  const int handle = open(path.c_str(), O_PATH | O_CLOEXEC);
#endif
  if(handle == -1)
  {
    return MakeErrorResult<FileIdentity>(k_OpenFailed, fmt::format("Could not inspect file '{}'. {}", path, std::error_code(errno, std::generic_category()).message()));
  }
  const auto closeHandle = MakeScopeGuard([handle]() noexcept { close(handle); });
#endif
  return FromHandle(handle);
}

bool FileIdentity::samePhysicalFile(const FileIdentity& other) const noexcept
{
  if(stable_ids && other.stable_ids)
  {
    return volume == other.volume && file_id == other.file_id;
  }
  return SameSizeAndTimes(*this, other);
}

bool FileIdentity::sameFileAndContents(const FileIdentity& other) const noexcept
{
  return SameSizeAndTimes(*this, other) && (!stable_ids || !other.stable_ids || samePhysicalFile(other));
}

StaleFileError::StaleFileError(const fs::path& file, std::string_view array, bool stableIds)
: std::runtime_error(
      stableIds ? fmt::format("The file '{}' that array '{}' reads was replaced after it was loaded. Run the pipeline again.", file, array) :
                  fmt::format("The file '{}' that array '{}' reads may have been replaced after it was loaded. This volume has no stable file IDs, so the check cannot tell. Run the pipeline again.",
                              file, array))
, m_Code(stableIds ? k_Replaced : k_Uncertain)
{
}

StaleFileError::~StaleFileError() noexcept = default;

int32 StaleFileError::code() const noexcept
{
  return m_Code;
}
