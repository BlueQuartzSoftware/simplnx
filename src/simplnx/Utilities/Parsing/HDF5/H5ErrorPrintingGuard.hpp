#pragma once

#include <H5Epublic.h>

namespace nx::core::hdf5
{
/**
 * @brief Temporarily disables automatic error reporting on the default HDF5 error stack.
 * @note The HDF5 error handler is process-global in this build. When holding support::ApiLock(), declare the guard after the lock.
 */
class H5ErrorPrintingGuard
{
public:
  /** @brief Saves the current handler and its client data before disabling error reporting. */
  H5ErrorPrintingGuard() noexcept
  : m_IsActive(H5Eget_auto2(H5E_DEFAULT, &m_ErrorFunction, &m_ClientDataPtr) >= 0 && H5Eset_auto2(H5E_DEFAULT, nullptr, nullptr) >= 0)
  {
  }

  /** @brief Restores the saved handler if error reporting was successfully disabled. */
  ~H5ErrorPrintingGuard() noexcept
  {
    if(m_IsActive)
    {
      H5Eset_auto2(H5E_DEFAULT, m_ErrorFunction, m_ClientDataPtr);
    }
  }

  H5ErrorPrintingGuard(const H5ErrorPrintingGuard&) = delete;
  H5ErrorPrintingGuard& operator=(const H5ErrorPrintingGuard&) = delete;
  H5ErrorPrintingGuard(H5ErrorPrintingGuard&&) = delete;
  H5ErrorPrintingGuard& operator=(H5ErrorPrintingGuard&&) = delete;

private:
  H5E_auto2_t m_ErrorFunction = nullptr;
  void* m_ClientDataPtr = nullptr;
  bool m_IsActive = false;
};
} // namespace nx::core::hdf5
