#pragma once

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingFilterUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingOperationTypes.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageTransferResult.hpp"

#include <fmt/format.h>
#include <nonstd/span.hpp>

#include <algorithm>
#include <atomic>
#include <new>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace nx::core::image_processing::detail
{
inline constexpr usize k_MarkerChunkValues = 65536;
inline constexpr int32 k_MarkerIdConversionError = -79073;
inline constexpr int32 k_MarkerIdConversionWarning = -79074;

/**
 * @brief Reports the existing Watershed working-storage allocation error.
 * @return The allocation failure diagnostic common to marker copy, flooding and restoration.
 */
inline Result<> MakeWatershedAllocationError()
{
  return MakeErrorResult(-79045, "Morphological watershed could not allocate working storage for this volume. Resident execution requires its global working set in RAM; out-of-core execution "
                                 "requires bounded buffers and external temporary records.");
}

/**
 * @brief Encodes native scalar markers in bounded chunks and checks their round trip through uint32.
 * @param dataStructure Contains the validated integer marker array.
 * @param srcPath Selects the marker array and identifies it in diagnostics.
 * @param dst Receives flood labels in a distinct scratch store of the same size.
 * @param shouldCancel Stops the copy between chunks.
 * @param conversionHandling Error stops before writing the first lossy chunk. Warn retains the legacy conversion.
 * @return The transfer result and any conversion diagnostic. Cancellation alone leaves the result valid.
 * @note All 8-, 16-, and 32-bit integers round-trip. The lossless 64-bit domain is zero through UINT32_MAX.
 */
inline Result<> WidenIntegerArrayToUInt32(const DataStructure& dataStructure, const DataPath& srcPath, AbstractDataStore<uint32>& dst, const std::atomic_bool& shouldCancel,
                                          LabelConversionHandling conversionHandling)
{
  const auto& srcArray = dataStructure.getDataRefAs<IDataArray>(srcPath);
  return IntegerOnly::Dispatch(srcArray.getDataType(), [&]<class T>() -> Result<> {
    const auto& source = dataStructure.getDataRefAs<DataArray<T>>(srcPath).getDataStoreRef();
    const usize total = source.getSize();
    std::optional<std::tuple<usize, T, T>> firstChange;
    usize changedCount = 0;
    Result<> accumulated;
    try
    {
      std::vector<T> inputValues(std::min(k_MarkerChunkValues, total));
      std::vector<uint32> encodedValues(inputValues.size());
      for(usize start = 0; start < total && !shouldCancel;)
      {
        const usize count = std::min(k_MarkerChunkValues, total - start);
        AccumulateTransferResult(accumulated, source.copyIntoBuffer(start, nonstd::span<T>(inputValues.data(), count)));
        if(accumulated.invalid())
        {
          break;
        }
        for(usize index = 0; index < count; ++index)
        {
          const T nativeValue = inputValues[index];
          // Promote narrow signed IDs before applying the legacy conversion modulo 2^32.
          const auto encodedValue = static_cast<uint32>(+nativeValue);
          const auto restoredValue = static_cast<T>(encodedValue);
          if(restoredValue != nativeValue)
          {
            if(conversionHandling == LabelConversionHandling::Error)
            {
              return MergeResults(
                  std::move(accumulated),
                  MakeErrorResult(k_MarkerIdConversionError,
                                  fmt::format("Marker array '{}': first changed marker ID at flat index {}. Native ID {} restores as {} after uint32 conversion. "
                                              "Execution stopped before flooding. Use IDs that round-trip, or select 'Warn and Continue (Legacy Behavior)' if you accept changes to seeds and basins.",
                                              srcPath.toString(), start + index, nativeValue, restoredValue)));
            }
            if(!firstChange.has_value())
            {
              firstChange.emplace(start + index, nativeValue, restoredValue);
            }
            ++changedCount;
          }
          encodedValues[index] = encodedValue;
        }
        AccumulateTransferResult(accumulated, dst.copyFromBuffer(start, nonstd::span<const uint32>(encodedValues.data(), count)));
        if(accumulated.invalid())
        {
          break;
        }
        // count <= total - start, so the next offset remains in range.
        start += count;
      }
    } catch(const std::bad_alloc&)
    {
      AccumulateTransferResult(accumulated, MakeWatershedAllocationError());
    }

    if(firstChange.has_value())
    {
      const auto& [index, nativeValue, restoredValue] = *firstChange;
      AccumulateTransferResult(
          accumulated, MakeWarningVoidResult(
                           k_MarkerIdConversionWarning,
                           fmt::format("Marker array '{}' has {} changed marker occurrence(s) observed. First change at flat index {}: native ID {} restores as {} after uint32 conversion. "
                                       "'Warn and Continue (Legacy Behavior)' uses the old conversion. Seeds can disappear or merge, IDs can change, and basin boundaries and measurements can differ.",
                                       srcPath.toString(), changedCount, index, nativeValue, restoredValue)));
    }
    return accumulated;
  });
}
} // namespace nx::core::image_processing::detail
