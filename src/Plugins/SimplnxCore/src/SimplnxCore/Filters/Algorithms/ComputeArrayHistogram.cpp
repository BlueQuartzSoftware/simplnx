#include "ComputeArrayHistogram.hpp"

#include "simplnx/Common/Uuid.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/Histogram/HistogramBins.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageTransferResult.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

using namespace nx::core;
namespace fs = std::filesystem;

namespace
{
constexpr usize k_ChunkSize = 65536;
constexpr int32 k_NoSelectedValues = -23766;
constexpr int32 k_ModalReadError = -23772;
constexpr int32 k_ModalListTooLarge = -23775;
constexpr int32 k_ModalFileTooLarge = -23776;

// Preserve all warnings in transfer order and stop on the first invalid result,
// including a failure that has no error records.
bool ContinueAfter(Result<>& status, Result<>&& transfer, const std::atomic_bool& shouldCancel)
{
  image_processing::AccumulateTransferResult(status, std::move(transfer));
  return status.valid() && !shouldCancel;
}

/**
 * @class TempDirectory
 * @brief Removes one unique modal-sort directory at scope exit.
 *
 * Cleanup uses the error-code overload and does not report removal failures.
 */
class TempDirectory
{
public:
  explicit TempDirectory(fs::path path)
  : m_Path(std::move(path))
  {
  }

  ~TempDirectory()
  {
    std::error_code errorCode;
    fs::remove_all(m_Path, errorCode);
  }

  TempDirectory(const TempDirectory&) = delete;
  TempDirectory(TempDirectory&&) noexcept = delete;
  TempDirectory& operator=(const TempDirectory&) = delete;
  TempDirectory& operator=(TempDirectory&&) noexcept = delete;

  const fs::path& path() const
  {
    return m_Path;
  }

private:
  fs::path m_Path;
};

/**
 * @class BinaryRunReader
 * @brief Reads one sorted binary run through a bounded value buffer.
 * @tparam T Stored value type.
 */
template <typename T>
class BinaryRunReader
{
public:
  BinaryRunReader(const fs::path& path, usize start, usize count)
  : m_Stream(path, std::ios::binary)
  , m_Remaining(count)
  , m_Buffer(std::make_unique<T[]>(k_ChunkSize))
  {
    if(!m_Stream.is_open())
    {
      m_Failed = true;
      return;
    }

    m_Stream.seekg(static_cast<std::streamoff>(start) * static_cast<std::streamoff>(sizeof(T)));
    m_Failed = m_Stream.fail();
  }

  bool hasValue()
  {
    if(m_BufferIndex == m_BufferCount && m_Remaining > 0)
    {
      refill();
    }
    return m_BufferIndex < m_BufferCount;
  }

  const T& value() const
  {
    return m_Buffer[m_BufferIndex];
  }

  void advance()
  {
    m_BufferIndex++;
  }

  bool failed() const
  {
    return m_Failed;
  }

private:
  void refill()
  {
    m_BufferIndex = 0;
    m_BufferCount = std::min(k_ChunkSize, m_Remaining);
    const auto byteCount = static_cast<std::streamsize>(m_BufferCount * sizeof(T));
    m_Stream.read(reinterpret_cast<char*>(m_Buffer.get()), byteCount);
    if(m_Stream.gcount() != byteCount)
    {
      m_BufferCount = 0;
      m_Failed = true;
      return;
    }
    m_Remaining -= m_BufferCount;
  }

  std::ifstream m_Stream;
  usize m_Remaining = 0;
  std::unique_ptr<T[]> m_Buffer;
  usize m_BufferIndex = 0;
  usize m_BufferCount = 0;
  bool m_Failed = false;
};

template <typename T>
bool WriteBuffer(std::ofstream& stream, const T* buffer, usize count)
{
  stream.write(reinterpret_cast<const char*>(buffer), static_cast<std::streamsize>(count * sizeof(T)));
  return stream.good();
}

/**
 * @class BufferedValueReader
 * @brief Visits selected input values through bounded source and mask pages.
 * @tparam T Input value type.
 *
 * The optional mask must be Bool or UInt8 and must match the input tuple count.
 */
template <typename T>
class BufferedValueReader
{
public:
  BufferedValueReader(const AbstractDataStore<T>& inputStore, const IDataArray* maskArray, const std::atomic_bool& shouldCancel)
  : m_InputStore(inputStore)
  , m_MaskArray(maskArray)
  , m_ShouldCancel(shouldCancel)
  , m_InputBuffer(std::make_unique<T[]>(k_ChunkSize))
  {
    if(maskArray != nullptr && maskArray->getDataType() == DataType::boolean)
    {
      m_BoolMaskBuffer = std::make_unique<bool[]>(k_ChunkSize);
    }
    else if(maskArray != nullptr)
    {
      m_UInt8MaskBuffer = std::make_unique<uint8[]>(k_ChunkSize);
    }
  }

  template <class FunctionT>
  Result<> forEach(usize numValues, const FunctionT& function)
  {
    Result<> status;
    for(usize offset = 0; offset < numValues;)
    {
      if(m_ShouldCancel)
      {
        return status;
      }

      const usize count = std::min(k_ChunkSize, numValues - offset);
      if(!ContinueAfter(status, m_InputStore.copyIntoBuffer(offset, nonstd::span<T>(m_InputBuffer.get(), count)), m_ShouldCancel))
      {
        return status;
      }

      if(m_MaskArray == nullptr)
      {
        for(usize index = 0; index < count; index++)
        {
          if(!function(m_InputBuffer[index]))
          {
            return status;
          }
        }
      }
      else
      {
        const usize components = m_InputStore.getNumberOfComponents();
        const usize firstTuple = offset / components;
        const usize lastTuple = (offset + count - 1) / components;
        const usize tupleCount = lastTuple - firstTuple + 1;
        if(m_BoolMaskBuffer != nullptr)
        {
          const auto& maskStore = m_MaskArray->template getIDataStoreRefAs<AbstractDataStore<bool>>();
          if(!ContinueAfter(status, maskStore.copyIntoBuffer(firstTuple, nonstd::span<bool>(m_BoolMaskBuffer.get(), tupleCount)), m_ShouldCancel))
          {
            return status;
          }
        }
        else
        {
          const auto& maskStore = m_MaskArray->template getIDataStoreRefAs<AbstractDataStore<uint8>>();
          if(!ContinueAfter(status, maskStore.copyIntoBuffer(firstTuple, nonstd::span<uint8>(m_UInt8MaskBuffer.get(), tupleCount)), m_ShouldCancel))
          {
            return status;
          }
        }

        usize index = 0;
        usize maskIndex = 0;
        usize tupleRemaining = components - (offset % components);
        // A page can start or end inside a tuple. Each span covers the part of one tuple in this page,
        // and one mask value selects or skips the whole span.
        while(index < count)
        {
          const usize spanCount = std::min(tupleRemaining, count - index);
          const bool selected = m_BoolMaskBuffer != nullptr ? m_BoolMaskBuffer[maskIndex] : m_UInt8MaskBuffer[maskIndex] != 0;
          if(selected)
          {
            for(const usize end = index + spanCount; index < end; index++)
            {
              if(!function(m_InputBuffer[index]))
              {
                return status;
              }
            }
          }
          else
          {
            index += spanCount;
          }
          maskIndex++;
          tupleRemaining = components;
        }
      }
      offset += count;
    }

    return status;
  }

private:
  const AbstractDataStore<T>& m_InputStore;
  const IDataArray* m_MaskArray = nullptr;
  const std::atomic_bool& m_ShouldCancel;
  std::unique_ptr<T[]> m_InputBuffer;
  std::unique_ptr<bool[]> m_BoolMaskBuffer;
  std::unique_ptr<uint8[]> m_UInt8MaskBuffer;
};

/**
 * @brief Both modal algorithms count selected finite values before custom range
 * exclusion. Every tied mode inside the histogram contributes its stored pair.
 */
template <typename T>
struct ModalRanges
{
  const histogram::PreparedBins<T>& bins;
  const histogram::BinDefinition& definition;
  NeighborList<float64>& output;
  usize pairs = 0;

  bool append(T mode)
  {
    if(const auto bin = bins.classify(mode); bin.has_value())
    {
      // The NeighborList companion stores the scalar count as Int32.
      constexpr usize k_MaxPairs = std::min(static_cast<usize>(std::numeric_limits<int32>::max()) / 2, std::numeric_limits<usize>::max() / (2 * sizeof(float64)));
      if(pairs == k_MaxPairs)
      {
        return false;
      }
      const auto [lower, upper] = definition.pair(*bin);
      output.addEntry(0, lower);
      output.addEntry(0, upper);
      ++pairs;
    }
    return true;
  }

  Result<> sizeError() const
  {
    return MakeErrorResult(k_ModalListTooLarge,
                           fmt::format("The modal list '{}' cannot store more than {} pairs. Disable Calculate Modal Bin Ranges or select fewer values.", output.getName(), pairs));
  }
};

/** @brief Resident mode calculation stores one frequency per distinct selected value. */
template <typename T>
struct CalculateModalRangesDirect
{
  BufferedValueReader<T>& reader;
  usize num_values;
  ModalRanges<T>& modal;
  const std::atomic_bool& should_cancel;

  Result<> operator()() const
  {
    std::map<T, uint64> frequencies;
    uint64 maximum = 0;
    auto result = reader.forEach(num_values, [&](T value) {
      if(std::isfinite(value))
      {
        maximum = std::max(maximum, ++frequencies[value]);
      }
      return true;
    });
    if(result.invalid() || should_cancel)
    {
      return result;
    }
    for(const auto& [value, count] : frequencies)
    {
      if(should_cancel)
      {
        break;
      }
      if(count == maximum && !modal.append(value))
      {
        return MergeResults(std::move(result), modal.sizeError());
      }
    }
    return result;
  }
};

/**
 * @brief Computes exact modes with a bounded external merge sort.
 * Two alternating files can coexist during merge. Each scales with the selected
 * finite value count. The temporary directory is removed at function exit.
 */
template <typename T>
Result<> CalculateModalRangesScanlineImpl(BufferedValueReader<T>& inputReader, usize numValues, ModalRanges<T>& modal, const std::atomic_bool& shouldCancel, Result<>& readResult)
{
  std::error_code errorCode;
  const fs::path tempRoot = fs::temp_directory_path(errorCode);
  if(errorCode)
  {
    return MakeErrorResult(-23767, fmt::format("ComputeArrayHistogram: Failed to locate the temporary directory: {}", errorCode.message()));
  }

  TempDirectory tempDirectory(tempRoot / fmt::format("simplnx-compute-array-histogram-{}", Uuid::GenerateV4().str()));
  if(!fs::create_directories(tempDirectory.path(), errorCode) || errorCode)
  {
    return MakeErrorResult(-23768, fmt::format("ComputeArrayHistogram: Failed to create temporary modal-sort directory '{}': {}", tempDirectory.path().string(), errorCode.message()));
  }

  fs::path sourcePath = tempDirectory.path() / "runs-a.bin";
  fs::path destinationPath = tempDirectory.path() / "runs-b.bin";
  usize selectedCount = 0;
  {
    std::ofstream runStream(sourcePath, std::ios::binary | std::ios::trunc);
    if(!runStream.is_open())
    {
      return MakeErrorResult(-23769, fmt::format("ComputeArrayHistogram: Failed to create temporary modal-sort file '{}'.", sourcePath.string()));
    }

    auto runBuffer = std::make_unique<T[]>(k_ChunkSize);
    usize runCount = 0;
    bool writeFailed = false;
    bool tooLarge = false;
    readResult = inputReader.forEach(numValues, [&](T value) {
      if(!std::isfinite(value))
      {
        return true;
      }
      if(selectedCount == std::numeric_limits<std::streamoff>::max() / sizeof(T))
      {
        tooLarge = true;
        return false;
      }

      runBuffer[runCount++] = value;
      selectedCount++;
      if(runCount == k_ChunkSize)
      {
        std::stable_sort(runBuffer.get(), runBuffer.get() + runCount);
        writeFailed = !shouldCancel && !WriteBuffer(runStream, runBuffer.get(), runCount);
        runCount = 0;
        return !writeFailed && !shouldCancel;
      }
      return true;
    });
    if(readResult.invalid())
    {
      return {};
    }
    if(tooLarge)
    {
      return MakeErrorResult(k_ModalFileTooLarge, fmt::format("The temporary file for {} modal values cannot grow further. Disable Calculate Modal Bin Ranges or select fewer values.", selectedCount));
    }
    if(!writeFailed && !shouldCancel && runCount > 0)
    {
      std::stable_sort(runBuffer.get(), runBuffer.get() + runCount);
      writeFailed = !shouldCancel && !WriteBuffer(runStream, runBuffer.get(), runCount);
    }
    runStream.close();
    writeFailed = writeFailed || runStream.fail();
    if(writeFailed)
    {
      return MakeErrorResult(-23770, fmt::format("ComputeArrayHistogram: Failed while writing temporary modal-sort file '{}'.", sourcePath.string()));
    }
  }

  if(selectedCount == 0 || shouldCancel)
  {
    return {};
  }

  auto outputBuffer = std::make_unique<T[]>(k_ChunkSize);
  usize runWidth = k_ChunkSize;
  while(runWidth < selectedCount)
  {
    if(shouldCancel)
    {
      return {};
    }

    std::ofstream destinationStream(destinationPath, std::ios::binary | std::ios::trunc);
    if(!destinationStream.is_open())
    {
      return MakeErrorResult(-23771, fmt::format("ComputeArrayHistogram: Failed to create temporary modal-merge file '{}'.", destinationPath.string()));
    }

    usize outputCount = 0;
    const usize mergeWidth = runWidth > selectedCount - runWidth ? selectedCount : 2 * runWidth;
    usize leftStart = 0;
    while(leftStart < selectedCount)
    {
      if(shouldCancel)
      {
        return {};
      }

      const usize leftCount = std::min(runWidth, selectedCount - leftStart);
      const usize rightStart = leftStart + leftCount;
      const usize rightCount = std::min(runWidth, selectedCount - rightStart);
      BinaryRunReader<T> leftReader(sourcePath, leftStart, leftCount);
      BinaryRunReader<T> rightReader(sourcePath, rightStart, rightCount);

      const auto readError = [&sourcePath] { return MakeErrorResult(k_ModalReadError, fmt::format("Failed while reading temporary modal-sort file '{}'.", sourcePath.string())); };
      bool leftAvailable = leftReader.hasValue();
      bool rightAvailable = !leftReader.failed() && rightReader.hasValue();
      if(leftReader.failed() || rightReader.failed())
      {
        return readError();
      }

      while(leftAvailable || rightAvailable)
      {
        if(!rightAvailable || (leftAvailable && !(rightReader.value() < leftReader.value())))
        {
          outputBuffer[outputCount++] = leftReader.value();
          leftReader.advance();
          leftAvailable = leftReader.hasValue();
        }
        else
        {
          outputBuffer[outputCount++] = rightReader.value();
          rightReader.advance();
          rightAvailable = rightReader.hasValue();
        }

        // hasValue() can refill the next page. A short read takes precedence
        // over cancellation and must stop the merge before the next write.
        if(leftReader.failed() || rightReader.failed())
        {
          return readError();
        }
        if(outputCount == k_ChunkSize)
        {
          if(shouldCancel)
          {
            return {};
          }
          if(!WriteBuffer(destinationStream, outputBuffer.get(), outputCount))
          {
            return MakeErrorResult(-23773, fmt::format("ComputeArrayHistogram: Failed while writing temporary modal-merge file '{}'.", destinationPath.string()));
          }
          outputCount = 0;
          if(shouldCancel)
          {
            return {};
          }
        }
      }
      if(selectedCount - leftStart <= mergeWidth)
      {
        break;
      }
      leftStart += mergeWidth;
    }

    if(shouldCancel)
    {
      return {};
    }
    if(outputCount > 0 && !WriteBuffer(destinationStream, outputBuffer.get(), outputCount))
    {
      return MakeErrorResult(-23773, fmt::format("ComputeArrayHistogram: Failed while writing temporary modal-merge file '{}'.", destinationPath.string()));
    }
    destinationStream.close();
    if(destinationStream.fail())
    {
      return MakeErrorResult(-23773, fmt::format("ComputeArrayHistogram: Failed while closing temporary modal-merge file '{}'.", destinationPath.string()));
    }
    std::swap(sourcePath, destinationPath);
    runWidth = runWidth > selectedCount / 2 ? selectedCount : runWidth * 2;
  }

  auto scanGroups = [&](auto&& groupFunction) -> Result<> {
    BinaryRunReader<T> sortedReader(sourcePath, 0, selectedCount);
    std::optional<T> currentValue;
    uint64 currentCount = 0;
    while(sortedReader.hasValue())
    {
      if(shouldCancel)
      {
        return {};
      }

      const T value = sortedReader.value();
      sortedReader.advance();
      if(currentValue.has_value() && currentValue.value() == value)
      {
        currentCount++;
      }
      else
      {
        if(!shouldCancel && currentValue.has_value() && !groupFunction(currentValue.value(), currentCount))
        {
          return modal.sizeError();
        }
        currentValue = value;
        currentCount = 1;
      }
    }
    if(sortedReader.failed())
    {
      return MakeErrorResult(-23774, fmt::format("ComputeArrayHistogram: Failed while scanning sorted modal values in '{}'.", sourcePath.string()));
    }
    if(!shouldCancel && currentValue.has_value() && !groupFunction(currentValue.value(), currentCount))
    {
      return modal.sizeError();
    }
    return {};
  };

  uint64 maxCount = 0;
  Result<> countResult = scanGroups([&](T, uint64 count) {
    maxCount = std::max(maxCount, count);
    return true;
  });
  if(countResult.invalid() || shouldCancel)
  {
    return countResult;
  }

  return scanGroups([&](T mode, uint64 count) { return count != maxCount || modal.append(mode); });
}

/** @brief Adapts external modal sorting to algorithm dispatch. */
template <typename T>
struct CalculateModalRangesScanline
{
  BufferedValueReader<T>& reader;
  usize num_values;
  ModalRanges<T>& modal;
  const std::atomic_bool& should_cancel;

  Result<> operator()() const
  {
    Result<> readResult;
    auto sortResult = CalculateModalRangesScanlineImpl(reader, num_values, modal, should_cancel, readResult);
    return MergeResults(std::move(readResult), std::move(sortResult));
  }
};

/** Expand the shared edges into the output pair layout one page at a time. */
Result<> WriteRanges(const histogram::BinDefinition& definition, AbstractDataStore<float64>& store, const std::atomic_bool& shouldCancel)
{
  Result<> status;
  const usize pageBins = std::min(k_ChunkSize / 2, definition.size());
  std::vector<float64> page(2 * pageBins);
  for(usize offset = 0; offset < definition.size() && !shouldCancel;)
  {
    const usize count = std::min(pageBins, definition.size() - offset);
    for(usize i = 0; i < count; ++i)
    {
      const auto [lower, upper] = definition.pair(offset + i);
      page[2 * i] = lower;
      page[2 * i + 1] = upper;
    }
    if(shouldCancel || !ContinueAfter(status, store.copyFromBuffer(2 * offset, {page.data(), 2 * count}), shouldCancel))
    {
      break;
    }
    offset += count;
  }
  return status;
}

/** @brief Computes one typed histogram through bounded passes. */
struct ComputeHistogramFunctor
{
  template <typename T>
  Result<> operator()(const IDataArray& inputArray, AbstractDataStore<float64>& binRangesStore, AbstractDataStore<uint64>& countsStore, AbstractDataStore<uint64>& mostPopulatedStore,
                      NeighborList<float64>* modalBinRanges, const IDataArray* maskArray, const ComputeArrayHistogramInputValues& inputValues, const std::atomic_bool& shouldCancel,
                      usize& overflow) const
  {
    const auto& inputStore = inputArray.template getIDataStoreRefAs<AbstractDataStore<T>>();
    const usize numValues = inputStore.getSize();
    BufferedValueReader<T> reader(inputStore, maskArray, shouldCancel);
    const usize numBins = static_cast<usize>(inputValues.number_of_bins);
    Result<> status;

    // The 256 native byte frequencies are an exact summary of the selected
    // population. A single paged pass serves both automatic bounds and counts.
    // The shared classifier then runs once per populated value, even for masks.
    constexpr bool k_Byte = std::is_same_v<T, int8> || std::is_same_v<T, uint8>;
    std::array<uint64, k_Byte ? 256 : 0> frequencies = {};
    if constexpr(k_Byte)
    {
      status = reader.forEach(numValues, [&](T value) {
        ++frequencies[static_cast<uint8>(value)];
        return true;
      });
      if(status.invalid() || shouldCancel)
      {
        return status;
      }
    }

    const auto visitSelected = [&](const auto& visit) -> Result<> {
      if constexpr(k_Byte)
      {
        for(usize i = 0; i < frequencies.size(); ++i)
        {
          if(frequencies[i] != 0)
          {
            visit(static_cast<T>(i), frequencies[i]);
          }
        }
        return {};
      }
      else
      {
        return reader.forEach(numValues, [&](T value) {
          visit(value, uint64{1});
          return true;
        });
      }
    };

    histogram::Range range;
    if(inputValues.user_defined_range)
    {
      range = histogram::Range::Custom(inputValues.min_range, inputValues.max_range);
    }
    else
    {
      histogram::Extent extent;
      auto extentResult = visitSelected([&](T value, uint64 /*frequency*/) { extent.observe(value); });
      if(!ContinueAfter(status, std::move(extentResult), shouldCancel))
      {
        return status;
      }
      if(!extent.selected())
      {
        return MergeResults(std::move(status),
                            MakeErrorResult(k_NoSelectedValues, fmt::format("Input array '{}' has no selected values. Supply a nonempty array and select at least one tuple.", inputArray.getName())));
      }
      range = histogram::Range::Automatic(extent);
    }

    auto definitionResult = histogram::MakeBins(range, inputValues.number_of_bins, shouldCancel);
    if(definitionResult.invalid() || shouldCancel)
    {
      return MergeResults(std::move(status), ConvertResult(std::move(definitionResult)));
    }
    const auto definition = std::move(definitionResult.value());
    image_processing::AccumulateTransferResult(status, ConvertResult(std::move(definitionResult)));
    // Beyond one page of optional native cutoffs, use the compact classifier.
    auto preparedResult = histogram::Prepare<T>(definition, k_ChunkSize * sizeof(float64), shouldCancel);
    if(preparedResult.invalid() || shouldCancel)
    {
      return MergeResults(std::move(status), ConvertResult(std::move(preparedResult)));
    }
    const auto bins = std::move(preparedResult.value());
    image_processing::AccumulateTransferResult(status, ConvertResult(std::move(preparedResult)));
    std::vector<uint64> counts(numBins, 0);
    auto countResult = visitSelected([&](T value, uint64 frequency) {
      if(const auto bin = bins.classify(value); bin.has_value())
      {
        counts[*bin] += frequency;
      }
      else if(std::isfinite(value))
      {
        overflow += static_cast<usize>(frequency);
      }
    });
    if(!ContinueAfter(status, std::move(countResult), shouldCancel))
    {
      return status;
    }

    const auto winner = histogram::FirstMaximum({counts.data(), counts.size()}, shouldCancel);
    if(shouldCancel || !ContinueAfter(status, WriteRanges(definition, binRangesStore, shouldCancel), shouldCancel))
    {
      return status;
    }
    for(usize offset = 0; offset < numBins;)
    {
      const usize count = std::min(k_ChunkSize, numBins - offset);
      if(!ContinueAfter(status, countsStore.copyFromBuffer(offset, {counts.data() + offset, count}), shouldCancel))
      {
        return status;
      }
      offset += count;
    }
    if(!ContinueAfter(status, mostPopulatedStore.copyFromBuffer(0, {winner.data(), winner.size()}), shouldCancel) || modalBinRanges == nullptr)
    {
      return status;
    }

    ModalRanges<T> modal{bins, definition, *modalBinRanges};
    auto modalResult = DispatchAlgorithm<CalculateModalRangesDirect<T>, CalculateModalRangesScanline<T>>({&inputArray, maskArray}, reader, numValues, modal, shouldCancel);
    return MergeResults(std::move(status), std::move(modalResult));
  }
};

} // namespace

ComputeArrayHistogram::ComputeArrayHistogram(DataStructure& dataStructure, const IFilter::MessageHandler& msgHandler, const std::atomic_bool& shouldCancel,
                                             ComputeArrayHistogramInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(msgHandler)
{
}

Result<> ComputeArrayHistogram::operator()()
{
  const IDataArray* maskArrayPtr = nullptr;
  if(m_InputValues->mask_path.has_value())
  {
    maskArrayPtr = &m_DataStructure.getDataRefAs<IDataArray>(m_InputValues->mask_path.value());
  }

  const IFilter::MessageHandler& messageHandler = m_MessageHandler;

  Result<> status;
  for(usize index = 0; index < m_InputValues->selected_array_paths.size(); index++)
  {
    if(m_ShouldCancel)
    {
      return status;
    }

    const auto& inputData = m_DataStructure.getDataRefAs<IDataArray>(m_InputValues->selected_array_paths[index]);
    auto& binRanges = m_DataStructure.getDataRefAs<Float64ArrayType>(m_InputValues->created_bin_range_data_paths.at(index)).getDataStoreRef();
    auto& counts = m_DataStructure.getDataRefAs<DataArray<uint64>>(m_InputValues->created_histogram_counts_data_paths.at(index)).getDataStoreRef();
    auto& mostPopulated = m_DataStructure.getDataRefAs<DataArray<uint64>>(m_InputValues->created_bin_most_populated_data_paths.at(index)).getDataStoreRef();
    NeighborList<float64>* modalBinRangesPtr = nullptr;
    if(m_InputValues->created_bin_modal_ranges_data_paths.has_value())
    {
      modalBinRangesPtr = &m_DataStructure.getDataRefAs<NeighborList<float64>>(m_InputValues->created_bin_modal_ranges_data_paths->at(index));
    }

    usize overflow = 0;
    Result<> result = ExecuteDataFunctionNoBool(ComputeHistogramFunctor{}, inputData.getDataType(), inputData, binRanges, counts, mostPopulated, modalBinRangesPtr, maskArrayPtr, *m_InputValues,
                                                m_ShouldCancel, overflow);
    if(!ContinueAfter(status, std::move(result), m_ShouldCancel))
    {
      return status;
    }
    if(overflow > 0)
    {
      messageHandler.sendInfoMessage(fmt::format("{} values not categorized into bin for array {}", overflow, inputData.getName()));
    }
  }

  return status;
}
