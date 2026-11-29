#pragma once

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingFilterUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageTransferResult.hpp"

#include <fmt/format.h>
#include <nonstd/span.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <functional>
#include <limits>
#include <type_traits>
#include <utility>
#include <vector>

/** @namespace nx::core::write_image_color
 * @brief Contains color safety operations used only by the image writer.
 */
namespace nx::core::write_image_color
{
/** @brief Output width, height, and number of slices, in that order. */
using SliceExtentsType = std::array<usize, 3>;

/**
 * @brief Checks the products used by color slice, group and RGB indexes.
 * @param extents Output width, height, and slice count.
 * @param bytesPerScalar Element size of the numeric source type.
 * @param hasMask Whether the source group also holds a mask.
 * @param bandHeight Number of extra RGB rows for the scale bar.
 * @return An error for empty dimensions or unrepresentable buffer sizes.
 */
inline Result<> ValidateSize(const SliceExtentsType& extents, usize bytesPerScalar, bool hasMask, usize bandHeight = 0)
{
  constexpr int32 k_InvalidSliceDimensions = -27030;
  constexpr int32 k_ColorBufferSizeOverflow = -27032;
  const auto& [width, height, slices] = extents;
  constexpr usize k_Maximum = std::numeric_limits<usize>::max();
  const usize bytesPerValue = bytesPerScalar + (hasMask ? std::max(sizeof(bool), sizeof(uint8)) : 0);
  if(width == 0 || height == 0 || slices == 0 || width > k_Maximum / height)
  {
    return MakeErrorResult(
        k_InvalidSliceDimensions,
        fmt::format(
            "Write Image color slice dimensions are empty or too large (width {}, height {}, slice count {}, index limit {}). Use positive dimensions whose width times height fits this limit.", width,
            height, slices, k_Maximum));
  }
  const usize pixels = width * height;
  if(pixels > k_Maximum / 3 || pixels > k_Maximum / bytesPerValue || slices > k_Maximum / (pixels * bytesPerValue) || bandHeight > k_Maximum / (width * 3) - height)
  {
    return MakeErrorResult(
        k_ColorBufferSizeOverflow,
        fmt::format("Write Image color buffer sizes exceed the supported index range (width {}, height {}, slice count {}, scale bar height {}, index limit {}). Reduce the image dimensions.", width,
                    height, slices, bandHeight, k_Maximum));
  }
  return {};
}

/**
 * @brief Finds the finite range of a scalar volume, including masked pixels.
 * @tparam T Numeric scalar type stored in the array.
 * @param array Single-component source array.
 * @param shouldCancel Stops the scan between pages. The caller discards a partial range on cancellation.
 * @param reportRange Optional synchronous callback after each complete page.
 * @return Minimum and maximum with all read diagnostics. Both endpoints are zero if no finite value exists.
 */
template <typename T>
Result<std::pair<T, T>> ScanRange(const IDataArray& array, const std::atomic_bool& shouldCancel, const std::function<void(usize, usize)>& reportRange)
{
  const auto& store = array.getIDataStoreRefAs<AbstractDataStore<T>>();
  const usize count = store.getNumberOfTuples();
  if(count == 0)
  {
    return MakeErrorResult<std::pair<T, T>>(-27020, fmt::format("Write Image cannot compute the color range of empty array '{}'. Select an array with at least one tuple.", array.getName()));
  }
  constexpr usize k_TargetPageBytes = usize{1024} * usize{1024};
  std::vector<T> values(std::min(count, k_TargetPageBytes / sizeof(T)));
  T minimum = std::numeric_limits<T>::max();
  T maximum = std::numeric_limits<T>::lowest();
  Result<> status;
  for(usize offset = 0; offset < count && !shouldCancel;)
  {
    const usize size = std::min(values.size(), count - offset);
    const nonstd::span<T> page(values.data(), size);
    image_processing::AccumulateTransferResult(status, store.copyIntoBuffer(offset, page));
    if(status.invalid())
    {
      return ConvertInvalidResult<std::pair<T, T>>(std::move(status));
    }
    for(T value : page)
    {
      if constexpr(std::is_floating_point_v<T>)
      {
        if(!std::isfinite(value))
        {
          continue;
        }
      }
      minimum = std::min(minimum, value);
      maximum = std::max(maximum, value);
    }
    offset += size;
    if(reportRange)
    {
      reportRange(offset, count);
    }
  }
  return ConvertResultTo(std::move(status), minimum <= maximum ? std::pair{minimum, maximum} : std::pair<T, T>{});
}

/**
 * @brief Normalizes native distances without signed overflow or endpoint collapse.
 * @tparam T Scalar input type.
 * @param value Input sample. A nonfinite value maps to the first control.
 * @param minimum Finite native minimum.
 * @param maximum Finite native maximum.
 * @return Finite float32 coordinate in [0, 1].
 */
template <typename T>
float32 Normalize(T value, T minimum, T maximum)
{
  if constexpr(std::is_floating_point_v<T>)
  {
    if(!std::isfinite(value))
    {
      return 0.0F;
    }
  }
  if(minimum == maximum || value <= minimum)
  {
    return 0.0F;
  }
  if(value >= maximum)
  {
    return 1.0F;
  }
  float64 fraction = 0;
  if constexpr(std::is_integral_v<T>)
  {
    // Unsigned subtraction is defined modulo 2^N. Since minimum <= value <=
    // maximum, both distances fit the corresponding unsigned native type.
    using UnsignedType = std::make_unsigned_t<T>;
    const auto numerator = static_cast<UnsignedType>(static_cast<UnsignedType>(value) - static_cast<UnsignedType>(minimum));
    const auto denominator = static_cast<UnsignedType>(static_cast<UnsignedType>(maximum) - static_cast<UnsignedType>(minimum));
    fraction = static_cast<float64>(numerator) / static_cast<float64>(denominator);
  }
  else
  {
    const float64 low = static_cast<float64>(minimum);
    const float64 high = static_cast<float64>(maximum);
    const float64 current = static_cast<float64>(value);
    // The bound can round up, so scale at equality to avoid an overflowing width.
    if(low < 0 && high > 0 && high >= std::numeric_limits<float64>::max() + low)
    {
      fraction = (current * 0.5 - low * 0.5) / (high * 0.5 - low * 0.5);
    }
    else
    {
      fraction = (current - low) / (high - low);
    }
  }
  return static_cast<float32>(std::clamp(fraction, 0.0, 1.0));
}

/**
 * @brief Validates the palette data the writer will index and interpolate.
 * @param points Packed position/RGB controls.
 * @param bins Normalized control positions.
 * @return An error for invalid sizes, nonfinite values or unordered positions.
 */
inline Result<> ValidatePalette(const std::vector<float32>& points, const std::vector<float32>& bins)
{
  constexpr int32 k_InvalidPalette = -27029;
  if(points.size() < 8 || points.size() % 4 != 0 || bins.size() != points.size() / 4 || !std::ranges::all_of(points, [](float32 value) { return std::isfinite(value); }) ||
     !std::ranges::all_of(bins, [](float32 value) { return std::isfinite(value); }) || !std::ranges::is_sorted(bins))
  {
    return MakeErrorResult(k_InvalidPalette, "Write Image requires at least two finite color controls in position order. Select a valid color preset.");
  }
  for(usize index = 4; index < points.size(); index += 4)
  {
    if(points[index] < points[index - 4])
    {
      return MakeErrorResult(k_InvalidPalette, fmt::format("Write Image color control positions must be in order, but {} follows {}. Select a valid color preset.", points[index], points[index - 4]));
    }
  }
  return {};
}

/**
 * @brief Interpolates RGB channels between control points and truncates them to bytes.
 * At either endpoint, use the first or last color even when several controls share that position.
 * @pre The caller has validated the palette.
 * @param bins Validated normalized control positions.
 * @param value Finite normalized coordinate in [0, 1].
 * @param points Validated packed position/RGB controls.
 * @return Three uint8 channels, with the existing truncation rule.
 */
inline std::array<uint8, 3> ComputeRgb(const std::vector<float32>& bins, float32 value, const std::vector<float32>& points)
{
  const usize last = bins.size() - 1;
  usize left = 0;
  usize right = 0;
  float32 fraction = 0;
  if(value >= 1)
  {
    left = last;
    right = last;
  }
  else if(value > 0)
  {
    right = static_cast<usize>(std::ranges::lower_bound(bins, value) - bins.begin());
    right = std::min(last, std::max<usize>(1, right));
    left = right - 1;
    const float32 width = bins[right] - bins[left];
    if(width > 0)
    {
      fraction = std::clamp((value - bins[left]) / width, 0.0F, 1.0F);
    }
  }
  std::array<uint8, 3> rgb{};
  for(usize channel = 0; channel < rgb.size(); ++channel)
  {
    const float64 scaled = (points[(left * 4) + channel + 1] * (1.0 - fraction) + points[(right * 4) + channel + 1] * fraction) * 255;
    rgb.at(channel) = image_processing::detail::SaturateCastFromDouble<uint8>(scaled);
  }
  return rgb;
}
} // namespace nx::core::write_image_color
