#include "ComputeArrayHistogram.hpp"

#include "simplnx/Common/Uuid.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <system_error>
#include <type_traits>
#include <vector>

using namespace nx::core;

namespace
{
constexpr usize k_ChunkSize = 65536;

/**
 * @class TempDirectory
 * @brief Removes one unique modal-sort directory at scope exit.
 *
 * Cleanup uses the error-code overload and does not report removal failures.
 */
class TempDirectory
{
public:
  explicit TempDirectory(std::filesystem::path path)
  : m_Path(std::move(path))
  {
  }

  ~TempDirectory()
  {
    std::error_code errorCode;
    std::filesystem::remove_all(m_Path, errorCode);
  }

  TempDirectory(const TempDirectory&) = delete;
  TempDirectory(TempDirectory&&) noexcept = delete;
  TempDirectory& operator=(const TempDirectory&) = delete;
  TempDirectory& operator=(TempDirectory&&) noexcept = delete;

  const std::filesystem::path& path() const
  {
    return m_Path;
  }

private:
  std::filesystem::path m_Path;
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
  BinaryRunReader(const std::filesystem::path& path, usize start, usize count)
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
    for(usize offset = 0; offset < numValues;)
    {
      if(m_ShouldCancel)
      {
        return {};
      }

      const usize count = std::min(k_ChunkSize, numValues - offset);
      Result<> inputResult = m_InputStore.copyIntoBuffer(offset, nonstd::span<T>(m_InputBuffer.get(), count));
      if(inputResult.invalid())
      {
        return inputResult;
      }

      if(m_MaskArray == nullptr)
      {
        for(usize index = 0; index < count; index++)
        {
          function(m_InputBuffer[index]);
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
          Result<> maskResult = maskStore.copyIntoBuffer(firstTuple, nonstd::span<bool>(m_BoolMaskBuffer.get(), tupleCount));
          if(maskResult.invalid())
          {
            return maskResult;
          }
        }
        else
        {
          const auto& maskStore = m_MaskArray->template getIDataStoreRefAs<AbstractDataStore<uint8>>();
          Result<> maskResult = maskStore.copyIntoBuffer(firstTuple, nonstd::span<uint8>(m_UInt8MaskBuffer.get(), tupleCount));
          if(maskResult.invalid())
          {
            return maskResult;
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
              function(m_InputBuffer[index]);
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

    return {};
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
 * @brief Accumulates exact weighted endpoints for reporting and comparing bin edges.
 *
 * Test n*x >= (n-i)*min + i*max without division. In units of 2^-1074 a finite
 * double needs at most 2098 bits, and the positive Int32 bin count adds at most
 * 31 bits. Signed base-2^16 digits leave room for all three products and carries.
 * Only ambiguous sample coordinates need the exact comparison, including adjacent 64-bit
 * integers at a custom boundary that round to the same double.
 */
class EdgeAccumulator
{
public:
  template <typename T>
  void add(T value, int64 weight)
  {
    uint64 magnitude = 0;
    usize shift = 1074;
    if constexpr(std::is_integral_v<T>)
    {
      using WideType = std::conditional_t<std::is_signed_v<T>, int64, uint64>;
      magnitude = static_cast<uint64>(static_cast<WideType>(value));
      if constexpr(std::is_signed_v<T>)
      {
        if(value < 0)
        {
          magnitude = uint64{0} - magnitude;
          weight = -weight;
        }
      }
    }
    else
    {
      static_assert(std::numeric_limits<float64>::is_iec559 && std::numeric_limits<float64>::digits == 53);
      const uint64 bits = std::bit_cast<uint64>(static_cast<float64>(value));
      const uint64 exponent = (bits >> 52) & 0x7ffU;
      magnitude = bits & ((uint64{1} << 52) - 1);
      shift = 0;
      if(exponent != 0)
      {
        magnitude |= uint64{1} << 52;
        shift = exponent - 1;
      }
      if(value < 0)
      {
        weight = -weight;
      }
    }
    usize index = shift / 16;
    weight *= int64{1} << (shift % 16);
    while(magnitude != 0)
    {
      m_Digits[index++] += static_cast<int64>(magnitude & 0xffffU) * weight;
      magnitude >>= 16;
    }
  }

  bool nonnegative() const
  {
    int64 carry = 0;
    for(const int64 digit : m_Digits)
    {
      // C++20 signed right shift rounds toward negative infinity.
      carry = (carry + digit) >> 16;
    }
    return carry >= 0;
  }

  /**
   * @brief Divide the exact weighted sum by the positive bin count and round
   * once to the nearest Float64. Each unit in the lowest digit is 2^-1074.
   */
  float64 dividedBy(uint64 divisor) const
  {
    const bool negative = !nonnegative();
    std::array<uint16, k_DigitCount> digits = {};
    int64 carry = 0;
    usize used = 0;
    for(usize i = 0; i < m_Digits.size(); ++i)
    {
      carry += negative ? -m_Digits[i] : m_Digits[i];
      digits[i] = static_cast<uint16>(carry);
      carry >>= 16;
      if(digits[i] != 0)
      {
        used = i + 1;
      }
    }

    // Divide from the most significant digit. On the final step, shift
    // the divisor to retain exactly 53 bits (fewer for subnormal results).
    uint64 significand = 0;
    uint64 remainder = 0;
    int32 exponent = -1074;
    while(used > 0)
    {
      const uint64 part = (remainder << 16) | digits[--used];
      const int32 discard = std::max(0, static_cast<int32>(std::bit_width(significand)) + 16 - std::numeric_limits<float64>::digits);
      divisor <<= discard;
      significand = (significand << (16 - discard)) | (part / divisor);
      remainder = part % divisor;
      if(discard != 0)
      {
        exponent += static_cast<int32>(16 * used) + discard;
        break;
      }
    }

    // Unread nonzero digits turn an apparent tie into a round up.
    // Otherwise an exact tie rounds to the even significand.
    const bool halfway = 2 * remainder == divisor;
    const bool roundUp = halfway && ((significand & 1U) != 0 || std::ranges::any_of(digits | std::views::take(used), [](uint16 word) { return word != 0; }));
    if(2 * remainder > divisor || roundUp)
    {
      ++significand;
    }
    const float64 result = std::ldexp(static_cast<float64>(significand), exponent);
    return negative ? -result : result;
  }

private:
  static constexpr usize k_DigitCount = 134;
  std::array<int64, k_DigitCount> m_Digits = {};
};

/**
 * @brief Uniform bins for one array. Reported Float64 edges never determine membership.
 * The automatic range uses native extrema. A custom range has an exclusive upper bound.
 */
template <typename T>
struct HistogramBins
{
  usize count = 0;
  bool custom = false;
  float64 lower = 0.0;
  float64 upper = 0.0;
  T minimum = {};
  T maximum = {};

  // Unsigned subtraction gives the exact distance even across the full signed range.
  uint64 distance(T value) const
  {
    return static_cast<uint64>(value) - static_cast<uint64>(minimum);
  }

  // Divide before scaling. Both factors in the remainder product are below 2^31.
  std::pair<uint64, uint64> edgeOffset(usize index) const
  {
    const uint64 span = distance(maximum);
    const uint64 product = (span % count) * index;
    return {(span / count) * index + product / count, product % count};
  }

  float64 edge(usize index) const
  {
    // Round the weighted average once. Interpolating with a rounded fraction
    // such as 7/25 can put the lower edge of [7, 8) above its own mode.
    const auto left = static_cast<int64>(count - index);
    const auto right = static_cast<int64>(index);
    EdgeAccumulator numerator;
    if constexpr(std::is_integral_v<T>)
    {
      if(!custom)
      {
        numerator.add(minimum, left);
        numerator.add(maximum, right);
        return numerator.dividedBy(count);
      }
    }
    numerator.add(lower, left);
    numerator.add(upper, right);
    return numerator.dividedBy(count);
  }

  bool atOrAbove(T value, usize index) const
  {
    EdgeAccumulator comparison;
    comparison.add(value, static_cast<int64>(count));
    comparison.add(lower, -static_cast<int64>(count - index));
    comparison.add(upper, -static_cast<int64>(index));
    return comparison.nonnegative();
  }

  std::optional<usize> classify(T value) const
  {
    if constexpr(std::is_integral_v<T>)
    {
      if(!custom)
      {
        if(minimum == maximum)
        {
          return 0;
        }
        if(value == maximum)
        {
          return count - 1;
        }
        const uint64 offset = distance(value);
        if(offset <= std::numeric_limits<uint64>::max() / count)
        {
          return offset * count / distance(maximum);
        }
        const auto edges = std::views::iota(usize{1}, count);
        const auto it = std::ranges::partition_point(edges, [&](usize index) {
          const auto [whole, remainder] = edgeOffset(index);
          return offset >= whole + static_cast<uint64>(remainder != 0);
        });
        return static_cast<usize>(it - edges.begin());
      }
    }

    const float64 sample = static_cast<float64>(value);
    const bool roundedInteger = std::is_integral_v<T> && sizeof(T) == sizeof(uint64) && std::abs(sample) >= 0x1p53;
    if(custom && (sample < lower || sample > upper || (sample == upper && (!roundedInteger || atOrAbove(value, count))) || (sample == lower && roundedInteger && !atOrAbove(value, 0))))
    {
      return std::nullopt;
    }
    if(!roundedInteger && (sample == lower || sample == upper))
    {
      return sample == lower ? 0 : count - 1;
    }

    // Scale before subtraction when the range would exceed Float64. A coordinate
    // has two subtractions, a division and a multiplication. Allow twice their
    // combined rounding error, plus one ulp for a wide integer sample.
    // Include equality because max + lower can round to upper even when upper - lower overflows.
    const float64 scale = lower < 0 && upper >= std::numeric_limits<float64>::max() + lower ? 0.5 : 1.0;
    const float64 width = upper * scale - lower * scale;
    const float64 bins = static_cast<float64>(count);
    const float64 position = ((sample * scale - lower * scale) / width) * bins;
    const float64 tolerance = (8.0 + (roundedInteger ? std::abs(sample) * scale / width : 0.0)) * std::numeric_limits<float64>::epsilon() * bins;
    if(position >= 0.0 && position <= bins && tolerance < 0.5)
    {
      const float64 nearest = std::round(position);
      if(std::abs(position - nearest) > tolerance)
      {
        return static_cast<usize>(position);
      }
      if(nearest <= 0.0)
      {
        return 0;
      }
      if(nearest >= bins)
      {
        return count - 1;
      }
      const auto index = static_cast<usize>(nearest);
      return atOrAbove(value, index) ? index : index - 1;
    }
    // Multiple edges may fit in one ulp of a wide integer's Float64 conversion.
    const auto edges = std::views::iota(usize{1}, count);
    const auto it = std::ranges::partition_point(edges, [&](usize index) { return atOrAbove(value, index); });
    return static_cast<usize>(it - edges.begin());
  }
};

/**
 * @brief Both modal algorithms count selected finite values before custom range
 * exclusion. Every tied mode inside the histogram contributes its stored pair.
 */
template <typename T>
struct ModalRanges
{
  const HistogramBins<T>& bins;
  nonstd::span<const float64> ranges;
  NeighborList<float64>& output;

  void append(T mode) const
  {
    if(const auto bin = bins.classify(mode); bin.has_value())
    {
      const usize offset = 2 * *bin;
      output.addEntry(0, ranges[offset]);
      output.addEntry(0, ranges[offset + 1]);
    }
  }
};

/** @brief Resident mode calculation stores one frequency per distinct selected value. */
template <typename T>
struct CalculateModalRangesDirect
{
  BufferedValueReader<T>& reader;
  usize num_values;
  const ModalRanges<T>& modal;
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
      if(count == maximum)
      {
        modal.append(value);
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
Result<> CalculateModalRangesScanlineImpl(BufferedValueReader<T>& inputReader, usize numValues, const ModalRanges<T>& modal, const std::atomic_bool& shouldCancel)
{

  std::error_code errorCode;
  const std::filesystem::path tempRoot = std::filesystem::temp_directory_path(errorCode);
  if(errorCode)
  {
    return MakeErrorResult(-23767, fmt::format("ComputeArrayHistogram: Failed to locate the temporary directory: {}", errorCode.message()));
  }

  TempDirectory tempDirectory(tempRoot / fmt::format("simplnx-compute-array-histogram-{}", Uuid::GenerateV4().str()));
  if(!std::filesystem::create_directories(tempDirectory.path(), errorCode) || errorCode)
  {
    return MakeErrorResult(-23768, fmt::format("ComputeArrayHistogram: Failed to create temporary modal-sort directory '{}': {}", tempDirectory.path().string(), errorCode.message()));
  }

  std::filesystem::path sourcePath = tempDirectory.path() / "runs-a.bin";
  std::filesystem::path destinationPath = tempDirectory.path() / "runs-b.bin";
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
    Result<> readResult = inputReader.forEach(numValues, [&](T value) {
      if(writeFailed || !std::isfinite(value))
      {
        return;
      }

      runBuffer[runCount++] = value;
      selectedCount++;
      if(runCount == k_ChunkSize)
      {
        std::stable_sort(runBuffer.get(), runBuffer.get() + runCount);
        writeFailed = !WriteBuffer(runStream, runBuffer.get(), runCount);
        runCount = 0;
      }
    });
    if(readResult.invalid() || shouldCancel)
    {
      return readResult;
    }
    if(!writeFailed && runCount > 0)
    {
      std::stable_sort(runBuffer.get(), runBuffer.get() + runCount);
      writeFailed = !WriteBuffer(runStream, runBuffer.get(), runCount);
    }
    runStream.close();
    writeFailed = writeFailed || runStream.fail();
    if(writeFailed)
    {
      return MakeErrorResult(-23770, fmt::format("ComputeArrayHistogram: Failed while writing temporary modal-sort file '{}'.", sourcePath.string()));
    }
  }

  if(selectedCount == 0)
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

      bool leftAvailable = leftReader.hasValue();
      bool rightAvailable = rightReader.hasValue();
      while(leftAvailable || rightAvailable)
      {
        if(leftReader.failed() || rightReader.failed())
        {
          return MakeErrorResult(-23772, fmt::format("ComputeArrayHistogram: Failed while reading temporary modal-sort file '{}'.", sourcePath.string()));
        }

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

        if(outputCount == k_ChunkSize)
        {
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
      if(leftReader.failed() || rightReader.failed())
      {
        return MakeErrorResult(-23772, fmt::format("ComputeArrayHistogram: Failed while reading temporary modal-sort file '{}'.", sourcePath.string()));
      }
      if(selectedCount - leftStart <= mergeWidth)
      {
        break;
      }
      leftStart += mergeWidth;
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
        if(currentValue.has_value())
        {
          groupFunction(currentValue.value(), currentCount);
        }
        currentValue = value;
        currentCount = 1;
      }
    }
    if(sortedReader.failed())
    {
      return MakeErrorResult(-23774, fmt::format("ComputeArrayHistogram: Failed while scanning sorted modal values in '{}'.", sourcePath.string()));
    }
    if(currentValue.has_value())
    {
      groupFunction(currentValue.value(), currentCount);
    }
    return {};
  };

  uint64 maxCount = 0;
  Result<> countResult = scanGroups([&](T, uint64 count) { maxCount = std::max(maxCount, count); });
  if(countResult.invalid() || shouldCancel)
  {
    return countResult;
  }

  return scanGroups([&](T mode, uint64 count) {
    if(count == maxCount)
    {
      modal.append(mode);
    }
  });
}

/** @brief Adapts external modal sorting to algorithm dispatch. */
template <typename T>
struct CalculateModalRangesScanline
{
  BufferedValueReader<T>& reader;
  usize num_values;
  const ModalRanges<T>& modal;
  const std::atomic_bool& should_cancel;

  Result<> operator()() const
  {
    return CalculateModalRangesScanlineImpl(reader, num_values, modal, should_cancel);
  }
};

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
    HistogramBins<T> bins{numBins, inputValues.user_defined_range, inputValues.min_range, inputValues.max_range};
    if(!bins.custom)
    {
      bool selected = false;
      bool hasFinite = false;
      auto result = reader.forEach(numValues, [&](T value) {
        selected = true;
        if(std::isfinite(value))
        {
          bins.minimum = hasFinite ? std::min(bins.minimum, value) : value;
          bins.maximum = hasFinite ? std::max(bins.maximum, value) : value;
          hasFinite = true;
        }
      });
      if(result.invalid() || shouldCancel)
      {
        return result;
      }
      if(!selected)
      {
        return MakeErrorResult(-23766, fmt::format("Input array '{}' has no selected values. Supply a nonempty array and select at least one tuple.", inputArray.getName()));
      }
      bins.lower = hasFinite ? static_cast<float64>(bins.minimum) : std::numeric_limits<float64>::quiet_NaN();
      bins.upper = hasFinite ? static_cast<float64>(bins.maximum) : std::numeric_limits<float64>::quiet_NaN();
    }

    std::vector<float64> ranges(numBins * 2);
    float64 lower = bins.lower;
    for(usize i = 0; i < numBins; ++i)
    {
      if(i % k_ChunkSize == 0 && shouldCancel)
      {
        return {};
      }
      ranges[2 * i] = lower;
      lower = i + 1 == numBins || std::isnan(lower) ? bins.upper : bins.edge(i + 1);
      ranges[2 * i + 1] = lower;
    }
    auto rangesResult = binRangesStore.copyFromBuffer(0, nonstd::span<const float64>(ranges.data(), ranges.size()));
    if(rangesResult.invalid() || shouldCancel)
    {
      return rangesResult;
    }

    std::vector<uint64> counts(numBins, 0);
    auto histogramResult = reader.forEach(numValues, [&](T value) {
      if(!std::isfinite(value))
      {
        return;
      }
      if(const auto bin = bins.classify(value); bin.has_value())
      {
        counts[*bin]++;
      }
      else
      {
        overflow++;
      }
    });
    if(histogramResult.invalid() || shouldCancel)
    {
      return histogramResult;
    }
    auto countsResult = countsStore.copyFromBuffer(0, nonstd::span<const uint64>(counts.data(), counts.size()));
    if(countsResult.invalid() || shouldCancel)
    {
      return countsResult;
    }
    const auto winner = std::ranges::max_element(counts);
    const std::array<uint64, 2> mostPopulated = {static_cast<uint64>(winner - counts.begin()), *winner};
    auto mostResult = mostPopulatedStore.copyFromBuffer(0, nonstd::span<const uint64>(mostPopulated.data(), mostPopulated.size()));
    if(mostResult.invalid() || shouldCancel || modalBinRanges == nullptr)
    {
      return mostResult;
    }

    const ModalRanges<T> modal{bins, nonstd::span<const float64>(ranges.data(), ranges.size()), *modalBinRanges};
    return DispatchAlgorithm<CalculateModalRangesDirect<T>, CalculateModalRangesScanline<T>>({&inputArray, maskArray}, reader, numValues, modal, shouldCancel);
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

  for(usize index = 0; index < m_InputValues->selected_array_paths.size(); index++)
  {
    if(m_ShouldCancel)
    {
      return {};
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
    if(result.invalid())
    {
      return result;
    }
    if(overflow > 0)
    {
      messageHandler.sendInfoMessage(fmt::format("{} values not categorized into bin for array {}", overflow, inputData.getName()));
    }
  }

  return {};
}
