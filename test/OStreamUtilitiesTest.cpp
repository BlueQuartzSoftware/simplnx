#include "simplnx/Utilities/OStreamUtilities.hpp"
#include "simplnx/Common/Bit.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/EmptyDataStore.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include <catch2/catch.hpp>

#include <nonstd/span.hpp>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <ostream>
#include <sstream>
#include <streambuf>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

using namespace nx::core;

namespace
{
constexpr int32 k_BinaryWriteError = -10175;

/**
 * @brief Accepts a fixed number of bytes and refuses every byte after them, as a full disk does.
 */
class LimitedStreamBuffer : public std::streambuf
{
public:
  explicit LimitedStreamBuffer(std::streamsize capacity)
  : m_Remaining(capacity)
  {
  }

protected:
  std::streamsize xsputn(const char_type* /*values*/, std::streamsize count) override
  {
    const std::streamsize accepted = std::min(count, m_Remaining);
    m_Remaining -= accepted;
    return accepted;
  }

  int_type overflow(int_type character) override
  {
    if(m_Remaining == 0)
    {
      return traits_type::eof();
    }
    m_Remaining--;
    return traits_type::not_eof(character);
  }

private:
  std::streamsize m_Remaining = 0;
};

/**
 * @brief Throws std::system_error for every byte, as a stream buffer that reports a full disk by throwing does.
 */
class ThrowingStreamBuffer : public std::streambuf
{
protected:
  std::streamsize xsputn(const char_type* /*values*/, std::streamsize /*count*/) override
  {
    throw std::system_error(std::make_error_code(std::errc::no_space_on_device));
  }

  int_type overflow(int_type /*character*/) override
  {
    throw std::system_error(std::make_error_code(std::errc::no_space_on_device));
  }
};

/**
 * @brief Returns values whose bytes differ within each value, so that a missing or doubled byte swap changes the output.
 * @tparam T Value type.
 * @param count Number of values.
 * @return Distinct values.
 */
template <typename T>
std::vector<T> MakeValues(usize count)
{
  std::vector<T> values(count);
  for(usize i = 0; i < count; i++)
  {
    if constexpr(std::is_floating_point_v<T>)
    {
      values[i] = static_cast<T>(1.1) * static_cast<T>(i + 1);
    }
    else
    {
      values[i] = static_cast<T>(0x0807060504030201ULL + i);
    }
  }
  return values;
}

/**
 * @brief Returns the bytes of the values as they are in memory, or with the bytes of each value reversed.
 * @tparam T Value type.
 * @param values Source values.
 * @param reversed True to reverse the bytes of each value.
 * @return Expected file content.
 */
template <typename T>
std::string ExpectedBytes(const std::vector<T>& values, bool reversed)
{
  std::string bytes(values.size() * sizeof(T), '\0');
  std::memcpy(bytes.data(), values.data(), bytes.size());
  if(reversed)
  {
    for(usize offset = 0; offset < bytes.size(); offset += sizeof(T))
    {
      std::reverse(bytes.begin() + static_cast<std::string::difference_type>(offset), bytes.begin() + static_cast<std::string::difference_type>(offset + sizeof(T)));
    }
  }
  return bytes;
}

/**
 * @brief Creates an in-memory array that holds the given values.
 * @tparam T Value type.
 * @param dataStructure Owner of the array.
 * @param values Values in storage order.
 * @param componentCount Number of components of each tuple.
 * @return The created array.
 */
template <typename T>
DataArray<T>& CreateArray(DataStructure& dataStructure, const std::vector<T>& values, usize componentCount)
{
  auto* arrayPtr = DataArray<T>::template CreateWithStore<DataStore<T>>(dataStructure, "Values", ShapeType{values.size() / componentCount}, ShapeType{componentCount});
  REQUIRE(arrayPtr != nullptr);
  auto fillResult = arrayPtr->getDataStoreRef().copyFromBuffer(0, nonstd::span<const T>(values.data(), values.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(fillResult);
  return *arrayPtr;
}
} // namespace

TEMPLATE_TEST_CASE("WriteBinaryArray writes the values in storage order", "[simplnx][OStreamUtilities][WriteBinaryArray]", uint8, int16, uint32, int64, float32, float64)
{
  const bool swapEndian = GENERATE(false, true);
  CAPTURE(swapEndian);

  DataStructure dataStructure;
  const std::vector<TestType> values = MakeValues<TestType>(15);
  const DataArray<TestType>& array = CreateArray(dataStructure, values, 3);
  const std::atomic_bool shouldCancel = false;
  std::ostringstream output;

  auto result = o_stream_utilities::WriteBinaryArray(output, array, shouldCancel, swapEndian);

  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE(output.str() == ExpectedBytes(values, swapEndian));

  // The byte swap works on a copy, so the array still holds its values.
  std::vector<TestType> valuesAfterWrite(values.size());
  auto readResult = array.getDataStoreRef().copyIntoBuffer(0, nonstd::span<TestType>(valuesAfterWrite.data(), valuesAfterWrite.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(readResult);
  REQUIRE(valuesAfterWrite == values);
}

TEST_CASE("WriteBinaryArray writes big-endian bytes when the native order is swapped away", "[simplnx][OStreamUtilities][WriteBinaryArray]")
{
  DataStructure dataStructure;
  const DataArray<uint16>& array = CreateArray(dataStructure, std::vector<uint16>{0x0123, 0x4567}, 1);
  const std::atomic_bool shouldCancel = false;
  std::ostringstream output;

  auto result = o_stream_utilities::WriteBinaryArray(output, array, shouldCancel, endian::native == endian::little);

  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE(output.str() == std::string("\x01\x23\x45\x67", 4));
}

TEST_CASE("WriteBinaryArray writes an array that is larger than one page", "[simplnx][OStreamUtilities][WriteBinaryArray]")
{
  const bool swapEndian = GENERATE(false, true);
  CAPTURE(swapEndian);

  // A page holds 1 MiB, which is 262,144 values of 4 bytes. This array needs one full page and a partial one.
  DataStructure dataStructure;
  const std::vector<int32> values = MakeValues<int32>(300000);
  const DataArray<int32>& array = CreateArray(dataStructure, values, 1);
  const std::atomic_bool shouldCancel = false;
  std::ostringstream output;

  auto result = o_stream_utilities::WriteBinaryArray(output, array, shouldCancel, swapEndian);

  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE(output.str() == ExpectedBytes(values, swapEndian));
}

TEST_CASE("WriteBinaryArray reports a stream that is not good before the write", "[simplnx][OStreamUtilities][WriteBinaryArray]")
{
  // A stream in any of these states skips the write. Only badbit shows in bad().
  const std::ios_base::iostate state = GENERATE(as<std::ios_base::iostate>{}, std::ios_base::failbit, std::ios_base::eofbit, std::ios_base::badbit);

  DataStructure dataStructure;
  const DataArray<int32>& array = CreateArray(dataStructure, MakeValues<int32>(4), 1);
  const std::atomic_bool shouldCancel = false;
  std::ostringstream output;
  output.setstate(state);

  auto result = o_stream_utilities::WriteBinaryArray(output, array, shouldCancel, false);

  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == 1);
  REQUIRE(result.errors()[0].code == k_BinaryWriteError);
  REQUIRE(result.errors()[0].message.find("'Values'") != std::string::npos);
  REQUIRE(output.str().empty());
}

TEST_CASE("WriteBinaryArray reports a stream that stops accepting bytes", "[simplnx][OStreamUtilities][WriteBinaryArray]")
{
  // A stream that throws on badbit reports the failure through the result, like a stream that does not throw.
  const std::ios_base::iostate exceptionMask = GENERATE(as<std::ios_base::iostate>{}, std::ios_base::goodbit, std::ios_base::badbit);
  CAPTURE(exceptionMask);
  DataStructure dataStructure;
  const DataArray<int32>& array = CreateArray(dataStructure, MakeValues<int32>(8), 1);
  const std::atomic_bool shouldCancel = false;
  LimitedStreamBuffer buffer(10);
  std::ostream output(&buffer);
  output.exceptions(exceptionMask);

  auto result = o_stream_utilities::WriteBinaryArray(output, array, shouldCancel, false);

  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == 1);
  REQUIRE(result.errors()[0].code == k_BinaryWriteError);
  REQUIRE(output.exceptions() == exceptionMask);
}

TEST_CASE("WriteBinaryArray reports a stream buffer that throws", "[simplnx][OStreamUtilities][WriteBinaryArray]")
{
  // With badbit exceptions on, the stream rethrows the buffer's own exception and not std::ios_base::failure.
  const std::ios_base::iostate exceptionMask = GENERATE(as<std::ios_base::iostate>{}, std::ios_base::goodbit, std::ios_base::badbit);
  CAPTURE(exceptionMask);
  DataStructure dataStructure;
  const DataArray<int32>& array = CreateArray(dataStructure, MakeValues<int32>(8), 1);
  const std::atomic_bool shouldCancel = false;
  ThrowingStreamBuffer buffer;
  std::ostream output(&buffer);
  output.exceptions(exceptionMask);

  auto result = o_stream_utilities::WriteBinaryArray(output, array, shouldCancel, false);

  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == 1);
  REQUIRE(result.errors()[0].code == k_BinaryWriteError);
  REQUIRE(output.exceptions() == exceptionMask);
}

TEST_CASE("WriteBinaryArray returns the read error of the store", "[simplnx][OStreamUtilities][WriteBinaryArray]")
{
  // A metadata-only store has no values, so every bulk read fails.
  auto storeResult = EmptyDataStore<int32>::Create(ShapeType{4}, ShapeType{1}, "");
  SIMPLNX_RESULT_REQUIRE_VALID(storeResult);
  std::shared_ptr<EmptyDataStore<int32>> store(std::move(storeResult.value()));
  std::vector<int32> values(4);
  const Result<> expectedError = store->copyIntoBuffer(0, nonstd::span<int32>(values.data(), values.size()));
  SIMPLNX_RESULT_REQUIRE_INVALID(expectedError);

  DataStructure dataStructure;
  const auto* arrayPtr = DataArray<int32>::Create(dataStructure, "Values", std::move(store));
  REQUIRE(arrayPtr != nullptr);
  const std::atomic_bool shouldCancel = false;
  std::ostringstream output;

  auto result = o_stream_utilities::WriteBinaryArray(output, *arrayPtr, shouldCancel, false);

  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().size() == 1);
  REQUIRE(result.errors()[0].code == expectedError.errors()[0].code);
  REQUIRE(output.str().empty());
}

TEST_CASE("WriteBinaryArray stops without an error when it is cancelled", "[simplnx][OStreamUtilities][WriteBinaryArray]")
{
  DataStructure dataStructure;
  const DataArray<int32>& array = CreateArray(dataStructure, MakeValues<int32>(4), 1);
  const std::atomic_bool shouldCancel = true;
  std::ostringstream output;

  auto result = o_stream_utilities::WriteBinaryArray(output, array, shouldCancel, false);

  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE(output.str().empty());
}
