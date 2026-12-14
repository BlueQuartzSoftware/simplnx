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
 * @brief Owns one move-only HDF5 file identifier.
 *
 * Static open methods serialize their HDF5 calls with support::ApiLock().
 * Different wrapper objects can operate on different threads, but concurrent
 * access to the same H5FileIO object is not supported. HDF5 receives a narrow
 * native path string.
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
   * @brief Replaces an existing path and creates a new HDF5 file.
   * @param filepath Identifies the file to replace or create.
   * @return Valid wrapper on success, or an invalid wrapper on failure.
   *
   * Filesystem removal occurs before HDF5 creation and is not recoverable through this API.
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
   * @param configurator Receives a temporary HDF5 property-list ID. An empty callback clears the hook.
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
   * @brief Closes the file this wrapper owns, then takes ownership of the other wrapper's file.
   * The terminal close skips the holder check and gives up an id HDF5 refuses to close. Call close() first when the result matters.
   * Takes support::ApiLock() when a file is open, so do not call it while holding the HDF5 lock.
   * @param rhs The wrapper to move from. It is left empty unless assigned to itself.
   * @return This wrapper.
   */
  H5FileIO& operator=(H5FileIO&& rhs) noexcept;

  /**
   * @brief Attempts one locked file close without the holder check and gives up any id HDF5 leaves open.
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
   * @brief Creates or opens an HDF5 dataset with the given name, dimensions, and datatype.
   *
   * This method should only be called by simplnx HDF5 IO wrapper classes.
   * @param name
   * @param dims
   * @param dataType
   * @return HighFive::DataSet
   */
  // hid_t createOrOpenH5Dataset(const std::string& name, const DimsType& dims, DataType dataType) override;

  /**
   * @brief Closes the file id this wrapper owns and reports whether HDF5 accepted the close.
   *
   * An empty wrapper returns success. Otherwise close() first checks that no other id of the same file and no open
   * group, dataset, named datatype or attribute in it is still held. If one is, close() leaves the file open and
   * returns -20623. Close every child wrapper and handle first, then call close() again. If none is, close() calls
   * H5Fclose() and returns -20620 if it fails. If HDF5 keeps the id after a failed close, the wrapper still owns it.
   *
   * Success means that H5Fclose() succeeded for this id. HDF5 writes and releases the file itself only when its
   * last holder goes away, and some holders are not visible to this check. For example, a file mounted into another
   * file stays open until it is unmounted. A caller that must know the file is complete before it publishes or
   * commits it first releases every other HDF5 holder of the file that it controls, then checks this result.
   *
   * The destructor and move assignment close the file without the holder check and discard the result.
   * Takes support::ApiLock() when the file is open, so do not call it while holding the HDF5 lock.
   * @return Success, also when the file is already closed, -20623 if another holder keeps the file open, or -20620
   * if HDF5 cannot close the file.
   */
  Result<> close() override;

protected:
  /**
   * @brief Takes ownership of one HDF5 file identifier.
   * @param filepath Stores the source path.
   * @param fileId Supplies the identifier to close during destruction.
   */
  H5FileIO(const std::filesystem::path& filepath, hid_t fileId);

  hid_t open() const override;
  /** @copydoc H5ObjectIO::storedId() */
  hid_t storedId() const override;

  /** @copydoc H5ObjectIO::storeId() */
  void storeId(hid_t id) const override;

private:
  /**
   * @brief Attempts one locked file close without the holder check and gives up any id HDF5 leaves open.
   * Takes support::ApiLock() when the file is open.
   */
  void closeUnchecked() noexcept;

  mutable FileIdHandle m_FileId;
};
} // namespace nx::core::hdf5
