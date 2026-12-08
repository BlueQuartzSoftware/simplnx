#pragma once

#include <array>
#include <functional>
#include <iostream>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <string_view>

#include <fmt/format.h>

#include "simplnx/Common/Bit.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/simplnx_export.hpp"

namespace nx::core
{
namespace detail
{
constexpr std::byte Hex2Byte(char ch) noexcept
{
  if(ch >= '0' && ch <= '9')
  {
    uint8 value = ch - '0';
    return std::byte{value};
  }
  if(ch >= 'a' && ch <= 'f')
  {
    uint8 value = 10 + ch - 'a';
    return std::byte{value};
  }
  if(ch >= 'A' && ch <= 'F')
  {
    uint8 value = 10 + ch - 'A';
    return std::byte{value};
  }
  return std::byte{0};
}

constexpr std::byte Hex2Byte(char first, char second) noexcept
{
  std::byte result = Hex2Byte(first) << 4;
  result |= Hex2Byte(second);
  return result;
}

constexpr bool IsHex(char ch) noexcept
{
  return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
}

constexpr usize String2Bytes(std::string_view string, usize offset, usize size, std::array<std::byte, 16>& uuid, usize uuidOffset) noexcept
{
  for(usize i = 0; i < size; i++)
  {
    usize firstIndex = (i * 2) + offset;
    usize secondIndex = firstIndex + 1;
    char firstChar = string[firstIndex];
    if(!IsHex(firstChar))
    {
      return 0;
    }
    char secondChar = string[secondIndex];
    if(!IsHex(secondChar))
    {
      return 0;
    }
    uuid[i + uuidOffset] = Hex2Byte(firstChar, secondChar);
  }

  return size * 2;
}
} // namespace detail

/**
 * @brief Uuid struct
 * Stored in big-endian order as according to RFC 4122
 */
struct SIMPLNX_EXPORT Uuid
{
  static constexpr usize k_Size = 16;

  /**
   * @brief Parses a uuid string into a Uuid.
   * @param string Must be of the form "{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}".
   * Must have both braces or none. Must have all dashes or none.
   * @return Parsed uuid if successful. Otherwise, empty optional.
   */
  static constexpr std::optional<Uuid> FromString(std::string_view string)
  {
    if(string.empty())
    {
      return {};
    }

    bool hasFrontBrace = string.front() == '{';
    bool hasBackBrace = string.back() == '}';

    if((hasFrontBrace && !hasBackBrace) || (!hasFrontBrace && hasBackBrace))
    {
      return {};
    }

    bool hasBraces = hasFrontBrace && hasBackBrace;

    usize index = hasBraces ? 1 : 0;

    bool hasDashes = string[index + 8] == '-';

    usize totalSize = 32ull + (hasBraces ? 2 : 0) + (hasDashes ? 4 : 1);

    if(string.size() != totalSize)
    {
      return {};
    }

    if(hasDashes && (string[index + 8] != '-' || string[index + 13] != '-' || string[index + 18] != '-' || string[index + 23] != '-'))
    {
      return {};
    }

    Uuid uuid{};

    // time_low (4 bytes)
    usize result = detail::String2Bytes(string, index, 4, uuid.data, 0);
    if(result == 0)
    {
      return {};
    }
    index += result;
    index += string[index] == '-' ? 1 : 0;

    // time_mid (2 bytes)
    result = detail::String2Bytes(string, index, 2, uuid.data, 4);
    if(result == 0)
    {
      return {};
    }
    index += result;
    index += string[index] == '-' ? 1 : 0;

    // time_hi_and_version (2 bytes)
    result = detail::String2Bytes(string, index, 2, uuid.data, 6);
    if(result == 0)
    {
      return {};
    }
    index += result;
    index += string[index] == '-' ? 1 : 0;

    // clock_seq_hi_and_res_seq_low (2 bytes)
    result = detail::String2Bytes(string, index, 2, uuid.data, 8);
    if(result == 0)
    {
      return {};
    }
    index += result;
    index += string[index] == '-' ? 1 : 0;

    // node (6 bytes)
    result = detail::String2Bytes(string, index, 6, uuid.data, 10);
    if(result == 0)
    {
      return {};
    }

    return uuid;
  }

  /**
   * @brief Generates a random version 4 Uuid, as defined by RFC 4122.
   *
   * Each thread uses its own random number generator, so the function is safe to call from several threads.
   * @return A new random Uuid.
   */
  static Uuid GenerateV4()
  {
    static thread_local std::random_device rd;
    static thread_local std::mt19937 gen(rd());
    static thread_local std::uniform_int_distribution<int> dis(0, 255);

    Uuid uuid{};
    for(std::byte& value : uuid.data)
    {
      value = static_cast<std::byte>(dis(gen));
    }
    // Version 4 in the high nibble of byte 6, and the RFC 4122 variant (binary 10) in the high bits of byte 8.
    uuid.data[6] = (uuid.data[6] & std::byte{0x0F}) | std::byte{0x40};
    uuid.data[8] = (uuid.data[8] & std::byte{0x3F}) | std::byte{0x80};
    return uuid;
  }

  constexpr uint32 timeLow() const noexcept
  {
    return BitCastInt<uint32, endian::big>(data.data());
  }

  constexpr uint16 timeMid() const noexcept
  {
    return BitCastInt<uint16, endian::big>(data.data() + 4);
  }

  constexpr uint16 timeHiVersion() const noexcept
  {
    return BitCastInt<uint16, endian::big>(data.data() + 6);
  }

  constexpr uint16 clockSeqHiAndResClockSeqLow() const noexcept
  {
    return BitCastInt<uint16, endian::big>(data.data() + 8);
  }

  constexpr uint8 clockSeqHiVariant() const noexcept
  {
    return BitCastInt<uint8, endian::big>(data.data() + 8);
  }

  constexpr uint8 clockSeqLow() const noexcept
  {
    return BitCastInt<uint8, endian::big>(data.data() + 9);
  }

  constexpr uint64 node() const noexcept
  {
    return BitCastInt<uint64, endian::big, 6>(data.data() + 10);
  }

  std::string str() const
  {
    return fmt::format("{:08x}-{:04x}-{:04x}-{:02x}{:02x}-{:012x}", timeLow(), timeMid(), timeHiVersion(), clockSeqHiVariant(), clockSeqLow(), node());
  }

  std::array<std::byte, k_Size> data;
};

constexpr bool operator==(const Uuid& lhs, const Uuid& rhs) noexcept
{
  for(usize i = 0; i < Uuid::k_Size; i++)
  {
    if(lhs.data[i] != rhs.data[i])
    {
      return false;
    }
  }
  return true;
}

constexpr bool operator!=(const Uuid& lhs, const Uuid& rhs) noexcept
{
  return !(lhs == rhs);
}

constexpr bool operator<(const Uuid& lhs, const Uuid& rhs) noexcept
{
  for(usize i = 0; i < Uuid::k_Size; i++)
  {
    if(lhs.data[i] < rhs.data[i])
    {
      return true;
    }
    if(rhs.data[i] < lhs.data[i])
    {
      return false;
    }
  }
  return false;
}

constexpr bool operator>(const Uuid& lhs, const Uuid& rhs) noexcept
{
  return rhs < lhs;
}

constexpr bool operator<=(const Uuid& lhs, const Uuid& rhs) noexcept
{
  return !(rhs < lhs);
}

constexpr bool operator>=(const Uuid& lhs, const Uuid& rhs) noexcept
{
  return !(lhs < rhs);
}
} // namespace nx::core

namespace std
{
template <>
struct hash<::nx::core::Uuid>
{
  std::size_t operator()(const ::nx::core::Uuid& value) const noexcept
  {
    std::uint64_t v1 = ::nx::core::BitCastPtr<std::uint64_t>(value.data.data());
    std::uint64_t v2 = ::nx::core::BitCastPtr<std::uint64_t>(value.data.data() + sizeof(v1));
    return v1 ^ v2;
  }
};
} // namespace std
