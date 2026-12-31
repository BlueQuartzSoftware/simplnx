#include "AtomicFile.hpp"

#include "simplnx/Common/FileIdentity.hpp"
#include "simplnx/Common/FileReplacementDetails.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Utilities/FileUtilities.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"

#include <fmt/format.h>
#include <fmt/std.h> // IWYU pragma: keep (filesystem path formatter)

#include <array>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <system_error>
#include <utility>

#if defined(_WIN32)
#include <fstream>
#endif

#if defined(__linux__) || defined(__APPLE__)
#include <sys/xattr.h>
#endif

using namespace nx::core;

namespace fs = std::filesystem;

namespace
{
// Serializes replacements so that an observer sees one begin/end pair at a time.
std::mutex& ReplacementMutex()
{
  static std::mutex mutex;
  return mutex;
}

// Guards only the registration. A commit callback can register an observer without waiting for ReplacementMutex().
std::mutex& ObserverMutex()
{
  static std::mutex mutex;
  return mutex;
}

std::weak_ptr<IFileReplacementObserver>& ReplacementObserver()
{
  static std::weak_ptr<IFileReplacementObserver> observer;
  return observer;
}

constexpr int32 k_TargetInspectionFailed = -93810;
constexpr int32 k_InUse = -93811;
constexpr int32 k_FinalOpenFailed = -93812;
constexpr int32 k_FinalMismatch = -93813;
constexpr int32 k_FlushFailed = -93814;
constexpr int32 k_AbsolutePathError = -15780;
constexpr int32 k_MissingTemporaryFile = -15781;
constexpr int32 k_ReplacementError = -15782;
constexpr int32 k_DirectoryCreationError = -15783;
constexpr int32 k_UniqueDirectoryError = -15784;
constexpr int32 k_InspectionError = -15785;

constexpr std::array<char, 62> k_Chars = {'0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U',
                                          'V', 'W', 'X', 'Y', 'Z', 'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', 'm', 'n', 'o', 'p', 'q', 'r', 's', 't', 'u', 'v', 'w', 'x', 'y', 'z'};

/**
 * @brief Gets the persistent random generator for the current thread.
 * @return Per-thread random generator.
 */
std::mt19937_64& GetRandomGenerator()
{
  thread_local std::mt19937_64 generator(std::random_device{}());
  return generator;
}

/**
 * @brief Creates a random name for one temporary output directory.
 * @return A 24-character alphanumeric directory name.
 */
std::string CreateRandomDirectoryName()
{
  std::uniform_int_distribution<std::uint32_t> distribution(0, k_Chars.size() - 1);
  std::mt19937_64& generator = GetRandomGenerator();

  std::string randomDirectoryName;
  randomDirectoryName.reserve(24);
  for(std::uint32_t index = 0; index < 24; ++index)
  {
    randomDirectoryName += k_Chars.at(distribution(generator));
  }
  return randomDirectoryName;
}

/**
 * @brief Sets one platform-specific extended file attribute.
 * @param path File or directory that receives the attribute.
 * @param key Attribute key.
 * @param value Attribute value.
 * @return True when the platform accepted the attribute.
 */
bool SetExtendedAttribute(const fs::path& path, const std::string& key, const std::string& value)
{
#ifdef _WIN32
  // Set-Content -Path <path> -Stream <name> -Value <value>
  // PowerShell Set-Content appends a carriage return and line feed to the stream.
  // Retain the line ending to match the Dropbox command example.
  // An alternate data stream uses the path form "<path>:<stream>".
  fs::path attributePath = path;
  attributePath += ":" + key;
  std::ofstream outputStream(attributePath);
  outputStream << value << "\n";
  outputStream.close();
  return !outputStream.fail();
#elif defined(__linux__)
  // attr -s <name> -V <value> <path>.
  // The `attr` command automatically prepends "user." to the key.
  const std::string attributeKey = "user." + key;
  return setxattr(path.c_str(), attributeKey.c_str(), value.data(), value.size(), 0) == 0;
#elif defined(__APPLE__)
  // xattr -w <name> <value> <path>.
  return setxattr(path.c_str(), key.c_str(), value.data(), value.size(), 0, 0) == 0;
#else
  static_cast<void>(path);
  static_cast<void>(key);
  static_cast<void>(value);
  return false;
#endif
}

/**
 * @brief Marks a temporary directory to be ignored by supported file-sync services.
 * @param path Temporary directory path.
 * @return True when all applicable attributes were set.
 */
bool SetIgnoreFileSyncAttributes(const fs::path& path)
{
  // https://help.dropbox.com/sync/ignored-files
  const bool dropboxResult = SetExtendedAttribute(path, "com.dropbox.ignored", "1");

  // Dropbox for macOS on File Provider uses a second attribute.
  // Set both attributes because this code cannot detect the active integration.
#ifdef __APPLE__
  const bool fileProviderResult = SetExtendedAttribute(path, "com.apple.fileprovider.ignore#P", "1");
  return dropboxResult && fileProviderResult;
#else
  return dropboxResult;
#endif
}
} // namespace

Result<AtomicFile> AtomicFile::Create(fs::path filename)
{
  AtomicFile atomicFile(std::move(filename));

  // If the path is relative, make it absolute.
  if(!atomicFile.m_FilePath.is_absolute())
  {
    std::error_code absoluteError;
    fs::path absolutePath = fs::absolute(atomicFile.m_FilePath, absoluteError);
    if(absoluteError)
    {
      return MakeErrorResult<AtomicFile>(k_AbsolutePathError, fmt::format("Could not resolve output path '{}' as an absolute path: {}.", atomicFile.m_FilePath, absoluteError.message()));
    }
    atomicFile.m_FilePath = std::move(absolutePath);
  }

  // Validate write permissions.
  {
    auto result = file_utilities::ValidateDirectoryWritePermission(atomicFile.m_FilePath, true);
    if(result.invalid())
    {
      return ConvertInvalidResult<AtomicFile>(std::move(result));
    }
  }

  {
    const fs::path outputDirectory = atomicFile.m_FilePath.parent_path();

    // Make the requested output directory before creating an exclusive temporary sibling.
    auto result = CreateOutputDirectories(outputDirectory);
    if(result.invalid())
    {
      return ConvertInvalidResult<AtomicFile>(std::move(result));
    }

    constexpr usize k_MaxCreateAttempts = 32;
    for(usize attempt = 0; attempt < k_MaxCreateAttempts; ++attempt)
    {
      const fs::path temporaryDirectory = outputDirectory / CreateRandomDirectoryName();
      std::error_code createError;
      if(fs::create_directory(temporaryDirectory, createError))
      {
        atomicFile.m_TempFilePath = temporaryDirectory / atomicFile.m_FilePath.filename();
        break;
      }
      if(createError)
      {
        return MakeErrorResult<AtomicFile>(k_DirectoryCreationError, fmt::format("Could not create temporary output directory '{}': {}.", temporaryDirectory, createError.message()));
      }
    }
    if(atomicFile.m_TempFilePath.empty())
    {
      return MakeErrorResult<AtomicFile>(k_UniqueDirectoryError,
                                         fmt::format("Could not create a unique temporary output directory beside '{}' after {} attempts.", atomicFile.m_FilePath, k_MaxCreateAttempts));
    }

    // A cloud-sync hint is optional and must not add diagnostics to an embedding application.
    static_cast<void>(SetIgnoreFileSyncAttributes(atomicFile.m_TempFilePath.parent_path()));
  }

  return {std::move(atomicFile)}; // NOLINT(modernize-use-designated-initializers) Result stores inherited aggregate state.
}

AtomicFile::AtomicFile(fs::path filename)
: m_FilePath(std::move(filename))
{
}

AtomicFile::~AtomicFile() noexcept
{
  removeTempFile();
}

AtomicFile::AtomicFile(AtomicFile&& other) noexcept
: m_FilePath(std::move(other.m_FilePath))
, m_TempFilePath(std::move(other.m_TempFilePath))
{
  other.m_FilePath.clear();
  other.m_TempFilePath.clear();
}

AtomicFile& AtomicFile::operator=(AtomicFile&& other) noexcept
{
  if(this != &other)
  {
    removeTempFile();
    m_FilePath = std::move(other.m_FilePath);
    m_TempFilePath = std::move(other.m_TempFilePath);
    other.m_FilePath.clear();
    other.m_TempFilePath.clear();
  }
  return *this;
}

fs::path AtomicFile::tempFilePath() const
{
  return m_TempFilePath;
}

void AtomicFile::SetReplacementObserver(std::weak_ptr<IFileReplacementObserver> observer)
{
  const std::lock_guard lock(ObserverMutex());
  ReplacementObserver() = std::move(observer);
}

Result<> AtomicFile::commit()
{
  return commit({});
}

Result<> AtomicFile::commit(const CommitCallbackType& callback)
{
  std::error_code existsError;
  const bool tempFileExists = fs::exists(m_TempFilePath, existsError);
  if(existsError)
  {
    return MakeErrorResult(k_InspectionError, fmt::format("Could not inspect temporary output file '{}': {}.", m_TempFilePath, existsError.message()));
  }
  if(!tempFileExists)
  {
    return MakeErrorResult(k_MissingTemporaryFile, fmt::format("Temporary output file '{}' does not exist. Write the output before calling commit().", m_TempFilePath));
  }

  auto steps = detail::PlatformFileReplacementSteps(FileReplacementDurability::WriteThrough);
  const auto flush = detail::FlushReplacementFile(m_TempFilePath, m_FilePath, steps);
  if(flush.error)
  {
    return MakeErrorResult(k_FlushFailed, DescribeFileReplacementFailure(flush, m_FilePath));
  }
  // Only a callback needs the installed file verified, so only then is the staged file identified.
  std::optional<FileIdentity> staged;
  if(callback)
  {
    auto stagedIdentity = FileIdentity::FromPath(m_TempFilePath);
    if(stagedIdentity.invalid())
    {
      return ConvertResult(std::move(stagedIdentity));
    }
    staged = stagedIdentity.value();
  }

  // The strong reference keeps the observer alive until its end hook runs.
  const auto observer = [] {
    const std::lock_guard observerLock(ObserverMutex());
    return ReplacementObserver().lock();
  }();
  const std::lock_guard lock(ReplacementMutex());
  std::optional<FileIdentity> target;
  const bool exists = observer && fs::exists(m_FilePath, existsError);
  if(existsError)
  {
    return MakeErrorResult(k_TargetInspectionFailed, fmt::format("Could not inspect output file '{}'. {}", m_FilePath, existsError.message()));
  }
  if(exists)
  {
    auto previous = FileIdentity::FromPath(m_FilePath);
    if(previous.invalid())
    {
      return ConvertResult(std::move(previous));
    }
    target = previous.value();
  }

  bool renamed = false;
  const auto release = MakeScopeGuard([&]() noexcept {
    if(observer && target)
    {
      observer->endReplacement(renamed);
    }
  });
  Result<> result;
  if(observer && target)
  {
    result = observer->beginReplacement(m_FilePath, *target);
    if(result.invalid())
    {
      removeTempFile();
      return MergeResults(MakeErrorResult(k_InUse, fmt::format("This program is using file '{}'. The file has not changed. Try saving again.", m_FilePath)), std::move(result));
    }
  }

  const auto outcome = detail::InstallReplacementFile(m_TempFilePath, m_FilePath, steps);
  if(outcome.error)
  {
    return MergeResults(std::move(result), MakeErrorResult(k_ReplacementError, DescribeFileReplacementFailure(outcome, m_FilePath)));
  }
  renamed = true;
  if(!callback || !staged)
  {
    return result;
  }

  const auto installed = FileIdentity::FromPath(m_FilePath);
  if(installed.invalid())
  {
    return MergeResults(std::move(result),
                        MakeWarningVoidResult(k_FinalOpenFailed, fmt::format("Saved file '{}' but could not verify it. Readers were not updated. Check the file before using it.", m_FilePath)));
  }
  // A rename keeps the size and modification time but can change the creation time, even on
  // volumes without stable file IDs. So the check compares IDs only where both are stable and leaves out the creation time.
  const auto& before = *staged;
  const auto& after = installed.value();
  const bool sameIds = !before.stable_ids || !after.stable_ids || before.samePhysicalFile(after);
  if(!sameIds || before.size != after.size || before.modified != after.modified)
  {
    return MergeResults(std::move(result),
                        MakeWarningVoidResult(k_FinalMismatch, fmt::format("Saved file '{}' but could not verify it. Readers were not updated. Check the file before using it.", m_FilePath)));
  }
  result = MergeResults(std::move(result), callback(m_FilePath, target ? &*target : nullptr, after));
  return result;
}

void AtomicFile::removeTempFile() const noexcept
{
  if(m_TempFilePath.empty())
  {
    return;
  }

  std::error_code removeError;
  fs::remove_all(m_TempFilePath.parent_path(), removeError);
  static_cast<void>(removeError);
}
