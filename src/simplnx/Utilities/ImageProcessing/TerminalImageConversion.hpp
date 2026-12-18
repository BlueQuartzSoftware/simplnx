#pragma once

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageIntegerConversion.hpp"

#include <nonstd/span.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <type_traits>

namespace nx::core::image_processing
{
/**
 * @brief Converts a floating image value to its output type, rounding Float32 overflow at the IEEE midpoint.
 * @tparam OutputType Float32 or Float64 output type.
 * @tparam InputType Float32 or Float64 working type. Float32 output also accepts wider floating-point inputs.
 * @param value Computed floating-point value.
 * @return The converted value. NaN, signed infinity, and signed zero retain their floating-point behavior.
 */
template <class OutputType, class InputType>
[[nodiscard]] OutputType NarrowFloatingImageValue(InputType value) noexcept
{
  static_assert(std::is_same_v<OutputType, float32> || std::is_same_v<OutputType, float64>);
  static_assert(std::is_same_v<InputType, float32> || std::is_same_v<InputType, float64> || (std::is_same_v<OutputType, float32> && std::is_floating_point_v<InputType>));
  if constexpr(!std::is_same_v<InputType, float32> && std::is_same_v<OutputType, float32>)
  {
    static_assert(std::numeric_limits<float32>::is_iec559 && std::numeric_limits<float32>::digits == 24 && std::numeric_limits<float32>::max_exponent == 128);
    const InputType magnitude = std::abs(value);
    if(magnitude > std::numeric_limits<float32>::max())
    {
      // At the midpoint between FLT_MAX and 2^128, ties-to-even overflows to infinity.
      constexpr InputType k_OverflowMidpoint = 0x1.ffffffp127;
      const float32 rounded = magnitude < k_OverflowMidpoint ? std::numeric_limits<float32>::max() : std::numeric_limits<float32>::infinity();
      return std::signbit(value) ? -rounded : rounded;
    }
  }
  return static_cast<OutputType>(value);
}

/**
 * @brief Converts one final image value without changing intermediate image precision.
 * @tparam OutputType Integer, float, or double output type.
 * @tparam InputType float or double working-value type.
 * @param value Final working value to convert.
 * @param output Receives the converted value. Remains unchanged when NonFinite is returned.
 * @return Valid for a floating conversion or an integer conversion within range. Clipped for a finite integer result outside the range after truncation.
 * NonFinite only for a nonfinite value with an integer output type.
 *
 * A Valid floating result can be NaN or infinity. Finite integer values truncate toward zero before clipping.
 * The exact binary exclusive upper bound avoids rounding a native 64-bit maximum into an unsafe cast.
 * This helper does not aggregate warnings.
 */
template <class OutputType, class InputType>
[[nodiscard]] TerminalImageConversionStatus ConvertTerminalImageValue(InputType value, OutputType& output) noexcept
{
  static_assert(std::is_same_v<InputType, float32> || std::is_same_v<InputType, float64>);
  static_assert(!std::is_same_v<OutputType, bool>, "Boolean is not an image conversion output type");
  if constexpr(std::is_integral_v<OutputType>)
  {
    return detail::SaturateCastFromDouble(static_cast<float64>(value), output);
  }
  else
  {
    output = NarrowFloatingImageValue<OutputType>(value);
    return TerminalImageConversionStatus::Valid;
  }
}

namespace detail
{
/**
 * @class TerminalConversionState
 * @brief Counts results from final output buffers. Records the lowest rejected flat index.
 * @details Workers can record outcomes concurrently. Read the state after the workers join.
 */
class TerminalConversionState
{
public:
  explicit TerminalConversionState(usize totalValues)
  : m_TotalValues(totalValues)
  {
  }
  ~TerminalConversionState() = default;
  TerminalConversionState(const TerminalConversionState&) = delete;
  TerminalConversionState(TerminalConversionState&&) = delete;
  TerminalConversionState& operator=(const TerminalConversionState&) = delete;
  TerminalConversionState& operator=(TerminalConversionState&&) = delete;

  /**
   * @struct BufferCounts
   * @brief Records conversion counts for one worker buffer and the flat output index of its first rejected value.
   */
  struct BufferCounts
  {
    usize inspected = 0;
    usize clipped = 0;
    usize nonfinite = 0;
    usize nonfinite_index = 0;
  };

  /**
   * @brief Merges one worker's counts after it finishes inspecting a buffer.
   * @param counts Counts and single-rejection location collected by the worker.
   */
  void recordBuffer(const BufferCounts& counts) noexcept
  {
    m_Inspected.fetch_add(counts.inspected, std::memory_order_relaxed);
    if(counts.clipped != 0)
    {
      m_Clipped.fetch_add(counts.clipped, std::memory_order_relaxed);
    }
    if(counts.nonfinite != 0)
    {
      m_NonFinite.fetch_add(counts.nonfinite, std::memory_order_relaxed);
      usize lowestIndex = m_NonFiniteIndex.load(std::memory_order_relaxed);
      while(counts.nonfinite_index < lowestIndex && !m_NonFiniteIndex.compare_exchange_weak(lowestIndex, counts.nonfinite_index, std::memory_order_relaxed))
      {
        // A concurrent worker can lower the saved index before this update succeeds.
      }
    }
  }

  usize clippedCount() const noexcept
  {
    return m_Clipped.load(std::memory_order_relaxed);
  }
  usize nonFiniteCount() const noexcept
  {
    return m_NonFinite.load(std::memory_order_relaxed);
  }
  /**
   * @brief Returns the lowest rejected index when nonFiniteCount() is nonzero and all workers have joined.
   * @return The flat output index of the single rejected value.
   */
  usize nonFiniteIndex() const noexcept
  {
    return m_NonFiniteIndex.load(std::memory_order_relaxed);
  }
  bool partial() const noexcept
  {
    return m_Inspected.load(std::memory_order_relaxed) < m_TotalValues;
  }

private:
  usize m_TotalValues;
  std::atomic<usize> m_Inspected{0};
  std::atomic<usize> m_Clipped{0};
  std::atomic<usize> m_NonFinite{0};
  std::atomic<usize> m_NonFiniteIndex{std::numeric_limits<usize>::max()};
};

/**
 * @brief Adds caller-owned diagnostics to the result at the end of terminal conversion.
 */
using TerminalConversionReporterType = Result<>(const TerminalConversionState&, Result<>);

/**
 * @brief Converts a working buffer and counts every inspected final value, including values after a rejection.
 * @tparam T Destination pixel type.
 * @tparam Real Working pixel type of the computed values.
 * @param input Final working values to inspect.
 * @param output Destination span with at least input.size() elements.
 * @param offset Flat image index corresponding to the first value.
 * @param state Accumulates counts from this and other buffers.
 * @param shouldCancel Requests early termination of the conversion.
 * @param valuesPerRow Width of a tile row, or zero for a contiguous span.
 * @param rowStride Distance between successive row starts in the image.
 * @return True when the entire buffer can be written to the destination. Cancellation before completion or a rejected nonfinite value returns false.
 * On false, discard the output. It may already contain converted values.
 * @details For an X tile, valuesPerRow is the tile width and rowStride is the image width.
 */
template <class T, class Real>
bool ConvertTerminalImageBuffer(nonstd::span<const Real> input, nonstd::span<T> output, usize offset, TerminalConversionState& state, const std::atomic_bool& shouldCancel, usize valuesPerRow = 0,
                                usize rowStride = 0)
{
  usize clipped = 0;
  usize nonFinite = 0;
  usize rejectedIndex = 0;
  usize index = 0;
  for(; index < input.size(); ++index)
  {
    if((index & 4095ULL) == 0 && shouldCancel)
    {
      break;
    }
    T value{};
    const auto status = ConvertTerminalImageValue(input[index], value);
    if(status != TerminalImageConversionStatus::NonFinite)
    {
      output[index] = value;
    }
    if(status == TerminalImageConversionStatus::Clipped)
    {
      ++clipped;
    }
    else if(status == TerminalImageConversionStatus::NonFinite)
    {
      if(nonFinite == 0)
      {
        rejectedIndex = valuesPerRow == 0 ? offset + index : offset + ((index / valuesPerRow) * rowStride) + (index % valuesPerRow);
      }
      ++nonFinite;
    }
  }
  state.recordBuffer({.inspected = index, .clipped = clipped, .nonfinite = nonFinite, .nonfinite_index = rejectedIndex});
  return index == input.size() && nonFinite == 0;
}

/**
 * @brief Converts values directly into the resident output span.
 * @tparam T Destination pixel type.
 * @tparam Real Working pixel type.
 * @param input Final working values in image order.
 * @param output Destination values. A rejected conversion leaves that value untouched.
 * @param offset Flat image index of the first value.
 * @param state Accumulates conversion counts.
 * @param shouldCancel Requests early termination between blocks.
 */
template <class T, class Real>
void ConvertResidentTerminalImageBuffer(nonstd::span<const Real> input, nonstd::span<T> output, usize offset, TerminalConversionState& state, const std::atomic_bool& shouldCancel)
{
  constexpr usize k_BlockSize = std::is_integral_v<T> ? 512 : 4096;
  for(usize start = 0; start < input.size() && !shouldCancel;)
  {
    const usize length = std::min(k_BlockSize, input.size() - start);
    ConvertTerminalImageBuffer(input.subspan(start, length), output.subspan(start, length), offset + start, state, shouldCancel);
    start += length;
  }
}
} // namespace detail
} // namespace nx::core::image_processing
