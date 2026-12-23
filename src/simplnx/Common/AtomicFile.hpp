#pragma once

#include "simplnx/simplnx_export.hpp"

#include "simplnx/Common/Result.hpp"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace nx::core
{
struct FileIdentity;

/** @brief Coordinates access to an existing destination during an atomic rename. */
struct SIMPLNX_EXPORT IFileReplacementObserver
{
  IFileReplacementObserver() = default;
  IFileReplacementObserver(const IFileReplacementObserver&) = delete;
  IFileReplacementObserver& operator=(const IFileReplacementObserver&) = delete;
  IFileReplacementObserver(IFileReplacementObserver&&) = delete;
  IFileReplacementObserver& operator=(IFileReplacementObserver&&) = delete;
  virtual ~IFileReplacementObserver() noexcept = default;

  /** @brief Holds readers of the destination until endReplacement(). An error stops the rename. */
  virtual Result<> beginReplacement(const std::filesystem::path& path, const FileIdentity& target) = 0;

  /** @brief Releases all holds. The flag describes the rename, even if a later callback failed. */
  virtual void endReplacement(bool renamed) noexcept = 0;
};

/**
 * @class AtomicFile
 * @brief Provides transactional replacement of one output file.
 *
 * Create() makes a temporary sibling path. Callers write to tempFilePath() and
 * call commit() only after the complete output is valid. Destruction removes any
 * remaining temporary file and directory.
 */
class SIMPLNX_EXPORT AtomicFile
{
public:
  /**
   * @brief Makes a best-effort removal of any uncommitted temporary output.
   */
  ~AtomicFile() noexcept;

  AtomicFile(const AtomicFile&) = delete;

  /**
   * @brief Moves ownership of the temporary output path.
   * @param other Atomic file whose temporary path is transferred.
   */
  AtomicFile(AtomicFile&& other) noexcept;

  AtomicFile& operator=(const AtomicFile&) = delete;

  /**
   * @brief Replaces this temporary output with another object's temporary output.
   * @param other Atomic file whose temporary path is transferred.
   * @return Reference to this object.
   */
  AtomicFile& operator=(AtomicFile&& other) noexcept;

  /**
   * @brief Creates an atomic-file transaction for a destination path.
   * @param filename Final output path.
   * @return A transaction with the native file name, or a filesystem error.
   * Paths in error messages use UTF-8.
   */
  [[nodiscard]] static Result<AtomicFile> Create(std::filesystem::path filename); // NOLINT(readability-identifier-naming) Established public API.

  /**
   * @brief Gets the path that receives output before commit.
   * @return Temporary output path.
   */
  [[nodiscard]] std::filesystem::path tempFilePath() const;

  /**
   * @brief Installs the application's observer without extending its lifetime between commits.
   *
   * Registration does not wait for a commit in progress, so a commit callback can create the Application.
   * The observer takes part from the next commit on.
   */
  static void SetReplacementObserver(std::weak_ptr<IFileReplacementObserver> observer);

  /**
   * @brief Receives the destination, its previous identity and the verified final identity.
   *
   * The previous identity is null for a new file and when no observer is registered.
   */
  using CommitCallbackType = std::function<Result<>(const std::filesystem::path&, const FileIdentity*, const FileIdentity&)>;

  /**
   * @brief Atomically replaces the destination with the temporary file.
   *
   * On Windows, this operation retries transient flush and rename errors and requests write-through.
   * @return Success or a filesystem error. The temporary file may be missing (-15781)
   * or inaccessible (-15785). Error -15782 reports a failed replacement.
   * A flush or identity error can stop the save before the rename. If a manager
   * cannot release the destination, the save fails with -93811.
   * @post Failures before a rename and definite refusals leave the destination unchanged. A rename error on a network
   * filesystem may leave the final state uncertain. The diagnostic states preservation only when known.
   * Check the destination before retrying an uncertain failure. Any remaining temporary
   * file is available until removal or destruction, except that a refused hold discards the temporary output.
   * Only replacements of existing files notify the observer.
   */
  [[nodiscard]] Result<> commit();

  /**
   * @brief Runs the callback after a verified rename and before releasing readers.
   *
   * After the rename, the installed file must match the staged file in size and modification time,
   * and in volume and file ID where both are stable. The creation time is not compared because a rename can change it.
   * @pre The callback and observer must not commit another file.
   * @return A verification failure skips the callback and adds a warning (-93812 if the installed file cannot be read,
   * -93813 if it does not match). A callback error is returned to the caller. Neither outcome rolls back a successful rename.
   */
  [[nodiscard]] Result<> commit(const CommitCallbackType& callback);

  /**
   * @brief Makes a best-effort purge of the temporary file without throwing.
   */
  void removeTempFile() const noexcept;

private:
  /**
   * @brief Constructs an inactive transaction for the destination path.
   * @param filename Final output path.
   */
  explicit AtomicFile(std::filesystem::path filename);

  std::filesystem::path m_FilePath;
  std::filesystem::path m_TempFilePath;
};
} // namespace nx::core
