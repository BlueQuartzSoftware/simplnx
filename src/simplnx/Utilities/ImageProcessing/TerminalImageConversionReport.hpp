#pragma once

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Utilities/ImageProcessing/TerminalImageConversion.hpp"

#include <fmt/format.h>

#include <string_view>
#include <utility>

namespace nx::core::image_processing::detail
{
/**
 * @brief Formats up to one error and one warning after all terminal workers finish.
 * @param state Combined counts from final conversion.
 * @param result Transfer diagnostics already collected.
 * @param operationName Operation and optional output type to name in diagnostics.
 * @param nonFiniteCode Error code for a rejected integer conversion.
 * @param clippedCode Warning code for clipped integers.
 * @param nonFiniteAdvice Action to take after a rejected conversion.
 * @param clippingAdvice Action to take after clipping.
 * @return Transfer diagnostics with the conversion error or warning, if present.
 */
inline Result<> ReportTerminalImageConversion(const TerminalConversionState& state, Result<> result, std::string_view operationName, int32 nonFiniteCode, int32 clippedCode,
                                              std::string_view nonFiniteAdvice, std::string_view clippingAdvice)
{
  const std::string_view partial = state.partial() ? " Partial count from the inspected output." : "";
  if(state.nonFiniteCount() != 0)
  {
    const auto location = state.nonFiniteCount() == 1 ? fmt::format(" at flat value index {}", state.nonFiniteIndex()) : fmt::format(" (lowest flat value index {})", state.nonFiniteIndex());
    Result<> error = MakeErrorResult(nonFiniteCode, fmt::format("{} computed {} nonfinite {}{} for integer output.{} {}", operationName, state.nonFiniteCount(),
                                                                state.nonFiniteCount() == 1 ? "value" : "values", location, partial, nonFiniteAdvice));
    result = MergeResults(std::move(result), std::move(error));
  }
  if(state.clippedCount() != 0)
  {
    result.warnings().push_back({.code = clippedCode,
                                 .message = fmt::format("{} clipped {} finite {} to the integer output range after truncation.{} {}", operationName, state.clippedCount(),
                                                        state.clippedCount() == 1 ? "value" : "values", partial, clippingAdvice)});
  }
  return result;
}
} // namespace nx::core::image_processing::detail
