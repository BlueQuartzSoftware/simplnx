#pragma once

#include "simplnx/simplnx_export.hpp"

#include "simplnx/Common/Result.hpp"

#include <filesystem>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace nx::core
{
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
/**
 * @brief Runs a Result-returning operation and reports a stale source as its original error.
 * @tparam Operation Callable that returns a Result.
 * @param operation Performs the operation.
 * @return The operation's result, or the stale file code and message.
 * @throws Any exception other than StaleFileError raised by the operation.
 */
template <typename Operation>
auto ConvertStaleFileError(Operation&& operation) -> decltype(std::forward<Operation>(operation)())
{
  try
  {
    return std::forward<Operation>(operation)();
  } catch(const StaleFileError& error)
  {
    return {{nonstd::make_unexpected(ErrorCollectionType{{.code = error.code(), .message = error.what()}})}};
  }
}
} // namespace nx::core
