#pragma once

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Utilities/ColorTableUtilities.hpp"

#include <fmt/format.h>
#include <nonstd/span.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <functional>
#include <limits>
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
 * @return Finite extrema or the first read failure. Both endpoints are zero if there are no finite values.
 */
template <typename T>
Result<std::pair<T, T>> ScanRange(const IDataArray& array, const std::atomic_bool& shouldCancel, const std::function<void(usize, usize)>& reportRange)
{
  const auto& store = array.getIDataStoreRefAs<AbstractDataStore<T>>();
  const usize count = RequireTupleCount(store.getNumberOfTuples());
  if(count == 0)
  {
    return MakeErrorResult<std::pair<T, T>>(-27020, fmt::format("Write Image cannot compute the color range of empty array '{}'. Select an array with at least one tuple.", array.getName()));
  }
  constexpr usize k_TargetPageBytes = usize{1024} * usize{1024};
  std::vector<T> values(std::min(count, k_TargetPageBytes / sizeof(T)));
  color_table_utilities::FiniteScalarRange<T> range;
  for(usize offset = 0; offset < count && !shouldCancel;)
  {
    const usize size = std::min(values.size(), count - offset);
    const nonstd::span<T> page(values.data(), size);
    if(Result<> result = store.copyIntoBuffer(offset, page); result.invalid())
    {
      return ConvertInvalidResult<std::pair<T, T>>(std::move(result));
    }
    for(T value : page)
    {
      range.add(value);
    }
    offset += size;
    if(reportRange)
    {
      reportRange(offset, count);
    }
  }
  return {range.values()};
}

/**
 * @brief Validates the palette data the writer will index and interpolate.
 * @param points Packed position/RGB controls.
 * @param bins Normalized control positions.
 * @return An error for invalid sizes, nonfinite values or unordered positions.
 */
inline Result<> ValidatePalette(const std::vector<float32>& points, const std::vector<float64>& bins)
{
  constexpr int32 k_InvalidPalette = -27029;
  if(points.size() < 8 || points.size() % 4 != 0 || bins.size() != points.size() / 4 || !std::ranges::all_of(points, [](float32 value) { return std::isfinite(value); }) ||
     !std::ranges::all_of(bins, [](float64 value) { return std::isfinite(value); }) || !std::ranges::is_sorted(bins))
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
} // namespace nx::core::write_image_color
