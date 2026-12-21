#pragma once

#include "simplnx/Utilities/Parsing/HDF5/H5IdHandle.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5ContainerIO.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5GroupIO.hpp"
#include "simplnx/simplnx_export.hpp"

#include "simplnx/Common/Result.hpp"

// #include "highfive/H5File.hpp"
#include <H5Fpublic.h>

#include <filesystem>
#include <functional>
#include <string>

namespace nx::core::hdf5
{
/**
 * @class H5FileIO
 * @brief Owns one move-only HDF5 file id.
 *
 * Only a factory or move can supply a file id. After a successful close or release,
 * operations on this wrapper cannot reopen the path, even if another file replaces it.
 * Static open methods serialize their HDF5 calls with support::ApiLock().
 * Different wrapper objects can operate on different threads, but concurrent
 * access to the same H5FileIO object is not supported. HDF5 receives the path's
 * narrow string, so on Windows a file name must use characters of the active
 * code page (simplnx#2117).
 */
class SIMPLNX_EXPORT H5FileIO : public H5ContainerIO
{
public:
  /**
   * @brief Opens an existing file read-only.
   * @param filepath Identifies the HDF5 file.
   * @return Valid wrapper on success, or an invalid wrapper on failure.
   *
   * Every attempt increments the process-wide read-open counter.
   */
  static H5FileIO ReadFile(const std::filesystem::path& filepath);

  /**
   * @brief Creates a new HDF5 file, replacing any file at the path.
   * @param filepath Identifies the file to create or replace.
   * @return Valid wrapper on success, or an invalid wrapper on failure.
   *
   * The existing file is not removed first. HDF5 truncates it when it creates the new file, so an existing file
   * survives a failure to open the path for writing, but not a failure after that. To keep the existing file until
   * the new one is complete, write to the temporary path of an AtomicFile and commit it, as the path overloads of
   * dream3d::WriteFile() do.
   */
  static H5FileIO WriteFile(const std::filesystem::path& filepath);

  /**
   * @brief Opens an existing HDF5 file for read and write.
   * Uses the file-access property list from SetFaplConfigurator(), as ReadFile() and WriteFile() do.
   * @param filepath Identifies the HDF5 file.
   * @return Valid wrapper on success, or an invalid wrapper on failure.
   */
  static H5FileIO AppendFile(const std::filesystem::path& filepath);

  /**
   * @brief Gets ReadFile() attempts since ResetReadOpenCount().
   * @return Atomic process-wide attempt count.
   *
   * Tests use this count to verify cache behavior without timing assertions.
   */
  static uint64 GetReadOpenCount();

  /**
   * @brief Resets the atomic ReadFile() attempt counter for test isolation.
   */
  static void ResetReadOpenCount();

  /**
   * @brief Sets the optional file-access property-list configurator.
   * @param configurator Receives a temporary HDF5 property-list id. An empty callback clears the hook.
   *
   * Benchmarks use this test hook to install a latency-simulating HDF5 virtual
   * file driver. Production leaves it empty and uses H5P_DEFAULT.
   *
   * Assignment and invocation run under support::ApiLock(), so they cannot race.
   * The callback also runs under this non-recursive lock. It must not call a
   * lock-taking HDF5 wrapper or SetFaplConfigurator().
   */
  static void SetFaplConfigurator(std::function<void(hid_t faplId)> configurator);

  H5FileIO() = default;

  H5FileIO(const H5FileIO& rhs) = delete;

  /**
   * @brief Moves file ownership.
   * @param rhs Supplies the file wrapper to move.
   */
  H5FileIO(H5FileIO&& rhs) noexcept = default;

  H5FileIO& operator=(const H5FileIO& rhs) = delete;
  /**
   * @brief Closes the current id without reporting the result, then takes the other wrapper's id.
   * Call close() first when the result matters.
   * Takes support::ApiLock() when an id is open, so do not call it while holding the HDF5 lock.
   * Unlike close(), it does not check for objects still open in the file.
   * @param rhs The wrapper to move from. It is left empty unless assigned to itself.
   * @return This wrapper.
   */
  H5FileIO& operator=(H5FileIO&& rhs) noexcept;

  /**
   * @brief Closes the owned id and discards the result. If HDF5 refuses to close it, the id is given up.
   */
  ~H5FileIO() noexcept override;

  /**
   * @brief Gets the file name.
   * @return Final filesystem component, or an empty string for an invalid wrapper.
   */
  std::string getName() const override;

  /**
   * @brief Gets the root object's empty relative name path.
   * @return Empty string.
   */
  std::string getNamePath() const override;

  /**
   * @brief Gets the root object's empty HDF5 path.
   * @return Empty string.
   */
  std::string getObjectPath() const override;

  /**
   * @brief Closes the file id this wrapper owns. An empty wrapper returns success.
   *
   * The file id must have one reference. Every other file id and every group, dataset, named datatype and attribute
   * in the file must be closed. If these conditions are unmet or HDF5 cannot verify them, close() leaves the file
   * open and returns -20623. Release any remaining ids or references and try again. If H5Fclose() fails, close()
   * returns -20620 and keeps the id if HDF5 left it open.
   *
   * For an open id, success means H5Fclose() succeeded for this id. HDF5 finishes writing the file only when
   * nothing else holds it open. close() cannot detect every use. For example, a file mounted into another
   * file stays open until it is unmounted. Before publishing or committing a file that must be complete, release
   * every other HDF5 holder of the file that you control, then check this result.
   *
   * The destructor and move assignment skip the check for open objects and discard the close result.
   * Takes support::ApiLock() when the file is open, so do not call it while holding the HDF5 lock.
   * @return Success, -20623 if the file cannot be confirmed ready to close, or -20620 if H5Fclose() fails.
   */
  Result<> close() override;

  /** @copydoc H5ObjectIO::releaseId() */
  hid_t releaseId() noexcept override;

protected:
  /**
   * @brief Takes ownership of one HDF5 file id.
   * @param filepath Stores the source path.
   * @param fileId Supplies the id to close during destruction.
   */
  H5FileIO(const std::filesystem::path& filepath, hid_t fileId);

  /** @brief Returns the stored id. Only a file factory can open a file. */
  hid_t open() const override;
  /** @copydoc H5ObjectIO::storedId() */
  hid_t storedId() const override;

private:
  /**
   * @brief Closes the owned id under support::ApiLock() without reporting the result, and gives the id up even if HDF5 refuses.
   * Unlike close(), it does not check for objects still open in the file.
   */
  void closeUnchecked() noexcept;

  FileIdHandle m_FileId;
};
} // namespace nx::core::hdf5
