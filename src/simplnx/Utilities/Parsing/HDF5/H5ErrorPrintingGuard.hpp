#pragma once

#include <H5Epublic.h>

namespace nx::core::hdf5
{
/**
 * @brief Stops HDF5 from printing errors until the guard goes out of scope, then restores the previous error handler.
 *
 * Use it around a call that is allowed to fail, such as a check for an object that may not exist.
 * HDF5 here is built without thread safety, so the whole process shares one error handler. When you hold support::ApiLock(),
 * declare the guard after the lock guard so the handler is restored before the HDF5 lock is released.
 */
class H5ErrorPrintingGuard
{
public:
  /** @brief Saves the current error handler, then turns off error printing. */
  H5ErrorPrintingGuard() noexcept
  : m_IsActive(H5Eget_auto2(H5E_DEFAULT, &m_ErrorFunction, &m_ClientDataPtr) >= 0 && H5Eset_auto2(H5E_DEFAULT, nullptr, nullptr) >= 0)
  {
  }

  /** @brief Restores the saved error handler if the constructor turned printing off. */
  ~H5ErrorPrintingGuard() noexcept
  {
    if(m_IsActive)
    {
      H5Eset_auto2(H5E_DEFAULT, m_ErrorFunction, m_ClientDataPtr);
    }
  }

  /** @brief A guard belongs to one scope, so it cannot be copied or moved. */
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
