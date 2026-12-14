#pragma once

#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/H5FileIO.hpp"

#include <hdf5.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>

/**
 * @file FailCloseVfd.hpp
 * @brief Test-only HDF5 virtual file driver whose close or write callback reports a failure while armed.
 *
 * Writers must report a file whose final close failed (for example, a last flush that hits a full disk). Real disks cannot be made to
 * fail on demand, so tests install this driver through hdf5::H5FileIO::SetFaplConfigurator(). It reads and writes through stdio like the
 * default driver. While the close failure is armed, its close callback still releases the file but returns a failure and counts it.
 * While the write failure is armed, its write callback writes nothing and returns a failure.
 *
 * Adapted from the driver in PR #1859.
 */
namespace nx::core::unit_test::fail_close_vfd
{
/**
 * @struct FailCloseFile
 * @brief Per-file driver state. HDF5 requires H5FD_t as the first member so it can treat the struct as its public file record.
 */
struct FailCloseFile
{
  H5FD_t pub{};
  std::FILE* fp = nullptr;
  haddr_t eoa = 0;
  haddr_t eof = 0;
};

/**
 * @brief True while the close callback must report a failure. Only FailCloseArmGuard sets it.
 */
inline std::atomic<bool> SCloseArmed{false};

/**
 * @brief Number of close callbacks that reported a failure in this process. Tests compare it before and after a write.
 */
inline std::atomic<int32_t> SCloseFailureCount{0};

/**
 * @brief True while the write callback must report a failure. Only FailWriteArmGuard sets it.
 */
inline std::atomic<bool> SWriteArmed{false};

/**
 * @brief Number of write callbacks that reported a failure in this process.
 */
inline std::atomic<int32_t> SWriteFailureCount{0};

/**
 * @brief Moves the stdio position to an HDF5 address with a 64-bit offset on every platform.
 * @param fp Open stdio stream.
 * @param addr Byte offset from the start of the file.
 */
inline void Seek(std::FILE* fp, haddr_t addr)
{
#ifdef _WIN32
  _fseeki64(fp, static_cast<int64_t>(addr), SEEK_SET);
#else
  fseeko(fp, static_cast<off_t>(addr), SEEK_SET);
#endif
}

/**
 * @brief Driver open callback: opens the file with the stdio mode that matches the HDF5 access flags.
 * @param name File path.
 * @param flags HDF5 access flags (H5F_ACC_TRUNC creates or truncates, H5F_ACC_RDWR opens for update, otherwise read-only).
 * @return Driver file record, or null when the file cannot be opened.
 */
inline H5FD_t* Open(const char* name, unsigned flags, hid_t /*fapl*/, haddr_t /*maxaddr*/)
{
  const char* modePtr = (flags & H5F_ACC_TRUNC) != 0 ? "w+b" : ((flags & H5F_ACC_RDWR) != 0 ? "r+b" : "rb");
  std::FILE* streamPtr = std::fopen(name, modePtr);
  if(streamPtr == nullptr)
  {
    return nullptr;
  }
  auto* filePtr = new FailCloseFile();
  filePtr->fp = streamPtr;
#ifdef _WIN32
  _fseeki64(streamPtr, 0, SEEK_END);
  filePtr->eof = static_cast<haddr_t>(_ftelli64(streamPtr));
#else
  fseeko(streamPtr, 0, SEEK_END);
  filePtr->eof = static_cast<haddr_t>(ftello(streamPtr));
#endif
  return reinterpret_cast<H5FD_t*>(filePtr);
}

/**
 * @brief Driver close callback: always releases the stream and the record; while armed, reports a failure and counts it.
 * @param fdt Driver file record.
 * @return 0, or -1 while armed.
 */
inline herr_t Close(H5FD_t* fdt)
{
  auto* filePtr = reinterpret_cast<FailCloseFile*>(fdt);
  std::fclose(filePtr->fp);
  delete filePtr;
  if(SCloseArmed.load())
  {
    SCloseFailureCount.fetch_add(1);
    return -1;
  }
  return 0;
}

/**
 * @brief Driver callback: returns the end of the address space HDF5 has allocated.
 */
inline haddr_t GetEoa(const H5FD_t* fdt, H5FD_mem_t /*type*/)
{
  return reinterpret_cast<const FailCloseFile*>(fdt)->eoa;
}

/**
 * @brief Driver callback: records the end of the address space HDF5 has allocated.
 */
inline herr_t SetEoa(H5FD_t* fdt, H5FD_mem_t /*type*/, haddr_t addr)
{
  reinterpret_cast<FailCloseFile*>(fdt)->eoa = addr;
  return 0;
}

/**
 * @brief Driver callback: returns the physical end of the file.
 */
inline haddr_t GetEof(const H5FD_t* fdt, H5FD_mem_t /*type*/)
{
  return reinterpret_cast<const FailCloseFile*>(fdt)->eof;
}

/**
 * @brief Driver read callback: reads bytes at an address and zero-fills past the physical end, as HDF5 drivers must.
 */
inline herr_t Read(H5FD_t* fdt, H5FD_mem_t /*type*/, hid_t /*dxpl*/, haddr_t addr, size_t size, void* buf)
{
  auto* filePtr = reinterpret_cast<FailCloseFile*>(fdt);
  Seek(filePtr->fp, addr);
  const size_t got = std::fread(buf, 1, size, filePtr->fp);
  if(got < size)
  {
    std::memset(static_cast<char*>(buf) + got, 0, size - got);
  }
  return 0;
}

/**
 * @brief Driver write callback: writes bytes at an address and extends the physical end.
 * @return 0, or -1 after a short write or while the write failure is armed.
 */
inline herr_t Write(H5FD_t* fdt, H5FD_mem_t /*type*/, hid_t /*dxpl*/, haddr_t addr, size_t size, const void* buf)
{
  if(SWriteArmed.load())
  {
    SWriteFailureCount.fetch_add(1);
    return -1;
  }
  auto* filePtr = reinterpret_cast<FailCloseFile*>(fdt);
  Seek(filePtr->fp, addr);
  if(std::fwrite(buf, 1, size, filePtr->fp) != size)
  {
    return -1;
  }
  filePtr->eof = std::max(filePtr->eof, static_cast<haddr_t>(addr + size));
  return 0;
}

/**
 * @brief Registers the driver with HDF5 once per process.
 * @return The driver identifier, or a negative value when registration failed.
 *
 * The identifier stays registered for the life of the process, so every test in an executable shares it.
 */
inline hid_t RegisterFailCloseVfd()
{
  static const hid_t driverId = []() {
    static H5FD_class_t driverClass{};
    driverClass.version = H5FD_CLASS_VERSION;
    driverClass.value = static_cast<H5FD_class_value_t>(4243);
    driverClass.name = "simplnx_fail_close";
    driverClass.maxaddr = HADDR_MAX - 1;
    driverClass.fc_degree = H5F_CLOSE_WEAK;
    driverClass.open = Open;
    driverClass.close = Close;
    driverClass.get_eoa = GetEoa;
    driverClass.set_eoa = SetEoa;
    driverClass.get_eof = GetEof;
    driverClass.read = Read;
    driverClass.write = Write;
    std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    return H5FDregister(&driverClass);
  }();
  return driverId;
}

/**
 * @brief Returns how many close callbacks have reported a failure in this process.
 */
inline int32_t CloseFailureCount()
{
  return SCloseFailureCount.load();
}

/**
 * @brief Returns how many write callbacks have reported a failure in this process.
 */
inline int32_t WriteFailureCount()
{
  return SWriteFailureCount.load();
}

/**
 * @class DriverRouteGuard
 * @brief Routes every file that H5FileIO creates or opens through the driver for the guard's lifetime, without arming a failure.
 */
class DriverRouteGuard
{
public:
  /**
   * @brief Installs the driver through H5FileIO::SetFaplConfigurator().
   * @param driverId Identifier from RegisterFailCloseVfd(); the caller checks that it is valid.
   */
  explicit DriverRouteGuard(hid_t driverId)
  {
    hdf5::H5FileIO::SetFaplConfigurator([driverId](hid_t faplId) { H5Pset_driver(faplId, driverId, nullptr); });
  }

  /**
   * @brief Restores the default file-access property list.
   */
  ~DriverRouteGuard() noexcept
  {
    hdf5::H5FileIO::SetFaplConfigurator({});
  }

  DriverRouteGuard(const DriverRouteGuard&) = delete;
  DriverRouteGuard(DriverRouteGuard&&) = delete;
  DriverRouteGuard& operator=(const DriverRouteGuard&) = delete;
  DriverRouteGuard& operator=(DriverRouteGuard&&) = delete;
};

/**
 * @class FailWriteArmGuard
 * @brief Makes every write of the driver fail for the guard's lifetime. Files must already use the driver, for example
 * through a DriverRouteGuard.
 */
class FailWriteArmGuard
{
public:
  /**
   * @brief Arms the write failure.
   */
  FailWriteArmGuard()
  {
    SWriteArmed.store(true);
  }

  /**
   * @brief Disarms the write failure.
   */
  ~FailWriteArmGuard() noexcept
  {
    SWriteArmed.store(false);
  }

  FailWriteArmGuard(const FailWriteArmGuard&) = delete;
  FailWriteArmGuard(FailWriteArmGuard&&) = delete;
  FailWriteArmGuard& operator=(const FailWriteArmGuard&) = delete;
  FailWriteArmGuard& operator=(FailWriteArmGuard&&) = delete;
};

/**
 * @class FailCloseArmGuard
 * @brief Routes every file that H5FileIO creates or opens through the driver and arms its close failure for the guard's lifetime.
 *
 * Construct it only around the call under test: files opened while it lives use the driver, and every driver close fails until it is
 * destroyed. The destructor disarms the driver and removes the configurator, even when the call under test throws.
 */
class FailCloseArmGuard
{
public:
  /**
   * @brief Installs the driver through H5FileIO::SetFaplConfigurator() and arms the close failure.
   * @param driverId Identifier from RegisterFailCloseVfd(); the caller checks that it is valid.
   */
  explicit FailCloseArmGuard(hid_t driverId)
  {
    hdf5::H5FileIO::SetFaplConfigurator([driverId](hid_t faplId) { H5Pset_driver(faplId, driverId, nullptr); });
    SCloseArmed.store(true);
  }

  /**
   * @brief Disarms the close failure and restores the default file-access property list.
   */
  ~FailCloseArmGuard() noexcept
  {
    SCloseArmed.store(false);
    hdf5::H5FileIO::SetFaplConfigurator({});
  }

  FailCloseArmGuard(const FailCloseArmGuard&) = delete;
  FailCloseArmGuard(FailCloseArmGuard&&) = delete;
  FailCloseArmGuard& operator=(const FailCloseArmGuard&) = delete;
  FailCloseArmGuard& operator=(FailCloseArmGuard&&) = delete;
};
} // namespace nx::core::unit_test::fail_close_vfd
