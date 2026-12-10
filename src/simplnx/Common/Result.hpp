#pragma once

#include <string>
#include <type_traits>
#include <vector>

#include <nonstd/expected.hpp>

#include "simplnx/Common/Types.hpp"
#include "simplnx/simplnx_export.hpp"

namespace nx::core
{
/**
 * @brief Error is a simple struct of a error code and message.
 * It is meant for general purpose error reporting.
 */
struct SIMPLNX_EXPORT Error
{
  nx::core::types::int32 code = 0;
  std::string message;
};

using ErrorCollectionType = std::vector<Error>;

/**
 * @brief Warning is a simple struct of a warning code and message.
 * It is meant for general purpose warning reporting.
 */
struct SIMPLNX_EXPORT Warning
{
  int32 code = 0;
  std::string message;
};

using WarningCollectionType = std::vector<Warning>;

namespace detail
{
template <class T>
struct ResultBase
{
  /**
   * @brief Returns a reference to the contained value if valid. Otherwise throws.
   * @return T&
   */
  T& value()
  {
    return expected.value();
  }

  /**
   * @brief Returns a const reference to the contained value if valid. Otherwise throws.
   * @return const T&
   */
  const T& value() const
  {
    return expected.value();
  }

  nonstd::expected<T, std::vector<Error>> expected;
};

/**
 * @brief Base of Result<void>, which holds no value.
 * Result names ResultBase<T> directly as its base class. A base that is selected through std::conditional_t hides its
 * fields from the clang-tidy check modernize-use-designated-initializers, which then reports every `return {value};`.
 */
template <>
struct ResultBase<void>
{
  nonstd::expected<void, std::vector<Error>> expected;
};
} // namespace detail

/**
 * @brief Result is meant for reporting errors/warnings from a function with an optional contained type.
 * Functions similiarly to std::optional. Warnings are always accessible, and either the contained type or errors is accessible at a time.
 * @tparam T Contained type. May be void.
 */
template <class T = void>
struct Result : public detail::ResultBase<T>
{
  /**
   * @brief Returns true if the result succeeded (it holds a value when T is not void). An invalid result may have an empty error collection.
   * @return
   */
  bool valid() const
  {
    return detail::ResultBase<T>::expected.has_value();
  }

  /**
   * @brief Equivalent to !valid()
   * @return
   */
  bool invalid() const
  {
    return !valid();
  }

  /**
   * @brief Returns the collection of Error objects
   * @return
   */
  std::vector<Error>& errors()
  {
    return detail::ResultBase<T>::expected.error();
  }

  /**
   * @brief Returns the collection of Error objects
   * @return
   */
  const std::vector<Error>& errors() const
  {
    return detail::ResultBase<T>::expected.error();
  }

  /**
   * @brief Returns the collection of Warning Objects
   * @return
   */
  std::vector<Warning>& warnings()
  {
    return m_warnings;
  }

  /**
   * @brief Returns the collection of Warning Objects
   * @return
   */
  const std::vector<Warning>& warnings() const
  {
    return m_warnings;
  }

  std::vector<Warning> m_warnings;
};

/**
 * @brief Converts a Result<T> to a Result<> moving the errors and warnings while discarding the value.
 * @tparam T
 * @param result
 * @return Result<>
 */
template <class T>
Result<> ConvertResult(Result<T>&& result)
{
  Result<> voidResult;
  if(!result.valid())
  {
    voidResult.expected = nonstd::make_unexpected(std::move(result.errors()));
  }
  voidResult.warnings() = std::move(result).m_warnings;
  return voidResult;
}

template <class T>
Result<T> ConvertResultTo(Result<>&& fromResult, T&& value)
{
  Result<T> convertedResult;
  if(fromResult.valid())
  {
    convertedResult = {std::forward<T>(value)};
  }
  else
  {
    // Place errors from 'result' into outputActions
    convertedResult.expected = nonstd::make_unexpected(std::move(fromResult.errors()));
  }
  // Always move the warnings AFTER the other check above...
  convertedResult.warnings() = std::move(fromResult).m_warnings;

  return convertedResult;
}

template <class ToT, class FromT>
Result<ToT> ConvertInvalidResult(Result<FromT>&& result)
{
  Result<ToT> convertedResult{std::move(nonstd::make_unexpected(std::move(result.errors())))};
  convertedResult.warnings() = std::move(result).m_warnings;

  return convertedResult;
}

template <class ToT, class FromT>
Result<ToT> ConvertResultTo(Result<FromT>&& from)
requires(std::is_convertible_v<FromT, ToT>)
{
  if(from.invalid())
  {
    return {{nonstd::make_unexpected(std::move(from.errors()))}, std::move(from).m_warnings};
  }

  return {{std::move(from.value())}, std::move(from).m_warnings};
}

/**
 * @brief Convenience function to generate a standard error Result Object
 *
 * A Typical invocation would be:
 * @code
 *     return nx::core::MakeErrorResult<std::any>(-1, fmt::format("{} JSON Data does not contain an entry with a key of '{}'", prefix, name()));
 * @endcode
 * @tparam T
 * @param code Error Value. Typically negative number
 * @param message The Error message that is paired with the code
 * @return Result Object
 */
template <class T = void>
Result<T> MakeErrorResult(int32 code, std::string message)
{
  return {{nonstd::make_unexpected(std::vector<Error>{{.code = code, .message = std::move(message)}})}};
}

/**
 * @brief Generates a Result<> with a singular warning.
 * @param code
 * @param message
 * @return
 */
inline Result<> MakeWarningVoidResult(int32 code, std::string message)
{
  Result<> result;
  result.warnings().push_back(Warning{.code = code, .message = std::move(message)});
  return result;
}

/**
 * @brief Extracts a Result<> into vectors of errors/warnings. Returns the validity of the result.
 * @param result
 * @param errors
 * @param warnings
 * @return
 */
inline bool ExtractResult(Result<> result, std::vector<Error>& errors, std::vector<Warning>& warnings)
{
  warnings.reserve(warnings.size() + result.warnings().size());
  for(auto&& warning : result.warnings())
  {
    warnings.push_back(std::move(warning));
  }
  if(result.invalid())
  {
    errors.reserve(errors.size() + result.errors().size());
    for(auto&& error : result.errors())
    {
      errors.push_back(std::move(error));
    }
  }

  return result.valid();
}

/**
 * @brief Merges errors and warnings in input order, preserving failure if either input is invalid, even with no error records.
 * Does not merge the input values; a successful result holds a default-initialized value.
 * @param first
 * @param second
 * @return
 */
template <typename T = void>
inline Result<T> MergeResults(Result<T> first, Result<T> second)
{
  usize errorsSize = 0;
  if(first.invalid())
  {
    errorsSize += first.errors().size();
  }
  if(second.invalid())
  {
    errorsSize += second.errors().size();
  }
  std::vector<Error> errors;
  errors.reserve(errorsSize);

  if(first.invalid())
  {
    for(auto&& error : first.errors())
    {
      errors.push_back(std::move(error));
    }
  }
  if(second.invalid())
  {
    for(auto&& error : second.errors())
    {
      errors.push_back(std::move(error));
    }
  }

  Result<T> result = (first.invalid() || second.invalid()) ? Result<T>{{nonstd::make_unexpected(std::move(errors))}} : Result<T>{};

  result.m_warnings.reserve(first.warnings().size() + second.warnings().size());
  for(auto&& warning : first.warnings())
  {
    result.m_warnings.push_back(std::move(warning));
  }
  for(auto&& warning : second.warnings())
  {
    result.m_warnings.push_back(std::move(warning));
  }

  return result;
}

inline Result<> MergeResults(std::vector<Result<>> results)
{
  Result<> outputResult;

  for(auto& result : results)
  {
    outputResult = MergeResults(std::move(outputResult), std::move(result));
  }

  return outputResult;
}
} // namespace nx::core
